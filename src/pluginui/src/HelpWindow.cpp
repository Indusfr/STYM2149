// STYM2149 — pluginui: SHORTCUTS help window (#helpWin of the prototype)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/HelpWindow.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "gemui/Font.h"
#include "gemui/Language.h"
#include "pluginui/DeskSize.h"

namespace stym::pluginui {

using gemui::Rect;

namespace {

using Row = HelpWindow::Row;

// The rows of the prototype's HELP and the keys STYM2149 added, sorted by subject into tabs (Indus, 15/11/2026 17:00,
// « Il faudrait réorganiser la fenêtre shortcuts qui est trop chargée et illisible. Peut-être faire comme la
// fenêtre options avec les onglets ? »). ^C and ^V copy and paste in the grid: the generators are Shift + ^;
// ^D is the DMA generator.
constexpr Row kWindows[] = {
    {"^E", "Piano Roll"},  {"^L", "Tracker"},      {"^H", "Sequencer"},   {"^W", "Session"},     {"^G", "Song"},
    {"^B", "Arpeggiator"}, {"^M", "Mixer"},        {"^R", "Modulation"},  {"^P", "Patches"},
    {"^K", "Drum kit"},    {"^T", "Instruments"},  {"^U", "Master FX"},   {"^J", "Track FX"},
    {"Tab / Shift + Tab", "next / previous open window to the front"},
    {"Esc", "close the topmost window, then panic (all notes off)"},
};
constexpr Row kFile[] = {
    {"^N", "new project (File > New)"},
    {"^Q", "quit"},
    {"^?", "this window"},
    {"F11", "full screen on / off"},
};
constexpr Row kGenerator[] = {
    {"Shift + ^V", "Chip Voice"}, {"Shift + ^S", "SID Voice"}, {"Shift + ^U", "Sync Buzzer"},
    {"Shift + ^F", "FM Voice"},
    {"Shift + ^C", "Chipdrum"},   {"Shift + ^I", "Digidrum"},
    {"Shift + ^D", "DMA (STE)"},
};
constexpr Row kTransport[] = {
    {"Space", "play the pattern (the Song: its window in front) / stop"},
    {"Shift + Space", "play the pattern from the cursor"},
    {"^Space", "play the Song"},
    {"M", "metronome on / off"},
    {"^Z / ^Y", "undo / redo"},
    {"Shift + ^Z", "redo"},
};
constexpr Row kPatterns[] = {
    {"1 - 8", "select a pattern slot"},
    {"Shift + 1 - 4", "select a pattern bank"},
    {"^Up / ^Down", "previous / next pattern"},
    {"Left / Right", "previous / next channel (grid closed)"},
    {"Right click a channel tab", "copy / paste the whole patch"},
    {"Right click a pattern slot", "copy / cut / paste / transpose the pattern"},
};
constexpr Row kKeyboard[] = {
    {"Z / X", "keyboard octave down / up"},
    {"Numpad 0 - 9", "keyboard octave (Computer keyboard open)"},
};
constexpr Row kWriting[] = {
    {"Click an empty cell", "write a note with the current Note value"},
    {"Click a note", "resize it to the current Note value, or remove it if already that long"},
    {"Drag from an empty cell", "draw the note and its length in one move"},
    {"Drag a note", "move it in pitch and time, keeping its length"},
    {"Drag past the top / bottom row", "the view scrolls one semitone at a time"},
    {"Drag past the first / last column", "the view scrolls through the pattern"},
    {"Right click a note", "erase it (no menu)"},
    {"Right click an empty cell", "block and channel menu"},
    {"Right click a row label", "copy / paste that row to another track"},
    {"Alt + click a note", "split it at the clicked step"},
};
constexpr Row kGridKeys[] = {
    {"Arrows", "move the edit cursor in the grid (Shift + Left/Right: change channel)"},
    {"Enter", "put or remove a note at the cursor"},
    {"Delete", "clear the step at the cursor"},
    {"] / [", "lengthen / shorten the note at the grid cursor"},
    {"\\", "split the note at the grid cursor"},
    {"J", "join the note at the grid cursor to the next one"},
    {"^C / ^X / ^V", "copy, cut, paste the note at the grid cursor, or the selected box or block"},
    {"^A", "select all the notes of the grid"},
    {"Alt + Q / Alt + A", "transpose the box, the notes selected or the note at the grid cursor (Shift: an octave)"},
};
constexpr Row kBlock[] = {
    {"Shift + drag in the grid", "select a block of steps"},
    {"Arrows", "move the selected block (Shift + Up/Down: one octave)"},
    {"Delete", "clear the selected block"},
    {"Esc", "drop the block selection"},
};
constexpr Row kGridView[] = {
    {"Wheel", "scroll the view one semitone"},
    {"Ctrl + wheel", "zoom: 256, 128, 64 steps, then larger cells"},
    {"Signature", "bar length; accents and metronome follow it"},
    {"Resolution", "value of one step, from 1/4 down to 1/64, plus triplets"},
    {"Note", "length written when placing a note, from 1/1 to 1/64, dotted or triplet"},
    {"Ghost", "show the notes of the other channels behind the grid"},
    {"Overview", "whole pattern at a glance; click or drag it to move the view"},
    {"Scale + Snap", "grey out-of-scale rows, or force notes into the scale"},
};
constexpr Row kSeqRows[] = {
    {"SRC / GEN", "tone-noise source and generator, per step"},
    {"SLD", "slide to the next note"},
    {"CRV", "glissando shape used by the slide starting on that step"},
    {"HLD", "Chipdrum only: do not retrigger while it still rings"},
    {"OCT / GAT / PAN", "octave, gate and pan, per step"},
    {"RTG / CND", "ratchet (hits inside the step) and trigger condition"},
    {"VOL", "accent; left click draws, right click opens a slider"},
};
// The Tracker window (as in FastTracker 2, OpenMPT and Renoise): its keys in front.
constexpr Row kTrackerMove[] = {
    {"Arrows", "move the cursor, field by field"},
    {"Tab / Shift + Tab", "next / previous track, on its note"},
    {"Page Up / Down", "16 lines up / down"},
    {"Home / End", "first / last line"},
    {"^Up / ^Down", "previous / next pattern"},
    {"^F", "Follow on / off"},
    {"Ctrl + wheel", "normal or 8x8 font"},
    {"Alt + L", "go to a line"},
    {"^1 - ^4 / Alt + 1 - 4", "set a bookmark on the line / go to it"},
    {"Alt + F / Alt + N", "find and replace / find next"},
};
constexpr Row kTrackerWrite[] = {
    {"Enter", "Step input on / off: the keys then write at the cursor"},
    {"Two piano rows", "the note at the cursor, from the track's octave"},
    {"1 or the key left of 1", "note off (===)"},
    {"0 - 9, A - F", "the INS, VOL and effect values, in hexadecimal"},
    {"F1 - F8", "octave 1 to 8"},
    {"Numpad / *", "octave down / up"},
    {"Numpad - +", "edit step down / up"},
    {"Delete", "clear the field, the cursor stays (Shift: the line of the track)"},
    {"Backspace", "clear the field, then go to the previous one"},
    {"Insert / Ctrl + Backspace", "insert a line / remove the line above"},
    {"Shift + Insert / Backspace", "insert a line / remove the line above, on every track"},
    {"F9 / F10", "Mute / Solo of the track, as in the Mixer"},
};
constexpr Row kTrackerBlock[] = {
    {"Shift + arrows", "select a block (Left / Right: by track)"},
    {"Alt + B / Alt + E", "start / end of the block at the cursor"},
    {"^A / ^C / ^X / ^V", "select the track, copy, cut, paste the block"},
    {"Alt + V", "paste only into what is empty"},
    {"Alt + Q / Alt + A", "transpose the block or the note up / down a semitone (Shift: an octave)"},
    {"^I", "interpolate the block: VOL, commands, TON, OCT, RTG, GAT, PAN"},
    {"Alt + I", "the track's instrument on the notes of the block"},
    {"Alt + G / Alt + S", "the lines of the block twice as far apart / close"},
    {"Alt + H", "humanize: VOL and a short delay drawn on the notes"},
    {"Alt + O / Shift + Alt + O", "fade out / fade in"},
    {"Alt + K", "VOL of the block in %"},
    {"Alt + R / Alt + P", "reverse the block / paste again down to the end"},
    {"Alt + wheel", "INS, VOL or effect value up / down"},
    {"^D", "clone the pattern, after the Song entry played"},
    {"Alt + W", "render the block to a DMA sample"},
    {"Right click a note", "the block's tools"},
};
constexpr Row kSong[] = {
    {"Left / Right", "move the cursor along the arrangement"},
    {"Home / End", "first / last block"},
    {"Ins or A", "insert the current pattern after the cursor"},
    {"Del", "remove the block or the selection"},
    {"D", "duplicate the block"},
    {"+ / -", "more / fewer repeats"},
    {"X / C / V", "cut, copy, paste blocks"},
    {"Enter", "jump to that block and load its pattern"},
    {"Drag a song block", "reorder the arrangement"},
    {"Right click a song block", "repeat / duplicate / cut / move / remove"},
};
// The Sequencer window: the Song on a time line.
constexpr Row kArrange[] = {
    {"Click a block", "select its entry; its pattern becomes current"},
    {"Double click a block", "open it in the Piano Roll"},
    {"Drag a block", "move its entry in the Song"},
    {"Click the ruler", "play the Song from that entry"},
    {"Wheel", "scroll through the tracks"},
    {"Shift + wheel", "scroll through the bars"},
    {"Ctrl + wheel", "zoom, the bar under the pointer kept"},
    // Shift + ^ so that ^E and ^J keep their windows (S-4).
    {"Shift + ^E", "split the entry at the play head (the cursor when stopped)"},
    {"Shift + ^J", "consolidate the selected entries into one pattern"},
};
// The Session window: its clips launched on a grid (Indus, 19/11/2026 06:09).
constexpr Row kSessionMouse[] = {
    {"Click the left of a cell", "launch its pattern on that track (an empty cell: stop it)"},
    {"Click a cell", "select it"},
    {"Click a scene", "launch its pattern on every track"},
    {"Click a stop", "stop the track at the end of its loop"},
    {"Click M / S", "mute / solo the track"},
    {"Double click a cell", "open it in the Piano Roll"},
    {"Alt + double click a cell", "open it in the Tracker"},
    {"Drag a cell", "copy it onto another"},
    {"Right click a scene", "name, colour, follow action"},
};
constexpr Row kSessionKeys[] = {
    {"Arrows", "move the selected cell"},
    {"Enter", "launch the selected cell"},
    {"Delete / Backspace", "clear the selected cell"},
    {"^C / ^V", "copy / paste the selected cell"},
    {"1 - 8", "launch a scene"},
    {"0", "stop all"},
};
constexpr Row kMixer[] = {
    {"Double click a mixer pan", "recentre it"},
    {"Click a mixer scope", "open the large oscilloscope"},
};
constexpr Row kTables[] = {
    {"Arrows", "move the cursor of the Arpeggiator or Modulation table"},
    {"Enter", "write the step at the table cursor"},
    {"Delete", "clear the step at the Modulation cursor"},
    {"N", "toggle NSE at the Modulation cursor"},
};

// The Player view (Indus, 05/11/2026 02:24): the keys of its playlist and of its player.
// Several lines: Shift and Ctrl with a click or the keys.
constexpr Row kPlaylist[] = {
    {"Up / Down", "select the previous / next line of the playlist"},
    {"Home / End", "select its first / last line"},
    {"Page Up / Down", "select a page above / below"},
    {"Shift + Up / Down", "select the lines from the anchor"},
    {"Shift + click", "select the lines from the anchor to the one clicked"},
    {"^ + click", "add a line to the selection or take it away"},
    {"^A", "select every line of the playlist"},
    {"Enter", "play the line selected"},
    {"+ / -", "move the files selected up / down the playlist"},
    {"Delete", "remove the lines selected from the playlist"},  // a subsong's line: that subsong
    {"^Z / ^Y", "undo / redo a change of the playlist"},
};
constexpr Row kPlayer[] = {
    {"Space", "play / stop"},
    {"Left / Right", "5 seconds back / forward"},
    {"Shift + Left / Right", "previous / next file"},
    {"L", "Loop on / off"},
    {"R", "Random on / off"},
};

constexpr HelpWindow::Section kGeneral[] = {{"Windows", kWindows}, {"File", kFile}, {"Generator", kGenerator}};
constexpr HelpWindow::Section kPlay[] = {
    {"Transport", kTransport}, {"Patterns and channels", kPatterns}, {"Computer keyboard", kKeyboard}};
constexpr HelpWindow::Section kPianoRoll[] = {{"Writing notes", kWriting}, {"Grid keys", kGridKeys},
                                              {"Block", kBlock},          {"View", kGridView},
                                              {"Rows", kSeqRows}};
constexpr HelpWindow::Section kTracker[] = {
    {"Moving", kTrackerMove}, {"Writing", kTrackerWrite}, {"Block", kTrackerBlock}};
constexpr HelpWindow::Section kSongTab[] = {{"Song window", kSong}};
constexpr HelpWindow::Section kSequencerTab[] = {{"Sequencer window", kArrange}};
constexpr HelpWindow::Section kSessionTab[] = {{"Mouse", kSessionMouse}, {"Keys", kSessionKeys}};
constexpr HelpWindow::Section kMore[] = {{"Mixer", kMixer}, {"Arpeggiator and Modulation", kTables}};
constexpr HelpWindow::Section kPlayerView[] = {{"Playlist", kPlaylist}, {"Player", kPlayer}};
constexpr HelpWindow::Section kPlayerFile[] = {{"File", kFile}};

constexpr HelpWindow::Tab kTabs[] = {
    {"General", kGeneral}, {"Transport", kPlay},  {"Piano Roll", kPianoRoll}, {"Tracker", kTracker},
    {"Song", kSongTab},    {"Sequencer", kSequencerTab}, {"Session", kSessionTab},
    {"Mixer", kMore},      {"Player", kPlayerView},
};
constexpr HelpWindow::Tab kPlayerTabs[] = {{"Player", kPlayerView}, {"File", kPlayerFile}};

// Boxes of the page (#helpBody CSS), in px.
constexpr int kPx = 16;            // text of the body
constexpr double kLine = 16;       // line box of the 16 px GEM font (ASCII text)
constexpr double kPad = 8;         // .mixbody padding
constexpr double kHeadAbove = 6;   // between two frames
constexpr double kFrameIn = 12;    // from a frame's side to its table (its 2 px border and 10 px)
constexpr double kFrameTop = 4;    // from the legend's line to the table
constexpr double kFrameBottom = 8; // from the table to the frame's bottom
constexpr double kOkTop = 10;      // from the body to OK
constexpr double kCellPad = 1;     // td padding, top and bottom
constexpr double kKeyCol = 160;    // td:first-child width (padding included)
constexpr double kKeyPad = 10;     // td:first-child padding-right

// Lines of `text` in a column `width` px wide, broken like the page: at spaces (which end the line) and after a
// hyphen between two letters; a word wider than the column stays alone on its line.
// First the text is cut into segments that cannot be broken (words, each also cut after a hyphen between two
// letters); then each line takes segments as long as the text from its first segment to the end of the next one still
// fits.
std::vector<std::string_view> wrap(std::string_view text, double width) {
    auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
    struct Seg {
        size_t from, to;
    };
    std::vector<Seg> segs;
    size_t from = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == ' ') {
            if (i > from) segs.push_back({from, i});
            from = i + 1;
        } else if (text[i] == '-' && i > from && letter(text[i - 1]) && i + 1 < text.size() && letter(text[i + 1])) {
            segs.push_back({from, i + 1});
            from = i + 1;
        }
    }
    if (from < text.size()) segs.push_back({from, text.size()});
    std::vector<std::string_view> out;
    if (segs.empty()) return out;
    size_t start = segs[0].from, end = segs[0].to;
    for (size_t k = 1; k < segs.size(); ++k) {
        if (gemui::Font::width(text.substr(start, segs[k].to - start), kPx) <= width) {
            end = segs[k].to;
            continue;
        }
        out.push_back(text.substr(start, end - start));
        start = segs[k].from;
        end = segs[k].to;
    }
    out.push_back(text.substr(start, end - start));
    return out;
}

}  // namespace

// The tab tables of the instrument and of the STYM2149 Player application.
std::span<const HelpWindow::Tab> HelpWindow::tabs() noexcept { return kTabs; }
std::span<const HelpWindow::Tab> HelpWindow::playerTabs() noexcept { return kPlayerTabs; }

// Every text is translated into the interface language first, then measured and cut as it is.
HelpWindow::Layout HelpWindow::layOut(double width, std::span<const Section> sections, const ShortcutKeys* shortcutKeys_) {
    // buildHelp: per section a GEM frame (the h4 of the prototype before it): its heading as the legend, then
    // a table as wide as the frame's inside.
    Layout l;
    l.width = width + 2 * kPad;
    const double inner = width - 2 * kFrameIn;
    double y = kPad;
    for (const Section& s : sections) {
        if (&s != &sections.front()) y += kHeadAbove;
        const double frameTop = y;
        std::string title = gemui::uiString(s.title);
        l.lines.push_back({title, kPad + kFrameIn + 6, y, true});
        y += gemui::GroupBox::kLegendHeight + kFrameTop;
        std::vector<std::string> keys, texts;
        for (const Row& r : s.rows) {
            keys.push_back(gemui::uiString(shortcutKeys_ ? shortcutKeys_->helpKey(r.key, r.text) : std::string(r.key)));
            texts.push_back(gemui::uiString(r.text));
        }
        // The texts are already translated: measured as they are.
        const gemui::RawText raw;
        // First column: its width, or the longest key (white-space:nowrap) and its padding. A translated key longer
        // than the longest English key and than 40 % of the table wraps in its column, which leaves the second column
        // room for its text.
        // One first column for every section of the tab: its longest key.
        double keysW = 0, englishW = 0;
        for (const Section& o : sections)
            for (const Row& r : o.rows) {
                keysW = std::max(keysW, gemui::Font::width(gemui::uiString(r.key), kPx));
                englishW = std::max(englishW, gemui::Font::width(r.key, kPx));
            }
        const double col = std::max(kKeyCol, std::min(keysW, std::max(englishW, 0.4 * inner)) + kKeyPad);
        for (size_t k = 0; k < keys.size(); ++k) {
            y += kCellPad;
            const std::vector<std::string_view> key = wrap(keys[k], col - kKeyPad);
            for (size_t i = 0; i < key.size(); ++i)
                l.lines.push_back({std::string(key[i]), kPad + kFrameIn, y + kLine * double(i)});
            const std::vector<std::string_view> text = wrap(texts[k], inner - col);
            for (size_t i = 0; i < text.size(); ++i)
                l.lines.push_back({std::string(text[i]), kPad + kFrameIn + col, y + kLine * double(i)});
            y += kLine * double(std::max({size_t(1), key.size(), text.size()})) + kCellPad;
        }
        y += kFrameBottom;
        l.frames.push_back({std::move(title), kPad, frameTop, width, y - frameTop});
    }
    l.height = y + kPad;
    return l;
}

HelpWindow::HelpWindow(std::span<const Tab> tabs) : tabs_(tabs) { build(); }

void HelpWindow::build() {
    setTitle("SHORTCUTS");
    for (size_t i = 0; i < tabBtns_.size(); ++i) {
        tabBtns_[i].setVisible(i < tabs_.size());
        tabBtns_[i].setRadioLook(true);  // as Settings' tabs, in the 8x16 font
        tabBtns_[i].setPx(16);
        tabBtns_[i].onClick = [this, i] { showTab(int(i)); };
        add(tabBtns_[i]);
    }
    add(pane_);
    pane_.add(text_);
    ok_.setExit(true);  // GEM's default button closes the box
    ok_.onClick = [this] { close(); };
    add(ok_);
    relayout();
}

// A new tab starts at the top of its text; the window keeps its size (relayout sizes it for the tallest tab).
void HelpWindow::showTab(int tab) {
    const int t = std::clamp(tab, 0, int(tabs_.size()) - 1);
    if (t == tab_ && laidOut_) return;
    tab_ = t;
    pane_.scrollTo({0, 0});
    relayout();
}

void HelpWindow::relayout() {
    // Tabs as in Settings: the tab buttons on a row under the title bar, the sections of the tab shown
    // in a scrolled body under them, as tall as the tallest tab (the window keeps its size from one tab to the next),
    // at most 70 % of the desktop (.mixbody max-height:70vh); the vertical scroll bar, when a tab overflows, takes its
    // width from the table.
    // The desktop of the Player's Mini view is only as tall as its strip and grows around a window opened on it:
    // the default desktop's then, as in the other views (Indus, 26/12/2026 17:51, « trop petit et illisible »).
    const double maxH = 0.7 * std::max(desktop() ? desktop()->height() : 0, DeskSize::kHeight);
    const double x = laidOut_ ? box().x : double(kX), y = laidOut_ ? box().y : double(kY);
    // The tab buttons: TOS 4's radio buttons, the row centred on the window.
    const double top = y + kInset + gemui::TitleBar::kHeight;
    double tx = 0;
    const double tabH = tabBtns_[0].naturalHeight();
    std::vector<double> tabW(tabs_.size());
    for (size_t i = 0; i < tabBtns_.size(); ++i) {
        if (i >= tabs_.size()) {
            tabBtns_[i].setVisible(false);
            continue;
        }
        tabBtns_[i].setVisible(true);
        tabBtns_[i].setText(std::string(tabs_[i].label));
        tabBtns_[i].setOn(int(i) == tab_);
        tabW[i] = std::ceil(tabBtns_[i].naturalWidth()) + 12;
        tx += tabW[i] + 4;
    }
    // At least kW wide, wider when the tabs need it (nine).
    const double winW = std::max(double(kW), std::ceil(tx - 4 + 2 * (kPad + kInset)));
    double bx = x + std::round((winW - (tx - 4)) / 2);
    for (size_t i = 0; i < tabs_.size(); ++i) {
        tabBtns_[i].setBox({bx, top + kTabGap, tabW[i], tabH});
        bx += tabW[i] + 4;
    }
    const double paneW = winW - 2 * kInset;
    const double paneTop = top + kTabGap + tabH + kTabGap;
    // Half as tall as before (Indus, 02/12/2026 11:23, « divise la hauteur de la fenêtre par 2 et ajoute un
    // ascenseur vertical »): the window that the tallest tab at full width made, at most 70 % of the desktop, halved;
    // the body then scrolls, its vertical scroll bar taking its width from the table.
    const double okW = std::ceil(ok_.naturalWidth()), okH = ok_.naturalHeight();
    const double around = paneTop - y + kOkTop + okH + kOkTop + kInset;  // the window but its body
    double tallest = 0;
    for (const Tab& t : tabs_) tallest = std::max(tallest, layOut(paneW - 2 * kPad, t.sections, keys_).height);
    const double paneH = std::max(64.0, std::round((around + std::min(tallest, maxH)) / 2 - around));
    // Laid out at the full width first; if it overflows, laid out again in the width the scroll bar leaves.
    auto lay = [&](std::span<const Section> sections) {
        Layout l = layOut(paneW - 2 * kPad, sections, keys_);
        if (l.height > paneH) l = layOut(paneW - gemui::ScrollPane::kBar - 2 * kPad, sections, keys_);
        return l;
    };
    Layout l = lay(tabs_[size_t(tab_)].sections);
    pane_.setBox({x + kInset, paneTop, paneW, paneH});
    pane_.setContentSize(int(l.width), int(l.height));
    const gemui::Point o = pane_.contentOrigin();
    text_.setBox({double(o.x), double(o.y), l.width, l.height});
    text_.setLayout(std::move(l));
    // OK under the body, centred.
    const double okY = paneTop + paneH + kOkTop;
    ok_.setBox({x + std::round((winW - okW) / 2), okY, okW, okH});
    // Last: place() may move the window and its content to keep it on the desktop.
    place({x, y, winW, okY + okH + kOkTop + kInset - y});
    laidOut_ = true;
    repaint();
}

// The text was laid out when made or when the language changed, so opening only shows it.
void HelpWindow::show() { open(); }

std::optional<Rect> HelpWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "helpWin") return bounds();
    if (id == "helpBody") return pane_.bounds();
    if (id == "helpOk") return ok_.bounds();
    if (id.size() == 8 && id.substr(0, 7) == "helpTab" && id[7] >= '0' && id[7] < '0' + int(tabs_.size()))
        return tabBtns_[size_t(id[7] - '0')].bounds();
    if (id == "helpFmRow") {  // the row of FM Voice (Shift + ^F), across the body, clipped to it
        for (const Line& line : layout().lines)
            if (!line.heading && line.text == gemui::uiString("Shift + ^F")) {
                const gemui::Box b = text_.box();
                const Rect body = pane_.bounds();
                const Rect row{int(b.x), int(b.y + line.y - kCellPad), int(layout().width), int(kLine + 2 * kCellPad)};
                if (row.y < body.y || row.bottom() > body.bottom()) return std::nullopt;
                return row;
            }
        return std::nullopt;
    }
    if (id == "helpGenKeys") {  // keys of the Generator section, Shift + ^: their first column
        double top = -1, bottom = -1, x = 0;
        for (const Row& r : kGenerator)
            for (const Line& line : layout().lines)
                if (!line.heading && line.text == gemui::uiString(r.key)) {
                    top = top < 0 ? line.y : std::min(top, line.y);
                    bottom = std::max(bottom, line.y + kLine);
                    x = line.x;
                }
        if (top < 0) return std::nullopt;
        // As wide as the longest key (the FM Voice row, made the column of the whole cell too large a zone).
        double wide = 0;
        for (const Row& r : kGenerator) wide = std::max(wide, gemui::Font::width(gemui::uiString(r.key), kPx));
        const gemui::Box b = text_.box();
        return Rect{int(b.x + x), int(b.y + top), int(std::ceil(wide)) + 1, int(bottom - top)};
    }
    return std::nullopt;
}

void HelpWindow::Text::paint(gemui::Painter& p) {
    // Only the lines that cross the visible part of the body (the painter's clip), already translated.
    const gemui::RawText raw;
    const Rect clip = p.clip();
    const double ox = box().x, oy = box().y;
    // The frames, each with its heading as the legend; then the table lines.
    for (const Frame& f : layout_.frames) {
        const gemui::Box b{ox + f.x, oy + f.y, f.w, f.h};
        if (b.y + b.h <= clip.y || b.y >= clip.bottom()) continue;
        gemui::GroupBox g(f.title);
        g.setBox(b);
        g.paint(p);
    }
    for (const Line& l : layout_.lines) {
        const double top = oy + l.y;
        if (l.heading || top + kLine <= clip.y || top >= clip.bottom()) continue;
        p.text(l.text, ox + l.x, top, kPx, gemui::colors::kBlack);
    }
}

}  // namespace stym::pluginui
