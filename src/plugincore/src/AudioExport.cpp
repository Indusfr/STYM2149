// STYM2149 — plugincore: WAV and stem exports of the File menu (STYM2149_SPEC.md §8)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of AudioExport.h: the WAV and stems exports of the project (offline render through OfflineRender,
// written as it goes), then the YM Player's export of a tune or a project to WAV, FLAC or MP3. Export worker thread.
#include "plugincore/AudioExport.h"
#include "plugincore/Freeze.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <span>
#include <thread>

#include "plugincore/Mapping.h"
#include "plugincore/MonitorSpeaker.h"
#include "plugincore/Parallel.h"
#include "plugincore/RegisterImport.h"
#include "ymcore/Ym2149.h"
#include "ymio/Flac.h"
#include "ymio/Mp3.h"
#include "ymio/Zip.h"

namespace stym::plugin {

using ymengine::Engine;
using ymengine::VoiceMode;
using ymio::WavFormat;

namespace {

bool cancelled(const std::atomic<bool>* cancel) noexcept { return cancel && cancel->load(std::memory_order_relaxed); }

uint64_t maxMusicFrames(uint32_t rate) noexcept { return uint64_t(kOfflineMaxSeconds * rate); }

// Render compensated for the resampling delay: the frames [latency, stop + latency) of the raw render, given to
// `write` chunk by chunk, `maxFrames` at most. False if cancelled.
template <class Write>
bool renderCompensated(OfflineRender& r, uint64_t maxFrames, const std::atomic<bool>* cancel, Write&& write,
                       AudioExport& result, uint64_t& frames) {
    std::vector<float> left(OfflineRender::kChunk), right(OfflineRender::kChunk);
    ymengine::Outputs out;
    out.left = left.data();
    out.right = right.data();
    const uint64_t lat = r.latencySamples();
    uint64_t raw = 0;
    frames = 0;
    for (;;) {
        if (cancelled(cancel)) return false;
        const uint32_t n = r.renderRaw(out, OfflineRender::kChunk);
        const bool stopped = r.stopSample() >= 0;
        const uint64_t end = stopped ? uint64_t(r.stopSample()) + lat : UINT64_MAX;
        // This chunk covers [raw, raw + n) of the raw render: only its part inside [latency, end) is written.
        const uint64_t from = std::max(raw, lat), to = std::min(raw + n, end);
        if (to > from) {
            uint64_t take = to - from;
            if (frames + take > maxFrames) {
                take = maxFrames - frames;
                result.truncated = true;
            }
            // A refused write ends the render; the export then reports the failure.
            if (take > 0 && !write(std::span<const float>(left).subspan(size_t(from - raw), size_t(take)),
                                   std::span<const float>(right).subspan(size_t(from - raw), size_t(take)))) {
                result.failed = true;
                return true;
            }
            frames += take;
            if (result.truncated) return true;
        }
        raw += n;
        if (raw >= end) return true;
    }
}

// Tracks that play at least one note (attacks of the sequencer log), and length of the render (`length`: samples).
std::optional<std::vector<int>> playedTracks(OfflineRender::Source source, const ParamValues& values,
                                             const NonParamState& extras, uint32_t rate,
                                             const std::atomic<bool>* cancel, uint64_t* length = nullptr) {
    OfflineRender r(source, rate, values, extras);
    std::bitset<kTracks> played;
    const uint64_t max = maxMusicFrames(rate);
    while (!r.finished() && r.position() < max) {
        if (cancelled(cancel)) return std::nullopt;
        if (r.advance(OfflineRender::kChunk) == 0 && !r.finished()) break;
        for (const Engine::SeqLogRecord& e : r.log())
            if (e.op == 'T' && e.track >= 0 && e.track < kTracks) played.set(size_t(e.track));
    }
    std::vector<int> tracks;
    for (int t = 0; t < kTracks; ++t)
        if (played[size_t(t)]) tracks.push_back(t);
    if (length) *length = r.position();
    return tracks;
}

// isolate() of the prototype: only that track audible, even when muted (its level and pan stay).
// Raw: the values of an export not as heard, the STE's Bass, Treble (every machine's) and Glide flat.
ParamValues heardValues(const ParamValues& values, const PlayerExportSettings& s) {
    ParamValues v = values;
    if (s.asHeard) return v;
    for (int chip = 0; chip < ymengine::kMaxChips; ++chip)
        for (const MachineField f : {MachineField::Bass, MachineField::Treble})
            v[size_t(paramIndex(machineParam(chip, f)))] = 0.0f;
    v[size_t(paramIndex(Global::SteGlide))] = 0.0f;
    return v;
}

ParamValues isolated(const ParamValues& values, int track) {
    ParamValues v = values;
    for (int t = 0; t < kTracks; ++t)
        for (const Track f : {Track::Solo, Track::SoloR}) v[size_t(paramIndex(t, f))] = t == track ? 1.0f : 0.0f;
    v[size_t(paramIndex(track, Track::Mute))] = 0.0f;
    v[size_t(paramIndex(track, Track::MuteR))] = 0.0f;  // both sides of a stereo track
    return v;
}

// ------------------------------------------------------------------------------------------- YM Player

constexpr uint32_t kPlayerChunk = 1024;  // samples rendered per step of a tune

// The file of the YM Player's export, in the format chosen.
class PlayerFile {
public:
    PlayerFile(ymio::ByteSink& sink, const PlayerExportSettings& s, uint32_t rate, ymio::AudioTags tags)
        : format_(s.format), wavFormat_(s.wav) {
        // Normalize: ReplayGain's tags whatever Tags says (they are not the title's), or a gain on the audio.
        tags.trackGain = s.normalize == PlayerNormalize::Tags && s.format != PlayerFormat::Wav;
        tags.albumGain = tags.trackGain && s.albumTags;
        replayGain_ = tags.trackGain;
        gain_ = s.gainDb != 0 ? float(std::pow(10.0, s.gainDb / 20.0)) : 1.0f;
        // Settings' Speaker, as the Player plays it: after the render, before Normalize's gain.
        if (s.speaker > MonitorSpeaker::kDirect && s.speaker < MonitorSpeaker::kModels) {
            speaker_ = MonitorSpeaker::Model(s.speaker);
            monitor_ = std::make_unique<MonitorSpeaker>();
            monitor_->prepare(rate);
            monitor_->start(speaker_);  // filtered from the first sample, no fade in (review of 24/12/2026)
        }
        if (s.measure || replayGain_) {
            meter_ = std::make_shared<LoudnessMeter>();
            meter_->prepare(rate);
        }
        switch (s.format) {
        case PlayerFormat::Wav:
            wav_.emplace(sink, s.wav, rate);
            wav_->setDither(s.dither);  // TPDF dither of a 16-bit WAV
            break;
        case PlayerFormat::Flac:
            flac_.emplace(sink, s.flacBits, rate, tags);
            flac_->setDither(s.dither);  // a 16-bit FLAC as a 16-bit WAV (B-6 of the review of 25/11/2026)
            break;
        case PlayerFormat::Mp3: mp3_.emplace(sink, rate, s.mp3Kbps, tags); break;
        }
    }
    // An MP3 or a FLAC is encoded on a thread of its own while the next frames render (O-1): the frames go to
    // it in order through a short queue, so the file is the same byte for byte. Without that thread (it could not
    // start), encoded here.
    ~PlayerFile() { stop(); }
    PlayerFile(const PlayerFile&) = delete;
    PlayerFile& operator=(const PlayerFile&) = delete;
    // LAME refused its settings.
    bool ok() const noexcept { return !mp3_ || mp3_->ok(); }
    // Frames the format can hold (a WAV's 4 GiB; FLAC counts 2^36 samples).
    uint64_t maxFrames() const noexcept {
        return format_ == PlayerFormat::Wav ? ymio::wavMaxFrames(wavFormat_) : UINT64_MAX;
    }
    bool write(std::span<const float> l, std::span<const float> r) {
        // Settings' Speaker, then the gain of Normalize's Audio, on one copy of the frames (review of
        // 24/12/2026, O2); then the loudness and the peak of what is written.
        if (monitor_ || gain_ != 1.0f) {
            gl_.assign(l.begin(), l.end());
            gr_.assign(r.begin(), r.end());
            if (monitor_)
                monitor_->process(speaker_, gl_.data(), gr_.data(), uint32_t(std::min(gl_.size(), gr_.size())));
            if (gain_ != 1.0f) {
                for (float& x : gl_) x *= gain_;
                for (float& x : gr_) x *= gain_;
            }
            l = gl_;
            r = gr_;
        }
        if (meter_) {
            const size_t n = std::min(l.size(), r.size());
            meter_->add(l.data(), r.data(), uint32_t(n));
            for (size_t i = 0; i < n; ++i) peak_ = std::max({peak_, std::fabs(l[i]), std::fabs(r[i])});
        }
        if (wav_) return wav_->write(l, r);
        if (!startEncoder()) return encode(l, r);
        std::unique_lock<std::mutex> lock(mutex_);
        room_.wait(lock, [this] { return queue_.size() < kQueued || failed_; });
        if (failed_) return false;
        queue_.push_back({std::vector<float>(l.begin(), l.end()), std::vector<float>(r.begin(), r.end())});
        ready_.notify_one();
        return true;
    }
    bool finish() {
        if (wav_) return wav_->finish();
        const bool written = stop();
        if (!written) return false;
        if (!(flac_ ? flac_->finish() : mp3_->finish())) return false;
        if (!replayGain_) return true;
        // ReplayGain's track gain and peak over their places in the tags.
        const Loudness l = loudness();
        return flac_ ? flac_->setReplayGain(replayGain(l), l.peak) : mp3_->setReplayGain(replayGain(l), l.peak);
    }
    Loudness loudness() const noexcept { return meter_ ? Loudness{meter_->integrated(), peak_} : Loudness{}; }
    double gainDb() const noexcept { return gain_ != 1.0f ? 20.0 * std::log10(double(gain_)) : 0.0; }
    // The result's loudness, meter and gain.
    void report(AudioExport& out) const {
        out.loudness = loudness();
        out.meter = meter_;
        out.gain = replayGain_ ? replayGain(out.loudness) : gainDb();
    }

private:
    static constexpr size_t kQueued = 8;  // chunks waiting for the encoder at most
    struct Chunk {
        std::vector<float> l, r;
    };
    bool encode(std::span<const float> l, std::span<const float> r) {
        return flac_ ? flac_->write(l, r) : mp3_->write(l, r);
    }
    // The encoder's thread, started at the first write; false when it cannot start (encoded on the caller's thread).
    bool startEncoder() {
        if (encoder_.joinable()) return true;
        if (noThread_) return false;
        try {
            encoder_ = std::thread([this] {
                std::unique_lock<std::mutex> lock(mutex_);
                for (;;) {
                    ready_.wait(lock, [this] { return !queue_.empty() || done_; });
                    if (queue_.empty()) return;  // done_ and nothing left
                    Chunk c = std::move(queue_.front());
                    queue_.pop_front();
                    room_.notify_one();
                    lock.unlock();
                    const bool ok = encode(c.l, c.r);
                    lock.lock();
                    if (!ok) {
                        failed_ = true;
                        room_.notify_all();
                        return;
                    }
                }
            });
        } catch (...) {
            noThread_ = true;
            return false;
        }
        return true;
    }
    // Ends the encoder's thread once it has encoded what is queued; false if an encoding failed.
    bool stop() {
        if (encoder_.joinable()) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                done_ = true;
            }
            ready_.notify_one();
            encoder_.join();
        }
        return !failed_;
    }

    std::thread encoder_;
    std::mutex mutex_;
    std::condition_variable ready_, room_;
    std::deque<Chunk> queue_;
    bool done_ = false, failed_ = false, noThread_ = false;
    PlayerFormat format_;
    ymio::WavFormat wavFormat_;
    std::optional<ymio::WavWriter> wav_;
    std::optional<ymio::FlacWriter> flac_;
    std::optional<ymio::Mp3Writer> mp3_;
    // Normalize
    std::shared_ptr<LoudnessMeter> meter_;
    float peak_ = 0, gain_ = 1.0f;
    bool replayGain_ = false;
    std::vector<float> gl_, gr_;
    std::unique_ptr<MonitorSpeaker> monitor_;  // Speaker, none for Direct
    MonitorSpeaker::Model speaker_ = MonitorSpeaker::kDirect;
};

uint64_t secondsFrames(double seconds, uint32_t rate) noexcept {
    return uint64_t(std::llround(std::clamp(seconds, 0.0, kOfflineMaxSeconds) * rate));
}

// Linear fade to silence over the last `fade` frames of `total`: `x` holds frames [at, at + x.size()).
void fadeOut(std::span<float> x, uint64_t at, uint64_t total, uint64_t fade) noexcept {
    if (fade == 0) return;
    const uint64_t start = total - fade;
    for (size_t i = 0; i < x.size(); ++i)
        if (const uint64_t k = at + i; k >= start) x[i] *= float(double(total - std::min(total, k + 1)) / double(fade));
}

}  // namespace

std::string stemName(const ParamValues& values, int track) {
    const VoiceMode mode = voiceMode(values);
    if (!studioMode(mode)) {
        // A, B, C, Digi, DMA1...; A1... Digi1, DMA1-1... with several chips.
        if (std::string n = authenticTrackName(mode, steMachine(values), track); !n.empty()) return n;
    }
    std::string n = std::to_string(track + 1);
    return n.size() < 2 ? "0" + n : n;
}

std::optional<AudioExport> exportWav(OfflineRender::Source source, const ParamValues& values,
                                     const NonParamState& extras, const WavSettings& settings, ymio::ByteSink& sink,
                                     const std::atomic<bool>* cancel) {
    const uint32_t rate = std::max<uint32_t>(8000, settings.rate);
    OfflineRender r(source, rate, values, extras);
    ymio::WavWriter wav(sink, settings.format, rate);
    wav.setDither(settings.dither);  // TPDF dither of a 16-bit WAV
    AudioExport out;
    uint64_t frames = 0;
    const uint64_t max = std::min(maxMusicFrames(rate), ymio::wavMaxFrames(settings.format));
    const bool done = renderCompensated(
        r, max, cancel, [&wav](std::span<const float> l, std::span<const float> rr) { return wav.write(l, rr); }, out,
        frames);
    if (!done) return std::nullopt;
    if (!wav.finish()) out.failed = true;
    out.failed = out.failed || !sink.ok();
    out.files = out.failed ? 0 : 1;
    out.seconds = double(frames) / rate;
    return out;
}

std::optional<AudioExport> exportStems(OfflineRender::Source source, const ParamValues& values,
                                       const NonParamState& extras, const WavSettings& settings, ymio::ByteSink& sink,
                                       const std::atomic<bool>* cancel) {
    const uint32_t rate = std::max<uint32_t>(8000, settings.rate);
    uint64_t length = 0;
    const std::optional<std::vector<int>> tracks = playedTracks(source, values, extras, rate, cancel, &length);
    if (!tracks) return std::nullopt;
    AudioExport out;
    if (tracks->empty()) return out;
    // Room for each WAV in a ZIP of 4 GiB at most: local and central headers (30 and 46 bytes, each followed by the
    // name), WAV header, end of directory (22 bytes).
    const size_t header = ymio::wavHeader(settings.format, rate, 0).size();
    uint64_t overhead = 22;
    std::vector<std::string> names;
    for (const int t : *tracks) {
        names.push_back("stym2149-track-" + stemName(values, t) + ".wav");
        overhead += 30 + 46 + 2 * names.back().size() + header;
    }
    const uint64_t bpf = uint64_t(ymio::wavBytesPerFrame(settings.format));
    const uint64_t zipFrames = (ymio::ZipWriter::kMaxBytes - overhead) / (bpf * tracks->size());
    const uint64_t max = std::min({maxMusicFrames(rate), ymio::wavMaxFrames(settings.format), zipFrames});
    // Several stems rendered at once (Indus, 25/11/2026 22:12), each into memory, then written into the ZIP in
    // their order: the same file as one after the other. Rendered by one thread per core but one, each taking the next
    // stem as soon as it is free (O-3), in batches of two stems per thread at most (N-2: no more in
    // memory than that) and of what 1 GiB of WAV data holds (the length of the render measured above).
    const uint64_t stemBytes = std::max<uint64_t>(1, std::min(length, max) * bpf);
    const int cores = parallelWorkers(tracks->size());
    const size_t batch = size_t(std::clamp<uint64_t>(
        std::min<uint64_t>((uint64_t(1) << 30) / stemBytes, 2 * uint64_t(cores)), 1, tracks->size()));
    const int workers = std::max(1, std::min(cores, int(batch)));
    struct Stem {
        std::vector<uint8_t> bytes;
        AudioExport part;
        uint64_t frames = 0;
        bool done = false;
    };
    ymio::ZipWriter zip(sink);
    uint64_t frames = 0;
    for (size_t b = 0; b < tracks->size() && !out.failed; b += batch) {
        const size_t e = std::min(tracks->size(), b + batch);
        std::vector<Stem> stems(e - b);
        parallelFor(e - b, workers, [&](size_t i) {
            Stem& st = stems[i];
            OfflineRender r(source, rate, isolated(values, (*tracks)[b + i]), extras);
            ymio::WavDither dither{settings.dither};  // each stem its own noise
            st.done = renderCompensated(
                r, max, cancel,
                [&](std::span<const float> l, std::span<const float> rr) {
                    ymio::appendWavFrames(st.bytes, settings.format, l, rr, dither);
                    return true;
                },
                st.part, st.frames);
        });
        for (size_t i = 0; i < stems.size(); ++i) {
            Stem& st = stems[i];
            if (!st.done) return std::nullopt;
            // The WAV header has its room reserved at the start of the entry; it is written by zip.end(), once the
            // number of frames is known.
            if (!zip.begin(names[b + i], header) || !zip.write(st.bytes)) {
                out.failed = true;
                break;
            }
            std::vector<uint8_t>().swap(st.bytes);
            frames = st.frames;
            out.truncated = out.truncated || st.part.truncated;
            if (!zip.end(ymio::wavHeader(settings.format, rate, frames))) {
                out.failed = true;
                break;
            }
            out.tracks.push_back((*tracks)[b + i]);
        }
    }
    if (!out.failed && !zip.finish()) out.failed = true;
    out.failed = out.failed || !sink.ok();
    out.files = out.failed ? 0 : int(out.tracks.size());
    out.seconds = double(frames) / rate;
    return out;
}

std::optional<TrackRender> renderTrackPattern(const ParamValues& values, const NonParamState& extras, int track,
                                              uint32_t rate, const std::atomic<bool>* cancel) {
    rate = std::max<uint32_t>(8000, rate);
    OfflineRender r(OfflineRender::Source::Pattern, rate, isolated(values, track), extras);
    TrackRender out;
    out.rate = rate;
    AudioExport result;
    uint64_t frames = 0;
    const bool done = renderCompensated(
        r, maxMusicFrames(rate), cancel,
        [&out](std::span<const float> l, std::span<const float> rr) {
            out.left.insert(out.left.end(), l.begin(), l.end());
            out.right.insert(out.right.end(), rr.begin(), rr.end());
            return true;
        },
        result, frames);
    if (!done) return std::nullopt;
    return out;
}

uint32_t playerExportRate(const PlayerExportSettings& settings) noexcept {
    const uint32_t rate = std::max<uint32_t>(8000, settings.rate);
    return settings.format == PlayerFormat::Mp3 ? ymio::Mp3Writer::mp3Rate(rate) : rate;
}

namespace {

// Characters of a UTF-8 text: the bytes that do not continue one.
size_t utf8Chars(const std::string& s) {
    return size_t(std::count_if(s.begin(), s.end(), [](char c) { return (uint8_t(c) & 0xC0) != 0x80; }));
}

// The first `n` UTF-8 characters of `s`.
std::string utf8Head(const std::string& s, size_t n) {
    size_t i = 0, chars = 0;
    for (; i < s.size(); ++i)
        if ((uint8_t(s[i]) & 0xC0) != 0x80 && chars++ == n) break;
    return s.substr(0, i);
}

// A character Windows refuses in a file's name.
bool refused(char c) {
    return uint8_t(c) < 0x20 || uint8_t(c) == 0x7F || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos;
}

// A part of a file's name: the refused characters as "_", the blanks of its ends removed (and its end's dots).
std::string namePart(const std::string& text) {
    std::string s;
    for (const char c : text) s += refused(c) ? '_' : c;
    const size_t first = s.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    s.erase(0, first);
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    return s;
}

}  // namespace

std::string playerExportName(const std::string& title, const std::string& author, const std::string& fileName,
                             int subsong, int subsongs) {
    std::string base = namePart(title);
    const bool titled = !base.empty();
    if (titled) {
        if (const std::string a = namePart(author); !a.empty()) base = a + " - " + base;
    } else {
        const size_t slash = fileName.find_last_of("/\\");
        std::string stem = slash == std::string::npos ? fileName : fileName.substr(slash + 1);
        if (const size_t dot = stem.find_last_of('.'); dot != std::string::npos && dot > 0) stem.resize(dot);
        base = namePart(stem);
    }
    std::string number;
    if (subsongs > 1) {
        number = std::to_string(std::max(subsong, 1));
        const size_t digits = std::to_string(subsongs).size();
        if (subsongs >= 10 && number.size() < digits) number.insert(0, digits - number.size(), '0');
        number = (titled ? " #" : "-") + number;
    }
    if (base.empty()) base = "stym2149-player";
    if (utf8Chars(base) + number.size() > kExportNameMax) base = namePart(utf8Head(base, kExportNameMax - number.size()));
    return base + number;
}

ymio::AudioTags playerTags(const PlayerExportSettings& settings, const PlayerFileTags& file) {
    if (!settings.tags || settings.format == PlayerFormat::Wav) return {};
    const bool module = settings.genre == PlayerGenre::Auto ? file.module : settings.genre == PlayerGenre::Module;
    return {file.title, file.author, module ? settings.moduleGenre : settings.chipGenre};
}

bool sndhPlaysSamples(const ymio::SndhFile& file, int subsong, const std::atomic<bool>* cancel) {
    ymio::SndhCapture cap(file, subsong);
    if (!cap.ok()) return false;
    constexpr int kWindows = 500;            // 10 s of 1/50 s
    constexpr int kVolumeWrites = 240;       // R8 to R10 in a window: 12 000 a second
    constexpr int kDacChanges = 20;          // levels of the STE's DAC in a window
    const uint64_t window = std::max<uint64_t>(1, cap.rate() / 50);
    int windows = kWindows;
    const int rate = std::max(1, file.tickRate(subsong));
    const size_t at = size_t(std::max(0, subsong - 1));
    if (at < file.info.frames.size() && file.info.frames[at] > 0)  // a length shorter than 10 s
        windows = int(std::clamp<uint64_t>(uint64_t(file.info.frames[at]) * 50 / uint64_t(rate), 1, kWindows));
    std::vector<ymio::SndhEvent> ev;
    int heard = 0, played = 0;
    for (int w = 0; w < windows; ++w) {
        if (cancelled(cancel)) return false;
        ev.clear();
        const bool alive = cap.run(cap.sample() + window, ev);
        int volumes = 0, dac = 0;
        for (const ymio::SndhEvent& e : ev) {
            if (e.kind == ymio::SndhEvent::Kind::Dac) ++dac;
            else if (e.kind == ymio::SndhEvent::Kind::Write && e.reg >= 8 && e.reg <= 10) ++volumes;
        }
        ++played;
        heard += volumes >= kVolumeWrites || dac >= kDacChanges;
        if (!alive) break;  // a crashed routine: what it played
    }
    return played > 0 && 2 * heard >= played;
}

namespace {

std::optional<AudioExport> renderTune(std::shared_ptr<const YmTune> tune, int subsong, const ParamValues& values,
                                      const PlayerExportSettings& settings, ymio::ByteSink& sink,
                                      const std::atomic<bool>* cancel) {
    AudioExport out;
    if (!tune) {
        out.failed = true;
        return out;
    }
    const uint32_t rate = playerExportRate(settings);
    // The player's chip (Driver::ymRender_): the project's chain and resampling, at the file's rate.
    // Chain as the Player plays it
    const ymcore::RenderConfig render = engineConfig(playerKey(values), values, rate, 0).render;
    const int bass = intValue(values, Global::SteBass), treble = intValue(values, Global::SteTreble);
    const bool fromStart = settings.loop && settings.fromStart;
    auto start = [&] {
        // --speed of the command line
        const auto speed = uint32_t(std::clamp(settings.speed, kYmSpeedMin, kYmSpeedMax) * 100);
        auto p = std::make_unique<YmPlayback>(tune, subsong, render, nullptr, speed);
        p->setBoardTone(bass, treble);
        p->setToneGlide(value(values, Global::SteGlide));  // the Microwire commands of an SNDH
        if (fromStart) p->loopFromStart();
        return p;
    };
    // A subsong whose tags give no length: measured first, where one pass or whole passes are wanted, so that
    // the export lasts the tune's real length (the Player's own measure, done already, is reused).
    if (tune->frames(subsong) == 0 && (!settings.loop || settings.loops > 0)) {
        measureTuneLength(*tune, subsong, cancel);
        if (cancelled(cancel)) return std::nullopt;
    }
    std::unique_ptr<YmPlayback> p = start();
    const uint64_t pass = p->passSamples();  // tune time; p->hostSamples(pass) at its speed
    // Tags: a subsong of a tune that has several titled "<title> #<subsong>" (Indus, 05/11/2026 16:05); an
    // SNDH's genre heard from its routine, when Genre follows the file.
    PlayerFileTags tags{tune->title(), tune->author(), false};
    if (!tags.title.empty() && tune->subsongs() > 1) tags.title += " #" + std::to_string(subsong);
    const bool tagged = settings.tags && settings.format != PlayerFormat::Wav;
    if (tagged && settings.genre == PlayerGenre::Auto && tune->sndh && settings.chipGenre != settings.moduleGenre) {
        tags.module = sndhPlaysSamples(*tune->sndh, subsong, cancel);
        if (cancelled(cancel)) return std::nullopt;
    }
    PlayerFile file(sink, settings, rate, playerTags(settings, tags));
    if (!file.ok()) {
        out.failed = true;
        return out;
    }
    // Loops: the first pass, then each loop (a YM dump's from its loop frame, an SNDH's routine going on for
    // the length of a pass, or the whole pass again from the start), then the fade over the seconds after them.
    uint64_t passes = 0;
    if (settings.loop && settings.loops > 0 && pass > 0) {
        uint64_t again = pass;
        if (tune->ym && !fromStart && tune->ym->frameCount > 0) {
            const uint64_t fc = tune->ym->frameCount, lf = std::min<uint64_t>(tune->ym->loopFrame, fc - 1);
            again = pass * (fc - lf) / fc;
        } else if (const uint64_t ml = tune->measuredLoop(subsong), fr = tune->frames(subsong);
                   tune->sndh && !fromStart && ml > 0 && ml < fr) {
            again = pass * (fr - ml) / fr;  // an SNDH measured: its loop, the routine going on
        }
        passes = p->hostSamples(pass + uint64_t(settings.loops - 1) * again);
    }
    const uint64_t wanted = passes > 0                    ? passes + secondsFrames(settings.fade, rate)
                            : !settings.loop && pass > 0 ? p->hostSamples(pass)
                                                         : secondsFrames(settings.seconds, rate);
    const uint64_t max = std::min(maxMusicFrames(rate), file.maxFrames());
    const uint64_t total = std::min(wanted, max);
    out.truncated = wanted > max;
    const uint64_t fade = std::min(total, secondsFrames(settings.fade, rate));
    // Driver::renderYm's output law: the three channels at their highest level are 1 at the Master's 100 %,
    // linear, without a Soft clip, as the machine the tune was written for.
    const ymengine::GlobalParams g = toGlobal(values, ymengine::GlobalParams{});
    const double gain = 32768.0 / double(ymcore::tables::kMixTable[32 * 32 * 32 - 1]) * g.master;
    // An SNDH from its start: a new routine from the init at the end of each pass (a YM dump loops in its player).
    const bool restart = fromStart && tune->sndh && pass > 0;
    // Stereo: an SNDH's STE DMA sound on its left and right channels.
    std::vector<float> buf(kPlayerChunk), bufR(kPlayerChunk);
    uint64_t done = 0;
    while (done < total) {
        if (cancelled(cancel)) return std::nullopt;
        auto n = uint32_t(std::min<uint64_t>(kPlayerChunk, total - done));
        if (restart) {
            if (p->samplesPlayed() >= pass) p = start();
            n = uint32_t(std::clamp<uint64_t>(p->hostSamples(pass - p->samplesPlayed()), 1, n));
        }
        p->render(buf.data(), bufR.data(), n, true);
        for (std::vector<float>* c : {&buf, &bufR})
            for (uint32_t i = 0; i < n; ++i) {
                (*c)[i] = float(double((*c)[i]) * gain);
            }
        const std::span<float> x(buf.data(), n), xr(bufR.data(), n);
        fadeOut(x, done, total, fade);
        fadeOut(xr, done, total, fade);
        done += n;
        if (!file.write(x, xr)) {
            out.failed = true;
            break;
        }
        if (p->finished()) break;  // a crashed SNDH routine: the file ends with what it wrote
    }
    if (!file.finish()) out.failed = true;
    out.failed = out.failed || !sink.ok();
    out.files = out.failed ? 0 : 1;
    out.seconds = double(done) / rate;
    file.report(out);
    return out;
}

std::optional<AudioExport> renderProject(OfflineRender::Source source, const ParamValues& values,
                                         const NonParamState& extras, const PlayerExportSettings& settings,
                                         const PlayerFileTags& tags, ymio::ByteSink& sink,
                                         const std::atomic<bool>* cancel) {
    AudioExport out;
    const uint32_t rate = playerExportRate(settings);
    PlayerFile file(sink, settings, rate, playerTags(settings, tags));
    if (!file.ok()) {
        out.failed = true;
        return out;
    }
    const uint64_t max = std::min(maxMusicFrames(rate), file.maxFrames());
    uint64_t done = 0;
    std::vector<float> fl, fr;  // the frames written, faded
    auto write = [&](std::span<const float> l, std::span<const float> r, uint64_t total, uint64_t fade) {
        fl.assign(l.begin(), l.end());
        fr.assign(r.begin(), r.end());
        fadeOut(fl, done, total, fade);
        fadeOut(fr, done, total, fade);
        done += l.size();
        return file.write(fl, fr);
    };
    if (!settings.loop) {
        // One pass, until the sequencer stops, as the WAV export (resampling delay compensated). A fade needs the
        // length first: a render that only measures it.
        uint64_t total = max;
        const uint64_t fadeWanted = secondsFrames(settings.fade, rate);
        if (fadeWanted > 0) {
            OfflineRender m(source, rate, values, extras);
            while (!m.finished() && m.position() < max) {
                if (cancelled(cancel)) return std::nullopt;
                if (m.advance(OfflineRender::kChunk) == 0) break;
            }
            total = std::min(m.position(), max);
        }
        const uint64_t fade = std::min(total, fadeWanted);
        OfflineRender r(source, rate, values, extras);
        uint64_t frames = 0;
        const bool rendered = renderCompensated(
            r, max, cancel,
            [&](std::span<const float> l, std::span<const float> rr) { return write(l, rr, total, fade); }, out,
            frames);
        if (!rendered) return std::nullopt;
    } else {
        // Loop: `seconds` of music, the project starting again at its end from its beginning or its loop point (Loop
        // from, as Driver's renderYmProject); the resampling delay at the start is left out.
        uint64_t wanted = secondsFrames(settings.seconds, rate);
        if (settings.loops > 0) {
            // Loops: the length of a pass, and of a loop from the loop point (Loop from), measured by a
            // render that only counts them; then the fade over the seconds after them.
            OfflineRender m(source, rate, values, extras);
            auto through = [&] {
                const uint64_t from = m.position();
                while (!m.finished() && m.position() - from < max) {
                    if (cancelled(cancel)) return uint64_t(0);
                    if (m.advance(OfflineRender::kChunk) == 0) break;
                }
                return m.position() - from;
            };
            const uint64_t first = through();
            if (cancelled(cancel)) return std::nullopt;
            uint64_t again = first;
            if (settings.loops > 1 && !settings.fromStart && first > 0) {
                m.restartAtLoop();
                again = through();
                if (cancelled(cancel)) return std::nullopt;
            }
            if (first > 0)
                wanted = std::min(max, first + uint64_t(settings.loops - 1) * again) +
                         secondsFrames(settings.fade, rate);
        }
        const uint64_t total = std::min(wanted, max);
        out.truncated = wanted > max;
        const uint64_t fade = std::min(total, secondsFrames(settings.fade, rate));
        OfflineRender r(source, rate, values, extras);
        uint64_t skip = r.latencySamples();
        std::vector<float> left(OfflineRender::kChunk), right(OfflineRender::kChunk);
        ymengine::Outputs o;
        o.left = left.data();
        o.right = right.data();
        bool restarted = false;
        while (done < total) {
            if (cancelled(cancel)) return std::nullopt;
            const uint32_t got = r.render(o, OfflineRender::kChunk);
            if (got == 0) {
                if (restarted) break;  // a project that renders nothing, even from its beginning
                // Loop from its start, or from its loop point.
                if (settings.fromStart) r.restart();
                else r.restartAtLoop();
                restarted = true;
                continue;
            }
            restarted = false;
            const auto from = size_t(std::min<uint64_t>(skip, got));
            skip -= from;
            const auto take = size_t(std::min<uint64_t>(got - from, total - done));
            if (take > 0 && !write(std::span<const float>(left).subspan(from, take),
                                   std::span<const float>(right).subspan(from, take), total, fade)) {
                out.failed = true;
                break;
            }
        }
    }
    if (!file.finish()) out.failed = true;
    out.failed = out.failed || !sink.ok();
    out.files = out.failed ? 0 : 1;
    out.seconds = double(done) / rate;
    file.report(out);
    return out;
}

// What a first render measures, without a file: a 32-bit float WAV written nowhere, no tags.
PlayerExportSettings measured(PlayerExportSettings s) {
    s.format = PlayerFormat::Wav;
    s.wav = ymio::WavFormat::Float32;
    s.dither = false;
    s.tags = false;
    s.normalize = PlayerNormalize::Off;
    s.gainDb = 0;
    s.measure = true;
    return s;
}

// Normalize's Audio: a first render measures, the second writes with the gain.
template <typename Render>
std::optional<AudioExport> normalized(const PlayerExportSettings& settings, ymio::ByteSink& sink,
                                      const std::atomic<bool>* cancel, Render&& render) {
    if (settings.normalize != PlayerNormalize::Audio) return render(settings, sink);
    ymio::NullSink none;
    const std::optional<AudioExport> first = render(measured(settings), none);
    if (!first || first->failed) return first;
    if (cancelled(cancel)) return std::nullopt;
    PlayerExportSettings s = settings;
    s.normalize = PlayerNormalize::Off;
    s.gainDb = loudnessGain(first->loudness, settings.target,
                            settings.format == PlayerFormat::Mp3 ? kNormalizeCeilingMp3 : kNormalizeCeiling);
    return render(s, sink);
}

}  // namespace

double loudnessGain(const Loudness& l, double target, double ceiling) noexcept {
    if (l.silent()) return 0;
    return std::min({target - double(l.lufs), kNormalizeMaxGain, ceiling - 20.0 * std::log10(double(l.peak))});
}

double peakGain(const Loudness& l, double ceiling) noexcept {
    if (l.silent()) return 0;
    return std::min(kNormalizeMaxGain, ceiling - 20.0 * std::log10(double(l.peak)));
}

double replayGain(const Loudness& l) noexcept { return l.silent() ? 0 : kReplayGainReference - double(l.lufs); }

Loudness albumLoudness(const std::vector<std::shared_ptr<const LoudnessMeter>>& meters,
                       const std::vector<float>& peaks) {
    LoudnessMeter all;
    all.prepare(48000);
    for (const auto& m : meters)
        if (m) all.merge(*m);
    Loudness l;
    l.lufs = all.integrated();
    for (float p : peaks) l.peak = std::max(l.peak, p);
    return l;
}

std::optional<AudioExport> exportTune(std::shared_ptr<const YmTune> tune, int subsong, const ParamValues& values,
                                      const PlayerExportSettings& settings, ymio::ByteSink& sink,
                                      const std::atomic<bool>* cancel) {
    return normalized(settings, sink, cancel, [&](const PlayerExportSettings& s, ymio::ByteSink& to) {
        return renderTune(tune, subsong, heardValues(values, s), s, to, cancel);
    });
}

std::optional<AudioExport> exportProject(OfflineRender::Source source, const ParamValues& values,
                                         const NonParamState& extras, const PlayerExportSettings& settings,
                                         const PlayerFileTags& tags, ymio::ByteSink& sink,
                                         const std::atomic<bool>* cancel) {
    return normalized(settings, sink, cancel, [&](const PlayerExportSettings& s, ymio::ByteSink& to) {
        return renderProject(source, heardValues(values, s), extras, s, tags, to, cancel);
    });
}

std::optional<Loudness> measureTuneLoudness(std::shared_ptr<const YmTune> tune, int subsong, const ParamValues& values,
                                            double seconds, const std::atomic<bool>* cancel) {
    PlayerExportSettings s;
    s.loop = true;  // `seconds` of it, its loop going on
    s.seconds = seconds;
    ymio::NullSink none;
    const std::optional<AudioExport> r = renderTune(std::move(tune), subsong, values, measured(s), none, cancel);
    if (!r) return std::nullopt;
    return r->loudness;
}

std::optional<Loudness> measureProjectLoudness(OfflineRender::Source source, const ParamValues& values,
                                               const NonParamState& extras, double seconds,
                                               const std::atomic<bool>* cancel) {
    PlayerExportSettings s;
    s.loop = true;
    s.seconds = seconds;
    ymio::NullSink none;
    const std::optional<AudioExport> r = renderProject(source, values, extras, measured(s), {}, none, cancel);
    if (!r) return std::nullopt;
    return r->loudness;
}


namespace {

// A title of a Mix rendered as a 32-bit float stereo WAV: its frames kept, left and right apart, without the file
// itself (review, O2: a 10-minute title once in memory, not twice). The bytes before the data chunk (the
// header, patched at the end) are kept to find it; the data, written in order, become frames.
class FloatFramesSink final : public ymio::ByteSink {
public:
    FloatFramesSink(std::vector<float>& l, std::vector<float>& r) : l_(l), r_(r) {
        l_.clear();
        r_.clear();
    }
    bool write(std::span<const uint8_t> bytes) override {
        size_t i = 0;
        for (; i < bytes.size() && pos_ < data_; ++i, ++pos_) {  // the header
            if (pos_ < head_.size()) head_[size_t(pos_)] = bytes[i];
            else head_.push_back(bytes[i]);
            if (data_ == UINT64_MAX) findData();
        }
        if (i < bytes.size()) {
            if (pos_ != size_) return ok_ = false;  // the data are written once, in order
            for (; i < bytes.size(); ++i, ++pos_) {
                part_[n_++] = bytes[i];
                if (n_ == 8) {
                    float a, b;
                    std::memcpy(&a, part_, 4);
                    std::memcpy(&b, part_ + 4, 4);
                    l_.push_back(a);
                    r_.push_back(b);
                    n_ = 0;
                }
            }
        }
        size_ = std::max(size_, pos_);
        return ok_;
    }
    bool seek(uint64_t position) override {
        if (position > size_) ok_ = false;
        else pos_ = position;
        return ok_;
    }
    uint64_t position() const override { return pos_; }
    uint64_t size() const override { return size_; }
    bool ok() const override { return ok_; }
    bool commit() override { return ok_; }
    bool found() const noexcept { return data_ != UINT64_MAX; }

private:
    // The RIFF chunks after "RIFF" <size> "WAVE": the data chunk's first byte once its header is in.
    void findData() {
        size_t at = 12;
        while (at + 8 <= head_.size()) {
            const uint32_t n = uint32_t(head_[at + 4]) | uint32_t(head_[at + 5]) << 8 | uint32_t(head_[at + 6]) << 16 |
                               uint32_t(head_[at + 7]) << 24;
            if (std::equal(head_.begin() + ptrdiff_t(at), head_.begin() + ptrdiff_t(at + 4), "data")) {
                data_ = at + 8;
                return;
            }
            at += 8 + size_t(n) + (n & 1);
        }
    }
    std::vector<float>& l_;
    std::vector<float>& r_;
    std::vector<uint8_t> head_;
    uint64_t pos_ = 0, size_ = 0, data_ = UINT64_MAX;
    uint8_t part_[8] = {};
    int n_ = 0;
    bool ok_ = true;
};

}  // namespace

std::optional<AudioExport> exportMix(const std::vector<PlayerMixTitle>& titles, const PlayerExportSettings& settings,
                                     int perTitle, double crossfade, MixJoin how, ymio::ByteSink& sink,
                                     const std::atomic<bool>* cancel, std::atomic<size_t>* done) {
    AudioExport out;
    const uint32_t rate = playerExportRate(settings);
    PlayerExportSettings whole = settings;  // the mix: one track, its own ReplayGain with Tags
    whole.albumTags = false;
    whole.gainDb = 0;
    if (whole.normalize == PlayerNormalize::Audio) whole.normalize = PlayerNormalize::Off;
    PlayerFile file(sink, whole, rate, playerTags(settings, PlayerFileTags{}));
    if (!file.ok()) {
        out.failed = true;
        return out;
    }
    // Each title as the playlist plays it: its passes (Per title) or one pass, rendered at the mix's rate, unfaded.
    PlayerExportSettings one = settings;
    one.format = PlayerFormat::Wav;
    one.wav = ymio::WavFormat::Float32;
    one.dither = false;
    one.rate = rate;
    one.tags = false;
    one.fade = 0;
    one.normalize = PlayerNormalize::Off;  // each title normalized below, in the audio
    one.gainDb = 0;
    one.albumTags = false;
    one.speaker = 0;  // Speaker once, on the mix
    const uint64_t max = file.maxFrames();
    const uint64_t join = secondsFrames(crossfade, rate);
    const bool apart = how != MixJoin::Cross;  // the tail faded out, then the next one after it
    const double ceiling = settings.format == PlayerFormat::Mp3 ? kNormalizeCeilingMp3 : kNormalizeCeiling;  // N2
    constexpr double kQuarter = 1.5707963267948966;  // π / 2, the player's Cross-fade (Driver::renderYm)
    std::vector<float> tl, tr;  // the end of the title before, not written yet: what the next one joins
    std::vector<float> l, r;
    uint64_t written = 0;
    auto put = [&](std::span<const float> a, std::span<const float> b) {
        const size_t n = size_t(std::min<uint64_t>(a.size(), max - std::min(max, written)));
        if (n < a.size()) out.truncated = true;
        written += n;
        return n == 0 || file.write(a.first(n), b.first(n));
    };
    for (size_t k = 0; k < titles.size(); ++k) {
        if (cancelled(cancel)) return std::nullopt;
        FloatFramesSink frames(l, r);
        const int passes = titles[k].passes >= 0 ? titles[k].passes : perTitle;  // its own Loops
        one.loop = settings.loop && passes > 0;
        one.loops = one.loop ? passes : 0;
        const std::optional<AudioExport> got = titles[k].render(one, frames, cancel);
        if (!got) return std::nullopt;
        if (done) done->fetch_add(1, std::memory_order_relaxed);
        if (got->failed || !frames.found() || l.empty()) continue;  // a title not rendered: left out
        if (settings.normalize != PlayerNormalize::Off) {
            // Normalize: each title to the target before the join, as the playlist plays it.
            LoudnessMeter m;
            m.prepare(rate);
            m.add(l.data(), r.data(), uint32_t(l.size()));
            float peak = 0;
            for (size_t i = 0; i < l.size(); ++i) peak = std::max({peak, std::fabs(l[i]), std::fabs(r[i])});
            const double db = loudnessGain({m.integrated(), peak}, settings.target, ceiling);
            const auto g = float(std::pow(10.0, db / 20.0));
            for (size_t i = 0; i < l.size(); ++i) {
                l[i] *= g;
                r[i] *= g;
            }
        }
        // The join: the tail of the title before and the start of this one, both at most half of this one.
        const size_t x = std::min({tl.size(), l.size() / 2});
        if (x < tl.size()) {  // a short title: the tail before it written as it is, beyond the join
            if (!put(std::span(tl).first(tl.size() - x), std::span(tr).first(tr.size() - x))) {
                out.failed = true;
                return out;
            }
            tl.erase(tl.begin(), tl.end() - ptrdiff_t(x));
            tr.erase(tr.begin(), tr.end() - ptrdiff_t(x));
        }
        for (size_t i = 0; i < x; ++i) {
            const double t = (double(i) + 0.5) / double(x);
            if (apart) {  // the first fades out over the join, then the next fades in over as long (or not, Out)
                tl[i] *= float(1.0 - t);
                tr[i] *= float(1.0 - t);
                if (how == MixJoin::OutIn) {
                    l[i] *= float(t);
                    r[i] *= float(t);
                }
            } else {
                const float in = float(std::sin(t * kQuarter)), away = float(std::cos(t * kQuarter));
                l[i] = l[i] * in + tl[i] * away;
                r[i] = r[i] * in + tr[i] * away;
            }
        }
        if (apart && x > 0 && !put(tl, tr)) {
            out.failed = true;
            return out;
        }
        // This title, its end kept for the next one (the last: the Fade out over its last seconds).
        const bool last = k + 1 == titles.size();
        const size_t keep = last ? 0 : size_t(std::min<uint64_t>(join, l.size() / 2));
        if (last) {
            const uint64_t fade = std::min<uint64_t>(l.size(), secondsFrames(settings.fade, rate));
            fadeOut(l, 0, l.size(), fade);
            fadeOut(r, 0, r.size(), fade);
        }
        if (!put(std::span(l).first(l.size() - keep), std::span(r).first(r.size() - keep))) {
            out.failed = true;
            return out;
        }
        tl.assign(l.end() - ptrdiff_t(keep), l.end());
        tr.assign(r.end() - ptrdiff_t(keep), r.end());
    }
    // The last title rendered was not the last of the list (one left out after it): its end kept for a join, with the
    // Fade out now (review).
    if (!tl.empty()) {
        const uint64_t fade = std::min<uint64_t>(tl.size(), secondsFrames(settings.fade, rate));
        fadeOut(tl, 0, tl.size(), fade);
        fadeOut(tr, 0, tr.size(), fade);
        if (!put(tl, tr)) out.failed = true;
    }
    if (!out.failed && !file.finish()) out.failed = true;
    out.files = out.failed ? 0 : 1;
    out.seconds = double(written) / rate;
    file.report(out);
    return out;
}

}  // namespace stym::plugin
