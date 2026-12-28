// STYM2149 — plugincore: from the plugin parameters to the engine settings
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of Mapping.h: the parameter values turned into engine settings (GlobalParams, TrackParams, TrackMix,
// ConfigKey, EngineConfig) and the helpers about modes, machines, clocks and tracks. Most functions are noexcept and
// called on the audio thread by the Driver.
#include "plugincore/Mapping.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace stym::plugin {

using namespace ymengine;

VoiceMode voiceMode(const ParamValues& v) noexcept {
    const int m = intValue(v, Global::VoiceMode);
    return m >= 0 && m < kVoiceModeCount ? VoiceMode(m) : VoiceMode::Studio16;
}

int chipCount(VoiceMode mode) noexcept { return chipsOf(mode); }

std::string voiceModeName(VoiceMode mode) {
    switch (mode) {
    case VoiceMode::Studio16: return "16 ch";
    case VoiceMode::Studio32: return "32 ch";
    case VoiceMode::Studio48: return "48 ch";
    case VoiceMode::Studio64: return "64 ch";
    case VoiceMode::Authentic3: return "Authentic 3ch";
    default: return "Multi-PSG " + std::to_string(chipsOf(mode));
    }
}

MidiRouting midiRouting(const ParamValues& v) noexcept {
    switch (intValue(v, Global::MidiRouting)) {
    case 1: return MidiRouting::Layer;
    case 2: return MidiRouting::PerChannel;
    default: return MidiRouting::Omni;
    }
}

int drumPadChannel(const ParamValues& v) noexcept {
    if (value(v, Global::Mpe) >= 0.5f && studioMode(voiceMode(v))) return 0;  // MPE: every channel a note
    return std::clamp(intValue(v, Global::DrumPads), 0, 16);
}

int drumPadOf(const ParamValues& v, int channel, int note) noexcept {
    const int pad = note - kDrumPadFirstNote;
    return drumPadChannel(v) == channel + 1 && pad >= 0 && pad < ymengine::kDrumPads ? pad : -1;
}

int curved(Curve c, int value) noexcept {
    const double x = std::clamp(value, 0, 127) / 127.0;
    double y = x;
    switch (c) {
    case Curve::Soft: y = std::sqrt(x); break;
    case Curve::Hard: y = x * x; break;
    case Curve::SCurve: y = x * x * (3 - 2 * x); break;
    case Curve::Linear: break;
    }
    return int(std::lround(y * 127));
}

int curvedVelocity(const ParamValues& v, int velocity) noexcept {
    if (velocity <= 0) return 0;  // a note-off stays one
    return std::max(1, curved(Curve(std::clamp(intValue(v, Global::VelocityCurve), 0, 3)), velocity));
}

int curvedPressure(const ParamValues& v, int pressure) noexcept {
    return curved(Curve(std::clamp(intValue(v, Global::AftertouchCurve), 0, 3)), pressure);
}

int steMachine(const ParamValues& v) noexcept {
    const VoiceMode mode = voiceMode(v);
    int mask = 0;
    for (int k = 0; k < std::max(1, ymengine::chipsOf(mode)); ++k)
        if (intValue(v, machineParam(k, MachineField::Computer)) > 0) mask |= 1 << k;
    // Sample Mix: chip 1's eight sample tracks (ymengine::kSteMix), in 3 channels; to the DMA, an STE only.
    if (ymengine::steMixFits(mode)) {  // (from 15 PSGs on, no room for its eight tracks)
        const SampleMix sm = sampleMix(v);
        if (sm == SampleMix::Ym || (sm == SampleMix::Dma && (mask & 1))) mask |= ymengine::kSteMix;
    }
    return int(ymengine::steMaskOf(mode, mask)) | (mask & ymengine::kSteMix);  // each PSG its own machine
}

SampleMix sampleMix(const ParamValues& v) noexcept {
    return SampleMix(std::clamp(intValue(v, Global::SampleMix), 0, 2));
}

int steCount(const ParamValues& v) noexcept {
    return ymengine::popCount(unsigned(steMachine(v) & ~ymengine::kSteMix));
}

bool dmaTrack(VoiceMode mode, int ste, int track) noexcept {
    // Each chip has four tracks (its three channels and its Digidrum track), each STE eight DMA tracks after them.
    return ymengine::trackRole(mode, ste, track).dma();
}

int dmaTrackCount(VoiceMode mode, int ste) noexcept { return ymengine::dmaTracksOf(mode, ste); }

int trackCount(VoiceMode mode, int ste) noexcept {
    return chipCount(mode) == 0 ? studioTracks(mode) : ymengine::authenticTracks(mode, ste);
}

std::string authenticTrackName(VoiceMode mode, int ste, int track, bool full) {
    const int chips = chipsOf(mode);
    const ymengine::TrackRole r = ymengine::trackRole(mode, ste, track);
    if (r.chip < 0) return {};
    const std::string k = chips > 1 ? std::to_string(r.chip + 1) : std::string();
    if (r.dma() && !(ste & ymengine::kSteMix)) {
        // One DMA track per STE: DMA, or DMA2 for the STE of chip 2, like the other tracks of the chip.
        return full ? (k.empty() ? std::string("DMA track (STE)") : "DMA track " + k + " (STE)") : "DMA" + k;
    }
    if (r.dma()) {
        // DMA Mix, eight DMA tracks: the PSG's number only when several STE have DMA tracks, one STE naming
        // them DMA1 to DMA8 (Indus, 09/11/2026 02:32).
        const bool several = ymengine::steCountOf(mode, ste) > 1;
        const std::string n = std::to_string(r.dmaRank() + 1) + (several ? "-" + k : std::string());
        return full ? "DMA track " + n + " (STE)" : "DMA" + n;
    }
    static constexpr std::array<const char*, 4> kShort = {"A", "B", "C", "Digi"};
    static constexpr std::array<const char*, 4> kLong = {"Voice A", "Voice B", "Voice C", "Digidrum"};
    if (!full) return kShort[size_t(r.slot)] + k;
    return std::string(kLong[size_t(r.slot)]) + (r.digi() && !k.empty() ? " " : "") + k;
}

int trackCount(const ParamValues& v) noexcept { return trackCount(voiceMode(v), steMachine(v)); }

namespace {
// Imposed role of a track in 3 channels, or -1.
int fixedRole(VoiceMode mode, int ste, int track) noexcept {
    const int chips = chipCount(mode);
    if (chips == 0) return -1;
    // The fourth track of each chip (tracks 4 and 8, 1-based, without STE) is its Digidrum track.
    const ymengine::TrackRole r = ymengine::trackRole(mode, ste, track);
    if (r.digi()) return int(Generator::Digidrum);
    if (r.dma()) return int(Generator::Dma);
    return -1;
}
}  // namespace

bool generatorAllowed(VoiceMode mode, int ste, int track, Generator g) noexcept {
    const int role = fixedRole(mode, ste, track);
    if (role >= 0) return int(g) == role;
    // A track without a role: in 3 channels, a hardware channel, which plays neither DMA nor Digidrum; in 16
    // channels, any type, DMA with the STE machine only.
    if (g == Generator::Dma) return ste > 0 && chipCount(mode) == 0;
    return chipCount(mode) == 0 || g != Generator::Digidrum;
}

Generator effectiveGenerator(const ParamValues& v, int track) noexcept {
    const Generator g = Generator(std::clamp(intValue(v, track, Track::Generator), 0, kGenerators - 1));
    const VoiceMode mode = voiceMode(v);
    const int ste = steMachine(v);
    if (generatorAllowed(mode, ste, track, g)) return g;
    const int role = fixedRole(mode, ste, track);
    return role >= 0 ? Generator(role) : Generator::Chip;
}

std::vector<int> dmaOnlyTracks(const ParamValues& v) {
    const VoiceMode mode = voiceMode(v);
    const int ste = steMachine(v);
    std::vector<int> tracks;
    bool any = false;
    for (int t = 0; t < trackCount(v); ++t) {
        const bool on = value(v, t, Track::On) >= 0.5f;
        if (on && effectiveGenerator(v, t) != Generator::Dma) return {};
        any |= on;
        // The eight DMA tracks of the 3-channel modes all, the others switched on.
        if (on || dmaTrack(mode, ste, t)) tracks.push_back(t);
    }
    if (!any) return {};
    return tracks;
}

int trackGate(const ParamValues& v, int track) noexcept {
    return value(v, Global::GateAll) >= 0.5f ? intValue(v, Global::Gate) : intValue(v, track, Track::Gate);
}

SeqClock seqClockOf(const ParamValues& v, SeqClock base) noexcept {
    return intValue(v, Global::ArpClock) == 1 ? SeqClock::Midi : base;
}

bool softClipOn(const ParamValues& v) noexcept {
    return value(v, Global::SoftClip) >= 0.5f && studioMode(voiceMode(v));
}

GlobalParams toGlobal(const ParamValues& v, const GlobalParams& base) noexcept {
    GlobalParams g = base;
    g.mode = voiceMode(v);
    g.master = double(value(v, Global::Master)) / 100.0;
    // Linked, or in Mono: Master on both sides.
    g.masterMono = value(v, Global::MasterMono) >= 0.5f;
    // The ST of the 3-channel modes has no Mono (its outputs stereo only through the YM's stereo).
    if (!ymengine::studioMode(g.mode) && ymengine::chipsOf(g.mode) == 1 && (steMachine(v) & ~ymengine::kSteMix) == 0)
        g.masterMono = false;
    const bool linked = value(v, Global::MasterLink) >= 0.5f || g.masterMono;
    g.master2 = linked ? g.master : double(value(v, Global::Master2)) / 100.0;  // second Master, Link
    g.masterPan = std::clamp(double(value(v, Global::MasterPan)) / 100.0, -1.0, 1.0);
    // The YM voices in stereo: the 3-channel modes, each PSG of the mode its own.
    for (int k = 0; k < ymengine::kMaxChips; ++k)
        if (ymengine::studioMode(g.mode) || k >= ymengine::chipsOf(g.mode)) g.ymStereo[size_t(k)] = 0;
    // The PSG strips of Multi-PSG: level, mute, and the solo of one or more PSG.
    {
        const int nc = ymengine::chipsOf(g.mode);
        bool anySolo = false;
        for (int k = 0; k < nc && nc > 1; ++k) anySolo = anySolo || value(v, psgParam(k, PsgField::Solo)) >= 0.5f;
        const unsigned steMask = unsigned(steMachine(v));
        for (int k = 0; k < ymengine::kMaxChips; ++k) {
            float gain = 1.0f, right = 1.0f;
            if (nc > 1 && k < nc) {
                const bool heard = value(v, psgParam(k, PsgField::Mute)) < 0.5f &&
                                   (!anySolo || value(v, psgParam(k, PsgField::Solo)) >= 0.5f);
                const auto level = [&](PsgField f) { return std::clamp(value(v, psgParam(k, f)), 0.0f, 100.0f) / 100.0f; };
                gain = right = heard ? level(PsgField::Level) : 0.0f;
                // An STE, or a PSG whose YM voices are in stereo: its right side and the balance, as the
                // Master's; an ST is mono otherwise.
                if (heard && (((steMask >> k) & 1u) != 0 || g.ymStereo[size_t(k)] != 0)) {
                    if (value(v, psgParam(k, PsgField::Link)) < 0.5f) right = level(PsgField::Level2);
                    const float pan = std::clamp(value(v, psgParam(k, PsgField::Pan)) / 100.0f, -1.0f, 1.0f);
                    if (pan > 0) gain *= 1 - pan;
                    if (pan < 0) right *= 1 + pan;
                }
                // The side of the stereo Master it goes to (Indus, 15/11/2026 22:35): both, left or right.
                switch (intValue(v, psgParam(k, PsgField::Out))) {
                case 1: right = 0.0f; break;
                case 2: gain = 0.0f; break;
                default: break;
                }
            }
            g.chipGain[size_t(k)] = gain;
            g.chipGainR[size_t(k)] = right;
        }
    }
    g.softClip = value(v, Global::SoftClip) >= 0.5f;
    g.vblHz = vblHz(v);
    g.vblMilliHz = vblMilliHz(v);  // exact ST VBL rates, 59.96 and 71.2 Hz
    // Focus Track counts from 1 like the interface; the engine counts tracks from 0.
    g.focusTrack = std::clamp(intValue(v, Global::FocusTrack), 1, kTracks) - 1;
    g.layer = midiRouting(v) == MidiRouting::Layer;
    g.timer = intValue(v, Global::Timer) == 1 ? TimerMode::Free : TimerMode::Mfp;
    switch (intValue(v, Global::Velocity)) {
    case 1: g.velocity = VelocityMode::Volume; break;
    case 2: g.velocity = VelocityMode::Off; break;
    default: g.velocity = VelocityMode::Accent; break;
    }
    // MIDI ext: the MIDI clock; Internal: the Rate of the arpeggio, or the tempo with Arp Sync.
    g.arpClock = intValue(v, Global::ArpClock) == 1 ? ArpClock::MidiClock
                 : intValue(v, Global::ArpSync) == 1 ? ArpClock::Tempo
                                                     : ArpClock::Hz;
    g.seqClock = seqClockOf(v, base.seqClock);
    // g.arpDivision: a setting of the state, kept from base.
    g.tempo = double(value(v, Global::FreeTempo));
    g.swing = double(value(v, Global::Swing));
    g.ste = steMachine(v);
    // Sample Mix to the YM: the ST trackers' replay at its main volume, unless the state sets one.
    if (ymengine::steMix(g.ste) && sampleMix(v) == SampleMix::Ym && g.ymMix == 0)
        g.ymMix = ymengine::kYmMixVolumeDefault;
    // Audio delay.
    ymengine::DelayParams& d = g.delay;
    d.on = value(v, Global::DelayOn) >= 0.5f;
    d.sync = intValue(v, Global::DelaySync) == 1;
    d.division = uint8_t(std::clamp(intValue(v, Global::DelayDivision), 0, ymengine::kDelayDivisions - 1));
    d.timeMs = double(value(v, Global::DelayTime));
    d.feedback = double(value(v, Global::DelayFeedback)) / 100.0;
    d.hiCutHz = double(value(v, Global::DelayHiCut));
    d.level = double(value(v, Global::DelayLevel)) / 100.0;
    d.pingPong = value(v, Global::DelayPingPong) >= 0.5f;
    g.a4Hz = double(value(v, Global::A4Hz));  // tuning of A4, 400-480 Hz
    // Master effects.
    ymengine::MasterFxParams& fx = g.fx;
    fx.filter = ymengine::FilterType(std::clamp(intValue(v, Global::FxFilter), 0, ymengine::kFilterTypes - 1));
    fx.cutoffHz = double(value(v, Global::FxCutoff));
    fx.resonance = double(value(v, Global::FxResonance)) / 100.0;
    fx.phaser = value(v, Global::FxPhaser) >= 0.5f;
    fx.phaserRate = double(value(v, Global::FxPhaserRate));
    fx.phaserDepth = double(value(v, Global::FxPhaserDepth)) / 100.0;
    fx.phaserFeedback = double(value(v, Global::FxPhaserFeedback)) / 100.0;
    fx.phaserMix = double(value(v, Global::FxPhaserMix)) / 100.0;
    fx.flanger = value(v, Global::FxFlanger) >= 0.5f;
    fx.flangerRate = double(value(v, Global::FxFlangerRate));
    fx.flangerDepth = double(value(v, Global::FxFlangerDepth)) / 100.0;
    fx.flangerFeedback = double(value(v, Global::FxFlangerFeedback)) / 100.0;
    fx.flangerMix = double(value(v, Global::FxFlangerMix)) / 100.0;
    fx.tape = value(v, Global::FxTape) >= 0.5f;
    fx.drive = double(value(v, Global::FxDrive)) / 100.0;
    fx.wow = double(value(v, Global::FxWow)) / 100.0;
    fx.chorus = value(v, Global::FxChorus) >= 0.5f;
    fx.chorusMode = ymengine::ChorusMode(std::clamp(intValue(v, Global::FxChorusMode), 0, ymengine::kChorusModes - 1));
    fx.chorusRate = double(value(v, Global::FxChorusRate));
    fx.chorusDepth = double(value(v, Global::FxChorusDepth)) / 100.0;
    fx.chorusMix = double(value(v, Global::FxChorusMix)) / 100.0;
    fx.reverb = value(v, Global::FxReverb) >= 0.5f;
    fx.reverbSize = double(value(v, Global::FxReverbSize)) / 100.0;
    fx.reverbDamp = double(value(v, Global::FxReverbDamp)) / 100.0;
    fx.reverbMix = double(value(v, Global::FxReverbMix)) / 100.0;
    fx.comp = value(v, Global::FxComp) >= 0.5f;
    fx.thresholdDb = double(value(v, Global::FxThreshold));
    fx.ratio = double(value(v, Global::FxRatio));
    fx.attackMs = double(value(v, Global::FxAttack));
    fx.releaseMs = double(value(v, Global::FxRelease));
    fx.makeupDb = double(value(v, Global::FxMakeup));
    // Sync.
    const auto div = [&v](Global id) {
        return uint8_t(std::clamp(intValue(v, id), 0, ymengine::kLfoDivisions - 1));
    };
    fx.phaserSync = value(v, Global::FxPhaserSync) >= 0.5f;
    fx.phaserDiv = div(Global::FxPhaserDiv);
    fx.flangerSync = value(v, Global::FxFlangerSync) >= 0.5f;
    fx.flangerDiv = div(Global::FxFlangerDiv);
    fx.chorusSync = value(v, Global::FxChorusSync) >= 0.5f;
    fx.chorusDiv = div(Global::FxChorusDiv);
    // Drive.
    fx.driveType = ymengine::DriveType(std::clamp(intValue(v, Global::FxDist), 0, ymengine::kDriveTypes - 1));
    fx.driveAmount = double(value(v, Global::FxDistDrive)) / 100.0;
    fx.driveTone = double(value(v, Global::FxDistTone)) / 100.0;
    fx.driveMix = double(value(v, Global::FxDistMix)) / 100.0;
    // The chain: the effects in the order of the places (nine), the Mix of the Compressor, the
    // Bypass.
    fx.compMix = double(value(v, Global::FxCompMix)) / 100.0;
    fx.bypass = value(v, Global::FxBypass) >= 0.5f;
    std::array<uint8_t, kFxChainMaster.size()> places{};
    for (int k = 0; k < kFxChainPlaces; ++k)
        places[size_t(k)] =
            kFxChainMaster[size_t(std::clamp(intValue(v, Global(int(Global::FxChain1) + k)), 0, kFxChainPlaces - 1))];
    fx.order = masterChainOrder(places);
    // Master FX additions.
    ymengine::MasterStripParams& st = g.strip;
    st.eq = value(v, Global::MEq) >= 0.5f;
    st.lowCut = value(v, Global::MEqLowCut) >= 0.5f;
    st.lowCutHz = double(value(v, Global::MEqLowCutHz));
    st.lowHz = double(value(v, Global::MEqLowHz));
    st.lowDb = double(value(v, Global::MEqLowGain));
    st.mid1Hz = double(value(v, Global::MEqMid1Hz));
    st.mid1Db = double(value(v, Global::MEqMid1Gain));
    st.mid1Q = double(value(v, Global::MEqMid1Q));
    st.mid2Hz = double(value(v, Global::MEqMid2Hz));
    st.mid2Db = double(value(v, Global::MEqMid2Gain));
    st.mid2Q = double(value(v, Global::MEqMid2Q));
    st.highHz = double(value(v, Global::MEqHighHz));
    st.highDb = double(value(v, Global::MEqHighGain));
    st.multi = value(v, Global::MMulti) >= 0.5f;
    st.multiLowHz = double(value(v, Global::MMultiLow));
    st.multiHighHz = double(value(v, Global::MMultiHigh));
    st.bandThr[0] = double(value(v, Global::MBand1Thr));
    st.bandRatio[0] = double(value(v, Global::MBand1Ratio));
    st.bandGain[0] = double(value(v, Global::MBand1Gain));
    st.bandThr[1] = double(value(v, Global::MBand2Thr));
    st.bandRatio[1] = double(value(v, Global::MBand2Ratio));
    st.bandGain[1] = double(value(v, Global::MBand2Gain));
    st.bandThr[2] = double(value(v, Global::MBand3Thr));
    st.bandRatio[2] = double(value(v, Global::MBand3Ratio));
    st.bandGain[2] = double(value(v, Global::MBand3Gain));
    st.multiAttackMs = double(value(v, Global::MMultiAttack));
    st.multiReleaseMs = double(value(v, Global::MMultiRelease));
    st.width = value(v, Global::MWidth) >= 0.5f;
    st.widthAmount = double(value(v, Global::MWidthAmount)) / 100.0;
    st.monoBass = value(v, Global::MMonoBass) >= 0.5f;
    st.monoBassHz = double(value(v, Global::MMonoBassHz));
    st.limiter = value(v, Global::MLimiter) >= 0.5f;
    st.ceilingDb = double(value(v, Global::MLimitCeiling));
    st.lookMs = double(value(v, Global::MLimitLook));
    st.limitReleaseMs = double(value(v, Global::MLimitRelease));
    st.returnDb = double(value(v, Global::ReturnLevel));
    st.returnLowHz = double(value(v, Global::ReturnLowCut));
    st.returnHighHz = double(value(v, Global::ReturnHighCut));
    st.preDelayMs = double(value(v, Global::ReverbPreDelay));
    st.duckDb = double(value(v, Global::DuckDepth));
    st.duckReleaseMs = double(value(v, Global::DuckRelease));
    st.reverbB = value(v, Global::ReverbB) >= 0.5f;
    st.reverbBSize = double(value(v, Global::ReverbBSize)) / 100.0;
    st.reverbBDamp = double(value(v, Global::ReverbBDamp)) / 100.0;
    st.reverbBMix = double(value(v, Global::ReverbBMix)) / 100.0;
    st.reverbBPreMs = double(value(v, Global::ReverbBPre));
    st.compare = value(v, Global::FxCompare) >= 0.5f;
    // MIDI expression.
    g.bendTarget = BendTarget(std::clamp(intValue(v, Global::BendTarget), 0, 2));
    g.bendRange = double(value(v, Global::BendRange));
    g.wheelTarget = ExpressTarget(std::clamp(intValue(v, Global::WheelTarget), 0, 4));
    g.aftertouch = ExpressTarget(std::clamp(intValue(v, Global::Aftertouch), 0, 4));
    g.mpeSlide = SlideTarget(std::clamp(intValue(v, Global::MpeSlide), 0, 3));
    g.expressCents = double(value(v, Global::WheelDepth));
    return g;
}

TrackMix toMix(const ParamValues& v, int t) noexcept {
    TrackMix m;
    m.enabled = value(v, t, Track::On) >= 0.5f;
    m.level = double(value(v, t, Track::Level)) / 100.0;
    m.pan = double(value(v, t, Track::Pan)) / 100.0;
    m.mute = value(v, t, Track::Mute) >= 0.5f;
    m.solo = value(v, t, Track::Solo) >= 0.5f;
    m.send = double(value(v, t, Track::Send)) / 100.0;
    m.link = value(v, t, Track::Link) >= 0.5f;  // the right side of a stereo DMA sample
    m.levelR = double(value(v, t, Track::LevelR)) / 100.0;
    m.muteR = value(v, t, Track::MuteR) >= 0.5f;
    m.soloR = value(v, t, Track::SoloR) >= 0.5f;
    m.mono = value(v, t, Track::Mono) >= 0.5f;  // Mixer's Mono button
    m.sendPre = value(v, t, Track::SendPre) >= 0.5f;  // Send before the fader
    m.sendB = double(value(v, t, Track::SendB)) / 100.0;  // second send, Master FX
    return m;
}

TrackParams toTrack(const ParamValues& v, int t, const TrackParams& base) noexcept {
    TrackParams p = base;
    TrackPatch& s = p.patch;
    s.toneOn = value(v, t, Track::Tone) >= 0.5f;
    s.noiseOn = value(v, t, Track::Noise) >= 0.5f;
    s.mono = intValue(v, t, Track::Voicing) == 1;
    s.noisePeriod = uint8_t(std::clamp(intValue(v, t, Track::NoisePeriod), 1, 31));
    s.envelopeVolume = intValue(v, t, Track::VolMode) == 1;
    s.volume = uint8_t(std::clamp(intValue(v, t, Track::Volume), 0, 15));
    s.envPeriod = uint16_t(std::clamp(intValue(v, t, Track::EnvPeriod), 1, 65535));
    s.envShape = uint8_t(std::clamp(intValue(v, t, Track::EnvShape), 0, 15));
    s.generator = effectiveGenerator(v, t);
    s.sidRatio = double(value(v, t, Track::SidRatio));
    s.sidMinVolume = uint8_t(std::clamp(intValue(v, t, Track::SidVmin), 0, 15));
    s.vibratoCents = double(value(v, t, Track::VibDepth));
    s.vibratoHz = double(value(v, t, Track::VibRate));
    s.vibratoOn = value(v, t, Track::VibOn) >= 0.5f;
    s.attackMs = double(value(v, t, Track::Attack));
    s.decayMs = double(value(v, t, Track::Decay));
    s.sustainPct = double(value(v, t, Track::Sustain));
    s.releaseMs = double(value(v, t, Track::Release));
    s.adsrChip = intValue(v, t, Track::AdsrMode) == 1;
    p.arp.on = value(v, t, Track::ArpOn) >= 0.5f;
    p.arp.rateHz = double(value(v, t, Track::ArpRate));
    p.seq.gate = double(trackGate(v, t)) / 100.0;
    p.mix = toMix(v, t);
    return p;
}

namespace {
// Clocks in the order of the ChipClock choice (kClocks of Parameters.cpp). Entry 0: the Custom clock, whose frequency
// comes from the key. Atari ST and Atari STE.
constexpr ymcore::MasterClock kClocks[] = {ymcore::clocks::kDefault, ymcore::clocks::kAtariStfPal,
                                           ymcore::clocks::kAtariSte, ymcore::clocks::kZxSpectrum,
                                           ymcore::clocks::kAmstradCpc};
static_assert(std::size(kClocks) == size_t(kClockChoices));

ymcore::MasterClock clockOf(const ConfigKey& k) noexcept {
    return k.clock == 0 && k.hz ? ymcore::MasterClock{k.hz, 1} : kClocks[std::min<int>(k.clock, kClockChoices - 1)];
}
}  // namespace

int clockPlayed(const ParamValues& v, int chip) noexcept {
    const VoiceMode mode = voiceMode(v);
    if (!studioMode(mode)) return atariClockOf(ymengine::chipIsSte(mode, steMachine(v), chip));
    return std::clamp(intValue(v, Global::ChipClock), 0, kClockChoices - 1);
}

void clockFollowsComputer(ParamValues& v, int chip) noexcept {
    const Global clock = machineParam(chip, MachineField::Clock);
    const int now = intValue(v, clock);
    if (studioMode(voiceMode(v)) && now != kClockAtariSt && now != kClockAtariSte) return;
    v[size_t(paramIndex(clock))] = float(atariClockOf(intValue(v, machineParam(chip, MachineField::Computer)) > 0));
}

uint32_t vblMilliHz(const ParamValues& v) noexcept {
    const int i = std::clamp(intValue(v, Global::VblRate), 0, kVblCustom);
    return i < kVblCustom ? kVblMilliRates[size_t(i)]
                          : uint32_t(std::lround(std::clamp(double(value(v, Global::VblHz)) * 100, kVblMinHz * 100.0,
                                                            kVblMaxHz * 100.0))) * 10;
}

std::string vblHzText(double hz) {
    const long h = std::lround(hz * 100);
    char s[32];
    if (h % 100 == 0) std::snprintf(s, sizeof s, "%ld", h / 100);
    else if (h % 10 == 0) std::snprintf(s, sizeof s, "%ld.%ld", h / 100, h / 10 % 10);
    else std::snprintf(s, sizeof s, "%ld.%02ld", h / 100, h % 100);
    return s;
}

uint32_t vblHz(const ParamValues& v) noexcept { return (vblMilliHz(v) + 500) / 1000; }

uint32_t customClockHz(const ParamValues& v) noexcept {
    return uint32_t(std::clamp(intValue(v, Global::ChipClockHz), kCustomClockMinHz, kCustomClockMaxHz));
}

ymcore::MasterClock chipClock(const ParamValues& v) noexcept { return clockOf(configKey(v)); }

ymcore::MasterClock machineClock(const ParamValues& v, int chip) noexcept {
    if (chip <= 0) return chipClock(v);
    return kClocks[std::max(kClockAtariSt, clockPlayed(v, chip))];
}

int outputChainOf(const ParamValues& v, int chip) noexcept {
    const VoiceMode mode = voiceMode(v);
    // The Authentic modes play Ataris: the chain of each PSG's machine, ST or STE (Indus, 11/11/2026 11:45).
    if (!studioMode(mode)) return ymengine::chipIsSte(mode, steMachine(v), chip) ? 2 : 1;
    return playerOutputChain(v);  // 16 to 64 ch: as the Player, Raw or the machine's
}

int playerOutputChain(const ParamValues& v) noexcept {
    // The YM Player and 16 to 64 ch: Raw, or machine 1's chain, ST or STE (Indus, 11/11/2026 11:53-11:57).
    if (intValue(v, Global::OutputChain) <= 0) return 0;
    return (steMachine(v) & 1) != 0 ? 2 : 1;
}

ConfigKey playerKey(const ParamValues& v) noexcept {
    ConfigKey k = configKey(v);
    k.chain = uint8_t(playerOutputChain(v));
    return k;
}

namespace {
std::atomic<int> gYmMixing{0};
}  // namespace

void setYmMixing(int model) noexcept { gYmMixing.store(std::clamp(model, 0, 1), std::memory_order_relaxed); }
int ymMixing() noexcept { return gYmMixing.load(std::memory_order_relaxed); }

ConfigKey configKey(const ParamValues& v) noexcept {
    ConfigKey k;
    k.mix = uint8_t(ymMixing());  // Settings > YM mixing
    // The Authentic modes: the Atari clock of the machine; Custom, 16 to 64 ch only.
    k.clock = uint8_t(clockPlayed(v, 0));
    if (k.clock == kClockCustom) k.hz = customClockHz(v);
    k.chain = uint8_t(outputChainOf(v, 0));
    k.resampling = uint8_t(std::clamp(intValue(v, Global::Resampling), 0, 2));
    // The machines of Multi-PSG, each on the Atari clock of its Computer.
    const VoiceMode mode = voiceMode(v);
    bool differ = false;
    for (int c = 1; c < ymengine::chipsOf(mode); ++c) {
        const uint8_t clk = uint8_t(std::max(kClockAtariSt, clockPlayed(v, c)));
        const uint8_t ch = uint8_t(outputChainOf(v, c));
        k.machineClock[size_t(c)] = clk;
        k.machineChain[size_t(c)] = ch;
        differ |= clk != k.clock || ch != k.chain;
    }
    if (differ) {
        k.layoutMode = uint8_t(mode);
        k.layoutSte = steMachine(v);
    } else {
        k.machineClock.fill(0);
        k.machineChain.fill(0);
    }
    return k;
}

EngineConfig engineConfig(const ConfigKey& key, const ParamValues& v, uint32_t hostRate, uint64_t trackOutputs) noexcept {
    EngineConfig c;
    static constexpr ymcore::BoardChain kChains[] = {ymcore::BoardChain::Raw, ymcore::BoardChain::ST,
                                                     ymcore::BoardChain::STE};
    static constexpr ymcore::OutputMode kModes[] = {ymcore::OutputMode::Raw, ymcore::OutputMode::RawBox,
                                                    ymcore::OutputMode::Retro};
    c.render.chip.clock = clockOf(key);
    // Hatari model or measured table
    c.render.chip.mix = key.mix != 0 ? ymcore::MixModel::Model : ymcore::MixModel::Measured;
    c.render.hostRate = hostRate;
    c.render.mode = kModes[key.resampling];
    // AtariAudio averaging and Retro: at least one internal step (clk/8) per sample. Beyond that (Amstrad CPC at
    // 176.4 or 192 kHz, Atari clocks at 352.8 or 384 kHz), sinc.
    if (c.render.mode != ymcore::OutputMode::Raw && double(hostRate) > c.render.chip.clock.hz() / 8.0)
        c.render.mode = ymcore::OutputMode::Raw;
    c.render.board.chain = kChains[key.chain];
    c.render.board.bassDb = intValue(v, Global::SteBass);
    c.render.board.trebleDb = intValue(v, Global::SteTreble);
    c.trackOutputs = trackOutputs;
    // One machine per chip.
    c.perMachine = key.layoutMode != 0 || key.layoutSte != 0;
    if (c.perMachine) {
        c.layoutMode = VoiceMode(key.layoutMode);
        c.layoutSte = key.layoutSte;
        for (int k = 1; k < ymengine::kMaxChips; ++k) {
            ymengine::MachineConfig& m = c.machines[size_t(k)];
            m.clock = kClocks[std::clamp<int>(key.machineClock[size_t(k)], kClockAtariSt, kClockChoices - 1)];
            m.chain = kChains[std::clamp<int>(key.machineChain[size_t(k)], 0, 2)];
        }
    }
    return c;
}

uint32_t envPeriodFromCc(int v) noexcept {
    // Same operations as the prototype (EF_LO, efToHz, "ef" slider) for identical rounding. The prototype's envelope
    // frequency is 2 MHz / (256 × 32 × EP): efLo is that of EP 65535, and the 4000 steps of the slider raise
    // it geometrically up to 65535 × efLo (EP 1). The frequency is then turned back into the prototype's EP, which
    // × 32 gives the chip period.
    constexpr double kSteps = 4000, kSpan = 65535;
    const double efLo = 2000000.0 / (256.0 * 32.0 * 65535.0);
    const double ef = std::floor(double(std::clamp(v, 0, 127)) / 127.0 * kSteps + 0.5);
    const double hz = efLo * std::pow(kSpan, ef / kSteps);
    const double ep = std::clamp(std::floor(2000000.0 / (256.0 * 32.0 * hz) + 0.5), 1.0, 65535.0);
    return std::min<uint32_t>(65535, uint32_t(ep) * 32);
}

}  // namespace stym::plugin
