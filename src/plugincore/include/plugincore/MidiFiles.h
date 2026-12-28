// STYM2149 — plugincore: MIDI import and export of the File menu
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Names such as midiImport, exportMidi, GM_SLOT, GM_DRUM, octCode, gemInfo or Math.round below are those of the
// prototype's JavaScript functions and tables, which this code reproduces (with the deviations listed).
// Import (midiImport of the prototype): an SMF 0 or 1 file (ymio::readSmf) becomes patterns and a Song.
// - One step is a step of the sequencer's resolution (a sixteenth note in the prototype): division / steps per quarter
//   note ticks, positions rounded (Math.round).
// - Patterns of the file's length in whole bars of the sequencer: one pattern up to 256 steps, otherwise
//   patterns of the most bars 256 steps hold and a last one of the bars left; or, as the prototype did, of the length
//   of the current pattern. As many as needed from the current pattern, up to the last one (the rest is lost
//   and reported). The filled tracks lose their own length.
// - A file with one channel fills the focused track: as drums when that track plays Chipdrum or Digidrum,
//   whatever the channel (a drum loop is often on channel 1), its notes the rows of the kit (GM_SLOT of the
//   prototype); channel 10 on another track is played by Chipdrum or Digidrum, as the caller chooses, and
//   Digidrum in 3 channels takes the Digidrum track of the focused track's chip (track 4 of the first chip from a DMA
//   track). Several channels: in the order in which their notes close, the melodic ones first, channel 10 next, on
//   the tracks of the mode (midiImportTracks); Digidrum in 3 channels takes track 4, which leaves the channels of the
//   chip to the melodic channels. A melodic track becomes Chip Voice (unless it plays SID, Sync Buzzer or DMA), its
//   held notes fill the following steps with ties (TIE). VOL = velocity / 127 × 15, clamped to 1-15. A note with the
//   same start as another one of its track replaces it (no chord voices, like the prototype).
// - Merge: the filled tracks are replaced in the patterns taken, the other tracks keep their notes and their
//   switches. A pattern whose other tracks hold notes keeps its length when the file's part is shorter (the part
//   repeats over it) and takes the part's when it is longer (the other tracks repeat their steps); the tempo then
//   stays. The Song becomes one entry per pattern only when it was empty. The filled tracks are switched on.
// - Deviations: the octave is written as octCode (the prototype wrote 0 for octave 0, which then played at
//   the octave of the track); a held note also carries TIE on its first step, like a note stretched in the grid
//   (the prototype wrote it only on the following steps, and the note did not hold); in dual chip, the channels go
//   to the channels of both chips (tracks 1-3 and 5-7; the prototype took tracks 1 to 6, including the Digidrum
//   track of the first chip); a tempo outside the range of the free tempo (60-240) is carried by each Song entry
//   (the prototype played a tempo that its slider did not show).
//
// Export (exportMidi, exportSongMidi of the prototype): SMF 1, 96 ticks per quarter note, like the prototype; the
// content is what the sequencer plays, rendered offline (OfflineRender) and read from its log:
// - each attack of a sequencer voice is a note (root, chord voices, RTG repeated hits, notes of the track
//   arpeggios), which ends at the release of its voice (gate, CUT, Note-off, stop), at the next attack of the same
//   voice, or when the voice changes note (arrival of a slide, held arpeggio);
// - percussion (Digidrum and Chipdrum tracks) on channel 10, GM_DRUM notes of the prototype, half a step long;
// - velocity = VOL / 15 × 127 (× 0.92 for the repeated hits, like the sound);
// - track 0: tempo of each step where it changes (Song blocks; in Ticks mode, 60 × VBL / (speed × steps per
//   quarter note)) and time signature of the project; the steps follow the time played (swing, groove);
// - one MIDI track per track played, in track order, channels like the prototype (1 to 9 then 11 to 16), named
//   after the track name, otherwise "STYM2149 chN" (the prototype wrote "PRISM chN").
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "plugincore/Offline.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "ymengine/Engine.h"
#include "ymio/Smf.h"
#include "ymseq/Project.h"

namespace stym::plugin {

// Maximum size of a MIDI file read.
inline constexpr size_t kMidiMaxBytes = size_t(8) << 20;
// GM mapping of the prototype (GM_DRUM): kit row → GM note (Kick, Snare, Clap, Hat, Open hat, Closed hat, Tom 1,
// Tom 2), and GM note → row (GM_SLOT).
inline constexpr std::array<int, 8> kGmDrum = {36, 38, 39, 42, 46, 44, 45, 41};
int gmSlot(int note) noexcept;  // kit row (0-7) of a GM drum note, -1 when none

// Tracks filled by the import, in channel order: tracks 1 to 16 in 16 to 64 channels; the channels of the chip in 3
// channels (tracks 1 to 3); those of both chips in dual chip (1-3, then 5-7).
std::vector<int> midiImportTracks(ymengine::VoiceMode mode, int ste = 0);

// What an import did, for the caller (tempo, track switches and generators, alert).
struct MidiImport {
    int tracks = 0;    // tracks filled: the focused track, or the first ones of midiImportTracks
    int first = 0;     // first pattern taken: the current one
    int patterns = 0;  // patterns first to first + n - 1 filled
    int steps = 16;    // their length (the file's in whole bars, or that of the current pattern)
    int lastSteps = 16;  // length of the last one, shorter when the file needs several patterns of 256 steps
    int bpm = 120;     // tempo of the file (20-300)
    bool truncated = false;  // the file ran past the last pattern: the rest is lost
    std::array<bool, kTracks> on{};    // tracks filled, switched on (the others keep their switch)
    std::array<bool, kTracks> drum{};  // drum track (channel 10, drum part alone): Chipdrum or Digidrum; the other
                                       // tracks filled: melodic
    bool percussion = false;  // the file has notes on channel 10, placed on a track or not (no track left), or is a
                              // drum part alone
    bool kept = false;  // other tracks of the patterns taken hold notes: they stay, and so does the tempo
    bool song = false;  // the Song was empty and now plays the patterns taken
    std::array<std::string, kTracks> names{};  // MidiImportOptions::nameTracks: the new names (empty: kept)
};
// Import settings: steps per quarter note (the sequencer's resolution) and steps per bar (its time signature), fit
// off: patterns of the current pattern's length, as the prototype made them; generator of channel 10; the
// focused track, which takes a file with one channel (-1: the tracks of the mode), as drums when it plays
// Chipdrum or Digidrum.
struct MidiImportOptions {
    double stepsPerQuarter = 4;  // the sequencer's resolution
    int barSteps = 16;  // steps per bar (the time signature)
    bool fit = true;  // patterns of the file's length in whole bars; false: the current pattern's length
    // Generator for channel 10 (Chipdrum or Digidrum)
    ymengine::Generator drums = ymengine::Generator::Chipdrum;
    int track = -1;  // focused track, 0-based (-1: the tracks of the mode)
    bool trackDrums = false;  // the focused track plays Chipdrum or Digidrum
    int ste = 0;  // STE machines of the mode (Computer): where the tracks of each chip are
    // The project's Step volume is Subtracted: the velocities become VOL that take as many steps off as the
    // velocity lowers the level live, on the YM tracks of the 3-channel modes (bug review 04/12/2026).
    bool volSubtract = false;
    // The box of File > Import > MIDI file (Indus, 26/12/2026 06:49). pick: channel c goes to track
    // channels[c] (-1: left out) rather than to the tracks chosen above (with Digidrum in the Authentic modes, the drum
    // channel on a YM voice goes to the Digidrum track of its chip, as above); first: the first pattern (-1: the current
    // one); merge: the notes merged into the tracks (a note of the file replaces the notes of its step, keeping its
    // other rows, a held one ties up to the next note of the track; the tracks keep their own length; the part is
    // written once, not repeated) rather than the tracks replaced; velocities off: VOL 15 (the loudest); song off: the
    // Song stays, even empty.
    bool pick = false;
    std::array<int, 16> channels{};
    int first = -1;
    bool merge = false;
    bool velocities = true;
    bool song = true;
    // The channels' names of the box (Indus, 26/12/2026 11:14): with nameTracks, each track filled takes the
    // name of the first channel placed on it that has one (MidiImport::names).
    bool nameTracks = false;
    std::array<std::string, 16> names{};
};
// What importMidi would do with a file and these options before any choice (the defaults of the box): the
// track of each channel (-1: none, no notes or no track left), the channel read as drums, the notes of each channel.
struct MidiPlan {
    std::array<int, 16> track{};
    int drumChannel = 9;
    std::array<int, 16> notes{};
};
MidiPlan midiImportPlan(const ymio::SmfSong& song, ymengine::VoiceMode mode, const MidiImportOptions& options);
// Track of channel 10 with Digidrum in 3 channels: the Digidrum track of the first chip.
inline constexpr int kMidiDigidrumTrack = 3;
// Fills the tracks of the file in the patterns from the current one, and an empty Song, of `project`; nothing changes
// if the file is refused (nullopt: "Unsupported MIDI file" of the prototype, also for a file without notes).
// Parses and fills on the message thread (File > Import callback); allocates.
std::optional<MidiImport> importMidi(std::span<const uint8_t> file, ymengine::VoiceMode mode, ymseq::Project& project,
                                     const MidiImportOptions& options = {});
// Notes only (Indus, 26/12/2026): a MIDI file dropped on the Tracker or the Piano Roll writes its notes into
// the current pattern, from the track and step aimed at; the instruments, generators, lengths, tempo and Song stay as
// they are. A file with one channel goes to that track; with several, its melodic channels go to it and to the tracks
// of the mode after it (midiImportTracks), one each in channel order, and channel 10 is left out; on a drum track, channel 10 alone
// when the file has it, its notes the rows of the kit (gmSlot). The notes fall on the steps of the sequencer's
// resolution, up to the end of the track's length (the rest is reported, not written). Merge: a note of the file
// replaces the notes of its step (chord voices included), its held steps tie only where the track has no note; the
// other rows stay. Replace (Shift): the notes of the steps the file covers on those tracks are emptied first.
struct MidiNotesOptions {
    double stepsPerQuarter = 4;  // the sequencer's resolution
    int track = 0;               // track aimed at, 0-based
    int step = 0;                // step aimed at, 0-based
    bool replace = false;        // Shift held: the range is emptied first
    std::array<bool, kTracks> drums{};  // tracks that play Chipdrum or Digidrum
    int ste = 0;                 // STE machines of the mode (Computer)
    bool volSubtract = false;    // Step volume Subtracted, as importMidi
};
struct MidiNotes {
    int tracks = 0;     // tracks written
    int notes = 0;      // notes written
    bool truncated = false;  // notes past the end of a track's length, or channels without a track: not written
    std::array<bool, kTracks> filled{};
};
// Writes the notes into project.patterns[project.current] (marked used); nullopt for a file refused or without notes,
// nothing changed then. Message thread; allocates.
std::optional<MidiNotes> importMidiNotes(std::span<const uint8_t> file, ymengine::VoiceMode mode,
                                         ymseq::Project& project, const MidiNotesOptions& options);
// Free tempo set by the import: the file's, brought back to 60-240.
float midiImportTempo(const MidiImport& r) noexcept;
// Lines of the "MIDI imported" alert (gemInfo of the prototype).
std::vector<std::string> midiImportMessage(const MidiImport& r, const std::string& fileName);

// Ticks per quarter note of the exported files.
inline constexpr uint16_t kMidiPpq = 96;

// Notes played by the sequencer of an offline render, read from its log, then an SMF 1 file.
// Used on the export worker thread only (allocates as notes arrive).
class MidiExportCapture {
public:
    // Settings played (OfflineRender::values() and extras()) and rate of the render.
    MidiExportCapture(const ParamValues& values, const NonParamState& extras, uint32_t sampleRate);
    // Sequencer log of one rendered block.
    void feed(std::span<const ymengine::Engine::SeqLogRecord> log);
    // End of the render (sample): notes still open are closed there.
    void finish(uint64_t endSample);
    // Track 0 (time signature, tempo map), then one track per track that has notes.
    // `only` >= 0: that track alone after the tempo track, on the channel it has in the whole file (MIDI track).
    std::vector<uint8_t> file(int only = -1) const;
    int tracks() const noexcept;  // note tracks (without the tempo track)
    bool hasNotes(int track) const noexcept;

private:
    // The note sounding on an engine voice.
    struct Open {
        bool on = false;
        int track = 0, key = 0, velocity = 0;
        uint32_t tick = 0;
        int64_t drumOff = -1;  // percussion: end tick (half step)
    };
    // Tick of a sample in the tempo map; start/close open and end a note of an engine voice; keyFor gives the MIDI key
    // of a pitch on a track (the GM note of its kit row on a drum track).
    double tickAt(uint64_t sample) const noexcept;
    void start(int voice, int track, int key, int velocity, uint64_t sample);
    void close(int voice, uint64_t sample);
    void closeAll(uint64_t sample);
    int keyFor(int track, double note) const noexcept;

    uint32_t rate_;
    bool studio_ = true;
    std::array<bool, kTracks> drum_{};    // percussion track (Digidrum, Chipdrum): channel 10
    std::array<int, kTracks> octave_{};   // sequencer octave of the track, to find the kit row of a note
    std::array<double, kTracks> gain_{};  // track level included in the logged attack levels
    std::array<std::string, kTracks> name_{};  // track names, for the MIDI track names
    int sigNum_ = 4, sigDen_ = 4;  // time signature of the project
    // Tempo map: current segment (start in samples and in ticks, tempo written).
    uint32_t us_ = 0;  // microseconds per quarter note of the segment (0: none written yet)
    double bpm_ = 120, segTick_ = 0;  // tempo of the segment; its start in ticks
    uint64_t segSample_ = 0;  // its start in samples
    double stepSamples_ = 0;  // length of the current step, for the half-step percussion notes
    std::vector<ymio::SmfEvent> tempo_;  // events of the tempo track (track 0)
    std::array<std::vector<ymio::SmfEvent>, kTracks> notes_{};  // channel 0 here, set when the file is written
    std::array<Open, ymengine::Engine::kVoices> open_{};  // note sounding on each engine voice
    std::array<int, ymengine::Engine::kVoices> slideTo_{};  // armed slide target note of each voice (-1: none)
};

// Result of exportMidi: the file, its note tracks and the length rendered.
struct MidiExport {
    std::vector<uint8_t> bytes;  // the SMF 1 file
    int tracks = 0;  // note tracks written
    double seconds = 0;  // length rendered
    bool truncated = false;  // longer than kOfflineMaxSeconds: cut
};
// Offline render of the current pattern or of the Song, capture and file. nullopt if `cancel` becomes true.
// `onlyTrack` >= 0 (File > Export > Pattern / Song > MIDI track, Indus 08/11/2026 04:13): the whole project is
// rendered as it plays and that track alone is written, with the tempo track; `tracks` is 0 when it played no note.
// Runs on the export worker thread (pluginui::BackgroundJob): renders offline, allocates.
std::optional<MidiExport> exportMidi(OfflineRender::Source source, const ParamValues& values,
                                     const NonParamState& extras, const std::atomic<bool>* cancel = nullptr,
                                     int onlyTrack = -1);

}  // namespace stym::plugin
