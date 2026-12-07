// STYM2149 — ymio: reading Arkos Tracker songs (.AKS of Arkos Tracker 2 and 3)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Arkos Tracker songs (.aks) read for the YM Player and the import, and written by File > Export. The
// structures below are Arkos Tracker 3's song model; ArkosPlayer.h plays it.
//
// Arkos Tracker (Julien Nevo, Targhan/Arkos; MIT licence) saves a song as a ZIP archive holding one XML document:
// - Arkos Tracker 3 ("formatVersion" 3.0): instruments (PSG instruments of cells, with their auto-spread loops, and
//   sample instruments of unsigned 8-bit samples in base 64), arpeggio and pitch expressions, subsongs (PSGs, tracks of
//   cells, speed and event tracks, positions with their height and transpositions, patterns of track indexes, a linked
//   track replacing its track);
// - Arkos Tracker 2 ("formatVersion" 1.0, tags prefixed with "aks:"): the same model with other names
//   (fmInstruments, arpeggioCell, pitchs, patterns that are positions), effects as raw hexadecimal values.
// The reading follows Arkos Tracker 3's own importers (At3SongImporter, At2SongImporter, the serializers and
// CorrectInstrument / CorrectExpression), whose model it keeps. Songs of Arkos Tracker 1 (gzipped XML of another
// model) are refused with their reason.
// Writing: an Arkos Tracker 3 song as the tracker saves it (SongExporter and its serializers): the XML of
// format 3.0 in a ZIP archive of one entry (stored).
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace stym::ymio {

inline constexpr int kArkosMaxNote = 127;      // notes 0 to 127; note n plays MIDI note n + 12 (A4 = 57)
inline constexpr int kArkosTrackLines = 128;   // cells a track holds
inline constexpr int kArkosEffects = 4;        // effect columns of a cell
inline constexpr int kArkosChannelsPerPsg = 3;

// A loop over the indexes start to end (both included); `looping` false: played once, then the end holds.
struct ArkosLoop {
    int start = 0, end = 0;
    bool looping = false;
    int length() const noexcept { return end - start + 1; }
};

// How a cell of a PSG instrument plays the tone ("software") and the envelope ("hardware").
enum class ArkosLink : uint8_t { NoSoftNoHard, SoftOnly, HardOnly, SoftToHard, HardToSoft, SoftAndHard };

// Sections of a PSG instrument cell that an auto-spread loop repeats.
enum class ArkosSection : uint8_t {
    SoundType, Envelope, Noise, PrimaryPeriod, PrimaryArpeggioNoteInOctave, PrimaryArpeggioOctave, PrimaryPitch,
    SecondaryPeriod, SecondaryArpeggioNoteInOctave, SecondaryArpeggioOctave, SecondaryPitch, SidBalancePercent,
    SidLowShelfVolume, SidIsActivated, SidArpeggio, SidPitch, Count
};
inline constexpr size_t kArkosSections = size_t(ArkosSection::Count);

// A cell of a PSG instrument as stored: "primary" is the tone for the software links (no sound, soft only, soft to
// hard, soft and hard) and the envelope for the others, "secondary" the other one.
struct ArkosPsgCell {
    ArkosLink link = ArkosLink::NoSoftNoHard;
    int volume = 0, noise = 0;  // volume 0-15, noise period 0-31 (0: no noise)
    int primaryPeriod = 0, primaryArpeggioNoteInOctave = 0, primaryArpeggioOctave = 0, primaryPitch = 0;
    int ratio = 4;  // tone/envelope period ratio as a power of two (0-7)
    int hardwareEnvelope = 8;  // R13 shape (8-15)
    int secondaryPeriod = 0, secondaryArpeggioNoteInOctave = 0, secondaryArpeggioOctave = 0, secondaryPitch = 0;
    bool retrig = false;  // the hardware envelope restarts at this cell
    bool sid = false;  // the cell plays a SID (Arkos Tracker 3.3)
    int sidBalancePercent = 50, sidLowShelfVolume = 0, sidRatio = 2, sidArpeggio = 0, sidPitch = 0;
};

// An instrument: either a PSG instrument (cells played one per `speed + 1` ticks) or a sample instrument.
struct ArkosInstrument {
    std::string name;
    bool sample = false;  // a sample instrument; otherwise a PSG instrument
    // PSG instrument.
    int speed = 0;        // ticks per cell, minus one (0-255)
    bool retrig = false;  // the envelope restarts with each note
    ArkosLoop loop;       // main loop over the cells
    std::array<ArkosLoop, kArkosSections> spread{};  // auto-spread loops, one per ArkosSection
    std::vector<ArkosPsgCell> cells;
    // Sample instrument.
    std::vector<uint8_t> data;  // unsigned 8-bit
    ArkosLoop sampleLoop;
    float amplification = 1.0f;  // sample gain
    int frequencyHz = 11025;  // the sample's rate
    int digiNote = 72;    // note at which an event plays it (as a digidrum)
};

// An arpeggio (semitones) or a pitch (period offsets) table, always looping.
struct ArkosExpression {
    int speed = 0;  // ticks per value, minus one
    int shift = 0;  // steps of 0 before the values
    int loopStart = 0, end = 0;  // indexes into values
    std::vector<int> values{0};
};

// The effects of a cell, by the names of Arkos Tracker 3 (an Arkos Tracker 2 effect is read into one of them).
enum class ArkosFx : uint8_t {
    None, Volume, VolumeIn, VolumeOut, PitchUp, PitchDown, FastPitchUp, FastPitchDown, PitchGlide, PitchTable,
    ArpeggioTable, Arpeggio3Notes, Arpeggio4Notes, Reset, ForceInstrumentSpeed, ForceArpeggioSpeed,
    ForcePitchTableSpeed, Legato
};

struct ArkosEffect {
    ArkosFx fx = ArkosFx::None;
    int value = 0;  // logical value: 1 to 3 hexadecimal digits depending on the effect
};

// One cell of a track: note, instrument and up to four effects.
struct ArkosCell {
    int note = -1;        // -1: none
    int instrument = -1;  // -1: none
    std::array<ArkosEffect, kArkosEffects> effects{};
    bool empty() const noexcept {
        if (note >= 0 || instrument >= 0) return false;
        for (const ArkosEffect& e : effects)
            if (e.fx != ArkosFx::None) return false;
        return true;
    }
};

// A track: the cells of one channel for one pattern.
struct ArkosTrack {
    std::vector<ArkosCell> cells;  // up to kArkosTrackLines; lines beyond are empty
    const ArkosCell* at(int line) const noexcept {
        static const ArkosCell kEmpty;
        return line >= 0 && size_t(line) < cells.size() ? &cells[size_t(line)] : &kEmpty;
    }
};

// Speed or event track: a value 1-255 per line, 0 for none.
struct ArkosSpecialTrack {
    std::vector<uint8_t> values;
    int at(int line) const noexcept { return line >= 0 && size_t(line) < values.size() ? values[size_t(line)] : 0; }
};

// A pattern: one track per channel, plus a speed track and an event track (indexes into the subsong's lists).
struct ArkosPattern {
    std::vector<int> tracks;  // track played on each channel (the linked track when there is one)
    int speedTrack = 0, eventTrack = 0;
};

// A position of the song: its pattern, how many lines of it are played, and a transposition per channel.
struct ArkosPosition {
    int pattern = 0;
    int height = 64;  // lines played (1 to kArkosTrackLines)
    std::vector<int> transpositions;  // per channel (missing: 0)
    int transposition(int channel) const noexcept {
        return channel >= 0 && size_t(channel) < transpositions.size() ? transpositions[size_t(channel)] : 0;
    }
};

enum class ArkosPsgType : uint8_t { Ay, Ym };  // AY-3-8910 or YM2149 (their volume curves differ)

// One PSG of a subsong: chip type, its clock, the reference pitch of A4, the rate of its sample player.
struct ArkosPsg {
    ArkosPsgType type = ArkosPsgType::Ay;
    int frequencyHz = 1'000'000;
    float referenceHz = 440.0f;
    int samplePlayerHz = 8000;
};

// How a SID (Arkos Tracker 3.3 and later) is played: the shortest and longest half periods its timer reaches.
struct ArkosSidCapability {
    bool atariSt = false;  // ST: the timer is not aligned to a sample rate
    int frequencyHz = 312 * 50, minimumPeriod = 2, maximumPeriod = 255;
};

// A subsong: its PSGs (three channels each), tracks, positions and patterns, played at replayHz ticks per second.
struct ArkosSubsong {
    std::string title;
    int initialSpeed = 6;  // ticks per line at the start
    int digiChannel = 1;  // channel on which the event track plays its digidrums
    int loopStart = 0, end = 0;  // positions
    double replayHz = 50;
    std::vector<ArkosPsg> psgs;
    ArkosSidCapability sid;
    std::vector<ArkosTrack> tracks;
    std::vector<ArkosSpecialTrack> speedTracks, eventTracks;
    std::vector<ArkosPosition> positions;
    std::vector<ArkosPattern> patterns;
    int channels() const noexcept { return int(psgs.size()) * kArkosChannelsPerPsg; }
};

// A whole song: shared instruments and expressions, then its subsongs.
struct ArkosSong {
    int formatVersion = 3;  // 2 or 3 (Arkos Tracker version)
    std::string title, author, composer, comment;
    std::vector<ArkosInstrument> instruments;  // instrument 0 is the empty instrument (cuts the sound)
    std::vector<ArkosExpression> arpeggios, pitches;  // expression 0 is the empty one
    std::vector<ArkosSubsong> subsongs;
};

// The song, or the reason it cannot be read (shown to the user).
struct ArkosParseResult {
    std::optional<ArkosSong> song;
    std::string error;
};

// True for what looks like an Arkos Tracker song: a ZIP archive whose single entry is named *.aks or *.xml, or an
// uncompressed Arkos Tracker 2 or 3 XML document.
bool isArkosSong(std::span<const uint8_t> file) noexcept;
// Reads a whole .aks file (ZIP or bare XML) held in memory, as Arkos Tracker 3 would load it. Pure function.
ArkosParseResult parseArkos(std::span<const uint8_t> file);

// The XML document of an Arkos Tracker 3 song (format 3.0), as SongExporter writes it: every instrument, the
// arpeggios and pitches, each subsong with its PSGs, the SID profile when it is not the default one, the tracks that
// have cells, the speed and event tracks, the positions and the patterns. Values outside what the tracker takes are
// written as they are: the caller keeps them within (see ArkosPsgCell and correct() of the reading).
std::string arkosXml(const ArkosSong& song);
// The .aks file: that XML in a ZIP archive whose single entry (stored) is `entryName` (".aks" added if missing).
std::vector<uint8_t> writeArkos(const ArkosSong& song, const std::string& entryName);

}  // namespace stym::ymio
