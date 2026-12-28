// STYM2149 — plugin: JUCE audio processor (MIDI instrument)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of PluginProcessor.h, in this order: JUCE parameters made from the table, the service timer,
// construction, buses, prepareToPlay and processBlock (the audio thread), the editor's queues, the non-automatable
// state, the recorder, host programs, serviceMessageThread, the YM Player commands and the host state.
#include "PluginProcessor.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

#include "DataFolders.h"
#include "PluginEditor.h"
#include "StandaloneSlot.h"
#include "plugincore/FactoryPatches.h"
#include "plugincore/Mapping.h"
#include "plugincore/Patches.h"
#include "plugincore/RegisterImport.h"
#include "ymengine/SoftLimit.h"
#include "ymio/Stymrepl.h"

namespace stym::plugin {
namespace {

// UTF-8 text of the core as a juce::String.
juce::String str(std::string_view s) { return juce::String::fromUTF8(s.data(), int(s.size())); }

// JUCE parameter of an entry of the JUCE-free table (Parameters.h). Bool, Choice and an Int of step 1 on a linear
// scale take JUCE's own classes; anything else becomes an AudioParameterFloat whose range calls the table's own
// mapping (fromNormalized, toNormalized, clampToSpec), so that host and core agree on every normalised value.
std::unique_ptr<juce::RangedAudioParameter> makeParameter(const ParamSpec& s) {
    const juce::ParameterID id{str(s.id), s.version};
    const juce::String name = str(s.name);
    const juce::String label = str(s.unit);
    switch (s.kind) {
    case ParamKind::Bool:
        return std::make_unique<juce::AudioParameterBool>(
            id, name, s.def >= 0.5f, juce::AudioParameterBoolAttributes().withAutomatable(s.automatable));
    case ParamKind::Choice: {
        juce::StringArray names;
        for (std::string_view c : s.choices) names.add(str(c));
        return std::make_unique<juce::AudioParameterChoice>(
            id, name, names, int(s.def), juce::AudioParameterChoiceAttributes().withAutomatable(s.automatable));
    }
    case ParamKind::Int:
        if (s.step == 1 && s.scale == ParamScale::Linear)
            return std::make_unique<juce::AudioParameterInt>(
                id, name, int(s.min), int(s.max), int(s.def),
                juce::AudioParameterIntAttributes().withLabel(label).withAutomatable(s.automatable));
        break;
    case ParamKind::Float: break;
    }
    // Floats, integers with a step of 2 and envelope period (geometric scale).
    const ParamSpec spec = s;
    juce::NormalisableRange<float> range(
        s.min, s.max, [spec](float, float, float t) { return fromNormalized(spec, t); },
        [spec](float, float, float v) { return toNormalized(spec, v); },
        [spec](float, float, float v) { return clampToSpec(spec, v); });
    // Text shown by the host: no decimal for an integer, one for a step of 0.5 or more, two otherwise.
    const int decimals = s.kind == ParamKind::Int ? 0 : s.step >= 0.5f ? 1 : 2;
    auto attributes = juce::AudioParameterFloatAttributes()
                          .withLabel(label)
                          .withAutomatable(s.automatable)
                          .withStringFromValueFunction([decimals](float v, int) {
                              return decimals == 0 ? juce::String(juce::roundToInt(v)) : juce::String(v, decimals);
                          });
    return std::make_unique<juce::AudioParameterFloat>(id, name, range, s.def, attributes);
}

}  // namespace

// Message thread timer. JUCE does not wait for a call in progress when it is stopped from another thread: detach()
// stops the timer then waits for the end of a call in progress; after that, no call reaches the processor any more.
// The object itself is destroyed on the message thread, after any call already started (see ~StymProcessor).
class ServiceTimer final : public juce::Timer {
public:
    explicit ServiceTimer(StymProcessor& owner) : owner_(&owner) {}
    ~ServiceTimer() override { stopTimer(); }

    void timerCallback() override {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (owner_ != nullptr) owner_->serviceMessageThread();
    }
    void detach() {
        stopTimer();
        const std::lock_guard<std::mutex> lock(mutex_);
        owner_ = nullptr;
    }

private:
    std::mutex mutex_;
    StymProcessor* owner_;
};

// The buses the processor declares (see kTrackBusFirst, kChipBusFirst): main stereo enabled, the mono outputs disabled
// until the host enables them.
juce::AudioProcessor::BusesProperties StymProcessor::makeBuses() {
    auto b = BusesProperties().withOutput("Main", juce::AudioChannelSet::stereo(), true);
    for (int t = 0; t < kTracks; ++t)
        b = b.withOutput("Track " + juce::String(t + 1), juce::AudioChannelSet::mono(), false);
    for (int c = 0; c < ymengine::kMaxChips; ++c)
        b = b.withOutput("Chip " + juce::String(c + 1), juce::AudioChannelSet::mono(), false);
    return b;
}

// Any host thread. Allocates everything the audio thread will need from the start (midi_ capacity) and starts the 30 Hz
// service timer.
StymProcessor::StymProcessor() : AudioProcessor(makeBuses()) {
    // The Assets folder first: the factory sounds of the program list, the demo songs, the replays.
    findAssets();
#if !STYM_PLAYER_APP && !STYM_SYNTH_APP
    // The routine made to measure of the Replay BIN export: STYM2149 alone carries the assembler.
    stym::ymio::setStymreplTailor(&stym::ymio::stymreplTailored);
#endif
    // Parameters in the table's order, grouped as "global" and "t01" to "t64" (one per track, kTracks); params_ keeps a
    // pointer to each one (JUCE owns them), indexed like the table.
    auto global = std::make_unique<juce::AudioProcessorParameterGroup>("global", "Global", "|");
    std::array<std::unique_ptr<juce::AudioProcessorParameterGroup>, kTracks> tracks;
    for (int t = 0; t < kTracks; ++t)
        tracks[size_t(t)] = std::make_unique<juce::AudioProcessorParameterGroup>(
            juce::String("t") + juce::String(t + 1).paddedLeft('0', 2), "Track " + juce::String(t + 1), "|");
    for (int i = 0; i < kParamCount; ++i) {
        const ParamSpec& s = paramSpec(i);
        auto p = makeParameter(s);
        params_[size_t(i)] = p.get();
        (s.track < 0 ? *global : *tracks[size_t(s.track)]).addChild(std::move(p));
    }
    addParameterGroup(std::move(global));
    for (auto& g : tracks) addParameterGroup(std::move(g));
#if STYM_PLAYER_APP
    driver_.ymPlayerApp(true);  // its projects with Timer MFP and Quantize to VBL On
#endif
    values_ = defaultValues();
    extras_.global.seqClock = defaultSeqClock();
    // STYM2149 Synth: the Synth view, written with its projects so that STYM2149 opens them in it too.
    if (STYM_SYNTH_APP) extras_.view = kViewSynth;
    midi_.reserve(4096);
    serviceTimer_ = std::make_shared<ServiceTimer>(*this);
    serviceTimer_->startTimerHz(30);
}

// Any host thread: the length worker is joined, then the timer detached so that no callback reaches a half-destroyed
// processor.
StymProcessor::~StymProcessor() {
    backgroundSkip_ = true;
    background_.reset();  // the controllers' editor first, while everything it reads is there
    stopMeasure();
    stopLoudness();
    serviceTimer_->detach();
    // Outside the message thread, a call already taken from the JUCE queue can still target the timer object: it is
    // destroyed by a message, after that call (without a message manager, at once).
    if (!juce::MessageManager::existsAndIsCurrentThread())
        juce::MessageManager::callAsync([timer = std::move(serviceTimer_)] {});
}

const juce::String StymProcessor::getName() const { return JucePlugin_Name; }

// Longest release of the ADSR (2 s, the prototype's Release slider).
double StymProcessor::getTailLengthSeconds() const { return 2.0; }

// Only the buses of makeBuses: no input, a stereo main output, every other output mono or disabled.
bool StymProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    if (!layouts.inputBuses.isEmpty()) return false;
    if (layouts.outputBuses.size() != kBusCount) return false;
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;
    for (int i = 1; i < layouts.outputBuses.size(); ++i) {
        const auto& set = layouts.outputBuses.getReference(i);
        if (!set.isDisabled() && set != juce::AudioChannelSet::mono()) return false;
    }
    return true;
}

// Bit t set when the host has enabled the output of track t.
uint64_t StymProcessor::enabledTrackOutputs() const {
    uint64_t mask = 0;
    for (int t = 0; t < kTracks; ++t)
        if (const auto* bus = getBus(false, kTrackBusFirst + t); bus && bus->isEnabled()) mask |= uint64_t(1) << t;
    return mask;
}

// Reads the JUCE parameters (atomics inside JUCE): safe on any thread, no lock. Clamped to the table's ranges.
ParamValues StymProcessor::currentValues() const {
    ParamValues v{};
    for (int i = 0; i < kParamCount; ++i) {
        const auto* p = params_[size_t(i)];
        v[size_t(i)] = clampToSpec(paramSpec(i), p->convertFrom0to1(p->getValue()));
    }
    return v;
}

// Free run in the standalone application (no host transport), Host sync in a plugin.
ymengine::SeqClock StymProcessor::defaultSeqClock() const noexcept {
    return wrapperType == wrapperType_Standalone ? ymengine::SeqClock::Internal : ymengine::SeqClock::Host;
}

// What the audio thread receives (Driver::publish): a copy of the state, with the versions it compares to redo only the
// costly parts, and the sequencer data. Allocates: message or host thread, under controlLock_.
std::unique_ptr<Snapshot> StymProcessor::makeSnapshot() const {
    auto s = std::make_unique<Snapshot>();
    s->state = extras_;
    s->kitVersion = kitVersion_;
    // Standalone: no host transport, a state set to Host sync plays in Free run.
    if (wrapperType == wrapperType_Standalone && s->state.global.seqClock == ymengine::SeqClock::Host)
        s->state.global.seqClock = ymengine::SeqClock::Internal;
    // Synth view: the patterns stay silent; always in STYM2149 Synth, which has no other view.
    s->state.global.sequencer =
        !STYM_SYNTH_APP && !stym::plugin::synthView(extras_, wrapperType == wrapperType_Standalone);
    fillSequence(s->state.seq, s->seq);
    // Loop from Start: the Song heard again from its first entry; the exports keep its loop point.
    if (s->state.global.songFromStart) s->seq.songRestart = 0;
    s->patternSerial = patternSerial_;
    return s;
}

// Host thread, audio stopped: everything that allocates is done here (metronome buffer, engine, engine status).
// The enabled track outputs are read now: one enabled later stays silent until the next preparation.
void StymProcessor::prepareToPlay(double sampleRate, int maxBlock) {
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        click_.assign(size_t(std::max(maxBlock, 0)), 0.0f);
        preparedOutputs_ = enabledTrackOutputs();
        values_ = currentValues();
        driver_.prepare({uint32_t(std::lround(sampleRate)), preparedOutputs_}, values_, *makeSnapshot());
        engineStatus_.prepare(uint32_t(std::lround(sampleRate)));
    }
    // Outside the lock, as in serviceMessageThread: a VST3 host told of the new latency can call back into the plugin
    // (state, reactivation) from the same call stack, which would lock controlLock_ a second time.
    setLatencySamples(int(driver_.latencySamples()));
}

// Nothing to free: the driver keeps its buffers for the next prepareToPlay.
void StymProcessor::releaseResources() {}

// AUDIO THREAD. Order matters: parameters, then the editor's on-screen notes and commands, then the host MIDI (monitor,
// MIDI learn, engine, editor), the host transport, the render, the engine status capture, the YM Player's apart output,
// and the metronome added last. Every queue is a fixed-size JUCE AbstractFifo: a full queue drops, it never grows.
void StymProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    buffer.clear();
    // A block without samples (parameter flush of some VST3 hosts): nothing read from the on-screen queue, whose notes
    // and commands wait for the next block instead of being lost.
    if (n <= 0) {
        midi.clear();
        return;
    }
    // No stereo main bus (disabled by the host): nothing is rendered, so the on-screen queue is not read either and its
    // notes and commands wait for a block that plays them.
    auto main = getBusBuffer(buffer, false, 0);
    if (main.getNumChannels() < 2) {
        midi.clear();
        return;
    }
    // Host parameters (atomics) → plain values in table units, clamped; the driver applies what changed. The plain
    // value is a function of the normalised one alone: converted again only when that moved (its bits), the rest
    // copied, since the driver writes values_ (automation, MIDI) and each block starts from the host's values
    // (optimisation review, 2 574 conversions a block, about 25 µs, down to about 2 µs).
    for (int i = 0; i < kParamCount; ++i) {
        const auto* p = params_[size_t(i)];
        const float norm = p->getValue();
        const auto bits = std::bit_cast<uint32_t>(norm);
        if (bits != lastNorm_[size_t(i)]) {
            lastNorm_[size_t(i)] = bits;
            lastPlain_[size_t(i)] = clampToSpec(paramSpec(i), p->convertFrom0to1(norm));
        }
        values_[size_t(i)] = lastPlain_[size_t(i)];
    }

    midi_.clear();
    // On-screen playing first, at the start of the block.
    screenFifo_.read(screenFifo_.getNumReady()).forEach([&](int slot) {
        if (midi_.size() == midi_.capacity()) return;
        const auto& b = screenBuffer_[size_t(slot)];
        // Byte 0 is the command (None: a MIDI message of 3 bytes); a command has size 0, its arguments in data.
        MidiEvent e;
        e.command = UiCommand(b[0]);
        e.size = e.command == UiCommand::None ? 3 : 0;
        e.data = {b[1], b[2], b[3]};
        e.screen = true;
        if (e.command == UiCommand::ControllerMidi) {  // a controller's keyboard, as a MIDI input
            e.command = UiCommand::None;
            e.size = 3;
            e.screen = false;
        }
        midi_.push_back(e);
        // The keys of a MIDI input gone: the editor lets them go too (lit keys, notes being recorded).
        if (e.command == UiCommand::KeysOff)
            hostNoteFifo_.write(1).forEach([&](int k) { hostNoteBuffer_[size_t(k)] = {0xB0, 123, 0}; });
    });
    for (const auto m : midi) {
        // MIDI monitor: every message, learned ones included, but the MIDI clock and active sensing, which
        // come many times a second.
        if (m.numBytes > 0 && m.data[0] != 0xF8 && m.data[0] != 0xFE && monitorFifo_.getFreeSpace() > 0) {
            // A SysEx's bytes too, when they find room: its first kSysExKept.
            int kept = 0;
            if (m.data[0] == 0xF0) {
                const int n = std::min(m.numBytes, kSysExKept);
                if (monitorByteFifo_.getFreeSpace() >= n) {
                    kept = n;
                    int at = 0;
                    monitorByteFifo_.write(n).forEach([&](int slot) { monitorBytes_[size_t(slot)] = m.data[at++]; });
                }
            }
            monitorFifo_.write(1).forEach([&](int slot) {
                monitorBuffer_[size_t(slot)] = monitorMessage(m.data, m.numBytes);
                monitorKept_[size_t(slot)] = uint16_t(kept);
            });
        }
        if (m.numBytes <= 0 || m.numBytes > 3) continue;  // SysEx: ignored
        // MIDI learn: a learned CC or note, or one caught for the armed control, goes to the editor. A note off
        // goes on to the engine too (not to the editor's host notes): a note that was sounding when its key was
        // learned is released.
        const int st = m.data[0] & 0xF0;
        const bool claimed = capture_.claim(m.data, m.numBytes);
        if (claimed) {
            learnFifo_.write(1).forEach([&](int slot) {
                auto& out = learnBuffer_[size_t(slot)];
                out = {};
                std::copy(m.data, m.data + m.numBytes, out.begin());
            });
            if (m.numBytes != 3 || !(st == 0x80 || (st == 0x90 && m.data[2] == 0))) continue;
        }
        if (midi_.size() == midi_.capacity()) break;      // no allocation on this thread
        MidiEvent e;
        e.offset = uint32_t(std::clamp(m.samplePosition, 0, std::max(0, n - 1)));
        e.size = uint8_t(m.numBytes);
        std::copy(m.data, m.data + m.numBytes, e.data.begin());
        midi_.push_back(e);
        if (claimed) continue;
        // Note on and off, CC 120 and 123 (all cut), the Record button, the pitch bend and CC 1 (its wheels):
        // also seen by the editor. In the Player view, a note-on neither (review: nothing recorded
        // or lit that is not heard), its release still.
        if (st == 0x90 && e.data[2] > 0 && driver_.playerShown()) continue;
        if (e.size == 3 && (st == 0x80 || st == 0x90 || st == 0xE0 ||
                            (st == 0xB0 && (e.data[1] == 1 || e.data[1] == 120 || e.data[1] == 123)) ||
                            isRecordCc(e.data[0], e.data[1])))
            hostNoteFifo_.write(1).forEach([&](int slot) { hostNoteBuffer_[size_t(slot)] = e.data; });
    }
    midi.clear();
    // The grids' pads played on the MIDI threads, one block late from their time, in time order with the
    // rest (insertion: no allocation here).
    if (gridFifo_.getNumReady() > 0) {
        const double sr = std::max(1.0, getSampleRate()), nowMs = juce::Time::getMillisecondCounterHiRes();
        const double startMs = nowMs - n * 1000.0 / sr;
        gridFifo_.read(gridFifo_.getNumReady()).forEach([&](int slot) {
            if (midi_.size() == midi_.capacity()) return;
            const GridPadEvent& g = gridBuffer_[size_t(slot)];
            MidiEvent e;
            e.offset = uint32_t(std::clamp(int((g.ms - startMs) * sr / 1000.0), 0, std::max(0, n - 1)));
            e.screen = true;
            if (g.kind == 0x200) {  // a drum pad, as the interface's SeqCommand::Pad
                e.command = UiCommand::DrumPad;
                e.data = {g.target, g.velocity, 0};
            } else if (g.kind == 0x300) {  // a pad's pressure on its note
                e.size = 3;
                e.data = {uint8_t(0xA0), g.target, g.velocity};
            } else if (g.kind == 0x400) {  // the channel's
                e.size = 2;
                e.data = {uint8_t(0xD0), g.target, 0};
            } else {
                e.size = 3;
                e.data = {uint8_t(g.velocity ? 0x90 : 0x80), g.target, g.velocity};
            }
            size_t i = midi_.size();
            midi_.push_back(e);
            for (; i > 0 && midi_[i - 1].offset > e.offset; --i) midi_[i] = midi_[i - 1];
            midi_[i] = e;
        });
    }

    // Host transport (Host sync): playing, position in quarter notes, tempo, time signature, start of the bar.
    // Without a position in quarter notes, it is derived from the time in samples at the current tempo.
    ymengine::Engine::HostTransport host;
    if (auto* head = getPlayHead())
        if (const auto pos = head->getPosition()) {
            host.playing = pos->getIsPlaying();
            if (const auto bpm = pos->getBpm(); bpm && *bpm > 0) host.bpm = *bpm;
            if (const auto ppq = pos->getPpqPosition())
                host.ppq = *ppq;
            else if (const auto smp = pos->getTimeInSamples(); smp && getSampleRate() > 0)
                host.ppq = double(*smp) / getSampleRate() * host.bpm / 60.0;
            if (const auto sig = pos->getTimeSignature(); sig && sig->numerator > 0 && sig->denominator > 0) {
                host.sigNum = sig->numerator;
                host.sigDen = sig->denominator;
            }
            if (const auto bar = pos->getPpqPositionOfLastBarStart()) {
                host.hasBar = true;
                host.barPpq = *bar;
            }
        }
    driver_.setHostTransport(host);

    // Output pointers: the stereo main bus, then the mono track and chip buses; a null pointer (bus disabled, or a
    // track output not prepared) is not rendered.
    ymengine::Outputs out;
    out.left = main.getWritePointer(0);
    out.right = main.getWritePointer(1);
    for (int t = 0; t < kTracks; ++t) {
        if ((preparedOutputs_ & (uint64_t(1) << t)) == 0) continue;  // output not prepared: left at zero
        auto bus = getBusBuffer(buffer, false, kTrackBusFirst + t);
        if (bus.getNumChannels() > 0) out.track[size_t(t)] = bus.getWritePointer(0);
    }
    for (int c = 0; c < ymengine::kMaxChips; ++c) {
        auto bus = getBusBuffer(buffer, false, kChipBusFirst + c);
        if (bus.getNumChannels() > 0) out.chip[size_t(c)] = bus.getWritePointer(0);
    }
    // The metronome apart, added after the oscilloscope and the output meters have taken the output. A block
    // longer than announced keeps it in the output, and on the oscilloscope.
    if (size_t(n) <= click_.size()) {
        std::fill(click_.begin(), click_.begin() + n, 0.0f);
        out.click = click_.data();
    }
    driver_.process(values_, midi_, out, uint32_t(n), isNonRealtime(), this);
    // A host that calls process before prepareToPlay (FL Studio's Patcher): silence, and no engine to look at yet.
    if (driver_.prepared())
        engineStatus_.capture(driver_.engine(), values_, out.left, out.right, uint32_t(n), &driver_.playerMeters());
    driver_.finishYm(out, uint32_t(n));  // the Player's Volume and Mute after them
    driver_.renderYmApart(values_, out, uint32_t(n));  // Listen of the subsong box, out of the oscilloscope
    if (out.click)
        for (int i = 0; i < n; ++i) {
            out.left[i] += click_[size_t(i)];
            out.right[i] += click_[size_t(i)];
        }
    // Output of the application (main window): on the main bus only, after the meters and the oscilloscope which
    // show the Master's level; 70 % = 0 dB. Ramped over the block, from the gain of the last one.
    const float target = std::max(0.0f, values_[size_t(paramIndex(Global::Output))]) / 70.0f;
    if (target != 1.0f || outputGain_ != 1.0f) {
        const float step = n > 0 ? (target - outputGain_) / float(n) : 0.0f;
        for (int i = 0; i < n; ++i) {
            const float g = outputGain_ + step * float(i + 1);
            out.left[i] *= g;
            out.right[i] *= g;
        }
        outputGain_ = target;
    }
    // The Soft Clip, last of all (moved here): linear up to −1 dBFS, then a knee towards full scale;
    // in 16 to 64 ch only, and not on a tune of the YM Player (a real machine's sound). The project of 16 to 64 ch the
    // Player plays takes it here too, after the Output (review); the outputs of the tracks as well, as
    // the tanh of the engine did earlier (N1).
    if (driver_.ymPlaying() ? driver_.ymSoftClips() : softClipOn(values_)) {
        ymengine::softLimit(out.left, uint32_t(n));
        ymengine::softLimit(out.right, uint32_t(n));
        if (!driver_.ymPlaying())
            for (float* t : out.track) ymengine::softLimit(t, uint32_t(n));
    }
}

void StymProcessor::pushGridPad(int kind, int target, int velocity, double ms) noexcept {
    const std::lock_guard<std::mutex> g(gridWrite_);
    gridFifo_.write(1).forEach([&](int slot) {
        gridBuffer_[size_t(slot)] = {uint16_t(kind), uint8_t(target & 0x7F), uint8_t(std::clamp(velocity, 0, 127)), ms};
    });
}

// Message thread (single writer): one 4-byte record in screenFifo_, read by the audio thread at the next block; dropped
// if the queue is full.
void StymProcessor::pushScreenMidi(uint8_t status, uint8_t data1, uint8_t data2) noexcept {
    screenFifo_.write(1).forEach([&](int slot) {
        screenBuffer_[size_t(slot)] = {uint8_t(UiCommand::None), status, data1, data2};
    });
}

void StymProcessor::pushSeqCommand(UiCommand command, uint8_t a, uint8_t b, uint8_t c) noexcept {
    screenFifo_.write(1).forEach([&](int slot) { screenBuffer_[size_t(slot)] = {uint8_t(command), a, b, c}; });
}

bool StymProcessor::pushSeqCommandPair(const std::array<uint8_t, 4>& first,
                                       const std::array<uint8_t, 4>& second) noexcept {
    if (screenFifo_.getFreeSpace() < 2) return false;  // single writer: the room cannot shrink before the write
    int k = 0;
    screenFifo_.write(2).forEach([&](int slot) { screenBuffer_[size_t(slot)] = k++ == 0 ? first : second; });
    return true;
}

bool StymProcessor::pushSeqCommands(std::initializer_list<std::array<uint8_t, 4>> commands) noexcept {
    const int n = int(commands.size());
    if (screenFifo_.getFreeSpace() < n) return false;  // single writer: the room cannot shrink before the write
    auto it = commands.begin();
    screenFifo_.write(n).forEach([&](int slot) { screenBuffer_[size_t(slot)] = *it++; });
    return true;
}

// Message thread (single reader) for the pop and drop functions below: one message at a time out of the FIFO the audio
// thread fills.
bool StymProcessor::popHostNote(std::array<uint8_t, 3>& message) noexcept {
    bool got = false;
    hostNoteFifo_.read(1).forEach([&](int slot) {
        message = hostNoteBuffer_[size_t(slot)];
        got = true;
    });
    return got;
}

void StymProcessor::dropHostNotes() noexcept { hostNoteFifo_.read(hostNoteFifo_.getNumReady()).forEach([](int) {}); }

bool StymProcessor::popMonitorMidi(MonitorMessage& message, std::vector<uint8_t>& sysEx) {
    bool got = false;
    int kept = 0;
    monitorFifo_.read(1).forEach([&](int slot) {
        message = monitorBuffer_[size_t(slot)];
        kept = monitorKept_[size_t(slot)];
        got = true;
    });
    sysEx.clear();
    if (kept > 0) {
        sysEx.reserve(size_t(kept));
        monitorByteFifo_.read(kept).forEach([&](int slot) { sysEx.push_back(monitorBytes_[size_t(slot)]); });
    }
    return got;
}

// Message by message with its bytes, so that the bytes of a SysEx written meanwhile stay with their message.
void StymProcessor::dropMonitorMidi() noexcept {
    for (int n = monitorFifo_.getNumReady(); n > 0; --n) {
        int kept = 0;
        monitorFifo_.read(1).forEach([&](int slot) { kept = monitorKept_[size_t(slot)]; });
        if (kept > 0) monitorByteFifo_.read(kept).forEach([](int) {});
    }
}

void StymProcessor::setMidiMap(std::string_view json) {
    const std::lock_guard<std::recursive_mutex> lock(closedLock_);
    globalMap_ = std::string(json);
    rebuildClosedMap();
}

void StymProcessor::setEditorOpen(bool open, std::string_view globalMap) {
    const std::lock_guard<std::recursive_mutex> lock(closedLock_);
    editorOpen_ = open;
    if (!open) setMidiMap(globalMap);
}

// The map in use while the editor is closed: the project's first or the user's first (NonParamState::midiFirst); its
// keys caught (the learned controls never reach the engine, as with the editor open).
void StymProcessor::rebuildClosedMap() {
    readExtras([&](const NonParamState& s) {
        closedProject_ = s.midiMap;
        closedFirst_ = s.midiFirst;
    });
    closedExtras_ = extrasVersion();
    const MidiMap global = parseMidiMap(globalMap_), project = parseMidiMap(closedProject_);
    closedMap_ = closedFirst_ ? mergeMidiMaps(project, global) : mergeMidiMaps(global, project);
    closedFollow_.assign(closedMap_.size(), MidiFollow{});
    closedDecoder_.reset();
    if (!editorOpen_) capture_.set(midiKeys(closedMap_), false);
}

// A learned message with the editor closed: the sliders whose binding knows its host parameter move it, in a gesture
// (the buttons, menus and commands need the editor).
void StymProcessor::applyClosedMidi(const std::array<uint8_t, 3>& m) {
    for (const LearnEvent& e : closedDecoder_.decode(m))
        for (const int i : findAllMidi(closedMap_, e.key, e.channel)) {
            const MidiBinding& b = closedMap_[size_t(i)];
            // Its range finite and not empty, or the parameter would be written a NaN.
            if (!b.range || b.param < 0 || b.param >= kParamCount || !(b.smax > b.smin) ||
                !std::isfinite(b.smax - b.smin))
                continue;
            MidiFollow& f = closedFollow_[size_t(i)];
            auto* p = params_[size_t(b.param)];
            const double cur = std::clamp((p->convertFrom0to1(p->getValue()) - b.smin) / (b.smax - b.smin), 0.0, 1.0);
            std::optional<double> t;
            if (e.step != 0) t = midiRelative(b, f, cur, e.step);
            else if (b.encoder != MidiEncoder::Absolute && e.raw >= 0)
                t = midiRelative(b, f, cur, midiEncoderStep(b.encoder, e.raw));
            else t = midiAbsolute(b, f, cur, e.value);
            if (!t) continue;
            const float want = p->convertTo0to1(float(b.smin + *t * (b.smax - b.smin)));
            if (p->getValue() == want) continue;
            p->beginChangeGesture();
            p->setValueNotifyingHost(want);
            p->endChangeGesture();
            f.landed = std::clamp((p->convertFrom0to1(p->getValue()) - b.smin) / (b.smax - b.smin), 0.0, 1.0);
        }
}

bool StymProcessor::popLearnMidi(std::array<uint8_t, 3>& message) noexcept {
    bool got = false;
    learnFifo_.read(1).forEach([&](int slot) {
        message = learnBuffer_[size_t(slot)];
        got = true;
    });
    return got;
}

void StymProcessor::dropLearnMidi() noexcept { learnFifo_.read(learnFifo_.getNumReady()).forEach([](int) {}); }

// Message thread: a copy of the state under controlLock_ (hundreds of KB; prefer readExtras for one field).
NonParamState StymProcessor::extras() const {
    const std::lock_guard<std::mutex> lock(controlLock_);
    return extras_;
}

void StymProcessor::readExtras(const std::function<void(const NonParamState&)>& read) const {
    const std::lock_guard<std::mutex> lock(controlLock_);
    read(extras_);
}

// Copy, edit, sanitize, then publish a new Snapshot to the audio thread: the audio thread never sees extras_ itself.
void StymProcessor::editExtras(const std::function<void(NonParamState&)>& edit) {
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        // On the heap, as the Snapshot (over 100 KB).
        auto nextPtr = std::make_unique<NonParamState>(extras_);
        NonParamState& next = *nextPtr;
        edit(next);
        sanitize(next);
        if (STYM_SYNTH_APP) next.view = kViewSynth;  // STYM2149 Synth: its one view, saved as such
        // The kit is rebuilt by the audio thread only if it changes (setKit is costly); the samples are given again
        // when their buffer changes (SharedSamples).
        if (next.kit != extras_.kit) ++kitVersion_;  // every field, the releases and the choke included
        extras_ = std::move(next);
        driver_.publish(*makeSnapshot());
    }
    extrasVersion_.fetch_add(1, std::memory_order_acq_rel);
    // The host marks the project as modified (renaming, kit, Digidrum: none of this is a parameter).
    updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
}

bool StymProcessor::followPattern(int idx) {
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        ymseq::Project& p = extras_.seq;
        if (idx < 0 || idx >= ymseq::kPatterns || !p.used[size_t(idx)]) return false;
        p.applied(idx);
    }
    extrasVersion_.fetch_add(1, std::memory_order_acq_rel);
    updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));  // as editExtras
    return true;
}

// Message thread.
bool StymProcessor::armRecorder(int chip) {
    collectTake();  // a take finished but not collected yet would block the arming
    return driver_.armRecorder(chip);
}

// Message thread (timer): a take that the audio thread finished becomes the kept take, and the host is told the project
// changed.
void StymProcessor::collectTake() {
    std::unique_ptr<RegisterTake> t = driver_.takeRecording();
    if (!t || t->empty()) return;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        take_ = std::move(*t);
    }
    updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
}

StymProcessor::TakeInfo StymProcessor::takeInfo() const {
    const std::lock_guard<std::mutex> lock(controlLock_);
    return {uint32_t(take_.frames.size()), take_.frameHz, take_.chip};
}

RegisterTake StymProcessor::recordedTake() const {
    const std::lock_guard<std::mutex> lock(controlLock_);
    return take_;
}

void StymProcessor::clearTake() {
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        if (take_.empty()) return;
        take_ = RegisterTake{};
    }
    updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
}

// Audio thread (Driver::process, for a prototype CC): the JUCE parameter takes the value at once, so that the next
// block reads it back; the host is told later, from the message thread (serviceMessageThread). A full queue drops
// the notification, not the change.
void StymProcessor::parameterChangedByMidi(int index, float plainValue) noexcept {
    auto* p = params_[size_t(index)];
    p->setValue(p->convertTo0to1(plainValue));
    notifyFifo_.write(1).forEach([&](int slot) { notifyBuffer_[size_t(slot)] = index; });
}

// Program list (FactoryPatches.h). setCurrentProgram may come from any host thread: it only records the request, which
// serviceMessageThread applies on the message thread.
int StymProcessor::getNumPrograms() { return programCount(); }

const juce::String StymProcessor::getProgramName(int index) { return str(programName(index)); }

void StymProcessor::setCurrentProgram(int index) {
    if (index < 0 || index >= programCount() || index == program_.load(std::memory_order_acquire)) return;
    program_.store(index, std::memory_order_release);
    pendingProgram_.store(index, std::memory_order_release);
}

// Message thread (serviceMessageThread).
void StymProcessor::applyProgram(int index) {
    // Like a click in the Patches window (libApply): the parameters of the sound in host gestures, the rest in the
    // non-automatable state of the focused track.
    const ParamValues values = currentValues();
    const int t = std::clamp(int(std::lround(values[size_t(paramIndex(Global::FocusTrack))])), 1, kTracks) - 1;
    // Read in place: make_unique of extras() built the copy on the stack anyway, then copied it again.
    PatchChange c;
    readExtras([&](const NonParamState& state) { c = patchChange(programEntry(index), state, t); });
    for (const auto& [i, v] : c.params) {
        auto* p = params_[size_t(i)];
        const float want = p->convertTo0to1(v);
        if (p->getValue() == want) continue;
        p->beginChangeGesture();
        p->setValueNotifyingHost(want);
        p->endChangeGesture();
    }
    editExtras([&](NonParamState& s) {
        s.tracks[size_t(t)] = c.track;
        s.program = uint16_t(index);
    });
}

// Message thread: the editor already loaded the sound; only the program number is recorded and shown.
void StymProcessor::programLoaded(int index) {
    if (index < 0 || index >= programCount()) return;
    pendingProgram_.store(-1, std::memory_order_release);
    program_.store(index, std::memory_order_release);
    editExtras([index](NonParamState& s) { s.program = uint16_t(index); });
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

// Message thread, 30 times a second (ServiceTimer), editor open or not: the host's program request, the host
// notifications of parameters changed by MIDI CCs, Driver::service (builds the engines the audio thread asked for,
// frees what it retired), the recorder's take and the latency.
void StymProcessor::serviceMessageThread() {
    // The window closed by the host: the controllers go on in an editor of the processor's own.
    if (backgroundWanted_) {
        backgroundWanted_ = false;
        if (!getActiveEditor() && !background_ && controllersWanted())
            background_.reset(backgroundEditor ? backgroundEditor() : new StymEditor(*this, true));
    }
    // MIDI learn with the editor closed: the map follows a project loaded since; the learned messages move
    // their parameters.
    if (const std::lock_guard<std::recursive_mutex> lock(closedLock_); !editorOpen_) {
        if (extrasVersion() != closedExtras_) {
            bool same = true;
            readExtras([&](const NonParamState& s) { same = s.midiMap == closedProject_ && s.midiFirst == closedFirst_; });
            closedExtras_ = extrasVersion();
            if (!same) rebuildClosedMap();
        }
        std::array<uint8_t, 3> m{};
        for (int i = 0; i < 256 && popLearnMidi(m); ++i) applyClosedMidi(m);
    }
    // Program chosen by the host.
    if (const int prog = pendingProgram_.exchange(-1, std::memory_order_acq_rel); prog >= 0) applyProgram(prog);
    // Parameters changed by a CC: the host receives them as a user gesture.
    notifyFifo_.read(notifyFifo_.getNumReady()).forEach([&](int slot) {
        auto* p = params_[size_t(notifyBuffer_[size_t(slot)])];
        p->beginChangeGesture();
        p->setValueNotifyingHost(p->getValue());
        p->endChangeGesture();
    });
    // Under controlLock_: service() shares the driver's message-side state (last published snapshot, mailboxes) with
    // publish(), which a host thread can also reach (setStateInformation).
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        driver_.service(currentValues());
    }
    collectTake();
    const int latency = int(driver_.latencySamples());
    if (latency != getLatencySamples()) setLatencySamples(latency);
}

// Message thread: parses the file (allocates) and hands the tune to the driver, which posts it to the audio thread.
std::string StymProcessor::loadYm(std::span<const uint8_t> bytes, std::string fileName) {
    YmTuneLoad r = loadYmTune(bytes, std::move(fileName));
    if (!r.tune) return r.error;
    // The measure of a project played before stops: its loop frame would land on this tune.
    stopMeasure();
    std::shared_ptr<const YmTune> tune = r.tune;
    int subsong = 1;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        driver_.ymLoad(std::move(r.tune));
        subsong = driver_.ymSubsong();
    }
    measureTune(std::move(tune), subsong);  // a length its tags do not give
    return {};
}

bool StymProcessor::queueYm(std::span<const uint8_t> bytes, std::string fileName, int subsong) {
    YmTuneLoad r = loadYmTune(bytes, std::move(fileName));
    if (!r.tune) return false;
    const std::lock_guard<std::mutex> lock(controlLock_);
    // A tune of the STE's DMA sound after one without (or the other way round) changes Computer: loaded as
    // before, not queued.
    if (const std::shared_ptr<const YmTune> now = driver_.ymTune(); !now || now->steDma != r.tune->steDma) return false;
    driver_.ymQueue(std::move(r.tune), std::max(1, subsong));
    return driver_.ymQueued();
}

void StymProcessor::unqueueYm() {
    const std::lock_guard<std::mutex> lock(controlLock_);
    driver_.ymUnqueue();
}

void StymProcessor::syncYm() {
    std::shared_ptr<const YmTune> tune;
    int subsong = 1;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        if (!driver_.ymSync()) return;
        tune = driver_.ymTune();
        subsong = driver_.ymSubsong();
    }
    stopMeasure();
    measureTune(std::move(tune), subsong);  // a length its tags do not give, as loadYm
}

// Message thread: File > Play of a project. The driver builds its OfflineRender and posts it; its length is
// measured on a worker thread.
void StymProcessor::playProject(const ParamValues& values, const NonParamState& extras, bool song, std::string name,
                                PlayerFileTags tags, const ProjectLength* length) {
    auto p = std::make_shared<Driver::PlayerProject>();
    p->values = values;
    p->extras = extras;
    p->song = song;
    p->name = std::move(name);
    p->tags = std::move(tags);
    if (length && length->frames > 0) p->length = *length;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        driver_.ymLoadProject(p);
    }
    measureProject(std::move(p));
}

// Message thread (or the destructor): cancels the length worker and waits for it (it checks the flag between chunks).
void StymProcessor::stopMeasure() {
    measureCancel_.store(true, std::memory_order_relaxed);
    if (measure_.joinable()) measure_.join();  // the render stops within a frame
}

// Starts the length worker for `project` (one at a time). The worker renders a copy at 8 kHz without sound and stores
// the result under lengthLock_; the loop frame goes to the driver through an atomic.
void StymProcessor::measureProject(std::shared_ptr<const Driver::PlayerProject> project) {
    stopMeasure();
    if (project->length) {  // its file's, also when given back to the Player (O1): nothing to measure
        driver_.ymProjectLoopFrame(project->length->loopFrame);
        const std::lock_guard<std::mutex> lock(lengthLock_);
        length_ = *project->length;
        measured_ = std::move(project);
        return;
    }
    driver_.ymProjectLoopFrame(0);  // the last project's, until this one is measured
    measureCancel_.store(false, std::memory_order_relaxed);
    measure_ = std::thread([this, project = std::move(project)] {
        std::optional<ProjectLength> l =
            plugin::measureProject(project->values, project->extras, project->song, measureCancel_);
        if (!l) return;
        driver_.ymProjectLoopFrame(l->loopFrame);  // Loop from loop point resumes there
        const std::lock_guard<std::mutex> lock(lengthLock_);
        measured_ = project;
        length_ = std::move(*l);
    });
}

void StymProcessor::measureTune(std::shared_ptr<const YmTune> tune, int subsong) {
    stopMeasure();
    if (!tune || !tune->measured) return;
    // A length its tags give: whether the routine falls silent at its end, Loop then playing it again from
    // its start; with Loop only, or once it is on (review of 25/12/2026, O2: the 68000 run over the whole title).
    if (tune->frames(subsong) > 0 && tune->measureState(subsong) == TuneMeasure::None) {
        if (!driver_.ymLooping() || !tune->sndh || tune->endChecked(subsong)) return;
        measureCancel_.store(false, std::memory_order_relaxed);
        measure_ = std::thread([this, tune = std::move(tune), subsong] { checkTuneEnd(*tune, subsong, &measureCancel_); });
        return;
    }
    if (tune->frames(subsong) > 0 || tune->measureState(subsong) == TuneMeasure::NoLoop) return;
    measureCancel_.store(false, std::memory_order_relaxed);
    measure_ = std::thread([this, tune = std::move(tune), subsong] { measureTuneLength(*tune, subsong, &measureCancel_); });
}

// Normalize: the loudness worker.
void StymProcessor::stopLoudness() {
    loudCancel_.store(true, std::memory_order_relaxed);
    if (loud_.joinable()) loud_.join();
}

void StymProcessor::measureLoudness() {
    std::shared_ptr<const YmTune> tune;
    std::shared_ptr<const Driver::PlayerProject> project;
    int subsong = 1;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        tune = driver_.ymTune();
        project = driver_.ymProject();
        subsong = driver_.ymSubsong();
    }
    std::shared_ptr<const void> what = tune ? std::shared_ptr<const void>(tune) : std::shared_ptr<const void>(project);
    if (!what) return;
    {
        const std::lock_guard<std::mutex> lock(loudLock_);
        if (loudWhat_ == what && loudSubsong_ == subsong && loudState_ > 0) return;  // being measured, or measured
    }
    stopLoudness();
    const void* const id = what.get();
    {
        const std::lock_guard<std::mutex> lock(loudLock_);
        loudWhat_ = std::move(what);  // held until another title is measured
        loudSubsong_ = subsong;
        loudState_ = 1;
    }
    const ParamValues values = currentValues();
    loudCancel_.store(false, std::memory_order_relaxed);
    loud_ = std::thread([this, tune = std::move(tune), project = std::move(project), subsong, values, id] {
        constexpr double kSeconds = 120;
        const std::optional<Loudness> l =
            tune ? measureTuneLoudness(tune, subsong, values, kSeconds, &loudCancel_)
                 : measureProjectLoudness(project->song ? OfflineRender::Source::Song : OfflineRender::Source::Pattern,
                                          project->values, project->extras, kSeconds, &loudCancel_);
        const std::lock_guard<std::mutex> lock(loudLock_);
        if (loudWhat_.get() != id || loudSubsong_ != subsong) return;
        loudState_ = l ? 2 : 0;
        if (l) loudness_ = *l;
    });
}

int StymProcessor::loudnessOf(Loudness& out) const {
    const void* what = nullptr;
    int subsong = 1;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        const auto tune = driver_.ymTune();
        const auto project = driver_.ymProject();
        what = tune ? static_cast<const void*>(tune.get()) : static_cast<const void*>(project.get());
        subsong = driver_.ymSubsong();
    }
    const std::lock_guard<std::mutex> lock(loudLock_);
    if (!what || loudWhat_.get() != what || loudSubsong_ != subsong) return 0;
    out = loudness_;
    return loudState_;
}

uint32_t StymProcessor::projectFrames(const Driver::PlayerProject* project) const {
    const std::lock_guard<std::mutex> lock(lengthLock_);
    return project && measured_.get() == project ? length_.frames : 0;
}

void StymProcessor::ymApart(bool on) { driver_.ymApart(on); }

// The Information box plays the demo songs in the YM Player: on, what the Player held is remembered; off, it
// is loaded back where it was (tune, subsong, position, loop, speed).
void StymProcessor::ymBorrow(bool on) {
    std::shared_ptr<const Driver::PlayerProject> project;
    if (!on && borrowed_.on) stopMeasure();  // the borrowed file comes back: the measure of the other one stops
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        if (on) {
            if (borrowed_.on) return;
            borrowed_ = {true,
                         driver_.ymTune(),
                         driver_.ymProject(),
                         driver_.ymSubsong(),
                         driver_.ymFramesPlayed(),
                         driver_.ymLooping(),
                         driver_.ymPitchFollows(),
                         driver_.ymSpeedCenti()};
            return;
        }
        if (!borrowed_.on) return;
        const Borrowed b = std::exchange(borrowed_, {});
        driver_.ymClose();
        if (b.tune) {
            driver_.ymLoad(b.tune);
            if (b.tune->subsongs() > 1) driver_.ymSubsong(b.subsong);
            if (b.frame > 0) driver_.ymSeek(b.frame);
        } else if (b.project) {
            driver_.ymLoadProject(b.project);  // from its start
            project = b.project;
        }
        driver_.ymLoop(b.loop);
        driver_.ymSpeedCenti(b.speedCenti, b.follows);
    }
    if (project) measureProject(std::move(project));
}

void StymProcessor::ymPlay(bool on) {
    const std::lock_guard<std::mutex> lock(controlLock_);
    driver_.ymPlay(on);
}

void StymProcessor::ymRewind() {
    const std::lock_guard<std::mutex> lock(controlLock_);
    driver_.ymRewind();
}

void StymProcessor::ymSubsong(int subsong) {
    std::shared_ptr<const YmTune> tune;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        driver_.ymSubsong(subsong);
        tune = driver_.ymTune();
        subsong = driver_.ymSubsong();
    }
    if (tune) measureTune(std::move(tune), subsong);
}

void StymProcessor::ymClose() {
    stopMeasure();  // no loop frame of the closed project afterwards
    const std::lock_guard<std::mutex> lock(controlLock_);
    driver_.ymClose();
}

void StymProcessor::ymLoop(bool on) {
    const bool was = driver_.ymLooping();
    driver_.ymLoop(on);  // an atomic flag
    if (!on || was) return;
    // Loop turned on: whether the routine of the SNDH playing falls silent at its end, if not known yet (O2).
    std::shared_ptr<const YmTune> tune;
    int subsong = 1;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        tune = driver_.ymTune();
        subsong = driver_.ymSubsong();
    }
    if (tune && tune->sndh && tune->frames(subsong) > 0 && tune->measureState(subsong) == TuneMeasure::None &&
        !tune->endChecked(subsong))
        measureTune(std::move(tune), subsong);
}

void StymProcessor::ymSpeedCenti(int centi, bool follows) {
    const std::lock_guard<std::mutex> lock(controlLock_);
    driver_.ymSpeedCenti(centi, follows);
}

void StymProcessor::ymCrossfade(double seconds) {
    const std::lock_guard<std::mutex> lock(controlLock_);
    driver_.ymCrossfade(seconds);
}

void StymProcessor::ymSkip(int d) {
    // The position counted from the start of the Song once its length is known.
    std::vector<uint32_t> starts;
    {
        const std::lock_guard<std::mutex> lock(lengthLock_);
        if (measured_ && measured_ == driver_.ymProject()) starts = length_.starts;
    }
    const std::lock_guard<std::mutex> lock(controlLock_);
    driver_.ymSkip(d, starts);
}

void StymProcessor::ymSeek(uint32_t frame) {
    // A project played as a Song (Indus, 24/12/2026 09:01): from the mark of the second asked, once its length
    // is measured; a tune, at its frame.
    std::optional<ProjectLength::Mark> mark;
    {
        const std::lock_guard<std::mutex> lock(lengthLock_);
        if (measured_ && measured_ == driver_.ymProject() && !length_.marks.empty()) {
            const size_t k = std::min<size_t>(frame / 50, length_.marks.size() - 1);
            if (length_.marks[k].entry >= 0) mark = length_.marks[k];
            frame = uint32_t(k * 50);
        }
    }
    const std::lock_guard<std::mutex> lock(controlLock_);
    if (mark) driver_.ymLocate(frame, mark->entry, mark->step, mark->pass);
    else driver_.ymSeek(frame);
}

// Message thread: a job (run later on the export worker) that renders what the YM Player holds, with copies of
// everything it needs, so that the job never touches the processor.
pluginui::Host::YmExportJob StymProcessor::ymExportJob() {
    const ParamValues values = driver_.playerValues(currentValues());  // the Player view's Computer
    std::shared_ptr<const YmTune> tune;
    std::shared_ptr<const Driver::PlayerProject> project;
    int subsong = 1;
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        tune = driver_.ymTune();
        project = driver_.ymProject();
        subsong = driver_.ymSubsong();
    }
    if (tune)
        return [tune, subsong, values](const PlayerExportSettings& s, ymio::ByteSink& sink,
                                       const std::atomic<bool>& cancel) {
            return exportTune(tune, subsong, values, s, sink, &cancel);
        };
    if (project)
        return [project](const PlayerExportSettings& s, ymio::ByteSink& sink, const std::atomic<bool>& cancel) {
            return exportProject(project->song ? OfflineRender::Source::Song : OfflineRender::Source::Pattern,
                                 project->values, project->extras, s, project->tags, sink, &cancel);
        };
    return {};
}

// The background editor closed first, so that the preferences it changed with the window closed are written
// before the new editor reads them (B3 of the review of 13/12/2026).
juce::AudioProcessorEditor* StymProcessor::createEditor() {
    stopBackground();
    return new StymEditor(*this);
}

// A window's editor takes the controllers back: the one of the background closed first (its ports).
void StymProcessor::stopBackground() {
    backgroundWanted_ = false;
    if (!background_) return;
    backgroundSkip_ = true;
    background_.reset();
    backgroundSkip_ = false;
}

void StymProcessor::editorClosed(bool background) {
    if (background || backgroundSkip_ || wrapperType == wrapperType_Standalone) return;
    backgroundWanted_ = true;  // made by the service timer, out of the closing editor's destructor
}

// A controller chosen, and kept on with the window closed (Settings > Controllers).
bool StymProcessor::controllersWanted() const {
    if (backgroundEditor) return true;  // tests
    const auto prefs = StymEditor::userPreferences();
    if (!prefs || prefs->getValue("ctrlClosed", "1") != "1") return false;
    const juce::String surface = prefs->getValue("surfacePort", "");
    return prefs->getValue("gridPort", "").isNotEmpty() || prefs->getValue("ctrlPorts", "").isNotEmpty() ||
           (surface.isNotEmpty() && surface != "-");
}

// Host state: the binary blob of plugincore/State.h (parameters by ID, non-automatable state, recorder take).
void StymProcessor::getStateInformation(juce::MemoryBlock& dest) {
    // On the heap: over 100 KB, too much for the stack of a host thread.
    auto state = std::make_unique<PluginState>();
    state->values = currentValues();
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        state->extras = extras_;
        state->take = take_;
    }
    const std::vector<uint8_t> bytes = encodeState(*state);
    dest.replaceAll(bytes.data(), bytes.size());
}

// Message or host thread: replaces the whole non-automatable state and publishes it; every version is bumped so that
// the audio thread rebuilds everything.
void StymProcessor::applyExtras(const NonParamState& extras, const RegisterTake* take, bool hasSequencer) {
    {
        const std::lock_guard<std::mutex> lock(controlLock_);
        extras_ = extras;
        sanitize(extras_);
        if (STYM_SYNTH_APP) extras_.view = kViewSynth;  // STYM2149 Synth has only the Synth view
        if (take) take_ = *take;
        // State from before the sequencer: default sequencer settings for this format.
        if (!hasSequencer) extras_.global.seqClock = defaultSeqClock();
        // Every version moves: the audio thread rebuilds the kit and the pattern from the new state (its samples are
        // new buffers, given again).
        ++kitVersion_;
        ++patternSerial_;  // the engine takes the state's current pattern again
        driver_.publish(*makeSnapshot());
    }
    extrasVersion_.fetch_add(1, std::memory_order_acq_rel);
}

// Message thread (File > Load): the parameters through host gestures (undoable in the host), then the state.
void StymProcessor::loadProject(const ParamValues& values, const NonParamState& extras) {
    for (int i = 0; i < kParamCount; ++i) {
        auto* p = params_[size_t(i)];
        const float want = p->convertTo0to1(clampToSpec(paramSpec(i), values[size_t(i)]));
        if (p->getValue() == want) continue;
        p->beginChangeGesture();
        p->setValueNotifyingHost(want);
        p->endChangeGesture();
    }
    applyExtras(extras, nullptr, true);
    // The host marks the project as modified (the non-automatable state changed).
    updateHostDisplay(ChangeDetails{}.withNonParameterStateChanged(true));
}

// Any host thread (project load, undo of some hosts).
void StymProcessor::setStateInformation(const void* data, int size) {
    if (data == nullptr || size <= 0) return;
    // On the heap: over 200 KB, too much for the stack of some hosts' threads.
    const std::unique_ptr<DecodeResult> decoded = decodeStateOnHeap({static_cast<const uint8_t*>(data), size_t(size)});
    applyState(*decoded);
}

void StymProcessor::applyState(const DecodeResult& r) {
    // Unreadable or newer state, or a pattern, Song or kit file: the current state is kept.
    if (!r.ok || r.kind != StateKind::State) return;
    stateLoads_.fetch_add(1, std::memory_order_acq_rel);  // the editor's Cancel snapshots are for another project
    for (int i = 0; i < kParamCount; ++i) {
        auto* p = params_[size_t(i)];
        p->setValueNotifyingHost(p->convertTo0to1(r.state.values[size_t(i)]));
    }
    applyExtras(r.state.extras, &r.state.take, r.hasSequencer);
    // Program kept with the state; one the host asked for before reading the state is dropped.
    pendingProgram_.store(-1, std::memory_order_release);
    program_.store(std::clamp(int(r.state.extras.program), 0, programCount() - 1), std::memory_order_release);
    // CLAP: values changed by a state read back are announced by a rescan (CLAP_PARAM_RESCAN_VALUES), which
    // clap-juce-extensions sends for programChanged. The other formats follow setValueNotifyingHost; a programChanged
    // would wrongly announce a preset there (AU). Outside the lock: the host can call back into the plugin.
    if (is_clap) updateHostDisplay(ChangeDetails().withProgramChanged(true));
}

}  // namespace stym::plugin

// The factory JUCE calls to create the plugin (every format and the standalone application). Any host thread.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    auto* p = new stym::plugin::StymProcessor();
    // MIDI learn map from the user's preferences, or from the settings of this copy of the standalone application:
    // applied from creation, with the editor closed. The tests create the processor without it.
    const juce::PropertySet* copy = stym::plugin::standaloneSettings();
    const juce::String map = copy != nullptr ? copy->getValue("midiMap")
                                             : stym::plugin::StymEditor::userPreferences()->getValue("midiMap");
    p->setMidiMap(map.toStdString());
    // Settings > YM mixing, a preference of the user: Hatari's model or the measured table.
    stym::plugin::setYmMixing(stym::plugin::StymEditor::userPreferences()->getValue("ymMixing") == "model" ? 1 : 0);
    return p;
}
