// STYM2149 — ymengine: sequencer patterns as the engine plays them
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A pattern track (SeqLane) has the per-step rows of the prototype (LANEKEYS); ymseq::Lane derives from it for
// editing. The engine receives an immutable snapshot (SeqData): the tracks in it are shared with the editing
// model (copy on write), so publishing a snapshot only copies pointers. The audio thread only reads the
// snapshot; its owner keeps it alive as long as the engine has not replaced it.
//
// Notes are stored as in the prototype (relative note and octave code): the engine computes the absolute note
// at playback with the octave of the track (chanPayload), and the note of the drums from the track octave and the row.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "ymengine/Params.h"

namespace stym::ymengine {

inline constexpr int kSeqSteps = 256;       // steps of a pattern at most (NSTEP of the prototype)
inline constexpr int kSeqPatterns = 256;    // 32 banks × 8
inline constexpr int kSeqChordVoices = 7;   // chord voices 2 to 8 (2 to 6 before)
inline constexpr int kSeqResolutions = 9;   // entries of kStepsPerBeat (GlobalParams::resolution)

// Resolutions of the prototype (RESOS): steps per quarter note. 1/4, 1/8, 1/16, 1/32, then the triplets 1/4T,
// 1/8T, 1/16T; 1/64 and 1/32T added after them so that the saved indices keep their meaning.
inline constexpr std::array<double, kSeqResolutions> kStepsPerBeat = {1, 2, 4, 8, 1.5, 3, 6, 16, 12};
// Half MIDI clock pulses (48 per quarter note) per step: twice the whole pulses of the prototype's seven
// resolutions, three for 1/64, a pulse and a half, four for 1/32T, two pulses.
inline constexpr std::array<int, kSeqResolutions> kHalfPulsesPerStep = {48, 24, 12, 6, 32, 16, 8, 3, 4};

// Effect commands of the step (CMD row), one of each kind at most: letter × 256 + parameter xx.
//   Xyz arpeggio of the step (retired); Sxx ticks per row (Ticks cadence);
//   Rxx retrigger of the envelope (R13) at tick xx of the row; Zxx demo sync, silent, written by the SNDH export;
//   Txx tempo in BPM from this row on, $20 to $FF (BPM cadence, internal clock); Vxx vibrato of the track from
//   this row on, V00 off, V01 to VFF on, until the next Vxx or Play.
// The effects of the tenth DAW test (item 130), each a register write per replay tick that a real chip plays:
//   Axy volume slide, Pxy pitch slide (retired), Bxy envelope period slide (buzzer), Nxy noise period slide:
//   x up, y down, the speed being x - y per tick, from this row on until the next command of the same kind (a speed
//   of 0, A00 for instance, stops it); each new note starts from its own value. Dxx delays the notes of the row to
//   tick xx, Cxx cuts them at tick xx (only that row; a tick beyond the row is ignored). Exx sets the envelope shape
//   R13 (8 to 15) of the track from this row on; Oxx starts the DMA samples of the row xx × 256 frames in; Fxx detunes
//   the track by xx - 100 cents (0 to 200) from this row on. Play starts without any of them.
// The switches of the twelfth DAW test (items 142 to 144), as Vxx: Lxx the LFO of the track (L00 off, L01 on), Mxx its
//   modulation table, Jxx its arpeggiator, from this row on until the next one of the kind or Play. Play starts with
//   the LFO and the table of the tracks, and without the arpeggiator (the ARP row of the prototype armed it step by
//   step).
// 03/12/2026 (Indus): Mxx beyond 01 chooses a pitch table of the project's bank (M02: table 1, up to MFF:
//   table 254, SeqData::pitchTables) for the notes attacked from its row on: its ARP, PER and FIX rows in place of
//   those of the note's sound. M01 comes back to the sound's own rows, M00 still holds every table.
// 24/10/2026: Gxx glides the volume of the step from its VOL to the next step's, frame after frame (G01; set from the
//   VOL row); Kxx and Qxx give the Bxy and Nxy of their step a slide curve (xx: a SlideCurve, from the step to
//   the next command of the kind; 32-channel mode).
// 03/11/2026 (Indus, 20:28-20:33): Ixx sets the Insert of the track (xx %, 0 to 100: how much of it goes
//   through its effects) and Wxx its Send (to the send bus of the Master), from this row on until the next one of the
//   kind; each pattern starts with those of the track (Mixer), and so does Play (FX and SND rows; 16 to 64 channels).
// 03/11/2026 (Indus, 20:36-20:41): Yxx, beside the Ixx of a step, gives it effects of its own, slot xx of
//   SeqData::stepFx in place of the TRACK FX of the track; Uxx, beside a Wxx, slot xx of SeqData::stepMaster in place
//   of the MASTER FX settings, for every track. Both from that step on, until the next Ixx (Wxx) of the track.
// 07/11/2026 (Indus, 05:48): Hxx sets the ST channel of the Digidrum track of the track's chip, H00 A, H01 B,
//   H02 C, from this row on until the next Hxx or Play (3-channel modes; a sample with a channel of its own keeps it).
inline constexpr int kDigiChannelCmdMax = 2;
// 07/11/2026 (Indus, 06:26): bxx and txx set the bass and the treble of the STE chain (LMC1992) from this row
//   on, until the next one, Play or a new setting: xx 0 to 12 is the data of the Microwire command, 2·xx − 12 dB
//   (6 flat). No capital letter was left: lower-case b and t. The last track that plays one wins, like Sxx.
inline constexpr int kSteToneCmdMax = 12;
inline constexpr int steToneCmdDb(int xx) noexcept { return 2 * (xx < 0 ? 0 : xx > kSteToneCmdMax ? kSteToneCmdMax : xx) - 12; }
inline constexpr int steToneCmdOf(int db) noexcept { return ((db < -12 ? -12 : db > 12 ? 12 : db) / 2 * 2 + 12) / 2; }
// 11/11/2026 (Indus, 13:05): gxx, lxx, rxx and mxx send the other commands of the LMC1992 (datasheet; Hatari,
//   dmaSnd.c), as the STE plays them on its YM and its DMA sound together, from this row on until the next one or
//   Play, for the machine of the track's chip (3-channel modes, Output chain STE, Computer STE): gxx the master volume,
//   xx 0 to 40, 2·xx − 80 dB (40: 0 dB); lxx and rxx the left and right volumes, xx 0 to 20, 2·xx − 40 dB (20: 0 dB);
//   mxx the mix, xx 0 to 3, 1 the YM with the DMA sound (the TOS setting), any other value the DMA sound alone (the
//   −12 dB of the datasheet has no effect on the hardware: Steem, Hatari).
// 12/11/2026 (Indus, 01:22): sxx moves the SID depth of the track's notes (the SDP row of their table)
//   by xx - 15 (0 to 30: -15 to +15), and dxx detunes the Timer B of their Sync Buzzer by xx - 100
//   cents (0 to 200) beside the instrument's own detune, from this row on until the next one of the kind or Play. No
//   capital letter was left: lower-case s (SID) and d (detune).
inline constexpr int kSidDepthCmdCenter = 15, kSidDepthCmdMax = 30;
inline constexpr int kTimerBCmdCenter = 100, kTimerBCmdMax = 200;
inline constexpr int kLmcMasterMax = 40, kLmcSideMax = 20, kLmcMixMax = 3, kLmcMixYm = 1;
inline constexpr int lmcMasterDb(int xx) noexcept { return 2 * (xx < 0 ? 0 : xx > kLmcMasterMax ? kLmcMasterMax : xx) - 80; }
inline constexpr int lmcSideDb(int xx) noexcept { return 2 * (xx < 0 ? 0 : xx > kLmcSideMax ? kLmcSideMax : xx) - 40; }
inline double lmcGain(int db) noexcept { return std::pow(10.0, db / 20.0); }  // dB to linear amplitude
// Kinds of command; the value is the high byte of a stored command (seqCmd) and its index in kSeqCmdLetters. New
// kinds go at the end only: saved projects store these numbers.
enum class SeqCmd : uint8_t {
    None, Arp, Speed, Retrig, Sync, Tempo, Vibrato,
    VolSlide, PitchSlide, Delay, Cut, EnvSlide, NoiseSlide, Shape, Offset, Fine,
    Lfo, Mod, Arpeggiator, VolGlide, EnvCurve, NoiseCurve, Insert, Send, FxSet, MasterSet, DigiChannel,
    SteBass, SteTreble, LmcMaster, LmcLeft, LmcRight, LmcMix, SidDepth, TimerBDetune, Strum, VolMode
};
inline constexpr int kSeqCmds = 37;  // number of SeqCmd values, None included
// Letter shown for each SeqCmd, in enum order ('-' for None; lower case for the late kinds, 'u' for Strum).
inline constexpr std::array<char, kSeqCmds> kSeqCmdLetters = {'-', 'X', 'S', 'R', 'Z', 'T', 'V', 'A', 'P',
                                                              'D', 'C', 'B', 'N', 'E', 'O', 'F', 'L', 'M',
                                                              'J', 'G', 'K', 'Q', 'I', 'W', 'Y', 'U', 'H',
                                                              'b', 't', 'g', 'l', 'r', 'm',
                                                              's', 'd', 'u', 'v'};
// Polymetry 2 (Indus, 16/11/2026 08:16-08:18): a step of a track at division `div` (an index of
// kStepsPerBeat, -1: the Song's) lasts p / q steps of the Song at resolution `res`, the fraction reduced; false when
// they are the same. The steps per beat doubled are whole (2, 4, 8, 16, 3, 6, 12, 32, 24).
inline bool seqDivision(int res, int div, int& p, int& q) noexcept {
    p = q = 1;
    if (div < 0 || div >= kSeqResolutions || res < 0 || res >= kSeqResolutions || div == res) return false;
    int a = int(kStepsPerBeat[size_t(res)] * 2 + 0.5), b = int(kStepsPerBeat[size_t(div)] * 2 + 0.5);
    for (int x = a, y = b; y;) {  // gcd
        const int t = x % y;
        x = y;
        y = t;
        if (!y) a /= x, b /= x;
    }
    p = a;
    q = b;
    return p != q;
}
// The steps of such a track in `steps` steps of the Song (rounded up, 1 to 256).
inline int seqDivisionSteps(int steps, int p, int q) noexcept {
    const long n = (long(steps) * q + p - 1) / p;
    return int(n < 1 ? 1 : n > kSeqSteps ? kSeqSteps : n);
}
// The lane step such a track plays at Song step `abs` (+ `frac` of a step), `patStep` steps into its pattern: its own
// step k (it starts at k x p / q steps of the Song), modulo its own length `own`, otherwise counted from the first of its
// steps in the pattern and kept below `len`.
inline int seqDivisionRow(int64_t abs, double frac, int patStep, int own, int len, int p, int q) noexcept {
    const auto floorDiv = [](int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
    const int64_t k = floorDiv(int64_t((double(abs) + frac) * q + 1e-9), p);
    if (own > 0) return int(((k % own) + own) % own);
    const int64_t kPat = -floorDiv(-(abs - patStep) * q, p);
    const int64_t r = k - kPat;
    return int(r < 0 ? 0 : r >= len ? len - 1 : r);
}
inline constexpr int kTempoCmdMin = 0x20;  // Txx below: no effect (speeds in the Fxx of trackers)
// Packing of a stored command: kind in the high byte, parameter xx (0 to 255) in the low byte; 0 means no command.
// seqCmdKind gives None for an unknown kind (a value from a newer or damaged file).
inline constexpr uint16_t seqCmd(SeqCmd k, int xx) noexcept { return uint16_t(int(k) << 8 | (xx & 0xff)); }
inline constexpr SeqCmd seqCmdKind(uint16_t c) noexcept { return (c >> 8) < kSeqCmds ? SeqCmd(c >> 8) : SeqCmd::None; }
inline constexpr int seqCmdParam(uint16_t c) noexcept { return c & 0xff; }
inline constexpr int kSeqCmdMax = (kSeqCmds - 1) << 8 | 0xff;  // largest valid packed command
// Slides: speed x - y of a command xy, and the unit of one step of speed per replay tick.
inline constexpr int slideSpeed(uint16_t c) noexcept { return (seqCmdParam(c) >> 4) - (seqCmdParam(c) & 15); }
inline constexpr double kVolSlideUnit = 0.25;          // 4-bit volume steps (A01: 15 steps in 60 ticks)
inline constexpr double kPitchSlideUnit = 1.0 / 16;    // semitones, as the linear slides of XM
inline constexpr double kNoiseSlideUnit = 0.25;        // noise period R6 (up: shorter period, higher noise)
inline constexpr int kShapeCmdMin = 8, kShapeCmdMax = 15;  // Exx: the shapes of the Shape R13 menu
inline constexpr int kOffsetCmdFrames = 256;           // Oxx: frames of the DMA sample per unit, as XM's 9xx
inline constexpr int kFineCmdCenter = 100, kFineCmdMax = 200;  // Fxx: xx - 100 cents
inline constexpr int kMixCmdMax = 100;                         // Ixx and Wxx: xx %
// uxx (Indus, 12/11/2026 18:53): the chord voices of the step one after the other, xx - 15 ticks apart, from
// the lowest up (above 15) or from the highest down (below 15); 15: together. The root keeps its time.
inline constexpr int kStrumCmdCenter = 15, kStrumCmdMax = 30;
// vxx (Indus, 04/12/2026 10:26-11:37): the step volume of the track from this row on, until the next one or
// the start of the pattern's next pass (its own Step volume again): 00 Scaled, 01 Subtracted; 3-channel modes, not
// the drum and DMA tracks.
inline constexpr int kVolModeScaled = 0, kVolModeSubtracted = 1, kVolModeCmdMax = 1;
inline constexpr int kStepFxSlots = 255;                       // Yxx and Uxx: slots 1 to 255
// Kinds of command a step can hold together, one row each (Arp to Arpeggiator; tenth DAW test, items 122 and 130;
// twelfth, items 142 to 144).
inline constexpr int kSeqCmdKinds = kSeqCmds - 1;
// Eleventh DAW test, items 131 and 135: Xyz and Pxy are retired (the ARP and SLD rows of the Step
// Sequencer play arpeggios and glides); their rows stay empty and a value read for them is dropped.
inline constexpr bool seqCmdRetired(SeqCmd k) noexcept { return k == SeqCmd::Arp || k == SeqCmd::PitchSlide; }
// Items 132, 133 and 138 to 140: Vxx, Txx, Exx, Dxx and Cxx have rows of their own in
// the Piano Roll (VIB, BPM, ENV, DLY, CUT); twelfth DAW test, items 142 to 146, 152 and 153: Lxx (LFO), Mxx
// (MOD), Jxx (ARP), Rxx (ENV with Exx), Oxx (SMP) and Fxx (TUN) too; 29/10/2026, Sxx (TIK). The other kinds
// share the CMD row and its Commands box. Txx has left the tracks for the BPM row of the pattern (item 150,
// SeqPattern::bpm).
inline constexpr bool seqCmdOwnRow(SeqCmd k) noexcept {
    switch (k) {
    case SeqCmd::Speed:
    case SeqCmd::Vibrato:
    case SeqCmd::Tempo:
    case SeqCmd::Shape:
    case SeqCmd::Retrig:
    case SeqCmd::Delay:
    case SeqCmd::Cut:
    case SeqCmd::Offset:
    case SeqCmd::Fine:
    case SeqCmd::Lfo:
    case SeqCmd::Mod:
    case SeqCmd::Arpeggiator:
    case SeqCmd::Insert:  // the FX and SND rows, with the effects of their cells
    case SeqCmd::Send:
    case SeqCmd::FxSet:
    case SeqCmd::MasterSet:
    case SeqCmd::VolGlide: return true;  // the VOL row
    default: return false;
    }
}
// Curves of the Buzzer and Noise slides: part of the Commands box, with the slide of their step, not a row of
// the box of their own.
inline constexpr bool seqCmdCurve(SeqCmd k) noexcept { return k == SeqCmd::EnvCurve || k == SeqCmd::NoiseCurve; }
inline constexpr SeqCmd seqSlideCurve(SeqCmd slide) noexcept {
    return slide == SeqCmd::EnvSlide     ? SeqCmd::EnvCurve
           : slide == SeqCmd::NoiseSlide ? SeqCmd::NoiseCurve
                                         : SeqCmd::None;
}
// The kind is edited in the CMD row's Commands box: neither retired nor on a row of its own.
inline constexpr bool seqCmdInBox(SeqCmd k) noexcept {
    return k != SeqCmd::None && !seqCmdRetired(k) && !seqCmdOwnRow(k);
}
// SRC row (mix): 0 the track's, 1 Tone, 2 Noise, 3 Tone+Noise; from kSeqMixEnv the same plus the envelope as volume
// (4 Env to 7 Tone+Noise+Env); 8 Off: no square, no noise, the volume mode of the note, which only a SID Voice
// plays (the volume wave of its timer), like Off of the track's Source (Indus, 03/11/2026 20:45).
inline constexpr int kSeqMixEnv = 4, kSeqMixOff = 8, kSeqMixMax = 8;
// Tone (bit 0) and noise (bit 1) of an SRC value, and whether it puts the volume on the envelope.
inline constexpr int seqMixBits(int m) noexcept { return m == kSeqMixOff ? 0 : m >= kSeqMixEnv ? m - kSeqMixEnv : m; }
inline constexpr bool seqMixEnv(int m) noexcept { return m >= kSeqMixEnv && m < kSeqMixOff; }
// GEN row (fx): 0 the generator of the note (track or instrument), then Chip Voice, SID Voice, Sync Buzzer, Chipdrum,
// FM Voice (values of Generator).
// kSeqFxGen maps a GEN value to int(Generator), -1 meaning "keep the note's own generator".
inline constexpr std::array<int, 6> kSeqFxGen = {-1, 0, 1, 3, 4, 6};
inline constexpr int kSeqFxMax = int(kSeqFxGen.size()) - 1, kSeqFxFm = 5;  // largest GEN value; the FM Voice's

// One track of a pattern: its rows, one value per step. ymseq/Pattern.h lists each row with its name on screen and
// its range (tie HLD, slide SLD, afl ARP, mix SRC, fx GEN, gat GAT, pnr PAN, rtg RTG, cnd CND, slc CRV...). slt (SLT)
// is kept as the prototype writes it, but playback ignores it.
struct SeqLane {
    std::array<int16_t, kSeqSteps> pat;      // relative note (0-12) or drum row (0-7); -1: nothing
    std::array<int8_t, kSeqSteps> oct{};     // octave code (0 = octave of the track, -1 = octave 0); OCT of the drums
    std::array<uint8_t, kSeqSteps> tie{}, slide{}, afl{}, vol, mix{}, slt{}, cut{}, fx{}, gat{}, pnr{}, rtg{}, cnd{},
        slc{};
    std::array<int8_t, kSeqSteps> ton{};     // TON of the drums, semitones
    std::array<uint16_t, kSeqSteps> ins{};   // INS: 0 = sound of the track, 1-4096 = instrument
    // CMD: one row per kind of command, cmd[k - 1][s] = seqCmd(k, xx) when step s has the
    // command of kind k, 0 otherwise.
    std::array<std::array<uint16_t, kSeqSteps>, kSeqCmdKinds> cmd{};
    std::array<std::array<int16_t, kSeqSteps>, kSeqChordVoices> vpat;  // voices 2 to 8
    std::array<std::array<int8_t, kSeqSteps>, kSeqChordVoices> voct{};
    std::array<std::array<uint16_t, kSeqSteps>, kSeqChordVoices> vdur{};  // duration in steps (0: one step)

    SeqLane() noexcept {
        pat.fill(-1);
        vol.fill(15);
        for (auto& v : vpat) v.fill(-1);
    }
    bool operator==(const SeqLane&) const = default;

    // Command of kind k at step s (0: none).
    uint16_t cmdAt(SeqCmd k, int s) const noexcept {
        return k == SeqCmd::None ? 0 : cmd[size_t(int(k) - 1)][size_t(s)];
    }
    // Writes command c in the row of its kind (a command of kind None or of a retired kind writes nothing).
    void setCmd(int s, uint16_t c) noexcept {
        if (const SeqCmd k = seqCmdKind(c); k != SeqCmd::None && !seqCmdRetired(k))
            cmd[size_t(int(k) - 1)][size_t(s)] = c;
    }
    void clearCmd(SeqCmd k, int s) noexcept {
        if (k != SeqCmd::None) cmd[size_t(int(k) - 1)][size_t(s)] = 0;
    }
    // Step s holds at least one command (the retired kinds are never counted).
    bool hasCmd(int s) const noexcept {
        for (int k = 1; k <= kSeqCmdKinds; ++k)
            if (!seqCmdRetired(SeqCmd(k)) && cmd[size_t(k - 1)][size_t(s)]) return true;
        return false;
    }
};

// VOL of a step (Indus, 03/12/2026, 11:12 and 11:19, Paris: « Un volume (autre que F/15) positionné sur une
// note devrait l'être par défaut sur tous les autres pas jusque la note ou le note off suivant »; « Dans le tracker,
// je ne pense pas qu'il soit nécessaire de recopier le volume sur chaque pas. Le volume suivant est implicite »).
// A step with a note plays at its VOL, 15 (F) by default. A step that holds a note (TIE, SLD) and whose VOL is left
// at 15 sets nothing: the note keeps the level in force, its own or the last one set on a held step since. A VOL
// below 15 on a held step sets the level from there on; kSeqVolFull is an F set on a held step, which a plain 15
// could not tell from « nothing set ». Readers take seqVol() of the row's value.
inline constexpr uint8_t kSeqVolFull = 16;
inline int seqVol(uint8_t v) noexcept { return v < 15 ? v : 15; }
// The VOL a MIDI velocity records (1-15), so that the note plays back as it sounded live, where the velocity scales
// the level (velocity / 127, the 4-bit volume the nearest in decibels): Scaled, VOL / 15 the same share; Subtracted,
// the VOL whose steps taken off a full volume give that level (bug review 04/12/2026).
int velocityVol(int velocity, bool subtracted) noexcept;
// Step s holds a note: its root or a chord voice.
inline bool seqNoteAt(const SeqLane& l, int s) noexcept {
    if (l.pat[size_t(s)] >= 0) return true;
    for (const auto& vp : l.vpat)
        if (vp[size_t(s)] >= 0) return true;
    return false;
}
// Step s sets a level: it holds a note, or its VOL is not the 15 of a step where nothing is set.
inline bool seqVolSet(const SeqLane& l, int s) noexcept { return l.vol[size_t(s)] != 15 || seqNoteAt(l, s); }
// Step s holds the note of a step before it (TIE or SLD on it and on the step before; step 0: of the pattern
// played before).
inline bool seqHeldAt(const SeqLane& l, int s) noexcept {
    const size_t S = size_t(s);
    return !seqNoteAt(l, s) && (l.tie[S] || l.slide[S]) && (s == 0 || l.tie[S - 1] || l.slide[S - 1]);
}
// The level in force at step s, 0 to 15: the step's own when it sets one, else that of the note held there.
// `incoming`: the level a note held over from the pattern played before comes with.
inline int seqVolAt(const SeqLane& l, int s, int incoming = 15) noexcept {
    for (int k = s; k >= 0; --k) {
        if (seqVolSet(l, k)) return seqVol(l.vol[size_t(k)]);
        if (!seqHeldAt(l, k)) return 15;  // nothing sounds there
    }
    return incoming;
}
// VOL v (0 to 15) set on step s by hand: an F on a held step is kSeqVolFull, so that it shows and plays as set.
inline void seqSetVol(SeqLane& l, int s, int v) noexcept {
    v = v < 0 ? 0 : v > 15 ? 15 : v;
    l.vol[size_t(s)] = v == 15 && seqHeldAt(l, s) ? kSeqVolFull : uint8_t(v);
}
// A lane whose held steps each carry the level they play (a tracker's volume column, the fields of the replay
// routine) rewritten as what they set: 15 where the level in force goes on, kSeqVolFull where it comes back to F.
// A note held over from the pattern before has no level known here: its first step keeps its own.
inline void seqVolsFromLevels(SeqLane& l, int len) noexcept {
    int now = -1;
    for (int s = 0; s < len && s < kSeqSteps; ++s) {
        const int v = seqVol(l.vol[size_t(s)]);
        if (seqHeldAt(l, s)) l.vol[size_t(s)] = v == now ? 15 : v == 15 ? kSeqVolFull : uint8_t(v);
        now = v;
    }
}

// Pattern: its length and its tracks, shared with the editing model and never modified once published.
struct SeqPattern {
    int steps = 16;                                              // 1 to 256
    std::array<std::shared_ptr<const SeqLane>, kTracks> lanes;   // nullptr: empty track
    // BPM row (twelfth DAW test, item 150): tempo in BPM from this step of the pattern on, as a Txx that every track
    // shares; 0: none, kTempoCmdMin to 255 otherwise.
    std::array<uint8_t, kSeqSteps> bpm{};
    // Session view: after followAfter loops of a clip of this pattern (0: never), its track goes on with
    // the clip followAction names (SeqFollow).
    uint8_t followAfter = 0;
    uint8_t followAction = 0;  // a SeqFollow value
};

// Follow action of a clip of the Session view: the next or previous pattern holding notes on its track, the
// first one, one at random, one at random but itself, or a stop.
enum class SeqFollow : uint8_t { Next, Previous, First, Random, Other, Stop };
inline constexpr int kSeqFollows = 6;
// When a clip launched in the Session view starts: at the next loop of the pattern played, bar, beat, or at
// the next step.
enum class SeqLaunchQuant : uint8_t { Pattern, Bar, Beat, Step };
inline constexpr int kSeqLaunchQuants = 4;

// Kind of a Song entry: pattern; silence (Rest) or release of the sequencer notes followed by a silence
// (NoteOff), of arg steps; jump (Loop) that replays the arg entries before it, repeats times, without playing
// itself. The entries it replays stop at the previous jump: jumps do not nest.
enum class SeqSongKind : uint8_t { Pattern, Rest, NoteOff, Loop };

// Song entry: pattern, repeats, own tempo (0: tempo of the song).
struct SeqSongEntry {
    uint8_t pattern = 0;   // index in SeqData::patterns (Pattern entries only)
    uint16_t repeats = 1;  // times the entry plays; Loop: times it jumps back
    uint16_t bpm = 0;      // 0: the Song's tempo
    SeqSongKind kind = SeqSongKind::Pattern;
    uint16_t arg = 0;      // Rest and NoteOff: length in steps; Loop: entries replayed
    int8_t transpose = 0;  // semitones added to the melodic tracks' notes while the entry plays
    // Per-track variation: track, then the pattern whose lane it plays in this entry (-1: silent).
    std::vector<std::pair<uint8_t, int16_t>> tracks{};
    // A track's volume in this entry: track, then % of its VOL row (each VOL value times % / 100, rounded).
    std::vector<std::pair<uint8_t, uint8_t>> volume{};
    // Ticks timing: ticks per row from the start of the entry and of each of its repeats (1 to kSpeedMax), as
    // an Sxx on its first row; 0: the speed goes on.
    uint8_t speed = 0;
};

// Pattern played by a Rest or NoteOff entry: kSeqRestPattern + length in steps, no track.
inline constexpr int kSeqRestPattern = 0x1000;

// Snapshot of the sequencer given to the engine (Engine::setSequence): the patterns and the Song.
struct SeqData {
    std::vector<SeqPattern> patterns = std::vector<SeqPattern>(size_t(kSeqPatterns));  // on the heap
    std::vector<SeqSongEntry> song;  // the Song, played in order while GlobalParams::songMode is on
    uint16_t songRestart = 0;  // entry where the Song resumes at its end, looping
    // Loop region of the Sequencer window: after entry cycleTo, the Song goes back to cycleFrom while Loop is
    // on (internal clock and MIDI clock; the host keeps its own loop). -1: none.
    int cycleFrom = -1, cycleTo = -1;
    // Effects of the FX and SND cells: slot n of Yxx (Uxx) is entry n - 1; a slot beyond them: none.
    std::vector<TrackFx> stepFx;
    std::vector<FxParams> stepMaster;
    // The bank of pitch tables: Mxx beyond 01 chooses entry xx - 2 for the notes attacked on its track from
    // its row until the next Mxx of the pattern; an entry that is empty or beyond them plays as M01.
    std::vector<PitchTable> pitchTables;
    // Session view: when a launched clip starts, and whether it takes over the position of the clip it
    // replaces (legato) instead of starting from its step 0.
    SeqLaunchQuant sessionQuant = SeqLaunchQuant::Pattern;
    bool sessionLegato = false;
    // Program Change n launches the scene of pattern n (its row on every track) instead of choosing an instrument.
    bool sessionProgram = false;
};

// Octave played for an octave code (octOf of the prototype).
inline int seqOctave(int code, int trackOctave) noexcept { return code == -1 ? 0 : (code ? code : trackOctave); }

// Empty track (tracks absent from a pattern).
const SeqLane& emptySeqLane() noexcept;

}  // namespace stym::ymengine
