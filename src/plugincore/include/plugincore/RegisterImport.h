// STYM2149 — plugincore: import of YM and SNDH tunes as editable patterns
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// One converter for both formats: the register frames of the tune (those of the YM file, or those that the emulated
// Atari writes while it plays the SNDH) become the notes of the three voices on tracks 1 to 3, in Authentic 3ch:
// - frames (RegisterTune): R0-R13 at each replay tick, periods brought to the 2 MHz clock of the mode; an SNDH keeps
//   the writes of its play routine (the writes of its timer interrupts, SID voices or digidrums, are counted as
//   effects), and the end of its capture that repeats an earlier part becomes the loop;
// - notes: a voice starts a note where it becomes audible, where the envelope restarts under it (R13 written; not
//   after a click of 3 frames at most that leads into the envelope), where its volume jumps back up after a decay,
//   where noise comes in at the loudest volume of the note after 3 frames without it, or on a step where it moves to a
//   pitch it has not just played (an arpeggio or a vibrato does not); a note ends where the voice falls silent or
//   where the next one starts; a note longer than a table (128 frames) that does not hold still goes on as a new note
//   at its last step within the table (never under the envelope, which a new note would restart);
// - grid (RegisterGrid): frames per step (the Speed of the Ticks timing) and the frame of the first step, guessed from
//   the attacks alone as the longest step that keeps two notes of a voice out of one step and that the notes follow
//   (see guessRegisterGrid), the user correcting it before the import; a note that starts within a step waits for
//   its frame with Dxx, a second note in the same step goes on in the table of the first one (its envelope restart
//   becoming Rxx);
// - each note: NOTE and OCT (its first pitch, at the Tuning A4 that the tune is closest to, its offset in Fxx when
//   it is 5 cents or more), INS, SRC of its first frame where it differs from
//   the instrument's mixer, ENV (Exx) when it plays the envelope, TIE on its steps and
//   GAT where it ends within a step (its release half a frame before the frame where it falls silent);
// - instruments: the frames of a note as a table of 128 steps at one frame per step, Hold: the pitch in semitones from
//   the note (±12, the note moved to the base that keeps most frames within that) with the rest in PER, the volume,
//   the mixer in MIX, the noise period in NP; Chip Voice with the envelope period of the note when it plays the
//   envelope (its changes frame by frame in the ENV row, in semitones), Sync Buzzer when the envelope is a
//   buzzer whose frequency is a multiple of the note's (tuned envelope N/1). Notes whose tables are the same, or the start of one another,
//   share an instrument; beyond 32, the pairs that cost the least merge first (the frames of the merged notes,
//   weighted by how often they play: volume steps, mixer changes, noise period steps, and pitch up to 30 cents).
// - patterns of 16 to 256 steps, the same ones played again by the Song, which restarts at the loop of the tune.
// What the import does not render is reported in lines for the end-of-import alert.
//
// RegisterImport.cpp starts with an outline of the stages that do this, in order. Every function here works on the
// data it is given and fills only the NonParamState passed in: it allocates, may take seconds (an SNDH capture runs
// the 68000 emulation), and is called from the editor's worker or message thread, never from the audio thread.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "plugincore/Parameters.h"
#include "plugincore/State.h"

namespace stym::ymio {
struct YmFile;
struct SndhFile;
}  // namespace stym::ymio

namespace stym::plugin {

struct YmTune;  // plugincore/YmTune.h

// Frames of a tune, at most (10 minutes at 50 Hz) and by default for an SNDH without a length (3 minutes).
inline constexpr uint32_t kRegisterImportMaxSeconds = 600;
inline constexpr uint32_t kSndhImportDefaultSeconds = 180;
// Captured beyond the pass of an SNDH subsong, to find where it loops.
inline constexpr uint32_t kLoopMarginSeconds = 30;

// Timer effect of a voice at a frame, where the tune tells it (a tracker's): SID (the volume stepped through a
// waveform), sync buzzer (the envelope restarted, its shape stepped) or digidrum (a sample played through the volume).
// `hz` is the rate of its interrupts: a SID of n steps plays its waveform hz / n times per second, a sync buzzer
// restarts the envelope hz times per second, a digidrum plays hz samples per second.
struct TimerEffect {
    ymengine::Generator gen = ymengine::Generator::Chip;  // Sid, SyncBuzzer, Fm or Digidrum; Chip: none
    uint8_t steps = 0;                // SID 1-16, sync buzzer 1-8, FM 1-16
    // SID: the volume (0-15) of each step at volume 15; sync buzzer: its R13 shape; FM: the index of its multiple of
    // the note's frequency in ymengine::kFmMultiples, or with semis its semitones above the note.
    std::array<uint8_t, 16> wave{};
    bool semis = false;
    double hz = 0;
    uint8_t sample = 0;               // digidrum: an index into RegisterTune::samples, or pcm when it has samples
    bool start = false;               // digidrum: the sample starts at this frame
    bool fixedEp = false;             // sync buzzer: the tune writes the envelope period, the timer only restarts it
                                      // (SNDH): the period played as written, not following the note
    // Sync buzzer of an SNDH timer that writes the envelope period too: each step's period in semitones
    // above the frame's (ymengine::fmSemitonePeriod), the frame's the longest of them.
    std::array<uint8_t, 16> envSemis{};
    // Chip Voice: a timer at `hz` resets the edge of the square (an SNDH interrupt that writes period 0 or 1,
    // then the note's), the sync square.
    bool syncSquare = false;
    // Sync buzzer: a second timer, at hzB (0: none), restarting the envelope with shapeB between the restarts
    // of the first (Tao's mOdulator: 10, then 14 a little later at each period, that gap growing frame by frame).
    uint8_t shapeB = 0;
    double hzB = 0;
    bool operator==(const TimerEffect&) const = default;
};

// The register frames of a tune: one per replay tick, R0-R13 as the chip holds them after the writes of the tick.
struct RegisterTune {
    std::string title, author;
    std::string year, ripper, converter;  // an SNDH's or SC68's other headers
    std::string artist;  // an SC68's SCAN when it is not the composer
    uint32_t rate = 50;            // frames per second
    double rateHz = 0;             // the same to the hundredth where it is not whole (Arkos Tracker); 0: rate
    double clockHz = 2'000'000;    // chip clock of the file: an Atari's periods kept, another clock's brought to the
                                   // Atari of the import
    std::vector<std::array<uint8_t, 14>> frames;
    std::vector<uint8_t> restart;  // 1 where R13 was written in the frame (the envelope restarts)
    // Frames played: the frames are those a routine plays that plays only framesPlayed of every framesOf
    // VBL frames at `rate` (registerTicks), the count of its frames starting at framesStart (ymengine::GlobalParams);
    // 0 of 0: one frame per VBL frame.
    int framesPlayed = 0, framesOf = 0, framesStart = 0;
    // The frames per second: the rate, times the share of the VBL frames played.
    double tickHz() const noexcept {
        const double hz = rateHz > 0 ? rateHz : double(rate ? rate : 1);
        return framesOf > 0 && framesPlayed > 0 ? hz * framesPlayed / framesOf : hz;
    }
    // An envelope period of 0: $FFFF in a YM file (as its player writes it); elsewhere the frames are the chip's
    // own registers, and the chip plays period 0 as period 1 (Indus, 09/11/2026 07:56).
    bool zeroEpSlowest = false;
    int loopFrame = -1;            // frame played after the last one; -1: the tune does not loop
    // SNDH, SC68: the table of note periods of the replay routine, found in its binary (replayPeriodTable):
    // a semitone per entry, from the lowest note. Empty: none found.
    std::vector<uint16_t> noteTable;
    // What the frames leave out.
    uint32_t effectFrames = 0;     // frames with a timer effect (YM5/YM6, or SNDH timer interrupts writing the chip)
    uint32_t digidrums = 0;        // digidrum hits of a YM2, YM5 or YM6
    bool dac = false;              // SNDH: the STE DAC played, and its sound is not in dmaHits (the routine mixes it)
    uint32_t cutFrames = 0;        // frames beyond kRegisterImportMaxSeconds
    // A tracker's tune: the timer effect of each voice at each frame (empty: not known; effectFrames then
    // counts only the effects that are not one of them), and the samples of its digidrums (8-bit, signed): eight, or
    // as many as an SNDH's timer plays, those beyond the eight pads of a Digidrum track played by a Digidrum
    // instrument on the track of their voice.
    std::vector<std::array<TimerEffect, 3>> effects;
    std::vector<std::vector<int8_t>> samples = std::vector<std::vector<int8_t>>(8);
    bool timerSids = false;  // SNDH: the SIDs of its timer interrupts are in effects, effectFrames the others
    bool timerDigis = false;  // SNDH: and the digidrums of its timer interrupts, in samples
    // SNDH: the frames left out by what their timer interrupts write (a frame may count in several): volumes that are
    // neither a SID nor a sample, tone periods, noise period, mixer, envelope period, R13 that is no sync buzzer,
    // a slow timer's few writes without a cycle, the timer square-sync (corpus measure, P5).
    enum EffectKind { FxVolume, FxTone, FxNoise, FxMixer, FxEnvPeriod, FxR13, FxSlow, FxSquareSync, FxKinds };
    std::array<uint32_t, FxKinds> effectKinds{};
    std::vector<uint32_t> frameKinds;  // SNDH: the EffectKind bits of each frame (empty: not known)
    // SNDH on the STE (Indus, 06/11/2026 13:24): the samples that its DMA plays (signed bytes, mono or stereo
    // interleaved, at a rate of ymengine::kDmaRateHz, looped while the sound lasts or played once), and where each
    // starts and stops (the next start, the DMA switched off or a silent frame; -1: the end of its sample).
    struct DmaSound {
        std::vector<int8_t> bytes;
        uint8_t rate = 2;
        bool stereo = false, loop = false;
        bool operator==(const DmaSound&) const = default;
    };
    struct DmaHit {
        int frame = 0, end = -1, sound = 0;
    };
    std::vector<DmaSound> dmaSounds;
    std::vector<DmaHit> dmaHits;
    bool ste = false;  // the tune plays the STE DMA sound (the import switches Computer to STE)
    // SNDH on the STE: the bass and treble commands that the routine sends to the LMC1992 through the
    // Microwire, from their frame on; data 0 to 12 (2·data − 12 dB), -1 where the frame leaves one unchanged.
    struct ToneChange {
        int frame = 0;
        int8_t bass = -1, treble = -1;
        // The LMC1992's master, left and right volumes and mix, as their data; -1: not sent.
        int8_t master = -1, left = -1, right = -1, mix = -1;
    };
    std::vector<ToneChange> tones;
    // The chips after the first of a tune that has several (an Arkos Tracker song): their frames, envelope
    // restarts and timer effects, as many frames as the first chip's; their voices are voices 4 to 6, 7 to 9...
    struct Chip {
        std::vector<std::array<uint8_t, 14>> frames;
        std::vector<uint8_t> restart;
        std::vector<std::array<TimerEffect, 3>> effects;
    };
    std::vector<Chip> moreChips;
    // The 8-bit samples of a tracker that plays as many as it likes, at any rate (Arkos Tracker; Indus, 07/11/2026
    // 04:51). When there are some, the digidrum effects of the frames name one of them (TimerEffect::sample,
    // at the rate of their hz) instead of `samples`, and the import puts them on DMA tracks in 16 to 64 ch, on the
    // pads of the Digidrum tracks in the Authentic modes (8 a track). Signed bytes; loopStart: where
    // the sample goes back to at its end (-1: played once).
    struct Pcm {
        std::string name;
        std::vector<int8_t> bytes;
        int loopStart = -1;
    };
    std::vector<Pcm> pcm;
};
// Tracks of an import, at most (64 ch).
inline constexpr int kRegisterImportMaxTracks = 64;

// The table of note periods of a replay routine (Indus, 03/12/2026): the longest run of 16-bit big-endian
// words at an even offset of `image` that go up by a semitone each (12-bit periods, rounded or truncated, the octave
// half; one entry may be off by less than a semitone, a typing slip of the table), 24 at least, from a period of 256
// or more. Empty: none. Pure function.
std::vector<uint16_t> replayPeriodTable(std::span<const uint8_t> image);

// Frames played (Indus, 03/12/2026): the cadence of a replay routine that plays only `played` of every `of`
// VBL frames (Quadralien: 13 of 16, the frames 5, 10 and 15 of every 16 left as they are), as ymengine::GlobalParams
// counts it: a count that starts at `start`, takes `played` at each frame, and loses `of` at each frame played, those
// where it reaches `of`. 0 of 0: every frame.
struct RegisterCadence {
    int played = 0, of = 0, start = 0;
    bool on() const noexcept { return played >= 1 && played < of; }
    bool operator==(const RegisterCadence&) const = default;
};
// The cadence of a tune's routine, read in its frames: a frame the routine does not play leaves everything as the
// frame before it left it (the registers, no R13 written, the same timer effects going on and none starting, nothing
// of the STE's DMA or tone started). The cadences tried play more than one frame in two, of up to
// ymengine::kFramesOfMax frames; one is kept when every frame it does not play is such a frame, over the whole tune,
// and when that cannot be chance (with a share p of such frames in the tune, k frames not played all are by chance
// with probability p^k, wanted under 1e-11), and when at most one in four of the frames it plays is such a frame (a
// tune that moves little has them between its steps, whatever its routine does). Among those kept, the one that plays
// the fewest frames. None: 0 of 0. A tune of one chip, not read as ticks already.
RegisterCadence registerCadence(const RegisterTune& t);
// The tune as its routine plays it: the frames that cadence `c` does not play taken out, the frames left its ticks;
// what names a frame (the loop, the STE's sounds and tone commands) names the tick played at that frame, or the next
// one played. framesPlayed, framesOf and framesStart set. A cadence that is not on(), or a tune read as ticks
// already: the tune as it is.
RegisterTune registerTicks(const RegisterTune& t, const RegisterCadence& c);

// The frames of a YM file.
RegisterTune registerTune(const ymio::YmFile& f);
// The frames of an SNDH subsong (1-based), `frames` replay ticks played by the emulated Atari, and kLoopMarginSeconds
// more where the routine loops (the end that repeats an earlier part becomes the loop; without one, `frames` kept); nullopt if `cancel` becomes true or if the routine crashes before its first tick.
// Slow: it runs the emulated Atari for the whole capture; `cancel` is polled every 50 ticks or so.
std::optional<RegisterTune> registerTune(const ymio::SndhFile& f, int subsong, uint32_t frames,
                                         const std::atomic<bool>* cancel = nullptr);
// The loop of a capture (registerTune): where its end repeats an earlier part of 4 to 20 seconds, exactly or with a
// few frames that differ, the tune is cut after the first pass and loopFrame set; an end where nothing
// changes is no repeat. loopFrame untouched otherwise.
void findRegisterLoop(RegisterTune& t);
// Ticks to capture for an SNDH subsong: its length tag, otherwise kSndhImportDefaultSeconds; at most
// kRegisterImportMaxSeconds.
uint32_t sndhImportFrames(const ymio::SndhFile& f, int subsong);
// The length of a subsong whose tags give none (Indus, 18/12/2026 13:27, « calculer la durée réelle du morceau
// à l'export et l'afficher dans l'infobulle »): its routine played as the import plays it (registerTune) until its
// loop is found, up to kRegisterImportMaxSeconds; the first pass (intro and one loop) stored in the tune
// (YmTune::measured) and returned. 0: no loop found (stored too, not measured again), cancelled (not stored), or a
// tune whose length is known already (returned as is). Slow (seconds): a worker thread, or an export.
uint32_t measureTuneLength(const YmTune& tune, int subsong, const std::atomic<bool>* cancel = nullptr);

// Grid of the patterns: steps of `framesPerStep` frames (the Speed of the Ticks timing, 1 to kGridMaxFrames), the first
// one at frame `offset` (negative: the tune starts within the first step), `stepsPerPattern` steps per pattern.
inline constexpr int kGridMaxFrames = 24;
struct RegisterGrid {
    int framesPerStep = 6;
    int offset = 0;
    int stepsPerPattern = 64;
    int aligned = 100;  // % of the note starts that fall on a step (guess)
    int notes = 0;      // notes found
    // Steps of a fractional length: grooveFrames frames for every grooveSteps steps (0: none), step k
    // starting at frame floor((k × grooveFrames + grooveStart) / grooveSteps); played as Speed (framesPerStep, the
    // shortest step) and a groove of grooveSteps steps adding a tick to the longer ones (Quadralien: 59 frames for 8
    // steps, 7 or 8 frames each).
    int grooveFrames = 0, grooveSteps = 0, grooveStart = 0;
    bool fractional() const noexcept { return grooveSteps > 1 && grooveFrames > 0; }
    // What the tempo guess found (guessTempo): the resolution of the steps (ymseq::kResolutions index; -1:
    // the project's left as it is, 1/16 by default) and the time signature (0: left as it is), set by the import.
    int resolution = -1;
    int sigNum = 0, sigDen = 0;
    int tempoConfidence = -1;  // how sure the guess is (0-100; -1: no guess), shown by the import box
    double tempoBpm = 0;       // the tempo it found, in quarter notes per minute
    // Most instruments the notes may take (Indus, 15/11/2026: far fewer instruments, at his choice): beyond
    // it, the least played sounds merge into the closest, as beyond the 4096 instruments; 0: as many as the notes
    // need (the tune exact). The instruments of the cycles, chains and samples come on top.
    int maxInstruments = 0;
    // The pitch rows of the notes in tables of the project's bank, chosen by Mxx; off: in their sounds, as
    // before (the measure of what the bank saves, tools/ymimport --no-bank).
    bool pitchBank = true;
    // Subtracted step volume: a sound that is a louder one with its volumes taken down by the same steps
    // plays that one with VOL; off: Scaled, each its own instrument (the measure, tools/ymimport --scaled).
    bool volSubtract = true;
    // The frame where step k starts.
    int stepFrame(int k) const noexcept;
};
// The grid that the note starts suggest (see the file comment), with the pattern length closest to 384 frames; with
// `framesPerStep`, the frame of the first step that suits steps of that length.
RegisterGrid guessRegisterGrid(const RegisterTune& t, int framesPerStep = 0);
// The grid of steps of frames / steps frames each (a beat of the tempo guess cut in steps), the phase that puts
// the most note starts on a step: whole steps where steps divides frames, otherwise a groove of that cycle (
// reduced; none beyond kGrooveSteps steps or kGridMaxFrames frames a step: framesPerStep 0).
RegisterGrid registerGridOf(const RegisterTune& t, int frames, int steps);

// What the guess of a tune's tempo reads in its frames, one entry per frame: the attacks weighted (a drum 3,
// a bass note 2, another note 1), the drums' and the bass notes' alone, and a hash of what each frame plays (each
// heard voice's semitone, volume and noise, the noise period and the envelope shape), equal where the frames play the
// same.
struct RegisterAccents {
    std::vector<float> all, drums, bass;
    std::vector<uint32_t> state;
};
RegisterAccents registerAccents(const RegisterTune& t);

// Two runs of levels of a timer digidrum are the same sample captured with a slip: as long, give or take 1 %,
// and each level of `a` found within two places in `b` but for 1 % of them (64 levels at least).
bool digidrumLevelsSlipped(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b);
// Where the levels a of a timer digidrum hit are hits of other samples of the tune (kinds) played one after the other
// without a gap: the places from which a plays the start of another sample, as far as both go, where what comes
// before plays the start of another one too.
std::vector<size_t> digidrumJoins(const std::vector<uint8_t>& a, const std::vector<std::vector<uint8_t>>& kinds);

// The envelope of the chip followed through the writes of a capture, as ymcore::Ym2149 steps it (its counter climbs
// at each internal step of 8 cycles and moves the envelope on a step once it reaches EP, from the first step of the
// shape at an R13 write, its last two phases looped; a write to R11 or R12 keeps the counter): its 5-bit level at a
// cycle of the chip clock, for the timer digidrums whose bytes set bit 4 of the volume. Writes in the order of
// their cycles.
class EnvelopeFollow {
public:
    // One register write at its chip cycle: R11 and R12 change the period, R13 restarts the shape; others ignored.
    void write(uint64_t cycle, unsigned reg, uint8_t value);
    // The 5-bit level (0-31) at `cycle`, which must not be before the last write.
    uint8_t level(uint64_t cycle) const;

private:
    void at(uint64_t cycle, int64_t& steps, uint64_t& counter) const;  // steps since the R13 write, and the counter
    // The state at the last write: its cycle, the envelope steps since R13 and the counter then; the period, and the
    // shape as an index of ymcore::tables::kEnvData (0-9).
    uint64_t anchor_ = 0;
    int64_t anchorSteps_ = 64;  // power-on: the looped phases (Ym2149::reset)
    uint64_t counter_ = 0;
    uint32_t ep_ = 0;
    uint8_t shape_ = 0;
};

// What an import did, in the simplest case (one chip, no samples): the settings that the caller applies (Authentic
// 3ch, tracks 1 to 3 on with Chip Voice at Level 100 %, the others off; VBL rate, Tuning A4) and the lines of the
// alert. In general: the settings that the caller applies (the voice mode, the tracks of the voices on with Chip Voice
// at Level 100 %, those of the digidrums on Digidrum, the others off; VBL rate, Tuning A4) and the lines of the alert.
// One chip whose digidrums play on one voice at most: Authentic 3ch, the voices on tracks 1 to 3, the digidrums on
// track 4. Digidrums on two voices of one chip: Multi-PSG 2, the digidrums on tracks 4 and 8. N chips (up to 16)
// with one voice of digidrums each at most: Multi-PSG N, the voices of chip k on tracks 4k - 3 to 4k - 1,
// its digidrums on track 4k. Otherwise: 16 ch, or 32, 48 or 64 ch beyond 16 tracks, the voices on tracks 1, 2,
// 3, 4... then the digidrums on the tracks after them.
struct RegisterImport {
    std::string title;
    TuneTags tags;  // the tune's headers, for the project's header
    int patterns = 0;     // patterns 0 to n-1 replaced
    int entries = 0;      // Song entries
    int instruments = 0;  // instruments 0 to k-1 replaced
    int soundsWanted = 0;  // the instruments that the sounds would take without merging any (measure)
    int pitchTables = 0;   // tables of the bank of pitch tables it wrote, chosen by the Mxx of its notes
    int volNotes = 0;      // notes that play a louder sound with VOL, the step volume Subtracted
    int songs = 1;        // Songs it makes: one per subsong imported
    int notes = 0;
    int vblRate = 0;      // VBL Rate choice: index into kVblRates, or kVblCustom
    uint32_t vblHz = 50;  // replay tick played: the tune's, within kVblMinHz to kVblMaxHz
    uint32_t vblMilliHz = 50'000;  // the same in frames per 1000 s, to the hundredth of a hertz
    int speed = 6;        // Ticks: frames per step
    int framesPlayed = 0, framesOf = 0;  // Frames played: n of m VBL frames; 0 of 0: every frame
    float tempo = 0;      // BPM timing (a YM-Tracker song): the free tempo, 60-240; 0: Ticks timing
    bool ticksTiming = false;  // a Replay BIN in Ticks timing that gives a tempo all the same (its echoes)
    float a4Hz = 440;
    // The tune's digidrums, on track 4 unless drumTracks says otherwise: the caller sets their tracks on with
    // the Digidrum generator at Level 100; their channels (NonParamState::global.digidrumChannel, in 3-channel modes)
    // and the slots that hold the tune's samples are set.
    bool digidrums = false;
    ymengine::VoiceMode mode = ymengine::VoiceMode::Authentic3;
    std::vector<int> voiceTracks;  // track of each voice of the tune (empty: tracks 1 to 3)
    std::vector<int> drumTracks;   // tracks of the digidrums (empty: track 4 where digidrums is set)
    std::vector<int> drumVoices;   // the voice of the tune (3 × chip + channel) of each of drumTracks
    int samples = 0;      // Digidrum slots 0 to 7 replaced where the tune has a sample
    // The STE DMA sound of an SNDH: DMA slots 0 to dmaSlots-1 replaced, played on track 5 (the first DMA track
    // of Authentic 3ch) by instruments `instruments` - dmaSlots and after; `ste`: Computer set to STE.
    int dmaSlots = 0;
    int dmaTrack = 4;  // its track: 4N + 1 in Multi-PSG N, after the others in 16 to 64 ch
    // The samples of RegisterTune::pcm in 16 to 64 ch: the DMA tracks of the voices that play them (the
    // caller sets them on with the Dma generator at Level 100), and pcmSlots slots after those of the SNDH's sound
    // (dmaSlots counts both), an instrument each.
    std::vector<int> sampleTracks;
    int pcmSlots = 0;
    bool ste = false;
    // Its Microwire bass and treble: bxx and txx on track 1, and its volumes and mix: gxx, lxx, rxx
    // and mxx; Computer and Output chain set to STE.
    bool steTone = false;
    // The gate (5-95 %) and the level (0-100 %) of each voice track, in the order of voiceTracks (a Replay BIN);
    // empty: the gate as it was, the level 100 %.
    std::vector<int> gates;
    std::vector<float> levels;
    // The DMA tracks of a Replay BIN: each with its gate and level; and Sample Mix (a SampleMix: 1 YM, 2 DMA)
    // when it plays more than the one DMA track of the STE, or mixes them for the YM. 0 with DMA tracks: Sample Mix
    // Off (the one DMA track of the STE); without DMA tracks, Sample Mix stays as it was (review 22/11/2026, R46).
    struct SampleTrack {
        int track = 0, gate = 50;
        float level = 100;
    };
    std::vector<SampleTrack> dmaTracks;
    int sampleMix = 0;
    std::vector<std::string> remarks;  // what the import does not render
};
// The outcome of an import: `import` set when it was done; otherwise `error`, a sentence for the alert (the project
// unchanged).
struct RegisterImportResult {
    std::optional<RegisterImport> import;
    std::string error;
};

// Replaces patterns 0 to n-1, the Song, instruments 0 to k-1, the timing (Ticks, speed, no groove) and the length of
// the tracks it uses in `state`; nothing changes if the tune is refused (no audible frame).
RegisterImportResult importRegisters(const RegisterTune& t, const RegisterGrid& grid, NonParamState& state);

// The rows of a tune whose song is known (a tracker's), in place of the grid and the notes that the frames
// suggest: each step a row played (its frames: the speed of the tune there; Sxx where it changes, and at the start of
// each pattern when it does), the parts that make patterns (the patterns of the tune; consecutive ones are joined
// into longer patterns beyond 32, from the loop on), the notes where the rows start them (a note lasts until the next
// row that starts or cuts one on its voice, or until the voice falls silent before).
struct RegisterLayout {
    std::vector<int> stepFrames;  // frames of each step, in the order played (1 to 255)
    std::vector<int> partSteps;   // steps of each part, in order; their sum is the number of steps
    int loopStep = -1;            // step played after the last one; -1: the tune does not loop
    struct Row {
        int voice = 0, frame = 0;
        int note = -1;  // MIDI note that starts; -1: the voice is cut
    };
    std::vector<Row> rows;
    double a4Hz = 440;  // tuning of the notes
};
RegisterImportResult importRegisters(const RegisterTune& t, const RegisterLayout& layout, NonParamState& state);
// Several subsongs in one import (Indus, 13/11/2026 10:14): the import `part` (made on `base`, a copy of the
// project as it was before the first one) appended to `into`, which holds the first import and those appended since,
// totalled in `total`: its patterns after `total.patterns`, its instruments after `total.instruments` (the INS of its
// notes moved as much), its Song as one more Song named `songName`, the patterns of its entries moved too. Its samples
// (review of 13/11/2026): its DMA slots after those taken, its Digidrum slots on free ones (the same sample shared),
// its instruments and pads moved to them; a Digidrum track whose pads differ from the first import's gets a Digidrum
// instrument of its own on its notes. Refused, nothing changed, with `why` set: patterns, Songs, instruments or slots
// full, or what the project holds once for all its Songs differs (voice mode and tracks, replay rate, speed, tempo,
// the table of notes, the tracks of the digidrums and the DMA sound).
bool appendRegisterImport(NonParamState& into, RegisterImport& total, const NonParamState& part,
                          const RegisterImport& p, const std::string& songName, const NonParamState& base,
                          std::string* why = nullptr);

// Lines of the "YM imported" / "SNDH imported" alert.
std::vector<std::string> registerImportMessage(const RegisterImport& r, const std::string& fileName, bool sndh);
// The settings an import gives the project (File > Import, and the copy of the project that File > Play plays):
// its voice mode (Authentic 3ch to 16x3ch, 16 to 64 ch) with MPE off, the tracks of the voices on
// Chip Voice at full level, those of the digidrums on Digidrum at full level, the others off, VBL rate and Tuning A4
// of the tune, the free tempo of a song in BPM timing.
void registerImportValues(const RegisterImport& r, ParamValues& values);
// Tracks of the voices and of the digidrums of an import (their defaults where it leaves them empty), in order.
std::vector<int> registerImportVoiceTracks(const RegisterImport& r);
std::vector<int> registerImportDrumTracks(const RegisterImport& r);

// VOL in Authentic 3ch (Impl::attenuated): the 4-bit volume that a sound of volume `vol` plays at VOL × `level` (the
// level nearest in decibels, never silent above 0); and the VOL (0-15) that plays the 4-bit volume `level4` on a sound
// of volume 15 (the nearest in decibels; 1 for the levels quieter than VOL 1 plays).
int attenuatedVolume(int vol, double level) noexcept;
int volForLevel(int level4) noexcept;

}  // namespace stym::plugin
