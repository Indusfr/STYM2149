// STYM2149 — ymengine: voice engine (32-channel, 3-channel and dual-chip modes)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Takes over the engine of the prototype (worklet YMProc: allocation and triggering of voices, generators, ADSR,
// vibrato, modulation table, slides, arpeggio played on the keyboard) on top of the ymcore emulation:
// - 32-channel mode: each voice is a virtual YM channel computed by events (VirtualChannel), mixed in floating
//   point on two buses at the internal step, each resampled once;
// - 3-channel and dual-chip modes: the voices write the registers of real chips (ChipRenderer), noise and
//   envelope registers shared between the voices; mono output like the ST.
// Timer effects go through the MFP 68901 (quantised) or are continuous (TimerMode::Free).
//
// Audio thread: render() and the event functions do not allocate, do not lock and make no system call.
// prepare() allocates. The engine is not shared between threads: the plugin passes it settings and
// events from its audio thread.
#pragma once
#include <array>
#include <bitset>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "ymcore/ChipRenderer.h"
#include "ymengine/Dma.h"
#include "ymengine/DrumKit.h"
#include "ymengine/Mfp68901.h"
#include "ymengine/Params.h"
#include "ymengine/Sequence.h"

namespace stym::ymengine {

enum class VoiceTag : uint8_t { Manual, Arp, Sequencer, Chord, Echo };  // Echo: repeat of a note

// Outputs of a render. The separate outputs (plugin buses, STYM2149_SPEC.md §7) are mono and go through the same
// output stage as the main mix (main level, tanh or linear):
// - track: the track alone, after its mixer (level, mute, solo) and without panning. In 32-channel mode, its sum
//   is the one that enters the mix; in 3-channel mode, it is the chip rendered with only the channels of the track
//   (channels of the other tracks off), as the mixing of the chip is not linear. It must have been requested at
//   preparation (EngineConfig::trackOutputs);
// - chip: each chip of the 3-channel modes; silent in 32-channel mode (the channels are virtual there).
// A null pointer: output not wanted for this render.
// Frame of the register recorder: the state of a chip of the 3-channel modes at the start of a
// replay tick, as a YM file player would replay it at each tick (YM6 and SNDH exports):
// - reg: R0 to R13 as written to the chip, writes dated at the start of the frame included; the muted channels
//   (mute, solo) have a zero volume in it, as heard;
// - r13: R13 written during the previous frame (envelope retrigger), or first frame of a take where a channel
//   is at envelope volume; otherwise a player does not write it again;
// - fx: timer effect of each channel (SID, Sync Buzzer, Digidrum, sampled Chipdrum, FM Voice), whose writes fall
//   between two frames: generator, value (SID: high volume; Sync Buzzer: R13 shape; Digidrum and Chipdrum: slot;
//   FM Voice: steps of its wave, 1 to 16) and timer setting (the MFP one; in Free mode, the closest MFP setting);
//   FM Voice: wave holds the index in kFmMultiples of each step, or with semis its semitones above the note,
//   and the tone period of the channel in reg is the note's, which step i divides by its multiple or brings
//   its semitones up (fmSemitonePeriod);
//   restart: the timer of the channel fired during the previous frame (attack: a Digidrum restarts at the start
//   of its sample), or it is the first frame of the take;
// - sync: parameter of the last Zxx command of the sequencer since the previous frame (demo sync, written by the
//   SNDH export), -1 without Zxx.
struct RegisterFrame {
    struct Effect {
        bool on = false;
        Generator gen = Generator::Chip;
        uint8_t value = 0;
        MfpSetting timer{};
        bool restart = false;
        std::array<uint8_t, 16> wave{};  // FM Voice: its steps; kFmMultiples indices, or semitones
        bool semis = false;
        // Sync Buzzer: its Timer B, the shape that restarts the envelope at its rate (hzB), 0 when off.
        uint8_t shapeB = 0;
        double hzB = 0;
        bool operator==(const Effect&) const = default;
    };
    std::array<uint8_t, 14> reg{};
    bool r13 = false;
    std::array<Effect, 3> fx{};
    int16_t sync = -1;
    // STE bass and treble playing at the frame, in dB (lmc1992Step), 0 = flat: the Settings or a bxx/txx command.
    // Recorded with Computer STE and Output chain STE only, otherwise flat.
    int8_t bass = 0, treble = 0;
    // The LMC1992's master, left and right volumes and mix at the frame, as the data of their commands (gxx, lxx, rxx,
    // mxx): the TOS setting, unless the machine plays them (Computer STE, Output chain STE).
    uint8_t lmcMaster = kLmcMasterMax, lmcLeft = kLmcSideMax, lmcRight = kLmcSideMax, lmcMix = kLmcMixYm;
    bool lmcDefault() const noexcept {
        return lmcMaster == kLmcMasterMax && lmcLeft == kLmcSideMax && lmcRight == kLmcSideMax && lmcMix == kLmcMixYm;
    }
    bool operator==(const RegisterFrame&) const = default;
};

// STE DMA sound at a frame of the recorder. Only one DMA channel on the hardware: the DMA voice started
// most recently takes it at its attack and keeps it until its end (older voices do not come back to it).
struct DmaFrame {
    bool on = false;
    bool restart = false;  // started since the previous frame, or first frame of the take
    uint8_t slot = 0;      // slot of the DMA bank (0 to kDmaSlotsMax - 1)
    uint8_t voices = 0;    // DMA voices that sound (more than one: layered)
    float step = 1;        // pitch ratio (1: rate of the sample)
    float gain = 1;        // volume of the note, from 0 to 1
    uint32_t start = 0;    // first frame of the slot read at the attack (its Start, then Oxx)
    float level = 1;       // per track only (DmaTracksFrame): the level of the note and its fade, from 0 to 1
    bool operator==(const DmaFrame&) const = default;
};
// The DMA voices of an STE at a frame of the recorder, track by track: what a routine that mixes the eight
// DMA tracks plays, where DmaFrame keeps the one voice of the hardware channel. restart: the voice of the track
// started since the previous frame.
struct DmaTracksFrame {
    std::array<DmaFrame, 8> track{};
    bool operator==(const DmaTracksFrame&) const = default;
};

// Buffers of one render of n samples: left and right are required (the main mix); the separate outputs and the
// metronome are optional, as described above RegisterFrame.
struct Outputs {
    float* left = nullptr;
    float* right = nullptr;
    std::array<float*, kTracks> track{};
    std::array<float*, kMaxChips> chip{};  // one per chip of the Authentic modes
    // Metronome alone, mono, added to what is there; null: added to left and right. The plugin adds it to its output
    // after taking the oscilloscope and the output meters (third DAW test, item 27).
    float* click = nullptr;
};

// The ST trackers' volume table (GlobalParams::ymMix): the volumes of channels A, B and C (A the loudest) for
// each level of the mix, 0 (the three at 0) to 255 (the three at 15), the mix rising evenly between them.
const std::array<std::array<uint8_t, 3>, 256>& ymMixTable() noexcept;
// The volumes of channels A, B and C that table t plays for level x of the mix: x is the sum of the channels'
// bytes, signed, each × its volume / 64 × 64 / the main volume (0: silence), played at the table's nearest index
// (ymTableIndex: its middle + x, its middle + 4x in Hextracker's 1024 finer levels), clamped at its ends. The tables
// keep their routines' order: WizzCat's and DNT Crew's go from the loudest to silence (the wave turned over, as on
// those STs).
std::array<uint8_t, 3> ymTableVolumes(YmTable t, double x) noexcept;
int ymTableIndex(YmTable t, double x) noexcept;
int ymTableSize(YmTable t) noexcept;
std::array<uint8_t, 3> ymTableAt(YmTable t, int index) noexcept;

// The voice engine. Its owner (the plugin's Driver, an offline render, a test) prepares it outside the audio thread,
// then makes every other call from the one thread that renders; the state lives in Impl (src/EngineImpl.h).
class Engine {
public:
    // Voices: one per track, kSeqChordVoices sequencer chord voices per track (seven, five before),
    // 16 free voices: 528 with the 64 tracks. With five chord voices it was 112 with the 16 tracks of the prototype,
    // 208 with 32, 400 with 64. Indices: voice t is the voice of track t,
    // kTracks + kSeqChordVoices × t + k the chord voice of rank k of track t, then the free voices. In the 3-channel
    // modes, voice 3 × chip + channel plays a channel of a chip, and the voices from 3 × chips on (6 to 13 with two
    // chips) the DMA tracks of the STE machines.
    // Sizes of the three voice ranges above, and their total.
    static constexpr int kLaneVoices = kTracks;
    static constexpr int kChordVoices = kTracks * kSeqChordVoices;
    static constexpr int kPoolVoices = 16;
    static constexpr int kVoices = kLaneVoices + kChordVoices + kPoolVoices;
    static constexpr uint32_t kMaxEvents = 1024;  // events per call to render()
    static constexpr uint32_t kChunk = 256;       // largest render slice, in samples

    // Construction and destruction allocate and free: never on the audio thread. Not copyable (owns Impl).
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Allocates everything the render needs. Settings and kit are kept.
    void prepare(const EngineConfig& config);
    // Immediate silence: voices cut, chips and buses reset, pending events dropped.
    void reset() noexcept;

    // Change of voice mode: all the voices are cut. VBL rate: taken at the next frame.
    void setGlobal(const GlobalParams& g) noexcept;
    const GlobalParams& global() const noexcept;  // the settings as clamped and held by the engine
    // Speed of the sequencer's rows (the YM/MOD Player's Speed with Pitch Fixed, Indus, 05/11/2026 13:41): 1
    // plays them at their tempo, 2 twice as fast; the rows' BPM or ticks, their gates, slides and the tick commands
    // (Cxx, Dxx, Rxx) follow, the voices' VBL frames and the notes' pitch do not. Internal clock only. Audio thread.
    void setTempoScale(double scale) noexcept;
    // The tempo of the Song's automation curve at this block, 0: none. Played while the Song plays, above the
    // entries' tempos, under the commands of the BPM row and the host's tempo.
    void setTempoCurve(double bpm) noexcept;
    // The ticks per row of the Song's TK curve at this step, 0: none. In Ticks timing while the Song plays: a
    // change of its value sets the speed at the row it reaches, before that row's own Sxx.
    void setSpeedCurve(int ticks) noexcept;
    // Sound, arpeggio and mixer of a track. The sound is frozen in the voices at the attack (like the prototype); the
    // mixer (level, panning, mute, solo) applies live in 32-channel mode.
    void setTrack(int track, const TrackParams& t) noexcept;
    const TrackParams& track(int track) const noexcept;
    // Mixer of a track at sample `offset` of the next render().
    void setTrackMix(uint32_t offset, int track, const TrackMix& mix) noexcept;

    // Chipdrum kit (samples and frames recomputed, without allocation).
    void setKit(const KitParams& kit) noexcept;
    const KitParams& kit() const noexcept;
    // Digidrum sample of a slot (0 to kDigidrumSlotsMax - 1): 4-bit values (0-15) at 7 800 Hz. An empty slot plays
    // nothing; the voices playing the slot stop. setUserSample copies them (it allocates: not on the audio thread);
    // shareUserSample reads them where they are, without copy or allocation, the caller keeping them unchanged until
    // the slot is set again or the engine destroyed (the driver gives the buffers of its snapshot). Values
    // above 15 play as 15. userSample: the values read.
    void setUserSample(int slot, std::span<const uint8_t> nibbles);
    void shareUserSample(int slot, std::span<const uint8_t> nibbles) noexcept;
    std::span<const uint8_t> userSample(int slot) const noexcept;
    // 8-bit source of a Digidrum slot, only for the editor's preview of the source: read where it is, as
    // shareUserSample; a source that is not as long as the 4-bit values is not played.
    void shareDigidrumSource(int slot, std::span<const int8_t> source) noexcept;
    // Playback of a Digidrum slot (rate, root note, fine tune, loop), read at the attack (the loop)
    // and at each pitch computation (the rate). Values brought within their ranges.
    void setDigidrumSlot(int slot, const DigidrumSlot& s) noexcept;
    const DigidrumSlot& digidrumSlot(int slot) const noexcept;

    // STE DMA bank, played by the DMA voices (Generator::Dma) with the STE machine
    // (GlobalParams::ste): settings of the slots (rate, mono or stereo, root note, loop), read at the attack, and
    // signed bytes of a slot (0 to kDmaSlotsMax - 1; the voices playing it stop), copied by setDmaSample (it
    // allocates), read where they are by shareDmaSample (no allocation; same rule as shareUserSample).
    void setDma(const DmaParams& p) noexcept;
    const DmaParams& dma() const noexcept;
    void setDmaSample(int slot, std::span<const int8_t> bytes);
    void shareDmaSample(int slot, std::span<const int8_t> bytes) noexcept;
    std::span<const int8_t> dmaSample(int slot) const noexcept;

    // Events, at sample `offset` (0 ≤ offset < n) of the next render(n). Beyond kMaxEvents per block, events are
    // ignored (counter droppedEvents()).
    //
    // Notes: `track` < 0 follows the keyboard playing (the focused track, switched on or off, and with Layer
    // every active track besides); `track` ≥ 0 plays this track alone, active or not (routing by MIDI channel), the
    // keyboard arpeggio applying only to the focused track. A track beyond the current mode (3-channel: 4 tracks per
    // chip) is ignored. noteOff(track ≥ 0) only releases the notes of this track. Velocity 1 to 127 (above: 127); 0
    // or less is a noteOff.
    // `channel` 1 to 15: a note of that MPE member channel, whose bend, pressure and slide its channel sets
    // (mpeBend, mpePressure, mpeSlide); noteOff then releases the note of that channel only.
    void noteOn(uint32_t offset, int note, int velocity, int track = -1, int channel = 0) noexcept;
    void noteOff(uint32_t offset, int note, int track = -1, int channel = 0) noexcept;
    // Drum pad, 0 to kDrumPads - 1: pads 0 to 7 play the Chipdrum sounds 1 to 8, pads 8 to 15 the Digidrum
    // pads 1 to 8 (each the Digidrum its track chose, TrackPatch::digiPads), as the on-screen pads of a drum
    // track do (no arpeggio, the hit plays to its end). They play on
    // the focused track when it is active and plays that sound, else the first active track with that sound,
    // else the first active drum track, else the first track with that sound, else the focused track, which then
    // plays the hit with that sound. `track` ≥ 0: that track alone (routing by channel), active or not.
    // drumPadOff ends the sustain loop of a Digidrum. Velocity as noteOn.
    void drumPad(uint32_t offset, int pad, int velocity, int track = -1) noexcept;
    void drumPadOff(uint32_t offset, int pad) noexcept;
    // Pitch bend and wheel: all the tracks (`track` < 0) or only one. The bend drives what GlobalParams::bendTarget
    // says, the pitch by default.
    void pitchBend(uint32_t offset, double semitones, int track = -1) noexcept;
    // Modulation wheel, 0 to 1: what GlobalParams::wheelTarget says, at the VBL cadence. By default a vibrato
    // added to that of the track, up to GlobalParams::expressCents, at the speed of the track (like the vibrato of the
    // prototype). Drums have none.
    void modWheel(uint32_t offset, double amount, int track = -1) noexcept;
    // Aftertouch: the pressure, 0 to 1, of a channel on all the tracks (`track` < 0) or one, and that of one
    // note (polyphonic aftertouch). A note takes the higher of the two; GlobalParams::aftertouch says what it drives,
    // at the VBL cadence like the wheel. Drums have none.
    void channelPressure(uint32_t offset, double amount, int track = -1) noexcept;
    void notePressure(uint32_t offset, int note, double amount, int track = -1) noexcept;
    // MPE: the bend in semitones, the pressure (0 to 1) and the slide (CC74, 0 to 1, 0.5 changes nothing) of
    // member channel 1 to 15, for its sounding notes and the next ones. The pressure drives what the aftertouch drives,
    // the slide what GlobalParams::mpeSlide says.
    void mpeBend(uint32_t offset, int channel, double semitones) noexcept;
    void mpePressure(uint32_t offset, int channel, double amount) noexcept;
    void mpeSlide(uint32_t offset, int channel, double amount) noexcept;
    void allNotesOff(uint32_t offset) noexcept;   // panic: 64-sample fade (allOff)
    void releaseManual(uint32_t offset) noexcept; // change of timbre: cuts the manual playing (manOff)
    // The MIDI controller is gone: every key held is released, as by its note off (the arpeggio stops).
    void releaseKeys(uint32_t offset) noexcept;
    // Start of the YM Player (ymplay of the prototype): manual playing, chords and sequencer notes released
    // (killTag 'man' and 'seq', without hard fade).
    void releaseForPlayer(uint32_t offset) noexcept;
    void midiClock(uint32_t offset) noexcept;     // MIDI clock pulse (24 per quarter note)
    // MIDI Start, Stop and Continue real-time messages: they restart the arpeggiator's clock count and drive the
    // sequencer, except in Host sync (GlobalParams::seqClock).
    void midiStart(uint32_t offset) noexcept;
    void midiStop(uint32_t offset) noexcept;
    void midiContinue(uint32_t offset) noexcept;
    void midiSongPosition(uint32_t offset, int sixteenths) noexcept;  // SPP, in sixteenth notes
    // Program Change: the track (`track` ≥ 0) or all the tracks (`track` < 0) from now on play
    // instrument `program` (1 to kInstruments; MIDI reaches 1 to 127) instead of their sound, or their sound
    // again (0), like the INS row: notes played live (keyboard arpeggio included) and sequencer steps whose INS row
    // is 00. The notes that are sounding keep their sound; a drum track has no instrument. Above kInstruments: ignored.
    void programChange(uint32_t offset, int program, int track = -1) noexcept;

    // Sequencer. The patterns and the Song come from an immutable snapshot, read by the audio thread: its
    // owner keeps it alive until another one has replaced it (next setSequence). nullptr: nothing.
    void setSequence(const SeqData* data) noexcept;
    // Instruments of the project, read like the patterns: its owner keeps the table alive until the
    // next call. A melodic step whose INS row is n (1 to 255) plays instrument n instead of the sound of its track
    // (sound, volume and arpeggio; level, panning, gate and role of the track stay those of the track);
    // an empty slot, or nullptr: the sound of the track.
    void setInstruments(const InstrumentBank* bank) noexcept;
    // The sound played by a preview of instrument kAuditionIns (the Patches window's Alt+click), kept alive
    // like the instruments; nullptr or not used: the track's sound.
    void setAudition(const Instrument* ins) noexcept;
    // Transport of the host for the next block (Host sync), to give before render().
    struct HostTransport {
        bool playing = false;
        double ppq = 0;           // position in quarter notes at the first sample of the block
        double bpm = 120;
        int sigNum = 4, sigDen = 4;  // time signature
        bool hasBar = false;      // the host gave barPpq
        double barPpq = 0;        // start of the current bar, in quarter notes
    };
    void setHostTransport(const HostTransport& t) noexcept;
    // Playback (Play of the prototype): start at the current pattern, or at the first block of the Song. Stop: the
    // sequencer notes are released.
    // fromStep: 0 the start; n the step n - 1 of the pattern (Shift+Space), outside the Song.
    // resume: in Song mode, from where the last Stop left the Song; otherwise from its start.
    // countIn: bars of metronome (0 to 2) before the first step, internal clock only.
    void seqPlay(uint32_t offset, int fromStep = 0, bool resume = false, int countIn = 0) noexcept;
    void seqStop(uint32_t offset) noexcept;
    // Pause: the internal clock held and the notes cut, the position kept; pause false, or a Play, takes
    // the playback up. No effect with an external clock (Host, MIDI).
    void seqPause(uint32_t offset, bool pause) noexcept;
    // Steps played in a loop outside the Song (the Piano Roll's Ctrl+Space): after step `to`, the pattern
    // goes back to step `from` (every track by as many steps). from < 0 (or a Stop): no loop. No effect in Host sync.
    void seqLoopSteps(uint32_t offset, int from, int to) noexcept;
    // Pattern played: when stopped, at once; during playback, at the end of the loop (queue of the prototype).
    void seqSelectPattern(uint32_t offset, int pattern) noexcept;
    // Session view: the clip `pattern` (a pattern's lane; -1: stopped) launched on `track` (-1: on every
    // track, a scene); when stopped at once, during playback at the next start of the pattern played. The first
    // launch enters the session, the tracks going on with the pattern played; sessionOff goes back to the pattern
    // or the Song at once.
    // flip: launched with Alt, the clip plays the Song's curves the other way (SeqStatus::clipFlip).
    void sessionLaunch(uint32_t offset, int track, int pattern, bool flip = false) noexcept;
    void sessionOff(uint32_t offset) noexcept;
    // Jump to a Song entry (songStep, Enter in the Song window): its pattern becomes the pattern played at once,
    // the current step kept; during playback, the entry restarts at its first repeat and the next one is queued
    // again (songArm). When stopped, the next Play starts again from the first entry, as in the prototype. No
    // effect in Host sync playback (the host places the Song) or without a Song.
    void seqSongJump(uint32_t offset, int entry) noexcept;
    // Playback from the start of Song entry `entry` (the first playable one from it), stopping first if it plays:
    // the YM Player's Rewind and Fast Forward. The restart is not logged as a stop. No effect in Host sync
    // or without a Song in Song mode.
    void seqPlayFrom(uint32_t offset, int entry) noexcept;
    // Playback taken to step `step` of Song entry `entry`, counted over its repeats (the Sequencer window's Bars
    // clicked while it plays, Indus 18/11/2026 08:02): stopped and started again there, at the tempo of the BPM
    // rows before it. Stopped, the next Play starts there. No effect in Host sync or without a Song.
    // `pass`: the jumps already taken by the jump whose section holds the entry: a pass replayed plays only
    // the jumps left after it (0: the first pass).
    void seqLocate(uint32_t offset, int entry, int step, int pass = 0) noexcept;
    // The pitch table of the bank (1 to kPitchTables; 0: none) that the notes played on `track` take from now on,
    // those of the keyboard and of MIDI, not those of the sequencer, which take the table of their Mxx: the
    // Modulation window's Listen with a table of the bank shown. A note sounding keeps its table.
    void listenTable(uint32_t offset, int track, int table) noexcept;
    // Preview of a note written in the grid of a drum track (seqprev): same path as the sequencer.
    void seqPreview(uint32_t offset, int track, int note, double accent, int instrument = 0) noexcept;
    // Preview of an instrument of the Chipdrum kit (Audition button of the Drum Kit window, drumprev): its
    // 32-channel sample, played as is into the main output, whatever the track.
    void drumPreview(uint32_t offset, int slot) noexcept;
    // Preview of a Digidrum slot (editor): from Start to End, at its rate and fine tune, through the
    // level table of the chip (one channel alone), added to the mix like the preview of the kit. With the slot's Loop
    // on, the part repeats until digidrumStopPreview or until Loop goes off; otherwise it plays once.
    // `source`: the slot's 8-bit source instead of its 4-bit values, over the same part and loop, so that the
    // conversion can be heard against what it came from.
    void digidrumPreview(uint32_t offset, int slot, bool source = false) noexcept;
    void digidrumStopPreview(uint32_t offset) noexcept;
    // Preview of a DMA slot (DMA window): at its rate, centred, added to the mix like that of a Digidrum, whatever
    // the machine, once or in a loop as a Digidrum's; only one at a time. The panic (allNotesOff) stops both.
    // `note`: played at this MIDI note against the slot's root note (-1: at its rate); `tone`: through the
    // bass and treble of the Microwire of the first chip.
    void dmaPreview(uint32_t offset, int slot, int note = -1, bool tone = false) noexcept;
    void dmaStopPreview(uint32_t offset) noexcept;
    // Preview of frames [from, to) of a DMA (`dma`) or Digidrum slot, whatever its part, once or in a `loop` (the
    // SAMPLE EDITOR); `source`: a Digidrum's 8-bit source; `joint` (Listen to the joint): it starts
    // 200 ms before `to`, then loops from `from`. Stopped like the slot's own preview.
    void samplePreview(uint32_t offset, bool dma, int slot, uint32_t from, uint32_t to, bool loop,
                       bool source = false, bool joint = false) noexcept;

    // State of the sequencer for the interface (read between two renders). queued: -1 when nothing is queued;
    // pattern and queued are also -1 for a Rest or NoteOff entry of the Song.
    struct SeqStatus {
        bool playing = false;
        bool clockRunning = false;   // MIDI clock: SYNC (Start/Continue received) or STOP
        bool paused = false;         // Pause pressed during the playback
        int pattern = 0, queued = -1;
        int step = -1;               // global step shown (-1 when stopped)
        int64_t stepAbs = -1;        // steps since the start (tracks with their own length)
        int countIn = 0;             // beats of the count-in left before the first step
        // How far into the step played, 0 to 1 (Indus, 15/11/2026 23:04): the Tracker's Centered view
        // scrolls by the pixel between two steps.
        double stepFrac = 0;
        int songPos = 0;             // Song entry played (index in SeqData::song)
        // Song: repeat of the entry played (0 first), the entry queued after it (-1: not yet, from the start
        // of its last repeat on) and whether that one is reached by going back to the restart point (the Song's end).
        int songRep = 0, songQueued = -1;
        bool songWraps = false;
        // The pass of the entry played through the section its Loop entry replays (Indus, 26/11/2026 04:38):
        // 0 the first time, 1 after one jump back, and so on; 0 outside a section. With songPos and songRep it tells
        // which place of the Song as played is the current one, an entry replayed by a jump being played twice.
        int songPass = 0;
        // Where a resumed Play takes the Song up: its entry (-1: none, the Song's start), repeat and step
        // (the Sequencer's cursor follows it, S-6).
        int resumePos = -1, resumeRep = 0, resumeStep = 0;
        // Session view: whether it plays, each track's clip (-1: stopped) and the clip launched next (-1: a
        // stop, -2: nothing).
        bool session = false;
        std::array<int16_t, kTracks> clip{}, clipNext{};
        // Alt+click: bit t, track t's clip (clipFlip) or the clip launched next (clipNextFlip) plays the
        // Song's automation curves the other way from its trigger's rule, for that launch only.
        uint64_t clipFlip = 0, clipNextFlip = 0;
        // Where each track is in its clip and the clip's length, in steps (the progress of the cells; 0 outside it).
        std::array<int16_t, kTracks> clipStep{}, clipLen{};
        // Each track's step in its loop and the loop's length, in its own steps (polymetry; -1 when stopped).
        std::array<int16_t, kTracks> trackStep{}, trackLen{};
        double bpm = 0;              // tempo played (Song block or free tempo)
        int speed = 0;               // Ticks timing: ticks per row played, 0 otherwise
        double externalBpm = 0;      // MIDI clock: measured tempo
    };
    SeqStatus seqStatus() const noexcept;
    // Called at the start of each step of the sequencer, its position already in seqStatus(), before the tracks play
    // it (on the audio thread, within render): the Driver sets the automated parameters of that step there.
    using StepHook = void (*)(void* user, Engine& engine) noexcept;
    void setStepHook(StepHook hook, void* user) noexcept;
    // Step of the table played by the keyboard arpeggio (astep of the prototype: arpeggio of the focused track in
    // Table mode, of the held notes), -1 otherwise.
    int arpStep() const noexcept;

    // Meters and oscilloscopes of the tracks (Mixer window of the prototype: chPk, scopeBuf). Peak: highest level
    // of a voice of the track since the previous read (1 = one channel alone at index 31 of the level table;
    // level, mute, solo, accent and drum gain included, without panning or main volume);
    // oscilloscope: sum of the voices of the track, kScopeRate points per second (one point every 8 samples at
    // 48 kHz in the prototype), the last kScopePoints. In 3-channel mode: level of the chip channels used by the
    // track (last note played on the channel).
    static constexpr int kScopePoints = 128;
    static constexpr double kScopeRate = 6000;
    // A stereo DMA sample: peak holds its left side's peaks, peakR its right side's (the same for the other
    // voices), side half the difference of the right and left sides around scope, their mean (0 without one).
    // panL, panR: the constant-power gains of each track's panning at the read (mixer or PAN row), which take the
    // meters and the oscilloscope to the left and right outputs (Indus, 30/10/2026 03:29-03:39).
    // reduction, masterReduction: the deepest gain reduction of the compressor of each track's effects and of the
    // Master effects since the previous read, in dB (0 or less).
    struct TrackMeters {
        std::array<float, kTracks> peak{}, peakR{}, panL{}, panR{};
        std::array<float, kTracks> reduction{};
        float masterReduction = 0;
        // the peaks before and after each track's effects since the previous read (0 while its effects bus
        // is silent), and the tracks whose effects a cell of the FX row is playing (bit = track).
        std::array<float, kTracks> fxIn{}, fxOut{};
        uint64_t fxCells = 0;
        // the peaks before and after MASTER FX, the reductions of its limiter and of the bands of its
        // multiband compressor (dB, 0 or less), since the previous read.
        float masterIn = 0, masterOut = 0, limiterReduction = 0;
        std::array<float, kMultiBands> bandReduction{};
        std::array<std::array<float, kScopePoints>, kTracks> scope{}, side{};
        uint32_t scopePos = 0;  // next point written: the oldest
    };
    // Copies the meters and resets the peaks (audio thread, between two renders).
    void takeMeters(TrackMeters& out) noexcept;
    // Copies the tracks' oscilloscopes alone, as takeMeters (the Player's projects in the Mixer).
    void copyScopes(std::array<std::array<float, kScopePoints>, kTracks>& scope,
                    std::array<std::array<float, kScopePoints>, kTracks>& side, uint32_t& pos) const noexcept;
    // The focused track at the host rate: its voices' levels as the oscilloscope above sums them, every
    // sample instead of kScopeRate points a second, for the main window's spectrum analyser when its source is the
    // track (kScopeRate's 3 kHz cut its top off). setFocusScope (audio thread, between two renders): the track,
    // -1 none (nothing gathered). focusScope: its last n samples (n ≤ kFocusSamples), oldest first; the track.
    static constexpr int kFocusSamples = 2048;
    void setFocusScope(int track) noexcept;
    int focusScope(float* out, int n) const noexcept;
    // The peaks alone, copied then reset, without the rest of the meters (VOICES of the YM/MOD Player).
    void takePeaks(std::array<float, kTracks>& peak, std::array<float, kTracks>& peakR) noexcept;
    // 3-channel modes: the lowest and highest 5-bit level of each channel of the chips (A, B, C of chip 1, then of
    // chip 2...: chip k's channel c at 3k + c) since the previous read, after the chip's mixer, then reset; low > top:
    // nothing rendered. The YM/MOD Player's meters of what the YM plays, every chip's VOICES.
    using ChipLevels = std::array<uint8_t, 3 * kMaxChips>;
    void takeChipLevels(ChipLevels& low, ChipLevels& top) noexcept;
    // 3-channel modes: the channels of each chip seen playing a sample since the previous read (chip k's byte, bit c:
    // channel c; ymcore::DigiDetect, every chip), then reset.
    void takeChipDigi(std::array<uint8_t, kMaxChips>& seen) noexcept;
    // What the Player view cuts, above the project's own mutes and solos: bit t of `tracks` track t, bit
    // 3k + c of `channels` channel c of chip k (3-channel modes). Applied at the start of the next block.
    void setPlayerMutes(uint64_t tracks, uint64_t channels) noexcept;
    // What a track plays now (VOICES of the Player in 16 to 64 channels): its newest voice sounding (one not
    // fading out first), its instrument (0: the track's sound), generator, MIDI note and flags. Commands may change
    // the instrument and the generator during a song, hence read at each publication. Rendering thread.
    struct TrackNow {
        uint16_t ins = 0;
        int8_t gen = -1;   // Generator, -1: no voice sounds
        int8_t note = -1;
        uint8_t flags = 0;  // kNowTone, kNowNoise, kNowEnvelope, kNowSample
        bool operator==(const TrackNow&) const = default;
    };
    static constexpr uint8_t kNowTone = 1, kNowNoise = 2, kNowEnvelope = 4, kNowSample = 8;
    void trackNow(std::array<TrackNow, kTracks>& out) const noexcept;
    // The oscilloscope of track `t` (as takeMeters gives it), oldest point first, added to `scope` and `side` without
    // reading the meters: the DMA oscilloscope of the YM/MOD Player's project.
    void addTrackScope(int t, std::span<float> scope, std::span<float> side) const noexcept;
    // The constant-power gains of each track's panning now, as takeMeters gives them.
    void trackPans(std::array<float, kTracks>& left, std::array<float, kTracks>& right) const noexcept;

    // Log of the sequencer decisions (parity tests with the prototype): filled without allocation as long as the
    // capacity reserved by the caller allows.
    // The exports also read from it the track of an attack and the nominal tempo of each step, outside
    // the comparison with the prototype.
    struct SeqLogRecord {
        uint64_t sample;   // sample since the reset
        char op;           // operation (format: tests/unit/test_proto_seq.cpp)
        int16_t voice;
        int32_t a, b;
        double x, y, z;
        int16_t track = -1;  // 'T' (attack): track that plays the note; -1 otherwise
        double bpm = 0;      // '@' (step): nominal tempo, without swing or groove (Ticks: 60 × VBL / (speed × steps
                             // per quarter note)); 0 otherwise
        int16_t entry = -1;  // '@' (step): Song entry played (maxYMiser export); -1 outside the Song
    };
    void setSeqLog(std::vector<SeqLogRecord>* log) noexcept;
    // Chord voices of a track that a note of another rank or the tail of the track's note may take:
    // all seven by default; the comparison with the prototype gives its five.
    void setLentChordRanks(int n) noexcept;
    // Voices cut on top of the tracks' mute and solo (the Player view): bit 0 A, 1 B, 2 C of every chip, in
    // the chip modes; the studio modes leave it out.
    void setVoiceMuteExtra(uint32_t mask) noexcept;

    // Stereo render of n samples (in 3-channel mode, left = right).
    void render(float* left, float* right, uint32_t n) noexcept;
    // Render with separate outputs.
    void render(const Outputs& out, uint32_t n) noexcept;

    // Bass and treble settings of the STE chain, without reallocation: the filters keep their state.
    // `glide`: changed during playback, the shelves move to it over the time of setToneGlide (0 ms by default,
    // at once as the LMC1992 does). The bass and treble commands of the sequencer override it from their step
    // until the next setting or Play.
    void setBoardTone(int bassDb, int trebleDb, bool glide = false) noexcept;
    // The bass and treble of one machine of Multi-PSG, chip `chip`; chip 0 has every output in 16 to 64 ch.
    void setMachineTone(int chip, int bassDb, int trebleDb, bool glide = false) noexcept;
    // Glide of the bass and treble changed during playback, 0 to ymcore::kToneGlideMsMax ms (Settings).
    void setToneGlide(double ms) noexcept;
    // Bass and treble playing now (setting or command of the sequencer), in dB.
    int boardBass(int chip = 0) const noexcept;
    int boardTreble(int chip = 0) const noexcept;
    // The LMC1992 commands of a machine: master, left, right and mix, as their data (gxx, lxx, rxx, mxx), and
    // the gains they give its YM and its DMA sound on the left and right (1 when the machine does not play them).
    std::array<int, 4> lmcSetting(int chip = 0) const noexcept;
    std::array<float, 4> lmcGains(int chip = 0) const noexcept;  // YM left, YM right, DMA left, DMA right

    // Delay of the resampling, in samples (to report to the host).
    uint32_t latencySamples() const noexcept;

    // Observation (tests, interface).
    struct VoiceInfo {
        bool on = false;
        VoiceTag tag = VoiceTag::Manual;
        int track = -1;
        int note = -1;
        uint64_t age = 0;             // attack rank: the most recently attacked voice has the largest
        uint16_t notePeriod = 0;      // period of the note at the attack ("tp" message of the prototype)
        uint16_t tonePeriod = 0;      // effective period (vibrato and ornament included)
        uint8_t volume = 0;           // current 4-bit volume
        double accent = 1;            // 32-channel and DMA: level of the step (VOL, its Gxx glide), audio gain
        bool noise = false;           // audible noise (setting of the track or ornament step)
        double timerHz = 0;           // frequency requested from the effect timer (0: no timer)
        double timerActualHz = 0;     // frequency actually played (quantised by the MFP or continuous)
        Generator gen = Generator::Chip;  // current generator (GEN row of the sequences included)
        int slot = 0;                 // Chipdrum sound (0 to 7) or Digidrum slot (0 to kDigidrumSlotsMax - 1)
        bool tone = false;            // tone in the mixer
        bool envelope = false;        // volume driven by the envelope (bit 4)
        uint8_t noisePeriod = 0;      // current noise period (LFO included)
        uint16_t envPeriod = 0;       // current envelope period (pitch matrix and LFO included)
        double lfoPan = 0;            // panning added by the LFO, -1 to 1
        uint8_t adsrStage = 0;        // 0: frozen, 1 attack, 2 decay, 3 sustain, 4 release
        double adsrLevel = 1;         // level at the start of the stage
        double adsrNow = 1;           // level at the end of the last render (envelope tracking on screen)
        bool fading = false;          // in its short fade out (cut, stolen, or released without ADSR), about to go off
        // Step of the Modulation table the voice plays, -1 without a table; NSE and VOL when they run on
        // their own; whether its release part plays.
        int ornStep = -1, ornNoiseStep = -1, ornVolStep = -1;
        bool ornRelease = false;
        // The sound the voice plays: its instrument (1 to 4096; the chained one while it sounds), 0 the
        // track's sound; the pitch table of the bank it plays (1 to 255, 0: none) and that table's step (-1: none).
        int ins = 0, bankTable = 0, bankStep = -1;
    };
    VoiceInfo voice(int index) const noexcept;  // index 0 to kVoices - 1; outside: a VoiceInfo with on = false
    // Notes played live that a sequencer or chord note took the voice of while they sounded, in the 3-channel modes or
    // with no free voice in 16 to 64 channels: one counter per MIDI note, wrapping at 256. The interface lets
    // go of their keys.
    const std::array<uint8_t, 128>& manualCuts() const noexcept;
    // DMA voice: its slot, its frame and its read step (frames of the sample per frame of the stream), at
    // the rate of the slot. dmaPreviewSlot and digidrumPreviewSlot: slot being previewed (-1: none).
    struct DmaInfo {
        bool on = false;
        int slot = 0;
        double position = 0;        // frame of the sample being read (fractional)
        double step = 1;
        int track = -1, note = -1;  // its track and note (the YM/MOD Player's VOICES)
        uint64_t age = 0;           // attack rank, as VoiceInfo
    };
    DmaInfo dmaVoice(int index) const noexcept;
    int dmaPreviewSlot() const noexcept;
    int digidrumPreviewSlot() const noexcept;
    // Frame being played by the preview (fractional; -1: none), the SAMPLE EDITOR's play head.
    double dmaPreviewFrame() const noexcept;
    double digidrumPreviewFrame() const noexcept;
    std::bitset<kDmaSlotsMax> dmaPlayingSlots() const noexcept;  // bit k: slot k played by a voice or the preview
    int program(int track) const noexcept;      // instrument chosen by Program Change (0: the sound of the track)
    // The right side has its own fader, mute and solo (TrackMix): a DMA track, unless Mono;
    // the other generators are mono.
    bool trackStereo(int track) const noexcept;
    int activeVoices() const noexcept;        // voices sounding now
    uint64_t droppedEvents() const noexcept;  // events ignored because a block had more than kMaxEvents
    uint64_t samplesRendered() const noexcept;  // since prepare() or reset()
    // Chips of the 3-channel modes, 0 to kMaxChips - 1 (Multi-PSG; index clamped).
    const ymcore::ChipRenderer& chip(int index) const noexcept;

    // Register recorder. Between two renders: start of a take on chip `chip` (0 to the number of
    // chips of the mode - 1) at the current sample, one frame (RegisterFrame) per replay tick (GlobalParams::vblHz
    // at the start, kept for the whole take), written to `frames`, which the caller keeps alive until stopCapture().
    // No effect in 32-channel mode, on an absent chip or without room (capturing() stays false). The take stops by
    // itself when `frames` is full and when the time base restarts (reset, change of mode or machine). A take in
    // progress is replaced. `dma`, if it is not empty, receives the DMA sound of each frame (DmaFrame, STE
    // machine) and bounds the take like `frames`; `dmaTracks` likewise, the DMA voices track by track.
    void startCapture(int chip, std::span<RegisterFrame> frames, std::span<DmaFrame> dma = {},
                      std::span<DmaTracksFrame> dmaTracks = {}) noexcept;
    // End of the take: number of frames written.
    uint32_t stopCapture() noexcept;
    // A render whose sound is not kept (OfflineRender::advance: the register and MIDI exports, the length measured):
    // the resamplers give silence without computing it; everything else, the registers and the notes, as played.
    // While muted, the chips are not stepped and no effect runs (only the registers and the voices' events go on);
    // muting is meant to last: unmuted, the chips' generators, the resamplers and the effects start again from
    // silence (optimisation review 22/11/2026, O1).
    void setOutputMuted(bool muted) noexcept;
    bool capturing() const noexcept;           // a take is in progress
    uint32_t capturedFrames() const noexcept;  // frames written so far in the take
    uint32_t captureHz() const noexcept;  // replay tick of the take, rounded to the hertz (the files' rate)
    uint32_t captureMilliHz() const noexcept;  // the same in frames per 1000 s (59.96 Hz: 59960)

    // Log of the register writes of the 3-channel mode (tests): filled without allocation as long as the capacity
    // reserved by the caller allows.
    struct WriteRecord {
        uint8_t chip;
        uint64_t cycle;  // master-clock cycle of the write
        uint8_t reg;
        uint8_t value;
    };
    void setWriteLog(std::vector<WriteRecord>* log) noexcept;

    // Internal state and render (src/EngineImpl.h; sequencer in src/Sequencer.cpp).
    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace stym::ymengine
