// STYM2149 — pluginui: Tracker window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// What the lines show and how a key changes them: ymseq/Tracker.h. Here: the window, its bar, the
// headers of the tracks, the grid, the scroll bars, the keys and the link with the Piano Roll.
// Every change goes through the Piano Roll's editing entry points, so that the undo history, the empty tracks
// dropped and the refresh of the other windows are the same.
#include "pluginui/TrackerWindow.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "gemui/Controls.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "pluginui/MixerWindow.h"
#include "gemui/Menu.h"
#include "plugincore/DmaSample.h"
#include "plugincore/Digidrum.h"
#include "plugincore/Mapping.h"
#include "plugincore/Offline.h"
#include "pluginui/IconData.h"
#include "pluginui/KbdWindow.h"
#include "pluginui/MainWindow.h"
#include "ymseq/Tables.h"
#include "ymseq/Tracker.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::MenuItem;
using gemui::Rect;
using ymengine::Generator;
using ymengine::SeqCmd;

namespace {

namespace colors = gemui::colors;
// The colours of the Piano Roll's grid: beat, bar, selection; the dots of an empty field and the line
// numbers in grey.
// The grey columns of the colour look: lighter than the window's face (Indus, 15/11/2026 15:22), a beat and
// a bar a shade darker.
constexpr gemui::Color kColGrey = gemui::rgb(0xE6, 0xE6, 0xE6), kFaceQtr = gemui::rgb(0xD8, 0xD8, 0xD8),
                          kFaceBar = gemui::rgb(0xCA, 0xCA, 0xCA), kFaceCur = gemui::rgb(0xA8, 0xA8, 0xA8);
constexpr gemui::Color kQtr = gemui::rgb(0xE8, 0xE8, 0xE8), kBar = gemui::rgb(0xD0, 0xD0, 0xD0),
                       kSelInk = gemui::rgb(0x00, 0xA0, 0x00),  // at a quarter: BFE7BF on white
                       kNum = gemui::rgb(0x60, 0x60, 0x60), kDot = gemui::rgb(0x9C, 0x9C, 0x9C), kDead = gemui::rgb(0xB8, 0xB8, 0xB8),
                       kRepeat = gemui::rgb(0x78, 0x78, 0x78),  // a loop's line repeated
                       kGreenPale = gemui::rgb(0x9C, 0xDC, 0x9C);  // the line played on a repeated loop
// A merged Digidrum hit in the Color look: its field when the Digidrum track has no colour, and its bar.
constexpr gemui::Color kDigiPale = gemui::rgb(0xFF, 0xD9, 0xA8), kDigiBar = gemui::rgb(0xC8, 0x5A, 0x00);
// The cursor's line and the weft of its column (Indus, 13/11/2026); in monochrome a shade darker (Indus,
// 02/12/2026 11:40 then 12:16, C4 and AA, then B4 and 96 before), the Color look's weft as it was.
constexpr gemui::Color kCurLine = gemui::rgb(0xA4, 0xA4, 0xA4), kCurWeft = gemui::rgb(0x86, 0x86, 0x86),
                       kCurWeftColor = gemui::rgb(0xAA, 0xAA, 0xAA);
// The mark of a track with curves and of their points, in the colour look.
constexpr gemui::Color kAutoBlue = gemui::rgb(0x20, 0x60, 0xC0);
// The « A » of a track with curves on its head: a white A in a black square.
constexpr uint8_t kAutoMarkBits[] = {0xFF, 0xC0, 0xF3, 0xC0, 0xED, 0xC0, 0xDE, 0xC0, 0xDE, 0xC0,
                                     0xC0, 0xC0, 0xDE, 0xC0, 0xDE, 0xC0, 0xDE, 0xC0, 0xFF, 0xC0};
const gemui::Bitmap kAutoMark{10, 10, kAutoMarkBits};
constexpr int kArrowW = 20;  // < and > of the track buttons
constexpr int kBarW = gemui::TitleBar::kBox;  // scroll bars

// Without the tracker's "-" (Indus, 12/11/2026 11:18): "A4 ", "C#4", "La4  ", "P1 ".
constexpr std::array<const char*, 12> kEnglish = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
constexpr std::array<const char*, 12> kLatin = {"Do", "Do#", "Re", "Re#", "Mi", "Fa",
                                                "Fa#", "Sol", "Sol#", "La", "La#", "Si"};

size_t u(int i) noexcept { return size_t(i); }
SeqLane seqLaneOf(ymseq::TrackerRow r) noexcept;  // the Piano Roll row a row column shows (below)
// An effect's command in words (below); bank: the project's pitch tables, which an Mxx beyond M01 names.
std::string cmdTip(uint16_t c, const std::vector<ymseq::PitchSlot>& bank);
std::string rowTip(ymseq::TrackerRow r);  // a row column's help (below)
// The CH column's help.
const char* const kChTip =
    "CH: the YM channel this Digidrum hit plays on: the Hxx of this line, which wins over the sample's own channel; "
    "else the sample's own channel, or the track's (the Hxx of the lines above, of the patterns before it in the "
    "Song, or the settings). Type A, B or C: the line's Hxx; Delete takes it away";


// At most `n` characters of a UTF-8 text, whole: an accented letter or a symbol is never cut in two.
std::string cutUtf8(const std::string& s, size_t n) {
    size_t i = 0;
    for (size_t chars = 0; i < s.size() && chars < n; ++chars)
        for (++i; i < s.size() && (uint8_t(s[i]) & 0xC0) == 0x80;) ++i;
    return s.substr(0, i);
}

// INS on three characters: 001 to FFF, and instrument 4096 as G00 (G: the digit after F, 16 × 256).
std::string insHex(int v) {
    char b[8];
    if (v >= 0x1000) return "G" + std::string(v == 0x1000 ? "00" : "??");
    std::snprintf(b, sizeof b, "%03X", v & 0xFFF);
    return b;
}

char hexDigit(int v) noexcept { return "0123456789ABCDEF"[v & 15]; }

// The look of the Tracker's small buttons (15 px text).
void smallButton(Button& b) {
    b.setPx(15);
    b.setPadding(6, 11);
    b.setMinWidth(30);
}

}  // namespace

// ------------------------------------------------------------------------------------------- fields

TrackerPos trackerPos(int index, int nv, int fx, int ch, int ins) noexcept {
    TrackerPos p;
    if (index <= 0) return p;
    if (index <= nv) {
        p.field = TrackerField::Voice;
        p.column = index - 1;
        return p;
    }
    index -= nv;
    if (ins <= 0) index += 3;  // no INS: the fields after it
    if (ch > 0) {  // INS, then CH, then the rest one further
        if (index == 4) {
            p.field = TrackerField::Ch;
            return p;
        }
        if (index > 4) --index;
    }
    if (index < 5) {
        p.field = TrackerField(int(TrackerField::InsHi) + index - 1);
        return p;
    }
    if (index >= 5 + 3 * fx) {
        p.field = TrackerField::Row;
        p.column = index - 5 - 3 * fx;
        return p;
    }
    p.column = (index - 5) / 3;
    p.field = TrackerField(int(TrackerField::FxLetter) + (index - 5) % 3);
    return p;
}

int trackerIndex(TrackerPos p, int nv, int fx, int ch, int ins) noexcept {
    ch = ch > 0 ? 1 : 0;
    if (ins <= 0) {  // no INS: its fields go to the next one, the others three before
        if (p.field == TrackerField::InsHi || p.field == TrackerField::InsMid || p.field == TrackerField::InsLo)
            return nv + 1;
        if (p.field != TrackerField::Note && p.field != TrackerField::Voice) return trackerIndex(p, nv, fx, ch, 1) - 3;
    }
    switch (p.field) {
    case TrackerField::Note: return 0;
    case TrackerField::Voice: return 1 + std::clamp(p.column, 0, std::max(0, nv - 1));
    case TrackerField::InsHi:
    case TrackerField::InsMid:
    case TrackerField::InsLo: return nv + 1 + int(p.field) - int(TrackerField::InsHi);
    case TrackerField::Ch: return ch ? nv + 4 : nv + 1;  // none: INS
    case TrackerField::Vol: return nv + 4 + ch;
    case TrackerField::Row: return nv + 5 + ch + 3 * fx + p.column;
    default: return nv + 5 + ch + 3 * p.column + int(p.field) - int(TrackerField::FxLetter);
    }
}

std::string trackerNoteText(int absNote, bool latin) {
    if (absNote < 0) return latin ? "....." : "...";
    const int pc = absNote % 12, oct = absNote / 12 - 1;
    if (!latin) {
        std::string s = std::string(kEnglish[u(pc)]) + std::to_string(oct);
        while (s.size() < 3) s += ' ';
        return s;
    }
    std::string s = std::string(kLatin[u(pc)]) + std::to_string(oct);
    while (s.size() < 5) s += ' ';
    return s;
}

std::string trackerDrumText(int row, bool latin, bool chipdrum) {
    // A Chipdrum track: the drum's abbreviation (Indus, 13/11/2026 11:39); a Digidrum track: its pad.
    static constexpr std::array<const char*, 8> kChip = {"Kck", "Snr", "Clp", "Hat", "OHt", "CHt", "Tm1", "Tm2"};
    const int r = std::clamp(row, 0, 7);
    std::string s = chipdrum ? std::string(kChip[size_t(r)]) : "P" + std::to_string(r + 1);
    while (s.size() < (latin ? 5u : 3u)) s += ' ';
    return s;
}

// ------------------------------------------------------------------------------------------- window

TrackerWindow::TrackerWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), double(kW), double(kH)});
    // The size kept from the last time: "W×H", the keyboard left out.
    if (const auto size = sizePreference(m_.host_, "trackerSize", 'x')) {
        userW_ = std::clamp(size->first, int(kW), kPrefSizeMax);
        userH_ = std::clamp(size->second, int(kMinH), kPrefSizeMax);
    }
    setResizable(true);
    setEdgeBars(kBarW);  // GEM's bars on the edges, the size box where they cross
    onResize = [this](int w, int h) {
        userW_ = std::max(int(kW), w);
        userH_ = std::max(int(kMinH), h - keysHeight());
        m_.host_.setPreference("trackerSize", std::to_string(userW_) + "x" + std::to_string(userH_));
        layout();
    };
}

int TrackerWindow::keysHeight() const { return keysShown() ? 8 + KeysPanel::kKbdH + KeysPanel::kOctH : 0; }

EditorSession& TrackerWindow::ses() const noexcept { return m_.host_.session(); }
const ymseq::Project& TrackerWindow::proj() const noexcept { return m_.extras_.seq; }
int TrackerWindow::voices() const noexcept { return std::clamp(m_.voices(), 1, ymseq::kTracks); }
bool TrackerWindow::drum(int t) const noexcept {
    const Generator g = plugin::effectiveGenerator(m_.values_, t);
    return g == Generator::Digidrum || g == Generator::Chipdrum;
}
bool TrackerWindow::chipdrum(int t) const noexcept {
    return plugin::effectiveGenerator(m_.values_, t) == Generator::Chipdrum;
}
bool TrackerWindow::latin() const { return m_.host_.prefOn("noteNames", false); }
bool TrackerWindow::hexLines() const { return m_.host_.preference("trackerLines", "dec") == "hex"; }
bool TrackerWindow::smallFont() const { return m_.host_.preference("trackerFont", "normal") == "8x8"; }

void TrackerWindow::setSmallFont(bool small) {
    if (small == smallFont()) return;
    m_.host_.setPreference("trackerFont", small ? "8x8" : "normal");
    smallFont_ = small;
    refreshScroll();
    ensureVisible();
    grid_.repaint();
}
// The Font menu: Normal or Small, as Settings > Tracker font.
void TrackerWindow::fontMenu() {
    std::vector<gemui::MenuItem> items;
    for (const bool small : {false, true}) {
        gemui::MenuItem it;
        it.label = small ? "Small" : "Normal";
        it.pick = [this, small] {
            setSmallFont(small);
            refresh();
        };
        items.push_back(std::move(it));
    }
    m_.trackPopup(fontBtn_, std::move(items), smallFont() ? 1 : 0);
}

bool TrackerWindow::fixedCursor() const {
    return ses().trackerFollow && m_.host_.preference("trackerCursor", "moving") == "fixed";
}
bool TrackerWindow::centeredNow() const { return playing_ && fixedCursor(); }
bool TrackerWindow::pagedNow() const { return playing_ && ses().trackerFollow && !fixedCursor(); }
std::pair<int, int> TrackerWindow::firstRange() const {
    const int rows = std::max(1, grid_.rows() - 1);
    if (fixedCursor()) {
        const int half = rows / 2;
        return {-half, std::max(-half, steps() - 1 - half)};
    }
    return {0, std::max(0, steps() - rows)};
}
int TrackerGrid::rowH() const { return w_.smallFont() ? 8 : 16; }
int TrackerWindow::steps() const noexcept { return proj().steps(); }
// At a division of its own, a track is read in its own steps: as many as fit in the pattern.
int TrackerWindow::trackLength(int t) const noexcept { return proj().trackLength(t, m_.extras_.global.resolution); }
// The steps a track reads in `side` (a pattern beside the current one), or in the current pattern.
int TrackerWindow::laneLength(int t, const ymseq::Pattern* side) const noexcept {
    const ymseq::TrackSeq& ts = proj().tracks[size_t(std::clamp(t, 0, ymseq::kTracks - 1))];
    if (!side || ts.length > 0) return trackLength(t);
    int p = 1, q = 1;
    return ymengine::seqDivision(m_.extras_.global.resolution, ts.division, p, q)
               ? ymengine::seqDivisionSteps(side->steps, p, q)
               : side->steps;
}

// Centered (Indus, 08/12/2026 03:30): a line past the loop of a track of its own length shows the line of the
// loop it repeats, from its phase on; -1 elsewhere (a division of its own: its steps are not the lines). In every
// mode (Indus, 22/12/2026 03:55: « un clip en polymétrie doit se répéter dans la colonne mais les
// répétitions de polymétrie sont à afficher en gris »).
int TrackerWindow::repeatOf(int t, int s) const noexcept {
    if (t < 0 || t >= ymseq::kTracks) return -1;
    const ymseq::TrackSeq& ts = proj().tracks[size_t(t)];
    const int len = trackLength(t);
    if (ts.length <= 0 || ts.division >= 0 || s < len || len <= 0) return -1;
    const int ph = std::clamp(ts.phase, 0, len - 1);
    return ph + (s - len) % (len - ph);
}
// The line an edit at the cursor writes: the loop's own line on a repeat.
int TrackerWindow::editRow() const noexcept {
    // The INS, VOL or an effect of a merged hit: the Digidrum track's own line, as the hit's note.
    if (fieldTrack() != cursorTrack()) return cursorRow();
    const int r = repeatOf(cursorTrack(), cursorRow());
    return r >= 0 ? r : cursorRow();
}

// Row a track with its own length (polymeter) plays: it loops on its own length, from the start of playback, as the
// engine counts it (trackStep); the playback line follows the pattern's step (Indus, 13/11/2026 10:18).
int TrackerWindow::polyRow(int t) const noexcept {
    // T3 (Indus, 25/11/2026 09:17): in the Session view each track loops on its own clip, so each column has
    // its own row lit, the engine's count of the track's step, while the clip it shows is the one its track plays.
    if (m_.seq_.sessionOn_) {
        const size_t k = size_t(std::clamp(t, 0, ymseq::kTracks - 1));
        const int clip = m_.seq_.sessionClips_[k];
        if (clip >= 0 && clip == columnClip(t) && trackStep_[k] >= 0) return int(trackStep_[k]);
        // Merge Digi (Indus, 22/12/2026 21:17): the Digidrum track's clip playing alone lights its row.
        // Not yet stepping (a count-in): no row (review, N1).
        if (silentOf(t) == 1) {
            const int ds = trackStep_[size_t(std::clamp(digiTrackOf(t), 0, ymseq::kTracks - 1))];
            return ds >= 0 ? ds : kSilentRow;
        }
        return kSilentRow;
    }
    const ymseq::TrackSeq& ts = proj().tracks[size_t(std::clamp(t, 0, ymseq::kTracks - 1))];
    const int own = ts.length;
    if (playAbs_ < 0) return -1;
    // A phase or a restart point: the engine's count.
    if ((ts.phase || ts.restart) && trackStep_[size_t(std::clamp(t, 0, ymseq::kTracks - 1))] >= 0)
        return trackStep_[size_t(std::clamp(t, 0, ymseq::kTracks - 1))];
    // At a division of its own: its own step at the time played, the engine's count.
    if (int p = 1, q = 1; ymengine::seqDivision(m_.extras_.global.resolution, ts.division, p, q))
        return ymengine::seqDivisionRow(playAbs_, playFrac_, std::max(0, playStep_), own, trackLength(t), p, q);
    if (own <= 0) return -1;
    return int(((playAbs_ % own) + own) % own);
}
int TrackerWindow::cursorTrack() const noexcept { return m_.cur_; }
int TrackerWindow::cursorRow() const noexcept { return std::clamp(ses().trackerRow, 0, std::max(0, steps() - 1)); }
int TrackerWindow::cursorField() const noexcept {
    const int t = cursorTrack();
    return std::clamp(ses().trackerField, 0, fields(t) - 1);
}
TrackerPos TrackerWindow::curPos() const { return posOf(cursorTrack(), cursorField()); }
int TrackerWindow::fields(int t) const {
    if (collapsed(t)) return 1;  // the note alone
    return trackerFields(fxColumns(t), voiceColumns(t), int(rowColumns(t).size()), chColumn(t) ? 1 : 0,
                         insColumn(t) ? 1 : 0);
}
bool TrackerWindow::collapsed(int t) const {
    return t >= 0 && t < ymseq::kTracks && proj().tracks[u(t)].collapsed;
}
// Double click on a track's name (Indus, 15/11/2026): the track reduced to its note column, or back as it
// was (its own columns are kept); with Ctrl, every track: all collapsed, or all back when they all are.
void TrackerWindow::toggleCollapse(int t, bool all) {
    if (t < 0 || t >= ymseq::kTracks) return;
    if (all) {
        bool every = true;
        for (int k = 0; k < voices(); ++k) every = every && collapsed(k);
        const int n = voices();
        m_.seq_.edit([n, every](plugin::NonParamState& st) {
            for (int k = 0; k < n; ++k) st.seq.tracks[u(k)].collapsed = !every;
        });
    } else {
        const bool on = !collapsed(t);
        m_.seq_.edit([t, on](plugin::NonParamState& st) { st.seq.tracks[u(t)].collapsed = on; });
    }
    ses().trackerField = std::clamp(ses().trackerField, 0, fields(cursorTrack()) - 1);
    refresh();
}
TrackerPos TrackerWindow::posOf(int t, int field) const {
    return trackerPos(field, voiceColumns(t), fxColumns(t), chColumn(t) ? 1 : 0, insColumn(t) ? 1 : 0);
}
int TrackerWindow::indexOf(int t, TrackerPos p) const {
    return trackerIndex(p, voiceColumns(t), fxColumns(t), chColumn(t) ? 1 : 0, insColumn(t) ? 1 : 0);
}
// The INS column (Indus, 23/12/2026 17:57, « la colonne INS ne sert à rien, elle pourrait être supprimée »,
// 👍 on the proposal): the Digidrum track with a CH column shows it only while a line of the current pattern has an
// instrument (one picks the pads its hit plays).
bool TrackerWindow::insColumn(int t) const {
    if (!chColumn(t)) return true;
    const ymseq::Pattern& p = proj().cur();
    if (!p.lanes[u(t)]) return false;
    const auto& ins = p.lane(t).ins;
    return std::any_of(ins.begin(), ins.end(), [](auto v) { return v != 0; });
}
int TrackerWindow::insChars(int t) const { return insColumn(t) ? 4 : 0; }
// The CH column (Indus, 23/12/2026 05:30-05:33): the Digidrum track of a chip in Authentic 3ch and Multi-PSG,
// without Merge Digi (merged, its hits show in the YM voice's column), not collapsed.
bool TrackerWindow::chColumn(int t) const {
    if (t < 0 || t >= ymseq::kTracks || t >= voices() || mergeDigi() || collapsed(t)) return false;
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    if (ymengine::studioMode(mode)) return false;
    const ymengine::TrackRole r = ymengine::trackRole(mode, m_.steMask(), t);
    return r.digi() && !r.dma() && r.chip >= 0;
}
int TrackerWindow::chChars(int t) const {
    if (!chColumn(t)) return 0;
    // Two characters in Authentic 3ch, the letter and a space, so that the column's name CH fits over it.
    return ymengine::chipsOf(plugin::voiceMode(m_.values_)) > 1 ? 3 : 2;
}
// The channel's letter, then the PSG's number in Multi-PSG (Indus, 23/12/2026 05:34: « plus lisible s'il y avait le
// numéro du PSG avec le canal », 05:36: « "<CH><PSG>" comme notation »): "A", "B2", "C16", on chChars characters.
// Only on a line with a hit, the channel it really plays on (Indus, 23/12/2026 17:55, « la valeur du canal
// dans CH doit être en noir, éditable et uniquement présent quand il y a un Digi »): ".", the line without one.
std::string TrackerWindow::chText(int t, int s, const ymseq::Pattern* side) const {
    const int w = chChars(t);
    if (w <= 0) return {};
    const int ch = chPlayed(t, s, side);
    if (ch < 0) return std::string(size_t(w - 1), '.') + ' ';
    const char letter = char('A' + ch);
    std::string out(1, letter);
    if (w > 2) {
        const int k = ymengine::trackRole(plugin::voiceMode(m_.values_), m_.steMask(), t).chip;
        out = letter + std::to_string(k + 1);
    }
    out.resize(size_t(w), ' ');
    return out;
}
// The channel the hit of the Digidrum track t at line s plays on, as the engine picks it (digiChannelOf): the sample's
// own unless the line holds an Hxx, otherwise the track's from the Hxx (digiChAt); -1 without a hit there (« le nom du canal YM
// utilisé par le Digi ne correspond pas au véritable canal utilisé », Frost Moon's kick on A by its sample).
int TrackerWindow::chPlayed(int t, int s, const ymseq::Pattern* side) const {
    const ymseq::Pattern& p = side ? *side : proj().cur();
    if (t < 0 || t >= ymseq::kTracks || s < 0 || s >= ymseq::kSteps || !p.lanes[u(t)]) return -1;
    const ymseq::Lane& l = p.lane(t);
    if (ymseq::trackerNoteAt(l, s, laneLength(t, side), true) != ymseq::TrackerNote::Note) return -1;
    // An Hxx of the chip on the line wins over the sample's own channel (Indus, 23/12/2026 18:42).
    if (lineHxx(t, s, side)) return digiChAt(t, s, side).channel;
    const int own = digiSlotChannel(t, l, s);
    return own >= 0 ? own : digiChAt(t, s, side).channel;
}
// An Hxx on line s of any track of track t's chip (the engine's rule).
bool TrackerWindow::lineHxx(int t, int s, const ymseq::Pattern* side) const {
    const ymseq::Pattern& p = side ? *side : proj().cur();
    if (s < 0 || s >= ymseq::kSteps) return false;
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    const int ste = m_.steMask(), k = ymengine::trackRole(mode, ste, t).chip;
    for (int y = 0; y < voices() && y < ymseq::kTracks; ++y) {
        const ymengine::TrackRole r = ymengine::trackRole(mode, ste, y);
        if (r.chip == k && !r.dma() && p.lanes[u(y)] && p.lane(y).cmdAt(ymengine::SeqCmd::DigiChannel, s)) return true;
    }
    return false;
}
// Channel v typed in CH on the hit of line s: its Hxx, and the channel the lines after it played back on the next hit
// that took it (one without a channel of its own, before another Hxx), so that this hit alone moves (review of
// 23/12/2026). One edit of the Digidrum track's lane.
std::function<bool(ymseq::Lane&)> TrackerWindow::chEdit(int t, int s, int v) const {
    const int was = digiChAt(t, s).channel;
    int q = -1;
    const ymseq::Pattern& p = proj().cur();
    if (was != v && p.lanes[u(t)]) {
        const ymseq::Lane& l = p.lane(t);
        const int n = laneLength(t, nullptr);
        for (int y = s + 1; y < n && y < ymseq::kSteps && q < 0; ++y) {
            if (lineHxx(t, y)) break;
            if (ymseq::trackerNoteAt(l, y, n, true) == ymseq::TrackerNote::Note && digiSlotChannel(t, l, y) < 0) q = y;
        }
    }
    return [s, v, q, was](ymseq::Lane& l) {
        bool changed = false;
        if (l.cmdAt(SeqCmd::DigiChannel, s) != ymengine::seqCmd(SeqCmd::DigiChannel, v)) {
            l.setCmd(s, ymengine::seqCmd(SeqCmd::DigiChannel, v));
            changed = true;
        }
        if (q >= 0 && !l.cmdAt(SeqCmd::DigiChannel, q)) {
            l.setCmd(q, ymengine::seqCmd(SeqCmd::DigiChannel, was));
            changed = true;
        }
        return changed;
    };
}
// Line s (-1: any): its Hxx in CH on a hit only, in the effect columns on a line without one (review of 23/12/2026,
// B2: an Hxx there was shown nowhere).
ymengine::SeqCmd TrackerWindow::cmdSkip(int t, int s, const ymseq::Pattern* side) const {
    if (!chColumn(t)) return ymengine::SeqCmd::None;
    return s < 0 || chPlayed(t, s, side) >= 0 ? ymengine::SeqCmd::DigiChannel : ymengine::SeqCmd::None;
}
// The channel the Digidrum track of track t's chip plays at line s (the engine's rule, an Hxx on any track of
// the chip from its line on, until the next one or Play), `own`: an Hxx on track t's own line s.
TrackerWindow::DigiCh TrackerWindow::digiChAt(int t, int s, const ymseq::Pattern* side) const {
    DigiCh out;
    const int k = std::max(0, ymengine::trackRole(plugin::voiceMode(m_.values_), m_.steMask(), t).chip);
    const ymseq::Pattern& p = side ? *side : proj().cur();
    out.channel = digiChLines(k, p)[size_t(std::clamp(s, 0, ymseq::kSteps - 1))];
    out.own = s >= 0 && s < ymseq::kSteps && p.lanes[u(t)] && p.lane(t).cmdAt(ymengine::SeqCmd::DigiChannel, s) != 0;
    return out;
}

// The channel carried into the current pattern (Indus, 23/12/2026 06:25): the engine keeps the last Hxx
// from one pattern to the next. In a Song, the last Hxx of the chip in the entries before the one played, or stopped
// before the pattern's first entry (Claude's choice PROPOSED: from the Song's start, Play from an entry being rarer);
// otherwise, and with none, the Digidrum channel of the settings. A pattern beside the current one (Centered) starts
// from it too.
int TrackerWindow::digiChCarried(int k) const {
    const int set =
        std::clamp(int(m_.extras_.global.digidrumChannel[size_t(std::clamp(k, 0, ymengine::kMaxChips - 1))]), 0, 2);
    if (!m_.extras_.global.songMode) return set;
    const auto& en = proj().song.entries;
    const int cur = proj().current, n = int(en.size());
    int e = m_.arrange().playedEntry();
    if (e < 0 || e >= n || en[size_t(e)].kind != ymseq::SongKind::Pattern || en[size_t(e)].pat != cur) {
        e = -1;
        for (int i = 0; i < n && e < 0; ++i)
            if (en[size_t(i)].kind == ymseq::SongKind::Pattern && en[size_t(i)].pat == cur) e = i;
        if (e < 0) return set;
    }
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    const int ste = m_.steMask();
    for (int i = e - 1; i >= 0; --i) {
        const ymseq::SongEntry& se = en[size_t(i)];
        if (se.kind != ymseq::SongKind::Pattern || se.pat < 0 || se.pat >= int(proj().patterns.size())) continue;
        const ymseq::Pattern& p = proj().patterns[size_t(se.pat)];
        int at = -1, ch = -1;
        for (int t = 0; t < voices(); ++t) {
            const ymengine::TrackRole r = ymengine::trackRole(mode, ste, t);
            if (r.chip != k || r.dma() || !p.lanes[u(t)]) continue;
            const ymseq::Lane& l = p.lane(t);
            for (int q = std::min(p.steps, ymseq::kSteps) - 1; q >= at && q >= 0; --q)
                if (const uint16_t h = l.cmdAt(ymengine::SeqCmd::DigiChannel, q)) {
                    at = q;  // the track further right wins on the same line (>=)
                    ch = std::min(2, int(ymengine::seqCmdParam(h)));
                    break;
                }
        }
        if (ch >= 0) return ch;
    }
    return set;
}

const std::array<int8_t, ymseq::kSteps>& TrackerWindow::digiChLines(int k, const ymseq::Pattern& p) const {
    if (digiChCacheOn_)
        for (const DigiChLines& c : digiChCache_)
            if (c.p == &p && c.chip == k) return c.ch;
    DigiChLines& d = digiChCacheOn_ ? digiChCache_.emplace_back() : digiChOne_;
    d.p = &p;
    d.chip = k;
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    const int ste = m_.steMask();
    std::vector<const ymseq::Lane*> lanes;  // the chip's tracks, left to right: the engine reads them in that order
    for (int t = 0; t < voices(); ++t) {
        const ymengine::TrackRole r = ymengine::trackRole(mode, ste, t);
        if (r.chip == k && !r.dma() && p.lanes[u(t)]) lanes.push_back(&p.lane(t));
    }
    int8_t ch = int8_t(digiChCarried(k));
    for (int q = 0; q < ymseq::kSteps; ++q) {
        for (const ymseq::Lane* l : lanes)
            if (const uint16_t h = l->cmdAt(ymengine::SeqCmd::DigiChannel, q))
                ch = int8_t(std::min(2, int(ymengine::seqCmdParam(h))));
        d.ch[size_t(q)] = ch;
    }
    return d.ch;
}
int TrackerWindow::rowMask(int t) const {
    return proj().tracks[u(std::clamp(t, 0, ymseq::kTracks - 1))].rowColumns & ((1 << ymseq::kTrackerRows) - 1);
}
bool TrackerWindow::unfoldAll() const { return m_.host_.prefOn("trackerExpand", false); }
std::vector<ymseq::TrackerRow> TrackerWindow::rowColumns(int t) const {
    std::vector<ymseq::TrackerRow> out;
    if (collapsed(t)) return out;  // a collapsed track shows its note column only
    int m = rowMask(t);
    if (unfoldAll()) m |= laneUse(t).rows;  // the rows that hold a value in one of the track's patterns
    const bool dr = drum(t);
    for (int k = 0; k < ymseq::kTrackerRows; ++k)
        if (m >> k & 1 && ymseq::trackerRowOn(ymseq::TrackerRow(k), dr)) out.push_back(ymseq::TrackerRow(k));
    return out;
}
std::vector<ymseq::TrackerRow> TrackerWindow::hiddenRows(int t, int s) const {
    std::vector<ymseq::TrackerRow> out;
    const ymseq::Lane& l = proj().cur().lane(t);
    int m = rowMask(t);
    for (ymseq::TrackerRow r : rowColumns(t)) m |= 1 << int(r);
    const bool dr = drum(t);
    for (int k = 0; k < ymseq::kTrackerRows; ++k) {
        const auto r = ymseq::TrackerRow(k);
        if (!(m >> k & 1) && ymseq::trackerRowOn(r, dr) && ymseq::trackerRowSet(l, r, s)) out.push_back(r);
    }
    return out;
}
int TrackerWindow::octave() const {
    const std::string v = m_.host_.preference("trackerOctave", "4");
    return std::clamp(std::atoi(v.c_str()), 0, 8);
}
int TrackerWindow::editStep() const {
    const std::string v = m_.host_.preference("trackerStep", "1");
    return std::clamp(std::atoi(v.c_str()), 0, 16);
}
int TrackerWindow::ownFxColumns(int t) const {
    return std::clamp(proj().tracks[u(std::clamp(t, 0, ymseq::kTracks - 1))].fxColumns, 1, ymseq::kTrackerFxMax);
}
// Expand: the columns of the most commands of a step in the track, plus an empty one to type the next, the
// track's own number at least.
int TrackerWindow::fxColumns(int t) const {
    int n = ownFxColumns(t);
    if (unfoldAll()) n = std::max(n, std::min(laneUse(t).cmds + 1, ymseq::kTrackerFxMax));
    return n;
}
bool TrackerWindow::chordColumns(int t) const {
    // Chords on the track itself: polyphonic tracks; in Authentic 3ch the YM tracks are monophonic.
    return !drum(t) && m_.iv(t, plugin::Track::Voicing) != 1 && !m_.mode3();
}
int TrackerWindow::voiceColumns(int t) const {
    if (!chordColumns(t) || collapsed(t)) return 0;
    int n = proj().tracks[u(std::clamp(t, 0, ymseq::kTracks - 1))].voiceColumns;
    if (unfoldAll()) n = std::max(n, laneUse(t).voices);
    return std::clamp(n, 0, ymseq::kExtraVoices);
}
// What a lane of track t uses in its n steps: effect columns, chord voices, rows that hold a value.
static TrackerWindow::LaneUse useOf(const ymseq::Lane& l, int cmdSteps, int n) {
    TrackerWindow::LaneUse u;
    u.cmds = ymseq::trackerCmdsUsed(l, cmdSteps);
    u.voices = ymseq::trackerVoicesUsed(l, n);
    n = std::min(n, ymseq::kSteps);
    for (int k = 0; k < ymseq::kTrackerRows; ++k)
        for (int st = 0; st < n && !(u.rows >> k & 1); ++st)
            if (ymseq::trackerRowSet(l, ymseq::TrackerRow(k), st)) u.rows |= 1 << k;
    return u;
}
static void widen(TrackerWindow::LaneUse& a, const TrackerWindow::LaneUse& b) {
    a.cmds = std::max(a.cmds, b.cmds);
    a.voices = std::max(a.voices, b.voices);
    a.rows |= b.rows;
}
// Expand: the widest of the track's patterns, the current one read again (the one being typed in).
TrackerWindow::LaneUse TrackerWindow::laneUse(int t) const {
    t = std::clamp(t, 0, ymseq::kTracks - 1);
    LaneUse u = songUse_[size_t(t)];
    widen(u, useOf(proj().cur().lane(t), steps(), trackLength(t)));
    return u;
}
void TrackerWindow::readSongUse() {
    songUse_ = {};
    if (!unfoldAll()) return;
    const ymseq::Project& p = proj();
    for (const ymseq::Pattern& pat : p.patterns)
        for (int t = 0; t < voices(); ++t)
            if (pat.lanes[size_t(t)]) widen(songUse_[size_t(t)], useOf(*pat.lanes[size_t(t)], pat.steps, laneLength(t, &pat)));
}
int TrackerWindow::noteChars() const { return latin() ? 5 : 3; }
// A track's column: note, a space and a note per voice column, chord mark, INS, VOL, effects, rows (a space, two
// characters and a space under the three letters of their name), mark.
int TrackerWindow::trackChars(int t) const {
    // Only what the width reads: no drum, chipdrum, unfold or latin asked (review 27/11/2026, OP13).
    ColumnShape c;
    c.collapsed = collapsed(t);
    c.noteChars = noteChars();
    if (!c.collapsed) {
        c.fx = fxColumns(t);
        c.voices = voiceColumns(t);
        c.ch = chChars(t);
        c.rows = rowColumns(t);
        c.autos = autoParams(t);
    }
    return trackChars(c, t);
}
int TrackerWindow::trackChars(const ColumnShape& c, int t) const {
    // A merged column names both tracks on its head (B-12): wide enough for "A+D" and the two
    // characters refreshHeads keeps for the frame. The merge table holds it, so that painting a line does not build
    // those names again for every track (O-B2).
    const int least = t >= 0 && t < int(ymseq::kTracks) ? int(merge().head[u(t)]) : 0;
    // The note, its mark and the gap; wide enough for the name button with M and S.
    if (c.collapsed) return std::max(std::max(c.noteChars + 2, 10), least);
    return std::max(least, c.noteChars + 4 + (c.ins ? 4 : 0) + (c.ch > 0 ? c.ch + 1 : 0) + 4 * c.fx + (c.noteChars + 1) * c.voices +
                               4 * int(c.rows.size()) + 4 * int(c.autos.size()));
}

TrackerWindow::ColumnShape TrackerWindow::columnShape(int t) const {
    ColumnShape c;
    c.latin = latin();
    c.noteChars = noteChars();
    c.unfold = unfoldAll();
    c.drum = drum(t);
    c.chipdrum = chipdrum(t);
    c.collapsed = collapsed(t);
    c.fx = fxColumns(t);
    c.voices = voiceColumns(t);
    c.ch = chChars(t);
    c.ins = insColumn(t);
    c.rows = rowColumns(t);
    c.autos = autoParams(t);
    return c;
}

std::vector<int> TrackerWindow::autoParams(int t) const {
    std::vector<int> out;
    if (collapsed(t) || m_.host_.preference("trackerAuto", "1") == "0") return out;
    const bool studio = !m_.mode3();
    for (const ymseq::AutoLane& l : proj().song.automation)
        if (!l.points.empty() && l.param >= 0 && l.param < plugin::kParamCount &&
            plugin::paramSpec(l.param).track == t && (studio || plugin::authenticCurveParam(l.param)))
            out.push_back(l.param);
    return out;
}

bool TrackerWindow::cursorStays() const { return m_.host_.preference("trackerCursorStay", "0") == "1"; }

bool TrackerWindow::trackAutomated(int t) const {
    const bool studio = !m_.mode3();
    for (const ymseq::AutoLane& l : proj().song.automation)
        if (!l.points.empty() && l.param >= 0 && l.param < plugin::kParamCount &&
            plugin::paramSpec(l.param).track == t && (studio || plugin::authenticCurveParam(l.param)))
            return true;
    return false;
}

bool TrackerWindow::autoPointAt(int t, int s) const {
    const std::optional<double> x = autoX(s);
    if (!x) return false;
    const bool studio = !m_.mode3();
    for (const ymseq::AutoLane& l : proj().song.automation) {
        if (l.param < 0 || l.param >= plugin::kParamCount || plugin::paramSpec(l.param).track != t ||
            !(studio || plugin::authenticCurveParam(l.param)))
            continue;
        for (const ymseq::AutoPoint& pt : l.points)
            if (pt.step == int(*x)) return true;
    }
    return false;
}

std::vector<std::vector<bool>> TrackerWindow::autoPointLines(const std::vector<int>& tracks) const {
    std::vector<std::vector<bool>> out(tracks.size());
    const std::optional<double> x0 = autoX(0);  // line s of the entry shown is the Song's step x0 + s
    if (!x0) return out;
    const int base = int(*x0), n = std::max(1, steps());
    const bool studio = !m_.mode3();
    for (const ymseq::AutoLane& l : proj().song.automation) {
        if (l.points.empty() || l.param < 0 || l.param >= plugin::kParamCount ||
            !(studio || plugin::authenticCurveParam(l.param)))
            continue;
        const int t = plugin::paramSpec(l.param).track;
        for (size_t i = 0; i < tracks.size(); ++i) {
            if (tracks[i] != t) continue;
            std::vector<bool>& lines = out[i];
            for (const ymseq::AutoPoint& pt : l.points)
                if (pt.step >= base && pt.step < base + n) {
                    if (lines.empty()) lines.assign(size_t(n), false);
                    lines[size_t(pt.step - base)] = true;
                }
        }
    }
    return out;
}

std::optional<double> TrackerWindow::autoX(int s) const {
    const ymseq::Project& p = proj();
    const int n = p.song.size();
    if (n == 0) return std::nullopt;
    const int at = std::clamp(songPos_, 0, n - 1);
    const ymseq::SongEntry& e = p.song.entries[u(at)];
    if (e.kind != ymseq::SongKind::Pattern || e.pat != p.current) return std::nullopt;
    // The time line of the Driver: each entry from the end of the one before.
    int x = 0;
    for (int i = 0; i < at; ++i) {
        const ymseq::SongEntry& f = p.song.entries[u(i)];
        if (f.kind == ymseq::SongKind::Pattern)
            x += std::max(1, p.patterns[u(std::clamp(f.pat, 0, ymseq::kPatterns - 1))].steps) * std::max(1, f.rep);
        else if (f.kind != ymseq::SongKind::Loop)
            x += std::max(1, f.arg);
    }
    const int len = std::max(1, p.patterns[u(std::clamp(e.pat, 0, ymseq::kPatterns - 1))].steps);
    return double(x + std::clamp(songRep_, 0, std::max(0, e.rep - 1)) * len + s);
}

std::string TrackerWindow::autoText(int param, int s, std::optional<double> sideAt) const {
    const ymseq::AutoLane* l = proj().song.lane(param);
    const std::optional<double> x = sideAt ? std::optional<double>(*sideAt + s) : autoX(s);
    if (!l || l->points.empty() || !x) return "   ";
    const plugin::ParamSpec& spec = plugin::paramSpec(param);
    const bool stepped = spec.kind == plugin::ParamKind::Bool || spec.kind == plugin::ParamKind::Choice;
    const auto at = [&](double v) { return plugin::clampToSpec(spec, l->valueAt(v, stepped)); };
    const float v = at(*x);
    if (s > 0 && at(*x - 1) == v) return "...";  // shown where it changes
    char buf[16];
    if (std::fabs(v) >= 999.5f) std::snprintf(buf, sizeof buf, "%2dk", std::min(99, int(std::lround(v / 1000))));
    else if (spec.kind == plugin::ParamKind::Float && std::fabs(v) < 9.95f && std::fabs(v - std::round(v)) > 0.01f)
        // The decimal point whatever the locale.
        std::snprintf(buf, sizeof buf, "%s", gemui::formatDecimal("%3.1f", double(v)).c_str());
    else std::snprintf(buf, sizeof buf, "%3ld", std::lround(v));
    std::string out = buf;
    out.resize(3, ' ');
    return out.substr(0, 3);
}

std::string TrackerWindow::autoLabel(int param) const {
    // The three first letters of the parameter's name; with two words, two of the first and one of the second
    // ("Volume": "Vol", "Vibrato Depth": "ViD", "Env Shape": "EnS"); the tooltip and the status line name it in full.
    std::string name = std::string(plugin::paramSpec(param).name);
    // A track's parameter is named after its track ("T1 Volume"): the column is under that track already.
    if (plugin::paramSpec(param).track >= 0 && name.size() > 1 && name[0] == 'T' && std::isdigit(uint8_t(name[1])))
        if (const size_t sp = name.find(' '); sp != std::string::npos) name = name.substr(sp + 1);
    std::string out;
    size_t sp = name.find(' ');
    if (sp == std::string::npos) out = name.substr(0, 3);
    else out = name.substr(0, 2) + name.substr(sp + 1, 1);
    out.resize(3, ' ');
    return out;
}
// Character offset of a field inside the track's column: voice columns, chord mark, INS, VOL, effect columns, row
// columns, then the end mark, each followed by a space.
int TrackerWindow::fieldChar(int t, int field) const {
    const int nc = noteChars(), nv = voiceColumns(t), cw = chChars(t);
    const TrackerPos p = posOf(t, field);
    const int b = (nc + 1) * nv;  // the voice columns before the chord mark
    const int e = cw > 0 ? cw + 1 : 0;  // the CH column and its space after INS
    const int i = insChars(t) - 4;          // -4 without INS
    switch (p.field) {
    case TrackerField::Note: return 0;
    case TrackerField::Voice: return (nc + 1) * (p.column + 1);
    case TrackerField::InsHi: return nc + 1 + b;
    case TrackerField::InsMid: return nc + 2 + b;
    case TrackerField::InsLo: return nc + 3 + b;
    case TrackerField::Ch: return nc + 5 + i + b;
    case TrackerField::Vol: return nc + 5 + i + b + e;
    case TrackerField::FxLetter: return nc + 7 + i + e + 4 * p.column + b;
    case TrackerField::FxHi: return nc + 8 + i + e + 4 * p.column + b;
    case TrackerField::FxLo: return nc + 9 + i + e + 4 * p.column + b;
    case TrackerField::Row: return nc + 7 + i + e + 4 * fxColumns(t) + 4 * p.column + b;
    }
    return 0;
}
int TrackerWindow::fieldWidth(int t, int field) const {
    const TrackerField f = posOf(t, field).field;
    if (f == TrackerField::Ch) return chChars(t);
    return f == TrackerField::Note || f == TrackerField::Voice ? noteChars() : f == TrackerField::Row ? 3 : 1;
}

// The Piano Roll's context, with the length, octave and kind of track t.
ymseq::EditContext TrackerWindow::contextOf(int t) const {
    ymseq::EditContext c = m_.seq_.context();
    c.length = trackLength(t);
    c.trackOctave = proj().tracks[u(t)].octave;
    c.drum = drum(t);
    c.digidrumSlot = m_.extras_.tracks[u(t)].patch.digidrumSlot;
    return c;
}

namespace {
// Position of the track `first` among the columns `cols`: the first column at or after it, the last one when there
// is none (B-2).
size_t columnPos(const std::vector<int>& cols, int first) noexcept {
    size_t k = 0;
    while (k + 1 < cols.size() && cols[k] < first) ++k;
    return k;
}
}  // namespace

std::vector<int> TrackerWindow::shownTracks() const {
    std::vector<int> out;
    // The columns of the mode: a Digidrum track merged into a YM voice is shown in its column.
    const std::vector<int>& cols = trackColumns();
    if (cols.empty()) return out;
    // The bar on the edge; the > button after the last track.
    const int width = grid_.bounds().w - TrackerGrid::kLeftChars * TrackerGrid::kCharW - kArrowW;
    int used = 0;
    // The first track shown is one with a column: a first track that has none (the option switched on, the bar or
    // the list of the tracks left on it) takes the next, or the last column (B-2: the grid was left empty).
    const int first = std::clamp(ses().trackerFirst, 0, voices() - 1);
    for (size_t k = columnPos(cols, first); k < cols.size() && int(out.size()) < kMaxShown; ++k) {
        const int t = cols[k];
        const int w = trackChars(t) * TrackerGrid::kCharW;
        if (!out.empty() && used + w > width) break;
        out.push_back(t);
        used += w;
    }
    return out;
}

// ------------------------------------------------------------------------------------------- Merge Digi
// Indus, 25/11/2026 04:42 and 05:33 (Paris): in Authentic 3ch and Multi-PSG, the Digidrum track's column can merge
// into the column of the YM voice that plays it (its chip's Digidrum channel). The data stay in the two tracks: a hit
// shows as P1-P8 (the pad) in place of the note, the note in the tooltip; the keypad's 1 to 8 write a hit, 0 clears it.

// The table of the whole thing (O-B1, O-B5): who merges into whom, and the columns, for every track at
// once. The grid asks mergeHost, digiOf, digiTrackOf and the columns per cell and per frame; each of them used to
// read the parameters and walk trackRole and chipTrack again. The table is rebuilt only when one of its inputs
// changes, so the answers below are a look-up.
const TrackerWindow::MergeMap& TrackerWindow::merge() const {
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    MergeKey k;
    k.on = proj().trackerMergeDigi && !ymengine::studioMode(mode);  // mode3(): Authentic 3ch, Multi-PSG
    k.mode = int(mode);
    k.ste = m_.steMask();
    k.voices = voices();
    k.channel = m_.extras_.global.digidrumChannel;
    k.hideDigi = hideDigi_;
    k.hideDma = hideDma_;
    if (k == merge_.key) return merge_;
    merge_.key = k;
    merge_.host.fill(-1);
    merge_.own.fill(-1);
    merge_.digi.fill(-1);
    merge_.slot.fill(-1);
    merge_.chip.fill(-1);
    merge_.head.fill(0);
    const int n = std::min(k.voices, int(ymseq::kTracks));
    for (int t = 0; t < n; ++t) {
        const ymengine::TrackRole r = ymengine::trackRole(mode, k.ste, t);
        merge_.slot[u(t)] = int8_t(r.slot);
        merge_.chip[u(t)] = int8_t(r.chip);
        if (!k.on || r.chip < 0) continue;
        const int ch = std::clamp(int(k.channel[u(r.chip)]), 0, 2);
        if (r.digi()) {  // the Digidrum track: shown in the column of its chip's Digidrum channel
            const int h = ymengine::chipTrack(mode, k.ste, r.chip, ch);
            if (h >= 0 && h < k.voices) merge_.host[u(t)] = int8_t(h);
        } else if (r.ym()) {  // a YM voice: its chip's Digidrum track, and whether its column hosts it
            const int d = ymengine::chipTrack(mode, k.ste, r.chip, 3);
            if (d >= 0 && d < k.voices) {
                merge_.digi[u(t)] = int8_t(d);
                if (r.slot == ch) merge_.own[u(t)] = int8_t(d);
                // The least width of the merged column, as trackChars needs it (O-B2): the characters
                // of "A+D" and the two refreshHeads keeps for the frame. The names of a 3-channel mode
                // come from the mode and the machines, both in the key. Every YM voice of the chip, since any of
                // them may show hits of samples with a channel of their own.
                const size_t w = m_.trackName(t).size() + 2 + 2;  // « C+D » and the frame's two
                merge_.head[u(t)] = int8_t(std::min<size_t>(w, 127));
            }
        }
    }
    merge_.cols.clear();
    for (int t = 0; t < k.voices; ++t) {
        if (t < int(ymseq::kTracks) && merge_.host[u(t)] >= 0) continue;
        // No sample of its kind loaded, a Digidrum or DMA track of a 3-channel mode has no column, even with notes
        // (Indus, 04/12/2026 05:35, « Oui, sans exception »).
        if (t < int(ymseq::kTracks) && merge_.chip[u(t)] >= 0) {
            const int slot = merge_.slot[u(t)];
            if ((slot == 3 && k.hideDigi) || (slot >= 4 && k.hideDma)) continue;
        }
        merge_.cols.push_back(t);
    }
    return merge_;
}

bool TrackerWindow::mergeDigi() const { return merge().key.on; }

void TrackerWindow::setMergeDigi(bool on) {
    if (proj().trackerMergeDigi == on) return;
    m_.host_.editExtras([on](plugin::NonParamState& st) { st.seq.trackerMergeDigi = on; });
    m_.pullExtras();
    refresh();  // the cursor leaves the hidden column there (mergeWas_, B-11)
}

// The tracks that have a column of their own, and the next of them from `t` (B-2, B-3).
const std::vector<int>& TrackerWindow::trackColumns() const { return merge().cols; }

int TrackerWindow::nextColumn(int t, int dir) const {
    const MergeMap& m = merge();
    for (int n = t + (dir < 0 ? -1 : 1); n >= 0 && n < m.key.voices; n += dir < 0 ? -1 : 1)
        if (n >= int(ymseq::kTracks) || m.host[u(n)] < 0) return n;
    return -1;
}

int TrackerWindow::cursorColumn() const {
    const int t = cursorTrack();
    const int h = mergeHost(t);
    return h >= 0 ? h : t;
}

int TrackerWindow::digiOf(int t) const {
    const MergeMap& m = merge();
    return t >= 0 && t < int(ymseq::kTracks) ? m.own[u(t)] : -1;
}

int TrackerWindow::mergeHost(int t) const {
    const MergeMap& m = merge();
    return t >= 0 && t < int(ymseq::kTracks) ? m.host[u(t)] : -1;
}

int TrackerWindow::digiTrackOf(int t) const {
    const MergeMap& m = merge();
    return t >= 0 && t < int(ymseq::kTracks) ? m.digi[u(t)] : -1;
}

int TrackerWindow::digiHitChannel(int d, const ymseq::Lane& l, int s, const ymseq::Pattern* side) const {
    const int chip = d >= 0 && d < int(ymseq::kTracks) ? int(merge().chip[u(d)]) : -1;  // O-B8
    // An Hxx on the hit's line: its channel, the sample's own given way (review of 23/12/2026, N5).
    if (lineHxx(d, s, side)) return digiChAt(d, s, side).channel;
    const int track = std::clamp(int(m_.extras_.global.digidrumChannel[u(std::max(0, chip))]), 0, 2);
    const int own = digiSlotChannel(d, l, s);
    return own >= 0 ? own : track;
}
int TrackerWindow::digiSlotChannel(int d, const ymseq::Lane& l, int s) const {
    const int pad = std::clamp(int(l.pat[u(s)]), 0, ymengine::kDigidrumPads - 1);
    // The pads of the step's instrument when it has one, those of the track otherwise, as the engine reads
    // them; then the sample's own channel.
    const int ins = int(l.ins[u(s)]);
    const std::array<uint8_t, ymengine::kDigidrumPads>& pads =
        ins > 0 && ins <= plugin::kInstruments && m_.extras_.instruments[u(ins - 1)].used
            ? m_.extras_.instruments[u(ins - 1)].patch.digiPads
            : m_.extras_.tracks[u(d)].patch.digiPads;
    const int slot = std::clamp(int(pads[u(pad)]), 0, ymengine::kDigidrumSlotsMax - 1);
    const int own = int(m_.extras_.digiSlots[u(slot)].play.channel);
    return own < ymengine::kDigidrumChannelTrack ? std::min(own, 2) : -1;
}

bool TrackerWindow::digiHitAt(int t, int s, const ymseq::Pattern* side) const {
    const MergeMap& m = merge();
    const int d = t >= 0 && t < int(ymseq::kTracks) ? int(m.digi[u(t)]) : -1;
    if (d < 0) return false;
    const ymseq::Lane& l = (side ? *side : proj().cur()).lane(d);
    if (ymseq::trackerNoteAt(l, s, laneLength(d, side), true) != ymseq::TrackerNote::Note) return false;
    // The hit shows in the column of the channel that plays it (B-6): the host's unless the sample has a
    // channel of its own.
    return digiHitChannel(d, l, s, side) == m.slot[u(t)];
}

bool TrackerWindow::digiPlayedAt(int t, int ds, int s, const ymseq::Pattern* side) const {
    if (!digiHitAt(t, ds, side)) return false;
    if (!m_.extras_.global.digiNoteFirst) return true;
    const ymseq::Lane& l = (side ? *side : proj().cur()).lane(t);
    return ymseq::trackerNoteAt(l, s, laneLength(t, side), false) != ymseq::TrackerNote::Note;
}

int TrackerWindow::hitTrack(int t, int s, const ymseq::Pattern* side, int ds) const {
    const int d = digiTrackOf(t);
    if (d < 0) return t;
    if (ds < 0) ds = s;
    return ds < laneLength(d, side) && digiPlayedAt(t, ds, s, side) ? d : t;
}

void TrackerWindow::refreshSilent() {
    for (int t = 0; t < int(ymseq::kTracks); ++t) silent_[size_t(t)] = int8_t(t < voices() ? mergeSilent(t) : 0);
}

int TrackerWindow::mergeSilent(int t) const {
    if (!m_.seq_.sessionOn_ || t < 0 || t >= int(ymseq::kTracks)) return 0;
    const int d = digiTrackOf(t);
    if (d < 0) return 0;
    // A column that shows hits, as its head names the Digidrum track (headName).
    if (digiOf(t) != d) {
        const int slot = int(merge().slot[u(t)]);
        if (slot < 0 || (digiHitSlots(d) & (1 << slot)) == 0) return 0;
    }
    const int clip = columnClip(t);
    const bool ym = m_.seq_.sessionClips_[size_t(t)] == clip, digi = m_.seq_.sessionClips_[size_t(d)] == clip;
    return ym == digi ? 0 : ym ? 2 : 1;
}

void TrackerWindow::openHitVol(const gemui::Rect& cell, int d, int s) {
    if (d < 0 || d >= int(ymseq::kTracks) || s < 0 || s >= ymseq::kSteps) return;
    m_.desk_.closePopups();
    const ymseq::Lane& l = proj().cur().lane(d);
    SliderPopupSpec spec;
    // As the Piano Roll's (SeqWindow::openVol): a held step shows the level in force; no Slide on a drum.
    spec.value = ymengine::seqVolAt(l, s);
    if (ymengine::seqHeldAt(l, s)) spec.reset = s > 0 ? ymengine::seqVolAt(l, s - 1) : 15;
    const int pat = proj().current;
    const auto undone = std::make_shared<bool>(true);  // the gesture's undo step not pushed yet
    const auto apply = [this, d, pat, undone](const std::function<void(ymseq::Lane&)>& f) {
        if (proj().current != pat) return;
        if (*undone) {
            const ymseq::Lane before = proj().cur().lane(d);
            editTracks([&](ymseq::Pattern& p) { f(p.edit(d)); });
            if (!(proj().cur().lane(d) == before)) *undone = false;
        } else {
            m_.seq_.edit([&](plugin::NonParamState& st) {
                ymseq::Pattern& p = st.seq.cur();
                f(p.edit(d));
                p.compact();
            });
        }
        grid_.repaint();
    };
    spec.set = [apply, s](int v) { apply([s, v](ymseq::Lane& x) { ymengine::seqSetVol(x, s, v); }); };
    spec.onReset = [apply, s] { apply([s](ymseq::Lane& x) { x.vol[size_t(s)] = 15; }); };
    spec.onTyped = [this] { advance(); };
    m_.desk_.openPopup(makeSliderPopup(std::move(spec), cell, m_.desk_.width(), m_.desk_.height()));
}

int TrackerWindow::fieldTrack() const {
    const int t = cursorTrack();
    if (t < 0 || t >= int(ymseq::kTracks)) return t;
    switch (curPos().field) {
    case TrackerField::InsHi:
    case TrackerField::InsMid:
    case TrackerField::InsLo:
    case TrackerField::Vol:
    case TrackerField::FxLetter:
    case TrackerField::FxHi:
    case TrackerField::FxLo: {
        const int s = cursorRow(), r = repeatOf(t, s);
        return hitTrack(t, r >= 0 ? r : s, nullptr, s);
    }
    default: return t;
    }
}

bool TrackerWindow::unplayedAt(int t, int s, const ymseq::Pattern* side) const {
    if (mergeDigi() || t < 0 || t >= int(ymseq::kTracks) || t >= voices()) return false;  // merged: what plays shows
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    if (ymengine::studioMode(mode)) return false;
    const int ste = m_.steMask();
    const ymengine::TrackRole r = ymengine::trackRole(mode, ste, t);
    const bool voice = r.ym() && !r.digi();  // A, B or C (ym() takes in the Digidrum track)
    if (r.chip < 0 || (!voice && !r.digi())) return false;
    if (voice == m_.extras_.global.digiNoteFirst) return false;  // the element that has the priority plays
    const ymseq::Pattern& p = side ? *side : proj().cur();
    // Each track at its own line of the screen's line s: the line of its loop it plays there.
    const auto own = [&](int y) {
        const int rep = side ? -1 : repeatOf(y, s);
        return rep >= 0 ? rep : s;
    };
    // (a track off plays nothing: the other one plays, as in the engine)
    const auto noteAt = [&](int y, bool drum) {
        const int ys = own(y);
        return m_.iv(y, plugin::Track::On) != 0 && ys < laneLength(y, side) &&
               ymseq::trackerNoteAt(p.lane(y), ys, laneLength(y, side), drum) == ymseq::TrackerNote::Note;
    };
    const int d = r.digi() ? t : ymengine::chipTrack(mode, ste, r.chip, 3);
    if (d < 0 || d >= voices() || !noteAt(d, true)) return false;
    const int ch = digiHitChannel(d, p.lane(d), own(d), &p);
    if (voice) return ch == r.slot && noteAt(t, false);
    const int h = ymengine::chipTrack(mode, ste, r.chip, ch);
    return h >= 0 && h < voices() && noteAt(h, false);
}

bool TrackerWindow::typeDigiPad(int pad) {
    // The Digidrum track's own line: not the host's loop repeated.
    const int t = cursorTrack(), d = digiOf(t), s = cursorRow();
    if (d < 0 || curPos().field != TrackerField::Note) return false;
    // Beyond the Digidrum track's own length (polymetry) nothing can be written: the key is not ours
    // (B-15: it was swallowed, cursor moved, with nothing written).
    if (s >= laneLength(d, nullptr)) return false;
    const ymseq::EditContext ctx = contextOf(d);
    const int ins = pad > 0 ? m_.writeIns(d) : 0;
    editTracks([d, s, pad, ins, &ctx](ymseq::Pattern& p) {
        ymseq::Lane& l = p.edit(d);
        ymseq::LaneEditor ed(l, ctx);
        if (pad <= 0) {
            ymseq::trackerClearNote(ed, l, s);
            return;
        }
        ymseq::trackerWriteNote(ed, l, s, pad - 1);
        if (ins) l.ins[u(s)] = uint16_t(ins);
    });
    // The hit played, on the Digidrum track (B-8): the focused track is the YM voice that hosts the column,
    // so previewNote would send a very low note to it instead of the pad.
    if (pad > 0 && m_.seq_.audition())
        m_.host_.seqCommand(Host::SeqCommand::Preview, d, (proj().tracks[u(d)].octave + 1) * 12 + pad - 1, 127);
    if (pad > 0) advance();
    else advanceCleared(true);  // the hit cleared: the note under it, or the next value
    return true;
}

// A merged column's head names the Digidrum track too: the column of the chip's Digidrum channel, and every other
// YM voice of the chip that shows hits of the current pattern, played on it by samples with a channel of their own
// (Indus, 26/11/2026 10:26, in Frost Moon, the kick on voice A, "+ Digi" on C only).
// No Digidrum sample loaded, the head names the voice alone (Indus, 04/12/2026 04:58); nor does the column of
// the Digidrum channel while its Digidrum track has no hit in any pattern (Indus, 24/12/2026 03:46-03:47, C1
// of Binary Star read « + Digi » with no Digidrum note).
std::string TrackerWindow::headName(int t) const {
    if (noDigi_) return m_.trackName(t);  // read by refresh() (optimisation review 04/12/2026)
    int d = digiOf(t);
    if (d >= 0 && !digiUsed(d)) d = -1;
    if (d < 0 && (d = digiTrackOf(t)) >= 0) {
        const int slot = int(merge().slot[u(t)]);
        if (slot < 0 || (digiHitSlots(d) & (1 << slot)) == 0) d = -1;
    }
    return d < 0 ? m_.trackName(t) : m_.trackName(t) + " + " + m_.trackName(d);
}

bool TrackerWindow::digiUsed(int d) const {
    if (d < 0 || d >= int(ymseq::kTracks)) return false;
    // Read again once the project changed: the Tracker's heads and the Session's, at each refresh (O1).
    if (usedVersion_ != m_.extrasVersion_) {
        used_.fill(-1);
        usedVersion_ = m_.extrasVersion_;
    }
    if (used_[u(d)] >= 0) return used_[u(d)] != 0;
    const ymseq::Project& p = proj();
    const bool used = std::any_of(p.patterns.begin(), p.patterns.end(), [d](const ymseq::Pattern& pat) {
        return pat.lanes[u(d)] && pat.lanes[u(d)]->hasNotes();
    });
    used_[u(d)] = int8_t(used);
    return used;
}

// The channels the hits of the Digidrum track d play on in the current pattern, as digiHitAt shows them: one bit per
// ST channel. While refreshHeads lays out the heads, each Digidrum track is read once for the three voices of its chip
// (O5).
int TrackerWindow::digiHitSlots(int d) const {
    if (d < 0 || d >= int(ymseq::kTracks)) return 0;
    if (headSlotsOn_ && headSlots_[u(d)] >= 0) return headSlots_[u(d)];
    const ymseq::Lane& l = proj().cur().lane(d);
    const int n = laneLength(d, nullptr);
    int bits = 0;
    for (int s = 0; s < n && bits != 7; ++s)
        if (ymseq::trackerNoteAt(l, s, n, true) == ymseq::TrackerNote::Note) bits |= 1 << digiHitChannel(d, l, s);
    if (headSlotsOn_) headSlots_[u(d)] = int8_t(bits);
    return bits;
}

void TrackerWindow::mirror(Button& mine, Button& seq) {
    mirrors_.push_back({&mine, &seq});
    add(mine);
    // The click goes to the Piano Roll's button, its menu or popup placed under this one.
    mine.onClick = [this, &mine, &seq] {
        m_.seq_.anchorFor_ = &mine;
        if (seq.onClick) seq.onClick();
        m_.seq_.anchorFor_ = nullptr;
        refreshBar();
    };
    mine.onContext = [this, &mine, &seq](gemui::Point at) {
        m_.seq_.anchorFor_ = &mine;
        if (seq.onContext) seq.onContext(at);
        m_.seq_.anchorFor_ = nullptr;
    };
}

// Creates the widgets: the Tracker's own (Edit, Expand, Octave, Step, effect columns, Select, track heads) and the
// copies of the Piano Roll's controls (mirror), each with its prototype id for MIDI learn and the tests.
void TrackerWindow::build() {
    setTitle("TRACKER");
    SeqWindow& q = m_.seq_;
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
             {&play_, "trkPlay"}, {&pause_, "trkPause"}, {&rec_, "trkRec"}, {&loop_, "trkLoop"}, {&metro_, "trkMetro"}, {&launch_, "trkLaunch"},
             {&edit_, "trkEdit"}, {&euclid_, "trkEuclid"}, {&follow_, "trkFollow"}, {&plen_, "trkLen"},
             {&song_, "trkSong"},
             {&toPiano_, "trkToPiano"}, {&capture_, "trkCapture"}, {&keysBtn_, "trkKeys"}, {&toolbarBtn_, "trkToolbar"}, {&orderBtn_, "trkOrder"}, {&fontBtn_, "trkFont"}, {&audBtn_, "trkAudition"}, {&steps_, "trkSteps"},
             {&stepsv_, "trkStepsVal"}, {&bpm_, "trkBpm"}, {&tap_, "trkTap"}, {&gate_, "trkGate"},
             {&swing_, "trkSwing"}, {&trackSel_, "trkTrack"}, {&rowMute_, "trkRowMute"}, {&rowSolo_, "trkRowSolo"},
             {&insOpen_, "trkInsOpen"}, {&insNum_, "trkInsNum"}, {&scaleRoot_, "trkScaleRoot"},
             {&scaleSel_, "trkScale"}, {&scaleSnap_, "trkSnap"}, {&sig_, "trkSig"}, {&reso_, "trkReso"},
             {&fig_, "trkNote"}, {&chord_, "trkChord"}, {&poly_, "trkVoicing"}, {&oct_, "trkOct"},
             {&step_, "trkStep"}, {&fx_, "trkFx"}, {&unfold_, "trkExpand"}, {&clear_, "trkClear"}, {&rotL_, "trkRotL"}, {&rotR_, "trkRotR"}, {&trDn_, "trkTrDn"},
             {&trUp_, "trkTrUp"}, {&trOctDn_, "trkTrOctDn"}, {&trOctUp_, "trkTrOctUp"}, {&vbar_, "trkRows"}, {&hbar_, "trkTracks"},
             {&bankPrev_, "trkBankPrev"}, {&bankNext_, "trkBankNext"}, {&banks_[1], "trkBankB"}})
        w->setId(id);
    // Row 1: Edit and the Tracker's own settings; Euclid, the rotation and the transposition of the Piano Roll;
    // Follow, Len and Song.
    for (auto [mine, seq] : std::initializer_list<std::pair<Button*, Button*>>{
             {&clear_, &q.clear_}, {&euclid_, &q.euclid_}, {&rotL_, &q.rotL_}, {&rotR_, &q.rotR_}, {&trDn_, &q.trDn_}, {&trUp_, &q.trUp_},
             {&trOctDn_, &q.trOctDn_}, {&trOctUp_, &q.trOctUp_}})
        mirror(*mine, *seq);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&edit_, &follow_, &plen_, &song_,
                                                                   &labFx_, &fx_, &unfold_, &labSteps_,
                                                                   &steps_, &stepsv_, &labScale_, &labSig_, &labReso_,
                                                                   &labNote_, &labChord_, &labPoly_, &sep_, &tbarSep_, &sepTop_, &joint_, &labTrack_,
                                                                   &labBank_, &labPattern_, &keysBtn_, &toPiano_, &toolbar_, &toolbarBtn_, &orderBtn_,
                                                                   &labFont_, &fontBtn_, &capture_, &labAud_, &audBtn_})
        add(*w);
    audBtn_.setPopup(true);
    audBtn_.setTip("Audition: what the cursor plays when it moves onto a line, stopped. Off; Track: the note of its "
                   "track, with its instrument and VOL; Row: the notes of every track on the line");
    labAud_.setTip(audBtn_.tip());
    audBtn_.onClick = [this] { auditionMenu(); };
    fontBtn_.setPopup(true);
    fontBtn_.setTip("Font of the lines: Normal (8x16) or Small (8x8), as Settings > Tracker font");
    fontBtn_.onClick = [this] { fontMenu(); };
    toolbarBtn_.setTip("Toolbar: a row of buttons for the actions of the note columns' menu");
    toolbarBtn_.onClick = [this] {  // shows or hides the toolbar
        m_.host_.setPreference("trackerToolbar", toolbarShown() ? "0" : "1");
        layout();
        refresh();
    };
    // Order: the column at the left, the Song's order list or the Session's grid, as Settings > Tracker order
    // list; not « Song », the name of the button that opens the Song window.
    orderBtn_.setTip("Order: the column at the left of the lines, the Song's entries or the Session's scenes (its title "
                     "picks which)");
    orderBtn_.onClick = [this] {
        m_.host_.setPreference("trackerOrder", m_.host_.preference("trackerOrder", "1") == "1" ? "0" : "1");
        layout();
        refresh();
    };
    buildToolbar();
    keysBtn_.setTip("Keys: the keyboard, or the pads of a percussion track, under the window");
    keys_.addTo(*this);
    keys_.wire();
    // The switches as check boxes after their names (Indus, 22/11/2026 15:20 and 15:26); a click on a name
    // as on its box. Snap and Launch are copies of the Piano Roll's (mirror).
    for (auto [l, b] : std::initializer_list<std::pair<SwitchLabel*, Button*>>{
             {&labKeys_, &keysBtn_}, {&labSnap_, &scaleSnap_}, {&labUnfold_, &unfold_}, {&labLaunch_, &launch_},
             {&labToolbar_, &toolbarBtn_}, {&labOrder_, &orderBtn_}, {&labEdit_, &edit_}}) {
        add(*l);
        b->setCheckLook(true);
        l->bind(*b);
    }
    keysBtn_.onClick = [this] {  // shows or hides the keyboard or pads under the grid
        m_.host_.setPreference("trackerKeys", keysShown() ? "0" : "1");
        refresh();
    };
    edit_.setTip("Edit (Enter): the notes played on the keys and on MIDI are written at the cursor. INS, VOL, the effects and the rows are typed without it");
    follow_.setTip("Centered: the cursor stays in the middle and the lines scroll under it\n"
                   "Paged: the lines follow playback a page at a time\n"
                   "No follow: the lines stay put");
    follow_.setPopup(true);  // a menu: Centered, Paged or No follow
    plen_.setTip("Polymetry: the tracks' own lengths, step divisions, phases and restarts");
    song_.setTip("Open the Song window and chain patterns");
    toPiano_.setTip("Open the Piano Roll on this pattern");
    capture_.setTip("Capture host: while the sequencer plays, the notes the host sends are written into the pattern, "
                    "without arming Rec");
    capture_.onClick = [this] { m_.setHostCapture(!m_.hostCapture()); };
    oct_.setMinChars(1);
    oct_.setMask("9");
    oct_.setTip("Octave of the notes typed: bottom row of the piano keys, the row above one octave higher (keypad / "
                "and *)");
    step_.setMinChars(2);
    step_.setMask("99");
    step_.setTip("Edit step: lines moved down after a value is typed, 0 to 16 (keypad - and +)");
    fx_.setPopup(true);
    fx_.setTip("Effect columns of the focused track (1 to 8)");
    unfold_.setTip("Expand: on every track, the Piano Roll rows, chord voices and effects that hold a value shown as columns, with an empty effect column to type the next");
    unfold_.onClick = [this] {  // Expand: every track shows the rows and voices that hold a value
        m_.host_.setPreference("trackerExpand", unfoldAll() ? "0" : "1");
        refresh();
    };
    // Row 2: the number of steps of the pattern.
    steps_.setRange(1, ymseq::kSteps, 1);
    steps_.setTip(q.steps_.tip());
    stepsv_.setMask("999");
    stepsv_.setMinChars(3);
    // Row 3: tempo, gate (its All button) and swing, as the Piano Roll's (their values and states copied).
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labBpm_, &bpm_, &bpmv_, &labGate_, &gate_, &gatev_,
                                                                   &gatePct_, &labSwing_, &swing_, &swingv_,
                                                                   &swingPct_})
        add(*w);
    mirror(gateAll_, q.gateAll_);
    mirror(tap_, q.tap_);  // Tap tempo
    static const std::array<const gemui::Bitmap*, 3> clipIcons = {&icons::kClipCopy.bitmap(), &icons::kClipCut.bitmap(),
                                                                  &icons::kClipPaste.bitmap()};
    static constexpr std::array<const char*, 3> kClipIds = {"trkCopy", "trkCut", "trkPaste"};
    static constexpr std::array<const char*, 3> kClipTips = {"Copy the step under the cursor, or the block (Ctrl+C)",
                                                             "Cut the step under the cursor, or the block (Ctrl+X)",
                                                             "Paste at the cursor (Ctrl+V); Alt+V: only into what is empty"};
    select_.setIcon(&icons::kToolSelect.bitmap());
    select_.setPadding(5, 8);
    select_.setMinWidth(30);
    select_.setTip("Select: drag over the lines to select a block (off: a click only moves the cursor); double click: the "
                   "whole track");
    select_.setId("trkSelect");
    add(select_);
    select_.onClick = [this] {
        m_.host_.setPreference("trackerSelect", selectTool() ? "0" : "1");
        refreshBar();
    };
    select_.onDoubleClick = [this] {  // its two clicks switched the tool off and on again: the whole track
        selectAll();
        refreshBar();
    };
    for (size_t i = 0; i < clips_.size(); ++i) {
        clips_[i].setIcon(clipIcons[i]);
        clips_[i].setPadding(5, 8);  // .tools .btn
        clips_[i].setMinWidth(30);
        clips_[i].setTip(kClipTips[i]);
        clips_[i].setId(kClipIds[i]);
        add(clips_[i]);
    }
    gateAll_.setPx(11);
    gateAll_.setPadding(1, 4);  // a little thicker
    gateAll_.setMinWidth(22);
    tap_.setMinWidth(38);  // in the transport row, right of the metronome
    for (auto [mine, seq] : std::initializer_list<std::pair<gemui::Slider*, gemui::Slider*>>{
             {&bpm_, &q.bpm_}, {&gate_, &q.gate_}, {&swing_, &q.swing_}}) {
        mine->setRange(seq->min(), seq->max(), seq == &q.bpm_ ? 0.01 : 1);
        mine->setTip(seq->tip());
    }
    bpmv_.setMask("999.99");
    bpmv_.setMinChars(6);
    gatev_.setMask("99");
    gatev_.setMinChars(2);
    swingv_.setMask("99");
    swingv_.setMinChars(2);
    // Row 3: scale, signature, resolution, note, chord, voicing.
    for (auto [mine, seq] : std::initializer_list<std::pair<Button*, Button*>>{
             {&scaleRoot_, &q.scaleRoot_}, {&scaleSel_, &q.scaleSel_}, {&scaleSnap_, &q.scaleSnap_}, {&sig_, &q.sig_},
             {&reso_, &q.reso_}, {&fig_, &q.fig_}, {&chord_, &q.chord_}, {&poly_, &q.poly_}})
        mirror(*mine, *seq);
    for (Button* b : {&scaleRoot_, &scaleSel_, &sig_, &reso_, &fig_, &chord_, &poly_}) b->setPopup(true);
    fig_.setPadding(2, 6);  // the 16 px figure in the height of a 14 px text
    // The transport under the grid, as in the Piano Roll: Play, Rec, Loop, the Song arrows, the metronome, the
    // track, its instrument, the banks and the patterns.
    for (auto [mine, seq] : std::initializer_list<std::pair<Button*, Button*>>{
             {&play_, &q.play_}, {&pause_, &q.pause_}, {&rec_, &q.rec_}, {&loop_, &q.loop_}, {&start_, &q.start_},
             {&prev_, &q.prev_}, {&next_, &q.next_}, {&metro_, &q.metro_}, {&launch_, &q.launch_},
             {&insOpen_, &q.insOpen_}}) {
        if (mine == &rec_) rec_.setIconColor(gemui::colors::kRecord);  // red in the Color look
        mirror(*mine, *seq);
        if (seq->icon()) {
            mine->setIcon(seq->icon());
            mine->setPadding(7, 14);  // .tbar.big .btn, #seqMetro
            mine->setMinWidth(46);
        }
    }
    add(trackSel_);
    trackSel_.setRaw(true);
    trackSel_.setMinWidth(40);
    trackSel_.setPopup(true);  // a GEM pop-up button, as the Piano Roll's
    trackSel_.setTip(q.trackSel_.tip());
    for (gemui::Button* b : {&rowMute_, &rowSolo_}) {  // the Piano Roll's
        add(*b);
        b->setPx(16);
        b->setPadding(0, 0);
        b->setMinWidth(18);
    }
    rowMute_.setTip(q.mute_.tip());
    rowSolo_.setTip(q.solo_.tip());
    add(insNum_);
    insNum_.setPopup(true);  // a pop-up button: the menu of the instruments
    insNum_.setTip(q.insNum_.tip());
    // The banks, their arrows (32 banks, 4 at a time) and the patterns: the Piano Roll's own, mirrored
    // (Indus, 12/11/2026 04:13, the same toolbar at the bottom as the Piano Roll).
    for (int i = 0; i < 4; ++i) {
        Button& b = banks_[u(i)];
        mirror(b, q.banks_[u(i)]);
        b.setPx(15);
        b.setPadding(6, 5);
        b.setMinWidth(20);
    }
    for (auto [mine, seq] : std::initializer_list<std::pair<Button*, Button*>>{{&bankPrev_, &q.bankPrev_},
                                                                               {&bankNext_, &q.bankNext_}}) {
        mirror(*mine, *seq);
        mine->setPx(15);
        mine->setPadding(6, 2);
        mine->setMinWidth(12);
    }
    for (int i = 0; i < 8; ++i) {
        Button& b = pats_[u(i)];
        mirror(b, q.pats_[u(i)]);
        smallButton(b);
    }
    add(grid_);
    add(order_);
    for (size_t i = 0; i < heads_.size(); ++i) {
        heads_[i].setPx(16);
        heads_[i].setStyle(Button::Style::Tab);
        heads_[i].setRaw(true);
        add(heads_[i]);
        // M and S (Indus, 12/11/2026 18:24-18:27): the Mute and Solo of the mixer.
        for (Button* b : {&mutes_[i], &solos_[i]}) {
            b->setPx(16);
            b->setPadding(0, 0);
            add(*b);
        }
        mutes_[i].setText("M");
        solos_[i].setText("S");
        mutes_[i].setTip("Mute the track, as in the Mixer (F9)");
        solos_[i].setTip("Solo the track, as in the Mixer (F10)");
        heads_[i].setId("trkHead" + std::to_string(i));
        mutes_[i].setId("trkMute" + std::to_string(i));
        solos_[i].setId("trkSolo" + std::to_string(i));
    }
    for (Button* b : {&headPrev_, &headNext_}) {
        b->setPx(16);
        b->setPadding(0, 0);
        add(*b);
    }
    headPrev_.setId("trkHeadPrev");
    headNext_.setId("trkHeadNext");
    headPrev_.setTip("Show the previous track. Right click: 8 tracks; double click: choose the first track shown");
    headNext_.setTip("Show the next track. Right click: 8 tracks; double click: choose the first track shown");
    hbar_.setHorizontal(true);
    // Against the window's bottom edge: no rule of its own.
    add(vbar_);
    add(hbar_);
    // Octave and Step in the status line, at its right end (Indus, 12/11/2026 11:13): over the grid.
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labOct_, &octDown_, &oct_, &octUp_, &labStep_,
                                                                   &stepDown_, &step_, &stepUp_})
        add(*w);
    // - and + beside Octave and Step.
    octDown_.setTip("Octave of the notes typed: one lower (keypad /)");
    octUp_.setTip("Octave of the notes typed: one higher (keypad *)");
    stepDown_.setTip("Edit step: one less (keypad -)");
    stepUp_.setTip("Edit step: one more (keypad +)");
    for (auto [b, id] : std::initializer_list<std::pair<Button*, const char*>>{
             {&octDown_, "trkOctDown"}, {&octUp_, "trkOctUp"}, {&stepDown_, "trkStepDown"}, {&stepUp_, "trkStepUp"}}) {
        b->setId(id);
        b->setPx(16);
    }
}

// Connects the controls; the copies of the Piano Roll's buttons act through it (mirror), the Tracker's own write the
// preferences or the project's track columns.
void TrackerWindow::wire() {
    onClose = [this] { m_.syncWindowButtons(); };
    edit_.onClick = [this] {
        ses().stepRec = !ses().stepRec;
        m_.seq_.refresh();
        refreshBar();
    };
    // Follow (Indus, 13/11/2026 11:02): a menu, fixed cursor, moving cursor or no follow.
    follow_.onClick = [this] {
        const auto pick = [this](bool on, const char* mode) {
            return [this, on, mode] {
                ses().trackerFollow = on;
                if (mode) m_.host_.setPreference("trackerCursor", mode);
                refreshScroll();
                ensureVisible();
                refreshBar();
                grid_.repaint();
            };
        };
        std::vector<gemui::MenuItem> items(3);
        items[0].label = "Centered";
        items[0].pick = pick(true, "fixed");
        items[1].label = "Paged";
        items[1].pick = pick(true, "moving");
        items[2].label = "No follow";
        items[2].pick = pick(false, nullptr);
        // Centered: the cursor with the line played, or on its own line (Indus, 27/11/2026 18:38).
        items.push_back(gemui::MenuItem::separatorItem());
        const bool stay = cursorStays();
        for (const bool k : {false, true}) {
            gemui::MenuItem m;
            m.label = k ? "Cursor stays on its line" : "Cursor moves with the play line";
            m.checkable = true;
            m.marked = stay == k;
            m.disabled = !fixedCursor() || !ses().trackerFollow;
            m.why = "Centered only";
            m.pick = [this, k] {
                m_.host_.setPreference("trackerCursorStay", k ? "1" : "0");
                grid_.repaint();
            };
            items.push_back(std::move(m));
        }
        const int now = !ses().trackerFollow ? 2 : fixedCursor() ? 0 : 1;
        for (int i = 0; i < 3; ++i) {
            items[size_t(i)].checkable = true;
            items[size_t(i)].marked = i == now;
        }
        m_.popup(follow_, std::move(items), -1);
    };
    plen_.onClick = [this] { m_.poly_.show(); };  // the Polymetry window
    song_.onClick = [this] { m_.openSong(); };
    // The Piano Roll on the same pattern (Indus, 22/11/2026 16:10): opened or brought to the front, as Song.
    toPiano_.onClick = [this] {
        m_.seq_.show();
        m_.syncWindowButtons();
    };
    trackSel_.onClick = [this] { m_.popup(trackSel_, m_.trackItems(), m_.cur_); };
    // M and S of the cursor's track: the Mixer's press, its Ctrl and Alt.
    const auto press = [this](bool solo, gemui::Modifiers mods) {
        m_.mixer().pressMs(cursorTrack(), solo ? plugin::Track::Solo : plugin::Track::Mute, mods);
        m_.mixer().sweeping_ = false;
        refreshHeads();
        refreshBar(false);
    };
    rowMute_.onPress = [press](gemui::Modifiers mods) { press(false, mods); };
    rowSolo_.onPress = [press](gemui::Modifiers mods) { press(true, mods); };
    rowMute_.onClick = [press] { press(false, {}); };
    rowSolo_.onClick = [press] { press(true, {}); };
    // The instruments greyed by the family of the cursor's column, or of the Digidrum track merged into it on one of
    // its hits (Indus, 25/11/2026 09:12, item 11).
    insNum_.onClick = [this] { m_.instrumentMenu(insNum_, instrumentTrack()); };
    steps_.onGestureStart = [this] { m_.dragging_ = &steps_; };
    steps_.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        refresh();
    };
    steps_.onChange = [this](double v) {
        const int n = int(v);
        m_.seq_.edit([n](plugin::NonParamState& s) { s.seq.setSteps(n); });
    };
    stepsv_.onCommit = [this](const std::string& t) {
        const int n = std::atoi(t.c_str());
        if (n < 1 || n > ymseq::kSteps) return false;
        m_.seq_.edit([n](plugin::NonParamState& s) { s.seq.setSteps(n); });
        return true;
    };
    for (auto [mine, seq] : std::initializer_list<std::pair<gemui::Slider*, gemui::Slider*>>{
             {&bpm_, &m_.seq_.bpm_}, {&gate_, &m_.seq_.gate_}, {&swing_, &m_.seq_.swing_}})
        m_.bindSlider(*mine, [seq](double v) {
            if (seq->onChange) seq->onChange(v);
        });
    bpm_.arrowTo = [this](double v, int dir) { return m_.seq_.tempoArrow(v, dir); };
    for (auto [mine, seq] : std::initializer_list<std::pair<gemui::ValueField*, gemui::ValueField*>>{
             {&bpmv_, &m_.seq_.bpmv_}, {&gatev_, &m_.seq_.gatev_}, {&swingv_, &m_.seq_.swingv_}})
        mine->onCommit = [seq](const std::string& t) { return seq->onCommit && seq->onCommit(t); };
    clips_[0].onClick = [this] {
        copyBlock(false);
        refreshBar();
    };
    clips_[1].onClick = [this] {
        copyBlock(true);
        refresh();
    };
    clips_[2].onClick = [this] {
        pasteBlock();
        refresh();
    };
    for (int i = 0; i < 8; ++i) {
        pats_[u(i)].onContext = [this, i](gemui::Point at) {
            m_.seq_.anchorFor_ = &pats_[u(i)];
            if (m_.seq_.pats_[u(i)].onContext) m_.seq_.pats_[u(i)].onContext(at);
            m_.seq_.anchorFor_ = nullptr;
        };
    }
    octDown_.onClick = [this] { setOctave(octave() - 1); };
    octUp_.onClick = [this] { setOctave(octave() + 1); };
    stepDown_.onClick = [this] { setEditStep(editStep() - 1); };
    stepUp_.onClick = [this] { setEditStep(editStep() + 1); };
    oct_.onCommit = [this](const std::string& v) {
        if (v.empty()) return false;
        setOctave(std::atoi(v.c_str()));
        return true;
    };
    step_.onCommit = [this](const std::string& v) {
        if (v.empty()) return false;
        setEditStep(std::atoi(v.c_str()));
        return true;
    };
    fx_.onClick = [this] {
        const int t = cursorTrack();
        std::vector<MenuItem> items;
        for (int n = 1; n <= ymseq::kTrackerFxMax; ++n) {
            MenuItem m;
            m.label = std::to_string(n);
            m.raw = true;
            m.pick = [this, t, n] { setFxColumns(t, n); };
            items.push_back(std::move(m));
        }
        m_.popup(fx_, std::move(items), ownFxColumns(t) - 1);
    };
    for (size_t i = 0; i < heads_.size(); ++i) {
        heads_[i].onClick = [this, i] { m_.focusTrack(headTrack_[i]); };
        mutes_[i].onClick = [this, i] { toggleMix(headTrack_[i], false); };
        solos_[i].onClick = [this, i] { toggleMix(headTrack_[i], true); };
        heads_[i].onContext = [this, i](gemui::Point) { headMenu(headTrack_[i]); };
        heads_[i].onDoubleClick = [this, i] { toggleCollapse(headTrack_[i], heads_[i].doubleClickMods().ctrl); };
    }
    vbar_.onChange = [this](double v) {
        const auto [lo, hi] = firstRange();
        firstRow_ = std::clamp(hi - int(v), lo, hi);
        // Fixed cursor: the cursor follows the middle line.
        if (fixedCursor()) {
            ses().trackerRow = std::clamp(firstRow_ + (grid_.rows() - 1) / 2, 0, std::max(0, steps() - 1));
            refreshInsNum();  // T-1.3
        }
        grid_.repaint();
    };
    headPrev_.onClick = [this] { scrollTracks(-1); };
    headNext_.onClick = [this] { scrollTracks(1); };
    headPrev_.onContext = [this](gemui::Point) { scrollTracks(-8); };
    headNext_.onContext = [this](gemui::Point) { scrollTracks(8); };
    headPrev_.onDoubleClick = [this] { firstTrackMenu(); };
    headNext_.onDoubleClick = [this] { firstTrackMenu(); };
    // The bar counts the columns, not the tracks (B-2): a merged Digidrum track is no position of its own.
    hbar_.onChange = [this](double v) {
        const std::vector<int>& cols = trackColumns();
        if (cols.empty()) return;
        ses().trackerFirst = cols[size_t(std::clamp(int(v), 0, int(cols.size()) - 1))];
        refreshHeads();
        grid_.repaint();
    };
}

// The tracks shown moved by d: the first one between the first track and the last whose page still fills.
// Counted among the columns (B-2): with a Digidrum track merged, the tracks are more than the columns, and
// the first track could go past the last column, which left the grid without any.
void TrackerWindow::scrollTracks(int d) {
    const std::vector<int>& cols = trackColumns();
    if (cols.empty()) return;
    const int n = std::max(1, int(shownTracks().size()));
    const int maxPos = std::max(0, int(cols.size()) - n);
    const int pos = int(columnPos(cols, std::clamp(ses().trackerFirst, 0, voices() - 1)));
    ses().trackerFirst = cols[size_t(std::clamp(pos + d, 0, std::max(pos, maxPos)))];
    refreshHeads();
    refreshScroll();
    grid_.repaint();
}

// The tracks in a list: the one picked becomes the first shown, the current one checked. The tracks that
// have a column only (B-2): a merged Digidrum track has none, and picking it left the grid empty.
void TrackerWindow::firstTrackMenu() {
    std::vector<MenuItem> items;
    const std::vector<int>& cols = trackColumns();
    for (const int t : cols) {
        MenuItem it;
        std::string name = headName(t);
        // The track's number before its name, in the studio modes only: in Authentic 3ch and Multi-PSG the voice's
        // name says it, « A • A5 » (Indus, 04/12/2026 05:00).
        if (!m_.mode3() && name != std::to_string(t + 1)) name = std::to_string(t + 1) + " " + name;
        it.label = name;
        it.raw = true;
        it.pick = [this, t] {
            ses().trackerFirst = t;
            refreshHeads();
            refreshScroll();
            grid_.repaint();
        };
        items.push_back(std::move(it));
    }
    m_.popup(headPrev_.visible() ? headPrev_ : headNext_, std::move(items),
             int(columnPos(cols, std::clamp(ses().trackerFirst, 0, voices() - 1))), true);
}

void TrackerWindow::headMenu(int t) {
    std::vector<MenuItem> items;
    // Rename: the prompt of the main window's track tabs, same name everywhere.
    MenuItem rn;
    rn.label = "Rename...";
    if (m_.mode3()) {
        rn.disabled = true;
        rn.why = "In the 3-channel modes each track is a voice of the chip and keeps its name (A1, B1, C1, Digi, DMA)";
    } else rn.pick = [this, t] { m_.renameTrack(t); };
    items.push_back(std::move(rn));
    items.push_back(MenuItem::separatorItem());
    MenuItem on;
    on.label = "Track on";
    on.checkable = true;
    on.marked = m_.iv(t, plugin::Track::On) != 0;
    on.pick = [this, t] { m_.set(plugin::paramIndex(t, plugin::Track::On), m_.iv(t, plugin::Track::On) ? 0.0f : 1.0f); };
    items.push_back(std::move(on));
    // the track's colour, in the colour look only
    if (gemui::falconLook()) items.push_back(m_.trackColorItem(t));
    // Merge Digi: a setting of the project, for every chip.
    MenuItem merge;
    merge.label = "Merge Digi";
    merge.checkable = true;
    merge.marked = proj().trackerMergeDigi;
    merge.tip = "The Digidrum track shown in the column of the YM voice that plays it (keypad 1-8: a hit, 0: none)";
    if (!m_.mode3()) {
        merge.disabled = true;
        merge.why = "Authentic 3ch and Multi-PSG only: in 16 to 64 channels the Digidrum is a track of its own";
    } else merge.pick = [this] { setMergeDigi(!proj().trackerMergeDigi); };
    items.push_back(std::move(merge));
    // Audition, here too since it left the Settings: the toolbar shows it only while shown.
    {
        MenuItem aud;
        aud.label = "Audition";
        aud.tip = audBtn_.tip();
        aud.sub = auditionItems();
        items.push_back(std::move(aud));
    }
    items.push_back(MenuItem::separatorItem());  // the track's Step volume
    for (MenuItem& m : m_.stepVolItems(t)) items.push_back(std::move(m));
    items.push_back(MenuItem::separatorItem());
    MenuItem cols;
    cols.label = "Effect columns";
    for (int n = 1; n <= ymseq::kTrackerFxMax; ++n) {
        MenuItem m;
        m.label = std::to_string(n);
        m.raw = true;
        m.pick = [this, t, n] { setFxColumns(t, n); };
        cols.sub.push_back(std::move(m));
    }
    cols.subMarks = true;
    cols.subCur = ownFxColumns(t) - 1;
    items.push_back(std::move(cols));
    // Chord voice columns: polyphonic tracks only.
    MenuItem vc;
    vc.label = "Chord voice columns";
    for (int n = 0; n <= ymseq::kExtraVoices; ++n) {
        MenuItem m;
        m.label = std::to_string(n);
        m.raw = true;
        m.pick = [this, t, n] { setVoiceColumns(t, n); };
        vc.sub.push_back(std::move(m));
    }
    vc.subMarks = true;
    vc.subCur = voiceColumns(t);
    if (!chordColumns(t)) {
        vc.disabled = true;
        vc.why = drum(t) ? "Not used by percussion tracks" : "Polyphonic tracks only: chords go to the next tracks";
    }
    items.push_back(std::move(vc));
    // The Piano Roll rows as columns: one entry each, then all of them folded or unfolded.
    MenuItem rc;
    rc.label = "Piano Roll rows";
    const int mask = rowMask(t), all = (1 << ymseq::kTrackerRows) - 1;
    for (int k = 0; k < ymseq::kTrackerRows; ++k) {
        const auto r = ymseq::TrackerRow(k);
        if (!ymseq::trackerRowOn(r, drum(t))) continue;
        MenuItem m;
        // "<abbreviation> - <name>" (Indus, 15/11/2026 22:07): the name translated, the abbreviation as it is.
        m.label = std::string(ymseq::trackerRowName(r)) + " - " + gemui::uiString(laneLongName(seqLaneOf(r)));
        m.raw = true;
        m.checkable = true;
        m.marked = (mask >> k & 1) != 0;
        m.pick = [this, t, k] { setRowColumns(t, rowMask(t) ^ (1 << k)); };
        rc.sub.push_back(std::move(m));
    }
    rc.sub.push_back(MenuItem::separatorItem());
    MenuItem unfold;
    unfold.label = "Unfold all";
    unfold.pick = [this, t, all] { setRowColumns(t, all); };
    rc.sub.push_back(std::move(unfold));
    MenuItem fold;
    fold.label = "Fold all";
    fold.disabled = mask == 0;
    fold.pick = [this, t] { setRowColumns(t, 0); };
    rc.sub.push_back(std::move(fold));
    items.push_back(std::move(rc));
    for (size_t i = 0; i < heads_.size(); ++i)
        if (headTrack_[i] == t && heads_[i].visible()) {
            gemui::MenuList::open(m_.desk_, std::move(items), -1, heads_[i].box(), false);
            return;
        }
}

// The Tracker's place and cursor step go to the Piano Roll, which opens; the Tracker closes.
void TrackerWindow::toSequencer() {
    SeqWindow& q = m_.seq_;
    ses().curStep = cursorRow();
    const gemui::Rect r = bounds(), b = q.bounds();
    q.place({double(r.x), double(r.y), double(b.w), double(b.h)});
    close();
    q.show();
    q.ensureVisible();
    q.refresh();
}

void TrackerWindow::fromSequencer() {
    SeqWindow& q = m_.seq_;
    ses().trackerRow = std::clamp(ses().curStep, 0, std::max(0, steps() - 1));
    const gemui::Rect r = q.bounds(), b = bounds();
    place({double(r.x), double(r.y), double(b.w), double(b.h)});
    q.close();
    show();
}

void TrackerWindow::show() {
    open();
    refresh();
    m_.syncWindowButtons();
}

bool TrackerWindow::selectTool() const { return m_.host_.preference("trackerSelect", "1") == "1"; }
bool TrackerWindow::keysShown() const { return m_.host_.prefOn("trackerKeys", false); }
bool TrackerWindow::toolbarShown() const { return m_.host_.prefOn("trackerToolbar", false); }

void TrackerWindow::hostChanged() {
    if (visible()) grid_.repaint();
}

int TrackerGrid::hostH() const { return w_.m_.hostSeen_ ? kLabelsH : 0; }

void TrackerWindow::layout() {
    // The keyboard or pads: the window taller by them, its bottom kept on the desktop.
    const int keysH = keysHeight();
    // The size asked, within the desktop: the window moved up or left first, then made smaller, never under
    // kW × kMinH; on a desktop shorter than that (the full screen at 150 %, with Keys: Indus, 22/11/2026 18:47),
    // as tall as the desktop, with fewer lines, its keyboard, bottom bar, size box and frame whole.
    const gemui::Desktop& d = m_.desktop();
    const int w = std::max(int(kW), std::min(userW_, d.width()));
    const int h = std::min(std::max(kMinH + keysH, userH_ + keysH), d.height() - d.workTop());
    if (bounds().h != h || bounds().w != w) {
        const int top = std::max(d.workTop(), std::min(bounds().y, d.height() - h));
        const int leftX = std::max(0, std::min(bounds().x, d.width() - w));
        setBox({double(leftX), double(top), double(w), double(h)});
        titleBar().setBounds({leftX + kInset, top + kInset, w - 2 * kInset, gemui::TitleBar::kHeight});
    }
    placeSizeBox();
    const gemui::Point o = contentOrigin();
    // The content beside the bars on the right and bottom edges.
    const int W = bounds().w - 2 * kInset - kBarW;
    const int left = o.x + 8, right = o.x + W - 8;
    int x = left, y = o.y + 6;
    auto put = [&](gemui::Widget& w, double width, int h, int rowH, int gap = 8) {
        w.setBounds({x, y + (rowH - h) / 2, int(width), h});
        x += int(width) + gap;
    };
    auto btn = [&](Button& b, int rowH, int gap = 8) { put(b, b.naturalWidth(), b.naturalHeight(), rowH, gap); };
    auto lab = [&](gemui::Label& l, int rowH, int gap = 8) { put(l, l.naturalWidth(), 16, rowH, gap); };
    // Row 1.
    barY_ = y;
    put(select_, 35, 29, 29, 3);
    for (Button& c : clips_) put(c, 35, 29, 29, 3);
    x += 14 - 3;
    lab(labEdit_, 29);
    btn(edit_, 29, 14);
    btn(clear_, 29, 24);
    lab(labFx_, 29);
    put(fx_, fx_.naturalWidth() + 8, fx_.naturalHeight(), 29);
    lab(labUnfold_, 29);
    btn(unfold_, 29);
    // Euclid, < >, -1 +1, Oct- Oct+ between the two, then Follow, Len and Song at the right edge, spaced as in the Step
    // Sequencer (Indus, 11/11/2026 16:46 and 16:48).
    // Follow as wide as the longest of its three modes, so the row does not move when the mode changes.
    for (Button* b : {&euclid_, &rotL_, &rotR_, &trDn_, &trUp_, &trOctDn_, &trOctUp_, &follow_, &plen_, &song_})
        b->setPadCut(0);  // below
    follow_.setMinWidth(0);
    follow_.setMinWidth(std::max({follow_.widthFor("Centered"), follow_.widthFor("Paged"), follow_.widthFor("No follow")}));
    const int leftEnd = x - 8;
    int songGap = 22;  // before Keys
    auto rightW = [&] {
        return int(follow_.naturalWidth() + plen_.naturalWidth() + song_.naturalWidth() + labKeys_.naturalWidth() +
                   keysBtn_.naturalWidth()) + 16 + songGap + 8;
    };
    int fW = rightW();
    Button* tools[] = {&euclid_, &rotL_, &rotR_, &trDn_, &trUp_, &trOctDn_, &trOctUp_};
    int gaps[] = {22, 8, 22, 8, 22, 8, 0};  // after each: 8, or 8 + 14 between the groups
    int tW = 0;
    for (size_t i = 0; i < std::size(tools); ++i) tW += int(tools[i]->naturalWidth()) + gaps[i];
    int fX = right - fW;
    // Expand after Effects: the groups closer when the row is short of room.
    if (leftEnd + 8 + tW > fX - 8)
        for (int& g : gaps)
            if (g == 22) {
                g = 12;
                tW -= 10;
            }
    // Still short (the longer Follow modes in German or Portuguese): the groups 6 px apart, the buttons 3.
    if (leftEnd + 8 + tW > fX - 8)
        for (int& g : gaps)
            if (g > 0) {
                const int to = g == 12 ? 6 : 3;
                tW -= g - to;
                g = to;
            }
    // Still short (Keys a name and a box): Keys 8 px after Song, then Follow as wide as its mode.
    if (leftEnd + 8 + tW > fX - 8) {
        songGap = 8;
        fX = right - (fW = rightW());
    }
    if (leftEnd + 8 + tW > fX - 8) {
        follow_.setMinWidth(0);
        fX = right - (fW = rightW());
    }
    // Still short (the names in the 8×16 font at 16 px in French or German): the buttons' padding narrowed.
    for (int cut = 1; cut <= 6 && leftEnd + 8 + tW > fX - 8; ++cut) {
        for (Button* b : tools) b->setPadCut(cut);
        for (Button* b : {&follow_, &plen_, &song_}) b->setPadCut(cut);
        tW = 0;
        for (size_t i = 0; i < std::size(tools); ++i) tW += int(tools[i]->naturalWidth()) + gaps[i];
        fX = right - (fW = rightW());
    }
    x = std::max(leftEnd + 8, leftEnd + (fX - leftEnd - tW) / 2);
    for (size_t i = 0; i < std::size(tools); ++i) btn(*tools[i], 29, gaps[i]);
    x = fX;
    btn(follow_, 29);
    btn(plen_, 29);
    btn(song_, 29, songGap);
    lab(labKeys_, 29);
    btn(keysBtn_, 29);  // Keys in place of Sequencer (Indus, 12/11/2026 05:07), a check box after its name
    y += 29 + 8;
    // Row 2: Steps.
    x = left;
    // Piano Roll at its right end, as the Piano Roll's Tracker: the Scale row has no room left with the
    // longest names, row 1 in the longer languages; the Steps slider gives the width.
    const int pw = int(toPiano_.naturalWidth()), ph = toPiano_.naturalHeight(), rh = std::max(16, ph);
    lab(labSteps_, rh);
    const int vw = int(stepsv_.naturalWidth());
    // Font before Piano Roll, as wide for both names; the Steps slider gives the width.
    fontBtn_.setMinWidth(0);
    fontBtn_.setMinWidth(std::max(fontBtn_.widthFor("Normal"), fontBtn_.widthFor("Small")));
    const int fw = int(fontBtn_.naturalWidth()), fh = fontBtn_.naturalHeight(), flw = int(labFont_.naturalWidth());
    // Capture host between Font and Piano Roll, in a plugin.
    capture_.setVisible(!m_.host_.standalone());
    const int cw = capture_.visible() ? int(capture_.naturalWidth()) + 14 : 0;
    const int fx = right - pw - 14 - fw - 8 - flw - cw;
    if (capture_.visible())
        capture_.setBounds({fx + flw + 8 + fw + 14, y + (rh - capture_.naturalHeight()) / 2, cw - 14,
                            capture_.naturalHeight()});
    // Audition: in the toolbar now (Indus, 24/12/2026 03:01), the Steps slider up to Font.
    const int ax = fx;
    steps_.setBounds({x, y + (rh - 16) / 2, ax - 14 - vw - 8 - x, 16});
    stepsv_.setBounds({ax - 14 - vw, y + (rh - 16) / 2, vw, 16});
    labFont_.setBounds({fx, y + (rh - 16) / 2, flw, 16});
    fontBtn_.setBounds({fx + flw + 8, y + (rh - fh) / 2, fw, fh});
    toPiano_.setBounds({right - pw, y + (rh - ph) / 2, pw, ph});
    y += rh + 8;
    // Row 3: BPM, Gate and Swing, the three sliders of the same width, as in the Piano Roll.
    {
        x = left;
        const int lb = std::max(int(labBpm_.naturalWidth()), int(gemui::Font::width("Tempo", labBpm_.px())));
        const int gw = int(gatev_.naturalWidth() + gatePct_.naturalWidth());
        const int sw = int(swingv_.naturalWidth() + swingPct_.naturalWidth());
        const int aw = int(gateAll_.naturalWidth());
        const int fixed = lb + int(bpmv_.naturalWidth()) + 14 + int(labGate_.naturalWidth()) + aw + 8 + gw +
                          int(labSwing_.naturalWidth()) + sw + 8 * 8;
        const int sl = std::max(16, (right - left - fixed) / 3);
        put(labBpm_, lb, 16, 16);
        put(bpm_, sl, 16, 16);
        put(bpmv_, bpmv_.naturalWidth(), 16, 16, 8 + 14);  // Gate 14 px further, as in the Piano Roll
        lab(labGate_, 16);
        put(gateAll_, gateAll_.naturalWidth(), 16, 16);  // the row's 16 px, its margins 1 px
        put(gate_, sl, 16, 16);
        gatev_.setBounds({x, y, int(gatev_.naturalWidth()), 16});
        gatePct_.setBounds({x + int(gatev_.naturalWidth()), y, int(gatePct_.naturalWidth()), 16});
        x += gw + 8;
        lab(labSwing_, 16);
        put(swing_, right - x - sw - 8, 16, 16);
        swingv_.setBounds({x, y, int(swingv_.naturalWidth()), 16});
        swingPct_.setBounds({x + int(swingv_.naturalWidth()), y, int(swingPct_.naturalWidth()), 16});
        y += 16 + 8;
    }
    // Row 3: scale, signature, resolution, note, chord, voicing.
    x = left;
    lab(labScale_, 28);
    btn(scaleRoot_, 28, 6);
    btn(scaleSel_, 28, 6);
    lab(labSnap_, 28);
    btn(scaleSnap_, 28, 22);
    lab(labSig_, 28);
    btn(sig_, 28, 22);
    lab(labReso_, 28);
    btn(reso_, 28, 22);
    lab(labNote_, 28);
    btn(fig_, 28, 22);
    lab(labChord_, 28);
    btn(chord_, 28, 22);
    lab(labPoly_, 28);
    btn(poly_, 28);
    // Toolbar at the right end of the row, the bar under it when shown.
    // Order before it.
    x = right - int(toolbarBtn_.naturalWidth()) - int(labToolbar_.naturalWidth()) - 8 - 22 -
        int(orderBtn_.naturalWidth()) - int(labOrder_.naturalWidth()) - 8;
    lab(labOrder_, 28);
    btn(orderBtn_, 28, 22);
    lab(labToolbar_, 28);
    btn(toolbarBtn_, 28);
    y += 28 + 8;
    toolbar_.setVisible(toolbarShown());
    // Audition at the right of the toolbar, before Merge Digi (Indus, 24/12/2026 03:01), as wide for
    // its three names; hidden with the toolbar.
    audBtn_.setMinWidth(0);
    audBtn_.setMinWidth(std::max({audBtn_.widthFor("Off"), audBtn_.widthFor("Track"), audBtn_.widthFor("Row")}));
    const int aw = int(audBtn_.naturalWidth()), ah = audBtn_.naturalHeight(), alw = int(labAud_.naturalWidth());
    toolbar_.setReserve(alw + 8 + aw);
    labAud_.setVisible(toolbarShown());
    audBtn_.setVisible(toolbarShown());
    if (toolbarShown()) {
        const int ty = y;
        y += int(toolbar_.place(left, y, right - left)) + 8;
        const int axr = int(toolbar_.reserveX());
        labAud_.setBounds({axr, ty + (29 - 16) / 2, alw, 16});
        audBtn_.setBounds({axr + alw + 8, ty + (29 - ah) / 2, aw, ah});
    }
    // A rule between the controls and the grid, as above the transport.
    // As far above the track buttons as they are above the lines (Indus, 11/11/2026 17:31).
    sepTop_.setBounds({o.x, y + 6, W, 2});
    y += 6 + 2 + 2;
    // Transport at the bottom, under a rule (the Piano Roll's).
    const int bottom = bounds().y + bounds().h - kInset - kBarW - keysH;
    if (keys_.place(o.x + 8, bottom, W - 16, keysH > 0, std::max(0, bounds().w - minWidth()))) keys_.sync();
    // The Piano Roll's toolbar, laid out by the same code (Indus, 13/11/2026 05:16, « STRICTEMENT
    // identique »): the same place, widths and gaps in both windows.
    constexpr int tH = 38;
    const int tY = bottom - 8 - tH;
    sep_.setBounds({o.x, tY - 10, W, 2});
    {
        const bool nav = m_.extras_.global.songMode && !proj().song.empty();
        double trackW = 0;
        for (int i = 0; i < ymseq::kTracks; ++i) trackW = std::max(trackW, trackSel_.widthFor(m_.trackName(i)));
        placeTransportRow(transportRow(), left, tY, W - 16, nav, trackW, m_.trackName(cursorTrack()));
    }
    // The grid between them.
    headY_ = y;
    gridBottom_ = tY - 18;
    // The order list at the left, with a Song.
    orderOn_ = orderShown();
    const int ow = orderOn_ ? order_.width() : 0;
    order_.setVisible(orderOn_);
    order_.setBounds({o.x, headY_, ow, gridBottom_ - headY_});
    grid_.setBounds({o.x + ow, headY_, W - ow, gridBottom_ - headY_});
    // The bars on the window's edges, from under the title bar and from the left edge, the size box where they cross
    // (Indus, 14/11/2026 10:06, GEM's way; under the track headers and the first track's column before).
    vbar_.setBounds(edgeVBar());
    // The BPM column's rule joins the rule above; the horizontal bar starts under the first track's column (Indus,
    // 11/11/2026 17:31-17:32).
    const int rx = grid_.bounds().x + TrackerGrid::kLeftChars * TrackerGrid::kCharW - 6;
    joint_.setBounds({rx, headY_ - 2, 2, 2});
    hbar_.setBounds(edgeHBar());
    // Octave and Step at the right end of the status line, its text stopping before them.
    {
        const gemui::Rect g = grid_.bounds();
        const int sy = g.y + g.h - TrackerGrid::kStatusH + 2;
        int sx = g.right() - 6;
        // [-] Octave 4 [+]  [-] Step 1 [+] (Indus, 15/11/2026 15:51).
        constexpr int kArrowW = 18;  // the font's 16 px (Indus, 15:57: a little bigger)
        for (auto [w, width] : {std::pair<gemui::Widget*, int>{&stepUp_, kArrowW},
                                {&step_, int(step_.naturalWidth())},
                                {&labStep_, int(labStep_.naturalWidth())},
                                {&stepDown_, kArrowW},
                                {&octUp_, kArrowW},
                                {&oct_, int(oct_.naturalWidth())},
                                {&labOct_, int(labOct_.naturalWidth())},
                                {&octDown_, kArrowW}}) {
            sx -= width;
            w->setBounds({sx, sy, width, 16});
            sx -= w == &stepDown_ ? 16 : w == &step_ || w == &oct_ ? 6 : 4;
        }
        statusRight_ = octDown_.bounds().x - 16;
    }
    refreshHeads();
    refreshScroll();
}

// Reads the pattern again: cursor kept inside it, bars, heads and scroll bars, then a repaint.
void TrackerWindow::refresh() {
    if (!isOpen()) return;
    // Merge Digi switched, from wherever (the track head's menu, Settings, its Cancel, a change of voice mode): the
    // cursor leaves the column that goes (B-11). mergeWas_ is set first: focusTrack refreshes the windows,
    // this one included, and the state is then already the new one.
    if (const bool on = mergeDigi(); on != mergeWas_) {
        mergeWas_ = on;
        if (const int h = mergeHost(cursorTrack()); h >= 0) m_.focusTrack(h);
    }
    // The Digidrum and DMA columns hidden with no sample loaded: the cursor leaves a column that goes.
    {
        const bool force = m_.host_.preference("trackerSamples", "0") == "1";
        const auto none = [](const auto& slots) {
            return std::all_of(slots.begin(), slots.end(), [](const auto& smp) { return smp.empty(); });
        };
        noDigi_ = none(m_.extras_.digidrums);
        const bool hideDigi = !force && noDigi_, hideDma = !force && none(m_.extras_.dmaSamples);
        if (hideDigi != hideDigi_ || hideDma != hideDma_) {
            hideDigi_ = hideDigi;
            hideDma_ = hideDma;
            const std::vector<int>& cols = trackColumns();
            const int t = cursorTrack();
            if (!cols.empty() && t < int(ymseq::kTracks) && mergeHost(t) < 0 &&
                std::find(cols.begin(), cols.end(), t) == cols.end()) {
                // The nearest column before it (a voice of its chip), else the first.
                int to = cols.front();
                for (const int c : cols)
                    if (c < t) to = c;
                m_.focusTrack(to);
            }
        }
    }
    // The INS column come or gone on the cursor's track: the cursor kept on its field (review of 23/12/2026,
    // N4).
    if (const int t = cursorTrack(), on = insColumn(t) ? 1 : 0; t == insTrack_ && on != insWas_ && !collapsed(t)) {
        const TrackerPos was = trackerPos(ses().trackerField, voiceColumns(t), fxColumns(t), chColumn(t) ? 1 : 0, insWas_);
        ses().trackerField = indexOf(t, was);
        insWas_ = on;
    } else {
        insTrack_ = t;
        insWas_ = on;
    }
    // The pattern can be shorter than the cursor's step after a change of length, a pattern switched.
    ses().trackerRow = cursorRow();
    ses().trackerField = cursorField();
    // The block's ends and the mark too, when the voices or the length went down: copy and paste would
    // otherwise reach the hidden part of the pattern.
    const auto outside = [this](const std::optional<std::pair<int, int>>& at) {
        return at && (at->first >= voices() || at->second >= steps());
    };
    if (outside(anchor_)) anchor_.reset();
    if (outside(markBegin_)) markBegin_.reset();
    if (outside(blockEnd_)) blockEnd_.reset();
    // GAT's typed digits belong to the pattern they were typed in.
    if (proj().current != gatPattern_) gatTyped_.reset();
    gatPattern_ = proj().current;
    readSongUse();  // the widths of the tracks, from all their patterns
    // One layout per refresh: refreshBar leaves its own to this one.
    refreshBar(false);
    layout();
    ensureVisible();
    grid_.repaint();
}

// The control bar: the Tracker's own controls and the copies of the Piano Roll's (mirrors_), read from it.
void TrackerWindow::refreshBar(bool layOut) {
    const ymseq::Project& p = proj();
    // Song mode switched with a Song: the transport row laid out again, as the Piano Roll's (the arrows in place of
    // the Instrument button; Indus, 12/11/2026 11:26).
    if (layOut && isOpen() && insOpen_.visible() == (m_.extras_.global.songMode && !p.song.empty())) layout();
    std::string title = std::string(" - ") + ymseq::bankLetter(p.current) + std::to_string(p.current % ymseq::kBankSize + 1);
    // In Song mode, the entry played.
    if (m_.extras_.global.songMode && playing_ && !p.song.empty())
        title += " (Song " + std::to_string(m_.song_.songPos_ + 1) + "/" + std::to_string(p.song.size()) + ")";
    setTitle(m_.projectTitled("TRACKER", title, bounds().w));  // the project's title first
    // The Piano Roll's controls brought up to date even while its window is closed, then shown here.
    SeqWindow& q = m_.seq_;
    if (!q.isOpen()) {
        q.trackSel_.setText(fitName(q.trackSel_, m_.trackName(cursorTrack()), q.trackSel_.bounds().w));
        m_.showInstrumentNumber(q.insNum_);
        q.refreshControls();
        q.refreshTransport();
        q.refreshPatterns();
    }
    for (const Mirror& mr : mirrors_) {
        Button& b = *mr.mine;
        const Button& from = *mr.seq;
        if (from.icon()) b.setIcon(from.icon());
        if (!from.text().empty() || !from.icon()) b.setText(from.text());
        b.setOn(from.on());
        b.setPending(from.pending());
        b.setEnabled(from.enabled());
        b.setCrossed(from.crossed());
        b.setMarked(from.marked());  // the occupied banks and patterns
        b.setTip(from.tip());
    }
    trackSel_.setText(fitName(trackSel_, m_.trackName(cursorTrack()), trackSel_.bounds().w));  // as laid out
    rowMute_.setOn(m_.iv(cursorTrack(), plugin::Track::Mute) != 0);
    rowSolo_.setOn(m_.iv(cursorTrack(), plugin::Track::Solo) != 0);
    refreshInsNum();
    clips_[2].setEnabled(ses().trackerClip.has_value());
    select_.setOn(selectTool());
    edit_.setOn(ses().stepRec);
    follow_.setText(!ses().trackerFollow ? "No follow" : fixedCursor() ? "Centered" : "Paged");
    keysBtn_.setOn(keysShown());
    toolbarBtn_.setOn(toolbarShown());
    orderBtn_.setOn(m_.host_.preference("trackerOrder", "1") == "1");
    fontBtn_.setText(smallFont() ? "Small" : "Normal");
    {
        const std::string a = m_.host_.preference("trackerAudition", "off");
        audBtn_.setText(a == "track" ? "Track" : a == "row" ? "Row" : "Off");
    }
    if (toolbarShown()) toolbar_.refresh();
    const int plen = p.tracks[u(cursorTrack())].length;
    plen_.setText(plen ? "Len " + std::to_string(plen) : "Len =");
    song_.setOn(m_.extras_.global.songMode);
    // The slots' small square on a button whose function is on: Song mode, the pattern playing.
    song_.setMarked(m_.extras_.global.songMode || !p.song.empty());  // a Song defined too
    if (m_.dragging_ != &steps_) steps_.setValue(steps());
    if (!stepsv_.editing()) stepsv_.setText(std::to_string(steps()));
    for (auto [mine, seq] : std::initializer_list<std::pair<gemui::Slider*, const gemui::Slider*>>{
             {&bpm_, &q.bpm_}, {&gate_, &q.gate_}, {&swing_, &q.swing_}}) {
        if (m_.dragging_ != mine) mine->setValue(seq->value());
        mine->setEnabled(seq->enabledFlag());
    }
    for (auto [mine, seq] : std::initializer_list<std::pair<gemui::ValueField*, const gemui::ValueField*>>{
             {&bpmv_, &q.bpmv_}, {&gatev_, &q.gatev_}, {&swingv_, &q.swingv_}}) {
        if (!mine->editing()) mine->setText(seq->text());
        mine->setDim(seq->dim());
    }
    // The labels and units greyed with their sliders, as the Piano Roll's (Indus, 22/12/2026 04:51).
    for (auto [mine, seq] : std::initializer_list<std::pair<gemui::Label*, const gemui::Label*>>{
             {&labBpm_, &q.labBpm_}, {&labSwing_, &q.labSwing_}, {&swingPct_, &q.swingPct_}, {&labGate_, &q.labGate_},
             {&gatePct_, &q.gatePct_}})
        mine->setDim(seq->dim());
    if (!oct_.editing()) oct_.setText(std::to_string(octave()));
    if (!step_.editing()) step_.setText(std::to_string(editStep()));
    fx_.setText(std::to_string(ownFxColumns(cursorTrack())));
    unfold_.setOn(unfoldAll());
    for (SwitchLabel* l : {&labKeys_, &labSnap_, &labUnfold_, &labLaunch_, &labEdit_}) l->follow();
}

void TrackerWindow::refreshHeads() {
    refreshSilent();  // an edit may add or remove the hits that make a column merged (O1)
    rowMute_.setOn(m_.iv(cursorTrack(), plugin::Track::Mute) != 0);  // the transport row's
    rowSolo_.setOn(m_.iv(cursorTrack(), plugin::Track::Solo) != 0);
    const std::vector<int> shown = shownTracks();
    headSlots_.fill(-1);
    headSlotsOn_ = true;
    const struct Off {
        bool& on;
        ~Off() { on = false; }
    } off{headSlotsOn_};
    const int x0 = grid_.bounds().x + TrackerGrid::kLeftChars * TrackerGrid::kCharW;
    int x = x0;
    for (size_t i = 0; i < heads_.size(); ++i) {
        Button& b = heads_[i];
        if (i >= shown.size()) {
            b.setVisible(false);
            mutes_[i].setVisible(false);
            solos_[i].setVisible(false);
            continue;
        }
        const int t = shown[i];
        headTrack_[i] = t;
        const int w = trackChars(t) * TrackerGrid::kCharW;
        const std::string head = headName(t);  // the text, then the tip, from one call (O-B10)
        // A merged column's head in short, « C+D » (Indus, 24/12/2026 03:13, « C + Digi » was wider than the
        // column's least width); its tip keeps both names in full.
        const size_t plusAt = head.find(" + ");
        std::string name = plusAt == std::string::npos ? head : head.substr(0, plusAt) + "+D";
        // The track's number before its name, in the studio modes only: in Authentic 3ch and Multi-PSG the voice's
        // name says it, « A • A5 » (Indus, 04/12/2026 05:00).
        if (!m_.mode3() && name != std::to_string(t + 1)) name = std::to_string(t + 1) + " " + name;
        // T1: in Session, the clip the column shows, « Bass • A3 ».
        const int clip = sessionMode() ? columnClip(t) : -1;
        if (clip >= 0) name += " \u2022 " + std::string(1, ymseq::bankLetter(clip)) + std::to_string(clip % ymseq::kBankSize + 1);
        // Its curves (Indus, 27/11/2026 18:38): an « A » after the name, blue in the Color look.
        const bool automated = trackAutomated(t);
        const size_t fit = size_t(std::max(1, (w - 16 - (automated ? 18 : 0)) / TrackerGrid::kCharW));
        name = cutUtf8(name, fit);  // whole characters only
        b.setText(name);
        // Merge Digi in the Session: the name of the track whose clip does not play, grey.
        {
            const int silent = silentOf(t);  // 1 or 2: a Digidrum track merged, digiTrackOf(t) >= 0
            const size_t ym = silent ? m_.trackName(t).size() : 0, plus = ym + 1, digi = silent ? plus + 1 : 0;
            const bool both = silent && plusAt == ym && name.size() >= digi;
            if (!both) b.setDimPart(0, 0);
            else if (silent == 1) b.setDimPart(0, std::min(ym, name.size()));
            else b.setDimPart(std::min(plus, name.size()), std::min(digi, name.size()));
        }
        b.setIcon(automated ? &kAutoMark : nullptr);
        b.setIconColor(kAutoBlue);
        // The head of the cursor's column, which is the host's when the cursor sits on a merged Digidrum track
        // (B-1, B-11).
        b.setSelected(t == cursorColumn());
        b.setGreyed(m_.iv(t, plugin::Track::On) == 0);
        gemui::Color tint{};
        const bool tinted = m_.trackTint(t, tint);  // its colour in the Color look
        b.setTint(tinted, tint);
        b.setTip(head + (drum(t) ? ": percussion" : "") +
                 (clip >= 0 ? "\nSession: the clip its track plays, or waits for; the cursor's column, the clip edited"
                            : "") +
                 (head != m_.trackName(t) ? "\nMerge Digi: the Digidrum hits shown as P1-P8; keypad 1-8 writes one, 0 clears it" : "") +
                 "\nClick: focus the track. Right click: rename, Track on, effect, chord voice and Piano Roll row columns." +
                 "\nDouble click: the note column alone, or all the columns back; Ctrl+double click: every track");
        b.setVisible(true);
        // The head, then M and S at its right.
        constexpr int kMs = 18;
        b.setBounds({x, headY_, w - 6 - 2 * kMs, 24});
        mutes_[i].setBounds({x + w - 6 - 2 * kMs + 2, headY_ + 2, kMs - 2, 20});
        solos_[i].setBounds({x + w - 6 - kMs + 2, headY_ + 2, kMs - 2, 20});
        mutes_[i].setOn(m_.iv(t, plugin::Track::Mute) != 0);
        solos_[i].setOn(m_.iv(t, plugin::Track::Solo) != 0);
        mutes_[i].setVisible(true);
        solos_[i].setVisible(true);
        x += w;
    }
    // < in the left columns, at the left of the first track's button; > after the last one.
    const int first = shown.empty() ? 0 : shown.front(), last = shown.empty() ? 0 : shown.back();
    headPrev_.setBounds({x0 - kArrowW - 4, headY_, kArrowW, 24});
    headNext_.setBounds({x, headY_, kArrowW, 24});
    headPrev_.setEnabled(first > 0);
    // A column after the last one shown, not a track (a merged Digidrum track has none, 82).
    const std::vector<int>& cols = trackColumns();
    headNext_.setEnabled(std::any_of(cols.begin(), cols.end(), [last](int c) { return c > last; }));
    headPrev_.setVisible(!shown.empty());
    headNext_.setVisible(!shown.empty());
}

void TrackerWindow::refreshScroll() {
    const int rows = grid_.rows() - 1;  // the header row of the grid
    const auto [lo, hi] = firstRange();
    firstRow_ = std::clamp(firstRow_, lo, hi);
    vbar_.setRange(0, std::max(1, hi - lo), 1);
    vbar_.setPage(std::max(1, rows), 16);
    vbar_.setValue(hi - firstRow_);
    vbar_.setEnabled(hi > lo);
    // The bar runs over the columns, a merged Digidrum track being none of them (B-2).
    const std::vector<int>& cols = trackColumns();
    const int n = int(shownTracks().size());
    const int maxPos = std::max(0, int(cols.size()) - std::max(1, n));
    hbar_.setRange(0, std::max(1, maxPos), 1);
    hbar_.setPage(std::max(1, n), 1);
    hbar_.setValue(std::clamp(int(columnPos(cols, std::clamp(ses().trackerFirst, 0, voices() - 1))), 0, maxPos));
    hbar_.setEnabled(maxPos > 0);
}

void TrackerWindow::ensureVisible() {
    const int rows = grid_.rows() - 1;
    const int r = cursorRow();
    if (fixedCursor() && playStep_ < 0) {
        firstRow_ = r - rows / 2;  // the cursor in the middle
    } else if (!fixedCursor()) {
        if (r < firstRow_) firstRow_ = r;
        if (r >= firstRow_ + rows) firstRow_ = r - rows + 1;
    }
    // The cursor's track shown: the first one moves so that it is the last one shown at most. A cursor left on a
    // merged Digidrum track looks for the column that shows it (B-1): looking for the track itself, which
    // has no column, drove the first track past the last one and left the grid without any column.
    const int t = cursorColumn();
    if (t < voices()) {
        if (t < ses().trackerFirst) ses().trackerFirst = t;
        for (int guard = 0; guard < ymseq::kTracks; ++guard) {
            const std::vector<int> shown = shownTracks();
            if (shown.empty() || std::find(shown.begin(), shown.end(), t) != shown.end()) break;
            ++ses().trackerFirst;
        }
    }
    refreshHeads();
    refreshScroll();
}

// (Indus, 21/12/2026 03:49: « Tracker : il faudrait le cadre rouge correspondant à la position du
// contrôleur »): the lines brought into view unless the window is Centered, then the first track of the frame and as
// many of its tracks as the columns hold, as ensureVisible does for the cursor.
void TrackerWindow::showCtrlFrame() {
    const SessionWindow::SeqFrame& f = m_.sessionWindow().seqFrame();
    if (!f.tracker || !isOpen()) return;
    if (!fixedCursor()) {
        const int rows = std::max(1, grid_.rows() - 1);
        int first = firstRow_;
        if (f.col0 < first || f.cols > rows) first = f.col0;
        else if (f.col0 + f.cols > first + rows) first = f.col0 + f.cols - rows;
        const auto [lo, hi] = firstRange();
        firstRow_ = std::clamp(first, lo, hi);
    }
    const int last = f.row0 + f.rows - 1;
    if (f.row0 < ses().trackerFirst) ses().trackerFirst = f.row0;
    for (int guard = 0; guard < ymseq::kTracks; ++guard) {
        const std::vector<int> shown = shownTracks();
        if (shown.empty() || shown.back() >= last || ses().trackerFirst >= f.row0) break;
        ++ses().trackerFirst;
    }
    refreshHeads();
    refreshScroll();
    grid_.repaint();
}

void TrackerWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    if (isOpen() && keysShown()) keys_.sync();  // the keys panel lights the notes played
    // The block, the clipboard may have changed: read again only when what the buttons depend on changed
    // (O3).
    if (isOpen() && toolbarShown()) {
        const ToolKey key{block().has_value(), !ses().trackerClip || ses().trackerClip->empty(), findText_.empty(),
                          ses().trackerMarks, steps()};
        if (key != toolKey_) {
            toolKey_ = key;
            toolbar_.refresh();
        }
    }
    const auto& s = t.seq;
    const bool was = playing_;
    const int before = playStep_;
    // The lines lit before this status (the line played, each track's own row): with the lines kept in place, only
    // those and the new ones are repainted.
    std::vector<int> litBefore;
    if (isOpen()) litBefore = litRows();
    const int firstBefore = firstRow_;
    playing_ = s.playing;
    playStep_ = playing_ && s.step >= 0 ? s.step : -1;
    // T3: in the Session view the line played is the cursor's column's own, while its clip plays.
    if (s.session && s.playing) {
        const size_t c = size_t(std::clamp(cursorColumn(), 0, ymseq::kTracks - 1));
        playStep_ = s.clip[c] >= 0 && s.clip[c] == proj().current && s.trackStep[c] >= 0 && s.countIn == 0
                        ? int(s.trackStep[c])
                        : -1;
        // Merge Digi (Indus, 22/12/2026 21:17): the Digidrum track's clip alone, its line (none was drawn).
        if (const int d = digiTrackOf(int(c)); playStep_ < 0 && d >= 0 && s.countIn == 0) {
            const size_t dk = size_t(d);
            if (s.clip[dk] >= 0 && s.clip[dk] == proj().current && s.trackStep[dk] >= 0) playStep_ = int(s.trackStep[dk]);
        }
    }
    const double fracBefore = playFrac_;
    playFrac_ = playStep_ >= 0 ? s.stepFrac : 0;
    const int64_t absBefore = playAbs_;
    playAbs_ = playStep_ >= 0 ? s.stepAbs : -1;
    const bool polyMoved = trackStep_ != s.trackStep;
    trackStep_ = s.trackStep;  // each track's step in its loop
    const int posBefore = songPos_;
    // The entry played; stopped, the one the Song's arrows moved to, where Play goes on.
    if (s.songPos >= 0 && (playing_ || s.songPos != engSongPos_)) songPos_ = s.songPos;
    engSongPos_ = s.songPos;
    const int repBefore = songRep_;
    songRep_ = playing_ ? std::max(0, s.songRep) : 0;  // the curves' values of that repeat
    if (isOpen() && repBefore != songRep_ && !autoParams(cursorTrack()).empty()) grid_.repaint();
    // Paged: the pattern after the last line changes with the entry and its repeat, the page staying put.
    if (isOpen() && playing_ && ses().trackerFollow && !fixedCursor() && (posBefore != songPos_ || repBefore != songRep_))
        grid_.repaint();
    // T1, T2: the clips changed, the columns, their heads and the grid of the session follow.
    const bool clipsMoved = s.clip != miniClip_ || s.clipNext != miniNext_;
    miniClip_ = s.clip;
    miniNext_ = s.clipNext;
    miniSession_ = s.session;
    refreshSilent();  // the clips that play: which track of a merged column is silent (O1)
    if (!sessionMode()) order_.sceneKeys = false;  // out of Session, Enter edits again (T-1.6)
    if (!isOpen()) return;
    if (clipsMoved && sessionMode()) {
        if (orderOn_) order_.repaint();
        refreshHeads();
        grid_.repaint();
    }
    if (orderOn_ && (posBefore != songPos_ || was != playing_)) order_.repaint();
    if (smallFont() != smallFont_ || fixedCursor() != fixedCursor_) {
        // Settings > Tracker font: the lines shown change; Tracker cursor: where they start.
        smallFont_ = smallFont();
        fixedCursor_ = fixedCursor();
        refreshScroll();
        ensureVisible();
        grid_.repaint();
    }
    if (playStep_ >= 0 && fixedCursor()) {
        // The cursor keeps its place beside the green band (Indus, 16/11/2026 00:38): on the line played
        // from the start of playback, then as many lines from it as the arrows moved it.
        // Or, « Cursor stays on its line », on its line until it is moved.
        const int n = std::max(1, steps()), rowWas = ses().trackerRow;
        if (cursorStays()) {
            // kept where it is
        } else if (before < 0) {
            ses().trackerRow = std::clamp(playStep_, 0, n - 1);
        } else if (before != playStep_) {
            ses().trackerRow = int(((int64_t(ses().trackerRow) + playStep_ - before) % n + n) % n);
        }
        if (ses().trackerRow != rowWas) refreshInsNum();  // onto a merged hit or off it (T-1.3)
        // Fixed cursor: the line played stays in the middle, the lines scroll under it.
        const int first = playStep_ - (grid_.rows() - 1) / 2;
        if (first != firstRow_) {
            firstRow_ = first;
            refreshScroll();
        }
    } else if (playStep_ >= 0 && ses().trackerFollow) {
        // The lines follow playback: a page at a time, as the Piano Roll's view.
        const int rows = grid_.rows() - 1;
        if (playStep_ < firstRow_ || playStep_ >= firstRow_ + rows) {
            firstRow_ = playStep_ / std::max(1, rows) * std::max(1, rows);
            refreshScroll();
        }
    }
    const bool pausedWas = paused_;
    paused_ = playing_ && s.paused;
    if (was != playing_ || pausedWas != paused_) refreshBar();  // Pause lit or not
    // The VU meters under the track buttons (an option, Indus 15/11/2026 18:18): as the Mixer's, the held peak
    // falling 50 % per second.
    const bool vuMoved = vuShown() ? vu_.update(t) : (vu_.serial = t.serial, false);
    // The level sliders follow the Mixer's faders moved elsewhere (the Mixer, the Session, a controller).
    bool levelsMoved = false;
    if (sliderShown())
        for (int k = 0; k < plugin::kTracks; ++k) {
            const int v = k < voices() ? m_.mix_.faderValue(k) : -1;
            if (v != shownLevel_[size_t(k)]) {
                shownLevel_[size_t(k)] = v;
                levelsMoved = true;
            }
        }
    // Centered while playing: each move of a pixel between two steps.
    const bool smooth = playStep_ >= 0 && fixedCursor() &&
                        int(fracBefore * grid_.rowH()) != int(playFrac_ * grid_.rowH());
    const bool moved = before != playStep_ || absBefore != playAbs_ || polyMoved;
    if (moved && !smooth && was == playing_ && firstBefore == firstRow_ && !fixedCursor()) {
        std::vector<int> rows = litRows();
        rows.insert(rows.end(), litBefore.begin(), litBefore.end());
        std::sort(rows.begin(), rows.end());
        rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
        const Rect gb = grid_.bounds();
        for (const int r : rows)
            if (r >= firstRow_ && r < firstRow_ + grid_.rows())
                // 2 px over and under: the rules of the line played in monochrome.
                grid_.repaint(Rect{gb.x, gb.y + grid_.headH() + (r - firstRow_) * grid_.rowH() - 2, gb.w, grid_.rowH() + 4}
                                  .intersect(gb));
        if (vuMoved) grid_.repaint({gb.x, gb.y + TrackerGrid::kVuY, gb.w, TrackerGrid::kVuH});
        if (levelsMoved) grid_.repaint({gb.x, gb.y + grid_.sliderY(), gb.w, TrackerGrid::kSliderH});
    } else if (smooth && !moved && was == playing_ && firstBefore == firstRow_ && scrollLines(fracBefore)) {
        // Only the lines' pixels moved: copied, the band and what they uncover painted again.
        const Rect gb = grid_.bounds();
        if (vuMoved) grid_.repaint({gb.x, gb.y + TrackerGrid::kVuY, gb.w, TrackerGrid::kVuH});
        if (levelsMoved) grid_.repaint({gb.x, gb.y + grid_.sliderY(), gb.w, TrackerGrid::kSliderH});
    } else if (moved || was != playing_ || smooth) {
        grid_.repaint();
    } else if (vuMoved || levelsMoved) {
        const Rect gb = grid_.bounds();
        grid_.repaint({gb.x, gb.y + TrackerGrid::kVuY, gb.w, grid_.levelsH()});
    }
}

// Smooth scrolling in Centered between two steps, nothing else changed: the lines move up by the pixels the
// position went past since `fracBefore` (TrackerGrid::paint's offset), as a copy of the pixels already drawn
// (Desktop::scrollArea); the fixed green band in the middle and the strip of it the lines carried up are
// painted again. False when the lines cannot be copied (something over them): the caller repaints the grid.
bool TrackerWindow::scrollLines(double fracBefore) {
    const int rh = grid_.rowH();
    const int offBefore = std::clamp(int(fracBefore * rh), 0, rh - 1);
    const int off = std::clamp(int(playFrac_ * rh), 0, rh - 1);
    if (off <= offBefore) return false;  // only forward within a step
    gemui::Desktop* desk = grid_.desktop();
    if (!desk) return false;
    const Rect gb = grid_.bounds();
    const int n = grid_.rows() - 1;
    const int top = gb.y + grid_.headH();
    const Rect lines = Rect{gb.x, top, gb.w, n * rh}.intersect(gb);
    const int dy = off - offBefore;
    if (!desk->scrollArea(grid_, lines, {0, -dy})) return false;
    const int bandY = top + (n / 2) * rh;
    // The 2 px rules over and under the band in monochrome with it.
    grid_.repaint(Rect{gb.x, bandY - dy - 2, gb.w, rh + dy + 4}.intersect(lines));
    return true;
}

// The lines drawn lit by playback: the line played, then each shown track's own row (polyRow).
std::vector<int> TrackerWindow::litRows() const {
    std::vector<int> rows{playStep_};
    for (const int t : shownTracks()) rows.push_back(polyRow(t));
    return rows;
}

bool TrackerWindow::vuShown() const { return m_.host_.prefOn("trackerVu", false); }

bool TrackerWindow::sliderShown() const { return m_.host_.prefOn("trackerLevel", false); }

// ------------------------------------------------------------------------------------------- cells

// One line of track t as text, field by field at the offsets of fieldChar (dots for an empty field).
ymseq::EditContext TrackerWindow::editContext() const { return m_.seq_.context(); }

uint64_t TrackerWindow::offScale(int t, int s, const ymseq::Pattern* side) const {
    const ymseq::EditContext c = editContext();
    return offScale(t, s, side, c.scale, c.scaleRoot);
}

uint64_t TrackerWindow::offScale(int t, int s, const ymseq::Pattern* side, int scale, int root) const {
    if (scale <= 0 || scale >= ymseq::kScaleCount || drum(t)) return 0;
    // Only what offScale reads, drum(t) asked once (review 27/11/2026, OP13).
    ColumnShape c;
    c.noteChars = noteChars();
    c.collapsed = collapsed(t);
    c.voices = c.collapsed ? 0 : voiceColumns(t);
    return offScale(c, t, s, side, scale, root);
}

uint64_t TrackerWindow::offScale(const ColumnShape& c, int t, int s, const ymseq::Pattern* side, int scale,
                                 int root) const {
    if (scale <= 0 || scale >= ymseq::kScaleCount || c.drum) return 0;
    const ymseq::Lane& l = (side ? *side : proj().cur()).lane(t);
    const int n = laneLength(t, side), oct = proj().tracks[u(t)].octave, nc = c.noteChars;
    uint64_t m = 0;
    const auto mark = [&](int v, int at) {
        if (!ymseq::inScale(ymseq::absoluteNote(l, v, s, oct), scale, root))
            for (int i = 0; i < nc && at + i < 64; ++i) m |= uint64_t(1) << (at + i);
    };
    if (!digiPlayedAt(t, s, s, side) && ymseq::trackerNoteAt(l, s, n, false) == ymseq::TrackerNote::Note) mark(1, 0);
    if (c.collapsed) return m;
    for (int j = 0; j < c.voices; ++j)
        if (ymseq::trackerVoiceAt(l, j + 2, s, n) == ymseq::TrackerNote::Note) mark(j + 2, (nc + 1) * (j + 1));
    return m;
}

std::string TrackerWindow::cellText(int t, int s, const ymseq::Pattern* side, std::optional<double> sideAt) const {
    // As the grid draws it: on a repeat of the track's own loop its loop's line, the merged Digidrum track's
    // hit at its own line.
    const int rep = side ? -1 : repeatOf(t, s);
    return cellText(columnShape(t), t, rep >= 0 ? rep : s, side, sideAt, s);
}

std::string TrackerWindow::cellText(const ColumnShape& c, int t, int s, const ymseq::Pattern* side,
                                    std::optional<double> sideAt, int digiStep) const {
    const ymseq::Lane& l = (side ? *side : proj().cur()).lane(t);
    const bool dr = c.drum, lat = c.latin;
    const int n = laneLength(t, side);  // own length: own division
    std::string out;
    switch (ymseq::trackerNoteAt(l, s, n, dr)) {
    case ymseq::TrackerNote::Note:
        out = dr ? trackerDrumText(l.pat[u(s)], lat, c.chipdrum)
                 : trackerNoteText(ymseq::absoluteNote(l, 1, s, proj().tracks[u(t)].octave), lat);
        break;
    case ymseq::TrackerNote::Off: out = lat ? "=====" : "==="; break;
    default: out = lat ? "....." : "..."; break;
    }
    // Merge Digi: the hit of the Digidrum track, P1-P8, in place of the note (the chip plays the hit).
    const int ds = digiStep >= 0 ? digiStep : s;
    const bool hit = digiPlayedAt(t, ds, s, side);  // the note shown when it plays first
    if (hit) {
        // The chip's Digidrum track, whichever channel plays the hit (B-6); the hit above says it exists,
        // so the table's entry is the one digiTrackOf would answer (O-B4).
        const int d = int(merge().digi[u(t)]);
        // Named as on the Digidrum track itself, P1 to P8 (Indus, 26/11/2026 10:28, D01 to D08 before).
        out = trackerDrumText((side ? *side : proj().cur()).lane(d).pat[u(ds)], lat, chipdrum(d));
    }
    // Collapsed: the note alone, then + when the step holds anything else — the note a hit hides among it
    // (B-9).
    if (c.collapsed) {
        const bool more = !side && ((hit && l.pat[u(s)] >= 0) || l.ins[u(s)] ||
                                    (l.pat[u(s)] >= 0 && l.vol[u(s)] != 15) || !ymseq::trackerCmds(l, s).empty() ||
                                    !ymseq::trackerOtherRows(l, s, dr).empty() || [&] {
                                        for (int v = 2; v <= ymseq::kPolyMax; ++v)
                                            if (l.vp(v, s) >= 0) return true;
                                        return false;
                                    }());
        return out + (more ? '+' : ' ');
    }
    // The chord voices in their columns; the mark: voices that the columns do not show.
    const int nv = c.voices;
    for (int j = 0; j < nv; ++j) {
        const int v = j + 2;
        out += ' ';
        switch (ymseq::trackerVoiceAt(l, v, s, n)) {
        case ymseq::TrackerNote::Note:
            out += trackerNoteText(ymseq::absoluteNote(l, v, s, proj().tracks[u(t)].octave), lat);
            break;
        case ymseq::TrackerNote::Off: out += lat ? "=====" : "==="; break;
        default: out += lat ? "....." : "..."; break;
        }
    }
    // The chord mark (Indus, 12/11/2026 14:45): + voices folded, - voices unfolded by the track (a click folds
    // them back; none while Expand shows them).
    out += side ? ' ' : voicesMark(c, t, s);
    // On a merged hit, the INS, VOL and effects of the Digidrum track (Indus, 22/12/2026 08:45, « le volume
    // des sample n'est pas marqué sur les pas »), at its own line.
    const ymseq::Lane& fl = hit ? (side ? *side : proj().cur()).lane(int(merge().digi[u(t)])) : l;
    const int fs = hit ? ds : s;
    if (c.ins) {
        out += fl.ins[u(fs)] ? insHex(fl.ins[u(fs)]) : "...";
        out += ' ';
    }
    if (c.ch > 0) {  // the channel played, its Hxx left out of the effect columns
        out += chText(t, s, side);
        out += ' ';
    }
    const bool note = fl.pat[u(fs)] >= 0;
    out += note || fl.vol[u(fs)] != 15 ? hexDigit(ymengine::seqVol(fl.vol[u(fs)])) : '.';
    const std::vector<uint16_t> cmds =
        ymseq::trackerCmds(fl, fs, c.ch > 0 ? cmdSkip(t, s, side) : ymengine::SeqCmd::None);
    const int fx = c.fx;
    for (int j = 0; j < fx; ++j) {
        out += ' ';
        out += j < int(cmds.size()) ? ymseq::trackerCmdText(cmds[u(j)]) : "...";
    }
    // The Piano Roll rows unfolded.
    for (ymseq::TrackerRow r : c.rows) {
        out += ' ';
        out += ymseq::trackerRowText(l, r, s);  // three characters under the three letters of its name
    }
    // The curves' values; Centered, those of the patterns beside too, where the Song plays them.
    for (const int a : c.autos) {
        out += ' ';
        out += !side ? autoText(a, s) : sideAt ? autoText(a, s, sideAt) : "   ";
    }
    // The end mark: + commands or rows folded, - commands or rows unfolded by the track.
    // Without a side, l is the current pattern's lane, the one endMark reads: its commands counted above.
    // A merged hit: + also when the YM voice holds an INS, a VOL or a command at that line, hidden there.
    char mark = side ? ' ' : endMark(c, t, s, int(hit ? ymseq::trackerCmds(l, s).size() : cmds.size()));
    if (!side && hit && (int(cmds.size()) > fx || l.ins[u(s)] || l.vol[u(s)] != 15 || !ymseq::trackerCmds(l, s).empty()))
        mark = '+';
    out += mark;
    return out;
}

char TrackerWindow::voicesMark(int t, int s) const { return voicesMark(columnShape(t), t, s); }

char TrackerWindow::voicesMark(const ColumnShape& c, int t, int s) const {
    if (c.drum) return ' ';
    const ymseq::Lane& l = proj().cur().lane(t);
    const int nv = c.voices;
    bool more = false, chord = false;
    for (int v = 2; v <= ymseq::kPolyMax; ++v) {
        chord = chord || l.vp(v, s) >= 0;
        more = more || (v > nv + 1 && l.vp(v, s) >= 0);
    }
    if (more) return '+';
    return chord && !c.unfold && proj().tracks[u(t)].voiceColumns > 0 ? '-' : ' ';
}

char TrackerWindow::endMark(int t, int s) const {
    return endMark(columnShape(t), t, s, int(ymseq::trackerCmds(proj().cur().lane(t), s, cmdSkip(t, s)).size()));
}

char TrackerWindow::endMark(const ColumnShape& c, int t, int s, int cmds) const {
    const ymseq::Lane& l = proj().cur().lane(t);
    // A row with a value at s that no column shows (hiddenRows, with the rows of c).
    const auto hidden = [&] {
        int m = rowMask(t);
        for (ymseq::TrackerRow r : c.rows) m |= 1 << int(r);
        for (int k = 0; k < ymseq::kTrackerRows; ++k) {
            const auto r = ymseq::TrackerRow(k);
            if (!(m >> k & 1) && ymseq::trackerRowOn(r, c.drum) && ymseq::trackerRowSet(l, r, s)) return true;
        }
        return false;
    };
    // ARP: an old ARP flag that only an old state holds.
    if (cmds > c.fx || hidden() || l.afl[u(s)]) return '+';
    if (c.unfold) return ' ';
    bool extra = cmds > ymseq::kTrackerFxDefault && ownFxColumns(t) > ymseq::kTrackerFxDefault;
    for (ymseq::TrackerRow r : c.rows) extra = extra || ymseq::trackerRowSet(l, r, s);
    return extra ? '-' : ' ';
}

bool TrackerWindow::foldVoices(int t, int s) {
    if (voicesMark(t, s) != '-') return false;
    setVoiceColumns(t, 0);
    return true;
}

bool TrackerWindow::foldRows(int t, int s) {
    if (endMark(t, s) != '-') return false;
    if (rowMask(t)) setRowColumns(t, 0);
    if (ownFxColumns(t) > ymseq::kTrackerFxDefault) setFxColumns(t, ymseq::kTrackerFxDefault);
    return true;
}

bool TrackerWindow::foldWholeTrack(int t, int mark, bool open, bool everyTrack) {
    if (t < 0 || t >= ymseq::kTracks) return false;
    struct Cols {
        int track, voices, rows, fx;
    };
    std::vector<Cols> want;
    bool changed = false;
    const int first = everyTrack ? 0 : t, last = everyTrack ? std::min(voices(), ymseq::kTracks) - 1 : t;
    for (int k = first; k <= last; ++k) {
        const auto& tr = proj().tracks[u(k)];
        Cols c{k, tr.voiceColumns, tr.rowColumns, tr.fxColumns};
        const ymseq::Lane& l = proj().cur().lane(k);
        const int len = std::min(trackLength(k), ymseq::kSteps);
        if (mark == 1) {
            if (!open) c.voices = 0;
            else if (chordColumns(k))
                c.voices = std::max(c.voices, std::min(ymseq::trackerVoicesUsed(l, len), ymseq::kExtraVoices));
        } else if (!open) {
            c.rows = 0;
            c.fx = std::min(c.fx, ymseq::kTrackerFxDefault);
        } else {
            for (int s = 0; s < len; ++s)
                for (ymseq::TrackerRow r : hiddenRows(k, s)) c.rows |= 1 << int(r);
            c.fx = std::max(c.fx, std::min(ymseq::trackerCmdsUsed(l, len), ymseq::kTrackerFxMax));
        }
        changed = changed || c.voices != tr.voiceColumns || c.rows != tr.rowColumns || c.fx != tr.fxColumns;
        want.push_back(c);
    }
    if (!changed) return false;
    m_.seq_.edit([want](plugin::NonParamState& st) {
        for (const Cols& c : want) {
            auto& x = st.seq.tracks[u(c.track)];
            x.voiceColumns = c.voices;
            x.rowColumns = c.rows;
            x.fxColumns = c.fx;
        }
    });
    refresh();
    return true;
}

// ------------------------------------------------------------------------------------------- status line

namespace {
std::string signedText(int v) { return v > 0 ? "+" + std::to_string(v) : std::to_string(v); }
// A row's value in words, the labels of its Piano Roll menu.
// The SRC row's values.
constexpr std::array<const char*, 9> kSrcNames = {"Channel",   "Tone",      "Noise",          "Tone+Noise", "Env",
                                                  "Tone+Env",  "Noise+Env", "Tone+Noise+Env", "Off"};
// Their abbreviations on the status line, those of the Piano Roll's SRC row (Indus, 22/11/2026 19:14).
constexpr std::array<const char*, 9> kSrcShort = {"-", "T", "N", "TN", "E", "TE", "NE", "TNE", "OFF"};

std::string rowWords(const ymseq::Lane& l, ymseq::TrackerRow r, int s) {
    using R = ymseq::TrackerRow;
    using gemui::uiString;
    const int v = l.get(ymseq::trackerRowModel(r), s);
    if (!v) return "..";
    switch (r) {
    case R::Slt: return uiString("Slot " + std::to_string(v));
    case R::Oct:
    case R::Ton: return signedText(v);
    case R::Gen: {
        static constexpr std::array<const char*, 6> kGen = {"Channel",     "Chip Voice", "SID Voice",
                                                            "Sync Buzzer", "Chipdrum",   "FM Voice"};
        return uiString(kGen[size_t(std::clamp(v, 0, 5))]);
    }
    case R::Src: return uiString(kSrcNames[size_t(std::clamp(v, 0, 8))]);
    case R::Sld: return uiString("On");
    case R::Crv: return uiString(ymseq::kSlideCurveNames[size_t(std::clamp(v, 0, int(ymseq::kSlideCurveNames.size()) - 1))]);
    case R::Cnd: {
        static constexpr std::array<const char*, 8> kCnd = {"Always", "1:2", "2:2", "1:4", "4:4", "25%", "50%", "75%"};
        return uiString(kCnd[size_t(std::clamp(v, 0, 7))]);
    }
    case R::Rtg: return std::to_string(v + 1) + "x";
    case R::Gat: return std::to_string(v) + " %";
    case R::Pan: return v == ymseq::kPanCenter ? "0" : signedText(int(std::lround((v - ymseq::kPanCenter) / 10.0)));
    }
    return {};
}
}  // namespace

// The cursor's step in words for the status line, the part under the cursor marked.
std::vector<TrackerWindow::StatusPart> TrackerWindow::statusParts() const {
    std::vector<StatusPart> out;
    const int t = cursorTrack(), s = cursorRow();
    if (t < 0 || t >= voices() || s >= steps()) return out;
    const ymseq::Lane& l = proj().cur().lane(t);
    const TrackerPos p = curPos();
    const bool dr = drum(t), lat = latin();
    const int n = trackLength(t);
    // "Track - Line ### - Note ##### - INS : ### - VOL : # - SRC : ... - CMD : ...", each in a fixed place whatever
    // the track, the line or the note (Indus, 22/11/2026 18:32-18:42): each part keeps the width of its
    // widest text; the chord voices, the other rows and the curves after the commands.
    const auto w16 = [](std::string_view text) { return int(std::ceil(gemui::Font::width(text, 16))); };
    int nameW = 0;
    for (int k = 0; k < voices(); ++k) nameW = std::max(nameW, w16(m_.trackName(k)));
    out.push_back({m_.trackName(t), false, nameW});
    char num[16];
    if (hexLines()) std::snprintf(num, sizeof num, "%02X", s);
    else std::snprintf(num, sizeof num, "%d", s + 1);
    out.push_back({gemui::uiString("Line") + " " + num, false, w16(gemui::uiString("Line") + " 000")});
    // The note of the step, folded or not; its chord voices after VOL.
    std::string notes;
    switch (ymseq::trackerNoteAt(l, s, n, dr)) {
    case ymseq::TrackerNote::Note:
        notes = dr ? trackerDrumText(l.pat[u(s)], lat, chipdrum(t))
                   : trackerNoteText(ymseq::absoluteNote(l, 1, s, proj().tracks[u(t)].octave), lat);
        break;
    case ymseq::TrackerNote::Off: notes = "==="; break;
    case ymseq::TrackerNote::Held: notes = gemui::uiString("Held"); break;
    default: notes = "..."; break;
    }
    std::string chord;
    for (int v = 2; v <= ymseq::kPolyMax && !dr; ++v)
        if (l.vp(v, s) >= 0) {
            while (!chord.empty() && chord.back() == ' ') chord.pop_back();
            chord += (chord.empty() ? "" : " ") +
                     trackerNoteText(ymseq::absoluteNote(l, v, s, proj().tracks[u(t)].octave), lat);
        }
    while (!notes.empty() && notes.back() == ' ') notes.pop_back();
    while (!chord.empty() && chord.back() == ' ') chord.pop_back();
    const std::string noteLab = gemui::uiString("Note") + " ";
    const int noteW = w16(noteLab) + std::max({w16("Do#-4"), w16(gemui::uiString("Held")), w16("Kck")});
    out.push_back({noteLab + notes,
                   p.field == TrackerField::Note || (p.field == TrackerField::Voice && chord.empty()), noteW});
    // On a merged hit, the Digidrum track's INS, VOL and commands, as the column shows them.
    const int ht = hitTrack(t, s);
    const int hs = s;
    const ymseq::Lane& hl = ht != t ? proj().cur().lane(ht) : l;
    out.push_back({"INS : " + (hl.ins[u(hs)] ? insHex(hl.ins[u(hs)]) : std::string("...")),
                   p.field == TrackerField::InsHi || p.field == TrackerField::InsMid || p.field == TrackerField::InsLo,
                   w16("INS : 000")});
    const bool note = hl.pat[u(hs)] >= 0;
    out.push_back({std::string("VOL : ") + (note || hl.vol[u(hs)] != 15 ? hexDigit(ymengine::seqVol(hl.vol[u(hs)])) : '.'),
                   p.field == TrackerField::Vol, w16("VOL : 0")});
    // SRC always, "..." when the step leaves the channel's sources.
    const auto shown = rowColumns(t);
    const ymseq::TrackerRow* at =
        p.field == TrackerField::Row && p.column < int(shown.size()) ? &shown[u(p.column)] : nullptr;
    const bool srcSet = ymseq::trackerRowSet(l, ymseq::TrackerRow::Src, s);
    const int src = l.get(ymseq::trackerRowModel(ymseq::TrackerRow::Src), s);
    out.push_back({std::string("SRC : ") + (srcSet ? kSrcShort[size_t(std::clamp(src, 0, 8))] : "..."),
                   at && *at == ymseq::TrackerRow::Src, w16("SRC : TNE")});
    // The commands, every one; the cursor on an empty effect column: "...".
    const std::vector<uint16_t> cmds = ymseq::trackerCmds(hl, hs, cmdSkip(t, s));
    // The CH column: the channel the Digidrum track plays at this line.
    if (chColumn(t)) out.push_back({"CH : " + chText(t, s), p.field == TrackerField::Ch, w16("CH : C16")});
    const bool onFx = p.field == TrackerField::FxLetter || p.field == TrackerField::FxHi || p.field == TrackerField::FxLo;
    out.push_back({"CMD :", false});
    for (size_t j = 0; j < cmds.size(); ++j)
        out.push_back({ymseq::trackerCmdText(cmds[j]), onFx && int(j) == p.column, 0, false});
    if (cmds.empty() || (onFx && p.column >= int(cmds.size()))) out.push_back({"...", onFx, 0, false});
    if (!chord.empty()) out.push_back({chord, p.field == TrackerField::Voice});
    // The help of the field: the command in words, or how one is typed.
    if (const std::string help = fieldHelp(); !help.empty() && onFx) out.push_back({help, false});
    // The other Piano Roll rows with a value, and the one under the cursor.
    for (int k = 0; k < ymseq::kTrackerRows; ++k) {
        const auto r = ymseq::TrackerRow(k);
        const bool cur = at && *at == r;
        if (r == ymseq::TrackerRow::Src || !ymseq::trackerRowOn(r, dr) || (!ymseq::trackerRowSet(l, r, s) && !cur))
            continue;
        out.push_back({std::string(ymseq::trackerRowName(r)) + " : " + rowWords(l, r, s), cur});
    }
    // The curves of the track at this line, or why they are not shown.
    if (const auto autos = autoParams(t); !autos.empty()) {
        if (!autoX(s)) {
            out.push_back({gemui::uiString("Curves: the Song entry shown does not play this pattern"), false});
        } else {
            for (const int a : autos) {
                const ymseq::AutoLane* lane = proj().song.lane(a);
                const plugin::ParamSpec& spec = plugin::paramSpec(a);
                const bool stepped = spec.kind == plugin::ParamKind::Bool || spec.kind == plugin::ParamKind::Choice;
                char buf[32];
                // The decimal point whatever the locale.
                const double val = plugin::clampToSpec(spec, lane->valueAt(*autoX(s), stepped));
                std::snprintf(buf, sizeof buf, "%s", gemui::formatDecimal("%g", val).c_str());
                out.push_back({gemui::uiString(std::string(spec.name)) + " " + buf, false});
            }
        }
    }
    if (s >= n) out.push_back({gemui::uiString("Beyond the track's own length: not played"), false});
    return out;
}

std::string TrackerWindow::columnLabels(int t) const {
    std::string out(size_t(std::max(0, trackChars(t))), ' ');
    const auto put = [&out](int at, std::string_view text) {
        for (size_t i = 0; i < text.size() && at + int(i) < int(out.size()); ++i) out[size_t(at) + i] = text[i];
    };
    const int nc = noteChars(), nv = voiceColumns(t), b = (nc + 1) * nv;
    put(0, latin() ? "Note" : "Not");
    if (collapsed(t)) return out;  // a collapsed track shows its note column only
    for (int j = 0; j < nv; ++j) put((nc + 1) * (j + 1), "V" + std::to_string(j + 2));
    const int i = insChars(t) - 4;  // no INS on the Digidrum track
    if (i == 0) put(nc + 1 + b, "Ins");
    const int cw = chChars(t), e = cw > 0 ? cw + 1 : 0;  // CH
    if (cw > 0) put(nc + 5 + i + b, "CH");
    put(nc + 5 + i + b + e, "V");
    const int fx = fxColumns(t);
    for (int j = 0; j < fx; ++j) put(nc + 7 + i + e + 4 * j + b, "Fx" + std::to_string(j + 1));
    const auto rows = rowColumns(t);
    for (size_t j = 0; j < rows.size(); ++j)
        put(nc + 7 + i + e + 4 * fx + 4 * int(j) + b, ymseq::trackerRowName(rows[j]));
    const auto autos = autoParams(t);
    for (size_t j = 0; j < autos.size(); ++j)
        put(nc + 7 + i + e + 4 * fx + 4 * int(rows.size() + j) + b, autoLabel(autos[j]));
    return out;
}

int TrackerWindow::autoChar(int t) const {
    if (autoParams(t).empty()) return -1;
    const int nc = noteChars(), b = (nc + 1) * voiceColumns(t), cw = chChars(t);
    return nc + 3 + insChars(t) + (cw > 0 ? cw + 1 : 0) + 4 * fxColumns(t) + 4 * int(rowColumns(t).size()) + b;
}

std::string TrackerWindow::tipOf(int t, int s) const {
    const ymseq::Lane& l = proj().cur().lane(t);
    std::string tip = headName(t) + ", line " + std::to_string(s + 1);
    if (digiHitAt(t, s)) {  // Merge Digi: the hit shown, the note under it
        const int d = digiTrackOf(t);
        tip += "\nDigidrum: pad " + std::to_string(std::clamp(int(proj().cur().lane(d).pat[u(s)]), 0, 7) + 1);
        if (ymseq::trackerNoteAt(l, s, laneLength(t, nullptr), drum(t)) == ymseq::TrackerNote::Note)
            tip += "\nNote: " + ymseq::absNoteName(ymseq::absoluteNote(l, 1, s, proj().tracks[u(t)].octave),
                                                  latin() ? ymseq::NoteNames::Latin : ymseq::NoteNames::English);
    }
    const std::vector<uint16_t> cmds = ymseq::trackerCmds(l, s);
    if (!cmds.empty()) {
        tip += "\nCommands:";
        for (uint16_t c : cmds) tip += " " + ymseq::trackerCmdText(c);
    }
    const auto rows = ymseq::trackerOtherRows(l, s, drum(t));
    if (!rows.empty()) {
        tip += "\nPiano Roll rows:";
        for (std::string_view r : rows) tip += " " + std::string(r);
    }
    if (const int r = repeatOf(t, s); r >= 0)
        tip += "\nRepeat of line " + std::to_string(r + 1) + " (own loop of " + std::to_string(trackLength(t)) +
               " lines)";
    else if (s >= trackLength(t))
        tip += "\nBeyond the track's own length: not played";
    return tip;
}

// ------------------------------------------------------------------------------------------- editing

// An undo step only for an edit that changes the pattern: one that changes nothing (a digit the command refuses, the
// same value typed again) keeps the Redo steps.
bool TrackerWindow::editCursor(const std::function<bool(ymseq::LaneEditor&, ymseq::Lane&)>& fn) {
    // The INS, VOL or an effect of a merged hit: the Digidrum track's lane, as the hit's note (typeDigiPad).
    if (const int d = fieldTrack(); d != cursorTrack()) {
        const ymseq::EditContext ctx = contextOf(d);
        bool result = false;
        editTracks([&](ymseq::Pattern& p) {
            ymseq::Lane& l = p.edit(d);
            ymseq::LaneEditor ed(l, ctx);
            result = fn(ed, l);
        });
        return result;
    }
    m_.seq_.armUndo();
    return m_.seq_.editLane(fn);
}

// Several tracks of the current pattern changed in one edit; one undo step only when the pattern changed.
void TrackerWindow::editTracks(const std::function<void(ymseq::Pattern&)>& fn) {
    SeqWindow& q = m_.seq_;
    UndoEntry before = q.patternEntry(proj().current);
    q.edit([&fn](plugin::NonParamState& st) {
        ymseq::Pattern& p = st.seq.cur();
        fn(p);
        p.compact();
    });
    if (!(before == q.patternEntry(proj().current))) q.ses().undo.push(std::move(before));
}

void TrackerWindow::moveTo(int track, int row, int field) {
    const int fromTrack = cursorTrack(), fromRow = cursorRow();
    moveCursor(track, row, field);
    auditionMove(fromTrack, fromRow);
}

// The Audition menu: Off, Track or Row, at the right of the toolbar.
void TrackerWindow::auditionMenu() {
    int at = 0;
    std::vector<gemui::MenuItem> items = auditionItems(&at);
    for (gemui::MenuItem& it : items) it.checkable = it.marked = false;  // a pop-up: the choice under the button
    m_.trackPopup(audBtn_, std::move(items), at);
}

std::vector<gemui::MenuItem> TrackerWindow::auditionItems(int* at) {
    const std::string now = m_.host_.preference("trackerAudition", "off");
    std::vector<gemui::MenuItem> items;
    for (const auto& [label, value] : {std::pair{"Off", "off"}, {"Track", "track"}, {"Row", "row"}}) {
        if (now == value && at) *at = int(items.size());
        gemui::MenuItem it;
        it.label = label;
        it.checkable = true;
        it.marked = now == value;
        it.pick = [this, v = std::string(value)] {
            m_.host_.setPreference("trackerAudition", v);
            refreshBar();
        };
        items.push_back(std::move(it));
    }
    return items;
}

// Heard on the move (Indus, 06/12/2026 19:32-19:34): stopped, the cursor on another line plays the note of its
// track (Track, also onto another track) or of every track (Row) that starts there.
void TrackerWindow::auditionMove(int fromTrack, int fromRow) {
    const std::string mode = m_.host_.preference("trackerAudition", "off");
    if (mode == "off" || playing_ || m_.seq_.playing()) return;
    const int s = cursorRow();
    if (mode == "track") {
        if (s != fromRow || cursorTrack() != fromTrack) auditionStep(cursorTrack(), s);
    } else if (mode == "row" && s != fromRow) {
        for (int t = 0; t < voices(); ++t) auditionStep(t, s);
    }
}

// The note that starts at line s of track t (not a line held from the one before, nor one past the track's length): its
// pitch, its instrument (INS) and its VOL, through the track's channel as the sequencer plays it.
void TrackerWindow::auditionStep(int t, int s) {
    if (t < 0 || t >= ymseq::kTracks || s < 0 || s >= ymseq::kSteps || s >= trackLength(t)) return;
    const ymseq::Lane& l = proj().cur().lane(t);
    if (l.pat[size_t(s)] < 0 || ymengine::seqHeldAt(l, s)) return;
    const int oct = proj().tracks[u(t)].octave;
    const int note = drum(t) ? (oct + 1) * 12 + l.pat[size_t(s)] : ymseq::absoluteNote(l, 1, s, oct);
    const int vol = std::min<int>(l.vol[size_t(s)], 15);
    if (note < 0 || note > 127 || vol <= 0) return;
    const int velocity = (vol * 127 + 7) / 15;
    if (const int ins = l.ins[size_t(s)]; ins > 0)
        m_.host_.seqCommand(Host::SeqCommand::InsPreview, t, note, ins | velocity << 16);
    else m_.host_.seqCommand(Host::SeqCommand::Preview, t, note, velocity);
}

void TrackerWindow::moveCursor(int track, int row, int field) {
    track = std::clamp(track, 0, voices() - 1);
    if (mergeHost(track) >= 0) {  // a merged Digidrum column: the next shown track the way the cursor went
        const int dir = track < cursorTrack() ? -1 : 1;
        const int n = nextColumn(track - dir, dir);
        if (n >= 0) {
            track = n;
        } else {
            // None that way (B-3): the cursor stays in its column, on its field. It went to the host of the
            // hidden column, which is behind it: Right at the end of the last column jumped back to it.
            track = cursorColumn();
            field = cursorField();
        }
    }
    ses().trackerRow = std::clamp(row, 0, std::max(0, steps() - 1));
    ses().trackerField = std::clamp(field, 0, fields(track) - 1);
    gatTyped_.reset();
    if (track != cursorTrack()) m_.focusTrack(track);  // refreshes the windows, this one included
    ensureVisible();
    refreshBar();
    grid_.repaint();
}

void TrackerWindow::advance() {
    const int n = std::max(1, steps());
    ses().trackerRow = (cursorRow() + editStep()) % n;
    ensureVisible();
    refreshInsNum();  // onto a hit of a merged Digidrum track, or off it
    grid_.repaint();
}

// After Delete in Edit (Indus, 26/11/2026 10:19): the cursor goes to the next value at its right on the same
// line of the column; only when nothing is left there does it go down by the edit step, onto the column's first field.
// here: the field itself first (a merged hit cleared shows the note under it).
void TrackerWindow::advanceCleared(bool here) {
    const int t = cursorTrack(), s = cursorRow(), f = ses().trackerField;
    const std::string cell = cellText(t, s, nullptr);
    for (int k = here ? f : f + 1; k < fields(t); ++k) {
        const int from = fieldChar(t, k), to = std::min<int>(from + fieldWidth(t, k), int(cell.size()));
        for (int i = std::max(0, from); i < to; ++i)
            if (cell[u(i)] != '.' && cell[u(i)] != ' ') {
                ses().trackerField = k;
                refreshBar();
                refreshInsNum();
                grid_.repaint();
                return;
            }
    }
    ses().trackerField = 0;
    advance();
    refreshBar();
}

int TrackerWindow::instrumentTrack() const {
    const int t = cursorTrack();
    // Any column of the chip that shows the hit (a sample with a channel of its own, B-6), not only the host's
    // (T-1.2): digiHitAt says whether the hit shows in this column.
    if (const int d = digiTrackOf(t); d >= 0 && curPos().field == TrackerField::Note && digiHitAt(t, cursorRow()))
        return d;
    return fieldTrack();  // the INS, VOL or an effect of a merged hit: the Digidrum track's
}

void TrackerWindow::refreshInsNum() { m_.showInstrumentNumber(insNum_, instrumentTrack()); }

// ------------------------------------------------------------------------------------------- Session
// Indus, 25/11/2026 09:17 (« Tu implémentes tout ce que tu as proposé »): the Tracker for Session, T1 to T4.

bool TrackerWindow::sessionMode() const { return m_.seq_.sessionMode(); }

int TrackerWindow::columnClip(int t) const {
    const int cur = proj().current;
    if (!sessionMode() || t == cursorColumn() || t < 0 || t >= ymseq::kTracks) return cur;
    // The clips of the status this window was given (T-1.4): the Session window takes the status after it,
    // its clips were those of the status before, and a clip only queued was never caught up.
    if (!miniSession_) return cur;
    const int play = miniClip_[size_t(t)], next = miniNext_[size_t(t)];
    const auto ok = [this](int p) { return p >= 0 && p < ymseq::kPatterns && proj().used[size_t(p)]; };
    if (m_.seq_.sessionOn_ && ok(play)) return play;
    if (ok(next)) return next;
    return cur;
}

const ymseq::Pattern* TrackerWindow::columnPattern(int t) const {
    const int p = columnClip(t);
    return p == proj().current ? nullptr : &proj().patterns[size_t(p)];
}

void TrackerWindow::typeNote(int row) {
    const int s = editRow(), t = cursorTrack();
    const TrackerPos p = curPos();
    const int v = p.field == TrackerField::Voice ? p.column + 2 : 1;
    m_.seq_.armChan();
    const int ins = v > 1 ? 0 : m_.writeIns(t);  // Write INS: the root only
    editCursor([s, row, v, ins](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        if (v > 1) ymseq::trackerWriteVoice(ed, l, s, v, row);
        else ymseq::trackerWriteNote(ed, l, s, row);
        if (ins) l.ins[size_t(s)] = uint16_t(ins);
        return true;
    });
    const int trackOct = proj().tracks[u(t)].octave;
    // The note heard is the one written: under Snap, brought into the scale (the row typed before).
    int note = (trackOct + 1) * 12 + row;
    if (!drum(t))
        if (const int a = ymseq::absoluteNote(proj().cur().lane(t), v, s, trackOct); a >= 0) note = a;
    m_.seq_.previewNote(drum(t) ? std::clamp(row, 0, 7) : note);
    advance();
}

void TrackerWindow::typeOff(bool next) {
    const int s = editRow();
    const TrackerPos p = curPos();
    const int v = p.field == TrackerField::Voice ? p.column + 2 : 1;
    editCursor([s, v](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        return v > 1 ? ymseq::trackerVoiceOff(ed, l, s, v) : ymseq::trackerWriteOff(ed, l, s);
    });
    if (next) advance();
    else grid_.repaint();
}

bool TrackerWindow::typeHex(int d) {
    const int s = editRow();
    const TrackerPos p = curPos();
    const int field = cursorField();
    bool ok = true;
    switch (p.field) {
    case TrackerField::InsHi:
    case TrackerField::InsMid:
    case TrackerField::InsLo: {
        // Three hex digits, 001 to FFF; instrument 4096 (G00) is chosen from the INS menu.
        const int shift = p.field == TrackerField::InsHi ? 8 : p.field == TrackerField::InsMid ? 4 : 0;
        editCursor([s, d, shift](ymseq::LaneEditor&, ymseq::Lane& l) {
            const int v = std::min(int(l.ins[u(s)]), 0xFFF);
            const int w = (v & ~(15 << shift)) | d << shift;
            if (w == l.ins[u(s)]) return false;
            l.ins[u(s)] = uint16_t(w);
            return true;
        });
        // The digits from the left, then the next line, the cursor back on the first.
        if (shift) {
            ses().trackerField = field + 1;
            grid_.repaint();
        } else {
            ses().trackerField = field - 2;
            advance();
        }
        return true;
    }
    case TrackerField::Vol:
        // (an F typed on a held line shows and plays as an F: 15 there would be « nothing set »)
        editCursor([s, d](ymseq::LaneEditor&, ymseq::Lane& l) {
            ymengine::seqSetVol(l, s, d);
            return true;
        });
        advance();
        return true;
    case TrackerField::FxHi:
    case TrackerField::FxLo: {
        const bool hi = p.field == TrackerField::FxHi;
        const int col = p.column;
        const SeqCmd skip = cmdSkip(fieldTrack(), editRow());
        ok = editCursor([s, d, hi, col, skip](ymseq::LaneEditor&, ymseq::Lane& l) {
            const std::vector<uint16_t> cmds = ymseq::trackerCmds(l, s, skip);
            if (col >= int(cmds.size())) return false;
            // Only the digits that give a value of the command's kind.
            uint16_t c = cmds[u(col)];
            if (!ymseq::trackerCmdDigit(c, hi, d)) return false;
            l.setCmd(s, c);
            return true;
        });
        if (!ok) return false;
        if (hi) {
            ses().trackerField = field + 1;
            grid_.repaint();
        } else {
            ses().trackerField = field - 2;
            advance();
        }
        return true;
    }
    case TrackerField::Row: {
        // A Piano Roll row: the digit is the value; GAT takes up to three decimal digits on the same line.
        const auto rows = rowColumns(cursorTrack());
        if (p.column >= int(rows.size())) return false;
        const ymseq::TrackerRow r = rows[u(p.column)];
        const bool srcOff = m_.seq_.stepSound(s).gen == int(ymengine::Generator::Sid);
        if (r == ymseq::TrackerRow::Gat && d > 9) return true;  // a letter is no decimal digit: the value stays
        const bool first = !gatTyped_ || gatTyped_->first != cursorTrack() || gatTyped_->second != s;
        editCursor([s, r, d, srcOff, first](ymseq::LaneEditor&, ymseq::Lane& l) {
            if (r == ymseq::TrackerRow::Gat && first) l.gat[u(s)] = 0;  // the first digit starts the value again
            ymseq::trackerRowDigit(l, r, s, d, srcOff);
            return true;
        });
        // GAT in decimal: the cursor stays while one more digit can still give 100 or less.
        if (r == ymseq::TrackerRow::Gat && proj().cur().lane(cursorTrack()).gat[u(s)] * 10 <= 100) {
            gatTyped_ = std::make_pair(cursorTrack(), s);
            grid_.repaint();
        } else {
            gatTyped_.reset();
            advance();
        }
        return true;
    }
    default: return false;
    }
}

bool TrackerWindow::typeLetter(char32_t letter) {
    const TrackerPos p = curPos();
    // CH: A, B or C writes the Hxx of the line (H00, H01, H02), one undo step.
    if (p.field == TrackerField::Ch) {
        const char32_t up = letter >= U'a' && letter <= U'z' ? letter - 0x20 : letter;
        if (up < U'A' || up > U'C') return false;
        const int s = editRow(), v = int(up - U'A');
        if (chPlayed(fieldTrack(), s) < 0) return false;  // only on a hit
        editCursor([e = chEdit(fieldTrack(), s, v)](ymseq::LaneEditor&, ymseq::Lane& l) { return e(l); });
        advance();
        return true;
    }
    // The letter sets the kind of the effect: on its own field, or on the digits of an empty column.
    const bool digits = p.field == TrackerField::FxHi || p.field == TrackerField::FxLo;
    if (p.field != TrackerField::FxLetter && !digits) return false;
    const SeqCmd skip = cmdSkip(fieldTrack(), editRow());
    if (digits && p.column < int(ymseq::trackerCmds(proj().cur().lane(fieldTrack()), editRow(), skip).size())) return false;
    SeqCmd k = ymseq::trackerCmdOf(letter);
    if (k == SeqCmd::None && letter >= U'a' && letter <= U'z') k = ymseq::trackerCmdOf(letter - 0x20);
    if (k == SeqCmd::None && letter >= U'A' && letter <= U'Z') k = ymseq::trackerCmdOf(letter + 0x20);
    if (k == SeqCmd::None) return false;  // no command of the Tracker has that letter
    if (k == skip) return false;  // Hxx on the Digidrum track: its CH column
    const int s = editRow(), col = p.column;
    editCursor([s, col, k, skip](ymseq::LaneEditor&, ymseq::Lane& l) {
        const std::vector<uint16_t> cmds = ymseq::trackerCmds(l, s, skip);
        // The parameter of the command the column held stays; a kind already written keeps its own.
        int v = col < int(cmds.size()) ? ymengine::seqCmdParam(cmds[u(col)]) : 0;
        if (const uint16_t same = l.cmdAt(k, s)) v = ymengine::seqCmdParam(same);
        const auto [lo, hi] = ymseq::trackerCmdRange(k);  // within the values of the kind
        ymseq::trackerSetCmd(l, s, col, ymengine::seqCmd(k, std::clamp(v, lo, hi)), skip);
        return true;
    });
    // The column of the command written (the kinds keep their order) and its high digit.
    const std::vector<uint16_t> cmds = ymseq::trackerCmds(proj().cur().lane(fieldTrack()), s, skip);
    int at = col;
    for (size_t j = 0; j < cmds.size(); ++j)
        if (ymengine::seqCmdKind(cmds[j]) == k) at = int(j);
    at = std::min(at, fxColumns(cursorTrack()) - 1);
    ses().trackerField = indexOf(cursorTrack(), {TrackerField::FxHi, at});
    grid_.repaint();
    return true;
}

void TrackerWindow::clearField() {
    const int s = editRow();
    const TrackerPos p = curPos();
    const SeqCmd skip = cmdSkip(fieldTrack(), editRow());
    editCursor([this, s, p, skip](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        switch (p.field) {
        case TrackerField::Ch:  // its Hxx: the channel of the line above, or of the settings
            if (!l.cmdAt(SeqCmd::DigiChannel, s)) return false;
            l.clearCmd(SeqCmd::DigiChannel, s);
            return true;
        case TrackerField::Note: return ymseq::trackerClearNote(ed, l, s);
        case TrackerField::Voice: return ymseq::trackerClearVoice(ed, l, s, p.column + 2);
        case TrackerField::InsHi:
        case TrackerField::InsMid:
        case TrackerField::InsLo: l.ins[u(s)] = 0; return true;
        case TrackerField::Vol: l.vol[u(s)] = 15; return true;
        case TrackerField::Row: {
            const auto rows = rowColumns(cursorTrack());
            if (p.column >= int(rows.size())) return false;
            l.set(ymseq::trackerRowModel(rows[u(p.column)]), s, 0);
            return true;
        }
        default: ymseq::trackerSetCmd(l, s, p.column, 0, skip); return true;
        }
    });
    grid_.repaint();  // the cursor stays
}

void TrackerWindow::clearStep() {
    const int s = editRow();
    editCursor([s](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        ymseq::trackerClearNote(ed, l, s);
        const uint8_t tie = l.tie[u(s)];  // the note before may hold through the step
        l.clearStep(s);
        l.tie[u(s)] = tie;
        ymseq::trackerTidyTies(l, ed.length());
        return true;
    });
    grid_.repaint();  // the cursor stays
}

void TrackerWindow::insertStep() {
    const int s = cursorRow();
    editCursor([s](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        ymseq::trackerInsertStep(ed, l, s);
        return true;
    });
    grid_.repaint();
}

void TrackerWindow::deleteStep() {
    // Backspace: the step above the cursor goes, the cursor with the steps after it.
    const int s = cursorRow();
    if (s <= 0) return;
    editCursor([s](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        ymseq::trackerDeleteStep(ed, l, s - 1);
        return true;
    });
    ses().trackerRow = s - 1;
    ensureVisible();
    grid_.repaint();
}

// The block from the anchor to the cursor (or to the end fixed by Alt+E); ^A and Select give whole tracks.
std::optional<TrackerWindow::Block> TrackerWindow::block() const {
    if (!anchor_) return std::nullopt;
    const int t = blockEnd_ ? blockEnd_->first : cursorTrack(), s = blockEnd_ ? blockEnd_->second : cursorRow();
    if (anchor_->first == t && anchor_->second == s && !selectAll_) return std::nullopt;
    if (selectAll_ == 2) return Block{t, t, 0, steps() - 1};
    Block b{std::min(anchor_->first, t), std::max(anchor_->first, t), std::min(anchor_->second, s),
            std::max(anchor_->second, s)};
    if (selectAll_ == 1) b = Block{0, voices() - 1, 0, steps() - 1};
    // T-1.1: in Session, the columns that show another clip than the one edited left out of the block (its
    // operations read and write the current pattern): the block keeps the columns on either side of the cursor's
    // that show the clip edited. Claude's choice PROPOSED.
    if (sessionMode()) {
        const int cur = proj().current, c = std::clamp(cursorColumn(), b.t1, b.t2);
        const auto shows = [&](int k) { return mergeHost(k) >= 0 || columnClip(k) == cur; };
        int lo = c, hi = c;
        while (lo > b.t1 && shows(lo - 1)) --lo;
        while (hi < b.t2 && shows(hi + 1)) ++hi;
        b.t1 = lo;
        b.t2 = hi;
    }
    return b;
}

// The tracks a block edits, in order (B-7): the columns of t1 to t2, each followed by the Digidrum track
// merged into it. A block over A, B and C now takes the hits its columns show, and a paste never writes a voice's
// data into a hidden Digidrum column.
std::vector<int> TrackerWindow::blockTracks(const Block& b) const {
    std::vector<int> out;
    for (int t = std::max(0, b.t1); t <= b.t2 && t < voices(); ++t) {
        if (mergeHost(t) >= 0) continue;  // shown in its host's column: taken with it
        out.push_back(t);
        if (const int d = digiOf(t); d >= 0) out.push_back(d);
    }
    return out;
}

void TrackerWindow::copyBlock(bool cut) {
    const Block b = block().value_or(Block{cursorTrack(), cursorTrack(), cursorRow(), cursorRow()});
    std::vector<ymseq::BlockClip> clip;
    // What each entry is, a column or the Digidrum track merged into it (N-A2): the paste pairs them again
    // and never writes one kind into the other.
    clipDigi_.clear();
    for (const int t : blockTracks(b)) {
        ymseq::Lane l = proj().cur().lane(t);
        ymseq::LaneEditor ed(l, contextOf(t));
        clip.push_back(ed.blockCopy(b.s1, b.s2, std::nullopt));
        clipDigi_.push_back(mergeHost(t) >= 0 ? uint8_t(1) : uint8_t(0));
    }
    ses().trackerClip = std::move(clip);
    if (cut) clearBlock();
}

void TrackerWindow::clearBlock() {
    const Block b = block().value_or(Block{cursorTrack(), cursorTrack(), cursorRow(), cursorRow()});
    const std::vector<int> tracks = blockTracks(b);
    std::vector<ymseq::EditContext> ctx;
    for (const int t : tracks) ctx.push_back(contextOf(t));
    editTracks([&](ymseq::Pattern& p) {
        for (size_t i = 0; i < tracks.size(); ++i) {
            ymseq::Lane& l = p.edit(tracks[i]);
            ymseq::LaneEditor ed(l, ctx[i]);
            ed.blockClear(b.s1, b.s2, std::nullopt);
            ymseq::trackerTidyTies(l, ed.length());
        }
    });
    grid_.repaint();
}

// The tracks a paste of `entries` clipboard entries writes, from the cursor's column: the columns, each with the
// Digidrum track merged into it, walked as copyBlock walks them (B-7, O-B9). Each entry goes to a
// track of its own kind (N-A2): a column's lane never into a merged Digidrum track, a Digidrum lane never
// into a YM voice. The walk stops at the first destination of the other kind, and when the shape of the clipboard is
// not known (one read back from a saved state) no Digidrum track is written, as earlier.
std::vector<int> TrackerWindow::pasteTracks(size_t entries) const {
    const std::vector<int> dest = blockTracks({cursorColumn(), voices() - 1, 0, 0});
    const bool shape = clipDigi_.size() == entries;
    std::vector<int> out;
    for (size_t i = 0; i < entries && i < dest.size(); ++i) {
        const bool digi = shape && clipDigi_[i] != 0;
        if (digi != (mergeHost(dest[i]) >= 0)) break;
        // In Session, nor into a column that shows another clip than the one edited (as T-1.1, 61).
        if (sessionMode() && mergeHost(dest[i]) < 0 && columnClip(dest[i]) != proj().current) break;
        out.push_back(dest[i]);
    }
    return out;
}

void TrackerWindow::pasteBlock(bool mix) {
    if (!ses().trackerClip || ses().trackerClip->empty()) return;
    const std::vector<ymseq::BlockClip> clip = *ses().trackerClip;
    const int s = cursorRow();
    const std::vector<int> tracks = pasteTracks(clip.size());
    std::vector<ymseq::EditContext> ctx;
    for (const int t : tracks) ctx.push_back(contextOf(t));
    editTracks([&](ymseq::Pattern& p) {
        for (size_t i = 0; i < tracks.size(); ++i) {
            ymseq::Lane& l = p.edit(tracks[i]);
            ymseq::LaneEditor ed(l, ctx[i]);
            if (mix)
                ed.blockMix(s, clip[i]);
            else
                ed.blockPaste(s, clip[i]);
            ymseq::trackerTidyTies(l, ed.length());
        }
    });
    grid_.repaint();
}

void TrackerWindow::blockInstrument() {
    // Alt+I: the notes of the block, or of the cursor's line, and the INS already written there take the
    // instrument of the cursor's track (Instrument in the bar); none, their INS is emptied.
    const Block b = block().value_or(Block{cursorTrack(), cursorTrack(), cursorRow(), cursorRow()});
    const int ins = std::clamp(m_.trackInstrument(cursorTrack()), 0, ymseq::kInstrumentMax);
    editTracks([&](ymseq::Pattern& p) {
        for (int t = b.t1; t <= b.t2; ++t) {
            if (!p.lanes[u(t)]) continue;
            ymseq::Lane& l = p.edit(t);
            for (int s = b.s1; s <= b.s2 && s < ymseq::kSteps; ++s)
                if (l.pat[u(s)] >= 0 || l.get(ymseq::Row::Ins, s) != 0) l.set(ymseq::Row::Ins, s, ins);
        }
    });
    grid_.repaint();
}

void TrackerWindow::blockSpread(bool expand) {
    // Alt+G / Alt+S (Indus, 12/11/2026 19:54): the block's lines twice as far apart or twice as close, as Expand
    // and Shrink in FastTracker 2 and OpenMPT; without a block, from the cursor to the end of the track.
    // The Digidrum hits merged into the block's columns move with their notes (Indus, 25/11/2026 11:07,
    // N-A4), as copy and clear take them (B-7).
    const Block b = block().value_or(Block{cursorColumn(), cursorColumn(), cursorRow(), steps() - 1});
    const std::vector<int> tracks = blockTracks(b);
    std::vector<ymseq::EditContext> ctx;
    for (const int t : tracks) ctx.push_back(contextOf(t));
    editTracks([&](ymseq::Pattern& p) {
        for (size_t i = 0; i < tracks.size(); ++i) {
            const int t = tracks[i];
            if (!p.lanes[u(t)]) continue;
            ymseq::Lane& l = p.edit(t);
            ymseq::LaneEditor ed(l, ctx[i]);
            ymseq::trackerSpread(ed, l, b.s1, b.s2, expand);
        }
    });
    grid_.repaint();
}

namespace {
uint32_t nextSeed(uint32_t& seed, double now) {
    seed = seed ? seed * 1664525u + 1013904223u : uint32_t(now * 1000.0) ^ 0x9E3779B9u;
    return seed;
}
}  // namespace

void TrackerWindow::blockHumanize() {
    // Alt+H: the notes of the block, or of the cursor's line, a VOL of -2 to +2 and a Dxx of 0 to 2 ticks.
    const Block b = block().value_or(Block{cursorColumn(), cursorColumn(), cursorRow(), cursorRow()});
    uint32_t seed = nextSeed(seed_, m_.nowMs_);
    // The merged Digidrum hits too (N-A4): each track its own draw, as each column.
    editTracks([&](ymseq::Pattern& p) {
        for (const int t : blockTracks(b)) {
            if (!p.lanes[u(t)]) continue;
            ymseq::trackerHumanize(p.edit(t), b.s1, b.s2, seed + uint32_t(t));
        }
    });
    grid_.repaint();
}

void TrackerWindow::selectAll() {
    // ^A (Indus, 12/11/2026 18:13): the whole track of the cursor, as a double click on Select.
    anchor_ = std::make_pair(cursorTrack(), cursorRow());
    blockEnd_.reset();
    selectAll_ = 2;
    grid_.repaint();
}

void TrackerWindow::toggleMix(int t, bool solo) {
    if (t < 0 || t >= voices()) return;
    m_.toggleTrackMix(t, solo);
    refreshHeads();
}

void TrackerWindow::markBlock(bool end) {
    const auto here = std::make_pair(cursorTrack(), cursorRow());
    if (!end) {  // Alt+B: the start, the block from there to the cursor
        markBegin_ = here;
        anchor_ = here;
        blockEnd_.reset();
    } else {  // Alt+E: the end; the block stays while the cursor moves
        anchor_ = markBegin_.value_or(anchor_.value_or(here));
        blockEnd_ = here;
    }
    selectAll_ = 0;
    grid_.repaint();
}

void TrackerWindow::insertLine(bool remove) {
    const int s = cursorRow();
    if (remove && s <= 0) return;
    editTracks([this, s, remove](ymseq::Pattern& p) {
        for (int t = 0; t < voices(); ++t) {
            ymseq::Lane& l = p.edit(t);
            ymseq::LaneEditor ed(l, contextOf(t));
            if (remove) ymseq::trackerDeleteStep(ed, l, s - 1);
            else ymseq::trackerInsertStep(ed, l, s);
        }
    });
    if (remove) ses().trackerRow = s - 1;
    ensureVisible();
    grid_.repaint();
}

bool TrackerWindow::transposeKey(int semis) {
    // The block, or the note under the cursor (its voice column, otherwise the note of the line); percussion: none.
    const auto b = block();
    const int t1 = b ? b->t1 : cursorTrack(), t2 = b ? b->t2 : cursorTrack();
    bool any = false;
    m_.seq_.pushUndo();
    m_.seq_.edit([&](plugin::NonParamState& st) {
        ymseq::Pattern& p = st.seq.cur();
        for (int t = t1; t <= t2; ++t) {
            if (drum(t)) continue;
            const ymseq::Lane& r = p.lane(t);
            std::vector<ymseq::SelKey> keys;
            if (b) {
                for (int s = b->s1; s <= b->s2; ++s) {
                    if (r.pat[u(s)] >= 0) keys.push_back({s, 1});
                    for (int v = 2; v <= ymseq::kPolyMax; ++v)
                        if (r.vp(v, s) >= 0) keys.push_back({s, v});
                }
            } else {
                const TrackerPos fp = curPos();
                const int v = fp.field == TrackerField::Voice ? fp.column + 2 : 1;
                const int start = v == 1 ? ymseq::noteStartOf(r, cursorRow()) : ymseq::trackerVoiceStart(r, v, cursorRow());
                if (start >= 0) keys.push_back({start, v});
            }
            if (keys.empty()) continue;
            ymseq::Lane& l = p.edit(t);
            ymseq::LaneEditor ed(l, contextOf(t));
            any = ed.transposeSel(keys, semis) || any;
        }
        p.compact();
    });
    grid_.repaint();
    return any;
}

bool TrackerWindow::interpolateBlock() {
    const auto b = block();
    if (!b || b->s2 <= b->s1) return false;
    bool any = false;
    editTracks([&](ymseq::Pattern& p) {
        for (int t = b->t1; t <= b->t2; ++t) {
            ymseq::Lane l = p.lane(t);
            if (!ymseq::trackerInterpolate(l, b->s1, b->s2, drum(t))) continue;
            p.edit(t) = l;
            any = true;
        }
    });
    grid_.repaint();
    return any;
}

void TrackerWindow::setOctave(int o) {
    m_.host_.setPreference("trackerOctave", std::to_string(std::clamp(o, 0, 8)));
    refreshBar();
}

void TrackerWindow::setEditStep(int n) {
    m_.host_.setPreference("trackerStep", std::to_string(std::clamp(n, 0, 16)));
    refreshBar();
}

void TrackerWindow::setVoiceColumns(int t, int n) {
    if (t < 0 || t >= ymseq::kTracks) return;
    n = std::clamp(n, 0, ymseq::kExtraVoices);
    m_.seq_.edit([t, n](plugin::NonParamState& st) { st.seq.tracks[u(t)].voiceColumns = n; });
    refresh();
}

void TrackerWindow::setRowColumns(int t, int mask) {
    if (t < 0 || t >= ymseq::kTracks) return;
    mask &= (1 << ymseq::kTrackerRows) - 1;
    m_.seq_.edit([t, mask](plugin::NonParamState& st) { st.seq.tracks[u(t)].rowColumns = mask; });
    refresh();
}

bool TrackerWindow::unfoldVoices(int t, int s) {
    if (!chordColumns(t)) return false;
    const ymseq::Lane& l = proj().cur().lane(t);
    int need = 0;
    for (int v = 2; v <= ymseq::kPolyMax; ++v)
        if (l.vp(v, s) >= 0) need = v - 1;
    if (need <= voiceColumns(t)) return false;
    setVoiceColumns(t, need);
    return true;
}

bool TrackerWindow::unfoldRows(int t, int s) {
    int m = rowMask(t);
    for (ymseq::TrackerRow r : hiddenRows(t, s)) m |= 1 << int(r);
    const int cmds = int(ymseq::trackerCmds(proj().cur().lane(t), s, cmdSkip(t, s)).size());
    const bool fx = cmds > fxColumns(t);
    if (m == rowMask(t) && !fx) return false;
    if (m != rowMask(t)) setRowColumns(t, m);
    if (fx) setFxColumns(t, std::min(cmds, ymseq::kTrackerFxMax));  // the commands shown too
    return true;
}

bool TrackerWindow::typeMinus() {
    const TrackerPos p = curPos();
    if (p.field != TrackerField::Row) return false;
    const auto rows = rowColumns(cursorTrack());
    if (p.column >= int(rows.size()) || !ymseq::trackerRowSigned(rows[u(p.column)])) return false;
    const int s = editRow();
    const ymseq::TrackerRow r = rows[u(p.column)];
    editCursor([s, r](ymseq::LaneEditor&, ymseq::Lane& l) {
        ymseq::trackerRowNegate(l, r, s);
        return true;
    });
    grid_.repaint();
    return true;
}

namespace {
SeqLane seqLaneOf(ymseq::TrackerRow r) noexcept {
    using R = ymseq::TrackerRow;
    switch (r) {
    case R::Slt: return SeqLane::Slt;
    case R::Oct: return SeqLane::Oct;
    case R::Ton: return SeqLane::Ton;
    case R::Gen: return SeqLane::Fx;
    case R::Src: return SeqLane::Mix;
    case R::Sld: return SeqLane::Slide;
    case R::Crv: return SeqLane::Slc;
    case R::Cnd: return SeqLane::Cnd;
    case R::Rtg: return SeqLane::Rtg;
    case R::Gat: return SeqLane::Gat;
    case R::Pan: return SeqLane::Pnr;
    }
    return SeqLane::Vol;
}
}  // namespace

void TrackerWindow::rowMenu(int t, int s, int field) {
    const TrackerPos p = posOf(t, field);
    const auto rows = rowColumns(t);
    if (p.field != TrackerField::Row || p.column >= int(rows.size())) return;
    const ymseq::TrackerRow r = rows[u(p.column)];
    if (r == ymseq::TrackerRow::Sld) {  // a flag in the Piano Roll too: the click switches it
        editCursor([s](ymseq::LaneEditor&, ymseq::Lane& l) {
            l.slide[u(s)] = l.slide[u(s)] ? 0 : 1;
            return true;
        });
        grid_.repaint();
        return;
    }
    m_.seq_.openRowMenu(seqLaneOf(r), grid_.fieldRect(t, s, field), s);
}

// A click on a value of several characters (INS, an effect) puts the cursor on its first one, at the left (Indus,
// 13/11/2026 23:15): the instrument's high digit, the effect's letter, which sets its kind.
int TrackerWindow::firstChar(int t, int field) const {
    const TrackerPos p = posOf(t, field);
    if (p.field == TrackerField::InsMid || p.field == TrackerField::InsLo) return indexOf(t, {TrackerField::InsHi, 0});
    if (p.field == TrackerField::FxHi || p.field == TrackerField::FxLo)
        return indexOf(t, {TrackerField::FxLetter, p.column});
    return field;
}

void TrackerWindow::fxMenu(int t, int s, int field) {
    // Right click on an empty effect column (Indus, 13/11/2026 21:22): every
    // row and command of the Piano Roll in one menu (GAT, SLD, DLY, ENV, CMD...), those the step holds checked;
    // the pick opens the row's menu or box. A row the Tracker shows as a column is unfolded on the track, so that its
    // value is seen; a command goes to the effect columns.
    const gemui::Rect cell = grid_.fieldRect(t, s, field);
    // On a command set there (Indus, 13/11/2026 23:31): the box or menu the Piano Roll opens for it, its
    // own row's (ENV, DLY, LFO...) or the Commands box for the kinds of the CMD row.
    const TrackerPos p = posOf(t, field);
    const std::vector<uint16_t> cmds = ymseq::trackerCmds(proj().cur().lane(t), s, cmdSkip(t, s));
    if (p.column < int(cmds.size())) {
        const ymseq::Row r = ymseq::cmdRow(ymengine::seqCmdKind(cmds[u(p.column)]));
        if (!ymseq::isCmdBoxRow(r))
            for (int i = 0; i < kSeqLanes; ++i)
                if (laneRow(SeqLane(i)) == r || laneRow(SeqLane(i)) == ymseq::rowPartner(r)) {
                    m_.seq_.openRowMenu(SeqLane(i), cell, s);
                    return;
                }
        m_.seq_.armUndo();
        m_.seq_.askCmd(s);
        return;
    }
    m_.seq_.allRowsMenu(cell, s, [this, t](SeqLane l) {
        for (int r = 0; r < ymseq::kTrackerRows; ++r)
            if (seqLaneOf(ymseq::TrackerRow(r)) == l) {
                if (!(rowMask(t) & (1 << r))) setRowColumns(t, rowMask(t) | 1 << r);
                return;
            }
    });
}

// TIK: the Sxx of the line, on whichever track holds it (the first one), 0 if none.
int TrackerWindow::ticksAt(int s) const {
    const ymseq::Pattern& p = proj().cur();
    for (int t = 0; t < ymseq::kTracks; ++t)
        if (const uint16_t c = p.lane(t).cmdAt(ymengine::SeqCmd::Speed, s)) return ymengine::seqCmdParam(c);
    return 0;
}

void TrackerWindow::ticksMenu(const gemui::Rect& cell, int s, bool remove) {
    // Click: the Piano Roll's Ticks per line box, on the track that holds the line's Sxx, else the cursor's;
    // right click: the Sxx of the line taken out of every track.
    int holder = -1;
    for (int t = 0; t < ymseq::kTracks && holder < 0; ++t)
        if (proj().cur().lane(t).cmdAt(ymengine::SeqCmd::Speed, s)) holder = t;
    if (remove) {
        if (holder < 0) return;
        editTracks([s](ymseq::Pattern& p) {
            for (int t = 0; t < ymseq::kTracks; ++t)
                if (p.lane(t).cmdAt(ymengine::SeqCmd::Speed, s)) p.edit(t).clearCmd(ymengine::SeqCmd::Speed, s);
        });
        grid_.repaint();
        return;
    }
    if (holder >= 0 && holder != cursorTrack()) moveTo(holder, s, cursorField());
    else if (cursorRow() != s) moveTo(cursorTrack(), s, cursorField());
    m_.seq_.armUndo();
    m_.seq_.openCmdValue(cell, s, ymengine::SeqCmd::Speed);
}

// Right click on CH: channel A, B or C written on the line (its Hxx), the one played checked; Clear takes the
// line's Hxx away.
void TrackerWindow::chMenu(const gemui::Rect& cell, int t, int s) {
    if (!chColumn(t) || chPlayed(t, s) < 0) return;  // only on a hit
    const DigiCh now = digiChAt(t, s);
    std::vector<gemui::MenuItem> items;
    for (int v = 0; v < 3; ++v) {
        gemui::MenuItem m;
        m.label = std::string("Channel ") + char('A' + v);
        m.marked = chPlayed(t, s) == v;
        m.pick = [this, t, s, v] {
            editCursor([e = chEdit(t, s, v)](ymseq::LaneEditor&, ymseq::Lane& l) { return e(l); });
            grid_.repaint();
        };
        items.push_back(std::move(m));
    }
    items.push_back(gemui::MenuItem::separatorItem());
    gemui::MenuItem clear;
    clear.label = "Clear";
    clear.disabled = !now.own;
    clear.why = "No channel is written on this line";
    clear.pick = [this] { clearField(); };
    items.push_back(std::move(clear));
    gemui::MenuList::open(m_.desk_, std::move(items), -1,
                          gemui::Box{double(cell.x), double(cell.y), double(cell.w), double(cell.h)}, false);
}

void TrackerWindow::setFxColumns(int t, int n) {
    if (t < 0 || t >= ymseq::kTracks) return;
    n = std::clamp(n, 1, ymseq::kTrackerFxMax);
    m_.seq_.edit([t, n](plugin::NonParamState& st) { st.seq.tracks[u(t)].fxColumns = n; });
    refresh();
}

// ------------------------------------------------------------------------------------------- keys

bool TrackerWindow::takesInput() const {
    if (!isOpen() || !ses().stepRec || m_.player()) return false;
    if (m_.noteTo_ != 0) return m_.noteTo_ == 1;  // a keyboard given a window
    if (!m_.seq_.isOpen()) return true;
    // The Piano Roll open too: the one in front, the children being stacked from the back. Both loops read them from
    // the back before, so that the Tracker never took the notes with the Piano Roll open, which wrote them at its own
    // step (Indus, 02/12/2026).
    const auto& v = m_.children();
    for (auto it = v.rbegin(); it != v.rend(); ++it) {
        if (*it == this) return true;
        if (*it == &m_.seq_) return false;
    }
    return false;
}

// MIDI or screen key in Edit mode: written at the cursor (velocity to VOL 1-15), the keys held together forming a chord
// on the same line; the cursor then advances by the Edit step.
bool TrackerWindow::recordNote(int note, int velocity) {
    if (!takesInput()) return false;
    // Playing with Rec armed: the note goes to the line played, not the cursor.
    if ((ses().record || m_.seq_.hostRec_) && m_.seq_.playing()) return false;  // Capture host
    if (m_.iv(plugin::Global::Velocity) == 2) velocity = 127;  // Velocity Off
    const int vel = velocity;  // (each track's VOL below, Scaled or Subtracted: bug review 04/12/2026)
    auto rowOf = [this, note](int t) {
        return drum(t) ? ((note % 12) + 12) % 12 % 8 : note - (proj().tracks[u(t)].octave + 1) * 12;
    };
    m_.seq_.armChan();
    // A key pressed while others are held joins them as a chord, on the line of the first one.
    if (!held_.empty() && chordRow_ >= 0 && chordTrack_ >= 0 && chordRow_ < steps()) {
        if (std::find(held_.begin(), held_.end(), note) != held_.end()) return true;
        const int k = int(held_.size());  // 1 for the second key
        held_.push_back(note);
        const int t0 = chordTrack_, s = chordRow_;
        if (chordColumns(t0)) {
            // A polyphonic track: the voice columns of the track, as many shown as the chord needs.
            const int v = k + 1;
            if (v > ymseq::kPolyMax) return true;
            const int row = rowOf(t0);
            if (proj().tracks[u(t0)].voiceColumns < k)
                m_.seq_.edit([t0, k](plugin::NonParamState& st) { st.seq.tracks[u(t0)].voiceColumns = k; });
            m_.seq_.pushUndo();
            m_.seq_.edit([&](plugin::NonParamState& st) {
                ymseq::Lane& l = st.seq.cur().edit(t0);
                ymseq::LaneEditor ed(l, contextOf(t0));
                ymseq::trackerWriteVoice(ed, l, s, v, row);
            });
        } else if (!drum(t0)) {
            // Authentic 3ch, Multi-PSG YM tracks or a Monophonic track: the chord spread over the tracks after it,
            // the note tracks shown only: not a Digidrum track, nor one merged into a column (Indus, 26/11/2026 21:23,
            // choice 2).
            int t = -1;
            {
                int left = k;
                for (const int c : trackColumns())
                    if (c > t0 && c < voices() && !drum(c) && --left == 0) {
                        t = c;
                        break;
                    }
            }
            if (t < 0) return true;
            // In Session, not into a column that shows another clip: the note would go to a pattern not shown (T-1.1).
            if (columnClip(t) != proj().current) return true;
            const int row = rowOf(t);
            m_.seq_.pushUndo();
            m_.seq_.edit([&](plugin::NonParamState& st) {
                ymseq::Pattern& p = st.seq.cur();
                ymseq::Lane& l = p.edit(t);
                ymseq::LaneEditor ed(l, contextOf(t));
                ymseq::trackerWriteNote(ed, l, s, row);
                l.vol[u(s)] = uint8_t(m_.velocityVol(t, vel));
                p.compact();
            });
        }
        refresh();
        return true;
    }
    const int t = cursorTrack(), s = editRow();
    const int row = rowOf(t);
    const TrackerPos p = curPos();
    const int v = p.field == TrackerField::Voice ? p.column + 2 : 1;
    const uint8_t vol = uint8_t(m_.velocityVol(t, vel));
    editCursor([s, row, vol, v](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        if (v > 1) {
            ymseq::trackerWriteVoice(ed, l, s, v, row);
            return true;
        }
        ymseq::trackerWriteNote(ed, l, s, row);
        l.vol[u(s)] = vol;
        return true;
    });
    held_.assign(1, note);
    chordTrack_ = v > 1 ? -1 : t;  // a key written in a voice column starts no chord
    chordRow_ = s;
    advance();
    return true;
}

void TrackerWindow::recordRelease(int note) {
    held_.erase(std::remove(held_.begin(), held_.end(), note), held_.end());
    if (held_.empty()) chordTrack_ = chordRow_ = -1;
}

// Keys of the window in front: Ctrl and Alt shortcuts, F1-F8 octave, F9/F10 mute/solo, cursor moves (Shift: the block
// grows), Enter toggles Edit, Delete/Insert/Backspace, the keypad, then what is typed into the field under the cursor.
bool TrackerWindow::key(const gemui::KeyEvent& e) {
    using gemui::Key;
    const bool shift = e.mods.shift;
    if (const int h = mergeHost(cursorTrack()); h >= 0) m_.focusTrack(h);  // a hidden Digidrum column
    const int t = cursorTrack(), s = cursorRow(), f = cursorField();
    const bool editing = ses().stepRec;
    // INS, VOL, the effects and the rows are typed whatever the mode; the note columns only in Edit, where out of it the
    // keys play (Indus, 13/11/2026 11:41-11:55).
    const TrackerField onField = posOf(t, f).field;
    const bool valueField = onField != TrackerField::Note && onField != TrackerField::Voice;
    const bool writes = editing || valueField;
    auto select = [&](int nt, int ns, int nf) {
        // Shift: the block grows from where the cursor was; otherwise the block goes.
        if (shift) {
            if (!anchor_ || selectAll_) anchor_ = std::make_pair(t, s);
            selectAll_ = false;
            blockEnd_.reset();
        } else if (!blockEnd_) {  // a block marked with Alt+E stays
            anchor_.reset();
            selectAll_ = false;
        }
        moveTo(nt, ns, nf);
    };
    if (e.mods.ctrl && !shift && e.key == Key::Backspace) {  // ^Backspace: the step above goes
        if (editing) deleteStep();
        return true;
    }
    if (e.mods.ctrl) {
        // Shift + ^ is left to the generators, as in the Piano Roll.
        const int c = e.mods.shift ? 0 : e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
        switch (c) {
        case 'A': selectAll(); return true;
        case 'C': copyBlock(false); return true;
        case 'X': copyBlock(true); return true;
        case 'V': pasteBlock(); return true;
        // ^I: the values between the block's first and last lines drawn in a straight line
        case 'I': interpolateBlock(); return true;
        case 'D': clonePattern(); return true;  // ^D: the pattern cloned into the first free one
        case '1':
        case '2':
        case '3':
        case '4': setMark(c - '0'); return true;  // ^1 to ^4: a bookmark on the cursor's line
        case 'F':                                 // Follow on or off, its mode kept
            ses().trackerFollow = !ses().trackerFollow;
            refreshScroll();
            ensureVisible();
            refreshBar();
            grid_.repaint();
            return true;
        default: break;
        }
        if (!e.mods.shift && (e.key == Key::Up || e.key == Key::Down)) {  // the previous or next pattern
            m_.seq_.stepPattern(e.key == Key::Up ? -1 : 1);
            return true;
        }
        return false;
    }
    if (e.mods.alt) {  // Alt shortcuts of the trackers
        const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
        switch (c) {
        case 'B': markBlock(false); return true;
        case 'V': pasteBlock(true); return true;    // mix paste
        case 'I': blockInstrument(); return true;   // INS of the block set to the track's instrument
        case 'G': blockSpread(true); return true;   // the block's lines spread twice as far apart
        case 'S': blockSpread(false); return true;  // the block's lines brought twice as close
        case 'H': blockHumanize(); return true;     // humanize VOL and timing
        case 'E': markBlock(true); return true;
        case 'Q': transposeKey(shift ? 12 : 1); return true;
        case 'A': transposeKey(shift ? -12 : -1); return true;
        case 'F': findBox(); return true;  // find and replace
        case 'N':
            if (!findNext(findKind_, findText_, findWhere_)) m_.showMessage("Not found.", gemui::AlertIcon::Note);
            return true;
        case 'O': fadeBlock(shift); return true;  // fade out, Shift: fade in
        case 'K': volumeBox(); return true;
        case 'R': reverseBlock(); return true;  // the block backwards
        case 'P': pasteFlood(); return true;
        case 'L': gotoBox(); return true;         // go to line
        case 'W': renderToSample(); return true;  // render to a DMA sample
        case '1':
        case '2':
        case '3':
        case '4': jumpMark(c - '0'); return true;
        default: break;
        }
    }
    if (e.key == Key::Function && e.code >= 1 && e.code <= 8) {  // F1 to F8: the octave
        setOctave(e.code);
        return true;
    }
    if (e.key == Key::Function && (e.code == 9 || e.code == 10)) {  // F9 Mute, F10 Solo of the mixer
        toggleMix(t, e.code == 10);
        return true;
    }
    // The keypad's Del with Num Lock on, its decimal point: Delete, as the Tracker types no decimal point.
    const Key key = e.key == Key::Character && e.code == gemui::KeyEvent::kNumpadDecimal ? Key::Delete : e.key;
    // Delete clears what is under the cursor and leaves the cursor there (Indus, 04/12/2026 09:11
    // moved it on); Backspace clears it too, then goes to the previous field of the track's column (09:13).
    const auto clearHere = [&] {
        if (editing && !shift && curPos().field == TrackerField::Note && digiOf(t) >= 0 && digiHitAt(t, s))
            typeDigiPad(0);  // Merge Digi: the hit first, the note under it next (B-6)
        else if (editing) shift ? clearStep() : clearField();
        else if (valueField && !shift) clearField();
        else return false;
        ses().trackerRow = s;
        ses().trackerField = std::min(f, fields(t) - 1);
        refreshBar();
        refreshInsNum();
        grid_.repaint();
        return true;
    };
    switch (key) {
    case Key::Up: select(t, std::max(0, s - 1), f); return true;
    case Key::Down: select(t, std::min(steps() - 1, s + 1), f); return true;
    case Key::PageUp: select(t, std::max(0, s - 16), f); return true;
    case Key::PageDown: select(t, std::min(steps() - 1, s + 16), f); return true;
    case Key::Home: select(t, 0, f); return true;
    case Key::End: select(t, steps() - 1, f); return true;
    // The tracks walked are those that have a column (B-3): a merged Digidrum track is shown in its host's
    // column, so the cursor neither stops on it nor jumps over it to the column behind.
    case Key::Left: {
        const int nt = nextColumn(t, -1);
        if (shift) select(nt >= 0 ? nt : t, s, f);
        else if (f > 0) select(t, s, f - 1);
        else if (nt >= 0) select(nt, s, fields(nt) - 1);
        return true;
    }
    case Key::Right: {
        const int nt = nextColumn(t, 1);
        if (shift) select(nt >= 0 ? nt : t, s, f);
        else if (f < fields(t) - 1) select(t, s, f + 1);
        else if (nt >= 0) select(nt, s, 0);
        return true;
    }
    case Key::Tab: {
        if (e.mods.alt) return false;
        anchor_.reset();
        selectAll_ = false;
        const std::vector<int>& cols = trackColumns();
        if (!cols.empty()) {  // round the columns, the way Tab has always gone round the tracks
            const int n = int(cols.size());
            const int pos = (int(columnPos(cols, t)) + (shift ? -1 : 1) + n) % n;
            moveTo(cols[size_t(pos)], s, 0);
        }
        return true;
    }
    case Key::Enter:
        // T4: the scene clicked last in the grid of the session launched, until a click in the lines.
        if (!shift && !e.mods.ctrl && !e.mods.alt && orderOn_ && orderSession() && order_.sceneKeys &&
            order_.sceneSel >= 0) {
            m_.session_.launchScene(order_.sceneSel);
            return true;
        }
        edit_.onClick();
        return true;
    case Key::Escape:
        markBegin_.reset();
        blockEnd_.reset();
        if (!anchor_) return false;
        anchor_.reset();
        selectAll_ = false;
        grid_.repaint();
        return true;
    case Key::Delete:
        if (block()) clearBlock();
        else clearHere();
        return true;
    case Key::Insert:
        if (editing) shift ? insertLine(false) : insertStep();
        return true;
    case Key::Backspace:
        if (block()) clearBlock();
        else if (shift) {
            if (editing) insertLine(true);
        } else if (clearHere() && f > 0)
            select(t, s, f - 1);
        return true;
    case Key::Character: break;
    default: return false;
    }
    // Keypad: / * the octave, - + the edit step, whatever the mode.
    switch (e.code) {
    case gemui::KeyEvent::kNumpadDivide: setOctave(octave() - 1); return true;
    case gemui::KeyEvent::kNumpadMultiply: setOctave(octave() + 1); return true;
    case gemui::KeyEvent::kNumpadSubtract: setEditStep(editStep() - 1); return true;
    case gemui::KeyEvent::kNumpadAdd: setEditStep(editStep() + 1); return true;
    default: break;
    }
    if (!writes) return false;  // out of Edit, on a note column, the keys play and pick the patterns as before
    const TrackerPos p = posOf(t, f);
    // Merge Digi: the keypad's 1 to 8 write a hit of the Digidrum track, 0 clears it.
    // The ninth digit is taken too and does nothing: there are eight pads, and it wrote a note into the YM voice of
    // the merged column (B-14).
    if (p.field == TrackerField::Note && digiOf(t) >= 0 && e.code >= gemui::KeyEvent::kNumpad0 &&
        e.code <= gemui::KeyEvent::kNumpad0 + 9)
        return e.code <= gemui::KeyEvent::kNumpad0 + 8 ? typeDigiPad(e.code - gemui::KeyEvent::kNumpad0) : true;
    if (p.field == TrackerField::Row && e.ch == U'-') {
        typeMinus();
        return true;
    }
    if (p.field == TrackerField::Note || p.field == TrackerField::Voice) {
        const int k = trackerNoteKey(e, m_.keyLayout());
        if (k == kTrackerNoteOff) {
            typeOff();
            return true;
        }
        if (k < 0) return false;
        if (drum(t)) {
            typeNote(std::min(k, 7));
            return true;
        }
        const int abs = (octave() + 1) * 12 + k;
        typeNote(abs - (proj().tracks[u(t)].octave + 1) * 12);
        return true;
    }
    if (p.field == TrackerField::Ch) {  // A, B or C
        if (typeLetter(e.ch)) return true;
        return editing;
    }
    if (p.field == TrackerField::FxLetter) {
        const char32_t ch = e.ch;
        if (typeLetter(ch)) return true;
        return editing;  // a letter that is no command: refused in Edit, played out of it
    }
    // On the digits of an empty effect column, the first character typed is the letter of the effect.
    if ((p.field == TrackerField::FxHi || p.field == TrackerField::FxLo) && typeLetter(e.ch)) return true;
    const int d = trackerHexKey(e, m_.keyLayout());
    if (d >= 0) {
        typeHex(d);
        return true;
    }
    // In Edit the other characters do nothing in the value fields; out of it they play, as on the note columns.
    return editing;
}

// ------------------------------------------------------------------------------------------- tools

namespace {
// The lines and tracks of a find: the block (the cursor's field without one), the cursor's track, the whole
// pattern.
struct FindRange {
    int t1 = 0, t2 = 0, s1 = 0, s2 = 0;
};
}  // namespace

// Matches are parsed per column kind (ymseq::trackerParseMatch); the places searched follow `where`.
int TrackerWindow::replaceAll(ymseq::TrackerFindKind kind, const std::string& find, const std::string& with,
                              FindWhere where) {
    const auto f = ymseq::trackerParseMatch(kind, find);
    if (!f) return -1;
    std::optional<ymseq::TrackerMatch> to;
    if (!with.empty()) {
        to = ymseq::trackerParseMatch(kind, with);
        if (!to) return -1;
    }
    int count = 0;
    if (where == FindWhere::Song && !proj().song.empty()) {
        // Every pattern of the Song, once each, in one undo step (that of a change of every pattern).
        std::vector<int> pats;
        for (const ymseq::SongEntry& e : proj().song.entries)
            if (!e.special() && std::find(pats.begin(), pats.end(), e.pat) == pats.end()) pats.push_back(e.pat);
        std::array<ymseq::EditContext, ymseq::kTracks> ctx{};
        for (int t = 0; t < voices(); ++t) ctx[u(t)] = contextOf(t);
        UndoEntry probe;
        probe.kind = UndoEntry::Kind::Grid;
        UndoEntry before = m_.undoEntryLike(probe);
        bool changed = false;
        m_.seq_.edit([&](plugin::NonParamState& st) {
            for (int pt : pats) {
                if (pt < 0 || pt >= ymseq::kPatterns) continue;
                ymseq::Pattern& p = st.seq.patterns[u(pt)];
                for (int t = 0; t < voices(); ++t) {
                    if (!p.lanes[u(t)]) continue;
                    ymseq::Lane l = p.lane(t);
                    ymseq::EditContext c = ctx[u(t)];
                    c.length = st.seq.tracks[u(t)].length ? st.seq.tracks[u(t)].length : p.steps;
                    const int n = ymseq::trackerReplace(l, c, 0, p.steps - 1, *f, to);
                    if (!n) continue;
                    count += n;
                    if (!(l == p.lane(t))) {
                        p.edit(t) = l;
                        changed = true;
                    }
                }
                p.compact();
            }
        });
        if (changed) ses().undo.push(std::move(before));
    } else {
        FindRange r{0, voices() - 1, 0, steps() - 1};
        if (where == FindWhere::Block) {
            const Block b = block().value_or(Block{cursorColumn(), cursorColumn(), cursorRow(), cursorRow()});
            r = {b.t1, b.t2, b.s1, b.s2};
        } else if (where == FindWhere::Track) {
            r.t1 = r.t2 = cursorColumn();
        }
        // The columns with the Digidrum track merged into each (N-A4), as a block's copy takes them.
        const std::vector<int> tracks = blockTracks({r.t1, r.t2, r.s1, r.s2});
        std::vector<ymseq::EditContext> ctx;
        for (const int t : tracks) ctx.push_back(contextOf(t));
        editTracks([&](ymseq::Pattern& p) {
            for (size_t i = 0; i < tracks.size(); ++i) {
                const int t = tracks[i];
                if (!p.lanes[u(t)]) continue;
                ymseq::Lane l = p.lane(t);
                const int n = ymseq::trackerReplace(l, ctx[i], r.s1, r.s2, *f, to);
                if (!n) continue;
                count += n;
                p.edit(t) = l;
            }
        });
    }
    grid_.repaint();
    return count;
}

bool TrackerWindow::findNext(ymseq::TrackerFindKind kind, const std::string& find, FindWhere where) {
    const auto f = ymseq::trackerParseMatch(kind, find);
    if (!f) return false;
    FindRange r{0, voices() - 1, 0, steps() - 1};
    if (where == FindWhere::Block) {
        if (const auto b = block()) r = {b->t1, b->t2, b->s1, b->s2};
        else r.t1 = r.t2 = cursorColumn();
    } else if (where == FindWhere::Track) {
        r.t1 = r.t2 = cursorColumn();
    }
    // The columns with the Digidrum track merged into each (N-A4). A note find never matches a hit (a
    // Digidrum lane holds pads, trackerMatches); an INS, VOL or effect of a merged hit is found where the hit shows:
    // in the column that plays it (digiHitAt, B-6), otherwise its host's, the cursor on the Note field, since the
    // column shows the hit's P1-P8 alone (Claude's choice PROPOSED).
    const std::vector<int> tracks = blockTracks({r.t1, r.t2, r.s1, r.s2});
    const int n = r.s2 - r.s1 + 1;
    const int from = std::clamp(cursorRow(), r.s1, r.s2) - r.s1;
    const ymseq::Pattern& pat = proj().cur();
    for (int k = 1; k <= n; ++k) {
        const int s = r.s1 + (from + k) % n;
        for (int t : tracks) {
            const ymseq::Lane& l = pat.lane(t);
            if (mergeHost(t) >= 0) {
                if (!ymseq::trackerMatches(l, s, proj().tracks[u(t)].octave, drum(t), *f)) continue;
                int col = mergeHost(t);
                for (const int c : tracks)
                    if (mergeHost(c) < 0 && digiTrackOf(c) == t && digiHitAt(c, s, nullptr)) {
                        col = c;
                        break;
                    }
                const auto keep = block();
                if (!keep || where != FindWhere::Block) anchor_.reset();
                moveTo(col, s, 0);
                return true;
            }
            if (!ymseq::trackerMatches(l, s, proj().tracks[u(t)].octave, drum(t), *f)) continue;
            // The cursor on the column that holds it.
            int field = 0;
            switch (kind) {
            case ymseq::TrackerFindKind::Note: field = 0; break;
            case ymseq::TrackerFindKind::Ins:
                field = indexOf(t, {TrackerField::InsHi, 0});
                break;
            case ymseq::TrackerFindKind::Vol:
                field = indexOf(t, {TrackerField::Vol, 0});
                break;
            case ymseq::TrackerFindKind::Cmd: {
                const std::vector<uint16_t> cmds = ymseq::trackerCmds(l, s, cmdSkip(t, s));
                int j = 0;
                for (size_t i = 0; i < cmds.size(); ++i)
                    if (int(ymengine::seqCmdKind(cmds[i])) == f->value) j = int(i);
                field = indexOf(t, {TrackerField::FxLetter, std::min(j, fxColumns(t) - 1)});
                break;
            }
            }
            const auto keep = block();  // the block searched stays
            if (!keep || where != FindWhere::Block) anchor_.reset();
            moveTo(t, s, field);
            return true;
        }
    }
    return false;
}

void TrackerWindow::findBox() {
    // Find and replace (Alt+F): the column, where, the value to find and its replacement.
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Find and replace"},
                  {"Note: C4, C#4, Sol#4, or C in any octave. INS: 1 to FFF. VOL: 0 to F. Effect: A37, or A for any value.", 12},
                  {"Replace with nothing: the value is emptied (a note stays).", 12}};
    spec.choices = {{"Column", {"Note", "INS", "VOL", "Effect"}, int(findKind_)},
                    {"Where", {"Block", "Track", "Pattern", "Song"}, int(findWhere_)}};
    spec.fields = {{"Find", findText_, 12, 12}, {"Replace with", findWith_, 12, 12}};
    spec.buttons = {"Cancel", "Find next", "Replace all"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    spec.enterOnFocus = true;
    spec.maxWidth = 640;
    gemui::Alert::open(m_.desk_, std::move(spec), [this](const gemui::Alert::Result& r) {
        if (r.picks.size() == 2) {
            findKind_ = ymseq::TrackerFindKind(std::clamp(r.picks[0], 0, 3));
            findWhere_ = FindWhere(std::clamp(r.picks[1], 0, 3));
        }
        if (r.fields.size() == 2) {
            findText_ = r.fields[0];
            findWith_ = r.fields[1];
        }
        if (r.button == 1) {
            if (!ymseq::trackerParseMatch(findKind_, findText_)) m_.showMessage("This is no value of that column.");
            else if (!findNext(findKind_, findText_, findWhere_)) m_.showMessage("Not found.", gemui::AlertIcon::Note);
        } else if (r.button == 2) {
            const int n = replaceAll(findKind_, findText_, findWith_, findWhere_);
            if (n < 0) m_.showMessage("This is no value of that column.");
            else if (n == 0) m_.showMessage("Not found.", gemui::AlertIcon::Note);
            else m_.showMessage(std::to_string(n) + (n == 1 ? " value replaced." : " values replaced."), gemui::AlertIcon::Note);
        }
    });
}

void TrackerWindow::fadeBlock(bool in) {
    const Block b = block().value_or(Block{cursorTrack(), cursorTrack(), cursorRow(), steps() - 1});
    editTracks([&](ymseq::Pattern& p) {
        for (int t = b.t1; t <= b.t2; ++t) {
            if (!p.lanes[u(t)]) continue;
            ymseq::Lane l = p.lane(t);
            if (ymseq::trackerFade(l, b.s1, b.s2, in, trackLength(t))) p.edit(t) = l;
        }
    });
    grid_.repaint();
}

void TrackerWindow::scaleBlock(int percent) {
    const Block b = block().value_or(Block{cursorTrack(), cursorTrack(), cursorRow(), steps() - 1});
    editTracks([&](ymseq::Pattern& p) {
        for (int t = b.t1; t <= b.t2; ++t) {
            if (!p.lanes[u(t)]) continue;
            ymseq::Lane l = p.lane(t);
            if (ymseq::trackerScaleVol(l, b.s1, b.s2, percent)) p.edit(t) = l;
        }
    });
    grid_.repaint();
}

void TrackerWindow::volumeBox() {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"VOL of the block"}, {"Each VOL times this percentage, within 0 to F.", 12}};
    spec.sliderLabel = "Volume";
    spec.sliderMin = 0;
    spec.sliderMax = 200;
    spec.sliderValue = volPct_;
    spec.sliderText = [](int v) { return std::to_string(v) + " %"; };
    spec.buttons = {"Cancel", "OK"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    gemui::Alert::open(m_.desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != 1) return;
        volPct_ = std::clamp(std::atoi(text.c_str()), 0, 200);
        scaleBlock(volPct_);
    });
}

void TrackerWindow::reverseBlock() {
    // The Digidrum hits merged into the block's columns are reversed with their notes (N-A4).
    const Block b = block().value_or(Block{cursorColumn(), cursorColumn(), cursorRow(), steps() - 1});
    const std::vector<int> tracks = blockTracks(b);
    std::vector<ymseq::EditContext> ctx;
    for (const int t : tracks) ctx.push_back(contextOf(t));
    editTracks([&](ymseq::Pattern& p) {
        for (size_t i = 0; i < tracks.size(); ++i) {
            const int t = tracks[i];
            if (!p.lanes[u(t)]) continue;
            ymseq::Lane l = p.lane(t);
            ymseq::LaneEditor ed(l, ctx[i]);
            if (ymseq::trackerReverse(ed, l, b.s1, b.s2)) p.edit(t) = l;
        }
    });
    grid_.repaint();
}

void TrackerWindow::pasteFlood() {
    if (!ses().trackerClip || ses().trackerClip->empty()) return;
    const std::vector<ymseq::BlockClip> clip = *ses().trackerClip;
    const int n = std::max(1, clip.front().n), s0 = cursorRow();
    // The same walk as pasteBlock (N-A2): a Digidrum lane of the clipboard went into the next YM voice here,
    // and that voice's lane one column further, since B-7 made a block hold the hits of its columns.
    const std::vector<int> tracks = pasteTracks(clip.size());
    std::vector<ymseq::EditContext> ctx;
    for (const int t : tracks) ctx.push_back(contextOf(t));
    editTracks([&](ymseq::Pattern& p) {
        for (size_t i = 0; i < ctx.size(); ++i) {
            ymseq::Lane& l = p.edit(tracks[i]);
            ymseq::LaneEditor ed(l, ctx[i]);
            for (int s = s0; s < ed.length(); s += n) ed.blockPaste(s, clip[i]);
            ymseq::trackerTidyTies(l, ed.length());
        }
    });
    grid_.repaint();
}

bool TrackerWindow::wheelValue(int t, int s, int field, int d) {
    if (t < 0 || t >= voices() || s < 0 || s >= steps() || !d) return false;
    const TrackerPos pos = posOf(t, field);
    // On a merged hit: the Digidrum track's INS, VOL and commands, as the column shows them.
    if (pos.field != TrackerField::Note && pos.field != TrackerField::Voice && pos.field != TrackerField::Row)
        t = hitTrack(t, s);
    const ymseq::Lane& r = proj().cur().lane(t);
    std::function<void(ymseq::Lane&)> change;
    switch (pos.field) {
    case TrackerField::InsHi:
    case TrackerField::InsMid:
    case TrackerField::InsLo:
        if (r.pat[u(s)] < 0 && r.ins[u(s)] == 0) return false;
        change = [s, d](ymseq::Lane& l) {
            l.ins[u(s)] = uint16_t(std::clamp(int(l.ins[u(s)]) + d, 0, ymseq::kInstrumentMax));
        };
        break;
    case TrackerField::Vol:
        // (a held line where nothing is set starts from the level of its note, and sets its own)
        if (r.pat[u(s)] < 0 && r.vol[u(s)] == 15 && !ymengine::seqHeldAt(r, s)) return false;
        change = [s, d](ymseq::Lane& l) { ymengine::seqSetVol(l, s, ymengine::seqVolAt(l, s) + d); };
        break;
    case TrackerField::FxLetter:
    case TrackerField::FxHi:
    case TrackerField::FxLo: {
        const SeqCmd skip = cmdSkip(t, s);
        const std::vector<uint16_t> cmds = ymseq::trackerCmds(r, s, skip);
        if (pos.column >= int(cmds.size())) return false;
        const uint16_t c = cmds[u(pos.column)];
        const SeqCmd k = ymengine::seqCmdKind(c);
        const auto [lo, hi] = ymseq::trackerCmdRange(k);
        const int v = std::clamp(ymengine::seqCmdParam(c) + d, lo, hi);
        const int column = pos.column;
        change = [s, column, k, v, skip](ymseq::Lane& l) {
            ymseq::trackerSetCmd(l, s, column, ymengine::seqCmd(k, v), skip);
        };
        break;
    }
    case TrackerField::Ch: {  // the wheel over CH: A, B, C, its Hxx written on the line
        if (chPlayed(t, s) < 0) return false;  // only on a hit
        const int v = std::clamp(digiChAt(t, s).channel + d, 0, 2);
        if (r.cmdAt(SeqCmd::DigiChannel, s) == ymengine::seqCmd(SeqCmd::DigiChannel, v)) return false;
        change = [e = chEdit(t, s, v)](ymseq::Lane& l) { e(l); };  // this hit alone
        break;
    }
    default: return false;
    }
    const ymseq::Lane before = r;
    bool changed = false;
    editTracks([&](ymseq::Pattern& p) {
        ymseq::Lane l = p.lane(t);
        change(l);
        if (!(l == before)) {
            p.edit(t) = l;
            changed = true;
        }
    });
    grid_.repaint();
    return changed;
}

void TrackerWindow::gotoLine(int line) {
    anchor_.reset();
    selectAll_ = 0;
    moveTo(cursorTrack(), std::clamp(line, 0, std::max(0, steps() - 1)), cursorField());
}

void TrackerWindow::gotoBox() {
    gemui::Alert::Spec spec;
    spec.lines = {{hexLines() ? "Go to line (hexadecimal, from 00):" : "Go to line (from 1):"}};
    spec.promptButtons();
    spec.inputChars = 4;
    spec.inputMax = 3;
    gemui::Alert::open(m_.desk_, std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk || text.empty()) return;
        char* end = nullptr;
        const long v = std::strtol(text.c_str(), &end, hexLines() ? 16 : 10);
        if (end == text.c_str()) return;
        gotoLine(hexLines() ? int(v) : int(v) - 1);
    });
}

void TrackerWindow::setMark(int k) {
    if (k < 1 || k > 4) return;
    int& m = ses().trackerMarks[u(k - 1)];
    m = m == cursorRow() ? -1 : cursorRow();  // set again on its line: taken away
    grid_.repaint();
}

bool TrackerWindow::jumpMark(int k) {
    if (k < 1 || k > 4) return false;
    const int m = ses().trackerMarks[u(k - 1)];
    if (m < 0 || m >= steps()) return false;
    gotoLine(m);
    return true;
}

int TrackerWindow::markAt(int s) const {
    for (int k = 0; k < 4; ++k)
        if (ses().trackerMarks[u(k)] == s) return k + 1;
    return 0;
}

std::string TrackerWindow::fieldHelp() const {
    const int t = cursorTrack(), s = cursorRow();
    if (t < 0 || t >= voices() || s >= steps()) return {};
    const TrackerPos p = curPos();
    std::string help;
    if (p.field == TrackerField::FxLetter || p.field == TrackerField::FxHi || p.field == TrackerField::FxLo) {
        const std::vector<uint16_t> cmds = ymseq::trackerCmds(proj().cur().lane(fieldTrack()), editRow(), cmdSkip(fieldTrack(), editRow()));
        help = p.column < int(cmds.size()) ? cmdTip(cmds[u(p.column)], proj().pitchBank)
                                           : std::string("Empty effect column: type the letter of a command, then its two hex digits");
    } else if (p.field == TrackerField::Row) {
        const auto rows = rowColumns(t);
        if (p.column < int(rows.size())) help = rowTip(rows[u(p.column)]);
    } else if (p.field == TrackerField::Ch) {
        help = kChTip;
    }
    if (help.empty()) return {};
    const auto& tr = m_.desk_.translateTip;
    return tr ? tr(help) : help;
}

int TrackerWindow::clonePattern() {
    const ymseq::Project& pj = proj();
    int free = -1;
    for (int i = 0; i < ymseq::kPatterns && free < 0; ++i)
        if (!pj.used[u(i)]) free = i;
    if (free < 0) {
        m_.showMessage("Every pattern is used.");
        return -1;
    }
    UndoEntry probe;
    probe.kind = UndoEntry::Kind::Grid;  // the patterns and the Song in one step
    ses().undo.push(m_.undoEntryLike(probe));
    const int from = pj.current;
    const bool song = !pj.song.empty();
    const int at = song ? std::clamp(songPos_, 0, pj.song.size() - 1) : -1;
    m_.seq_.edit([&](plugin::NonParamState& st) {
        st.seq.patterns[u(free)] = st.seq.patterns[u(from)];
        st.seq.used.set(u(free));
        if (song) {
            const ymseq::SongEdit ed(st.seq);  // the curves and the jumps follow the entries
            st.seq.song.insertAfter(at, free);
            ed.finish(st.seq);
        }
        st.seq.viewBank = free / ymseq::kBankSize;
    });
    if (song) songPos_ = at + 1;
    m_.seq_.selectPattern(free);
    m_.seq_.refreshPatterns();
    m_.song_.refresh();
    return free;
}

void TrackerWindow::renderToSample() {
    // Render to sample: the block, or from the cursor's line to the end on every track, alone in a pattern of
    // its length, rendered once at 48 kHz, then at the rate of the first empty DMA slot.
    int slot = -1;
    for (int d = 0; d < ymengine::kDmaSlotsMax && slot < 0; ++d)
        if (m_.extras_.dmaSamples[u(d)].empty()) slot = d;
    if (slot < 0) {
        m_.showMessage("Every DMA slot holds a sample.");
        return;
    }
    if (m_.exporting()) {
        m_.showMessage("An export is already running.");
        return;
    }
    const Block b = block().value_or(Block{0, voices() - 1, cursorRow(), steps() - 1});
    auto x = std::make_shared<plugin::NonParamState>(m_.host_.extras());
    {
        ymseq::Pattern& src = x->seq.cur();
        ymseq::Pattern np;
        np.steps = b.s2 - b.s1 + 1;
        // The Digidrum hits merged into the block's columns sound in the sample too (N-A4).
        for (const int t : blockTracks(b)) {
            if (!src.lanes[u(t)]) continue;
            ymseq::Lane from = src.lane(t);
            ymseq::LaneEditor ed(from, contextOf(t));
            const ymseq::BlockClip clip = ed.blockCopy(b.s1, b.s2, std::nullopt);
            ymseq::EditContext c = contextOf(t);
            c.length = np.steps;
            ymseq::Lane& to = np.edit(t);
            ymseq::LaneEditor out(to, c);
            out.blockPaste(0, clip);
            ymseq::trackerTidyTies(to, np.steps);
        }
        // The tempo in force at the block's first line, then the tempi written in it.
        for (int s = b.s1; s >= 0; --s)
            if (src.bpm[u(s)]) {
                np.bpm[0] = src.bpm[u(s)];
                break;
            }
        for (int s = b.s1 + 1; s <= b.s2; ++s) np.bpm[u(s - b.s1)] = src.bpm[u(s)];
        np.compact();
        src = std::move(np);
        // Each track as long as the block, read line by line: no own length, division, phase or restart, in the
        // ymseq tracks and in the engine's copies the render reads (review 22/11/2026, R11).
        for (size_t t = 0; t < x->seq.tracks.size(); ++t) {
            ymseq::TrackSeq& tr = x->seq.tracks[t];
            tr.length = 0;
            tr.division = -1;
            tr.phase = 0;
            tr.restart = 0;
            if (t < x->tracks.size()) {
                ymengine::TrackSeq& e = x->tracks[t].seq;
                e.length = 0;
                e.division = -1;
                e.phase = 0;
                e.restart = 0;
            }
        }
    }
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[u(i)] = m_.host_.param(i);
    const ymengine::DmaSlot settings = x->dma.slots[u(slot)];
    const double rate = ymengine::kDmaRateHz[settings.rate];
    auto bytes = std::make_shared<std::vector<int8_t>>();
    m_.startJob(
        [v, x, bytes, rate, stereo = settings.stereo](const std::atomic<bool>& cancel) {
            constexpr uint32_t kRate = 48000;
            plugin::OfflineRender r(plugin::OfflineRender::Source::Pattern, kRate, v, *x);
            std::vector<float> left, right;
            std::array<float, plugin::OfflineRender::kChunk> l{}, rr{};
            ymengine::Outputs out;
            out.left = l.data();
            out.right = rr.data();
            const size_t max = size_t(kRate) * 60;  // a minute at most
            while (!r.finished() && left.size() < max) {
                if (cancel.load()) return;
                const uint32_t n = r.render(out, plugin::OfflineRender::kChunk);
                if (n == 0) break;
                left.insert(left.end(), l.begin(), l.begin() + n);
                right.insert(right.end(), rr.begin(), rr.begin() + n);
            }
            if (!stereo)
                for (size_t i = 0; i < left.size(); ++i) left[i] = 0.5f * (left[i] + right[i]);
            bool sound = false;
            for (size_t i = 0; i < left.size() && !sound; ++i) sound = std::abs(left[i]) > 1e-4f || std::abs(right[i]) > 1e-4f;
            if (sound) *bytes = plugin::toDmaSample(left, stereo ? std::span<const float>(right) : std::span<const float>(), kRate, rate);
        },
        [this, bytes, slot, b] {
            if (bytes->empty()) {
                m_.showMessage("Nothing sounds in the block.", gemui::AlertIcon::Note);
                return;
            }
            char nm[24];
            std::snprintf(nm, sizeof nm, "%c%d %d-%d", ymseq::bankLetter(proj().current),
                          proj().current % ymseq::kBankSize + 1, b.s1 + 1, b.s2 + 1);
            const std::string name = plugin::cleanDigidrumName(nm);
            const plugin::SharedSamples<int8_t> data = std::move(*bytes);
            m_.applySampleLoad([slot, name, data](plugin::NonParamState& s) {
                s.dmaSamples[u(slot)] = data;
                s.dma.slots[u(slot)].start = s.dma.slots[u(slot)].end = 0;
                s.dmaNames[u(slot)] = name;
            });
            if (!m_.extras_.dmaSamples[u(slot)].empty())
                m_.showMessage("The block is in DMA slot " + std::to_string(slot + 1) + ".", gemui::AlertIcon::Note);
        });
}

MenuItem TrackerWindow::setMarkItem() {
    MenuItem set;
    set.label = "Set bookmark";
    for (int k = 1; k <= 4; ++k) {
        MenuItem a;
        a.label = std::to_string(k);
        a.raw = true;
        a.key = "^" + std::to_string(k);
        a.pick = [this, k] { setMark(k); };
        set.sub.push_back(std::move(a));
    }
    return set;
}

MenuItem TrackerWindow::goMarkItem() {
    MenuItem go;
    go.label = "Go to bookmark";
    for (int k = 1; k <= 4; ++k) {
        MenuItem g;
        const int m = ses().trackerMarks[u(k - 1)];
        g.raw = true;
        g.label = std::to_string(k) + (m >= 0 ? (hexLines() ? " - " + std::string(1, hexDigit(m >> 4)) + hexDigit(m) : " - " + std::to_string(m + 1)) : "");
        g.key = "Alt+" + std::to_string(k);
        g.disabled = m < 0 || m >= steps();
        g.pick = [this, k] { jumpMark(k); };
        go.sub.push_back(std::move(g));
    }
    return go;
}

// The toolbar (Indus, 26/11/2026 04:20-05:37): the actions of the note columns' menu, on the block or the
// cursor's track.
void TrackerWindow::buildToolbar() {
    using Tool = ToolBar::Tool;
    namespace ic = icons;
    // An action, greyed with `why` while `off` says so.
    const auto tool = [this](const gemui::AssetBitmap& icon, const char* tip, std::function<void()> fn,
                             std::function<bool()> off = {}, const char* why = "") {
        return Tool{&icon.bitmap(), "", tip, [fn, off, why] {
                        MenuItem m;
                        if (off && off()) {
                            m.disabled = true;
                            m.why = why;
                        } else {
                            m.pick = fn;
                        }
                        return m;
                    }};
    };
    const auto noClip = [this] { return !ses().trackerClip || ses().trackerClip->empty(); };
    std::vector<std::vector<Tool>> g;
    g.push_back({tool(ic::kTbFind, "Find and replace: Alt+F", [this] { findBox(); }),
                 tool(ic::kTbFindNext, "Find next: Alt+N",
                      [this] {
                          if (!findNext(findKind_, findText_, findWhere_))
                              m_.showMessage("Not found.", gemui::AlertIcon::Note);
                      },
                      [this] { return findText_.empty(); }, "Nothing to find yet: Find and replace first")});
    g.push_back({tool(ic::kTbFadeIn, "Fade in: the volumes of the block rising: Shift+Alt+O", [this] { fadeBlock(true); }),
                 tool(ic::kTbFadeOut, "Fade out: the volumes of the block falling: Alt+O", [this] { fadeBlock(false); }),
                 tool(ic::kTbVolume, "Volume of the block: Alt+K", [this] { volumeBox(); }),
                 tool(ic::kTbReverse, "Reverse: the lines of the block backwards: Alt+R", [this] { reverseBlock(); }),
                 tool(ic::kTbInterpolate, "Interpolate: the values between the first and the last line of the block: Ctrl+I",
                      [this] { interpolateBlock(); }, [this] { return !block(); }, "Select a block first"),
                 tool(ic::kTbHumanize, "Humanize: small random changes of timing and volume: Alt+H",
                      [this] { blockHumanize(); }),
                 tool(ic::kTbFlood, "Paste flood: what was copied, again and again to the end: Alt+P",
                      [this] { pasteFlood(); }, noClip, "Nothing copied")});
    g.push_back({tool(ic::kTbGoto, "Go to line: Alt+L", [this] { gotoBox(); }),
                 Tool{&ic::kTbBmSet.bitmap(), "", "Set bookmark 1 to 4 on the cursor's line: Ctrl+1 to Ctrl+4",
                      [this] { return setMarkItem(); }},
                 Tool{&ic::kTbBmGo.bitmap(), "", "Go to bookmark 1 to 4: Alt+1 to Alt+4", [this] {
                          MenuItem m = goMarkItem();
                          if (std::all_of(m.sub.begin(), m.sub.end(), [](const MenuItem& i) { return i.disabled; })) {
                              m.disabled = true;
                              m.why = "No bookmark set";
                          }
                          return m;
                      }}});
    g.push_back({Tool{&ic::kTbNewPattern.bitmap(), "",
                      "New pattern: an empty pattern after the selected Song entry (at the end without one), made the "
                      "current one",
                      [this] { return m_.arrange().newPatternTool(); }},
                 tool(ic::kTbClone, "Clone the pattern into a free one: Ctrl+D", [this] { clonePattern(); }),
                 tool(ic::kTbDma, "Render the pattern to a DMA sample: Alt+W", [this] { renderToSample(); })});
    toolbar_.setGroups(std::move(g));
    // Merge Digi at the right of the bar, out of the Settings (Indus, 24/12/2026 02:49-02:52).
    toolbar_.setCheck({"Merge Digi",
                       "Merge Digi (of the project): the Digidrum track shown in the column of the YM voice that plays it, its "
                       "hits as P1-P8 in place of the note (keypad 1-8: a hit, 0: none)",
                       [this] { return proj().trackerMergeDigi; },
                       [this] {
                           return std::string(m_.mode3() ? ""
                                                         : "Authentic 3ch and Multi-PSG only: in 16 to 64 channels the "
                                                           "Digidrum is a track of its own");
                       },
                       [this](bool on) { setMergeDigi(on); }});
    toolbar_.popup = [this](gemui::Widget& anchor, std::vector<MenuItem> items) { m_.popup(anchor, std::move(items), -1); };
}

// Right click on a note column: the block tools with their shortcuts, the find box and the bookmarks.
void TrackerWindow::toolsMenu(const gemui::Rect& at, int track, int step, int field) {
    std::vector<MenuItem> items;
    const auto add = [&items](std::string label, std::string key, std::function<void()> fn, bool off = false) {
        MenuItem m;
        m.label = std::move(label);
        m.key = std::move(key);
        m.pick = std::move(fn);
        m.disabled = off;
        items.push_back(std::move(m));
    };
    // The note off of the line clicked, in its note or voice column, the cursor put there (Indus, 02/12/2026),
    // as the key 1 does without going down.
    add("Note off (===)", "1", [this, track, step, field] {
        anchor_.reset();
        moveTo(track, step, field);
        typeOff(false);
    });
    items.push_back(MenuItem::separatorItem());
    const bool clip = ses().trackerClip && !ses().trackerClip->empty();
    add("Find and replace...", "Alt+F", [this] { findBox(); });
    add("Find next", "Alt+N", [this] {
        if (!findNext(findKind_, findText_, findWhere_)) m_.showMessage("Not found.", gemui::AlertIcon::Note);
    }, findText_.empty());
    items.push_back(MenuItem::separatorItem());
    add("Fade out", "Alt+O", [this] { fadeBlock(false); });
    add("Fade in", "\u2191Alt+O", [this] { fadeBlock(true); });
    add("Volume of the block...", "Alt+K", [this] { volumeBox(); });
    add("Reverse", "Alt+R", [this] { reverseBlock(); });
    add("Paste flood", "Alt+P", [this] { pasteFlood(); }, !clip);
    add("Humanize", "Alt+H", [this] { blockHumanize(); });
    add("Interpolate", "^I", [this] { interpolateBlock(); }, !block());
    items.push_back(MenuItem::separatorItem());
    add("Go to line...", "Alt+L", [this] { gotoBox(); });
    items.push_back(setMarkItem());
    items.push_back(goMarkItem());
    items.push_back(MenuItem::separatorItem());
    add("Clone the pattern", "^D", [this] { clonePattern(); });
    add("Render to a DMA sample", "Alt+W", [this] { renderToSample(); });
    gemui::MenuList::open(m_.desk_, std::move(items), -1,
                          gemui::Box{double(at.x), double(at.y), double(at.w), double(at.h)}, false);
}

bool TrackerWindow::orderShown() const {
    // In Session, the grid of the session in its place (T2); once a view is picked from its title,
    // shown even without a Song, so that the menu stays at hand.
    return m_.host_.preference("trackerOrder", "1") == "1" &&
           (!proj().song.empty() || sessionMode() || !m_.host_.preference("trackerColumn", "").empty());
}

bool TrackerWindow::orderSession() const {
    const std::string v = m_.host_.preference("trackerColumn", "");
    return v.empty() ? sessionMode() : v == "session";
}

bool TrackerWindow::drivesGrid() const {
    if (!isOpen()) return false;
    // orderShown() and orderSession() with « trackerColumn » read once (O6).
    if (m_.host_.preference("trackerOrder", "1") != "1") return false;
    const std::string col = m_.host_.preference("trackerColumn", "");
    if (col.empty() ? !sessionMode() : col != "session") return false;
    const SessionWindow& sw = m_.sessionWindow();
    if (!sw.isOpen() || !parent() || sw.parent() != parent()) return true;
    const auto& v = parent()->children();
    const auto me = std::find(v.begin(), v.end(), static_cast<const gemui::Widget*>(this));
    const auto other = std::find(v.begin(), v.end(), static_cast<const gemui::Widget*>(&sw));
    return me > other;  // drawn after it: in front
}

// The title's menu (Indus, 26/11/2026 08:39): Song or Session, then how the Loops read, as in the Song window
// or with arrows, one choice for the Tracker and the Session window.
void TrackerWindow::orderMenu(const gemui::Rect& at) {
    std::vector<MenuItem> items;
    const bool ses = orderSession();
    const auto view = [&](const char* label, const char* value, bool on) {
        MenuItem it;
        it.label = label;
        it.marked = on;
        it.pick = [this, v = std::string(value)] {
            m_.host_.setPreference("trackerColumn", v);
            layout();
            refresh();
        };
        items.push_back(std::move(it));
    };
    view("Song", "song", !ses);
    view("Session", "session", ses);
    items.push_back(MenuItem::separatorItem());
    const bool arrows = m_.host_.prefOn("loopArrows", false);
    const auto loops = [&](std::string label, const char* value, bool on) {
        MenuItem it;
        it.label = std::move(label);
        it.marked = on;
        it.pick = [this, v = std::string(value)] {
            m_.host_.setPreference("loopArrows", v);
            order_.repaint();
            m_.sessionWindow().refresh();
        };
        items.push_back(std::move(it));
    };
    loops("Loops as in the Song window: Back2x1", "0", !arrows);
    loops("Loops with arrows: \u21912 x2", "1", arrows);
    gemui::MenuList::open(m_.desk_, std::move(items), -1,
                          gemui::Box{double(at.x), double(at.y), double(at.w), double(at.h)}, false);
}

void TrackerWindow::jumpEntry(int i) {
    const int n = proj().song.size();
    if (n == 0) return;
    songPos_ = std::clamp(i, 0, n - 1);
    m_.song_.jump(songPos_);
    order_.repaint();
}

// ------------------------------------------------------------------------------------------- order list

std::string orderLabel(const ymseq::SongEntry& e, bool arrows) {
    if (!arrows || e.kind != ymseq::SongKind::Loop) return ymseq::songLabel(e);
    // "\u21912 x2": two entries back, played twice (its rep jumps and the first time), as the Sequencer's « x2 ».
    return std::string(e.restart ? "L:" : "") + "\u2191" + std::to_string(std::max(1, e.arg)) + " x" +
           std::to_string(std::max(1, e.rep) + 1);
}

int TrackerWindow::orderHeadH() const { return grid_.headH(); }
int TrackerWindow::orderTitleY() const { return grid_.buttonsH() - 2; }
int TrackerWindow::orderRowH() const { return grid_.rowH(); }
int TrackerWindow::orderBottomH() const { return TrackerGrid::kStatusH; }

int TrackerOrder::width() const { return w_.orderSession() ? kSessionW : kW; }

// Song entry shown at point p, -1 outside the list.
int TrackerOrder::entryAt(gemui::Point p) const {
    const Rect b = bounds();
    const int top = b.y + w_.orderHeadH(), rh = w_.orderRowH();
    if (!b.contains(p) || p.y < top || p.y >= b.bottom() - w_.orderBottomH()) return -1;
    const int i = first + (p.y - top) / rh;
    return i < w_.orderProject().song.size() ? i : -1;
}

int TrackerOrder::dropAt(gemui::Point p) const {
    const Rect b = bounds();
    const int top = b.y + w_.orderHeadH(), rh = std::max(1, w_.orderRowH());
    if (w_.orderSession() || !b.contains(p) || p.y < top - rh / 2) return -1;
    const int n = w_.orderProject().song.size();
    return std::clamp(first + (p.y - top + rh / 2) / rh, 0, n);
}

void TrackerOrder::showDrop(int at) {
    if (at == drop) return;
    drop = at;
    repaint();
}

// One entry per line from `first`; the one played in reverse video (green while playing), kept in view.
void TrackerOrder::paint(gemui::Painter& p) {
    if (w_.orderSession()) {  // T2
        paintSession(p);
        return;
    }
    const Rect b = bounds();
    p.fill(b, colors::kWhite);
    const std::string title = gemui::uiString("Song");
    const gemui::RawText raw;
    const int top = b.y + w_.orderHeadH(), rh = w_.orderRowH();
    const int rows = std::max(1, (b.h - w_.orderHeadH() - w_.orderBottomH()) / rh);
    const ymseq::Song& song = w_.orderProject().song;
    const int n = song.size(), cur = std::clamp(w_.orderSongPos(), 0, std::max(0, n - 1));
    // The entry played kept in view.
    if (cur != seen_ && (cur < first || cur >= first + rows)) first = cur - rows / 2;
    seen_ = cur;
    first = std::clamp(first, 0, std::max(0, n - rows));
    p.text(title, b.x + 4, b.y + w_.orderTitleY(), 16, colors::kBlack);
    paintTitleArrow(p, title);
    p.fill({b.x, top - 2, b.w, 2}, colors::kBlack);
    const bool small = w_.orderSmallFont();
    const int lift = small ? -gemui::Font::raster(8, gemui::Font::glyph(U'C'), 0).top : 0;
    for (int r = 0; r < rows && first + r < n; ++r) {
        const int i = first + r, y = top + r * rh;
        std::string label = cutUtf8(orderLabel(song.entries[u(i)], w_.orderMain().host_.prefOn("loopArrows", false)),
                                    size_t(kChars - 1));
        gemui::Color ink = colors::kBlack;
        if (i == cur) {
            // Green while it plays in Color; black in monochrome (Indus, 02/12/2026).
            const bool green = w_.orderPlaying() && gemui::falconLook();
            p.fill({b.x, y, b.w - 4, rh}, green ? colors::kGreen : colors::kBlack);
            if (!green) ink = colors::kWhite;
        }
        if (small) p.textAt(label, b.x + 2, y + lift, 8, ink);
        else p.text(label, b.x + 2, y, 16, ink);
    }
    // An entry dragged from another window: a 3 px bar where it goes.
    if (drop >= first && drop <= first + rows) p.fill({b.x, top + (drop - first) * rh - 2, b.w - 2, 3}, colors::kBlack);
    p.fill({b.right() - 2, b.y, 2, b.h}, colors::kBlack);
}

// The title, a menu: a small arrow down after it, as a GEM pop-up.
void TrackerOrder::paintTitleArrow(gemui::Painter& p, const std::string& title) {
    const Rect b = bounds();
    const int x = b.x + 4 + int(std::ceil(gemui::Font::width(title, 16))) + 4;
    const int y = b.y + w_.orderTitleY() + 6;
    for (int i = 0; i < 4; ++i) p.fill({x + i, y + i, 7 - 2 * i, 1}, colors::kBlack);
}

gemui::Rect TrackerOrder::titleRect() const {
    const Rect b = bounds();
    return {b.x, b.y, b.w - 2, w_.orderHeadH() - 2};
}

void TrackerOrder::mouseDown(const gemui::MouseEvent& e) {
    if (e.button != gemui::MouseButton::Left && e.button != gemui::MouseButton::Right) return;
    if (const Rect t = titleRect(); t.contains(e.pos)) {  // the view and the Loops
        w_.orderMenu(t);
        return;
    }
    // A right click on the Song's entries: the entry's menu (Indus, 09/12/2026 04:28, the left click before).
    if (e.button == gemui::MouseButton::Right) {
        if (!w_.orderSession()) entryMenu(e.pos);
        return;
    }
    if (e.button != gemui::MouseButton::Left) return;
    if (w_.orderSession()) {  // T2: a click launches the clip, or the scene on its name
        const auto h = miniAt(e.pos);
        if (!h) return;
        // Enter launches the scene clicked last: a scene's name arms it, a clip does not (T-1.6).
        sceneKeys = h->track < 0;
        if (h->track < 0) {
            sceneSel = h->pattern;
            w_.orderMain().sessionWindow().launchScene(h->pattern);
        } else {
            launchColumn(h->track, h->pattern);
        }
        repaint();
        return;
    }
    // A click jumps to the entry (as earlier).
    if (const int i = entryAt(e.pos); i >= 0) w_.jumpEntry(i);
}

// The patterns to insert after Song entry `after` (-1: at the start): New pattern, then those created
// (ArrangeWindow::insertItems).
std::vector<gemui::MenuItem> TrackerOrder::insertItems(int after) { return w_.orderMain().arrange().insertItems(after); }

// Right click on the Song's entries (Indus, 07/12/2026 22:08; the right click): the menu of the entry clicked, Jump to it, the
// patterns to insert before or after it, then the Song window's menu of that entry (SongWindow::entryItems: repeats,
// duplicate, cut, copy, paste, move, remove, tempo, transpose, replacement, markers, loop point, special entries...);
// on the line after the last entry, the patterns to add at the end. One undo step per action, as in the Song window.
void TrackerOrder::entryMenu(gemui::Point at) {
    const Rect b = bounds();
    const int top = b.y + w_.orderHeadH(), rh = w_.orderRowH();
    if (!b.contains(at) || at.y < top || at.y >= b.bottom() - w_.orderBottomH()) return;
    const int line = first + (at.y - top) / rh, n = w_.orderProject().song.size();
    if (line > n) return;
    const gemui::Box anchor{double(b.x), double(top + (line - first) * rh), double(b.w), double(rh)};
    w_.orderMain().songEntryMenu(line, anchor, [this, line] { w_.jumpEntry(line); });
    repaint();
}

bool TrackerOrder::mouseWheel(const gemui::WheelEvent& e) {
    const int d = e.dy > 0 ? 1 : e.dy < 0 ? -1 : 0;  // dy > 0: towards the bottom (60)
    if (!d) return false;
    if (w_.orderSession()) {
        sceneFirst = std::max(0, sceneFirst + 4 * d);
        repaint();
        return true;
    }
    first = std::max(0, first + 4 * d);
    repaint();
    return true;
}

std::string TrackerOrder::tipAt(gemui::Point p) const {
    if (titleRect().contains(p))
        return "Click: show the Song's entries or the Session's scenes, and how the Loops read (Back2x1 or \u21912 x2)";
    if (w_.orderSession()) {  // T2
        const auto h = miniAt(p);
        if (!h)
            return "The Session's scenes, a square per column: green a clip playing, framed a clip waiting, black the "
                   "clip edited";
        const std::string name = std::string(1, ymseq::bankLetter(h->pattern)) +
                                 std::to_string(h->pattern % ymseq::kBankSize + 1);
        if (h->track < 0) return "Scene " + name + "\nClick: launch it (Enter launches it again)\nDouble click: edit it";
        return "Clip " + name + " of " + w_.orderColumnName(h->track) +
               "\nClick: launch it\nDouble click: edit it, the cursor in its column";
    }
    const int i = entryAt(p);
    if (i < 0) return "The Song's entries, the one played lit. Settings > Tracker order list shows or hides them";
    return "Song entry " + std::to_string(i + 1) + ": " + ymseq::songLabel(w_.orderProject().song.entries[u(i)]) +
           "\nClick: jump to it\nRight click: its menu (edit, insert, repeats, loop point...)";
}

// T2 (Indus, 25/11/2026 09:17): the grid of the session in the order list's place. A scene per line (its
// name), a square per column of the Tracker after it.
std::vector<int> TrackerOrder::scenes() const {
    std::vector<int> out;
    const ymseq::Project& pr = w_.orderProject();
    for (int p = 0; p < ymseq::kPatterns; ++p)
        if (pr.used[size_t(p)]) out.push_back(p);
    return out;
}

namespace {
constexpr int kSceneChars = 3;  // "A1 ", "f8 "
}  // namespace

gemui::Rect TrackerOrder::miniRect(int track, int pattern) const {
    return miniRect(track, pattern, scenes(), w_.orderColumns());
}

// The scenes and the columns given, read once per paint or per point (O2: each square read them both).
gemui::Rect TrackerOrder::miniRect(int track, int pattern, const std::vector<int>& sc, const std::vector<int>& cols) const {
    const Rect b = bounds();
    const int top = b.y + w_.orderHeadH(), rh = w_.orderRowH();
    const int rows = std::max(1, (b.h - w_.orderHeadH() - w_.orderBottomH()) / rh);
    const auto it = std::find(sc.begin(), sc.end(), pattern);
    if (it == sc.end()) return {};
    const int r = int(it - sc.begin()) - std::clamp(sceneFirst, 0, std::max(0, int(sc.size()) - 1));
    if (r < 0 || r >= rows) return {};
    const int y = top + r * rh;
    const int x0 = b.x + 2 + kSceneChars * TrackerGrid::kCharW;
    if (track < 0) return {b.x, y, x0 - b.x, rh};
    const auto ct = std::find(cols.begin(), cols.end(), track);
    if (ct == cols.end() || cols.empty()) return {};
    const int avail = b.right() - 4 - x0;
    const int cw = std::clamp(avail / int(cols.size()), 3, 24);  // twice as wide
    const int k = int(ct - cols.begin());
    if (x0 + (k + 1) * cw > b.right() - 4) return {};
    return {x0 + k * cw, y + 1, cw - 1, rh - 2};
}

std::optional<TrackerOrder::MiniHit> TrackerOrder::miniAt(gemui::Point p) const {
    const std::vector<int> sc = scenes(), cols = w_.orderColumns();
    for (int pat : sc) {
        if (miniRect(-1, pat, sc, cols).contains(p)) return MiniHit{-1, pat};
        for (int t : cols)
            if (miniRect(t, pat, sc, cols).contains(p)) return MiniHit{t, pat};
    }
    return std::nullopt;
}

void TrackerOrder::mouseDoubleClick(const gemui::MouseEvent& e) {
    if (!w_.orderSession()) return;
    // The clip edited: its pattern current, the cursor in its column (a scene's name: the cursor's column).
    const auto h = miniAt(e.pos);
    if (!h) return;
    w_.orderMain().sequencer().editClip(h->track >= 0 ? h->track : w_.orderCursorColumn(), h->pattern);
    sceneSel = h->pattern;
    repaint();
}

void TrackerOrder::launchColumn(int track, int pat) {
    SessionWindow& sw = w_.orderMain().sessionWindow();
    if (const int d = w_.orderDigiOf(track); d >= 0) {
        // Merge Digi (T-1.5): the column is the voice and its merged Digidrum track, launched together,
        // both stopped when neither has notes there. Claude's choice PROPOSED.
        if (columnNotes(track, pat)) {
            sw.launchClip(track, pat, true);
            sw.launchClip(d, pat, true);
        } else {
            sw.stopTrack(track);
            sw.stopTrack(d);
        }
    } else {
        sw.launchClip(track, pat);
    }
}

// The column of track t holds notes in pattern pat: its track's, or those of the Digidrum track merged into it
// (T-1.5).
bool TrackerOrder::columnNotes(int t, int pat) const {
    const ymseq::Pattern& pt = w_.orderProject().patterns[size_t(pat)];
    const auto has = [&](int k) { return k >= 0 && pt.lanes[size_t(k)] && pt.lane(k).hasNotes(std::max(1, pt.steps)); };
    return has(t) || has(w_.orderDigiOf(t));
}

void TrackerOrder::paintSession(gemui::Painter& p) {
    const Rect b = bounds();
    p.fill(b, colors::kWhite);
    const int top = b.y + w_.orderHeadH(), rh = w_.orderRowH();
    const int rows = std::max(1, (b.h - w_.orderHeadH() - w_.orderBottomH()) / rh);
    const std::vector<int> sc = scenes();
    // The scene of the clip edited kept in view.
    const int cur = w_.orderProject().current;
    if (const auto it = std::find(sc.begin(), sc.end(), cur); it != sc.end()) {
        const int i = int(it - sc.begin());
        if (i != sceneSeen_ && (i < sceneFirst || i >= sceneFirst + rows)) sceneFirst = i - rows / 2;
        sceneSeen_ = i;
    }
    sceneFirst = std::clamp(sceneFirst, 0, std::max(0, int(sc.size()) - rows));
    const std::string title = gemui::uiString("Session");
    p.text(title, b.x + 4, b.y + w_.orderTitleY(), 16, colors::kBlack);
    paintTitleArrow(p, title);
    p.fill({b.x, top - 2, b.w, 2}, colors::kBlack);
    const gemui::RawText raw;
    const bool small = w_.orderSmallFont();
    const int lift = small ? -gemui::Font::raster(8, gemui::Font::glyph(U'C'), 0).top : 0;
    const SessionWindow& sw = w_.orderMain().sessionWindow();
    const bool plays = w_.orderMain().sequencer().sessionPlays();
    const std::vector<int> cols = w_.orderColumns();
    const int cursorCol = w_.orderCursorColumn();
    for (int r = 0; r < rows && sceneFirst + r < int(sc.size()); ++r) {
        const int pat = sc[size_t(sceneFirst + r)];
        const Rect nr = miniRect(-1, pat, sc, cols);
        if (nr.empty()) continue;
        const std::string name = std::string(1, ymseq::bankLetter(pat)) + std::to_string(pat % ymseq::kBankSize + 1);
        gemui::Color ink = colors::kBlack;
        if (pat == sceneSel) {  // the scene clicked last, which Enter launches (T4)
            p.fill({nr.x, nr.y, nr.w, nr.h}, colors::kBlack);
            ink = colors::kWhite;
        }
        if (small) p.textAt(name, b.x + 2, nr.y + lift, 8, ink);
        else p.text(name, b.x + 2, nr.y, 16, ink);
        for (int t : cols) {
            const Rect q = miniRect(t, pat, sc, cols);
            if (q.empty()) continue;
            const bool notes = columnNotes(t, pat);
            const bool playing = plays && sw.playingClip(t) == pat;
            const bool queued = sw.queuedClip(t) == pat;
            const bool edited = t == cursorCol && pat == cur;
            // The track's colour, as the Session window's cells (Indus, 07/12/2026 04:37): a clip with notes in
            // it, a clip playing in its dark tint (65 % towards black); green and grey on a track without one.
            gemui::Color tint{};
            const bool tinted = w_.orderMain().trackTint(t, tint);
            if (edited) p.fill(q, colors::kBlack);
            else if (playing && !gemui::falconLook())  // monochrome: a checkerboard, black being the edited one
                p.tile(q, gemui::tiles::halftone(colors::kBlack, colors::kWhite), {q.x, q.y});
            else if (playing) p.fill(q, tinted ? gemui::mix(colors::kBlack, tint, 0.65) : colors::kGreen);
            else if (notes) p.fill(q, tinted ? tint : kBar);
            if (queued) {  // framed while it waits
                p.fill({q.x, q.y, q.w, 1}, colors::kBlack);
                p.fill({q.x, q.bottom() - 1, q.w, 1}, colors::kBlack);
                p.fill({q.x, q.y, 1, q.h}, colors::kBlack);
                p.fill({q.right() - 1, q.y, 1, q.h}, colors::kBlack);
            }
        }
    }
    p.fill({b.right() - 2, b.y, 2, b.h}, colors::kBlack);
}

std::optional<gemui::Rect> TrackerWindow::rectOf(std::string_view id) const {
    if (id == "trkGrid") return grid_.bounds();
    if (id == "trkKbd" && keys_.kbd.visible()) return keys_.kbd.bounds();
    if (id == "trkPads" && keys_.pads.visible()) return keys_.pads.bounds();
    if (id == "trkKbdOctDown" && keys_.octDown.visible()) return keys_.octDown.bounds();
    if (id == "trkKbdOctUp" && keys_.octUp.visible()) return keys_.octUp.bounds();
    if (id == "trkKbdOctv" && keys_.octv.visible()) return keys_.octv.bounds();
    if (id == "trkKbdLatch" && keys_.latch.visible()) return keys_.latch.bounds();
    if (id == "trkKbdLayer" && keys_.layer.visible()) return keys_.layer.bounds();
    if (id == "trkKbdMap" && keys_.kbdMap.visible()) return keys_.kbdMap.bounds();
    if (id == "trkCursor") return grid_.fieldRect(cursorTrack(), cursorRow(), cursorField());
    for (const gemui::Widget* w : std::initializer_list<const gemui::Widget*>{
             &play_, &pause_, &rec_, &loop_, &metro_, &launch_, &select_, &clips_[0], &clips_[1], &clips_[2], &edit_, &clear_, &euclid_, &rotL_, &rotR_, &trDn_, &trUp_, &trOctDn_, &trOctUp_, &follow_, &plen_,
             &song_, &toPiano_, &capture_, &keysBtn_, &steps_, &bpm_, &gate_, &swing_, &gateAll_, &trackSel_,
             &insOpen_, &insNum_, &scaleSel_, &sig_, &reso_, &fig_, &chord_, &poly_, &oct_, &step_, &fx_, &unfold_, &vbar_, &hbar_, &bankPrev_, &bankNext_, &banks_[1]})
        if (w->id() == id) return w->bounds();
    if (id == "trkHeadPrev" && headPrev_.visible()) return headPrev_.bounds();
    if (id == "trkHeadNext" && headNext_.visible()) return headNext_.bounds();
    if (id.substr(0, 7) == "trkHead") {
        const int t = std::atoi(std::string(id.substr(7)).c_str());
        for (size_t i = 0; i < heads_.size(); ++i)
            if (heads_[i].visible() && headTrack_[i] == t) return heads_[i].bounds();
    }
    return std::nullopt;
}

// ------------------------------------------------------------------------------------------- grid

namespace {
// Tooltip of a row column: the Piano Roll row it shows and how it is typed.
std::string rowTip(ymseq::TrackerRow r) {
    using R = ymseq::TrackerRow;
    switch (r) {
    case R::Slt: return "SLT: Digidrum slot of the step, 1 to 8. A digit types it; right click: its menu";
    case R::Oct: return "OCT: tuning of the hit by octaves, -3 to +3. A digit types it, - its sign; right click: its menu";
    case R::Ton: return "TON: tuning by the semitone, -12 to +12. A digit types it (C: 12), - its sign; right click: its menu";
    case R::Gen: return "GEN: generator of the step, 1 to 5. A digit types it; right click: its menu; double click: its settings";
    case R::Src: return "SRC: source of the step, 1 to 8. A digit types it; right click: its menu; double click: its settings";
    case R::Sld: return "SLD: slide to the next note. A digit other than 0 sets it; right click: on or off";
    case R::Crv: return "CRV: shape of the slide, 1 to D. A digit types it; right click: its menu";
    case R::Cnd: return "CND: condition of the step, 1 to 7. A digit types it; right click: its menu";
    case R::Rtg: return "RTG: hits within the step, 2 to 4. A digit types it; right click: its menu";
    case R::Gat: return "GAT: gate of the step in %, 1 to 100. Up to three digits type it; right click: its box";
    case R::Pan: return "PAN: pan of the step, L10 to R10, C the centre. A digit types it (A: 10), - its side; right click: its box";
    }
    return {};
}

// Tooltip line of an effect (Indus, 12/11/2026 11:09): the command as typed, the kind in words and its value.
// Each line is a whole entry of the tooltip catalogue, the command and the numbers as its placeholders.
std::string cmdTip(uint16_t c, const std::vector<ymseq::PitchSlot>& bank) {
    using ymengine::SeqCmd;
    const SeqCmd k = ymengine::seqCmdKind(c);
    const int v = ymengine::seqCmdParam(c);
    const std::string cmd = ymseq::trackerCmdText(c), n = std::to_string(v);
    const auto signedNum = [](int x) { return x > 0 ? "+" + std::to_string(x) : std::to_string(x); };
    const auto line = [&cmd](std::string text) {
        for (size_t i = text.find("{1}"); i != std::string::npos; i = text.find("{1}")) text.replace(i, 3, cmd);
        return text;
    };
    const auto with = [&line](std::string text, const std::string& value) {
        text = line(std::move(text));
        if (const size_t i = text.find("{2}"); i != std::string::npos) text.replace(i, 3, value);
        return text;
    };
    const auto slide = [&](const char* up, const char* down, const char* stop) {
        const int speed = ymengine::slideSpeed(c);
        return speed > 0 ? with(up, std::to_string(speed)) : speed < 0 ? with(down, std::to_string(-speed)) : line(stop);
    };
    const auto onOff = [&](const char* on, const char* off) { return line(v ? on : off); };
    switch (k) {
    case SeqCmd::Speed: return with("{1}: Ticks per line, a line lasts {2} ticks", n);
    case SeqCmd::Retrig: return with("{1}: Envelope retrigger at tick {2} of the line", n);
    case SeqCmd::Sync: return with("{1}: Sync Mark {2}, silent, for a demo", n);
    case SeqCmd::Vibrato:  // beyond 01, the step of the chip vibrato's cycle the note starts on
        return v > 1 ? with("{1}: Vibrato on, the chip vibrato from step {2} of its cycle", std::to_string(v))
                     : onOff("{1}: Vibrato on", "{1}: Vibrato off");
    case SeqCmd::VolSlide:
        return slide("{1}: Volume Slide, up {2} quarter steps per tick", "{1}: Volume Slide, down {2} quarter steps per tick",
                     "{1}: Volume Slide stopped");
    case SeqCmd::EnvSlide:
        return slide("{1}: Buzzer Slide, up {2}/16 semitone per tick", "{1}: Buzzer Slide, down {2}/16 semitone per tick",
                     "{1}: Buzzer Slide stopped");
    case SeqCmd::NoiseSlide:
        return slide("{1}: Noise Slide, up {2} quarter period steps per tick",
                     "{1}: Noise Slide, down {2} quarter period steps per tick", "{1}: Noise Slide stopped");
    case SeqCmd::Delay: return with("{1}: Note delay, the notes of the line start at tick {2}", n);
    case SeqCmd::Cut: return with("{1}: Note cut, the notes of the line stop at tick {2}", n);
    case SeqCmd::Shape: return with("{1}: Envelope shape {2}", n);
    case SeqCmd::Offset:
        return with("{1}: Sample offset, the DMA samples start {2} frames in", std::to_string(v * ymengine::kOffsetCmdFrames));
    case SeqCmd::Fine: return with("{1}: Fine tune, {2} cents", signedNum(v - ymengine::kFineCmdCenter));
    case SeqCmd::Lfo: return onOff("{1}: LFO on", "{1}: LFO off");
    case SeqCmd::Mod: {
        if (v < 2) return onOff("{1}: Modulation table on", "{1}: Modulation table off");
        // A pitch table of the bank: its number and its name.
        const size_t t = size_t(v) - 1;
        if (t > bank.size() || !bank[t - 1].table.length)
            return with("{1}: Pitch table {2}, which the bank does not hold: the sound's own rows play", std::to_string(t));
        const std::string& name = bank[t - 1].name;
        return with("{1}: Pitch table {2} of the bank, taken by the notes at their attack",
                    name.empty() ? std::to_string(t) : std::to_string(t) + " " + name);
    }
    case SeqCmd::Arpeggiator: return onOff("{1}: Arpeggiator on", "{1}: Arpeggiator off");
    case SeqCmd::VolGlide: return onOff("{1}: Volume glide to the VOL of the next step", "{1}: Volume glide off");
    case SeqCmd::EnvCurve:
    case SeqCmd::NoiseCurve:
        return with(k == SeqCmd::EnvCurve ? "{1}: Buzzer Slide curve, {2}" : "{1}: Noise Slide curve, {2}",
                    gemui::uiString(ymseq::kSlideCurveNames[size_t(std::clamp(v, 0, int(ymseq::kSlideCurveNames.size()) - 1))]));
    case SeqCmd::Insert: return with("{1}: Insert, {2} % of the track through its effects", n);
    case SeqCmd::Send: return with("{1}: Send, {2} % to the send bus", n);
    case SeqCmd::FxSet: return with("{1}: Step effects, slot {2} in place of the TRACK FX", n);
    case SeqCmd::MasterSet: return with("{1}: Master effects, slot {2} in place of the MASTER FX", n);
    case SeqCmd::DigiChannel:
        return with("{1}: Digidrum Channel {2}", std::string(1, char('A' + std::clamp(v, 0, ymengine::kDigiChannelCmdMax))));
    case SeqCmd::SteBass: return with("{1}: STE bass, {2} dB", signedNum(ymengine::steToneCmdDb(v)));
    case SeqCmd::SteTreble: return with("{1}: STE treble, {2} dB", signedNum(ymengine::steToneCmdDb(v)));
    case SeqCmd::LmcMaster: return with("{1}: STE volume, {2} dB", std::to_string(ymengine::lmcMasterDb(v)));
    case SeqCmd::LmcLeft: return with("{1}: STE left, {2} dB", std::to_string(ymengine::lmcSideDb(v)));
    case SeqCmd::LmcRight: return with("{1}: STE right, {2} dB", std::to_string(ymengine::lmcSideDb(v)));
    case SeqCmd::LmcMix:
        return line(v == ymengine::kLmcMixYm ? "{1}: STE mix, the YM with the DMA sound" : "{1}: STE mix, the DMA sound alone");
    case SeqCmd::SidDepth: return with("{1}: SID depth, {2}", signedNum(v - ymengine::kSidDepthCmdCenter));
    case SeqCmd::TimerBDetune: return with("{1}: Timer B detune, {2} cents", signedNum(v - ymengine::kTimerBCmdCenter));
    case SeqCmd::Strum:  // uxx: the notes of a chord played one after the other
        return v > ymengine::kStrumCmdCenter
                   ? with("{1}: Strum up, {2} ticks apart", std::to_string(v - ymengine::kStrumCmdCenter))
               : v < ymengine::kStrumCmdCenter
                   ? with("{1}: Strum down, {2} ticks apart", std::to_string(ymengine::kStrumCmdCenter - v))
                   : line("{1}: Strum off, the voices together");
    case SeqCmd::VolMode:  // vxx
        return line(v == ymengine::kVolModeSubtracted ? "{1}: Step volume Subtracted, VOL takes its steps off each frame"
                                                      : "{1}: Step volume Scaled, VOL lowers the whole sound");
    default: return line("{1}");
    }
}
}  // namespace

// Field under p: the track column (from the shown tracks and their widths), the line (header excluded), the field from
// the character; the BPM and TIK columns and the fold marks flagged.
std::optional<TrackerGrid::Hit> TrackerGrid::hitAt(gemui::Point p) const {
    const Rect b = bounds();
    if (!b.contains(p) || p.y < b.y + headH() || p.y >= b.y + b.h - kStatusH) return std::nullopt;
    Hit h;
    h.step = w_.firstRow_ + (p.y - b.y - headH()) / rowH();
    if (h.step < 0 || h.step >= w_.steps()) return std::nullopt;  // the empty lines of a fixed cursor
    const int cx = (p.x - b.x) / kCharW;
    if (cx < kLeftChars) {
        h.bpm = cx >= 4 && cx < 7;
        h.tik = cx >= 8 && cx < 10;
        if (!h.bpm && !h.tik) return std::nullopt;
        return h;
    }
    int x = kLeftChars;
    for (int t : w_.shownTracks()) {
        const int w = w_.trackChars(t);
        if (cx < x + w) {
            h.track = t;
            const int c = cx - x;
            // The field under the pointer; the separators belong to the field after them.
            const int n = w_.fields(t);
            h.field = 0;
            for (int f = 0; f < n; ++f)
                if (c >= w_.fieldChar(t, f)) h.field = f;
            // The marks: the chord mark after the voice columns, the end mark before the gap; on a
            // collapsed track, its one mark.
            if (w_.collapsed(t)) h.mark = c == w_.noteChars() ? 3 : 0;
            else if (c == w_.noteChars() + (w_.noteChars() + 1) * w_.voiceColumns(t)) h.mark = 1;
            else if (c == w - 2) h.mark = 2;
            return h;
        }
        x += w;
    }
    return std::nullopt;
}

// Rectangle of a field from fieldChar and fieldWidth, at the line's place below the header.
Rect TrackerGrid::fieldRect(int track, int step, int field) const {
    const Rect b = bounds();
    const int row = step - w_.firstRow_;
    if (row < 0 || row >= rows() - 1) return {};
    int x = kLeftChars;
    for (int t : w_.shownTracks()) {
        if (t == track)
            return {b.x + (x + w_.fieldChar(t, field)) * kCharW, b.y + headH() + row * rowH(),
                    w_.fieldWidth(t, field) * kCharW, rowH()};
        x += w_.trackChars(t);
    }
    return {};
}

// The lines and the tracks the pads cover, as the Piano Roll's frame: over the lines' area only,
// an edge beyond the lines or the columns shown out of sight; the frame on the edge of its cells, half outside.
// The controller frame's edges out of sight, left and right: only where a track of the frame with a column of its own
// is not shown; a Digidrum track merged into its YM voice's column has none (Indus, 23/12/2026 09:27:
// Pipeworx's frame left open on the right, past the last column).
std::pair<bool, bool> TrackerWindow::ctrlFrameOut(const std::vector<int>& shown) const {
    std::pair<bool, bool> out{false, false};
    const SessionWindow::SeqFrame& f = m_.sessionWindow().seqFrame();
    if (!f.tracker || shown.empty()) return out;
    const std::vector<int>& cols = trackColumns();
    const size_t firstPos = columnPos(cols, shown.front());
    for (size_t k = 0; k < cols.size(); ++k) {
        const int t = cols[k];
        if (t < f.row0 || t >= f.row0 + f.rows || std::find(shown.begin(), shown.end(), t) != shown.end()) continue;
        (k < firstPos ? out.first : out.second) = true;
    }
    return out;
}

void TrackerGrid::paintCtrlFrame(gemui::Painter& p, const std::vector<int>& shown, const std::vector<int>& chars) const {
    const SessionWindow::SeqFrame& f = w_.m_.sessionWindow().seqFrame();
    if (!f.tracker || shown.empty()) return;
    const Rect b = bounds();
    const int left = b.x + kLeftChars * kCharW, rh = rowH(), top = b.y + headH();
    const int bottom = top + (rows() - 1) * rh;
    int x = left, x0 = INT_MAX, x1 = INT_MIN;
    for (size_t i = 0; i < shown.size(); ++i) {
        const int w = chars[i] * kCharW;
        if (shown[i] >= f.row0 && shown[i] < f.row0 + f.rows) {
            x0 = std::min(x0, x);
            x1 = std::max(x1, x + w);
        }
        x += w;
    }
    const int colsEnd = std::min(x, b.right());
    constexpr int kOut = 12;  // an edge out of sight: beyond the clip, frame included
    const auto [outLeft, outRight] = w_.ctrlFrameOut(shown);
    if (outLeft) x0 = left - kOut;
    if (outRight) x1 = colsEnd + kOut;
    int y0 = top + (f.col0 - w_.firstRow_) * rh, y1 = y0 + f.cols * rh;
    if (x0 >= x1 || y1 <= top || y0 >= bottom) return;
    y0 = std::max(y0, top - kOut);
    y1 = std::min(y1, bottom + kOut);
    const gemui::ClipScope clip(p, Rect{left - 4, top, colsEnd - left + 8, bottom - top}.intersect(b));
    SessionGrid::paintFrame(p, Rect{x0 + 2, y0 + 2, x1 - x0 - 4, y1 - y0 - 4});
}

int TrackerGrid::sliderY() const { return w_.vuShown() ? kSliderY : kVuY; }

int TrackerGrid::levelsH() const {
    const bool vu = w_.vuShown(), slider = w_.sliderShown();
    return vu && slider ? kLevelH : vu ? kVuH + 2 : slider ? kSliderH : 0;
}

int TrackerGrid::buttonsH() const { return kButtonsH + levelsH(); }

Rect TrackerGrid::sliderRect(int t) const {
    if (!w_.sliderShown()) return {};
    const Rect b = bounds();
    int vx = b.x + kLeftChars * kCharW;
    for (int s : w_.shownTracks()) {
        const int tw = w_.trackChars(s) * kCharW;
        if (s == t) return {vx + 1, b.y + sliderY(), tw - 8, kSliderH};
        vx += tw;
    }
    return {};
}

void TrackerGrid::paint(gemui::Painter& p) {
    // The CH column's channels a table a chip and a pattern for this frame (O1).
    w_.digiChCache_.clear();
    w_.digiChCacheOn_ = true;
    struct CacheOff {
        const TrackerWindow& w;
        ~CacheOff() { w.digiChCacheOn_ = false; }
    } cacheOff{w_};
    const Rect b = bounds();
    const int top = b.y + headH();
    // The columns shown and their widths, once for the whole frame (O-B3): shownTracks was built three times
    // here and trackChars called nine, seven of them inside the loop of the lines, although neither changes while a
    // frame is painted. chars[i] goes with shown[i].
    // What each column shows, read once too (optimisation review 27/11/2026, OU2): shapes[i] goes with shown[i].
    const std::vector<int> shown = w_.shownTracks();
    // The lines with a point of a curve, per column, once for the frame (optimisation review of
    // 27/11/2026 evening, OP1: autoPointAt went through the Song's entries and curves for every cell).
    const std::vector<std::vector<bool>> autoLines = w_.autoPointLines(shown);
    // Merge Digi in the Session: per column, the track of the two whose clip does not play (mergeSilent).
    std::vector<int> silentOf;
    silentOf.reserve(shown.size());
    for (const int t : shown) silentOf.push_back(w_.silentOf(t));
    // The columns' parts of the line played where the track that plays it is silent: its monochrome rules dotted.
    std::vector<std::pair<int, int>> dotSpans;
    std::vector<TrackerWindow::ColumnShape> shapes;
    std::vector<int> chars;
    shapes.reserve(shown.size());
    chars.reserve(shown.size());
    for (const int t : shown) {
        shapes.push_back(w_.columnShape(t));
        chars.push_back(w_.trackChars(shapes.back(), t));
    }
    // The lines stop at the last track's column (Indus, 04/12/2026 04:38-04:43): the line played, the cursor's
    // line, the bars and beats and the changes of pattern; past it, the window's grey in Color, white otherwise.
    int colsEnd = b.x + kLeftChars * kCharW - 3;
    for (const int cw : chars) colsEnd += cw * kCharW;
    colsEnd = std::min(colsEnd, b.right());
    const gemui::Color pastBg = gemui::falconLook() ? colors::kFace : colors::kWhite;
    // The line height and the options of the frame, read once (OU2: rowH reads a preference).
    const int rh = rowH();
    const bool vuShown = w_.vuShown(), sliderShown = w_.sliderShown();
    const bool fixed = w_.fixedCursor();
    // The lines' area: each line drawn fills its whole width, so the white and the colour look's columns go only
    // around it, and on the lines left empty once they are drawn (each pixel filled once, not three times).
    const Rect lines = Rect{b.x, top, b.w, (rows() - 1) * rh}.intersect(b);
    p.fill({b.x, b.y, b.w, lines.y - b.y}, colors::kWhite);
    p.fill({b.x, lines.bottom(), b.w, b.bottom() - lines.bottom()}, colors::kWhite);
    // The names of the columns under the track buttons, Ln, BPM and TK (TIK) with them.
    const int ly = b.y + buttonsH() - 2;
    p.text(" Ln BPM TK", b.x, ly, 16, colors::kBlack);
    // The levels: under each track's button, its VU meter from the left, the held peak a 2 px mark;
    // under it, its volume slider.
    // Each an option.
    if (vuShown || sliderShown) {
        int vx = b.x + kLeftChars * kCharW;
        for (size_t i = 0; i < shown.size(); ++i) {
            const int t = shown[i];
            const int tw = chars[i] * kCharW;
            if (vuShown) w_.vu().paint(p, {vx + 1, b.y + kVuY, tw - 8, kVuH}, t, false);
            if (sliderShown)
                paintLevelSlider(p, {vx + 1, b.y + sliderY(), tw - 8, kSliderH}, w_.m_.mix_.faderValue(t));
            vx += tw;
        }
    }
    // The cursor's marks (Indus, 13/11/2026): the name of its column in reverse video, the column woven in grey
    // under it, its line in grey and its number in reverse video. The column: the field and the name over it.
    const int curT = w_.cursorTrack(), curS = w_.cursorRow(), curF = w_.cursorField();
    int markX = -1, markW = 0;
    std::vector<int> autoRules;  // x of the dotted rule before each track's curve columns
    {
        const gemui::RawText raw;
        int lx = b.x + kLeftChars * kCharW;
        for (size_t k = 0; k < shown.size(); ++k) {
            const int t = shown[k];
            const std::string lab = w_.columnLabels(t);
            int from = -1, to = -1;
            if (t == curT) {
                from = w_.fieldChar(t, curF);
                to = from + w_.fieldWidth(t, curF);
                // The name the field is under: the word that overlaps it.
                for (int i = from; i < to && i < int(lab.size()); ++i)
                    if (lab[size_t(i)] != ' ') {
                        int a = i, z = i;
                        while (a > 0 && lab[size_t(a - 1)] != ' ') --a;
                        while (z + 1 < int(lab.size()) && lab[size_t(z + 1)] != ' ') ++z;
                        from = std::min(from, a);
                        to = std::max(to, z + 1);
                        break;
                    }
                markX = lx + from * kCharW;
                markW = (to - from) * kCharW;
                p.fill({markX, ly, markW, 16}, colors::kBlack);
            }
            // The names of the curve columns (Indus, 02/12/2026 03:01, mock-up C) on a grey weave, in the track's
            // colour in the Color look; a dotted rule, a dot every 4 px, before them down the lines.
            const int ac = w_.autoChar(t);
            if (ac >= 0) {
                gemui::Color tint = kCurWeftColor;  // the AUTO names' weave: not the cursor's, unchanged
                if (!(gemui::falconLook() && w_.m_.trackTint(t, tint))) tint = kCurWeftColor;
                gemui::Tile weft;
                weft.w = weft.h = 2;
                weft.px[0] = weft.px[3] = colors::kWhite;
                weft.px[1] = weft.px[2] = tint;
                for (int c = ac; c + 3 <= int(lab.size()); c += 4)
                    if (!(c < to && c + 3 > from)) p.tile({lx + c * kCharW - 2, ly, 3 * kCharW + 3, 16}, weft, {0, 0});
                autoRules.push_back(lx + ac * kCharW - 4);
            }
            for (size_t i = 0; i < lab.size(); ++i)
                if (lab[i] != ' ' && lx + int(i) * kCharW < b.right())
                    p.text(std::string(1, lab[i]), lx + int(i) * kCharW, ly, 16,
                           int(i) >= from && int(i) < to ? colors::kWhite : colors::kBlack);
            lx += chars[k] * kCharW;
        }
    }
    // The HOST line (Indus, 04/12/2026 23:02): under each track's column, the notes the host holds on it.
    if (hostH()) {
        const int hy = ly + kLabelsH;
        const gemui::RawText raw;
        p.text(" HOST", b.x, hy, 16, colors::kBlack);
        int hx = b.x + kLeftChars * kCharW;
        for (size_t k = 0; k < shown.size(); ++k) {
            const auto& live = w_.m_.hostLive_[size_t(shown[k])];
            std::string txt;
            for (int nn = 0; nn < 128; ++nn)
                if (live[size_t(nn)]) {
                    std::string one = trackerNoteText(nn, shapes[k].latin);
                    while (!one.empty() && one.back() == ' ') one.pop_back();
                    txt += (txt.empty() ? "" : " ") + one;
                }
            const size_t room = size_t(std::max(0, chars[k] - 1));
            if (txt.size() > room) txt = txt.substr(0, room);
            if (!txt.empty() && hx < b.right()) p.text(txt, hx, hy, 16, colors::kBlack);
            hx += chars[k] * kCharW;
        }
    }
    p.fill({b.x, top - 2, b.w, 2}, colors::kBlack);
    const int n = rows() - 1;
    const int beat = std::max(1, w_.m_.seq_.beatSteps()), bar = std::max(1, w_.m_.seq_.barSteps());
    const auto blk = w_.block();
    const bool hex = w_.hexLines();
    const bool guillemet = gemui::Font::glyph(U'»') != gemui::Font::glyph(U'?');
    const ymseq::Pattern& pat = w_.proj().cur();
    // The text of a line: the 8x8 font's glyphs from the line's top (the line box of 8 px text, taller than the
    // glyphs, put them above it).
    const bool small = w_.smallFont();
    const int lift = small ? -gemui::Font::raster(8, gemui::Font::glyph(U'C'), 0).top : 0;
    // The line played in monochrome (Indus, 02/12/2026 11:30, his picks A and B, a choice of Settings > Tracker):
    // Framed, white between two 2 px black rules; Inverse, white on black, its lines drawn a second time in the
    // area of the line played (invPass) with the inks swapped. Green in Color and in the prototype's look.
    const bool monoLine = !gemui::falconLook() && !gemui::prototypeLook();
    const bool inverseLine = monoLine && w_.m_.host_.preference("trackerPlayLine", "framed") == "inverse";
    bool invPass = false;
    bool topPass = false;  // the line played drawn again last: no loop marks, nothing recorded
    const auto inv = [&](gemui::Color c) { return !invPass ? c : c == colors::kWhite ? colors::kBlack : colors::kWhite; };
    const auto put = [&](std::string_view t, int x, int y, gemui::Color col) {
        col = inv(col);
        if (small) p.textAt(t, x, y + lift, 8, col);
        else p.text(t, x, y, 16, col);
    };
    // Centered while a Song plays (Indus, 14/11/2026 01:49-01:51): above line 0 and past the last line, the
    // lines of the pattern played before and of the one played after, as if they were the current one; a red rule
    // and the pattern's name where the pattern changes. Empty only before the Song's start and after its end.
    // Paged (Indus, 02/12/2026 11:08): past the last line, the pattern played after it, nothing above line 0.
    const bool paged = !fixed && w_.ses().trackerFollow && !w_.sessionMode();
    SeqWindow::SongSides sides =
        (fixed || paged) && w_.playStep_ >= 0 ? w_.m_.seq_.songSides() : SeqWindow::SongSides{};
    if (paged) {
        sides.prev = -1;
        sides.before.clear();
    }
    const ymseq::Pattern* prevP = sides.prev >= 0 ? &w_.proj().patterns[size_t(sides.prev)] : nullptr;
    const ymseq::Pattern* nextP = sides.next >= 0 ? &w_.proj().patterns[size_t(sides.next)] : nullptr;
    // Their first steps on the curves' time line, for the AUTO columns (Indus, 26/11/2026 09:45).
    const auto sideAt = [](const std::vector<SeqWindow::Side>& v, int pat) -> std::optional<double> {
        if (v.empty() || v.front().pat != pat || v.front().written < 0) return std::nullopt;
        return double(v.front().written);
    };
    const std::optional<double> prevAt = prevP ? sideAt(sides.before, sides.prev) : std::nullopt;
    const std::optional<double> nextAt = nextP ? sideAt(sides.after, sides.next) : std::nullopt;
    // The patterns beside, as many as the lines need (Indus, 07/12/2026 03:41, in Main Menu a pattern of one
    // step before the loop point left the rest empty): the Song as played on either side, the nearest first, as the
    // Piano Roll lays it out; without it, the patterns the engine plays before and after.
    // The Song laid out from its start does not hold the wrap to the loop point: the engine's own neighbour, when it is
    // not the first of a list, wins (the Song's last entry above the loop point played again, its loop point after).
    if (sides.prev >= 0 && !sides.before.empty() && sides.before.front().pat != sides.prev) sides.before.clear();
    if (sides.next >= 0 && !sides.after.empty() && sides.after.front().pat != sides.next) sides.after.clear();
    struct Beside {
        const ymseq::Pattern* p = nullptr;  // none: not beside, or a Rest (rest)
        int s = 0, pat = -1;
        std::optional<double> at;  // its first step on the curves' time line
        bool rest = false;
    };
    const auto fromSide = [&](const SeqWindow::Side& d, int s) {
        Beside r;
        if (d.pat < 0) {
            r.rest = true;
            return r;
        }
        r.p = &w_.proj().patterns[size_t(d.pat)];
        r.s = s;
        r.pat = d.pat;
        if (d.written >= 0) r.at = double(d.written);
        return r;
    };
    const auto beside = [&](int at) -> Beside {
        if (at >= w_.steps()) {
            int o = at - w_.steps();
            if (sides.after.empty()) {
                if (nextP && o < nextP->steps) return {nextP, o, sides.next, nextAt, false};
                return {};
            }
            for (const SeqWindow::Side& d : sides.after) {
                if (o < std::max(1, d.steps)) return fromSide(d, o);
                o -= std::max(1, d.steps);
            }
            return {};
        }
        if (at >= 0) return {};
        int o = -at - 1;  // lines above line 0, the nearest 0
        if (sides.before.empty()) {
            if (prevP && o < prevP->steps) return {prevP, prevP->steps - 1 - o, sides.prev, prevAt, false};
            return {};
        }
        for (const SeqWindow::Side& d : sides.before) {
            const int len = std::max(1, d.steps);
            if (o < len) return fromSide(d, len - 1 - o);
            o -= len;
        }
        return {};
    };
    const auto patLabel = [](int pt) {
        return std::string(1, ymseq::bankLetter(pt)) + std::to_string(pt % ymseq::kBankSize + 1);
    };
    // A track's column in the colour look at step s (-1: below the last line): white or grey in turn, the beats and
    // bars a shade darker; a track with a colour takes it, faded (Indus, 20/11/2026 02:39): 18 % of it
    // over white in a white column, 28 % in a grey one.
    const auto columnColor = [&](int t, int column, int s) {
        const bool white = column % 2 == 0;
        gemui::Color tint{};
        if (w_.m_.trackTint(t, tint)) {
            const gemui::Color base = gemui::mix(tint, colors::kPaper, white ? 0.18 : 0.28);
            if (s < 0) return base;
            return s % bar == 0 ? gemui::mix(colors::kBlack, base, 0.12)
                   : s % beat == 0 ? gemui::mix(colors::kBlack, base, 0.06) : base;
        }
        if (s < 0) return white ? colors::kPaper : kColGrey;
        return white ? (s % bar == 0 ? kBar : s % beat == 0 ? kQtr : colors::kPaper)
                     : (s % bar == 0 ? kFaceBar : s % beat == 0 ? kFaceQtr : kColGrey);
    };
    // The colour look: each track's column grey or white down to the bottom, past the last line too (Indus, 15/11/2026
    // 15:21).
    // An empty band of the lines' area (or the part below it): white, then the columns.
    const auto emptyBand = [&](int y0, int y1) {
        if (y1 <= y0) return;
        p.fill({b.x, y0, b.w, y1 - y0}, colors::kWhite);
        if (!gemui::falconLook()) return;
        int cx = b.x + kLeftChars * kCharW, column = 0;
        for (size_t k = 0; k < shown.size(); ++k) {
            const int cw = chars[k] * kCharW;
            const int x0 = cx - 3, x1 = std::min(cx + cw - 4, b.right());
            if (x1 > x0) p.fill({x0, y0, x1 - x0, y1 - y0}, columnColor(shown[k], column, -1));
            cx += cw;
            ++column;
        }
    };
    if (gemui::falconLook()) {  // below the lines' area, the columns down to the bottom
        int cx = b.x + kLeftChars * kCharW, column = 0;
        const int y1 = std::max(lines.bottom(), b.bottom());
        for (size_t k = 0; k < shown.size(); ++k) {
            const int cw = chars[k] * kCharW;
            const int x0 = cx - 3, x1 = std::min(cx + cw - 4, b.right());
            if (x1 > x0)
                p.fill({x0, lines.bottom(), x1 - x0, y1 - lines.bottom()}, columnColor(shown[k], column, -1));
            cx += cw;
            ++column;
        }
    }
    const ymseq::EditContext scaleOf = w_.editContext();  // the Scale of the greyed notes, read once (B-1)
    std::vector<std::pair<int, int>> drawnBands;  // the lines drawn: y and bottom, in order
    std::vector<std::pair<int, std::string>> seams;  // y of a change of pattern, the name of the one starting there
    // Smooth scrolling, Centered while playing (Indus, 15/11/2026 23:04): the lines move up by the pixel
    // between two steps, the line played a fixed band in the middle that the lines go through.
    const bool band = fixed && w_.playStep_ >= 0;
    const int off = band ? std::clamp(int(w_.playFrac_ * rh), 0, rh - 1) : 0;
    const Rect bandRect{b.x, top + (n / 2) * rh, colsEnd - b.x, rh};
    const Rect clipBefore = p.clip();
    p.setClip(clipBefore.intersect({b.x, top, b.w, n * rh}));
    const auto drawLines = [&] {
    for (int r = 0; r < n + (off > 0 ? 1 : 0); ++r) {
        const int at = w_.firstRow_ + r;
        const Beside bs = beside(at);
        const bool side = bs.p != nullptr;
        if (bs.rest) continue;  // a Rest or a Note-off of the Song beside: empty lines
        if (!side && at < 0) continue;  // above line 0 with a fixed cursor: empty
        if (!side && at >= w_.steps()) break;
        const int s = side ? bs.s : at;
        const ymseq::Pattern& src = side ? *bs.p : pat;
        const int y = top + r * rh - off;
        if (!invPass && !topPass && ((side && s == 0) || (!side && at == 0 && (prevP || !sides.before.empty()))))
            seams.emplace_back(y, patLabel(side ? bs.pat : w_.proj().current));
        // A line farther than a line from the area to paint draws nothing there.
        if (Rect{b.x, y - rh, b.w, 3 * rh}.intersect(p.clip()).empty()) continue;
        if (!invPass && !topPass) drawnBands.emplace_back(y, y + rh);
        const bool play = !side && s == w_.playStep_;
        const bool cursorLine = !side && s == curS;
        const gemui::Color rowBg = s % bar == 0 ? kBar : s % beat == 0 ? kQtr : colors::kWhite;
        gemui::Color bg = rowBg;
        if (cursorLine) bg = gemui::falconLook() ? kFaceCur : kCurLine;  // darker than the grey columns
        if (play && !band && !monoLine) bg = colors::kGreen;
        if (invPass) bg = colors::kBlack;
        p.fill({b.x, y, colsEnd - b.x, rh}, bg);
        if (colsEnd < b.right() && !invPass) p.fill({colsEnd, y, b.right() - colsEnd, rh}, pastBg);
        // The colour look (Indus, 15/11/2026 15:12): the tracks' columns white, grey, white..., between their
        // rules, the beats and bars a shade darker in each.
        if (gemui::falconLook() && (!play || band) && !cursorLine) {
            int cx = b.x + kLeftChars * kCharW, column = 0;
            int end = cx - 3;  // the zone past the last column keeps the window's grey, without the beats (15:32)
            for (const int cw : chars) end += cw * kCharW;
            if (end < b.right()) p.fill({end, y, b.right() - end, rh}, colors::kFace);
            for (size_t k = 0; k < shown.size(); ++k) {
                const int cw = chars[k] * kCharW;
                const gemui::Color c = columnColor(shown[k], column++, s);  // white first (Indus, 15/11/2026 15:30)
                const int x0 = cx - 3, x1 = std::min(cx + cw - 4, b.right());
                if (x1 > x0) p.fill({x0, y, x1 - x0, rh}, c);
                cx += cw;
            }
        }
        // The cursor's column, woven; on the line played too where it passes through the band, above and under it
        // (Indus, 05/12/2026 06:11).
        if (!cursorLine && (!play || band) && markW > 0 && !invPass) {
            gemui::Tile weft;
            weft.w = weft.h = 2;
            gemui::Color base = bg;  // in the colour look, that of the cursor's column
            if (gemui::falconLook()) {
                int cx = b.x + kLeftChars * kCharW, column = 0;
                for (size_t k = 0; k < shown.size(); ++k) {
                    const int cw = chars[k] * kCharW;
                    if (markX >= cx - 3 && markX < cx + cw - 4) base = columnColor(shown[k], column, s);
                    cx += cw;
                    ++column;
                }
            }
            weft.px[0] = weft.px[3] = base;
            weft.px[1] = weft.px[2] = gemui::falconLook() ? kCurWeftColor : kCurWeft;
            // Anchored on the lines: the weave moves with them while they scroll, as their copy does.
            // The line played: only where it shows above and under the band (the band itself as it was).
            const int y0 = y, y1 = y + rh;
            if (!play) {
                p.tile({markX, y, markW - 2, rh}, weft, {b.x, top - off});
            } else {
                if (bandRect.y > y0) p.tile({markX, y0, markW - 2, std::min(y1, bandRect.y) - y0}, weft, {b.x, top - off});
                if (bandRect.bottom() < y1)
                    p.tile({markX, std::max(y0, bandRect.bottom()), markW - 2, y1 - std::max(y0, bandRect.bottom())}, weft,
                           {b.x, top - off});
            }
        }
        // the fixed playhead band of smooth scrolling
        if (band && !monoLine) p.fill(bandRect.intersect({b.x, y, b.w, rh}), colors::kGreen);
        // Text of the playhead's line in black (Indus, 11/11/2026 16:15).
        const gemui::Color ink = colors::kBlack;
        char num[8];
        if (hex) std::snprintf(num, sizeof num, " %02X", s);
        else std::snprintf(num, sizeof num, "%3d", s + 1);
        if (cursorLine) p.fill({b.x + kCharW / 2, y, 3 * kCharW - kCharW / 2, rh}, inv(colors::kBlack));
        put(num, b.x, y, cursorLine ? colors::kWhite : play ? ink : kNum);
        // A bookmark: a red mark at the left of the number.
        // black in monochrome
        if (!side && w_.markAt(s)) p.fill({b.x, y + 1, 3, rh - 2}, monoLine ? colors::kBlack : colors::kLed);
        const int bpm = src.bpm[size_t(s)];
        if (bpm) {
            std::snprintf(num, sizeof num, "%3d", bpm);
            put(num, b.x + 4 * kCharW, y, ink);
        } else {
            put("...", b.x + 4 * kCharW, y, play ? ink : kDot);
        }
        // TIK: the ticks of a line set at this line, by whichever track holds it.
        if (const int tik = side ? 0 : w_.ticksAt(s)) {
            std::snprintf(num, sizeof num, "%2d", tik);
            put(num, b.x + 8 * kCharW, y, ink);
        } else {
            put("..", b.x + 8 * kCharW, y, play ? ink : kDot);
        }
        int x = b.x + kLeftChars * kCharW;
        for (size_t k = 0; k < shown.size(); ++k) {
            const int t = shown[k];
            const int w = chars[k];
            // A track with a length of its own, on a line of a pattern beside (Indus, 16/11/2026 08:22): the
            // step it plays there, the steps since playback started modulo its length, read in that pattern's lane.
            const int plen = w_.proj().tracks[size_t(t)].length;
            int ts = side && plen > 0 && w_.playAbs_ >= 0
                               ? int(((w_.playAbs_ + at - w_.playStep_) % plen + plen) % plen)
                               : s;
            // T1: in Session, the column's own clip.
            const ymseq::Pattern* colP = side ? &src : w_.columnPattern(t);
            // Centered: past the loop, the line of the loop the track plays there, pale, a dotted rule at
            // the right of the column; the lines beside the pattern that the track plays from its loop too.
            const int rep = side ? -1 : w_.repeatOf(t, s);
            if (rep >= 0) ts = rep;
            const bool repeat = rep >= 0 || (side && plen > 0 && ts != s);
            // The step of the Digidrum track merged into the column (Indus, 09/12/2026 04:10): its own, not
            // the host's loop (a host of 12 steps in Red Quartz showed its note where the snare plays).
            int dts = s;
            if (const int dt = w_.digiTrackOf(t); dt >= 0 && side) {
                const int dlen = w_.proj().tracks[size_t(dt)].length;
                if (dlen > 0 && w_.playAbs_ >= 0) dts = int(((w_.playAbs_ + at - w_.playStep_) % dlen + dlen) % dlen);
            }
            const bool dead = ts >= w_.laneLength(t, colP);
            // its own row green, not the line's; in Session, a column whose clip does not play: none (T3)
            // Centered (Indus, 09/12/2026 04:18-04:20): on the line played, the column of a track showing a
            // repeat of its own loop is pale green, the loop played again (it was grey there, by turns, once the loop
            // had shifted from the lines).
            // With smooth scrolling the lines move under a fixed band: the pale green follows the band, over
            // whichever lines it covers (Indus, 10/12/2026 01:38: it was drawn on the whole line played, a line above
            // the band while the lines scrolled, and the repeat under the band stayed without it).
            const Rect colRow{x, y, (w - 1) * kCharW, rh};
            // Merge Digi in the Session (Indus, 22/12/2026 21:17): of the two tracks of the column, the part
            // of the one whose clip does not play, grey; on a row lit, pale green (dotted rules in monochrome).
            const bool hit = w_.digiPlayedAt(t, dts, ts, side ? &src : nullptr);
            const bool muted = !side && silentOf[k] == (hit ? 2 : 1);
            const bool paleLine = rep >= 0 && (band ? !bandRect.intersect(colRow).empty() : play);
            if (paleLine && !monoLine) p.fill(band ? bandRect.intersect(colRow) : colRow, kGreenPale);
            if (const int pr = w_.polyRow(t);
                !side && !paleLine && (pr >= 0 || pr == TrackerWindow::kSilentRow) && (pr == s) != play)
                if (!monoLine || play) {
                    p.fill({x, y, (w - 1) * kCharW, rh},
                           inv(play ? (cursorLine ? (gemui::falconLook() ? kFaceCur : kCurLine) : rowBg) : colors::kGreen));
                } else {  // monochrome: the track's own row between two black rules
                    for (int dx = 0; dx < (w - 1) * kCharW; dx += muted ? 4 : (w - 1) * kCharW) {
                        const int rw = muted ? std::min(2, (w - 1) * kCharW - dx) : (w - 1) * kCharW;
                        p.fill({x + dx, y, rw, 2}, colors::kBlack);
                        p.fill({x + dx, y + rh - 2, rw, 2}, colors::kBlack);
                    }
                }
            if (muted && !paleLine) {
                const int pr = w_.polyRow(t);  // only on the columns of a silent track (O1)
                const bool lit = pr >= 0 || pr == TrackerWindow::kSilentRow ? pr == s : play;
                if (lit && !monoLine) p.fill(band && play ? bandRect.intersect(colRow) : colRow, kGreenPale);
                if (lit && monoLine && play && !topPass && !invPass) dotSpans.emplace_back(x, x + (w - 1) * kCharW);
            }
            if (!side && blk && t >= blk->t1 && t <= blk->t2 && s >= blk->s1 && s <= blk->s2 && !play && !invPass && !topPass)
                // Laid over the line at a quarter (Indus, 24/12/2026 02:55-02:57): the cursor's line, the beats
                // and bars and the cursor's column show through it, as the line played in Centered; the same green
                // as before on white (the Piano Roll's grey in monochrome).
                p.shade({x, y, (w - 1) * kCharW, rh}, monoLine ? colors::kBlack : kSelInk, 0.25);
            const TrackerWindow::ColumnShape& shape = shapes[k];
            std::string cell = w_.cellText(shape, t, ts, colP, side ? bs.at : std::nullopt, dts);
            // Beyond the end of the track's loop (Indus, 08/12/2026 03:26): "-" in place of the empty fields'
            // ".", so that the end of a loop of its own reads at a glance (polymetry).
            if (dead) std::replace(cell.begin(), cell.end(), '.', '-');
            uint64_t off = w_.offScale(shape, t, ts, colP, scaleOf.scale, scaleOf.scaleRoot);  // notes outside the Scale, greyed
            // CH: in ink, on the lines with a hit only (greyed a channel carried from above).
            // Merge Digi: a hit marked, to be found among the notes (Indus, 26/11/2026 11:09, his pick of the
            // mock-ups): a bar at the left of the note; in Color the note's field in the Digidrum track's colour
            // (a pale amber when it has none), in monochrome a frame around it.
            if (hit && !muted) {
                const int nw = shape.noteChars * kCharW;
                // Its INS, VOL and effects too (Indus, 22/12/2026 08:45, « avec la même couleur de fond que
                // la note »): from the INS field to the last effect column, the chord voices between left as they are.
                const int vb = (shape.noteChars + 1) * shape.voices;
                const int f0 = shape.noteChars + 1 + vb,
                          f1 = shape.noteChars + (shape.fx > 0 ? 6 + 4 * shape.fx : 6) + vb - (shape.ins ? 0 : 4);
                const bool fields = !shape.collapsed;
                // On the line played the green stays (Indus, 09/12/2026 04:02): the field's colour is left
                // out there, the bar alone marks the hit (the band of Centered is drawn again over it, topPass).
                if (gemui::falconLook() && !topPass && !(play && !band)) {
                    gemui::Color tint = kDigiPale;
                    if (!w_.m_.trackTint(w_.digiTrackOf(t), tint)) tint = kDigiPale;
                    p.fill({x - 1, y, nw + 2, rh}, tint);
                    if (fields) p.fill({x + f0 * kCharW - 1, y, (f1 - f0) * kCharW, rh}, tint);
                } else if (!gemui::falconLook()) {
                    // In monochrome the frame around the note, and one around the INS, VOL and effects.
                    const auto frame = [&](int fx0, int fw) {
                        p.fill({fx0, y, fw, 1}, inv(colors::kBlack));
                        p.fill({fx0, y + rh - 1, fw, 1}, inv(colors::kBlack));
                        p.fill({fx0 + fw - 1, y, 1, rh}, inv(colors::kBlack));
                    };
                    frame(x - 2, nw + 3);
                    if (fields) {
                        const int fx0 = x + f0 * kCharW - 2, fw = (f1 - f0) * kCharW + 1;
                        frame(fx0, fw);
                        p.fill({fx0, y, 1, rh}, inv(colors::kBlack));
                    }
                }
                p.fill({x - 3, y + 1, 3, rh - 2}, gemui::falconLook() ? kDigiBar : inv(colors::kBlack));
            }
            // One character at a time, as it is: no string built and no translation looked up for each letter of
            // a cell (optimisation review 27/11/2026, OU17; the catalogues translate no one-character text).
            const gemui::RawText rawCell;
            const bool unplayed = !dead && w_.unplayedAt(t, s, side ? &src : nullptr);
            for (size_t i = 0; i < cell.size(); ++i) {
                const char ch = cell[i];
                const bool outside = i < 64 && ((off >> i) & 1) != 0;
                gemui::Color col = dead ? kDead : repeat && !play ? kRepeat : (ch == '.' && !play) || outside ? kDot : ink;
                const int cx = x + int(i) * kCharW;
                if (!side && t == curT && s == curS) {
                    const int from = w_.fieldChar(t, curF), to = from + w_.fieldWidth(t, curF);
                    if (int(i) >= from && int(i) < to) {
                        p.fill({cx, y, kCharW, rh}, inv(colors::kBlack));
                        col = colors::kWhite;
                    }
                }
                if (unplayed && int(i) < shape.noteChars && !(col == colors::kWhite)) col = kDot;
                if (muted && !(col == colors::kWhite) && !dead) col = kDot;
                if (ch == char(0x01)) put(guillemet ? "»" : ">", cx, y, col);
                else if (ch != ' ') put(std::string_view(&cell[i], 1), cx, y, col);
            }
            // Merge Digi off (Indus, 09/12/2026 04:23-04:26): the note or the hit that does not play, the
            // other one taking the channel, in grey and struck through.
            if (unplayed)
                p.fill({x, y + rh / 2, shape.noteChars * kCharW, 1}, gemui::falconLook() ? kDot : inv(colors::kBlack));
            // The loop of a track of its own length, division or phase: a 1 px rule under its last line, here
            // and in the patterns beside; a dotted one over the line it starts from when it has a phase.
            if (w_.proj().ownTiming(t) && !dead && !topPass) {
                const int len = w_.laneLength(t, colP);
                const gemui::Color rule = inv(colors::kBlack);
                const int cw = (w - 1) * kCharW;
                if (ts == len - 1) p.fill({x, y + rh - 1, cw, 1}, rule);
                if (const int ph = w_.proj().tracks[size_t(t)].phase; ph > 0 && ts == ph)
                    for (int dx = 0; dx < cw; dx += 2) p.fill({x + dx, y, 1, 1}, rule);
            }
            if (repeat && !dead && !topPass)
                for (int dy = 0; dy < rh; dy += 2) p.fill({x + (w - 1) * kCharW - 1, y + dy, 1, 1}, inv(colors::kBlack));
            // A point of one of its curves on this line: a mark in the margin at the left of the column.
            if (!side && s >= 0 && size_t(s) < autoLines[k].size() && autoLines[k][size_t(s)])
                p.fill({x - 3, y, 3, rh}, gemui::falconLook() ? kAutoBlue : inv(colors::kBlack));
            x += w * kCharW;
        }
    }
    };
    drawLines();
    // The line played: the band of Centered, or the line played that moves. Drawn last, over every other mark of the
    // lines (Indus, 08/12/2026 04:50), below.
    std::optional<Rect> playLine;
    if (w_.playStep_ >= 0) {
        if (band) playLine = bandRect;
        else if (w_.playStep_ >= w_.firstRow_ && w_.playStep_ < w_.firstRow_ + n)
            playLine = Rect{b.x, top + (w_.playStep_ - w_.firstRow_) * rh, colsEnd - b.x, rh};
    }
    // The bands of the lines' area no line filled (above line 0, past the last line, or nothing to show).
    {
        int y = lines.y;
        for (const auto& [y0, y1] : drawnBands) {
            emptyBand(y, std::min(y0, lines.bottom()));
            y = std::max(y, y1);
        }
        emptyBand(y, lines.bottom());
    }
    // The changes of pattern: a red rule over the line, the name of the pattern in the line number's place.
    for (const auto& [sy, name] : seams) {
        // Red in Color; black and 4 px thick in monochrome (Indus, 02/12/2026).
        const bool color = gemui::falconLook();
        const gemui::Color seam = color ? colors::kLed : colors::kBlack;
        const int thick = color ? 2 : 4;
        p.fill({b.x, sy, colsEnd - b.x, thick}, seam);
        p.fill({b.x, sy + thick, 3 * kCharW, rh - thick}, seam);
        put(name, b.x + (3 * kCharW - int(name.size()) * kCharW), sy, colors::kWhite);
    }
    p.setClip(clipBefore);
    // Rules: after the BPM column, between the tracks.
    const int bottom = top + n * rh;
    p.fill({b.x + kLeftChars * kCharW - 6, b.y, 2, bottom - b.y}, colors::kBlack);
    int x = b.x + kLeftChars * kCharW;
    for (const int cw : chars) {
        x += cw * kCharW;
        // Black, to be seen (Indus, 15/11/2026 15:53: grey before).
        if (x - 4 < b.right()) p.fill({x - 4, top, 1, bottom - top}, colors::kBlack);
    }
    for (const int ax : autoRules)  // the curve columns' rule
        if (ax < b.right())
            for (int y = top; y < bottom; y += 4) p.fill({ax, y, 1, 1}, colors::kBlack);
    // The line played, last (Indus, 08/12/2026 04:50): over the changes of pattern, the rules of the tracks and
    // of the curve columns, and the loop marks. In monochrome Framed, its two 2 px black
    // rules; otherwise the line drawn again in its own area: green in Color (its text and the tracks' own rows on it),
    // white on black in Inverse.
    if (playLine) {
        const Rect lineArea = clipBefore.intersect({b.x, top, b.w, n * rh});
        if (monoLine && !inverseLine) {
            p.setClip(lineArea);
            // Dotted over the part of a merged column whose track does not play.
            int lx = playLine->x;
            const auto rules = [&](int x0, int x1, int step) {
                for (int rx = x0; rx < x1; rx += step) {
                    const int rw = std::min(step == 4 ? 2 : x1 - rx, x1 - rx);
                    p.fill({rx, playLine->y - 2, rw, 2}, colors::kBlack);
                    p.fill({rx, playLine->bottom(), rw, 2}, colors::kBlack);
                }
            };
            for (const auto& [sx0, sx1] : dotSpans) {
                if (sx0 > lx) rules(lx, sx0, std::max(1, sx0 - lx));
                rules(std::max(lx, sx0), sx1, 4);
                lx = std::max(lx, sx1);
            }
            if (playLine->right() > lx) rules(lx, playLine->right(), playLine->right() - lx);
        } else {
            p.setClip(lineArea.intersect(*playLine));
            invPass = monoLine;
            topPass = true;
            drawLines();
            invPass = topPass = false;
        }
        p.setClip(clipBefore);
    }
    paintCtrlFrame(p, shown, chars);
    // The status line under the 32nd line, behind a 2 px rule; the Ln BPM column's rule goes on down to the horizontal
    // bar (Indus, 12/11/2026 09:34, 10:56-11:12): the cursor's step in words, its field in reverse video, right
    // of the column's rule; cut with … at the right edge.
    const int sy = b.y + b.h - kStatusH;
    const int rule = b.x + kLeftChars * kCharW - 6;  // the Ln BPM column's rule, where the horizontal bar starts
    p.fill({b.x, sy, b.w, kStatusH}, colors::kWhite);
    p.fill({b.x, sy, b.w, 2}, colors::kBlack);  // the whole width (Indus, 10:58: not from the Ln BPM rule)
    p.fill({rule, sy, 2, kStatusH}, colors::kBlack);
    const gemui::RawText raw;  // translated part by part
    int sx = rule + 2 + 6;
    const int limit = std::min(b.right() - 4, w_.statusRight_);
    const std::string_view ell = "…", dash = " - ";
    const int ellW = int(std::ceil(gemui::Font::width(ell, 16))), dashW = int(std::ceil(gemui::Font::width(dash, 16)));
    bool first = true;
    for (const auto& part : w_.statusParts()) {
        const int pw = int(std::ceil(gemui::Font::width(part.text, 16)));
        if (!first) {  // " - " between the parts, a space before each command
            if (part.dash) p.text(dash, sx, sy + 2, 16, colors::kBlack);
            sx += part.dash ? dashW : 8;
        }
        first = false;
        if (sx + pw > limit) {
            p.text(ell, std::min(sx, limit - ellW), sy + 2, 16, colors::kBlack);
            break;
        }
        if (part.cursor) p.fill({sx - 2, sy + 2, pw + 4, 16}, colors::kBlack);
        p.text(part.text, sx, sy + 2, 16, part.cursor ? colors::kWhite : colors::kBlack);
        sx += std::max(pw, part.slot);  // the fixed places of the first parts
    }
}

// A press: on BPM or TIK, their box or menu; a right click, the menu of the field; on a mark, fold or unfold; on a
// cell, the cursor moves there (Shift extends the block, the Select tool lets a drag draw one).
void TrackerGrid::mouseDown(const gemui::MouseEvent& e) {
    w_.order_.sceneKeys = false;  // Enter edits again (T4)
    // A track's level slider: the Mixer's fader follows the pointer, one undo step for the drag; a right
    // click, the fader's menu in the Mixer.
    if (w_.sliderShown())
        for (int t : w_.shownTracks())
            if (const Rect r = sliderRect(t); r.contains(e.pos)) {
                if (e.button == gemui::MouseButton::Right) {
                    w_.m_.mix_.faderMenu(t, e.pos);
                    return;
                }
                if (e.button != gemui::MouseButton::Left) return;
                levelTrack_ = t;
                w_.m_.mix_.setFader(t, levelSliderValue(r, e.pos.x), true);
                repaint(r);
                return;
            }
    const auto h = hitAt(e.pos);
    if (!h) return;
    if (h->bpm) {
        const Rect cell{bounds().x + 4 * kCharW, bounds().y + headH() + (h->step - w_.firstRow_) * rowH(), 3 * kCharW,
                        rowH()};
        w_.m_.seq_.openBpm(cell, h->step);
        return;
    }
    if (h->tik) {
        const Rect cell{bounds().x + 8 * kCharW, bounds().y + headH() + (h->step - w_.firstRow_) * rowH(), 2 * kCharW,
                        rowH()};
        w_.ticksMenu(cell, h->step, e.button == gemui::MouseButton::Right);
        return;
    }
    // Right click on a row column: the Piano Roll's menu of the row; on an effect column, the box of its
    // command; on VOL, the volume slider; on INS, the instrument menu.
    if (e.button == gemui::MouseButton::Right) {
        const TrackerField f = w_.posOf(h->track, h->field).field;
        if (f == TrackerField::FxLetter || f == TrackerField::FxHi || f == TrackerField::FxLo) {
            w_.anchor_.reset();
            w_.moveTo(h->track, h->step, h->field);
            // A merged hit's command: the Piano Roll's boxes edit the YM voice, so none opens there; its
            // commands are typed (letter, then two digits) or changed with Alt+wheel (Claude's choice PROPOSED).
            if (w_.fieldTrack() != w_.cursorTrack()) return;
            w_.fxMenu(h->track, h->step, h->field);
            return;
        }
        // On CH: its menu.
        if (f == TrackerField::Ch) {
            w_.anchor_.reset();
            w_.moveTo(h->track, h->step, h->field);
            w_.chMenu(w_.grid_.fieldRect(h->track, h->step, h->field), h->track, h->step);
            return;
        }
        // On VOL: the Piano Roll's volume slider, with Slide (Indus, 13/11/2026 18:18).
        if (f == TrackerField::Vol) {
            w_.anchor_.reset();
            w_.moveTo(h->track, h->step, h->field);
            // On a merged hit, the Digidrum track's volume.
            if (const int d = w_.fieldTrack(); d != w_.cursorTrack()) {
                w_.openHitVol(w_.grid_.fieldRect(h->track, h->step, h->field), d, w_.cursorRow());
                return;
            }
            w_.m_.seq_.armUndo();
            // The value can be typed while it is open, Enter then goes to the next line once (Indus, 02/12/2026).
            w_.m_.seq_.openVol(w_.grid_.fieldRect(h->track, h->step, h->field), h->step, [w = &w_] { w->advance(); });
            return;
        }
        // On INS: the menu of the Piano Roll's INS row, Channel then the project's instruments (Indus, 13/11/2026
        // 18:21).
        if (f == TrackerField::InsHi || f == TrackerField::InsMid || f == TrackerField::InsLo) {
            w_.anchor_.reset();
            w_.moveTo(h->track, h->step, h->field);
            if (w_.fieldTrack() != w_.cursorTrack()) return;  // a merged hit's INS: typed, or Alt+wheel
            // Then a note off on the line (Indus, 02/12/2026), written in the track's note column.
            w_.m_.seq_.openRowMenu(SeqLane::Ins, w_.grid_.fieldRect(h->track, h->step, h->field), h->step,
                                   [w = &w_, t = h->track, s = h->step] {
                                       w->moveTo(t, s, 0);
                                       w->typeOff(false);
                                   });
            return;
        }
        // On a note column: the block's tools, the block kept.
        if (f == TrackerField::Note || f == TrackerField::Voice) {
            w_.toolsMenu(w_.grid_.fieldRect(h->track, h->step, h->field), h->track, h->step, h->field);
            return;
        }
        if (f != TrackerField::Row) return;
        w_.anchor_.reset();
        w_.moveTo(h->track, h->step, h->field);
        w_.rowMenu(h->track, h->step, h->field);
        return;
    }
    if (e.button != gemui::MouseButton::Left) return;
    w_.blockEnd_.reset();
    // A click on a + unfolds what it stands for, on a - folds it back (Indus, 12/11/2026 09:21-09:22, 14:45);
    // with Ctrl, all that the whole track holds, or all folded (Indus, 13/11/2026 05:08-05:09); with
    // Shift+Ctrl, on every track (05:10).
    if (h->mark == 3 && !e.mods.shift) {  // collapsed track: its columns back; Ctrl: every track's
        w_.toggleCollapse(h->track, e.mods.ctrl);
        return;
    }
    if (e.mods.ctrl && (h->mark == 1 || h->mark == 2)) {
        const char m = h->mark == 1 ? w_.voicesMark(h->track, h->step) : w_.endMark(h->track, h->step);
        if (m == '+' || m == '-') {
            w_.foldWholeTrack(h->track, h->mark, m == '+', e.mods.shift);
            return;
        }
    }
    if (!e.mods.shift &&
        ((h->mark == 1 && (w_.unfoldVoices(h->track, h->step) || w_.foldVoices(h->track, h->step))) ||
         (h->mark == 2 && (w_.unfoldRows(h->track, h->step) || w_.foldRows(h->track, h->step)))))
        return;
    if (e.mods.shift) {
        if (!w_.anchor_ || w_.selectAll_) w_.anchor_ = std::make_pair(w_.cursorTrack(), w_.cursorRow());
    } else {
        w_.anchor_ = std::make_pair(h->track, h->step);
    }
    w_.selectAll_ = 0;
    // Select off: the click moves the cursor, a drag does not draw a block.
    dragging_ = w_.selectTool();
    if (!dragging_ && !e.mods.shift) w_.anchor_.reset();
    w_.moveTo(h->track, h->step, w_.firstChar(h->track, h->field));
}

// A drag with the Select tool extends the block to the cell under the pointer.
void TrackerGrid::mouseDrag(const gemui::MouseEvent& e) {
    if (levelTrack_ >= 0) {
        const Rect r = sliderRect(levelTrack_);
        if (r.w > 0) {
            w_.m_.mix_.setFader(levelTrack_, levelSliderValue(r, e.pos.x), false);
            repaint(r);
        }
        return;
    }
    if (!dragging_) return;
    const auto h = hitAt(e.pos);
    if (!h || h->bpm || h->tik) return;
    if (h->track != w_.cursorTrack() || h->step != w_.cursorRow()) w_.moveTo(h->track, h->step, w_.cursorField());
}

void TrackerGrid::mouseUp(const gemui::MouseEvent&) {
    dragging_ = false;
    levelTrack_ = -1;
    // A click without a drag leaves no block (block() is empty while the anchor is the cursor).
}

void TrackerGrid::mouseDoubleClick(const gemui::MouseEvent& e) {
    // A double click on a note plays it; on a GEN or SRC that holds a value, the window of its settings, as a
    // right click in the Piano Roll. On a level slider, the fader's default.
    if (w_.sliderShown())
        for (int t : w_.shownTracks())
            if (const Rect r = sliderRect(t); r.contains(e.pos)) {
                w_.m_.mix_.setFader(t, w_.m_.mix_.faderDefault(t), true);
                repaint(r);
                return;
            }
    const auto h = hitAt(e.pos);
    if (!h || h->bpm || h->tik || h->track != w_.cursorTrack()) return;
    const TrackerPos p = w_.posOf(h->track, h->field);
    if (p.field == TrackerField::Row) {
        const auto rows = w_.rowColumns(h->track);
        if (p.column < int(rows.size())) {
            const ymseq::TrackerRow r = rows[size_t(p.column)];
            if (r == ymseq::TrackerRow::Gen) w_.m_.seq_.openStepSound(SeqLane::Fx, h->step);
            else if (r == ymseq::TrackerRow::Src) w_.m_.seq_.openStepSound(SeqLane::Mix, h->step);
        }
        return;
    }
    w_.m_.seq_.previewStep(h->step);
}

bool TrackerGrid::mouseWheel(const gemui::WheelEvent& e) {
    // The lines; Shift: the tracks.
    const int d = e.dy > 0 ? 1 : e.dy < 0 ? -1 : e.dx > 0 ? 1 : e.dx < 0 ? -1 : 0;
    if (!d) return false;
    if (e.mods.alt) {
        // Alt+wheel: the value under the pointer, up or down.
        if (const auto h = hitAt(e.pos); h && !h->bpm && !h->tik && e.dy != 0)
            w_.wheelValue(h->track, h->step, h->field, e.dy > 0 ? 1 : -1);
        return true;
    }
    if (e.mods.ctrl) {
        // Ctrl+wheel (Indus, 15/11/2026 17:02): the font of Settings > Tracker font, up Normal, down 8x8.
        if (e.dy != 0) w_.setSmallFont(e.dy < 0);
        return true;
    }
    if (e.mods.shift || (e.dx != 0 && e.dy == 0)) {
        // One column at a time, as the bar, the arrows and the list of the tracks step (N-A1): stepping by a
        // track left the first one on a merged Digidrum track, which has no column, and a notch then did nothing.
        w_.scrollTracks(d);
    } else if (w_.fixedCursor()) {
        w_.moveTo(w_.cursorTrack(), w_.cursorRow() + 4 * d, w_.cursorField());  // the lines under the cursor
    } else {
        w_.firstRow_ += 4 * d;
        w_.refreshScroll();
    }
    repaint();
    return true;
}

// Tooltip of a column's name under the track buttons (Indus, 15/11/2026 23:29): what the column holds and how
// it is typed. Ln, BPM and TK at the left; for a track, the word under the pointer in its columnLabels.
std::string TrackerGrid::labelTip(gemui::Point p) const {
    const Rect b = bounds();
    const int cx = (p.x - b.x) / kCharW;
    if (cx < kLeftChars) {
        if (cx < 4) return "Ln: the number of the line (Settings > Tracker lines: decimal or hexadecimal)";
        if (cx < 8) return "BPM row of the pattern, shared by the tracks: click to set the tempo from this line";
        return "TIK: ticks of each line from this line on, for every track (Ticks timing). Click to set, right click to remove";
    }
    int x = kLeftChars;
    for (int t : w_.shownTracks()) {
        const int w = w_.trackChars(t);
        if (cx >= x + w) {
            x += w;
            continue;
        }
        const std::string lab = w_.columnLabels(t);
        int c = cx - x;
        if (c >= int(lab.size())) return {};
        // The word under the pointer, or the one at the left of a gap within its field.
        while (c > 0 && lab[size_t(c)] == ' ' && lab[size_t(c - 1)] != ' ') --c;
        if (lab[size_t(c)] == ' ') return {};
        int a = c, z = c;
        while (a > 0 && lab[size_t(a - 1)] != ' ') --a;
        while (z + 1 < int(lab.size()) && lab[size_t(z + 1)] != ' ') ++z;
        const std::string word = lab.substr(size_t(a), size_t(z - a + 1));
        const auto with = [](std::string text, const std::string& n) {
            if (const size_t i = text.find("{1}"); i != std::string::npos) text.replace(i, 3, n);
            return text;
        };
        if (word == "Not" || word == "Note")
            return "Note: the note of the line, played until the next note or a note off (===); a click puts the cursor on it";
        if (word == "Ins") return "Ins: the instrument of the note, three hexadecimal digits, 001 to FFF; right click: the instruments";
        if (word == "V") return "V: the volume of the note, 0 to F; right click: the volume slider";
        if (word == "CH") return kChTip;
        if (word.size() > 1 && word[0] == 'V' && std::isdigit(static_cast<unsigned char>(word[1])))
            return with("{1}: a chord voice, another note played on the same line", word);
        if (word.size() > 2 && word.substr(0, 2) == "Fx")
            return with("{1}: an effect column, a command's letter then its two hexadecimal digits", word);
        for (int k = 0; k < ymseq::kTrackerRows; ++k)
            if (word == ymseq::trackerRowName(ymseq::TrackerRow(k))) return rowTip(ymseq::TrackerRow(k));
        return {};
    }
    return {};
}

std::string TrackerGrid::tipAt(gemui::Point p) const {
    for (int t : w_.shownTracks())
        if (sliderRect(t).contains(p))
            return "The track's volume (the Mixer's fader). Double click: its default. Right click: its menu";
    if (const Rect b = bounds(); b.contains(p) && p.y >= b.y + buttonsH() && p.y < b.y + headH()) return labelTip(p);
    const auto h = hitAt(p);
    if (!h) return {};
    if (h->bpm) return "BPM row of the pattern, shared by the tracks: click to set the tempo from this line";
    if (h->tik) return "TIK: ticks of each line from this line on, for every track (Ticks timing). Click to set, right click to remove";
    const TrackerPos fp = w_.posOf(h->track, h->field);
    if (fp.field == TrackerField::Row) {
        const auto rows = w_.rowColumns(h->track);
        if (fp.column < int(rows.size())) {
            const ymseq::TrackerRow r = rows[size_t(fp.column)];
            const ymseq::Lane& l = w_.proj().cur().lane(h->track);
            std::string tip = rowTip(r);
            if (ymseq::trackerRowSet(l, r, h->step)) tip += "\nValue: " + rowWords(l, r, h->step);
            return tip;
        }
    }
    if (fp.field == TrackerField::Ch) return std::string(kChTip) + "\n" + w_.tipOf(h->track, h->step);
    // An effect column: its command in words and its value, or how one is typed.
    if (fp.field == TrackerField::FxLetter || fp.field == TrackerField::FxHi || fp.field == TrackerField::FxLo) {
        const std::vector<uint16_t> cmds =
            ymseq::trackerCmds(w_.proj().cur().lane(h->track), h->step, w_.cmdSkip(h->track, h->step));
        const std::string head = fp.column < int(cmds.size())
                                     ? cmdTip(cmds[size_t(fp.column)], w_.proj().pitchBank)
                                     : std::string("Empty effect column: type the letter of a command, then its two hex digits");
        return head + "\n" + w_.tipOf(h->track, h->step);
    }
    if (h->mark == 3)
        return w_.tipOf(h->track, h->step) +
               "\nCollapsed track: click here or double click its name to show all its columns, Ctrl for every track";
    if (h->mark == 1 && w_.voicesMark(h->track, h->step) == '+')
        return "Chord voices folded: click to show their columns, Ctrl+click all those of the track, Shift+Ctrl+click "
               "of every track";
    if (h->mark == 1 && w_.voicesMark(h->track, h->step) == '-')
        return "Chord voices shown: click or Ctrl+click to fold their columns, Shift+Ctrl+click on every track";
    if (h->mark == 2 && w_.endMark(h->track, h->step) == '+')
        return w_.tipOf(h->track, h->step) +
               "\nClick on + to show them as columns, Ctrl+click all those of the track, Shift+Ctrl+click of every "
               "track";
    if (h->mark == 2 && w_.endMark(h->track, h->step) == '-')
        return w_.tipOf(h->track, h->step) +
               "\nClick or Ctrl+click on - to fold the row and effect columns of the track, Shift+Ctrl+click of "
               "every track";
    return w_.tipOf(h->track, h->step);
}

}  // namespace stym::pluginui
