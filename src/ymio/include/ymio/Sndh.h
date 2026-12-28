// STYM2149 — ymio: reading SNDH files by emulating the Atari
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// An SNDH is a 68000 routine: its init (load address, d0 = subsong) then its play (address + 8) at each replay tick.
// The AtariAudio 1.26 machine (MIT: Musashi 68000, MFP, STE DAC, blitter) runs them; its writes to the chip are
// captured with their time, then replayed by ymcore in the YM Player:
// - header: tags of AtariAudio's SndhRenderer::Load, read here with bounds; Ice-packed data decompressed by
//   iceDepack (Ice.h);
// - capture (SndhCapture): the machine advances one sample at a time at `rate` (by default clk/8 = 250 kHz, one
//   internal step of the chip per sample), like SndhRenderer::AudioRender (play every ComputeHostSamplePerTick
//   samples, MFP timers at each sample). A write from the play lands at the sample where it is called; a write from a
//   timer interrupt, at the next one (AtariAudio computes the sample before serving the timers). On interrupt exit,
//   the AtariAudio chip resets the tone edge of the voices whose period was written there as 0 or 1 ("square-sync"):
//   captured as a Ym2149::kToneEdgeReset command, after the writes of the interrupt. The STE DAC is read at each
//   sample, with the chip channels muted in the machine: its level changes are captured too;
// - stream (SndhStream): the capture runs in a worker thread, half a second ahead of playback, into a ring read
//   lock-free by the audio thread. Each Musashi instance has its own state (AtariAudio version, "thread safe"):
//   several streams can run at once.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "ymcore/ChipRenderer.h"
#include "ymengine/Sequence.h"

class AtariMachine;

namespace stym::ymio {

// AtariMachine::Startup under the one lock every ymio caller shares: Ym2149c::Reset draws the tone edges from a global
// generator (sRndSeed of ym2149c.cpp), so only one machine starts at a time (a SNDH capture and a CPU load measure on
// two threads included). Any thread.
void startMachine(AtariMachine& m, uint32_t rate);
// An AtariMachine built in zeroed memory (AtariAudio leaves members without an initial value: Ym2149c, SteDac), for an
// identical run each time, and its deleter (one for the SNDH capture and the CPU load measure). Not started.
struct AtariMachineDelete {
    void operator()(AtariMachine* m) const noexcept;
};
using AtariMachinePtr = std::unique_ptr<AtariMachine, AtariMachineDelete>;
AtariMachinePtr newAtariMachine();

// The SNDH header (big-endian 68000 code and text): "SNDH" at offset 12 (after the three BRA.W of init, exit and play
// at 0, 4 and 8), then four-letter tags with zero-terminated text or numbers, up to "HDNS".
inline constexpr int kSndhMaxSubsongs = 128;          // AtariAudio's kSubsongCountMax
inline constexpr size_t kSndhMaxName = 64;            // characters of a subsong's name read (!#SN)
inline constexpr uint32_t kSndhLoadAddress = 0x10002;  // AtariAudio's SNDH_UPLOAD_ADDR
inline constexpr size_t kSndhMaxSize = 4u << 20;       // memory of the machine (4 MB), load address included

// What the header tags say (TITL, COMM, RIPP, CONV, YEAR, ##, !#, the timer tags, TIME and FRMS).
struct SndhInfo {
    std::string title, composer, ripper, converter, year;
    std::string artist;  // an SC68's SCAN when its SCCN names another composer; empty otherwise
    int subsongs = 1;
    int defaultSubsong = 1;  // 1-based, like the subsong numbers passed to the init
    int tickRate = 50;      // TA, TB, TC, TD or !V: play calls per second
    char timer = 'C';       // timer of the tag (V: VBL); C by default
    bool timerTag = false;  // a timer tag read (without one, the play is called at the 50 Hz VBL)
    // Played at the VBL: a !V tag, or no timer tag.
    bool vbl() const noexcept { return timer == 'V' || !timerTag; }
    std::vector<uint32_t> frames;  // length of each subsong in ticks (FRMS, or TIME × tickRate); 0: unknown
    std::vector<std::string> names;  // name of each subsong (!#SN); empty when the file names none
};

// How the machine starts one subsong of an SC68 file (Sc68.h): `image` (the external replay, then the music
// data) loaded at `load`, the init called at `load` with these registers, the play at `load + 8`, `tickRate` times a
// second (at the VBL when `vbl`).
struct SndhStart {
    uint32_t load = kSndhLoadAddress;
    std::shared_ptr<const std::vector<uint8_t>> image;
    std::array<uint32_t, 8> d{};  // D0 to D7
    std::array<uint32_t, 7> a{};  // A0 to A6 (A7: the stack of the machine)
    int tickRate = 50;
    bool vbl = true;
};

// A parsed SNDH or SC68 file, read-only once built; shared (shared_ptr) between the message thread and the stream's
// worker.
struct SndhFile {
    // An SNDH, or an SC68 file played by the same machine.
    enum class Format : uint8_t { Sndh, Sc68 };
    Format format = Format::Sndh;
    SndhInfo info;
    bool packed = false;          // Ice-packed (an SC68: gzip or Ice)
    std::vector<uint8_t> image;   // unpacked file, loaded as is at kSndhLoadAddress (empty for an SC68)
    bool playPatched = false;     // its play entry jumps forward where its bra.w went back before the file
    std::vector<SndhStart> starts;  // an SC68: one per subsong; empty for an SNDH (its init at kSndhLoadAddress, d0
                                    // the subsong)
    // The start of subsong `subsong` (1-based) of an SC68, nullptr for an SNDH or a subsong out of range.
    const SndhStart* start(int subsong) const noexcept {
        return subsong >= 1 && size_t(subsong) <= starts.size() ? &starts[size_t(subsong - 1)] : nullptr;
    }
    // Calls of the play per second of a subsong (an SC68's tracks can each have their own), and whether it is
    // played at the VBL (SndhInfo::vbl).
    int tickRate(int subsong) const noexcept {
        const SndhStart* s = start(subsong);
        return s ? s->tickRate : info.tickRate;
    }
    bool vbl(int subsong) const noexcept {
        const SndhStart* s = start(subsong);
        return s ? s->vbl : info.vbl();
    }
};

// The file, or the reason it cannot be played (shown to the user).
struct SndhParseResult {
    std::optional<SndhFile> file;
    std::string error;
};

// True if the data looks like an SNDH (Ice-packed or not); parseSndh tells whether it is readable.
bool looksLikeSndh(std::span<const uint8_t> data) noexcept;
// Reads an SNDH (Ice unpacked, header tags read with bounds; a play entry that jumps backwards out of the file is
// patched). Pure function.
SndhParseResult parseSndh(std::span<const uint8_t> data);

// The default subsong and the subsong names written twice for every reader (Indus, 26/12/2026 09:36, « Ecrit
// les deux tags (maximum de compatibilité) »): "!#nn" and a zero byte, then "#!nn" of the SNDH 2.2 specification
// (default > 1 only); a zero byte to an even size; then, when a subsong is named, the tables "!#SN" (AtariAudio) and
// "#!SN" (the specification), a word per subsong each, the offset from its own tag of one zero-terminated name, the
// names once after both tables. To be placed at an even offset; `names` already in the Atari's characters.
std::vector<uint8_t> sndhSubsongTags(int defaultSubsong, int subsongs, const std::vector<std::string>& names);

// What a FLAG tag tells (SNDH 2.2) and its letters in the order of the specification: a, b, d the MFP timers,
// e the STE, g Digidrums, l the Microwire, y the YM2149 (always), 0 to 3 the DMA rates, S a stereo DMA sample. One
// function for the SNDH export, the Replay SNDH and the headers box.
struct SndhFlags {
    bool timer[3] = {false, false, false};  // A, B, D
    bool ste = false, digi = false, microwire = false;
    bool rate[4] = {false, false, false, false};
    bool stereo = false;
};
std::string sndhFlagLetters(const SndhFlags& f);

// Captured event, timed in cycles of the chip clock (2 MHz, that of AtariAudio).
struct SndhEvent {
    // Write: chip register or tone-edge command; Dac: new STE DAC level; Tick: a call of the play (counts frames);
    // Tone: a command of the STE's LMC1992 sent through the Microwire: reg kMicrowireBass or kMicrowireTreble
    // and value its data, 0 to 12 (2·value − 12 dB); or reg kMicrowireMaster, value 0 to 40 (2·value − 80
    // dB), kMicrowireRight or kMicrowireLeft, value 0 to 20 (2·value − 40 dB), or kMicrowireMixKind, value the mix
    // (1: the YM with the DMA sound, otherwise the DMA sound alone).
    enum class Kind : uint8_t { Write, Dac, Tick, Tone };
    static constexpr uint8_t kMicrowireBass = 1, kMicrowireTreble = 2, kMicrowireMaster = 3, kMicrowireRight = 4,
                             kMicrowireLeft = 5, kMicrowireMix = 0, kMicrowireMixKind = 8;
    uint64_t cycle = 0;  // time of the event in 2 MHz chip cycles
    Kind kind = Kind::Write;
    uint8_t reg = 0, value = 0;  // Write: register (0-13) and value, or Ym2149::kToneEdgeReset and voice (0-2)
    int16_t dac = 0;             // Dac: DAC output level (AtariAudio: 32 767 = chip full scale); value: the DMA
                                 // rate, bits 0-1 of $FF8921
    // Dac, as the STE plays it: the level of the left and right channel, each DMA sample at its own rate
    // (no 50 to 25 kHz averaging), the same byte on both in mono, the last one held when the DMA stops; byte × 64,
    // the LMC1992's volumes applied by the player. `dac` is
    // AtariAudio's mono level (left + right, 50 kHz averaged in pairs, 0 at the stop), kept for the oracle.
    int16_t left = 0, right = 0;
    uint32_t speed = 10000;      // Tick: the speed of the calls of the play, in hundredths of %
};

// A frame of the STE DMA sound that the routine started (SndhCapture::watchDma): the sample where the DMA
// began to read it, its addresses [start, end), the mode register ($FF8921: bits 0-1 the rate, bit 7 mono) and the
// control register ($FF8901: bit 1 loop); `id` the index of its bytes in SndhCapture::dmaBytes (the same bytes, the
// same id). A frame of one byte value (silence) or the DMA switched off: `id` -1.
struct SndhDmaFrame {
    uint64_t sample = 0;  // capture sample at which the frame began
    uint32_t start = 0, end = 0;
    uint8_t mode = 0, ctrl = 0;
    int id = -1;
};

// One subsong running in its own AtariAudio machine (see the file comment). Allocates; used by the worker thread of
// SndhStream, or directly (tests, offline tools). Not thread-safe.
class SndhCapture {
public:
    static constexpr uint32_t kDefaultRate = 250000;  // capture samples per second: one per internal step of the chip
    static constexpr uint64_t kClock = 2000000;  // the chip clock of the events' cycles (AtariAudio's YM at 2 MHz)
    // Writes kept at most per run() call (a routine that would loop on the chip); beyond that, counted.
    static constexpr size_t kMaxEventsPerRun = size_t(1) << 20;

    // Starts the machine, loads the SNDH and calls its init (up to 10 s of 68000 time, like AtariAudio).
    SndhCapture(const SndhFile& file, int subsong, uint32_t rate = kDefaultRate);
    ~SndhCapture();
    SndhCapture(const SndhCapture&) = delete;
    SndhCapture& operator=(const SndhCapture&) = delete;

    // False if the init or a play failed (crashed routine, or one that never returns): the capture stops there.
    bool ok() const noexcept { return ok_; }
    // Advances up to sample `until` (excluded), adding the events to `out`, in the order of their times.
    // False if the routine crashes.
    bool run(uint64_t until, std::vector<SndhEvent>& out);

    uint32_t rate() const noexcept { return rate_; }  // capture samples per second
    uint64_t sample() const noexcept { return sample_; }  // next sample to compute
    uint64_t ticks() const noexcept { return ticks_; }  // play calls made
    uint32_t samplesPerTick() const noexcept { return spt_; }  // samples between two play calls, at the current speed
    uint32_t samplesToTick() const noexcept { return inner_; }  // samples before the next play call (0: this one)
    // Calls of the play per second in percent of the SNDH's rate (the YM/MOD Player's Speed with Pitch Fixed),
    // from the next call on: the tempo changes, the timers of the routine (SID, digidrums, DMA) do not.
    void setSpeed(uint32_t centi) noexcept;  // hundredths of a percent, 10000 = 100 %
    uint32_t speed() const noexcept { return speed_; }
    // VBL replay of the Player: a play called at the VBL (SndhInfo::vbl) called at this VBL of the ST instead,
    // in frames per 1000 s (59960: 59.96 Hz), from the next call on; 0: the file's rate. A timer's play keeps its own.
    void setVbl(uint32_t milliHz) noexcept;
    uint32_t vbl() const noexcept { return vbl_; }
    uint64_t droppedEvents() const noexcept { return dropped_; }  // writes beyond kMaxEventsPerRun
    // The 68000 time of the play calls and of the timer interrupts from now on, in cycles rounded as the ST's bus
    // (AtariMachine::SetCycleCount): the load the exports show. The routines then run more slowly. (The chip's
    // synthesis is left out of every capture, its channels being muted: AtariMachine::SetSynth, O10.)
    void countCycles(bool on) noexcept;
    uint64_t countedCycles() const noexcept;
    // Byte of the emulated Atari's memory (routine variables, tests).
    uint8_t peek(uint32_t address);
    bool dacUsed() const noexcept { return dacUsed_; }  // the routine used the STE DAC at least once
    // Decodes a Microwire word as the STE sends it (the data bits under the mask, from bit 0 up, AtariAudio's
    // SteDac::MicrowireProceed): an LMC1992 bass or treble command gives its kind (SndhEvent::kMicrowireBass or
    // kMicrowireTreble) and data (above 12: 12, as Hatari's dmaSnd.c reads it; TO CONFIRM on an STE); otherwise 0.
    static std::pair<uint8_t, uint8_t> microwireTone(uint16_t data, uint16_t mask) noexcept;
    // The frames of the DMA sound, watched from the next sample on (the import of an SNDH): each frame the DMA
    // starts to read, its bytes kept once (at most kDmaBytesMax each, kDmaSamplesMax different ones; beyond, the
    // frames keep id -2).
    static constexpr size_t kDmaBytesMax = size_t(1) << 20;
    static constexpr size_t kDmaSamplesMax = 1024;
    void watchDma(bool on) noexcept { watchDma_ = on; }
    const std::vector<SndhDmaFrame>& dmaFrames() const noexcept { return dmaFrames_; }
    const std::vector<std::vector<int8_t>>& dmaBytes() const noexcept { return dmaBytes_; }
    // First internal step of the chip for sample s: 8 × ceil(s × 250 000 / rate).
    uint64_t cycleOf(uint64_t s) const noexcept;

private:
    // Called by the machine for each write to the chip ports (port 0: select, port 2: data) and after each exit from
    // a timer interrupt (AtariMachine::YM_OBSERVER_TIMER_IRQ_END).
    static void observe(void* user, uint8_t port, uint8_t value);
    // Adds a write event timed at sample stamp_ (counted in dropped_ beyond the budget of the run).
    void push(uint8_t reg, uint8_t value, SndhEvent::Kind kind = SndhEvent::Kind::Write);
    // Called by the machine before each Microwire command (AtariMachine::SetMicrowireObserver).
    static void observeMicrowire(void* user, uint16_t data, uint16_t mask);

    AtariMachinePtr machine_;
    std::vector<SndhEvent>* out_ = nullptr;  // destination of push(); null outside the init and run()
    std::vector<SndhEvent> pending_;  // writes of the init, returned by the first run()
    uint32_t rate_;
    uint32_t spt_ = 1;    // samples between two calls of the play
    uint32_t spt100_ = 1;  // the same at 100 %
    uint32_t speed_ = 10000;  // hundredths of a percent
    uint32_t vbl_ = 0;  // VBL replay rate in mHz (setVbl), 0: the file's
    uint32_t sptFile_ = 1;  // samples between two calls at the file's rate
    bool vblPlay_ = false;  // the file's play is called at the VBL
    uint32_t inner_ = 0;  // samples before the next play
    // sample_: next sample to compute; stamp_: sample at which the current writes are timed.
    uint64_t sample_ = 0, ticks_ = 0, stamp_ = 0, dropped_ = 0;
    size_t budget_ = 0;        // writes still accepted in this run()
    uint8_t selected_ = 0;     // register selected by the last write to the select port
    uint8_t tone_[6] = {};     // R0-R5 of the machine's chip (masked), for the "square-sync"
    uint8_t edgeReset_ = 0;    // voices to reset on exit from the current interrupt (bit v)
    bool inTimers_ = false;    // writes from timer interrupts (during ComputeNextSample)
    int16_t dac_ = 0, dacL_ = 0, dacR_ = 0;  // last DAC levels: mono (AtariAudio), left, right
    bool dacUsed_ = false;
    bool ok_ = false;  // init done and no crash so far
    uint32_t play_ = kSndhLoadAddress + 8;  // address of the play (an SC68: its load address + 8)
    // The DMA watched: its frames, their different bytes; on at the last sample, and where it read.
    void pollDma();
    bool watchDma_ = false, dmaOn_ = false;  // watchDma(); the DMA played at the last sample
    uint32_t dmaPtr_ = 0;  // DMA start address of the frame being played
    std::vector<SndhDmaFrame> dmaFrames_;
    std::vector<std::vector<int8_t>> dmaBytes_;
};

// Capture kept ahead in a worker thread, read without lock or allocation by a single reader (audio thread).
class SndhStream {
public:
    struct Options {
        uint32_t rate = SndhCapture::kDefaultRate;
        uint32_t capacity = 1u << 17;  // events of the ring (power of two)
        double lookahead = 0.5;        // lead of the capture over playback, in seconds
        uint32_t speed = 10000;        // speed of the play from the init, hundredths of % (SndhCapture::setSpeed)
        uint32_t vblMilliHz = 0;       // VBL replay from the init (SndhCapture::setVbl)
    };

    // Message thread: starts the worker thread (the machine is created and the init is called there).
    SndhStream(std::shared_ptr<const SndhFile> file, int subsong);
    SndhStream(std::shared_ptr<const SndhFile> file, int subsong, const Options& options);
    // Stops and waits for the worker thread.
    ~SndhStream();
    SndhStream(const SndhStream&) = delete;
    SndhStream& operator=(const SndhStream&) = delete;

    // Reader: passes to f, in order, the events timed before cycle `end`. True if the capture has reached `end` (all
    // these events are passed), false if it is late (the missing ones will come later, with their time in the past);
    // a crashed routine no longer delays anything.
    template <class F>
    bool consume(uint64_t end, F&& f) noexcept {
        const uint64_t ready = ready_.load(std::memory_order_acquire);
        const uint64_t tail = tail_.load(std::memory_order_acquire);
        uint64_t h = head_.load(std::memory_order_relaxed);
        for (; h < tail; ++h) {
            const SndhEvent& e = ring_[size_t(h & mask_)];
            if (e.cycle >= end) break;
            f(e);
        }
        head_.store(h, std::memory_order_release);
        reading_.store(end, std::memory_order_relaxed);
        return ready >= end;
    }
    // Offline only: waits until the capture reaches `end` (at most `timeoutMs`).
    bool waitFor(uint64_t end, int timeoutMs) const noexcept;

    bool failed() const noexcept { return failed_.load(std::memory_order_acquire); }
    // Reader: crashed routine and all its events passed to the reader.
    bool exhausted() const noexcept {
        return failed() && head_.load(std::memory_order_relaxed) == tail_.load(std::memory_order_acquire);
    }
    // Cycle up to which the ring is complete.
    uint64_t readyCycle() const noexcept { return ready_.load(std::memory_order_acquire); }
    // Any thread: the speed of the play (SndhCapture::setSpeed), taken by the capture at its next chunk of 10 ms; the
    // events captured ahead (lookahead) keep the old one.
    void setSpeed(uint32_t centi) noexcept { speed_.store(centi, std::memory_order_relaxed); }
    // Any thread: the VBL replay (SndhCapture::setVbl), taken as the speed is.
    void setVbl(uint32_t milliHz) noexcept { vbl_.store(milliHz, std::memory_order_relaxed); }
    // Any thread (Indus, 24/12/2026 19:12): a routine that falls silent at the end of its pass, `ticks` calls
    // of its play, starts again from its init there, again at each pass; the events go on in time. 0: it goes on.
    // A capture already beyond starts again at its next chunk.
    void restartAfter(uint64_t ticks) noexcept { restart_.store(ticks, std::memory_order_relaxed); }

private:
    // Worker thread: creates the capture, then keeps it `lookahead` ahead of reading_, in chunks of 10 ms, until
    // stop_ or a crash of the routine.
    void work();

    std::shared_ptr<const SndhFile> file_;
    int subsong_;
    Options options_;
    std::vector<SndhEvent> ring_;
    uint64_t mask_;  // ring size − 1
    // Free-running counters (index = counter & mask_): head_ is advanced by the reader only, tail_ by the worker
    // only; the ring holds tail_ - head_ events.
    std::atomic<uint64_t> head_{0}, tail_{0};
    std::atomic<uint64_t> ready_{0};    // cycle up to which all events are in the ring
    std::atomic<uint64_t> reading_{0};  // last cycle requested by the reader
    std::atomic<bool> failed_{false}, stop_{false};
    std::atomic<uint32_t> speed_{10000};
    std::atomic<uint32_t> vbl_{0};
    std::atomic<uint64_t> restart_{0};  // restartAfter()
    std::thread thread_;  // the worker (work())
};

// Where SndhPlayer writes the STE's DMA sound alone, as it adds it to the output (the DMA oscilloscope of the Player
// view, Indus, 12/11/2026 00:50): a ring of `size` samples, `mid` (left + right) / 2 and `side` (right − left)
// / 2, `pos` the next sample written (the oldest). Owned by the caller.
struct DacTap {
    float* mid = nullptr;  // `size` floats, owned by the caller
    float* side = nullptr;
    uint32_t size = 0;
    uint32_t pos = 0;
    void push(float left, float right) noexcept {
        mid[pos] = 0.5f * (left + right);
        side[pos] = 0.5f * (right - left);
        pos = pos + 1 < size ? pos + 1 : 0;
    }
};

// Playing a stream into a chip (audio thread, no allocation): writes replayed at their time, the bass and treble of
// the Microwire on the renderer's STE chain from the start of the 4 ms chunk that holds them, STE DAC level added at
// each sample (taken at the first internal step of the sample, as AtariAudio reads it at the output rate), in render
// units (32 768 = 1). A late capture does not lose music: the stream time stops until it arrives (the chip keeps its
// state), then resumes where it was.
class SndhPlayer {
public:
    explicit SndhPlayer(std::shared_ptr<SndhStream> stream) noexcept : stream_(std::move(stream)) {}

    // `offline`: offline render, which waits for the capture instead of stopping the stream time. `levels` (optional,
    // n entries): the 5-bit levels of the three channels of each sample rendered by the chip (ChipRenderer::render),
    // for the meters; left as they are for the silence of a skip.
    void render(ymcore::ChipRenderer& renderer, float* out, uint32_t n, bool offline,
                uint16_t* levels = nullptr) noexcept {
        renderImpl(renderer, out, nullptr, n, offline, levels);
    }
    // Stereo, as the STE plays it: the chip on both channels, the DMA's left and right levels on their
    // channel, each averaged over the time of the output sample (the DMA's 50 kHz kept, no sample skipped).
    void render(ymcore::ChipRenderer& renderer, float* left, float* right, uint32_t n, bool offline,
                uint16_t* levels = nullptr) noexcept {
        renderImpl(renderer, left, right, n, offline, levels);
    }
    // Resumes on another renderer (output settings changed): the stream continues where it is, the registers of the
    // old chip (pending writes included) are written into the new one at its current cycle.
    void moveTo(ymcore::ChipRenderer& from, ymcore::ChipRenderer& to) noexcept;
    // Seek forward: the events of the stream up to `cycle` are read without being played (the registers they
    // write kept, the ticks counted, the last DAC level kept), the output silent until the capture reaches it; the chip
    // then takes those registers at its current cycle and plays on from there. A cycle already read does nothing.
    void skipTo(uint64_t cycle) noexcept;
    bool skipping() const noexcept { return skip_ != 0; }
    // The DMA sound alone written into `tap` as the next renders add it; null: none.
    void setDacTap(DacTap* tap) noexcept { tap_ = tap; }
    // The DMA sound left out of the output (the Player view's voices cut); the tap and the meter keep it.
    void setDacMute(bool mute) noexcept { dacGain_ = mute ? 0.0f : 1.0f; }

    // The lowest and highest DAC level (the STE's DMA sound) of the samples rendered since the previous call, then
    // reset (low > top: none): the DMA meter of the Player view (Indus, 11/11/2026 05:24).
    void takeDacRange(int16_t& low, int16_t& top) noexcept {
        low = dacLow_;
        top = dacTop_;
        dacLow_ = INT16_MAX;
        dacTop_ = INT16_MIN;
    }
    uint64_t frames() const noexcept { return frames_; }      // replay ticks played
    uint32_t speed() const noexcept { return speed_; }        // speed of the last tick played
    uint64_t streamCycle() const noexcept { return read_; }   // stream cycle read so far
    uint64_t lostCycles() const noexcept { return lost_; }    // stream time stopped (late capture)
    const SndhStream& stream() const noexcept { return *stream_; }

    // Render chunk: 4 ms at most, so that the DAC levels of a chunk fit in dacQueue_.
    static constexpr uint32_t kMaxChunk = 256;

private:
    struct DacChange {
        uint64_t cycle;
        int16_t level, left, right;
        uint8_t rate;
    };
    // Both render(): `right` null for the mono render. Chunks of kMaxChunk: events of the chunk read from the stream,
    // the chip rendered between them, the DAC chain added.
    void renderImpl(ymcore::ChipRenderer& renderer, float* out, float* right, uint32_t n, bool offline,
                    uint16_t* levels) noexcept;
    void takeDac(const DacChange& d) noexcept {
        dac_ = d.level;
        dacL_ = d.left;
        dacR_ = d.right;
        dacRate_ = d.rate;
    }
    std::shared_ptr<SndhStream> stream_;
    DacTap* tap_ = nullptr;  // where the DMA sound alone is copied for the Player's oscilloscope; null: none
    float dacGain_ = 1.0f;   // 0 when the DMA voice is cut in the Player view, 1 otherwise
    int64_t offset_ = 0;  // stream cycle = render cycle + offset_
    uint64_t frames_ = 0, lost_ = 0;
    uint32_t speed_ = 10000;  // hundredths of a percent
    uint64_t read_ = 0;                // stream cycle read up to (end of the last chunk)
    uint64_t skip_ = 0;                // seek: stream cycle to reach (0: none)
    std::array<uint8_t, 14> held_{};   // seek: the registers written meanwhile (bit r of heldMask_)
    uint16_t heldMask_ = 0;  // registers in held_ (bit r)
    // A bass or treble command of the stream read and not yet applied: its data 0 to 12, -1 none.
    int toneBass_ = -1, toneTreble_ = -1;
    // Sends toneBass_/toneTreble_ to the STE chain.
    void applyTone(ymcore::ChipRenderer& renderer, bool glide) noexcept;
    void takeMicrowire(const SndhEvent& e) noexcept;  // keeps a Tone event's command for applyTone
    // The LMC1992's master, left and right volumes and mix, as their data: the TOS setting at the start.
    int lmcMaster_ = ymengine::kLmcMasterMax, lmcLeft_ = ymengine::kLmcSideMax, lmcRight_ = ymengine::kLmcSideMax,
        lmcMix_ = ymengine::kLmcMixYm;
    int16_t dac_ = 0;                         // DAC level of the current sample
    int16_t dacL_ = 0, dacR_ = 0;             // its left and right levels
    uint64_t dacAt_ = 0;                      // stereo: render cycle the box average has reached
    int16_t dacLow_ = INT16_MAX, dacTop_ = INT16_MIN;  // takeDacRange
    uint8_t dacRate_ = 2;                     // its DMA rate (index of ymengine::kDmaRateHz)
    // The two low-pass filters of the STE between the DAC and the LMC1992, with Output chain STE.
    ymcore::SteDmaFilter dmaLp_;
    double dmaLpHz_ = 0;  // host rate dmaLp_ and the shelves are prepared for, 0 off the STE chain
    // The rest of the STE chain for the DAC, which joins the YM after the chip renderer's filters: the same filters
    // (the pole where the YM is summed in, the coupling high-pass, the LMC1992 shelves) at the same settings.
    ymcore::FirstOrder dacMix_, dacHighPass_, dacBass_, dacTreble_;
    // The same chain for the right channel (stereo render).
    ymcore::SteDmaFilter dmaLpR_;
    ymcore::FirstOrder dacMixR_, dacHighPassR_, dacBassR_, dacTrebleR_;
    int dacBassDb_ = 0, dacTrebleDb_ = 0;  // shelf gains the DAC chain is set to
    std::array<DacChange, 2048> dacQueue_{};  // DAC changes of the current chunk, in time order
    size_t dacCount_ = 0;  // entries of dacQueue_ used
};

}  // namespace stym::ymio
