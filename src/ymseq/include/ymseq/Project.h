// STYM2149 — ymseq: pattern bank, Song and sequencer settings of the tracks
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Sequencer state of the prototype outside the patch: PATS (256 patterns, 32 banks × 8; 32 in the prototype), curPat, pendPat, viewBank,
// bankLast, SONG, and per track seqOct, gate and plen. The length of the current pattern stands for GLOB.steps.
// The current pattern is edited in place (the prototype edits it in CH[].lane and copies it back into PATS[curPat]).
#pragma once
#include <array>
#include <algorithm>
#include <bitset>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "ymseq/Pattern.h"
#include "ymseq/Song.h"

namespace stym::ymseq {

inline constexpr int kBanks = 32;      // A to Z, then a to f (4 earlier)
inline constexpr int kBankGroup = 4;   // banks shown at once, the arrows move by a group
inline constexpr int kBankSize = 8;    // patterns per bank: pattern p is in bank p / 8

// Sequencer settings of a track (CH[i].seqOct, gate, plen).
struct TrackSeq {
    int octave = 3;      // seqOct: octave of the grid rows (0-9)
    double gate = 0.5;   // default note duration, as a fraction of a step
    int length = 0;      // plen: 0 = pattern length, 1-256 = own length (polyrhythm)
    // Division of the track's steps (polymetry 2): -1 the Song's resolution, otherwise an index of
    // ymengine::kStepsPerBeat (1/4 to 1/64, triplets included) that its own steps take.
    int division = -1;
    int fxColumns = 2;   // effect columns of the track in the Tracker, 1 to 8
    int voiceColumns = 0;  // chord voice columns of the track in the Tracker, 0 to kExtraVoices (5 at first)
    int rowColumns = 0;    // Piano Roll rows unfolded as columns in the Tracker, bit 1 << TrackerRow
    bool collapsed = false;  // the track reduced to its note column in the Tracker (double click on its name)
    bool autoHidden = false;  // its automation lanes hidden in the Sequencer window
    // Polymetry: the step its loop starts from (0 to its length - 1) and when the loop starts again
    // (ymengine::SeqRestart: the Play, each Song entry, each pattern change).
    int phase = 0;
    int restart = 0;
    // Step volume of the track (Indus, 04/12/2026 11:37): ymengine::StepVol, that of the project by default.
    int stepVol = 0;
    bool operator==(const TrackSeq&) const = default;
};

// A pitch table of the project's bank with its name, at most kPitchNameMax printable ASCII characters.
inline constexpr int kPitchNameMax = 16;
struct PitchSlot {
    std::string name;
    ymengine::PitchTable table;
    bool operator==(const PitchSlot&) const = default;
};

// The sequencer part of the project. It lives in the non-automatable state (plugin::NonParamState::seq), so it is
// edited on the message thread by copy (Host::editExtras) and reaches the audio thread as ymengine::SeqData
// (plugin::fillSequence), which shares the tracks (LanePtr) instead of copying their steps.
class Project {
public:
    // On the heap: 256 patterns are 330 KB, too much for the stack copies of the state.
    std::vector<Pattern> patterns = std::vector<Pattern>(size_t(kPatterns));
    std::bitset<kPatterns> used;  // pattern created (PATS[i] not null); the current one always is
    int current = 0;              // pattern being edited (curPat of the prototype)
    int pending = -1;             // pattern queued for the end of the loop during playback, -1 none (pendPat)
    int viewBank = 0;             // bank (0-31) whose 8 pattern buttons the Piano Roll shows
    std::array<int, kBanks> bankLast = [] {  // last pattern chosen in each bank
        std::array<int, kBanks> a{};
        for (int b = 0; b < kBanks; ++b) a[size_t(b)] = b * kBankSize;
        return a;
    }();
    Song song;                    // the Song played and edited
    // The steps of one repeat of Song entry e on the written time line the curves are drawn on: its pattern's (at
    // least 1), 0 for a Loop, its own for a Rest or a Note-off (at least 1); its repeats (at least 1; a Rest and a
    // Note-off repeat too, as the engine plays them; a Loop's are its jumps, 1 here).
    // One place for the Driver, the main window and the overview (S2).
    int entrySteps(const SongEntry& e) const noexcept {
        return e.kind == SongKind::Pattern ? std::max(1, patterns[size_t(std::clamp(e.pat, 0, kPatterns - 1))].steps)
               : e.kind == SongKind::Loop  ? 0
                                           : std::max(1, e.arg);
    }
    static int entryRepeats(const SongEntry& e) noexcept { return e.kind != SongKind::Loop ? std::max(1, e.rep) : 1; }
    // Several Songs, sharing the patterns, like the subsongs of an SNDH: `song` is the one played and edited
    // (songIndex); the others wait in songBank, where the entry of the current one stays empty. songBank is empty for
    // a project with one Song.
    std::vector<Song> songBank;
    int songIndex = 0;  // index of `song` among all the Songs (allSongs)
    std::array<TrackSeq, kTracks> tracks;
    // Effects of the FX and SND cells that have their own: slot n of their Yxx (Uxx) is entry n - 1, at most
    // ymengine::kStepFxSlots. An edit of a cell's effects writes them to a new slot and points the cell to it, so that
    // the copies of the cell, the undo steps and the files keep theirs.
    std::vector<ymengine::TrackFx> stepFx;
    std::vector<ymengine::FxParams> stepMaster;
    // The bank of pitch tables (Indus, 03/12/2026): table n, 1 to ymengine::kPitchTables, is entry n - 1 and
    // the command M(n + 1) of a track's row chooses it for the notes of the track (M02: table 1). An entry of length 0
    // is a free slot; the tables keep their number when another one is deleted.
    std::vector<PitchSlot> pitchBank;
    // Session view: when a launched clip starts (ymengine::SeqLaunchQuant), legato, and the clips playing
    // when the project was saved (on: the session plays; each track's clip, -1 stopped), launched again when it is
    // loaded.
    struct SessionState {
        int quant = 0;  // a ymengine::SeqLaunchQuant value
        bool legato = false;
        bool on = false;
        bool program = false;  // Program Change n launches the scene of pattern n
        std::array<int16_t, kTracks> clips = [] {
            std::array<int16_t, kTracks> a{};
            a.fill(-1);
            return a;
        }();
        // The notes of the cells (Indus, 25/11/2026 04:11): key cellKey(track, pattern), at most kNoteMax
        // characters each.
        std::map<int, std::string> notes;
        // The names of the clips (Indus, 23/12/2026 04:18-04:35): key cellKey(track, pattern), at most
        // kClipNameMax characters each.
        std::map<int, std::string> names;
        static constexpr int cellKey(int track, int pattern) noexcept { return pattern * kTracks + track; }
        // Rec: a take replaces the Song instead of being added at its end.
        bool recReplace = false;
        // Curves (Indus, 26/11/2026 06:25-07:13): the clips play the Song's automation curves of their tracks,
        // the part of the first Song entry of their pattern, looping with the clip; noCurves: the triggers (cellKey)
        // whose « Play the curves » is off. Alt+click launches a clip the other way, for that launch only.
        bool curves = false;
        std::set<int> noCurves;
        bool playsCurves(int track, int pattern) const noexcept {
            return curves && !noCurves.contains(cellKey(track, pattern));
        }
        // The snapshots: a name and the clip of each track (-1: stopped), kSnapshotsMax at most.
        struct Snapshot {
            std::string name;
            // Stopped by default, as SessionState::clips: a snapshot built without its clips never means « A1 on
            // every track » (A-5).
            std::array<int16_t, kTracks> clips = [] {
                std::array<int16_t, kTracks> a{};
                a.fill(-1);
                return a;
            }();
            bool operator==(const Snapshot&) const = default;
        };
        std::vector<Snapshot> snapshots;
        bool operator==(const SessionState&) const = default;
    };
    // Characters (not bytes) of a cell's note and of a snapshot's name, and snapshots of a project.
    static constexpr int kNoteMax = 64, kSnapshotsMax = 16, kSnapshotNameMax = 24, kClipNameMax = 16;
    // The first `max` characters of a UTF-8 text, cut on a character boundary and `bytes` bytes at most, so that a cut
    // never leaves half a character behind (A-7). 255 bytes by default: the length a state chunk writes in one
    // byte. A text whose limit counts bytes where it is kept (a Song marker) passes that limit as `bytes` too, or the
    // chunk would cut it again, in the middle of a character (N-B1).
    static std::string cutChars(std::string_view t, int max, int bytes = 255) {
        const size_t cap = size_t(bytes < 0 ? 0 : bytes > 255 ? 255 : bytes);
        size_t pos = 0;
        for (int n = 0; n < max && pos < t.size(); ++n) {
            const unsigned char c = static_cast<unsigned char>(t[pos]);
            const size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
            if (pos + len > t.size() || pos + len > cap) break;
            pos += len;
        }
        return std::string(t.substr(0, pos));
    }
    SessionState session;
    // Tracker: in the 3-channel modes, the Digidrum track's column merged into the YM voice that plays it.
    bool trackerMergeDigi = false;

    Project() { used.set(0); }

    // The pattern being edited, and its length (GLOB.steps of the prototype).
    Pattern& cur() noexcept { return patterns[size_t(current)]; }
    const Pattern& cur() const noexcept { return patterns[size_t(current)]; }
    int steps() const noexcept { return cur().steps; }  // GLOB.steps
    void setSteps(int n);                                 // of the current pattern, brought into 1-256
    // Length of a track as played and edited (plen || GLOB.steps).
    int trackLength(int t) const noexcept;
    // The same in the track's own steps when they have a division of their own, the Song at `resolution`.
    int trackLength(int t, int resolution) const noexcept;
    // Polymetry: the steps of the Song after which the first `tracks` tracks that play in the current pattern
    // (notes there, or a length of their own) all start their loops together again: the least common multiple of
    // their loops and of the pattern's (a track's own length times its division, the pattern's length otherwise). 0: more than 65536.
    // The tracks that follow the pattern's length, or start again at each start of the pattern, are left out.
    long long realignSteps(int resolution, int tracks = kTracks) const noexcept;

    // Creates the pattern if it does not exist yet (emptyPattern: length of the current pattern).
    void ensure(int idx);
    // Choice of a pattern (selectPattern): during playback, it is made pending and the player switches at the end of
    // the loop; when stopped, it becomes current. False if nothing changes.
    bool select(int idx, bool playing);
    // The player has switched to this pattern (the engine's report, message "pa" of the prototype): it becomes
    // current, and its bank the one shown when the shown one was that of the pattern it leaves.
    void applied(int idx);

    // Menu of the pattern buttons (patCopy, patCut, patPaste).
    Pattern copyPattern(int idx);
    void cutPattern(int idx);
    void pastePattern(int idx, const Pattern& p);
    // Transposition of a pattern (transposePattern): melodic tracks only, notes clipped to octaves 0-9. Deviations:
    // octave 0 is read and rewritten correctly and the chord voices follow the root.
    void transposePattern(int idx, int semis, const std::bitset<kTracks>& drumTracks);
    // For the formats that play one pattern per entry (the replay routine, Arkos, YMT): every pattern entry
    // of every Song with a transposition or per-track variations made to play a pattern built for
    // it in a free slot (one per distinct combination), its transposition and variations cleared. Returns the entries
    // left as they were for want of a free slot.
    int bakeSongVariations(const std::bitset<kTracks>& drumTracks);
    // The cells of the Sequencer (Indus, 25/11/2026 09:12-09:17). freePattern: a slot never created,
    // or created, empty and played by no entry of any Song (as bakeSongVariations finds them), -1 when none.
    int freePattern() const;
    // The pattern whose lane `to` plays what lane `from` of pattern `pat` plays (a cell copied onto another track): pat
    // itself on its own track or when its lane `to` is the same, kSongTrackMute (silent) when that lane is empty, an
    // existing pattern whose lane `to` is the same, otherwise a new one made for it (freePattern); -2: no slot free.
    int laneOnTrack(int pat, int from, int to);
    // One repeat of what a pattern entry plays: its pattern with the per-track variations and volumes
    // baked in; its transposition left apart.
    Pattern entryPattern(const SongEntry& e) const;
    // Consolidate: entries from..to of the current Song, each repeat after the one before, written into one
    // new pattern that one entry then plays instead of them: variations, volumes and transpositions (`drumTracks`
    // left untransposed) baked, an entry's (or a Rest's) TK written at its first line (setSpeedAt), a Rest as silent
    // steps; the entry keeps the first one's marker and restart point, the loop region's marks of the range and the
    // entries' own tempo (review 25/11/2026). Returns the new pattern; -1 no slot free, -2 longer than kSteps
    // steps, -3 a jump (Loop) in the range, -4 entries of different tempos of their own (or a BPM row that would go on
    // into the next repeat), -5 no pattern entry, -6 a Note-off in the range, -7 a track of a length, a division or a
    // phase of its own playing there, -8 what one lane cannot play as the entries did (bug review 26/11/2026):
    // a jump (Loop) replaying from inside the range, or an Insert or a Send going on into a repeat or an entry that
    // started with the track's own. Each entry that plays another lane starts the Vxx, Lxx, Mxx and Jxx switches again
    // as the engine does (laneSwitches): V01, L01, M01, J00 written at its first step where they would differ.
    int consolidate(int from, int to, const std::bitset<kTracks>& drumTracks);
    // Split: pattern entry i of the current Song cut `at` steps from its start (its repeats one after the
    // other): between two repeats, two entries of the same pattern; inside one, the repeats before and after it kept
    // and that repeat played by two new patterns, its first `at % steps` steps and the rest (its variations and volumes
    // baked into them). 1 when cut; 0 when nothing is (outside the entry, at its start or end), -1 no slot free, -7 a
    // track of a length, a division or a phase of its own playing there (S-9), -8 repeats after the cut whose
    // switches (Vxx, Lxx, Mxx, Jxx) would start again where they went on. The halves start with the switches,
    // the Insert and the Send in force at their place (laneSwitches chases them back only within one lane).
    int splitEntry(int i, int at);
    // A track whose steps do not follow the pattern's: a length, a division or a phase of its own.
    bool ownTiming(int t) const noexcept;
    // An Sxx on line `step` of `p`, on any track; setSpeedAt writes one (S-11) on every track of `p` that holds
    // something and follows the pattern's steps, or on a carrier lane of the first such track when none does;
    // speedAtStart, on line 0 unless an Sxx is there (an entry's TK).
    bool speedAt(const Pattern& p, int step) const noexcept;
    void setSpeedAt(Pattern& p, int step, int ticks) const;
    void speedAtStart(Pattern& p, int ticks) const;

    // The sequencer at a resolution num / den times finer, the notes keeping their time: every created
    // pattern (fitLane on each track, its BPM row and its length, 1-256), the tracks' own lengths (1-256) and the Rest
    // and Note-off entries of the Song (1-256 steps), the phase of the tracks that follow the pattern's steps and the
    // points of the automation curves, each kept at its place in its entry.
    void fitResolution(int num, int den);
    // Bug review 26/11/2026 (D5): no lane shared by two patterns, the later one given a copy. The engine starts
    // a track's Vxx, Lxx, Mxx and Jxx switches again when the lane it plays is another object (laneSwitches), so two
    // patterns sharing one (a clone, a paste, a variation's pattern) played otherwise than after a save and a load.
    void unshareLanes();
    // The curve points over the selected entries of the current Song, kept with the clipboard's entries (`clip`, from
    // Song::copy(sel), in the same order): a paste puts them back over the pasted entries.
    void clipCurves(std::vector<SongEntry>& clip, const SongSel& sel) const;
    // A created pattern holds a note (root or chord voice) on one of its tracks.
    bool hasNotes() const noexcept;

    // The Songs. songCount is 1 at least; allSongs gives them in order, the current one included.
    int songCount() const noexcept { return songBank.empty() ? 1 : int(songBank.size()); }
    std::vector<Song> allSongs() const;
    // Every Song, `at` the one played and edited (brought into range); one Song leaves songBank empty.
    void setSongs(std::vector<Song> all, int at);
    // Song i becomes the one played and edited. False if nothing changes.
    bool selectSong(int i);
    // A Song after the last (kSongsMax at most), which becomes current; its index, or -1 when there is no room.
    int addSong(Song s);
    // Removes Song i (not the last one left); the current one becomes the one before it, or the next one.
    bool removeSong(int i);
    // Name shown for Song i: its own, otherwise "Song n".
    std::string songName(int i) const;

    // The tracks of the current pattern that an edit left empty go back to null (Pattern::compact).
    void compact() noexcept { cur().compact(); }
};

// One edit of the current Song (bug review 26/11/2026; Indus 26/11 16:01: the curves follow the music and a
// jump's Back N follows its section). Built just before the edit, it numbers the entries (Song::stamp); finish(),
// just after it, moves each automation point with the entry it was drawn over (SongEntryOrigin: a moved, repeated,
// split or isolated part takes its own; one more repeat takes none from the next entry; an entry removed takes its
// points with it; the points after the Song keep their distance to its end) and points every jump (Loop) whose Back N
// the edit left alone at the first entry it replayed before. Undo does not go through it: it restores the curves.
class SongEdit {
public:
    explicit SongEdit(Project& p);
    void finish(Project& p) const;

private:
    struct Old {
        uint32_t id = 0;
        int start = 0, span = 0, len = 0;
    };
    std::vector<Old> old_;
    int total_ = 0;
    std::map<uint32_t, std::pair<int, std::set<uint32_t>>> loops_;  // a jump's id: its Back N, the ids it replayed
};

// Cells of patterns read from a file with tables of their own (pattern and Song files): each slot they use is
// added once to the project's tables and the cells renumbered; with no slot left, a cell keeps its Insert or Send
// without effects of its own.
// The same for the pitch tables their Mxx choose: a table the project already has, step for step, is used
// as it is; with no slot left, the cell goes back to M01 (the sound's own rows).
struct StepFxSource {
    const std::vector<ymengine::TrackFx>* fx = nullptr;
    const std::vector<ymengine::FxParams>* master = nullptr;
    const std::vector<PitchSlot>* pitch = nullptr;
    std::array<uint8_t, 256> fxTo{}, masterTo{};  // slot of the file -> slot of the project (0: not yet)
    std::array<uint8_t, 256> pitchTo{};           // table of the file -> table of the project (0: not yet)
};
void adoptStepFx(Project& p, Pattern& pat, StepFxSource& src);

}  // namespace stym::ymseq
