// STYM2149 — plugincore: YM Player tune and its playback
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// ymLoad, #ymWin and #ymName are the prototype's loader function and the HTML elements of its YM Player window.
// The YM Player of the prototype (ymLoad, #ymWin) reads a register dump and plays it at the rate of its file,
// instead of the engine output. Here:
// - YmTune: the tune read, YM dump (YM2 to YM6, LHA archives included, ymio::parseYm) or SNDH (68000 routine played
//   by the AtariAudio machine, ymio::parseSndh) or SC68 (its tracks played by the same machine, ymio::parseSc68);
// - YmPlayback: its playback in a separate chip (ymcore::ChipRenderer at the clock of the file, output chain and
//   resampling of the project), built by the message thread and played by the audio thread without allocation.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "ymcore/ChipRenderer.h"
#include "ymio/Sndh.h"
#include "ymio/YmFile.h"
#include "ymio/YmPlayer.h"

namespace stym::plugin {

// The lengths measured of a tune's subsongs that its tags do not give (Indus, 18/12/2026 13:27): the routine
// played until its loop is found (measureTuneLength), the first pass then known. Written once by the thread that
// measures, read by any: atomics.
struct TuneMeasure {
    enum State : uint8_t { None = 0, Measuring = 1, Measured = 2, NoLoop = 3 };
    explicit TuneMeasure(size_t subsongs) : frames(subsongs), loop(subsongs), state(subsongs), end(subsongs) {}
    std::vector<std::atomic<uint32_t>> frames;  // first pass, intro and one loop (0: not measured)
    std::vector<std::atomic<uint32_t>> loop;    // the frame the loop goes back to
    std::vector<std::atomic<uint8_t>> state;    // State
    // A subsong whose tags give its length (Indus, 24/12/2026 19:12): whether its routine falls silent at the
    // end of that pass (checkTuneEnd), instead of going on with a loop of its own.
    enum End : uint8_t { Unchecked = 0, GoesOn = 1, Ends = 2 };
    std::vector<std::atomic<uint8_t>> end;  // End
};

// Seconds that a routine falling silent at the end of its pass stays silent, from a second after it (checkTuneEnd).
inline constexpr uint32_t kTuneEndSilence = 4;

// A tune loaded in the YM Player: exactly one of `ym` and `sndh` is set. Never changed once loaded, it is shared by
// the message thread and the playbacks; only its measured lengths (`measured`) come later.
struct YmTune {
    std::string fileName;  // name of the file loaded, without its folder
    std::shared_ptr<const ymio::YmFile> ym;      // register dump
    std::shared_ptr<const ymio::SndhFile> sndh;  // 68000 routine (an SNDH, or an SC68 file: sndh->format)
    // The tune plays the STE's DMA sound (Indus, 12/11/2026 00:49): an SNDH whose routine starts the DMA in
    // the first seconds of one of its subsongs (sndhPlaysDma). The Player and the Player view switch Computer to STE.
    bool steDma = false;

    // Name line (#ymName): "file  -  format - title (author)".
    std::string displayName() const;
    // The tune's title and author, from its tags (empty when it has none).
    std::string title() const;
    std::string author() const;
    // Subsongs are numbered from 1; a YM dump has a single one.
    int subsongs() const noexcept;
    int defaultSubsong() const noexcept;  // the subsong the file names as its default (1-based)
    // Frames per second: rate of the dump (VBL of the file), or calls of the SNDH play; of a subsong (an SC68's tracks
    // can each have their own rate), or of the default one.
    int frameRate() const noexcept;
    int frameRate(int subsong) const noexcept;
    // Frames of one pass of the subsong; 0: unknown (SNDH without a TIME or FRMS tag, unless maxYMiser saved it: its
    // songs measured), until its length is measured.
    uint32_t frames(int subsong) const noexcept;
    // The measure of a subsong whose tags give no length: its state, and the frame its loop goes back to.
    // An SNDH or an SC68 only (null otherwise).
    std::shared_ptr<TuneMeasure> measured;
    TuneMeasure::State measureState(int subsong) const noexcept;
    uint32_t measuredLoop(int subsong) const noexcept;
    // The routine of the subsong falls silent at the end of its pass, as checkTuneEnd found: a playback
    // starts it again from its init there (SndhStream::restartAfter), Loop playing it again from its start.
    bool endsAfterPass(int subsong) const noexcept;
    bool endChecked(int subsong) const noexcept;  // checkTuneEnd done for the subsong
    // Chip clock: the dump's (2 MHz for a YM2 or YM3), 2 MHz for an SNDH (AtariAudio machine).
    ymcore::MasterClock clock() const noexcept;
};

// Any thread (Indus, 24/12/2026 19:12, Supercars, whose routine cuts its sound at the end of each subsong):
// for an SNDH subsong whose tags give its length, plays the routine without sound up to 1 + kTuneEndSilence seconds
// after that pass and keeps in tune.measured whether nothing is heard there (TuneMeasure::Ends; heard before it) or not.
// Done once per subsong; `cancel` stops it, the subsong then checked again when asked again. True if it ends.
bool checkTuneEnd(const YmTune& tune, int subsong, const std::atomic<bool>* cancel = nullptr);

// Whether an SNDH plays the STE's DMA sound: each of its subsongs (kDmaProbeSubsongs at most) run for its
// first kDmaProbeSeconds, until the routine changes the DAC's level. Allocates (an AtariAudio machine per subsong).
inline constexpr int kDmaProbeSubsongs = 16;
inline constexpr uint32_t kDmaProbeSeconds = 4;
bool sndhPlaysDma(const ymio::SndhFile& file);

// What a file played in the YM Player tells of itself, for the tags of its export (Indus, 05/11/2026 15:51-15:57):
// a tune's title and author; a project's: a module's name, a TTrak song's title and author, a YM-Tracker
// song's title (empty: none); `module`: a module of samples (MOD, XM, S3M, OKT, or an SNDH that plays samples).
struct PlayerFileTags {
    std::string title, author;  // empty: unknown
    bool module = false;  // a module of samples (genre "Tracker" rather than "Chiptune")
    bool operator==(const PlayerFileTags&) const = default;
};

// The speeds of the player's playback, in percent (Indus, 05/11/2026 13:40-13:41, Driver::ymSpeed), and the
// range of a speed typed in Custom (Indus, 05/11/2026 20:45).
inline constexpr std::array<int, 8> kYmSpeeds = {50, 75, 90, 100, 110, 125, 150, 200};
inline constexpr int kYmSpeedMin = 25, kYmSpeedMax = 400;

// Clocks accepted by the player (load safeguard: clk/8 internal steps per second to compute).
inline constexpr uint32_t kYmMinClockHz = 100000;
inline constexpr uint32_t kYmMaxClockHz = 8000000;

// Result of loadYmTune: the tune, or the alert that explains why it was refused.
struct YmTuneLoad {
    std::shared_ptr<const YmTune> tune;
    std::string error;  // alert in English, empty if tune is present
};

// Message thread: reads a file (YM dump, LHA archive of a dump, SNDH packed by Ice or not, SC68 packed by gzip or Ice
// or not).
YmTuneLoad loadYmTune(std::span<const uint8_t> data, std::string fileName);

// The playback of one subsong of a tune, which owns its chip renderer. A new one is built for each change of tune,
// subsong or output settings; after a change of output settings only, it resumes where the old one was
// (continueFrom).
class YmPlayback {
public:
    // Message thread: `render` comes from the project settings (engineConfig); the clock is replaced by the tune's,
    // and the AtariAudio averaging by the sinc if the host rate exceeds clk/8. `stream`: SNDH stream already
    // started, taken over by continueFrom(); otherwise a new one is started (init of the subsong). `speed`: the frames
    // (YM dump) or calls of the play (SNDH) per second in hundredths of a percent (10000: 100 %), the pitch kept (the Player's Speed with Pitch Fixed);
    // a stream taken over takes it too. `vblMilliHz`: the Player's VBL replay, the frames of a dump at a
    // VBL rate or the calls of an SNDH played at the VBL, at that VBL of the ST (frames per 1000 s); 0: their own.
    YmPlayback(std::shared_ptr<const YmTune> tune, int subsong, const ymcore::RenderConfig& render,
               std::shared_ptr<ymio::SndhStream> stream = nullptr, uint32_t speed = 10000, uint32_t vblMilliHz = 0);
    ~YmPlayback();
    YmPlayback(const YmPlayback&) = delete;
    YmPlayback& operator=(const YmPlayback&) = delete;

    // Audio thread, before the first render(): resumes the playback of `old` (same tune and subsong) where it is,
    // registers of the old chip included. Without allocation.
    void continueFrom(YmPlayback& old) noexcept;
    // Audio thread: playback goes on from frame `frame` of the subsong, counted from its start (beyond one
    // pass, the loop of a YM dump). A YM dump: a playback not rendered yet, its player started there. An SNDH: its
    // routine skips ahead to the frame's time (SndhPlayer::skipTo), silent while the capture gets there; a frame behind
    // the routine (a backward seek) needs a new playback, whose routine starts again from the init. The samples played
    // become the frame's time.
    void seekTo(uint64_t frame) noexcept;
    // Before the first render() (the YM Player's export): a YM dump plays again from its first frame after its
    // last, instead of its loop frame. (An SNDH's export starts a new playback from the init at the end of each pass.)
    void loopFromStart() noexcept {
        if (ym_) ym_->setLoopFrame(0);
    }
    // An SNDH still reading its stream up to the frame of a seek.
    bool seeking() const noexcept { return sndh_ && sndh_->skipping(); }
    // Audio thread: n samples, in units of the mixing table (1 = level 32768): mono, or with `right` the left and
    // right channels (the chip on both, an SNDH's STE DMA in stereo). `offline`: render outside real time,
    // which waits for the capture of an SNDH.
    void render(float* out, float* right, uint32_t n, bool offline) noexcept;
    void render(float* out, uint32_t n, bool offline) noexcept { render(out, nullptr, n, offline); }
    // Audio thread: the lowest and highest 5-bit level of channels A, B and C since the previous call, after the
    // chip's mixer (Ym2149::levels), then reset (low > top: nothing rendered): the meters of the Mixer's tracks while
    // the YM Player plays (Indus, 05/11/2026 20:20).
    void takeLevels(std::array<uint8_t, 3>& low, std::array<uint8_t, 3>& top) noexcept {
        low = levelLow_;
        top = levelTop_;
        levelLow_.fill(31);
        levelTop_.fill(0);
    }

    // Audio thread (Indus, 06/12/2026 05:14): the oscilloscopes of channels A, B and C, as the engine's of
    // its tracks (Engine::kScopePoints points at Engine::kScopeRate, a channel's level alone, 1 = index 31): a ring
    // whose next point written, the oldest, is scopePos().
    static constexpr int kScopePoints = 128;
    using ScopeRing = std::array<float, kScopePoints>;
    const std::array<ScopeRing, 3>& scopes() const noexcept { return scope_; }
    uint32_t scopePos() const noexcept { return scopePos_; }

    // Audio thread: the channels seen playing a sample since the previous call (bit c: channel c): within a
    // frame of 20 ms, its volume register written kDigiWrites times or more with kDigiVolumes volumes or more (Indus,
    // 23/12/2026 09:04, the writes, not the levels heard, which a hardware envelope goes through too).
    static constexpr uint32_t kDigiWrites = 20;
    static constexpr int kDigiVolumes = 5;
    uint8_t takeDigi() noexcept { return std::exchange(digiSeen_, uint8_t(0)); }

    // Audio thread: the lowest and highest DAC level of the STE's DMA sound since the previous call, then reset (low >
    // top: none; a YM dump has none): the DMA meter of the Player view.
    void takeDacRange(int16_t& low, int16_t& top) noexcept {
        low = INT16_MAX;
        top = INT16_MIN;
        if (sndh_) sndh_->takeDacRange(low, top);
    }

    // Frames played since the start (ticks of the play for an SNDH; during a seek, the frame it goes to).
    uint64_t framesPlayed() const noexcept;
    // Frame in the tune (0 = first): dump loop included; for an SNDH of known length, modulo that length.
    uint32_t position() const noexcept;
    // Register r (0-13) of the player's chip, for the register monitor.
    uint8_t reg(unsigned r) const noexcept { return renderer_.chip().readRegister(r); }
    // Audio thread: the STE's DMA sound alone written into `tap` by the next renders; null: none.
    void setDacTap(ymio::DacTap* tap) noexcept {
        if (sndh_) sndh_->setDacTap(tap);
    }
    // Bass and treble of the STE chain, without allocation (audio thread), at once or with a glide.
    void setBoardTone(int bassDb, int trebleDb, bool glide = false) noexcept {
        renderer_.setBoardTone(bassDb, trebleDb, glide);
    }
    // Audio thread: the voices cut, bit 0 A, 1 B, 2 C, 3 the STE's DMA sound of an SNDH.
    void setVoiceMute(uint8_t mask) noexcept {
        renderer_.chip().setVoiceMute(mask & 7u);
        if (sndh_) sndh_->setDacMute(mask & 8u);
    }
    // Audio thread: each voice's pan, -1 right to 1 left (ChipRenderer::setPan), with a render in stereo and
    // a renderer prepared with its side (RenderConfig::side); all 0: mono, as an ST.
    void setPan(const std::array<float, 3>& pan) noexcept {
        renderer_.setPan(pan);
        panned_ = pan[0] != 0 || pan[1] != 0 || pan[2] != 0;
    }
    // Time of the glide, for the settings and the Microwire commands of an SNDH.
    void setToneGlide(double ms) noexcept { renderer_.setToneGlide(ms); }
    // The tune's time played since the start, in samples at 100 % (kept by continueFrom; the speed of the playback
    // counted), and the length of one pass of the subsong in the same samples (0: unknown, an SNDH without a
    // length): the YM Player without Loop stops there. hostSamples: the samples that play `tuneSamples` of it.
    uint64_t samplesPlayed() const noexcept { return samples_; }
    uint64_t passSamples() const noexcept;
    uint64_t hostSamples(uint64_t tuneSamples) const noexcept;
    // Speed of what plays now, in percent (an SNDH: that of the last call of its play, the captured ones ahead keeping
    // the speed they were captured at).
    uint32_t speed() const noexcept;
    // SNDH routine crashed, and everything it wrote played.
    bool finished() const noexcept { return sndh_ && sndh_->stream().exhausted(); }

    const YmTune& tune() const noexcept { return *tune_; }  // the tune played (shared, immutable)
    int subsong() const noexcept { return subsong_; }  // 1-based
    // Message thread only: SNDH stream (for a takeover on another render).
    std::shared_ptr<ymio::SndhStream> stream() const noexcept { return stream_; }

private:
    std::shared_ptr<const YmTune> tune_;
    int subsong_;
    ymcore::ChipRenderer renderer_;  // the playback's own chip and output chain
    std::optional<ymio::YmPlayer> ym_;          // YM dump
    std::shared_ptr<ymio::SndhStream> stream_;  // SNDH: the running routine, which a later playback can take over
    std::optional<ymio::SndhPlayer> sndh_;  // SNDH: reads the stream's captured registers on the audio thread
    uint64_t samples_ = 0;  // tune samples played at 100 % (see samplesPlayed)
    uint32_t speedRest_ = 0;  // samples_ × 10000 remainder
    uint32_t speed_ = 10000;  // playback speed in hundredths of a percent
    uint64_t seekFrame_ = 0;  // frame of the last seek (shown while an SNDH reads up to it)
    bool restartSet_ = false;  // the stream told to start again at the end of the pass
    // Levels of the channels per sample (render), allocated with the playback; their lowest and highest since
    // takeLevels().
    std::vector<uint16_t> levels_;
    std::vector<float> side_;  // the side of the stereo width, as levels_
    bool panned_ = false;  // a pan is set: render in stereo
    // Lowest and highest 5-bit level of A, B, C since takeLevels()
    std::array<uint8_t, 3> levelLow_{31, 31, 31}, levelTop_{};
    // takeDigi: the writes of the volume registers in the frame being counted, its samples, what it found.
    std::array<uint32_t, 3> volCount_{};
    std::array<uint16_t, 3> volValues_{};
    uint32_t volSamples_ = 0;
    uint8_t digiSeen_ = 0;
    std::array<ScopeRing, 3> scope_{};  // scopes()
    uint32_t scopePos_ = 0;
    double scopeStep_ = 8, scopeAcc_ = 0;  // host samples per point, and those since the last point
};

}  // namespace stym::plugin
