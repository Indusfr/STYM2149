// STYM2149 — ymseq: arrangement (Song), sequence of pattern × repeat entries
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Model of the prototype's Song window (SONG = [{pat, rep, bpm?}]) and its edits: add, insert, duplicate, repeats,
// cut/copy/paste, moving a block, own tempo. The selections are lists of indices (songSel), sorted and bounded as in
// the prototype. No undo step here: the caller takes it (pushSongUndo) at the same moment as the prototype.
//
// Extended Song (maxYMiser's X18, TTrak's T1): special entries without a pattern, a silence (Rest) or
// a release of all the sequencer's notes followed by a silence (Note-off), with a length in steps; a backward jump
// (Loop) that replays the entries before it; a restart point (restart) where the Song goes back to at its end when
// Loop is on.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace stym::ymseq {

// Range of a block's own tempo, in BPM, as typed in the Tempo... prompt of the Song window (gemPrompt "Tempo...").
inline constexpr int kSongBpmMin = 20, kSongBpmMax = 300;
inline constexpr std::array<int, 5> kSongRepeats = {1, 2, 4, 8, 16};  // menu Repeat x1 … x16
inline constexpr int kSongRepeatMax = 65535;  // repeats of a block (the prototype had no limit)
inline constexpr int kSongRestSteps = 16;     // length of a Rest or Note-off entry when created
inline constexpr int kSongLoopMax = 255;      // entries replayed by a jump (Loop)
inline constexpr int kSongsMax = 32;          // Songs of a project, the subsongs of its SNDH
inline constexpr int kSongNameMax = 32;       // characters of a Song's name
inline constexpr int kSongMarkerMax = 16;     // characters of a section marker
inline constexpr int kSongTransposeMax = 24;  // semitones of an entry's transposition, either way
inline constexpr int kSongTrackMute = -1;     // a track silent in one entry (SongEntry::tracks)
inline constexpr int kSongSpeedMax = 31;      // ticks per line of an entry's TK (Sxx: 1 to $1F)

// Kind of an entry. Pattern: the prototype's.
enum class SongKind : uint8_t { Pattern, Rest, NoteOff, Loop };

// Where an entry comes from during one edit of the Song (bug review 26/11/2026): the entry `id` of the Song
// before the edit, `rep` repeats and `step` steps into its time; id 0: new material (an entry added, duplicated or
// pasted). Project::SongEdit numbers the entries before an edit and, after it, moves the automation curves with the
// entries and points the jumps (Loop) at the entries they replayed. Not part of the Song's content: two entries that
// differ only there are equal, and nothing saves it.
struct SongClipCurves;
struct SongEntryOrigin {
    uint32_t id = 0;
    int rep = 0, step = 0;
    // An entry of the Song's clipboard: the curve points drawn over it where it was copied (Project::clipCurves), put
    // back over it where it is pasted (Indus 26/11/2026 18:57).
    std::shared_ptr<const SongClipCurves> curves{};
    bool operator==(const SongEntryOrigin&) const noexcept { return true; }
};

// One block of the Song: the prototype's {pat, rep, bpm}, plus the kind, the argument and the restart mark.
struct SongEntry {
    int pat = 0;  // 0 to kPatterns - 1 (0-31 in the prototype; Pattern only)
    int rep = 1;  // at least 1; Loop: number of jumps before going on
    int bpm = 0;  // 0: tempo of the song
    SongKind kind = SongKind::Pattern;
    int arg = 0;  // Rest, Note-off: length in steps (1-256); Loop: entries replayed (1-255), those before it
    bool restart = false;  // restart point of the Song (the first one marked counts)
    // Loop region of the Sequencer window: from the first entry marked cycleIn to the first marked cycleOut
    // after it; played in a loop while the transport's Loop is on.
    bool cycleIn = false, cycleOut = false;
    std::string marker{};  // name of the section that starts here, shown above the Sequencer's Song row
    // The pattern played transposed by this many semitones, its melodic tracks only ("A1+3").
    int transpose = 0;
    // Per-track variation: a track that plays another pattern's lane in this entry (0-255), or nothing
    // (kSongTrackMute); the tracks not listed play the entry's pattern. Pattern entries only.
    std::map<int, int> tracks{};
    // The pattern track t plays in this entry, kSongTrackMute when it is silent.
    int trackPattern(int t) const {
        const auto it = tracks.find(t);
        return it == tracks.end() ? pat : it->second;
    }
    // Volume of a track in this entry, in % of its VOL row (the automation of Authentic 3ch and Multi-PSG):
    // each VOL value times pct / 100, rounded; the tracks not listed play at 100 %. Pattern entries only.
    std::map<int, int> volume{};
    int trackVolume(int t) const {
        const auto it = volume.find(t);
        return it == volume.end() ? 100 : it->second;
    }
    // Ticks timing (Indus, 25/11/2026 09:12-09:34): the ticks per line from the start of the entry and of each
    // of its repeats, as an Sxx on its first line (1 to kSongSpeedMax); 0: the speed goes on. Rest, Note-off and Pattern
    // entries.
    int speed = 0;
    SongEntryOrigin origin{};  // during an edit only
    bool operator==(const SongEntry&) const = default;

    // A new special entry: a Rest or Note-off (k) of `steps` steps; a Loop replaying `back` entries `times` times.
    static SongEntry rest(SongKind k, int steps = kSongRestSteps) {
        SongEntry e;
        e.kind = k;
        e.arg = steps;
        return e;
    }
    static SongEntry loop(int back, int times = 1) {
        SongEntry e;
        e.rep = times;
        e.kind = SongKind::Loop;
        e.arg = back;
        return e;
    }
    bool special() const noexcept { return kind != SongKind::Pattern; }  // Rest, Note-off or Loop: no pattern
};

// Label of a block (songLabel) without the tempo: "A1x2"; Rest "Rest16x1", Note-off "Off16x1", Loop "Back3x2"
// (replays the 3 previous entries, 2 times); the restart point is preceded by "L:".
std::string songLabel(const SongEntry& e);

using SongSel = std::vector<int>;  // indices, sorted, without duplicates

// Automation (Indus, 16/11/2026 05:09: « Courbes libres dans le temps »): curves over the Song's time line, each
// on a parameter of the plugin (its index) or on the tempo (kAutoTempo). A point is at a step of the time line (the
// steps of the entries one after the other, each repeat after the one before, as the Sequencer window draws them) and
// holds the parameter's plain value; between two points the value goes in a straight line (a switch or a choice
// changes at the second point), before the first and after the last it stays.
inline constexpr int kAutoTempo = -1;  // AutoLane::param of the tempo curve (values in BPM)
// The TK curve (Indus, 25/11/2026 09:12): the ticks per line in Ticks timing, in steps (whole values 1 to
// kSongSpeedMax, held from a point to the next), exported as Sxx where its value changes.
inline constexpr int kAutoTicks = -2;
inline constexpr int kAutoLanesMax = 64, kAutoPointsMax = 4096;  // curves per Song; points per curve
// The shape of the segment from a point to the next (Indus, 16/11/2026 06:57, right click on a point): Linear, Smooth
// (a monotone cubic spline, Fritsch-Carlson: through every point, never past their values), Hold (the value until
// the next point) or Curve (exponential, its tension -100 to 100: 0 is straight, above it starts slowly).
enum class AutoShape : uint8_t { Linear, Smooth, Hold, Curve };
inline constexpr int kAutoShapes = 4, kAutoTensionMax = 100;
struct AutoPoint {
    int step = 0;      // position on the Song's time line, in steps
    float value = 0;   // plain value of the parameter (BPM for the tempo)
    AutoShape shape = AutoShape::Linear;
    int tension = 0;  // Curve only
    bool operator==(const AutoPoint&) const = default;
};
struct AutoLane {
    int param = kAutoTempo;  // index of the plugin parameter, or kAutoTempo
    std::vector<AutoPoint> points;  // sorted by step, one per step at most
    bool operator==(const AutoLane&) const = default;
    // The value at a time line position (steps, fractional); `stepped`: no slope (switches, choices).
    float valueAt(double step, bool stepped) const noexcept;
    // A point set at `step` (replacing the value of the one there, its shape kept), kept sorted; the point at `step`
    // removed.
    void set(int step, float value);
    // Shape of the segment that starts at the point at `step` (tension kept only for Curve, clamped to ±100).
    void setShape(int step, AutoShape shape, int tension = 0);
    void smoothAll();  // every segment Smooth
    bool erase(int step);  // the point at `step` removed; false when there is none
};

// The curve points of a copied entry: (parameter, point at a step from the entry's start).
struct SongClipCurves {
    std::vector<std::pair<int, AutoPoint>> points;
};

// The entries in play order (Project::song), edited by the Song window on the message thread. The functions taking a
// selection normalize it first, so out-of-range or repeated indices are ignored.
class Song {
public:
    std::vector<SongEntry> entries;
    std::string name;  // shown by the Song window's Song button, the SNDH subsong name; empty: "Song n"
    std::vector<AutoLane> automation;  // its automation curves
    // The curve of a parameter (nullptr: none); ensureLane creates an empty one when there is none.
    AutoLane* lane(int param) noexcept;
    const AutoLane* lane(int param) const noexcept;
    AutoLane& ensureLane(int param);

    bool operator==(const Song&) const = default;
    int size() const noexcept { return int(entries.size()); }
    bool empty() const noexcept { return entries.empty(); }
    // Restart point: the first marked entry, otherwise 0 (the prototype restarted from the beginning).
    int restartIndex() const noexcept;

    // Valid indices, sorted, without duplicates (filter(x < SONG.length).sort).
    SongSel normalize(const SongSel& sel) const;

    // Add button: same pattern as the last block → one more repeat, otherwise (or Shift) a block.
    void add(int pat, bool separate);
    // Menu of the pattern button "Add to song": always a block.
    void append(int pat);
    // Insert / A: the current pattern after the cursor (at the start if the list is empty); returns its position.
    int insertAfter(int cursor, int pat);
    // Any entry (Rest, Note-off, Loop) after the cursor; returns its position.
    int insertEntryAfter(int cursor, const SongEntry& e);
    // Length in steps of the Rest and Note-off entries of the selection (limited to 1-256); the others do not change.
    void setLength(const SongSel& sel, int steps);
    // Entries replayed by the jumps (Loop) of the selection (limited to 1-255).
    void setLoopBack(const SongSel& sel, int back);
    // Restart point on entry i (only one); on the one that already has it, it goes back to the start (0).
    void toggleRestart(int i);
    // Loop region: {first, last} entries, {-1, -1} without one; setCycle(-1, ..) clears it.
    std::pair<int, int> cycleRange() const noexcept;
    void setCycle(int from, int to);
    // Section marker of entry i, kSongMarkerMax characters at most; empty: none.
    void setMarker(int i, std::string_view text);
    // Delete: the selection, or the cursor's block without a selection; returns the clamped cursor.
    int remove(const SongSel& sel, int cursor);
    // D: duplicates the cursor's block just after it; returns the new cursor.
    int duplicateAt(int cursor);
    // Duplicate menu: the selection just after its last block; returns the new selection.
    SongSel duplicate(const SongSel& sel);
    // Repeats of the selection set (at least 1), or of entry i raised / lowered by one (1 to kSongRepeatMax).
    void setRepeat(const SongSel& sel, int rep);
    void incRepeat(int i);
    void decRepeat(int i);
    // Tempo of the selection's own: limited to 20-300; without a value (empty input), the block follows the song.
    // The jumps (Loop) play nothing: their tempo does not change.
    void setTempo(const SongSel& sel, std::optional<int> bpm);
    // TK of the selection: 1 to kSongSpeedMax ticks per line from each entry's start; none: the speed goes on.
    // The jumps (Loop) play nothing: theirs does not change.
    void setSpeed(const SongSel& sel, std::optional<int> ticks);
    // The transposition of the selected pattern entries, -24 to +24 semitones.
    void setTranspose(const SongSel& sel, int semis);
    // Track t of the selected pattern entries: the entry's pattern again (pattern < -1), silent (kSongTrackMute) or
    // the lane of another pattern.
    void setTrackPattern(const SongSel& sel, int t, int pattern);
    // Track t's volume in the selected pattern entries, 0 to 100 % (100: as written).
    void setTrackVolume(const SongSel& sel, int t, int pct);
    // Repeat `rep` (from 0) of pattern entry i made an entry of its own (Indus, 26/11/2026 05:46, a cell of the
    // Sequencer is one repeat): the repeats before it and after it stay entries of their own; the first part keeps the
    // marker, the restart point and the start of the loop region, the last its end; a jump (Loop) that replays entry i
    // replays its parts. Returns the index of the repeat's entry (i itself when the entry has one repeat).
    int isolateRepeat(int i, int rep);
    // Every entry numbered as itself (SongEntryOrigin): the start of an edit.
    void stamp();
    // The first entry Loop entry j replays: arg entries back, never past the Loop before it (no nesting, as the
    // engine's songLoopTarget); -1 when nothing is left to replay (S1: the Sequencer's and the overview's).
    int loopTarget(int j) const noexcept;
    // The entries that play pattern pat, in order; the selected pattern entries made to play pat instead.
    SongSel uses(int pat) const;
    void setPattern(const SongSel& sel, int pat);
    // Copy of the selection, without the restart point, the loop region and the markers (they stay in their place).
    std::vector<SongEntry> copy(const SongSel& sel) const;
    void erase(const SongSel& sel);  // the selected entries removed (Cut after copy)
    // Pastes after block `after` (-1: at the start); returns the pasted selection.
    SongSel pasteAfter(int after, const std::vector<SongEntry>& clip);
    // Move left / Move right menu: false at a limit (nothing changes).
    bool moveLeft(SongSel& sel);
    bool moveRight(SongSel& sel);
    // Drag and drop: `from` is the grabbed block (the whole selection if it is part of it), `drop` the block hovered
    // on release. False if nothing changes; otherwise `sel` becomes the moved block.
    bool dragMove(SongSel& sel, int from, int drop);

private:
    std::vector<SongEntry> take(const SongSel& sel) const;  // copy as is (moves)
};

}  // namespace stym::ymseq
