// STYM2149 — plugincore: non-automatable state and binary format of the plugin state
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The state saved by the host (STYM2149_SPEC.md §7) = parameter values + non-automatable state: track settings that
// the parameters do not carry, Chipdrum kit, Digidrum samples, sequencer (patterns, Song, settings), project
// instruments, register recorder take.
//
// Format v1, little-endian:
//   "STYM", u16 version, u16 flags, then chunks: fourcc, u32 length, content. Flags, bits 0 to 3: kind of the
//   content (StateKind): 0 the host's state or a project file, 1 a pattern, 2 a Song, 3 a Chipdrum kit. Flag
//   bit 4: the chunks packed with deflate after a u32 of their unpacked size; the other bits are reserved
//   (0). The binary files of the File menu use this format (docs/FILE_FORMAT.md).
//   PARM: u32 count, then per parameter that differs from its default u16 length, UTF-8 id, f32 plain value.
//   TRKX: u8 count of the tracks that differ from a new project's, then per track u8 number, u32 length and its
//         fields (see State.cpp; i8 DMA sample at the end of the track, -1 depending on the position:
//         then i16 DMA sample, 0 to 126, and 8 × u8 Digidrum of each drum row, when one of them is not the default).
//   GLBX: global fields outside the parameters.  KIT : 8 × 5 f64.  DIGI: u8 count, then per slot u32 sample count
//   and the 4-bit values, two per byte (low nibble first). The slot counts of DIGI, DMAS and DIGS go up to 255
//   (255 earlier, 127): eight at least, then up to the last slot used.
//   NAME (only if a track is named): u8 count, then per track u8 length and the name in ASCII.
//   TINS (only if a track has an instrument): u8 count, then per track u16 instrument (slot + 1, 0 none).
//   SEQS: sequencer settings: u8 clock (0 Free run, 1 MIDI, 2 Host sync), u8 resolution (RESOS), u8 flags
//         (1 loop, 2 Song, 4 metronome, 8 Quantize to VBL, 16 Fade of CUT, 32 Loop from Start, 64 Digidrum priority
//         Note), u8 numerator and u8 denominator of the time signature,
//         u8 current pattern, u8 displayed bank, 32 × u8 last pattern of each bank, 8 × u32 patterns created
//         (bit n of word w = pattern 32w + n; 4 banks and one u32 earlier), then u8 track count and per track u8 octave (seqOct) and u16 own length; then u8 level of the
//         metronome, 0 to 100 % (100 when absent), u8 length of the fade of a CUT (5 when absent), u8
//         division of the arpeggio in half pulses (12 when absent).
//   PATN: u16 count (u8 earlier), then per created pattern u8 number, u32 length and its content: u16 steps, u8 count of
//         non-empty tracks, then per track u8 number, u8 row count and per row u8 id (order of ymseq::Row up to TON,
//         then 16 + 3 × chord voice + 0 note, 1 octave, 2 duration, then 31 INS and 32 CMD), u16 cell count
//         and per cell u8 step and i16 value (only the cells that differ from the empty value are written; CMD:
//         letter × 256 + parameter); after the tracks, only when the pattern holds a tempo, its BPM row:
//         u16 cell count and per cell u8 step and u8 BPM.
//   SONG: u16 entry count, then per entry u8 pattern, u16 repeats, u16 tempo (0: the tune's).
//   SNGX (only if an entry is special or marks the restart): u16 entry count (that of SONG, otherwise
//         the chunk is ignored), then per entry u8 kind (0 Pattern, 1 Rest, 2 Note-off, 3 Loop), u16 argument
//         (length in steps, or entries replayed by the jump), u8 flags (1: restart point; the others, and what
//         follows them: writeEntryFlags in State.cpp).
//   INST (only if an instrument exists): u16 count, then per instrument u16 slot (0 to 4095), u32 length
//         and the instrument in compact JSON, in the format of a Patches library entry (name included).
//   TSEQ (only if a track has instrument sequences): u8 count, then per track u8 number, u32 length,
//         the PER (128 × i8), NP, MIX, GEN and FIX rows (128 × u8 each), the ENV row (128 × i8), u8 fixed note, f64 detune and f64 analog
//         randomness in cents, u8 hard sync, u8 chained instrument, u16 pitch matrix; then the timer waves:
//         u8 step of the SID wave, 16 × u8 volumes, u8 step of the Sync Buzzer, 8 × u8 R13 shapes; then the
//         buzzer: u8 tuned envelope, u8 N, u8 D, f64 fine tune in cents, u8 YM Pad; then the LFO:
//         u8 on, u8 shape, u8 target, u8 sync, f64 rate (Hz), u8 division, f64 depth, u8 retrigger; then
//         the echo of the notes: u8 on, u8 division, u8 repeats, u8 drop, i8 target track (-1: its own);
//         then u8 Sine button of the SID wave lit, u8 phase of its sine (0 to 15),
//         u8 period of its sine (2 to 16 bars), u8 width of the square wave (1 to 15 sixteenths).
//         Written for a track whose sequences, waves, buzzer, LFO or echo differ from the default.
//   TIMG (only when not default): rate of the sequencer lines: u8 timing (0 BPM, 1 Ticks), u8 speed
//         (ticks per line), u8 groove length, 16 × u8 ticks added to the lines.
//   DMAS (only when not default): STE DMA bank: u8 slot count, then per slot u8 rate (0-3), u8 stereo,
//         u8 root note, u8 loop, u32 byte count and the signed bytes (interleaved in stereo).
//   DIGS (only when not default): Digidrum editor: u8 slot count, then per slot u8 name length and the
//         name, f64 rate (Hz), u8 root note, f64 fine tune (cents), u8 loop, u32 start and u32 end of the loop, u8
//         conversion (0 Linear, 1 YM levels), u32 byte count and the signed 8-bit source. The played 4-bit values
//         stay in DIGI.
//   RECD (only if a take exists): register recorder take (Recorder.h): u8 chip, u32 replay tick (Hz),
//         u64 and u32 chip clock (numerator, denominator), u32 frame count, then per frame 14 × u8 registers R0 to
//         R13, u8 flags (1: R13 written; 2, 4, 8: start of the effect of channels A, B, C), and per channel u8
//         generator of the timer effect (255: none), u8 value, u8 prescaler and u16 data of the MFP timer.
//   RSYN (only if a frame of the take carries a Zxx): u32 count, then per entry u32 frame and u8 value of the
//         Zxx; kept apart so that RECD keeps its frame size for older versions.
//   STEM (only when not default): u8 memory of the Atari for the samples (index of kSteRamKb).
//   TGTF (only when one is set): u8 target format (plugincore/TargetFormat.h: 1 maxYMiser, 2 TTrak,
//         3 YM-Tracker, 4 Arkos Tracker; 0, None, when absent).
//   SLOT (only when not default): u8 slots of the instruments, u8 of the Digidrums, u8 of the DMA samples
//         (1 to 255 each; 127 when absent).
//   Later chunks, each written only when it differs from its default (field layouts: the writer functions of
//   State.cpp and, for most, docs/FILE_FORMAT.md): TCOL track colours; TARP arpeggio settings of the tracks;
//   PTNM names and colours of the patterns; SESS the Session view (launch quantize, flags, the
//   clip of each track, the patterns that follow); SNGS the Songs of the project and AUTO their
//   automation curves; STFX effects of the FX and SND cells; DGCH the ST channel of each Digidrum;
//   DGLP the loop start and end of each Digidrum; TAGS headers of the exported tune; PROG
//   the host program; VIEW the editor's view; RFMW and RFMS the FM Voice steps of the recorder take
//   (state only).
// Reading: unknown chunks ignored, unknown parameters ignored, missing parameters at their default, values clamped,
// fields missing at the end of a track at their default; a more recent version refused (the state is not touched).
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/Digidrum.h"
#include "plugincore/HeapArray.h"
#include "plugincore/Parameters.h"
#include "plugincore/Recorder.h"
#include "plugincore/SharedSamples.h"
#include "plugincore/SteMemory.h"
#include "ymengine/Dma.h"
#include "ymengine/DrumKit.h"
#include "ymengine/Params.h"
#include "ymseq/Project.h"

namespace stym::plugin {

// Version written in the header; decodeState refuses a higher one. New fields go in new chunks or at the end of a
// chunk (read only when present), so the version has not needed to change.
inline constexpr uint16_t kStateVersion = 1;
// Header: "STYM", u16 version, u16 flags. Bit 4 of the flags: the chunks after the header are packed with
// deflate, preceded by their unpacked size (u32), which is at most kStateUnpackedMax.
inline constexpr size_t kStateHeader = 8;
inline constexpr int kStateDeflated = 0x10;
inline constexpr uint32_t kStateUnpackedMax = 256u << 20;

// Non-automatable settings. In `tracks` and `global`, the fields carried by parameters are ignored (Mapping.h):
// only the ornament, the arpeggio (Track, Land, mode, octaves, table, length) and the Digidrum slot of the tracks,
// the channel stolen by the Digidrum track, the scale and curve of the slides, and the sequencer settings (clock,
// resolution, loop, Song, time signature, metronome, Quantize to VBL) count. The sequencer settings of the tracks
// (octave, own length) come from `seq.tracks` (sanitize copies them into `tracks[].seq`); the gate of the tracks is
// the tNN_gate parameter (Project::tracks[].gate is not saved).
// Project instrument: the sound of a track stored under a name, what a library patch carries
// (plugincore/Instruments.h): sound and arpeggio (generator chosen by the user, without the roles of the 3-channel
// mode), level and gate of the track, kept to load it back into a track or store it in the library.
struct Instrument {
    bool used = false;
    std::string name;  // 16 printable ASCII characters at most
    ymengine::TrackPatch patch;
    ymengine::TrackArp arp;
    double level = 0.75, gate = 0.5;
    bool operator==(const Instrument&) const = default;
};

// The project's header (Indus, 20/11/2026 03:37): title, author(s), year, group, comment, ripper and converter,
// at the head of a STYM2149 project file (chunk INFO, written first), edited in Projects > Project info and filled by
// an import from the tune's own headers. They are also the headers of the exported tune (Indus, 12/11/2026 01:53):
// the SNDH's TITL, COMM (composer), RIPP, YEAR, CONV and !# (default subsong, 1-based), the YM6's song name
// and author. Empty: the export's defaults ("STYM2149 song", converter "STYM2149"). The subsong names (!#SN) are those
// of the Songs. `writer`: the version of STYM2149 that wrote the file read (written by every save, not compared).
struct TuneTags {
    std::string title, composer, ripper, year, converter, group, comment;
    uint8_t defaultSubsong = 1;
    std::string writer;
    std::string author;  // an SC68's SCAN when it is not the composer (SCCN); empty: the composer
    bool operator==(const TuneTags& o) const {
        return title == o.title && composer == o.composer && author == o.author && ripper == o.ripper && year == o.year &&
               converter == o.converter && group == o.group && comment == o.comment &&
               defaultSubsong == o.defaultSubsong;
    }
};

inline constexpr int kTrackColors = 16;  // the palette of the track colours

// The non-automatable settings described above Instrument. The processor owns the reference copy and edits it on the
// message thread by copy (editExtras); the audio thread only sees frozen copies (Driver.h, Snapshot).
struct NonParamState {
    std::array<ymengine::TrackParams, kTracks> tracks{};
    ymengine::GlobalParams global{};
    ymengine::KitParams kit = ymengine::kKitBanks[0].kit;
    // Digidrum samples, 255 at most: 4-bit values (0-15) played, shared by the copies of the state.
    std::array<SharedSamples<uint8_t>, ymengine::kDigidrumSlotsMax> digidrums{};
    // Digidrum editor: name, playback (rate, root note, fine tune, loop), conversion, source.
    std::array<DigidrumSlotState, ymengine::kDigidrumSlotsMax> digiSlots{};
    // Track names (renameTrack of the prototype): 8 printable ASCII characters at most; empty = number.
    std::array<std::string, kTracks> trackNames{};
    // Track colours (Indus, 15/11/2026 18:35): 0 none, 1 to kTrackColors an entry of the palette
    // (pluginui::trackColor), shared by the Tracker, the Sequencer window and the Mixer, shown in the Color look.
    std::array<uint8_t, kTracks> trackColors{};
    // The project's own MIDI map: plugin::dumpMidiMap text ("" none), and the map that wins when both have a
    // message on a channel (0 the user's, 1 the project's).
    std::string midiMap;
    uint8_t midiFirst = 0;
    // The controllers' ports and roles of the project (Indus, 13/12/2026 14:27): a line per MIDI port,
    // "<port>\t<role>\t<file>" (role as Settings > Controllers > PORTS names it, file the controller chosen for it, ""
    // Automatic, "-" None); written by File > Save (Project), given back to the ports there at the project's
    // opening (preference ctrlProject, on by default). "" none.
    std::string controllers;
    // Sequencer: patterns, Song, current pattern and banks, octave and own length of the tracks.
    ymseq::Project seq;
    // Project instruments, 1 to 255: the INS row of a step designates the slot + 1. On the heap.
    HeapArray<Instrument, ymengine::kInstruments> instruments;
    // Instrument of each track: the slot + 1 of the instrument last loaded into it or stored from it, 0 none
    // (the GENERATOR frame shows its number and name).
    std::array<uint16_t, kTracks> trackInstruments{};
    // STE DMA track: settings, signed bytes and names of the slots (the file loaded, or typed;
    // cleanDigidrumName), 255 at most.
    ymengine::DmaParams dma{};
    std::array<SharedSamples<int8_t>, ymengine::kDmaSlotsMax> dmaSamples{};
    std::array<std::string, ymengine::kDmaSlotsMax> dmaNames{};
    // Memory of the Atari for the samples in the 3-channel modes: index of kSteRamKb, 4 MB by default.
    uint8_t steRam = kSteRamDefault;
    // Slots of the instruments, the Digidrums and the DMA samples that the project shows (Indus, 04/11/2026
    // 02:04-02:06), in the order of SlotKind: set in Settings, 127 by default; slotCount never goes under the
    // last slot used, so that an import bringing more shows them all.
    std::array<uint16_t, 3> slotCounts{127, 127, 127};
    // Program of the host last chosen: 0 Init, n the factory sound n - 1 (FactoryPatches.h), so that the host
    // shows it again with the project and does not load it a second time over the sound since edited.
    uint16_t program = 0;
    // View of the editor (Indus, 02/11/2026 10:43-10:57): 0 not chosen (Synth in a host, Studio in the
    // standalone application), 1 Synth (one sound played from the keyboard, no sequencer), 2 Studio (everything). A
    // state saved before the views reads as Studio.
    uint8_t view = 0;
    // Target format (Indus, 10/11/2026 14:28): the tracker the project is written for, TargetFormat.h; 0 None.
    uint8_t target = 0;
    // Headers of the exported tune.
    TuneTags tags{};
    // The patch heard by the Patches window's Alt+click: played by a preview of ymengine::kAuditionIns.
    // Never saved, never part of an undo step.
    Instrument audition{};
};

// Slots shown: those set (NonParamState::slotCounts), or up to the last one used when it is beyond them; 1 to
// the maximum of the kind (255).
enum class SlotKind : uint8_t { Instruments, Digidrums, Dma };
inline constexpr int kSlotKinds = 3;
inline constexpr uint16_t kSlotCountDefault = 127;
int slotMax(SlotKind kind) noexcept;  // the most slots of the kind (255)
int lastUsedSlot(const NonParamState& s, SlotKind kind) noexcept;  // -1: none
int slotCount(const NonParamState& s, SlotKind kind) noexcept;  // the slots shown (see above)

// Values of NonParamState::view. Player: the third view, the YM Player and its playlist.
inline constexpr uint8_t kViewAuto = 0, kViewSynth = 1, kViewStudio = 2, kViewPlayer = 3;  // Player
// The view shown: the one chosen, otherwise Synth in a host and Studio in the standalone application (Player is
// neither).
inline bool synthView(const NonParamState& s, bool standalone) noexcept {
    return s.view == kViewSynth || (s.view == kViewAuto && !standalone);
}

// Rows of a pattern track as the state numbers them (PATN chunk): 0 to 15 those of the prototype (order of
// ymseq::Row and of LANEKEYS), 16 to 36 the note, octave and duration of each chord voice (voices 2 to 8), 37
// INS, 38 to 43 the CMD rows Xyz, Sxx, Rxx, Zxx, Txx, Vxx, 44 to 52 those (Axy, Pxy, Dxx, Cxx, Bxy,
// Nxy, Exx, Oxx, Fxx), 53 to 55 the switches of the twelfth DAW test (Lxx, Mxx, Jxx) and 56 to 58 the volume glide and
// the slide curves (Gxx, Kxx, Qxx), 59 to 62 Ixx, Wxx, Yxx, Uxx, 63 Hxx, 64, 65 bxx, txx and 66 to 69 gxx, lxx, rxx, mxx, 70, 71 sxx, dxx, 72 uxx, 73 vxx; a command written in one of them goes to the row of its kind (Xyz
// and Pxy, retired, are dropped). A cell written clamped as when reading a state (an unknown command
// leaves the cell empty; row or step out of range: nothing is written).
inline constexpr int kLaneRows = 74;  // 64 before the voices 7 and 8, 70 before sxx and dxx, 72 before uxx, 73 before vxx
void setLaneCell(ymseq::Lane& l, int row, int step, int value) noexcept;

// Patterns and Song as the engine plays them (tracks shared with the model, without copying the rows).
void fillSequence(const ymseq::Project& p, ymengine::SeqData& out);

inline constexpr size_t kTrackNameMax = 8;
// Track name brought back to the rule: printable ASCII characters, edge spaces removed, 8 characters at most.
std::string cleanTrackName(std::string_view name);

// Brings the non-automatable fields back into their ranges (after reading a state), those of a single track.
void sanitize(NonParamState& s);
void sanitize(ymengine::TrackParams& t);

// Kind of a blob (flags of the header) and the chunks it carries: State, everything (the host's state; a project
// file without the recorder take); Pattern, PATN with pattern 0 only; Song, SEQS (only its Song flag is read), PATN,
// SONG and SNGX; Kit, KIT.
enum class StateKind : uint8_t { State = 0, Pattern = 1, Song = 2, Kit = 3, Preset = 4 };
inline constexpr int kStateKinds = 5;

// What a Preset file adds to the sounds (Indus, 26/11/2026 10:07): the application's settings (preferences
// of Options > Settings, key and value) and its libraries shared by every project (Patches, Digidrum and DMA banks,
// their JSON text). Empty elsewhere.
struct PresetExtras {
    std::vector<std::pair<std::string, std::string>> prefs;
    std::string patches, digidrums, dma;
    bool operator==(const PresetExtras&) const = default;
};

struct ProjectLength {
    uint32_t frames = 0;  // length of one pass, in 50 Hz frames
    std::vector<uint32_t> starts;  // first frame of each playable Song entry
    uint32_t loopFrame = 0;  // where its loop point (OfflineRender::loopEntry) is first reached
    // Where the Song is at each second of the pass, for the position slider: its entry (index in the Song),
    // its step counted over the entry's repeats and the pass of the jump around it; the Song's start before its first step.
    struct Mark {
        int32_t entry = 0, step = 0;
        int32_t pass = 0;
        bool operator==(const Mark&) const = default;
    };
    std::vector<Mark> marks;
    // The replay tick it was measured at (VblRate, VblHz): a Song file played over another project's parameters
    // keeps its length only with the same (review; plugin::lengthFits).
    int32_t vblRate = 0, vblHz = 0;
    bool operator==(const ProjectLength&) const = default;
};

// Everything the host saves for one instance (encodeState / decodeState).
struct PluginState {
    ParamValues values = defaultValues();
    NonParamState extras;
    PresetExtras preset;  // a Preset file
    // A project or a Song file (Indus, 27/12/2026): the length of one pass, measured when it was saved, as the
    // Players play it (its Song, or its pattern without one); chunk LENG, never in the plugin's own state.
    std::optional<ProjectLength> length;
    // Last take of the register recorder, outside NonParamState: the interface copies the latter at each
    // setting change.
    RegisterTake take;
};

// The binary blob of the format above. Pure functions, usable on any thread. `take`: the RECD and RSYN chunks of the
// recorder take (State only; a project file goes without it).
std::vector<uint8_t> encodeState(const PluginState& state, StateKind kind = StateKind::State, bool take = true);

// Outcome of decodeState: the state read, or the reason of the refusal; counters of what was skipped.
struct DecodeResult {
    bool ok = false;
    std::string error;          // if !ok
    uint16_t version = 0;
    StateKind kind = StateKind::State;  // flags of the header
    bool hasSong = false;       // SONG chunk read
    int unknownParams = 0;      // unknown ids ignored
    int unknownChunks = 0;      // unknown chunks ignored
    bool hasSequencer = false;  // SEQS chunk read (otherwise: default sequencer settings, see the processor)
    PluginState state;          // valid if ok
};
DecodeResult decodeState(std::span<const uint8_t> data);
// The same on the heap, never on the stack (over 200 KB): for the host's threads and the editor.
std::unique_ptr<DecodeResult> decodeStateOnHeap(std::span<const uint8_t> data);
// The state with its chunks unpacked: the header, bit 4 of the flags cleared, then the chunks as they are
// read. A state already unpacked is returned as it is; a damaged one gives an empty vector.
std::vector<uint8_t> unpackState(std::span<const uint8_t> data);

}  // namespace stym::plugin
