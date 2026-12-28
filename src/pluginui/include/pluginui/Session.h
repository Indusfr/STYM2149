// STYM2149 — pluginui: editor state kept by the plugin while it lives (tools, view, undo, windows)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// In the prototype, these settings are variables of the page (seqTool, figIdx, chordIdx, scaleSnap, followOn,
// ghostOn, overOn, viewStart, viewAbsBase, curStep, curRow, undoStack, clipboards...): a reload resets them and the
// project does not save them. Here, the plugin window can be closed and reopened endlessly: the processor keeps this
// state (Host::session) so that reopening it finds the tool, the view, the open windows and the undo history again.
// It is not saved with the project, as in the prototype.
#pragma once
#include <array>
#include <bitset>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gemui/Geometry.h"
#include "plugincore/Digidrum.h"
#include "plugincore/Parameters.h"
#include "plugincore/Patches.h"
#include "plugincore/ProjectFiles.h"
#include "plugincore/State.h"
#include "ymengine/Dma.h"
#include "ymengine/DrumKit.h"
#include "ymengine/Params.h"
#include "ymseq/Edit.h"
#include "ymseq/Pattern.h"
#include "ymseq/Song.h"
#include "ymseq/Undo.h"

namespace stym::pluginui {

// A pattern beside the current one while a Song plays (SeqWindow::songSides): pattern -1 for a Rest or
// a Note-off of that length.
struct SongSide {
    int pat = -1, steps = 0;
    int written = -1;  // its first step on the curves' time line, -1 unknown
};
struct SongSides {
    int prev = -1, next = -1;
    std::vector<SongSide> before, after;
};

// Modulation table of a track (orn* fields of the prototype's patch), STYM2149 instrument sequences played with it
// and LFO, kept by an undo step of the track. Each field is a copy of the ymengine::TrackPatch
// field of the same name (ornament* for the first seven), whose meaning and range Params.h gives.
struct TrackOrnament {
    bool on = false;
    uint8_t length = 8;
    bool loop = true;
    uint8_t rate = 1;
    std::array<int8_t, ymengine::kOrnamentSteps> pitch{};
    std::array<uint8_t, ymengine::kOrnamentSteps> noise{};
    std::array<uint8_t, ymengine::kOrnamentSteps> volume{};
    ymengine::SeqRows rows;
    uint8_t fixedNote = 60;
    double detuneCents = 0, analogCents = 0;
    bool hardSync = false;
    uint16_t link = 0;
    uint16_t pitchMatrix = ymengine::kPitchMatrixDefault;
    std::array<uint8_t, ymengine::kSidWaveSteps> sidWave{};  // timer waves
    uint8_t sidWaveLen = ymengine::kSidSquareSteps;
    ymengine::SidForm sidForm = ymengine::SidForm::Base;  // SID wave form: Base, Square, Sine or Custom
    uint8_t sidWavePhase = ymengine::kSidWavePhase;       // Sine-SID phase
    uint8_t sidWavePeriod = ymengine::kSidWavePeriod;     // Sine-SID period in bars
    uint8_t sidWidth = ymengine::kSidWidth;               // SID Voice square width
    std::array<uint8_t, ymengine::kBuzzSteps> buzzShapes{};
    uint8_t buzzLen = 0;
    bool envTuned = false;  // buzzer
    uint8_t envRatioN = 1, envRatioD = 1;
    double envFineCents = 0;
    bool ymPad = false;
    ymengine::TrackLfo lfo;    // the track's LFO
    ymengine::TrackEcho echo;  // echo of the notes
    std::array<uint8_t, ymengine::kDigidrumPads> digiPads = ymengine::TrackPatch{}.digiPads;  // pads
    std::array<uint8_t, ymengine::kSidWaveSteps> fmWave = ymengine::TrackPatch{}.fmWave;  // FM wave
    uint8_t fmWaveLen = ymengine::TrackPatch{}.fmWaveLen;
    ymengine::FmScale fmScale = ymengine::FmScale::Ratios;  // FM Voice in ratios or semitones
    std::array<uint8_t, ymengine::kSidWaveSteps> fmSemi = ymengine::TrackPatch{}.fmSemi;
    uint16_t glideMs = ymengine::kGlideMsDefault;  // articulation
    int8_t sweepSemis = 0;
    uint16_t sweepMs = ymengine::kSweepMsDefault;
    uint8_t attackNoise = 0;
    uint16_t vibDelayMs = 0;
    ymengine::TrackLfo lfo2;  // the second LFO
    ymengine::TrackFx fx;     // track effects and filter
    uint8_t subOct = 0;       // sub-oscillator
    uint8_t subVolume = ymengine::TrackPatch{}.subVolume;
    uint8_t range = ymengine::kOrnamentRangeStep;  // amplitude of the Modulation grid
    std::array<uint8_t, ymengine::kBuzzSteps> buzzSemis{};  // buzzer FM
    bool syncSquare = false;                                // sync square
    bool buzzB = false;                                     // Timer B of the Sync Buzzer
    uint8_t buzzBShape = ymengine::TrackPatch{}.buzzBShape;
    float buzzBCents = 0;
    // loop point, release part, the NSE and VOL rows' own length and speed.
    std::array<uint8_t, 6> table2{};
    ymengine::ChipVibrato chipVib;  // the chip vibrato, typed in its box

    bool operator==(const TrackOrnament&) const = default;
    // Copy of a patch's Modulation fields (for an undo step); applyTo writes them back into a patch, leaving its other
    // fields alone.
    static TrackOrnament of(const ymengine::TrackPatch& p) {
        return {p.ornamentOn,   p.ornamentLength, p.ornamentLoop,  p.ornamentRate, p.ornamentPitch,
                p.ornamentNoise, p.ornamentVolume, p.rows,          p.fixedNote,    p.detuneCents,
                p.analogCents,  p.hardSync,       p.link,          p.pitchMatrix,  p.sidWave,
                p.sidWaveLen,   p.sidForm,        p.sidWavePhase,  p.sidWavePeriod, p.sidWidth,
                p.buzzShapes,   p.buzzLen,        p.envTuned,      p.envRatioN,    p.envRatioD,
                p.envFineCents, p.ymPad,          p.lfo,           p.echo,         p.digiPads,
                p.fmWave,       p.fmWaveLen,      p.fmScale,       p.fmSemi,       p.glideMs,
                p.sweepSemis,   p.sweepMs,        p.attackNoise,   p.vibDelayMs,   p.lfo2,
                p.fx,           p.subOct,         p.subVolume,     p.ornamentRange, p.buzzSemis,
                p.syncSquare,   p.buzzB,          p.buzzBShape,    p.buzzBCents,
                {p.ornamentLoopStart, p.ornamentRelease, p.ornamentNoiseLen, p.ornamentNoiseRate, p.ornamentVolLen,
                 p.ornamentVolRate},
                p.chipVib};
    }
    void applyTo(ymengine::TrackPatch& p) const {
        p.ornamentOn = on;
        p.ornamentLength = length;
        p.ornamentLoop = loop;
        p.ornamentRate = rate;
        p.ornamentPitch = pitch;
        p.ornamentNoise = noise;
        p.ornamentVolume = volume;
        p.rows = rows;
        p.fixedNote = fixedNote;
        p.detuneCents = detuneCents;
        p.analogCents = analogCents;
        p.hardSync = hardSync;
        p.link = link;
        p.pitchMatrix = pitchMatrix;
        p.sidWave = sidWave;
        p.sidWaveLen = sidWaveLen;
        p.sidForm = sidForm;
        p.sidWavePhase = sidWavePhase;
        p.sidWavePeriod = sidWavePeriod;
        p.sidWidth = sidWidth;
        p.buzzShapes = buzzShapes;
        p.buzzLen = buzzLen;
        p.envTuned = envTuned;
        p.envRatioN = envRatioN;
        p.envRatioD = envRatioD;
        p.envFineCents = envFineCents;
        p.ymPad = ymPad;
        p.lfo = lfo;
        p.echo = echo;
        p.digiPads = digiPads;
        p.fmWave = fmWave;
        p.fmWaveLen = fmWaveLen;
        p.fmScale = fmScale;
        p.fmSemi = fmSemi;
        p.glideMs = glideMs;
        p.sweepSemis = sweepSemis;
        p.sweepMs = sweepMs;
        p.attackNoise = attackNoise;
        p.vibDelayMs = vibDelayMs;
        p.lfo2 = lfo2;
        p.fx = fx;
        p.subOct = subOct;
        p.subVolume = subVolume;
        p.ornamentRange = range;
        p.buzzSemis = buzzSemis;
        p.syncSquare = syncSquare;
        p.buzzB = buzzB;
        p.buzzBShape = buzzBShape;
        p.buzzBCents = buzzBCents;
        p.chipVib = chipVib;
        p.ornamentLoopStart = table2[0];
        p.ornamentRelease = table2[1];
        p.ornamentNoiseLen = table2[2];
        p.ornamentNoiseRate = table2[3];
        p.ornamentVolLen = table2[4];
        p.ornamentVolRate = table2[5];
    }
};

// Undo step (undoEntry, songUndoEntry, chanUndoEntry, mixUndoEntry, kitUndoEntry of the prototype; Dma: DMA track of
// the STE; Digi: a Digidrum slot of the editor; Import: import of a MIDI file; Grid:
// a resolution change that fits the notes).
struct UndoEntry {
    // Instr: instrument slots. Each kind uses only the fields marked with its name below; the others stay
    // empty.
    enum class Kind : uint8_t { Pattern, Song, Track, Mix, Kit, Dma, Digi, Import, Grid, Instr };
    Kind kind = Kind::Pattern;
    int index = 0;                    // pattern (Pattern), track (Track), kept sample (Dma, -1: none), Digidrum
                                      // slot (Digi), number of replaced patterns (Import) or resolution (Grid)
    ymseq::Pattern pattern;           // Pattern
    bool existed = true;              // Pattern: whether it existed (a new or duplicated one undone goes)
    // Pattern: the Session cells of pattern `index` whose « Play the curves » is off, by track (R2: a cell
    // cleared, copied or pasted takes its rule along, and Undo brings it back with its notes).
    std::bitset<ymseq::kTracks> noCurves;
    std::map<int, std::string> names;  // Pattern: the names of its clips, by track
    ymseq::Song song;                 // Import: the current Song
    std::vector<ymseq::Song> songs;   // Song, Grid: every Song, `current` the one played and edited;
                                      // Import: every Song, `songAt` the one played
    int songAt = 0;
    std::vector<float> params;        // Track: parameters of the track; Mix: level, pan, mute, solo and send of
                                      // each track; Import: On and Generator of the tracks,
                                      // FreeTempo, then (XM) Computer, VblRate and VoiceMode, or (YM, SNDH)
                                      // VoiceMode, Mpe, VblRate, A4Hz and the Level of tracks 1 to 3
    ymengine::TrackArp arp;           // Track: arpeggio (Track, Land, mode, octaves, table, length)
    TrackOrnament orn;                // Track: Modulation table
    uint16_t instrument = 0;          // Track: its instrument
    ymengine::KitParams kit;          // Kit: the eight instruments of the Chipdrum kit
    // The bank of 127 samples is kept apart, shared by the steps that keep it (empty in the others), and
    // the sample bytes are shared with the state they come from.
    std::shared_ptr<const ymengine::DmaParams> dma;  // Dma, Import XM: settings of the samples
    plugin::SharedSamples<int8_t> dmaBytes;          // Dma: bytes of sample `index`
    std::vector<std::string> dmaNames;               // Dma, Import XM: names of the samples, all of them
    // Dma with index -2: every slot (dma, dmaSamples, dmaNames) and the DMA sample of every track then of
    // every instrument, for the changes of several slots (load of a bank, copy, swap, compaction, reduction).
    std::vector<int16_t> dmaSlotAll;
    plugin::DigidrumSlotState digi;   // Digi: settings of slot `index` (and its source if digiBytes)
    plugin::SharedSamples<uint8_t> digiNibbles;  // Digi: 4-bit values played (if digiBytes)
    bool digiBytes = false;           // Digi: the step keeps the source and the values (otherwise settings only)
    // Digi with index -1: every slot (digiSlots, digidrums) and the pads of every track then of every
    // instrument, for the changes of several slots (load of a bank, copy, swap, compaction, reduction).
    std::vector<std::array<uint8_t, ymengine::kDigidrumPads>> digiPadsAll;
    std::vector<ymseq::Pattern> patterns;  // Import: patterns 0 to index-1; Grid: all of them
    std::bitset<ymseq::kPatterns> used;    // Import: created patterns
    std::array<int, ymseq::kTracks> lengths{};  // Grid, Import: own lengths of the tracks (TrackSeq::length)
    std::array<uint8_t, plugin::kTracks> trackColors{};  // Import: the colours of the tracks
    std::array<std::string, plugin::kTracks> trackNames{};  // Import: the names of the tracks
    int current = 0;                       // Import: current pattern; Song, Grid: current Song
    // Import XM: instruments and DMA slots 0 to slots-1, sequencer rate (timing, speed).
    bool xm = false;
    bool freeze = false;  // Import XM made by a freeze: also Mute and MuteR of every track in params
    int slots = 0;
    std::vector<plugin::Instrument> instruments;
    // Instr: the instrument slots insSlots (0-based) with their contents in `instruments`; index 1: a
    // renumbering (Swap, Move, Compact), which also keeps every pattern (`patterns`) and the tracks' instruments.
    std::vector<int> insSlots;
    std::array<uint16_t, plugin::kTracks> trackIns{};
    std::vector<plugin::SharedSamples<int8_t>> dmaSamples;
    ymengine::SeqTiming timing = ymengine::SeqTiming::Bpm;  // Import XM, Grid
    uint8_t speed = 6;
    // Import of a module or of a tune: the frames played, n of m, the table of notes and the bank
    // of pitch tables the import sets or removes.
    uint8_t framesPlayed = 0, framesOf = 0, framesPhase = 0;
    bool volSubtract = true;  // the step volume the import chose
    bool digiNoteFirst = false;  // the Digidrum priority before the import
    std::shared_ptr<const ymengine::NoteTable> noteTable;
    std::shared_ptr<const std::vector<ymseq::PitchSlot>> pitchBank;  // the bank of pitch tables
    // Import YM or SNDH: instruments 0 to slots-1, sequencer rate and groove.
    bool registers = false;
    uint8_t grooveLength = 1;
    std::array<uint8_t, ymengine::kGrooveSteps> groove{};
    // Import YM, SNDH or Replay BIN (review 22/11/2026, R5, R6, R65): also the resolution, the time signature, the
    // arpeggio clock, each track's own division (in `divisions`) and the tags of the project.
    uint8_t resolution = 2, sigNum = 4, sigDen = 4;
    ymengine::ArpClock arpClock = ymengine::ArpClock::Hz;
    uint8_t arpDivision = 12;
    plugin::TuneTags tags{};
    // Import of a maxYMiser song with digidrums: the Digidrum slots, their 4-bit values and the channel of the
    // Digidrum track.
    bool digis = false;
    std::vector<plugin::DigidrumSlotState> digiSlots;  // all of them
    std::vector<plugin::SharedSamples<uint8_t>> digidrums;
    std::array<uint8_t, ymengine::kMaxChips> digidrumChannel = ymengine::defaultDigidrumChannels();  // of each chip
    // Import of an SNDH with the STE DMA sound: the settings, bytes and names of slots 0 to dmaSlots-1 (in dma,
    // dmaSamples and dmaNames).
    int dmaSlots = 0;
    // Grid made by the Polymetry window: also the tracks' divisions, phases and restarts (TrackSeq), each
    // track's own length being in `lengths`; the resolution and the timing come back as for any Grid step.
    bool polymetry = false;
    std::array<int, ymseq::kTracks> divisions{}, phases{}, restarts{};

    // The same settings of the samples, or none in both.
    bool sameDma(const UndoEntry& o) const { return dma && o.dma ? *dma == *o.dma : dma == o.dma; }

    // Same kind, same index and same content in the fields that kind uses (patterns by content, sameContent). The
    // history skips a step equal to the current state (UndoHistory), and pushCur pushes none when nothing changed.
    bool operator==(const UndoEntry& o) const {
        if (kind != o.kind || index != o.index) return false;
        switch (kind) {
        case Kind::Pattern: return pattern.sameContent(o.pattern) && noCurves == o.noCurves && names == o.names;
        case Kind::Song: return songs == o.songs && current == o.current;
        case Kind::Mix: return params == o.params;
        case Kind::Kit: return kit == o.kit;
        case Kind::Dma:
            return sameDma(o) && dmaBytes == o.dmaBytes && dmaNames == o.dmaNames && dmaSamples == o.dmaSamples &&
                   dmaSlotAll == o.dmaSlotAll;
        case Kind::Digi:
            return digiBytes == o.digiBytes && digi == o.digi && digiNibbles == o.digiNibbles &&
                   digiSlots == o.digiSlots && digidrums == o.digidrums && digiPadsAll == o.digiPadsAll;
        case Kind::Import:
            if (song != o.song || params != o.params || used != o.used || current != o.current ||
                lengths != o.lengths || patterns.size() != o.patterns.size() || xm != o.xm || freeze != o.freeze || slots != o.slots ||
                instruments != o.instruments || !sameDma(o) || dmaSamples != o.dmaSamples || dmaNames != o.dmaNames ||
                timing != o.timing || speed != o.speed || registers != o.registers ||
                framesPlayed != o.framesPlayed || framesOf != o.framesOf || framesPhase != o.framesPhase ||
                volSubtract != o.volSubtract ||
                bool(noteTable) != bool(o.noteTable) || (noteTable && !(*noteTable == *o.noteTable)) ||
                bool(pitchBank) != bool(o.pitchBank) || (pitchBank && !(*pitchBank == *o.pitchBank)) ||
                grooveLength != o.grooveLength || groove != o.groove || digis != o.digis || digiSlots != o.digiSlots ||
                digidrums != o.digidrums || digidrumChannel != o.digidrumChannel || dmaSlots != o.dmaSlots ||
                resolution != o.resolution || sigNum != o.sigNum || sigDen != o.sigDen || arpClock != o.arpClock ||
                arpDivision != o.arpDivision || divisions != o.divisions || !(tags == o.tags))
                return false;
            for (size_t i = 0; i < patterns.size(); ++i)
                if (!patterns[i].sameContent(o.patterns[i])) return false;
            return true;
        case Kind::Instr:
            if (insSlots != o.insSlots || instruments != o.instruments || trackIns != o.trackIns ||
                patterns.size() != o.patterns.size())
                return false;
            for (size_t i = 0; i < patterns.size(); ++i)
                if (!patterns[i].sameContent(o.patterns[i])) return false;
            return true;
        case Kind::Grid:
            if (songs != o.songs || current != o.current || lengths != o.lengths || timing != o.timing || patterns.size() != o.patterns.size())
                return false;
            if (polymetry != o.polymetry || (polymetry && (divisions != o.divisions || phases != o.phases ||
                                                           restarts != o.restarts || used != o.used)))
                return false;
            for (size_t i = 0; i < patterns.size(); ++i)
                if (!patterns[i].sameContent(o.patterns[i])) return false;
            return true;
        case Kind::Track:
            // The arpeggio but On and Rate (host parameters, in params); fields included.
            return params == o.params && arp.track == o.arp.track && arp.land == o.arp.land &&
                   arp.mode == o.arp.mode && arp.octaves == o.arp.octaves && arp.table == o.arp.table &&
                   arp.length == o.arp.length && arp.octDir == o.arp.octDir && arp.latch == o.arp.latch &&
                   arp.keySync == o.arp.keySync && arp.swing == o.arp.swing && arp.vol == o.arp.vol &&
                   arp.gate == o.arp.gate && arp.ratchet == o.arp.ratchet && orn == o.orn &&
                   instrument == o.instrument && bool(pitchBank) == bool(o.pitchBank) &&
                   (!pitchBank || *pitchBank == *o.pitchBank);  // (the bank with it while the window edits it)
        }
        return false;
    }

    // Cancel in a window with OK and Cancel: a step of kind Mix with index kCancelStep, which puts back the
    // parameters cancel->params (their values in `params`, followed by the two halves of a number that names the
    // content, so that the comparison of Mix steps, by `params`, also tells two contents apart:
    // MainWindow::cancelEntryLike) and the parts of the non-automatable state that `cancel` holds.
    static constexpr int kCancelStep = -1439;
    struct CancelParts {
        std::vector<int> params;                                    // parameter indices
        std::vector<std::pair<int, ymengine::TrackPatch>> patches;  // track, its patch
        std::vector<std::pair<int, ymengine::TrackArp>> arps;       // track, its arpeggio
        std::vector<std::pair<int, plugin::Instrument>> instruments;  // slot (0-based), the instrument
        std::vector<std::pair<int, ymseq::Pattern>> patterns;       // pattern index, the pattern
        std::optional<ymengine::MasterFxParams> fx;
        std::optional<decltype(ymengine::GlobalParams::slideTable)> slide;
        std::optional<uint8_t> arpDivision;
        std::optional<ymengine::KitParams> kit;
        std::optional<std::array<uint8_t, 3>> stageOrder;  // the mastering stages' order (review 22/11/2026, R31)
        std::optional<std::vector<ymseq::PitchSlot>> pitchBank;  // the bank of pitch tables (Modulation)
    };
    std::shared_ptr<const CancelParts> cancel;
};

// Floating window: place left by the user and state.
struct WindowPlace {
    gemui::Point at;  // top-left corner of the window, in desktop px
    bool open = false;
    int order = 0;  // stacking rank (the highest in front)
};

// Kept by the processor (StymProcessor::editorSession) and reached through Host::session; message thread only.
struct EditorSession {
    // Sequencer: tool (TOOLS: 0 Move, 1 Draw, 2 Erase, 3 Split, 4 Join, 5 Select), follow playback, ghost notes (on
    // when the editor starts, where the prototype started with ghostOn = 0), overview, step input, recording,
    // Snap, input note value (FIGS) and chord (CHORDS).
    int tool = 1;
    bool follow = true, ghost = true, overview = false, stepRec = false, record = false, snap = false;
    bool trackerFollow = true;  // the Tracker's Follow, apart from the Piano Roll's
    bool overviewSong = false;  // the overview in Song mode shows the whole Song
    // Launch: the MIDI keys and pads C2 to B2, on every channel, pick the patterns and the banks instead of
    // playing; off when the plugin starts, like the other switches of the Piano Roll.
    bool launch = false;
    int figure = 0, chord = -1;
    // View: first step shown, absolute note at the bottom of the grid (C3), edit cursor (step, row 0 at the top).
    int viewStart = 0, viewAbsBase = 48;
    int seqZoom = 1;  // Piano Roll: 1, 2 or 4 columns where ×1 has one
    int seqFold = 0;  // Piano Roll Fold: 0 every row, 1 the scale's, 2 the pitches used
    int curStep = 0, curRow = 6;
    // Tracker: the cursor's step and field (the track is the focused one) and the first track shown.
    int trackerRow = 0, trackerField = 0, trackerFirst = 0;
    std::array<int, 4> trackerMarks{-1, -1, -1, -1};  // bookmarks of lines, Ctrl+1 to 4
    // Keyboard cursor of the arpeggio table (arpCur, arpRow: step, row 0 at the top = +24).
    int arpCur = 0, arpRow = 24;
    // Keyboard cursor of the Modulation table (ornCur, ornRow: step, row 0 at the top = ornBase + 24) and the
    // semitones of its bottom pitch row.
    int ornCur = 0, ornRow = 12, ornBase = -12;
    int ornFirst = 0;  // first step shown of the 128
    // The pitch table of the bank the Modulation window shows and edits: 1 to 254, 0: the sound's own
    // rows; the amplitude of its grid (the bank keeps none).
    int ornTable = 0, ornTableRange = 12;
    // Instrument shown in the Drum Kit window (kitInst: slot 0 kick to 7 tom 2).
    int kitInst = 0;
    // Instruments window: the slot under its keyboard cursor (-1: none), the instrument copied (Ctrl+C,
    // Copy), "Used only".
    int insCursor = -1;
    std::optional<plugin::Instrument> insClip;
    bool insUsedOnly = false;
    // Patches window: per track, the patch last loaded into it from the library (its name, the track's sound
    // right after and the sound before, which Compare plays while `comparing`); the category shown (nullopt: all; an
    // empty text: the patches without one), Favourites only, the patch under the keyboard cursor (-1: none).
    struct PatchLoad {
        std::string name;
        plugin::PatchEntry after, before;
        bool comparing = false;
    };
    std::array<std::optional<PatchLoad>, plugin::kTracks> patchLoads{};
    std::optional<std::string> libCategory;
    bool libFavOnly = false;
    int libCursor = -1;
    // Track FX's clipboard: an effect or the whole chain, as plugin::fxPresetText gives it; empty: nothing.
    std::string fxClip;
    // Slot shown in the Digidrums editor.
    int digiSlot = 0;
    // A tune loaded in the YM Player by the Listen button of the subsong box: an editor closed before the box
    // forgets it when it opens again.
    bool listening = false;
    // Computer keyboard: the held notes follow an octave change (Follow) or keep their pitch (Keep, kbdFollow of the
    // prototype).
    bool kbdFollow = false;

    // Clipboards (noteClip, rectClip, blockClip, rowClip, patClip).
    std::optional<ymseq::NoteClip> noteClip;
    std::optional<std::vector<ymseq::RectNote>> rectClip;
    std::optional<ymseq::BlockClip> blockClip;
    std::optional<std::pair<ymseq::Row, ymseq::Lane>> rowClip;
    std::optional<ymseq::Pattern> patClip;
    std::optional<std::vector<ymseq::SongEntry>> songClip;
    // Tracker: a block of steps of one or more tracks, every row; its own, not the grid's.
    std::optional<std::vector<ymseq::BlockClip>> trackerClip;
    // Clipboard of the grid filled last (note, box or block of steps): what ^V pastes at the cursor without a
    // selection.
    enum class GridClip { None, Note, Rect, Block };
    GridClip lastGridClip = GridClip::None;

    // The editor's single undo history (every window pushes into it, SeqWindow::undo and redo apply it): 50 steps on
    // each side (ymseq::UndoHistory).
    ymseq::UndoHistory<UndoEntry> undo;

    // Open floating windows and their places, by name ("seq", "song", "mix"...).
    std::map<std::string, WindowPlace> windows;

    // File of each kind (plugin::FileKind) chosen by the last Save or Save as: the one that Save rewrites (fileNames
    // of the prototype, forgotten with the page), a binary file; empty: Save opens the dialog.
    std::array<std::string, plugin::kFileKinds> files{};
    // Patch library last exported (Export of the Patches window; Import suggests it too) and last file played (File >
    // Play): suggested by the next dialog.
    std::string patchFile, playFile;
    // Last file of each entry of File > Import: MIDI file, Tracker song (XM, MOD, S3M, OKT,
    // maxYMiser, YM-Tracker), SNDH / YM file: suggested by the next dialog.
    std::string midiFile, trackerFile, sndhFile;
};

}  // namespace stym::pluginui
