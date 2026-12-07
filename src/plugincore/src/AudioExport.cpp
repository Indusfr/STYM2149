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
#include <deque>
#include <mutex>
#include <span>
#include <thread>

#include "plugincore/Mapping.h"
#include "plugincore/Parallel.h"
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
    PlayerFile(ymio::ByteSink& sink, const PlayerExportSettings& s, uint32_t rate, const ymio::AudioTags& tags)
        : format_(s.format), wavFormat_(s.wav) {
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
        if (flac_) return flac_->finish();
        return mp3_->finish();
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

std::optional<AudioExport> exportTune(std::shared_ptr<const YmTune> tune, int subsong, const ParamValues& values,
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
    // Driver::renderYm's output law: one channel at its highest level is 1, × master × 1.2, saturated by tanh.
    const ymengine::GlobalParams g = toGlobal(values, ymengine::GlobalParams{});
    const double gain = 32768.0 / double(ymcore::tables::kMixTable[31]) * g.master * 1.2;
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
                const double v = double((*c)[i]) * gain;
                (*c)[i] = float(g.softClip ? std::tanh(v) : v);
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
    return out;
}

std::optional<AudioExport> exportProject(OfflineRender::Source source, const ParamValues& values,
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
    return out;
}

}  // namespace stym::plugin
