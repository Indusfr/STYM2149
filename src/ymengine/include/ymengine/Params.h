// STYM2149 — ymengine: engine settings (tracks, arpeggio, global settings)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Fields, ranges and defaults of the prototype (mkCh, GLOB and the worklet), in the units of the plugin:
// the envelope period is that of the chip (EP of the prototype × 32), durations are in milliseconds.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "ymcore/ChipRenderer.h"

namespace stym::ymengine {

inline constexpr int kTracks = 64;  // 16, then 32, in earlier versions
// Range of the chip for the notes of a melodic track (PLAY_LO and MAP_HI of the prototype): B0 to C9. Below B0 the
// 12-bit tone period saturates. A key played live out of it sounds on the drum tracks only.
inline constexpr int kPlayLow = 23, kPlayHigh = 120;
// Drum pads: pads 0 to 7 play the Chipdrum sounds, 8 to 15 the Digidrum samples, each at the note of the
// on-screen pads, kPadNote + its sound (C3 to G3, as the drum rows of the sequencer at octave 3).
inline constexpr int kDrumPads = 16, kPadNote = 48;
// Steps of the Modulation table of a sound (ornament): 128 (Indus, 08/11/2026 03:04), 64 before.
inline constexpr int kOrnamentSteps = 128;
// Semitones of a step of the Modulation table, up or down: eight octaves (Indus, 10/11/2026 05:11), four
// now, one before (the jumps of the SNDH tunes went beyond them).
inline constexpr int kOrnamentSemis = 96;
// Amplitudes of the Modulation grid: ±12, ±24 ... ±96 semitones, chosen in its menu.
inline constexpr int kOrnamentRangeStep = 12;
inline constexpr int kArpSteps = 16;          // steps of the arpeggio table (Table mode)
inline constexpr int kSlideTablePoints = 32;  // points of the Custom slide curve (CURVE_N of the prototype)
// User Digidrum samples (255 again, the project showing 127 by default; 127 earlier, 255 earlier,
// eight until then), and the drum rows of a track that play them: each row, or pad, plays the Digidrum chosen for it
// (TrackPatch::digiPads).
inline constexpr int kDigidrumSlotsMax = 255;
inline constexpr int kDigidrumPads = 8;  // Digidrum rows (pads) of a drum track
// Digidrum: rate of a slot at its root note (7 800 Hz: drumRate of the prototype), range of
// STYM2149 (Y34 shows 8 000 and 11 025 Hz).
inline constexpr double kDigidrumRate = 7800;
inline constexpr double kDigidrumRateMin = 2000, kDigidrumRateMax = 20000;  // Hz, range of DigidrumSlot::rateHz
// The ST trackers' replay (GlobalParams::ymMix): its rate in Hz, 16384 by default as WizzCat's Replay ST
// (Delta Force, 1991: MFP timer A, 6144, 8192, 12288 or 16384 Hz), and its main volume, MVOL of that replay ($60
// recommended there; lower, louder and more distorted).
inline constexpr uint32_t kYmMixHzDefault = 16384, kYmMixHzMin = 2000, kYmMixHzMax = 50066;
inline constexpr uint16_t kYmMixVolumeDefault = 0x60;
// The volume tables that mix can play through (Indus, 05/11/2026 12:51-12:56): STYM2149's own, computed from
// the chip's measured mix, or those of ST routines: WizzCat's Replay ST (Delta Force, 1991), Terence's
// soundtrack routine (PRISM, 1991), DNT Crew's STREPLAY and Hextracker's ST Replay mode (Paulo Simoes, 2013); see
// ymTableVolumes. With each, the replay of its routine where the source gives it: the main volume (as MVOL above;
// Terence's routine adds the four channels' 0 to 63 levels, each one at full volume moving the level by 32, a main
// volume of 256) and the rate (his timer A: 2457600 / 4 / 39 Hz); the others take WizzCat's.
enum class YmTable : uint8_t { Computed, WizzCat, Terence, Dnt, Hextracker };
inline constexpr int kYmTableCount = 5;
// Replay settings of a table's routine, indexed by YmTable in kYmReplays: main volume (MVOL) and replay rate in Hz.
struct YmReplay {
    uint16_t volume;
    uint32_t hz;
};
inline constexpr std::array<YmReplay, kYmTableCount> kYmReplays = {
    {{kYmMixVolumeDefault, kYmMixHzDefault},
     {kYmMixVolumeDefault, kYmMixHzDefault},
     {256, 15754},
     {kYmMixVolumeDefault, kYmMixHzDefault},
     {kYmMixVolumeDefault, kYmMixHzDefault}}};
inline constexpr double kDigidrumCentsMax = 100;  // fine tune of a slot, ± cents
// Instruments of the project, 1 to 4096 (Indus 10/11/2026 05:35: 56 SNDH subsongs want more than 1024 sounds;
// 1024; 255, 127 and 32 in earlier versions):
// Program Change 1 to 127 reaches the first 127; the project shows 127 slots by default (NonParamState::slotCounts).
inline constexpr int kInstruments = 4096;

// Part of a sample of n values (or frames) that a slot plays, from start to end (end excluded): its Start and End,
// End 0 or past a shorter sample meaning its end, a Start not before that end meaning its beginning.
struct SampleSpan {
    uint32_t start = 0, end = 0;
    uint32_t size() const noexcept { return end - start; }
};
// The part played of n values for a slot's Start and End, by the rules above.
inline SampleSpan sampleSpan(uint32_t start, uint32_t end, uint32_t n) noexcept {
    const uint32_t e = end > 0 && end <= n ? end : n;
    return {start < e ? start : 0, e};
}
// The same part once the n values are reversed (Reverse tool): Start and End mirrored; the whole sample stays
// the whole sample (Start 0, End 0).
inline void mirrorSpan(uint32_t& start, uint32_t& end, uint32_t n) noexcept {
    const SampleSpan p = sampleSpan(start, end, n);
    if (p.start == 0 && p.end == n) return;
    start = n - p.end;
    end = n - p.start;
}
// Sustain loop of a part: Loop start and Loop end, 0 meaning the part's Start and End, kept inside the part
// with at least one value.
inline SampleSpan loopSpan(const SampleSpan& part, uint32_t loopStart, uint32_t loopEnd) noexcept {
    if (part.size() == 0) return part;
    uint32_t s = loopStart ? loopStart : part.start, e = loopEnd ? loopEnd : part.end;
    s = s < part.start ? part.start : (s >= part.end ? part.end - 1 : s);
    e = e > part.end ? part.end : (e <= s ? s + 1 : e);
    return {s, e};
}

// Playback of a Digidrum slot: rate at the root note, fine tune, the part played (Start to
// End, sampleSpan) and its sustain loop (Start to End replayed while the note is held; on release, the part plays on
// to End). The defaults play like the prototype: 7 800 Hz for C4, the whole sample, without loop.
inline constexpr uint8_t kDigidrumChannelTrack = 3;  // DigidrumSlot::channel: the chip's Digidrum track decides
struct DigidrumSlot {
    double rateHz = kDigidrumRate;  // Hz, kDigidrumRateMin to kDigidrumRateMax
    uint8_t root = 60;              // MIDI note played at rateHz (C4)
    double cents = 0;  // -100 to 100
    bool loop = false;
    uint32_t start = 0, end = 0;  // values; end 0: to the end of the sample
    // Sustain loop inside the part: 0 for its Start and End, as before.
    uint32_t loopStart = 0, loopEnd = 0;
    // Value of silence, a source byte 0 once converted (8 for Linear): the editor's preview centres on its level, so
    // that it starts and ends without a click. Set from the conversion when the slot goes to the engine.
    uint8_t rest = 8;
    // ST channel the sample takes in the 3-channel modes (Indus, 07/11/2026 05:53): 0 to 2 for A to C, 3
    // (kDigidrumChannelTrack) that of the Digidrum track of the chip.
    uint8_t channel = 3;
    bool operator==(const DigidrumSlot&) const = default;
};

// Voice modes (STYM2149_SPEC.md §3.5). The values are those of the Voice Mode parameter: 32 ch came after the first
// three, 48 ch and 64 ch after it. Authentic N chips (Indus, 08/11/2026 12:41): the
// Dual chip 2x3ch became Multi-PSG 2, and values 6 to 19 play 3 to 16 chips (authenticMode, chipsOf).
inline constexpr int kMaxChips = 16;
enum class VoiceMode : uint8_t {
    Studio16,      // 16 tracks with independent virtual channels, stereo (32-channel mode of the prototype)
    Authentic3,    // one chip: three channels and the Digidrum track, noise and envelope shared, mono
    MultiPsg2,     // two chips of three channels (the former Dual chip 2x3ch)
    Studio32,      // 32 tracks, as Studio16 otherwise
    Studio48,      // 48 tracks
    Studio64,      // 64 tracks
    // 6 to 19: Multi-PSG 3 to 16
};
inline constexpr int kVoiceModeCount = 6 + kMaxChips - 2;  // the six named modes, then Multi-PSG 3 to kMaxChips
// The studio modes, 16, 32, 48 and 64 ch: one virtual channel per track, stereo, no chip of its own.
inline constexpr bool studioMode(VoiceMode m) noexcept {
    return m == VoiceMode::Studio16 || m == VoiceMode::Studio32 || m == VoiceMode::Studio48 ||
           m == VoiceMode::Studio64;
}
// Tracks of a studio mode.
inline constexpr int studioTracks(VoiceMode m) noexcept {
    return m == VoiceMode::Studio64 ? 64 : m == VoiceMode::Studio48 ? 48 : m == VoiceMode::Studio32 ? 32 : 16;
}
// Chips of an Authentic mode, 1 to 16; 0 in the studio modes.
inline constexpr int chipsOf(VoiceMode m) noexcept {
    const int v = int(m);
    return v == 1 ? 1 : v == 2 ? 2 : v >= 6 && v < kVoiceModeCount ? v - 3 : 0;
}
// Channel C for the Digidrum track of every chip.
inline constexpr std::array<uint8_t, kMaxChips> defaultDigidrumChannels() noexcept {
    std::array<uint8_t, kMaxChips> a{};
    for (auto& c : a) c = 2;
    return a;
}
// STE machines (Indus, 08/11/2026 13:39): an STE is a YM, its Digidrum track and its DMA track (one DMA
// channel, Indus, 11/11/2026 05:32; eight DMA tracks until then). Each chip of Multi-PSG a machine of its own,
// ST or STE (Indus, 08/11/2026 14:23): `ste` is a mask, bit k set when chip k is an STE. In Authentic 3ch bit
// 0; in 16 to 64 ch the STE machine on (any bit) or off.
inline constexpr int kSteDmaTracks = 1;  // DMA track of an STE: one DMA channel per machine
// The 68000's sample mix (Indus, 11/11/2026 05:48-06:00), bit kSteMix of the `ste` mask: chip 1 gets eight
// sample tracks in place of its DMA track, mixed by the 68000 and played by the YM (on an ST or an STE: its voices A,
// B, C then play the mix alone, GlobalParams::ymMix) or by the DMA (an STE). Bits 0 to 15 stay the machines.
inline constexpr int kSteMix = 1 << 30;
inline constexpr int kSteMixTracks = 8;  // sample tracks of the 68000's mix, on chip 1
inline constexpr bool steMix(int ste) noexcept { return (ste & kSteMix) != 0; }  // the mask asks for the mix
// Sample Mix needs its eight tracks after the four of each chip: none from 15 PSGs on, the bit then ignored.
inline constexpr bool steMixFits(VoiceMode m) noexcept {
    return chipsOf(m) > 0 && 4 * chipsOf(m) + kSteMixTracks <= kTracks;
}
// The mix is asked for and mode m has room for it: the test the engine uses.
inline constexpr bool steMixOf(VoiceMode m, int ste) noexcept { return steMix(ste) && steMixFits(m); }
// At most twelve STE: five tracks each within the 64.
inline constexpr int kMaxSte = kTracks / (4 + kSteDmaTracks);
// STE machines mode m can hold: one per chip while each extra DMA track still fits in the 64 tracks (after the four
// tracks of every chip and the mix's eight); 1 in the studio modes (the STE machine on or off).
inline constexpr int maxSteCount(VoiceMode m, int ste = 0) noexcept {
    const int n = chipsOf(m);
    if (n == 0) return 1;
    const int room = kTracks - 4 * n - (steMixOf(m, ste) ? kSteMixTracks : 0);
    return room < 0 ? 0 : n < room ? n : room;
}
// The STE played: the chips of the mask that the mode holds, the first ones while the 64 tracks leave room.
inline constexpr unsigned steMaskOf(VoiceMode m, int ste) noexcept {
    const int n = chipsOf(m);
    if (n == 0) return (ste & ~kSteMix) ? 1u : 0u;
    unsigned out = 0;
    int left = maxSteCount(m, ste);
    for (int k = 0; k < n && left > 0; ++k)
        if ((unsigned(ste) >> k) & 1u) {
            out |= 1u << k;
            --left;
        }
    return out;
}
// Bits set in x (constexpr, for the masks above).
inline constexpr int popCount(unsigned x) noexcept {
    int c = 0;
    for (; x; x &= x - 1) ++c;
    return c;
}
// Number of STE machines played, and whether chip k (0-based) is one of them.
inline constexpr int steCountOf(VoiceMode m, int ste) noexcept { return popCount(steMaskOf(m, ste)); }
inline constexpr bool chipIsSte(VoiceMode m, int ste, int k) noexcept {
    return k >= 0 && k < 32 && ((steMaskOf(m, ste) >> k) & 1u) != 0;
}
// The chips with sample tracks: the STE (one DMA track each) and chip 1 with the 68000's mix (eight).
inline constexpr unsigned dmaChipMask(VoiceMode m, int ste) noexcept {
    return chipsOf(m) == 0 ? 0u : steMaskOf(m, ste) | (steMixOf(m, ste) ? 1u : 0u);
}
// Sample tracks of chip k: eight for chip 1 with the mix, one for an STE, none for an ST.
inline constexpr int chipDmaTracks(VoiceMode m, int ste, int k) noexcept {
    return k == 0 && steMixOf(m, ste) ? kSteMixTracks : chipIsSte(m, ste, k) ? kSteDmaTracks : 0;
}
// Rank of chip k among the chips with sample tracks before it (its bus of DMA voices).
inline constexpr int steRank(VoiceMode m, int ste, int k) noexcept {
    return k <= 0 ? 0 : popCount(dmaChipMask(m, ste) & ((1u << k) - 1u));
}
// The chip of the r-th bus of sample tracks (-1: none).
inline constexpr int steChip(VoiceMode m, int ste, int r) noexcept {
    const unsigned mask = dmaChipMask(m, ste);
    for (int k = 0; k < 32; ++k)
        if ((mask >> k) & 1u && r-- == 0) return k;
    return -1;
}
// Sample tracks of the chips before chip k: the index of its first one among them (its first DMA voice).
inline constexpr int chipFirstDma(VoiceMode m, int ste, int k) noexcept {
    int n = 0;
    for (int j = 0; j < k; ++j) n += chipDmaTracks(m, ste, j);
    return n;
}
// DMA tracks of an Authentic mode: one per STE, eight on chip 1 with the mix; 0 in the studio modes.
inline constexpr int dmaTracksOf(VoiceMode m, int ste) noexcept {
    return chipsOf(m) == 0 ? 0 : chipFirstDma(m, ste, chipsOf(m));
}
// Tracks of the Authentic modes (Indus, 08/11/2026 13:46), machine after machine: an STE its YM voices A, B,
// C, its Digidrum track and its DMA track (5 tracks), an ST its YM voices and its Digidrum track (4): with
// chips 1 and 3 STE among 4, chip 1 on tracks 1 to 5, chip 2 on 6 to 9, chip 3 on 10 to 14, chip 4 on 15 to 18.
// The first track of chip k (0-based).
inline constexpr int chipFirstTrack(VoiceMode m, int ste, int k) noexcept { return 4 * k + chipFirstDma(m, ste, k); }
// Role of a track in an Authentic mode: its chip (-1 beyond the tracks of the mode, or in the studio modes) and its
// place in the chip's block: 0 to 2 its voices A to C, 3 its Digidrum track, 4 its DMA track (an STE), or 4 to 11
// its sample tracks (chip 1 with the mix).
struct TrackRole {
    int chip = -1, slot = 0;
    // ym(): a track the chip plays (A, B, C or the Digidrum track); digi(): the Digidrum track; dma(): a sample track.
    constexpr bool ym() const noexcept { return chip >= 0 && slot < 4; }
    constexpr bool digi() const noexcept { return chip >= 0 && slot == 3; }
    constexpr bool dma() const noexcept { return chip >= 0 && slot >= 4; }
    constexpr int dmaRank() const noexcept { return slot - 4; }  // 0 to 7 within the chip
};
// The role of `track` (0-based) in mode m with STE mask ste, walking the blocks of the chips in order.
inline constexpr TrackRole trackRole(VoiceMode m, int ste, int track) noexcept {
    const int n = chipsOf(m);
    if (n == 0 || track < 0) return {};
    int first = 0;
    for (int k = 0; k < n; ++k) {
        const int size = 4 + chipDmaTracks(m, ste, k);
        if (track < first + size) return {k, track - first};
        first += size;
    }
    return {};
}
// The track of slot `slot` of chip k (0 to 3: A, B, C, Digi; 4: the DMA track of an STE, 4 to 11 the sample tracks).
inline constexpr int chipTrack(VoiceMode m, int ste, int k, int slot) noexcept { return chipFirstTrack(m, ste, k) + slot; }
// Tracks of an Authentic mode: four per chip, one more per STE, eight more on chip 1 with the mix.
inline constexpr int authenticTracks(VoiceMode m, int ste) noexcept { return 4 * chipsOf(m) + dmaTracksOf(m, ste); }
// The Authentic mode of n chips (clamped to 1 to 16).
inline constexpr VoiceMode authenticMode(int n) noexcept {
    n = n < 1 ? 1 : n > kMaxChips ? kMaxChips : n;
    return n == 1 ? VoiceMode::Authentic3 : n == 2 ? VoiceMode::MultiPsg2 : VoiceMode(n + 3);
}

// Generator of a track (`effect` codes of the prototype; Dma: 8-bit sample of the STE DMA bank, specific to
// STYM2149; Fm: FM Voice, the tone period rewritten by the effect timer, as TTrak's FM timers).
enum class Generator : uint8_t { Chip = 0, Sid = 1, Digidrum = 2, SyncBuzzer = 3, Chipdrum = 4, Dma = 5, Fm = 6 };
inline constexpr int kGenerators = 7;  // number of Generator values

// Frequency of the timer effects: quantised by the MFP 68901 (default, §3.3) or continuous ("Free").
enum class TimerMode : uint8_t { Mfp, Free };

// Converge (outer notes inwards), Diverge (from the middle outwards), UpDownRep (up and down, the top and
// bottom notes played twice) and Walk (a random walk: one note up or down).
enum class ArpMode : uint8_t {
    Up = 0, Down = 1, UpDown = 2, Order = 3, Random = 4, Table = 5, Converge = 6, Diverge = 7, UpDownRep = 8, Walk = 9
};
inline constexpr int kArpModeCount = 10;  // number of ArpMode values
// Direction of the octaves of an arpeggio: above the notes held, below them, or around them.
enum class ArpOctDir : uint8_t { Up = 0, Down = 1, Both = 2 };
inline constexpr int kArpOctavesMax = 4;                        // (3 before)
inline constexpr int kArpOffsetMin = -12, kArpOffsetMax = 24;   // offsets of the table (0 to 24 earlier)
// Per-step gate in % (kArpGateMin to 100), swing in % (0 to kArpSwingMax), ratchet repeats per step (1 to 4).
inline constexpr int kArpGateMin = 10, kArpSwingMax = 75, kArpRatchetMax = 4;
// Octave added to octave j (0 to octaves - 1) of an arpeggio: the octaves stay in ascending order.
constexpr int arpOctaveShift(ArpOctDir d, int octaves, int j) noexcept {
    return j - (d == ArpOctDir::Down ? octaves - 1 : d == ArpOctDir::Both ? (octaves - 1) / 2 : 0);
}

// Position in the list of `len` notes of the next step of an arpeggio of mode m (not Table, whose position is the
// table's): idx and dir carry the walk; rnd draws in [0, 1), only for Random and Walk (for Converge,
// Diverge, UpDownRep and Walk). Here, for the engine and the
// module writer (SyrWriter's arpeggio tables) alike.
template <class Rnd>
int arpOrder(ArpMode m, int len, int& idx, int& dir, Rnd&& rnd) noexcept {
    if (len < 1) len = 1;
    switch (m) {
    case ArpMode::Random: idx = std::min(len - 1, int(std::floor(rnd() * len))); return idx;
    case ArpMode::Down: idx = (idx + 1) % len; return len - 1 - idx;
    case ArpMode::UpDown:
        if (len < 2) {
            idx = 0;
        } else {
            idx += dir;
            if (idx >= len) {
                idx = len - 2;
                dir = -1;
            }
            if (idx < 0) {
                idx = 1;
                dir = 1;
            }
        }
        return std::min(idx, len - 1);
    case ArpMode::UpDownRep: idx = (idx + 1) % (2 * len); return idx < len ? idx : 2 * len - 1 - idx;
    case ArpMode::Converge: idx = (idx + 1) % len; return idx % 2 == 0 ? idx / 2 : len - 1 - idx / 2;
    case ArpMode::Diverge: {
        idx = (idx + 1) % len;
        const int j = len - 1 - idx;
        return j % 2 == 0 ? j / 2 : len - 1 - j / 2;
    }
    case ArpMode::Walk:
        if (idx < 0 || len < 2) {
            idx = 0;
        } else {
            idx = std::min(idx, len - 1) + (rnd() < 0.5 ? -1 : 1);
            if (idx < 0) idx = 1;
            if (idx >= len) idx = len - 2;
        }
        return idx;
    default: idx = (idx + 1) % len; return idx;  // Up, Order
    }
}

// Clock of the arpeggios (keyboard and sequencer tracks): cadence in Hz, division of the MIDI clock (24 pulses per
// quarter note), or division of the tempo (Arp Sync, sixth DAW test): the quarter notes of the host while it
// plays in Host sync, otherwise a cadence of tempo × 24 / 60 / division Hz (that of the host, or of the sequencer).
enum class ArpClock : uint8_t { Hz, MidiClock, Tempo };

// Clock of the sequencer: internal (Free run: free tempo, swing), external MIDI clock (24 pulses per quarter note,
// Start/Stop/Continue/SPP, like the prototype), or host transport (Host sync: play, stop, position, tempo and
// time signature of the host; the arpeggios set to the clock then follow its quarter notes).
enum class SeqClock : uint8_t { Internal, Midi, Host };

// Cadence of the sequencer rows (Q3). BPM: that of the prototype, a step is a fraction of a beat of the
// tempo (resolution), swing included. Ticks: tracker style, a row lasts Speed ticks plus those of the groove; the
// tick is the VBL frame (vblHz) in Free run, a pulse with the MIDI clock; in Host sync, rows follow the host (BPM).
enum class SeqTiming : uint8_t { Bpm, Ticks };
inline constexpr int kSpeedMax = 31;     // ticks per row (Sxx: 1 to $1F)
inline constexpr int kFramesOfMax = 64;  // Frames played: n of 2 to 64 VBL frames
inline constexpr int kGrooveSteps = 16;  // groove: ticks added to successive rows, looped
inline constexpr int kGrooveMax = 15;    // ticks a groove step may add

// Effect of the velocity (STYM2149_SPEC.md §7). Accent: that of the prototype, audio gain in 32-channel mode and
// 4-bit volume in 3-channel mode (the only one possible on the chip). Volume: 4-bit volume in all modes. Off: ignored.
enum class VelocityMode : uint8_t { Accent, Volume, Off };

// What the modulation wheel and the pressure of a note (aftertouch) drive, from nothing at rest to the full effect
// at the top (other targets than the vibrato: Indus, 25/10/2026 20:47): nothing, the depth of its vibrato
// (GlobalParams::expressCents at the top), its 4-bit volume (raised towards 15), its envelope frequency (up to an
// octave higher: Sync Buzzer and the Env sources) or the depth of the LFO of its track (none at rest). Where the wheel
// and the pressure drive the same target, the higher of the two plays.
enum class ExpressTarget : uint8_t { Off, Vibrato, Volume, Envelope, Lfo };
// What the pitch bend of a track drives (Indus 25/10/2026 20:51): the pitch of its notes, their 4-bit volume
// (the centre leaves it, raised towards 15 up, lowered towards 0 down) or their envelope frequency (by the semitones of
// the bend, the note unchanged: Sync Buzzer and the Env sources). The bend of an MPE note stays on its pitch.
enum class BendTarget : uint8_t { Pitch, Volume, Envelope };
// What the MPE slide (CC74) of a note drives (Indus 25/10/2026 20:42): its 4-bit volume (64 leaves it, raised
// towards 15 above, lowered towards 0 below), its envelope frequency (up to an octave either way: Sync Buzzer and the
// Env sources) or the depth of its vibrato (that of the wheel at the top, none from the middle down).
// Pitch (Indus, 14/12/2026 02:10, « Dans le MPE, il faudrait ajouter le pitch »): the note's pitch, the Bend
// range either way.
enum class SlideTarget : uint8_t { Volume, Envelope, Vibrato, Pitch };

// Chip vibrato (Indus, 03/12/2026; step 2 of the import with fewer instruments): the vibrato of the replay
// routines of the ST, a short cycle of tone period units added to the note's period at each frame (a triangle most
// often: -2 -2 -1 0 1 2 1 0 -1), not cents, so that it is the same on every note; `octave`: the units double at each
// octave below C5 (chipVibratoUnit: Whittaker's and Hubbard's routines), fixed otherwise (Mad Max's). The cycle does
// not restart where the routine's does not: Vxx gives the step a note starts on (LaneState::vibStart). On the square's
// period only; V00 holds it like the vibrato in cents.
// `free` (Free run; Indus, 03/12/2026 10:30): the cycle runs on its own from the Play, one step per replay
// tick whatever the notes do, as most of these routines run theirs (a counter per voice that no note sets back): a
// note starts on the step the track's cycle has reached, and a Vxx on a note's row sets the cycle so that this note
// starts on step xx, the cycle running on from there (LaneState::vibOrigin).
inline constexpr int kChipVibSteps = 32;
struct ChipVibrato {
    bool on = false;
    bool octave = false;
    bool free = false;
    uint8_t length = 0;  // steps of the cycle, 1 to kChipVibSteps (0: none)
    std::array<int8_t, kChipVibSteps> delta{};  // period units of each step (+: lower), -127 to +127
    bool active() const noexcept { return on && length > 0; }
    bool operator==(const ChipVibrato&) const = default;
};
// Period units of a chip vibrato's unit on a MIDI semitone, with `octave`: 1 from C5 (72) up, doubled at each octave
// below (2 on C4 to B4, 4, 8, 16, then 32 from B0 down).
constexpr int chipVibratoUnit(int semitone) noexcept {
    const int octaves = semitone >= 72 ? 0 : (83 - semitone) / 12;
    return 1 << (octaves > 5 ? 5 : octaves);
}

// Instrument sequences: rows of the Modulation table specific to STYM2149, played with the rows
// of the prototype (same run, same length, same loop, same cadence). A value of 0 changes nothing.
struct SeqRows {
    std::array<int8_t, kOrnamentSteps> period{};  // PER: tone period offset, -127 to +127 (+: lower)
    std::array<uint8_t, kOrnamentSteps> noise{};  // NP: noise period 1 to 31
    std::array<uint8_t, kOrnamentSteps> mix{};    // MIX: channel mode 0 to 7 (Y40) + 1, tone, noise, envelope bits
    std::array<uint8_t, kOrnamentSteps> gen{};    // GEN: SeqGen
    std::array<uint8_t, kOrnamentSteps> fix{};    // FIX: 1 = the step plays the fixed note of the track
    // ENV: the envelope period of the step, in semitones from the sound's (+: higher, a shorter period),
    // -kEnvRowSemis to +kEnvRowSemis (±96).
    std::array<int8_t, kOrnamentSteps> env{};
    // EPR: envelope period offset of the step, added after ENV, -127 to +127 (+: longer, lower), as PER does for
    // the tone: ENV's semitones do not reach every short period (57 an octave up plays 29, not 28).
    std::array<int8_t, kOrnamentSteps> envPer{};
    // TMR: the own rate of the timer (TrackPatch::timerHz) moved by the step, in cents, -4800 to +4800
    // (kTimerRowCents: 48 semitones); without an own rate, no effect. In cents, not semitones: the rates of an SNDH's
    // timer fall between the semitones (69.4, 72.3, 82.4 Hz).
    std::array<int16_t, kOrnamentSteps> timer{};
    // SDP: the low levels of a SID's wave moved by the step, -15 to +15 (+: higher, a shallower SID; -: a
    // deeper one): the steps of the wave below 15 (the note's level), the low volume of the Base form; never above the
    // note's level nor below 0. A tune's SID whose low level moves frame by frame under one note (Tao's Body Language).
    std::array<int8_t, kOrnamentSteps> sidDepth{};
    // BFM: the semitones of the Sync Buzzer steps whose envelope period is above the track's (buzzSemis not 0)
    // moved by the step, -24 to +24, the result within 0 (the track's period) and kFmSemitoneMax: a buzzer FM
    // whose interval changes with the chord under one note (Modmate's Plastic Pop: 13, 14 then 8 semitones).
    std::array<int8_t, kOrnamentSteps> buzzFm{};
    bool operator==(const SeqRows&) const = default;
    bool empty() const noexcept { return *this == SeqRows{}; }
};
inline constexpr int kPeriodDeltaMax = 127;  // PER and EPR rows, ± tone or envelope period units
inline constexpr int kEnvRowSemis = 96;      // ENV row, ± semitones
inline constexpr int kTimerRowCents = 4800;  // TMR row

// A pitch table of the project's bank (Indus, 03/12/2026): the ARP, PER and FIX rows of a Modulation table
// kept apart from the sounds, as the replay routines keep their arpeggios, so that one sound played on five chords
// stays one instrument. The command Mxx of a track's row chooses it (M02 to MFF: tables 1 to kPitchTables) for the
// notes attacked from that row on, in place of those three rows of their sound; the other rows stay the sound's. It
// runs on its own from the attack of a note (its length, its loop, its cadence), whether the sound has a table or
// not; M00 holds it with the sound's table.
struct PitchTable {
    uint8_t length = 0;     // steps, 1 to kOrnamentSteps; 0: an empty slot, which plays as M01 (the sound's own rows)
    bool loop = true;       // Loop, otherwise Hold on the last step
    uint8_t loopStart = 0;  // Loop: the table goes on from this step, 0 to length - 1
    uint8_t rate = 1;       // VBL frames per step, 1 to 4
    std::array<int8_t, kOrnamentSteps> pitch{};   // ARP: semitones, -kOrnamentSemis to +kOrnamentSemis
    std::array<int8_t, kOrnamentSteps> period{};  // PER: tone period offset, -127 to +127 (+: lower)
    std::array<uint8_t, kOrnamentSteps> fix{};    // FIX: 1 = the step plays the fixed note of the track
    bool operator==(const PitchTable&) const = default;
};
inline constexpr int kPitchTables = 254;      // tables of the bank: Mxx reaches M02 to MFF
inline constexpr int kPitchTableRateMax = 4;  // as TrackPatch::ornamentRate
inline constexpr int kSidDepthMax = 15;     // SDP row
inline constexpr int kBuzzFmMax = 24;       // BFM row
inline constexpr double kBuzzBCentsMax = 1200;  // Timer B of the Sync Buzzer
// Own rate of a timer: interrupts per second, kTimerHzMin to kTimerHzMax; 0 (or below the minimum): none,
// the timer follows the note.
inline constexpr double kTimerHzMin = 20, kTimerHzMax = 50000;
inline constexpr double ownTimerHz(double hz) noexcept { return hz < kTimerHzMin ? 0.0 : hz > kTimerHzMax ? kTimerHzMax : hz; }
inline constexpr int kChannelModes = 8;  // 0 Off to 7 Tone+Noise+Env

// Generator of a step of the GEN row of the sequences: that of the note, or a melodic generator (FM Voice).
enum class SeqGen : uint8_t { Note = 0, Chip = 1, Sid = 2, SyncBuzzer = 3, Fm = 4 };
inline constexpr int kSeqGens = 5;  // number of SeqGen values

// Pitch matrix (X13, T9): which pitch modulations drive the square, the timer (SID, Sync Buzzer) and the
// envelope period (buzzer). Sources: pitch rows of the table (ARP, PER, FIX), slide, vibrato (track and
// wheel). By default, that of the prototype: square and timer follow everything, the envelope nothing.
enum class PitchSource : uint8_t { Table = 0, Slide = 1, Vibrato = 2 };
enum class PitchTarget : uint8_t { Square = 0, Timer = 1, Buzzer = 2 };
// Bit of the matrix (TrackPatch::pitchMatrix) by which source s drives target t: three bits per source.
constexpr uint16_t pitchBit(PitchSource s, PitchTarget t) noexcept { return uint16_t(1u << (int(s) * 3 + int(t))); }
inline constexpr uint16_t kPitchMatrixAll = 0x1FF;  // the nine bits
inline constexpr uint16_t kPitchMatrixDefault = 0xDB;  // square and timer for the three sources
static_assert(kPitchMatrixDefault == (pitchBit(PitchSource::Table, PitchTarget::Square) |
                                      pitchBit(PitchSource::Table, PitchTarget::Timer) |
                                      pitchBit(PitchSource::Slide, PitchTarget::Square) |
                                      pitchBit(PitchSource::Slide, PitchTarget::Timer) |
                                      pitchBit(PitchSource::Vibrato, PitchTarget::Square) |
                                      pitchBit(PitchSource::Vibrato, PitchTarget::Timer)));
// Ranges of TrackPatch::detuneCents (±100) and analogCents (0 to 50).
inline constexpr int kDetuneMaxCents = 100, kAnalogMaxCents = 50;
// Articulation of a sound (Indus, 02/11/2026 10:17): the glide of a Mono track's legato notes (the fixed 45 ms
// before), a pitch sweep from a distance in semitones to the note, noise on the first replay ticks of the note and a
// delay before the vibrato.
inline constexpr int kGlideMsDefault = 45, kGlideMsMax = 2000;
inline constexpr int kSweepSemisMax = 48, kSweepMsMax = 2000, kSweepMsDefault = 100;  // ± semitones; ms
inline constexpr int kAttackNoiseMax = 32;  // replay ticks
inline constexpr int kVibDelayMsMax = 2000;  // ms before the vibrato starts
// Timer waves: steps of the programmable SID wave and of the Sync Buzzer.
inline constexpr int kSidWaveSteps = 16, kBuzzSteps = 16;  // Sync Buzzer: 16 steps (8 before)
// A step of the Sync Buzzer that writes no shape: the envelope runs on, not restarted, until the next step
// that writes one; the shapes of a cycle at uneven times (two shapes a third of the period apart).
inline constexpr uint8_t kBuzzHold = 16;
// Phase of the Sine-SID by default, in bars (24/10/2026), and its period, in bars (8 by default, two
// cycles over the 16 bars; 2 to 16): the sine of sineSidWave().
inline constexpr int kSidWavePhase = 8;
inline constexpr int kSidWavePeriod = 8, kSidWavePeriodMin = 2;
// Forms of the SID wave, from its menu (24/10/2026): Base, the prototype's square (two interrupts per period,
// toggled at each); Square, a square of Steps interrupts per period, the note's volume over the first sidWidth of them
// (1 to Steps - 1; 4 by default, half and half); Sine, a Sine-SID drawn in the bars; Custom, the bars
// drawn; Bounce, the Sine-SID on the scale of the chip's levels (Indus, 18:41; after Custom so that the values
// already saved keep their form, before it in the menu). Steps: 8 by default (Indus, 17:47).
enum class SidForm : uint8_t { Base, Square, Sine, Custom, Bounce };
inline constexpr int kSidForms = 5, kSidSquareSteps = 8;  // number of SidForm values; default Steps of a new wave
// The forms drawn as a Sine-SID, which a bar moved shifts and Period sets.
constexpr bool sineForm(SidForm f) noexcept { return f == SidForm::Sine || f == SidForm::Bounce; }
// The form saved as `v`; a value of a later version plays its bars, as Custom.
constexpr SidForm sidFormOf(int v) noexcept { return v >= 0 && v < kSidForms ? SidForm(v) : SidForm::Custom; }
// Square form: default sidWidth (steps at the note's volume) and its largest value.
inline constexpr int kSidWidth = 4, kSidWidthMax = kSidWaveSteps - 1;
// FM Voice (Indus, 01/11/2026 11:16-11:19): each interrupt of the effect timer writes the next step of the FM
// wave, a tone period = the note's period / its multiple. The multiples, low to high: an octave lower, the note, its
// fifth, octave, twelfth (TTrak's four: ×1, ×3/2, ×2, ×3), two octaves, the third and the fifth above them. A wave of
// fmWaveLen steps (1 to 16) plays in one period of the note at Timer Ratio 1, as the SID wave does.
inline constexpr std::array<double, 8> kFmMultiples = {0.5, 1, 1.5, 2, 3, 4, 5, 6};
inline constexpr int kFmMultipleCount = int(kFmMultiples.size());
inline constexpr int kFmNote = 1, kFmOctave = 3;  // indices of the note and of its octave
// Scale of the FM wave (Indus, 01/11/2026 12:48): Ratios, the multiples above (TTrak's); Semitones, each step
// 0 to kFmSemitoneMax semitones above the note, as maxYMiser's Square FM plays them: the step's period is the note's ×
// fmSemitoneFactor(t) / 65536, rounded down (the note's own for 0).
enum class FmScale : uint8_t { Ratios, Semitones };
inline constexpr int kFmScales = 2;  // number of FmScale values
inline constexpr int kFmSemitoneMax = 127;
inline constexpr int kFmOctaveSemitones = 12;
// The scale saved as `v`; any unknown value reads as Ratios.
constexpr FmScale fmScaleOf(int v) noexcept { return v == 1 ? FmScale::Semitones : FmScale::Ratios; }
// 65536 × 2^(-t / 12), rounded, 65535 at most (t from 1 to kFmSemitoneMax).
inline uint32_t fmSemitoneFactor(int t) noexcept {
    return uint32_t(std::min(65535L, std::lround(65536.0 * std::exp2(-double(t) / 12.0))));
}
// Semitones nearest to multiple m of kFmMultiples (x0.5: -12, x1.5: 7, x3: 19, x5: 28, x6: 31), and how many cents
// the multiple lies above them.
inline int fmSemitonesOf(int m) noexcept {
    return int(std::lround(12 * std::log2(kFmMultiples[size_t(std::clamp(m, 0, kFmMultipleCount - 1))])));
}
inline double fmSemitoneCents(int m) noexcept {
    return 1200 * std::log2(kFmMultiples[size_t(std::clamp(m, 0, kFmMultipleCount - 1))]) - 100.0 * fmSemitonesOf(m);
}
// Tone period of a step t semitones above the note of period tp.
inline uint16_t fmSemitonePeriod(uint16_t tp, int t) noexcept {
    t = std::clamp(t, 0, kFmSemitoneMax);
    return t ? uint16_t((uint32_t(tp) * fmSemitoneFactor(t)) >> 16) : tp;
}
// Buzzer: N / D ratio of the tuned envelope, fine tune in cents.
inline constexpr int kEnvRatioMax = 16, kEnvFineMax = 100;

// LFO of a track (sixth DAW test, item 59): computed at the replay tick like the tables, it only writes
// registers, so Authentic 3ch and the register exports keep it. It restarts at each note, like the vibrato, and goes
// on over the notes of an arpeggio; with Retrig Off, it runs free: a note takes the phase of its track. It moves its target by depth on either side, in the unit of the target: 4-bit
// volume steps, noise period steps, cents (envelope period, SID ratio, pitch; the pitch goes through the vibrato's row
// of the pitch matrix), percent of the pan (16 to 64 channels), cents of the cutoff of the track's filter (16 to 64
// channels). A sound has two LFOs (Indus, 03/11/2026 01:50), each with its settings, phase and target;
// on the same target their offsets add up. A project or a patch of before has its LFO as LFO 1, LFO 2 off.
// LFO 2 can also move LFO 1 (Indus, 03/11/2026 21:44-21:46): Lfo1Rate and Lfo1Depth, in percent of the rate
// (the cadence of a synced LFO 1 too) and of the depth of LFO 1 on either side, frame by frame; LFO 1 has neither.
enum class LfoShape : uint8_t { Triangle, Sine, Square, SawUp, SawDown, Random };
// Track FX (Indus, 16/11/2026 07:36): a setting of an effect of the track's chain (TrackLfo::fxParam, an index
// of kFxMods), in percent of its range on either side (16 to 64 channels), both LFOs.
enum class LfoTarget : uint8_t { Volume, NoisePeriod, EnvPeriod, SidRatio, Pitch, Pan, Cutoff, Lfo1Rate, Lfo1Depth, TrackFx };
inline constexpr int kLfoShapes = 6, kLfoTargets = 10, kLfos = 2;  // LfoShape and LfoTarget counts; LFOs per sound
// The targets of a sound's setting (the first kLfoSoundTargets); then LFO 1's own, LFO 2's only; then Track FX, both.
inline constexpr int kLfoSoundTargets = 7;
inline constexpr bool lfoTargetLfo(LfoTarget t) noexcept { return t == LfoTarget::Lfo1Rate || t == LfoTarget::Lfo1Depth; }
inline constexpr double kLfoMinHz = 0.1, kLfoMaxHz = 20;  // free-running rate range
// Synced to the tempo: one cycle in pulses of kLfoPpq per quarter note, from 4/1 to 1/32, then 1/32T and 1/64 (ninth
// DAW test, item 119, appended, the indices kept in the saved states and patches).
inline constexpr int kLfoPpq = 48;
inline constexpr std::array<uint16_t, 12> kLfoDivisionTicks = {768, 384, 192, 96, 48, 24, 16, 12, 8, 6, 4, 3};
inline constexpr int kLfoDivisions = int(kLfoDivisionTicks.size());  // menu entries of the synced rate
// Largest depth of each target, in its unit, in the order of LfoTarget.
inline constexpr std::array<int, kLfoTargets> kLfoDepthMax = {15, 31, 2400, 2400, 2400, 100, 4800, 100, 100, 100};
// Targets that a real ST cannot play: greyed and without effect in 3ch and 2x3ch (Indus, 03/11/2026 02:01).
// The chip volume of a frame in Authentic 3ch and Multi-PSG: the note's volume (0-15) times the table's
// (0-15) / 15 times the Chip ADSR level (0-32768 for 0 to 1), rounded, in integers as the 68000 replay routine works
// it out (the factor from a table of 256 words, one multiplication, the top 5 bits): the engine, the replay model and
// STYMREPL give the same volume.
inline constexpr uint32_t authenticVolumeFactor(int volBase, int tableVol) noexcept {
    return (uint32_t(volBase) * uint32_t(tableVol) * 8192u + 15u) / 30u;  // volBase x table volume x 4096 / 15
}
inline constexpr uint8_t authenticVolume(int volBase, int tableVol, uint32_t level) noexcept {
    return uint8_t((authenticVolumeFactor(volBase & 15, tableVol & 15) * level + (1u << 26)) >> 27);
}
// The Chip ADSR level of the engine (0 to 1) in 1/32768, rounded up as the export writes its table.
inline uint32_t authenticLevel(double a) noexcept {
    const double x = std::ceil(a * 32768 - 1e-9);
    return x <= 0 ? 0u : x >= 32768 ? 32768u : uint32_t(x);
}

inline constexpr bool lfoTargetStudio(LfoTarget t) noexcept {
    return t == LfoTarget::Pan || t == LfoTarget::Cutoff || t == LfoTarget::TrackFx;
}

// Audio delay (eighth DAW test, item 98): a stereo echo fed by a send of each track, after its fader and its
// pan, in 16 to 64 channels only (Indus, 22/10/2026: the 3-channel modes have the echo of the notes, which the chips
// play). Its time is a division of the tempo (that of the host in Host sync, otherwise the sequencer's) or timeMs; each
// repeat goes through the low-pass hiCutHz again. Divisions in quarter notes, in the order of the menu: 1/2, 1/4D, 1/4,
// 1/4T, 1/8D, 1/8, 1/8T, 1/16D, 1/16, 1/16T, 1/32.
inline constexpr std::array<double, 11> kDelayDivisionBeats = {2,     1.5, 1,     2.0 / 3, 0.75,   0.5,
                                                               1.0 / 3, 0.375, 0.25, 1.0 / 6, 0.125};
inline constexpr int kDelayDivisions = int(kDelayDivisionBeats.size());
// Ranges of DelayParams: time in ms, feedback (kept below 1 so the echoes always die out), low-pass in Hz.
inline constexpr double kDelayMinMs = 10, kDelayMaxMs = 2000;
inline constexpr double kDelayFeedbackMax = 0.9;
inline constexpr double kDelayHiCutMin = 500, kDelayHiCutMax = 20000;

// Settings of the audio delay (GlobalParams::delay).
struct DelayParams {
    bool on = false;
    bool sync = true;          // a division of the tempo, otherwise timeMs
    uint8_t division = 4;      // index of kDelayDivisionBeats (1/8D)
    double timeMs = 375;       // kDelayMinMs to kDelayMaxMs
    double feedback = 0.35;    // 0 to kDelayFeedbackMax
    double hiCutHz = 6000;     // kDelayHiCutMin to kDelayHiCutMax
    double level = 1;          // level of the echoes, 0 to 1
    bool pingPong = false;     // echoes alternately left and right (stereo outputs)
    bool operator==(const DelayParams&) const = default;
};

// Effects (Indus, 02/11/2026 12:45; 03/11/2026 01:36-01:46): one chain of blocks, the same code
// on the main stereo output (GlobalParams::fx, host parameters) and on each track (TrackPatch::fx, a setting of the
// sound), in 16 to 64 ch only, in the plugin and in the standalone application. In this order: Drive,
// Filter (LP12, LP24, BP12, HP12, Notch or Comb, with Cutoff and Resonance), Phaser and Flanger (a sweep of their
// own), Tape, Chorus (Free, or one of its fixed modes), Reverb and Compressor; each off by default. Audio only:
// Authentic 3ch and the register exports (YM, SNDH) keep the chip alone; the separate track and chip outputs go without
// them.
enum class FilterType : uint8_t { Off, Lp12, Lp24, Bp12, Hp12, Notch, Comb };
inline constexpr int kFilterTypes = 7;  // number of FilterType values, Off included
// Chorus: Free (Rate and Depth set), Slow and Fast (one line at a fixed rate and depth), Slow+Fast (both at once),
// Ensemble (three lines a third of a turn apart, a slow and a fast wobble each).
enum class ChorusMode : uint8_t { Free, Slow, Fast, SlowFast, Ensemble };
inline constexpr int kChorusModes = 5;  // number of ChorusMode values
inline constexpr double kFxCutoffMin = 20, kFxCutoffMax = 20000;       // Hz
inline constexpr double kFxSweepRateMin = 0.02, kFxSweepRateMax = 10;  // Hz, Phaser and Flanger
inline constexpr double kFxChorusRateMin = 0.1, kFxChorusRateMax = 5;  // Hz
// Sync of the Phaser, the Flanger and the Chorus (Indus, 04/11/2026 01:42): one cycle per division of the tempo
// (that of the host in Host sync, otherwise the sequencer's), the divisions of the LFO from 4/1 to 1/64; 1/1 by
// default. A cycle is kept within kFxSyncHzMax.
inline constexpr uint8_t kFxSyncDivDefault = 2;
inline constexpr double kFxSyncHzMax = 50;
inline constexpr double kFxThresholdMin = -40, kFxThresholdMax = 0;  // dB
inline constexpr double kFxRatioMin = 1, kFxRatioMax = 20;           // compressor ratio, x:1
inline constexpr double kFxAttackMin = 0.1, kFxAttackMax = 100;      // ms
inline constexpr double kFxReleaseMin = 10, kFxReleaseMax = 2000;    // ms
inline constexpr double kFxMakeupMax = 24;                           // dB
// Drive (Indus, 04/11/2026 02:23): the first insert, before the Filter. Saturation, a soft symmetric curve;
// Overdrive, a softer one, asymmetric (even harmonics); Distortion, close to a hard clip; Fuzz, a hard clip far
// lower on one side. Drive the gain before the curve (up to 24, 32, 40 and 50 dB), Tone a low-pass after it (1 kHz
// to 18 kHz), Mix the share of the driven sound; the level kept, a peak of kDriveRefLevel coming out at that level.
enum class DriveType : uint8_t { Off, Saturation, Overdrive, Distortion, Fuzz };
inline constexpr int kDriveTypes = 5;            // number of DriveType values, Off included
inline constexpr double kDriveRefLevel = 0.25;   // reference peak of the level compensation (see above)
// The chain (Indus, 05/11/2026 13:46-14:11): the order its blocks play in, set by the CHAIN frame of TRACK FX
// (each track its own, a setting of the sound) and of MASTER FX; a Bypass of the whole chain that keeps every
// setting; a Mix of the Compressor (parallel compression). The blocks by their number in that order.
// Track FX additions (Indus, 16/11/2026 20:12): Gate (an expander, Range below 80 dB), EQ (a low shelf, a
// parametric middle and a high shelf), Crusher (bits and a lower rate), Delay (an audio delay of the track, its time or
// a division of the tempo) and Width (the stereo width and a Haas delay of the right side), after the Compressor by
// default; they play on the tracks (and their FX cells): MASTER FX leaves them off.
enum class FxBlock : uint8_t { Filter, Phaser, Flanger, Tape, Chorus, Reverb, Comp, Drive, Gate, Eq, Crusher, Delay, Width };
inline constexpr int kFxBlocks = 13;  // number of FxBlock values
inline constexpr int kFxBlocksMaster = 8;  // the blocks MASTER FX has, the first eight
using FxOrder = std::array<uint8_t, kFxBlocks>;  // FxBlock numbers in playing order, each once
// The earlier order: the Drive first, then the others in their number's order (the blocks last).
inline constexpr FxOrder kFxOrderDefault = {7, 0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12};
inline constexpr double kFxGateThresholdMin = -80, kFxGateRangeMax = 80;  // dB
inline constexpr double kFxEqDbMax = 15, kFxEqQMin = 0.3, kFxEqQMax = 8;
inline constexpr double kFxEqLowMin = 30, kFxEqLowMax = 600, kFxEqMidMin = 150, kFxEqMidMax = 8000;
inline constexpr double kFxEqHighMin = 1500, kFxEqHighMax = 16000;  // Hz
inline constexpr double kFxCrushBitsMin = 1, kFxCrushBitsMax = 16, kFxCrushDownMax = 64;
inline constexpr double kFxDelayMinMs = 1, kFxDelayMaxMs = 1000, kFxDelayFeedbackMax = 0.95;
inline constexpr double kFxWidthMax = 2, kFxHaasMaxMs = 30;
// The delay lines of the effects (the tracks' Delay pool, the comb, chorus, tape, flanger, Haas and pre-delay rings)
// are sized for at most this host rate: above it (the VST3 validator's 1 234 567.8 Hz), their longest times stop at
// the length of their line instead of the engine asking for about 750 MB, which a 32-bit host cannot give (CI run 570).
inline constexpr double kFxLineRateMax = 384000;
inline constexpr uint8_t kFxNoSolo = 0xff;
// An order where each block plays once: the blocks of `o` in their order, a number out of range or met before
// skipped, then those missing in the default order.
constexpr FxOrder fxOrder(const FxOrder& o) noexcept {
    FxOrder out{};
    bool seen[kFxBlocks] = {};
    int n = 0;
    for (const uint8_t b : o)
        if (b < kFxBlocks && !seen[b]) {
            seen[b] = true;
            out[size_t(n++)] = b;
        }
    for (const uint8_t b : kFxOrderDefault)
        if (!seen[b]) out[size_t(n++)] = b;
    return out;
}
// Settings of a chain of effects; amounts from 0 to 1 (feedbacks from -1 to 1).
struct FxParams {
    FilterType filter = FilterType::Off;
    double cutoffHz = 2000, resonance = 0.2;
    bool phaser = false;
    double phaserRate = 0.5, phaserDepth = 0.7, phaserFeedback = 0.5, phaserMix = 0.5;
    // Sync: one sweep per division of the tempo (an index of kLfoDivisionTicks) instead of the rate in Hz.
    bool phaserSync = false;
    uint8_t phaserDiv = kFxSyncDivDefault;
    bool flanger = false;
    double flangerRate = 0.3, flangerDepth = 0.6, flangerFeedback = 0.5, flangerMix = 0.5;
    bool flangerSync = false;
    uint8_t flangerDiv = kFxSyncDivDefault;
    bool tape = false;
    double drive = 0.3, wow = 0;  // saturation; slow and fast pitch wobble of the tape
    bool chorus = false;
    ChorusMode chorusMode = ChorusMode::Free;
    double chorusRate = 0.8, chorusDepth = 0.5, chorusMix = 0.5;
    bool chorusSync = false;  // Free only, like the rate
    uint8_t chorusDiv = kFxSyncDivDefault;
    bool reverb = false;
    double reverbSize = 0.5, reverbDamp = 0.5, reverbMix = 0.25;
    bool comp = false;
    double thresholdDb = -12, ratio = 4, attackMs = 10, releaseMs = 150, makeupDb = 0;
    DriveType driveType = DriveType::Off;  // the Drive block's curve; Off: no Drive
    double driveAmount = 0.5, driveTone = 0.5, driveMix = 1;
    FxOrder order = kFxOrderDefault;  // the blocks in the order they play (fxOrder makes it whole)
    bool bypass = false;              // the whole chain bypassed, its settings kept
    double compMix = 1;               // Compressor: its share against the dry sound
    // Gate: below Threshold the level falls by Range (80 dB: shut), opening in Attack, closing in Release.
    bool gate = false;
    double gateThresholdDb = -40, gateRangeDb = 80, gateAttackMs = 1, gateReleaseMs = 100;
    // EQ: a low shelf, a peak (its Q) and a high shelf, their gains in dB.
    bool eq = false;
    double eqLowHz = 120, eqLowDb = 0, eqMidHz = 1000, eqMidDb = 0, eqMidQ = 1, eqHighHz = 6000, eqHighDb = 0;
    // Crusher: bits kept (1 to 16) and a sample held for Down samples (1: the host rate), its Mix.
    bool crusher = false;
    double crushBits = 8, crushDown = 4, crushMix = 1;
    // Delay of the track's sound: Time in ms or a division of the tempo (kDelayDivisionBeats), Feedback, Mix, Ping-pong.
    bool delay = false;
    double delayMs = 250, delayFeedback = 0.35, delayMix = 0.3;
    bool delaySync = false, delayPing = false;
    uint8_t delayDiv = 5;  // index of kDelayDivisionBeats (1/8)
    // Width: 0 mono, 1 as it is, 2 twice as wide (the side doubled); Haas: the right side that many ms later.
    bool width = false;
    double widthAmount = 1, haasMs = 0;
    double filterMix = 1, tapeMix = 1;  // the Mix of the Filter and the Tape (point 10)
    uint16_t bypassMask = 0;            // blocks bypassed one by one, their switch kept (bit = FxBlock)
    // Solo of one block (kFxNoSolo: none): the others silent. Never saved: a setting of the editor's moment.
    uint8_t solo = kFxNoSolo;
    // Key of the Compressor: the sound of another track before its effects (-1: its own).
    int8_t sideChain = -1;
    // At least one block is switched on (the engine skips a chain where none is).
    bool any() const noexcept {
        return driveType != DriveType::Off || filter != FilterType::Off || phaser || flanger || tape || chorus ||
               reverb || comp || gate || eq || crusher || delay || width;
    }
    bool operator==(const FxParams&) const = default;
};
using MasterFxParams = FxParams;  // the main output's

// Master FX additions (Indus, 16/11/2026 20:16): the mastering stage after the chain of MASTER FX, in a fixed
// order, EQ, Multiband, Width and Limiter; the return of the send buses (its level, a low and a high cut, the ducking
// of the returns under the dry mix), the pre-delay of the Reverb, the second send bus (a Reverb of its own fed by the
// Send B of the tracks); Compare (A/B): the main output heard without MASTER FX, at the loudness it has with it.
// Ranges of MasterStripParams: frequencies in Hz, gains and levels in dB, times in ms.
inline constexpr double kMasterEqDbMax = 15, kMasterQMin = 0.3, kMasterQMax = 8;
inline constexpr double kMasterLowCutMin = 20, kMasterLowCutMax = 300;
inline constexpr double kMasterLowMin = 30, kMasterLowMax = 600, kMasterMidMin = 100, kMasterMidMax = 10000;
inline constexpr double kMasterHighMin = 1500, kMasterHighMax = 16000;
inline constexpr double kMultiLowMin = 60, kMultiLowMax = 1000, kMultiHighMin = 1000, kMultiHighMax = 12000;
inline constexpr double kMultiGainMax = 12;
inline constexpr double kMonoBassMin = 40, kMonoBassMax = 400;
inline constexpr double kLimitCeilingMin = -12, kLimitLookMin = 0.5, kLimitLookMax = 10;
inline constexpr double kLimitReleaseMin = 10, kLimitReleaseMax = 1000;
inline constexpr double kReturnDbMin = -24, kReturnDbMax = 6;
inline constexpr double kReturnLowCutMin = 20, kReturnLowCutMax = 1000;
inline constexpr double kReturnHighCutMin = 1000, kReturnHighCutMax = 20000;
inline constexpr double kPreDelayMaxMs = 250, kDuckDbMax = 24;
inline constexpr int kMultiBands = 3;  // bands of the multiband compressor
// Settings of the mastering stage (GlobalParams::strip), studio modes only.
struct MasterStripParams {
    // EQ (point 2): a low cut (12 dB per octave), a low shelf, two peaks of their Q and a high shelf.
    bool eq = false, lowCut = false;
    double lowCutHz = 30, lowHz = 100, lowDb = 0, mid1Hz = 400, mid1Db = 0, mid1Q = 1, mid2Hz = 3000, mid2Db = 0,
           mid2Q = 1, highHz = 8000, highDb = 0;
    // Multiband (point 3): three bands split at lowHz and highHz (Linkwitz-Riley, 24 dB per octave), each compressed
    // (its threshold, ratio and gain), the attack and release shared.
    bool multi = false;
    double multiLowHz = 200, multiHighHz = 3000;
    std::array<double, kMultiBands> bandThr{-18, -18, -18}, bandRatio{2, 2, 2}, bandGain{0, 0, 0};
    double multiAttackMs = 10, multiReleaseMs = 150;
    // Width (point 4): the side times width (0 mono, 2 twice as wide); Mono bass: no side below monoBassHz.
    bool width = false, monoBass = false;
    double widthAmount = 1, monoBassHz = 120;
    // Limiter (point 1): the peaks between the samples (four times the rate) kept under the ceiling, the gain lowered
    // over lookMs ahead of them, back in releaseMs.
    bool limiter = false;
    double ceilingDb = -0.3, lookMs = 2, limitReleaseMs = 100;
    // Return of the send buses (points 6 and 7): its level, a low cut and a high cut (their ends: none), the returns
    // ducked under the dry mix by up to duckDb (released in duckReleaseMs), the Reverb's input preDelayMs later.
    double returnDb = 0, returnLowHz = kReturnLowCutMin, returnHighHz = kReturnHighCutMax;
    double preDelayMs = 0, duckDb = 0, duckReleaseMs = 250;
    // Send B (point 8): a second bus, its Reverb (size, damping, level, pre-delay).
    bool reverbB = false;
    double reverbBSize = 0.8, reverbBDamp = 0.5, reverbBMix = 0.3, reverbBPreMs = 20;
    // Compare (point 11): MASTER FX heard or not, at the same loudness.
    bool compare = false;
    // The order of the stages (Indus, 20/11/2026): EQ (0), Multiband (1) and Width (2) as they play, the
    // Limiter always last; masterStageOrder() gives the default back for anything but a permutation.
    std::array<uint8_t, 3> order{0, 1, 2};
    bool any() const noexcept { return eq || multi || width || limiter; }  // a processing block of the stage is on
    bool operator==(const MasterStripParams&) const = default;
};

// The order of the first three stages of the mastering strip, the default for anything but a permutation of 0, 1, 2.
constexpr std::array<uint8_t, 3> masterStageOrder(const std::array<uint8_t, 3>& o) noexcept {
    const bool ok = o[0] < 3 && o[1] < 3 && o[2] < 3 && o[0] != o[1] && o[1] != o[2] && o[0] != o[2];
    return ok ? o : std::array<uint8_t, 3>{0, 1, 2};
}

// The settings of Track FX an LFO can move (Indus, 16/11/2026 07:36), in the order of the chain's blocks by
// default: the block, the name, the setting and its range. Depth in percent on either side: of the range, or of
// `octaves` octaves for a frequency (the rates; the cutoff, 4 octaves like the Cutoff target, through the same path).
struct FxMod {
    FxBlock block;
    const char* name;          // label shown in the LFO's target menu
    double FxParams::*field;   // the setting moved
    double lo, hi;             // its range
    double octaves;  // > 0: moved in octaves, 100 % = that many
};
inline constexpr std::array<FxMod, 39> kFxMods = {{
    {FxBlock::Drive, "Amount", &FxParams::driveAmount, 0, 1, 0},
    {FxBlock::Drive, "Tone", &FxParams::driveTone, 0, 1, 0},
    {FxBlock::Drive, "Mix", &FxParams::driveMix, 0, 1, 0},
    {FxBlock::Filter, "Cutoff", &FxParams::cutoffHz, kFxCutoffMin, kFxCutoffMax, 4},
    {FxBlock::Filter, "Resonance", &FxParams::resonance, 0, 1, 0},
    {FxBlock::Phaser, "Rate", &FxParams::phaserRate, kFxSweepRateMin, kFxSweepRateMax, 3},
    {FxBlock::Phaser, "Depth", &FxParams::phaserDepth, 0, 1, 0},
    {FxBlock::Phaser, "Feedback", &FxParams::phaserFeedback, -1, 1, 0},
    {FxBlock::Phaser, "Mix", &FxParams::phaserMix, 0, 1, 0},
    {FxBlock::Flanger, "Rate", &FxParams::flangerRate, kFxSweepRateMin, kFxSweepRateMax, 3},
    {FxBlock::Flanger, "Depth", &FxParams::flangerDepth, 0, 1, 0},
    {FxBlock::Flanger, "Feedback", &FxParams::flangerFeedback, -1, 1, 0},
    {FxBlock::Flanger, "Mix", &FxParams::flangerMix, 0, 1, 0},
    {FxBlock::Tape, "Drive", &FxParams::drive, 0, 1, 0},
    {FxBlock::Tape, "Wow", &FxParams::wow, 0, 1, 0},
    {FxBlock::Chorus, "Rate", &FxParams::chorusRate, kFxChorusRateMin, kFxChorusRateMax, 3},
    {FxBlock::Chorus, "Depth", &FxParams::chorusDepth, 0, 1, 0},
    {FxBlock::Chorus, "Mix", &FxParams::chorusMix, 0, 1, 0},
    {FxBlock::Reverb, "Size", &FxParams::reverbSize, 0, 1, 0},
    {FxBlock::Reverb, "Damp", &FxParams::reverbDamp, 0, 1, 0},
    {FxBlock::Reverb, "Mix", &FxParams::reverbMix, 0, 1, 0},
    {FxBlock::Comp, "Threshold", &FxParams::thresholdDb, kFxThresholdMin, kFxThresholdMax, 0},
    {FxBlock::Comp, "Ratio", &FxParams::ratio, kFxRatioMin, kFxRatioMax, 0},
    {FxBlock::Comp, "Mix", &FxParams::compMix, 0, 1, 0},
    // the new blocks and the Mix of the Filter and the Tape, after those (their numbers kept).
    {FxBlock::Filter, "Mix", &FxParams::filterMix, 0, 1, 0},
    {FxBlock::Tape, "Mix", &FxParams::tapeMix, 0, 1, 0},
    {FxBlock::Comp, "Makeup", &FxParams::makeupDb, 0, kFxMakeupMax, 0},
    {FxBlock::Gate, "Threshold", &FxParams::gateThresholdDb, kFxGateThresholdMin, 0, 0},
    {FxBlock::Gate, "Range", &FxParams::gateRangeDb, 0, kFxGateRangeMax, 0},
    {FxBlock::Eq, "Low", &FxParams::eqLowDb, -kFxEqDbMax, kFxEqDbMax, 0},
    {FxBlock::Eq, "Mid", &FxParams::eqMidDb, -kFxEqDbMax, kFxEqDbMax, 0},
    {FxBlock::Eq, "Mid freq", &FxParams::eqMidHz, kFxEqMidMin, kFxEqMidMax, 3},
    {FxBlock::Eq, "High", &FxParams::eqHighDb, -kFxEqDbMax, kFxEqDbMax, 0},
    {FxBlock::Crusher, "Bits", &FxParams::crushBits, kFxCrushBitsMin, kFxCrushBitsMax, 0},
    {FxBlock::Crusher, "Down", &FxParams::crushDown, 1, kFxCrushDownMax, 0},
    {FxBlock::Delay, "Feedback", &FxParams::delayFeedback, 0, kFxDelayFeedbackMax, 0},
    {FxBlock::Delay, "Mix", &FxParams::delayMix, 0, 1, 0},
    {FxBlock::Width, "Width", &FxParams::widthAmount, 0, kFxWidthMax, 0},
    {FxBlock::Width, "Haas", &FxParams::haasMs, 0, kFxHaasMaxMs, 0},
}};
inline constexpr int kFxModCount = int(kFxMods.size());  // entries of kFxMods; new ones go at the end (saved indices)
inline constexpr int kFxModCutoff = 3;  // Filter Cutoff: through the cutoff's own modulation (the Cutoff target's)
// Names of the blocks, in the order of FxBlock.
inline constexpr std::array<const char*, kFxBlocks> kFxBlockNames = {
    "Filter", "Phaser", "Flanger", "Tape", "Chorus", "Reverb", "Compressor", "Drive", "Gate", "EQ", "Bitcrusher", "Delay",
    "Width"};
// Whether a block of a chain is on.
constexpr bool fxBlockOn(const FxParams& f, FxBlock b) noexcept {
    switch (b) {
    case FxBlock::Filter: return f.filter != FilterType::Off;
    case FxBlock::Phaser: return f.phaser;
    case FxBlock::Flanger: return f.flanger;
    case FxBlock::Tape: return f.tape;
    case FxBlock::Chorus: return f.chorus;
    case FxBlock::Reverb: return f.reverb;
    case FxBlock::Comp: return f.comp;
    case FxBlock::Drive: return f.driveType != DriveType::Off;
    case FxBlock::Gate: return f.gate;
    case FxBlock::Eq: return f.eq;
    case FxBlock::Crusher: return f.crusher;
    case FxBlock::Delay: return f.delay;
    case FxBlock::Width: return f.width;
    }
    return false;
}
// Whether a block plays: on, not bypassed alone, and the one soloed when one is.
constexpr bool fxBlockHeard(const FxParams& f, FxBlock b) noexcept {
    return fxBlockOn(f, b) && !(f.bypassMask >> int(b) & 1u) && (f.solo == kFxNoSolo || f.solo == uint8_t(b));
}
// Setting `mod` of `f` moved by pct percent, kept in its range.
inline void applyFxMod(FxParams& f, int mod, double pct) noexcept {
    if (mod < 0 || mod >= kFxModCount || !(pct == pct)) return;
    const FxMod& m = kFxMods[size_t(mod)];
    double& v = f.*m.field;
    if (m.octaves > 0) v *= std::exp2(m.octaves * pct / 100);
    else v += (m.hi - m.lo) * pct / 100;
    v = std::clamp(v, m.lo, m.hi);
}

// Filter of a track: its cutoff moved by an envelope of its own, started by each note of the track and released
// when the track holds none (envOct octaves at its top, -4 to +4), by the note played (keyTrack: 1 follows it, the
// cutoff set at C4) and by the LFO's Cutoff target.
inline constexpr double kFxEnvOctMax = 4;
inline constexpr int kSubOctMax = 2;  // sub-oscillator
inline constexpr int kFxEnvMsMax = 5000;  // longest stage of the filter envelope, ms
// Insert (Indus, 03/11/2026 19:36-19:38): how much of the track goes through its chain, 0 (dry) to 1 (all
// through it, the default and what came before), set by the Mixer; a setting of the sound like the chain.
struct TrackFx {
    FxParams fx;
    double envOct = 0;  // depth of the filter envelope, octaves at its top (-kFxEnvOctMax to +kFxEnvOctMax)
    double envAttackMs = 5, envDecayMs = 300, envSustain = 0, envReleaseMs = 200;  // sustain 0 to 1
    double keyTrack = 0;  // 0 to 1
    double mix = 1;       // Insert, 0 to 1
    // Place of the Echo in the CHAIN frame of TRACK FX (Indus, 05/11/2026 20:32), 0 to kFxBlocks (the last, by
    // default), the blocks of `fx.order` in the other places: its repeats are notes of the chip, played before every
    // effect, so its place changes nothing in the sound.
    uint8_t echoPlace = kFxBlocks;
    bool operator==(const TrackFx&) const = default;
};

// Echo of the notes (every mode): each note of the sound is played again `repeats` times, one division of the
// tempo apart (kDelayDivisionBeats, at the tempo of the attack), each time `drop` steps of the 4-bit volume lower,
// on the track `target` (-1: the same one) with the sound of the note. These are notes of the chip: Authentic 3ch
// plays them and the register exports keep them. In 3 channels a repeat takes the channel of the target track only
// while it plays no note of its own (a new note there always wins); in 16 to 64 channels it takes a free voice.
inline constexpr int kEchoRepeatsMax = 8, kEchoDropMax = 15;
struct TrackEcho {
    bool on = false;
    uint8_t division = 5;  // index of kDelayDivisionBeats (1/8)
    uint8_t repeats = 3;   // 1 to kEchoRepeatsMax
    uint8_t drop = 3;      // 4-bit volume steps per repeat, 0 to kEchoDropMax
    int8_t target = -1;    // track of the repeats (0 to kTracks - 1), -1: the track of the note
    bool operator==(const TrackEcho&) const = default;
};

// LFO settings of a sound, described above LfoShape.
struct TrackLfo {
    bool on = false;
    LfoShape shape = LfoShape::Triangle;
    LfoTarget target = LfoTarget::Volume;
    bool sync = false;          // one cycle per division of the tempo, otherwise hz
    double hz = 4;              // kLfoMinHz to kLfoMaxHz
    uint8_t division = 4;       // index of kLfoDivisionTicks (1/4)
    double depth = 4;           // 0 to kLfoDepthMax of the target
    bool retrig = true;         // restarted at each note; Off: free running
    // Start phase, in turns (0 to 1, shown 0 to 359 degrees): where the cycle starts at each note, or with
    // Retrig Off at the start of the playback (the import of a tune whose vibrato runs on from note to note sets it).
    double phase = 0;
    uint8_t fxParam = 0;        // the setting of Track FX it moves (TrackFx): an index of kFxMods
    bool operator==(const TrackLfo&) const = default;
};

// Sound settings of a track, frozen in the voice at the attack (setupVoice of the prototype).
struct TrackPatch {
    bool toneOn = true, noiseOn = false;   // Source: Tone / Noise / Tone+Noise
    bool mono = false;                     // Voicing: Mono = legato with a glideMs slide (32-channel)
    uint8_t noisePeriod = 8;               // R6, 1 to 31
    bool envelopeVolume = false;           // volume driven by the envelope (bit 4 of R8-R10)
    uint8_t volume = 13;                   // 0 to 15
    uint16_t envPeriod = 12800;            // R11-R12 (400 × 32)
    uint8_t envShape = 8;                  // R13
    Generator generator = Generator::Chip;
    double sidRatio = 1.0;                 // pitch of the SID wave = note × ratio (0.25 to 8; 1 plays the note)
    // Own rate of the timer: SID, Sync Buzzer and FM Voice interrupt that many times a second whatever the
    // note (kTimerHzMin to kTimerHzMax, the TMR row moving it in cents); 0: the timer follows the note × ratio.
    double timerHz = 0;
    uint8_t sidMinVolume = 0;              // low volume of the SID wave
    uint8_t digidrumSlot = 0;              // pad played on the keyboard (0 to 7): it plays digiPads[digidrumSlot]
    // Digidrum played by each drum row and pad, 0 to kDigidrumSlotsMax - 1: sample k + 1 by default.
    std::array<uint8_t, kDigidrumPads> digiPads = identityPads();
    double vibratoCents = 0;               // 0 to 200
    double vibratoHz = 6;                  // 1 to 20
    bool vibratoOn = false;                // vibrato On/Off of the track, Off by default
    bool ornamentOn = false;               // the Modulation table (ornament) plays
    uint8_t ornamentLength = 8;            // 1 to kOrnamentSteps (128; 64 before)
    bool ornamentLoop = true;              // Loop, otherwise Hold on the last step
    uint8_t ornamentRate = 1;              // VBL frames per step, 1 to 4
    std::array<int8_t, kOrnamentSteps> ornamentPitch{};    // semitones, -96 to +96 (kOrnamentSemis)
    std::array<uint8_t, kOrnamentSteps> ornamentNoise{};   // 1 = noise on this step
    std::array<uint8_t, kOrnamentSteps> ornamentVolume = filled(15);  // 0 to 15
    // Amplitude of the Modulation grid (Indus, 05/11/2026 16:58-17:11): a multiple of 12 semitones up and down,
    // up to kOrnamentSemis (96; 12, 24, 36 or 48 earlier), never under the steps of the table
    // (ornamentRangeOf). Shown by the editor only: the sound does not use it.
    uint8_t ornamentRange = kOrnamentRangeStep;
    // (Indus, 16/11/2026 20:23): the loop point (Loop: the table goes on from this step, 0 to length - 1, the
    // steps before it played once at the attack); the release part (0: none; n, 1 to length - 1: the held note plays
    // steps 0 to n - 1, looping or holding within them, and its release plays steps n to the end, then the note
    // fades); the NSE and VOL rows' own length (1 to 128) and speed (VBL frames per step, 1 to 4), 0: the table's.
    // A row with a length or a speed of its own runs on its own (Loop from its first step, Hold on its last).
    uint8_t ornamentLoopStart = 0;
    uint8_t ornamentRelease = 0;
    uint8_t ornamentNoiseLen = 0, ornamentNoiseRate = 0;
    uint8_t ornamentVolLen = 0, ornamentVolRate = 0;
    double attackMs = 0, decayMs = 0, sustainPct = 100, releaseMs = 0;  // ADSR: stage times in ms, sustain in %
    bool adsrChip = false;                 // "Chip" ADSR (4-bit volume at the VBL cadence), otherwise "Smooth"
    // Instrument sequences and pitch settings.
    SeqRows rows;
    ChipVibrato chipVib;                   // the vibrato in period units
    uint8_t fixedNote = 60;                // MIDI note of the FIX steps
    double detuneCents = 0;                // detune, -100 to +100
    double analogCents = 0;                // "analog" randomness: offset drawn at each note, 0 to ±50
    bool hardSync = false;                 // square (32-channel) and timer restarted on tied notes too
    uint16_t link = 0;                     // instrument chained at the end of a table in Hold (1 to 4096), 0: none
    uint16_t pitchMatrix = kPitchMatrixDefault;  // pitchBit() bits: which pitch sources drive which targets
    // Timer waves. SID, by its form: Base, the square wave of the prototype (volume of the
    // note, low volume); Square, over sidWaveLen steps (its Steps, 2 to 16) the volume of the note on the first
    // sidWidth of them (1 to Steps - 1), the low volume on the others; Sine, Bounce and Custom, the volumes 0 to
    // 15 of sidWave played one per interrupt over sidWaveLen steps, scaled by the volume of the note. Each form keeps
    // the settings of the others. Sync Buzzer: R13 shapes written in turn at each restart (buzzLen from 1 to 16); a step
    // at 0, or buzzLen at 0: the shape of the track; kBuzzHold: no restart at that step.
    std::array<uint8_t, kSidWaveSteps> sidWave{};  // volumes 0 to 15 of the drawn forms
    uint8_t sidWaveLen = kSidSquareSteps;          // Steps, 2 to 16
    SidForm sidForm = SidForm::Base;
    // Sine and Bounce (24/10/2026): the bars stay a Sine-SID of sidWavePeriod bars (2 to 16) at
    // sidWavePhase (0 to 15), which a bar moved changes (sineSidWavePhase). Read by the editor only: the engine
    // plays sidWave.
    uint8_t sidWavePhase = kSidWavePhase;
    uint8_t sidWavePeriod = kSidWavePeriod;
    uint8_t sidWidth = kSidWidth;  // width of the Square, in steps
    std::array<uint8_t, kBuzzSteps> buzzShapes{};  // R13 shape per step; 0: the track's; kBuzzHold: no restart
    uint8_t buzzLen = 0;                           // steps used, 0 to 16 (0: the track's shape only)
    // Buzzer FM (Indus, 11/11/2026 09:20): each step of the Sync Buzzer also plays the envelope period that
    // many semitones above the track's (0 to kFmSemitoneMax, as the Semitones of the FM Voice: the period ×
    // fmSemitoneFactor / 65536, rounded down), a Hold step too (the envelope runs on at that period); 0: the track's.
    std::array<uint8_t, kBuzzSteps> buzzSemis{};
    // Sync square (Indus, 11/11/2026 09:20): a Chip Voice whose square a timer restarts at each interrupt
    // (the tone edge turned over and its count started again, as the Atari's "square-sync"). The timer runs like the
    // SID's: the note × sidRatio, or its own rate (timerHz).
    bool syncSquare = false;
    // Timer B of the Sync Buzzer (Indus, 11/11/2026 14:34): a second timer, at the rate of the first moved
    // by buzzBCents (-kBuzzBCentsMax to +kBuzzBCentsMax), whose interrupts restart the envelope with their own shape
    // (buzzBShape, 0 to 15), as two MFP timers that write R13 (Tao's mOdulator, LSL's Morphonic Lab XI).
    bool buzzB = false;
    uint8_t buzzBShape = 0xE;
    float buzzBCents = 0;
    // FM Voice: indices in kFmMultiples played one per interrupt over fmWaveLen steps (1 to 16); the note,
    // then its octave, by default.
    std::array<uint8_t, kSidWaveSteps> fmWave = fmDefault();
    uint8_t fmWaveLen = 2;
    // Its scale: Ratios plays fmWave, Semitones fmSemi (0 to kFmSemitoneMax semitones above the note per step,
    // the note then its octave by default), each keeping its own wave; Steps (fmWaveLen) is shared.
    FmScale fmScale = FmScale::Ratios;
    std::array<uint8_t, kSidWaveSteps> fmSemi = fmSemiDefault();
    // Buzzer. Tuned envelope: the envelope period follows the note, the envelope plays the note ×
    // envRatioN / envRatioD (1 to 16), shifted by envFineCents (±100); envPeriod is no longer read. YM Pad: under
    // the envelope, the tone goes to period 0 (about -6 dB, a TTrak trick).
    bool envTuned = false;
    uint8_t envRatioN = 1, envRatioD = 1;
    double envFineCents = 0;
    bool ymPad = false;
    // DMA sample played, 0 to kDmaSlotsMax - 1; -1: the one of the rank of the track (DMA track
    // n: sample n in 3-channel mode, track n: sample ((n - 1) modulo 8) + 1 in 32-channel mode).
    int16_t dmaSlot = -1;
    TrackLfo lfo;                          // LFO 1
    TrackLfo lfo2;                         // LFO 2, off by default
    TrackEcho echo;                        // echo of the notes: repeats played by the chip
    // Articulation. glideMs: the slide of a Mono track from the held note to the new one in 16 to 64 channels
    // (0 to kGlideMsMax, 0: no slide). sweepSemis: the note starts that many semitones away (-kSweepSemisMax to
    // +kSweepSemisMax, 0: no sweep) and comes back to its pitch in a straight line over sweepMs (1 to kSweepMsMax), one
    // step per replay tick like the table. attackNoise: noise added on the first replay ticks of the note (0 to
    // kAttackNoiseMax). vibDelayMs: no vibrato before that time (0 to kVibDelayMsMax).
    uint16_t glideMs = kGlideMsDefault;
    int8_t sweepSemis = 0;
    uint16_t sweepMs = kSweepMsDefault;
    uint8_t attackNoise = 0;
    uint16_t vibDelayMs = 0;
    TrackFx fx;  // effects of the track, 16 to 64 ch
    // Sub-oscillator, 16 to 64 ch: a square subOct octaves below the tone (0: off, 1 or 2), divided from it,
    // at the 4-bit volume subVolume; Chip Voice, SID Voice and FM Voice.
    uint8_t subOct = 0;
    uint8_t subVolume = 12;
    bool operator==(const TrackPatch&) const = default;

    // Default FM waves: the note and its octave alternating, as ratio indices and as semitones.
    static constexpr std::array<uint8_t, kSidWaveSteps> fmDefault() {
        std::array<uint8_t, kSidWaveSteps> a{};
        for (size_t i = 0; i < a.size(); ++i) a[i] = uint8_t(i % 2 ? kFmOctave : kFmNote);
        return a;
    }
    static constexpr std::array<uint8_t, kSidWaveSteps> fmSemiDefault() {
        std::array<uint8_t, kSidWaveSteps> a{};
        for (size_t i = 0; i < a.size(); ++i) a[i] = uint8_t(i % 2 ? kFmOctaveSemitones : 0);
        return a;
    }

private:
    static constexpr std::array<uint8_t, kOrnamentSteps> filled(uint8_t v) {
        std::array<uint8_t, kOrnamentSteps> a{};
        for (auto& x : a) x = v;
        return a;
    }
    static constexpr std::array<uint8_t, kDigidrumPads> identityPads() {
        std::array<uint8_t, kDigidrumPads> a{};
        for (int k = 0; k < kDigidrumPads; ++k) a[size_t(k)] = uint8_t(k);
        return a;
    }
};

// The smallest amplitude of the Modulation grid that holds every step of the table, those past its length included:
// a multiple of 12, from 12 to kOrnamentSemis (96).
constexpr int ornamentRangeNeed(const TrackPatch& p) noexcept {
    int high = 0;
    for (const int8_t v : p.ornamentPitch) high = std::max(high, v < 0 ? -int(v) : int(v));
    const int need = (high + kOrnamentRangeStep - 1) / kOrnamentRangeStep * kOrnamentRangeStep;
    return std::clamp(need, kOrnamentRangeStep, kOrnamentSemis);
}
// The amplitude the grid shows: the one chosen, rounded up to the menu's, never under what the table needs (an import
// or a loaded sound widens it).
constexpr int ornamentRangeOf(const TrackPatch& p) noexcept {
    const int chosen = (int(p.ornamentRange) + kOrnamentRangeStep - 1) / kOrnamentRangeStep * kOrnamentRangeStep;
    return std::max(std::clamp(chosen, kOrnamentRangeStep, kOrnamentSemis), ornamentRangeNeed(p));
}

// A row of the arpeggio's steps, every step at v.
constexpr std::array<uint8_t, kArpSteps> filledSteps(uint8_t v) noexcept {
    std::array<uint8_t, kArpSteps> a{};
    for (auto& x : a) x = v;
    return a;
}

// Arpeggio of a track. The arpeggio played on the keyboard takes that of the focused track (sendArp of the prototype).
struct TrackArp {
    bool on = false;
    double rateHz = 50;            // 4 to 200
    bool track = false, land = false;  // arpeggio of the sequencer tracks
    ArpMode mode = ArpMode::Up;
    uint8_t octaves = 1;           // 1 to 4 (no effect in Table mode)
    std::array<int8_t, kArpSteps> table = {0, 4, 7};  // -12 to +24
    uint8_t length = 3;            // 1 to 16
    // Direction of the octaves; Latch: the notes stay held once the keys are up, until a new chord; Key sync:
    // each key pressed starts the arpeggio again from its first step (off: it keeps its place); Swing: the even steps
    // late by 0 to 75 % of a step, while the arpeggio follows the tempo (Sync, MIDI ext). Per step (the position of
    // the arpeggio modulo `length`, in every mode): volume 0 to 15 (0: silent), gate 10 to 100 % of the step (100:
    // the note held to the next one), ratchet 1 to 4 notes in the step.
    ArpOctDir octDir = ArpOctDir::Up;
    bool latch = false, keySync = true;
    uint8_t swing = 0;
    std::array<uint8_t, kArpSteps> vol = filledSteps(15), gate = filledSteps(100), ratchet = filledSteps(1);
    bool operator==(const TrackArp&) const = default;
};

// Mixer of a track: applied live to the voices that sound.
struct TrackMix {
    bool enabled = false;          // track active (tab); the prototype activates track 1 at start
    double level = 0.75;           // 0 to 1
    double pan = 0;                // -1 to 1 (32-channel only: the 3-channel mode is mono like the ST)
    bool mute = false, solo = false;
    double send = 0;               // send to the delay, 0 to 1, after the fader and the pan
    // Right side of a stereo DMA sample: its own fader (levelR, unless link: level), mute and solo. The left
    // side and any other sound take level, mute and solo.
    bool link = true;
    double levelR = 0.75;
    bool muteR = false, soloR = false;
    // A DMA track has a right side of its own, the other generators being mono (Indus, 31/10/2026 16:56);
    // Mono takes it away: one fader, mute and solo, the sides of a stereo DMA sample mixed.
    bool mono = false;
    // The send taken before the fader: the same whatever the level, silent while the track is not heard.
    bool sendPre = false;
    // Send B (Master FX, Indus 16/11/2026 20:16): to the second send bus, taken after the track's own effects
    // and its fader, 0 to 1.
    double sendB = 0;
};

// Sequencer settings of a track.
struct TrackSeq {
    double gate = 0.5;     // duration of a one-step note, as a fraction of the step (GAT row: value of the step)
    int length = 0;        // own length of the track (polymetry), 0 = that of the pattern
    // Division of its steps (polymetry 2): -1 the resolution of the Song, otherwise an index of kStepsPerBeat;
    // a step of the track then lasts kStepsPerBeat[resolution] / kStepsPerBeat[division] steps of the Song.
    int division = -1;
    int octave = 3;        // octave of the track (seqOct): octave code 0 of the notes, note of the drums
    // Polymetry: the step the track starts its loop from (its phase, 0 to its length - 1), and when its loop
    // starts again from there: SeqRestart.
    int phase = 0;
    int restart = 0;
    int stepVol = 0;  // StepVol
};

// Step volume of a track (Indus, 04/12/2026 11:37): that of the project (Settings > Engine > REPLAY),
// or its own, Subtracted or Scaled.
enum class StepVol : uint8_t { Project, Subtracted, Scaled };
inline constexpr int kStepVols = 3;
// Whether VOL takes steps off the track's notes: its own Step volume, else the project's.
inline bool stepVolSubtracts(bool project, int stepVol) noexcept {
    return stepVol == int(StepVol::Subtracted) || (stepVol != int(StepVol::Scaled) && project);
}

// When a track's loop starts again from its first step (polymetry): from the Play only (it runs on across the
// patterns and the Song's entries), at each entry of the Song, or at each start of the pattern played (its repeats
// and loops too).
enum class SeqRestart : uint8_t { Play, SongEntry, Pattern };
inline constexpr int kSeqRestarts = 3;

// All the settings of a track (Engine::setTrack).
struct TrackParams {
    TrackPatch patch;
    TrackArp arp;
    TrackMix mix;
    TrackSeq seq;
};

// Instrument of the project: the complete sound of a track (sound and arpeggio), played by the steps of
// a melodic track whose INS row names it. The generator is the user's: in 3-channel mode, a generator that the
// track cannot play (Digidrum on a channel of the chip) leaves the track its own.
struct Instrument {
    bool used = false;
    TrackPatch patch;
    TrackArp arp;
};
using InstrumentBank = std::array<Instrument, kInstruments>;
// Number of the sound heard by the Patches window's Alt+click, past the project's instruments: a preview
// plays it like an instrument (Engine::setAudition).
inline constexpr int kAuditionIns = kInstruments + 1;

inline constexpr int kCutFadeMsDefault = 5, kCutFadeMsMax = 100;  // Fade of the CUT, in ms

// The tone periods of a tune's own table of notes (Indus, 03/12/2026): a replay routine has its table, whose
// periods are not the rounded ones of equal temperament (an octave above period 2670 is 1336 in one, 1335 computed),
// so that an imported tune needed a period offset that changed from note to note. With a table, a whole semitone
// plays its period of the table, and a pitch between two semitones the period of the semitone below scaled, as
// STYMREPL reads its own tables. clockHz: the chip clock the periods are for (0: no table, equal temperament); at
// another clock (a PSG of Multi-PSG) they are scaled.
struct NoteTable {
    std::array<uint16_t, 128> period{};
    double clockHz = 0;
    // Settings > Note table on Equal (Indus, 03/12/2026): the table kept with the project and not played, the
    // notes in equal temperament from Tuning A4; Imported plays it again.
    bool equal = false;
    bool has() const noexcept { return clockHz > 0; }
    bool on() const noexcept { return has() && !equal; }
    bool operator==(const NoteTable&) const = default;
};

// Settings of the whole engine (Engine::setGlobal): voice mode and machine, output levels, replay tick, keyboard
// playing, arpeggio clock, sequencer and slides.
struct GlobalParams {
    VoiceMode mode = VoiceMode::Studio16;
    // Machine: STE adds the DMA sound (in 3-channel mode a DMA track after those of the YM, one per STE
    // now, eight before; DMA type possible on any track in 32-channel mode); ST, that of the prototype, has
    // none. The STE machines in Multi-PSG: a mask, bit k for chip k an STE with its DMA track
    // (steMaskOf); 0: ST. Bit kSteMix asks for the 68000's sample mix on chip 1.
    int ste = 0;
    // The ST trackers' replay (Indus, 05/11/2026 10:54-11:06): with ste set, the DMA tracks of the 3-channel
    // modes no longer sound as the STE's DMA; they are mixed in software and the mix is played by the three voices of
    // chip 1 through a table of three volumes per level, ymMixHz times a second, as an ST plays a module. ymMix: the
    // main volume, as MVOL of WizzCat's replay: each channel adds its byte × 64 / ymMix (at full volume) to the level
    // of the table, 0 to 255 around 128, clipped at its ends; 0 off. The YM/MOD Player's module on the ST. ymTable:
    // the table played.
    uint16_t ymMix = 0;
    uint32_t ymMixHz = kYmMixHzDefault;  // kYmMixHzMin to kYmMixHzMax
    YmTable ymTable = YmTable::Computed;
    double master = 1.0;                 // main output level (Master), 0 to 1
    // Second Master (seventh DAW test), that of Master while they are linked: the right output where it is
    // stereo (16 to 64 channels, 3 channels with the STE), with the balance, -1 (left only) to +1 (right only); chip 2
    // in 2x3 channels (no balance there). The mono output of 3 channels with the ST and the YM Player take Master.
    double master2 = 1.0, masterPan = 0;
    // Master Mono: the stereo outputs carry the mean of their two sides, before the Masters and the balance.
    bool masterMono = false;
    // The YM voices in stereo (Indus, 05/12/2026 16:03-16:07), as the ST's stereo modification: in the
    // 3-channel modes, each chip's voices A, B and C placed from left to right (ymStereo 1, ABC) or A, C, B (2, ACB),
    // ymWidth % apart (0 to 100); 0 mono, as an ST. The outputs then stereo, ST included; not in the .SYR. One
    // setting per PSG (Indus, 05/12/2026 20:37: « cette option est par PSG »), element k for chip k.
    std::array<uint8_t, kMaxChips> ymStereo{};
    std::array<uint8_t, kMaxChips> ymWidth = [] {
        std::array<uint8_t, kMaxChips> a{};
        a.fill(100);
        return a;
    }();
    bool ymStereoAny() const noexcept {
        for (uint8_t s : ymStereo)
            if (s != 0) return true;
        return false;
    }
    // The level of each PSG of Multi-PSG before the Master: its strip's Level, 0 when muted or outside a
    // solo; 1 elsewhere. chipGainR: the right side's, where the outputs are stereo (an STE: L, R and balance).
    std::array<float, kMaxChips> chipGain = [] {
        std::array<float, kMaxChips> a{};
        a.fill(1.0f);
        return a;
    }();
    std::array<float, kMaxChips> chipGainR = chipGain;
    bool softClip = true;                      // tanh saturation of the output, like the prototype
    DelayParams delay;                         // audio delay fed by the tracks' sends, 16 to 64 ch
    MasterFxParams fx;                         // MASTER FX: effects chain of the main output
    MasterStripParams strip;                   // mastering stage after MASTER FX, send returns, Send B
    uint32_t vblHz = 50;                       // replay tick, whole: 50, 60, 71, 100 or 200 Hz (files, exports)
    // The replay tick played, in frames per 1000 s: 50 Hz PAL 50000, 59.96 Hz NTSC 59960, 71.2 Hz Mono 71200
    // (Indus, 06/11/2026 03:47); 0: vblHz × 1000.
    uint32_t vblMilliHz = 0;
    // Frames played (Indus, 03/12/2026): with the Ticks timing, the replay routine plays framesPlayed of
    // every framesOf VBL frames and holds the others, as the routines that skip frames to set their tempo (13 of 16);
    // the sequence and the sounds wait together, the chip sounds on. A count of framesPhase and of framesPlayed
    // more at each frame: the frame is played when it reaches framesOf, which it then loses. 0 of 0, or as many
    // played as there are: every frame.
    uint8_t framesPlayed = 0, framesOf = 0, framesPhase = 0;
    bool framesOn() const noexcept { return framesPlayed >= 1 && framesPlayed < framesOf; }
    // The phase a routine can start from: the first frame is always played.
    uint8_t framesStart() const noexcept {
        return uint8_t(std::clamp<int>(framesPhase, framesOf - framesPlayed, framesOf - 1));
    }
    // The VBL frame of replay tick k, counted from the frame of tick 0.
    // The share of the VBL frames the replay plays: the ticks per second are the VBL frequency times it.
    double framesRatio() const noexcept {
        return timing == SeqTiming::Ticks && framesOn() ? double(framesPlayed) / double(framesOf) : 1.0;
    }
    uint64_t frameOfTick(uint64_t k) const noexcept {
        if (!framesOn()) return k;
        return ((k + 1) * framesOf - framesStart() + framesPlayed - 1) / framesPlayed - 1;
    }
    // Settings > Step volume (Indus, 03/12/2026): in Authentic 3ch and Multi-PSG, the VOL of a step takes
    // 15 - VOL steps off the 4-bit volume of each frame of its note, after its table and its Chip ADSR, floor 0, as
    // the replay routines of the Atari lower a note (Subtracted, true); false (Scaled): VOL scales the level of the
    // track, the 4-bit volume the nearest in decibels. The level of the track and the velocity stay in
    // decibels; VOL of the drum and DMA tracks, and every VOL in 16 to 64 ch, stay scaled.
    bool volSubtract = true;
    // Frequency of A4, from which every note is tuned (kA4MinHz to kA4MaxHz of Pitch.h).
    double a4Hz = 440.0;
    // The tune's own table of note periods; off: every note from a4Hz.
    NoteTable noteTable;
    // Channel taken by the Digidrum track of each chip (0 = A), C by default; one per chip.
    std::array<uint8_t, kMaxChips> digidrumChannel = defaultDigidrumChannels();
    // Digidrum priority (Indus, 09/12/2026 04:12): in Authentic 3ch and Multi-PSG, when a hit of the
    // Digidrum track and a note of a channel track fall on the same row of the Song on the same channel, the hit
    // plays (false, Digidrum: the hit takes the channel) or the note does (true, Note: the hit is left out). The
    // Replay BIN and STYMREPL alike (flag of the .SYR's +51).
    bool digiNoteFirst = false;
    int focusTrack = 0;                        // track played on the keyboard
    bool layer = false;                        // the focused track and every active track in layers
    TimerMode timer = TimerMode::Mfp;          // timer effects quantised by the MFP, or continuous (Free)
    VelocityMode velocity = VelocityMode::Accent;
    // MIDI expression: what the bend, the wheel, the pressure and the MPE slide drive; the semitones of a bend
    // at its end (Bend range: the whole way of the Volume target); the vibrato of the others at their top, in cents
    // (Wheel depth).
    BendTarget bendTarget = BendTarget::Pitch;
    double bendRange = 2;
    ExpressTarget wheelTarget = ExpressTarget::Vibrato;
    ExpressTarget aftertouch = ExpressTarget::Vibrato;
    SlideTarget mpeSlide = SlideTarget::Volume;
    double expressCents = 50;
    uint32_t irqJitterCpuCycles = 0;           // interrupt jitter in 68000 cycles (0 = none); amplitude TO CONFIRM
    ArpClock arpClock = ArpClock::Hz;
    // Half pulses (48 per quarter note) per arpeggio step: 48, 24, 16, 12, 8, 6, 4, 3 or 2 (1/4 to 1/64, Tick),
    // MIDI clock or Tempo; the half pulse makes 1/64 possible.
    uint8_t arpDivision = 12;
    // Sequencer.
    SeqClock seqClock = SeqClock::Internal;
    double tempo = 120;                        // BPM of the song (Free run)
    double swing = 50;                         // 50 to 75 % (ignored with the MIDI clock)
    uint8_t resolution = 2;                    // kStepsPerBeat (1/16 by default)
    SeqTiming timing = SeqTiming::Bpm;
    uint8_t speed = 6;                          // Ticks: ticks per row (1 to kSpeedMax)
    uint8_t grooveLength = 1;                   // Ticks: length of the groove (1 to kGrooveSteps)
    std::array<uint8_t, kGrooveSteps> groove{}; // Ticks: ticks added to row n (n modulo the length)
    bool loop = true;                          // loop of the pattern, or of the Song
    // Loop from (Indus, 07/12/2026 03:32): at its end the Song plays again from its start rather than its loop
    // point, while listening only (the exports have their own Loop from; the SNDH and STYMREPL keep the loop point).
    bool songFromStart = false;
    bool songMode = false;                     // playback of the Song
    // The sequencer can play (Studio view); off in the Synth view: Play, MIDI Start and the host transport
    // leave the patterns silent, and a playback in progress stops.
    bool sequencer = true;
    uint8_t sigNum = 4, sigDen = 4;            // time signature (metronome beats); in Host sync, that of the host
    bool metronome = false;                    // beep on each beat, higher on the first beat of the bar
    uint8_t metronomeLevel = 100;              // its level, 0 to 100 %
    bool quantizeVbl = false;                  // Quantize to VBL: notes and sequencer steps on frame boundaries
    // Fade of the Note cut box: a CUT (Cxx, the CUT row of the drums, the end of a drum hit) fades out in 5 ms in 16
    // and 32 channels instead of the prototype's cut (Indus, 30/10/2026 03:31-03:35).
    bool cutFade = false;
    // Its length in milliseconds, 1 to kCutFadeMsMax, 5 by default (Indus, 01/11/2026 11:26).
    uint8_t cutFadeMs = kCutFadeMsDefault;
    uint16_t scaleMask = 0;                    // scale of the "Scale-locked" slides (12 bits, 0 = none)
    uint8_t scaleRoot = 0;                     // tonic, 0 = C; bit n of scaleMask: n semitones above it
    std::array<float, kSlideTablePoints> slideTable = linearTable();  // "Custom" curve

private:
    static constexpr std::array<float, kSlideTablePoints> linearTable() {
        std::array<float, kSlideTablePoints> a{};
        for (int i = 0; i < kSlideTablePoints; ++i) a[size_t(i)] = float(double(i) / (kSlideTablePoints - 1));
        return a;
    }
};

// Configuration fixed at preparation (allocations): clock, host rate, output chain.
// The machine of a chip of Multi-PSG (Indus, 08/11/2026 14:23 and 14:25): its clock and its output chain.
struct MachineConfig {
    ymcore::MasterClock clock{};
    ymcore::BoardChain chain = ymcore::BoardChain::Raw;
};
// Everything that needs a new prepare() when it changes (Engine::prepare).
struct EngineConfig {
    ymcore::RenderConfig render;   // clock, LFSR, host rate, output mode, board filters
    uint64_t seed = 1;             // seed of the random draws (Random arpeggio, Random walk, jitter)
    uint64_t trackOutputs = 0;     // separate outputs prepared: bit n = track n (Outputs::track)
    // One machine per chip: with perMachine, chips 1 to 15 take the clock and the chain of machines[k] (chip
    // 0 always render's, the clock of the time base); the outputs of the DMA sound and of the separate tracks are
    // prepared for the layout layoutMode, layoutSte (a new engine when it changes while the machines differ).
    bool perMachine = false;
    std::array<MachineConfig, kMaxChips> machines{};
    VoiceMode layoutMode = VoiceMode::Studio16;
    int layoutSte = 0;
};

}  // namespace stym::ymengine
