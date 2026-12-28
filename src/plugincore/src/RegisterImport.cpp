// STYM2149 — plugincore: import of YM and SNDH tunes as editable patterns
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// How the import runs. RegisterImport.h says what each stage decides (its file comment is the musical rule book);
// this file runs the stages in this order, and the separator lines below ("---- Frames read", "---- Notes"...)
// mark them:
//
// 1. Frames of a file (registerTune): the tune becomes a RegisterTune, one array of R0-R13 per replay tick.
//    - A YM file (ymio::YmFile): its frames as stored; its digidrums and timer effects (YM2, YM5, YM6) counted.
//    - An SNDH: its 68000 replay routine runs in AtariAudio's emulated Atari (ymio::SndhCapture) for the subsong's
//      length plus kLoopMarginSeconds, and reports each register write with its CPU cycle. The writes of the play
//      routine at each tick make the frame; the writes of the timer interrupts between two ticks are recognised as
//      effects (timerSid, timerFm, timerBuzzer..., digidrum hits, sync square) or counted as left out. The STE DMA
//      sound (dmaOf) and the Microwire commands are collected, and findRegisterLoop cuts the capture where it repeats.
//    The tracker importers (MaxYmImport.cpp, TTrakImport.cpp, ArkosImport.cpp...) build a RegisterTune themselves.
// 2. Frames read (decode): the registers of each frame become a Frame of three Chan (tone, noise, envelope, volume,
//    period), the periods counted at the clock of the machine the import plays on (kChipHz, set for each import by
//    MachineClock; thread_local, so that imports on two threads never share it).
// 3. Notes (findNotes, splitLong, allNotes): where each voice starts and ends a note, read from its frames alone.
// 4. Grid (guessRegisterGrid, wholeGrid, fractionalGrid, registerGridOf): the frames per step and the phase that put
//    the note starts on steps. The import box shows it and lets the user correct it; registerAccents feeds the
//    tempo guess (TempoGuess.cpp), which may replace it.
// 5. Free vibrato (findVibrato, takeOutVibratos): a vibrato that runs on across notes is taken out of the frames and
//    played by LFO 1 instead, where that saves instruments (vibratoPays).
// 6. Sounds (soundOf, groupSounds, instrumentOf): the frames of each note become a table of 128 steps; equal tables
//    share a sound, and beyond the instrument limit the closest sounds merge (distance).
// 7. Import (importRegisters, then convert): the notes placed on the steps of a Timeline, the steps cut into
//    patterns, a Song over them, the instruments, the Digidrum and DMA tracks and the voice mode, all written into
//    the NonParamState; what cannot be rendered counted (Counts) and turned into remarks. The RegisterLayout overload
//    of importRegisters is the same stage for a tune whose rows are known (a tracker's): the steps come from the
//    rows instead of a grid.
// 8. After the import (registerImportValues, registerImportMessage, appendRegisterImport): the parameter values the
//    caller applies, the lines of the alert, and several subsongs joined in one project.
//
// Threads: the editor runs stages 1 to 7 in an export worker (pluginui BackgroundJob, FileMenu.cpp), never on the
// audio thread; everything here allocates freely, and the only state written is the NonParamState passed in.

#include "plugincore/RegisterImport.h"

#include <algorithm>
#include <bitset>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <numeric>
#include <span>
#include <tuple>
#include <unordered_map>

#include "plugincore/Digidrum.h"
#include "plugincore/DmaSample.h"
#include "plugincore/Instruments.h"
#include "plugincore/Mapping.h"
#include "plugincore/SongCapture.h"
#include "plugincore/YmTune.h"
#include "ymcore/Ym2149.h"
#include "ymengine/Dma.h"
#include "ymengine/Pitch.h"
#include "ymio/Sndh.h"
#include "ymio/YmFile.h"
#include "ymseq/Pattern.h"
#include "ymseq/Tables.h"

namespace stym::plugin {

using ymengine::Generator;
using ymengine::SeqCmd;
using ymengine::seqCmd;

namespace {

// The clock of the machine the import plays on, to which the periods are brought: Atari ST, or Atari STE when
// the tune plays the DMA sound or the Microwire; set by importRegisters for the import in progress.
thread_local double kChipHz = ymcore::clocks::kAtariStfPal.hz();
// The clock of the periods of a tune: an Atari's, 2 MHz as the files and AtariAudio say, the ST (PAL) or the STE,
// is the machine's own, the periods kept as an ST or STE plays them (Indus, 11/11/2026 11:55); another one
// (a ZX Spectrum, an Amstrad CPC) brought to it.
double sourceHz(const RegisterTune& t) noexcept {
    for (const double atari : {2e6, ymcore::clocks::kAtariStfPal.hz(), ymcore::clocks::kAtariSte.hz()})
        if (std::abs(t.clockHz - atari) < 0.5) return kChipHz;
    return t.clockHz;
}
// For the length of an import: kChipHz on the machine of the tune.
struct MachineClock {
    double saved;
    explicit MachineClock(const RegisterTune& t) noexcept : saved(kChipHz) {
        kChipHz = (t.ste || !t.tones.empty() ? ymcore::clocks::kAtariSte : ymcore::clocks::kAtariStfPal).hz();
    }
    ~MachineClock() { kChipHz = saved; }
    MachineClock(const MachineClock&) = delete;
    MachineClock& operator=(const MachineClock&) = delete;
};
// kChipHz as the engine's master clock (a quarter of the machine's oscillator).
ymcore::MasterClock chipClock() noexcept { return {uint64_t(std::lround(kChipHz * 4)), 4}; }
constexpr int kTable = ymengine::kOrnamentSteps;  // frames of a table (one per step)
constexpr int kMinTonePeriod = 8;                 // below: above 15 kHz, no pitch heard
constexpr double kMinPitchHz = 20;                // an envelope slower than this is no buzzer
constexpr double kTimerCents = 8;                 // timer rate of a SID or FM Voice: offset left out (MFP)
constexpr double kOwnCents = 50;                   // a timer at its own rate: the others this far off a frame
constexpr int kGridCollide = 2;  // % of the notes that may share a step with the one before on their voice
constexpr int kPatternFrames = 384;               // frames of a pattern by default (64 steps of 6)
constexpr double kLegatoCents = 70;  // jump of a legato note
constexpr double kLegatoHold = 50;   // spread of its first 3 frames
constexpr double kSweepMinCents = 10;  // move of each frame of a sweep
// Bytes of an unrolled loop: 32 KB, as the XM import unrolls them.
constexpr size_t kUnrollBytes = 32 * 1024;

// A sample whose loop starts after its beginning (the engine loops whole parts): its attack and loop passes, at least
// `minBytes` long and at least one whole pass.
std::vector<int8_t> unrolledLoop(const std::vector<int8_t>& s, size_t loopStart, double minBytes) {
    std::vector<int8_t> out(s.begin(), s.begin() + std::ptrdiff_t(loopStart));
    do out.insert(out.end(), s.begin() + std::ptrdiff_t(loopStart), s.end());
    while (double(out.size()) < minBytes);
    return out;
}
constexpr uint32_t kCaptureRate = 50000;  // samples per second of the SNDH capture (the register state per tick only)
constexpr int kRatioMax = ymengine::kEnvRatioMax;

// Rounds halves up (-2.5 to -2), where std::lround rounds them away from zero.
int64_t roundTo(double x) noexcept { return int64_t(std::floor(x + 0.5)); }

// --------------------------------------------------------------------------------------------- Frames read
// Stage 2 (see the top of the file): the registers of each frame decoded into voices.
// One voice at one frame. Its tone period counts at kChipHz, the clock of the import's machine: an Atari tune's
// periods kept as written, those of another clock brought to it (sourceHz).
struct Chan {
    bool tone = false, noise = false, env = false;
    uint8_t vol = 0;  // fixed volume (bit 4 of R8-R10 apart)
    uint16_t tp = 0;  // tone period
    bool operator==(const Chan&) const = default;
};
// The registers of one replay tick, decoded: the three voices, then what they share (noise, envelope).
struct Frame {
    std::array<Chan, 3> ch{};
    uint8_t np = 1;          // noise period
    uint16_t ep = 0xffff;    // envelope period
    uint8_t shape = 0;       // R13
    bool restart = false;    // the envelope restarts at this frame
    bool envAlive = true;    // the envelope still moves or holds a level other than 0
    bool envAlive0 = true;   // the same, counting a tune that never restarts it from its first frame (a SID on it)
    std::array<TimerEffect, 3> fx{};  // timer effect of each voice, where the tune tells it
};

// Envelope shapes (R13): `repeating`, those that cycle and so play a pitch (a buzzer); `holdsHigh`, those that end
// held at the top level (11, 13), audible however long ago they started.
bool repeating(int shape) noexcept { return shape >= 8 && (shape & 1) == 0; }  // 8, 10, 12, 14
bool holdsHigh(int shape) noexcept { return shape == 11 || shape == 13; }
// Shape as the Shape R13 menu and Exx have it: 0 to 3 are 9, 4 to 7 are 15.
uint8_t menuShape(int shape) noexcept { return uint8_t(shape < 4 ? 9 : shape < 8 ? 15 : shape); }

// Pitch of a voice's square: clock / (16 × period), 0 when the tone is off or the period is under kMinTonePeriod.
// Pitch of the envelope: clock / (256 × ramps × EP) for a repeating shape (a sawtooth has one ramp per cycle, a
// triangle two), 0 for the others.
double toneHz(const Chan& a) noexcept { return a.tone && a.tp >= kMinTonePeriod ? kChipHz / (16.0 * a.tp) : 0; }
double envHz(const Frame& f) noexcept {
    return repeating(f.shape) ? kChipHz / (256.0 * ymengine::envelopeRamps(f.shape) * f.ep) : 0;
}
// The envelope plays a pitch under voice c (buzzer).
bool buzzer(const Frame& f, int c) noexcept { return f.ch[size_t(c)].env && envHz(f) >= kMinPitchHz; }

// Voice c makes a sound at this frame: on the envelope while the envelope is alive, otherwise a volume above 0
// with the tone (at a period that is heard) or the noise on. A timer effect of the voice changes the rule.
bool audible(const Frame& f, int c) noexcept {
    const Chan& a = f.ch[size_t(c)];
    switch (f.fx[size_t(c)].gen) {
    case Generator::Digidrum: return false;    // played by the Digidrum track
    case Generator::SyncBuzzer: return a.env;  // the timer restarts the envelope
    // The timer steps the volume, or the envelope (Mad Max's Masterblazer #10: shape 0 written once at the
    // start, the SID on it silent from then on).
    case Generator::Sid: return a.env ? f.envAlive0 : a.vol > 0;
    default: break;
    }
    if (a.env) return f.envAlive;
    return a.vol > 0 && ((a.tone && a.tp >= kMinTonePeriod) || a.noise);
}

// Pitch heard on voice c: the tone, otherwise a buzzer; 0 without one.
double pitchHz(const Frame& f, int c) noexcept {
    const double t = toneHz(f.ch[size_t(c)]);
    return t > 0 ? t : buzzer(f, c) ? envHz(f) : 0;
}

// The frames of a chip of the tune (0: the first).
std::vector<Frame> decode(const RegisterTune& t, int chip = 0) {
    const bool first = chip <= 0 || size_t(chip) > t.moreChips.size();
    const auto& frames = first ? t.frames : t.moreChips[size_t(chip - 1)].frames;
    const auto& restarts = first ? t.restart : t.moreChips[size_t(chip - 1)].restart;
    const auto& effects = first ? t.effects : t.moreChips[size_t(chip - 1)].effects;
    const double k = kChipHz / sourceHz(t);
    const size_t n = frames.size();
    std::vector<Frame> out(n);
    // Some dumps write R13 at nearly every frame where the envelope plays (a restart at every frame, a 50 Hz buzz):
    // only its changes of shape, and the frames where a voice takes the envelope, restart it then.
    size_t envFrames = 0, writes = 0;
    for (size_t i = 0; i < n; ++i) {
        const auto& r = frames[i];
        if ((r[8] | r[9] | r[10]) & 16) {
            ++envFrames;
            writes += i < restarts.size() && restarts[i];
        }
    }
    const bool storm = envFrames >= 50 && writes * 10 >= envFrames * 8;
    int64_t last = -1;  // frame of the last restart
    for (size_t i = 0; i < n; ++i) {
        const auto& r = frames[i];
        Frame& f = out[i];
        for (int c = 0; c < 3; ++c) {
            Chan& a = f.ch[size_t(c)];
            const int tp = r[size_t(2 * c)] | (r[size_t(2 * c + 1)] & 15) << 8;
            a.tp = uint16_t(std::clamp<int64_t>(roundTo(tp * k), 0, 4095));
            a.tone = !(r[7] >> c & 1);
            a.noise = !(r[7] >> (3 + c) & 1);
            a.env = (r[size_t(8 + c)] & 16) != 0;
            a.vol = r[size_t(8 + c)] & 15;
        }
        f.np = uint8_t(std::clamp<int64_t>(roundTo(std::max(1, r[6] & 31) * k), 1, 31));
        // A zero period: $FFFF in a YM file, as the YM Player plays it; 1 where the frames are what the chip
        // was written, as the chip plays it.
        const int ep = r[11] | r[12] << 8;
        f.ep = uint16_t(std::clamp<int64_t>(roundTo((ep ? ep : t.zeroEpSlowest ? 0xffff : 1) * k), 1, 65535));
        f.shape = r[13] & 15;
        f.restart = i < restarts.size() && restarts[i];
        if (i < effects.size()) f.fx = effects[i];
        if (storm && f.restart && i > 0) {
            const Frame& p = out[i - 1];
            bool taken = false;
            for (int c = 0; c < 3; ++c) taken = taken || (f.ch[size_t(c)].env && !p.ch[size_t(c)].env);
            f.restart = taken || f.shape != p.shape;
        }
        if (f.restart) last = int64_t(i);
        // (an R13 that a timer writes, left out, restarts it too: Tao's Sillystomp)
        if (first && i < t.frameKinds.size() &&
            (t.frameKinds[i] & (1u << RegisterTune::FxR13 | 1u << RegisterTune::FxSquareSync)))
            last = int64_t(i);
        const double ramp = 256.0 * f.ep / kChipHz;  // seconds of one ramp
        // (before the first restart, as from the first frame: Mad Max's Jochen, shape 0 written before it, the voice
        // taking that run-down envelope for silences)
        f.envAlive = repeating(f.shape) || holdsHigh(f.shape) ||
                     double(int64_t(i) - std::max<int64_t>(0, last)) / t.tickHz() < ramp;
        f.envAlive0 = f.envAlive;
    }
    return out;
}

// The frames of each chip of a tune, as many for each.
using Chips = std::vector<std::vector<Frame>>;

// Name of a voice in the remarks: A, B, C; A1... C2... where the tune has several chips.
std::string voiceName(int voice, int voices) {
    std::string s(1, char('A' + voice % 3));
    if (voices > 3) s += std::to_string(voice / 3 + 1);
    return s;
}

// --------------------------------------------------------------------------------------------- Notes
// Stage 3: where each voice starts and ends its notes.
struct Note {
    int voice = 0, start = 0, end = 0;  // frames [start, end)
    int step = 0, delay = 0;            // step of the attack and frames of Dxx
    int retrig = -1;                    // frame of an envelope restart merged from a second note (Rxx)
    int note = 60, fine = 0;            // NOTE/OCT (MIDI) and Fxx offset in cents
    int sound = -1;
    bool env = false;                   // plays the envelope
    uint8_t shape = 8;                  // Exx
    int known = -1;                     // MIDI note that a known row starts; -1: from the frames
    double lfoDepth = 0;                // its vibrato runs on from the note before: LFO 1 at this depth
    double lfoPhase = 0;                // and that start phase (turns: where the tune's cycle is at its attack)
    int vibStart = 0;                   // the step of its sound's chip vibrato its first frame plays (Vxx)
    int bank = 0;                       // the pitch table of the bank it plays (Mxx), from 1; 0: none
    int vol = 15;                       // VOL of its step: the steps its sound's volumes are taken down by
};

// Pitch of each frame of voice c in cents from A4 = 440 Hz (only their differences count), NaN without one.
std::vector<double> centsOf(const std::vector<Frame>& fr, int c) {
    std::vector<double> s(fr.size(), std::nan(""));
    for (size_t i = 0; i < fr.size(); ++i)
        if (const double hz = pitchHz(fr[i], c); hz > 0) s[i] = 1200 * std::log2(hz / 440);
    return s;
}

// A new note may start without a new attack (legato) at frame f of a note started at `start`: the pitch jumps by
// kLegatoCents or more, holds there for 3 frames (within kLegatoHold) and was not heard since `from` (the last attack,
// at most 12 frames back, where an arpeggio comes back to its own pitches); a vibrato or a slide never jumps that far
// from one frame to the next.
bool legato(const std::vector<double>& cents, int f, int start, int from) {
    const int n = int(cents.size());
    if (f <= start || f + 2 >= n) return false;
    const double a = cents[size_t(f)], b = cents[size_t(f - 1)];
    if (std::isnan(a) || std::isnan(b) || std::abs(a - b) < kLegatoCents) return false;
    for (int g = f + 1; g <= f + 2; ++g)
        if (std::isnan(cents[size_t(g)]) || std::abs(cents[size_t(g)] - a) > kLegatoHold) return false;
    for (int g = std::max(from, f - 12); g < f; ++g)
        if (!std::isnan(cents[size_t(g)]) && std::abs(cents[size_t(g)] - a) <= kLegatoHold) return false;
    return true;
}

// Steps of the grid where notes are looked for: `frames` frames from frame `offset`; 0 frames: no grid yet (the notes
// that guess it, from their attacks only).
struct Steps {
    int frames = 0, offset = 0;
    const std::vector<int>* starts = nullptr;  // or the frames where the steps of known rows start
    int legato = 0;  // fractional steps: notes split beyond a table (1), and at legato pitches too (2)
    // any: a grid is known; on: frame f is the first frame of a step.
    bool any() const noexcept { return frames > 0 || starts; }
    bool on(int f) const noexcept {
        if (starts) return std::binary_search(starts->begin(), starts->end(), f);
        return frames > 0 && ((f - offset) % frames + frames) % frames == 0;
    }
};

std::vector<Note> splitLong(const std::vector<Frame>& fr, const std::vector<Note>& notes, int c, Steps grid);

// The notes of voice c (see the file comment).
// The notes of voice c. split: also within a held sound (legato, jumps on a step, splitLong).
std::vector<Note> findNotesAs(const std::vector<Frame>& fr, int c, Steps grid, bool split) {
    std::vector<Note> notes;
    const int n = int(fr.size());
    std::vector<double> cents = centsOf(fr, c);
    // A frame of the envelope with no pitch between two with one (a kick: Antichrist's The Union, envelope period
    // 2551 for a frame, then 40 where 80 played before): the pitch of the frame after it, so that the jump is seen.
    for (int i = 1; i + 1 < n; ++i)
        if (std::isnan(cents[size_t(i)]) && !std::isnan(cents[size_t(i - 1)]) && !std::isnan(cents[size_t(i + 1)]) &&
            fr[size_t(i)].ch[size_t(c)].env && audible(fr[size_t(i)], c))
            cents[size_t(i)] = cents[size_t(i + 1)];
    auto close = [&](int start, int end) {
        Note x;
        x.voice = c;
        x.start = start;
        x.end = end;
        notes.push_back(x);
    };
    // Frame g plays another sound than g - 1: its mixer changes, or its pitch jumps.
    auto turns = [&](int g) {
        if (g < 1) return false;  // no frame before the first (a note from frame 0 read frame -1)
        const Chan& a = fr[size_t(g)].ch[size_t(c)];
        const Chan& b = fr[size_t(g - 1)].ch[size_t(c)];
        return a.tone != b.tone || a.noise != b.noise ||
               (!std::isnan(cents[size_t(g)]) && !std::isnan(cents[size_t(g - 1)]) &&
                std::abs(cents[size_t(g)] - cents[size_t(g - 1)]) >= kLegatoCents);
    };
    // Frame g goes on with a sweep of the note: its pitch has moved the same way at each of the frames before (two at
    // least, three where the note has them), by about as much each time (a factor of 2 at most from one to the next).
    // A replay that sweeps the period frame by frame (Indus, 04/11/2026, the start of David Whittaker's Advanced
    // Rugby Simulator, 200 cents a frame) jumps by more than a legato at each frame; on a step that is not a new note.
    auto sweeps = [&](int g, int start) {
        const int jumps = std::min(3, g - start);
        if (jumps < 2) return false;
        double prev = 0;
        for (int k = 0; k < jumps; ++k) {
            const double a = cents[size_t(g - k)], b = cents[size_t(g - k - 1)];
            if (std::isnan(a) || std::isnan(b)) return false;
            const double d = a - b;
            if (std::abs(d) < kSweepMinCents) return false;
            const bool turnsBack = (d > 0) != (prev > 0);
            if (k > 0 && (turnsBack || std::abs(prev) > 2 * std::abs(d) || std::abs(d) > 2 * std::abs(prev)))
                return false;
            prev = d;
        }
        return true;
    };
    // On a step, the pitch jumps to one that the note has not played in the frames before (a step of them, 8 at
    // least: an arpeggio plays all of its pitches within them), whether it holds there or not; not within a sweep.
    auto stepJump = [&](int g, int start) {
        if (!grid.on(g) || g < start + 2 || !turns(g) || std::isnan(cents[size_t(g)]) || sweeps(g, start)) return false;
        for (int h = std::max(start, g - std::max(grid.frames, 8)); h < g; ++h)
            if (!std::isnan(cents[size_t(h)]) && std::abs(cents[size_t(h)] - cents[size_t(g)]) <= kLegatoHold)
                return false;
        return std::abs(cents[size_t(g)] - cents[size_t(g - 1)]) >= kLegatoCents;
    };
    // Frame g plays from the envelope where g - 1 played its volume (or the reverse), or with another mixer.
    auto mixTurn = [&](int g) {
        if (g < 1) return false;
        const Chan& a = fr[size_t(g)].ch[size_t(c)];
        const Chan& b = fr[size_t(g - 1)].ch[size_t(c)];
        return a.env != b.env || a.tone != b.tone || a.noise != b.noise;
    };
    // Frame g plays another SID waveform than g - 1 (its levels against the top).
    auto sidTurn = [&](int g) {
        if (g < 1) return false;
        const TimerEffect& a = fr[size_t(g)].fx[size_t(c)];
        const TimerEffect& b = fr[size_t(g - 1)].fx[size_t(c)];
        return a.gen == Generator::Sid && b.gen == Generator::Sid && (a.steps != b.steps || a.wave != b.wave);
    };
    // The volume of frames f - k to f - 1 the same, without the envelope.
    auto steadyBefore = [&](int f, int k) {
        if (f < k + 1) return false;
        const Chan& p = fr[size_t(f - 1)].ch[size_t(c)];
        for (int g = f - k; g < f - 1; ++g) {
            const Chan& q = fr[size_t(g)].ch[size_t(c)];
            if (q.env || q.vol != p.vol || !audible(fr[size_t(g)], c)) return false;
        }
        return true;
    };
    // From frame f on, the volume goes on rising to two steps above the frame before f within k frames, without
    // falling.
    auto risesOn = [&](int f, int k) {
        const int from = fr[size_t(f - 1)].ch[size_t(c)].vol;
        int last = from;
        for (int g = f; g < std::min(n, f + k); ++g) {
            const Chan& q = fr[size_t(g)].ch[size_t(c)];
            if (q.env || q.vol < last || !audible(fr[size_t(g)], c)) return false;
            last = q.vol;
            if (last >= from + 2) return true;
        }
        return false;
    };
    bool in = false;
    int start = 0, peak = 0, hard = 0;  // hard: the last attack that was not a legato
    for (int f = 0; f <= n; ++f) {
        if (f == n || !audible(fr[size_t(f)], c)) {
            if (in) close(start, f);
            in = false;
            continue;
        }
        const Chan& x = fr[size_t(f)].ch[size_t(c)];
        int attack = in ? -1 : f;  // frame of a new attack
        if (in) {
            const Chan& p = fr[size_t(f - 1)].ch[size_t(c)];
            // The envelope restarts under the voice (not where it restarts again at the next frame: some replays
            // write R13 a frame before their note; nor at the end of a click of 3 frames at most that the note plays
            // before its envelope).
            if (x.env && fr[size_t(f)].restart && !(f + 1 < n && fr[size_t(f + 1)].restart)) {
                bool click = f - start <= 3;
                for (int g = start; g < f && click; ++g) click = !fr[size_t(g)].ch[size_t(c)].env;
                if (!click) attack = f;
            }
            // The volume jumps back up after a decay (not the rise of an attack); the frame before it starts the note
            // when it already plays another sound after a steady one (a click of noise, or of another pitch, at the
            // same volume; not an arpeggio, whose every frame turns).
            else if (!x.env && !p.env && f >= start + 2 && x.vol >= p.vol + 2 && p.vol + 3 <= peak)
                attack = f - 1 >= start + 3 && turns(f - 1) && !turns(f - 2) ? f - 1 : f;
            // The volume rises again slowly after it held low, decayed from the note's peak (Indus, 06/12/2026 04:42,
            // Starray's voices B and C swell from 10 to 15 a step at a time, a frame or three each, at the
            // same pitch; held as one note, they made a chain of instruments as long as the tune): a new note, on
            // the step at or up to two frames before the rise.
            else if (!x.env && !p.env && f >= start + 8 && x.vol == p.vol + 1 && p.vol + 3 <= peak &&
                     steadyBefore(f, 6) && risesOn(f, 6)) {
                attack = f;
                for (int g = f; g >= f - 2 && g > start; --g)
                    if (split && grid.on(g)) attack = g;
            }
            // Noise comes in after 3 frames without it, at the loudest volume of the note (a click of noise at the
            // attack; not the noise that a drum lets in again as it decays).
            else if (!x.env && x.vol >= peak && f >= start + 3 && x.noise && !p.noise &&
                     !fr[size_t(f - 2)].ch[size_t(c)].noise && !fr[size_t(f - 3)].ch[size_t(c)].noise)
                attack = f;
            // On a step, the voice goes from its volume to the envelope or back, or its mixer changes at the same
            // pitch, after two steady frames: a new note (Indus, 09/11/2026 07:56: every note detected); one
            // that plays two frames at least (not the click of noise that a drum plays before its sample, the note
            // of the step coming after it: Mad Max's Turrican 2 #4).
            else if (split && grid.on(f) && f >= start + 2 && mixTurn(f) && !mixTurn(f - 1) &&
                     !mixTurn(f - 2) && f + 1 < n && audible(fr[size_t(f + 1)], c))
                attack = f;
            // Anywhere, the pitch jumps and the mixer changes at the same frame after two steady frames (an attack
            // with a click of noise a frame before the step, Blue Nun's Gnurk Intro).
            else if (grid.any() && f >= start + 2 && mixTurn(f) && !std::isnan(cents[size_t(f)]) &&
                     !std::isnan(cents[size_t(f - 1)]) &&
                     std::abs(cents[size_t(f)] - cents[size_t(f - 1)]) >= kLegatoCents && !turns(f - 1) &&
                     !turns(f - 2))
                attack = f;
            // A SID whose waveform turns and holds the new one (Cerror's Salvator, 15 10 12 14 then 15 15 11 13
            // as its volume falls): a new note, an instrument playing one waveform; after two frames of the one before.
            else if (f >= start + 2 && f + 1 < n && sidTurn(f) && !sidTurn(f - 1) && !sidTurn(f + 1) &&
                     fr[size_t(f + 1)].fx[size_t(c)].gen == Generator::Sid)
                attack = f;
        }
        // A long note whose last frame or two already play the next note's pitch (Starray's voices B and C:
        // the routine sets the new period two frames before the attack): the next note starts at that pitch, so that
        // the long note ends as the others of its sound do, not with a pitch of its own for each interval to the
        // next note (beyond a table's length only; once the grid is known, which the note starts guess; where the
        // attack swells from those frames' volume, a step at a time, not where it strikes after them; never under a
        // timer effect, whose phase would move: Tao's Heftig).
        if (attack >= 0 && in && grid.any() && attack - start > kTable && !std::isnan(cents[size_t(attack)]))
            for (int k = 1; k <= 2; ++k) {
                const int g = attack - k;
                const Chan& e = fr[size_t(g)].ch[size_t(c)];
                const Chan& at = fr[size_t(attack)].ch[size_t(c)];
                if (g < start + 3 || std::isnan(cents[size_t(g)]) || std::isnan(cents[size_t(g - 1)]) ||
                    std::abs(cents[size_t(g)] - cents[size_t(attack)]) > kLegatoHold || e.env || at.env ||
                    fr[size_t(g)].fx[size_t(c)].gen != Generator::Chip ||
                    fr[size_t(attack)].fx[size_t(c)].gen != Generator::Chip ||
                    at.vol > e.vol + 1)
                    break;
                if (std::abs(cents[size_t(g)] - cents[size_t(g - 1)]) >= kLegatoCents) {
                    attack = g;
                    break;
                }
            }
        if (attack >= 0) {
            if (in) close(start, attack);
            in = true;
            start = hard = attack;
            peak = attack < f && !fr[size_t(attack)].ch[size_t(c)].env ? fr[size_t(attack)].ch[size_t(c)].vol : 0;
        } else if (split && (grid.frames > 0 || grid.legato > 1) && (stepJump(f, start) || legato(cents, f, start, hard))) {
            // (a grid of fractional steps too, its step starts known: Starray's subsong 4, Zombi's subsong 1)
            // On a step, or a frame or two after one (the first frames of a note often jump around its pitch).
            int at = -1;
            for (int g = f; g >= f - 2 && at < 0; --g)
                if (g >= start + 2 && grid.on(g)) at = g;
            if (at >= 0) {
                close(start, at);
                start = at;
                peak = 0;
                for (int g = at; g < f; ++g)
                    if (!fr[size_t(g)].ch[size_t(c)].env) peak = std::max<int>(peak, fr[size_t(g)].ch[size_t(c)].vol);
            }
        }
        if (!x.env) peak = std::max<int>(peak, x.vol);
    }
    if (!split) return notes;
    return splitLong(fr, notes, c, grid);
}

// Notes within a held sound: on a grid of whole steps; on one of fractional steps, only where the import
// picks them (grid.legato).
std::vector<Note> findNotes(const std::vector<Frame>& fr, int c, Steps grid) {
    return findNotesAs(fr, c, grid, grid.frames > 0 || grid.legato > 0);
}

// A note longer than a table that does not hold still goes on as a new note at its last step within the table (not
// under the envelope, which a new note would restart).
std::vector<Note> splitLong(const std::vector<Frame>& fr, const std::vector<Note>& notes, int c, Steps grid) {
    std::vector<Note> out;
    for (Note x : notes) {
        while (x.end - x.start > kTable) {
            int at = x.start + kTable;
            while (at > x.start + 1 && !grid.on(at)) --at;
            const Frame& f = fr[size_t(at)];
            if (f.ch[size_t(c)].env && f.fx[size_t(c)].gen != Generator::SyncBuzzer) break;
            bool holds = true;
            const Frame& h = fr[size_t(at - 1)];
            const TimerEffect& ht = h.fx[size_t(c)];
            for (int g = at; g < x.end && holds; ++g) {
                const Frame& q = fr[size_t(g)];
                const TimerEffect& qt = q.fx[size_t(c)];
                holds = q.ch[size_t(c)] == h.ch[size_t(c)] && (!q.ch[size_t(c)].noise || q.np == h.np) &&
                        qt.gen == ht.gen && qt.wave == ht.wave && std::abs(qt.hz - ht.hz) <= 0.002 * ht.hz;
            }
            if (holds) break;
            Note head = x;
            head.end = at;
            out.push_back(head);
            x.start = at;
        }
        out.push_back(x);
    }
    return out;
}

// The notes of the three voices of one chip, voice after voice (each voice's in time order).
std::vector<Note> allNotes(const std::vector<Frame>& fr, Steps grid) {
    std::vector<Note> notes;
    for (int c = 0; c < 3; ++c) {
        std::vector<Note> v = findNotes(fr, c, grid);
        notes.insert(notes.end(), v.begin(), v.end());
    }
    return notes;
}

// --------------------------------------------------------------------------------------------- Free vibrato
// Stage 5 (it runs after the grid of stage 4, whose helpers follow it in this file).
// A vibrato that runs on from note to note (Indus, 03/11/2026, David Whittaker's Beyond the Ice Palace): its
// cycle of P frames goes on across the attacks, so that each note starts it at another point and the tables of the
// notes, one for each point, outgrow the instruments (658 sounds for that tune, 82 without its vibrato). Found on a
// voice, it is taken out of the frames of its notes and played by LFO 1 of their instruments, Retrig Off: a triangle
// or a sine of P frames, its start phase putting it on the frames of the tune, its depth that of each note (a replay
// moves the period by a share of it: the higher the note, the more cents). The cycle of a replay may lose a frame
// now and then (that tune's, a frame every 500 or so): each note takes it at the shift, in whole frames, that fits
// its frames, the shift of the note before when it fits as well; the notes of a sound at one shift share an
// instrument.
struct FreeVibrato {
    bool on = false;
    int period = 0;    // frames of a cycle in the tune
    double cycle = 0;  // frames of a cycle of LFO 1: a little longer where the replay loses frames of it
    ymengine::LfoShape shape = ymengine::LfoShape::Triangle;
    double phase = 0;          // turns at frame 0 of the tune
    double amp = 1;            // the LFO's shape times this is closest to the cycle
    std::vector<double> wave;  // the tune's cycle frame by frame, about -1 to 1 (up: a higher pitch)
};
using Vibratos = std::array<FreeVibrato, 3>;
// The free vibrato of each voice of the tune, chip after chip (empty: none).
using VoiceVibratos = std::vector<FreeVibrato>;
// The vibrato taken out of a voice at a frame: the depth of LFO 1 for its note in cents (0: none) and its start
// phase, in frames of the cycle.
struct VibratoFrame {
    float depth = 0;
    int phase = 0;
};
using VibratoDepths = std::vector<std::array<VibratoFrame, 3>>;

// The engine's shapes (EngineImpl lfoValue), -1 to 1, at phase p in turns.
double lfoShape(ymengine::LfoShape shape, double p) noexcept {
    p -= std::floor(p);
    if (shape == ymengine::LfoShape::Sine) return std::sin(p * 6.283185307179586);
    return p < 0.25 ? 4 * p : p < 0.75 ? 2 - 4 * p : 4 * p - 4;
}

constexpr int kVibMinFrames = 64;      // frames of the notes that show it, at least
constexpr int kVibMinNote = 12;        // frames of a note that shows it, at least (a cycle at least)
constexpr double kVibCorr = 0.9;       // correlation of a note's frames with the cycle, for a note that follows it
constexpr double kVibShare = 0.4;      // of the frames of the notes of a cycle or more, in notes that follow it
constexpr double kVibMinDepth = 4;     // cents on either side, for a note to play it
constexpr double kVibShapeError = 0.2; // the LFO's shape at its farthest from the cycle, in shares of its depth
constexpr double kVibSameShift = 1.05; // the shift of the note before, if its error is at most this times the best
constexpr double kVibGap = 90;         // cents between two pitches of a note's table (an arpeggio), at least
constexpr double kVibDrift = 0.3;      // a note whose first and last cycles differ by this share of its depth slides
constexpr double kVibSlideFit = 4;     // a note slides where that divides the error of its fit by this, at least

// The depths LFO 1 plays: half octaves of depth from kVibMinDepth (4, 6, 8, 11, 16, 23, 32, 45, 64, 91 cents...),
// within 19 % of each note's own, so that the notes of a sound at nearby pitches share an instrument.
double vibratoDepth(double d) noexcept {
    return std::round(kVibMinDepth * std::exp2(std::round(2 * std::log2(d / kVibMinDepth)) / 2));
}

// The pitches of a note's table that its frames play (an arpeggio's notes; one for a plain note): the frames' cents
// sorted and cut where two of them lie kVibGap or more apart. The group of each frame; their number.
int pitchGroups(const std::vector<double>& a, std::vector<int>& group) {
    std::vector<size_t> order(a.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return a[x] < a[y]; });
    group.assign(a.size(), 0);
    int g = 0;
    for (size_t i = 0; i < order.size(); ++i) {
        if (i > 0 && a[order[i]] - a[order[i - 1]] >= kVibGap) ++g;
        group[order[i]] = g;
    }
    return a.empty() ? 0 : g + 1;
}

// Least squares of y on the columns of x (one row per sample): the coefficients and the sum of the squared errors;
// false when the columns do not stand apart.
bool leastSquares(const std::vector<std::vector<double>>& x, const std::vector<double>& y, std::vector<double>& beta,
                  double& sse) {
    const size_t m = x.empty() ? 0 : x[0].size();
    std::vector<std::vector<double>> a(m, std::vector<double>(m + 1, 0));
    for (size_t r = 0; r < x.size(); ++r)
        for (size_t i = 0; i < m; ++i) {
            for (size_t j = 0; j < m; ++j) a[i][j] += x[r][i] * x[r][j];
            a[i][m] += x[r][i] * y[r];
        }
    for (size_t i = 0; i < m; ++i) {
        size_t piv = i;
        for (size_t k = i + 1; k < m; ++k)
            if (std::abs(a[k][i]) > std::abs(a[piv][i])) piv = k;
        if (std::abs(a[piv][i]) < 1e-9) return false;
        std::swap(a[i], a[piv]);
        for (size_t k = 0; k < m; ++k) {
            if (k == i) continue;
            const double q = a[k][i] / a[i][i];
            for (size_t j = i; j <= m; ++j) a[k][j] -= q * a[i][j];
        }
    }
    beta.assign(m, 0);
    for (size_t i = 0; i < m; ++i) beta[i] = a[i][m] / a[i][i];
    sse = 0;
    for (size_t r = 0; r < x.size(); ++r) {
        double e = y[r];
        for (size_t i = 0; i < m; ++i) e -= x[r][i] * beta[i];
        sse += e * e;
    }
    return true;
}

// Plain tone heard on voice c at frame f (no timer, no buzzer), in cents from A4; NaN otherwise.
double plainCents(const Frame& q, int c) noexcept {
    const Chan& a = q.ch[size_t(c)];
    if (q.fx[size_t(c)].gen != Generator::Chip || !a.tone || a.tp < kMinTonePeriod || a.vol == 0) return std::nan("");
    return 1200 * std::log2(kChipHz / (16.0 * a.tp) / 440);
}

// The free vibrato of voice c, if its notes show one: in the notes of a cycle or more, each frame's offset from the
// mean of the whole cycles of its note, in shares of the note's largest; each note shifted onto a cycle of P frames
// (that of a triangle at first, then the median of the notes so shifted, twice), the place of each frame in it
// being (frame + shift) modulo P. A cycle on which most frames lie, that notes start at three places of it at least
// (where every note starts at the same place, its tables already play it), close enough to a triangle or a sine.
FreeVibrato findVibrato(const std::vector<Frame>& fr, const std::vector<Note>& notes, int c, uint32_t rate) {
    FreeVibrato out;
    const int n = int(fr.size());
    std::vector<double> cents(static_cast<size_t>(n));
    for (int f = 0; f < n; ++f) cents[size_t(f)] = plainCents(fr[size_t(f)], c);
    const int pMin = std::max(3, int(std::ceil(rate / ymengine::kLfoMaxHz)));
    const int pMax = std::min(48, int(std::floor(rate / ymengine::kLfoMinHz)));
    struct Shown {
        int start = 0, shift = 0;
        std::vector<double> d;  // offsets of its frames, shares of its depth
    };
    double bestFit = 0;
    std::vector<double> bestCycle;
    for (int P = pMin; P <= pMax; ++P) {
        std::vector<Shown> shown;
        size_t frames = 0;
        for (const Note& x : notes) {
            if (x.voice != c) continue;
            const int whole = std::min(x.end, n) - x.start;
            if (whole < std::max(P, kVibMinNote)) continue;
            if (std::any_of(cents.begin() + x.start, cents.begin() + x.start + whole, [](double q) { return std::isnan(q); }))
                continue;
            // Each frame's offset from the mean of its pitch of the table.
            std::vector<double> a(cents.begin() + x.start, cents.begin() + x.start + whole), off(a.size());
            std::vector<int> group;
            const int groups = pitchGroups(a, group);
            std::vector<double> gs(size_t(groups), 0), gn(size_t(groups), 0);
            for (size_t j = 0; j < a.size(); ++j) {
                gs[size_t(group[j])] += a[j];
                ++gn[size_t(group[j])];
            }
            double depth = 0;
            std::vector<double> gd(size_t(groups), 0);  // largest offset of each pitch
            for (size_t j = 0; j < a.size(); ++j) {
                off[j] = a[j] - gs[size_t(group[j])] / gn[size_t(group[j])];
                gd[size_t(group[j])] = std::max(gd[size_t(group[j])], std::abs(off[j]));
                depth = std::max(depth, std::abs(off[j]));
            }
            if (depth < kVibMinDepth) continue;
            if (whole >= 2 * P) {  // a slide: its first cycle and its last are apart
                double first = 0, last = 0;
                for (int j = 0; j < P; ++j) {
                    first += off[size_t(j)];
                    last += off[size_t(whole - P + j)];
                }
                if (std::abs(first - last) / P > kVibDrift * depth) continue;
            }
            Shown w;
            w.start = x.start;
            for (size_t j = 0; j < off.size(); ++j)  // in shares of the depth at its pitch (in cents, higher at a lower one)
                w.d.push_back(gd[size_t(group[j])] > 0 ? off[j] / gd[size_t(group[j])] : 0.0);
            frames += w.d.size();
            shown.push_back(std::move(w));
        }
        if (int(frames) < std::max(kVibMinFrames, 4 * P) || shown.size() < 4) continue;
        // Each note shifted where it follows the cycle best (a triangle at first, then the median of the notes that
        // follow it, twice) and how closely (correlation).
        std::vector<double> cycle(static_cast<size_t>(P));
        for (int k = 0; k < P; ++k) cycle[size_t(k)] = lfoShape(ymengine::LfoShape::Triangle, double(k) / P);
        std::vector<bool> good(shown.size(), false);
        for (int pass = 0; pass < 3; ++pass) {
            std::vector<std::vector<double>> at(static_cast<size_t>(P));
            for (size_t i = 0; i < shown.size(); ++i) {
                Shown& w = shown[i];
                const size_t m = w.d.size();
                double dm = 0;
                for (const double q : w.d) dm += q;
                dm /= double(m);
                double best = -2;
                for (int k = 0; k < P; ++k) {
                    double cm = 0;
                    for (size_t j = 0; j < m; ++j) cm += cycle[(size_t(w.start + k) + j) % size_t(P)];
                    cm /= double(m);
                    double sxy = 0, sxx = 0, syy = 0;
                    for (size_t j = 0; j < m; ++j) {
                        const double x = w.d[j] - dm, y = cycle[(size_t(w.start + k) + j) % size_t(P)] - cm;
                        sxy += x * y;
                        sxx += x * x;
                        syy += y * y;
                    }
                    const double r = sxx > 0 && syy > 0 ? sxy / std::sqrt(sxx * syy) : 0;
                    if (r > best + 1e-9) {
                        best = r;
                        w.shift = k;
                    }
                }
                good[i] = best >= kVibCorr;
                if (good[i])
                    for (size_t j = 0; j < m; ++j) at[(size_t(w.start + w.shift) + j) % size_t(P)].push_back(w.d[j]);
            }
            if (std::any_of(at.begin(), at.end(), [](const std::vector<double>& v) { return v.empty(); })) break;
            for (int k = 0; k < P; ++k) {
                std::vector<double>& v = at[size_t(k)];
                std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() / 2), v.end());
                cycle[size_t(k)] = v[v.size() / 2];
            }
        }
        // The cycle again from the notes that follow it, each with its own level and scale (by least squares
        // against the cycle: a note of part of a cycle has neither the mean nor the largest offset of a whole one),
        // twice; then from -1 at its lowest, its mean at 0.
        for (int pass = 0; pass < 2; ++pass) {
            std::vector<std::vector<double>> at(static_cast<size_t>(P));
            for (size_t i = 0; i < shown.size(); ++i) {
                if (!good[i]) continue;
                const Shown& w = shown[i];
                const size_t m = w.d.size();
                double sx = 0, sy = 0, sxx = 0, sxy = 0;
                for (size_t j = 0; j < m; ++j) {
                    const double x = cycle[(size_t(w.start + w.shift) + j) % size_t(P)];
                    sx += x;
                    sy += w.d[j];
                    sxx += x * x;
                    sxy += x * w.d[j];
                }
                const double var = sxx - sx * sx / double(m);
                if (var <= 1e-9) continue;
                const double scale = (sxy - sx * sy / double(m)) / var, level = (sy - scale * sx) / double(m);
                if (scale <= 1e-9) continue;
                for (size_t j = 0; j < m; ++j)
                    at[(size_t(w.start + w.shift) + j) % size_t(P)].push_back((w.d[j] - level) / scale);
            }
            if (std::any_of(at.begin(), at.end(), [](const std::vector<double>& v) { return v.empty(); })) break;
            for (int k = 0; k < P; ++k) {
                std::vector<double>& v = at[size_t(k)];
                std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() / 2), v.end());
                cycle[size_t(k)] = v[v.size() / 2];
            }
            double mean = 0;
            for (const double q : cycle) mean += q / P;
            const double low = *std::min_element(cycle.begin(), cycle.end()) - mean;
            if (low >= -1e-9) break;
            for (double& q : cycle) q = (q - mean) / -low;
        }
        size_t fit = 0, notesFit = 0;
        std::vector<int> starts(size_t(P), 0);
        for (size_t i = 0; i < shown.size(); ++i) {
            if (!good[i]) continue;
            ++notesFit;
            fit += shown[i].d.size();
            ++starts[size_t(shown[i].start + shown[i].shift) % size_t(P)];
        }
        const double share = double(fit) / double(frames);
        if (int(fit) < std::max(kVibMinFrames, 4 * P) || notesFit < 4 || share < kVibShare) continue;
        if (std::count_if(starts.begin(), starts.end(), [](int k) { return k > 0; }) < 3) continue;
        if (double(fit) > bestFit * 1.02) {  // a multiple of the cycle fits no better
            bestFit = double(fit);
            bestCycle = std::move(cycle);
        }
    }
    if (bestCycle.empty()) return out;
    // The LFO closest to the cycle: shape and phase (720 steps of a turn), at the depth that fits it best.
    const int P = int(bestCycle.size());
    double bestErr = HUGE_VAL;
    for (const ymengine::LfoShape shape : {ymengine::LfoShape::Triangle, ymengine::LfoShape::Sine})
        for (int k = 0; k < 720; ++k) {
            const double ph = k / 720.0;
            double sm = 0, ss = 0;
            for (int i = 0; i < P; ++i) {
                const double x = lfoShape(shape, ph + double(i) / P);
                sm += bestCycle[size_t(i)] * x;
                ss += x * x;
            }
            if (ss <= 0 || sm <= 0) continue;
            const double depth = sm / ss;
            double err = 0;
            for (int i = 0; i < P; ++i)
                err = std::max(err, std::abs(bestCycle[size_t(i)] - depth * lfoShape(shape, ph + double(i) / P)));
            if (err / depth < bestErr) {
                bestErr = err / depth;
                out.shape = shape;
                out.phase = ph;
                out.amp = depth;
            }
        }
    if (bestErr > kVibShapeError) return FreeVibrato{};
    out.on = true;
    out.period = P;
    out.wave = bestCycle;
    return out;
}

// The free vibratos of the three voices, taken out of the frames of the notes that play them, each at its own depth
// and shift (its frames' pitch against the vibrato, by least squares; those that hold their pitch better without it:
// a note without vibrato keeps its frames). LFO 1 runs from frame f0 (the first step) at the cycle that follows the
// shifts of the notes (a steady loss of frames: their slope over the tune), each note starting it at its own phase;
// the depth and phase of each frame taken out.
Vibratos takeOutVibratos(std::vector<Frame>& fr, const std::vector<Note>& notes, uint32_t rate, int f0,
                         VibratoDepths& depths) {
    Vibratos vib;
    depths.assign(fr.size(), {});
    for (int c = 0; c < 3; ++c) {
        vib[size_t(c)] = findVibrato(fr, notes, c, rate);
        FreeVibrato& v = vib[size_t(c)];
        if (!v.on) continue;
        struct Taken {
            int start, end, shift;
            double depth;
        };
        std::vector<Taken> taken;
        int last = 0;  // shift of the note before
        for (const Note& x : notes) {
            if (x.voice != c) continue;
            const int end = std::min(x.end, int(fr.size()));
            std::vector<double> a, tp;  // cents and period of the plain frames
            std::vector<int> at;
            for (int f = x.start; f < end; ++f)
                if (const double q = plainCents(fr[size_t(f)], c); !std::isnan(q)) {
                    a.push_back(q);
                    tp.push_back(fr[size_t(f)].ch[size_t(c)].tp);
                    at.push_back(f);
                }
            const int k = int(a.size());
            if (k < 3) continue;
            // Per shift, on the periods (a replay adds steps of the cycle to the period, as many at each pitch of an
            // arpeggio): the pitches of the table (one level each), a slide from a cycle on and the cycle's steps;
            // the error of the fit.
            std::vector<int> group;
            const int groups = pitchGroups(a, group);
            const double mid = 0.5 * (at.front() + at.back());
            const size_t P = size_t(v.period);
            auto wave = [&](int f, int sh) { return v.wave[size_t(f + sh) % P]; };
            std::vector<double> unit(P, 0), err(P, HUGE_VAL);
            int best = -1;
            std::vector<double> beta;
            // A slide only where it fits the frames far better (it would take a part of a short note's cycle).
            for (const bool slope : {false, true}) {
                if (slope && k < v.period) break;
                std::vector<double> unitS(P, 0), errS(P, HUGE_VAL);
                int bestS = -1;
                std::vector<std::vector<double>> xs(size_t(k), std::vector<double>(size_t(groups + (slope ? 2 : 1)), 0));
                for (int sh = 0; sh < v.period; ++sh) {
                    for (int i = 0; i < k; ++i) {
                        std::vector<double>& row = xs[size_t(i)];
                        std::fill(row.begin(), row.end(), 0.0);
                        row[size_t(group[size_t(i)])] = 1;
                        if (slope) row[size_t(groups)] = (at[size_t(i)] - mid) / v.period;
                        row.back() = -wave(at[size_t(i)], sh);
                    }
                    double sse = 0;
                    if (!leastSquares(xs, tp, beta, sse) || beta.back() <= 0) continue;
                    unitS[size_t(sh)] = beta.back();
                    errS[size_t(sh)] = sse;
                    if (bestS < 0 || sse < errS[size_t(bestS)]) bestS = sh;
                }
                if (bestS >= 0 && (best < 0 || errS[size_t(bestS)] * kVibSlideFit < err[size_t(best)])) {
                    unit = std::move(unitS);
                    err = std::move(errS);
                    best = bestS;
                }
            }
            if (best < 0) continue;
            const int sh = err[size_t(last)] <= err[size_t(best)] * kVibSameShift + 1e-9 ? last : best;
            const double u = unit[size_t(sh)];
            // Its frames without the cycle, which must hold their pitch better; LFO 1's depth in cents at the note's
            // middle period.
            std::vector<double> flatTp(static_cast<size_t>(k));
            for (int i = 0; i < k; ++i) flatTp[size_t(i)] = double(roundTo(tp[size_t(i)] + u * wave(at[size_t(i)], sh)));
            double raw = 0, flat = 0;
            for (int i = 1; i < k; ++i) {
                raw += std::abs(tp[size_t(i)] - tp[size_t(i - 1)]);
                flat += std::abs(flatTp[size_t(i)] - flatTp[size_t(i - 1)]);
            }
            if (flat >= raw) continue;
            std::vector<double> sorted = tp;
            std::nth_element(sorted.begin(), sorted.begin() + std::ptrdiff_t(k / 2), sorted.end());
            const double depth = 1200 / std::log(2.0) * u * v.amp / sorted[size_t(k / 2)];
            if (depth < kVibMinDepth) continue;
            last = sh;
            taken.push_back({x.start, end, sh, depth});
            for (int i = 0; i < k; ++i)
                fr[size_t(at[size_t(i)])].ch[size_t(c)].tp = uint16_t(std::clamp(flatTp[size_t(i)], 1.0, 4095.0));
        }
        // The loss of frames: the slope of the shifts (unwrapped from note to note) over the frames, by least squares.
        const int P = v.period;
        double drift = 0;
        if (taken.size() >= 2) {
            double u = taken[0].shift, sx = 0, sy = 0, sxx = 0, sxy = 0;
            for (size_t i = 0; i < taken.size(); ++i) {
                if (i > 0) {
                    const double d = taken[i].shift - taken[i - 1].shift;
                    u += d - P * std::round(d / P);
                }
                const double x = taken[i].start;
                sx += x;
                sy += u;
                sxx += x * x;
                sxy += x * u;
            }
            const double k = double(taken.size()), var = sxx - sx * sx / k;
            if (var > 0) drift = std::clamp((sxy - sx * sy / k) / var, -0.05, 0.05);
        }
        v.cycle = P / (1 + drift);
        for (const Taken& t : taken) {
            // LFO 1 at the note's attack where the tune's cycle is, to a frame of it.
            const double ph = v.phase + double(t.start + t.shift) / P - double(t.start - f0) / v.cycle;
            const int at = int(std::lround((ph - std::floor(ph)) * P)) % P;
            for (int f = t.start; f < t.end; ++f) depths[size_t(f)][size_t(c)] = {float(vibratoDepth(t.depth)), at};
        }
    }
    return vib;
}

// A note plays the free vibrato of its voice, at the depth and phase taken out of most of its frames.
void markVibratoNotes(std::vector<Note>& notes, const Vibratos& vib, const VibratoDepths& depths) {
    for (Note& x : notes) {
        const FreeVibrato& v = vib[size_t(x.voice)];
        if (!v.on) continue;
        std::unordered_map<int, int> count;
        int all = 0;
        for (int f = x.start; f < x.end && f < int(depths.size()); ++f, ++all) {
            const VibratoFrame& q = depths[size_t(f)][size_t(x.voice)];
            ++count[int(std::lround(q.depth)) * 128 + q.phase];
        }
        int most = 0, key = 0;
        for (const auto& [d, k] : count)
            if (d >= 128 && (k > most || (k == most && d < key))) {
                most = k;
                key = d;
            }
        x.lfoDepth = 2 * most > all ? key / 128 : 0;
        x.lfoPhase = 2 * most > all ? double(key % 128) / v.period : 0;
    }
}

// Best phase for steps of s frames and the share of the note starts on a step there.
std::pair<int, int> phaseOf(const std::vector<Note>& notes, int s) {
    std::vector<int> count(size_t(s), 0);
    for (const Note& x : notes) ++count[size_t(x.start % s)];
    const int phase = int(std::max_element(count.begin(), count.end()) - count.begin());
    return {phase, notes.empty() ? 100 : int(int64_t(count[size_t(phase)]) * 100 / int64_t(notes.size()))};
}

// Stage 4 helpers (the grid). Steps per pattern for steps of s frames: about kPatternFrames frames, a multiple of 16
// steps (a 4/4 bar in sixteenths), 16 to ymseq::kSteps.
int defaultPatternSteps(int s) {
    const int k = int(roundTo(double(kPatternFrames) / s / 16));
    return std::clamp(k * 16, 16, ymseq::kSteps);
}

// The grid of whole steps of s frames at the phase that puts the most note starts on a step (the offset made
// negative when a note starts before that phase), with its default pattern length.
RegisterGrid gridFor(const std::vector<Note>& notes, int s) {
    RegisterGrid g;
    g.framesPerStep = s;
    const auto [phase, aligned] = phaseOf(notes, s);
    g.aligned = aligned;
    g.offset = phase;
    for (const Note& x : notes)
        if (x.start < phase) g.offset = phase - s;  // the tune starts within the first step
    g.stepsPerPattern = defaultPatternSteps(s);
    g.notes = int(notes.size());
    return g;
}

// Integer division rounded towards minus infinity, for b > 0 (a groove may start before frame 0).
int floorDiv(int64_t a, int64_t b) noexcept { return int(a >= 0 ? a / b : -((-a + b - 1) / b)); }

// Steps of a fractional length: F frames for every n steps, 2 to 16 steps, each of 2 to kGridMaxFrames
// frames. A note start s is on a step when some k has floor((k F + c) / n) = s, that is (c - n s) mod F < n: the
// starts counted by (n s) mod F, then the c that the most of them suit. The longest steps that put as many starts on
// a step, less 3 %, give the grid (shorter ones, which divide them, put the same starts on a step).
// With `onlyF` and `onlyN`: that cycle alone, whatever its share.
RegisterGrid fractionalGrid(const std::vector<Note>& notes, int onlyF = 0, int onlyN = 0) {
    RegisterGrid best;
    best.aligned = 0;
    if (notes.empty()) return best;
    struct Try {
        int F, n, c, aligned;
    };
    std::vector<Try> tries;
    int first = INT32_MAX;
    for (const Note& x : notes) first = std::min(first, x.start);
    for (int n = 2; n <= ymengine::kGrooveSteps; ++n)
        for (int F = 2 * n + 1; F < kGridMaxFrames * n; ++F) {
            if (std::gcd(F, n) != 1 || (onlyN && (n != onlyN || F != onlyF))) continue;
            std::vector<int> count(size_t(F), 0);
            for (const Note& x : notes) ++count[size_t((int64_t(n) * x.start) % F)];
            // (c - x) mod F < n: the bins c - n + 1 to c, around the circle.
            int window = 0;
            for (int i = 0; i < n; ++i) window += count[size_t((F - i) % F)];
            int bestC = 0, bestOn = window;
            for (int c = 1; c < F; ++c) {
                window += count[size_t(c)] - count[size_t((c - n + F) % F)];
                if (window > bestOn) bestOn = window, bestC = c;
            }
            tries.push_back({F, n, bestC, int(int64_t(bestOn) * 100 / int64_t(notes.size()))});
        }
    int top = 0;
    for (const Try& t : tries) top = std::max(top, t.aligned);
    const Try* pick = nullptr;
    for (const Try& t : tries)
        if (t.aligned >= top - 3 && (!pick || int64_t(t.F) * pick->n > int64_t(pick->F) * t.n)) pick = &t;
    if (!pick) return best;
    best.grooveFrames = pick->F;
    best.grooveSteps = pick->n;
    // The first step at or before the first note: c moved back by whole cycles.
    int c = pick->c;
    while (floorDiv(c, pick->n) > first) c -= pick->F;
    while (floorDiv(int64_t(c) + pick->F, pick->n) <= first) c += pick->F;
    best.grooveStart = c;
    best.framesPerStep = pick->F / pick->n;
    best.offset = floorDiv(c, pick->n);
    best.aligned = pick->aligned;
    best.notes = int(notes.size());
    // Patterns of whole groove cycles (the groove starts again with each pattern: another length would drift from
    // the tune by a frame a pattern), the closest to kPatternFrames frames; in bars of 4/4 (16 steps; Indus,
    // 13/11/2026 22:48: « la grande majorité est en 4/4 ») when the cycle divides them.
    const double P = double(pick->F) / pick->n;
    const int unit = std::lcm(16, pick->n) <= 64 ? std::lcm(16, pick->n) : pick->n;
    best.stepsPerPattern = std::clamp(int(roundTo(kPatternFrames / P / unit)) * unit, unit,
                                      ymseq::kSteps / unit * unit);
    return best;
}

// --------------------------------------------------------------------------------------------- Sounds
// Stage 6: the frames of each note as a table, the tables grouped into sounds, the sounds as instruments.
// One step of a table.
struct Step {
    int8_t semis = 0, per = 0;
    int8_t env = 0;  // ENV row: the envelope period of the frame, in semitones above the note's (Chip Voice)
    int8_t envPer = 0;  // EPR row: what ENV's semitones leave of that period, in period units (+: longer)
    int16_t tmr = 0;    // TMR row: the timer's rate in cents from the sound's own rate
    int8_t sdp = 0;     // SDP row: the SID's levels below 15 moved from those of the sound's wave
    int8_t bfm = 0;     // BFM row: the buzzer FM's semitones moved from those of the sound's steps
    uint8_t vol = 15, mix = 1, noise = 0;
    uint8_t gen = 0;  // GEN row: 0 the generator of the sound, 1 Chip Voice, 2 SID Voice, 3 Sync Buzzer, 4 FM Voice
    bool operator==(const Step&) const = default;
};
// What an instrument plays.
struct Sound {
    Generator gen = Generator::Chip;
    uint16_t ep = 0;      // Chip Voice: envelope period of the note (0: no envelope); Sync Buzzer not tuned: its own
    bool tuned = true;    // Sync Buzzer: the envelope at the note × ratio / ratioD, shifted by envFine cents
    uint8_t ratio = 1, ratioD = 1;
    int8_t envFine = 0;
    bool pad = false;     // Sync Buzzer: YM Pad
    bool fixedEp = false;  // Sync Buzzer of an SNDH timer: the period the tune writes, the ENV and EPR rows its
                           // changes, not following the pitch of the table
    // Timer effects of a tracker's tune: SID (its waveform, the volume of each step at volume 15, played at
    // the note × sidRatio), sync buzzer (the R13 shapes written in turn at each restart) or FM (the multiple of
    // the note's frequency of each step, or with fmSemis its semitones above the note, played at the note ×
    // sidRatio).
    bool sid = false, buzz = false, fm = false, fmSemis = false;
    std::vector<uint8_t> wave;
    std::vector<uint8_t> envSemis;  // sync buzzer: each step's envelope period in semitones above the note's
    bool syncSq = false;            // Chip Voice: the square restarted by the timer at the note × sidRatio
    int shapeB = -1;                // sync buzzer: Timer B's shape (-1: none) and its cents off the first
    double centsB = 0;
    double sidRatio = 1;
    bool sidHold = false;     // the SID at the note × sidRatio, not following the table (its arpeggio, its vibrato)
    bool squareHold = false;  // the table plays the SID's pitch, the square holds the note's
    // The timer at its own rate, interrupts per second, the TMR row its changes; the table plays the square's
    // pitch: a timer that neither follows the note nor holds it (720 Tune 1). 0: none.
    double timerHz = 0;
    std::vector<Step> table;
    // A note longer than its table whose frames beyond it repeat: the steps of one cycle, which an instrument
    // chained at the end of the table plays in Loop (`looping`, the chained one); `link`: that instrument (1 to 255).
    std::vector<Step> loop;
    bool looping = false;
    uint16_t link = 0;
    // A note longer than its table whose frames beyond it neither hold nor repeat (Lotus's Eternal: a tune played
    // legato under one envelope for a minute): its frames beyond the table, kTable at a time, each played by an
    // instrument chained at the end of the one before, in Hold.
    std::vector<std::vector<Step>> chain;
    ymengine::TrackLfo lfo;  // LFO 1: the free vibrato of the voice, off without one
    int chipVib = 0;         // chip vibrato: its cycle among the tune's, from 1; 0: none
    uint8_t shape = 8;
    double tp0 = 0;       // tone period of the note it comes from (PER in cents)
    int64_t weight = 0;   // frames played
    int first = INT_MAX;  // first frame played
    // Everything but the tables and the bookkeeping (tp0, weight, first) equal: only then can two sounds share an
    // instrument, their tables compared step by step.
    bool sameKind(const Sound& o) const noexcept {
        return gen == o.gen && ep == o.ep && tuned == o.tuned && ratio == o.ratio && ratioD == o.ratioD &&
               envFine == o.envFine && pad == o.pad && fixedEp == o.fixedEp && sid == o.sid && buzz == o.buzz && fm == o.fm && wave == o.wave &&
               fmSemis == o.fmSemis && envSemis == o.envSemis && syncSq == o.syncSq && shapeB == o.shapeB &&
               centsB == o.centsB &&
               sidRatio == o.sidRatio && sidHold == o.sidHold && squareHold == o.squareHold && lfo == o.lfo &&
               timerHz == o.timerHz && chipVib == o.chipVib;
    }
};

// FNV-1a hash of what makes a sound: its kind (sameKind's fields) and the first `len` steps of its table. groupSounds
// indexes every start of every table by it, so that a table equal to another, or to the start of a longer one, is
// found at once (a match is then checked field by field).
uint64_t hashOf(const Sound& s, size_t len, bool withVol = true) noexcept {
    uint64_t h = 1469598103934665603ull;
    auto mixIn = [&](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mixIn(uint64_t(s.gen) | uint64_t(s.ep) << 8 | uint64_t(s.ratio) << 24 | uint64_t(s.pad) << 32 |
          uint64_t(s.ratioD) << 33 | uint64_t(uint8_t(s.envFine)) << 41 | uint64_t(s.tuned) << 49 |
          uint64_t(s.sid) << 50 | uint64_t(s.buzz) << 51 | uint64_t(s.sidHold) << 52 | uint64_t(s.squareHold) << 53 |
          uint64_t(s.fm) << 54 | uint64_t(s.fmSemis) << 55 | uint64_t(s.fixedEp) << 56 | uint64_t(s.syncSq) << 57);
    mixIn(uint64_t(std::llround(s.sidRatio * 1000)));
    mixIn(uint64_t(std::llround(s.timerHz * 10)));
    if (s.chipVib) mixIn(uint64_t(s.chipVib) << 20 ^ 0x1782);
    if (s.shapeB >= 0) mixIn(uint64_t(s.shapeB) << 32 ^ uint64_t(std::llround(s.centsB * 10 + 100000)));
    if (s.lfo.on)
        mixIn((uint64_t(s.lfo.shape) | uint64_t(std::llround(s.lfo.depth * 1000)) << 8) ^
              (uint64_t(std::llround(s.lfo.phase * 1e6)) << 32) ^ (uint64_t(std::llround(s.lfo.hz * 1000)) << 20));
    for (const uint8_t w : s.wave) mixIn(w);
    for (const uint8_t w : s.envSemis) mixIn(uint64_t(w) | 1ull << 8);
    for (size_t i = 0; i < len; ++i) {
        const Step& x = s.table[i];
        mixIn(uint64_t(uint8_t(x.semis)) | uint64_t(uint8_t(x.per)) << 8 | uint64_t(withVol ? x.vol : 0) << 16 |
              uint64_t(x.mix) << 24 | uint64_t(x.noise) << 32 | uint64_t(x.gen) << 38 | uint64_t(i + 1) << 40);
        if (x.env || x.envPer || x.tmr || x.sdp || x.bfm)
            mixIn(uint64_t(uint8_t(x.env)) | uint64_t(uint8_t(x.envPer)) << 8 | uint64_t(uint16_t(x.tmr)) << 16 |
                  uint64_t(uint8_t(x.sdp)) << 32 | uint64_t(uint8_t(x.bfm)) << 48 | uint64_t(i + 1) << 40);
    }
    return h;
}

// Pitch in cents of step x of a table played on a note of tone period tp0 (as the engine computes it).
double stepCents(const Step& x, double tp0) noexcept {
    const double p = std::floor(tp0 * std::pow(2.0, -x.semis / 12.0) + 0.5) + x.per;
    return 1200 * std::log2(tp0 / std::max(1.0, p));
}

// Cost per frame of playing the notes of `a` with the table of `b` (b's last step held beyond its end): a step of
// volume counts 1, 10 cents 1 up to 3 (a wrong pitch costs the same however far it is), another mixer 4, a step of
// noise period 1; a different generator or envelope much more.
double distance(const Sound& a, const Sound& b) {
    double d = 0;
    if (a.gen != b.gen) d += 1000;
    if (a.ratio != b.ratio || a.ratioD != b.ratioD || a.envFine != b.envFine || a.tuned != b.tuned || a.pad != b.pad)
        d += 30;
    if (a.sid != b.sid || a.buzz != b.buzz || a.fm != b.fm || a.fmSemis != b.fmSemis || a.wave != b.wave ||
        a.sidRatio != b.sidRatio ||
        a.sidHold != b.sidHold || a.squareHold != b.squareHold)
        d += 30;
    if (a.shapeB != b.shapeB) d += 30;  // Timer B: another shape, or none; its cents by their tenths
    else if (a.centsB != b.centsB) d += std::min(30.0, std::abs(a.centsB - b.centsB));
    if (a.timerHz != b.timerHz)  // another own rate, by its semitones (another kind of timer: 30)
        d += (a.timerHz > 0 && b.timerHz > 0) ? std::min(30.0, 10 * std::abs(12 * std::log2(a.timerHz / b.timerHz))) : 30;
    if (!(a.lfo == b.lfo)) d += 30;  // the free vibrato of another voice, or none
    if (a.chipVib != b.chipVib) d += 30;  // another chip vibrato, or none
    if (a.ep != b.ep) d += (a.ep && b.ep) ? 40 * std::abs(std::log2(double(a.ep) / b.ep)) : 200;
    const double tp0 = a.tp0 > 0 ? a.tp0 : 500;
    for (size_t i = 0; i < a.table.size(); ++i) {
        const Step& x = a.table[i];
        const Step& y = b.table[std::min(i, b.table.size() - 1)];
        d += std::abs(x.vol - y.vol) + (x.mix != y.mix ? 4 : 0) + (x.gen != y.gen ? 4 : 0) +
             std::min(3.0, std::abs(stepCents(x, tp0) - stepCents(y, tp0)) / 10) + std::abs(x.noise - y.noise) +
             std::min(3, std::abs(x.env - y.env)) +   // a semitone of envelope period 1, up to 3
             (x.envPer != y.envPer ? 1 : 0) +         // an EPR offset 1
             std::min(3, std::abs(x.tmr - y.tmr) / 10) +  // 10 cents of the timer 1, up to 3
             std::min(3, std::abs(x.sdp - y.sdp)) +       // a level of the SID's depth 1, up to 3
             std::min(3, std::abs(x.bfm - y.bfm));        // a semitone of the buzzer FM 1, up to 3
    }
    return d / double(std::max<size_t>(1, a.table.size()));
}

// --------------------------------------------------------------------------------------------- Remarks
// What the import counts while it converts, for the lines of the end-of-import alert ("Not as in the tune").
struct Counts {
    int preroll = 0, merged = 0, clamped = 0, epChanged = 0, longer = 0, retrigLost = 0, outOfRange = 0;
    int buzzSquare = 0, buzzEp = 0;  // timer effects
};

// A timer effect that becomes a generator of the instrument: SID Voice, Sync Buzzer or FM Voice.
bool timerGen(Generator g) noexcept { return g == Generator::Sid || g == Generator::SyncBuzzer || g == Generator::Fm; }
// GEN row value of a generator: 1 Chip Voice, 2 SID Voice, 3 Sync Buzzer, 4 FM Voice.
uint8_t genCode(Generator g) noexcept {
    return uint8_t(g == Generator::Sid ? ymengine::SeqGen::Sid
                   : g == Generator::SyncBuzzer ? ymengine::SeqGen::SyncBuzzer
                   : g == Generator::Fm ? ymengine::SeqGen::Fm
                                        : ymengine::SeqGen::Chip);
}
// The reverse: the generator of a GEN row value (1 to 4).
Generator genOf(uint8_t code) noexcept {
    using ymengine::SeqGen;
    return code == uint8_t(SeqGen::Sid)          ? Generator::Sid
           : code == uint8_t(SeqGen::SyncBuzzer) ? Generator::SyncBuzzer
           : code == uint8_t(SeqGen::Fm)         ? Generator::Fm
                                                 : Generator::Chip;
}

// N / D (1 to kRatioMax) and fine tune in cents closest to the ratio r, the smallest D first; false beyond
// ymengine::kEnvFineMax cents.
bool envRatio(double r, uint8_t& n, uint8_t& d, int8_t& cents) noexcept {
    double best = HUGE_VAL;
    for (int dd = 1; dd <= kRatioMax; ++dd) {
        const int64_t nn = roundTo(r * dd);
        if (nn < 1 || nn > kRatioMax) continue;
        const double ct = 1200 * std::log2(r * dd / double(nn));
        if (std::abs(ct) < std::abs(best) - 0.5) {
            best = ct;
            n = uint8_t(nn);
            d = uint8_t(dd);
        }
    }
    if (!(std::abs(best) <= ymengine::kEnvFineMax)) return false;
    cents = int8_t(roundTo(best));
    return true;
}

// A timer ratio within 1 % of 1, or within kTimerCents of N / D (D up to 4: 1/2, 2/3, 3/2, 2...), becomes it: the
// timer of the tune, whose rate the MFP rounds, plays that interval.
double snapRatio(double r) noexcept {
    if (std::abs(r - 1) < 0.01) return 1;
    for (int d = 1; d <= 4; ++d) {
        const double n = std::round(r * d);
        if (n >= 1 && std::abs(1200 * std::log2(r * d / n)) <= kTimerCents) return n / d;
    }
    return r;
}

// Base note, fine tune and table of a note; its sound.
Sound soundOf(const std::vector<Frame>& fr, Note& x, double a4, const ymengine::NoteTable& noteTable, Counts& counts,
              const ymengine::TrackLfo& vibrato) {
    const int c = x.voice;
    const int len = std::min(x.end - x.start, kTable);
    Sound s;
    if (x.lfoDepth > 0 && vibrato.on) {  // its frames without the free vibrato, which LFO 1 plays
        s.lfo = vibrato;
        s.lfo.depth = x.lfoDepth;
        s.lfo.phase = x.lfoPhase;
    }
    // Timer effects: the first frame of the note with a SID, a sync buzzer or an FM timer gives their
    // settings, the first frame of the note its generator.
    // A note whose frames play two timer effects in turn (Modmate's Donkey Kong: a SID, a sync buzzer every other
    // frame): those of the one it plays most.
    int fxAt = -1;
    {
        std::array<int, 8> count{};
        Generator most = Generator::Chip;
        for (int f = x.start; f < x.end; ++f)
            if (const Generator g = fr[size_t(f)].fx[size_t(c)].gen; timerGen(g)) {
                const int n = ++count[size_t(g) & 7];
                if (most == Generator::Chip || n > count[size_t(most) & 7]) most = g;
            }
        // A SID whose step count changes within the note (Frequent's Vexation: one frame of 3 steps, then 2): the
        // count it plays longest.
        int steps = -1;
        if (most == Generator::Sid) {
            std::array<int, 17> n{};
            for (int f = x.start; f < x.end; ++f)
                if (const TimerEffect& t = fr[size_t(f)].fx[size_t(c)]; t.gen == Generator::Sid)
                    ++n[std::min<size_t>(t.steps, 16)];
            steps = int(std::max_element(n.begin(), n.end()) - n.begin());
        }
        for (int f = x.start; f < x.end && fxAt < 0; ++f)
            if (const TimerEffect& t = fr[size_t(f)].fx[size_t(c)];
                t.gen == most && timerGen(most) && (steps < 0 || t.steps == steps))
                fxAt = f;
    }
    const bool timers = fxAt >= 0;
    int kEng = 2;  // sync buzzer: its steps in the engine, which restarts it at the note × kEng
    // The envelope period of the instrument is one the tune writes, its changes in the ENV and EPR rows: a Chip Voice,
    // or a sync buzzer of the timer that does not follow the note.
    // A SID or an FM voice that plays the envelope too (Dma-Sc's Burton Tribute Project: a SID, then shape E at 75 under
    // the tone) keeps its periods the same way, not the 12800 of a new instrument.
    const auto rowsFollowEp = [&] {
        return ((s.gen == Generator::Chip || s.gen == Generator::Sid || s.gen == Generator::Fm) && !s.buzz) ||
               (s.buzz && s.fixedEp);
    };
    if (timers) {
        const Generator g0 = fr[size_t(x.start)].fx[size_t(c)].gen;
        s.gen = timerGen(g0) ? g0 : Generator::Chip;
        const Frame& e = fr[size_t(fxAt)];
        const TimerEffect& t = e.fx[size_t(c)];
        const Chan& a = e.ch[size_t(c)];
        const int steps = std::clamp<int>(t.steps, 1, int(t.wave.size()));
        if (t.gen == Generator::Sid) {
            // Its waveform (a single step: that level held, over two); the timer at the note × ratio × steps.
            s.sid = true;
            s.wave.assign(t.wave.begin(), t.wave.begin() + steps);
            if (steps == 1) s.wave.push_back(s.wave[0]);
            const double th = toneHz(a);
            const double ratio = snapRatio(th > 0 && steps > 1 ? t.hz / steps / th : 1);
            s.sidRatio = std::round(std::clamp(ratio, 0.25, 8.0) * 1000) / 1000;
        } else if (t.gen == Generator::Fm) {
            // Its steps, each a multiple of the note's frequency or semitones above it; the timer at
            // the note × ratio × steps.
            s.fm = true;
            s.fmSemis = t.semis;
            const int top = t.semis ? ymengine::kFmSemitoneMax : ymengine::kFmMultipleCount - 1;
            for (int i = 0; i < steps; ++i) s.wave.push_back(uint8_t(std::min<int>(t.wave[size_t(i)], top)));
            const double th = toneHz(a);
            double ratio = th > 0 ? t.hz / steps / th : 1;
            if (std::abs(ratio - 1) < 0.01) ratio = 1;
            s.sidRatio = std::round(std::clamp(ratio, 0.25, 8.0) * 1000) / 1000;
        } else {
            // Its shapes, written at each restart (the tune restarts it twice per period of the note; a single shape
            // is written twice); n steps beyond 2 restart it n times per period of a note n / 2 times lower.
            s.buzz = true;
            for (int i = 0; i < steps; ++i) {
                const uint8_t w = t.wave[size_t(i)];
                s.wave.push_back(w == ymengine::kBuzzHold ? w : menuShape(w));  // a Hold step stays
            }
            // The semitones of its steps' envelope periods: those of the note's frames most often, their
            // shapes in the same order (Modmate's Plastic Pop: 13, 14 or 8 under the frame's period, with the chord).
            {
                std::map<std::vector<uint8_t>, int> votes;
                for (int f = x.start; f < x.end; ++f) {
                    const TimerEffect& q = fr[size_t(f)].fx[size_t(c)];
                    if (q.gen != Generator::SyncBuzzer || q.steps != t.steps) continue;
                    for (int r = 0; r < steps; ++r) {
                        bool same = true;
                        for (int i = 0; i < steps && same; ++i) same = q.wave[size_t((i + r) % steps)] == t.wave[size_t(i)];
                        if (!same) continue;
                        std::vector<uint8_t> semis(size_t(steps), 0);
                        for (int i = 0; i < steps; ++i) semis[size_t(i)] = q.envSemis[size_t((i + r) % steps)];
                        ++votes[semis];
                        break;
                    }
                }
                s.envSemis.assign(t.envSemis.begin(), t.envSemis.begin() + steps);
                int most = 0;
                for (const auto& [semis, n] : votes)
                    if (n > most) {
                        most = n;
                        s.envSemis = semis;
                    }
            }
            if (std::all_of(s.wave.begin(), s.wave.end(), [&](uint8_t w) { return w == s.wave[0]; }) &&
                std::all_of(s.envSemis.begin(), s.envSemis.end(), [&](uint8_t w) { return w == s.envSemis[0]; })) {
                s.wave.assign(2, s.wave[0]);
                s.envSemis.assign(2, s.envSemis[0]);
            }
            if (std::all_of(s.envSemis.begin(), s.envSemis.end(), [](uint8_t w) { return w == 0; })) s.envSemis.clear();
            // Timer B: its shape in most of the note's frames that have one, its cents their median, to the
            // tenth (Tao's mOdulator: a beat of 0.39 Hz whatever the note, -6.1 cents at 110 Hz, -4.6 at 147 Hz).
            {
                std::map<uint8_t, std::vector<double>> byShape;
                for (int f = x.start; f < x.end; ++f) {
                    const TimerEffect& q = fr[size_t(f)].fx[size_t(c)];
                    if (q.gen == Generator::SyncBuzzer && q.hzB > 0 && q.hz > 0 && q.steps == 1 &&
                        q.wave[0] == t.wave[0])
                        byShape[q.shapeB].push_back(1200 * std::log2(q.hzB / q.hz));
                }
                const std::vector<double>* most = nullptr;
                for (const auto& [shape, cents] : byShape)
                    if (!most || cents.size() > most->size()) {
                        most = &cents;
                        s.shapeB = shape;
                    }
                if (most) {
                    std::vector<double> v = *most;
                    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(v.size() / 2), v.end());
                    s.centsB = std::round(v[v.size() / 2] * 10) / 10;
                }
            }
            kEng = int(s.wave.size());
            s.shape = s.wave[0];
            // The envelope at the restart rate × N / D, fine-tuned; otherwise its period, which no longer follows
            // the note.
            const double r = kChipHz / (256.0 * ymengine::envelopeRamps(s.shape) * e.ep * t.hz);
            if (t.fixedEp) {  // the period that the tune writes, its changes in the ENV and EPR rows
                s.fixedEp = true;
                s.tuned = false;
                s.ep = e.ep;
            } else if (!envRatio(r, s.ratio, s.ratioD, s.envFine)) {
                s.tuned = false;
                s.ep = e.ep;
                ++counts.buzzEp;
            }
            s.pad = a.tone && a.tp < kMinTonePeriod;
            if (kEng > 2 && a.tone && a.tp >= kMinTonePeriod) ++counts.buzzSquare;
        }
    }
    // A sync square of the timer: a Chip Voice whose frames reset the square's edge, the timer at the note ×
    // the ratio of the first of them (1 within 1 %, as the FM's).
    if (!timers)
        for (int f = x.start; f < x.end && !s.syncSq; ++f)
            if (const TimerEffect& t = fr[size_t(f)].fx[size_t(c)]; t.syncSquare && t.hz > 0) {
                s.syncSq = true;
                const double th = toneHz(fr[size_t(f)].ch[size_t(c)]);
                double ratio = th > 0 ? t.hz / th : 1;
                if (std::abs(ratio - 1) < 0.01) ratio = 1;
                s.sidRatio = std::round(std::clamp(ratio, 0.25, 8.0) * 1000) / 1000;
            }
    // Envelope: the first frame where the note plays it.
    int envAt = -1;
    for (int f = x.start; f < x.end && envAt < 0; ++f)
        if (fr[size_t(f)].ch[size_t(c)].env) envAt = f;
    // A shape that runs down to 0 written for one frame, then another written at the next: the click of an attack
    // before the envelope of the note (Wally Beben's Liberator: shape 0 at period 0, then shape 8), which is the note's.
    if (envAt >= 0 && envAt + 1 < x.end && !repeating(fr[size_t(envAt)].shape) &&
        !holdsHigh(fr[size_t(envAt)].shape) && fr[size_t(envAt + 1)].ch[size_t(c)].env && fr[size_t(envAt + 1)].restart &&
        menuShape(fr[size_t(envAt + 1)].shape) != menuShape(fr[size_t(envAt)].shape))
        ++envAt;
    x.env = envAt >= 0;
    if (x.env) {
        const Frame& e = fr[size_t(envAt)];
        if (!s.buzz) s.shape = menuShape(e.shape);
        x.shape = s.shape;
        // A buzzer from the start: Sync Buzzer when its frequency is the note's × n, or the note itself.
        if (!timers && envAt == x.start && buzzer(e, c)) {
            const double th = toneHz(e.ch[size_t(c)]), eh = envHz(e);
            // (not where the envelope then slows below a pitch, which a Sync Buzzer cannot follow: Tao's Da Chipshit,
            // 94 then 65535 under tone 0; a Chip Voice, its ENV row following it)
            bool follows = true;
            for (int f = envAt + 1; f < x.end && follows; ++f)
                if (fr[size_t(f)].ch[size_t(c)].env && toneHz(fr[size_t(f)].ch[size_t(c)]) <= 0 && !buzzer(fr[size_t(f)], c))
                    follows = false;
            if (th <= 0 && !follows) {
                // a Chip Voice
            } else if (th <= 0) {
                s.gen = Generator::SyncBuzzer;
                s.pad = e.ch[size_t(c)].tone;  // tone at a period below hearing: YM Pad
                // ... unless the note then plays the tone at a period that is heard, which the pad would hold at 0
                // (Jedi's Sprite Ball Record: 0, then 8 16 24 32 24 16 8 under the envelope): the table plays it.
                for (int f = envAt + 1; f < x.end && s.pad; ++f) {
                    const Chan& a = fr[size_t(f)].ch[size_t(c)];
                    if (a.env && a.tone && a.tp >= kMinTonePeriod) s.pad = false;
                }
            } else {
                const double r = eh / th;
                const int n = int(roundTo(r));
                if (n >= 1 && n <= kRatioMax && std::abs(r / n - 1) < 0.01) {
                    s.gen = Generator::SyncBuzzer;
                    s.ratio = uint8_t(n);
                }
            }
        }
        if (rowsFollowEp()) {
            // The period that the note plays longest, not its first frame's: an attack of a few frames at
            // another period would otherwise set the whole note an octave or more away.
            std::vector<std::pair<uint16_t, int>> seen;
            for (int f = envAt; f < x.end; ++f) {
                if (!fr[size_t(f)].ch[size_t(c)].env) continue;
                const uint16_t ep = fr[size_t(f)].ep;
                auto it = std::find_if(seen.begin(), seen.end(), [&](const auto& q) { return q.first == ep; });
                if (it == seen.end()) seen.emplace_back(ep, 1);
                else ++it->second;
            }
            s.ep = e.ep;
            int most = 0;
            for (const auto& q : seen)
                if (q.second > most) {
                    most = q.second;
                    s.ep = q.first;
                }
            // Periods that the ENV and EPR rows do not reach from it (beyond 96 semitones, or 127 periods from the
            // semitone): the reference that reaches the most frames, among the periods played and those a semitone
            // apart from the lowest or the highest (Tao's Da Chipshit: 94, then 65535 under tone 0, from 16384).
            const auto reach = [&](double ref) {
                int n = 0;
                for (const auto& q : seen) {
                    if (!q.first) continue;
                    const int64_t k = roundTo(12 * std::log2(ref / q.first));
                    if (std::abs(k) > ymengine::kEnvRowSemis) continue;
                    const double played = std::max(1.0, std::floor(ref * std::pow(2.0, -double(k) / 12.0) + 0.5));
                    n += std::abs(double(q.first) - std::min(played, 65535.0)) <= ymengine::kPeriodDeltaMax ? q.second : 0;
                }
                return n;
            };
            int all = 0;
            uint16_t lo = 0xffff, hi = 0;
            for (const auto& q : seen)
                if (q.first) {
                    all += q.second;
                    lo = std::min(lo, q.first);
                    hi = std::max(hi, q.first);
                }
            if (s.ep && lo < hi && reach(s.ep) < all) {
                int best = reach(s.ep);
                // (a Sync Buzzer's up to 65535 too: the engine plays its EP above 3200)
                auto tryRef = [&](double r) {
                    const double ref = std::clamp(std::floor(r + 0.5), 1.0, 65535.0);
                    const int n = reach(ref);
                    if (n > best) {
                        best = n;
                        s.ep = uint16_t(ref);
                    }
                };
                for (const auto& q : seen)
                    if (q.first) tryRef(q.first);
                for (int k = 1; k <= ymengine::kEnvRowSemis && best < all; ++k) {
                    tryRef(hi * std::pow(2.0, -k / 12.0));
                    tryRef(lo * std::pow(2.0, k / 12.0));
                }
            }
        }
        // A Chip Voice whose envelope period changes during the note, or a sync buzzer at the period of the tune:
        // its ENV row follows it frame by frame, see stepOf. The others keep one period.
        // A sync buzzer that follows the pitch: its EPR row (stepOf).
        if (!(rowsFollowEp() && s.ep) && !((s.gen == Generator::SyncBuzzer || s.buzz) && !s.fixedEp))
            for (int f = envAt + 1; f < x.end; ++f)
                if (fr[size_t(f)].ch[size_t(c)].env && fr[size_t(f)].ep != e.ep) {
                    ++counts.epChanged;
                    break;
                }
    }
    // A sync buzzer of an SNDH timer whose square is heard (720 Tune 1: the square two octaves above the
    // restarts): one of them holds the note, the table plays the other, whichever moves more: the square holds the
    // note's (squareHold, the table at the timer's pitch), or the timer holds the note × kEng (sidHold, the table at
    // the square's pitch).
    bool buzzSquare = false, buzzTimer = false;
    double timerNote = 0;  // buzzTimer: the note of the first restart rate, in semitones
    if (s.buzz && s.fixedEp) {
        bool heard = false;
        double tp1 = 0, hz1 = 0, moveSquare = 0, moveTimer = 0;
        const auto off = [](double r) { return std::max(0.0, std::abs(1200 * std::log2(r)) - kTimerCents); };
        for (int f = x.start; f < x.start + len; ++f) {
            const Chan& a = fr[size_t(f)].ch[size_t(c)];
            const TimerEffect& t = fr[size_t(f)].fx[size_t(c)];
            const bool sq = a.tone && a.tp >= kMinTonePeriod && audible(fr[size_t(f)], c);
            heard = heard || (sq && t.gen == Generator::SyncBuzzer);
            if (sq) {
                if (tp1 == 0) tp1 = a.tp;
                moveSquare += off(a.tp / tp1);
            }
            if (t.gen == Generator::SyncBuzzer && t.hz > 0) {
                if (hz1 == 0) hz1 = t.hz;
                moveTimer += off(t.hz / hz1);
            }
        }
        if (heard) {  // the timer at its own rate, the table at the square's pitch, neither holding
            buzzTimer = true;
            s.timerHz = hz1;
            (void)moveSquare;
            (void)moveTimer;
        }
    }
    // Pitch period of a frame: the tone's, or the note's period under a Sync Buzzer that plays without tone.
    // A timer effect: the note whose timer it is.
    auto period = [&](int f) -> double {
        const Frame& q = fr[size_t(f)];
        const Chan& a = q.ch[size_t(c)];
        const TimerEffect& t = q.fx[size_t(c)];
        if (buzzSquare || buzzTimer) return a.tone && a.tp > 0 ? double(a.tp) : 0;
        if (t.gen == Generator::SyncBuzzer && t.hz > 0) return kChipHz * kEng / (16 * t.hz);
        if ((t.gen == Generator::Sid || t.gen == Generator::Fm) && t.hz > 0 && toneHz(a) <= 0)
            return kChipHz * std::max<int>(1, t.steps) / (16 * t.hz * s.sidRatio);
        if (s.gen == Generator::SyncBuzzer && !s.buzz && toneHz(a) <= 0) {
            const double eh = buzzer(q, c) ? envHz(q) : 0;
            return eh > 0 ? kChipHz / 16 / (eh / s.ratio) : 0;
        }
        // (the tone at period 0, which the chip plays as 1, at period 1, not at the note's)
        return a.tone ? double(std::max<int>(a.tp, 1)) : 0;
    };
    // NOTE and Fxx: the first audible pitch of the note; where its pitches spread beyond the ±96 semitones of the
    // table (±12 earlier), the semitone from which the table reaches the most of its frames (the first pitch if it
    // is one of them).
    // A known note is the base itself, the table reaching its frames from it the same way.
    constexpr int kSemis = ymengine::kOrnamentSemis;
    bool have = x.known >= 0;
    double first = have ? double(x.known) : 0;
    if (have && s.buzz && s.gen == Generator::SyncBuzzer) first += 12 * std::log2(2.0 / kEng);
    (void)timerNote;  // buzzTimer: the timer at its own rate, the note the square's
    std::vector<int> rel;  // semitones of the frames from the first pitch
    for (int f = x.start; f < x.start + len; ++f) {
        const double p = period(f);
        if (p <= 0 || (p < kMinTonePeriod && s.gen != Generator::SyncBuzzer)) continue;
        const double semi = 69 + 12 * std::log2(kChipHz / 16 / p / a4);
        if (!have) {
            first = semi;
            have = true;
        }
        rel.push_back(int(roundTo(semi - first)));
    }
    x.note = 60;
    x.fine = 0;
    if (have) {
        x.note = int(roundTo(first));
        const int cents = int(roundTo((first - x.note) * 100));
        x.fine = cents;  // to the cent: a voice detuned against another keeps its beat
        // The tune's table of notes: a replay plays the table's period of the note plus a few units (its
        // vibrato where the note starts, a detuned voice). The note is the table's closest, without Fxx, and the
        // steps hold those units in PER: the same from one note to the other, where cents were not (measured on the
        // 15 SNDH of Indus: 3 541 instruments with Fxx, 3 210 without).
        if (noteTable.on() && x.known < 0) {
            int p1 = 0;
            for (int f = x.start; f < x.start + len; ++f) {
                const double p = period(f);
                if (p <= 0 || (p < kMinTonePeriod && s.gen != Generator::SyncBuzzer)) continue;
                const Chan& a = fr[size_t(f)].ch[size_t(c)];
                if (a.tone && double(a.tp) == p) p1 = a.tp;
                break;
            }
            if (p1 > 0) {
                int n = std::clamp(x.note, 0, 127);
                const auto gap = [&](int k) { return std::abs(std::log2(double(noteTable.period[size_t(k)]) / p1)); };
                for (const int k : {x.note - 1, x.note + 1})
                    if (k >= 0 && k < 128 && gap(k) < gap(n)) n = k;
                if (std::abs(p1 - int(noteTable.period[size_t(n)])) <= ymengine::kPeriodDeltaMax) {
                    x.note = n;
                    x.fine = 0;
                }
            }
        }
        const auto [lo, hi] = std::minmax_element(rel.begin(), rel.end());
        if (rel.empty()) {
            // No pitch heard: the known note stays the base.
        } else if (*hi - *lo > 2 * kSemis) {
            int best = 0, reach = -1;
            for (int b = *lo + kSemis; b <= *hi - kSemis; ++b) {
                int n = 0;
                for (const int v : rel) n += std::abs(v - b) <= kSemis;
                if (n > reach || (n == reach && std::abs(b) < std::abs(best))) {
                    reach = n;
                    best = b;
                }
            }
            int fromFirst = 0;
            for (const int v : rel) fromFirst += std::abs(v) <= kSemis;
            if (fromFirst < reach) x.note += best;
        } else if (*hi > kSemis || *lo < -kSemis) {
            x.note += *hi > kSemis ? *hi - kSemis : *lo + kSemis;  // all of them within reach
        }
        if (x.note < ymseq::kPlayLow || x.note > ymseq::kMapHigh) ++counts.outOfRange;
        x.note = std::clamp(x.note, ymseq::kPlayLow, ymseq::kMapHigh);
    }
    const double tp0 = double(ymengine::tonePeriodFor(ymengine::noteHz(x.note + x.fine / 100.0, a4), chipClock(),
                                                      noteTable, a4));
    bool clamped = false, envMissed = false;
    // The envelope period of a sync buzzer that follows the pitch (the engine's): the note's at the
    // ratio of the sound, tuned, or the period of the sound.
    const double buzzNoteHz = ymengine::noteHz(x.note + x.fine / 100.0, a4);
    double buzzEp = 0;
    if (x.env && (s.gen == Generator::SyncBuzzer || s.buzz) && !s.fixedEp) {
        if (s.tuned) {
            const double tune = double(std::max<int>(s.ratio, 1)) / std::max<int>(s.ratioD, 1) * std::pow(2.0, s.envFine / 1200.0);
            const double rate = s.buzz ? double(std::min<size_t>(s.wave.size(), size_t(ymengine::kBuzzSteps))) : 1.0;
            buzzEp = ymengine::tunedEnvPeriod(buzzNoteHz * tune * rate, s.shape, chipClock());
        } else {
            buzzEp = s.ep;
        }
    }
    s.table.resize(size_t(len));
    // The period the engine plays for a step of `semis` before its PER: the note's pitch moved, read as a period
    // (C1), the note's own period without a move.
    auto periodAt = [&](int semis) {
        return semis ? double(ymengine::tonePeriodFor(buzzNoteHz * std::exp2(semis / 12.0), chipClock(), noteTable, a4))
                     : tp0;
    };
    // Semitones and PER of a step that plays period p; false where PER does not reach it.
    auto setPitch = [&](Step& st, double p) {
        const int semis = int(std::clamp<int64_t>(roundTo(12 * std::log2(tp0 / p)), -kSemis, kSemis));
        const int64_t delta = roundTo(p - periodAt(semis));
        st.semis = int8_t(semis);
        st.per = int8_t(std::clamp<int64_t>(delta, -ymengine::kPeriodDeltaMax, ymengine::kPeriodDeltaMax));
        return std::abs(delta) <= ymengine::kPeriodDeltaMax;
    };
    // The step that plays frame f; false where its pitch is heard and PER does not reach it.
    auto stepOf = [&](Step& st, int f) {
        const Frame& q = fr[size_t(f)];
        const Chan& a = q.ch[size_t(c)];
        st.vol = a.env ? 15 : a.vol;
        st.mix = uint8_t(1 + (a.tone ? 1 : 0) + (a.noise ? 2 : 0) + (a.env ? 4 : 0));
        st.noise = a.noise ? q.np : 0;
        // ENV: the envelope period of the frame against the note's, in semitones (+: shorter, higher); EPR
        // the period units that the semitone leaves, as the engine rounds it (57 an octave up plays 29: EPR -1
        // for 28). A period beyond 96 semitones, or that EPR does not reach (±127), is counted.
        if (a.env && rowsFollowEp() && s.ep && q.ep && q.ep != s.ep) {
            const double semis = 12 * std::log2(double(s.ep) / q.ep);
            const int k = int(std::clamp<int64_t>(roundTo(semis), -ymengine::kEnvRowSemis, ymengine::kEnvRowSemis));
            st.env = int8_t(k);
            const double played = std::max(1.0, std::floor(s.ep * std::pow(2.0, -k / 12.0) + 0.5));
            const int64_t d = int64_t(q.ep) - int64_t(played);
            st.envPer = int8_t(std::clamp<int64_t>(d, -ymengine::kPeriodDeltaMax, ymengine::kPeriodDeltaMax));
            if (std::abs(d) > ymengine::kPeriodDeltaMax) envMissed = true;
        }
        if (timers) {
            const Generator g = q.fx[size_t(c)].gen;
            const uint8_t code = genCode(timerGen(g) ? g : Generator::Chip);
            st.gen = code == genCode(s.gen) ? 0 : code;
        }
        const double p = period(f);
        bool ok = true;
        if (p > 0) {  // no pitch: the steps keep 0
            const bool heard = audible(q, c) && (p >= kMinTonePeriod || s.gen == Generator::SyncBuzzer);
            ok = setPitch(st, p) || !heard;
        }
        // A sync buzzer whose envelope follows the pitch of the table: the period that the engine plays from
        // the step's semitones, EPR what it leaves (Dr. Kaya's No Limit Coding: 23 an octave down plays 46, the tune 45).
        if (a.env && buzzEp > 0 && q.ep) {
            double played =
                std::clamp(std::floor(buzzEp * buzzNoteHz / (buzzNoteHz * std::pow(2.0, st.semis / 12.0)) + 0.5), 1.0, 65535.0);
            // Beyond EPR's reach, the ENV row's octaves and semitones first (Jedi's Nothing Is More 2: a buzzer at 20,
            // 40, 80 then 160 under one note).
            if (std::abs(double(q.ep) - played) > ymengine::kPeriodDeltaMax) {
                const int k = int(std::clamp<int64_t>(roundTo(12 * std::log2(played / q.ep)), -ymengine::kEnvRowSemis,
                                                      ymengine::kEnvRowSemis));
                st.env = int8_t(k);
                played = std::clamp(std::floor(played * std::pow(2.0, -k / 12.0) + 0.5), 1.0, 65535.0);
            }
            const int64_t d = int64_t(q.ep) - int64_t(played);
            st.envPer = int8_t(std::clamp<int64_t>(d, -ymengine::kPeriodDeltaMax, ymengine::kPeriodDeltaMax));
            if (std::abs(d) > ymengine::kPeriodDeltaMax) envMissed = true;
        }
        return ok;
    };
    for (int i = 0; i < len; ++i)
        if (!stepOf(s.table[size_t(i)], x.start + i)) clamped = true;
    counts.clamped += clamped;
    counts.epChanged += envMissed;
    // The SID follows the pitch of the table (as the square does) or holds the note's (a tracker whose timer leaves
    // the arpeggio out): whichever plays the pitch of its waveform closer, each at the ratio of the first frame.
    // The FM Voice likewise, its steps at any count (maxYMiser's square FM whose timer holds a pitch while the
    // square slides).
    // The sync square too, its timer at the note × ratio.
    if (s.gen != Generator::Chip || s.buzz) s.syncSq = false;
    const auto timed = [&](const TimerEffect& t) {
        return t.hz > 0 && ((s.sid && t.gen == Generator::Sid && t.steps > 1) || (s.fm && t.gen == Generator::Fm) ||
                            (s.syncSq && t.syncSquare));
    };
    if ((s.sid && s.wave.size() > 1) || (s.fm && !s.wave.empty()) || s.syncSq) {
        auto tableHz = [&](int i) {
            const Step& st = s.table[size_t(i)];
            const double p = periodAt(st.semis) + st.per;
            return kChipHz / 16 / std::max(1.0, p);
        };
        // A SID's ratio to N / D; an FM Voice's to 1 only (TTrak's and maxYMiser's FM timers round theirs).
        auto snap = [&](double r) {
            r = s.sid ? snapRatio(r) : std::abs(r - 1) < 0.01 ? 1.0 : r;
            return std::round(std::clamp(r, 0.25, 8.0) * 1000) / 1000;
        };
        const double noteHz0 = kChipHz / 16 / tp0;
        // Cents off beyond kTimerCents (the MFP rounds the rate of the timer anyway).
        auto off = [](double r) { return std::max(0.0, std::abs(1200 * std::log2(r)) - kTimerCents); };
        double follow = s.sidRatio, hold = 0, errFollow = 0, errHold = 0;
        {  // the ratio the timer holds most of the note, not that of its first frame (a stray first rate, Marcer's
           // NWD-Intro: 66 Hz for one frame, then 147.2 Hz while the square slides)
            std::vector<double> ratios;
            for (int i = 0; i < len; ++i)
                if (const TimerEffect& t = fr[size_t(x.start + i)].fx[size_t(c)]; timed(t))
                    ratios.push_back(t.hz / std::max<int>(1, t.steps) / noteHz0);
            if (!ratios.empty()) {
                std::nth_element(ratios.begin(), ratios.begin() + ptrdiff_t(ratios.size() / 2), ratios.end());
                hold = snap(ratios[ratios.size() / 2]);
            }
        }
        for (int i = 0; i < len; ++i) {
            const TimerEffect& t = fr[size_t(x.start + i)].fx[size_t(c)];
            if (!timed(t)) continue;
            const double want = t.hz / std::max<int>(1, t.steps);
            errFollow += off(tableHz(i) * follow / want);
            errHold += off(noteHz0 * hold / want);
        }
        // Or the table plays the SID's pitch and the square holds the note's (a timer with its own slide).
        double errSquare = 0;
        bool any = false, squareMoves = false;
        for (int i = 0; i < len; ++i) {
            const Frame& q = fr[size_t(x.start + i)];
            const Chan& a = q.ch[size_t(c)];
            any = any || timed(q.fx[size_t(c)]);
            if (audible(q, c) && toneHz(a) > 0) {
                errSquare += off(a.tp / tp0);
                squareMoves = squareMoves || a.tp != tp0;
            }
        }
        // Or the timer at its own rate: the first rate, the TMR row its changes in semitones, the table at
        // the square's pitch as it is; when the other three miss.
        double own = 0, errOwn = 0;
        int timedFrames = 0;
        for (int i = 0; i < len; ++i) {
            const TimerEffect& t = fr[size_t(x.start + i)].fx[size_t(c)];
            if (!timed(t)) continue;
            ++timedFrames;
            if (own == 0) own = t.hz;
            const double k = std::clamp<double>(std::round(1200 * std::log2(t.hz / own)), -ymengine::kTimerRowCents,
                                                ymengine::kTimerRowCents);
            errOwn += off(own * std::pow(2.0, k / 1200) / t.hz);
        }
        const double best = std::min({errFollow, hold > 0 ? errHold : HUGE_VAL, any ? errSquare : HUGE_VAL});
        // A rate of its own makes a sound per note: only for a timer that the note does not lead, the others off by
        // kOwnCents a frame on average at least (Master of Magic's SIDs, a few cents off, keep their ratio).
        // A SID on a square at a period below hearing (Stu's Last Minute: period 0), whose square the note would
        // sound: on all its frames with the square, YM Pad (the square at period 0 under the SID); on some of them, the
        // timer at its own rate, the table at the square's period.
        int flat = 0, square = 0;
        for (int i = 0; i < len; ++i) {
            const Frame& q = fr[size_t(x.start + i)];
            const Chan& a = q.ch[size_t(c)];
            if (!s.sid || !timed(q.fx[size_t(c)]) || !a.tone || a.vol == 0) continue;
            ++(a.tp < kMinTonePeriod ? flat : square);
        }
        if (flat > 0 && square == 0) {
            s.pad = true;
        } else if (own > 0 && (flat > 0 || (errOwn + 1 < best && best >= kOwnCents * timedFrames))) {
            s.timerHz = ymengine::ownTimerHz(own);
        } else if (hold > 0 && errHold + 1 < errFollow && errHold <= errSquare) {
            s.sidHold = true;
            s.sidRatio = hold;
        } else if (!s.syncSq && any && errSquare + 1 < std::min(errFollow, hold > 0 ? errHold : HUGE_VAL) &&
                   own > 0 && squareMoves && errOwn <= errSquare + 1) {
            // The square held would lose its moves (a vibrato of a few periods under a SID that holds, Rebb's
            // French Realtime; Marcer's Disc0 SID: 1133 and 1139 in turn): the table plays the square, the timer its
            // own rate.
            s.timerHz = ymengine::ownTimerHz(own);
        } else if (!s.syncSq && any && errSquare + 1 < std::min(errFollow, hold > 0 ? errHold : HUGE_VAL)) {
            s.squareHold = true;
            s.sidRatio = 1;
            for (int i = 0; i < len; ++i) {
                const TimerEffect& t = fr[size_t(x.start + i)].fx[size_t(c)];
                Step& st = s.table[size_t(i)];
                st.semis = 0;
                st.per = 0;
                if (timed(t)) setPitch(st, kChipHz * std::max<int>(1, t.steps) / (16 * t.hz));
            }
        }
    }
    if (buzzSquare) {
        s.squareHold = true;
        bool far = false;
        for (int i = 0; i < len; ++i) {
            const TimerEffect& t = fr[size_t(x.start + i)].fx[size_t(c)];
            Step& st = s.table[size_t(i)];
            st.semis = 0;
            st.per = 0;
            if (t.gen == Generator::SyncBuzzer && t.hz > 0 && !setPitch(st, kChipHz * kEng / (16 * t.hz))) far = true;
        }
        counts.clamped += far && !clamped;
    }
    // The TMR row of a timer at its own rate: each frame's rate in cents from it, within kTimerCents of the
    // step before (the MFP's jitter); a frame without the timer keeps the step before.
    if (s.timerHz > 0) {
        int16_t k = 0;
        for (int i = 0; i < len; ++i) {
            const TimerEffect& t = fr[size_t(x.start + i)].fx[size_t(c)];
            if ((timerGen(t.gen) || t.syncSquare) && t.hz > 0) {
                const double ct = 1200 * std::log2(t.hz / s.timerHz);
                if (std::abs(ct - k) > kTimerCents)
                    k = int16_t(std::clamp<int64_t>(roundTo(ct), -ymengine::kTimerRowCents, ymengine::kTimerRowCents));
            }
            s.table[size_t(i)].tmr = k;
            // The square under the timer at a period below hearing (720 Tune 1: tone at period 0 under its SID): the
            // table plays that period, not the timer's pitch, which the own rate plays.
            const Chan& a = fr[size_t(x.start + i)].ch[size_t(c)];
            if (s.sid && a.tone && a.tp < kMinTonePeriod) setPitch(s.table[size_t(i)], std::max<double>(1, a.tp));
        }
    }
    // The SDP row: a SID whose low levels change from frame to frame (Tao's Body Language: [15 14], [15 13],
    // [15 11] and [15 0] in turn under one note). Each frame of the SID with as many steps as the sound's wave: the
    // shift of the steps below 15 that brings the most of them to levels the tune plays, then to the tune's own at any
    // phase (the steps at 15 stay), the smallest shift among those (Wiecz0r's Heal Old Geek Outtro: one wave captured
    // at another phase each frame; Marcer's Standard YM: [15 0 0 15 0 5 15 14], then the 5 at 0).
    if (s.sid && s.wave.size() > 1) {
        const int n = int(s.wave.size());
        for (int i = 0; i < len; ++i) {
            const TimerEffect& t = fr[size_t(x.start + i)].fx[size_t(c)];
            if (t.gen != Generator::Sid || t.hz <= 0) continue;
            // (a frame with another step count, Vexation's: only the levels the tune plays)
            const int m = std::max<int>(2, t.steps);
            auto level = [&](int k) { return int(t.wave[size_t(t.steps > 1 ? k % m : 0)]); };
            uint32_t levels = 0;  // the levels the tune plays in the frame
            for (int j = 0; j < m; ++j) levels |= 1u << level(j);
            int best = -1, bestK = 0;
            for (int d = 0; d <= ymengine::kSidDepthMax; ++d)
                for (const int k : {d, -d}) {
                    // First the steps whose level the tune plays, then those in their place at the best phase.
                    int in = 0, hit = 0;
                    for (int j = 0; j < n; ++j) {
                        const int w = std::min<int>(s.wave[size_t(j)], 15);
                        in += (levels >> (w < 15 ? std::clamp(w + k, 0, 15) : w)) & 1;
                    }
                    for (int r = 0; r < n && m == n; ++r) {  // at any phase (the capture starts the cycle anywhere)
                        int h = 0;
                        for (int j = 0; j < n; ++j) {
                            const int w = std::min<int>(s.wave[size_t(j)], 15);
                            h += (w < 15 ? std::clamp(w + k, 0, 15) : w) == level((j + r) % n);
                        }
                        hit = std::max(hit, h);
                    }
                    hit += in * (n + 1);
                    if (hit > best) {
                        best = hit;
                        bestK = k;
                    }
                    if (d == 0) break;
                }
            s.table[size_t(i)].sdp = int8_t(bestK);
        }
    }
    // The BFM row: a buzzer FM whose semitones change under one note (Modmate's Plastic Pop: 13, 14 then 8
    // with the chord). Each frame of the buzzer with the sound's shapes, in the same order: the fewest semitones
    // (-24 to +24) that, added to the sound's steps above the track's period, give the periods the frame plays; a
    // frame that none gives, or without the buzzer, keeps the step before.
    if (s.buzz && !s.envSemis.empty()) {
        const int n = int(s.envSemis.size());
        int8_t held = 0;
        for (int i = 0; i < len; ++i) {
            const Frame& q = fr[size_t(x.start + i)];
            const TimerEffect& t = q.fx[size_t(c)];
            const auto noFm = [&] {
                for (int j = 0; j < std::clamp<int>(t.steps, 1, int(t.envSemis.size())); ++j)
                    if (t.envSemis[size_t(j)]) return false;
                return true;
            };
            const int top = *std::max_element(s.envSemis.begin(), s.envSemis.end());
            // A frame of the note without FM: every step down to the track's period.
            if (t.gen == Generator::SyncBuzzer && q.ep && noFm() && top <= ymengine::kBuzzFmMax) {
                held = int8_t(-top);
            } else if (t.gen == Generator::SyncBuzzer && t.steps == n && q.ep) {
                bool found = false;
                for (int r = 0; r < n && !found; ++r) {
                    bool same = true;
                    for (int j = 0; j < n && same; ++j) {
                        const uint8_t w = t.wave[size_t((j + r) % n)];
                        same = (w == ymengine::kBuzzHold ? w : menuShape(w)) == s.wave[size_t(j)] &&
                               (s.envSemis[size_t(j)] != 0) == (t.envSemis[size_t((j + r) % n)] != 0);
                    }
                    if (!same) continue;
                    for (int a = 0; a <= ymengine::kBuzzFmMax && !found; ++a)
                        for (const int d : {a, -a}) {
                            bool fits = true;
                            for (int j = 0; j < n && fits; ++j) {
                                const int base = s.envSemis[size_t(j)];
                                if (!base) continue;
                                const int k = base + d;
                                fits = k >= 0 && k <= ymengine::kFmSemitoneMax &&
                                       ymengine::fmSemitonePeriod(q.ep, k) ==
                                           ymengine::fmSemitonePeriod(q.ep, t.envSemis[size_t((j + r) % n)]);
                            }
                            if (fits) {
                                held = int8_t(d);
                                found = true;
                                break;
                            }
                        }
                }
            }
            s.table[size_t(i)].bfm = held;
        }
    }
    // Frames beyond the table that do not hold its last step: where they repeat a cycle of P frames (a vibrato held
    // for seconds), one cycle in Loop, chained at the end of the table; otherwise lost.
    if (x.end - x.start > kTable) {
        const int t0 = x.start + kTable;
        const Frame& h = fr[size_t(t0 - 1)];
        bool holds = true;
        // (its noise and envelope periods too, Tao's MV Jeu Game, a vibrato of the envelope period at tone
        // period 0)
        for (int f = t0; f < x.end && holds; ++f) {
            const Frame& q = fr[size_t(f)];
            const Chan& u = q.ch[size_t(c)];
            holds = u == h.ch[size_t(c)] && (!u.noise || q.np == h.np) && (!u.env || q.ep == h.ep);
        }
        if (!holds) {
            auto same = [&](int f, int g) {
                const Frame& a = fr[size_t(f)];
                const Frame& b = fr[size_t(g)];
                const Chan& u = a.ch[size_t(c)];
                return u == b.ch[size_t(c)] && (!u.noise || a.np == b.np) && (!u.env || a.ep == b.ep) &&
                       !timerGen(a.fx[size_t(c)].gen) && !timerGen(b.fx[size_t(c)].gen);
            };
            int cycle = 0;
            // (a Chip Voice, or the Sync Buzzer that plays an envelope on the note)
            if (!timers && !s.lfo.on && !s.buzz && (s.gen == Generator::Chip || s.gen == Generator::SyncBuzzer))
                for (int P = 1; P <= kTable && !cycle; ++P) {
                    bool ok = x.end - t0 >= 2 * P;  // two cycles at least
                    for (int f = t0; f < x.end && ok; ++f) ok = same(f, f - P);
                    if (ok) cycle = P;
                }
            bool reached = cycle > 0;
            if (reached) {
                s.loop.resize(size_t(cycle));
                for (int i = 0; i < cycle && reached; ++i) reached = stepOf(s.loop[size_t(i)], t0 + i);
            }
            if (!reached) {
                s.loop.clear();
                // Otherwise its frames beyond, kTable at a time, in chained instruments (any sound: Tao's Credits, a
                // Sync Buzzer of a timer under one note for 40 seconds).
                bool all = true;
                for (int f0 = t0; f0 < x.end; f0 += kTable) {
                    std::vector<Step>& seg = s.chain.emplace_back(size_t(std::min(kTable, x.end - f0)));
                    for (int i = 0; i < int(seg.size()); ++i) all = stepOf(seg[size_t(i)], f0 + i) && all;
                }
                counts.clamped += !all && !clamped;
            }
        }
    }
    s.tp0 = tp0;
    s.weight = x.end - x.start;
    s.first = x.start;
    return s;
}

// Subtracted step volume (Indus, 03/12/2026 21:22): the replay routines lower a note by taking the same
// number of steps off the 4-bit volume of each of its frames, down to 0. A plain Chip sound that is a louder one with
// every frame lowered by k steps (the frames on the envelope as they are) plays that one with VOL 15 - k, and so
// takes no instrument of its own: its table becomes the start of the louder one's, which groupSounds then finds.
// The louder tables are taken first; one that is no other lowered stays as it is. Returns the notes moved.
int subtractVolumes(std::vector<Note>& notes, std::vector<Sound>& own) {
    auto plain = [](const Sound& s) {
        return s.gen == Generator::Chip && !s.sid && !s.buzz && !s.fm && s.timerHz == 0 && !s.syncSq && s.chain.empty() &&
               s.loop.empty() && !s.looping && !s.table.empty();
    };
    auto peak = [](const Sound& s) {
        int p = 0;
        for (const Step& x : s.table)
            if (!(x.mix & 4)) p = std::max<int>(p, x.vol);
        return p;
    };
    auto lowered = [](Step x, int k) {
        if (!(x.mix & 4)) x.vol = uint8_t(std::max(0, int(x.vol) - k));
        return x;
    };
    std::vector<size_t> order;
    for (size_t i = 0; i < own.size() && i < notes.size(); ++i)
        if (plain(own[i]) && peak(own[i]) > 0) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const int pa = peak(own[a]), pb = peak(own[b]);
        return pa != pb ? pa > pb : own[a].table.size() > own[b].table.size();
    });
    std::vector<size_t> canon;
    std::unordered_multimap<uint64_t, size_t> prefixes;  // each start of each table kept, its volumes left out
    int moved = 0;
    for (const size_t i : order) {
        Sound& t = own[i];
        const size_t len = t.table.size();
        const int pt = peak(t);
        const Sound* by = nullptr;
        int k = 0;
        auto [a, b] = prefixes.equal_range(hashOf(t, len, false));
        for (auto it = a; it != b && !by; ++it) {
            const Sound& c = own[canon[it->second]];
            const int kc = peak(c) - pt;
            if (kc <= 0 || c.table.size() < len || !c.sameKind(t)) continue;
            bool same = true;
            for (size_t j = 0; j < len && same; ++j) same = lowered(c.table[j], kc) == t.table[j];
            if (same) {
                by = &c;
                k = kc;
            }
        }
        if (by) {
            t.table.assign(by->table.begin(), by->table.begin() + std::ptrdiff_t(len));
            notes[i].vol = 15 - k;
            ++moved;
            continue;
        }
        canon.push_back(i);
        for (size_t n = 1; n <= len; ++n) prefixes.emplace(hashOf(t, n, false), canon.size() - 1);
    }
    return moved;
}

// Notes grouped into sounds: the same table, or the start of a longer one; beyond kInstruments, the least played
// merge into the closest. Returns the sounds, each note's `sound` set; `distinct`: their number before the merges.
std::vector<Sound> groupSounds(std::vector<Note>& notes, std::vector<Sound>& own, Counts& counts,
                               size_t* distinct = nullptr, size_t limit = size_t(kInstruments)) {
    std::vector<size_t> order(notes.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return own[a].table.size() > own[b].table.size(); });
    std::vector<Sound> sounds;
    std::unordered_multimap<uint64_t, size_t> prefixes;  // hash of each start of each sound's table
    for (size_t i : order) {
        const Sound& s = own[i];
        const uint64_t h = hashOf(s, s.table.size());
        int found = -1;
        auto [a, b] = prefixes.equal_range(h);
        for (auto it = a; it != b && found < 0; ++it) {
            const Sound& t = sounds[it->second];
            // (the frames chained beyond the table the same, where the note plays them)
            const bool beyond = !s.chain.empty() || (!t.chain.empty() && s.weight > int64_t(s.table.size()));
            if (t.sameKind(s) && std::equal(s.table.begin(), s.table.end(), t.table.begin()) &&
                (!beyond || (s.table.size() == t.table.size() && s.chain == t.chain)))
                found = int(it->second);
        }
        if (found < 0) {
            found = int(sounds.size());
            sounds.push_back(s);
            sounds.back().weight = 0;
            sounds.back().first = INT_MAX;
            for (size_t k = 1; k <= s.table.size(); ++k) prefixes.emplace(hashOf(s, k), size_t(found));
        }
        Sound& t = sounds[size_t(found)];
        if (t.loop.empty() && t.table.size() == s.table.size()) t.loop = s.loop;  // the cycle beyond
        t.weight += s.weight;
        t.first = std::min(t.first, s.first);
        notes[i].sound = found;
    }
    // Beyond kInstruments: the least played merges into the closest (its table carries on that one's when longer).
    const size_t n = sounds.size();
    if (distinct) {
        *distinct = n;
        return sounds;
    }
    std::vector<int> into(n);
    for (size_t i = 0; i < n; ++i) into[i] = int(i);
    std::vector<bool> alive(n, true);
    size_t count = n;
    if (count > limit) {
        std::vector<std::vector<double>> dist(n, std::vector<double>(n, 0));
        auto row = [&](size_t a) {
            for (size_t b = 0; b < n; ++b)
                if (b != a && alive[b]) {
                    dist[a][b] = distance(sounds[a], sounds[b]);
                    dist[b][a] = distance(sounds[b], sounds[a]);
                }
        };
        for (size_t a = 0; a < n; ++a)
            for (size_t b = 0; b < n; ++b)
                if (a != b) dist[a][b] = distance(sounds[a], sounds[b]);
        auto merge = [&](size_t a, size_t b) {
            alive[a] = false;
            into[a] = int(b);
            Sound& t = sounds[b];
            Sound& s = sounds[a];
            if (s.table.size() > t.table.size())
                t.table.insert(t.table.end(), s.table.begin() + std::ptrdiff_t(t.table.size()), s.table.end());
            t.weight += s.weight;
            t.first = std::min(t.first, s.first);
            --count;
            row(b);
        };
        while (count > limit) {
            // The merge that costs the least: the frames of the sound times their cost with the closest one.
            size_t a = n, b = n;
            double best = HUGE_VAL;
            for (size_t i = 0; i < n; ++i) {
                if (!alive[i]) continue;
                for (size_t j = 0; j < n; ++j)
                    if (alive[j] && j != i) {
                        const double cost = double(sounds[i].weight) * dist[i][j];
                        if (cost < best) {
                            best = cost;
                            a = i;
                            b = j;
                        }
                    }
            }
            merge(a, b);
        }
    }
    // The sounds kept, in the order of their first note.
    std::vector<size_t> kept;
    for (size_t i = 0; i < n; ++i)
        if (alive[i]) kept.push_back(i);
    std::stable_sort(kept.begin(), kept.end(), [&](size_t a, size_t b) { return sounds[a].first < sounds[b].first; });
    std::vector<int> rank(n, -1);
    for (size_t k = 0; k < kept.size(); ++k) rank[kept[k]] = int(k);
    for (Note& x : notes) {
        int s = x.sound;
        const bool moved = into[size_t(s)] != s;
        while (into[size_t(s)] != s) s = into[size_t(s)];
        counts.merged += moved;
        x.sound = rank[size_t(s)];
    }
    std::vector<Sound> out;
    for (size_t i : kept) out.push_back(std::move(sounds[i]));
    return out;
}

// The project instrument that plays a sound: the generator of its kind and its patch (envelope, timer, LFO 1), its
// table as the Modulation table of 128 steps at one frame per step, Hold, and the instrument chained after it where
// the note goes on beyond the table (`link`). `name` is cut to the rule of instrument names.
Instrument instrumentOf(const Sound& s, const std::string& name) {
    Instrument ins;
    ins.used = true;
    ins.name = cleanInstrumentName(name);
    ins.level = 1.0;
    ymengine::TrackPatch& p = ins.patch;
    // The sound shows what the instrument is: the generator of its kind, also when its timer starts
    // after the first frame of the note, and the volume on the envelope when a step plays it, so that the interface
    // shows them when the instrument is loaded into a track. Each step keeps its own through its MIX and GEN rows,
    // which the playback follows: it does not change.
    const Generator kind = s.sid ? Generator::Sid
                           : s.fm ? Generator::Fm
                           : s.buzz ? Generator::SyncBuzzer
                                    : s.gen;
    p.generator = kind;
    const Step& head = s.table.front();
    const int mode = head.mix - 1;
    p.toneOn = (mode & 1) != 0;
    p.noiseOn = (mode & 2) != 0;
    p.envelopeVolume =
        std::any_of(s.table.begin(), s.table.end(), [](const Step& x) { return x.mix && ((x.mix - 1) & 4) != 0; });
    p.volume = 15;
    p.noisePeriod = 8;
    for (const Step& x : s.table)
        if (x.noise) {
            p.noisePeriod = x.noise;
            break;
        }
    if (s.ep) p.envPeriod = s.ep;
    p.envShape = s.shape;
    if (s.lfo.on) p.lfo = s.lfo;  // the free vibrato
    p.ornamentOn = true;
    p.ornamentLength = uint8_t(s.table.size());
    p.ornamentLoop = s.looping;  // Hold, or the cycle chained beyond a table
    p.link = s.link;
    p.ornamentRate = 1;
    for (size_t i = 0; i < s.table.size(); ++i) {
        const Step& x = s.table[i];
        p.ornamentPitch[i] = x.semis;
        p.ornamentVolume[i] = x.vol;
        p.ornamentNoise[i] = 0;
        p.rows.period[i] = x.per;
        p.rows.noise[i] = x.noise;
        p.rows.mix[i] = x.mix;
        p.rows.env[i] = x.env;
        p.rows.envPer[i] = x.envPer;
        p.rows.timer[i] = x.tmr;
        p.rows.sidDepth[i] = x.sdp;
        p.rows.buzzFm[i] = x.bfm;
        // GEN of the step against the generator of the sound (0: the note's), brought to that of the instrument.
        const Generator g = x.gen ? genOf(x.gen) : s.gen;
        p.rows.gen[i] = g == kind ? 0 : genCode(g);
    }
    if (s.sid) {
        p.sidForm = ymengine::SidForm::Custom;
        p.sidWaveLen = uint8_t(std::min(s.wave.size(), p.sidWave.size()));
        for (size_t i = 0; i < p.sidWaveLen; ++i) p.sidWave[i] = s.wave[i];
        p.sidRatio = s.sidRatio;
    }
    if (s.fm) {
        p.fmWaveLen = uint8_t(std::min(s.wave.size(), p.fmWave.size()));
        p.fmScale = s.fmSemis ? ymengine::FmScale::Semitones : ymengine::FmScale::Ratios;
        auto& wave = s.fmSemis ? p.fmSemi : p.fmWave;
        for (size_t i = 0; i < p.fmWaveLen; ++i) wave[i] = s.wave[i];
        p.sidRatio = s.sidRatio;
    }
    p.timerHz = s.timerHz;
    if (s.sid) p.ymPad = s.pad;  // the square at period 0 under the SID
    if (s.sidHold)
        p.pitchMatrix = uint16_t(p.pitchMatrix &
                                 ~ymengine::pitchBit(ymengine::PitchSource::Table, ymengine::PitchTarget::Timer));
    if (s.squareHold)
        p.pitchMatrix = uint16_t(p.pitchMatrix &
                                 ~ymengine::pitchBit(ymengine::PitchSource::Table, ymengine::PitchTarget::Square));
    if (s.buzz) {
        p.buzzLen = uint8_t(std::min(s.wave.size(), p.buzzShapes.size()));
        for (size_t i = 0; i < p.buzzLen; ++i) p.buzzShapes[i] = s.wave[i];
        for (size_t i = 0; i < p.buzzLen && i < s.envSemis.size(); ++i) p.buzzSemis[i] = s.envSemis[i];
        if (s.shapeB >= 0) {
            p.buzzB = true;
            p.buzzBShape = uint8_t(s.shapeB);
            p.buzzBCents = float(s.centsB);
        }
    }
    if (s.syncSq) {
        p.syncSquare = true;
        p.sidRatio = s.sidRatio;
    }
    if (s.gen == Generator::SyncBuzzer || s.buzz) {
        p.envTuned = s.tuned;
        p.envRatioN = s.ratio;
        p.envRatioD = s.ratioD;
        p.envFineCents = s.envFine;
        p.ymPad = s.pad;
        // The envelope follows the pitch of the table, as the square and the timer do; not the period that an SNDH
        // timer's tune writes, which the ENV and EPR rows play.
        if (!s.fixedEp)
            p.pitchMatrix = uint16_t(p.pitchMatrix |
                                     ymengine::pitchBit(ymengine::PitchSource::Table, ymengine::PitchTarget::Buzzer));
    }
    return ins;
}

// Short kind of a sound, for the names of the imported instruments: SID, FM, Buzz, Env, then Noise, Mix or Tone
// from the mixer of its first step.
std::string kindName(const Sound& s) {
    if (s.sid) return "SID";
    if (s.fm) return "FM";
    if (s.gen == Generator::SyncBuzzer || s.buzz) return "Buzz";
    if (s.ep) return "Env";
    const int mode = s.table.front().mix - 1;
    return (mode & 3) == 2 ? "Noise" : (mode & 3) == 3 ? "Mix" : "Tone";
}

// --------------------------------------------------------------------------------------------- Steps
// Stage 7 helpers: what a step of a track holds, and the gate of a note that ends within a step.
// What one step of a track holds.
struct Cell {
    int note = -1;  // MIDI note of an attack
    bool tie = false;
    uint8_t gat = 0, mix = 0;
    uint16_t ins = 0;
    int delay = 0, retrig = -1, fine = 0, shape = 0;
    int cut = 0;  // Cxx: the tick (frame of the step) where the note stops, in place of GAT at a high rate
    int vib = 0;  // Vxx of a note whose sound has a chip vibrato: 1 + the step of the cycle it starts on
    bool vibSet = false;  // written whatever the Vxx in force: it sets a cycle on Free run
    int bank = 0;  // the pitch table of the bank the note plays, from 1; 0: its sound's own rows (M01)
    int vol = 15;  // VOL of the note (Subtracted step volume)
    bool operator==(const Cell&) const = default;
};

// GAT of a note that sounds `frames` frames of a step (or of its rest after Dxx) of `of` frames: its release half a
// frame before the frame where it is silent, so that the tick of that frame finds it released. The release is the
// engine's fade of 64 steps of 1 / 48 000 s, which the voice plays to its end: `fade` is its length in frames
// (1.28 at 960 Hz). Where it would outlast the frame, the release comes earlier, so that the fade ends before it;
// below about 375 Hz, half a frame is enough and nothing changes.
int gatPct(int frames, int of, double fade) {
    of = std::max(1, of);
    int p = std::clamp((2 * frames - 1) * 50 / of, 1, 99);
    while (p > 1 && double(p) * of / 100 + fade >= double(frames)) --p;
    return p;
}

// Text of the alert: "n thing" or "n things", and a time in seconds to a tenth.
std::string count(int n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

std::string seconds(double s) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f s", s);
    for (char* p = b; *p; ++p)  // a point whatever the locale of the host
        if (*p == ',') *p = '.';
    return b;
}

}  // namespace

// --------------------------------------------------------------------------------------------- Frames of a file
// Stage 1: a YM file's frames (here), then an SNDH capture's (registerTune further down) and the helpers that read
// the writes of its timer interrupts.
RegisterTune registerTune(const ymio::YmFile& f) {
    using ymio::YmFormat;
    RegisterTune t;
    t.title = f.title;
    t.author = f.author;
    t.rate = std::max<uint32_t>(1, f.playerRate);
    t.clockHz = f.clock.hz();
    t.zeroEpSlowest = true;
    const uint32_t max = kRegisterImportMaxSeconds * t.rate;
    const uint32_t n = std::min(f.frameCount, max);
    t.cutFrames = f.frameCount - n;
    t.frames.resize(n);
    t.restart.assign(n, 0);
    uint8_t shape = 0, r11 = 0;
    for (uint32_t i = 0; i < n; ++i) {
        std::array<uint8_t, 14>& r = t.frames[i];
        for (unsigned k = 0; k <= 12; ++k) r[k] = f.reg(i, k);
        const uint8_t r13 = f.reg(i, 13);
        bool fx = false;
        if (f.format == YmFormat::YM2) {
            // Mad Max: R13 ≠ $FF writes R11, R12 = 0 and shape $A; bit 7 of R10 plays a digidrum on channel C.
            if (r13 != 0xff) {
                r11 = r[11];
                shape = 10;
                t.restart[i] = 1;
            }
            r[11] = r11;
            r[12] = 0;
            if (r[10] & 0x80) {
                r[10] = 0;
                ++t.digidrums;
                fx = true;
            }
        } else {
            if (r13 != 0xff) {
                shape = r13 & 15;
                t.restart[i] = 1;
            }
            if (f.format == YmFormat::YM5 || f.format == YmFormat::YM6) {
                // Effect codes (YmPlayer::decodeFx): R1 and R3, bits 4-5 the channel + 1, bits 6-7 the type ($00
                // SID, $40 digidrum, $80 Sinus-SID, $C0 Sync Buzzer); the channel's volume register holds its value.
                for (int slot = 0; slot < 2; ++slot) {
                    unsigned code = f.reg(i, slot ? 3 : 1) & 0xf0;
                    if (f.format == YmFormat::YM5) {
                        code &= 0x30;
                        if (code) code |= slot ? 0x40u : 0x00u;
                    }
                    if (!(code & 0x30)) continue;
                    fx = true;
                    const int voice = int((code & 0x30) >> 4) - 1;
                    if ((code & 0xc0) == 0x40) {  // a drum number, not a volume
                        r[size_t(8 + voice)] = 0;
                        ++t.digidrums;
                    } else if ((code & 0xc0) == 0xc0) {  // a shape: the voice plays the envelope
                        r[size_t(8 + voice)] = 0x10;
                    }
                }
            }
        }
        r[13] = shape;
        r[1] &= 15;
        r[3] &= 15;
        r[5] &= 15;
        r[6] &= 31;
        r[7] &= 63;
        for (unsigned k = 8; k <= 10; ++k) r[k] &= 31;
        t.effectFrames += fx;
    }
    t.loopFrame = f.loopFrame < n ? int(f.loopFrame) : 0;
    return t;
}

namespace {

// A frame as it is heard: the tone period of a voice whose tone is off or that is silent, the noise period
// when no voice plays the noise, the envelope's registers when no voice is on it, the mixer bits of a silent voice and
// the I/O bits of R7 set to the same.
std::array<uint8_t, 14> heardFrame(std::array<uint8_t, 14> r) {
    r[7] &= 0x3f;
    bool noise = false, env = false;
    for (int v = 0; v < 3; ++v) {
        const uint8_t vol = r[size_t(8 + v)] & 0x1f;
        if (!vol) r[7] |= uint8_t(9 << v);  // a silent voice: its tone and noise off
        if (!vol || (r[7] >> v & 1)) r[size_t(2 * v)] = r[size_t(2 * v + 1)] = 0;
        else r[size_t(2 * v + 1)] &= 0x0f;
        if (vol && !(r[7] >> (v + 3) & 1)) noise = true;
        env = env || (vol & 0x10);
        r[size_t(8 + v)] = vol;
    }
    r[6] = noise ? r[6] & 0x1f : 0;
    if (!env) r[11] = r[12] = r[13] = 0;
    return r;
}

// Cuts the tune after its first pass, at a + p, and loops it at frame a.
void cutLoop(RegisterTune& t, size_t a, size_t p) {
    t.frames.resize(a + p);
    t.restart.resize(a + p);
    if (!t.effects.empty()) t.effects.resize(a + p);
    t.loopFrame = int(a);
}

// The end of a capture that repeats an earlier part, of 20 seconds at least: the tune is cut after its first pass,
// and loops where the repeat starts. A repeat with a few frames that differ (at most 1 in 10, never 3 in a row: a drum
// of random pitch, Quadralien's hit every 16 frames, Indus, 05/12/2026) where none repeats exactly; it starts
// where the frames that differ grow denser. An end where nothing changes (a silence) is no repeat.
}  // namespace

namespace {

// findRegisterLoop on the frames as they are written, or (`byEar`) as they are heard: a register that no
// voice plays (the period of a voice whose tone is off or silent, the noise period with no noise on, the envelope with
// no voice on it) left out, as Starray's subsong 4 writes its noise period with the noise off differently in each
// pass, and then the voices that repeat.
void findLoop(RegisterTune& t, bool byEar) {
    const size_t n = t.frames.size();
    const size_t w = std::min<size_t>(size_t(t.rate) * 20, n / 3);
    if (w < size_t(t.rate) * 4) return;
    // (the frames themselves where they are read as written: no copy)
    std::vector<std::array<uint8_t, 14>> byEarFrames;
    if (byEar) {
        byEarFrames.resize(n);
        for (size_t i = 0; i < n; ++i) byEarFrames[i] = heardFrame(t.frames[i]);
    }
    const std::vector<std::array<uint8_t, 14>>& heard = byEar ? byEarFrames : t.frames;
    std::vector<uint64_t> h(n);
    for (size_t i = 0; i < n; ++i) {
        uint64_t x = 1469598103934665603ull;
        for (uint8_t b : heard[i]) x = (x ^ b) * 1099511628211ull;
        h[i] = (x ^ t.restart[i]) * 1099511628211ull;
    }
    // Polynomial hash of the windows of w frames.
    constexpr uint64_t kBase = 0x9E3779B97F4A7C15ull;
    std::vector<uint64_t> pre(n + 1, 0);
    for (size_t i = 0; i < n; ++i) pre[i + 1] = pre[i] * kBase + h[i];
    uint64_t pw = 1;
    for (size_t i = 0; i < w; ++i) pw *= kBase;
    auto win = [&](size_t i) { return pre[i + w] - pre[i] * pw; };
    const size_t tail = n - w;
    if (std::all_of(h.begin() + std::ptrdiff_t(tail), h.end(), [&](uint64_t x) { return x == h[tail]; })) return;
    const uint64_t target = win(tail);
    auto same = [&](size_t a, size_t b) { return heard[a] == heard[b] && t.restart[a] == t.restart[b]; };
    for (size_t j = n - 2 * w + 1; j-- > 0;) {
        if (win(j) != target) continue;
        bool equal = true;
        for (size_t i = 0; i < w && equal; ++i) equal = same(j + i, tail + i);
        if (!equal) continue;
        const size_t p = tail - j;
        size_t a = j;
        while (a > 0 && same(a - 1, a - 1 + p)) --a;
        cutLoop(t, a, p);
        return;
    }
    // The near repeats: the periods that runs of 4 frames of the end find earlier (a run found more than 64 times, a
    // silence or a held sound, says nothing), the shortest that holds first.
    constexpr size_t kRun = 4, kCommon = 64;
    std::unordered_map<uint64_t, std::vector<uint32_t>> at;
    auto run = [&](size_t i) { return pre[i + kRun] - pre[i] * (kBase * kBase * kBase * kBase); };
    for (size_t j = 0; j + w <= tail; ++j) {
        std::vector<uint32_t>& v = at[run(j)];
        if (v.size() <= kCommon) v.push_back(uint32_t(j));
    }
    std::unordered_map<size_t, uint32_t> votes;
    for (size_t i = tail; i + kRun <= n; ++i)
        if (const auto it = at.find(run(i)); it != at.end() && it->second.size() <= kCommon)
            for (const uint32_t j : it->second) ++votes[i - j];
    std::vector<size_t> periods;
    for (const auto& [p, v] : votes)
        if (p >= w && p <= tail && v * 4 >= w) periods.push_back(p);  // j = tail - p below: none before the tune
    std::sort(periods.begin(), periods.end());
    constexpr size_t kSpan = 64, kDense = kSpan / 10, kInRow = 2;
    for (const size_t p : periods) {
        const size_t j = tail - p;
        size_t differ = 0, row = 0;
        bool holds = true;
        for (size_t i = 0; i < w && holds; ++i) {
            row = same(j + i, tail + i) ? 0 : row + 1;
            differ += row > 0;
            holds = row <= kInRow && differ * 10 <= w;
        }
        if (!holds) continue;
        // Back from j while the frames that differ stay sparse within the next kSpan, then on to a frame that repeats.
        std::vector<uint8_t> off;  // 1 where frame a + k differs, k from 0
        size_t a = j, inSpan = 0;
        row = 0;
        for (size_t i = 0; i < kSpan && i < w && j + i < tail; ++i) {  // (j + i + p within the capture)
            off.push_back(!same(j + i, j + i + p));
            inSpan += off.back();
        }
        while (a > 0) {
            const bool d = !same(a - 1, a - 1 + p);
            const size_t r = d ? row + 1 : 0;
            const size_t dense = inSpan + d - (off.size() >= kSpan ? off[kSpan - 1] : 0);
            if (r > kInRow || dense > kDense) break;
            off.insert(off.begin(), uint8_t(d));
            if (off.size() > kSpan) off.pop_back();
            inSpan = dense;
            row = r;
            --a;
        }
        while (a < j && !same(a, a + p)) ++a;
        cutLoop(t, a, p);
        return;
    }
    if (!byEar) return;
    // The voices that repeat (Indus, 06/12/2026 04:20, Starray's subsong 4, whose tags give 4 468 frames,
    // goes back after 13 405; its drums of voice A come a frame earlier or later in each pass, 1 frame in 8): two
    // voices that repeat in 98 % of the frames at least, the third in 80 %; the loop starts where two voices stop
    // repeating.
    auto voiceSame = [&](size_t a, size_t b, int v) {
        return heard[a][size_t(2 * v)] == heard[b][size_t(2 * v)] &&
               heard[a][size_t(2 * v + 1)] == heard[b][size_t(2 * v + 1)] &&
               heard[a][size_t(8 + v)] == heard[b][size_t(8 + v)] &&
               ((heard[a][7] ^ heard[b][7]) & (9 << v)) == 0 &&
               (!(~heard[a][7] & (8 << v)) || heard[a][6] == heard[b][6]);
    };
    auto voicesSame = [&](size_t a, size_t b) {
        int k = 0;
        for (int v = 0; v < 3; ++v) k += voiceSame(a, b, v);
        return k;
    };
    // The same note heard (Indus, 07/12/2026 09:26, Starray's subsong 4, whose voices B and C play a vibrato
    // and an octave blip that run on from pass to pass, at another phase in each, and whose sections come a frame
    // earlier or later): the same volume and mixer, a period within 3 % (a vibrato), at that frame or the one before or
    // after.
    auto voiceClose = [&](size_t a, size_t b, int v) {
        auto near = [&](size_t x) {
            const auto& r = heard[a];
            const auto& q = heard[x];
            if (r[size_t(8 + v)] != q[size_t(8 + v)] || ((r[7] ^ q[7]) & (9 << v)) != 0) return false;
            const int pa = r[size_t(2 * v)] | (r[size_t(2 * v + 1)] & 15) << 8;
            const int pb = q[size_t(2 * v)] | (q[size_t(2 * v + 1)] & 15) << 8;
            return std::abs(pa - pb) * 100 <= std::max(pa, pb) * 3;
        };
        return near(b) || (b > 0 && near(b - 1)) || (b + 1 < n && near(b + 1));
    };
    auto voicesClose = [&](size_t a, size_t b) {
        int k = 0;
        for (int v = 0; v < 3; ++v) k += voiceClose(a, b, v);
        return k;
    };
    for (const size_t p : periods) {
        const size_t j = tail - p;
        std::array<size_t, 3> equal{};
        for (size_t i = 0; i < w; ++i)
            for (int v = 0; v < 3; ++v) equal[size_t(v)] += voiceSame(j + i, tail + i, v);
        std::sort(equal.begin(), equal.end());
        if (equal[1] * 100 < w * 98 || equal[0] * 100 < w * 80) continue;
        // Back from j by blocks of kSpan frames while two voices repeat (voiceClose) in 80 % of a block at least, then
        // on to a frame where the three repeat.
        size_t a = j;
        while (a > 0) {
            const size_t b = a >= kSpan ? a - kSpan : 0;
            size_t two = 0;
            for (size_t i = b; i < a; ++i) two += voicesClose(i, i + p) >= 2;
            if (two * 10 < (a - b) * 8) break;
            a = b;
        }
        while (a < j && voicesSame(a, a + p) < 3) ++a;
        cutLoop(t, a, p);
        return;
    }
}

}  // namespace

// The loop of the frames as they are written; where none is found, of the frames as they are heard (the loops
// that the import found before stay where they were).
void findRegisterLoop(RegisterTune& t) {
    findLoop(t, false);
    if (t.loopFrame < 0) findLoop(t, true);
}

namespace {

// A write of a timer interrupt to the volume register of a voice, within a tick.
struct VolWrite {
    uint64_t cycle;
    uint8_t value;
    uint8_t env = 0;  // bit 4 of value (the voice on the envelope): the envelope's level then, 4-bit
    // R13 of a timer: the envelope period that the interrupt wrote too, or a timer before it since the play
    // routine wrote one (1 at least); 0: none
    uint16_t ep = 0;
};

// An R13 write of a timer as the cycles of a sync buzzer compare it: its shape, and with `byEp` the envelope period
// written with it.
uint32_t buzzKey(const VolWrite& w, bool byEp) noexcept { return w.value | (byEp ? uint32_t(w.ep) << 8 : 0); }

// Volume writes of a timer interrupt at a steady rate (4 at least, within 5 % or 32 cycles of their mean gap for 4 in 5):
// that gap in cycles, 0 otherwise.
template <class V>
double steadyGap(const V& w) {
    const size_t n = w.size();
    if (n < 4 || w.back().cycle <= w.front().cycle) return 0;
    const double gap = double(w.back().cycle - w.front().cycle) / double(n - 1);
    size_t uneven = 0;
    for (size_t i = 1; i < n; ++i)
        uneven += std::abs(double(w[i].cycle - w[i - 1].cycle) - gap) > std::max(32.0, gap * 0.05);
    return uneven * 5 > n - 1 ? 0 : gap;
}

// The cycle of q writes (2 to 16) whose length stays steady while the writes within it come at uneven times (P5 of the
// corpus report: Frequent's Shared Hell, a SID whose two steps last 8 080 and 9 080 cycles; Harde Kanter, interrupts
// that jitter): the mean length of a cycle, 0 otherwise. Two cycles at least, within 4 % or 64 cycles.
template <class V>
double cycleLength(const V& w, size_t q) {
    const size_t n = w.size();
    if (q < 2 || n < 2 * q + 1) return 0;
    const double len = double(w.back().cycle - w[n - 1 - q * ((n - 1) / q)].cycle) / double((n - 1) / q);
    for (size_t i = 0; i + q < n; ++i)
        if (std::abs(double(w[i + q].cycle - w[i].cycle) - len) > std::max(64.0, len * 0.04)) return 0;
    return len;
}

// Volume writes of a timer at a steady rate, or in a cycle of steady length (cycleLength): the mean gap between two
// writes, 0 otherwise.
template <class V>
double cycleGap(const V& w) {
    if (const double gap = steadyGap(w); gap > 0) return gap;
    for (size_t q = 2; q <= 16 && 2 * q + 1 <= w.size(); ++q)
        if (const double len = cycleLength(w, q); len > 0) return len / double(q);
    return 0;
}

// A write of a timer interrupt to the tone period of a voice (its two registers written together are one).
struct PeriodWrite {
    uint64_t cycle;
    uint16_t period;
};

// An FM of the timer interrupts (P5 of the corpus report: Skuggemannen's Bosmang, 1432 and 716 in turn; maxYMiser's
// Square FM): the tone period of a voice written in a cycle of 2 to 16 periods, at a steady rate or a cycle of steady
// length. The note is the longest period, each step its semitones above it, the rate that of the interrupts.
bool timerFm(const std::vector<PeriodWrite>& w, double clock, uint16_t& note, TimerEffect& fx) {
    const size_t n = w.size();
    if (n < 4 || w.back().cycle <= w.front().cycle) return false;
    size_t p = 0;
    for (size_t q = 2; q <= 16 && 2 * q <= n && !p; ++q) {
        bool same = true;
        for (size_t i = q; i < n && same; ++i) same = w[i].period == w[i - q].period;
        if (same) p = q;
    }
    if (!p) return false;
    double gap = steadyGap(w);
    if (gap <= 0) {
        const double len = cycleLength(w, p);
        if (len <= 0) return false;
        gap = len / double(p);
    }
    size_t from = 0;
    uint16_t top = 0;
    for (size_t k = 0; k < p; ++k)
        if (w[n - p + k].period > top) {
            top = w[n - p + k].period;
            from = k;
        }
    if (top == 0) return false;
    // A period of 0 or 1 written by an interrupt resets the square's edge (the square-sync of AtariAudio): a sync
    // square, not an FM (Modmate's A Blend Of Draconus: 239 and 0 in turn).
    for (size_t k = 0; k < p; ++k)
        if (w[n - p + k].period <= 1) return false;
    note = top;
    fx = {};
    fx.gen = Generator::Fm;
    fx.semis = true;
    fx.steps = uint8_t(p);
    for (size_t i = 0; i < p; ++i) {
        const uint16_t q = w[n - p + (from + i) % p].period;
        fx.wave[i] = uint8_t(std::clamp<long>(std::lround(12 * std::log2(double(top) / std::max<uint16_t>(q, 1))), 0,
                                              ymengine::kFmSemitoneMax));
    }
    fx.hz = clock / gap;
    return true;
}

// A SID played by timer interrupts: the volume register of a voice written over and over within the tick, at a
// steady rate, with a cycle of 2 to 16 levels (the same level each time: that volume). The frame's volume becomes the
// highest level, the effect its waveform at volume 15 (the levels below the highest, from the highest on; level 0
// stays 0, silent at every volume) and the interrupt rate; false for other writes (a sample, a change of volume, an
// uneven rate).
// `w`: the volume writes of one voice (within the tick, or over the frames before for a slow timer), `clock` the
// cycles per second of their `cycle`s; `vol` gets the frame's volume and `fx` the effect.
bool timerSid(const std::vector<VolWrite>& w, double clock, uint8_t& vol, TimerEffect& fx) {
    const size_t n = w.size();
    if (n < 4 || w.back().cycle <= w.front().cycle) return false;
    // On the envelope (Mad Max's Masterblazer: the envelope, then 0, at the pitch of the note): bit 4 is its
    // highest level, the others play as written; not with a level of 15 besides.
    // An envelope that holds one level over the writes (ended, MotionRide's 367 Days: shape 0, the SID's other step
    // at 14) plays that level: a SID of plain levels.
    bool env = false, full = false, held = true;
    int envLevel = -1;
    for (const VolWrite& x : w) {
        if (!(x.value & 16)) continue;
        held = held && (envLevel < 0 || envLevel == x.env);
        envLevel = x.env;
    }
    const auto level = [&](uint8_t v) { return uint8_t(v & 16 ? (held ? envLevel : 16) : v); };
    for (const VolWrite& x : w) {
        env = env || level(x.value) == 16;
        full = full || level(x.value) == 15;
    }
    if (env && full) return false;
    size_t p = 0;
    for (size_t q = 1; q <= 16 && 2 * q <= n && !p; ++q) {
        bool same = true;
        for (size_t i = q; i < n && same; ++i) same = level(w[i].value) == level(w[i - q].value);
        if (same) p = q;
    }
    // A SID whose note volume moves while it plays (P5: 505's Ahead, 13 0 13 0 12 0 12 0 11 0; a fade under the
    // timer): each cycle the levels of the last one moved by its offset, as the routine lowers each step by what the
    // volume lacks to 15 (a level of 0 stays 0, or rises up to the offset), the offset changing by 2 at most from one
    // cycle to the next, the depth of the wave 4 levels at least. The wave and the volume are those of the last cycle.
    if (!p && !env)
        for (size_t q = 2; q <= 16 && 2 * q <= n && !p; ++q) {
            std::array<int, 16> last{};
            int maxL = 0, minL = 15;
            for (size_t k = 0; k < q; ++k) {
                maxL = std::max(maxL, last[k] = level(w[n - q + k].value));
                minL = std::min(minL, last[k]);
            }
            if (maxL - minL < 4) continue;  // a SID's depth, not a sample's slope
            bool ok = true;
            int d = 0;
            for (size_t c0 = n - q; ok && c0 > 0;) {  // the cycles before the last, from the end
                const size_t c = c0 >= q ? c0 - q : 0;
                int dc = INT_MIN;
                for (size_t i = c; i < c0; ++i)
                    if (last[(i + q - n % q) % q] == maxL) dc = level(w[i].value) - maxL;
                if (dc == INT_MIN) dc = d;  // a part of a cycle without its highest step
                ok = std::abs(dc - d) <= 2;
                for (size_t i = c; i < c0 && ok; ++i) {
                    const int l = last[(i + q - n % q) % q], v = level(w[i].value);
                    ok = l == 0 ? v <= std::max(0, dc) : v == std::clamp(l + dc, 0, 15);
                }
                d = dc;
                c0 = c;
            }
            if (ok) p = q;
        }
    if (!p) return false;
    // The timing: writes at a steady rate, or a cycle of steady length whose steps last unequal times (a pulse width).
    std::array<double, 16> dur{};
    double gap = steadyGap(w), len = 0;
    if (gap <= 0) {
        if (p == 1) {  // the same level written again and again: that volume, whatever the times
            vol = level(w.back().value);
            fx = {};
            return !env;
        }
        len = cycleLength(w, p);
        if (len <= 0) return false;
        std::array<int, 16> count{};
        for (size_t i = 0; i + 1 < n; ++i) {
            const size_t k = (i + p - n % p) % p;
            dur[k] += double(w[i + 1].cycle - w[i].cycle);
            ++count[k];
        }
        for (size_t k = 0; k < p; ++k) dur[k] = count[k] ? dur[k] / count[k] : len / double(p);
        gap = len / double(p);
    }
    std::array<uint8_t, 16> cyc{};  // the levels of the last cycle, by position
    uint8_t top = 0;
    for (size_t k = 0; k < p; ++k) top = std::max(top, cyc[k] = level(w[n - p + k].value));
    // (positions: k for w[n - p + k]; the k-th write of the last cycle)
    if (env && p == 1) return false;  // the envelope alone: no SID
    vol = env ? 16 : top;
    fx = {};
    if (p == 1) return true;
    size_t from = 0;
    for (size_t k = 0; k < p; ++k)
        if (cyc[k] == top && cyc[(k + p - 1) % p] != top) {
            from = k;
            break;
        }
    // Steps of unequal length: as many steps of the wave per level as its share of the cycle, on the fewest steps
    // (p to 16) that give each level its share within a tenth of a step, else the closest within half a step.
    std::array<int, 16> steps{};
    steps.fill(1);
    size_t total = p;
    if (len > 0) {
        double unequal = 0;
        for (size_t k = 0; k < p; ++k) unequal = std::max(unequal, std::abs(dur[k] - gap) / gap);
        if (unequal > 0.1) {
            double bestErr = 1e9;
            for (size_t m = p; m <= 16; ++m) {
                std::array<int, 16> c{};
                int sum = 0;
                double err = 0;
                for (size_t k = 0; k < p; ++k) {
                    const double x = dur[k] * double(m) / len;
                    c[k] = std::max(1, int(std::lround(x)));
                    sum += c[k];
                    err = std::max(err, std::abs(x - c[k]));
                }
                if (sum != int(m) || err >= bestErr - 1e-9) continue;
                bestErr = err;
                steps = c;
                total = m;
                if (err <= 0.1) break;
            }
            if (bestErr > 0.5) return false;
            gap = len / double(total);
        }
    }
    fx.gen = Generator::Sid;
    fx.steps = uint8_t(total);
    size_t at = 0;
    for (size_t i = 0; i < p; ++i) {  // a silent step stays silent at every volume; on the envelope, as written
        const uint8_t v = cyc[(from + i) % p];
        for (int j = 0; j < steps[(from + i) % p]; ++j)
            fx.wave[at++] = env ? uint8_t(std::min<int>(v, 15)) : v ? uint8_t(15 - (top - v)) : 0;
    }
    fx.hz = clock / gap;
    return true;
}

// A timer slower than the replay (720 Tune 1, a 200 Hz tune whose timer writes once a frame or less): its writes
// over the frames of `window` (the last kSlowFrames, a quarter of a second at least), one cycle of 2 steps at least seen twice, the last write
// within 1.5 gaps of the frame's end, a pitch of kMinPitchHz at least. The steady gap of the writes, 0 otherwise.
constexpr int kSlowFrames = 8;
// Every gap that steadyGap and cycleGap may return is known before their scans (the same expressions): when slowGap
// would keep none of them, 0 without the scans (optimisation review 22/11/2026, O11: slowRun tries every run length of
// the window, and these scans took 40 % of an SNDH import).
template <class V>
double slowGap(const V& window, uint64_t frameEnd, uint64_t frameCycles, bool cycles = false, bool anyRate = false) {
    const size_t n = window.size();
    if (n < 4) return 0;
    const auto kept = [&](double g) {
        return g > 0 && (anyRate || g * 4 > double(frameCycles)) && double(frameEnd - window.back().cycle) <= g * 1.5;
    };
    bool any = window.back().cycle > window.front().cycle &&
               kept(double(window.back().cycle - window.front().cycle) / double(n - 1));
    for (size_t q = 2; cycles && !any && q <= 16 && 2 * q + 1 <= n; ++q)
        any = kept(double(window.back().cycle - window[n - 1 - q * ((n - 1) / q)].cycle) / double((n - 1) / q) /
                   double(q));
    if (!any) return 0;
    const double gap = cycles ? cycleGap(window) : steadyGap(window);
    if (gap <= 0 || (!anyRate && gap * 4 <= double(frameCycles))) return 0;  // 4 writes a frame: the frame's own
    if (double(frameEnd - window.back().cycle) > gap * 1.5) return 0;
    return gap;
}

// The longest run of the last writes of a window (4 at least) that slowGap finds steady and `fits` takes: the
// writes before it belong to another note or another effect.
template <class Fits>
bool slowRun(const std::vector<VolWrite>& window, uint64_t frameEnd, uint64_t frameCycles, Fits&& fits,
             bool cycles = false, size_t minLen = 4) {
    for (size_t n = window.size(); n >= std::max<size_t>(4, minLen); --n) {
        const std::span<const VolWrite> last(window.end() - std::ptrdiff_t(n), window.end());  // (no copy, O11)
        const double gap = slowGap(last, frameEnd, frameCycles, cycles, minLen > 4);
        if (gap > 0 && fits(std::vector<VolWrite>(last.begin(), last.end()), gap)) return true;
    }
    return false;
}

// The writes of a window from kSlowFrames frames (a quarter of a second at least) before frameEnd on, `add` appended.
template <class W>
void slide(std::vector<W>& window, const std::vector<W>& add, uint64_t frameEnd, uint64_t frameCycles,
           double clock) {
    window.insert(window.end(), add.begin(), add.end());
    const uint64_t span = std::max(frameCycles * kSlowFrames, uint64_t(clock / 4));
    const auto keep = std::find_if(window.begin(), window.end(),
                                   [&](const W& w) { return w.cycle + span >= frameEnd; });
    window.erase(window.begin(), keep);
}

// A sync buzzer of the timer interrupts: R13 written at a steady rate, its shapes in a cycle of 1 to
// ymengine::kBuzzSteps (seen twice), at kMinPitchHz at least; the effect of the voices on the envelope.
// The envelope periods that its interrupts write in `eps`, by step (0: none written), those of its last
// cycle; `byEp`: the cycle of the shapes and periods (a period that moves the shapes do not show), otherwise of the
// shapes alone (the periods following a slide).
bool timerBuzzer(const std::vector<VolWrite>& w, double gap, double clock, TimerEffect& fx,
                 std::array<uint16_t, 16>& eps, bool byEp) {
    const size_t n = w.size();
    if (gap <= 0) return false;
    size_t p = 0;
    for (size_t q = 1; q <= size_t(ymengine::kBuzzSteps) && 2 * q <= n && !p; ++q) {
        bool same = true;
        for (size_t i = q; i < n && same; ++i) same = buzzKey(w[i], byEp) == buzzKey(w[i - q], byEp);
        if (same) p = q;
    }
    if (!p || clock / gap < kMinPitchHz) return false;
    fx = {};
    fx.gen = Generator::SyncBuzzer;
    fx.steps = uint8_t(p);
    eps = {};
    for (size_t i = 0; i < p; ++i) {
        fx.wave[i] = w[n - p + i].value;
        eps[i] = w[n - p + i].ep;
    }
    fx.hz = clock / gap;
    return true;
}

// A sync buzzer of the timer interrupts whose shapes come at uneven times (Tao's SillyLoop: 13, then 0 a
// third of the period later): a cycle of p shapes (1 to 8, seen twice) every T cycles, steady within 3 %, each shape
// at its place on a grid of N steps of the period (the fewest, up to ymengine::kBuzzSteps, within 2 % of T), Hold
// steps between; the last writes of the window that make one, the most first, the timer still writing at frameEnd.
bool timerBuzzerAt(const std::vector<VolWrite>& window, uint64_t frameEnd, double clock, TimerEffect& fx,
                   std::array<uint16_t, 16>& eps, bool byEp) {
    for (size_t m = window.size(); m >= 4; --m) {
        const std::vector<VolWrite> w(window.end() - std::ptrdiff_t(m), window.end());
        size_t p = 0;
        for (size_t q = 2; q <= 8 && 2 * q <= m && !p; ++q) {
            bool same = true;
            for (size_t i = q; i < m && same; ++i) same = buzzKey(w[i], byEp) == buzzKey(w[i - q], byEp);
            if (same) p = q;
        }
        if (!p) continue;
        bool shapes = false;  // two shapes at least: one rewritten is the steady buzzer's, or a timer that stops
        for (size_t i = 1; i < p && !shapes; ++i) shapes = buzzKey(w[i], byEp) != buzzKey(w[0], byEp);
        if (!shapes) continue;
        const double T = double(w[m - 1].cycle - w[(m - 1) % p].cycle) / double((m - 1) / p);
        if (T <= 0 || clock / T < kMinPitchHz) continue;
        // Still playing at the end of the frame: its next write within a period (Jess's Wave Mage Epilog: a buzzer
        // that stopped, its last writes still in the window).
        if (double(frameEnd - w[m - 1].cycle) > T * 1.03 + 64) break;
        bool steady = true;
        for (size_t i = p; i < m && steady; ++i)
            steady = std::abs(double(w[i].cycle - w[i - p].cycle) - T) <= std::max(64.0, T * 0.03);
        if (!steady) continue;
        // The place of each shape of the last cycle in the period, from its first, over the cycles of the run.
        const size_t c0 = m - p;
        std::array<double, 8> at{};
        for (size_t k = 0; k < p; ++k) {
            double sum = 0;
            int n = 0;
            for (size_t a = c0 % p; a + p <= m; a += p, ++n) sum += double(w[a + k].cycle - w[a].cycle) / T;
            at[k] = n ? sum / n : 0;
        }
        for (int N = int(p); N <= ymengine::kBuzzSteps; ++N) {
            std::array<int, 8> slot{};
            bool fits = true;
            for (size_t k = 0; k < p && fits; ++k) {
                slot[k] = int(std::lround(at[k] * N));
                fits = std::abs(at[k] - double(slot[k]) / N) <= 0.02 && slot[k] < N && (k == 0 || slot[k] > slot[k - 1]);
            }
            if (!fits) continue;
            fx = {};
            fx.gen = Generator::SyncBuzzer;
            fx.steps = uint8_t(N);
            eps = {};
            for (int i = 0; i < N; ++i) fx.wave[size_t(i)] = ymengine::kBuzzHold;
            for (size_t k = 0; k < p; ++k) {
                fx.wave[size_t(slot[k])] = w[c0 + k].value;
                eps[size_t(slot[k])] = w[c0 + k].ep;
            }
            fx.hz = clock * N / T;
            return true;
        }
    }
    return false;
}

// A sync buzzer of two timers (Indus, 11/11/2026 14:34): the writes split into two series, each of one shape
// at its own steady rate (within 64 cycles of its period from one write to the next, 3 % overall), however they
// interleave: Tao's mOdulator, 10 then 14 a little later in each period, that gap growing by 1/128 of the period a
// frame (Sillystomp: 13 then 10, 1/256); LSL's Morphonic Lab XI, 12 and 12 in pairs about 11 cents apart, then 12 at
// twice the rate of another 12. B's rate off A's by at most kBuzzBCentsMax, or the same rate with B in phase with A
// (within 2 % of the period: the first frames of such a note). A writes the lower shape; for one shape, the faster
// timer, or, within half an octave, the one that the other follows within half a period.
// A gap that moves only from frame to frame (Tao's: the same within a frame) gives B's rate by its step over the last
// frame of frameCycles. The last writes of the window that make one, the most first, the timers still writing at
// frameEnd.
bool timerBuzzerAB(const std::vector<VolWrite>& window, uint64_t frameEnd, uint64_t frameCycles, double clock,
                   TimerEffect& fx, std::array<uint16_t, 16>& eps, bool byEp) {
    for (size_t m = window.size(); m >= 6; --m) {
        const std::vector<VolWrite> w(window.end() - std::ptrdiff_t(m), window.end());
        // The series of w[0]: its period the gap to one of the next writes, each write within 64 cycles (1 %) of
        // where the one before it says, of w[0]'s shape; the others the second series.
        std::vector<uint8_t> inA;
        bool found = false;
        for (size_t j = 1; j <= 4 && j < m && !found; ++j) {
            const double T = double(w[j].cycle - w[0].cycle);
            if (T <= 0 || clock / T < kMinPitchHz) continue;
            inA.assign(m, 0);
            inA[0] = 1;
            double next = double(w[0].cycle) + T;
            const double tol = std::max(64.0, T * 0.01);
            size_t nA = 1;
            for (size_t i = 1; i < m; ++i) {
                if (double(w[i].cycle) < next - tol) continue;
                if (double(w[i].cycle) > next + tol) break;  // a write of A missing: not this period
                if (buzzKey(w[i], byEp) != buzzKey(w[0], byEp)) continue;
                inA[i] = 1;
                ++nA;
                next = double(w[i].cycle) + T;
            }
            if (nA < 3 || nA + 3 > m || double(w[m - 1].cycle) > next + tol) continue;
            found = true;
        }
        if (!found) continue;
        std::vector<size_t> A, B;
        for (size_t i = 0; i < m; ++i) (inA[i] ? A : B).push_back(i);
        bool oneShape = true;
        for (const size_t i : B) oneShape = oneShape && buzzKey(w[i], byEp) == buzzKey(w[B[0]], byEp);
        if (!oneShape) continue;
        const auto rate = [&](const std::vector<size_t>& x, double& hz) {
            const double T = double(w[x.back()].cycle - w[x[0]].cycle) / double(x.size() - 1);
            if (T <= 0) return false;
            for (size_t i = 1; i < x.size(); ++i)
                if (std::abs(double(w[x[i]].cycle - w[x[i - 1]].cycle) - T) > std::max(64.0, T * 0.03)) return false;
            hz = clock / T;
            return true;
        };
        double hzA = 0, hzB = 0;
        if (!rate(A, hzA) || !rate(B, hzB) || std::min(hzA, hzB) < kMinPitchHz) continue;
        if (double(frameEnd - w[m - 1].cycle) > clock / std::min(hzA, hzB) * 1.03 + 64) break;  // stopped
        // Which is A.
        const bool same = buzzKey(w[A[0]], byEp) == buzzKey(w[B[0]], byEp);
        bool swap = !same && w[B[0]].value < w[A[0]].value;
        if (same) {
            if (std::abs(std::log2(hzB / hzA)) > 0.5) swap = hzB > hzA;
            else {  // B after A within half a period
                const double T = clock / hzA;
                const double g = std::fmod(double(w[B.back()].cycle) - double(w[A.back()].cycle) + 4 * T, T);
                swap = g > T / 2;
            }
        }
        if (swap) {
            std::swap(A, B);
            std::swap(hzA, hzB);
        }
        // The gap of each B after the A before it, by frame (0: this one).
        const double T = clock / hzA;
        if (frameCycles > 0 && std::abs(std::log2(hzB / hzA)) < 0.1) {
            std::map<int64_t, std::pair<double, double>> gaps;  // frame back -> lowest, highest gap
            bool stepped = true;
            for (const size_t i : B) {
                const auto a = std::find_if(A.rbegin(), A.rend(), [&](size_t k) { return k < i; });
                if (a == A.rend()) continue;
                const double g = double(w[i].cycle - w[*a].cycle);
                const int64_t k = int64_t((frameEnd - 1 - w[i].cycle) / frameCycles);
                auto [it, fresh] = gaps.try_emplace(k, g, g);
                if (!fresh) {
                    it->second.first = std::min(it->second.first, g);
                    it->second.second = std::max(it->second.second, g);
                }
            }
            for (const auto& [k, g] : gaps) stepped = stepped && g.second - g.first <= 16;
            if (stepped && gaps.size() >= 2) {  // the step of the last frame (the tune's sweep starts slower)
                const auto& newest = gaps.begin()->second;
                const auto& before = std::next(gaps.begin())->second;
                const double frames = double(std::next(gaps.begin())->first - gaps.begin()->first);
                double d = newest.first - before.first;  // B's lag gained, within half a period either way
                if (d > T / 2) d -= T;
                if (d < -T / 2) d += T;
                const double k = 1 - d / frames / double(frameCycles);
                if (k > 0) hzB = hzA * k;
            }
        }
        const double cents = 1200 * std::log2(hzB / hzA);
        if (std::abs(cents) > ymengine::kBuzzBCentsMax + 0.5) continue;
        if (std::abs(cents) < 0.3) {  // the same rate: B in phase with A
            const double g = std::fmod(double(w[B.back()].cycle) - double(w[A.back()].cycle) + 4 * T, T);
            if (std::min(g, T - g) > 0.02 * T) continue;
        }
        fx = {};
        fx.gen = Generator::SyncBuzzer;
        fx.steps = 1;
        fx.wave[0] = w[A.back()].value;
        fx.hz = hzA;
        fx.shapeB = w[B.back()].value;
        fx.hzB = hzA * std::exp2(std::clamp(cents, -ymengine::kBuzzBCentsMax, ymengine::kBuzzBCentsMax) / 1200);
        eps = {};
        eps[0] = w[A.back()].ep;
        return true;
    }
    return false;
}

// The envelope periods that a timer's sync buzzer writes with its steps (Ultrasyd's New Frontier: 13 and 12,
// 0 and 24 in turn): each step's period, or the period of the step before where its interrupt wrote none; the
// frame's period the longest, each step its semitones above it (ymengine::fmSemitonePeriod, the fewest that give
// it, octaves first, then the nearest to the ratio of the two periods: 12 for 24 and 12, which 11 gives too, and for
// 3 and 1, half of 3 rounded down, which 19 gives too). 0: no period written; 1:
// fx.envSemis set, `top` the frame's period; -1: a period that no semitone gives.
int buzzerSemis(const std::array<uint16_t, 16>& written, TimerEffect& fx, uint16_t& top) {
    const int n = std::clamp<int>(fx.steps, 1, 16);
    int last = -1;
    for (int i = 0; i < n; ++i)
        if (written[size_t(i)]) last = i;
    if (last < 0) return 0;
    std::array<uint16_t, 16> eps{};
    uint16_t held = written[size_t(last)];
    for (int i = 0; i < n; ++i) eps[size_t(i)] = held = written[size_t(i)] ? written[size_t(i)] : held;
    top = *std::max_element(eps.begin(), eps.begin() + n);
    for (int i = 0; i < n; ++i) {
        const double ideal = 12 * std::log2(double(top) / std::max<uint16_t>(1, eps[size_t(i)]));
        int best = -1;
        for (int t = 0; t <= ymengine::kFmSemitoneMax; ++t) {
            if (ymengine::fmSemitonePeriod(top, t) != eps[size_t(i)]) continue;
            const bool oct = t % 12 == 0, bestOct = best >= 0 && best % 12 == 0;
            if (best < 0 || (oct && !bestOct) || (oct == bestOct && std::abs(t - ideal) < std::abs(best - ideal)))
                best = t;
        }
        if (best < 0) return -1;
        fx.envSemis[size_t(i)] = uint8_t(best);
    }
    return 1;
}

}  // namespace

namespace {

// The frames of the STE DMA sound as sounds and hits: a sound per different bytes, rate, mono or stereo and
// loop; a hit where a frame starts, until the next one, the DMA switched off or a silent frame. More sounds than the
// DMA slots (a routine that mixes its voices into the frames, as module players do): t.dac, the sound left out.
void dmaOf(const ymio::SndhCapture& cap, const std::vector<uint64_t>& ticks, RegisterTune& t) {
    t.ste = cap.dacUsed() || !cap.dmaFrames().empty();
    t.dac = false;
    if (!cap.dacUsed()) return;
    const auto frameOf = [&](uint64_t sample) {
        const uint64_t c = cap.cycleOf(sample);
        return std::max(0, int(std::upper_bound(ticks.begin(), ticks.end(), c) - ticks.begin()) - 1);
    };
    std::vector<RegisterTune::DmaSound> sounds;
    std::vector<RegisterTune::DmaHit> hits;
    bool lost = false;
    for (const ymio::SndhDmaFrame& f : cap.dmaFrames()) {
        const int at = frameOf(f.sample);
        if (at >= int(t.frames.size())) break;  // captured past the frames kept
        if (!hits.empty() && (hits.back().end < 0 || hits.back().end > at)) hits.back().end = at;  // the next frame,
                                                                                                  // or the DMA off
        if (f.id == -2) lost = true;
        if (f.id < 0) continue;
        RegisterTune::DmaSound d;
        d.rate = uint8_t(f.mode & 3);
        d.stereo = !(f.mode & 0x80);
        d.loop = (f.ctrl & 2) != 0;
        const std::vector<int8_t>& b = cap.dmaBytes()[size_t(f.id)];
        size_t k = 0;
        for (; k < sounds.size(); ++k)
            if (sounds[k].rate == d.rate && sounds[k].stereo == d.stereo && sounds[k].loop == d.loop &&
                sounds[k].bytes == b)
                break;
        if (k == sounds.size()) {
            d.bytes = b;
            sounds.push_back(std::move(d));
        }
        // A sound played once stops at the end of its bytes at the latest; looped, at the next frame.
        hits.push_back({at, -1, int(k)});
        if (!sounds[k].loop) {
            const double hz = ymengine::kDmaRateHz[sounds[k].rate] * (sounds[k].stereo ? 2 : 1);
            hits.back().end = at + std::max(1, int(std::ceil(double(sounds[k].bytes.size()) / hz * t.rate)));
        }
    }
    if (lost || sounds.size() > size_t(ymengine::kDmaSlotsMax) || hits.empty()) {
        t.dac = true;
        return;
    }
    t.dmaSounds = std::move(sounds);
    t.dmaHits = std::move(hits);
}

// The levels of a from level at on play those of s from its start, as far as both go (64 levels at least): each level
// found within two places in s but for 1 % of them, the first 8 at once.
bool digidrumLevelsLead(const std::vector<uint8_t>& a, size_t at, const std::vector<uint8_t>& s) {
    if (at > a.size()) return false;
    const size_t n = std::min(a.size() - at, s.size());
    if (n < 64) return false;
    for (size_t q = 0; q < 8; ++q)
        if (a[at + q] != s[q]) return false;
    size_t miss = 0;
    for (size_t q = 8; q < n && miss <= n / 100; ++q) {
        bool found = false;
        for (size_t r = q - 2; r <= q + 2 && r < s.size() && !found; ++r) found = a[at + q] == s[r];
        miss += !found;
    }
    return miss <= n / 100;
}

}  // namespace

// ------------------------------------------------------------------------------------- Envelope of a capture
namespace {
// Shapes 0-15 to the 10 of kEnvData (as ymcore's Ym2149.cpp).
constexpr uint8_t kEnvShapeOf[16] = {0, 0, 0, 0, 1, 1, 1, 1, 2, 3, 4, 5, 6, 7, 8, 9};
}  // namespace

// R11/R12: the envelope runs on at the old period up to `cycle` (its steps and counter kept), at the new one after;
// R13: the new shape restarts from its first step with the counter at 0, as the chip does. Other registers: nothing.
void EnvelopeFollow::write(uint64_t cycle, unsigned reg, uint8_t v) {
    if (reg == 11 || reg == 12) {
        at(cycle, anchorSteps_, counter_);
        anchor_ = cycle;
        ep_ = reg == 11 ? (ep_ & 0xff00u) | v : (ep_ & 0xffu) | (uint32_t(v) << 8);
    } else if (reg == 13) {
        shape_ = kEnvShapeOf[v & 15];
        anchor_ = cycle;
        anchorSteps_ = 0;
        counter_ = 0;
    }
}

// kEnvData holds 128 levels per shape: the first 64 steps once, then 64 that loop (the last two phases).
uint8_t EnvelopeFollow::level(uint64_t cycle) const {
    int64_t s = 0;
    uint64_t c = 0;
    at(cycle, s, c);
    const int64_t pos = s < 64 ? s - 64 : (s - 64) & 63;
    return ymcore::tables::kEnvData[size_t(shape_) * 128 + size_t(pos + 64)];
}

// The first step once the counter reaches EP (at the next internal step if it is there already), then one every EP
// internal steps.
void EnvelopeFollow::at(uint64_t cycle, int64_t& steps, uint64_t& counter) const {
    const uint64_t k = cycle > anchor_ ? (cycle - anchor_) / 8 : 0;
    const uint64_t p = std::max<uint32_t>(1, ep_);
    const uint64_t first = counter_ + 1 >= p ? 1 : p - counter_;
    if (k < first) {
        steps = anchorSteps_;
        counter = counter_ + k;
    } else {
        steps = anchorSteps_ + 1 + int64_t((k - first) / p);
        counter = (k - first) % p;
    }
}

// Where the levels a are hits of other samples played one after the other without a gap (the timer goes on from one
// to the next, so the capture takes them for one hit; Auf Weidersehen Monty: a roll of three hits of the same sample,
// a hit cut short by the next one, Indus 07/11/2026 05:50): the places from which a plays the start of another
// sample of the tune, as far as both go, where what comes before plays the start of another one too.
std::vector<size_t> digidrumJoins(const std::vector<uint8_t>& a, const std::vector<std::vector<uint8_t>>& kinds) {
    std::vector<size_t> joins;
    size_t from = 0;
    for (size_t p = from + 64; p + 64 <= a.size(); ++p) {
        bool tail = false, head = false;
        for (const std::vector<uint8_t>& s : kinds)
            tail = tail || (s.size() < a.size() - from && digidrumLevelsLead(a, p, s));
        if (!tail) continue;
        const std::vector<uint8_t> h(a.begin() + std::ptrdiff_t(from), a.begin() + std::ptrdiff_t(p));
        for (const std::vector<uint8_t>& s : kinds)
            head = head || (s.size() < a.size() - from && s.size() + 2 >= h.size() && digidrumLevelsLead(h, 0, s));
        if (!head) continue;
        joins.push_back(p);
        from = p;
        p = from + 63;
    }
    return joins;
}

// Stage 1 for an SNDH. Outline: (a) run the routine in chunks of 50 ticks (cap.run), reading each event: a Tick closes
// the frame (the play routine's writes) and sorts the timer writes gathered since the last tick into effects of
// the voices or frames left out; a Tone is a Microwire command; a write to a register above 13 is the square's edge
// reset (a sync square); other events are register writes, kept both as
// the play routine's (`play`) and as the chip's state at the end of the tick (`all`). (b) Choose the reading: the
// play routine's frames when it writes the chip itself, otherwise the chip's state at each tick (a routine that
// plays from interrupts of its own). (c) Turn the timer digidrum hits into samples (joined, merged when slipped,
// the most played first). (d) The DMA sound (dmaOf), the loop (findRegisterLoop), then everything cut to the frames
// kept.
// Allocates; runs in the import's worker thread, `cancel` checked once a chunk.
std::vector<uint16_t> replayPeriodTable(std::span<const uint8_t> image) {
    constexpr size_t kMin = 24;
    const double semitone = std::exp2(1.0 / 12);
    const auto word = [&](size_t i) { return image[i] << 8 | image[i + 1]; };
    size_t bestAt = 0, bestCount = 0;
    for (size_t at = 0; at + 2 * kMin <= image.size(); at += 2) {
        size_t n = 0, odd = 0;  // entries of the run; the one that is off (0: none yet), a table has its typing slips
        double before = 0;      // the period expected a semitone below
        for (size_t i = at; i + 1 < image.size(); i += 2, ++n) {
            const int v = word(i);
            if (v < 8 || v > 4095) break;
            if (n) {
                // A semitone up, each value rounded or truncated.
                const double gap = std::abs(before - v * semitone);
                if (gap > 1.6 + (odd && odd + 1 == n ? 0.6 : 0.0)) {
                    // One entry off by less than a semitone, the next ones going on as if it were right (Goldrunner:
                    // 2715, 2626, 2419 where 2563 was meant).
                    if (odd || gap > before * 0.05) break;
                    odd = n;
                    before /= semitone;
                    continue;
                }
                // The octave is half, to the same rounding.
                if (n >= 12 && !(odd && odd + 12 == n) && std::abs(word(i - 24) - 2 * v) > 3) break;
            }
            before = v;
        }
        if (odd && odd + 1 == n) --n;  // nothing after the entry off: not the table's
        if (n > bestCount) bestCount = n, bestAt = at;
        if (n > 1) at += 2 * (n - 1);  // the next run starts where this one broke
    }
    std::vector<uint16_t> out;
    if (bestCount < kMin || word(bestAt) < 256) return out;
    for (size_t k = 0; k < bestCount; ++k) out.push_back(uint16_t(word(bestAt + 2 * k)));
    return out;
}

namespace {

// registerTune with a capture of the pass and kLoopMarginSeconds more, or with `longest`, of kRegisterImportMaxSeconds.
std::optional<RegisterTune> captureTune(const ymio::SndhFile& f, int subsong, uint32_t frames, bool longest,
                                        const std::atomic<bool>* cancel) {
    RegisterTune t;
    t.title = f.info.title;
    t.author = f.info.composer;
    t.artist = f.info.artist;  // (an SC68's SCAN)
    t.year = f.info.year;
    t.ripper = f.info.ripper;
    t.converter = f.info.converter;
    t.rate = uint32_t(std::max(1, f.tickRate(subsong)));
    t.clockHz = double(ymio::SndhCapture::kClock);
    frames = std::min(frames, kRegisterImportMaxSeconds * t.rate);
    // Beyond the pass asked, kLoopMarginSeconds more: the loop is then found where the routine itself goes back
    // (Indus, 13/11/2026, Beyond The Ice Palace replays a 63 s section within its pass, which a capture of the
    // pass alone took for its loop); without a loop, only the pass is kept.
    // Only where a loop is looked for in the pass already (12 s at least: findRegisterLoop's window of 4 s, a third of
    // it).
    const uint32_t pass = frames;
    if (pass >= 12 * t.rate)
        frames = longest ? kRegisterImportMaxSeconds * t.rate
                         : std::min(frames + kLoopMarginSeconds * t.rate, kRegisterImportMaxSeconds * t.rate);
    ymio::SndhCapture cap(f, subsong, kCaptureRate);
    // The replay's table of notes, in its binary.
    if (const ymio::SndhStart* st = f.start(subsong); st && st->image) t.noteTable = replayPeriodTable(*st->image);
    else t.noteTable = replayPeriodTable(f.image);
    // Two readings of the writes: those of the play routine at each tick (its timer interrupts being effects), or
    // all of them at the end of each tick, for a routine that plays the music from interrupts of its own.
    std::array<uint8_t, 14> play{}, all{};
    play[7] = all[7] = 0x3f;
    std::vector<std::array<uint8_t, 14>> byPlay, byAll;
    std::vector<uint8_t> restartPlay, restartAll;
    uint64_t tick = 0, playWrites = 0;
    bool started = false, rPlay = false, rAll = false, fx = false;
    uint32_t effectFrames = 0;
    // The writes of the timer interrupts to the volume registers within the tick: SIDs that become effects.
    std::array<std::vector<VolWrite>, 3> vols;
    // A timer slower than the replay: the volume writes of the frames before, and the R13 writes of the timer
    // interrupts (sync buzzer), this tick's and those of the frames before.
    std::array<std::vector<VolWrite>, 3> volSlow;
    std::vector<VolWrite> r13, r13Slow;
    VolWrite r13Last{0, 0xff};  // the last R13 of the timers kept, and the gap before it
    uint64_t r13Gap = 0;
    // The envelope period that a timer wrote last, until the play routine writes it; -1: none. An envelope
    // period written by a timer alone is in r13 as a Hold step (the envelope runs on at that period).
    int timerEp = -1;
    // Edge resets of the square by the timer interrupts, this tick's and those of the frames before.
    std::array<std::vector<VolWrite>, 3> syncs, syncSlow;
    bool buzzers = false;
    // Frames whose few timer writes (under 4) wait for the cycle of a slow timer, by voice (3: R13; 4 to 6: the edge
    // resets of a sync square); that cycle found
    // within kSlowFrames (from the first of the 4 writes that make it known for R13), they play its effect too,
    // otherwise they are left out.
    struct Pending {
        int frame = 0, voice = 0;
    };
    std::vector<Pending> pending;
    std::vector<uint8_t> fxFrame;  // 1 where a frame leaves an effect out
    uint32_t fxKinds = 0;          // bits of RegisterTune::EffectKind of this frame
    std::vector<uint32_t> kindFrame;
    // The pending frames of voice v (3: R13) from `back` frames before frame `at` (kSlowFrames at least) take the
    // effect `apply` gives them.
    auto settle = [&](int at, int v, int back, auto&& apply) {
        back = std::max(back, kSlowFrames);
        std::erase_if(pending, [&](const Pending& q) {
            if (q.voice != v || q.frame < at - back) return false;
            apply(q.frame);
            return true;
        });
    };
    EnvelopeFollow envelope;
    std::vector<std::array<TimerEffect, 3>> effects;
    bool sids = false;
    // Digidrums of the timer interrupts (Indus, 06/11/2026 13:53, Ooh Crikey Wot a Scorcher): a voice whose
    // volume a timer writes at a steady rate without a cycle of a SID plays a sample, its levels gathered frame after
    // frame from its first frame until a frame without them.
    struct DigiHit {
        int frame = 0, voice = 0;
        std::vector<uint8_t> levels;
        std::vector<size_t> frameAt;  // the first level of each of its frames
    };
    std::vector<DigiHit> digiHits;
    std::array<int, 3> digiOpen{-1, -1, -1};  // the hit of each voice still playing
    // The volume that a slow timer writes again and again (P5), which the chip holds over the frames without its
    // writes until the play routine writes that register; -1: none.
    std::array<int, 3> plainVol{-1, -1, -1};
    // The tone periods that the timer interrupts write within the tick, and over the frames before (a slow timer), by
    // voice; the period a timer writes again and again, held as plainVol (P5); -1: none.
    std::array<std::vector<PeriodWrite>, 3> periods, periodSlow;
    std::array<int, 3> plainPeriod{-1, -1, -1};
    bool fms = false;  // an FM of the timer interrupts found
    bool syncSqs = false;  // a sync square
    std::vector<ymio::SndhEvent> events;
    const uint64_t chunk = uint64_t(cap.samplesPerTick()) * 50;
    auto mask = [](unsigned reg, uint8_t v) -> uint8_t {
        static constexpr uint8_t kMask[14] = {255, 15, 255, 15, 255, 15, 31, 63, 31, 31, 31, 255, 255, 15};
        return uint8_t(v & kMask[reg]);
    };
    bool alive = cap.ok();
    cap.watchDma(true);           // the frames of the STE DMA sound
    std::vector<uint64_t> ticks;  // the cycle of each call of the play: frame k from ticks[k] to ticks[k + 1]
    while (alive && byPlay.size() < frames) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return std::nullopt;
        events.clear();
        alive = cap.run(cap.sample() + chunk, events);
        for (const ymio::SndhEvent& e : events) {
            if (e.kind == ymio::SndhEvent::Kind::Dac) {
                t.dac = true;
            } else if (e.kind == ymio::SndhEvent::Kind::Tick) {
                ticks.push_back(e.cycle);
                if (started && byPlay.size() < frames) {
                    // The frame of the play routine, its voices whose volume a timer SID writes at their highest level.
                    std::array<uint8_t, 14> r = play;
                    std::array<TimerEffect, 3> x{};
                    const int at = int(byPlay.size());
                    const uint64_t frameCycles = e.cycle - tick;
                    for (size_t c = 0; c < 3; ++c) {
                        int& open = digiOpen[c];
                        // A SID slower than the replay: fewer than 4 writes in the frame, a cycle over the
                        // frames before; not the end of a sample.
                        std::vector<VolWrite>& slow = volSlow[c];
                        slide(slow, vols[c], e.cycle, frameCycles, t.clockHz);
                        TimerEffect y;
                        uint8_t top = r[8 + c];
                        // A SID whose cycle the frame's own writes do not hold twice (P5: Cube's Blipblop Memories, 4
                        // steps on 5 or 6 writes a frame; Xyce's Monodeer): its cycle over the frames before, the
                        // frame's writes and a cycle before them at least, so that a sample does not pass for one.
                        uint8_t ownTop = r[8 + c];
                        TimerEffect own;
                        const size_t nv0 = vols[c].size();
                        if (open < 0 && (nv0 < 4 || !timerSid(vols[c], t.clockHz, ownTop, own)) &&
                            slowRun(
                                slow, e.cycle, frameCycles,
                                [&](const std::vector<VolWrite>& run, double) {
                                    top = r[8 + c];
                                    return timerSid(run, t.clockHz, top, y) && y.gen == Generator::Sid &&
                                           y.hz / y.steps >= kMinPitchHz && (nv0 < 4 || run.size() >= nv0 + y.steps);
                                },
                                true, nv0 < 4 ? 4 : nv0 + 2)) {
                            r[8 + c] = top;
                            x[c] = y;
                            sids = true;
                            open = -1;
                            vols[c].clear();
                            settle(at, int(c), kSlowFrames, [&](int fr) {
                                effects[size_t(fr)][c] = y;
                                byPlay[size_t(fr)][8 + c] = top;
                            });
                            continue;
                        }
                        if (vols[c].empty()) {
                            open = -1;
                            if (plainVol[c] >= 0) r[8 + c] = uint8_t(plainVol[c]);
                            continue;
                        }
                        plainVol[c] = -1;
                        // A slow timer that writes one level again and again, or moves it now and then (P5: 505's
                        // Forever, 14 14 14 13 13; a fade): the frame's writes all of one level, written before them
                        // too: that volume, no effect.
                        if (vols[c].size() < 4 && open < 0 && slow.size() >= vols[c].size() + 1 &&
                            vols[c][0].value == slow[slow.size() - vols[c].size() - 1].value &&
                            std::all_of(vols[c].begin(), vols[c].end(),
                                        [&](const VolWrite& w) { return w.value == vols[c][0].value; }) &&
                            !(vols[c][0].value & 16)) {
                            const uint8_t v = vols[c][0].value;
                            r[8 + c] = v;
                            plainVol[c] = v;
                            vols[c].clear();
                            settle(at, int(c), kSlowFrames, [&](int fr) { byPlay[size_t(fr)][8 + c] = v; });
                            continue;
                        }
                        const double gap = steadyGap(vols[c]);
                        // 4-bit levels; a sample whose bytes set bit 4 now and then plays the envelope's level there
                        // (Maziac Unused, Indus 08/11/2026 03:22): a quarter of the writes at least without it,
                        // and 4 at least with it, or one in 32 when the sample plays on from the frame before (its end;
                        // a stray one among a hundred, as in Outpost's SIDs, stays an effect left out).
                        size_t onEnv = 0;
                        for (const VolWrite& w : vols[c]) onEnv += (w.value & 16) != 0;
                        const size_t nv = vols[c].size();
                        const bool loud =
                            onEnv == 0 || ((nv - onEnv) * 4 >= nv && (onEnv >= 4 || (open >= 0 && onEnv * 32 >= nv)));
                        if (timerSid(vols[c], t.clockHz, r[8 + c], x[c])) {
                            sids = sids || x[c].gen == Generator::Sid;
                            open = -1;
                            if (x[c].gen == Generator::Sid) {  // the slow frames of its start play it too (P5)
                                const TimerEffect y = x[c];
                                const uint8_t top = r[8 + c];
                                settle(at, int(c), kSlowFrames, [&](int fr) {
                                    effects[size_t(fr)][c] = y;
                                    byPlay[size_t(fr)][8 + c] = top;
                                });
                            }
                        } else if (gap > 0 && loud) {
                            if (open < 0) {
                                open = int(digiHits.size());
                                digiHits.push_back({at, int(c), {}, {}});
                            }
                            DigiHit& d = digiHits[size_t(open)];
                            d.frameAt.push_back(d.levels.size());
                            for (const VolWrite& w : vols[c]) d.levels.push_back(w.value & 16 ? w.env : w.value);
                            x[c].gen = Generator::Digidrum;
                            x[c].hz = t.clockHz / gap;
                            x[c].start = digiHits[size_t(open)].frame == at;
                        } else if (nv < 4 && open < 0) {
                            pending.push_back({at, int(c)});  // a slow timer's first writes, perhaps
                        } else {
                            fx = true;
                            fxKinds |= 1u << RegisterTune::FxVolume;
                            open = -1;
                        }
                        vols[c].clear();
                    }
                    // Tone periods of the timer interrupts (P5): one period written again and again is that period;
                    // a cycle of periods an FM Voice, where the voice plays no other effect; otherwise left out.
                    // (Written once with the square's edge reset, the note's period of a sync square.)
                    std::array<bool, 3> toneMoved{};
                    for (size_t c = 0; c < 3; ++c) {
                        std::vector<PeriodWrite>& pw = periods[c];
                        std::vector<PeriodWrite>& slowP = periodSlow[c];
                        slide(slowP, pw, e.cycle, frameCycles, t.clockHz);
                        if (pw.empty()) {
                            if (plainPeriod[c] >= 0) {
                                r[2 * c] = uint8_t(plainPeriod[c] & 255);
                                r[2 * c + 1] = uint8_t(plainPeriod[c] >> 8);
                            }
                            continue;
                        }
                        plainPeriod[c] = -1;
                        auto setPeriod = [&](uint16_t v) {
                            r[2 * c] = uint8_t(v & 255);
                            r[2 * c + 1] = uint8_t(v >> 8);
                        };
                        // One period written again and again (written before this frame too, or with an edge reset):
                        // the voice's period, held over the next frames as plainPeriod. Otherwise a cycle of periods
                        // (this frame's, or a slow timer's over the frames before) is an FM Voice where the voice
                        // plays no other effect; a moving period that is neither is left out.
                        const bool same = std::all_of(pw.begin(), pw.end(),
                                                      [&](const PeriodWrite& q) { return q.period == pw[0].period; });
                        toneMoved[c] = !same;
                        if (same && ((slowP.size() >= pw.size() + 1 &&
                                      slowP[slowP.size() - pw.size() - 1].period == pw[0].period) ||
                                     !syncs[c].empty())) {
                            setPeriod(pw[0].period);
                            plainPeriod[c] = pw[0].period;
                        } else {
                            uint16_t note = 0;
                            TimerEffect m;
                            bool found = timerFm(pw, t.clockHz, note, m);
                            for (size_t len = slowP.size(); !found && len >= std::max<size_t>(4, pw.size() + 2); --len) {
                                const std::vector<PeriodWrite> run(slowP.end() - std::ptrdiff_t(len), slowP.end());
                                found = timerFm(run, t.clockHz, note, m) &&
                                        double(e.cycle - run.back().cycle) <= t.clockHz / m.hz * 1.5;
                            }
                            if (found && x[c].gen == Generator::Chip) {
                                setPeriod(note);
                                x[c] = m;
                                fms = true;
                            } else if (!same) {
                                fx = true;
                                fxKinds |= 1u << RegisterTune::FxTone;
                            }
                        }
                        pw.clear();
                    }
                    // The square's edge reset by the timer at a steady rate (Tao's Sillystomp: period 0, then
                    // the note's, 185 times a second): a sync square of a Chip Voice, the frame's own resets or the
                    // last of the frames before (4 at least, the last within 1.5 gaps of the frame's end); otherwise
                    // left out (Modmate's A Blend Of Draconus: 239 and 0 in turn, the square at period 0 half the time).
                    for (size_t c = 0; c < 3; ++c) {
                        std::vector<VolWrite>& sw = syncs[c];
                        slide(syncSlow[c], sw, e.cycle, frameCycles, t.clockHz);
                        if (sw.empty()) continue;
                        double gap = steadyGap(sw);
                        for (size_t n = syncSlow[c].size(); gap <= 0 && n >= std::max<size_t>(4, sw.size() + 1); --n) {
                            const std::span<const VolWrite> last(syncSlow[c].end() - std::ptrdiff_t(n),
                                                                 syncSlow[c].end());
                            gap = slowGap(last, e.cycle, frameCycles, false, true);
                        }
                        if (gap > 0 && double(e.cycle - sw.back().cycle) > gap * 1.5) gap = 0;
                        if (gap > 0 && !toneMoved[c] && x[c].gen == Generator::Chip && t.clockHz / gap >= kMinPitchHz) {
                            x[c].syncSquare = true;
                            syncSqs = true;
                            x[c].steps = 1;
                            x[c].hz = t.clockHz / gap;
                            const TimerEffect y = x[c];
                            settle(at, 4 + int(c), kSlowFrames, [&](int fr) {  // its first frames (4: voice A)
                                if (effects[size_t(fr)][c].gen == Generator::Chip) effects[size_t(fr)][c] = y;
                            });
                        } else if (gap <= 0 && sw.size() < 4 && !toneMoved[c]) {
                            pending.push_back({at, 4 + int(c)});  // the first resets, their rate not known yet
                        } else {
                            fx = true;
                            fxKinds |= 1u << RegisterTune::FxSquareSync;
                        }
                        sw.clear();
                    }
                    // Envelope periods that a timer writes alone, one period over the frame: the frame's
                    // period (the chip's at the tick), no effect (Automation 391: one written a frame).
                    if (!r13.empty() && std::all_of(r13.begin(), r13.end(), [&](const VolWrite& w) {
                            return w.value == ymengine::kBuzzHold && w.ep == r13[0].ep;
                        }))
                        r13.clear();
                    if (timerEp >= 0) {
                        r[11] = uint8_t(timerEp & 255);
                        r[12] = uint8_t(timerEp >> 8);
                    }
                    // R13 of the timer interrupts: a sync buzzer of the voices on the envelope, at any rate.
                    slide(r13Slow, r13, e.cycle, frameCycles, t.clockHz);
                    if (!r13Slow.empty()) {
                        const double fast = steadyGap(r13);
                        TimerEffect b;
                        std::array<uint16_t, 16> eps{};
                        // (the shapes and the periods written with them in a cycle; or the shapes alone)
                        const auto find = [&](bool byEp) {
                            return (fast > 0 ? timerBuzzer(r13, fast, t.clockHz, b, eps, byEp)
                                             : slowRun(r13Slow, e.cycle, frameCycles,
                                                       [&](const std::vector<VolWrite>& run, double gap) {
                                                           return timerBuzzer(run, gap, t.clockHz, b, eps, byEp);
                                                       })) ||
                                   timerBuzzerAB(r13Slow, e.cycle, frameCycles, t.clockHz, b, eps, byEp) ||
                                   timerBuzzerAt(r13Slow, e.cycle, t.clockHz, b, eps, byEp);  // uneven times
                        };
                        bool known = find(true) || find(false);
                        b.fixedEp = true;
                        // The envelope periods of its steps: the frame at the longest, the steps in semitones.
                        uint16_t top = 0;
                        const int fm = known ? buzzerSemis(eps, b, top) : 0;
                        if (fm < 0) known = false;
                        // Hold steps alone at one period: no restart, no FM, the periods of a slide (Skuggemannen's
                        // Bosmang: 118, 119, 120 written at 134 Hz), left out as before.
                        bool moves = false;
                        for (int i = 0; i < b.steps && !moves; ++i)
                            moves = b.wave[size_t(i)] != ymengine::kBuzzHold || b.envSemis[size_t(i)];
                        if (known && !moves) known = false;
                        if (fm > 0) {
                            r[11] = uint8_t(top & 255);
                            r[12] = uint8_t(top >> 8);
                        }
                        // The frames since the 4th last write: a slow timer's first writes, that the 4th makes known
                        // (720 Tune 1: one every 3 frames, the first 9 frames before).
                        const int r13Back =
                            r13Slow.size() >= 4
                                ? int(std::ceil(double(e.cycle - r13Slow[r13Slow.size() - 4].cycle) /
                                                double(std::max<uint64_t>(1, frameCycles))))
                                : 0;
                        bool heard = false;
                        for (size_t c = 0; c < 3; ++c)
                            if (r[8 + c] & 16) {
                                heard = true;
                                if (known && x[c].gen == Generator::Chip) {
                                    x[c] = b;
                                    buzzers = true;
                                }
                            }
                        if (known)
                            settle(at, 3, r13Back, [&](int fr) {
                                std::array<uint8_t, 14>& q = byPlay[size_t(fr)];
                                if (fm > 0) {
                                    q[11] = uint8_t(top & 255);
                                    q[12] = uint8_t(top >> 8);
                                }
                                for (size_t c = 0; c < 3; ++c)
                                    if ((q[8 + c] & 16) && effects[size_t(fr)][c].gen == Generator::Chip)
                                        effects[size_t(fr)][c] = b;
                            });
                        else if (heard && !r13.empty()) {
                            if (r13.size() < 4) pending.push_back({at, 3});
                            else {
                                fx = true;
                                const bool written = std::any_of(r13.begin(), r13.end(), [](const VolWrite& w) { return w.ep; });
                                fxKinds |= 1u << (written ? RegisterTune::FxEnvPeriod : RegisterTune::FxR13);
                            }
                        }
                    }
                    r13.clear();
                    byPlay.push_back(r);
                    byAll.push_back(all);
                    restartPlay.push_back(rPlay);
                    restartAll.push_back(rAll);
                    effects.push_back(x);
                    fxFrame.push_back(fx);
                    kindFrame.push_back(fxKinds);
                }
                for (auto& v : vols) v.clear();
                for (auto& v : syncs) v.clear();
                started = true;
                tick = e.cycle;
                rPlay = rAll = fx = false;
                fxKinds = 0;
            } else if (e.kind == ymio::SndhEvent::Kind::Tone) {
                // Microwire bass or treble of the STE, from the frame that the play calls next (the init's:
                // the first frame).
                const int at = started ? int(byPlay.size()) : 0;
                RegisterTune::ToneChange& c =
                    !t.tones.empty() && t.tones.back().frame == at ? t.tones.back() : t.tones.emplace_back();
                c.frame = at;
                using E = ymio::SndhEvent;
                int8_t* v = e.reg == E::kMicrowireBass     ? &c.bass
                            : e.reg == E::kMicrowireTreble ? &c.treble
                            : e.reg == E::kMicrowireMaster ? &c.master
                            : e.reg == E::kMicrowireLeft   ? &c.left
                            : e.reg == E::kMicrowireRight  ? &c.right
                            : e.reg == E::kMicrowireMixKind ? &c.mix
                                                            : nullptr;
                if (v) *v = int8_t(e.value);
            } else if (e.reg > 13) {
                // The square's edge reset by a timer interrupt: a sync square, or an effect left out.
                if (e.value < 3) syncs[e.value].push_back({e.cycle, 0});
            } else {
                const uint8_t v = mask(e.reg, e.value);
                all[e.reg] = v;
                envelope.write(e.cycle, e.reg, v);
                rAll = rAll || e.reg == 13;
                if (!started || e.cycle == tick) {  // the init, or the play routine of this tick
                    play[e.reg] = v;
                    if (e.reg >= 8 && e.reg <= 10) plainVol[e.reg - 8] = -1;
                    if (e.reg < 6) plainPeriod[e.reg / 2] = -1;
                    if (e.reg == 11 || e.reg == 12) timerEp = -1;
                    rPlay = rPlay || e.reg == 13;
                    playWrites += started;
                } else if (e.reg >= 8 && e.reg <= 10) {
                    vols[e.reg - 8].push_back({e.cycle, v, uint8_t(v & 16 ? envelope.level(e.cycle) >> 1 : 0)});
                } else if (e.reg == 13) {
                    // A sync buzzer, or an effect left out. The same shape written again within 200 µs, and
                    // within a quarter of the gap before, is one restart (LSL's Morphonic Lab XI: two timers at one
                    // rate write shape 12, 0 to 320 cycles apart).
                    // An envelope period written just before is this restart's.
                    if (!r13.empty() && r13.back().value == ymengine::kBuzzHold &&
                        double(e.cycle - r13.back().cycle) < t.clockHz / 5000) {
                        r13.back().value = v;
                        r13Gap = r13Last.value == 0xff ? 0 : e.cycle - r13Last.cycle;
                        r13Last = {e.cycle, v};
                        continue;
                    }
                    const uint64_t d = e.cycle - r13Last.cycle;
                    if (v == r13Last.value && double(d) < t.clockHz / 5000 && (r13Gap == 0 || r13Gap > 4 * d))
                        continue;
                    r13Gap = r13Last.value == 0xff ? 0 : d;
                    r13Last = {e.cycle, v};
                    // (at the period that a timer wrote last, until the play routine writes one)
                    r13.push_back({e.cycle, v, 0, uint16_t(timerEp >= 0 ? std::max(1, timerEp) : 0)});
                } else if (e.reg == 11 || e.reg == 12) {
                    // The envelope period: that of the restart written within 200 µs, or a Hold step of
                    // its own (the envelope runs on at the new period). Its two registers written together are one.
                    const uint16_t ep = uint16_t(std::max(1, all[11] | all[12] << 8));
                    timerEp = all[11] | all[12] << 8;
                    if (!r13.empty() && double(e.cycle - r13.back().cycle) < t.clockHz / 5000)
                        r13.back().ep = ep;
                    else
                        r13.push_back({e.cycle, ymengine::kBuzzHold, 0, ep});
                } else if (e.reg < 6) {
                    // A tone period (P5); its fine and coarse registers written within 200 µs are one write.
                    std::vector<PeriodWrite>& pw = periods[e.reg / 2];
                    const uint16_t period = uint16_t(all[e.reg & ~1u] | (all[e.reg | 1u] & 15) << 8);
                    if (!pw.empty() && double(e.cycle - pw.back().cycle) < t.clockHz / 5000)
                        pw.back().period = period;
                    else
                        pw.push_back({e.cycle, period});
                } else {
                    fx = true;
                    fxKinds |= 1u << (e.reg < 6    ? RegisterTune::FxTone
                                    : e.reg == 6 ? RegisterTune::FxNoise
                                    : e.reg == 7 ? RegisterTune::FxMixer
                                                 : RegisterTune::FxEnvPeriod);
                }
            }
        }
    }
    if (byPlay.empty()) return std::nullopt;
    for (const Pending& q : pending) {  // no slow timer's cycle came: left out
        fxFrame[size_t(q.frame)] = 1;
        kindFrame[size_t(q.frame)] |= 1u << RegisterTune::FxSlow;
    }
    for (const uint8_t on : fxFrame) effectFrames += on;
    for (const uint32_t k : kindFrame)
        for (int b = 0; b < RegisterTune::FxKinds; ++b) t.effectKinds[size_t(b)] += k >> b & 1;
    const bool byTicks = playWrites >= byPlay.size();
    t.frames = byTicks ? std::move(byPlay) : std::move(byAll);
    t.restart = byTicks ? std::move(restartPlay) : std::move(restartAll);
    t.effectFrames = byTicks ? effectFrames : 0;
    if (!byTicks) t.effectKinds = {};
    else t.frameKinds = std::move(kindFrame);
    if (byTicks && !digiHits.empty()) {
        // The silence at the end of a hit's levels, down to one 0: trimmed once per hit and per part of a split hit
        // (they were copied and trimmed three times; optimisation review 27/11/2026, OA20). The split reads the
        // untrimmed levels (frameAt counts in them), so each hit's trimmed copy is kept beside it until then.
        const auto trimSilence = [](std::vector<uint8_t>& l) {
            while (l.size() > 1 && l.back() == 0 && l[l.size() - 2] == 0) l.pop_back();
        };
        // Hits played one after the other without a gap: one hit each, at the frame where the next starts.
        {
            std::vector<std::vector<uint8_t>> trimmed, heard;
            trimmed.reserve(digiHits.size());
            for (const DigiHit& d : digiHits) {
                trimmed.push_back(d.levels);
                trimSilence(trimmed.back());
                if (std::find(heard.begin(), heard.end(), trimmed.back()) == heard.end())
                    heard.push_back(trimmed.back());
            }
            std::vector<std::pair<std::vector<uint8_t>, std::vector<size_t>>> joinsOf;
            std::vector<DigiHit> split;
            for (size_t h = 0; h < digiHits.size(); ++h) {
                DigiHit& d = digiHits[h];
                std::vector<uint8_t>& l = trimmed[h];
                auto it = std::find_if(joinsOf.begin(), joinsOf.end(), [&](const auto& j) { return j.first == l; });
                if (it == joinsOf.end()) {
                    joinsOf.emplace_back(l, digidrumJoins(l, heard));
                    it = joinsOf.end() - 1;
                }
                size_t from = 0, f0 = 0;
                for (const size_t p : it->second) {
                    // The frame that starts within two levels of the join; none: the hit stays whole there.
                    size_t g = f0 + 1;
                    while (g < d.frameAt.size() && d.frameAt[g] + 2 < p) ++g;
                    if (g >= d.frameAt.size() || d.frameAt[g] > p + 2) continue;
                    DigiHit part{d.frame + int(f0), d.voice, {d.levels.begin() + std::ptrdiff_t(from),
                                                              d.levels.begin() + std::ptrdiff_t(d.frameAt[g])}, {}};
                    trimSilence(part.levels);
                    split.push_back(std::move(part));
                    effects[size_t(d.frame) + g][size_t(d.voice)].start = true;
                    from = d.frameAt[g];
                    f0 = g;
                }
                if (from) {
                    d.levels.erase(d.levels.begin(), d.levels.begin() + std::ptrdiff_t(from));
                    trimSilence(d.levels);
                } else {
                    d.levels = std::move(l);  // whole: its trimmed copy (joinsOf keeps its own)
                }
                d.frame += int(f0);
                split.push_back(std::move(d));
            }
            digiHits = std::move(split);
        }
        // The samples of the hits: the same levels the same sample, the most played first, as many as the
        // Digidrum slots hold (Indus 08/11/2026 03:24: the eight of a Digidrum track's pads were the limit).
        std::vector<std::vector<uint8_t>> kinds;
        std::vector<int> kindOf(digiHits.size()), plays;
        for (size_t h = 0; h < digiHits.size(); ++h) {
            const std::vector<uint8_t>& l = digiHits[h].levels;  // (its silence at the end trimmed above)
            const auto it = std::find(kinds.begin(), kinds.end(), l);
            kindOf[h] = int(it - kinds.begin());
            if (it == kinds.end()) {
                kinds.push_back(l);
                plays.push_back(0);
            }
            ++plays[size_t(kindOf[h])];
        }
        // A hit cut short (by the next one, or by the end of the capture) plays the start of a longer one: that one.
        std::vector<int> into(kinds.size());
        for (size_t k = 0; k < kinds.size(); ++k) into[k] = int(k);
        for (size_t k = 0; k < kinds.size(); ++k)
            for (size_t j = 0; j < kinds.size(); ++j) {
                const std::vector<uint8_t>&a = kinds[k], &b = kinds[j];
                if (j == k || b.size() <= a.size() || kinds[size_t(into[k])].size() >= b.size()) continue;
                if (std::equal(a.begin(), a.end(), b.begin())) into[k] = int(j);
            }
        for (size_t k = 0; k < kinds.size(); ++k) {
            while (into[size_t(into[k])] != into[k]) into[k] = into[size_t(into[k])];
            if (into[k] != int(k)) {
                plays[size_t(into[k])] += plays[k];
                plays[k] = 0;
            }
        }
        // The same sample captured with a slip of a level or two (the timer's interrupt and the capture's reading
        // drifting apart and back, Auf Weidersehen Monty, Indus 07/11/2026 05:42): as long, give or take 1 %,
        // and each level found within two places in the other but for 1 % of them; the less played one goes into the
        // more played one.
        std::vector<size_t> byPlays;
        for (size_t k = 0; k < kinds.size(); ++k)
            if (into[k] == int(k)) byPlays.push_back(k);
        std::stable_sort(byPlays.begin(), byPlays.end(), [&](size_t a, size_t b) { return plays[a] > plays[b]; });
        for (size_t x = 0; x < byPlays.size(); ++x)
            for (size_t y = x + 1; y < byPlays.size(); ++y) {
                const size_t k = byPlays[x], j = byPlays[y];
                if (into[k] != int(k) || into[j] != int(j) || !digidrumLevelsSlipped(kinds[j], kinds[k])) continue;
                into[j] = int(k);
                plays[k] += plays[j];
                plays[j] = 0;
            }
        // The merges followed to their end (a into b into c), then the samples numbered by plays, the most played
        // first, as many as the Digidrum slots take; a hit whose sample got no slot counts as a digidrum left out.
        for (size_t k = 0; k < kinds.size(); ++k)
            while (into[size_t(into[k])] != into[k]) into[k] = into[size_t(into[k])];
        for (int& k : kindOf) k = into[size_t(k)];
        std::vector<int> order;
        for (size_t k = 0; k < kinds.size(); ++k)
            if (into[k] == int(k)) order.push_back(int(k));
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return plays[size_t(a)] > plays[size_t(b)]; });
        std::vector<int> slotOf(kinds.size(), -1);
        t.samples.resize(std::clamp(order.size(), t.samples.size(), size_t(ymengine::kDigidrumSlotsMax)));
        for (size_t k = 0; k < order.size() && k < t.samples.size(); ++k) {
            slotOf[size_t(order[k])] = int(k);
            t.samples[k] = digidrumSourceOfLevels(kinds[size_t(order[k])]);
        }
        for (size_t h = 0; h < digiHits.size(); ++h) {
            const DigiHit& d = digiHits[h];
            const int slot = slotOf[size_t(kindOf[h])];
            for (int f = d.frame; f < int(effects.size()) && effects[size_t(f)][size_t(d.voice)].gen == Generator::Digidrum;
                 ++f) {
                TimerEffect& x = effects[size_t(f)][size_t(d.voice)];
                if (f > d.frame && x.start) break;
                if (slot < 0) x = {};
                else x.sample = uint8_t(slot);
            }
            t.digidrums += slot < 0;
        }
        t.timerDigis = true;
    }
    // Timer effects exist only in the play routine's reading, where the frame and the timer writes are told apart.
    if (byTicks && (sids || buzzers || fms || syncSqs || !digiHits.empty())) {
        t.effects = std::move(effects);
        t.timerSids = sids;
    }
    dmaOf(cap, ticks, t);
    findRegisterLoop(t);
    // Without a loop, the silence after the last sound is left out.
    if (t.loopFrame < 0) {
        if (t.frames.size() > pass) {
            t.frames.resize(std::max<size_t>(1, pass));
            t.restart.resize(t.frames.size());
            if (!t.effects.empty()) t.effects.resize(t.frames.size());
        }
        const std::vector<Frame> fr = decode(t);
        size_t last = 0;
        for (size_t i = 0; i < fr.size(); ++i)
            for (int c = 0; c < 3; ++c)
                if (audible(fr[i], c)) last = i + 1;
        t.frames.resize(std::max<size_t>(1, last));
        t.restart.resize(t.frames.size());
        if (!t.effects.empty()) t.effects.resize(t.frames.size());
    }
    // What is counted of the frames kept only: the margin captured beyond them and the end cut at the loop.
    const size_t kept = t.frames.size();
    if (byTicks) {
        t.effectFrames = 0;
        t.effectKinds = {};
        for (size_t i = 0; i < kept && i < fxFrame.size(); ++i) t.effectFrames += fxFrame[i];
        if (t.frameKinds.size() > kept) t.frameKinds.resize(kept);
        for (const uint32_t kf : t.frameKinds)
            for (int bit = 0; bit < RegisterTune::FxKinds; ++bit) t.effectKinds[size_t(bit)] += kf >> bit & 1;
    }
    std::erase_if(t.dmaHits, [&](const RegisterTune::DmaHit& h) { return h.frame >= int(kept); });
    for (RegisterTune::DmaHit& h : t.dmaHits)
        if (h.end > int(kept)) h.end = int(kept);
    std::erase_if(t.tones, [&](const RegisterTune::ToneChange& c) { return c.frame >= int(kept); });
    // The sounds heard only in the margin (review of 13/11/2026): the DMA sounds no hit kept plays left out (the hits
    // renumbered), the digidrums of the timers that no frame kept starts emptied (the import skips empty samples).
    std::vector<int> soundAt(t.dmaSounds.size(), -1);
    for (const RegisterTune::DmaHit& h : t.dmaHits)
        if (h.sound >= 0 && size_t(h.sound) < soundAt.size()) soundAt[size_t(h.sound)] = 0;
    std::vector<RegisterTune::DmaSound> sounds;
    for (size_t k = 0; k < soundAt.size(); ++k)
        if (soundAt[k] == 0) {
            soundAt[k] = int(sounds.size());
            sounds.push_back(std::move(t.dmaSounds[k]));
        }
    t.dmaSounds = std::move(sounds);
    for (RegisterTune::DmaHit& h : t.dmaHits)
        if (h.sound >= 0 && size_t(h.sound) < soundAt.size()) h.sound = soundAt[size_t(h.sound)];
    if (t.timerDigis && t.pcm.empty()) {
        if (t.effects.size() > kept) t.effects.resize(kept);
        std::vector<bool> heard(t.samples.size(), false);
        for (const auto& fx : t.effects)
            for (const TimerEffect& x : fx)
                if (x.gen == ymengine::Generator::Digidrum && x.sample < heard.size()) heard[x.sample] = true;
        for (size_t k = 0; k < t.samples.size(); ++k)
            if (!heard[k]) t.samples[k].clear();
    }
    return t;
}

}  // namespace

std::optional<RegisterTune> registerTune(const ymio::SndhFile& f, int subsong, uint32_t frames,
                                         const std::atomic<bool>* cancel) {
    std::optional<RegisterTune> t = captureTune(f, subsong, frames, false, cancel);
    // No loop within the margin: the whole capture allowed before the tune is said to have none (Indus, 05/12/2026,
    // Quadralien's tags give 4:39, its routine goes back after 8:20). A tune without one keeps the first
    // capture.
    const uint32_t rate = uint32_t(std::max(1, f.tickRate(subsong)));
    const uint32_t pass = std::min(frames, kRegisterImportMaxSeconds * rate), most = kRegisterImportMaxSeconds * rate;
    if (!t || t->loopFrame >= 0 || pass < 12 * rate || pass + kLoopMarginSeconds * rate >= most) return t;
    std::optional<RegisterTune> longer = captureTune(f, subsong, frames, true, cancel);
    if (!longer) return longer;
    if (longer->loopFrame >= 0) return longer;
    return t;
}

uint32_t measureTuneLength(const YmTune& tune, int subsong, const std::atomic<bool>* cancel) {
    if (const uint32_t known = tune.frames(subsong); known > 0 || !tune.sndh || !tune.measured) return known;
    TuneMeasure& m = *tune.measured;
    if (subsong < 1 || size_t(subsong) > m.state.size()) return 0;
    const size_t i = size_t(subsong - 1);
    if (m.state[i].load(std::memory_order_acquire) == TuneMeasure::NoLoop) return 0;
    m.state[i].store(TuneMeasure::Measuring, std::memory_order_release);
    const std::optional<RegisterTune> t = registerTune(*tune.sndh, subsong, sndhImportFrames(*tune.sndh, subsong), cancel);
    if (cancel && cancel->load(std::memory_order_relaxed)) {
        m.state[i].store(TuneMeasure::None, std::memory_order_release);  // measured again when asked again
        return 0;
    }
    if (!t || t->loopFrame < 0 || t->frames.empty()) {
        m.state[i].store(TuneMeasure::NoLoop, std::memory_order_release);
        return 0;
    }
    const auto frames = uint32_t(t->frames.size());
    m.loop[i].store(uint32_t(std::min<size_t>(size_t(t->loopFrame), t->frames.size() - 1)), std::memory_order_release);
    m.frames[i].store(frames, std::memory_order_release);
    m.state[i].store(TuneMeasure::Measured, std::memory_order_release);
    return frames;
}

// The subsong's length in ticks from its tags (FRMS, or TIME × the tick rate), otherwise the default length; capped.
uint32_t sndhImportFrames(const ymio::SndhFile& f, int subsong) {
    const uint32_t rate = uint32_t(std::max(1, f.tickRate(subsong)));
    uint32_t n = subsong >= 1 && size_t(subsong) <= f.info.frames.size() ? f.info.frames[size_t(subsong - 1)] : 0;
    if (!n) n = kSndhImportDefaultSeconds * rate;
    return std::min(n, kRegisterImportMaxSeconds * rate);
}

bool digidrumLevelsSlipped(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    const size_t n = std::min(a.size(), b.size()), m = std::max(a.size(), b.size());
    if (n < 64 || m - n > std::max<size_t>(2, m / 100)) return false;
    size_t miss = 0;
    for (size_t q = 0; q < n && miss <= n / 100; ++q) {
        bool found = false;
        for (size_t r = q >= 2 ? q - 2 : 0; r <= q + 2 && r < b.size() && !found; ++r) found = a[q] == b[r];
        miss += !found;
    }
    return miss <= n / 100;
}

namespace {
RegisterGrid wholeGrid(const std::vector<Note>& notes);
}

// ------------------------------------------------------------------------------------- Grid (stage 4)
// The notes found without a grid (attacks only), then the whole steps that suit them best, or fractional steps
// where whole ones leave many notes off the grid. Runs on the tune's first chip only.
RegisterGrid guessRegisterGrid(const RegisterTune& t, int framesPerStep) {
    const MachineClock machine(t);  // the notes heard at the tune's own clock (ST or STE), as the import reads them
    const std::vector<Frame> fr = decode(t);
    const std::vector<Note> notes = allNotes(fr, {});
    if (framesPerStep > 0) return gridFor(notes, std::min(framesPerStep, kGridMaxFrames));
    const RegisterGrid whole = wholeGrid(notes);
    // Steps of a fractional length, where whole ones leave many notes off the steps and they put most on one.
    if (whole.aligned < 70) {
        const RegisterGrid frac = fractionalGrid(notes);
        if (frac.aligned >= 75 && frac.aligned >= whole.aligned + 15) return frac;
    }
    return whole;
}

namespace {
RegisterGrid wholeGrid(const std::vector<Note>& notes) {
    // The step: the longest where no more than kGridCollide % of the notes share a step with the one before on their
    // voice (a second note in a step goes on in the table of the first one), that puts half of the note starts on a
    // step or divides half of the times between two note starts of a voice, and that does either about as well as
    // each of its divisors: the times, less 10 %, or the starts, less 30 % (a step of 12 where the notes fall every 6
    // frames would put half of them within a step; a step of 8 where some notes come 2 frames late is still the
    // step). The time between note starts of a voice, not between those of the tune: a voice that plays a frame after
    // the others, or a shift of the whole tune by a frame now and then (some replays lose one at the end of their
    // patterns), do not hide the step.
    std::vector<int> gaps;
    for (size_t i = 1; i < notes.size(); ++i)
        if (notes[i].voice == notes[i - 1].voice) gaps.push_back(notes[i].start - notes[i - 1].start);
    if (gaps.empty()) return gridFor(notes, 1);
    std::array<int, kGridMaxFrames + 1> divides{};  // % of the gaps that s divides
    for (int s = 1; s <= kGridMaxFrames; ++s) {
        size_t on = 0;
        for (const int g : gaps) on += g % s == 0;
        divides[size_t(s)] = int(on * 100 / gaps.size());
    }
    std::array<int, kGridMaxFrames + 1> aligned{};  // % of the note starts on a step
    for (int s = 1; s <= kGridMaxFrames; ++s) aligned[size_t(s)] = gridFor(notes, s).aligned;
    for (int s = kGridMaxFrames; s > 1; --s) {
        bool keeps = std::max(divides[size_t(s)], aligned[size_t(s)]) >= 50;
        for (int d = 2; d < s && keeps; ++d)
            keeps = s % d != 0 || divides[size_t(s)] >= divides[size_t(d)] - 10 ||
                    aligned[size_t(s)] >= aligned[size_t(d)] - 30;
        if (!keeps) continue;
        const RegisterGrid g = gridFor(notes, s);
        size_t collide = 0;
        for (size_t i = 1; i < notes.size(); ++i)
            collide += notes[i].voice == notes[i - 1].voice &&
                       (notes[i].start - g.offset) / s == (notes[i - 1].start - g.offset) / s;
        if (collide * 100 <= notes.size() * kGridCollide) return g;
    }
    return gridFor(notes, 1);
}
}  // namespace

RegisterGrid registerGridOf(const RegisterTune& t, int frames, int steps) {
    const int d = std::gcd(std::max(1, frames), std::max(1, steps));
    const int F = std::max(1, frames) / d, n = std::max(1, steps) / d;
    RegisterGrid none;
    none.framesPerStep = 0;
    none.aligned = 0;
    if (n == 1) return F <= kGridMaxFrames ? guessRegisterGrid(t, F) : none;
    if (n > ymengine::kGrooveSteps || F <= 2 * n || F >= kGridMaxFrames * n) return none;
    const MachineClock machine(t);
    const std::vector<Frame> fr = decode(t);
    return fractionalGrid(allNotes(fr, {}), F, n);
}

int RegisterGrid::stepFrame(int k) const noexcept {
    if (!fractional()) return offset + k * framesPerStep;
    return floorDiv(int64_t(k) * grooveFrames + grooveStart, grooveSteps);
}

// Frames played: see RegisterImport.h. A frame is "still" when it leaves everything as the frame before it.
RegisterCadence registerCadence(const RegisterTune& t) {
    const size_t n = t.frames.size();
    if (n < 2 || !t.moreChips.empty() || t.framesOf) return {};
    std::vector<uint8_t> still(n, 0);
    size_t stills = 0;
    for (size_t f = 1; f < n; ++f) {
        bool s = t.frames[f] == t.frames[f - 1] && !(f < t.restart.size() && t.restart[f]);
        if (s && f < t.effects.size()) {
            s = t.effects[f] == t.effects[f - 1];
            for (const TimerEffect& e : t.effects[f]) s = s && !e.start;
        }
        if (s && f < t.frameKinds.size()) s = t.frameKinds[f] == t.frameKinds[f - 1];
        still[f] = s;
    }
    for (const RegisterTune::DmaHit& h : t.dmaHits)
        if (h.frame >= 0 && size_t(h.frame) < n) still[size_t(h.frame)] = 0;
    for (const RegisterTune::ToneChange& c : t.tones)
        if (c.frame >= 0 && size_t(c.frame) < n) still[size_t(c.frame)] = 0;
    for (size_t f = 1; f < n; ++f) stills += still[f];
    if (stills == 0) return {};
    const double p = std::min(0.999, double(stills) / double(n - 1));
    const double need = std::max(16.0, std::log(1e11) / -std::log(p));  // frames not played, at least
    RegisterCadence best;
    for (int m = 2; m <= ymengine::kFramesOfMax; ++m)
        for (int k = m / 2 + 1; k < m; ++k) {
            if (std::gcd(k, m) != 1) continue;
            if (best.on() && int64_t(k) * best.of >= int64_t(best.played) * m) continue;  // plays as many frames or more
            if (double(n) * (m - k) / m < need) continue;
            for (int start = m - k; start < m; ++start) {
                int acc = start;
                size_t skipped = 0;
                bool ok = true;
                for (size_t f = 0; f < n && ok; ++f) {
                    acc += k;
                    if (acc >= m) acc -= m;
                    else ok = still[f] != 0, ++skipped;
                }
                // The frames it plays are not still themselves (one in four at most): in a tune that moves little,
                // the frames between its steps are still whatever the routine does.
                if (ok && double(skipped) >= need && 4 * (stills - skipped) <= n - skipped) {
                    best = {k, m, start};
                    break;
                }
            }
        }
    return best;
}

RegisterTune registerTicks(const RegisterTune& t, const RegisterCadence& c) {
    if (!c.on() || t.framesOf) return t;
    const size_t n = t.frames.size();
    std::vector<int> tickOf(n + 1, 0);
    std::vector<uint8_t> keep(n, 0);
    int acc = std::clamp(c.start, c.of - c.played, c.of - 1), ticks = 0;
    for (size_t f = 0; f < n; ++f) {
        tickOf[f] = ticks;
        acc += c.played;
        if (acc >= c.of) acc -= c.of, keep[f] = 1, ++ticks;
    }
    tickOf[n] = ticks;
    RegisterTune u = t;
    auto thin = [&](auto& v) {
        size_t o = 0;
        for (size_t f = 0; f < v.size() && f < n; ++f)
            if (keep[f]) v[o++] = std::move(v[f]);
        v.resize(o);
    };
    thin(u.frames);
    thin(u.restart);
    thin(u.effects);
    thin(u.frameKinds);
    auto at = [&](int frame) { return tickOf[size_t(std::clamp<int>(frame, 0, int(n)))]; };
    if (t.loopFrame >= 0) u.loopFrame = std::min(at(t.loopFrame), std::max(0, ticks - 1));
    for (RegisterTune::DmaHit& h : u.dmaHits) {
        const int from = h.frame;
        h.frame = at(from);
        if (h.end >= 0) h.end = std::max(at(h.end), h.frame + 1);
    }
    for (RegisterTune::ToneChange& x : u.tones) x.frame = at(x.frame);
    u.framesPlayed = c.played;
    u.framesOf = c.of;
    u.framesStart = std::clamp(c.start, c.of - c.played, c.of - 1);
    return u;
}

// Accents of a tune for the guess of its tempo. A drum: a note that starts with noise, or on an envelope that
// does not repeat (a kick, shapes 0 to 7, 9, 11, 13, 15), a noise attack without a note (the volume of a voice with noise
// rising by 3 or more, or the noise turned on), a digidrum's or a DMA sound's start. The bass: a note in the lowest
// quarter of the tune's notes. A frame's state: each heard voice's semitone, volume (or envelope) and noise, the noise
// period and the envelope's shape, hashed (FNV-1a).
RegisterAccents registerAccents(const RegisterTune& t) {
    const MachineClock machine(t);
    RegisterAccents out;
    const size_t n = t.frames.size();
    out.all.assign(n, 0);
    out.drums.assign(n, 0);
    out.bass.assign(n, 0);
    out.state.assign(n, 2166136261u);
    auto mix = [](uint32_t& h, uint32_t v) {
        for (int b = 0; b < 4; ++b) h = (h ^ ((v >> (8 * b)) & 255)) * 16777619u;
    };
    const int chips = 1 + int(t.moreChips.size());
    for (int chip = 0; chip < chips; ++chip) {
        const std::vector<Frame> fr = decode(t, chip);
        const std::vector<Note> notes = allNotes(fr, {});
        std::vector<int> pitches;
        for (const Note& x : notes) pitches.push_back(x.note);
        int low = 0;
        if (!pitches.empty()) {
            std::nth_element(pitches.begin(), pitches.begin() + std::ptrdiff_t(pitches.size() / 4), pitches.end());
            low = pitches[pitches.size() / 4];
        }
        std::vector<uint8_t> noteAt(fr.size() * 3, 0);
        for (const Note& x : notes) {
            if (x.start < 0 || size_t(x.start) >= fr.size() || size_t(x.start) >= n) continue;
            const Chan& a = fr[size_t(x.start)].ch[size_t(x.voice)];
            const bool drum = a.noise || (x.env && !repeating(x.shape));
            const bool bass = !drum && x.note <= low;
            out.all[size_t(x.start)] += drum ? 3.0f : bass ? 2.0f : 1.0f;
            if (drum) out.drums[size_t(x.start)] += 1;
            if (bass) out.bass[size_t(x.start)] += 1;
            noteAt[size_t(x.start) * 3 + size_t(x.voice)] = 1;
        }
        for (size_t i = 0; i < fr.size() && i < n; ++i) {
            const Frame& f = fr[i];
            for (int c = 0; c < 3; ++c) {
                const Chan& a = f.ch[size_t(c)];
                const bool heard = audible(f, c);
                // A noise attack that no note starts.
                if (heard && a.noise && !noteAt[i * 3 + size_t(c)] && i > 0) {
                    const Chan& p = fr[i - 1].ch[size_t(c)];
                    const bool was = audible(fr[i - 1], c) && p.noise;
                    if (!was || (!a.env && !p.env && a.vol >= p.vol + 3)) {
                        out.all[i] += 3;
                        out.drums[i] += 1;
                    }
                }
                // A digidrum's start.
                if (f.fx[size_t(c)].gen == Generator::Digidrum && f.fx[size_t(c)].start) {
                    out.all[i] += 3;
                    out.drums[i] += 1;
                }
                uint32_t v = 0;
                if (heard) {
                    const double hz = pitchHz(f, c);
                    const int semi = hz > 0 ? int(std::lround(12 * std::log2(hz / 440.0))) + 128 : 0;
                    v = uint32_t(semi) | uint32_t(a.env ? 16 : a.vol) << 8 | uint32_t(a.noise) << 13 |
                        uint32_t(c) << 14 | 1u << 16;
                }
                mix(out.state[i], v);
            }
            mix(out.state[i], uint32_t(f.np) | uint32_t(f.shape) << 8);
        }
    }
    for (const RegisterTune::DmaHit& h : t.dmaHits)
        if (h.frame >= 0 && size_t(h.frame) < n) {
            out.all[size_t(h.frame)] += 3;
            out.drums[size_t(h.frame)] += 1;
        }
    return out;
}

// --------------------------------------------------------------------------------------------- Import
namespace {

// Steps of the patterns: the frame where each starts, then the frame after the last; and how they are cut into
// patterns: `chunk` steps each (doubled beyond 32 patterns, up to 256), or the parts of a known song (joined
// two, four... at a time beyond 32 patterns, counting from the loop on, up to 256 steps).
// Frames played: the count of cadence `c` as it is before the frame of the tune's tick `first` (the count
// starts at c.start before tick 0; negative: ticks played before the tune's first one, the count run backwards).
int cadenceStartAt(const RegisterCadence& c, int first) {
    int acc = std::clamp(c.start, c.of - c.played, c.of - 1);
    for (int ticks = 0; ticks < first;) {  // forwards, up to the frame that plays tick `first`
        if (acc + c.played >= c.of) {
            acc += c.played - c.of;
            ++ticks;
        } else {
            acc += c.played;
        }
        while (acc + c.played < c.of) acc += c.played;  // the frames not played before the next tick
    }
    for (int ticks = 0; ticks < -first;) {  // backwards: a count of c.played or more comes after a frame not played
        if (acc >= c.played) acc -= c.played;
        else acc += c.of - c.played, ++ticks;
    }
    return acc;
}

struct Timeline {
    std::vector<int> start;
    int chunk = 64;
    std::vector<int> parts;
    int loopFrame = -1;
    bool speeds = false;  // steps of different lengths: Sxx at the start of each pattern and where the length changes
    int groove = 0;       // fractional steps: played as Speed and a groove of that many steps
    std::vector<int> grooveLen;  // the frames of each step of the groove's cycle, from the grid
    int resolution = -1, sigNum = 0, sigDen = 0;  // of the tempo guess (RegisterGrid)
    int maxInstruments = 0;                       // RegisterGrid's
    bool pitchBank = true;                        // RegisterGrid's
    bool volSubtract = true;                      // RegisterGrid's
    // Number of steps, frames of step k, and the step that frame f falls in (-1 before the first).
    int steps() const noexcept { return int(start.size()) - 1; }
    int len(int k) const noexcept { return start[size_t(k) + 1] - start[size_t(k)]; }
    int stepOf(int f) const noexcept {
        return int(std::upper_bound(start.begin(), start.end(), f) - start.begin()) - 1;
    }
    // Patterns as ranges of steps [first, end) at the n-th try.
    std::vector<std::pair<int, int>> cut(int n) const {
        std::vector<std::pair<int, int>> out;
        const int total = steps();
        if (parts.empty()) {
            int L = int(std::min<int64_t>(ymseq::kSteps, int64_t(std::clamp(chunk, 1, ymseq::kSteps)) << n));
            // Whole groove cycles still when the 256 steps cut the doubling short (bug review 26/11/2026):
            // the groove starts again with each pattern.
            if (groove >= 2) L = std::max(groove, L / groove * groove);
            // A shorter pattern before the loop, so that the Song restarts where the tune does (Indus, 06/11/2026
            // 13:23, Wings of Death STE: its loop at step 128 of patterns of 48 steps).
            const int loop = loopFrame > 0 ? stepOf(loopFrame) : -1;
            for (int a = 0; a < total;) {
                int e = std::min(total, a + L);
                if (a < loop && e > loop && (groove < 2 || (loop - a) % groove == 0)) e = loop;
                // A few steps left before the loop (less than half a pattern) go to the end of this pattern instead of
                // one of their own (Indus, 07/12/2026 04:16-04:22, in Decade Demo Main Menu and Loader, an entry
                // of one step before the loop point, which the Song's [<<] could not get past).
                if (e < loop && loop - e < L / 2 && loop - a <= ymseq::kSteps &&
                    (groove < 2 || (loop - a) % groove == 0))
                    e = loop;
                out.push_back({a, e});
                a = e;
            }
            return out;
        }
        const int group = 1 << std::min(n, 16);
        const int loop = loopFrame >= 0 ? stepOf(loopFrame) : -1;
        int a = 0, joined = 0;
        for (int p = 0, at = 0; p < int(parts.size()); at += parts[size_t(p)], ++p) {
            const int end = at + parts[size_t(p)];
            if (at > a && (at == loop || joined == group || end - a > ymseq::kSteps)) {
                out.push_back({a, at});
                a = at;
                joined = 0;
            }
            ++joined;
        }
        if (a < total) out.push_back({a, total});
        return out;
    }
};

// Patterns, Song, instruments and timing from the notes of the tune placed on the steps (see the file comment).
// ---- Chip vibrato (Indus, 03/12/2026; step 2 of the import with fewer instruments) ----
// With the tune's table of notes, the PER row of a note is what its replay adds to the table's period: mostly a
// vibrato, a short cycle of period units that goes on from note to note (each note starts somewhere else in it), the
// units doubled at each octave down in some routines. Left in the tables, a sound made an instrument for each start
// and each octave. The cycles are found on the notes long enough to show two turns of one, then every note is read
// as (a cycle, the step it starts on): the cycle goes to the instrument (TrackPatch::chipVib), the start to the
// note's Vxx, and PER keeps only what the cycle does not explain.
struct ChipCycle {
    std::vector<int8_t> delta;
    bool octave = false;
    bool free = false;  // it runs on its own from note to note (Free run)
};
bool stepTone(const Step& x) noexcept { return ((x.mix - 1) & 1) != 0; }
// Period units of a chip vibrato's unit on step k of a note's table.
int chipUnit(const Note& x, const Step& st, bool octave) noexcept {
    return octave ? ymengine::chipVibratoUnit(int(roundTo(x.note + x.fine / 100.0 + st.semis))) : 1;
}
// The periods of the tune's notes, and the semitones that play a period (several at the top of the range, where a
// semitone is less than a period unit).
struct ChipPeriods {
    std::array<int, 128> of{};
    std::array<int8_t, 4096> low{}, high{};  // the semitones of each period, low > high: none
    ChipPeriods(const ymengine::NoteTable& table, double a4) {
        low.fill(1);
        high.fill(0);
        for (int n = 0; n < 128; ++n) {
            const int tp = ymengine::tonePeriodFor(ymengine::noteHz(n, a4), chipClock(), table, a4);
            of[size_t(n)] = tp;
            if (low[size_t(tp)] > high[size_t(tp)]) low[size_t(tp)] = int8_t(n);
            high[size_t(tp)] = int8_t(n);
        }
    }
};
// Step k of a note on a cycle that gives it d units: the semitones it then plays above the note and the PER units
// the cycle leaves (0: the cycle plays the step). Read first as the sound has it. At the top of the range the cycle is
// worth semitones (period 44 at note 86: 2 units are most of one), and the sound's reading, the nearest semitone
// then PER, hid it in the pitch: the step is then read again as the semitone whose period plus the cycle's units is
// the period heard (the nearest to the first reading), which the engine plays the same (Xenon's lead at
// notes 84 to 101 made an instrument of each start of the cycle).
struct ChipStep {
    int semis = 0, rest = 0;
};
ChipStep chipStepOf(const Note& x, const Step& st, int d, bool octave, const ChipPeriods& periods) noexcept {
    const int n0 = int(roundTo(x.note + x.fine / 100.0 + st.semis));
    ChipStep out{st.semis, st.per - (octave ? ymengine::chipVibratoUnit(n0) : 1) * d};
    if (!out.rest || x.fine != 0 || n0 < 0 || n0 > 127 || std::abs(int(st.per)) >= ymengine::kPeriodDeltaMax) return out;
    const int heard = periods.of[size_t(n0)] + st.per;
    int best = -1;
    for (int unit = 1; unit <= (octave ? 32 : 1); unit *= 2) {
        const int tp = heard - unit * d;
        if (tp < 1 || tp > 4095) continue;
        for (int n = periods.low[size_t(tp)]; n <= periods.high[size_t(tp)]; ++n)
            if ((!octave || ymengine::chipVibratoUnit(n) == unit) && (best < 0 || std::abs(n - n0) < std::abs(best - n0)))
                best = n;
    }
    const int semis = best - x.note;
    if (best < 0 || std::abs(semis) > ymengine::kOrnamentSemis) return out;
    return {semis, 0};
}
// A sound whose PER row may hold a chip vibrato: a table alone, no free vibrato on LFO 1. Not a SID whose square holds
// the note (squareHold): its PER row moves the timer alone, and the engine plays a chip vibrato on the square (Indus,
// 25/12/2026 19:18, STresSTeST's timer a few cents under the note, read as a vibrato, moved the square by 3).
bool chipVibSound(const Sound& s) noexcept {
    return s.loop.empty() && s.chain.empty() && !s.lfo.on && !s.table.empty() && !s.squareHold;
}
// The PER row of a note in units of the vibrato (fixed, or doubled by octave), kNoUnit on the steps without tone; empty
// where a step is not a whole number of units, or the row holds nothing to explain.
constexpr int16_t kNoUnit = INT16_MIN;
std::vector<int16_t> chipRow(const Note& x, const Sound& s, bool octave) {
    std::vector<int16_t> q(s.table.size(), kNoUnit);
    bool any = false;
    for (size_t k = 0; k < s.table.size(); ++k) {
        const Step& st = s.table[k];
        if (!stepTone(st)) continue;
        const int unit = chipUnit(x, st, octave);
        if (st.per % unit) return {};
        q[k] = int16_t(st.per / unit);
        any = any || st.per != 0;
    }
    if (!any) q.clear();
    return q;
}
// The step of cycle c a row starts on when the cycle plays all of it; -1: it does not.
int chipStart(const std::vector<int16_t>& q, const std::vector<int8_t>& c) noexcept {
    const size_t len = c.size();
    for (size_t start = 0; start < len; ++start) {
        bool all = true;
        for (size_t k = 0; k < q.size() && all; ++k) all = q[k] == kNoUnit || q[k] == c[(start + k) % len];
        if (all) return int(start);
    }
    return -1;
}
// One name for a cycle wherever a note took it: its smallest rotation.
std::vector<int8_t> leastRotation(std::vector<int8_t> c) {
    std::vector<int8_t> least = c;
    for (size_t r = 1; r < c.size(); ++r) {
        std::rotate(c.begin(), c.begin() + 1, c.end());
        if (c < least) least = c;
    }
    return least;
}
// How much the pitch row of a table moves: the semitones its steps with tone play, how many, then the changes from
// one step to the next. A vibrato read as semitones at the top of the range shows more of both than the row read on
// its true cycle (a trill of two semitones under a vibrato of 2 units at period 56: four semitones, as read).
struct ChipMoves {
    int semitones = 0, changes = 0;
    std::bitset<256> seen;
    bool any = false;
    int last = 0;
    void add(int semis) noexcept {
        const size_t at = size_t(uint8_t(int8_t(semis)));
        semitones += !seen[at];
        seen[at] = true;
        changes += any && semis != last;
        last = semis;
        any = true;
    }
    bool moreThan(const ChipMoves& o) const noexcept {
        return semitones != o.semitones ? semitones > o.semitones : changes > o.changes;
    }
};
ChipMoves chipMovesOf(const Sound& s) noexcept {
    ChipMoves m;
    for (const Step& st : s.table)
        if (stepTone(st)) m.add(st.semis);
    return m;
}
// A note read again on cycle c from step `start`: the PER steps the cycle leaves and how the row moves then; `most`:
// gives up beyond that many steps left (returns most + 1).
struct ChipRead {
    int left = 0;
    ChipMoves moves;
};
ChipRead chipReadOf(const Note& x, const Sound& s, const ChipCycle& c, int start, const ChipPeriods& periods,
                    int most) noexcept {
    ChipRead out;
    const size_t len = c.delta.size();
    for (size_t k = 0; k < s.table.size(); ++k) {
        const Step& st = s.table[k];
        if (!stepTone(st)) continue;
        const ChipStep r = chipStepOf(x, st, c.delta[(size_t(start) + k) % len], c.octave, periods);
        if (std::abs(r.rest) > ymengine::kPeriodDeltaMax) {
            out.left = most + 1;
            return out;
        }
        out.left += r.rest != 0;
        if (out.left > most) return out;
        out.moves.add(r.semis);
    }
    return out;
}
// Cycle c plays the whole of a note read again on it, its pitch row moving no more than as first read.
bool chipReadWhole(const Note& x, const Sound& s, const ChipCycle& c, const ChipPeriods& periods) noexcept {
    const ChipMoves moves = chipMovesOf(s);
    for (int start = 0; start < int(c.delta.size()); ++start) {
        const ChipRead r = chipReadOf(x, s, c, start, periods, 0);
        if (!r.left && !r.moves.moreThan(moves)) return true;
    }
    return false;
}
// The cycles of the tune (16 at most), with the units fixed or doubled by octave. Candidates: the cycles that a note
// long enough shows twice over, and the triangles the replay routines play (between -A and +A by steps of s, each
// level r frames, the low end or both ends held a level more), since most notes are shorter than a cycle (Return to
// Genesis: no note shows its 9 frames twice). Kept one by one: the candidate that plays the most notes whole among
// those no cycle kept plays yet, while it plays three or more.
std::vector<ChipCycle> chipCyclesOf(const std::vector<Note>& notes, const std::vector<Sound>& own, bool octave,
                                    const ChipPeriods& periods) {
    // The rows to explain, each once with the notes that play it.
    std::map<std::vector<int16_t>, std::vector<size_t>> rowNotes;
    for (size_t i = 0; i < notes.size(); ++i) {
        if (!chipVibSound(own[i]) || notes[i].known >= 0) continue;
        std::vector<int16_t> q = chipRow(notes[i], own[i], octave);
        int known = 0;
        for (const int16_t v : q) known += v != kNoUnit;
        if (known >= 2) rowNotes[std::move(q)].push_back(i);
    }
    if (rowNotes.empty()) return {};
    // (a row's count: its notes that no cycle kept plays yet)
    std::vector<std::pair<const std::vector<int16_t>*, int>> rows;
    std::vector<const std::vector<size_t>*> rowOf;
    for (const auto& [q, at] : rowNotes) {
        rows.emplace_back(&q, int(at.size()));
        rowOf.push_back(&at);
    }
    std::vector<char> noteDone(notes.size(), 0);

    std::set<std::vector<int8_t>> candidates;
    for (const auto& [qp, count] : rows) {  // shown twice over
        const std::vector<int16_t>& q = *qp;
        const int n = int(q.size());
        for (int len = 2; len <= ymengine::kChipVibSteps && 2 * len <= n; ++len) {
            bool cyclic = true;
            int compared = 0;
            for (int k = len; k < n && cyclic; ++k)
                if (q[size_t(k)] != kNoUnit && q[size_t(k - len)] != kNoUnit) {
                    cyclic = q[size_t(k)] == q[size_t(k - len)];
                    ++compared;
                }
            if (!cyclic || compared < len) continue;
            std::vector<int8_t> c(static_cast<size_t>(len), 0);
            std::vector<char> have(static_cast<size_t>(len), 0);
            bool fits = true;
            for (int k = 0; k < n; ++k)
                if (q[size_t(k)] != kNoUnit) {
                    fits = fits && std::abs(q[size_t(k)]) <= 127;
                    c[size_t(k % len)] = int8_t(std::clamp<int>(q[size_t(k)], -127, 127));
                    have[size_t(k % len)] = 1;
                }
            const bool flat = std::all_of(c.begin(), c.end(), [&](int8_t v) { return v == c.front(); });
            if (fits && !flat && std::find(have.begin(), have.end(), 0) == have.end()) candidates.insert(leastRotation(c));
            break;
        }
    }
    for (int amp = 1; amp <= 16; ++amp)  // the triangles
        for (int step = 1; step <= 2 * amp; ++step) {
            if ((2 * amp) % step) continue;
            for (int rate = 1; rate <= 2; ++rate)
                for (int hold = 0; hold < 3; ++hold) {  // no end held, the low one, both
                    std::vector<int8_t> c;
                    const auto level = [&](int v, int times) { c.insert(c.end(), size_t(times * rate), int8_t(v)); };
                    level(-amp, hold >= 1 ? 2 : 1);
                    for (int v = -amp + step; v < amp; v += step) level(v, 1);
                    level(amp, hold == 2 ? 2 : 1);
                    for (int v = amp - step; v > -amp; v -= step) level(v, 1);
                    if (c.size() >= 2 && c.size() <= size_t(ymengine::kChipVibSteps)) candidates.insert(leastRotation(c));
                }
        }
    // What each candidate plays whole.
    std::vector<std::vector<int8_t>> cand(candidates.begin(), candidates.end());
    std::vector<std::vector<char>> plays(cand.size(), std::vector<char>(rows.size(), 0));
    for (size_t c = 0; c < cand.size(); ++c)
        for (size_t r = 0; r < rows.size(); ++r) plays[c][r] = chipStart(*rows[r].first, cand[c]) >= 0;
    std::vector<char> done(rows.size(), 0);
    std::vector<ChipCycle> out;
    while (out.size() < 16) {
        size_t best = 0;
        int most = 0;
        for (size_t c = 0; c < cand.size(); ++c) {
            int n = 0;
            for (size_t r = 0; r < rows.size(); ++r) n += plays[c][r] && !done[r] ? rows[r].second : 0;
            // As many: the shorter cycle, then the smaller one.
            if (n > most || (n == most && n > 0 && cand[c].size() < cand[best].size())) most = n, best = c;
        }
        if (most < 3) break;
        for (size_t r = 0; r < rows.size(); ++r) done[r] = done[r] || plays[best][r];
        out.push_back({cand[best], octave});
        // The notes it plays once read again on it (chipStepOf) are explained too: read as they were, their
        // rows showed cycles of their own, the true one with a step or two a semitone away (Xenon: nine cycles kept
        // for two).
        for (size_t r = 0; r < rows.size(); ++r) {
            if (done[r]) continue;
            for (const size_t i : *rowOf[r])
                if (!noteDone[i] && chipReadWhole(notes[i], own[i], out.back(), periods)) {
                    noteDone[i] = 1;
                    --rows[r].second;
                }
        }
    }
    return out;
}
// A note read on the cycles: the cycle (from 1; 0: none), the step it starts on and the PER steps left that are not
// 0. Taken only where it halves them at least. The reading that leaves the fewest PER steps; as many, the one whose
// pitch row moves the least (at the top of the range a step read again finds a semitone for most cycles: the true one
// leaves the row flat, or the two semitones of its trill); then the first cycle kept (the tune's main ones come
// first: a short note that several cycles could play goes with them).
struct ChipFit {
    int cycle = 0, start = 0, left = 0;
};
ChipFit chipFitOf(const Note& x, const Sound& s, const std::vector<ChipCycle>& cycles, const ChipPeriods& periods) {
    ChipFit best;
    if (!chipVibSound(s) || x.known >= 0 || cycles.empty()) return best;
    int plain = 0;
    for (const Step& st : s.table) plain += stepTone(st) && st.per != 0;
    best.left = plain;
    if (!plain) return best;
    // A flat row that a cycle plays whole as it is: no reading does better.
    if (chipMovesOf(s).semitones <= 1) {
        const std::vector<int16_t> q = chipRow(x, s, cycles.front().octave);
        if (!q.empty())
            for (size_t ci = 0; ci < cycles.size(); ++ci)
                if (const int start = chipStart(q, cycles[ci].delta); start >= 0) return {int(ci) + 1, start, 0};
    }
    ChipMoves moves;
    for (size_t ci = 0; ci < cycles.size(); ++ci)
        for (int start = 0; start < int(cycles[ci].delta.size()); ++start) {
            const ChipRead r = chipReadOf(x, s, cycles[ci], start, periods, best.left);
            if (r.left < best.left || (r.left == best.left && best.cycle && moves.moreThan(r.moves))) {
                best = {int(ci) + 1, start, r.left};
                moves = r.moves;
            }
        }
    if (best.left * 2 > plain) return {0, 0, plain};
    return best;
}
// The note of a sound read again on its cycle. A deep vibrato carries the first frame of a note nearer to the next
// semitone (a cycle of 8 units on a period of 253: 245, nearer to 239), the note was read there and its whole row a
// semitone off: an instrument for each such start. The note goes back where its first step with tone plays, the row
// moved with it (a square alone: no envelope, no timer, whose periods follow the note).
void chipBaseNote(Note& x, Sound& s, const ChipPeriods& periods) noexcept {
    if (s.gen != Generator::Chip || s.ep || s.sid || s.buzz || s.fm || s.syncSq || s.timerHz > 0 || x.env || x.fine ||
        x.known >= 0)
        return;
    int shift = 0;
    bool found = false;
    for (const Step& st : s.table) {
        if (st.env || st.envPer || st.gen || st.tmr) return;
        if (!found && stepTone(st)) shift = st.semis, found = true;
    }
    const int note = x.note + shift;
    if (!shift || note < ymseq::kPlayLow || note > ymseq::kMapHigh) return;
    for (const Step& st : s.table)
        if (std::abs(st.semis - shift) > ymengine::kOrnamentSemis) return;
    // (a step without tone and at 0 has no pitch: left there)
    for (Step& st : s.table)
        if (stepTone(st) || st.semis) st.semis = int8_t(st.semis - shift);
    x.note = note;
    s.tp0 = periods.of[size_t(note)];
}
// The notes on the tune's cycles: each sound's cycle, its PER row without it, each note's start. Returns the cycles
// (empty: none, nothing changed), with the units that leave the fewest PER steps over the tune; as many either way,
// those that need the fewest cycles (a vibrato doubled by octave is one cycle that way, one per octave the other).
std::vector<ChipCycle> chipVibratos(std::vector<Note>& notes, std::vector<Sound>& own, const ChipPeriods& periods) {
    std::vector<ChipCycle> kept;
    std::vector<ChipFit> fits;
    int64_t least = -1;
    int fewest = 0;
    for (const bool octave : {false, true}) {
        const std::vector<ChipCycle> cycles = chipCyclesOf(notes, own, octave, periods);
        if (cycles.empty()) continue;
        std::vector<ChipFit> f(notes.size());
        std::vector<bool> used(cycles.size() + 1, false);
        int64_t left = 0;
        for (size_t i = 0; i < notes.size(); ++i) {
            f[i] = chipFitOf(notes[i], own[i], cycles, periods);
            left += f[i].left;
            used[size_t(f[i].cycle)] = true;
        }
        const int count = int(std::count(used.begin() + 1, used.end(), true));
        if (least < 0 || left < least || (left == least && count < fewest)) {
            least = left;
            fewest = count;
            kept = cycles;
            fits = std::move(f);
        }
    }
    for (size_t i = 0; i < fits.size(); ++i) {
        const ChipFit& f = fits[i];
        if (!f.cycle) continue;
        const ChipCycle& c = kept[size_t(f.cycle - 1)];
        const int len = int(c.delta.size());
        Sound& s = own[i];
        for (size_t k = 0; k < s.table.size(); ++k) {
            Step& st = s.table[k];
            if (!stepTone(st)) continue;
            const ChipStep r = chipStepOf(notes[i], st, c.delta[size_t((f.start + int(k)) % len)], c.octave, periods);
            st.semis = int8_t(r.semis);
            st.per = int8_t(r.rest);
        }
        s.chipVib = f.cycle;
        notes[i].vibStart = f.start;
        chipBaseNote(notes[i], s, periods);
    }
    return kept;
}

// ---- The bank of pitch tables (Indus, 03/12/2026; step 5 of the import with fewer instruments) ----
// A replay routine keeps the arpeggio of a note apart from its sound: one sound played on five chords is one sound and
// five tables there, and was five instruments here. The pitch rows of a note's table (ARP and PER) go to a table of
// the project's bank, which the note's Mxx chooses, and its sound keeps the other rows: the sounds that only their
// pitch told apart are then one instrument. What the engine plays is the same, frame for frame: the table of the bank
// runs from the attack as the sound's does.
using PitchStep = std::pair<int8_t, int8_t>;  // ARP semitones, PER units
// A table of the bank as the import builds it: its steps at one frame each, then again from loopAt (the last step: a
// table in Hold).
struct PitchForm {
    std::vector<PitchStep> steps;
    int loopAt = 0;
    auto operator<=>(const PitchForm&) const = default;
    PitchStep at(int k) const noexcept {
        const int n = int(steps.size());
        return steps[size_t(k < n ? k : loopAt + (k - loopAt) % (n - loopAt))];
    }
};
// The pitch rows of a note: its steps, and whether it sounds on beyond them (the last one held).
struct PitchRow {
    std::vector<PitchStep> steps;
    bool beyond = false;
    auto operator<=>(const PitchRow&) const = default;
    PitchStep at(int k) const noexcept { return steps[std::min(size_t(k), steps.size() - 1)]; }
};
// A table plays a row: the same steps, and the last one held where the note sounds beyond them (one more turn of the
// table's loop shows it).
bool plays(const PitchForm& f, const PitchRow& p) noexcept {
    const int m = int(p.steps.size()), len = int(f.steps.size());
    const int n = p.beyond ? std::max(m, len) + (len - f.loopAt) : m;
    for (int k = 0; k < n; ++k)
        if (f.at(k) != p.at(k)) return false;
    return true;
}
// The shortest table that plays a row, its loop point the earliest: the arpeggio of three steps under a note of forty
// frames, the octave of an attack then the note held.
PitchForm pitchFormOf(const PitchRow& p) {
    const int m = int(p.steps.size());
    PitchForm f;
    for (int len = 1; len < m; ++len) {
        f.steps.assign(p.steps.begin(), p.steps.begin() + len);
        for (f.loopAt = 0; f.loopAt < len; ++f.loopAt)
            if (plays(f, p)) return f;
    }
    f.steps = p.steps;
    f.loopAt = m - 1;
    return f;
}
// The pitch rows of the notes out of their sounds (`own`), into tables of the bank: returns the tables, each note's
// `bank` set (0: its pitch stays in its sound). The fewest tables are looked for: among the shortest table of each
// row, the one that plays the most notes is kept first, and every row it plays takes it (a short note fits the table
// of a longer one). A note keeps its pitch in its sound:
// - where its frames go on beyond its table in chained instruments (their steps run on the sound's counter);
// - where its table is the only one its sound plays and no other sound plays it: an instrument all the same, and no
//   table for nothing;
// - beyond ymengine::kPitchTables tables, for the tables the fewest notes play.
std::vector<PitchForm> bankPitches(std::vector<Note>& notes, std::vector<Sound>& own) {
    const size_t n = notes.size();
    std::vector<int> rowOf(n, -1);
    std::map<PitchRow, int> index;
    std::vector<const PitchRow*> rows;
    std::vector<int> rowNotes;
    for (size_t i = 0; i < n; ++i) {
        const Sound& s = own[i];
        if (!s.loop.empty() || !s.chain.empty() || s.table.empty()) continue;
        PitchRow p;
        bool any = false;
        for (const Step& st : s.table) {
            p.steps.emplace_back(st.semis, st.per);
            any = any || st.semis || st.per;
        }
        if (!any) continue;
        p.beyond = notes[i].end - notes[i].start > int(s.table.size());
        const auto [it, fresh] = index.try_emplace(std::move(p), int(rows.size()));
        if (fresh) {
            rows.push_back(&it->first);
            rowNotes.push_back(0);
        }
        rowOf[i] = it->second;
        ++rowNotes[size_t(it->second)];
    }
    if (rows.empty()) return {};
    // The shortest table of each row, once each, and the rows each of them plays.
    std::vector<PitchForm> forms;
    {
        std::map<PitchForm, int> seen;
        for (const PitchRow* p : rows)
            if (PitchForm f = pitchFormOf(*p); seen.try_emplace(f, int(forms.size())).second) forms.push_back(std::move(f));
    }
    std::vector<std::vector<int>> played(forms.size());
    for (size_t f = 0; f < forms.size(); ++f)
        for (size_t r = 0; r < rows.size(); ++r)
            if (plays(forms[f], *rows[r])) played[f].push_back(int(r));
    // The table that plays the most notes left, the shortest first, until every row has one.
    std::vector<int> tableOf(rows.size(), -1);
    for (size_t left = rows.size(); left > 0;) {
        int best = -1;
        int64_t most = 0;
        for (size_t f = 0; f < forms.size(); ++f) {
            int64_t gain = 0;
            for (const int r : played[f])
                if (tableOf[size_t(r)] < 0) gain += rowNotes[size_t(r)];
            if (gain > most || (gain == most && gain > 0 && forms[f].steps.size() < forms[size_t(best)].steps.size())) {
                most = gain;
                best = int(f);
            }
        }
        if (best < 0) break;  // (every row is played by its own table at least)
        for (const int r : played[size_t(best)])
            if (tableOf[size_t(r)] < 0) {
                tableOf[size_t(r)] = best;
                --left;
            }
    }
    // The sounds without their pitch, grouped as the instruments will be: which sounds play each table, which tables
    // each sound.
    std::vector<Sound> bare = own;
    for (size_t i = 0; i < n; ++i)
        if (rowOf[i] >= 0)
            for (Step& st : bare[i].table) st.semis = st.per = 0;
    std::vector<int> tableAt(n, -1), soundAt(n, -1);
    {
        std::vector<Note> trial = notes;
        Counts none;
        size_t distinct = 0;
        groupSounds(trial, bare, none, &distinct);
        for (size_t i = 0; i < n; ++i) {
            soundAt[i] = trial[i].sound;
            if (rowOf[i] >= 0) tableAt[i] = tableOf[size_t(rowOf[i])];
        }
    }
    std::vector<std::set<int>> soundsOf(forms.size());
    std::map<int, std::set<int>> tablesOf;
    std::vector<int> uses(forms.size(), 0), first(forms.size(), INT_MAX);
    for (size_t i = 0; i < n; ++i) {
        tablesOf[soundAt[i]].insert(tableAt[i]);
        if (tableAt[i] < 0) continue;
        const size_t t = size_t(tableAt[i]);
        soundsOf[t].insert(soundAt[i]);
        ++uses[t];
        first[t] = std::min(first[t], notes[i].start);
    }
    std::vector<int> kept;
    for (size_t t = 0; t < forms.size(); ++t)
        if (uses[t] && !(soundsOf[t].size() == 1 && tablesOf[*soundsOf[t].begin()].size() == 1)) kept.push_back(int(t));
    if (kept.size() > size_t(ymengine::kPitchTables)) {
        std::stable_sort(kept.begin(), kept.end(), [&](int a, int b) { return uses[size_t(a)] > uses[size_t(b)]; });
        kept.resize(size_t(ymengine::kPitchTables));
    }
    // Numbered in the order of their first note.
    std::stable_sort(kept.begin(), kept.end(), [&](int a, int b) { return first[size_t(a)] < first[size_t(b)]; });
    std::vector<int> number(forms.size(), 0);
    std::vector<PitchForm> out;
    for (const int t : kept) {
        out.push_back(forms[size_t(t)]);
        number[size_t(t)] = int(out.size());
    }
    for (size_t i = 0; i < n; ++i) {
        if (tableAt[i] < 0 || !number[size_t(tableAt[i])]) continue;
        notes[i].bank = number[size_t(tableAt[i])];
        own[i].table = std::move(bare[i].table);
    }
    return out;
}
// The table of the project's bank: one frame a step, Loop from its loop point or Hold.
ymseq::PitchSlot pitchSlotOf(const PitchForm& f, int number) {
    ymseq::PitchSlot slot;
    ymengine::PitchTable& t = slot.table;
    const size_t len = std::min(f.steps.size(), size_t(ymengine::kOrnamentSteps));
    t.length = uint8_t(len);
    t.rate = 1;
    t.loop = f.loopAt + 1 < int(len);
    t.loopStart = uint8_t(t.loop ? f.loopAt : 0);
    bool units = false;
    std::string arp = "Arp";
    for (size_t k = 0; k < len; ++k) {
        t.pitch[k] = f.steps[k].first;
        t.period[k] = f.steps[k].second;
        units = units || f.steps[k].second != 0;
        arp += " " + std::to_string(int(f.steps[k].first));
    }
    // Named by its semitones where they fit ("Arp 0 4 7"), otherwise by its number.
    slot.name = !units && arp.size() <= size_t(ymseq::kPitchNameMax) ? arp : "Pitch " + std::to_string(number);
    return slot;
}

// The tune's table of notes (Indus, 03/12/2026): a replay routine reads the period of each note in a table of
// its own, which equal temperament rounded does not give (the octave of 3607 is 1804 there, 3607 an octave up of
// the engine's 1803 or 1804 by its tuning). The table is the one found in the routine's binary
// (replayPeriodTable), each entry on its semitone: the tuning the table gives places them. Left out only where the
// tune shows it is not played: fewer than a quarter of the semitones heard (12 at least) ever play the table's period
// (the subsongs of a file then share it, a short jingle too). `a4`: the tuning of the table.
struct TuneTable {
    ymengine::NoteTable table;  // off: none
    int first = 0, count = 0;   // semitones of the replay's table (the others: equal temperament)
    double a4 = 0;
};
TuneTable tuneTableOf(const RegisterTune& t, const Chips& chips) {
    TuneTable out;
    const std::vector<uint16_t>& tab = t.noteTable;
    if (tab.size() < 24) return out;
    // Tuning: the median offset of the entries from the semitones of 440 Hz, the long periods only (the short ones
    // are too coarse to tell).
    std::vector<double> offsets;
    for (const uint16_t tp : tab) {
        if (tp < 128) continue;
        double d = 1200 * std::log2(kChipHz / 16 / tp / 440);
        offsets.push_back(d - 100 * std::floor(d / 100 + 0.5));
    }
    if (offsets.empty()) return out;
    std::nth_element(offsets.begin(), offsets.begin() + std::ptrdiff_t(offsets.size() / 2), offsets.end());
    const double a4 = 440 * std::exp2(offsets[offsets.size() / 2] / 1200);
    const int first = int(roundTo(69 + 12 * std::log2(kChipHz / 16 / tab.front() / a4)));
    // Played: the semitones heard, and those where the table's period is.
    std::array<uint8_t, 128> heard{}, own{};
    for (const std::vector<Frame>& fr : chips)
        for (const Frame& q : fr)
            for (int c = 0; c < 3; ++c) {
                const Chan& a = q.ch[size_t(c)];
                if (!a.tone || a.tp < kMinTonePeriod || !audible(q, c)) continue;
                const int n = int(roundTo(69 + 12 * std::log2(kChipHz / 16 / a.tp / a4)));
                if (n < 0 || n > 127) continue;
                heard[size_t(n)] = 1;
                const int k = n - first;
                if (k >= 0 && k < int(tab.size()) && tab[size_t(k)] == a.tp) own[size_t(n)] = 1;
            }
    const int heardCount = int(std::count(heard.begin(), heard.end(), 1));
    const int ownCount = int(std::count(own.begin(), own.end(), 1));
    if (heardCount >= 12 && ownCount * 4 < heardCount) return out;
    const double a4Kept = std::clamp(std::round(a4 * 10) / 10, ymengine::kA4MinHz, ymengine::kA4MaxHz);
    out.table = ymengine::equalNoteTable(chipClock(), a4Kept);
    for (size_t k = 0; k < tab.size(); ++k) {
        const int n = first + int(k);
        if (n >= 0 && n < 128) out.table.period[size_t(n)] = tab[k];
    }
    out.first = first;
    out.count = int(tab.size());
    out.a4 = a4Kept;
    return out;
}

// The tune in patterns and instruments. With `soundCount`, only the number of its sounds (before any merge into the
// closest), the state left as it was.
RegisterImportResult convert(const RegisterTune& t, const Chips& chips, std::vector<Note> notes, const Timeline& tl,
                             double a4, NonParamState& state, const VoiceVibratos& vib, size_t* soundCount = nullptr) {
    RegisterImportResult out;
    const int voices = 3 * int(chips.size());
    // The frame of a voice's chip, and the voice's channel on it.
    auto frameOf = [&](int voice, int f) -> const Frame& { return chips[size_t(voice / 3)][size_t(f)]; };
    auto chanOf = [&](int voice, int f) -> const Chan& { return frameOf(voice, f).ch[size_t(voice % 3)]; };
    auto refuse = [&] {
        // A voice whose tone and noise are off while its volume is up plays samples through the volume register.
        bool samples = t.effectFrames || t.dac;
        for (const std::vector<Frame>& cf : chips)
            for (size_t i = 0; i < cf.size() && !samples; ++i)
                for (const Chan& x : cf[i].ch) samples = samples || (!x.tone && !x.noise && !x.env && x.vol > 0);
        out.error = samples ? "The tune plays only through timer effects or samples, which the import leaves out."
                            : "The tune plays no note.";
        return out;
    };
    if (notes.empty()) return refuse();
    RegisterImport r;
    r.title = t.title;
    r.tags.title = t.title;
    r.tags.composer = t.author;
    r.tags.author = t.artist;
    r.tags.year = t.year;
    r.tags.ripper = t.ripper;
    r.tags.converter = t.converter;
    if (!t.author.empty()) r.title += r.title.empty() ? t.author : " (" + t.author + ")";
    Counts counts;
    const int total = tl.steps();

    // ---- Steps: the step of each note; a second note in a step goes on in the table of the first ----
    std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) {
        return a.voice != b.voice ? a.voice < b.voice : a.start < b.start;
    });
    std::vector<Note> placed;
    for (const Note& x : notes) {
        if (x.start < tl.start.front()) {
            ++counts.preroll;
            continue;
        }
        Note y = x;
        y.step = tl.stepOf(x.start);
        y.delay = x.start - tl.start[size_t(y.step)];
        if (!placed.empty() && placed.back().voice == y.voice && placed.back().step == y.step) {
            Note& p = placed.back();
            if (frameOf(y.voice, y.start).restart && chanOf(y.voice, y.start).env) {
                if (p.retrig < 0) p.retrig = y.start;
                else ++counts.retrigLost;
            }
            p.end = y.end;
            continue;
        }
        placed.push_back(y);
    }
    // A note that falls silent in the step where the next one attacks late (Dxx) goes on to that attack, its table
    // holding the silent frames (volume 0, or the mixer off): that step is the next note's, and no GAT could release
    // this one before the attack.
    for (size_t i = 0; i + 1 < placed.size(); ++i) {
        Note& x = placed[i];
        const Note& y = placed[i + 1];
        if (y.voice == x.voice && y.delay > 0 && x.end < y.start && x.end > x.start && tl.stepOf(x.end - 1) == y.step)
            x.end = y.start;
    }
    notes = std::move(placed);
    if (notes.empty()) return refuse();

    // ---- The tune's table of notes: the period its replay plays for each semitone ----
    const TuneTable tuneTable = tuneTableOf(t, chips);

    // ---- Tuning A4: given, the tuning of the replay's table of notes, or the median offset of the first pitches of
    // the notes from 440 Hz ----
    if (a4 <= 0 && tuneTable.table.on()) a4 = tuneTable.a4;
    if (a4 <= 0) {
        std::vector<double> offsets;
        for (const Note& x : notes) {
            const Chan& a = chanOf(x.voice, x.start);
            if (!a.tone || a.tp < 16) continue;
            double d = 1200 * std::log2(kChipHz / 16 / a.tp / 440);
            d -= 100 * std::floor(d / 100 + 0.5);
            offsets.push_back(d);
        }
        a4 = ymengine::kA4Hz;
        if (!offsets.empty()) {
            std::nth_element(offsets.begin(), offsets.begin() + std::ptrdiff_t(offsets.size() / 2), offsets.end());
            a4 = std::round(440 * std::pow(2.0, offsets[offsets.size() / 2] / 1200) * 10) / 10;
            a4 = std::clamp(a4, ymengine::kA4MinHz, ymengine::kA4MaxHz);
        }
    }
    r.a4Hz = float(a4);

    // The table of notes at the tuning kept: the semitones beyond the replay's table in equal temperament.
    ymengine::NoteTable noteTable = tuneTable.table;
    if (noteTable.on() && a4 != tuneTable.a4) {
        const ymengine::NoteTable equal = ymengine::equalNoteTable(chipClock(), a4);
        for (int n = 0; n < 128; ++n)
            if (n < tuneTable.first || n >= tuneTable.first + tuneTable.count) noteTable.period[size_t(n)] = equal.period[size_t(n)];
    }

    // ---- Replay rate of the Ticks timing: the tune's, a preset or the Custom VBL rate ----
    const uint32_t vblHz = uint32_t(std::clamp<int64_t>(int64_t(t.rate), kVblMinHz, kVblMaxHz));
    // To the hundredth of a hertz where the tune's rate is not whole.
    const uint32_t vblMilli =
        vblHz == t.rate && t.rateHz > 0
            ? uint32_t(std::lround(std::clamp(t.rateHz, double(kVblMinHz), double(kVblMaxHz)) * 100)) * 10
            : vblHz * 1000;

    // ---- Free vibratos: LFO 1 of the notes that play them, its cycle on the frames from the first step ----
    std::vector<ymengine::TrackLfo> lfos(static_cast<size_t>(voices));
    std::string vibVoices;
    for (int c = 0; c < voices && c < int(vib.size()); ++c) {
        const FreeVibrato& v = vib[size_t(c)];
        if (!v.on) continue;
        ymengine::TrackLfo& l = lfos[size_t(c)];
        l.on = true;
        l.shape = v.shape;
        l.target = ymengine::LfoTarget::Pitch;
        l.sync = false;
        l.hz = double(vblHz) / v.cycle;
        l.retrig = false;
        bool used = false;
        for (const Note& x : notes) used = used || (x.voice == c && x.lfoDepth > 0);
        if (used) vibVoices += std::string(vibVoices.empty() ? "" : ", ") + voiceName(c, voices);
    }

    // ---- Sounds and instruments ----
    std::vector<Sound> own;
    own.reserve(notes.size());
    // Where the fade of a note's release lasts half a frame or more (960 Hz: 1.3 frames), the GAT that ends the note
    // would fade its last frame: the frame of silence after it goes into its table, which stops it, the GAT after it
    // (the Music Studio tunes).
    if (64.0 / 48000.0 * double(vblMilli) / 1000.0 >= 0.5)
        for (size_t i = 0; i < notes.size(); ++i) {
            Note& x = notes[i];
            const std::vector<Frame>& fr = chips[size_t(x.voice / 3)];
            const bool nextAt = i + 1 < notes.size() && notes[i + 1].voice == x.voice && notes[i + 1].start <= x.end;
            if (!nextAt && x.end < int(fr.size()) && x.end - x.start < kTable && !audible(fr[size_t(x.end)], x.voice % 3))
                ++x.end;
        }
    for (Note& x : notes) {
        // soundOf reads the voice on its chip's frames.
        Note y = x;
        y.voice = x.voice % 3;
        own.push_back(soundOf(chips[size_t(x.voice / 3)], y, a4, noteTable, counts, lfos[size_t(x.voice)]));
        y.voice = x.voice;
        x = y;
    }
    // ---- Chip vibrato: the cycles of the tune out of the tables, with its table of notes only ----
    std::vector<ChipCycle> chipCycles;
    if (noteTable.on()) chipCycles = chipVibratos(notes, own, ChipPeriods(noteTable, a4));
    if (soundCount) {
        groupSounds(notes, own, counts, soundCount);
        return out;
    }
    // ---- The bank of pitch tables: the pitch rows of the notes out of their sounds ----
    const std::vector<PitchForm> pitchForms = tl.pitchBank ? bankPitches(notes, own) : std::vector<PitchForm>{};
    // ---- Subtracted step volume: the notes of a louder sound, lowered, play it with VOL ----
    const int volNotes = tl.volSubtract ? subtractVolumes(notes, own) : 0;
    // The cycles chained beyond the tables take instruments of their own, kept free of the merges.
    auto cycleOf = [](const Sound& a) {
        Sound y = a;
        y.table = a.loop;
        y.loop.clear();
        y.looping = true;
        return y;
    };
    auto sameCycle = [](const Sound& a, const Sound& b) { return a.sameKind(b) && a.table == b.table; };
    std::vector<Sound> cycles;
    for (const Sound& a : own)
        if (!a.loop.empty()) {
            const Sound y = cycleOf(a);
            if (std::none_of(cycles.begin(), cycles.end(), [&](const Sound& b) { return sameCycle(y, b); }))
                cycles.push_back(y);
        }
    // The frames chained beyond the tables, kTable at a time: an instrument for each part that differs with the parts
    // after it (each links to the next).
    std::vector<std::vector<std::vector<Step>>> parts;
    for (const Sound& a : own)
        for (size_t k = 0; k < a.chain.size(); ++k) {
            std::vector<std::vector<Step>> rest(a.chain.begin() + std::ptrdiff_t(k), a.chain.end());
            if (std::find(parts.begin(), parts.end(), rest) == parts.end()) parts.push_back(std::move(rest));
        }
    const size_t cycleRoom = std::min(cycles.size(), size_t(kInstruments) / 4);
    const size_t chainRoom = std::min(parts.size(), size_t(kInstruments) / 4);
    // Room for the instruments after the sounds: the DMA sounds, and the Digidrum instruments of a voice with
    // more samples than the eight pads of its track, a quarter of the instruments at most; otherwise the SIDs
    // that a slow timer now plays (Outpost) took them, and the hits beyond the pads were left out.
    size_t lateRoom = t.dmaSounds.size();
    if (!t.effects.empty()) {
        std::array<std::vector<uint8_t>, 3> played;
        for (const auto& fx : t.effects)
            for (size_t c = 0; c < 3; ++c)
                if (fx[c].gen == Generator::Digidrum && fx[c].start &&
                    std::find(played[c].begin(), played[c].end(), fx[c].sample) == played[c].end())
                    played[c].push_back(fx[c].sample);
        for (const auto& v : played)
            if (v.size() > size_t(ymengine::kDigidrumPads))
                lateRoom += (v.size() - 1) / size_t(ymengine::kDigidrumPads);  // instruments of 8 pads beyond the track's
    }
    lateRoom = std::min(lateRoom, size_t(kInstruments) / 4);
    {  // the instruments the import would need without any merge (corpus measure)
        std::vector<Note> copy = notes;
        size_t distinct = 0;
        groupSounds(copy, own, counts, &distinct);
        r.soundsWanted = int(distinct + cycles.size() + parts.size() + lateRoom);
    }
    size_t room = size_t(kInstruments) - std::min(size_t(kInstruments) / 2, cycleRoom + chainRoom + lateRoom);
    if (tl.maxInstruments > 0) room = std::min(room, size_t(tl.maxInstruments));  // the import box's cap
    std::vector<Sound> sounds = groupSounds(notes, own, counts, nullptr, room);
    // (the room the cycles and the late instruments leave: parts that the same steps share only within the same
    // kind of sound need more than `parts` counts; Deneb's Kidney Bean)
    const size_t chainEnd = std::min(size_t(kInstruments),
                                     std::max(sounds.size() + chainRoom, size_t(kInstruments) - cycleRoom - lateRoom));
    for (size_t i = 0, heads = sounds.size(); i < heads; ++i) {
        if (sounds[i].chain.empty()) continue;
        // From the last part back, each linked to the one after it; a part already made with the same sound, steps
        // and link is shared.
        uint16_t next = 0;
        bool room = true;
        for (size_t k = sounds[i].chain.size(); k-- > 0 && room;) {
            Sound y = sounds[i];
            y.table = sounds[i].chain[k];
            y.chain.clear();
            y.loop.clear();
            y.looping = false;
            y.link = next;
            size_t at = heads;
            while (at < sounds.size() &&
                   !(sounds[at].sameKind(y) && sounds[at].table == y.table && sounds[at].link == y.link && !sounds[at].looping))
                ++at;
            if (at == sounds.size()) {
                if (sounds.size() >= chainEnd) {
                    room = false;
                    break;
                }
                sounds.push_back(std::move(y));
            }
            next = uint16_t(at + 1);
        }
        if (room) sounds[i].link = next;
        else ++counts.longer;
        sounds[i].chain.clear();
    }
    for (size_t i = 0, heads = sounds.size(); i < heads; ++i) {
        if (sounds[i].loop.empty()) continue;
        const Sound y = cycleOf(sounds[i]);
        sounds[i].loop.clear();
        size_t k = 0;
        while (k < cycles.size() && !sameCycle(y, cycles[k])) ++k;
        if (k >= cycleRoom) {
            ++counts.longer;
            continue;
        }
        size_t at = sounds.size();
        for (size_t j = 0; j < sounds.size(); ++j)
            if (sounds[j].looping && sameCycle(y, sounds[j])) at = j;
        if (at == sounds.size()) sounds.push_back(y);
        sounds[i].link = uint16_t(at + 1);  // beyond 255 (a uint8_t wrapped: Stu's Boombaya)
    }
    r.instruments = int(sounds.size());
    r.notes = int(notes.size());

    // ---- Steps of the tracks of the voices ----
    // The fade of a note's release in frames of the tune (64 steps of 1 / 48 000 s), for its GAT.
    const double fadeFrames = 64.0 / 48000.0 * double(vblMilli) / 1000.0;
    std::vector<std::vector<Cell>> cells(static_cast<size_t>(voices));
    for (auto& v : cells) v.assign(size_t(total), Cell{});
    std::vector<bool> fines(size_t(voices), false);
    std::vector<bool> banked(size_t(voices), false);  // voices with a note on a table of the bank
    // Free run (Indus, 03/12/2026 10:30): most replay routines run their vibrato on a counter per voice that
    // no note sets back, so that the step a note starts on is where the voice's cycle has got to. A cycle is put on
    // Free run when that leaves fewer Vxx than starting each note on a step: its notes then carry a Vxx only where
    // the routine set the cycle back (the origin of the voice, shared by its cycles, moves there): the step the cycle
    // is on at the tick of the note's row, before its Dxx. The replay tick of a note is its frame from the first
    // step's.
    const auto cycleStep = [](int64_t t, int len) { return int(((t % len) + len) % len); };
    {
        std::vector<int> synced(chipCycles.size() + 1, 0), running(chipCycles.size() + 1, 0);
        std::vector<int64_t> origin(size_t(voices), 0);
        for (const Note& x : notes) {
            const int cy = sounds[size_t(x.sound)].chipVib;
            if (cy <= 0 || size_t(cy) > chipCycles.size() || x.step >= total) continue;
            const int len = int(chipCycles[size_t(cy - 1)].delta.size());
            if (x.vibStart != 0) ++synced[size_t(cy)];
            const int64_t t = int64_t(x.start) - tl.start[0];
            if (cycleStep(t - origin[size_t(x.voice)], len) != x.vibStart) {
                ++running[size_t(cy)];
                origin[size_t(x.voice)] = t - x.vibStart;
            }
        }
        for (size_t cy = 1; cy <= chipCycles.size(); ++cy) chipCycles[cy - 1].free = running[cy] < synced[cy];
    }
    std::vector<int64_t> vibOrigin(size_t(voices), 0);
    // The voices whose note goes on across the loop point: only theirs holds on from the end into the loop (a
    // note ending right at the end, where nothing crosses the loop, rang one frame into it).
    std::vector<bool> heldAtLoop(size_t(voices), false);
    if (tl.loopFrame > 0)
        for (const Note& x : notes)
            if (x.start < tl.loopFrame && tl.loopFrame < x.end && x.voice >= 0 && x.voice < voices)
                heldAtLoop[size_t(x.voice)] = true;
    for (size_t i = 0; i < notes.size(); ++i) {
        const Note& x = notes[i];
        const Note* next = i + 1 < notes.size() && notes[i + 1].voice == x.voice ? &notes[i + 1] : nullptr;
        std::vector<Cell>& v = cells[size_t(x.voice)];
        const int k0 = x.step;
        if (k0 >= total) continue;
        Cell& a = v[size_t(k0)];
        a.note = x.note;
        a.ins = uint16_t(x.sound + 1);
        // SRC only where the note's first frame mixes otherwise than its instrument (Indus, 05/12/2026): the
        // instrument's tone and noise are those of its first frame, its envelope that of any frame (instrumentOf).
        const Sound& snd = sounds[size_t(x.sound)];
        const int mode = snd.table.front().mix - 1;
        const bool env = std::any_of(snd.table.begin(), snd.table.end(),
                                     [](const Step& y) { return y.mix && ((y.mix - 1) & 4) != 0; });
        a.mix = uint8_t(mode >= 1 && (((mode & 4) != 0) != env) ? mode : 0);
        a.delay = x.delay;
        a.fine = x.fine;
        if (x.fine != 0) fines[size_t(x.voice)] = true;
        a.bank = x.bank;
        if (x.bank) banked[size_t(x.voice)] = true;
        a.vol = x.vol;
        if (const int cy = sounds[size_t(x.sound)].chipVib; cy > 0 && size_t(cy) <= chipCycles.size()) {
            const ChipCycle& cc = chipCycles[size_t(cy - 1)];
            const int64_t t = int64_t(x.start) - tl.start[0];
            if (!cc.free) {
                a.vib = x.vibStart + 1;
            } else if (cycleStep(t - vibOrigin[size_t(x.voice)], int(cc.delta.size())) != x.vibStart) {
                a.vib = cycleStep(int64_t(x.vibStart) - x.delay, int(cc.delta.size())) + 1;  // the cycle set back here
                a.vibSet = true;
                vibOrigin[size_t(x.voice)] = t - x.vibStart;
            }
        } else if (sounds[size_t(x.sound)].chipVib) {
            a.vib = x.vibStart + 1;
        }
        if (x.env) a.shape = x.shape;
        if (x.retrig >= 0) a.retrig = x.retrig - tl.start[size_t(k0)];
        const int last = std::min(total - 1, tl.stepOf(x.end - 1));
        const int rest = x.end - tl.start[size_t(last)];  // frames of the note in its last step
        for (int s = k0; s < last; ++s) v[size_t(s)].tie = true;
        // Held to the next step only when the next note attacks right at its start (which stops this one there);
        // otherwise GAT.
        // A note that plays on past the end of a tune that loops goes on into the loop: held.
        const bool wraps = tl.loopFrame > 0 && rest == tl.len(last) && x.end >= tl.start.back() && heldAtLoop[size_t(x.voice)];
        const bool natural = rest == tl.len(last) && ((next && next->step == last + 1 && next->delay == 0) || wraps);
        // It sounds into the step where the next note attacks late (Dxx), up to that attack (its table holds the
        // silent frames before it): that step is the next note's, whose attack ends this one.
        if (next && next->step == last && last > k0 && next->delay > 0) continue;
        // Where the release's fade outlasts a frame (960 Hz: 1.3 frames), no GAT leaves both the note's last frame
        // and the silent one after it right: Cxx stops the note at that frame (the Music Studio tunes, whose notes
        // outlast a table).
        const bool cutAt = !natural && fadeFrames >= 1 && rest < tl.len(last);
        if (last == k0) {
            if (natural) a.tie = true;
            else if (cutAt) a.cut = rest, a.gat = 99;  // (GAT 0 would take the track's)
            else a.gat = uint8_t(gatPct(x.end - x.start, tl.len(k0) - x.delay, fadeFrames));
        } else {
            v[size_t(last)].tie = true;
            if (cutAt) v[size_t(last)].cut = rest;
            else if (!natural) v[size_t(last)].gat = uint8_t(gatPct(rest, tl.len(last), fadeFrames));
        }
    }

    // ---- Digidrums: the hits of each voice that plays them, on a Digidrum track of its own; each
    // sample in its slot at the rate it plays most, the others a TON (and OCT) away ----
    struct Hit {
        int voice = 0, start = 0, end = 0, sample = 0;
        int chan = -1;  // the channel of a hit on a Digidrum track that several voices share, its Hxx
        double hz = 0;
        uint8_t vol = 15;
        // Its rate changes during the hit: the frame and the new rate, a semitone apart at least from the rate
        // before (the timer's jitter stays under it).
        std::vector<std::pair<int, double>> bends;
    };
    std::vector<Hit> hits;
    std::vector<int> perVoice(size_t(voices), 0);
    for (int v = 0; v < voices; ++v) {
        const std::vector<Frame>& cf = chips[size_t(v / 3)];
        const size_t c = size_t(v % 3);
        const int nf = int(cf.size());
        for (int f = 0; f < nf; ++f) {
            const TimerEffect& x = cf[size_t(f)].fx[c];
            if (x.gen != Generator::Digidrum ||
                !(x.start || f == 0 || cf[size_t(f - 1)].fx[c].gen != Generator::Digidrum))
                continue;
            int e = f + 1;
            while (e < nf && cf[size_t(e)].fx[c].gen == Generator::Digidrum && !cf[size_t(e)].fx[c].start) ++e;
            const Chan& a = cf[size_t(f)].ch[c];
            // The volume the play routine leaves on the voice; at 0, the timer's writes alone are heard (720 Tune 1):
            // the hit at full volume, not silenced.
            Hit h{v, f, e, int(x.sample), -1, x.hz, uint8_t(a.env || a.vol == 0 ? 15 : a.vol), {}};
            double cur = x.hz;
            for (int g = f + 1; g < e && cur > 0; ++g) {
                const double hz = cf[size_t(g)].fx[c].hz;
                if (hz > 0 && std::abs(12 * std::log2(hz / cur)) >= 0.5) {
                    h.bends.push_back({g, hz});
                    cur = hz;
                }
            }
            hits.push_back(std::move(h));
            ++perVoice[size_t(v)];
        }
    }
    // Two hits of a voice in one step: a cell plays one sample, so the later hit took the step and the start
    // of the earlier one was lost (Stu's Crime Time: 118 hits). A sample of their own instead, the earlier hit's levels
    // up to the later one's frame, then the later one's, brought to the earlier one's rate: the cell plays both. Not
    // the hit that a frame's break cuts in two (the rule below keeps it), nor hits at other volumes; one sample
    // per pair of samples, gap and rates, within the Digidrum slots.
    std::vector<std::vector<int8_t>> digiSamples = t.samples;
    if (t.pcm.empty() && !hits.empty()) {
        std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
            return a.voice != b.voice ? a.voice < b.voice : a.start < b.start;
        });
        const double frameHz = t.tickHz();  // (the samples play on during the frames not played)
        std::map<std::tuple<int, int, long, long>, int> made;
        std::vector<Hit> kept;
        kept.reserve(hits.size());
        for (const Hit& h : hits) {
            if (!kept.empty()) {
                Hit& a = kept.back();
                const bool broken = h.start - a.end == 1 && a.end - a.start <= 2;
                if (a.voice == h.voice && h.start > a.start && h.start >= tl.start.front() && a.start >= tl.start.front() &&
                    tl.stepOf(a.start) == tl.stepOf(h.start) && !broken && a.vol == h.vol && a.hz > 0 && h.hz > 0 &&
                    size_t(a.sample) < digiSamples.size() && size_t(h.sample) < digiSamples.size()) {
                    const long gap = std::lround((h.start - a.start) / frameHz * a.hz);
                    const auto key = std::make_tuple(a.sample, h.sample, gap, std::lround(1000 * h.hz / a.hz));
                    int smp = -1;
                    if (const auto it = made.find(key); it != made.end()) {
                        smp = it->second;
                    } else if (digiSamples.size() < size_t(ymengine::kDigidrumSlotsMax)) {
                        const std::vector<int8_t>& x = digiSamples[size_t(a.sample)];
                        const std::vector<int8_t>& y = digiSamples[size_t(h.sample)];
                        std::vector<int8_t> both(x.begin(), x.begin() + std::min<ptrdiff_t>(gap, ptrdiff_t(x.size())));
                        both.resize(size_t(std::max<long>(gap, 0)), 0);  // the earlier one ended before: silence
                        const double step = h.hz / a.hz;
                        for (double q = 0; size_t(q) < y.size(); q += step) both.push_back(y[size_t(q)]);
                        smp = int(digiSamples.size());
                        digiSamples.push_back(std::move(both));
                        made.emplace(key, smp);
                    }
                    if (smp >= 0) {
                        a.sample = smp;
                        a.end = std::max(a.end, h.end);
                        std::erase_if(a.bends, [&](const auto& b) { return b.first >= h.start; });
                        // the later one's rate changes, at the rate that plays its part of the sample (IamI's Galactic
                        // Panic 6: a long hit that slides down for 10 seconds)
                        for (const auto& [g, bhz] : h.bends) a.bends.push_back({g, bhz * a.hz / h.hz});
                        --perVoice[size_t(h.voice)];
                        continue;
                    }
                }
            }
            kept.push_back(h);
        }
        hits = std::move(kept);
    }

    // ---- Voice mode and tracks: Authentic 3ch for one chip with digidrums on one voice at most; Authentic
    // 2x3ch for two Digidrum tracks on one chip; Multi-PSG N for N chips (up to 16) with one each at most,
    // the tune's DMA sound needing a DMA track after theirs; otherwise 16 ch, or 32 to 64 ch beyond 16 tracks ----
    const int nChips = int(chips.size());
    std::vector<int> drumVoices;
    std::vector<int> drumsOfChip(size_t(nChips), 0);
    for (int v = 0; v < voices; ++v)
        if (perVoice[size_t(v)]) {
            drumVoices.push_back(v);
            ++drumsOfChip[size_t(v / 3)];
        }
    const int ndrums = int(drumVoices.size());
    std::vector<int> voiceTrack(size_t(voices), -1), drumTrack(size_t(voices), -1);
    std::array<uint8_t, ymengine::kMaxChips> drumChannel = state.global.digidrumChannel;
    ymengine::VoiceMode mode = ymengine::VoiceMode::Authentic3;
    int dmaTrack = 4;  // the STE DMA sound's: the first DMA track of the 3-channel modes
    // One chip whose digidrums play on several voices but never two at once (Indus, 10/11/2026 16:44): its
    // Authentic 3ch Digidrum track plays them all, each hit on its voice's channel by Hxx.
    bool shareDrums = false;
    if (nChips == 1 && ndrums >= 2 && t.pcm.empty()) {
        std::vector<const Hit*> byStart;
        for (const Hit& h : hits) byStart.push_back(&h);
        std::stable_sort(byStart.begin(), byStart.end(), [](const Hit* a, const Hit* b) { return a->start < b->start; });
        // Nor two in a step: the track has one hit a step.
        shareDrums = true;
        int end = -1, voice = -1, step = -1, stepVoice = -1;
        for (const Hit* h : byStart) {
            const int k = tl.stepOf(h->start);
            if ((h->start < end && h->voice != voice) || (k == step && h->voice != stepVoice)) {
                shareDrums = false;
                break;
            }
            if (h->end > end) {
                end = h->end;
                voice = h->voice;
            }
            step = k;
            stepVoice = h->voice;
        }
    }
    if (shareDrums) {
        for (Hit& h : hits) {
            h.chan = h.voice % 3;
            h.voice = drumVoices[0];  // its cells on the one Digidrum track
        }
        drumVoices.resize(1);
    }
    if (nChips == 1 && (ndrums <= 1 || shareDrums)) {
        for (int v = 0; v < 3; ++v) voiceTrack[size_t(v)] = v;
        if (ndrums) {
            drumTrack[size_t(drumVoices[0])] = 3;
            drumChannel[0] = uint8_t(drumVoices[0]);
        }
    } else if ((nChips == 1 && ndrums <= 2) ||
               (nChips <= ymengine::kMaxChips && *std::max_element(drumsOfChip.begin(), drumsOfChip.end()) <= 1 &&
                (!t.ste || ymengine::maxSteCount(ymengine::authenticMode(nChips)) >= 1))) {
        const int n = std::max(2, nChips);
        mode = ymengine::authenticMode(n);
        // With the STE (Computer set to STE), chip 1 is the STE: its eight DMA tracks after its Digidrum track, the
        // other chips after them.
        const int ste = t.ste ? 1 : 0;
        dmaTrack = ymengine::chipTrack(mode, ste, 0, 4);
        for (int v = 0; v < voices; ++v) voiceTrack[size_t(v)] = ymengine::chipTrack(mode, ste, v / 3, v % 3);
        for (int i = 0; i < ndrums; ++i) {
            const int v = drumVoices[size_t(i)], k = nChips == 1 ? i : v / 3;  // the chip of its Digidrum track
            drumTrack[size_t(v)] = ymengine::chipTrack(mode, ste, k, 3);
            drumChannel[size_t(k)] = uint8_t(v % 3);
        }
    } else {
        int next = 0;
        for (int v = 0; v < voices && next < kRegisterImportMaxTracks; ++v) voiceTrack[size_t(v)] = next++;
        for (const int v : drumVoices)
            if (next < kRegisterImportMaxTracks) drumTrack[size_t(v)] = next++;
        if (!t.dmaHits.empty() && next < kRegisterImportMaxTracks) dmaTrack = next++;  // the DMA sound
        mode = ymengine::VoiceMode::Studio64;
        for (const auto m : {ymengine::VoiceMode::Studio48, ymengine::VoiceMode::Studio32, ymengine::VoiceMode::Studio16})
            if (next <= ymengine::studioTracks(m)) mode = m;
    }
    // A tracker's 8-bit samples: on DMA tracks in 16 to 64 ch, on the pads of the Digidrum tracks otherwise.
    const bool pcm = !t.pcm.empty();
    const bool pcmDma = pcm && ymengine::studioMode(mode);

    struct DrumCell {
        int slot = -1, oct = 0, ton = 0;  // slot: the pad (row) of the hit
        int ins = 0;                      // the Digidrum instrument whose pads it plays; 0: the track's
        uint8_t vol = 15;
        bool tie = false;
        bool slide = false;               // SLD: the next hit from its pad retunes the sample, not restarted
        int delay = 0;                    // Dxx: the hit's frame in its step
        int chan = -1;                    // Hxx: the channel of a hit of a shared Digidrum track
        bool cut = false;                 // C00: the hit before stops at the start of the step
        bool operator==(const DrumCell&) const = default;
    };
    // The cells of a DMA track: the STE DMA sound of an SNDH, or the samples of a voice.
    struct DmaCell {
        int ins = -1, delay = 0, note = 60;  // ins: the instrument number (1-based) of the step
        uint8_t vol = 15;
        bool tie = false;
        uint8_t rtg = 0;  // the hit again at the middle of the step (RTG 1)
        bool operator==(const DmaCell&) const = default;
    };
    const size_t nSamples = pcm ? t.pcm.size() : digiSamples.size();
    // The rate each sample plays at most (its hits' hz); a sample of `pcm` played above the Digidrums' fastest rate
    // keeps every second (third...) byte on a Digidrum pad (drumStep), at half (a third...) the rate.
    std::vector<double> sampleHz(nSamples, 0), drumRate(nSamples, ymengine::kDigidrumRate);
    std::vector<int> drumStep(nSamples, 1);
    {
        std::vector<std::unordered_map<long, int>> rates(nSamples);
        for (const Hit& h : hits)
            if (drumTrack[size_t(h.voice)] >= 0 && h.hz > 0 && size_t(h.sample) < nSamples)
                ++rates[size_t(h.sample)][std::lround(h.hz)];
        for (size_t k = 0; k < nSamples; ++k) {
            long best = 0;
            int most = 0;
            for (const auto& [hz, n] : rates[k])
                if (n > most || (n == most && hz < best)) {
                    best = hz;
                    most = n;
                }
            sampleHz[k] = best ? double(best) : ymengine::kDigidrumRate;
            if (pcm) drumStep[k] = std::max(1, int(std::ceil(sampleHz[k] / ymengine::kDigidrumRateMax)));
            drumRate[k] = std::clamp(sampleHz[k] / drumStep[k], ymengine::kDigidrumRateMin, ymengine::kDigidrumRateMax);
        }
    }
    std::vector<std::vector<DrumCell>> drums(static_cast<size_t>(voices));
    std::vector<std::vector<DmaCell>> pcmCells(static_cast<size_t>(voices));
    // Digidrum tracks: the slot of each sample, the pad whose note is its root, and the sample on each pad of a
    // voice's track (without pcm, pad k plays sample k from slot k).
    std::vector<int> slotOf(nSamples, -1), rootPad(nSamples, 0);
    std::vector<std::array<int, ymengine::kDigidrumPads>> padSample(static_cast<size_t>(voices));
    for (auto& p : padSample) p.fill(-1);
    int drumSlots = 0;
    // DMA tracks: the slot (after those of the SNDH's sound) and instrument of each sample.
    std::vector<int> pcmSlot(nSamples, -1);
    int pcmSlots = 0;
    const int dmaBase = int(sounds.size());
    const int dmaKept = std::clamp(int(ymengine::kInstruments) - dmaBase, 0, int(t.dmaSounds.size()));
    int drumLost = 0, drumFar = 0, padLost = 0, pcmFar = 0, pcmLost = 0, drumShared = 0;
    // Samples beyond the eight pads of their voice's Digidrum track: on the pads of Digidrum instruments (after
    // the DMA instruments), eight samples each, that the INS row of the hit's step names on the Digidrum track.
    struct DigiKit {
        int ins = 0;  // instrument index
        std::array<int, ymengine::kDigidrumPads> sample{-1, -1, -1, -1, -1, -1, -1, -1};
    };
    std::vector<std::vector<DigiKit>> kitsOf(static_cast<size_t>(voices));
    const int digiInsBase = dmaBase + dmaKept;
    int digiInsCount = 0;
    std::vector<uint8_t> inKit(nSamples, 0);
    // The pad of sample smp on a Digidrum instrument of the voice (its number in kit, 1-based); -1 where no instrument
    // or slot is left.
    auto kitPad = [&](int voice, size_t smp, int& kit) {
        std::vector<DigiKit>& kits = kitsOf[size_t(voice)];
        DigiKit* at = nullptr;
        int pad = -1;
        for (DigiKit& k : kits) {
            const auto it = std::find(k.sample.begin(), k.sample.end(), int(smp));
            if (it != k.sample.end()) {
                kit = k.ins + 1;
                return int(it - k.sample.begin());
            }
        }
        if (slotOf[smp] < 0 && pcm && drumSlots >= ymengine::kDigidrumSlotsMax) return -1;
        for (DigiKit& k : kits)
            if (const auto it = std::find(k.sample.begin(), k.sample.end(), -1); it != k.sample.end() && !at) {
                at = &k;
                pad = int(it - k.sample.begin());
            }
        if (!at) {
            if (digiInsBase + digiInsCount >= int(ymengine::kInstruments)) return -1;
            kits.push_back({digiInsBase + digiInsCount++, {-1, -1, -1, -1, -1, -1, -1, -1}});
            at = &kits.back();
            pad = 0;
        }
        at->sample[size_t(pad)] = int(smp);
        if (slotOf[smp] < 0) {
            slotOf[smp] = pcm ? drumSlots++ : int(smp);
            rootPad[smp] = pad;
        }
        inKit[smp] = 1;
        kit = at->ins + 1;
        return pad;
    };
    if (!hits.empty()) {
        for (const int v : drumVoices)
            if (drumTrack[size_t(v)] >= 0) {
                if (pcmDma) pcmCells[size_t(v)].assign(size_t(total), DmaCell{});
                else drums[size_t(v)].assign(size_t(total), DrumCell{});
            }
        // The start and end frames of each voice's hit before.
        std::vector<std::pair<int, int>> before(size_t(voices), {-1000, -1000});
        for (const Hit& h : hits) {
            const auto [startBefore, endBefore] = before[size_t(h.voice)];
            before[size_t(h.voice)] = {h.start, h.end};
            if (drumTrack[size_t(h.voice)] < 0) {
                ++drumLost;
                continue;
            }
            if (size_t(h.sample) >= nSamples) continue;
            if (h.start < tl.start.front()) {
                ++counts.preroll;
                continue;
            }
            const int k0 = tl.stepOf(h.start);
            if (k0 >= total) continue;
            const size_t smp = size_t(h.sample);
            const int last = std::min(total - 1, tl.stepOf(h.end - 1));
            if (pcmDma) {  // (never with shared drums: no tracker samples)
                // A note of the sample's instrument, its pitch that of the hit's rate, Dxx to its frame.
                if (pcmSlot[smp] < 0) {
                    if (dmaKept + pcmSlots >= ymengine::kDmaSlotsMax ||
                        dmaBase + dmaKept + pcmSlots >= int(ymengine::kInstruments)) {
                        ++pcmFar;
                        continue;
                    }
                    pcmSlot[smp] = dmaKept + pcmSlots++;
                }
                std::vector<DmaCell>& dv = pcmCells[size_t(h.voice)];
                DmaCell& d = dv[size_t(k0)];
                if (d.ins >= 0) {
                    ++pcmLost;
                    continue;
                }
                d.ins = dmaBase + pcmSlot[smp] + 1;
                d.delay = h.start - tl.start[size_t(k0)];
                const int semis = h.hz > 0 ? int(std::lround(12 * std::log2(h.hz / sampleHz[smp]))) : 0;
                d.note = std::clamp(60 + semis, 0, 127);
                d.vol = h.vol;
                d.tie = false;
                for (int k = k0 + 1; k <= last && dv[size_t(k)].ins < 0; ++k) dv[size_t(k)].tie = true;
                continue;
            }
            // The pad of the sample on the voice's track: the first free one (8 a track); beyond, a pad of a Digidrum
            // instrument that the step's INS names.
            int pad = int(smp), kit = 0;
            if (pcm) {
                std::array<int, ymengine::kDigidrumPads>& pads = padSample[size_t(h.voice)];
                pad = int(std::find(pads.begin(), pads.end(), int(smp)) - pads.begin());
                if (pad == ymengine::kDigidrumPads) {
                    pad = int(std::find(pads.begin(), pads.end(), -1) - pads.begin());
                    if (pad == ymengine::kDigidrumPads) {
                        pad = kitPad(h.voice, smp, kit);
                        if (pad < 0) {
                            ++padLost;
                            continue;
                        }
                    } else if (slotOf[smp] < 0 && drumSlots >= ymengine::kDigidrumSlotsMax) {
                        ++padLost;
                        continue;
                    } else {
                        pads[size_t(pad)] = int(smp);
                    }
                }
                if (slotOf[smp] < 0) {
                    slotOf[smp] = drumSlots++;
                    rootPad[smp] = pad;
                }
            } else if (pad >= ymengine::kDigidrumPads) {
                pad = kitPad(h.voice, smp, kit);
                if (pad < 0) {
                    ++padLost;
                    continue;
                }
            } else {
                slotOf[smp] = int(smp);
                rootPad[smp] = pad;
            }
            std::vector<DrumCell>& dv = drums[size_t(h.voice)];
            DrumCell& d = dv[size_t(k0)];
            // A second hit in the step one frame after a first one of 2 frames at most (Hmmmm: a hit broken for a
            // frame) takes its place at its frame: the sample plays from the earlier start on.
            const bool again = d.slot >= 0 && h.start - endBefore == 1 && endBefore - startBefore <= 2;
            drumShared += d.slot >= 0 && !again;  // the hit before in this step gives way (counted)
            d.slot = pad;
            d.ins = kit;
            if (!again) d.delay = h.start - tl.start[size_t(k0)];
            d.cut = !again && d.delay > 0 && endBefore > startBefore && endBefore <= tl.start[size_t(k0)] &&
                    k0 > 0 && tl.stepOf(endBefore - 1) == k0 - 1;
            d.chan = h.chan;
            // The pad's note is its row's; the slot plays its rate at its root pad's: TON (and OCT) make up the rest.
            const double hz = drumRate[smp] * drumStep[smp];
            const int semis = (h.hz > 0 ? int(roundTo(12 * std::log2(h.hz / hz))) : 0) + rootPad[smp] - pad;
            d.oct = std::clamp(semis / 12, -2, 2);
            d.ton = std::clamp(semis - 12 * d.oct, -12, 12);
            drumFar += d.oct * 12 + d.ton != semis;
            d.vol = h.vol;
            // Held over the steps of the hit (the hit stops at the end of the last one).
            d.tie = last > k0;
            for (int k = k0 + 1; k <= last; ++k) dv[size_t(k)].tie = true;
            // Its rate changes: the same pad again at the new rate, SLD on the cell before, so the sample goes
            // on retuned; one change a step, the last one of the step.
            DrumCell* prev = &d;
            int prevStep = k0;
            for (const auto& [g, bhz] : h.bends) {
                const int k = tl.stepOf(g);
                if (k <= k0 || k > last) continue;
                if (k == prevStep) {
                    if (prev == &d) continue;  // a change in the hit's own step: its rate stays
                } else {
                    prev->slide = true;
                }
                DrumCell& b = dv[size_t(k)];
                b = d;
                b.slide = false;
                b.delay = 0;
                b.cut = false;  // C00 only with the hit's Dxx
                b.tie = k < last;
                const int bs = int(roundTo(12 * std::log2(bhz / hz))) + rootPad[smp] - pad;
                b.oct = std::clamp(bs / 12, -2, 2);
                b.ton = std::clamp(bs - 12 * b.oct, -12, 12);
                drumFar += b.oct * 12 + b.ton != bs;
                prev = &b;
                prevStep = k;
            }
        }
    }

    // ---- STE DMA sound (Indus, 06/11/2026 13:24): each hit a C4 of its sound's instrument on track 5 (the
    // first DMA track of Authentic 3ch), Dxx to its frame, held until it stops; a second hit in a step left out ----
    std::vector<DmaCell> dma;
    int dmaLost = 0, dmaFar = 0;
    if (dmaKept > 0) {
        dma.assign(size_t(total), DmaCell{});
        for (const RegisterTune::DmaHit& h : t.dmaHits) {
            if (h.sound >= dmaKept) {
                ++dmaFar;
                continue;
            }
            if (h.frame < tl.start.front()) {
                ++counts.preroll;
                continue;
            }
            const int k0 = tl.stepOf(h.frame);
            if (k0 >= total) continue;
            DmaCell& d = dma[size_t(k0)];
            if (d.ins >= 0) {
                // The same sound again at the middle of a step it starts: RTG 1 (Wings of Death STE).
                if (d.ins == dmaBase + h.sound + 1 && d.delay == 0 && d.rtg == 0 &&
                    2 * (h.frame - tl.start[size_t(k0)]) == tl.len(k0))
                    d.rtg = 1;
                else
                    ++dmaLost;
                continue;
            }
            d.ins = dmaBase + h.sound + 1;  // the instrument's number (was one below, the instrument before)
            d.delay = h.frame - tl.start[size_t(k0)];
            d.tie = false;
            const int end = h.end < 0 ? tl.start.back() : h.end;
            const int last = std::min(total - 1, tl.stepOf(std::max(h.frame, end - 1)));
            for (int k = k0 + 1; k <= last && dma[size_t(k)].ins < 0; ++k) dma[size_t(k)].tie = true;
        }
    }

    // ---- STE bass and treble of the Microwire: bxx and txx on track 1 at the step of their frame where they
    // change, the last of a step kept; a tune that only ever sends the flat setting (6) gets none. Its master, left
    // and right volumes and mix the same way, gxx, lxx, rxx and mxx from the TOS setting (40, 20, 20, 1),
    // which the 3-channel modes play ----
    using ymengine::kLmcMasterMax, ymengine::kLmcSideMax, ymengine::kLmcMixYm;
    constexpr std::array<int8_t, 6> kToneStart = {6, 6, kLmcMasterMax, kLmcSideMax, kLmcSideMax, kLmcMixYm};
    const auto toneFields = [](const RegisterTune::ToneChange& c) {
        return std::array<int8_t, 6>{c.bass, c.treble, c.master, c.left, c.right, c.mix};
    };
    std::vector<std::array<int8_t, 6>> tone;
    const bool lmcPlayed = !ymengine::studioMode(r.mode);
    if (std::any_of(t.tones.begin(), t.tones.end(), [&](const RegisterTune::ToneChange& c) {
            const auto f = toneFields(c);
            for (size_t i = 0; i < f.size(); ++i)
                if (f[i] >= 0 && f[i] != kToneStart[i] && (i < 2 || lmcPlayed)) return true;
            return false;
        })) {
        std::array<int8_t, 6> none;
        none.fill(-1);
        tone.assign(size_t(total), none);
        // Only where the setting changes (a routine may send the same one at each tick), from that of Play.
        std::array<int8_t, 6> now = kToneStart;
        for (const RegisterTune::ToneChange& c : t.tones) {
            const int k = c.frame < tl.start.front() ? 0 : tl.stepOf(c.frame);
            if (k < 0 || k >= total) continue;
            const auto f = toneFields(c);
            for (size_t i = 0; i < f.size(); ++i)
                if (f[i] >= 0 && f[i] != now[i] && (i < 2 || lmcPlayed)) tone[size_t(k)][i] = now[i] = f[i];
        }
        r.steTone = true;
    }
    if (!lmcPlayed && std::any_of(t.tones.begin(), t.tones.end(), [](const RegisterTune::ToneChange& c) {
            return c.master >= 0 || c.left >= 0 || c.right >= 0 || c.mix >= 0;
        }))
        r.remarks.push_back("STE volumes and mix (LMC1992) left out: the 3-channel modes play them.");

    // ---- Patterns: the steps cut into patterns, the same ones played again; longer ones beyond 32 ----
    const int speedMax = ymengine::kSpeedMax;
    std::vector<ymseq::Pattern> patterns;
    std::vector<int> order;  // pattern of each range
    std::vector<std::pair<int, int>> ranges;
    std::vector<int> octaves(size_t(voices), 0);
    for (int c = 0; c < voices; ++c)
        if (voiceTrack[size_t(c)] >= 0) octaves[size_t(c)] = state.seq.tracks[size_t(voiceTrack[size_t(c)])].octave;
    for (int attempt = 0;; ++attempt) {
        ranges = tl.cut(attempt);
        patterns.clear();
        order.clear();
        for (const auto& [from, to] : ranges) {
            ymseq::Pattern pat;
            pat.steps = to - from;
            for (int c = 0; c < voices; ++c) {
                const std::vector<Cell>& v = cells[size_t(c)];
                bool any = false;
                for (int s = 0; s < pat.steps && !any; ++s) any = !(v[size_t(from + s)] == Cell{});
                if (!any || voiceTrack[size_t(c)] < 0) continue;
                ymseq::Lane& l = pat.edit(voiceTrack[size_t(c)]);
                int fine = INT_MIN;  // Fxx in force on the track: unknown at the start of a pattern
                int vib = 0;         // Vxx in force: unknown too, a pattern played twice ends on its last one
                // Mxx in force: unknown too, so the first note of a voice that plays the bank says its own
                // (M01 for the sound's own rows), then each note whose table is another.
                int bank = -1;
                for (int s = 0; s < pat.steps; ++s) {
                    const Cell& x = v[size_t(from + s)];
                    const size_t k = size_t(s);
                    l.tie[k] = x.tie;
                    l.gat[k] = x.gat;
                    if (x.cut > 0) l.setCmd(s, seqCmd(SeqCmd::Cut, x.cut));
                    if (x.note < 0) continue;
                    const int octave = x.note / 12 - 1;
                    l.pat[k] = int16_t(x.note % 12);
                    l.oct[k] = int8_t(ymseq::octaveCode(octave, octaves[size_t(c)]));
                    l.ins[k] = x.ins;
                    l.mix[k] = x.mix;
                    if (x.vol < 15) l.vol[k] = uint8_t(x.vol);
                    if (x.delay > 0) l.setCmd(s, seqCmd(SeqCmd::Delay, x.delay));
                    if (x.shape) l.setCmd(s, seqCmd(SeqCmd::Shape, x.shape));
                    if (x.retrig > x.delay && x.retrig < tl.len(from + s))
                        l.setCmd(s, seqCmd(SeqCmd::Retrig, x.retrig));
                    if ((fine == INT_MIN && (x.fine != 0 || fines[size_t(c)])) || (fine != INT_MIN && x.fine != fine))
                        l.setCmd(s, seqCmd(SeqCmd::Fine, x.fine + ymengine::kFineCmdCenter));
                    fine = x.fine;
                    if (x.vib && (x.vibSet || x.vib != vib)) {
                        l.setCmd(s, seqCmd(SeqCmd::Vibrato, x.vib));
                        vib = x.vib;
                    }
                    if (banked[size_t(c)] && x.bank != bank) {
                        l.setCmd(s, seqCmd(SeqCmd::Mod, x.bank + 1));
                        bank = x.bank;
                    }
                }
            }
            // The Digidrum tracks.
            for (const int dvoice : drumVoices) {
                const std::vector<DrumCell>& dv = drums[size_t(dvoice)];
                if (dv.empty()) continue;
                bool any = false;
                for (int s = 0; s < pat.steps && !any; ++s) any = !(dv[size_t(from + s)] == DrumCell{});
                if (any) {
                    ymseq::Lane& l = pat.edit(drumTrack[size_t(dvoice)]);
                    for (int s = 0; s < pat.steps; ++s) {
                        const DrumCell& d = dv[size_t(from + s)];
                        const size_t k = size_t(s);
                        l.tie[k] = d.tie;
                        l.slide[k] = d.slide;
                        if (d.slot < 0) continue;
                        l.pat[k] = int16_t(d.slot);
                        l.ins[k] = uint16_t(d.ins);
                        l.oct[k] = int8_t(d.oct);
                        l.ton[k] = int8_t(d.ton);
                        l.vol[k] = d.vol;
                        if (d.delay > 0) l.setCmd(s, seqCmd(SeqCmd::Delay, d.delay));
                        if (d.chan >= 0) l.setCmd(s, seqCmd(SeqCmd::DigiChannel, d.chan));
                        if (d.cut && d.delay > 0) l.setCmd(s, seqCmd(SeqCmd::Cut, 0));
                    }
                }
            }
            // The DMA tracks: the SNDH's sound, the samples of the voices.
            auto dmaLane = [&](const std::vector<DmaCell>& dv, int track) {
                bool any = false;
                for (int s = 0; s < pat.steps && !any; ++s) any = !(dv[size_t(from + s)] == DmaCell{});
                if (!any) return;
                ymseq::Lane& l = pat.edit(track);
                for (int s = 0; s < pat.steps; ++s) {
                    const DmaCell& d = dv[size_t(from + s)];
                    l.tie[size_t(s)] = d.tie;
                    if (d.ins < 0) continue;
                    l.pat[size_t(s)] = int16_t(d.note % 12);
                    l.oct[size_t(s)] = int8_t(ymseq::octaveCode(d.note / 12 - 1, state.seq.tracks[size_t(track)].octave));
                    l.ins[size_t(s)] = uint16_t(d.ins);
                    l.vol[size_t(s)] = d.vol;
                    l.rtg[size_t(s)] = d.rtg;
                    if (d.delay > 0) l.setCmd(s, seqCmd(SeqCmd::Delay, d.delay));
                }
            };
            if (!dma.empty()) dmaLane(dma, dmaTrack);
            for (const int dvoice : drumVoices)
                if (!pcmCells[size_t(dvoice)].empty()) dmaLane(pcmCells[size_t(dvoice)], drumTrack[size_t(dvoice)]);
            // bxx and txx on track 1; gxx, lxx, rxx and mxx.
            if (!tone.empty())
                for (int s = 0; s < pat.steps; ++s) {
                    constexpr std::array kKinds = {SeqCmd::SteBass,  SeqCmd::SteTreble, SeqCmd::LmcMaster,
                                                   SeqCmd::LmcLeft,  SeqCmd::LmcRight,  SeqCmd::LmcMix};
                    const auto& f = tone[size_t(from + s)];
                    for (size_t i = 0; i < f.size(); ++i)
                        if (f[i] >= 0) pat.edit(0).setCmd(s, seqCmd(kKinds[i], f[i]));
                }
            // Sxx on track 1: the speed at the start of the pattern, and where it changes.
            if (tl.speeds)
                for (int s = 0; s < pat.steps; ++s)
                    if (s == 0 || tl.len(from + s) != tl.len(from + s - 1))
                        pat.edit(0).setCmd(s, seqCmd(SeqCmd::Speed, std::clamp(tl.len(from + s), 1, speedMax)));
            pat.compact();
            int same = -1;
            for (size_t q = 0; q < patterns.size() && same < 0; ++q)
                if (patterns[q].sameContent(pat)) same = int(q);
            if (same < 0) {
                same = int(patterns.size());
                patterns.push_back(std::move(pat));
            }
            order.push_back(same);
        }
        if (int(patterns.size()) <= ymseq::kPatterns || tl.cut(attempt + 1) == ranges) break;
    }
    // Beyond kPatterns (256): the Song stops at the first range that would need one more.
    size_t kept = order.size();
    for (size_t i = 0; i < order.size(); ++i)
        if (order[i] >= ymseq::kPatterns) {
            kept = i;
            break;
        }
    if (kept < order.size()) {
        const int lost = tl.start.back() - tl.start[size_t(ranges[kept].first)];
        r.remarks.push_back("Beyond " + std::to_string(ymseq::kPatterns) + " patterns: " + seconds(double(lost) / t.tickHz()) + " left out.");
        order.resize(kept);
        patterns.resize(size_t(ymseq::kPatterns));
    }

    // ---- Song: one entry per range, repeats grouped; it restarts at the loop of the tune ----
    int loopPart = -1;
    if (tl.loopFrame > 0) {
        const int step = std::max(0, tl.stepOf(tl.loopFrame));
        loopPart = 0;
        for (size_t i = 0; i < ranges.size(); ++i)
            if (ranges[i].first <= step) loopPart = int(i);
        loopPart = std::clamp(loopPart, 0, int(order.size()) - 1);
        if (tl.start[size_t(ranges[size_t(loopPart)].first)] != tl.loopFrame)
            r.remarks.push_back("Loop moved to the start of its pattern.");
    }
    ymseq::Song song;
    int restartEntry = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        const bool restart = int(i) == loopPart;
        if (!song.entries.empty() && !restart && song.entries.back().pat == order[i] &&
            song.entries.back().rep < ymseq::kSongRepeatMax) {
            ++song.entries.back().rep;
            continue;
        }
        if (restart) restartEntry = song.size();
        song.entries.push_back({order[i], 1, 0, ymseq::SongKind::Pattern, 0, false});
    }
    if (restartEntry > 0) song.entries[size_t(restartEntry)].restart = true;

    // ---- Project ----
    for (size_t k = 0; k < patterns.size(); ++k) {
        state.seq.patterns[k] = std::move(patterns[k]);
        state.seq.used.set(k);
    }
    state.seq.song = std::move(song);
    r.mode = mode;
    for (int c = 0; c < voices; ++c)
        if (voiceTrack[size_t(c)] >= 0) {
            r.voiceTracks.push_back(voiceTrack[size_t(c)]);
            state.seq.tracks[size_t(voiceTrack[size_t(c)])].length = 0;
        }
    for (const int v : drumVoices)
        if (drumTrack[size_t(v)] >= 0) (pcmDma ? r.sampleTracks : r.drumTracks).push_back(drumTrack[size_t(v)]);
    std::sort(r.drumTracks.begin(), r.drumTracks.end());
    for (const int dt : r.drumTracks)
        for (const int v : drumVoices)
            if (drumTrack[size_t(v)] == dt) r.drumVoices.push_back(v);
    std::sort(r.sampleTracks.begin(), r.sampleTracks.end());
    int unrolledLoops = 0;
    // A sample of pcm as the engine loops it: whole (loopStart 0), or its attack and loop passes unrolled.
    auto pcmBytes = [&](const RegisterTune::Pcm& x, double minBytes, bool& loop) {
        loop = x.loopStart == 0 && !x.bytes.empty();
        if (x.loopStart <= 0 || x.loopStart >= int(x.bytes.size())) return x.bytes;
        ++unrolledLoops;
        return unrolledLoop(x.bytes, size_t(x.loopStart), minBytes);
    };
    // Digidrum slots: the samples of the tune (4-bit at the YM levels), each at the root note of its row (every
    // Digidrum track at the octave of the first).
    if (!r.drumTracks.empty()) {
        r.digidrums = true;
        if (!ymengine::studioMode(mode)) state.global.digidrumChannel = drumChannel;
        const int octave = state.seq.tracks[size_t(r.drumTracks.front())].octave;
        for (const int dt : r.drumTracks) {
            state.seq.tracks[size_t(dt)].length = 0;
            state.seq.tracks[size_t(dt)].octave = octave;
        }
        if (!pcm) {
            // A pad each for the first eight; the others, those that hits play, for the Digidrum instruments.
            for (size_t k = 0; k < digiSamples.size(); ++k) {
                if (digiSamples[k].empty() || (k >= size_t(ymengine::kDigidrumPads) && !inKit[k])) continue;
                DigidrumSlotState d;
                d.name = "Digi " + std::to_string(k + 1);
                d.play.rateHz = drumRate[k];
                const int pad = k < size_t(ymengine::kDigidrumPads) ? int(k) : rootPad[k];
                d.play.root = uint8_t(std::clamp((octave + 1) * 12 + pad, 0, 127));
                d.convert = DigiConvert::YmLevels;
                d.source = digiSamples[k];
                state.digidrums[k] = digidrumNibbles(d.source, d.convert);
                d.play.end = uint32_t(state.digidrums[k].size());
                state.digiSlots[k] = std::move(d);
                ++r.samples;
            }
            for (const int dt : r.drumTracks) state.tracks[size_t(dt)].patch.digiPads = ymengine::TrackPatch{}.digiPads;
        } else {
            // A slot per sample played, its loop kept; the pads of each track on its samples.
            for (size_t k = 0; k < nSamples; ++k) {
                if (slotOf[k] < 0) continue;
                const RegisterTune::Pcm& x = t.pcm[k];
                bool loop = false;
                const std::vector<int8_t> whole =
                    pcmBytes(x, double(kUnrollBytes) * drumStep[k], loop);
                std::vector<int8_t> src;
                const int step = drumStep[k];
                src.reserve(whole.size() / size_t(step) + 1);
                for (size_t i = 0; i < whole.size(); i += size_t(step)) {
                    const size_t n = std::min(whole.size() - i, size_t(step));
                    int sum = 0;
                    for (size_t q = 0; q < n; ++q) sum += whole[i + q];
                    src.push_back(int8_t(std::lround(double(sum) / double(n))));
                }
                const size_t slot = size_t(slotOf[k]);
                DigidrumSlotState d;
                d.name = x.name.empty() ? "Sample " + std::to_string(k + 1) : x.name.substr(0, 16);
                d.play.rateHz = drumRate[k];
                d.play.root = uint8_t(std::clamp((octave + 1) * 12 + rootPad[k], 0, 127));
                d.play.loop = loop;
                d.convert = DigiConvert::YmLevels;
                d.source = std::move(src);
                state.digidrums[slot] = digidrumNibbles(d.source, d.convert);
                d.play.end = uint32_t(state.digidrums[slot].size());
                state.digiSlots[slot] = std::move(d);
                ++r.samples;
            }
            for (const int v : drumVoices) {
                const int dt = drumTrack[size_t(v)];
                if (dt < 0) continue;
                auto& pads = state.tracks[size_t(dt)].patch.digiPads;
                pads = ymengine::TrackPatch{}.digiPads;
                for (int p = 0; p < ymengine::kDigidrumPads; ++p)
                    if (const int smp = padSample[size_t(v)][size_t(p)]; smp >= 0) pads[size_t(p)] = uint8_t(slotOf[size_t(smp)]);
            }
        }
    }
    // The DMA slots and their instruments.
    if (dmaKept > 0) {
        state.seq.tracks[size_t(dmaTrack)].length = 0;
        r.dmaTrack = dmaTrack;
        for (int k = 0; k < dmaKept; ++k) {
            const RegisterTune::DmaSound& d = t.dmaSounds[size_t(k)];
            state.dma.slots[size_t(k)] = {d.rate, d.stereo, 60, d.loop};
            state.dmaSamples[size_t(k)] = d.bytes;
            state.dmaNames[size_t(k)] = "DMA " + std::to_string(k + 1);
            Instrument& dst = state.instruments[size_t(dmaBase + k)];
            dst = Instrument{};
            dst.used = true;
            dst.name = "DMA " + std::to_string(k + 1);
            dst.patch.generator = ymengine::Generator::Dma;
            dst.patch.dmaSlot = int16_t(k);
        }
        r.dmaSlots = dmaKept;
        r.instruments = dmaBase + dmaKept;
    }
    // The samples on DMA tracks: each at the STE rate closest to the one it plays most, root C4, its loop kept;
    // an instrument each after the DMA sounds of an SNDH.
    if (pcmSlots > 0) {
        for (const int st : r.sampleTracks) state.seq.tracks[size_t(st)].length = 0;
        for (size_t k = 0; k < nSamples; ++k) {
            if (pcmSlot[k] < 0) continue;
            const RegisterTune::Pcm& x = t.pcm[k];
            int rate = 0;
            for (int q = 1; q < ymengine::kDmaRates; ++q)
                if (std::abs(ymengine::kDmaRateHz[size_t(q)] - sampleHz[k]) <
                    std::abs(ymengine::kDmaRateHz[size_t(rate)] - sampleHz[k]))
                    rate = q;
            const double hz = ymengine::kDmaRateHz[size_t(rate)];
            bool loop = false;
            const std::vector<int8_t> whole = pcmBytes(x, double(kUnrollBytes) * sampleHz[k] / hz, loop);
            const size_t slot = size_t(pcmSlot[k]);
            const std::string name = x.name.empty() ? "Sample " + std::to_string(k + 1) : x.name.substr(0, 16);
            state.dma.slots[slot] = {uint8_t(rate), false, 60, loop};
            state.dmaSamples[slot] = dmaResample(whole, false, sampleHz[k], hz);
            state.dmaNames[slot] = name;
            Instrument& dst = state.instruments[size_t(dmaBase) + slot];
            dst = Instrument{};
            dst.used = true;
            dst.name = name;
            dst.patch.generator = ymengine::Generator::Dma;
            dst.patch.dmaSlot = int16_t(slot);
        }
        r.dmaSlots = dmaKept + pcmSlots;
        r.pcmSlots = pcmSlots;
        r.instruments = dmaBase + dmaKept + pcmSlots;
    }
    // The Digidrum instruments of the samples beyond the pads: their pads on the samples' slots (an
    // unused pad on the first one).
    for (const std::vector<DigiKit>& kits : kitsOf)
        for (const DigiKit& k : kits) {
            Instrument& dst = state.instruments[size_t(k.ins)];
            dst = Instrument{};
            dst.used = true;
            dst.name = "Digi kit " + std::to_string(k.ins - digiInsBase + 1);
            dst.patch.generator = ymengine::Generator::Digidrum;
            for (size_t p = 0; p < k.sample.size(); ++p)
                dst.patch.digiPads[p] = uint8_t(slotOf[size_t(k.sample[p] >= 0 ? k.sample[p] : k.sample[0])]);
        }
    if (digiInsCount) r.instruments = digiInsBase + digiInsCount;
    r.ste = t.ste;
    // Every name kindName gives, FM included.
    static constexpr std::array<const char*, 7> kNames = {"Tone", "Noise", "Mix", "Env", "Buzz", "SID", "FM"};
    std::array<int, kNames.size()> kinds{};
    for (size_t k = 0; k < sounds.size(); ++k) {
        const std::string kind = kindName(sounds[k]);
        const size_t ki = size_t(std::find_if(kNames.begin(), kNames.end(), [&](const char* s) { return kind == s; }) -
                                 kNames.begin());
        state.instruments[k] = instrumentOf(sounds[k], kind + " " + std::to_string(++kinds[ki]));
        if (const int cv = sounds[k].chipVib; cv > 0 && size_t(cv) <= chipCycles.size()) {
            const ChipCycle& c = chipCycles[size_t(cv - 1)];
            ymengine::ChipVibrato& v = state.instruments[k].patch.chipVib;
            v.on = true;
            v.octave = c.octave;
            v.free = c.free;
            v.length = uint8_t(c.delta.size());
            std::copy(c.delta.begin(), c.delta.end(), v.delta.begin());
        }
    }
    int speed = std::clamp(tl.len(0), 1, speedMax);
    state.global.noteTable = noteTable;
    state.seq.pitchBank.clear();  // the bank is the tune's
    for (const PitchForm& f : pitchForms) state.seq.pitchBank.push_back(pitchSlotOf(f, int(state.seq.pitchBank.size()) + 1));
    r.pitchTables = int(pitchForms.size());
    r.volNotes = volNotes;
    state.global.volSubtract = tl.volSubtract;
    for (int t = 0; t < int(state.seq.tracks.size()); ++t) state.seq.tracks[size_t(t)].stepVol = state.tracks[size_t(t)].seq.stepVol = 0;
    state.global.timing = ymengine::SeqTiming::Ticks;
    // Frames played: the cadence of the tune's routine, its count as it is at the tick of the first step.
    state.global.framesPlayed = state.global.framesOf = state.global.framesPhase = 0;
    if (const RegisterCadence cad{t.framesPlayed, t.framesOf, t.framesStart}; cad.on() && cad.of <= ymengine::kFramesOfMax) {
        state.global.framesPlayed = uint8_t(cad.played);
        state.global.framesOf = uint8_t(cad.of);
        state.global.framesPhase = uint8_t(cadenceStartAt(cad, tl.start.front()));
        r.framesPlayed = cad.played;
        r.framesOf = cad.of;
    }
    state.global.grooveLength = 1;
    state.global.groove.fill(0);
    // A tune shorter than one cycle of the groove (Zombi's subsong 3, 96 frames on the grid of subsong 1, 128 frames
    // for 11 steps: Indus, 06/12/2026 22:54): the lengths of the cycle from the grid, so that its groove is
    // that of the other subsongs of the project.
    const bool shortTune = tl.steps() < tl.groove && int(tl.grooveLen.size()) == tl.groove;
    auto grooveLen = [&](int k) { return shortTune ? tl.grooveLen[size_t(k)] : tl.len(k); };
    if (tl.groove > 1 && (tl.steps() >= tl.groove || shortTune)) {
        // Fractional steps: the shortest as Speed, the groove adding the rest to each of the cycle.
        for (int k = 0; k < tl.groove; ++k) speed = std::min(speed, std::clamp(grooveLen(k), 1, speedMax));
        state.global.grooveLength = uint8_t(tl.groove);
        for (int k = 0; k < tl.groove; ++k)
            state.global.groove[size_t(k)] = uint8_t(std::clamp(grooveLen(k) - speed, 0, ymengine::kGrooveMax));
    }
    state.global.speed = uint8_t(speed);
    // The resolution and time signature of the tempo guess.
    if (tl.resolution >= 0 && tl.resolution < ymseq::kResolutionCount)
        state.global.resolution = uint8_t(tl.resolution);
    if (tl.sigNum > 0 && tl.sigDen > 0) {
        state.global.sigNum = uint8_t(tl.sigNum);
        state.global.sigDen = uint8_t(tl.sigDen);
    }
    r.patterns = int(std::min<size_t>(ymseq::kPatterns, size_t(*std::max_element(order.begin(), order.end()) + 1)));
    r.entries = state.seq.song.size();
    r.speed = speed;
    r.vblRate = vblMilli == vblHz * 1000 ? vblChoiceFor(vblHz) : kVblCustom;
    r.vblHz = vblHz;
    r.vblMilliHz = vblMilli;

    // ---- What the import does not render ----
    auto& n = r.remarks;
    if (vblHz != t.rate)  // beyond the range of the Custom VBL rate (1000 Hz)
        n.push_back("Replay rate " + std::to_string(t.rate) + " Hz played at " + std::to_string(vblHz) + " Hz.");
    if (t.effectFrames)
        n.push_back((t.timerDigis      ? "Timer effects that STYM2149 does not play (pulse width, buzzer FM, "
                                         "sync square) left out: "
                     : t.timerSids     ? "Timer effects other than SIDs (digidrums, sync buzzers) left out: "
                     : t.effects.empty() ? "Timer effects (SID, digidrums, sync buzzers) left out: "
                                         : "Timer effects that STYM2149 does not play (pulse width, buzzer FM, "
                                           "sync square) left out: ") +
                    count(int(t.effectFrames), "frame", "frames") + ".");
    if (drumLost) n.push_back("Digidrum hits beyond 64 tracks left out: " + std::to_string(drumLost) + ".");
    if (padLost)
        n.push_back("Samples beyond the 8 pads of their Digidrum track left out: " + std::to_string(padLost) + " hits.");
    if (pcmFar) n.push_back("Samples beyond the DMA slots and instruments left out: " + std::to_string(pcmFar) + " hits.");
    if (pcmLost) n.push_back("Samples started twice in a step (the first kept): " + std::to_string(pcmLost) + ".");
    if (unrolledLoops)
        n.push_back("Loops unrolled to 32 KB (the STE loops whole samples): " + std::to_string(unrolledLoops) + ".");
    if (drumFar) n.push_back("Digidrum hits beyond 3 octaves of their slot's rate: " + std::to_string(drumFar) + ".");
    if (drumShared) n.push_back("Digidrum hits replaced by a later one in their step: " + std::to_string(drumShared) + ".");
    if (counts.buzzSquare)
        n.push_back("Sync buzzers of more than 2 shapes whose square plays lower: " + std::to_string(counts.buzzSquare) +
                    ".");
    if (counts.buzzEp)
        n.push_back("Sync buzzers whose envelope period does not follow the note: " + std::to_string(counts.buzzEp) +
                    ".");
    if (t.digidrums) n.push_back("Digidrum hits left out: " + std::to_string(t.digidrums) + ".");
    if (t.dac) n.push_back("STE DAC sound left out.");
    if (dmaFar)
        n.push_back("DMA sounds beyond the " + std::to_string(int(ymengine::kInstruments)) +
                    " instruments left out: " + std::to_string(dmaFar) + ".");
    if (dmaLost) n.push_back("DMA sounds started twice in a step (the first kept): " + std::to_string(dmaLost) + ".");
    if (t.cutFrames) n.push_back("Beyond 10 minutes: " + seconds(double(t.cutFrames) / t.rate) + " left out.");
    if (counts.preroll) n.push_back("Notes before the first step left out: " + std::to_string(counts.preroll) + ".");
    if (!vibVoices.empty())
        n.push_back("Vibratos running on from note to note, played by LFO 1 (Retrig Off), channels: " + vibVoices + ".");
    if (counts.merged)
        n.push_back("Notes played with the closest of the " + std::to_string(kInstruments) +
                    " instruments: " + std::to_string(counts.merged) + ".");
    if (counts.clamped)
        n.push_back("Notes whose pitch goes beyond their table (96 semitones up or down): " +
                    std::to_string(counts.clamped) + ".");
    if (counts.outOfRange) n.push_back("Notes beyond B0-C9 brought within: " + std::to_string(counts.outOfRange) + ".");
    if (counts.epChanged)
        n.push_back("Notes whose envelope period changes beyond what their ENV and EPR rows play (96 semitones, then "
                    "127 periods, up or down): " +
                    std::to_string(counts.epChanged) + ".");
    if (counts.longer)
        n.push_back("Notes longer than their table (128 frames): " + std::to_string(counts.longer) + ".");
    if (counts.retrigLost)
        n.push_back("Envelope restarts left out (one per step): " + std::to_string(counts.retrigLost) + ".");
    out.import = std::move(r);
    return out;
}

// The free vibratos pay off where the tune has more sounds than instruments with them in its tables and no
// more than the instruments, or at most half as many, with LFO 1 playing them; elsewhere the tables keep them (they
// play them exactly, and a sound the vibrato splits by its depth and phase would merge into another all the same).
// Two playbacks that sound the same: each voice heard or not, and where heard its volume or envelope, mixer,
// tone and noise periods, envelope registers and timer effect.
bool samePlay(const std::vector<ymengine::RegisterFrame>& a, const std::vector<ymengine::RegisterFrame>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const auto& x = a[i].reg;
        const auto& y = b[i].reg;
        bool env = false;
        for (int c = 0; c < 3; ++c) {
            const bool tx = !(x[7] >> c & 1), ty = !(y[7] >> c & 1);
            const bool nx = !(x[7] >> (3 + c) & 1), ny = !(y[7] >> (3 + c) & 1);
            const int vx = x[size_t(8 + c)], vy = y[size_t(8 + c)];
            const auto& ex = a[i].fx[size_t(c)];
            const auto& ey = b[i].fx[size_t(c)];
            if ((vx & 31) == 0 && (vy & 31) == 0 && !ex.on && !ey.on) continue;  // silent in both
            if (vx != vy || tx != ty || nx != ny || ex.on != ey.on || (ex.on && !(ex == ey))) return false;
            const int px = x[size_t(2 * c)] | (x[size_t(2 * c + 1)] & 15) << 8;
            const int py = y[size_t(2 * c)] | (y[size_t(2 * c + 1)] & 15) << 8;
            if ((tx || ex.on) && px != py) return false;
            if (nx && (x[6] & 31) != (y[6] & 31)) return false;
            env = env || (vx & 16);
        }
        if (env && (x[11] != y[11] || x[12] != y[12] || (x[13] & 15) != (y[13] & 15) || a[i].r13 != b[i].r13))
            return false;
    }
    return true;
}

bool vibratoPays(const RegisterTune& t, const Chips& chips, const std::vector<Note>& notes, const Chips& flat,
                 const std::vector<Note>& flatNotes, const Timeline& tl, double a4, NonParamState& state,
                 const VoiceVibratos& vib) {
    if (std::none_of(vib.begin(), vib.end(), [](const FreeVibrato& v) { return v.on; })) return false;
    size_t with = 0, without = 0;
    convert(t, chips, notes, tl, a4, state, VoiceVibratos{}, &without);
    if (without <= size_t(kInstruments)) return false;
    convert(t, flat, flatNotes, tl, a4, state, vib, &with);
    return with <= std::max(size_t(kInstruments), without / 2);
}

}  // namespace

// Stage 7 from a grid: the frames of the steps from the grid (whole or fractional), a loop inside a step moved to the
// next step, the notes of chip 1 on that grid (stage 3 again, now with steps), the free vibratos taken out where
// they pay (stage 5), then convert. Only the first chip is read: a tune of several chips comes from a tracker and
// goes through the RegisterLayout overload.
RegisterImportResult importRegisters(const RegisterTune& t, const RegisterGrid& grid, NonParamState& state) {
    const MachineClock machine(t);
    const int S = std::clamp(grid.framesPerStep, 1, kGridMaxFrames);
    const int offset = std::clamp(grid.offset, -(S - 1), S - 1);
    // The frames where the steps start: offset + k S, or those of the fractional steps.
    RegisterGrid g = grid;
    g.framesPerStep = S;
    g.offset = offset;
    const bool frac = g.fractional();
    if (frac) {
        g.grooveSteps = std::min(g.grooveSteps, ymengine::kGrooveSteps);
        // The first step at or before the first frame.
        while (g.stepFrame(0) > 0) g.grooveStart -= g.grooveFrames;
        while (g.stepFrame(1) <= 0) g.grooveStart += g.grooveFrames;
    }
    std::vector<int> starts;
    for (int k = 0; starts.empty() || starts.back() < int(t.frames.size()); ++k) starts.push_back(g.stepFrame(k));
    // A loop within a step (Indus, 06/11/2026 13:29 and 13:53): the tune repeats from it, so the loop moves to
    // the start of the next step, the frames between them played again after the end.
    if (t.loopFrame > 0 && !std::binary_search(starts.begin(), starts.end(), t.loopFrame)) {
        const auto next = std::upper_bound(starts.begin(), starts.end(), t.loopFrame);
        const size_t from = size_t(t.loopFrame), d = next == starts.end() ? 0 : size_t(*next - t.loopFrame);
        if (d > 0 && from + d <= t.frames.size()) {
            RegisterTune u = t;
            u.frames.insert(u.frames.end(), t.frames.begin() + std::ptrdiff_t(from),
                            t.frames.begin() + std::ptrdiff_t(from + d));
            if (u.restart.size() >= from + d)
                u.restart.insert(u.restart.end(), t.restart.begin() + std::ptrdiff_t(from),
                                 t.restart.begin() + std::ptrdiff_t(from + d));
            u.restart.resize(u.frames.size());
            if (u.effects.size() >= from + d) {
                u.effects.resize(t.effects.size());
                u.effects.insert(u.effects.end(), t.effects.begin() + std::ptrdiff_t(from),
                                 t.effects.begin() + std::ptrdiff_t(from + d));
            }
            u.loopFrame = int(from + d);
            return importRegisters(u, grid, state);
        }
    }
    Chips chips{decode(t)};
    const std::vector<Frame>& fr = chips.front();
    Timeline tl;
    tl.start = starts;
    while (tl.start.size() > 2 && tl.start[tl.start.size() - 2] >= int(fr.size())) tl.start.pop_back();
    // A loop that is not a whole number of steps (Beyond the Ice Palace: 14 666 frames, 1 833 steps of 8 and 2
    // frames, Indus, 06/12/2026): the last step ends with the tune, shorter (Sxx), so that each pass lasts
    // the tune's own; a whole last step played 6 frames too many at each loop.
    if (t.loopFrame > 0 && !frac && tl.start.back() > int(fr.size()) && tl.start[tl.start.size() - 2] < int(fr.size())) {
        tl.start.back() = int(fr.size());
        tl.speeds = true;
    }
    tl.chunk = grid.stepsPerPattern;
    tl.loopFrame = t.loopFrame;
    tl.resolution = grid.resolution;
    tl.sigNum = grid.sigNum;
    tl.sigDen = grid.sigDen;
    tl.maxInstruments = grid.maxInstruments;
    tl.pitchBank = grid.pitchBank;
    tl.volSubtract = grid.volSubtract;
    if (frac) {
        // Patterns of whole groove cycles: it starts again with each one.
        tl.groove = g.grooveSteps;
        tl.chunk = std::max(tl.groove, tl.chunk / tl.groove * tl.groove);
        for (int k = 0; k < tl.groove; ++k) tl.grooveLen.push_back(g.stepFrame(k + 1) - g.stepFrame(k));
    }
    const Steps on = frac ? Steps{0, 0, &tl.start} : Steps{S, offset};
    // The notes; then again without the free vibratos, whose frames now hold their pitch, where that pays.
    std::vector<Note> notes = allNotes(fr, on);
    // A note held across the loop (Beyond the Ice Palace: voice A's note from frame 249 tied into the loop at 257,
    // Indus, 06/12/2026): the Song's end plays other frames before the loop, so the tie played on from another
    // note at each pass. The loop moves on to the first step whose held notes all start where the end repeats the
    // frames before the loop (`same`), the frames between played again after the end.
    if (t.loopFrame > 0 && !frac) {
        const int n = int(t.frames.size());
        auto equal = [&](int i, int j) {
            return t.frames[size_t(i)] == t.frames[size_t(j)] &&
                   (size_t(std::max(i, j)) >= t.restart.size() || t.restart[size_t(i)] == t.restart[size_t(j)]);
        };
        int same = t.loopFrame;  // the frames from `same` to the loop are those before the end
        while (same > 0 && n - (t.loopFrame - same) - 1 > t.loopFrame && equal(same - 1, n - (t.loopFrame - same) - 1))
            --same;
        auto crossed = [&](int f) {
            return std::any_of(notes.begin(), notes.end(),
                               [&](const Note& x) { return x.start < same && x.start < f && f < x.end; });
        };
        // At the new loop no note may cross at all (Indus, 11/12/2026 18:00, Platoon's subsong 1, its loop
        // moved from frame 32 to 128 while voice B's note from 120 went on to 136: its copy at the end, cut there,
        // became another sound, and the second pass lost the noise of its last 8 frames).
        auto crossedAny = [&](int f) {
            return std::any_of(notes.begin(), notes.end(), [&](const Note& x) { return x.start < f && f < x.end; });
        };
        // Where every step within half the period has one crossing, the first that no held note of before the end
        // crosses (alone).
        if (crossed(t.loopFrame)) {
            const int period = n - t.loopFrame;
            bool clean = false;
            for (const int f : tl.start)
                if (f > t.loopFrame && f - t.loopFrame < period / 2 && f < n && !crossedAny(f)) clean = true;
            for (const int f : tl.start) {
                if (f <= t.loopFrame) continue;
                if (f - t.loopFrame >= period / 2 || f >= n) break;
                if (clean ? crossedAny(f) : crossed(f)) continue;
                const size_t from = size_t(t.loopFrame), d = size_t(f - t.loopFrame);
                RegisterTune u = t;
                u.frames.insert(u.frames.end(), t.frames.begin() + std::ptrdiff_t(from),
                                t.frames.begin() + std::ptrdiff_t(from + d));
                u.restart.resize(t.frames.size());
                for (size_t i = from; i < from + d; ++i) u.restart.push_back(i < t.restart.size() ? t.restart[i] : 0);
                if (u.effects.size() >= from + d) {
                    u.effects.resize(t.frames.size());
                    u.effects.insert(u.effects.end(), t.effects.begin() + std::ptrdiff_t(from),
                                     t.effects.begin() + std::ptrdiff_t(from + d));
                }
                u.loopFrame = f;
                return importRegisters(u, grid, state);
            }
        }
    }
    // The free vibratos of notes found on steps `st` taken out where that pays, then convert.
    auto finish = [&](std::vector<Note> ns, Steps st, NonParamState& into) {
        Chips flat = chips;
        VibratoDepths marked;
        const Vibratos v = takeOutVibratos(flat.front(), ns, t.rate, tl.start.front(), marked);
        const VoiceVibratos vib(v.begin(), v.end());
        std::vector<Note> flatNotes = allNotes(flat.front(), st);
        markVibratoNotes(flatNotes, v, marked);
        if (vibratoPays(t, chips, ns, flat, flatNotes, tl, 0, into, vib))
            return convert(t, flat, std::move(flatNotes), tl, 0, into, vib);
        return convert(t, chips, std::move(ns), tl, 0, into, VoiceVibratos{});
    };
    if (!frac) return finish(std::move(notes), on, state);
    const NonParamState state0 = state;
    // On fractional steps, the notes within held sounds too where they take fewer instruments (Indus, 06/12/2026):
    // first those beyond a table, then also those at a legato pitch, each kept only where it takes fewer.
    // Whittaker's Starray and Zombi, 128 frames for 11 steps, whose legato phrases were one note per voice cut into
    // tables: 157 and 481 instruments, then 5 and 15. Not where the pitch jumps on nearly every step (Tao's
    // Magnetic: 312 instruments, 993 so). The legato notes of a tune that does not need them may play other periods
    // (Big Alec's Ambermoon, subsong 4): the fewer splits, the better.
    auto cost = [](const RegisterImportResult& r) {
        return r.import ? std::make_pair(r.import->instruments, r.import->soundsWanted) : std::make_pair(INT_MAX, 0);
    };
    RegisterImportResult best = finish(notes, on, state);
    // The frames that an import plays (its first chip): the split notes are kept only where they play the same as
    // the notes found before, so that the import stays exact (those of a SID may land on a period close by: Lotek
    // Style's Farewell Lil SSD, 423 for the tune's 425).
    auto play = [](const RegisterImportResult& r, const NonParamState& st) {
        std::optional<std::vector<ymengine::RegisterFrame>> out;
        if (!r.import) return out;
        ParamValues values = defaultValues();
        registerImportValues(*r.import, values);
        if (auto cap = captureSong(values, st, nullptr, 0)) out = std::move(cap->frames);
        return out;
    };
    std::optional<std::vector<ymengine::RegisterFrame>> before;
    bool played = false;
    for (int k = 1; k <= 2; ++k) {
        Steps st = on;
        st.legato = k;
        NonParamState other = state0;
        RegisterImportResult r = finish(allNotes(fr, st), st, other);
        if (!(cost(r) < cost(best))) continue;
        if (!played) {
            before = play(best, state);
            played = true;
        }
        const auto now = play(r, other);
        if (!before || !now || !samePlay(*before, *now)) continue;
        before = now;
        best = std::move(r);
        state = std::move(other);
    }
    return best;
}

// Stage 7 from the rows of a known song: the steps built from the rows' lengths (a row longer than kSpeedMax ticks
// split into several steps), the notes taken from the rows themselves instead of the frames, chip by chip, then
// the same vibrato choice and convert.
RegisterImportResult importRegisters(const RegisterTune& t, const RegisterLayout& layout, NonParamState& state) {
    const MachineClock machine(t);
    // The chips: 21 at most, whose 63 voices fit in the 64 tracks; 16 at most in Multi-PSG N.
    const int nChips = int(std::min<size_t>(1 + t.moreChips.size(), size_t(kRegisterImportMaxTracks / 3)));
    Chips chips;
    for (int k = 0; k < nChips; ++k) chips.push_back(decode(t, k));
    for (std::vector<Frame>& cf : chips) cf.resize(chips.front().size());
    const std::vector<Frame>& fr = chips.front();
    // The steps: a row longer than the longest speed (Sxx) becomes several steps of nearly equal ticks, the first
    // one holding the row; a part that then outgrows a pattern goes on in another one.
    Timeline tl;
    tl.start.assign(1, 0);
    std::vector<int> parts = layout.partSteps;
    int sum = 0;
    for (const int p : parts) sum += std::max(0, p);
    if (sum != int(layout.stepFrames.size())) parts.assign(1, int(layout.stepFrames.size()));
    int row = 0, loopStep = -1;
    for (const int p : parts) {
        int in = 0;  // steps of the current part
        for (int k = 0; k < p; ++k, ++row) {
            const int n = std::max(1, layout.stepFrames[size_t(row)]);
            const int pieces = (n + ymengine::kSpeedMax - 1) / ymengine::kSpeedMax;
            if (in > 0 && in + pieces > ymseq::kSteps) {
                tl.parts.push_back(in);
                in = 0;
            }
            if (row == layout.loopStep) loopStep = tl.steps();
            for (int q = 0; q < pieces; ++q) tl.start.push_back(tl.start.back() + n * (q + 1) / pieces - n * q / pieces);
            in += pieces;
        }
        if (in > 0) tl.parts.push_back(in);
    }
    if (tl.steps() == 0) tl.start.push_back(int(fr.size()));
    for (int k = 1; k < tl.steps() && !tl.speeds; ++k) tl.speeds = tl.len(k) != tl.len(0);
    tl.loopFrame = loopStep >= 0 ? tl.start[size_t(loopStep)] : -1;
    // Notes: from each row that starts one to the next row of its voice, ending where the voice falls silent before.
    std::vector<RegisterLayout::Row> rows = layout.rows;
    std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.voice != b.voice ? a.voice < b.voice : a.frame < b.frame;
    });
    const int n = int(fr.size());
    // Each chip on its own (its voices 0 to 2 on its frames): each note too long for a table goes on as a new one;
    // the same without the free vibratos, where that pays.
    Chips flat = chips;
    VoiceVibratos vib;
    std::vector<Note> split, flatSplit;
    for (int k = 0; k < nChips; ++k) {
        std::vector<Note> notes;
        for (size_t i = 0; i < rows.size(); ++i) {
            const RegisterLayout::Row& w = rows[i];
            if (w.note < 0 || w.voice / 3 != k || w.voice < 0 || w.frame < 0 || w.frame >= n) continue;
            const int c = w.voice % 3;
            int end = i + 1 < rows.size() && rows[i + 1].voice == w.voice ? std::min(n, rows[i + 1].frame) : n;
            while (end > w.frame && !audible(chips[size_t(k)][size_t(end - 1)], c)) --end;
            if (end <= w.frame) continue;
            Note x;
            x.voice = c;
            x.start = w.frame;
            x.end = end;
            x.known = w.note;
            notes.push_back(x);
        }
        VibratoDepths marked;
        const Vibratos v = takeOutVibratos(flat[size_t(k)], notes, t.rate, 0, marked);
        vib.insert(vib.end(), v.begin(), v.end());
        auto splitAll = [&](const std::vector<Frame>& f, std::vector<Note>& to, bool mark) {
            std::vector<Note> part;
            for (const Note& x : notes) {
                std::vector<Note> s = splitLong(f, {x}, x.voice, Steps{0, 0, &tl.start});
                part.insert(part.end(), s.begin(), s.end());
            }
            if (mark) markVibratoNotes(part, v, marked);
            for (Note& x : part) x.voice += 3 * k;
            to.insert(to.end(), part.begin(), part.end());
        };
        splitAll(chips[size_t(k)], split, false);
        splitAll(flat[size_t(k)], flatSplit, true);
    }
    if (vibratoPays(t, chips, split, flat, flatSplit, tl, layout.a4Hz, state, vib))
        return convert(t, flat, std::move(flatSplit), tl, layout.a4Hz, state, vib);
    return convert(t, chips, std::move(split), tl, layout.a4Hz, state, VoiceVibratos{});
}

// Both compare levels in decibels through the measured mixing table of the YM2149 (kMixTable: 32 levels, the odd
// index 2v + 1 being the 4-bit volume v of one channel alone).
int attenuatedVolume(int vol, double level) noexcept {
    vol = std::clamp(vol, 0, 15);
    if (level >= 1) return vol;
    if (level <= 0 || vol == 0) return 0;
    const auto& t = ymcore::tables::kMixTable;  // one channel alone, at the odd index of each 4-bit volume
    const double want = std::log(double(t[2 * vol + 1]) * level);
    int best = 1;
    double err = HUGE_VAL;
    for (int k = 1; k <= vol; ++k)
        if (const double e = std::fabs(std::log(double(t[2 * k + 1])) - want); e < err) {
            err = e;
            best = k;
        }
    return best;
}

int volForLevel(int level4) noexcept {
    level4 = std::clamp(level4, 0, 15);
    if (level4 == 0) return 0;
    const auto& t = ymcore::tables::kMixTable;
    const double want = std::log(double(t[2 * level4 + 1]) / double(t[31]));
    int best = 1;
    double err = HUGE_VAL;
    for (int v = 1; v <= 15; ++v)
        if (const double e = std::fabs(std::log(v / 15.0) - want); e < err) {
            err = e;
            best = v;
        }
    return best;
}

std::vector<int> registerImportVoiceTracks(const RegisterImport& r) {
    return r.voiceTracks.empty() ? std::vector<int>{0, 1, 2} : r.voiceTracks;
}

std::vector<int> registerImportDrumTracks(const RegisterImport& r) {
    if (!r.drumTracks.empty()) return r.drumTracks;
    return r.digidrums ? std::vector<int>{3} : std::vector<int>{};
}

namespace {

// Name of a voice mode, as the Voices menu has it.
std::string modeName(ymengine::VoiceMode m) { return voiceModeName(m); }

}  // namespace

// ------------------------------------------------------------------------------------- After the import (stage 8)
std::vector<std::string> registerImportMessage(const RegisterImport& r, const std::string& fileName, bool sndh) {
    std::vector<std::string> lines = {sndh ? "SNDH imported" : "YM imported", "", fileName};
    if (!r.title.empty()) lines.push_back(r.title);
    const std::vector<int> drums = registerImportDrumTracks(r);
    const int sndhSlots = r.dmaSlots - r.pcmSlots;
    lines.push_back(std::to_string(registerImportVoiceTracks(r).size() + drums.size() + r.sampleTracks.size() +
                                   (sndhSlots > 0)) +
                    " tracks, " + count(r.patterns, "pattern", "patterns") + ", " +
                    count(r.instruments, "instrument", "instruments") + ", " +
                    (r.pitchTables ? count(r.pitchTables, "pitch table", "pitch tables") + ", " : std::string()) +
                    count(r.entries, "Song entry", "Song entries") + ".");
    if (drums.size() == 1 && drums.front() == 3) {
        lines.push_back("Digidrum samples on track 4: " + std::to_string(r.samples) + ".");
    } else if (!drums.empty()) {
        std::string list;
        for (const int d : drums) list += (list.empty() ? "" : ", ") + std::to_string(d + 1);
        lines.push_back("Digidrum samples on tracks " + list + ": " + std::to_string(r.samples) + ".");
    }
    if (sndhSlots > 0) {
        lines.push_back(r.dmaTrack == 4 ? "STE DMA samples on track 5: " + std::to_string(sndhSlots) + "."
                                        : "STE DMA samples on track " + std::to_string(r.dmaTrack + 1) + ": " +
                                              std::to_string(sndhSlots) + ".");
    }
    if (r.sampleTracks.size() == 1) {
        lines.push_back("STE DMA samples on track " + std::to_string(r.sampleTracks.front() + 1) + ": " +
                        std::to_string(r.pcmSlots) + ".");
    } else if (!r.sampleTracks.empty()) {
        std::string list;
        for (const int d : r.sampleTracks) list += (list.empty() ? "" : ", ") + std::to_string(d + 1);
        lines.push_back("STE DMA samples on tracks " + list + ": " + std::to_string(r.pcmSlots) + ".");
    }
    char a4[16];
    std::snprintf(a4, sizeof a4, "%.1f", double(r.a4Hz));
    for (char* p = a4; *p; ++p)  // a point whatever the locale of the host
        if (*p == ',') *p = '.';
    lines.push_back("Ticks: speed " + std::to_string(r.speed) + " at " + vblHzText(r.vblMilliHz / 1000.0) + " Hz, " +
                    modeName(r.mode) + ", A4 " + a4 + " Hz.");
    if (r.framesOf > 0)
        lines.push_back("Frames played: " + std::to_string(r.framesPlayed) + " of " + std::to_string(r.framesOf) +
                        " VBL frames, as the tune's replay routine plays them.");
    if (r.volNotes > 0)
        lines.push_back("Step volume Subtracted: " + count(r.volNotes, "note plays", "notes play") +
                        " a louder sound with VOL, which takes steps off its volume.");
    if (!r.remarks.empty()) {
        lines.emplace_back("");
        lines.emplace_back("Not as in the tune:");
        for (const std::string& n : r.remarks) lines.push_back("• " + n);
    }
    return lines;
}

void registerImportValues(const RegisterImport& r, ParamValues& values) {
    auto set = [&values](int idx, float v) { values[size_t(idx)] = clampToSpec(paramSpec(idx), v); };
    const float mode = float(int(r.mode));
    if (values[size_t(paramIndex(Global::VoiceMode))] != mode) {
        set(paramIndex(Global::VoiceMode), mode);
        set(paramIndex(Global::Mpe), 0.0f);
    }
    // An SNDH of the STE (Indus, 06/11/2026 13:26): the STE machine, its DMA sound on its track (track 5 in
    // Authentic 3ch).
    if (r.ste) set(paramIndex(Global::Computer), 1.0f);
    // Several chips without DMA sound: all ST, so that the tracks of the chips are where the import put them, four
    // each (an STE takes twelve).
    else if (ymengine::chipsOf(r.mode) > 1) set(paramIndex(Global::Computer), 0.0f);
    // The other machines: ST, on machine 1's clock and chain, flat, as the tune was played.
    for (int k = 1; k < ymengine::kMaxChips; ++k) {
        set(paramIndex(machineParam(k, MachineField::Computer)), 0.0f);
        set(paramIndex(machineParam(k, MachineField::Clock)), values[size_t(paramIndex(Global::ChipClock))]);
        set(paramIndex(machineParam(k, MachineField::Chain)), values[size_t(paramIndex(Global::OutputChain))]);
        set(paramIndex(machineParam(k, MachineField::Bass)), 0.0f);
        set(paramIndex(machineParam(k, MachineField::Treble)), 0.0f);
    }
    // Its Microwire bass and treble: the STE machine and its output chain, which plays them.
    if (r.steTone) {
        set(paramIndex(Global::Computer), 1.0f);
        set(paramIndex(Global::OutputChain), float(int(ymcore::BoardChain::STE)));
        set(paramIndex(Global::SteBass), 0.0f);  // Play starts flat, as the tune's commands expect
        set(paramIndex(Global::SteTreble), 0.0f);
    }
    // The clock of each machine, that of its Computer: Atari ST or Atari STE.
    for (int k = 0; k < ymengine::kMaxChips; ++k) clockFollowsComputer(values, k);
    const std::vector<int> voices = registerImportVoiceTracks(r), drums = registerImportDrumTracks(r);
    auto has = [](const std::vector<int>& v, int t) { return std::find(v.begin(), v.end(), t) != v.end(); };
    for (int t = 0; t < kTracks; ++t) {
        const bool drum = has(drums, t), voice = has(voices, t);
        const bool dma = (t == r.dmaTrack && r.dmaSlots > r.pcmSlots) || has(r.sampleTracks, t);
        set(paramIndex(t, Track::On), drum || voice || dma ? 1.0f : 0.0f);
        if (dma) {
            set(paramIndex(t, Track::Level), 100.0f);
            if (ymengine::studioMode(r.mode)) set(paramIndex(t, Track::Generator), float(int(ymengine::Generator::Dma)));
        }
        if (!drum && !voice) continue;
        set(paramIndex(t, Track::Generator), float(int(drum ? ymengine::Generator::Digidrum : ymengine::Generator::Chip)));
        set(paramIndex(t, Track::Level), 100.0f);
    }
    set(paramIndex(Global::VblRate), float(r.vblRate));
    if (r.vblRate == kVblCustom) set(paramIndex(Global::VblHz), float(r.vblMilliHz / 1000.0));
    set(paramIndex(Global::A4Hz), r.a4Hz);
    if (r.tempo > 0) set(paramIndex(Global::FreeTempo), r.tempo);
    // The gates and levels of the voice tracks (a Replay BIN): each track its own gate.
    if (!r.gates.empty()) set(paramIndex(Global::GateAll), 0.0f);
    for (size_t k = 0; k < voices.size(); ++k) {
        if (k < r.gates.size()) set(paramIndex(voices[k], Track::Gate), float(r.gates[k]));
        if (k < r.levels.size()) set(paramIndex(voices[k], Track::Level), r.levels[k]);
    }
    // The DMA tracks of a Replay BIN: Sample Mix as the module plays them (Off for the one DMA track of the
    // STE), then their gate and level.
    if (!r.dmaTracks.empty()) set(paramIndex(Global::SampleMix), float(r.sampleMix));
    for (const RegisterImport::SampleTrack& d : r.dmaTracks) {
        set(paramIndex(d.track, Track::Gate), float(d.gate));
        set(paramIndex(d.track, Track::Level), d.level);
    }
}

bool appendRegisterImport(NonParamState& into, RegisterImport& total, const NonParamState& part,
                          const RegisterImport& p, const std::string& songName, const NonParamState& base,
                          std::string* why) {
    auto refuse = [why](const char* text) {
        if (why) *why = text;
        return false;
    };
    const int patBase = total.patterns, insBase = total.instruments;
    if (patBase + p.patterns > ymseq::kPatterns || into.seq.songCount() >= ymseq::kSongsMax)
        return refuse("no pattern or Song left");
    // What the project holds once for all its Songs (review of 13/11/2026): the same, or the subsong would play at
    // another rate or on other tracks.
    if (p.mode != total.mode || registerImportVoiceTracks(p) != registerImportVoiceTracks(total))
        return refuse("other voices");
    if (p.vblMilliHz != total.vblMilliHz || p.vblRate != total.vblRate || p.tempo != total.tempo ||
        part.global.timing != into.global.timing || part.global.speed != into.global.speed ||
        part.global.grooveLength != into.global.grooveLength || part.global.groove != into.global.groove)
        return refuse("another replay rate or speed");
    if (part.global.framesPlayed != into.global.framesPlayed || part.global.framesOf != into.global.framesOf ||
        part.global.framesStart() != into.global.framesStart())
        return refuse("other frames played");
    if (part.global.resolution != into.global.resolution || part.global.sigNum != into.global.sigNum ||
        part.global.sigDen != into.global.sigDen)
        return refuse("another resolution or time signature");
    // (the periods and their clock; Settings > Note table stays the project's)
    if (part.global.noteTable.period != into.global.noteTable.period ||
        part.global.noteTable.clockHz != into.global.noteTable.clockHz)
        return refuse("another table of notes");
    if (p.dmaSlots && total.dmaSlots && (p.dmaTrack != total.dmaTrack || p.sampleTracks != total.sampleTracks ||
                                         (p.dmaSlots > p.pcmSlots) != (total.dmaSlots > total.pcmSlots)))
        return refuse("another DMA track");
    const std::vector<int> drumsAt = registerImportDrumTracks(p);
    if (p.digidrums && total.digidrums &&
        (drumsAt != registerImportDrumTracks(total) || part.global.digidrumChannel != into.global.digidrumChannel))
        return refuse("other digidrum tracks");
    if (p.digidrums && !total.digidrums)  // tracks the first import plays its voices on
        for (const int t : drumsAt)
            for (const int v : registerImportVoiceTracks(total))
                if (t == v) return refuse("other digidrum tracks");
    for (const int t : drumsAt)
        if (total.digidrums && part.seq.tracks[size_t(t)].octave != into.seq.tracks[size_t(t)].octave)
            return refuse("other digidrum tracks");

    // DMA slots after those taken.
    const int dmaBase = total.dmaSlots;
    if (dmaBase + p.dmaSlots > ymengine::kDmaSlotsMax) return refuse("no DMA slot left");
    // Digidrum slots: those the part wrote, each on a slot of `into` holding the same sample, or a free one (as the
    // project was), its own number first.
    constexpr int kDigi = ymengine::kDigidrumSlotsMax;
    std::array<int, kDigi> digiMap;
    for (int k = 0; k < kDigi; ++k) digiMap[size_t(k)] = k;
    std::array<bool, kDigi> taken{};
    for (int k = 0; k < kDigi; ++k)
        taken[size_t(k)] = !(into.digiSlots[size_t(k)] == base.digiSlots[size_t(k)] &&
                             into.digidrums[size_t(k)] == base.digidrums[size_t(k)]);
    std::vector<std::pair<int, int>> digiCopy;  // part slot, into slot
    for (int k = 0; k < kDigi; ++k) {
        if (part.digiSlots[size_t(k)] == base.digiSlots[size_t(k)] && part.digidrums[size_t(k)] == base.digidrums[size_t(k)])
            continue;  // not written by the part
        int at = -1;
        for (int j = 0; j < kDigi && at < 0; ++j)
            if (taken[size_t(j)] && into.digiSlots[size_t(j)] == part.digiSlots[size_t(k)] &&
                into.digidrums[size_t(j)] == part.digidrums[size_t(k)])
                at = j;
        if (at < 0) {
            if (!taken[size_t(k)]) at = k;
            for (int j = 0; j < kDigi && at < 0; ++j)
                if (!taken[size_t(j)]) at = j;
            if (at < 0) return refuse("no Digidrum slot left");
            taken[size_t(at)] = true;
            digiCopy.emplace_back(k, at);
        }
        digiMap[size_t(k)] = at;
    }
    auto mapPads = [&](std::array<uint8_t, ymengine::kDigidrumPads> pads) {
        for (uint8_t& q : pads)
            if (q < kDigi) q = uint8_t(digiMap[q]);
        return pads;
    };
    // A Digidrum track already playing other pads in the first import: its notes on an instrument of their own.
    std::vector<std::pair<int, std::array<uint8_t, ymengine::kDigidrumPads>>> kits;  // track, pads
    if (p.digidrums && total.digidrums)
        for (const int t : drumsAt) {
            const auto pads = mapPads(part.tracks[size_t(t)].patch.digiPads);
            if (pads != into.tracks[size_t(t)].patch.digiPads) kits.emplace_back(t, pads);
        }
    // The part's instruments: each on an instrument of `into` that is the same but for its name, or after them
    // (Indus, 06/12/2026 03:27, Archipelagos's 13 subsongs made over 1 500 instruments, its subsongs 5, 6 and
    // 8 the same tune with their 234 each). A chained instrument (link) is the same only with the same chain; a link
    // names its instrument where it is now (they named those of the first subsong before).
    std::vector<int> insMap(size_t(p.instruments), -1);  // the part's instrument k: into's (0-based)
    std::vector<Instrument> added;                       // the instruments put after insBase, in order
    {
        std::vector<Instrument> cand(size_t(p.instruments));
        for (int k = 0; k < p.instruments; ++k) {
            Instrument ins = part.instruments[size_t(k)];
            if (ins.patch.generator == ymengine::Generator::Dma && ins.patch.dmaSlot >= 0)
                ins.patch.dmaSlot = int16_t(ins.patch.dmaSlot + dmaBase);
            if (ins.patch.generator == ymengine::Generator::Digidrum) ins.patch.digiPads = mapPads(ins.patch.digiPads);
            cand[size_t(k)] = std::move(ins);
        }
        auto linkOf = [&](int k) { return int(cand[size_t(k)].patch.link) - 1; };  // the part's, -1 none
        auto ready = [&](int k) {
            const int l = linkOf(k);
            return l < 0 || l >= p.instruments || insMap[size_t(l)] >= 0;
        };
        auto place = [&](int k) {
            Instrument ins = cand[size_t(k)];
            const int l = linkOf(k);
            if (l >= 0 && l < p.instruments) ins.patch.link = uint16_t(insMap[size_t(l)] + 1);
            auto sameBut = [&](const Instrument& o) {
                if (!o.used) return false;
                Instrument a = ins;
                a.name = o.name;
                return a == o;
            };
            for (int j = 0; j < insBase; ++j)
                if (sameBut(into.instruments[size_t(j)])) return void(insMap[size_t(k)] = j);
            for (size_t j = 0; j < added.size(); ++j)
                if (sameBut(added[j])) return void(insMap[size_t(k)] = insBase + int(j));
            insMap[size_t(k)] = insBase + int(added.size());
            added.push_back(std::move(ins));
        };
        // Those whose chain is placed first, until none is left (a chain that loops: put after, as it is).
        for (bool more = true; more;) {
            more = false;
            for (int k = 0; k < p.instruments; ++k)
                if (insMap[size_t(k)] < 0 && ready(k)) place(k), more = true;
        }
        std::vector<int> looped;
        for (int k = 0; k < p.instruments; ++k)
            if (insMap[size_t(k)] < 0) {
                insMap[size_t(k)] = insBase + int(added.size());
                added.push_back(cand[size_t(k)]);
                looped.push_back(k);
            }
        for (const int k : looped)
            if (const int l = linkOf(k); l >= 0 && l < p.instruments)
                added[size_t(insMap[size_t(k)] - insBase)].patch.link = uint16_t(insMap[size_t(l)] + 1);
    }
    const int newIns = int(added.size());
    if (insBase + newIns + int(kits.size()) > ymengine::kInstruments) return refuse("no instrument left");
    // Pitch tables: those of the part, each on a table of `into` equal to it, or after them.
    std::vector<uint8_t> tabMap(part.seq.pitchBank.size() + 1, 0);
    std::vector<ymseq::PitchSlot> tabAdd;
    for (size_t k = 0; k < part.seq.pitchBank.size(); ++k) {
        const ymseq::PitchSlot& want = part.seq.pitchBank[k];
        const auto same = [&want](const ymseq::PitchSlot& q) { return q.table == want.table; };
        size_t at = size_t(std::find_if(into.seq.pitchBank.begin(), into.seq.pitchBank.end(), same) - into.seq.pitchBank.begin());
        if (at == into.seq.pitchBank.size()) {
            const size_t q = size_t(std::find_if(tabAdd.begin(), tabAdd.end(), same) - tabAdd.begin());
            at += q;
            if (at >= size_t(ymengine::kPitchTables)) return refuse("no pitch table left");
            if (q == tabAdd.size()) {
                tabAdd.push_back(want);
                // "Pitch 3" of the part is not table 3 of the project.
                if (want.name == "Pitch " + std::to_string(k + 1)) tabAdd.back().name = "Pitch " + std::to_string(at + 1);
            }
        }
        tabMap[k + 1] = uint8_t(at + 1);
    }

    // Nothing refused from here on.
    for (const auto& [k, at] : digiCopy) {
        into.digiSlots[size_t(at)] = part.digiSlots[size_t(k)];
        into.digidrums[size_t(at)] = part.digidrums[size_t(k)];
    }
    for (int k = 0; k < p.dmaSlots; ++k) {
        into.dma.slots[size_t(dmaBase + k)] = part.dma.slots[size_t(k)];
        into.dmaSamples[size_t(dmaBase + k)] = part.dmaSamples[size_t(k)];
        into.dmaNames[size_t(dmaBase + k)] = part.dmaNames[size_t(k)];
    }
    into.seq.pitchBank.insert(into.seq.pitchBank.end(), tabAdd.begin(), tabAdd.end());
    total.pitchTables = int(into.seq.pitchBank.size());
    total.volNotes += p.volNotes;  // (every subsong imported Subtracted)
    for (int k = 0; k < p.patterns; ++k) {
        ymseq::Pattern pat = part.seq.patterns[size_t(k)];
        for (int t = 0; t < ymseq::kTracks; ++t) {  // its Mxx name the tables where they are now
            if (!pat.lanes[size_t(t)]) continue;
            for (int st = 0; st < ymseq::kSteps; ++st) {
                const int from = ymengine::seqCmdParam(pat.lane(t).cmdAt(ymengine::SeqCmd::Mod, st)) - 1;
                if (from < 1 || size_t(from) >= tabMap.size() || tabMap[size_t(from)] == from) continue;
                pat.edit(t).setCmd(st, ymengine::seqCmd(ymengine::SeqCmd::Mod, tabMap[size_t(from)] + 1));
            }
        }
        for (int t = 0; t < ymseq::kTracks; ++t) {
            int kit = 0;  // 1-based instrument of this track's pads
            for (size_t q = 0; q < kits.size(); ++q)
                if (kits[q].first == t) kit = insBase + newIns + int(q) + 1;
            bool any = false;
            const ymseq::Lane& l = pat.lane(t);
            for (int st = 0; st < ymseq::kSteps && !any; ++st)
                any = l.get(ymseq::Row::Ins, st) != 0 || (kit && l.get(ymseq::Row::Pat, st) >= 0);
            if (!any) continue;
            ymseq::Lane& e = pat.edit(t);
            for (int st = 0; st < ymseq::kSteps; ++st)
                if (const int v = e.get(ymseq::Row::Ins, st))
                    e.set(ymseq::Row::Ins, st, v <= p.instruments ? insMap[size_t(v - 1)] + 1 : v + insBase);
                else if (kit && e.get(ymseq::Row::Pat, st) >= 0) e.set(ymseq::Row::Ins, st, kit);
        }
        into.seq.patterns[size_t(patBase + k)] = std::move(pat);
        into.seq.used.set(size_t(patBase + k));
    }
    for (int k = 0; k < newIns; ++k) into.instruments[size_t(insBase + k)] = std::move(added[size_t(k)]);
    for (size_t q = 0; q < kits.size(); ++q) {
        Instrument& dst = into.instruments[size_t(insBase + newIns) + q];
        dst = Instrument{};
        dst.used = true;
        dst.name = songName.substr(0, 10) + " drums";
        dst.patch.generator = ymengine::Generator::Digidrum;
        dst.patch.digiPads = kits[q].second;
    }
    // The tracks a first import without them leaves free: those of the part's digidrums and DMA sound.
    if (p.digidrums && !total.digidrums) {
        total.digidrums = true;
        total.drumTracks = p.drumTracks;
        total.drumVoices = p.drumVoices;
        into.global.digidrumChannel = part.global.digidrumChannel;
        for (const int t : drumsAt) {
            into.seq.tracks[size_t(t)].length = part.seq.tracks[size_t(t)].length;
            into.seq.tracks[size_t(t)].octave = part.seq.tracks[size_t(t)].octave;
            into.tracks[size_t(t)].patch.digiPads = mapPads(part.tracks[size_t(t)].patch.digiPads);
        }
    }
    if (p.dmaSlots && !total.dmaSlots) {
        total.dmaTrack = p.dmaTrack;
        total.sampleTracks = p.sampleTracks;
        for (const int t : p.sampleTracks) into.seq.tracks[size_t(t)].length = part.seq.tracks[size_t(t)].length;
        if (p.dmaSlots > p.pcmSlots)
            into.seq.tracks[size_t(p.dmaTrack)].length = part.seq.tracks[size_t(p.dmaTrack)].length;
    }
    total.dmaSlots += p.dmaSlots;
    total.pcmSlots += p.pcmSlots;
    total.samples += p.samples;
    total.ste = total.ste || p.ste;
    total.steTone = total.steTone || p.steTone;
    ymseq::Song song = part.seq.song;
    for (ymseq::SongEntry& e : song.entries)
        if (e.kind == ymseq::SongKind::Pattern) e.pat += patBase;
    song.name = songName;
    // The first import stays the current Song.
    const int at = into.seq.songIndex;
    into.seq.addSong(std::move(song));
    into.seq.selectSong(at);
    total.patterns += p.patterns;
    total.instruments += newIns + int(kits.size());
    total.entries += p.entries;
    total.notes += p.notes;
    ++total.songs;
    return true;
}

}  // namespace stym::plugin
