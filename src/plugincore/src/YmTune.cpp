// STYM2149 — plugincore: YM Player tune and its playback
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of YmTune.h: loading a YM, SNDH or SC68 file into a YmTune, and YmPlayback, which plays one subsong in
// its own chip renderer (render() runs on the audio thread without allocating).
#include "plugincore/YmTune.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <vector>

#include "ymio/Ice.h"
#include "ymio/Lzh.h"
#include "ymio/MaxYm.h"
#include "ymio/MaxYmPlayer.h"
#include "ymio/Sc68.h"
#include "ymio/Pt3.h"
#include "ymio/Vgm.h"

namespace stym::plugin {

namespace {

// Longest pass of a maxYMiser song measured (a song plays at most 256 steps of 64 rows).
constexpr uint32_t kMaxYmMeasureSeconds = 3600;

// Signatures (first four bytes) of the uncompressed YM dumps.
bool ymMagic(std::span<const uint8_t> d) noexcept {
    if (d.size() < 4) return false;
    for (const char* m : {"YM2!", "YM3!", "YM3b", "YM5!", "YM6!"})
        if (std::memcmp(d.data(), m, 4) == 0) return true;
    return false;
}

std::string titled(std::string s, const std::string& title, const std::string& author) {
    if (!title.empty()) s += " - " + title;
    if (!author.empty()) s += " (" + author + ")";
    return s;
}

// An SNDH that maxYMiser saved, without a TIME or FRMS tag (Indus, 05/11/2026 13:34): the length of each
// subsong from its song, one pass up to its return to the repeat step, which the routine then plays again. One tick
// of the song per call of the play (the stream of the emulated routine repeats from there).
void maxYmLengths(ymio::SndhFile& f) {
    std::vector<uint32_t>& frames = f.info.frames;
    const size_t subsongs = size_t(std::max(f.info.subsongs, 1));
    if (frames.size() == subsongs && std::find(frames.begin(), frames.end(), 0u) == frames.end()) return;
    const std::vector<ymio::MaxYmSong> songs = ymio::maxYmSongsIn(f.image);
    if (songs.size() != subsongs) return;
    frames.resize(subsongs, 0);
    const uint32_t max = kMaxYmMeasureSeconds * uint32_t(std::max(f.info.tickRate, 1));
    for (size_t i = 0; i < subsongs; ++i)
        if (!frames[i]) frames[i] = ymio::maxYmSongTicks(songs[i].song, songs[i].voices, max);
}

}  // namespace

bool sndhPlaysDma(const ymio::SndhFile& file) {
    // A low output rate: only whether the DAC moves counts, not its sound (the 68000's time is the same).
    constexpr uint32_t kRate = 12500;
    std::vector<ymio::SndhEvent> events;
    const int subsongs = std::clamp(file.info.subsongs, 1, kDmaProbeSubsongs);
    for (int s = 1; s <= subsongs; ++s) {
        ymio::SndhCapture capture(file, s, kRate);
        while (capture.ok() && capture.sample() < uint64_t(kRate) * kDmaProbeSeconds) {
            events.clear();
            if (!capture.run(capture.sample() + kRate / 10, events)) break;
            if (capture.dacUsed()) return true;
        }
        if (capture.dacUsed()) return true;
    }
    return false;
}

std::string YmTune::displayName() const {
    std::string s;
    if (ym)
        s = titled(ym->source.empty() ? std::string(ymio::formatName(ym->format)) : ym->source, ym->title, ym->author);
    else if (sndh)
        s = titled(sndh->format == ymio::SndhFile::Format::Sc68 ? "SC68" : "SNDH", sndh->info.title,
                   sndh->info.composer);
    return fileName.empty() ? s : fileName + "  -  " + s;
}

std::string YmTune::title() const { return ym ? ym->title : sndh ? sndh->info.title : std::string(); }

std::string YmTune::author() const { return ym ? ym->author : sndh ? sndh->info.composer : std::string(); }

int YmTune::subsongs() const noexcept { return sndh ? sndh->info.subsongs : 1; }

int YmTune::defaultSubsong() const noexcept { return sndh ? sndh->info.defaultSubsong : 1; }

int YmTune::frameRate() const noexcept {
    if (ym) return ym->playerRate;
    if (sndh) return sndh->info.tickRate;
    return 50;
}

int YmTune::frameRate(int subsong) const noexcept {
    if (sndh) return sndh->tickRate(subsong);
    return frameRate();
}

uint32_t YmTune::frames(int subsong) const noexcept {
    if (ym) return ym->frameCount;
    if (sndh && subsong >= 1 && size_t(subsong) <= sndh->info.frames.size() && sndh->info.frames[size_t(subsong - 1)] > 0)
        return sndh->info.frames[size_t(subsong - 1)];
    // Measured.
    if (measured && subsong >= 1 && size_t(subsong) <= measured->frames.size())
        return measured->frames[size_t(subsong - 1)].load(std::memory_order_acquire);
    return 0;
}

bool YmTune::endsAfterPass(int subsong) const noexcept {
    if (!measured || subsong < 1 || size_t(subsong) > measured->end.size()) return false;
    return measured->end[size_t(subsong - 1)].load(std::memory_order_acquire) == TuneMeasure::Ends;
}

bool YmTune::endChecked(int subsong) const noexcept {
    if (!measured || subsong < 1 || size_t(subsong) > measured->end.size()) return false;
    return measured->end[size_t(subsong - 1)].load(std::memory_order_acquire) != TuneMeasure::Unchecked;
}

bool checkTuneEnd(const YmTune& tune, int subsong, const std::atomic<bool>* cancel) {
    if (!tune.sndh || !tune.measured || subsong < 1 || size_t(subsong) > tune.measured->end.size()) return false;
    const size_t i = size_t(subsong - 1);
    std::atomic<uint8_t>& end = tune.measured->end[i];
    if (const uint8_t e = end.load(std::memory_order_acquire); e != TuneMeasure::Unchecked) return e == TuneMeasure::Ends;
    const ymio::SndhFile& f = *tune.sndh;
    const uint64_t pass = i < f.info.frames.size() ? f.info.frames[i] : 0;  // its tags' length only
    if (pass == 0) return false;
    // A low capture rate: only the registers count, not the sound (the 68000's time is the same).
    constexpr uint32_t kRate = 12500;
    constexpr int kDigiChanges = 8;  // levels written in 20 ms that play a sample (a tune changes them once a frame)
    const uint64_t rate = uint64_t(std::max(1, f.tickRate(subsong)));
    // Its last notes cut or fading out at the end: a second left to them.
    const uint64_t from = pass + rate, until = from + uint64_t(kTuneEndSilence) * rate;
    ymio::SndhCapture capture(f, subsong, kRate);
    std::array<uint8_t, 14> reg{};
    std::vector<ymio::SndhEvent> events;
    bool before = false, after = false;  // something heard before the end of the pass, after it
    while (capture.ok() && capture.ticks() < until && !after) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return false;
        events.clear();
        const bool beyond = capture.ticks() > from;
        // 20 ms at a time: heard, a channel at a level other than 0 whose tone or noise plays, one on the envelope, a
        // level changed several times (a sample played by the volume) or the STE's DAC moving.
        bool heard = false;
        int changes = 0;
        const bool alive = capture.run(capture.sample() + kRate / 50, events);
        for (const ymio::SndhEvent& e : events) {
            if (e.kind == ymio::SndhEvent::Kind::Dac) heard = heard || e.left != 0 || e.right != 0;
            if (e.kind != ymio::SndhEvent::Kind::Write || e.reg >= reg.size()) continue;
            if (e.reg >= 8 && e.reg <= 10 && e.value != reg[e.reg]) ++changes;
            reg[e.reg] = e.value;
        }
        heard = heard || changes >= kDigiChanges;
        for (unsigned c = 0; c < 3; ++c)
            if ((reg[8 + c] & 0x10) != 0 || ((reg[8 + c] & 0x0f) != 0 && (~reg[7] >> c & 9u) != 0)) heard = true;
        (beyond ? after : before) |= heard;
        if (!alive) break;
    }
    if (cancel && cancel->load(std::memory_order_relaxed)) return false;
    const bool ends = before && !after && capture.ticks() >= until;
    end.store(ends ? TuneMeasure::Ends : TuneMeasure::GoesOn, std::memory_order_release);
    return ends;
}

TuneMeasure::State YmTune::measureState(int subsong) const noexcept {
    if (!measured || subsong < 1 || size_t(subsong) > measured->state.size()) return TuneMeasure::None;
    return TuneMeasure::State(measured->state[size_t(subsong - 1)].load(std::memory_order_acquire));
}

uint32_t YmTune::measuredLoop(int subsong) const noexcept {
    if (!measured || subsong < 1 || size_t(subsong) > measured->loop.size()) return 0;
    return measured->loop[size_t(subsong - 1)].load(std::memory_order_acquire);
}

ymcore::MasterClock YmTune::clock() const noexcept {
    if (ym) return ym->clock;
    return {ymio::SndhCapture::kClock, 1};
}

YmTuneLoad loadYmTune(std::span<const uint8_t> data, std::string fileName) {
    YmTuneLoad r;
    auto tune = std::make_shared<YmTune>();
    tune->fileName = std::move(fileName);
    // Packed data (gzip, Ice) unpacked once, for the parser it turns out to be (review of 13/11/2026: SC68 was
    // tried first, an Ice-packed SNDH then unpacked twice); damaged, the parsers below say why.
    const std::optional<std::vector<uint8_t>> plain = ymio::unpackedTune(data);
    const std::span<const uint8_t> src = plain ? std::span<const uint8_t>(*plain) : data;
    // An SC68 file, tried first: an Ice-packed one looks like an SNDH.
    if (ymio::looksLikeSc68(src)) {
        ymio::SndhParseResult s = ymio::parseSc68(src);
        if (!s.file) {
            r.error = s.error;
            return r;
        }
        s.file->packed = s.file->packed || plain.has_value();
        tune->steDma = sndhPlaysDma(*s.file);  // as for an SNDH
        tune->sndh = std::make_shared<const ymio::SndhFile>(std::move(*s.file));
    } else if (ymio::looksLikeSndh(src)) {
        ymio::SndhParseResult s = ymio::parseSndh(src);
        if (!s.file) {
            r.error = s.error;
            return r;
        }
        s.file->packed = s.file->packed || (plain.has_value() && ymio::isIce(data));
        maxYmLengths(*s.file);
        tune->steDma = sndhPlaysDma(*s.file);
        tune->sndh = std::make_shared<const ymio::SndhFile>(std::move(*s.file));
    } else if (ymio::looksLikePt3(src)) {
        // A Pro Tracker 3 / Vortex Tracker II module: played once through as a dump.
        ymio::Pt3ParseResult p = ymio::parsePt3(src);
        if (!p.module) {
            r.error = p.error;
            return r;
        }
        ymio::YmFile y = ymio::pt3ToYm(*p.module);
        // A module that plays no frame refused like a damaged one: an empty dump has nothing to loop on.
        if (y.frameCount == 0) {
            r.error = "The PT3 module plays nothing.";
            return r;
        }
        tune->ym = std::make_shared<const ymio::YmFile>(std::move(y));
    } else if (ymio::looksLikeVgm(src)) {
        // A VGM or VGZ of an AY-3-8910 or a YM2149: its AY writes as a dump.
        ymio::VgmParseResult v = ymio::parseVgm(src);
        if (!v.file) {
            r.error = v.error;
            return r;
        }
        tune->ym = std::make_shared<const ymio::YmFile>(std::move(*v.file));
    } else {
        ymio::YmParseResult y = ymio::parseYm(data);
        if (!y.file) {
            // Dump recognised (signature or LHA archive) but unreadable, or a file of another kind.
            r.error = ymMagic(data) || ymio::isLzh(data) ? "The YM file is damaged." : "Unsupported file";
            return r;
        }
        tune->ym = std::make_shared<const ymio::YmFile>(std::move(*y.file));
    }
    // The clock range is a load safeguard (see kYmMinClockHz).
    const double hz = tune->clock().hz();
    if (hz < kYmMinClockHz || hz > kYmMaxClockHz) {
        r.error = "Unsupported chip clock: " + std::to_string(int64_t(hz)) + " Hz.";
        return r;
    }
    // Room for the lengths to measure of an SNDH's or an SC68's subsongs.
    if (tune->sndh) tune->measured = std::make_shared<TuneMeasure>(size_t(std::max(1, tune->subsongs())));
    r.tune = std::move(tune);
    return r;
}

// ------------------------------------------------------------------------------------------------- playback

namespace {
// Samples whose channel levels a playback keeps at once (YmPlayback::render): more than a host block holds.
constexpr uint32_t kLevelSamples = 8192;
}  // namespace

YmPlayback::YmPlayback(std::shared_ptr<const YmTune> tune, int subsong, const ymcore::RenderConfig& render,
                       std::shared_ptr<ymio::SndhStream> stream, uint32_t speed, uint32_t vblMilliHz)
    : tune_(std::move(tune)), subsong_(std::clamp(subsong, 1, tune_->subsongs())),
      speed_(std::clamp<uint32_t>(speed, 1000, 100000)), levels_(kLevelSamples, 0),
      side_(render.side ? kLevelSamples : 0, 0.0f) {
    ymcore::RenderConfig rc = render;
    rc.chip.clock = tune_->clock();
    // AtariAudio averaging and Retro: at least one internal step per sample; beyond that, sinc.
    if (rc.mode != ymcore::OutputMode::Raw && double(rc.hostRate) > rc.chip.clock.hz() / 8.0)
        rc.mode = ymcore::OutputMode::Raw;
    renderer_.prepare(rc);
    scopeStep_ = std::max(1.0, double(rc.hostRate) / 6000.0);  // Engine::kScopeRate
    if (tune_->ym) {
        ymio::YmPlayerOptions o;
        o.speedCenti = speed_;
        o.vblMilliHz = vblMilliHz;
        ym_.emplace(*tune_->ym, o, rc.hostRate);
    } else {
        if (stream) {
            stream_ = std::move(stream);
            stream_->setSpeed(speed_);
            stream_->setVbl(vblMilliHz);
        } else {
            ymio::SndhStream::Options o;
            o.speed = speed_;
            o.vblMilliHz = vblMilliHz;
            stream_ = std::make_shared<ymio::SndhStream>(tune_->sndh, subsong_, o);
        }
        sndh_.emplace(stream_);
    }
}

YmPlayback::~YmPlayback() = default;

void YmPlayback::continueFrom(YmPlayback& old) noexcept {
    if (old.tune_ != tune_ || old.subsong_ != subsong_) return;
    const uint32_t from = std::max<uint32_t>(1, old.renderer_.config().hostRate);
    samples_ = old.samples_ * renderer_.config().hostRate / from;  // at the new host rate
    speedRest_ = old.speedRest_;
    seekFrame_ = old.seekFrame_;
    // YM dump: the new player starts at the next frame the old one would have written, and the old chip registers
    // (pending writes applied) are copied. SNDH: the player moves to the new renderer with its stream.
    if (ym_ && old.ym_) {
        old.renderer_.flushDue();
        ym_->startAt(old.ym_->framesScheduled());
        for (unsigned r = 0; r < 14; ++r) renderer_.write(0, uint8_t(r), old.renderer_.chip().readRegister(r));
    } else if (sndh_ && old.sndh_ && old.stream_ == stream_) {
        ymio::SndhPlayer& moved = *old.sndh_;
        moved.moveTo(old.renderer_, renderer_);
        *sndh_ = std::move(moved);
    }
}

void YmPlayback::seekTo(uint64_t frame) noexcept {
    const uint64_t rate = uint64_t(std::max(tune_->frameRate(subsong_), 1));
    samples_ = frame * renderer_.config().hostRate / rate;
    seekFrame_ = frame;
    if (ym_) {
        ym_->startAt(frame);
    } else if (sndh_) {
        // The frame's time in cycles of the stream: the play called at its tick rate and at the speed asked for from
        // the frames read so far, or from the init.
        const double hz = renderer_.config().chip.clock.hz();
        const uint64_t from = std::min(frame, sndh_->frames());
        sndh_->skipTo(sndh_->streamCycle() +
                      uint64_t(double(frame - from) * hz * 10000.0 / (double(rate) * double(speed_))));
    }
}

void YmPlayback::render(float* out, float* right, uint32_t n, bool offline) noexcept {
    // A routine found to fall silent at the end of its pass (found while it plays, or before): it starts again
    // from its init there, Loop playing the subsong again from its start.
    if (sndh_ && !restartSet_ && tune_->endsAfterPass(subsong_)) {
        stream_->restartAfter(tune_->frames(subsong_));
        restartSet_ = true;
    }
    // With the levels of the channels for the meters, kLevelSamples at a time (a host block is shorter).
    for (uint32_t done = 0; done < n;) {
        const uint32_t k = std::min<uint32_t>(n - done, kLevelSamples);
        std::fill(levels_.begin(), levels_.begin() + k, uint16_t(0));  // a skip's silence writes none
        // The stereo width: the side written by the renderer, added to the left and taken from the right.
        const bool side = right && panned_ && !side_.empty();
        if (side) {
            std::fill(side_.begin(), side_.begin() + k, 0.0f);
            renderer_.setSideOut(side_.data());
        }
        if (ym_) {
            ym_->render(renderer_, out + done, k, levels_.data());
            if (right) std::copy(out + done, out + done + k, right + done);
        } else if (sndh_) {
            if (right) sndh_->render(renderer_, out + done, right + done, k, offline, levels_.data());
            else sndh_->render(renderer_, out + done, k, offline, levels_.data());
        }
        if (side) {
            renderer_.setSideOut(nullptr);
            for (uint32_t i = 0; i < k; ++i) {
                out[done + i] += side_[i];
                right[done + i] -= side_[i];
            }
        }
        // Digidrum detection for VOICES: the volume registers written, a frame of 20 ms at a time.
        {
            const ymcore::Ym2149::VolumeWrites w = renderer_.chip().takeVolumeWrites();
            for (unsigned c = 0; c < 3; ++c) {
                volCount_[c] += w.count[c];
                volValues_[c] |= w.values[c];
            }
            volSamples_ += k;
            if (volSamples_ >= std::max<uint32_t>(1, renderer_.config().hostRate / 50)) {
                for (unsigned c = 0; c < 3; ++c)
                    if (volCount_[c] >= kDigiWrites && std::popcount(volValues_[c]) >= kDigiVolumes)
                        digiSeen_ |= uint8_t(1u << c);
                volCount_ = {};
                volValues_ = {};
                volSamples_ = 0;
            }
        }
        for (uint32_t i = 0; i < k; ++i)
            for (unsigned c = 0; c < 3; ++c) {
                const uint8_t l = uint8_t(levels_[i] >> (5 * c) & 31u);
                levelLow_[c] = std::min(levelLow_[c], l);
                levelTop_[c] = std::max(levelTop_[c], l);
            }
        // The channels' oscilloscopes: a point every scopeStep_ samples, each channel's level alone.
        {
            const double full = double(ymcore::tables::kMixTable[31]);
            for (uint32_t i = 0; i < k; ++i) {
                if ((scopeAcc_ += 1.0) < scopeStep_) continue;
                scopeAcc_ -= scopeStep_;
                for (unsigned c = 0; c < 3; ++c)
                    scope_[c][scopePos_] = float(double(ymcore::tables::kMixTable[levels_[i] >> (5 * c) & 31u]) / full);
                scopePos_ = (scopePos_ + 1) % uint32_t(kScopePoints);
            }
        }
        done += k;
    }
    // The silence of a seek still reading its stream is not the tune's time; the speed counts.
    if (!seeking()) {
        const uint64_t t = uint64_t(n) * speed() + speedRest_;
        samples_ += t / 10000;
        speedRest_ = uint32_t(t % 10000);
    }
}

uint32_t YmPlayback::speed() const noexcept {
    if (sndh_ && sndh_->frames() > 0) return std::clamp<uint32_t>(sndh_->speed(), 1000, 100000);
    return speed_;
}

uint64_t YmPlayback::hostSamples(uint64_t tuneSamples) const noexcept {
    const uint32_t s = speed();
    return (tuneSamples * 10000 + s - 1) / s;
}

uint64_t YmPlayback::passSamples() const noexcept {
    const uint64_t frames = ym_ ? tune_->ym->frameCount : tune_->frames(subsong_);
    return frames * renderer_.config().hostRate / uint64_t(std::max(tune_->frameRate(subsong_), 1));
}

uint64_t YmPlayback::framesPlayed() const noexcept {
    if (ym_) return ym_->framesScheduled();
    if (seeking()) return seekFrame_;
    return sndh_ ? sndh_->frames() : 0;
}

uint32_t YmPlayback::position() const noexcept {
    // The last frame started, folded into the tune.
    const uint64_t played = framesPlayed();
    const uint64_t f = played > 0 ? played - 1 : 0;
    if (ym_) return ym_->songFrame(f);
    const uint32_t length = tune_->frames(subsong_);
    return uint32_t(length ? f % length : f);
}

}  // namespace stym::plugin
