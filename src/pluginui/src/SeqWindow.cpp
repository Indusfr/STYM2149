// STYM2149 — pluginui: Piano Roll window (controls, transport, banks, keyboard, undo)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype functions quoted in comments. The grid and the overview are in SeqGrid.cpp, the
// boxes (Euclid, track length, gate, pan, volume) in SeqPopups.cpp.
//
// Everything here runs on the message thread. The sequencer plays on the audio thread: transport and pattern changes
// reach it as Host::seqCommand, the patterns and settings in the published state (edit, editLane), and what it plays
// comes back in the engine status (refreshEngineStatus). Tempo, gate and swing are host parameters (MainWindow::set).
#include "pluginui/SeqWindow.h"

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <random>
#include <set>

#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "pluginui/CmdBox.h"
#include "pluginui/IconData.h"
#include "pluginui/Layout.h"
#include "plugincore/Mapping.h"
#include "pluginui/MainWindow.h"
#include "ymengine/Pitch.h"
#include "ymseq/Commands.h"
#include "ymseq/NoteTools.h"
#include "ymseq/Tables.h"
#include "ymseq/Timing.h"

namespace stym::pluginui {

using gemui::Box;
using gemui::Button;
using gemui::Key;
using gemui::MenuItem;
using gemui::Rect;
using plugin::Global;
using plugin::Track;
using ymengine::Generator;
namespace colors = gemui::colors;

namespace {

// Tools and clipboard (TOOLS, CLIPS).
constexpr std::array<const char*, 6> kToolTips = {
    "Move: drag notes or a selection without resizing them",
    "Draw: click to write notes, drag to move them",
    "Erase: click or drag over notes to remove them",
    "Split: click a note to cut it in two at that step",
    "Join: click a note to merge it with the next one on the same row",
    "Select: drag a box over the grid to select notes",
};
constexpr std::array<const char*, 3> kClipTips = {
    "Copy the note under the cursor, or the selection (Ctrl+C)",
    "Cut the note under the cursor, or the selection (Ctrl+X)",
    "Paste at the cursor (Ctrl+V)",
};
constexpr std::array<const char*, 7> kFxNames = {"Chip Voice", "SID Voice", "Digidrum", "Sync Buzzer",
                                                "Chipdrum",   "DMA",       "FM Voice"};
constexpr int kPolyMax = ymseq::kPolyMax;

// Repeated spaces of a label collapsed to one, like the HTML rendering of a menu entry.
std::string collapse(std::string_view s) {
    std::string out;
    for (char c : s)
        if (c != ' ' || out.empty() || out.back() != ' ') out += c;
    return out;
}

std::string fmt2(double v) { return gemui::formatDecimal("%.2f", v); }

int mod(int a, int n) noexcept { return n > 0 ? ((a % n) + n) % n : 0; }

// Value entered in a field, brought to the step and the bounds of the slider (sliderApply); nullopt if unreadable.
std::optional<double> sliderValue(const gemui::Slider& s, const std::string& txt, double step) {
    size_t used = 0;
    const double raw = gemui::readDecimal(txt, &used);
    if (used == 0 || !std::isfinite(raw)) return std::nullopt;
    const double v = std::round(raw / step) * step;
    return std::clamp(v, s.min(), s.max());
}

// Look of the six tool buttons (padding and minimum width of the prototype's .tools .btn) and of the big transport
// buttons.
void toolButton(Button& b, const gemui::Bitmap& icon, const char* tip) {
    b.setIcon(&icon);
    b.setPadding(5, 8);   // .tools .btn
    b.setMinWidth(30);
    b.setTip(tip);
}

void bigButton(Button& b, const gemui::Bitmap& icon) {
    b.setIcon(&icon);
    b.setPadding(7, 14);  // .tbar.big .btn, #seqMetro
    b.setMinWidth(46);
}

}  // namespace

// Model row (ymseq::Row) that block, clipboard and row operations use for a control row of the grid.
ymseq::Row laneRow(SeqLane l) noexcept {
    using ymseq::Row;
    switch (l) {
    case SeqLane::Slt: return Row::Slt;
    case SeqLane::Oct: return Row::Oct;
    case SeqLane::Ton: return Row::Ton;
    case SeqLane::Ins: return Row::Ins;
    case SeqLane::Cmd: return Row::CmdArp;  // stands for the kinds of the CMD row in block and row operations
    case SeqLane::Mix: return Row::Mix;
    case SeqLane::Fx: return Row::Fx;
    case SeqLane::Afl: return Row::CmdArpeggiator;  // Jxx since the twelfth DAW test (item 144)
    case SeqLane::Tie: return Row::Tie;
    case SeqLane::Cut: return Row::Cut;
    case SeqLane::Slide: return Row::Slide;
    case SeqLane::Slc: return Row::Slc;
    case SeqLane::Gat: return Row::Gat;
    case SeqLane::Pnr: return Row::Pnr;
    case SeqLane::Rtg: return Row::Rtg;
    case SeqLane::Cnd: return Row::Cnd;
    case SeqLane::Vol: return Row::Vol;
    case SeqLane::Vib: return Row::CmdVibrato;
    case SeqLane::Bpm: return Row::CmdTempo;  // the BPM row of the pattern; the tracks no longer hold Txx (item 150)
    case SeqLane::Env: return Row::CmdShape;  // with Rxx (rowPartner)
    case SeqLane::Dly: return Row::CmdDelay;
    case SeqLane::NoteCut: return Row::CmdCut;
    case SeqLane::Lfo: return Row::CmdLfo;
    case SeqLane::Mod: return Row::CmdMod;
    case SeqLane::Smp: return Row::CmdOffset;
    case SeqLane::Tun: return Row::CmdFine;
    case SeqLane::Tik: return Row::CmdSpeed;
    case SeqLane::Insert: return Row::CmdInsert;  // with the effects of the step (rowPartner)
    case SeqLane::Send: return Row::CmdSend;
    }
    return Row::Vol;
}

// ------------------------------------------------------------------------------------------- construction

// Builds and wires the controls, then takes back the size kept in the preference "seqSize"; each resize stores it
// again.
SeqWindow::SeqWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    // A double click on the title: the name of the clip edited (Indus, 23/12/2026 04:46).
    titleBar().onDoubleClick = [this] { clipNamePrompt(proj().current); };
    titleBar().setTip("Double click: the name of the clip edited, as in the Session");
    place({double(kX), double(kY), double(kW), 675});
    // The size kept from the last time: "W+H", the width and the height added.
    if (const auto size = sizePreference(m_.host_, "seqSize", '+')) {
        userW_ = std::clamp(size->first, int(kW), kPrefSizeMax);
        extraH_ = std::clamp(size->second, 0, kPrefSizeMax);
        grid_.setExtraHeight(extraH_);
    }
    setResizable(true);
    setEdgeBars(kEdgeBar);  // GEM's bars on the edges, the size box where they cross
    onResize = [this](int w, int h) {
        userW_ = std::max(int(kW), w - orderRoom());  // the width asked without the order column
        // Item 6 (Indus, 25/11/2026 09:12): a percussion track has no note rows to grow, its window the height
        // of its content; the height asked for the melodic tracks is kept, not taken from it.
        if (!drum()) extraH_ = std::max(0, h - minHeight());
        m_.host_.setPreference("seqSize", std::to_string(userW_) + "+" + std::to_string(extraH_));
        grid_.setExtraHeight(extraH_);
        refresh();
        if (!isOpen()) layout();
    };
}

void SeqWindow::build() {
    // Prototype ids of the sliders and buttons that MIDI learn can learn.
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
            {&tr_, "seqTr"}, {&stepRec_, "seqStepRec"}, {&clear_, "seqClear"}, {&euclid_, "euclidBtn"},
            {&rotL_, "rotL"}, {&rotR_, "rotR"}, {&trDn_, "trDn"}, {&trUp_, "trUp"}, {&trOctDn_, "trOctDn"},
            {&trOctUp_, "trOctUp"}, {&follow_, "seqFollow"}, {&plen_, "plenBtn"}, {&song_, "songMode"},
            {&toTracker_, "seqToTracker"}, {&capture_, "seqCapture"},
            {&keysBtn_, "seqKeys"}, {&steps_, "seqSteps"}, {&bpm_, "bpm"}, {&tap_, "seqTap"}, {&gate_, "gate"}, {&swing_, "swing"}, {&scaleRoot_, "scaleRoot"},
            {&scaleSel_, "scaleSel"}, {&scaleSnap_, "scaleSnap"}, {&sig_, "seqSig"}, {&reso_, "seqReso"},
            {&fig_, "seqFig"}, {&chord_, "seqChord"}, {&poly_, "seqPolySel"}, {&ghost_, "seqGhost"},
            {&over_, "seqOver"}, {&play_, "trPlay"}, {&pause_, "trPause"}, {&rec_, "trRec"}, {&loop_, "trLoop"}, {&metro_, "seqMetro"},
            {&launch_, "seqLaunch"}, {&trackSel_, "seqTrack"}, {&mute_, "seqMute"}, {&solo_, "seqSolo"},
            {&scroll_, "seqScroll"}})
        w->setId(id);
    // Banks and Patterns: learnt keys replace the default ones of Launch (C2 to B2).
    for (int i = 0; i < ymseq::kBankGroup; ++i) banks_[size_t(i)].setId(std::string("seqBank") + char('A' + i));
    bankPrev_.setId("seqBankPrev");
    bankNext_.setId("seqBankNext");
    for (int i = 0; i < ymseq::kBankSize; ++i) pats_[size_t(i)].setId("seqPat" + std::to_string(i + 1));
    static const std::array<const gemui::Bitmap*, 6> toolIcons = {&icons::kToolMove.bitmap(),  &icons::kToolDraw.bitmap(),
                                                                  &icons::kToolErase.bitmap(), &icons::kToolSplit.bitmap(),
                                                                  &icons::kToolJoin.bitmap(),  &icons::kToolSelect.bitmap()};
    static const std::array<const gemui::Bitmap*, 3> clipIcons = {&icons::kClipCopy.bitmap(), &icons::kClipCut.bitmap(),
                                                                  &icons::kClipPaste.bitmap()};
    for (size_t i = 0; i < tools_.size(); ++i) {
        toolButton(tools_[i], *toolIcons[i], kToolTips[i]);
        add(tools_[i]);
    }
    for (size_t i = 0; i < clips_.size(); ++i) {
        toolButton(clips_[i], *clipIcons[i], kClipTips[i]);
        add(clips_[i]);
    }
    const std::pair<Button*, const char*> row1[] = {
        {&stepRec_, "Step input: play a note to write it at the cursor"},
        {&clear_, "Clear the current track"},
        {&euclid_, "Euclidean rhythm generator"},
        {&rotL_, "Rotate pattern left"},
        {&rotR_, "Rotate pattern right"},
        {&trDn_, "Transpose down 1 semitone"},
        {&trUp_, "Transpose up 1 semitone"},
        {&trOctDn_, "Transpose down 1 octave"},
        {&trOctUp_, "Transpose up 1 octave"},
        {&follow_, "Centered: the playhead stays in the middle and the grid scrolls under it\n"
                   "Paged: the view follows the playhead a page at a time\n"
                   "No follow: the view stays put"},
        {&plen_, "Polymetry: the tracks' own lengths, step divisions, phases and restarts"},
        {&song_, "Open the Song window and chain patterns"},
        {&toTracker_, "Open the Tracker on this pattern"},
        {&keysBtn_, "Keys: the keyboard, or the pads of a percussion track, under the window"},
    };
    for (const auto& [b, tip] : row1) {
        b->setTip(tip);
        add(*b);
    }
    // P5 (Indus, 25/11/2026 09:17): the clip edited, on the Steps row while in Session.
    clipLaunch_.setId("seqClipLaunch");
    clipStop_.setId("seqClipStop");
    clipRec_.setId("seqClipRec");
    clipLaunch_.setTip("Launch this clip on its track, at the Session's launch quantization");
    clipStop_.setTip("Stop this track in the Session");
    clipRec_.setTip("Overdub: record the notes played into this clip while it loops (launched first if it does not "
                    "play)\nPress again to stop recording");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labClip_, &clipLaunch_, &clipStop_, &clipRec_}) {
        add(*w);
        w->setVisible(false);
    }
    // Capture host (Indus, 04/12/2026 23:02), only in a plugin.
    capture_.setTip("Capture host: while the sequencer plays, the notes the host sends are written into the pattern, "
                    "without arming Rec");
    capture_.onClick = [this] { m_.setHostCapture(!m_.hostCapture()); };
    add(capture_);
    capture_.setVisible(false);

    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labSteps_, &steps_, &stepsv_, &labBpm_, &bpm_,
                                                                  &bpmv_, &tap_, &labGate_, &gateAll_, &gate_, &gatev_,
                                                                  &gatePct_, &labSwing_, &swing_, &swingv_,
                                                                  &swingPct_})
        add(*w);
    steps_.setRange(1, ymseq::kSteps, 1);
    steps_.setTip("Pattern length, up to 256 steps");
    stepsv_.setMask("999");
    stepsv_.setMinChars(3);
    bpm_.setRange(60, 240, 0.01);
    bpm_.setTip("Tempo in beats per minute");
    bpmv_.setMask("999.99");
    bpmv_.setMinChars(6);
    gate_.setRange(5, 95, 1);
    gate_.setTip("Note length as a share of the step");
    // Button of the slider row: 16 px high at most (11 px text, margins 1 / 4 px: a little thicker, Indus, 23/12/2026
    // 10:02), 22 px wide at least like the .mstrip buttons of the Mixer.
    gateAll_.setPx(11);
    gateAll_.setPadding(1, 4);
    gateAll_.setMinWidth(22);
    gateAll_.setTip("One gate for all tracks: the Gate slider then sets it");
    // Tap in the transport row, right of the metronome, as big as its buttons (Indus, 23/12/2026 10:00, « le
    // bouton "Tap" est trop petit pour être utilisable »).
    tap_.setMinWidth(38);
    tap_.setTip("Tap tempo: click on the beat, the tempo follows the last taps");
    gatev_.setMask("99");
    gatev_.setMinChars(2);
    swing_.setRange(50, 75, 1);
    swing_.setTip("Shift every other step: 50% straight, 66% triplet shuffle");
    swingv_.setMask("99");
    swingv_.setMinChars(2);

    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &labScale_, &scaleRoot_, &scaleSel_, &scaleSnap_, &labSig_, &sig_, &labReso_, &reso_, &labNote_, &fig_,
             &labChord_, &chord_, &labPoly_, &poly_, &ghost_, &over_})
        add(*w);
    keys_.addTo(*this);
    keys_.wire();
    sig_.setTip("Bar length: accents and metronome follow it");
    reso_.setTip("Value of one step");
    ghost_.setTip("Show the other channels behind the grid");
    over_.setTip("Overview strip: one line per channel; in Song mode, the next patterns (right click: the whole Song)");

    add(grid_);
    add(order_);  // over the grid, left of its keyboard
    order_.setId("seqOrder");
    add(tr_);
    // A scroll bar against the right edge of the window (eighth DAW test, item 93): an arrow, one semitone; the
    // track, one octave; the thumb as long as the 13 rows shown.
    tr_.setRange(ymseq::kPlayLow, 108, 1);
    tr_.setPage(SeqGrid::kRows, 12);
    tr_.setTip("Scroll the notes B0-C9: an arrow by 1 semitone, a click beside the thumb by 1 octave, "
               "the wheel by 1 semitone");
    add(scroll_);
    scroll_.setHorizontal(true);
    scroll_.setTip("Scroll through a pattern longer than the grid");

    add(sep_);
    for (Button* b : {&play_, &pause_, &rec_, &loop_, &start_, &prev_, &next_}) add(*b);
    add(tbarSep_);
    bigButton(play_, icons::kBigPlay);
    bigButton(pause_, icons::kBigPause);
    bigButton(rec_, icons::kBigRec);
    rec_.setIconColor(gemui::colors::kRecord);  // red in the Color look
    rec_.setTip("Record while playing");
    bigButton(loop_, icons::kBigLoop);
    loop_.setTip("Loop");
    bigButton(start_, icons::kBigStart);
    start_.setTip("Play from start");
    bigButton(prev_, icons::kBigPrev);
    prev_.setTip("Previous song entry");
    bigButton(next_, icons::kBigNext);
    next_.setTip("Next song entry");
    add(metro_);
    bigButton(metro_, icons::kBigMetro);
    metro_.setTip("Metronome: click on every beat, bell on the first beat of the bar; right click: its volume");
    add(launch_);
    // The switches as check boxes after their names (Indus, 22/11/2026 16:01); a click on a name as on its
    // box.
    for (auto [l, b] : std::initializer_list<std::pair<SwitchLabel*, Button*>>{
             {&labKeys_, &keysBtn_}, {&labSnap_, &scaleSnap_}, {&labGhost_, &ghost_}, {&labOver_, &over_},
             {&labLaunch_, &launch_}, {&labToolbar_, &toolbarBtn_}, {&labStep_, &stepRec_}}) {
        add(*l);
        b->setCheckLook(true);
        l->bind(*b);
    }
    launch_.setTip("Launch: the MIDI keys and pads C2 to G2 pick the patterns 1 to 8, G#2 to B2 the banks A to D "
                   "(Settings > Controllers > Launch keys: white and black keys), instead of playing\nMIDI learn can switch it from a button of the controller");
    add(labTrack_);
    add(trackSel_);
    trackSel_.setRaw(true);  // a name the user gives, or the chip's
    trackSel_.setMinWidth(40);
    trackSel_.setTip("Track edited: the one the grid shows and the main window's tabs choose");
    // M and S of the track edited, as small as the Tracker's.
    for (gemui::Button* b : {&mute_, &solo_}) {
        add(*b);
        b->setPx(16);
        b->setPadding(0, 0);
        b->setMinWidth(18);
    }
    mute_.setTip("Mute the track, as in the Mixer (F9; Alt+click: every track)");
    solo_.setTip("Solo the track, as in the Mixer (F10; Ctrl+click: this one alone; Alt+click: every track)");
    // The track's instrument between Track and Bank (Indus, 01/11/2026 20:21 and 20:43), as at the bottom of
    // the GENERATOR frame: the Instruments window, and the number, whose menu loads an instrument into the
    // track or opens the window. The name is in the menu: the row has no room for its 16 characters.
    insOpen_.setId("seqInsOpen");
    insNum_.setId("seqInsNum");
    add(insOpen_);
    add(insNum_);
    insNum_.setPopup(true);  // a GEM pop-up button, as Track (Indus, 12/11/2026 04:37)
    insOpen_.setTip("Open the Instruments window (Ctrl+T)");
    insNum_.setTip("Instrument of this track: the one last loaded into it or stored from it. Pick another to load it "
                   "into the track; --: the track plays its own sound");
    add(labBank_);
    add(labPattern_);
    for (int i = 0; i < ymseq::kBankGroup; ++i) {  // 20 px (30 earlier): room for the arrows on the row
        Button& b = banks_[size_t(i)];
        b.setPx(15);
        b.setPadding(6, 5);
        b.setMinWidth(20);
        add(b);
    }
    // 32 banks, 4 at a time: the arrows show the 4 before or after.
    for (Button* b : {&bankPrev_, &bankNext_}) {  // narrow, 2 px from the banks: Bank and Pattern keep their row
        b->setPx(15);
        b->setPadding(6, 2);
        b->setMinWidth(12);
        add(*b);
    }
    bankPrev_.setTip("4 banks before");
    bankNext_.setTip("4 banks after");
    bankTexts();
    for (int i = 0; i < 8; ++i) {
        Button& b = pats_[size_t(i)];
        b.setText(std::to_string(i + 1));
        b.setPx(15);
        b.setPadding(6, 11);
        b.setMinWidth(30);
        b.setTip("Pattern " + std::to_string(i + 1) + " of the current bank. Key " + std::to_string(i + 1) +
                 ".\nRight click: copy, cut, paste, transpose, name or color it.");
        add(b);
    }
    add(overMap_);
    // No explanatory text under the grid or the overview: the tooltips and the manual say it (Indus, 03/11/2026
    // 20:47). The line of the overview is its tooltip.
    overMap_.setTip("Whole pattern: every step, every octave. Click or drag to move the view.");
}

// Connects every control to its action. Buttons that change the track push one undo step of the pattern first; settings
// of the sequencer go through edit() (non-automatable state, no undo step); tempo, gate and swing are host parameters
// (MainWindow::set), so the host sees them as automation.
void SeqWindow::wire() {
    onClose = [this] { m_.syncWindowButtons(); };
    for (int i = 0; i < int(tools_.size()); ++i) tools_[size_t(i)].onClick = [this, i] { setTool(i); };
    for (int i = 0; i < int(clips_.size()); ++i)
        clips_[size_t(i)].onClick = [this, i] {
            editClip(i);
            refreshClips();
        };
    stepRec_.onClick = [this] {
        ses().stepRec = !ses().stepRec;
        refreshControls();
    };
    clear_.onClick = [this] { clearLaneAsk(); };
    euclid_.onClick = [this] { openEuclid(); };
    rotL_.onClick = [this] {
        pushUndo();
        rotateLane(-1);
    };
    rotR_.onClick = [this] {
        pushUndo();
        rotateLane(1);
    };
    const std::pair<Button*, int> tr[] = {{&trDn_, -1}, {&trUp_, 1}, {&trOctDn_, -12}, {&trOctUp_, 12}};
    for (const auto& [b, n] : tr)
        b->onClick = [this, semis = n] {
            pushUndo();
            transposeLane(semis);
        };
    // Follow (Indus, 13/11/2026 11:02): a menu, fixed playhead, moving playhead or no follow.
    follow_.setPopup(true);
    follow_.onClick = [this] {
        const auto pick = [this](bool on, const char* mode) {
            return [this, on, mode] {
                ses().follow = on;
                if (mode) m_.host_.setPreference("seqPlayhead", mode);
                setViewStart(ses().viewStart);
                refreshControls();
                overMap_.repaint();
                grid_.repaint();  // the Centered drawing (shifted columns, green band) gone or come
            };
        };
        const bool fixed = m_.host_.preference("seqPlayhead", "moving") == "fixed";
        std::vector<MenuItem> items(3);
        items[0].label = "Centered";
        items[0].pick = pick(true, "fixed");
        items[1].label = "Paged";
        items[1].pick = pick(true, "moving");
        items[2].label = "No follow";
        items[2].pick = pick(false, nullptr);
        popup(follow_, std::move(items), !ses().follow ? 2 : fixed ? 0 : 1);
    };
    plen_.onClick = [this] { m_.poly_.show(); };  // the Polymetry window
    song_.onClick = [this] { m_.openSong(); };
    // The Tracker on the same pattern (Indus, 22/11/2026 16:10): opened or brought to the front, as Song.
    toTracker_.onClick = [this] {
        m_.tracker_.show();
        m_.syncWindowButtons();
    };

    // Pattern length: state that cannot be automated (the held slider is not read back).
    steps_.onGestureStart = [this] { m_.dragging_ = &steps_; };
    steps_.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        refresh();
    };
    steps_.onChange = [this](double v) {
        const int n = int(v);
        edit([n](plugin::NonParamState& s) { s.seq.setSteps(n); });
    };
    stepsv_.onCommit = [this](const std::string& t) {
        const auto v = sliderValue(steps_, t, 1);
        if (!v) return false;
        const int n = int(*v);
        edit([n](plugin::NonParamState& s) { s.seq.setSteps(n); });
        return true;
    };
    // Tempo, gate and swing: host parameters; bindSlider frames the slider's drag as one host gesture.
    m_.bindSlider(bpm_, [this](double v) { setTempo(v); });
    bpm_.arrowTo = [this](double v, int dir) { return tempoArrow(v, dir); };
    bpmv_.onCommit = [this](const std::string& t) {
        const auto v = sliderValue(bpm_, t, 0.01);
        if (!v) return false;
        setTempo(*v);
        return true;
    };
    // Gate All on: the slider sets the global gate, otherwise that of the track shown.
    auto setGate = [this](double v) {
        if (m_.iv(Global::GateAll)) m_.set(Global::Gate, float(v));
        else m_.set(Track::Gate, float(v));
    };
    m_.bindSlider(gate_, setGate);
    gatev_.onCommit = [this, setGate](const std::string& t) {
        const auto v = sliderValue(gate_, t, 1);
        if (!v) return false;
        setGate(*v);
        return true;
    };
    gateAll_.onClick = [this] { m_.set(Global::GateAll, m_.iv(Global::GateAll) ? 0.0f : 1.0f); };
    tap_.onClick = [this] {
        using namespace std::chrono;
        tapTempo(duration<double, std::milli>(steady_clock::now().time_since_epoch()).count());
    };
    insOpen_.onClick = [this] { m_.ins_.show(); };
    // The instruments greyed by the family of this window's track (Indus, 25/11/2026 09:12, item 10).
    insNum_.onClick = [this] { m_.instrumentMenu(insNum_, cur()); };
    // P5: the clip's buttons in Session.
    clipLaunch_.onClick = [this] { launchThisClip(); };
    clipStop_.onClick = [this] { stopThisTrack(); };
    clipRec_.onClick = [this] { toggleOverdub(); };
    m_.bindSlider(swing_, [this](double v) { m_.set(Global::Swing, float(v)); });
    swingv_.onCommit = [this](const std::string& t) {
        const auto v = sliderValue(swing_, t, 1);
        if (!v) return false;
        m_.set(Global::Swing, float(*v));
        return true;
    };

    // Row 4: scale, signature, resolution, input note value, chord and voicing, each a pop-up menu.
    scaleRoot_.setPopup(true);  // a GEM pop-up button, with its shadow
    scaleRoot_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int i = 0; i < 12; ++i) {
            MenuItem m;
            m.label = noteName(i);
            m.pick = [this, i] { edit([i](plugin::NonParamState& s) { s.global.scaleRoot = uint8_t(i); }); };
            items.push_back(std::move(m));
        }
        popup(scaleRoot_, std::move(items), scaleRoot());
    };
    scaleSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    scaleSel_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int i = 0; i < ymseq::kScaleCount; ++i) {
            MenuItem m;
            m.label = std::string(ymseq::kScales[size_t(i)].name);
            m.pick = [this, i] {
                edit([i](plugin::NonParamState& s) { s.global.scaleMask = ymseq::scaleMask(i); });
            };
            items.push_back(std::move(m));
        }
        popup(scaleSel_, std::move(items), scale());
    };
    scaleSnap_.onClick = [this] {
        if (scale() <= 0) return;
        ses().snap = !ses().snap;
        refresh();
    };
    sig_.setPopup(true);  // a GEM pop-up button, with its shadow
    sig_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int i = 0; i < ymseq::kSignatureCount; ++i) {
            MenuItem m;
            m.label = std::string(ymseq::kSignatures[size_t(i)].name);
            m.pick = [this, i] {
                edit([i](plugin::NonParamState& s) {
                    s.global.sigNum = ymseq::kSignatures[size_t(i)].numerator;
                    s.global.sigDen = ymseq::kSignatures[size_t(i)].denominator;
                });
            };
            items.push_back(std::move(m));
        }
        popup(sig_, std::move(items), signature());
    };
    reso_.setPopup(true);  // a GEM pop-up button, with its shadow
    reso_.onClick = [this] { resolutionMenu(); };
    fig_.setPopup(true);  // a GEM pop-up button, with its shadow
    fig_.onClick = [this] { popup(fig_, figItems(), inputFigure()); };
    fig_.setPadding(2, 6);  // the 16 px figure in the height of a 14 px text
    chord_.setPopup(true);  // a GEM pop-up button, with its shadow
    chord_.onClick = [this] {
        std::vector<MenuItem> items;
        for (int i = -1; i < int(ymengine::kChords.size()); ++i) {
            MenuItem m;
            m.label = i < 0 ? "Off" : std::string(ymengine::kChords[size_t(i)].name);
            m.pick = [this, i] {
                ses().chord = i;
                refreshControls();
            };
            items.push_back(std::move(m));
        }
        // The diatonic chords of the scale: one of them written at the cursor, root, third and fifth.
        const int sc = scale();
        if (!drum() && sc > 0 && sc < ymseq::kScaleCount && ymseq::kScales[size_t(sc)].count == 7) {
            MenuItem deg;
            deg.label = "Degrees";
            const ymseq::Scale& scl = ymseq::kScales[size_t(sc)];
            for (int k = 0; k < 7; ++k) {
                const int pc = scaleRoot() + scl.degrees[size_t(k)];
                auto iv = [&](int j) { return scl.degrees[size_t((k + j) % 7)] + ((k + j) >= 7 ? 12 : 0); };
                const std::string name = ymseq::chordName({60 + pc, 60 + scaleRoot() + iv(2), 60 + scaleRoot() + iv(4)}, sc, scaleRoot());
                MenuItem m;
                m.label = name.empty() ? std::to_string(k + 1) : name;
                m.raw = true;
                m.tip = "Written at the cursor";
                m.pick = [this, k] { writeDegreeChord(k); };
                deg.sub.push_back(std::move(m));
            }
            items.push_back(MenuItem::separatorItem());
            items.push_back(std::move(deg));
        }
        popup(chord_, std::move(items), ses().chord + 1);
    };
    poly_.setPopup(true);  // a GEM pop-up button, with its shadow
    poly_.onClick = [this] {
        // pickVoicing: mono, the voices stay but muted and the entry chord goes back to Off.
        std::vector<MenuItem> items;
        for (int i = 0; i < 2; ++i) {
            MenuItem m;
            m.label = i ? "Monophonic" : "Polyphonic";
            m.pick = [this, i] {
                if (i) ses().chord = -1;
                m_.set(Track::Voicing, float(i));
            };
            items.push_back(std::move(m));
        }
        popup(poly_, std::move(items), mono() ? 1 : 0);
    };
    add(toolbar_);
    add(toolbarBtn_);
    toolbarBtn_.setTip("Toolbar: a row of buttons for the actions of the grid's menus and of Tools");
    toolbarBtn_.onClick = [this] {  // shows or hides the toolbar
        m_.host_.setPreference("seqToolbar", toolbarShown() ? "0" : "1");
        refresh();
    };
    buildToolbar();
    keysBtn_.onClick = [this] {  // shows or hides the keyboard or pads under the grid
        m_.host_.setPreference("seqKeys", keysShown() ? "0" : "1");
        refresh();
    };
    ghost_.onClick = [this] {
        ses().ghost = !ses().ghost;
        refresh();
    };
    over_.onClick = [this] {
        ses().overview = !ses().overview;
        refresh();
    };

    // The view: transposition (right edge bar) and steps shown (bottom edge bar).
    tr_.onChange = [this](double v) { setViewBase(int(v)); };
    scroll_.onChange = [this](double v) { setViewStart(int(v)); };

    // Transport row; prev_ and next_ step through the Song's entries.
    play_.onClick = [this] { togglePlay(); };
    pause_.onClick = [this] { togglePause(); };
    rec_.onClick = [this] { toggleRecord(); };
    loop_.onClick = [this] { toggleLoop(); };
    start_.onClick = [this] { transportStart(); };
    prev_.onClick = [this] { m_.songStep(-1); };
    next_.onClick = [this] { m_.songStep(1); };
    metro_.onClick = [this] { toggleMetro(); };
    // The tracks of the mode, each with its generator; the one picked is edited, as a click on its tab does.
    trackSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    trackSel_.onClick = [this] { popup(trackSel_, m_.trackItems(), cur()); };
    mute_.onPress = [this](gemui::Modifiers mods) { pressMix(false, mods); };
    solo_.onPress = [this](gemui::Modifiers mods) { pressMix(true, mods); };
    mute_.onClick = [this] { pressMix(false, {}); };  // a press by keyboard or by a test
    solo_.onClick = [this] { pressMix(true, {}); };
    launch_.onClick = [this] {
        ses().launch = !ses().launch;
        m_.pushCapture();  // the keys go to the editor rather than to the engine
        refreshTransport();
    };
    metro_.onContext = [this](gemui::Point) {
        // Volume of the metronome (seventh DAW test, item 87): the slider of the Modulation window's cells,
        // 0 to 100 %, back to 100 on a right click on it; each move applies.
        gemui::Desktop& d = m_.desktop();
        d.closePopups();
        SliderPopupSpec spec;
        spec.min = 0;
        spec.max = 100;
        spec.value = st().global.metronomeLevel;
        spec.reset = 100;
        spec.set = [this](int v) { edit([v](plugin::NonParamState& s) { s.global.metronomeLevel = uint8_t(v); }); };
        d.openPopup(makeSliderPopup(std::move(spec), anchorFor_ ? anchorFor_->bounds() : metro_.bounds(), d.width(), d.height()));
    };
    // Banks of the group shown: a click shows a bank and selects the pattern last used in it (bankLast).
    for (int i = 0; i < ymseq::kBankGroup; ++i)
        banks_[size_t(i)].onClick = [this, i] {
            const int b = proj().viewBank / ymseq::kBankGroup * ymseq::kBankGroup + i;
            edit([b](plugin::NonParamState& s) { s.seq.viewBank = b; });
            selectPattern(proj().bankLast[size_t(b)]);
            refreshPatterns();
        };
    bankPrev_.onClick = [this] { moveBankGroup(-1); };
    bankNext_.onClick = [this] { moveBankGroup(1); };
    for (int i = 0; i < 8; ++i) {
        pats_[size_t(i)].onClick = [this, i] { selectPattern(proj().viewBank * ymseq::kBankSize + i); };
        pats_[size_t(i)].onContext = [this, i](gemui::Point) { patternMenu(i); };
    }
}

// ------------------------------------------------------------------------------------------- reading

// Reading: everything comes from the copy of the non-automatable state held by MainWindow (extras_), which pullExtras
// refreshes after each edit; nothing here reads the audio thread's data.
const plugin::NonParamState& SeqWindow::st() const noexcept { return m_.extras_; }
const ymseq::Project& SeqWindow::proj() const noexcept { return m_.extras_.seq; }
const ymseq::Lane& SeqWindow::lane() const noexcept { return laneOver_ ? *laneOver_ : proj().cur().lane(cur()); }
gemui::Desktop& SeqWindow::desk() const noexcept { return m_.desk_; }
EditorSession& SeqWindow::ses() const noexcept { return m_.host_.session(); }
int SeqWindow::cur() const noexcept { return m_.cur_; }
SeqWindow::StepTarget SeqWindow::stepTarget() const noexcept { return {cur(), proj().current}; }
bool SeqWindow::stillOn(StepTarget t) const noexcept { return cur() == t.track && proj().current == t.pattern; }
int SeqWindow::trackOct() const noexcept { return proj().tracks[size_t(cur())].octave; }
int SeqWindow::length() const noexcept { return proj().trackLength(cur(), resolution()); }
int SeqWindow::steps() const noexcept { return proj().steps(); }
int SeqWindow::generator() const noexcept { return m_.generator(); }
bool SeqWindow::drum() const noexcept { return m_.drumTrack(); }
bool SeqWindow::chipdrum() const noexcept { return generator() == int(Generator::Chipdrum); }
bool SeqWindow::mode3() const noexcept { return m_.mode3(); }
bool SeqWindow::mono() const noexcept { return m_.iv(Track::Voicing) == 1; }
bool SeqWindow::chordsPlay() const noexcept { return !mono() && !mode3(); }
bool SeqWindow::arpOn() const noexcept { return m_.iv(Track::ArpOn) != 0; }
bool SeqWindow::insShown() const noexcept {
    // Without instruments, the grid stays that of the prototype; an INS cell still written stays visible so that it can
    // be cleared. A Digidrum track shows it once a Digidrum instrument exists, whose pads a hit can play; a
    // Chipdrum track never (but to clear a value).
    const auto& ins = st().instruments;
    const bool digi = drum() && !chipdrum();
    if (std::any_of(ins.begin(), ins.end(), [digi, this](const plugin::Instrument& i) {
            return i.used && (!drum() || (digi && i.patch.generator == Generator::Digidrum));
        }))
        return true;
    for (const ymseq::Lane* l : shownLanes())
        if (std::any_of(l->ins.begin(), l->ins.end(), [](uint16_t v) { return v != 0; })) return true;
    return false;
}
// Centered while a Song plays, the grid shows the patterns before and after the current one too: a row that
// a value written there needs is shown as for one of the current pattern (Indus, 20/11/2026 04:51, the
// commands of the patterns beside were cut off, as their ghosts were before).
std::vector<const ymseq::Pattern*> SeqWindow::shownPatterns() const {
    std::vector<const ymseq::Pattern*> v{&proj().cur()};
    if (!fixedPlayhead() && !pagedAhead()) return v;
    const SongSides s = viewSides();
    for (const std::vector<Side>* side : {&s.before, &s.after})
        for (const Side& d : *side)
            if (d.pat >= 0 && d.pat != proj().current &&
                std::find(v.begin(), v.end(), &proj().patterns[size_t(d.pat)]) == v.end())
                v.push_back(&proj().patterns[size_t(d.pat)]);
    return v;
}
std::vector<const ymseq::Lane*> SeqWindow::shownLanes() const {
    std::vector<const ymseq::Lane*> v;
    for (const ymseq::Pattern* p : shownPatterns()) v.push_back(&p->lane(cur()));
    return v;
}
bool SeqWindow::cmdShown() const {
    // Preference "Step command rows" (Resolution menu), on by default since the ninth DAW test (item 117); off, a
    // command of the row still written stays visible so that it can be cleared.
    if (cmdPreference()) return true;
    for (const ymseq::Lane* l : shownLanes())
        for (int s = 0; s < ymseq::kSteps; ++s)
            if (ymseq::cmdCellText(*l, s) != "-") return true;
    return false;
}
// A command of kind k is written somewhere in the focused track of the patterns shown.
bool SeqWindow::written(ymengine::SeqCmd k) const {
    for (const ymseq::Lane* l : shownLanes())
        for (int s = 0; s < ymseq::kSteps; ++s)
            if (l->cmdAt(k, s)) return true;
    return false;
}
bool SeqWindow::ownRowShown(ymengine::SeqCmd k) const {
    // The rows of their own follow the preference of the CMD row, of which they were part until the eleventh DAW test
    // (off: the prototype's grid); a command written keeps its row so that it can be cleared.
    return cmdPreference() || written(k);
}
bool SeqWindow::envPlays() const {
    // Env entries of Source (volume on the envelope), Sync Buzzer, or a step that asks for it (an Env entry of SRC,
    // Sync Buzzer in GEN).
    if (drum()) return false;
    if (m_.iv(Track::VolMode) == 1 || generator() == int(Generator::SyncBuzzer)) return true;
    const ymseq::Lane& l = lane();
    for (int s = 0; s < ymseq::kSteps; ++s)
        if (ymengine::seqMixEnv(l.mix[size_t(s)]) || l.fx[size_t(s)] == 3) return true;  // GEN 3: Sync Buzzer
    return false;
}
// The rows of the switches: while the vibrato, LFO, modulation table or arpeggiator of the track is on, with the
// preference or a value of theirs written; off, the row goes and keeps its values. The row of the envelope:
// with the preference where it can act, and wherever a value of its own is written (crossed if it cannot act, item
// 145).
bool SeqWindow::vibShown() const {
    using ymengine::SeqCmd;
    if (drum() || !(cmdPreference() || written(SeqCmd::Vibrato))) return false;
    if (m_.iv(Track::VibOn) != 0) return true;
    // A chip vibrato too: the track's sound, or an instrument of the project (an imported tune's notes play
    // theirs, each from its step of the cycle).
    if (st().tracks[size_t(cur())].patch.chipVib.active()) return true;
    for (const plugin::Instrument& i : st().instruments)
        if (i.used && i.patch.chipVib.active()) return true;
    return false;
}
bool SeqWindow::lfoShown() const {
    return !drum() && st().tracks[size_t(cur())].patch.lfo.on && (cmdPreference() || written(ymengine::SeqCmd::Lfo));
}
bool SeqWindow::modShown() const {
    // The track's own table on, or pitch tables in the project's bank for its Mxx.
    return !drum() && (st().tracks[size_t(cur())].patch.ornamentOn || !proj().pitchBank.empty()) &&
           (cmdPreference() || written(ymengine::SeqCmd::Mod));
}
bool SeqWindow::arpShown() const {
    // The ARP row of the prototype, without the preference.
    return !drum() && arpOn();
}
bool SeqWindow::envShown() const {
    using ymengine::SeqCmd;
    return !drum() && ((envPlays() && cmdPreference()) || written(SeqCmd::Shape) || written(SeqCmd::Retrig));
}
bool SeqWindow::smpShown() const {
    return (generator() == int(Generator::Dma) && cmdPreference()) || written(ymengine::SeqCmd::Offset);
}
bool SeqWindow::tunShown() const { return (!drum() && cmdPreference()) || written(ymengine::SeqCmd::Fine); }
// FX and SND: in 16 to 64 ch with the preference of the CMD row, drum tracks included (their sound goes
// through the effects of their track too); a value written keeps its row in 3ch and 2x3ch, crossed, to be cleared.
bool SeqWindow::mixRowShown(ymengine::SeqCmd k) const { return (!m_.mode3() && cmdPreference()) || written(k); }
bool SeqWindow::crvShown() const {
    // The curve of a slide, where a note slides (bugs of 24/10); a curve still written keeps the row so that it
    // can be cleared (crossed, item 145).
    if (drum()) return false;
    for (const ymseq::Lane* l : shownLanes())
        if (std::any_of(l->slide.begin(), l->slide.end(), [](auto v) { return v != 0; }) ||
            std::any_of(l->slc.begin(), l->slc.end(), [](auto v) { return v != 0; }))
            return true;
    return false;
}
void SeqWindow::tapTempo(double ms) {
    // The tempo can be set: the free clock (as refreshControls enables BPM), read from the state rather than from the
    // slider, which a closed window does not refresh (B-2 of the review of 25/11/2026). In Ticks timing the taps set
    // the speed and the frames played.
    const ymengine::SeqClock clock = m_.seqClock();
    if (clock == ymengine::SeqClock::Midi || clock == ymengine::SeqClock::Host) return;
    if (!taps_.empty() && (ms <= taps_.back() || ms - taps_.back() > 2000)) taps_.clear();
    taps_.push_back(ms);
    if (taps_.size() > 8) taps_.erase(taps_.begin());
    if (taps_.size() < 2) return;
    const double gap = (taps_.back() - taps_.front()) / double(taps_.size() - 1);
    const double bpm = std::clamp(std::round(60000.0 / gap * 100) / 100, bpm_.min(), bpm_.max());
    setTempo(bpm);
}

bool SeqWindow::bpmShown() const {
    // The BPM row of the pattern (item 150), in the standalone application.
    if (!m_.host_.standalone()) return false;
    if (cmdPreference()) return true;
    for (const ymseq::Pattern* p : shownPatterns())
        if (std::any_of(p->bpm.begin(), p->bpm.end(), [](uint8_t v) { return v != 0; })) return true;
    return false;
}
int SeqWindow::chipVibSteps(int s) const {
    if (drum()) return 0;
    const int ins = stepSound(s).ins;
    const ymengine::ChipVibrato& cv = ins > 0 && ins <= plugin::kInstruments && st().instruments[size_t(ins - 1)].used
                                          ? st().instruments[size_t(ins - 1)].patch.chipVib
                                          : st().tracks[size_t(cur())].patch.chipVib;
    return cv.active() ? int(cv.length) : 0;
}

SeqWindow::StepSound SeqWindow::stepSound(int s) const {
    if (sounds_ && !sounds_->empty()) return (*sounds_)[size_t(std::clamp(s, 0, int(sounds_->size()) - 1))];
    return stepSoundsTo(s, nullptr);
}

std::vector<SeqWindow::StepSound> SeqWindow::stepSounds() const {
    std::vector<StepSound> all;
    all.reserve(size_t(ymseq::kSteps));
    if (drum()) {
        for (int k = 0; k < ymseq::kSteps; ++k) all.push_back(stepSoundsTo(k, nullptr));
    } else {
        stepSoundsTo(ymseq::kSteps - 1, &all);
    }
    return all;
}

// The sound of step s; with `all`, the sound of every step up to s pushed there as stepSound gives it.
SeqWindow::StepSound SeqWindow::stepSoundsTo(int s, std::vector<StepSound>* all) const {
    // The track played from its first step as laneStep does it (Sequencer.cpp), without CND draws or commands. A root
    // attacks with the generator of its GEN row, otherwise that of its instrument (INS; in 3 ch a Digidrum instrument
    // leaves the track's), otherwise the track's; a DMA track of the 3-channel mode always plays DMA, and DMA falls
    // back to the sound of the track without the STE (laneGen, setupVoice). A root reached by a slide does not
    // attack. A step without a root holds the note while its TIE (or SLD, when the note slides) goes on; there, a
    // GEN step changes a Chip Voice, SID Voice or Sync Buzzer note into another of the three (liveFx).
    const ymseq::Lane& l = lane();
    const int own = generator();
    const auto& bank = st().instruments;
    const auto insAt = [&](size_t k) {  // the instrument a note attacking there plays
        return l.ins[k] > 0 && size_t(l.ins[k]) <= bank.size() && bank[size_t(l.ins[k] - 1)].used ? int(l.ins[k]) : 0;
    };
    const auto attackGen = [&](size_t k) {
        int g = l.fx[k] ? ymengine::kSeqFxGen[size_t(std::min<int>(l.fx[k], ymengine::kSeqFxMax))] : -1;
        if (g < 0 && insAt(k)) {
            const Generator x = bank[size_t(l.ins[k] - 1)].patch.generator;
            if (!(mode3() && x == Generator::Digidrum)) g = int(x);
        }
        if (g < 0) g = own;
        if (m_.dmaTrack(cur())) return int(Generator::Dma);
        if (g == int(Generator::Dma) && (mode3() || !m_.ste()))
            return own == int(Generator::Dma) ? int(Generator::Chip) : own;
        return g;
    };
    const auto isDrum = [](int g) { return g == int(Generator::Digidrum) || g == int(Generator::Chipdrum); };
    const auto liveFx = [&](int g, size_t k) {
        const int eff = l.fx[k] ? ymengine::kSeqFxGen[size_t(std::min<int>(l.fx[k], ymengine::kSeqFxMax))] : -1;
        return eff < 0 || eff == int(Generator::Chipdrum) || isDrum(g) || g == int(Generator::Dma) ? g : eff;
    };
    const auto chordAt = [&](size_t k) {
        return std::any_of(l.vpat.begin(), l.vpat.end(), [k](const auto& v) { return v[k] >= 0; });
    };
    // A root that starts or that a slide reaches goes on with its TIE or SLD (no gate); a held note goes on while
    // the next step is tied to it (heldStep), the track looping.
    const auto continuesAt = [&](StepSound& o, int k) {
        const size_t L = size_t(k), next = size_t((k + 1) % std::max(1, length()));
        if (l.pat[L] >= 0) o.continues = l.slide[L] || l.tie[L];
        else if (o.held) o.continues = l.tie[next] && l.pat[next] < 0;
    };
    StepSound out;
    const int last = std::clamp(s, 0, ymseq::kSteps - 1);
    if (drum()) {  // hits: no instrument, no GEN, no hold
        out.gen = own;
        out.attack = l.pat[size_t(last)] >= 0 || chordAt(size_t(last));
        return out;
    }
    bool sounding = false, slidePend = false, tiedHold = false;
    int gen = own, ins = 0;
    for (int k = 0; k <= last; ++k) {
        const size_t K = size_t(k);
        out = StepSound{};
        if (l.pat[K] < 0) {
            if (sounding && ((slidePend && (l.slide[K] || l.tie[K])) || (tiedHold && l.tie[K]))) {
                gen = liveFx(gen, K);
                out.held = true;
                out.slid = slidePend;
            } else {
                sounding = slidePend = tiedHold = false;
                gen = attackGen(K);  // the sound a note written there would have
                ins = insAt(K);
            }
        } else {
            if (sounding && slidePend) {
                gen = liveFx(gen, K);
                out.slideTarget = true;
            } else {
                gen = attackGen(K);
                ins = insAt(K);
            }
            sounding = true;
            slidePend = l.slide[K] != 0;
            tiedHold = l.slide[K] || l.tie[K];
        }
        out.gen = gen;
        out.ins = ins;
        out.attack = (l.pat[K] >= 0 && !out.slideTarget) || chordAt(K);
        if (all) {
            all->push_back(out);
            continuesAt(all->back(), k);
        }
    }
    continuesAt(out, last);
    return out;
}

bool SeqWindow::slideActs(ymengine::SeqCmd kind, int s) const {
    // Thirteenth DAW test, bugs of 24/10: a slide runs from its step until the next command of its kind, the
    // track looping (laneLineCmds); it can act if it moves a note of that span. Each step has the generator of its
    // note (GEN, INS, track: stepSound) and its source: its SRC cell, otherwise that of the instrument or of the track
    // (applyMix, applyMixDef); the Modulation table of the sound can change both on its steps (NOI, MIX and GEN rows,
    // rowsAt). A rest step counts as the note that would be written there. The drums do not slide (slideFrame); Axy
    // moves the 4-bit volume (also SID's) and the DMA gain, Bxy the envelope that is heard, Nxy the noise.
    using ymengine::SeqCmd;
    if (drum()) return false;
    const ymseq::Lane& l = lane();
    const auto& bank = st().instruments;
    struct Table {  // what the steps of a Modulation table can switch on
        bool noise = false, env = false, fixed = false, sid = false, buzzer = false;
    };
    const auto table = [](const ymengine::TrackPatch& p) {
        Table t;
        if (!p.ornamentOn) return t;
        for (int i = 0; i < std::min<int>(p.ornamentLength, ymengine::kOrnamentSteps); ++i) {
            const size_t I = size_t(i);
            t.noise = t.noise || p.ornamentNoise[I];
            if (const int m = p.rows.mix[I]) {
                const int mode = std::min(int(m), ymengine::kChannelModes) - 1;
                t.noise = t.noise || (mode & 2);
                (mode & 4 ? t.env : t.fixed) = true;
            }
            t.sid = t.sid || p.rows.gen[I] == uint8_t(ymengine::SeqGen::Sid);
            t.buzzer = t.buzzer || p.rows.gen[I] == uint8_t(ymengine::SeqGen::SyncBuzzer);
        }
        return t;
    };
    const int n = std::max(1, length());
    for (int j = 0; j < n; ++j) {
        const int k = (std::clamp(s, 0, n - 1) + j) % n;
        if (j && l.cmdAt(kind, k)) break;  // the next command of its kind takes over
        const StepSound snd = stepSound(k);
        const auto g = Generator(snd.gen);
        const ymengine::TrackPatch& p = snd.ins ? bank[size_t(snd.ins - 1)].patch : st().tracks[size_t(cur())].patch;
        bool noise = snd.ins ? p.noiseOn : m_.iv(Track::Noise) != 0;
        bool env = snd.ins ? p.envelopeVolume : m_.iv(Track::VolMode) == 1;
        if (const int m = l.mix[size_t(k)]) {
            noise = (ymengine::seqMixBits(m) & 2) != 0;
            env = env || ymengine::seqMixEnv(m);
        }
        const bool chip = g == Generator::Chip, sid = g == Generator::Sid, sb = g == Generator::SyncBuzzer;
        const Table t = chip || sid || sb ? table(p) : Table{};
        bool acts = false;
        switch (kind) {
        case SeqCmd::VolSlide: acts = g == Generator::Dma || sid || (chip && !env) || t.sid || t.fixed; break;
        case SeqCmd::EnvSlide: acts = sb || (chip && env) || t.buzzer || ((chip || sb) && t.env); break;
        case SeqCmd::NoiseSlide: acts = ((chip || sid) && noise) || t.noise; break;
        default: return true;
        }
        if (acts) return true;
    }
    return false;
}

std::string SeqWindow::stepBlocks(SeqLane row, int s) const {
    // Thirteenth DAW test, item 165: what the sound of the step forbids, so that an empty cell is crossed too
    // (GEN on a DMA note: ENV crossed below it). The rows of the drums are hidden there.
    if (drum()) return {};
    const StepSound k = stepSound(s);
    const bool dma = k.gen == int(Generator::Dma), sb = k.gen == int(Generator::SyncBuzzer),
               perc = k.gen == int(Generator::Chipdrum) || k.gen == int(Generator::Digidrum);
    static constexpr const char* kDma = "A DMA note plays its sample: no square, no noise, no envelope";
    static constexpr const char* kPerc = "A drum hit plays its own sound: no source, no envelope";
    const bool through = k.held || k.slideTarget;  // no new attack on this step
    switch (row) {
    case SeqLane::Mix:  // applyMix leaves them alone
        if (sb) return "Sync Buzzer plays the hardware envelope alone: no square, no noise, no fixed volume";
        if (dma) return kDma;
        return perc ? kPerc : "";
    case SeqLane::Fx:
        if (m_.dmaTrack(cur())) return "In 3 ch mode, the DMA tracks play the DMA sound";
        return through && (dma || perc) ? "A held DMA or drum note keeps its sound: GEN acts on the notes that start"
                                        : "";
    case SeqLane::Env:  // DMA and the drums have no envelope; a SID Voice plays it on its steps at 15
        if (dma) return kDma;
        return perc ? kPerc : "";
    case SeqLane::Smp:  // the offset of the DMA attacks of the row
        if (!dma) return "Not a DMA note: there is no sample to start further in";
        return through ? "No note starts on this step" : "";
    case SeqLane::Ins:  // ties, slides and the note a slide reaches keep the instrument of the sounding note
        if (k.held) return "A held note keeps the instrument it started with";
        return k.slideTarget ? "A slide keeps the instrument of the note it starts from" : "";
    case SeqLane::Cnd: return k.held ? "No note starts on this step" : "";  // the roots that start only
    case SeqLane::Gat:  // offIn: a tied or sliding note goes on; heldStep: only on the last step of the hold
        if (k.slid) return "During a slide, only VOL acts";
        return k.continues ? "The note goes on after this step: only the GAT of its last step acts" : "";
    case SeqLane::Rtg: return k.slid ? "During a slide, only VOL acts" : "";
    default: return {};
    }
}

std::string SeqWindow::cantAct(SeqLane row, int s) const {
    // Twelfth DAW test, item 145: a value written where it cannot act. The rows that stay hidden where they cannot
    // act (drums) show it all the same once a value is written, but those of the switches. Thirteenth, item 165: first
    // what the sound of the step forbids, written or not.
    using ymengine::SeqCmd;
    if (std::string why = stepBlocks(row, s); !why.empty()) return why;
    const ymseq::Lane& l = lane();
    const size_t S = size_t(s);
    const auto onTrack = [&](SeqCmd k) { return l.cmdAt(k, s) != 0; };
    const bool starts = l.pat[S] >= 0 || std::any_of(l.vpat.begin(), l.vpat.end(), [S](const auto& v) {
                            return v[S] >= 0;
                        });
    const auto noNote = [&](bool written) {  // a value on a step where no note starts or sounds
        if (!written || starts) return "";
        const StepSound k = stepSound(s);
        return k.held ? "" : "No note on this step";
    };
    switch (row) {
    case SeqLane::Mix:  // Off: a SID Voice only
        if (l.mix[S] == ymengine::kSeqMixOff && stepSound(s).gen != int(Generator::Sid)) return kSrcOffWhy;
        return noNote(l.mix[S] != 0);
    case SeqLane::Fx: return noNote(l.fx[S] != 0);
    case SeqLane::Gat: return noNote(l.gat[S] != 0);
    case SeqLane::Rtg: return noNote(l.rtg[S] != 0);
    case SeqLane::Ins:
        if (l.ins[S] && drum()) {  // the pads of a Digidrum instrument, on a Digidrum track
            const int k = l.ins[S] - 1;
            const bool kit = !chipdrum() && k < plugin::kInstruments && st().instruments[size_t(k)].used &&
                             st().instruments[size_t(k)].patch.generator == Generator::Digidrum;
            if (!kit) return "On a Digidrum track, INS plays the pads of a Digidrum instrument";
        }
        return l.ins[S] && !starts ? "No note starts on this step" : "";
    case SeqLane::Cnd: return l.cnd[S] && l.pat[S] < 0 && !starts ? "No note starts on this step" : "";
    case SeqLane::Oct:  // drums: the tuning of the hit
        return drum() && l.oct[S] && !starts ? "No note starts on this step" : "";
    case SeqLane::Ton: return drum() && l.ton[S] && !starts ? "No note starts on this step" : "";
    // ARP, VIB and MOD show only where their switch acts (vibShown to arpShown); the LFO can be on without depth.
    case SeqLane::Lfo:
        return onTrack(SeqCmd::Lfo) && st().tracks[size_t(cur())].patch.lfo.depth <= 0
                   ? "The LFO of this track is off (Modulation window)"
                   : "";
    case SeqLane::Mod: {  // a pitch table that the bank does not hold
        const int k = int(ymengine::seqCmdParam(l.cmdAt(SeqCmd::Mod, s))) - 1;
        return onTrack(SeqCmd::Mod) && k >= 1 && m_.pitchTableLabel(k).empty()
                   ? "No such pitch table in the bank: the sound's own rows play"
                   : "";
    }
    case SeqLane::Env:
        if (!onTrack(SeqCmd::Shape) && !onTrack(SeqCmd::Retrig)) return {};
        return envPlays() ? "" : "The envelope does not play on this track (Source Env, Sync Buzzer, an Env entry of "
                                 "SRC or Sync Buzzer in GEN)";
    case SeqLane::Smp: return onTrack(SeqCmd::Offset) && !starts ? "No note starts on this step" : "";
    // FX and SND: 16 to 64 ch only, like TRACK FX and the send bus; an Insert acts on the effects that are on.
    case SeqLane::Insert:
        if (m_.mode3()) return "Track FX: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play";
        if (!onTrack(SeqCmd::Insert)) return "";
        {  // the effects the cell plays: its own, else those of its track
            const int slot = ymengine::seqCmdParam(l.cmdAt(SeqCmd::FxSet, s));
            const ymseq::Project& pr = proj();
            const ymengine::TrackFx& fx = slot > 0 && size_t(slot) <= pr.stepFx.size()
                                              ? pr.stepFx[size_t(slot - 1)]
                                              : st().tracks[size_t(cur())].patch.fx;
            return fx.fx.any() ? "" : "Insert: no effect on in this track's TRACK FX (Edit > Track FX)";
        }
    case SeqLane::Send: return m_.mode3() ? "Send: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play" : "";
    case SeqLane::Tun:
        return onTrack(SeqCmd::Fine) && drum() ? "A drum track keeps its tuning (OCT and TON rows)" : "";
    case SeqLane::Dly:
        return onTrack(SeqCmd::Delay) && !starts && !l.rtg[S] ? "No note starts on this step" : "";
    case SeqLane::Slc: {
        if (!l.slc[S] || drum()) return {};
        ymseq::Lane copy = l;
        const ymseq::LaneEditor ed(copy, context());
        const bool act =
            (l.pat[S] >= 0 && l.slide[S]) || (l.pat[S] < 0 && (l.slide[S] || l.tie[S]) && ed.slideRunsAt(s));
        return act ? "" : "No slide runs on this step (SLD row)";
    }
    case SeqLane::Tik:  // the ticks of a line act in Ticks timing only
        return onTrack(SeqCmd::Speed) && st().global.timing != ymengine::SeqTiming::Ticks
                   ? "BPM timing: a line lasts by the tempo"
                   : "";
    case SeqLane::Bpm: {
        if (!(patOver_ ? *patOver_ : proj().cur()).bpm[S]) return {};
        const ymengine::GlobalParams& g = st().global;
        if (g.timing == ymengine::SeqTiming::Ticks) return "Ticks timing: a line lasts its ticks per line";
        return g.seqClock == ymengine::SeqClock::Internal ? "" : "The sequencer follows an external clock";
    }
    default: return {};
    }
}
// Ticks timing: the speed; BPM timing: the step's length at the tempo, divided by the length of one replay tick
// (MainWindow::msPerTick, the replay rate of the machine).
int SeqWindow::lineTicks() const noexcept {
    const ymengine::GlobalParams& g = st().global;
    if (g.timing == ymengine::SeqTiming::Ticks) return std::max(1, int(g.speed));
    const double tempo = std::max(1.0, double(m_.pv(Global::FreeTempo)));
    const double lineMs = 60000.0 / (tempo * ymseq::kResolutions[size_t(resolution())].stepsPerBeat);
    return std::max(1, int(lineMs / m_.msPerTick()));
}
bool SeqWindow::cmdPreference() const { return m_.host_.preference("seqCmdRow", "1") == "1"; }
bool SeqWindow::foldRows() const { return m_.host_.prefOn("seqFoldRows", false); }
int SeqWindow::cellSize() const {
    const std::string v = m_.host_.preference("seqCell", "normal");
    return v == "huge" ? 2 : v == "large" ? 1 : 0;
}
void SeqWindow::setCellSize(int size) {
    // Cell size, preference shared by all projects; the view keeps its first step.
    m_.host_.setPreference("seqCell", size == 2 ? "huge" : size == 1 ? "large" : "normal");
    refresh();
}
void SeqWindow::setFoldRows(bool fold) {
    // Control rows folded or shown, preference shared by all projects; the view keeps its bottom note.
    // The edit cursor stays on its note: the rows are counted from the top.
    const int before = grid_.noteRows();
    m_.host_.setPreference("seqFoldRows", fold ? "1" : "0");
    refresh();
    if (!drum()) {
        ses().curRow = std::clamp(ses().curRow + grid_.noteRows() - before, 0, topRow());
        grid_.refresh();
    }
}
int SeqWindow::scale() const noexcept {
    // Chosen scale: the one whose mask is that of the state (the 25 scales have distinct masks).
    const uint16_t m = st().global.scaleMask;
    if (!m) return 0;
    for (int i = 1; i < ymseq::kScaleCount; ++i)
        if (ymseq::scaleMask(i) == m) return i;
    return 0;
}
int SeqWindow::scaleRoot() const noexcept { return std::clamp<int>(st().global.scaleRoot, 0, 11); }
// Index in ymseq::kSignatures of the state's time signature (sigNum/sigDen), the default one when none matches.
int SeqWindow::signature() const noexcept {
    for (int i = 0; i < ymseq::kSignatureCount; ++i)
        if (ymseq::kSignatures[size_t(i)].numerator == st().global.sigNum &&
            ymseq::kSignatures[size_t(i)].denominator == st().global.sigDen)
            return i;
    return ymseq::kDefaultSignature;
}
int SeqWindow::resolution() const noexcept {
    return std::clamp<int>(st().global.resolution, 0, ymseq::kResolutionCount - 1);
}
int SeqWindow::viewSemi() const noexcept { return drum() ? 0 : ses().viewAbsBase - (trackOct() + 1) * 12; }
int SeqWindow::beatSteps() const noexcept { return ymseq::beatSteps(signature(), resolution()); }
int SeqWindow::barSteps() const noexcept { return ymseq::barSteps(signature(), resolution()); }
int SeqWindow::figSteps() const noexcept { return ymseq::figureSteps(inputFigure(), resolution()); }
int SeqWindow::inputFigure() const noexcept {
    const int f = std::clamp(ses().figure, 0, ymseq::kFigureCount - 1);
    return ymseq::figureFits(f, resolution()) ? f : 0;
}
bool SeqWindow::latin() const { return m_.host_.prefOn("noteNames", false); }
std::string SeqWindow::noteName(int pc) const {
    return std::string(ymseq::noteName(pc, latin() ? ymseq::NoteNames::Latin : ymseq::NoteNames::English));
}
std::string SeqWindow::absName(int absNote) const {
    return ymseq::absNoteName(absNote, latin() ? ymseq::NoteNames::Latin : ymseq::NoteNames::English);
}

std::string SeqWindow::fxName(int track) const {
    return kFxNames[size_t(std::clamp(int(plugin::effectiveGenerator(m_.values_, track)), 0, int(kFxNames.size()) - 1))];
}

ymseq::EditContext SeqWindow::context() const { return contextOf(cur()); }

// The context the ymseq editors need for track t: its length, octave, kind (drum), voicing, the voice mode, the input
// note value, scale and chord.
ymseq::EditContext SeqWindow::contextOf(int t) const {
    ymseq::EditContext c;
    const int g = int(plugin::effectiveGenerator(m_.values_, t));
    c.length = proj().trackLength(t, resolution());
    c.trackOctave = proj().tracks[size_t(t)].octave;
    c.drum = g == int(Generator::Digidrum) || g == int(Generator::Chipdrum);
    c.mono = m_.iv(t, Track::Voicing) == 1;
    c.threeVoice = mode3();
    c.figure = inputFigure();
    c.resolution = resolution();
    c.chord = ses().chord;
    c.scale = scale();
    c.scaleRoot = scaleRoot();
    c.snap = ses().snap;
    c.digidrumSlot = st().tracks[size_t(t)].patch.digidrumSlot;
    return c;
}

// ------------------------------------------------------------------------------------------- writing

// The host applies fn to a copy of the state and publishes it to the audio thread; pullExtras reads it back and
// refreshes the windows.
void SeqWindow::edit(const std::function<void(plugin::NonParamState&)>& fn) {
    m_.host_.editExtras(fn);
    m_.pullExtras();
}

// ------------------------------------------------------------------------------------------- Ticks rate

void SeqWindow::resolutionMenu() {
    // Resolutions of the prototype (BPM rate), 1/64 after 1/32, 1/32T after 1/16T, then, under a rule,
    // the Ticks rate of STYM2149: a line lasts Speed replay ticks plus those of the groove; Speed and Groove
    // are set in either rate. The check mark counts the plain entries only, the rules left out (it fell one
    // entry too low after a rule).
    const ymengine::GlobalParams& g = st().global;
    const bool ticks = g.timing == ymengine::SeqTiming::Ticks;
    std::vector<MenuItem> items;
    int checked = -1;
    for (int k = 0; k < ymseq::kResolutionCount; ++k) {
        const int i = ymseq::kResolutionOrder[size_t(k)];
        if (k == ymseq::kResolutionSep) items.push_back(MenuItem::separatorItem());
        if (!ticks && i == resolution()) checked = k;
        MenuItem m;
        m.label = collapse(ymseq::kResolutions[size_t(i)].name);
        m.pick = [this, i] { setResolution(i); };
        items.push_back(std::move(m));
    }
    items.push_back(MenuItem::separatorItem());
    if (ticks) checked = ymseq::kResolutionCount;
    MenuItem t;
    t.label = "Ticks: Speed ticks per line";
    t.pick = [this] { edit([](plugin::NonParamState& s) { s.global.timing = ymengine::SeqTiming::Ticks; }); };
    items.push_back(std::move(t));
    MenuItem sp;
    sp.label = "Speed: " + std::to_string(g.speed) + " ticks...";
    sp.pick = [this] { askSpeed(); };
    items.push_back(std::move(sp));
    MenuItem gr;
    gr.label = "Groove: " + ymseq::grooveText(g.groove, g.grooveLength) + "...";
    gr.pick = [this] { askGroove(); };
    items.push_back(std::move(gr));
    // Polymetry 2 (Indus, 16/11/2026 08:16-08:18): the steps of the focused track at a division of their own,
    // or at the Song's; its lane is then read in its own steps.
    {
        const int ft = cur(), div = proj().tracks[size_t(ft)].division;
        MenuItem steps;
        steps.label = "Track " + std::to_string(ft + 1) + " steps: " +
                      (div < 0 ? std::string("Song") : collapse(ymseq::kResolutions[size_t(div)].label));
        steps.subMarks = true;
        MenuItem song;
        song.label = "Song's resolution";
        song.pick = [this, ft] { setTrackDivision(ft, -1); };
        steps.sub.push_back(std::move(song));
        steps.sub.push_back(MenuItem::separatorItem());
        steps.subCur = div < 0 ? 0 : -1;
        for (int k = 0; k < ymseq::kResolutionCount; ++k) {
            const int i = ymseq::kResolutionOrder[size_t(k)];
            if (k == ymseq::kResolutionSep) steps.sub.push_back(MenuItem::separatorItem());
            if (i == div) steps.subCur = gemui::nextPickIndex(steps.sub);
            MenuItem e;
            e.label = collapse(ymseq::kResolutions[size_t(i)].name);
            e.pick = [this, ft, i] { setTrackDivision(ft, i); };
            steps.sub.push_back(std::move(e));
        }
        items.push_back(std::move(steps));
        // Every track's length, division, phase and restart in one window.
        MenuItem poly;
        poly.label = "Polymetry...";
        poly.pick = [this] { m_.poly_.show(); };
        items.push_back(std::move(poly));
    }
    // Rows of the step commands (CMD, BPM, VIB, ENV, DLY and CUT since the eleventh DAW test), preference shared
    // by all projects.
    items.push_back(MenuItem::separatorItem());
    MenuItem cmd;
    cmd.label = "Step command rows";
    cmd.subMarks = true;
    cmd.subCur = cmdPreference() ? 0 : 1;
    for (int i = 0; i < 2; ++i) {
        MenuItem e;
        e.label = i ? "Off" : "On";
        e.pick = [this, i] {
            m_.host_.setPreference("seqCmdRow", i ? "0" : "1");
            refresh();
        };
        cmd.sub.push_back(std::move(e));
    }
    items.push_back(std::move(cmd));
    // Control rows above VOL shown or folded into the CTL row, for more note rows; also the "-" of the grid.
    MenuItem fold;
    fold.label = "Control rows";
    fold.subMarks = true;
    fold.subCur = foldRows() ? 1 : 0;
    for (int i = 0; i < 2; ++i) {
        MenuItem e;
        e.label = i ? "Folded" : "Shown";
        e.pick = [this, i] { setFoldRows(i == 1); };
        fold.sub.push_back(std::move(e));
    }
    items.push_back(std::move(fold));
    // Zoom (Indus, 12/11/2026 19:54): 64, 128 or 256 steps in the grid's width, to see a long pattern whole.
    MenuItem zoom;
    zoom.label = "Zoom";
    zoom.subMarks = true;
    zoom.subCur = ses().seqZoom == 4 ? 2 : ses().seqZoom == 2 ? 1 : 0;
    static const char* const kZoomLabels[] = {"64 steps", "128 steps", "256 steps"};
    for (int z : {1, 2, 4}) {
        MenuItem e;
        e.label = kZoomLabels[z == 4 ? 2 : z - 1];
        e.pick = [this, z] { setZoom(z); };
        zoom.sub.push_back(std::move(e));
    }
    items.push_back(std::move(zoom));
    // Cell size (Indus, 14/11/2026 09:33): the width of the cells; the window's width gives the steps shown.
    MenuItem cell;
    cell.label = "Cell size";
    cell.subMarks = true;
    cell.subCur = cellSize();
    for (int i = 0; i < 3; ++i) {
        MenuItem e;
        e.label = i == 2 ? "Huge" : i == 1 ? "Large" : "Normal";
        e.pick = [this, i] { setCellSize(i); };
        cell.sub.push_back(std::move(e));
    }
    items.push_back(std::move(cell));
    popup(reso_, std::move(items), checked);
}

// Zoom of the grid, x1, x1/2 or x1/4 (session); the view kept within its new range.
void SeqWindow::setZoom(int z) {
    ses().seqZoom = z == 2 || z == 4 ? z : 1;
    ses().viewStart = std::clamp(ses().viewStart, viewRange().first, viewRange().second);
    refresh();
}

// The steps of track t at a division of their own, -1 at the Song's resolution: the lane keeps its steps, read
// in the new division.
void SeqWindow::setTrackDivision(int t, int div) {
    if (t < 0 || t >= ymseq::kTracks || proj().tracks[size_t(t)].division == div) return;
    // A Grid step with the divisions, as the Polymetry window pushes (review 22/11/2026, R13).
    UndoEntry e;
    e.kind = UndoEntry::Kind::Grid;
    e.polymetry = true;
    ses().undo.push(m_.undoEntryLike(e));
    edit([t, div](plugin::NonParamState& s) {
        s.seq.tracks[size_t(t)].division = div;
        s.tracks[size_t(t)].seq.division = div;
    });
}

// Another grid with notes in the patterns (Indus, 26/10/2026): Fit moves and resizes them so that they keep
// their time (every pattern, the tracks' own lengths and the rests of the Song; one undo step); Keep leaves them on
// their steps, which then last the new resolution's time, as before; Cancel, the default, changes nothing.
void SeqWindow::setResolution(int i) {
    auto apply = [this, i](bool fit) {
        // Steps per quarter note doubled: whole numbers for every resolution (1.5 for 1/4T).
        int num = int(std::lround(2 * ymseq::kResolutions[size_t(i)].stepsPerBeat));
        int den = int(std::lround(2 * ymseq::kResolutions[size_t(resolution())].stepsPerBeat));
        const int g = std::gcd(num, den);
        num /= g;
        den /= g;
        if (fit) {
            UndoEntry e;
            e.kind = UndoEntry::Kind::Grid;
            ses().undo.push(m_.undoEntryLike(e));
        }
        edit([i, fit, num, den](plugin::NonParamState& s) {
            if (fit) s.seq.fitResolution(num, den);
            s.global.resolution = uint8_t(i);
            s.global.timing = ymengine::SeqTiming::Bpm;
        });
    };
    if (i == resolution() || !proj().hasNotes()) {
        apply(false);
        return;
    }
    const std::string to(ymseq::kResolutions[size_t(i)].label);
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"The patterns hold notes. Fit them to " + to + "?"},
                  {"Fit: each note keeps its time, on the steps of " + to + ".", 12},
                  {"Keep: each note keeps its step, which lasts " + to + ".", 12}};
    spec.buttons = {"Cancel", "Keep", "Fit"};
    spec.defaultButton = spec.escapeButton = spec.focusButton = 0;  // the safest choice
    gemui::Alert::open(desk(), std::move(spec), [apply](int button, const std::string&) {
        if (button > 0) apply(button == 2);
    });
}

// A GEM alert with a text field; ok runs only on its OK button.
void SeqWindow::prompt(const std::string& message, const std::string& text, int chars,
                       std::function<void(const std::string&)> ok) {
    gemui::Alert::Spec spec;
    spec.lines = {{message}};
    spec.promptButtons();
    spec.inputText = text;
    spec.inputChars = chars;
    gemui::Alert::open(m_.desk_, std::move(spec), [ok = std::move(ok)](int button, const std::string& s) {
        if (button == gemui::Alert::kPromptOk) ok(s);
    });
}

// Ticks timing boxes: Speed (ticks per line) and Groove (up to 16 tick counts added to the lines in turn); an
// unreadable entry changes nothing.
void SeqWindow::askSpeed() {
    prompt("Speed: ticks per line (1-" + std::to_string(ymengine::kSpeedMax) + ")", std::to_string(st().global.speed),
           2, [this](const std::string& s) {
               const auto v = ymseq::parseSpeed(s);
               if (!v) return;
               edit([v](plugin::NonParamState& st) { st.global.speed = uint8_t(*v); });
           });
}

SeqWindow::TempoShown SeqWindow::tempoShown() const {
    const ymengine::GlobalParams& g = st().global;
    const ymengine::SeqClock clock = m_.seqClock();
    const bool midi = clock == ymengine::SeqClock::Midi, host = clock == ymengine::SeqClock::Host;
    if (midi && externalBpm_ > 0) return {externalBpm_, true, "ext "};
    if (host && externalBpm_ > 0) return {externalBpm_, true, "host "};
    if (g.timing == ymengine::SeqTiming::Ticks && !midi && !host)
        // Without "ticks " before it since the BPM controls set it (Indus, 05/12/2026 06:17).
        return {ymseq::ticksBpm(1000 / m_.msPerTick(), g.speed, resolution()), false, ""};
    return {double(m_.pv(Global::FreeTempo)), midi || host, ""};
}

bool SeqWindow::ticksRun() const {
    const ymengine::SeqClock clock = m_.seqClock();
    return st().global.timing == ymengine::SeqTiming::Ticks && clock != ymengine::SeqClock::Midi &&
           clock != ymengine::SeqClock::Host;
}

double SeqWindow::tempoArrow(double bpm, int dir) const {
    const double lo = bpm_.min(), hi = bpm_.max();
    if (!ticksRun()) return std::clamp(dir > 0 ? std::floor(bpm + 1e-6) + 1 : std::ceil(bpm - 1e-6) - 1, lo, hi);
    // The first tempo past this one that the ticks play, by hundredths of a BPM (other ticks may play the same tempo:
    // speed 5 on 5 frames of 6 is 125 BPM as speed 6).
    const ymengine::GlobalParams& g = st().global;
    const double vblHz = 1000 / m_.msPerTick() / g.framesRatio();
    for (double b = bpm + dir * 0.01; b >= lo - 1e-9 && b <= hi + 1e-9; b += dir * 0.01) {
        const ymseq::TicksTempo t = ymseq::ticksForBpm(vblHz, b, resolution());
        if (dir * (t.bpm - bpm) > 0.005) return std::clamp(t.bpm, lo, hi);
    }
    return bpm;
}

void SeqWindow::setTempo(double bpm) {
    if (!ticksRun()) {
        m_.set(Global::FreeTempo, float(bpm));
        return;
    }
    // Ticks timing: the speed, then the frames played, n of m; nothing when they are those of now.
    const ymengine::GlobalParams& g = st().global;
    const double vblHz = 1000 / m_.msPerTick() / g.framesRatio();  // (a tick lasts a VBL frame ÷ the frames played)
    const ymseq::TicksTempo t = ymseq::ticksForBpm(vblHz, bpm, resolution());
    const bool on = g.framesOn();
    if (t.speed == int(g.speed) && (t.of ? on && t.played == int(g.framesPlayed) && t.of == int(g.framesOf) : !on)) return;
    edit([t](plugin::NonParamState& s) {
        s.global.speed = uint8_t(t.speed);
        s.global.framesPlayed = uint8_t(t.played);
        s.global.framesOf = uint8_t(t.of);
        s.global.framesPhase = uint8_t(t.of ? t.of - 1 : 0);
    });
}

void SeqWindow::askGroove() {
    const ymengine::GlobalParams& g = st().global;
    prompt("Groove: ticks added to each line, up to 16 values (0-15)", ymseq::grooveText(g.groove, g.grooveLength),
           47, [this](const std::string& s) {
               const auto v = ymseq::parseGroove(s);
               if (!v) return;
               edit([&v](plugin::NonParamState& st) {
                   st.global.groove = v->values;
                   st.global.grooveLength = uint8_t(v->length);
               });
           });
}

void SeqWindow::askCmd(int s) {
    // Box of the commands of the step (tenth DAW test, items 121, 122 and 130). An absent command
    // shows a value to start from: sync mark 1; volume slide down a quarter step per tick, buzzer and noise slides up
    // one unit; Digidrum channel C; STE bass and treble 0 dB. OK writes the kinds of the box only (eleventh DAW test: the VIB, BPM, ENV, DLY and CUT rows have the
    // others, and TIK the ticks per line; Xyz and Pxy are retired).
    using ymengine::SeqCmd;
    const auto start = [this](SeqCmd k) {
        switch (k) {
        case SeqCmd::Sync:
        case SeqCmd::VolSlide: return 1;
        case SeqCmd::EnvSlide:
        case SeqCmd::NoiseSlide: return 0x10;
        case SeqCmd::DigiChannel: return 2;  // C, the Digidrum channel of a new project
        case SeqCmd::SteBass:
        case SeqCmd::SteTreble: return 6;  // 0 dB, flat
        case SeqCmd::LmcMaster: return ymengine::kLmcMasterMax;  // the TOS setting
        case SeqCmd::LmcLeft:
        case SeqCmd::LmcRight: return ymengine::kLmcSideMax;
        case SeqCmd::LmcMix: return ymengine::kLmcMixYm;
        case SeqCmd::SidDepth: return ymengine::kSidDepthCmdCenter;  // +0
        case SeqCmd::TimerBDetune: return ymengine::kTimerBCmdCenter;  // +0 cents
        case SeqCmd::Strum: return ymengine::kStrumCmdCenter + 2;  // Up, 2 ticks apart
        // The other step volume than the track's.
        case SeqCmd::VolMode: return m_.velocitySubtracts(cur()) ? ymengine::kVolModeScaled : ymengine::kVolModeSubtracted;
        default: return 0;
        }
    };
    CmdBox::Spec spec;
    spec.step = s;
    for (int i = 1; i <= ymengine::kSeqCmdKinds; ++i) {
        const auto k = SeqCmd(i);
        const uint16_t c = lane().cmdAt(k, s);
        spec.entries[size_t(i - 1)] = {c != 0, c ? int(ymengine::seqCmdParam(c)) : start(k)};
    }
    // The slides that cannot act from this step are left out, but those written there, to be switched off. The
    // Volume Slide is only that of an older project: the Slide of the VOL row replaces it.
    for (size_t i = 0; i < CmdBox::kOrder.size(); ++i) {
        const SeqCmd k = CmdBox::kOrder[i];
        if (k == SeqCmd::VolSlide) spec.shown[i] = lane().cmdAt(k, s) != 0;
        else if (k == SeqCmd::EnvSlide || k == SeqCmd::NoiseSlide)
            spec.shown[i] = lane().cmdAt(k, s) != 0 || slideActs(k, s);
        else if (k == SeqCmd::DigiChannel)  // the 3-channel modes, or written there, to be switched off
            spec.shown[i] = lane().cmdAt(k, s) != 0 || mode3();
        else if (k == SeqCmd::VolMode) {  // the YM voices of the 3-channel modes, or written there
            const Generator g = plugin::effectiveGenerator(m_.values(), cur());
            spec.shown[i] = lane().cmdAt(k, s) != 0 || (mode3() && !m_.dmaTrack(cur()) && g != Generator::Digidrum &&
                                                         g != Generator::Chipdrum);
        }
    }
    // 16 to 64 channels: the Buzzer and Noise slides take a curve, Kxx and Qxx; the 3-channel modes leave them
    // as they are (straight slides of the replay).
    spec.curves = !mode3();
    for (size_t i = 0; i < CmdBox::kOrder.size(); ++i)  // what the target format cannot export
        spec.off[i] = plugin::targetWhyCommand(m_.target(), CmdBox::kOrder[i]);
    spec.ok = [this, s, at = stepTarget(), curves = spec.curves](const CmdBox::Entries& entries) {
        if (!stillOn(at)) return;  // the box was for that step of another track or pattern
        editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
            const auto write = [&](SeqCmd k) {
                const CmdBox::Entry& e = entries[size_t(int(k) - 1)];
                if (e.on)
                    l.setCmd(s, ymengine::seqCmd(k, uint8_t(e.value)));
                else
                    l.clearCmd(k, s);
            };
            for (const SeqCmd k : CmdBox::kOrder) write(k);
            if (curves)
                for (const SeqCmd k : {SeqCmd::EnvCurve, SeqCmd::NoiseCurve}) write(k);
            return true;
        });
    };
    CmdBox::open(m_.desk_, std::move(spec));
}

// Every change of the track's notes and rows goes through here. The edit works on the current pattern of a copy of the
// state (Pattern::edit copies a shared track before writing, compact() drops a track left empty) and is published
// through the host. Undo: when a grid gesture has armed a step (armUndo), the pattern is recorded before the edit and
// pushed only if the edit changed it; the arm then ends, so the rest of the gesture adds nothing. An arm that no change
// used stays until the next one; the callers that are not grid gestures push their own step first (pushUndo), and
// UndoHistory then drops the armed copy as identical.
bool SeqWindow::editLane(const std::function<bool(ymseq::LaneEditor&, ymseq::Lane&)>& fn) {
    const int t = cur();
    const ymseq::EditContext ctx = context();
    std::optional<UndoEntry> armed;
    if (undoArmed_) armed = patternEntry(proj().current);
    bool result = false;
    edit([&](plugin::NonParamState& s) {
        ymseq::Pattern& p = s.seq.cur();
        ymseq::Lane& l = p.edit(t);
        ymseq::LaneEditor ed(l, ctx);
        result = fn(ed, l);
        p.compact();
    });
    if (armed && !(*armed == patternEntry(proj().current))) {  // first change of the gesture
        ses().undo.push(std::move(*armed));
        undoArmed_ = false;
    }
    return result;
}

void SeqWindow::armChan() {
    // First note: the track must sound.
    if (m_.iv(Track::On)) return;
    m_.set(Track::On, 1);
}

void SeqWindow::previewNote(int note) {
    // Short preview of the written note (previewNote): drums through the sequencer's channel, otherwise a note of 240
    // ms at most, the previous one cut. Audition off: silent.
    if (note < 0 || !audition()) return;
    playPitch(note);
}

// Drums: the sequencer's Preview command (the hit plays through the track's own channel); melodic: MainWindow's
// screen-note preview.
void SeqWindow::playPitch(int note, int velocity) {
    if (note < 0) return;
    velocity = std::clamp(velocity, 1, 127);
    if (drum()) {
        m_.host_.seqCommand(Host::SeqCommand::Preview, cur(), (trackOct() + 1) * 12 + note, velocity);
        return;
    }
    m_.previewNote(note, velocity == 127 ? 110 : velocity);
}
bool SeqWindow::euclidListenKey() {
    // Only while the box is open: closed, it is only hidden, and Space is the sequencer's again.
    if (!euclidListen_ || !euclidWin_ || !euclidWin_->isOpen()) return false;
    euclidListen_();
    return true;
}
// The pattern's tempo at step s: its BPM row's last Txx up to s, or, looping, the last of the pattern; without
// one, the external clock's or the free tempo.
double SeqWindow::euclidBpm(int s) const {
    const ymseq::Pattern& p = proj().cur();
    const int n = std::clamp(p.steps, 1, ymseq::kSteps);
    for (int k = std::clamp(s, 0, n - 1); k >= 0; --k)
        if (p.bpm[size_t(k)]) return p.bpm[size_t(k)];
    for (int k = n - 1; k > s; --k)
        if (p.bpm[size_t(k)]) return p.bpm[size_t(k)];
    if (m_.seqClock() != ymengine::SeqClock::Internal && externalBpm_ > 0) return externalBpm_;
    return double(m_.pv(plugin::Global::FreeTempo));
}

double SeqWindow::euclidStepMs(int s) const {
    const ymengine::GlobalParams& g = st().global;
    const ymengine::SeqClock clock = m_.seqClock();
    const bool external = clock == ymengine::SeqClock::Midi || clock == ymengine::SeqClock::Host;
    if (g.timing == ymengine::SeqTiming::Ticks && !external) {
        const int len = std::clamp(int(g.grooveLength), 1, ymengine::kGrooveSteps);
        const int ticks = std::max(1, int(g.speed) + int(g.groove[size_t(std::max(0, s) % len)]));
        return std::max(30.0, ticks * m_.msPerTick());
    }
    const double bpm = std::max(20.0, euclidBpm(s));
    const double spb = ymseq::kResolutions[size_t(resolution())].stepsPerBeat;
    const double step = 60000.0 / (bpm * spb);
    // The swing (50 to 75 %): a pair of steps keeps its length, the first one longer (not with an external clock).
    const double sw = external ? 50.0 : std::clamp(g.swing, 50.0, 75.0);
    return std::max(30.0, 2.0 * step * ((s & 1) ? 1.0 - sw / 100.0 : sw / 100.0));
}

// The root note at step s, previewed at its octave (drum: its row).
void SeqWindow::previewStep(int s) {
    const ymseq::Lane& l = lane();
    if (s < 0 || s >= ymseq::kSteps || l.pat[size_t(s)] < 0) return;
    previewNote(drum() ? l.pat[size_t(s)] : (ymseq::octaveOf(l.oct[size_t(s)], trackOct()) + 1) * 12 + l.pat[size_t(s)]);
}

// curEntryLike of a pattern. A slot never created is recorded as an empty pattern of the current length: undoing a
// first edit gives back an empty pattern (applyUndo marks it as created).
UndoEntry SeqWindow::patternEntry(int idx) const {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Pattern;
    e.index = idx;
    e.existed = proj().used.test(size_t(idx));
    if (e.existed)
        e.pattern = proj().patterns[size_t(idx)];
    else
        e.pattern.steps = steps();  // emptyPattern
    for (int t = 0; t < ymseq::kTracks; ++t)
        if (proj().session.noCurves.contains(ymseq::Project::SessionState::cellKey(t, idx))) e.noCurves.set(size_t(t));
    for (int t = 0; t < ymseq::kTracks; ++t)  // the names of its clips
        if (const auto it = proj().session.names.find(ymseq::Project::SessionState::cellKey(t, idx));
            it != proj().session.names.end())
            e.names[t] = it->second;
    return e;
}

// ------------------------------------------------------------------------------------------- effects of a step

namespace {
// Slots of the effects of the cells that the cells of a pattern point to.
void markSlots(const ymseq::Pattern& p, bool master, std::bitset<256>& used) {
    using ymengine::SeqCmd;
    for (const auto& lp : p.lanes) {
        if (!lp) continue;
        for (int s = 0; s < ymseq::kSteps; ++s)
            if (const uint16_t c = lp->cmdAt(master ? SeqCmd::MasterSet : SeqCmd::FxSet, s))
                used.set(size_t(ymengine::seqCmdParam(c)));
    }
}
}  // namespace

// A slot for new effects of a cell: the next one, or, all 255 taken, one that no cell points to, in the project, the
// undo steps or the clipboards (0: none).
static int freeStepSlot(const ymseq::Project& pr, const EditorSession& ses, bool master) {
    const size_t n = master ? pr.stepMaster.size() : pr.stepFx.size();
    if (n < size_t(ymengine::kStepFxSlots)) return int(n) + 1;
    std::bitset<256> used;
    for (const ymseq::Pattern& p : pr.patterns) markSlots(p, master, used);
    ses.undo.forEach([&](const UndoEntry& e) {
        markSlots(e.pattern, master, used);
        for (const ymseq::Pattern& p : e.patterns) markSlots(p, master, used);
        // The patterns a Cancel step keeps (review 22/11/2026, R14).
        if (e.cancel)
            for (const auto& ip : e.cancel->patterns) markSlots(ip.second, master, used);
    });
    if (ses.patClip) markSlots(*ses.patClip, master, used);
    const auto lane = [&](const ymseq::Lane& l) {
        for (int s = 0; s < ymseq::kSteps; ++s)
            if (const uint16_t c = l.cmdAt(master ? ymengine::SeqCmd::MasterSet : ymengine::SeqCmd::FxSet, s))
                used.set(size_t(ymengine::seqCmdParam(c)));
    };
    if (ses.blockClip) lane(ses.blockClip->data);
    if (ses.rowClip) lane(ses.rowClip->second);
    for (int k = 1; k <= ymengine::kStepFxSlots; ++k)
        if (!used[size_t(k)]) return k;
    return 0;
}

// FX/SND cells: the effects a cell plays live in project slots (stepFx for TRACK FX, stepMaster for MASTER FX, 1-based,
// 255 at most) that the cell's FxSet/MasterSet command points to. A new slot copies what the cell played, so that a
// change never touches the other cells sharing the old one.
bool SeqWindow::editStepFx(int p, int t, int s, bool master, bool newSlot,
                           const std::function<void(ymengine::TrackFx&)>& fn) {
    using ymengine::SeqCmd;
    const ymseq::Project& pr = proj();
    if (p < 0 || p >= ymseq::kPatterns || t < 0 || t >= ymseq::kTracks || s < 0 || s >= ymseq::kSteps ||
        !pr.used[size_t(p)])
        return false;
    const SeqCmd setK = master ? SeqCmd::MasterSet : SeqCmd::FxSet;
    const ymseq::Lane& l = pr.patterns[size_t(p)].lane(t);
    if (!l.cmdAt(master ? SeqCmd::Send : SeqCmd::Insert, s)) return false;
    const int have = ymengine::seqCmdParam(l.cmdAt(setK, s));
    const size_t size = master ? pr.stepMaster.size() : pr.stepFx.size();
    const bool valid = have > 0 && size_t(have) <= size;
    int slot = valid ? have : 0;
    if (newSlot || !valid) {
        slot = freeStepSlot(pr, ses(), master);
        if (!slot) {
            m_.showMessage("No room left for the effects of a step: 255 at most. Clear some FX or SND cells.");
            return false;
        }
        // A copy of what the cell plays: its effects, or those of its track (of MASTER FX).
        ymengine::TrackFx base = m_.extras_.tracks[size_t(t)].patch.fx;
        if (master) base.fx = valid ? pr.stepMaster[size_t(have - 1)] : plugin::toGlobal(m_.values_, {}).fx;
        else if (valid) base = pr.stepFx[size_t(have - 1)];
        pushUndoFor(p);
        edit([&](plugin::NonParamState& st) {
            ymseq::Project& q = st.seq;
            if (master) {
                if (q.stepMaster.size() < size_t(slot)) q.stepMaster.resize(size_t(slot));
                q.stepMaster[size_t(slot - 1)] = base.fx;
            } else {
                if (q.stepFx.size() < size_t(slot)) q.stepFx.resize(size_t(slot));
                q.stepFx[size_t(slot - 1)] = base;
            }
            q.patterns[size_t(p)].edit(t).setCmd(s, ymengine::seqCmd(setK, slot));
        });
    }
    edit([&](plugin::NonParamState& st) {
        ymseq::Project& q = st.seq;
        if (master) {
            ymengine::TrackFx x;
            x.fx = q.stepMaster[size_t(slot - 1)];
            fn(x);
            q.stepMaster[size_t(slot - 1)] = x.fx;
        } else {
            fn(q.stepFx[size_t(slot - 1)]);
        }
    });
    return true;
}

bool SeqWindow::setStepSend(int p, int t, int s, int v, bool undo) {
    using ymengine::SeqCmd;
    const ymseq::Project& pr = proj();
    if (p < 0 || p >= ymseq::kPatterns || t < 0 || t >= ymseq::kTracks || s < 0 || s >= ymseq::kSteps ||
        !pr.used[size_t(p)] || !pr.patterns[size_t(p)].lane(t).cmdAt(SeqCmd::Send, s))
        return false;
    if (undo) pushUndoFor(p);
    edit([&](plugin::NonParamState& st) {
        st.seq.patterns[size_t(p)].edit(t).setCmd(s, ymengine::seqCmd(SeqCmd::Send, std::clamp(v, 0, ymengine::kMixCmdMax)));
    });
    return true;
}

// Undo model: a pattern step holds the whole pattern as it was (patternEntry); the history lives in the EditorSession,
// shared by every window, and survives closing the editor.
void SeqWindow::pushUndoFor(int idx) { ses().undo.push(patternEntry(idx)); }
void SeqWindow::pushUndo() { pushUndoFor(proj().current); }

int SeqWindow::dropStep(gemui::Point p) const {
    const SeqGrid::Hit h = grid_.hitAt(p);
    if (h.col < 0 || !(h.cell() || h.kind == SeqGrid::Hit::Kind::Step)) return -1;
    const int s = absCol(h.col);
    return s < proj().cur().steps ? s : -1;
}

// Each kind of step is compared with the current state of what it describes: patterns and Song here, the rest by
// MainWindow.
UndoEntry SeqWindow::entryLike(const UndoEntry& e) const {
    switch (e.kind) {
    case UndoEntry::Kind::Pattern: return patternEntry(e.index);
    case UndoEntry::Kind::Song: {
        UndoEntry s;
        s.kind = UndoEntry::Kind::Song;
        s.songs = proj().allSongs();
        s.current = proj().songIndex;
        return s;
    }
    case UndoEntry::Kind::Track:
    case UndoEntry::Kind::Mix:
    case UndoEntry::Kind::Kit:
    case UndoEntry::Kind::Dma:
    case UndoEntry::Kind::Digi:
    case UndoEntry::Kind::Import:
    case UndoEntry::Kind::Grid:
    case UndoEntry::Kind::Instr: return m_.undoEntryLike(e);
    }
    return e;
}

// Song steps go to the Song window, the other kinds (track sound, mixer, kit...) to MainWindow; a pattern step is
// written back here.
void SeqWindow::applyUndo(const UndoEntry& e) {
    if (e.kind == UndoEntry::Kind::Song) {
        m_.song_.applyUndo(e);
        return;
    }
    if (e.kind != UndoEntry::Kind::Pattern) {
        m_.applyUndoEntry(e);
        return;
    }
    // applyUndoEntry: the pattern comes back; another pattern becomes current. While playing, the switch goes through
    // the player and happens at the end of the loop (the prototype switched at once).
    const int idx = e.index;
    const ymseq::Pattern p = e.pattern;
    // During the Song's playback the pattern played stays as it is: Select would queue this one, which the Song would
    // then play instead of its next entry (as ArrangeWindow::selectItem, 68).
    const bool other = idx != proj().current && !(playing_ && st().global.songMode), play = playing_;
    bool changed = false;
    // A pattern that did not exist before the step goes again, its name with it (Indus, 23/12/2026 04:15:
    // « Quand on duplique un pattern et qu'on fait undo [...] le nom du nouveau pattern reste »); the current one, if it
    // was that one, the nearest pattern before it (after it when none).
    int back = -1;
    edit([&](plugin::NonParamState& s) {
        s.seq.patterns[size_t(idx)] = p;
        s.seq.used.set(size_t(idx), e.existed);
        if (!e.existed && (s.seq.current == idx || s.seq.pending == idx)) {
            for (int k = idx - 1; k >= 0 && back < 0; --k)
                if (s.seq.used.test(size_t(k))) back = k;
            for (int k = idx + 1; k < ymseq::kPatterns && back < 0; ++k)
                if (s.seq.used.test(size_t(k))) back = k;
            if (back >= 0) {
                if (s.seq.pending == idx) s.seq.pending = -1;
                s.seq.viewBank = back / ymseq::kBankSize;
                changed = s.seq.select(back, play);
            }
        }
        for (int t = 0; t < ymseq::kTracks; ++t) {  // the cells' « Play the curves »
            const int key = ymseq::Project::SessionState::cellKey(t, idx);
            if (e.noCurves.test(size_t(t))) s.seq.session.noCurves.insert(key);
            else s.seq.session.noCurves.erase(key);
            if (const auto it = e.names.find(t); it != e.names.end()) s.seq.session.names[key] = it->second;
            else s.seq.session.names.erase(key);
        }
        if (other && e.existed) {
            s.seq.viewBank = idx / ymseq::kBankSize;
            changed = s.seq.select(idx, play);
        }
    });
    if (changed) m_.host_.seqCommand(Host::SeqCommand::Select, back >= 0 ? back : idx);
    refresh();
}

// Undo and Redo of the whole editor (one history for patterns, Song, tracks, mixer, kit, DMA, Digidrums, imports).
void SeqWindow::undo() {
    if (auto e = ses().undo.undo([this](const UndoEntry& x) { return entryLike(x); })) applyUndo(*e);
}

void SeqWindow::redo() {
    if (auto e = ses().undo.redo([this](const UndoEntry& x) { return entryLike(x); })) applyUndo(*e);
}

// ------------------------------------------------------------------------------------------- layout

void SeqWindow::show() {
    // openSeqWin: the window comes to the front; the transposition is measured once shown.
    open();
    refresh();
    m_.syncWindowButtons();
}

void SeqWindow::layout() {
    if (!relayout_) overCrowded_ = keysCrowded_ = false;
    // Laid out again from the start (rows given back, the overview or the keys hidden, the window moved): the
    // crowded parts kept.
    const auto again = [this] {
        const bool was = relayout_;
        relayout_ = true;
        layout();
        relayout_ = was;
    };
    // The width asked, within the desktop; the window moved left first.
    const gemui::Desktop& desk = m_.desktop();
    // The order column: the window wider by it, the grid's columns kept.
    const int ow = orderRoom();
    grid_.setOrderWidth(ow);
    const int W = std::max(int(kW), std::min(userW_, desk.width() - ow)) + ow;
    const double ox = std::max(0, std::min(bounds().x, desk.width() - W)), oy = bounds().y;
    // .mixbody content (border 2, margin 4, margin 8), beside the bar on the right edge.
    const double x = ox + 14, w = W - 28 - kEdgeBar;
    // The grid and the overview as wide as the rows above them, the right margin as the left one (Indus, 20/11/2026
    // 01:59): the room left at the right before (kept for the transposition slider, on the right edge now)
    // goes to more columns.
    const double gridW = w;
    double y = oy + 46;                      // title bar, then top margin of the first row

    auto btn = [](Button& b, double ml = 0) {
        FlexItem it{&b, b.naturalWidth(), double(b.naturalHeight())};
        it.marginLeft = ml;
        return it;
    };
    auto lab = [](gemui::Label& l, double ml = 0) {
        FlexItem it{&l, l.naturalWidth(), double(l.px())};
        it.marginLeft = ml;
        return it;
    };
    auto spacer = [](double width = 0, bool autoMargin = false) {
        FlexItem it;
        it.width = width;
        it.autoMargin = autoMargin;
        return it;
    };

    // Row 1: .tools (35 × 29, gap 3, 10 px before the clipboard), then the buttons. Width of the group: 6 tools and 3
    // clipboard buttons, the 7 gaps inside the two groups, and the 10 px span with a gap on each side.
    const double toolsW = 9 * 35 + 7 * 3 + 2 * 3 + 10;
    // Follow as wide as the longest of its three modes, so the row does not move when the mode changes.
    follow_.setMinWidth(0);
    follow_.setMinWidth(std::max({follow_.widthFor("Centered"), follow_.widthFor("Paged"), follow_.widthFor("No follow")}));
    std::vector<FlexItem> r1 = {{nullptr, toolsW, 29}, spacer(14), lab(labStep_), btn(stepRec_), btn(clear_), spacer(0, true),
                                btn(euclid_), btn(rotL_, 14), btn(rotR_), btn(trDn_, 14), btn(trUp_),
                                btn(trOctDn_, 14), btn(trOctUp_), spacer(0, true), btn(follow_), btn(plen_),
                                btn(song_), lab(labKeys_, 14), btn(keysBtn_)};  // Keys in place of Tracker
    // Longer names (French, German) narrow the gaps rather than wrap Keys onto a line of its own, as row 4;
    // still short, the 14 px margins between the groups shrink to 4 px.
    auto need1 = [&r1] {
        double n = 0;
        for (const FlexItem& it : r1) n += it.width + (it.autoMargin ? 0 : it.marginLeft);
        return n;
    };
    if (need1() + 2.0 * double(r1.size() - 1) > w) {
        for (FlexItem& it : r1) {
            if (it.marginLeft == 14) it.marginLeft = 4;
            else if (!it.w && it.width == 14) it.width = 4;  // the spacer before Step
        }
    }
    const double gap1 = std::clamp((w - need1()) / double(r1.size() - 1), 2.0, 8.0);
    y += flexRow(x, y, w, r1, gap1) + 6;
    {
        double tx = r1[0].box.x;
        const double ty = r1[0].box.y;
        for (size_t i = 0; i < tools_.size(); ++i, tx += 38) tools_[i].setBox({tx, ty, 35, 29});
        tx += 10 + 3;  // 10 px span (tools / actions), then the gap of .tools
        for (size_t i = 0; i < clips_.size(); ++i, tx += 38) clips_[i].setBox({tx, ty, 35, 29});
    }

    // Row 2: length.
    // Tracker at its right end: the Scale row has no room left with the longest names, row 1 in the longer
    // languages; the Steps slider gives the width.
    std::vector<FlexItem> r2 = {lab(labSteps_), {&steps_, 0, 16}, {&stepsv_, stepsv_.naturalWidth(), 16}};
    capture_.setVisible(!m_.host_.standalone());  // in a plugin
    if (capture_.visible()) r2.push_back(btn(capture_, 14));
    r2.push_back(btn(toTracker_, 14));
    // P5: the clip's buttons after it while in Session, the slider giving them its width.
    {
        const bool clip = sessionMode();
        for (gemui::Widget* cw : std::initializer_list<gemui::Widget*>{&labClip_, &clipLaunch_, &clipStop_, &clipRec_})
            cw->setVisible(clip);
        if (clip) {
            r2.push_back(lab(labClip_, 14));
            r2.push_back(btn(clipLaunch_));
            r2.push_back(btn(clipStop_));
            r2.push_back(btn(clipRec_));
        }
    }
    r2[1].grow = 1;
    y += flexRow(x, y, w, r2) + 6;

    // Row 3: tempo, gate, swing (value and "%" without a gap).
    const double gw = gatev_.naturalWidth() + gatePct_.naturalWidth();
    const double sw = swingv_.naturalWidth() + swingPct_.naturalWidth();
    // BPM keeps the width of the prototype's "Tempo": the row does not move.
    FlexItem bpmLab = lab(labBpm_);
    bpmLab.width = std::max(bpmLab.width, gemui::Font::width("Tempo", labBpm_.px()));
    // Tap in the transport row.
    std::vector<FlexItem> r3 = {bpmLab, {&bpm_, 0, 16}, {&bpmv_, bpmv_.naturalWidth(), 16},
                                lab(labGate_, 14),  {&gate_, 0, 16}, {nullptr, gw, 16},
                                lab(labSwing_), {&swing_, 0, 16}, {nullptr, sw, 16},
                                lab(labToolbar_, 14),
                                {&toolbarBtn_, toolbarBtn_.naturalWidth(), 16}};  // at the end, row kept 16 px
    r3[1].grow = r3[4].grow = r3[7].grow = 1;
    y += flexRow(x, y, w, r3) + 6;
    gatev_.setBox({r3[5].box.x, r3[5].box.y, gatev_.naturalWidth(), 16});
    gatePct_.setBox({r3[5].box.x + gatev_.naturalWidth(), r3[5].box.y, gatePct_.naturalWidth(), 16});
    swingv_.setBox({r3[8].box.x, r3[8].box.y, swingv_.naturalWidth(), 16});
    swingPct_.setBox({r3[8].box.x + swingv_.naturalWidth(), r3[8].box.y, swingPct_.naturalWidth(), 16});
    // All button of the global gate, after the Gate label: it takes its space from the Gate slider alone, the
    // Tempo and Swing sliders keep the prototype's.
    {
        const gemui::Box g = r3[4].box;
        const double bw = gateAll_.naturalWidth(), bh = std::min(16.0, double(gateAll_.naturalHeight()));  // the row's 16 px
        gateAll_.setBox({g.x, g.y + std::floor((g.h - bh) / 2), bw, bh});
        gate_.setBox({g.x + bw + 8, g.y, std::max(16.0, g.w - bw - 8), g.h});
    }

    // Row 4: scale, time signature, resolution, figure, chord, voices, ghosts, overview.
    const std::initializer_list<Button*> r4Buttons = {&scaleRoot_, &scaleSel_, &scaleSnap_, &sig_, &reso_,
                                                      &fig_,       &chord_,    &poly_,      &ghost_, &over_};
    for (Button* b : r4Buttons) b->setPadCut(0);
    std::vector<FlexItem> r4 = {lab(labScale_), btn(scaleRoot_), btn(scaleSel_), lab(labSnap_), btn(scaleSnap_),
                                spacer(0, true), lab(labSig_), btn(sig_), lab(labReso_, 14), btn(reso_),
                                lab(labNote_, 14), btn(fig_), lab(labChord_, 14), btn(chord_), lab(labPoly_, 14),
                                btn(poly_), spacer(0, true), lab(labGhost_, 14), btn(ghost_), lab(labOver_, 14), btn(over_)};
    // The longest names (a scale, a chord, Ticks with a groove) would push Overview onto a line of its own: the gaps
    // of the row narrow instead, no less than 2 px, the row kept on one line (Indus, 04/11/2026 01:18).
    double need = 0;
    for (const FlexItem& it : r4) need += it.width + (it.autoMargin ? 0 : it.marginLeft);
    // Still too long at 2 px apart (the 8×16 font at 16 px): the buttons' padding narrowed, down to 2 px.
    for (int cut = 1; cut <= 6 && need + 2.0 * double(r4.size() - 1) > w; ++cut) {
        for (Button* b : r4Buttons) b->setPadCut(cut);
        need = 0;
        for (FlexItem& it : r4) {
            if (auto* b = dynamic_cast<Button*>(it.w); b && it.width > 0) it.width = b->naturalWidth();
            need += it.width + (it.autoMargin ? 0 : it.marginLeft);
        }
    }
    const double gap4 = std::clamp((w - need) / double(r4.size() - 1), 2.0, 8.0);
    y += flexRow(x, y, w, r4, gap4) + 6;
    // The toolbar under it.
    toolbar_.setVisible(toolbarShown());
    if (toolbarShown()) y += toolbar_.place(x, y, w) + 6;

    // Grid and transposition (flex div, align-items:flex-start, gap 6; grid 8 px from the top).
    const int gridH = grid_.naturalHeight();
    grid_.setBox({x, y + 8, gridW, double(gridH)});
    order_.setVisible(ow > 0);
    if (ow > 0)
        order_.setBox({x + SeqGrid::kBorder, y + 8 + SeqGrid::kBorder, double(ow),
                       double(gridH - 2 * SeqGrid::kBorder)});
    fitTrSlider();
    // The scroll bar beside the whole grid, from the step numbers down to the last control row (ninth DAW test,
    // item 108, over the note rows before); the prototype's slider stood 8 px above the note rows, beside the
    // grid.
    // On the window's right edge, from under the title bar (Indus, 14/11/2026 10:06, GEM's way); placed with
    // the size box once the window has its height.
    trProto_ = {x + gridW + 6 + 2, y + trTop_, 16, double(trHeight_)};
    // The prototype's slider beside the note rows counts only where they are shown: on a drum track the measurement
    // kept from a melodic one would leave an empty zone under a short grid (rows folded; Indus, 12/11/2026).
    y += grid_.noteSpan() ? std::max(8.0 + gridH, double(trTop_ + trHeight_)) : 8.0 + gridH;

    // Scrolling of a pattern longer than the grid: the bar on the window's bottom edge, greyed out when the
    // pattern fits.
    scroll_.setEnabled(steps() > grid_.cols());

    // Rule (margin 8px -8px) and transport.
    sep_.setBox({x - 8, y + 8, w + 16, 2});
    y += 8 + 2 + 8;
    const bool nav = st().global.songMode && !proj().song.empty();
    double trackW = 0;
    for (int i = 0; i < ymseq::kTracks; ++i) trackW = std::max(trackW, trackSel_.widthFor(m_.trackName(i)));
    const double th = placeTransportRow(transportRow(), x, y, w, nav, trackW, m_.trackName(cur()));
    y += th;

    // Overview (#overRow, margin-top 6). No legend under it or under the grid (the overview kept its line alone
    // from the twelfth DAW test, item 151).
    const bool overShown = ses().overview && !overCrowded_;
    overMap_.setVisible(overShown);
    if (overShown) {
        overMap_.setBox({x, y + 6, gridW, double(SeqOverview::kCanvasH + 4)});  // the grid's width
        y += 6 + SeqOverview::kCanvasH + 4;
    }
    // The keyboard or the pads under it all.
    if (const int kh = keys_.place(int(x), int(y + 8), int(w), keysShown() && !keysCrowded_, W - int(kW))) {
        keys_.sync();
        y += 8 + kh;
    }

    // Bottom of the window: margin of .mixbody (8), margin and border of .gwin (4 + 2). The height added by the size
    // box that the note rows do not take (a drum track, the rest of a row) stays under the content.
    const double content = y + 8 + 4 + 2 + kEdgeBar - oy;  // the bottom bar's row
    const double natural = content - grid_.extraUsed();
    // The note rows added by a taller window given back while what is shown under them (the overview, the
    // keyboard) would push the window past the bottom of the desktop, and taken again once it fits (Indus, 20/11/2026
    // 04:48): the height asked stays extraH_.
    {
        const int room = int(std::floor(desk.height() - desk.workTop() - natural));
        int px = extraH_;
        // Below 0 on a desktop too low for the note rows at least and what is under them (Indus, 24/12/2026
        // 07:45-07:51, zoomed 125 % to 200 %, full, the keyboard drawn over the bottom scroll bar): fewer note
        // rows, down to SeqGrid::kMinRows.
        constexpr int step = SeqGrid::kNoteH + SeqGrid::kGap, least = -SeqGrid::kMaxRows * step;
        if (grid_.extraUsedFor(px) > room) px = std::min(px, room);
        while (px > least && grid_.extraUsedFor(px) > room) px -= step;
        px = std::max(least, px);
        if (px != grid_.extraHeight()) {
            grid_.setExtraHeight(px);
            grid_.refresh();
            return again();
        }
        // Still too low at the fewest rows (Indus, 24/12/2026 08:40, zoomed 175 % and 200 %): the overview hidden,
        // then the keys, their buttons greyed out with the reason.
        if (grid_.extraUsedFor(px) > room) {
            if (ses().overview && !overCrowded_) {
                overCrowded_ = true;
                return again();
            }
            if (keysShown() && !keysCrowded_) {
                keysCrowded_ = true;
                return again();
            }
        }
    }
    over_.setEnabled(!overCrowded_);
    over_.setTip(overCrowded_ ? "Overview strip: hidden while the window has no room for it under the note rows (a high "
                                "zoom or a low screen)"
                              : "Overview strip: one line per channel; in Song mode, the next patterns (right click: the "
                                "whole Song)");
    keysBtn_.setEnabled(!keysCrowded_);
    keysBtn_.setTip(keysCrowded_ ? "Keys: hidden while the window has no room for them under the note rows (a high zoom "
                                   "or a low screen)"
                                 : "Keys: the keyboard, or the pads of a percussion track, under the window");
    // Item 6 (Indus, 25/11/2026 09:12): from a melodic track (YM, DMA) to a percussion one (Digidrum,
    // Chipdrum) and back, the window takes the height of what it shows: the height added for the note rows, which
    // a percussion track does not have, no longer stays as an empty band under its content; it comes back with the
    // next melodic track (extraH_ and the preference keep it).
    const double h = std::min(std::max(content, natural + (drum() ? 0 : extraH_)), double(desk.height() - desk.workTop()));
    padH_ = int(h - content);
    // Grown past the bottom of the desktop (every control row, the 2 px gaps of the grid): the window moves up
    // until its bottom shows, its top never above the menu bar.
    const double top = std::max(double(desk.workTop()), std::min(oy, double(desk.height()) - h));
    if (h > box().h + 0.01 && top < oy) {
        place({ox, top, double(W), h});
        return again();
    }
    if (std::abs(h - box().h) > 0.01 || std::abs(W - box().w) > 0.01 || std::abs(ox - box().x) > 0.01) {
        setBox({ox, oy, double(W), h});
        titleBar().setBounds({int(ox) + kInset, int(oy) + kInset, W - 2 * kInset, gemui::TitleBar::kHeight});
    }
    placeSizeBox();
    tr_.setBounds(edgeVBar());
    scroll_.setBounds(edgeHBar());
    repaint();
}

void SeqWindow::fitTrSlider() {
    // Height = note matrix, from the top of the first row to the bottom of the last; measured only when they are shown
    // (drums: the previous measurement stays).
    if (const auto span = grid_.noteSpan()) {
        // Top margin = gap between the top of the grid and its first row, set from the top of the container: the
        // prototype does not count the 8 px margin of the grid, the slider sits 8 px above the rows.
        trTop_ = span->first;
        trHeight_ = std::max(40, span->second - span->first);
    }
}

// Entries of the Note menu: each input note value with its length in steps at the resolution; a value that is not a
// whole number of steps is greyed out.
std::vector<MenuItem> SeqWindow::figItems() {
    std::vector<MenuItem> items;
    const int r = resolution();
    const std::string step(ymseq::kResolutions[size_t(r)].label);
    for (int k = 0; k < ymseq::kFigureCount; ++k) {
        if (std::find(ymseq::kFigureSeps.begin(), ymseq::kFigureSeps.end(), k) != ymseq::kFigureSeps.end())
            items.push_back(MenuItem::separatorItem());
        const std::string name(ymseq::kFigures[size_t(k)].name);
        const int n = ymseq::figureSteps(k, r);
        MenuItem m;
        m.label = name + " " + std::to_string(n) + (n > 1 ? " steps" : " step");
        m.icon = &icons::kFigures[size_t(k)].bitmap();
        // A value that is not a whole number of steps is greyed, its length shown unrounded (Indus, 25/10/2026 17:21):
        // a thirty-second note in 1/16 lasts half a step, a quarter-note triplet two steps and two thirds.
        if (!ymseq::figureFits(k, r)) {
            const double x = ymseq::figureStepsExact(k, r);
            std::string v = fmt2(x);
            while (v.back() == '0') v.pop_back();
            if (v.back() == '.') v.pop_back();
            m.label = name + " " + v + (x > 1 ? " steps" : " step");
            m.disabled = true;
            m.why = x < 1 ? "Shorter than one step of " + step
                          : "Lasts " + v + " steps of " + step + ": not a whole number";
        }
        m.pick = [this, k] {
            ses().figure = k;
            refreshControls();
        };
        items.push_back(std::move(m));
    }
    return items;
}

// Opens below the control, or below the Tracker's copy of it when the Tracker forwarded the click (anchorFor_).
void SeqWindow::popup(gemui::Widget& at, std::vector<MenuItem> items, int checked) {
    gemui::Widget& anchor = anchorFor_ ? *anchorFor_ : at;
    const auto* button = dynamic_cast<const gemui::Button*>(&anchor);  // a GEM pop-up button
    gemui::MenuList::open(desk(), std::move(items), checked, anchor.box(), false, false, button && button->popup());
}

// Menu of a grid cell: its entries act only while the track and the pattern it was opened on are the current ones.
void SeqWindow::popupAt(const Rect& anchor, std::vector<MenuItem> items, int checked, bool columns) {
    gemui::pickOnlyWhile(items, [this, at = stepTarget()] { return stillOn(at); });
    gemui::MenuList::open(desk(), std::move(items), checked, gemui::boxOf(anchor), false, columns);
}

// ------------------------------------------------------------------------------------------- refresh

void SeqWindow::refresh() {
    // Another track focused: the Euclidean generator, built for the kind of the track it opened on, closes.
    if (euclidWin_ && euclidWin_->isOpen() && euclidSame_ && !euclidSame_()) euclidWin_->close();
    if (euclidWin_ && euclidWin_->isOpen() && euclidRefresh_) euclidRefresh_();
    // The cell size first: the columns shown follow it.
    static constexpr int kCellPx[] = {SeqGrid::kCellW, 24, 32};
    grid_.setCellWidth(kCellPx[cellSize()]);
    // The view stays inside the pattern (loadPattern).
    EditorSession& s = ses();
    s.viewStart = std::clamp(s.viewStart, viewRange().first, viewRange().second);
    // In the pattern (or the track's own length): a pattern made shorter left it past the end, where Enter wrote.
    s.curStep = std::clamp(s.curStep, 0, std::max(1, length()) - 1);
    // Deviation: on a drum track the cursor stays on the eight instrument rows (it could stay on a hidden row
    // left by a melodic track, where Enter wrote an instrument that does not exist).
    s.curRow = std::clamp(s.curRow, drum() ? SeqGrid::kRows - 8 : 0, drum() ? SeqGrid::kRows - 1 : topRow());
    if (!isOpen()) return;
    // In Session, the clip edited (P1): « Clip A3 - Bass ».
    // The project's title first.
    // A clip with a name (Indus, 23/12/2026 04:46): « Piano Roll - Lead Intro » in either mode.
    const std::string clipName = m_.sessionWindow().nameOf(cur(), proj().current);
    setTitle(m_.projectTitled("PIANO ROLL",
                              " - " + (sessionMode() || !clipName.empty() ? clipTitle() : m_.trackName(cur())) + " [" +
                                  fxName(cur()) + "]",
                              bounds().w));
    trackSel_.setText(fitName(trackSel_, m_.trackName(cur()), trackSel_.bounds().w));  // as laid out
    m_.showInstrumentNumber(insNum_, cur());
    refreshClipButtons();
    refreshControls();
    refreshTransport();
    refreshPatterns();
    grid_.refresh();
    order_.repaint();
    // Rows folded or shown: the scroll bar's page and the cursor follow the number of note rows.
    tr_.setPage(grid_.noteRows(), 12);
    if (!drum()) s.curRow = std::min(s.curRow, topRow());
    if (euclidSync_) euclidSync_();
    // The layout may change the grid's width, and so its columns (a wider window): filled again for them, or the
    // columns added stay empty until the next refresh.
    const int colsBefore = grid_.cols();
    layout();
    if (grid_.cols() != colsBefore) {
        s.viewStart = std::clamp(s.viewStart, viewRange().first, viewRange().second);
        grid_.refresh();
    }
}

// Reads every control back from the state and the session (a slider held by the mouse is left alone).
void SeqWindow::refreshControls() {
    const EditorSession& s = ses();
    const bool dr = drum();
    for (size_t i = 0; i < tools_.size(); ++i) tools_[i].setOn(int(i) == s.tool);
    refreshClips();
    stepRec_.setOn(s.stepRec);
    follow_.setText(!s.follow ? "No follow"
                    : m_.host_.preference("seqPlayhead", "moving") == "fixed" ? "Centered"
                                                                              : "Paged");
    const int plen = proj().tracks[size_t(cur())].length;
    plen_.setText(plen ? "Len " + std::to_string(plen) : "Len =");
    for (Button* b : {&trDn_, &trUp_, &trOctDn_, &trOctUp_}) b->setEnabled(!dr);

    // Rows 2 and 3 (the held slider is not read back).
    auto keep = [this](const gemui::Slider& sl) { return m_.dragging_ == &sl; };
    if (!keep(steps_)) steps_.setValue(steps());
    if (!stepsv_.editing()) stepsv_.setText(std::to_string(steps()));
    const ymengine::GlobalParams& g = st().global;
    const ymengine::SeqClock clock = m_.seqClock();
    const bool midi = clock == ymengine::SeqClock::Midi, host = clock == ymengine::SeqClock::Host;
    // Ticks in Free run: the tempo no longer drives the lines; the value shows the resulting tempo (without the
    // groove), and the slider too since it sets the speed and the frames played that give it; the swing is
    // replaced by the groove.
    const bool ticksRun = g.timing == ymengine::SeqTiming::Ticks && !midi && !host;
    const TempoShown shown = tempoShown();
    const double tempo = ticksRun ? std::clamp(shown.bpm, bpm_.min(), bpm_.max()) : double(m_.pv(Global::FreeTempo));
    if (!keep(bpm_)) bpm_.setValue(tempo);
    bpm_.setEnabled(!shown.locked);
    tap_.setEnabled(!shown.locked);
    bpmv_.setDim(shown.locked);
    labBpm_.setDim(shown.locked);  // the label greyed with its slider (Indus, 22/12/2026 04:51)
    // MIDI clock: measured tempo ("ext"), like the prototype; Host sync: tempo of the host.
    if (!bpmv_.editing()) bpmv_.setText(shown.prefix + fmt2(shown.bpm));
    const bool gateAll = m_.iv(Global::GateAll) != 0;
    gateAll_.setOn(gateAll);
    const int gate = gateAll ? m_.iv(Global::Gate) : m_.iv(Track::Gate);
    if (!keep(gate_)) gate_.setValue(gate);
    if (!gatev_.editing()) gatev_.setText(std::to_string(gate));
    const int swing = m_.iv(Global::Swing);
    if (!keep(swing_)) swing_.setValue(swing);
    swing_.setEnabled(!ticksRun);
    swingv_.setDim(ticksRun);
    labSwing_.setDim(ticksRun);
    swingPct_.setDim(ticksRun);
    if (!swingv_.editing()) swingv_.setText(std::to_string(swing));  // without "%"

    // Scale (refreshScale, refreshScaleEnable).
    const int sc = scale();
    const bool on = sc > 0;
    scaleRoot_.setText(noteName(scaleRoot()));
    scaleSel_.setText(std::string(ymseq::kScales[size_t(sc)].name));
    scaleRoot_.setEnabled(on && !dr);
    scaleSel_.setEnabled(!dr);
    scaleSnap_.setEnabled(on && !dr);
    scaleSnap_.setOn(on && s.snap && !dr);
    labScale_.setDim(dr);
    const std::string why = dr ? "Percussion rows are instruments, not pitches" : "";
    scaleRoot_.setTip(dr ? why : "Scale root");
    scaleSel_.setTip(dr ? why : "Pick a scale");
    scaleSnap_.setTip(dr ? why
                      : on ? (s.snap ? "Notes are forced into the scale"
                                     : "Out-of-scale rows are greyed; click to force notes in")
                           : "Pick a scale first");
    sig_.setText(std::string(ymseq::kSignatures[size_t(signature())].name));
    const bool ticks = g.timing == ymengine::SeqTiming::Ticks;
    if (ticks) {
        const bool swung = std::any_of(g.groove.begin(), g.groove.begin() + std::clamp<int>(g.grooveLength, 1, 16),
                                       [](uint8_t v) { return v > 0; });
        reso_.setText("Ticks " + std::to_string(g.speed) + (swung ? "+" : ""));
        reso_.setTip(host ? "Ticks: Host sync follows the host's beats, the lines use the resolution"
                          : "Ticks: a line lasts " + std::to_string(g.speed) + (midi ? " MIDI clocks" : " ticks") +
                                (swung ? " plus the groove" : ""));
    } else {
        reso_.setText(std::string(ymseq::kResolutions[size_t(resolution())].label));
        reso_.setTip("Value of one step");
    }
    // The note drawn rather than its name (24/10/2026): Step, the note of the resolution.
    // Icon of the Step entry for each resolution: indexes into icons::kFigures, in kResolutions order.
    static constexpr std::array<int, ymseq::kResolutionCount> kStepFigure = {3, 4, 5, 6, 11, 12, 13, 7, 14};
    const int fig = inputFigure();
    fig_.setText({});
    fig_.setIcon(&icons::kFigures[size_t(fig ? fig : kStepFigure[size_t(resolution())])].bitmap());
    fig_.setEnabled(!dr);
    labNote_.setDim(dr);
    fig_.setTip(dr ? "Percussion hits are one step long" : "Length written when you place a note");

    // Chord (refreshChordBtn).
    const bool m3 = mode3(), mo = mono();
    const bool chordOff = dr || m3 || mo;
    chord_.setText(s.chord < 0 ? "Off" : std::string(ymengine::kChords[size_t(s.chord)].name));
    chord_.setEnabled(!chordOff);
    labChord_.setDim(chordOff);
    if (dr) chord_.setTip("Percussion rows are instruments, not pitches: stack hits directly in the grid");
    else if (m3) chord_.setTip("Authentic 3 ch: one voice per channel, so no chords");
    else if (mo) chord_.setTip("This track is monophonic: set Voicing to Polyphonic to write chords");
    else if (s.chord < 0) chord_.setTip("Off: placing a note writes that note only. Pick a chord to add voices above it.");
    else {
        const auto& c = ymengine::kChords[size_t(s.chord)];
        std::set<int> uniq;
        std::string offs;
        for (int k = 0; k < c.count; ++k) {
            uniq.insert(c.offsets[size_t(k)]);
            offs += (k ? ", " : "") + std::to_string(c.offsets[size_t(k)]);
        }
        const int voices = std::min(kPolyMax, int(uniq.size()));
        chord_.setTip(std::string(c.name) + ": " + std::to_string(voices) + " voices per note (" + offs +
                      " semitones), " + std::to_string(kPolyMax) + " at most");
    }

    // Voices (refreshPolyBtn).
    poly_.setText(mo ? "Monophonic" : "Polyphonic");
    poly_.setEnabled(!m3);
    labPoly_.setDim(m3);
    poly_.setTip(dr ? (mo ? "Monophonic: a new hit chokes the one still ringing, like a closed hi-hat"
                          : "Polyphonic: hits ring on together, up to " + std::to_string(kPolyMax) + " at once")
                 : m3 ? "Authentic 3 ch: one voice per channel, always monophonic"
                 : mo ? "Monophonic: one note at a time. Holding a new key glides to it instead of retriggering."
                      : "Polyphonic: chords in the grid and under your fingers, up to " + std::to_string(kPolyMax) +
                            " voices");
    ghost_.setOn(s.ghost);
    keysBtn_.setOn(keysShown());
    toolbarBtn_.setOn(toolbarShown());
    if (toolbarShown()) toolbar_.refresh();
    over_.setOn(s.overview);
    for (SwitchLabel* l : {&labKeys_, &labSnap_, &labGhost_, &labOver_, &labStep_}) l->follow();

    // Transposition of the view (not applicable to a drum track) and scrolling.
    tr_.setEnabled(!dr);
    if (!keep(tr_)) tr_.setValue(s.viewAbsBase);
    scroll_.setRange(viewRange().first, viewRange().second, 1);
    scroll_.setPage(grid_.cols(), grid_.cols());
    if (!keep(scroll_)) scroll_.setValue(s.viewStart);
    // The pop-up buttons of row 4 take the width of their text: a chord, a scale or a resolution picked in its menu
    // lays the row out again (Indus, 03/11/2026 20:56; refresh() does it too).
    if (isOpen())
        for (const Button* b : {&scaleRoot_, &scaleSel_, &sig_, &reso_, &fig_, &chord_, &poly_})
            if (std::abs(b->box().w - b->naturalWidth()) > 0.01) {
                layout();
                break;
            }
}

void SeqWindow::refreshClips() {
    // refreshClipBtns: grey out what has nothing to do.
    const CutState c = cutState();
    clips_[0].setEnabled(c.cut);
    clips_[1].setEnabled(c.cut);
    clips_[2].setEnabled(c.paste);
}

// M or S of the track edited: the Mixer's press, with its undo step and its Ctrl and Alt.
void SeqWindow::pressMix(bool solo, gemui::Modifiers mods) {
    m_.mixer().pressMs(cur(), solo ? plugin::Track::Solo : plugin::Track::Mute, mods);
    m_.mixer().sweeping_ = false;  // no sweep along a row here
    refreshTransport();
    grid_.refresh();
}

void SeqWindow::refreshTransport() {
    mute_.setOn(m_.iv(cur(), plugin::Track::Mute) != 0);
    solo_.setOn(m_.iv(cur(), plugin::Track::Solo) != 0);
    // refreshTbars: Play becomes Stop during playback; in Host sync, the host drives the transport.
    const ymengine::GlobalParams& g = st().global;
    const bool host = m_.seqClock() == ymengine::SeqClock::Host;
    // Paused: Play again, which takes the playback up; Pause pressed in.
    const bool held = paused();
    play_.setIcon(playing_ && !held ? &icons::kBigStop.bitmap() : &icons::kBigPlay.bitmap());
    play_.setOn(playing_ && !held);
    play_.setEnabled(!host);
    play_.setTip(host       ? "Host sync: the host transport starts and stops the sequencer"
                 : held     ? "Play: go on from the pause"
                 : playing_ ? "Stop"
                            : "Play");
    pause_.setOn(held);
    pause_.setEnabled(canPause());
    pause_.setTip(m_.seqClock() != ymengine::SeqClock::Internal
                      ? "Pause: with the internal clock only"
                      : "Pause: the notes cut, the position kept; Pause or Play goes on");
    rec_.setOn(ses().record);
    loop_.setOn(g.loop);
    const bool nav = g.songMode && !proj().song.empty();
    for (Button* b : {&start_, &prev_, &next_}) b->setEnabled(nav && !host);
    metro_.setOn(g.metronome);
    launch_.setOn(ses().launch);
    labLaunch_.follow();
    song_.setOn(g.songMode);  // in reverse video while Song mode is on (Indus, 29/10/2026 20:11)
    // The small square of what is on: Song mode, and the Piano Roll's button while it plays. On the Song
    // button also when a Song is defined, Song mode off (Indus, 13/11/2026 21:32).
    song_.setMarked(g.songMode || !proj().song.empty());
    m_.winBtns_[4].setMarked(playing_);
    refreshClipButtons();  // Overdub lit with Rec, armed or disarmed from anywhere (R-1.5)
    m_.song_.refreshTransport();
    // The Sequencer window's Play and Rec follow too, in Song mode or not.
    if (m_.arrange_.isOpen()) m_.arrange_.refreshTransport();
}

void SeqWindow::refreshPatterns() {
    // refreshPatBtns: bank shown, bank of the current pattern (dotted), current and pending pattern.
    const ymseq::Project& p = proj();
    bankTexts();
    const int first = p.viewBank / ymseq::kBankGroup * ymseq::kBankGroup;
    // The small square of an occupied pattern, and of a bank holding one (Indus, 08/12/2026 04:36).
    const auto occupied = [&p](int idx) {
        return idx >= 0 && idx < ymseq::kPatterns && p.used.test(size_t(idx)) && p.patterns[size_t(idx)].occupied();
    };
    for (int i = 0; i < ymseq::kBankGroup; ++i) {
        const int b = first + i;
        banks_[size_t(i)].setOn(b == p.viewBank);
        banks_[size_t(i)].setPending(p.current / ymseq::kBankSize == b && b != p.viewBank);
        bool any = false;
        for (int k = 0; k < ymseq::kBankSize && !any; ++k) any = occupied(b * ymseq::kBankSize + k);
        banks_[size_t(i)].setMarked(any);
    }
    // The group holding the current pattern, when another is shown: its arrow dotted.
    const int curGroup = p.current / ymseq::kBankSize / ymseq::kBankGroup, group = first / ymseq::kBankGroup;
    bankPrev_.setPending(curGroup < group);
    bankNext_.setPending(curGroup > group);
    bankPrev_.setEnabled(group > 0);
    bankNext_.setEnabled(first + ymseq::kBankGroup < ymseq::kBanks);
    for (int i = 0; i < 8; ++i) {
        const int idx = p.viewBank * ymseq::kBankSize + i;
        pats_[size_t(i)].setOn(idx == p.current);
        pats_[size_t(i)].setPending(idx == p.pending);
        pats_[size_t(i)].setMarked(occupied(idx));
        gemui::Color tint{};
        // The colour read before the call: the order in which a call's arguments are worked out is not fixed, and
        // GCC passed the colour before patternTint wrote it, so every coloured pattern came out black.
        const bool tinted = m_.patternTint(idx, tint);
        pats_[size_t(i)].setTint(tinted, tint);  // the pattern's colour
    }
    m_.song_.refreshPatterns();
}

bool SeqWindow::keysShown() const { return m_.host_.prefOn("seqKeys", false); }
bool SeqWindow::toolbarShown() const { return m_.host_.prefOn("seqToolbar", false); }

// An entry of the Tools submenu, by its label (the one built for this refresh of the toolbar, or a new one).
gemui::MenuItem SeqWindow::toolEntry(std::string_view label) {
    const MenuItem tools = toolsCache_ ? *toolsCache_ : toolsItem();
    for (const MenuItem& m : tools.sub)
        if (m.label == label) return m;
    return {};
}

// The toolbar (Indus, 26/11/2026 04:20-05:37): the grid's actions and those of Tools, on the selection (the box,
// the block of steps or the notes picked) or the whole track; the length of the note under the edit cursor.
void SeqWindow::buildToolbar() {
    using Tool = ToolBar::Tool;
    namespace ic = icons;
    const auto tool = [this](const gemui::AssetBitmap& icon, const char* tip, std::string label) {
        return Tool{&icon.bitmap(), "", tip, [this, label] { return toolEntry(label); }};
    };
    // A change of the note under the edit cursor: longer (1), shorter (-1), split at the cursor (0).
    const auto noteTool = [this](const gemui::AssetBitmap& icon, const char* tip, int what) {
        return Tool{&icon.bitmap(), "", tip, [this, what] {
                        MenuItem m;
                        if (noteUnderCursor() < 0) {
                            m.disabled = true;
                            m.why = drum() ? "Percussion hits are one step long" : "Put the edit cursor on a note";
                            return m;
                        }
                        m.pick = [this, what] {
                            const int s = noteUnderCursor();
                            if (s < 0) return;
                            if (what == 0) {
                                splitNote(s, ses().curStep);
                                return;
                            }
                            pushUndo();
                            ymseq::Lane cp = lane();
                            setNoteLen(s, ymseq::LaneEditor(cp, context()).noteLenAt(s) + what);
                        };
                        return m;
                    }};
    };
    std::vector<std::vector<Tool>> g;
    g.push_back({tool(ic::kTbDuplicate, "Duplicate the selection after itself, or the whole track: Ctrl+D", "Duplicate ^D"),
                 tool(ic::kTbPasteRep, "Paste repeated: the notes copied with a box, again and again to the end",
                      "Paste repeated")});
    g.push_back({noteTool(ic::kTbShorter, "Shorter: the note under the edit cursor one step shorter: [", -1),
                 noteTool(ic::kTbLonger, "Longer: the note under the edit cursor one step longer: ]", 1),
                 noteTool(ic::kToolSplit, "Split the note under the edit cursor at the cursor: \\", 0),
                 tool(ic::kTbLegato, "Legato: each note held up to the next one: Alt+L", "Legato Alt+L"),
                 tool(ic::kTbFixed, "Fixed length: every note given the same length", "Fixed length...")});
    g.push_back({tool(ic::kTbRetro, "Retrograde: the notes played backwards", "Retrograde"),
                 tool(ic::kTbInvert, "Inversion: the melody upside down around its first note", "Inversion"),
                 tool(ic::kTbStretch, "Stretch x2: the notes twice as long and twice as far apart", "Stretch x2"),
                 tool(ic::kTbSqueeze, "Squeeze /2: the notes half as long and half as far apart", "Squeeze /2"),
                 tool(ic::kTbDegUp, "Degree up: each note one degree of the scale higher: Ctrl+Alt+Q",
                      "Degree up ^Alt+Q"),
                 tool(ic::kTbDegDown, "Degree down: each note one degree of the scale lower: Ctrl+Alt+A",
                      "Degree down ^Alt+A")});
    g.push_back({tool(ic::kTbHumanize, "Humanize: small random changes of timing and volume", "Humanize..."),
                 tool(ic::kTbChordArp, "Chord to arpeggio: the notes of each chord played one after the other",
                      "Chord to arpeggio"),
                 Tool{&ic::kTbRandom.bitmap(), "", "Random notes in the block of steps, or on the whole track",
                      [this] {
                          MenuItem m;
                          for (int d : {25, 50, 75, 100}) {
                              MenuItem it;
                              it.label = std::to_string(d) + " %";
                              it.raw = true;
                              it.pick = [this, d] { blockRandom(d); };
                              m.sub.push_back(std::move(it));
                          }
                          return m;
                      }},
                 Tool{&ic::kTbMutate.bitmap(), "", "Mutate: a few notes of the block of steps, or of the whole track, changed",
                      [this] {
                          MenuItem m;
                          m.pick = [this] { blockMutate(); };
                          return m;
                      }}});
    g.push_back({Tool{&ic::kTbSelectAll.bitmap(), "", "Select every note of the track: Ctrl+A",
                      [this] {
                          MenuItem m;
                          m.pick = [this] { selectAll(); };
                          return m;
                      }},
                 Tool{&ic::kTbDeselect.bitmap(), "", "Deselect: the box, the block of steps and the notes picked",
                      [this] {
                          MenuItem m;
                          if (!grid_.hasRect() && !grid_.hasBlock() && grid_.noteSel().empty()) {
                              m.disabled = true;
                              m.why = "Nothing is selected";
                          } else {
                              m.pick = [this] { grid_.clearSelections(); };
                          }
                          return m;
                      }}});
    toolbar_.setGroups(std::move(g));
    toolbar_.popup = [this](gemui::Widget& anchor, std::vector<MenuItem> items) { m_.popup(anchor, std::move(items), -1); };
    toolbar_.beforeRefresh = [this] { toolsCache_ = toolsItem(); };
    toolbar_.afterRefresh = [this] { toolsCache_.reset(); };
}

// Called at 30 Hz with the latest engine status (message thread): follows the pattern the player switched to, times the
// notes recorded, lights the keys, moves the playhead and the view, and tracks the Song entry played.
void SeqWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    if (isOpen() && keysShown()) keys_.sync();  // the keys panel lights the notes played
    // The selection may have changed: the toolbar read again only when what its buttons depend on changed
    // (O3: the whole Tools menu was built 30 times a second).
    if (isOpen() && toolbarShown()) {
        bool selection = false;
        const bool any = !scopeNotes(selection).empty();
        const ToolKey key{selection, any, drum(), ses().rectClip.has_value(), noteUnderCursor() >= 0,
                          grid_.hasRect() || grid_.hasBlock() || !grid_.noteSel().empty()};
        if (key != toolKey_) {
            toolKey_ = key;
            toolbar_.refresh();
        }
    }
    const auto& s = t.seq;
    const bool was = playing_, heldWas = paused();
    playing_ = s.playing;
    // The order column: the entry played; the Session's squares follow the clips.
    if (order_.visible()) {
        const int posBefore = orderPos_;
        // Stopped, the entry the Song's arrows moved to, where Play goes on.
        if (s.songPos >= 0 && (playing_ || s.songPos != engSongPos_)) orderPos_ = s.songPos;
        engSongPos_ = s.songPos;
        if (posBefore != orderPos_ || was != playing_ || orderSession()) order_.repaint();
    }
    paused_ = s.playing && s.paused;
    if (heldWas != paused()) refreshTransport();  // Pause lit or not
    // Playback starting drops the selection, box or block, that stayed drawn over the playing grid (Indus,
    // 02/12/2026 04:57).
    if (!was && playing_ && (grid_.hasRect() || grid_.hasBlock() || !grid_.noteSel().empty())) {
        grid_.clearSelections();
        grid_.repaint();
    }
    externalBpm_ = m_.seqClock() == ymengine::SeqClock::Host ? s.bpm : s.externalBpm;
    // P2 (Indus, 25/11/2026 09:17): while the Session view plays, each track plays its own clip and the
    // pattern of the status is only the session's clock: the clip the focused track launches becomes current, once
    // each time it changes (a cell picked meanwhile, P1, stays until then), with Follow on here or in the Tracker.
    const bool sess = s.session && s.playing;
    const bool modeWas = sessionMode();
    if (sess) {
        const int c = cur(), clip = s.clip[size_t(c)];
        if (c != followTrack_ || clip != followClip_) {
            followTrack_ = c;
            followClip_ = clip;
            if (clip >= 0 && clip < ymseq::kPatterns && clip != proj().current && followsSession())
                m_.followPattern(clip);
        }
    } else {
        followTrack_ = -1;
        followClip_ = -2;
    }
    const bool clipsMoved = sess != sessionOn_ || s.clip != sessionClips_;
    sessionOn_ = sess;
    sessionClips_ = s.clip;
    // The player has switched to another pattern (message "pa"): it becomes current.
    if (!sess && s.pattern >= 0 && s.pattern < ymseq::kPatterns && s.pattern != proj().current) {
        m_.followPattern(s.pattern);  // in place, without publishing the whole state again
    }
    if (was && !playing_) ses().record = false;  // stopping disarms Rec
    recordClock(s);
    recordHold();
    // Played step of the focused track (own length included): keys lit, window open or not. A track with its own length
    // (polymeter) loops on its own, so its step is the absolute step count modulo that length.
    const int plen = proj().tracks[size_t(cur())].length;
    int stEff = s.step < 0 || !playing_ || s.countIn > 0 ? -1 : plen ? int(((s.stepAbs % plen) + plen) % plen) : s.step;
    // A track at a division of its own: its own step at the time played, k × p / q steps of the Song.
    int dp = 1, dq = 1;
    if (stEff >= 0 && ymengine::seqDivision(resolution(), proj().tracks[size_t(cur())].division, dp, dq))
        stEff = ymengine::seqDivisionRow(s.stepAbs, s.stepFrac, s.step, plen, length(), dp, dq);
    // A phase or a restart point: the engine's count of the track's step.
    if (const ymseq::TrackSeq& pts = proj().tracks[size_t(cur())];
        stEff >= 0 && (pts.phase || pts.restart) && s.trackStep[size_t(cur())] >= 0)
        stEff = s.trackStep[size_t(cur())];
    // P2: in the Session view, the step of the clip with its own length and loop, as the engine counts it
    // (polymetry), and only while the clip edited is the one the track plays: Rec writes nowhere else.
    if (sess)
        stEff = s.countIn == 0 && s.clip[size_t(cur())] == proj().current && s.trackStep[size_t(cur())] >= 0
                    ? s.trackStep[size_t(cur())]
                    : -1;
    m_.seqKbdLight(stEff);
    recStep_ = stEff;  // recording while playing, this window closed too (the Tracker)
    // The patterns on either side of the current one: the one played before (that of the entry left, or the
    // same at a new repeat), the one after (the same while repeats are left, then the entry the engine queued; none
    // past the Song's end without Loop).
    if (!playing_ || !st().global.songMode) {
        prevPat_ = nextPat_ = -1;
    } else {
        if (!was) prevPat_ = -1;
        else if (s.songPos != songPos_ || (s.step >= 0 && songStep_ >= 0 && s.step < songStep_)) prevPat_ = lastPat_;
        const auto& es = proj().song.entries;
        const bool more = s.songPos >= 0 && s.songPos < int(es.size()) &&
                          es[size_t(s.songPos)].kind == ymseq::SongKind::Pattern &&
                          s.songRep < std::max(1, es[size_t(s.songPos)].rep) - 1;
        nextPat_ = s.songQueued >= 0 ? (s.songWraps && !st().global.loop ? -1 : s.queued) : more ? s.pattern : -1;
    }
    lastPat_ = playing_ ? s.pattern : -1;
    // The Song entry and its repeat, the repeat as the engine plays it (after a jump, a Locate or a
    // resume too, 62).
    songPass_ = playing_ ? std::max(0, s.songPass) : 0;
    if (!playing_) {
        songPos_ = -1;
        songRep_ = 0;
        songStep_ = -1;
    } else {
        songPos_ = s.songPos;
        songRep_ = std::max(0, s.songRep);
        songStep_ = s.step;
    }
    // In the Session view each track loops on its own clip: the session clock's step says nothing of the clip edited,
    // which is no longer its pattern (P2); the clip's own step takes its place (R-1.3).
    patStep_ = playing_ && s.step >= 0 ? (sess && stEff >= 0 ? stEff : s.step) : -1;
    trackStep_ = stEff;  // set before the view scrolls, which rebuilds the grid's columns
    if (playing_) tracksStep_ = s.trackStep;
    else tracksStep_.fill(-1);
    const double fracBefore = playFrac_;
    playFrac_ = patStep_ >= 0 ? s.stepFrac : 0;  // for smooth scrolling
    // In Session or out of it: the title, the clip's buttons and the brackets of the loop; the Tracker's
    // columns and its grid of the session too.
    if (modeWas != sessionMode()) {
        refresh();
        if (m_.tracker_.isOpen()) m_.tracker_.refresh();
    } else if (clipsMoved && isOpen()) {
        refreshClipButtons();
    }
    // Paged in a Song: the patterns after the current one change with the entry and its repeat, and go away
    // when playback stops, without the page moving.
    const std::array<int, 3> ahead{pagedAhead() ? 1 : 0, songPos_, songRep_};
    const bool aheadMoved = ahead != aheadKey_ && (ahead[0] != 0 || aheadKey_[0] != 0);
    // The next entry or repeat shown whole on the page (Indus, 11/12/2026 19:54): the page stays, the playhead
    // going on into it; otherwise the page starts again with the pattern played.
    if (aheadMoved) {
        const auto& pats = proj().patterns;
        const auto len = [&](int p) { return p >= 0 && p < int(pats.size()) ? std::max(1, pats[size_t(p)].steps) : 0; };
        const bool next = ahead[0] && aheadKey_[0] &&
                          ((songPos_ == aheadKey_[1] && songRep_ == aheadKey_[2] + 1) ||
                           (songPos_ == aheadKey_[1] + 1 && songRep_ == 0));
        const int at = len(aheadPat_) - ses().viewStart;  // the column where the pattern played now starts
        if (next && len(aheadPat_) > 0 && len(lastPat_) > 0 && at > 0 && at + len(lastPat_) <= grid_.cols()) {
            pageLead_ = at;
            ses().viewStart = -at;
        } else {
            pageLead_ = 0;
            // Paged left (Follow or the Song mode off while playing): a page begun before step 1 comes back to it
            // (review of 11/12/2026, N1).
            if (ahead[0] || ses().viewStart < 0) ses().viewStart = 0;
        }
        if (isOpen()) refreshControls();
    }
    aheadKey_ = ahead;
    aheadPat_ = lastPat_;
    if (!isOpen()) return;
    if (aheadMoved) grid_.refresh();
    if (fixedPlayhead() && patStep_ >= 0 && int(fracBefore * 64) != int(playFrac_ * 64)) {
        // Within the same step, the cells copied rather than painted again.
        if (stEff < 0 || stEff != grid_.playStep() || !grid_.scrollCells(fracBefore)) grid_.repaint();
        if (ses().overview) overMap_.repaint();  // the overview scrolls with it, not one step at a time
    }
    if (stEff >= 0) {
        if (fixedPlayhead()) {
            setViewStart(stEff - grid_.cols() / 2);  // the grid scrolls under the playhead
        } else if (ses().follow && (steps() > 16 || pagedAhead())) {  // the view follows playback
            const int v = ses().viewStart;
            // A page begun on an earlier pattern stays while the playhead is on it.
            if (!(pagedAhead() && v < 0 && stEff >= v && stEff < v + grid_.cols())) {
                pageLead_ = 0;
                const int page = stEff / grid_.cols() * grid_.cols();
                const int want = std::clamp(page, 0, viewRange().second);
                if (want != ses().viewStart) setViewStart(want);
            }
        }
        grid_.markStep(stEff);
    } else {
        grid_.markStep(-1);
    }
    if (was != playing_) {
        refreshTransport();
        if (!playing_) pageLead_ = 0;
        if (!playing_) setViewStart(ses().viewStart);  // stopped: the view back inside the pattern
    }
    if (m_.seqClock() != ymengine::SeqClock::Internal) refreshControls();
}

// ------------------------------------------------------------------------------------------- view

// Tool 0-5 (Move, Draw, Erase, Split, Join, Select), kept in the session.
void SeqWindow::setTool(int tool) {
    ses().tool = std::clamp(tool, 0, 5);
    refreshControls();
    grid_.repaint();
}

void SeqWindow::ensureVisible() {
    // The view goes along with the cursor.
    if (steps() <= grid_.cols()) return;
    const int page = ses().curStep / grid_.cols() * grid_.cols();
    setViewStart(std::max(0, std::min(page, steps() - grid_.cols())));
}

// Only while a Song plays in Song mode and the pattern shown is the one played.
SeqWindow::SongSides SeqWindow::songSides() const {
    if (!playing_ || !st().global.songMode || lastPat_ != proj().current) return {};
    const auto ok = [this](int p) { return p >= 0 && p < int(proj().patterns.size()) ? p : -1; };
    SongSides r{ok(prevPat_), ok(nextPat_), {}, {}};
    // The Song as the overview lays it out (Indus, 21/11/2026 03:53: « L'overview en mode centered fonctionne
    // parfaitement et comme la grille devrait fonctionner »), as far as the widest view needs on either side: its
    // columns, a pattern of 256 steps more.
    const int need = std::max(grid_.cols(), 64) + ymseq::kSteps;
    const SeqOverview::Layout L = overMap_.layout();
    const auto cur = std::find_if(L.segs.begin(), L.segs.end(), [](const SeqOverview::Segment& g) { return g.current; });
    if (cur != L.segs.end() && L.segs.size() > 1) {
        int steps = 0;
        for (auto it = std::make_reverse_iterator(cur); it != L.segs.rend() && steps < need; ++it) {
            r.before.push_back({it->pat >= 0 ? ok(it->pat) : -1, it->len, it->written});
            steps += it->len;
        }
        steps = 0;
        for (auto it = std::next(cur); it != L.segs.end() && steps < need; ++it) {
            r.after.push_back({it->pat >= 0 ? ok(it->pat) : -1, it->len, it->written});
            steps += it->len;
        }
    }
    // Beyond the Song's ends, the patterns the engine plays there: the last one before the restart point, the restart
    // point after the last one (Loop on).
    const auto steps = [this](int p) { return std::max(1, proj().patterns[size_t(p)].steps); };
    if (r.before.empty() && r.prev >= 0) r.before.push_back({r.prev, steps(r.prev)});
    if (r.after.empty() && r.next >= 0) r.after.push_back({r.next, steps(r.next)});
    return r;
}

bool SeqWindow::pagedAhead() const {
    // The Session window open while the Song plays is not the Session playing (Indus, 12/12/2026 04:06, « Le
    // piano roll fonctionne avec l'ancien mode d'affichage paged quand la fenêtre Session est ouverte »).
    return playing_ && ses().follow && !fixedPlayhead() && st().global.songMode && !sessionOn_;
}
SeqWindow::SongSides SeqWindow::viewSides() const {
    if (fixedPlayhead()) return songSides();
    if (!pagedAhead()) return {};
    SongSides r = songSides();
    r.prev = -1;
    // Only the patterns played before it on the same page.
    int lead = 0;
    size_t keep = 0;
    while (keep < r.before.size() && lead < pageLead_) lead += std::max(1, r.before[keep++].steps);
    r.before.resize(keep);
    return r;
}

// The Centered (fixed) playhead acts only while playing with Follow on.
bool SeqWindow::fixedPlayhead() const {
    return playing_ && ses().follow && m_.host_.preference("seqPlayhead", "moving") == "fixed";
}
bool SeqWindow::pagedPlayhead() const {
    return playing_ && ses().follow && m_.host_.preference("seqPlayhead", "moving") != "fixed";
}

// Without a fixed playhead the view stays inside the pattern; with it, half a grid of empty columns on each side.
std::pair<int, int> SeqWindow::viewRange() const {
    const int normal = std::max(0, steps() - grid_.cols());
    // Paged in a Song: whole pages, the last one going on into the patterns that follow.
    if (pagedAhead())
        return {-pageLead_, std::max(normal, (std::max(1, steps()) - 1) / std::max(1, grid_.cols()) * grid_.cols())};
    if (!fixedPlayhead()) return {0, normal};
    // A track with a length of its own longer than the pattern: its last step centred too.
    const int half = grid_.cols() / 2;
    return {-half, std::max(normal, std::max(steps(), length()) - 1 - half)};
}

// The frame of a grid controller moved by its arrows: the steps scrolled to show it whole (not while Centered
// follows the playback, where they move by themselves), the notes too (not on a percussion track, nor with Fold).
void SeqWindow::showCtrlFrame() {
    const SessionWindow::SeqFrame& f = m_.sessionWindow().seqFrame();
    if (!f.pianoRoll || !isOpen()) return;
    const int start = ses().viewStart, n = grid_.cols();
    if (!(fixedPlayhead() && playing_)) {
        if (f.col0 < start || f.cols > n) setViewStart(f.col0);
        else if (f.col0 + f.cols > start + n) setViewStart(f.col0 + f.cols - n);
    }
    if (drum() || fold() != 0) return;
    const int lo = viewSemi(), rowsShown = grid_.noteRows(), base = ses().viewAbsBase;
    if (f.row0 < lo || f.rows > rowsShown) setViewBase(base + f.row0 - lo);
    else if (f.row0 + f.rows > lo + rowsShown) setViewBase(base + f.row0 + f.rows - lo - rowsShown);
}

void SeqWindow::setViewStart(int start) {
    const int v = std::clamp(start, viewRange().first, viewRange().second);
    if (v == ses().viewStart) return;
    ses().viewStart = v;
    refreshControls();
    grid_.refresh();
}

// Lowest pitch shown: B0 (kPlayLow) to C8 (108).
void SeqWindow::setViewBase(int base) {
    const int v = std::clamp(base, ymseq::kPlayLow, 108);
    if (v == ses().viewAbsBase) return;
    ses().viewAbsBase = v;
    if (!m_.dragging_) tr_.setValue(v);
    grid_.refresh();
    if (euclidSync_) euclidSync_();
}

// ------------------------------------------------------------------------------------------- transport, patterns

bool SeqWindow::canPause() const { return playing_ && m_.seqClock() == ymengine::SeqClock::Internal; }

void SeqWindow::togglePause() {
    if (!canPause()) return;
    paused_ = !paused_;
    m_.host_.seqCommand(Host::SeqCommand::Pause, paused_ ? 1 : 0);
    refreshTransport();  // the Song and Arrange windows' too; the Tracker's at its next bar refresh
}

void SeqWindow::togglePlay(int countIn) {
    // seqPlay.onclick: Play or Stop; stopping clears the playhead and disarms Rec.
    if (m_.seqClock() == ymengine::SeqClock::Host) return;  // the host drives the transport
    if (paused()) {  // Play during a pause goes on
        togglePause();
        return;
    }
    if (playing_) {
        m_.host_.seqCommand(Host::SeqCommand::Stop);
        playing_ = false;
        paused_ = false;
        ses().record = false;
        grid_.markStep(-1);
    } else {
        // Song mode: Play goes on from where Stop left the Song; |< starts it again.
        m_.host_.seqCommand(Host::SeqCommand::Play, 0, m_.extras_.global.songMode ? 2 : 0, countIn);
        playing_ = true;
        paused_ = false;
    }
    refreshTransport();
}

void SeqWindow::playKey(bool song, int fromStep, bool restart) {
    if (m_.seqClock() == ymengine::SeqClock::Host) return;
    if (playing_ && !restart) {
        togglePlay();
        return;
    }
    if (playing_) m_.host_.seqCommand(Host::SeqCommand::Stop);
    if (m_.extras_.global.songMode != song) edit([song](plugin::NonParamState& s) { s.global.songMode = song; });
    // The Song goes on from where Stop left it, Ctrl+Space (restart) and |< from its start.
    m_.host_.seqCommand(Host::SeqCommand::Play, song ? 0 : std::max(fromStep, 0), song && !restart ? 2 : 0);
    playing_ = true;
    paused_ = false;  // a new start
    refreshTransport();
    m_.syncWindowButtons();
}

void SeqWindow::transportStart() {
    // transportStart: restart from the beginning (the Song starts again from its first entry).
    if (m_.seqClock() == ymengine::SeqClock::Host) return;
    if (playing_) m_.host_.seqCommand(Host::SeqCommand::Stop);
    m_.host_.seqCommand(Host::SeqCommand::Play);
    playing_ = true;
    paused_ = false;  // a new start
    refreshTransport();
}

// The Sequencer's Start (Indus, 16/12/2026 04:48, « quand Session est ouverte et a été utilisée, un clic sur
// le bouton "rejouer depuis le début" ne rejoue que depuis le début du pattern et non le début du morceau »): the Song
// from its first entry, in Song mode, whatever the Session played.
void SeqWindow::restartSong() {
    if (m_.seqClock() == ymengine::SeqClock::Host) return;
    if (playing_) m_.host_.seqCommand(Host::SeqCommand::Stop);
    if (!m_.extras_.global.songMode) edit([](plugin::NonParamState& s) { s.global.songMode = true; });
    m_.host_.seqCommand(Host::SeqCommand::Play, 0, 1);
    playing_ = true;
    paused_ = false;
    refreshTransport();
    m_.syncWindowButtons();
}

std::string SeqWindow::viewSpan() const {
    const EditorSession& s = ses();
    return std::to_string(std::max(0, s.viewStart) + 1) + "-" + std::to_string(std::min(steps(), s.viewStart + grid_.cols()));
}

void SeqWindow::playFromEntry(int entry) {
    // The Sequencer window's ruler: the Song from that entry. Playing, a jump; stopped, Play from it (a jump then Play
    // started again from the first entry).
    if (m_.seqClock() == ymengine::SeqClock::Host) return;
    if (playing_ && m_.extras_.global.songMode) {
        m_.song_.jump(entry);
        return;
    }
    if (playing_) m_.host_.seqCommand(Host::SeqCommand::Stop);
    if (!m_.extras_.global.songMode) edit([](plugin::NonParamState& s) { s.global.songMode = true; });
    m_.host_.seqCommand(Host::SeqCommand::Play, std::max(entry, 0), 1);
    playing_ = true;
    paused_ = false;  // a new start
    refreshTransport();
    m_.syncWindowButtons();
}

// Rec arms the recording of the notes played (session state); playing starts with it.
void SeqWindow::toggleRecord() {
    ses().record = !ses().record;
    // Arming the recording starts playback, after the bars of count-in of the settings (the internal clock:
    // MIDI clock and Host sync start from outside).
    // Wait for input (the Fire's Shift + PLAY, F-C4): playback starts with the first note played.
    if (ses().record && !playing_ && m_.host_.preference("recWait", "0") != "1")
        togglePlay(std::clamp(std::atoi(m_.host_.preference("countIn", "0").c_str()), 0, 2));
    refreshTransport();
}

// The first note played while Rec waits for it (F-C4): playback starts, without count-in.
void SeqWindow::noteForRec() {
    if (ses().record && !playing_ && m_.host_.preference("recWait", "0") == "1") togglePlay(0);
}

void SeqWindow::toggleSnap() {
    if (scaleSnap_.onClick) scaleSnap_.onClick();
}

bool SeqWindow::snapOn() const { return scale() > 0 && ses().snap; }

void SeqWindow::toggleLoop() {
    edit([](plugin::NonParamState& s) { s.global.loop = !s.global.loop; });
}

// Loop from: the Song heard again from its start or from its loop point.
void SeqWindow::setSongFromStart(bool start) {
    edit([start](plugin::NonParamState& s) { s.global.songFromStart = start; });
}

void SeqWindow::loopFromMenu(gemui::Widget& anchor) {
    std::vector<MenuItem> items;
    for (const bool start : {true, false}) {
        MenuItem m;
        m.label = start ? "Start" : "Loop point";
        m.pick = [this, start] { setSongFromStart(start); };
        items.push_back(std::move(m));
    }
    m_.popup(anchor, std::move(items), m_.extras_.global.songFromStart ? 0 : 1);
}

double SeqWindow::loopFromWidth() {
    double w = 0;
    for (const char* t : {"Start", "Loop point"}) {
        gemui::Button b{t};
        b.setPopup(true);
        w = std::max(w, b.naturalWidth());
    }
    return w;
}

void SeqWindow::toggleMetro() {
    edit([](plugin::NonParamState& s) { s.global.metronome = !s.global.metronome; });
}

void SeqWindow::selectPattern(int idx) {
    // selectPattern: when stopped, the pattern becomes current; while playing, it waits for the end of the loop.
    bool changed = false;
    const bool play = playing_;
    edit([&](plugin::NonParamState& s) { changed = s.seq.select(idx, play); });
    if (changed) m_.host_.seqCommand(Host::SeqCommand::Select, idx);
    grid_.clearSelections();
    refresh();
}

void SeqWindow::pickPattern(int slot) {
    if (slot < 0 || slot >= ymseq::kBankSize) return;
    selectPattern(proj().viewBank * ymseq::kBankSize + slot);
}

// The previous or next pattern of the 256, its bank shown.
void SeqWindow::stepPattern(int by) {
    // P6 (Indus, 25/11/2026 09:17): in Session, the previous or next clip of the same track, the Session's
    // selection with it.
    if (sessionMode()) {
        const int clip = adjacentClip(by);
        if (clip < 0) return;
        const int t = cur();
        if (m_.session_.isOpen()) m_.session_.select(t, clip);
        editClip(t, clip);
        return;
    }
    const int idx = std::clamp(proj().current + by, 0, ymseq::kPatterns - 1);
    if (idx == proj().current) return;
    edit([idx](plugin::NonParamState& s) { s.seq.viewBank = idx / ymseq::kBankSize; });
    selectPattern(idx);
    refreshPatterns();
}

// The first empty pattern after the current one (the Fire's ALT + PATTERN ▼, F-C1), its bank shown.
// The current pattern copied into the first empty pattern after it, which becomes current: FL Studio's Clone pattern
// (the FLkey's Shift + Preset down). One undo step.
void SeqWindow::clonePattern() {
    if (!proj().used[size_t(proj().current)]) return;  // an empty pattern: nothing to clone
    for (int k = 1; k < ymseq::kPatterns; ++k) {
        const int idx = (proj().current + k) % ymseq::kPatterns;
        if (proj().used[size_t(idx)]) continue;
        const ymseq::Pattern p = proj().patterns[size_t(proj().current)];  // read as it is (review, O3)
        pushUndoFor(idx);
        edit([&](plugin::NonParamState& s) {
            s.seq.pastePattern(idx, p);
            s.seq.viewBank = idx / ymseq::kBankSize;
        });
        selectPattern(idx);
        refreshPatterns();
        return;
    }
}

void SeqWindow::pickEmptyPattern() {
    for (int k = 1; k < ymseq::kPatterns; ++k) {
        const int idx = (proj().current + k) % ymseq::kPatterns;
        if (proj().used[size_t(idx)]) continue;
        edit([idx](plugin::NonParamState& s) { s.seq.viewBank = idx / ymseq::kBankSize; });
        selectPattern(idx);
        refreshPatterns();
        return;
    }
}

bool SeqWindow::shortcutKey(const gemui::KeyEvent& e) {
    if (e.key == Key::Function && (e.code == 9 || e.code == 10) && !e.mods.ctrl && !e.mods.alt) {
        pressMix(e.code == 10, {});  // F9 Mute, F10 Solo of the mixer, as in the Tracker
        return true;
    }
    // Indus, 12/11/2026 18:13, as in the Tracker: Alt+Q and Alt+A transpose by a semitone (Shift: an octave)
    // the rectangle, the notes selected or the note under the cursor; ^Up and ^Down pick the previous or next pattern.
    if (e.mods.ctrl && !e.mods.shift && !e.mods.alt && (e.key == Key::Up || e.key == Key::Down)) {
        stepPattern(e.key == Key::Up ? -1 : 1);
        return true;
    }
    // Ctrl+Alt+Q / A: a degree of the scale; Alt+L: legato.
    if (e.mods.alt && e.mods.ctrl && !e.mods.shift) {
        const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
        if (c != 'Q' && c != 'A') return false;
        transposeDegree(c == 'Q' ? 1 : -1);
        return true;
    }
    if (!e.mods.alt || e.mods.ctrl) return false;
    const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
    if (c == 'L' && !e.mods.shift) {
        if (!drum()) applyTool([](auto v) { return ymseq::legato(std::move(v)); });
        return true;
    }
    if (c != 'Q' && c != 'A') return false;
    const int semis = (c == 'Q' ? 1 : -1) * (e.mods.shift ? 12 : 1);
    if (grid_.hasRect()) {
        rectMove(0, semis);
        return true;
    }
    if (drum()) return true;
    std::vector<ymseq::SelKey> keys = grid_.noteSel();
    if (keys.empty()) {
        const int s = noteUnderCursor();
        if (s < 0) return true;
        keys.push_back({s, 1});
    }
    pushUndo();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.transposeSel(keys, semis); });
    return true;
}

// -------------------------------------------------------------------------------------------

// The Tools act on the box, else the picked notes, else every note of the track that starts within its length.
std::vector<ymseq::RectNote> SeqWindow::scopeNotes(bool& selection) const {
    ymseq::Lane copy = lane();
    const ymseq::LaneEditor ed(copy, context());
    selection = true;
    if (grid_.hasRect()) return ed.rectNotes(grid_.rectBounds());
    if (!grid_.noteSel().empty()) return ed.selNotes(grid_.noteSel());
    selection = false;
    std::vector<ymseq::RectNote> all = ed.allNotes();
    const int n = std::max(1, length());
    std::erase_if(all, [n](const ymseq::RectNote& x) { return x.s >= n; });
    return all;
}

// Writes the notes in one undo step (all or nothing); with a selection, the notes written become the picked notes.
bool SeqWindow::applyTool(const std::function<std::vector<ymseq::RectNote>(std::vector<ymseq::RectNote>)>& f) {
    bool selection = false;
    const std::vector<ymseq::RectNote> src = scopeNotes(selection);
    if (src.empty()) {
        m_.showMessage("No notes to change.");
        return false;
    }
    std::vector<ymseq::RectNote> dst = f(src);
    ymseq::numberVoices(dst);
    armUndo();
    std::vector<ymseq::SelKey> keys;
    const bool ok = editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        if (!ed.replaceNotes(src, dst)) return false;
        for (const ymseq::RectNote& x : dst) keys.push_back({x.s, x.v >= 2 ? ed.voiceAt(x.s, ed.snapRow(x.row)) : 1});
        return true;
    });
    undoArmed_ = false;
    if (!ok) {
        m_.showMessage("The notes do not fit there: nothing was changed.");
        return false;
    }
    if (selection) {
        grid_.clearSelections();
        grid_.selTrack_ = cur();
        std::erase_if(keys, [](const ymseq::SelKey& k) { return k.v <= 0; });
        grid_.setNoteSel(std::move(keys));
    }
    grid_.refresh();
    return true;
}

// Ctrl+D: copies placed right after the scope (duplicateAfter); they become the picked notes.
void SeqWindow::duplicateNotes() {
    bool selection = false;
    const std::vector<ymseq::RectNote> src = scopeNotes(selection);
    if (src.empty()) return;
    const std::vector<ymseq::RectNote> copies = ymseq::duplicateAfter(src);
    armUndo();
    std::vector<ymseq::SelKey> keys;
    const bool ok = editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        if (!ed.replaceNotes({}, copies)) return false;
        for (const ymseq::RectNote& x : copies) keys.push_back({x.s, x.v >= 2 ? ed.voiceAt(x.s, ed.snapRow(x.row)) : 1});
        return true;
    });
    undoArmed_ = false;
    if (!ok) {
        m_.showMessage("The notes do not fit there: nothing was changed.");
        return;
    }
    // The copies become the selection, so that Ctrl+D again goes on.
    grid_.clearSelections();
    grid_.selTrack_ = cur();
    std::erase_if(keys, [](const ymseq::SelKey& k) { return k.v <= 0; });
    grid_.setNoteSel(std::move(keys));
}

// The box clipboard pasted again and again from the cursor to the end of the track, one undo step.
void SeqWindow::pasteRepeated() {
    const auto& clip = ses().rectClip;
    if (!clip || clip->empty()) {
        m_.showMessage("Copy notes with a box first.");
        return;
    }
    const std::vector<ymseq::RectNote> out = ymseq::repeatToEnd(*clip, ses().curStep, std::max(1, length()));
    if (out.empty()) return;
    pushUndo();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        ed.rectPaste({0, 0, 0, 0}, out);  // as Paste: over what is there
        return true;
    });
}

// Tools > Fixed length: every note of the scope given n steps.
void SeqWindow::fixedLengthPrompt() {
    gemui::Alert::Spec spec;
    spec.lines = {{"Length of every note, in steps:"}};
    spec.promptButtons();
    spec.inputText = "1";
    spec.inputChars = 30;
    // The track and pattern the box opened on: another one focused meanwhile (Follow, MIDI) is left alone (review
    // 22/11/2026, R63).
    gemui::Alert::open(desk(), std::move(spec), [this, at = stepTarget()](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk || !stillOn(at)) return;
        const int n = std::atoi(text.c_str());
        if (n < 1) return;
        applyTool([n](std::vector<ymseq::RectNote> v) { return ymseq::fixedLength(std::move(v), std::min(n, ymseq::kSteps)); });
    });
}

// Tools > Humanize: strength 1 to 5, a new random seed each time.
void SeqWindow::humanizePrompt() {
    gemui::Alert::Spec spec;
    spec.lines = {{"Humanize, 1 (slight) to 5 (strong):"}};
    spec.promptButtons();
    spec.inputText = "2";
    spec.inputChars = 30;
    gemui::Alert::open(desk(), std::move(spec), [this, at = stepTarget()](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk || !stillOn(at)) return;  // as Fixed length (R63)
        const int n = std::atoi(text.c_str());
        if (n < 1) return;
        humanize(std::min(n, 5), std::random_device{}());
    });
}

void SeqWindow::humanize(int strength, uint32_t seed) {
    // Each root of the scope: its VOL moved by up to `strength` either way (1 to 15) and a DLY of 0 to `strength`
    // ticks (a delay already written stays).
    bool selection = false;
    std::vector<ymseq::RectNote> src = scopeNotes(selection);
    std::erase_if(src, [](const ymseq::RectNote& x) { return x.v >= 2; });
    if (src.empty()) {
        m_.showMessage("No notes to change.");
        return;
    }
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> vol(-strength, strength), dly(0, strength);
    pushUndo();
    editLane([&](ymseq::LaneEditor&, ymseq::Lane& l) {
        for (const ymseq::RectNote& x : src) {
            const auto s = size_t(x.s);
            l.vol[s] = uint8_t(std::clamp(ymengine::seqVol(l.vol[s]) + vol(rng), 1, 15));
            const int d = dly(rng);
            if (d > 0 && !l.cmdAt(ymengine::SeqCmd::Delay, x.s))
                l.setCmd(x.s, ymengine::seqCmd(ymengine::SeqCmd::Delay, d));
        }
        return true;
    });
}

// Each note of the scope one degree up or down (ymseq::degreeRow).
void SeqWindow::transposeDegree(int dir) {
    if (drum()) return;
    const ymseq::EditContext ctx = context();
    const int base = (ctx.trackOctave + 1) * 12;
    applyTool([&](std::vector<ymseq::RectNote> v) {
        for (ymseq::RectNote& x : v) x.row = ymseq::degreeRow(x.row, dir, ctx.scale, ctx.scaleRoot, base);
        return v;
    });
}

// ------------------------------------------------------------------------------- keyboard column, Fold, chords

bool SeqWindow::audition() const { return m_.host_.preference("seqAudition", "1") == "1"; }
bool SeqWindow::chordNames() const { return m_.host_.preference("seqChordNames", "1") == "1"; }
int SeqWindow::fold() const noexcept { return std::clamp(ses().seqFold, 0, 2); }

// Fold of the note rows (session): 0 every pitch, 1 the scale's, 2 those the track uses.
void SeqWindow::setFold(int mode) {
    ses().seqFold = std::clamp(mode, 0, 2);
    // The pitches used: the view starts at the lowest, so that they all show.
    if (ses().seqFold == 2 && !drum()) {
        ymseq::Lane copy = lane();
        const ymseq::LaneEditor ed(copy, context());
        int lo = 1 << 20;
        for (const ymseq::RectNote& n : ed.allNotes())
            if (n.s < std::max(1, length())) lo = std::min(lo, n.row);
        if (lo < (1 << 20)) setViewBase((trackOct() + 1) * 12 + lo);
    }
    refresh();
}

void SeqWindow::listenRow(int off) { playPitch(drum() ? off : (trackOct() + 1) * 12 + off); }

// Right click on the keyboard column: Audition, Fold and Chord names.
void SeqWindow::keyboardMenu(const gemui::Rect& at) {
    std::vector<MenuItem> items;
    MenuItem aud;
    aud.label = "Audition";
    aud.tip = "The notes you write, move or pick sound";
    aud.checkable = true;
    aud.marked = audition();
    aud.pick = [this] { m_.host_.setPreference("seqAudition", audition() ? "0" : "1"); };
    items.push_back(std::move(aud));
    MenuItem names;
    names.label = "Chord names";
    names.tip = "The name of each chord above the step where it starts";
    names.checkable = true;
    names.marked = chordNames();
    names.pick = [this] {
        m_.host_.setPreference("seqChordNames", chordNames() ? "0" : "1");
        refresh();
    };
    items.push_back(std::move(names));
    items.push_back(MenuItem::separatorItem());
    const bool scaled = scale() > 0 && scale() < ymseq::kScaleCount && ymseq::kScales[size_t(scale())].count > 0;
    static constexpr std::array<const char*, 3> kFold = {"Fold: off", "Fold: scale rows", "Fold: notes used"};
    for (int i = 0; i < 3; ++i) {
        MenuItem m;
        m.label = kFold[size_t(i)];
        m.checkable = true;
        m.marked = fold() == i;
        m.disabled = drum() || (i == 1 && !scaled);
        m.why = drum() ? "Percussion rows are instruments, not pitches" : "Choose a scale first";
        m.pick = [this, i] { setFold(i); };
        items.push_back(std::move(m));
    }
    popupAt(at, std::move(items), -1);
}

int SeqWindow::cursorRowOff() const noexcept {
    // Not folded, the rows follow the view at once (the grid's table is built at its next refresh).
    if (drum() || fold() == 0) return viewSemi() + topRow() - ses().curRow;
    return grid_.offOfRow(ses().curRow);
}

// A seven-note scale only: root, third and fifth of degree k, stacked in the scale near the cursor's row.
void SeqWindow::writeDegreeChord(int k) {
    const int sc = scale(), root = scaleRoot();
    if (drum() || sc <= 0 || sc >= ymseq::kScaleCount || ymseq::kScales[size_t(sc)].count != 7 || k < 0 || k > 6) return;
    const ymseq::Scale& scl = ymseq::kScales[size_t(sc)];
    const int base = (trackOct() + 1) * 12;
    // The degree's note nearest the cursor's row, then its third and fifth in the scale.
    const int cur = grid_.offOfRow(ses().curRow);
    const int pc = (root + scl.degrees[size_t(k)]) % 12;
    int off = cur - 6;
    while ((((off + base) % 12) + 12) % 12 != pc) ++off;
    auto above = [&](int j) {
        const int d = scl.degrees[size_t((k + j) % 7)] - scl.degrees[size_t(k)];
        return (d + 12) % 12;
    };
    const int third = above(2), fifth = above(4);
    const int c = ses().curStep;
    pushUndo();
    armChan();
    const bool ok = editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        ed.writeNoteAt(c, off);
        for (int v = 2; v <= ymseq::kPolyMax; ++v) ed.delVoiceAt(c, v);
        ed.addVoiceAt(c, off + third);
        ed.addVoiceAt(c, off + fifth);
        ed.writeFigure(c);
        return true;
    });
    if (ok) previewNote(base + off);
}

// Ctrl+Space: the sequencer loops on the steps of the block, or from the first to the last note of the selection.
bool SeqWindow::playSelection() {
    int a = -1, b = -1;
    if (grid_.hasBlock()) {
        a = grid_.blockLo();
        b = grid_.blockHi();
    } else {
        bool selection = false;
        const std::vector<ymseq::RectNote> notes = scopeNotes(selection);
        if (!selection) return false;
        if (grid_.hasRect()) {
            const ymseq::RectBounds rb = grid_.rectBounds();
            a = rb.a;
            b = rb.b;
        }
        for (const ymseq::RectNote& n : notes) {
            a = a < 0 ? n.s : std::min(a, n.s);
            b = std::max(b, n.s + std::max(1, n.len) - 1);
        }
    }
    const int len = std::max(1, length());
    a = std::clamp(a, 0, len - 1);
    b = std::clamp(b, a, len - 1);
    if (m_.seqClock() == ymengine::SeqClock::Host) return true;  // the host drives the transport
    if (playing_) m_.host_.seqCommand(Host::SeqCommand::Stop);
    if (m_.extras_.global.songMode) edit([](plugin::NonParamState& st) { st.global.songMode = false; });
    m_.host_.seqCommand(Host::SeqCommand::LoopSteps, a, b);
    m_.host_.seqCommand(Host::SeqCommand::Play, a + 1);
    playing_ = true;
    paused_ = false;  // a new start
    refreshTransport();
    m_.syncWindowButtons();
    return true;
}

// The Tools submenu; its entries are greyed when there are no notes to act on.
gemui::MenuItem SeqWindow::toolsItem() {
    bool selection = false;
    const bool any = !scopeNotes(selection).empty();
    MenuItem tools;
    tools.label = selection ? "Tools (selection)" : "Tools (whole track)";
    auto add = [&](std::string label, std::function<void()> fn, bool on = true, const char* why = "") {
        MenuItem m;
        m.label = std::move(label);
        m.pick = std::move(fn);
        m.disabled = !on;
        m.why = why;
        tools.sub.push_back(std::move(m));
    };
    const bool dr = drum();
    const char* none = "No notes here";
    add("Legato Alt+L", [this] { applyTool([](auto v) { return ymseq::legato(std::move(v)); }); }, any && !dr, dr ? "Percussion hits are one step long" : none);
    add("Fixed length...", [this] { fixedLengthPrompt(); }, any && !dr, dr ? "Percussion hits are one step long" : none);
    add("Duplicate ^D", [this] { duplicateNotes(); }, any, none);
    add("Paste repeated", [this] { pasteRepeated(); }, ses().rectClip.has_value(), "Copy notes with a box first");
    tools.sub.push_back(MenuItem::separatorItem());
    add("Retrograde", [this] { applyTool([](auto v) { return ymseq::retrograde(std::move(v)); }); }, any, none);
    add("Inversion", [this] { applyTool([](auto v) { return ymseq::invert(std::move(v)); }); }, any && !dr, dr ? "Percussion rows are instruments, not pitches" : none);
    add("Stretch x2", [this] { applyTool([](auto v) { return ymseq::stretch(std::move(v), 2, 1); }); }, any, none);
    add("Squeeze /2", [this] { applyTool([](auto v) { return ymseq::stretch(std::move(v), 1, 2); }); }, any, none);
    add("Degree up ^Alt+Q", [this] { transposeDegree(1); }, any && !dr, dr ? "Percussion rows are instruments, not pitches" : none);
    add("Degree down ^Alt+A", [this] { transposeDegree(-1); }, any && !dr, dr ? "Percussion rows are instruments, not pitches" : none);
    tools.sub.push_back(MenuItem::separatorItem());
    add("Humanize...", [this] { humanizePrompt(); }, any, none);
    add("Chord to arpeggio", [this] { applyTool([](auto v) { return ymseq::arpeggiate(std::move(v)); }); }, any && !dr, dr ? "Percussion rows are instruments, not pitches" : none);
    return tools;
}

// The letters and tips of the bank buttons: those of the group shown.
void SeqWindow::bankTexts() {
    const int first = proj().viewBank / ymseq::kBankGroup * ymseq::kBankGroup;
    for (int i = 0; i < ymseq::kBankGroup; ++i) {
        const std::string n(1, ymseq::bankName(first + i));
        banks_[size_t(i)].setText(n);
        banks_[size_t(i)].setTip("Bank " + n + ": eight patterns (" + n + "1 to " + n + "8). Shift+" +
                                 std::to_string(i + 1) + " from the keyboard.");
    }
}

// The arrows move the banks shown by a group; the bank in the same place is shown, the current pattern stays.
void SeqWindow::moveBankGroup(int by) {
    const int b = std::clamp(proj().viewBank + by * ymseq::kBankGroup, 0, ymseq::kBanks - 1);
    if (b == proj().viewBank) return;
    edit([b](plugin::NonParamState& s) { s.seq.viewBank = b; });
    refreshPatterns();
}

// Bank `bank` of the group shown (0 to 3: Shift+1-4, the Launch keys).
void SeqWindow::pickBank(int bank) {
    if (bank < 0 || bank >= ymseq::kBankGroup) return;
    banks_[size_t(bank)].onClick();
}

// Bank `bank` of all (0 to 31), shown with its last pattern chosen, as its button does (the black keys).
void SeqWindow::showBank(int bank) {
    if (bank < 0 || bank >= ymseq::kBanks) return;
    edit([bank](plugin::NonParamState& s) { s.seq.viewBank = bank; });
    selectPattern(proj().bankLast[size_t(bank)]);
    refreshPatterns();
}

// Pattern clipboard (session): copy, cut (one undo step) and paste over pattern idx (one undo step).
void SeqWindow::patCopy(int idx) {
    ymseq::Pattern p;
    edit([&](plugin::NonParamState& s) { p = s.seq.copyPattern(idx); });
    ses().patClip = p;
}

void SeqWindow::patCut(int idx) {
    pushUndoFor(idx);
    ymseq::Pattern p;
    edit([&](plugin::NonParamState& s) {
        p = s.seq.copyPattern(idx);
        s.seq.cutPattern(idx);
    });
    ses().patClip = p;
}

void SeqWindow::patPaste(int idx) {
    if (!ses().patClip) return;
    pushUndoFor(idx);
    const ymseq::Pattern p = *ses().patClip;
    edit([&](plugin::NonParamState& s) { s.seq.pastePattern(idx, p); });
}

// Right click on pattern button `slot` of the bank shown: Copy, Cut, Paste, Name, Colour.
void SeqWindow::patternMenu(int slot) {
    const int idx = proj().viewBank * ymseq::kBankSize + slot;
    std::vector<MenuItem> items;
    auto add = [&](std::string label, std::function<void()> fn) {
        MenuItem m;
        m.label = std::move(label);
        m.pick = std::move(fn);
        items.push_back(std::move(m));
    };
    add("Copy", [this, idx] { patCopy(idx); });
    add("Cut", [this, idx] { patCut(idx); });
    add("Paste", [this, idx] { patPaste(idx); });
    items.push_back(MenuItem::separatorItem());
    const std::pair<const char*, int> tr[] = {{"+1 semitone", 1}, {"-1 semitone", -1}, {"+1 octave", 12},
                                              {"-1 octave", -12}};
    for (const auto& [label, n] : tr)
        add(label, [this, idx, semis = n] {
            pushUndoFor(idx);
            std::bitset<ymseq::kTracks> drums;
            for (int t = 0; t < ymseq::kTracks; ++t) {
                const int g = int(plugin::effectiveGenerator(m_.values_, t));
                drums.set(size_t(t), g == int(Generator::Digidrum) || g == int(Generator::Chipdrum));
            }
            edit([&](plugin::NonParamState& s) { s.seq.transposePattern(idx, semis, drums); });
        });
    items.push_back(MenuItem::separatorItem());
    patternLookItems(idx, items);
    MenuItem clip;  // the clip of the current track in it
    clip.label = "Clip name...";
    clip.tip = "The name of this pattern's clip on the current track, as in the Session: in this window's title, the "
               "Session's cell and the Sequencer's block";
    clip.disabled = !proj().used.test(size_t(idx));
    clip.why = "This pattern is not created yet";
    clip.pick = [this, idx] { clipNamePrompt(idx); };
    items.push_back(std::move(clip));
    popup(pats_[size_t(slot)], std::move(items), -1);
}

// The clip's name (Indus, 23/12/2026 04:46): the Session's, one undo step of its pattern.
void SeqWindow::clipNamePrompt(int idx) {
    if (idx < 0 || idx >= ymseq::kPatterns || !proj().used.test(size_t(idx))) return;
    const int t = cur();
    gemui::Alert::Spec spec;
    spec.lines = {{"Name of this clip (blank = none):"}};
    spec.promptButtons();
    spec.inputText = m_.sessionWindow().nameOf(t, idx);
    spec.inputChars = ymseq::Project::kClipNameMax;
    gemui::Alert::open(desk(), std::move(spec), [this, t, idx](int button, const std::string& text) {
        if (button == gemui::Alert::kPromptOk) m_.sessionWindow().setName(t, idx, text);
    });
}

void SeqWindow::patternLookItems(int idx, std::vector<MenuItem>& items) {
    MenuItem name;
    name.label = "Name...";
    name.pick = [this, idx] { patNamePrompt(idx); };
    items.push_back(std::move(name));
    const int cur = proj().patterns[size_t(std::clamp(idx, 0, ymseq::kPatterns - 1))].color;
    items.push_back(m_.colorMenu(cur, [this, idx](int k) { setPatternColor(idx, k); }));
}

void SeqWindow::patNamePrompt(int idx) {
    // 16 characters at most; empty: the pattern goes by its letter and number alone.
    if (idx < 0 || idx >= ymseq::kPatterns) return;
    gemui::Alert::Spec spec;
    spec.lines = {{"Name of this pattern (blank = none):"}};
    spec.promptButtons();
    spec.inputText = proj().patterns[size_t(idx)].name;
    spec.inputChars = ymseq::kPatternNameMax;
    gemui::Alert::open(desk(), std::move(spec), [this, idx](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        std::string name = text;
        while (!name.empty() && name.back() == ' ') name.pop_back();
        while (!name.empty() && name.front() == ' ') name.erase(name.begin());
        if (name.size() > size_t(ymseq::kPatternNameMax)) name.resize(size_t(ymseq::kPatternNameMax));
        if (proj().used.test(size_t(idx)) && proj().patterns[size_t(idx)].name == name) return;
        pushUndoFor(idx);
        edit([&](plugin::NonParamState& s) {
            s.seq.ensure(idx);
            s.seq.patterns[size_t(idx)].name = name;
        });
    });
}

// k: colour index (0 none); one undo step, nothing when the colour does not change.
void SeqWindow::setPatternColor(int idx, int k) {
    if (idx < 0 || idx >= ymseq::kPatterns) return;
    const auto c = uint8_t(std::clamp(k, 0, plugin::kTrackColors));
    if (proj().used.test(size_t(idx)) && proj().patterns[size_t(idx)].color == c) return;
    pushUndoFor(idx);
    edit([&](plugin::NonParamState& s) {
        s.seq.ensure(idx);
        s.seq.patterns[size_t(idx)].color = c;
    });
}

// ------------------------------------------------------------------------------------------- track actions

void SeqWindow::clearLaneAsk() {
    // seqClear: track already empty, nothing to confirm.
    auto clearLane = [this] {
        pushUndo();
        editLane([](ymseq::LaneEditor& ed, ymseq::Lane&) {
            ed.clear();
            return true;
        });
        grid_.clearNoteSel();
        grid_.clearRect();
    };
    bool has = false;
    {
        ymseq::Lane copy = lane();
        has = ymseq::LaneEditor(copy, context()).hasNotes();
    }
    if (!has) {
        clearLane();
        return;
    }
    const std::string& n = st().trackNames[size_t(cur())];
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Clear track " + std::to_string(cur() + 1) + (n.empty() ? "" : " \"" + n + "\"") + "?"},
                  {"All its notes and settings will be lost."}};
    spec.confirmButtons();  // #confirmWin: Cancel by default, Enter and Escape cancel
    gemui::Alert::open(desk(), std::move(spec), [clearLane](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk) clearLane();
    });
}

void SeqWindow::transposeLane(int semis) {
    // transposeLane: a note selection wins; drums: fixed slots; all or nothing.
    std::vector<ymseq::SelKey> keys = grid_.noteSel();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        if (ed.transposeSel(keys, semis)) return true;
        if (drum()) return false;
        return ed.transpose(semis);
    });
}

void SeqWindow::rotateLane(int dir) {
    // rotateLane: a note selection wins over the track (the keys follow the notes).
    std::vector<ymseq::SelKey> keys = grid_.noteSel();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        if (ed.shiftSel(keys, dir)) return true;
        ed.rotate(dir);
        return true;
    });
    grid_.setNoteSel(std::move(keys));
}

int SeqWindow::noteUnderCursor() const {
    // editTargetNote: note under the edit cursor (melodic only).
    if (drum()) return -1;
    ymseq::Lane copy = lane();
    const ymseq::LaneEditor ed(copy, context());
    const int row = cursorRowOff(), c = ses().curStep;  // the row drawn, folded or not (53)
    if (copy.pat[size_t(c)] >= 0 && ed.relNote(c) == row) return c;
    const int s = ed.noteStart(c);
    return s >= 0 && ed.relNote(s) == row ? s : -1;
}

// What Cut/Copy/Paste target, in order of priority: the box, the block of steps, then the note under the cursor.
SeqWindow::CutState SeqWindow::cutState() const {
    using Clip = EditorSession::GridClip;
    CutState c;
    if (grid_.hasRect()) {
        c.cut = true;
        c.what = "Selection";
        c.paste = ses().rectClip.has_value();
        return c;
    }
    if (grid_.hasBlock()) {
        c.cut = true;
        c.what = "Block";
        c.paste = ses().blockClip.has_value();
        return c;
    }
    c.cut = noteUnderCursor() >= 0;
    c.what = "Note";
    // At the cursor, the clipboard filled last; a note or a box is not pasted on a drum track.
    switch (ses().lastGridClip) {
    case Clip::Rect: c.paste = !drum() && ses().rectClip.has_value(); break;
    case Clip::Block: c.paste = ses().blockClip.has_value(); break;
    default: c.paste = !drum() && ses().noteClip.has_value(); break;
    }
    return c;
}

// Edit > Cut/Copy/Paste and ^X ^C ^V: on the box, else the block, else the note under the cursor; Paste without a
// selection uses the clipboard filled last (lastGridClip).
void SeqWindow::editClip(int act) {
    using Clip = EditorSession::GridClip;
    if (grid_.hasRect()) {  // rectangular selection
        if (act == 2) {
            rectPaste();
        } else {
            rectCopy(act == 1);
            ses().lastGridClip = Clip::Rect;
        }
    } else if (grid_.hasBlock()) {  // block of steps, as the menu of the block
        if (act == 2) {
            if (ses().blockClip) blockPaste(grid_.blockLo());
        } else {
            blockCopy(act == 1);
            ses().lastGridClip = Clip::Block;
        }
    } else if (act == 2) {
        // Without a selection: the clipboard filled last, at the cursor.
        const int at = ses().curStep;
        if (ses().lastGridClip == Clip::Rect && ses().rectClip && !drum()) {
            pushUndo();
            const std::vector<ymseq::RectNote> clip = *ses().rectClip;
            editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
                ed.rectPaste({at, at, 0, 0}, clip);
                return true;
            });
        } else if (ses().lastGridClip == Clip::Block && ses().blockClip) {
            blockPaste(at);
        } else {
            pasteNote(at, cursorRowOff());
        }
    } else if (const int s = noteUnderCursor(); s >= 0) {
        copyNote(s, act == 1);
        ses().lastGridClip = Clip::Note;
    }
    refreshClips();
}

void SeqWindow::selectAll() {
    const int n = std::max(1, length());
    grid_.clearSelections();
    grid_.selTrack_ = cur();  // the selection belongs to this track
    if (drum()) {
        grid_.setBlock(0, n - 1);
        return;
    }
    // The box spans the steps of the track and the rows of its lowest and highest notes, chord voices included, and
    // goes on to the end of a note held beyond the last step: the box takes only the notes it covers whole.
    ymseq::Lane copy = lane();
    const ymseq::LaneEditor ed(copy, context());
    int lo = std::numeric_limits<int>::max(), hi = std::numeric_limits<int>::min();
    for (int s = 0; s < n; ++s) {
        if (copy.pat[size_t(s)] >= 0) {
            lo = std::min(lo, ed.relNote(s));
            hi = std::max(hi, ed.relNote(s));
        }
        for (int v = 2; v <= ymseq::kPolyMax; ++v)
            if (const auto r = ed.voiceRow(s, v)) {
                lo = std::min(lo, *r);
                hi = std::max(hi, *r);
            }
    }
    if (lo > hi) {
        grid_.refresh();
        return;
    }
    int end = n - 1;
    for (const ymseq::RectNote& note : ed.rectNotes({0, ymseq::kSteps - 1, lo, hi}))
        if (note.s < n) end = std::max(end, note.s + note.len - 1);
    grid_.rect_ = SeqGrid::RectSel{0, end, lo, hi};
    grid_.refresh();
}

// The note at step s into the note clipboard; cut also removes it (one undo step).
void SeqWindow::copyNote(int s, bool cut) {
    ymseq::Lane copy = lane();
    ses().noteClip = ymseq::LaneEditor(copy, context()).copyNoteAt(s);
    if (cut) {
        pushUndo();
        editLane([s](ymseq::LaneEditor& ed, ymseq::Lane&) {
            ed.cutNoteAt(s);
            return true;
        });
    }
    refreshClips();
}

bool SeqWindow::pasteNote(int s, int row) {
    // Deviation: not on a drum track, whose rows are instruments and whose ties are HLD (Edit > Paste wrote a
    // hit there and held the steps that followed; Ctrl+V was already refused).
    if (!ses().noteClip || drum() || s < 0 || s >= length()) return false;
    pushUndo();
    armChan();
    const ymseq::NoteClip clip = *ses().noteClip;
    return editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.pasteNoteAt(s, row, clip); });
}

// The notes of the box, steps made relative to its first step, into the box clipboard.
void SeqWindow::rectCopy(bool cut) {
    if (!grid_.hasRect()) return;
    const ymseq::RectBounds r = grid_.rectBounds();
    ymseq::Lane copy = lane();
    std::vector<ymseq::RectNote> notes = ymseq::LaneEditor(copy, context()).rectNotes(r);
    for (auto& n : notes) n.s -= r.a;
    ses().rectClip = std::move(notes);
    if (cut) {
        pushUndo();
        rectClear();
    }
    refreshClips();
}

void SeqWindow::rectClear() {
    const ymseq::RectBounds r = grid_.rectBounds();
    editLane([r](ymseq::LaneEditor& ed, ymseq::Lane&) {
        ed.rectClear(r);
        return true;
    });
}

void SeqWindow::rectPaste() {
    if (!grid_.hasRect() || !ses().rectClip) return;
    pushUndo();
    const ymseq::RectBounds r = grid_.rectBounds();
    const std::vector<ymseq::RectNote> clip = *ses().rectClip;
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        ed.rectPaste(r, clip);
        return true;
    });
}

// Arrow keys on a box: its notes moved by ds steps and dr rows (one undo step).
void SeqWindow::rectMove(int ds, int dr) {
    if (!grid_.hasRect()) return;
    ymseq::RectBounds r = grid_.rectBounds();
    // Outside the pattern: nothing is done, not even an undo step.
    {
        ymseq::Lane copy = lane();
        ymseq::RectBounds probe = r;
        if (!ymseq::LaneEditor(copy, context()).rectMove(probe, ds, dr)) return;
    }
    pushUndo();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.rectMove(r, ds, dr); });
    grid_.rect_ = SeqGrid::RectSel{r.a, r.b, r.r1, r.r2};  // the box follows the notes (Snap can take them further)
    grid_.repaint();
}

// Block of steps: copied (every row, or the one control row it is limited to), cleared, or pasted at step `at`.
void SeqWindow::blockCopy(bool cut) {
    if (!grid_.hasBlock()) return;
    std::optional<ymseq::Row> row;
    if (grid_.blockRow()) row = laneRow(*grid_.blockRow());
    ymseq::Lane copy = lane();
    ses().blockClip = ymseq::LaneEditor(copy, context()).blockCopy(grid_.blockLo(), grid_.blockHi(), row);
    if (cut) blockClear();
}

void SeqWindow::blockClear() {
    if (!grid_.hasBlock()) return;
    pushUndo();
    std::optional<ymseq::Row> row;
    if (grid_.blockRow()) row = laneRow(*grid_.blockRow());
    const int a = grid_.blockLo(), b = grid_.blockHi();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        ed.blockClear(a, b, row);
        return true;
    });
}

void SeqWindow::blockPaste(int at) {
    if (!ses().blockClip) return;
    pushUndo();
    const ymseq::BlockClip clip = *ses().blockClip;
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        ed.blockPaste(at, clip);
        return true;
    });
    grid_.setBlock(at, std::min(length() - 1, at + clip.n - 1));
}

void SeqWindow::blockRepeat() {
    // Repeat to the end (Indus, 12/11/2026 18:53): the block again and again after it, every row.
    if (!grid_.hasBlock()) return;
    const int a = grid_.blockLo(), b = grid_.blockHi();
    if (b + 1 >= length()) return;
    pushUndo();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ymseq::blockRepeat(ed, a, b); });
}

namespace {
uint32_t drawSeed(uint32_t& seed, double now) {
    // A new draw each time: the clock, then the seed moves on (a test sets it to repeat a draw).
    seed = seed ? seed * 1664525u + 1013904223u : uint32_t(now * 1000.0) ^ 0x9E3779B9u;
    return seed;
}
}  // namespace

void SeqWindow::blockMutate() {
    // Mutate: a note in four moves a degree of the Scale or changes its VOL.
    const int a = grid_.hasBlock() ? grid_.blockLo() : 0, b = grid_.hasBlock() ? grid_.blockHi() : length() - 1;
    const uint32_t seed = drawSeed(seed_, m_.nowMs_);
    ymseq::Lane copy = lane();
    ymseq::LaneEditor probe(copy, context());
    if (!ymseq::blockMutate(probe, a, b, seed)) return;  // nothing drawn: no undo step
    pushUndo();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) { return ymseq::blockMutate(ed, a, b, seed); });
}

void SeqWindow::blockRandom(int density) {
    // Random notes: notes of the Scale within the track's octave, density % of the steps.
    const int a = grid_.hasBlock() ? grid_.blockLo() : 0, b = grid_.hasBlock() ? grid_.blockHi() : length() - 1;
    const uint32_t seed = drawSeed(seed_, m_.nowMs_);
    pushUndo();
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane&) {
        ymseq::blockRandom(ed, a, b, density, seed);
        return true;
    });
}

// The split or join is tried on a copy first, so that an impossible one leaves no undo step.
void SeqWindow::splitNote(int s, int at) {
    ymseq::Lane copy = lane();
    if (!ymseq::LaneEditor(copy, context()).splitNote(s, at)) return;  // nothing to split: no undo step
    pushUndo();
    editLane([s, at](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.splitNote(s, at); });
}

void SeqWindow::joinNote(int s) {
    ymseq::Lane copy = lane();
    if (!ymseq::LaneEditor(copy, context()).canJoin(s)) return;
    pushUndo();
    editLane([s](ymseq::LaneEditor& ed, ymseq::Lane&) { return ed.joinNote(s); });
}

void SeqWindow::setNoteLen(int s, int n) {
    editLane([s, n](ymseq::LaneEditor& ed, ymseq::Lane&) {
        ed.setNoteLen(s, n);
        return true;
    });
}

// ------------------------------------------------------------------------------------------- entry

bool SeqWindow::stepRecord(int note, int velocity) {
    // Writing at the cursor, then advance (step entry, window open).
    if (!ses().stepRec || !isOpen() || m_.noteTo_ == 3) return false;  // a keyboard of another window
    if (m_.iv(Global::Velocity) == 2) velocity = 127;  // Velocity Off: VOL stays 15
    armChan();
    pushUndo();
    const int s = ses().curStep;
    const int ins = m_.writeIns(cur());  // Write INS
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        ed.recordAt(s, note, velocity, m_.velocitySubtracts(cur()));
        if (ins) l.ins[size_t(s)] = uint16_t(ins);
        return true;
    });
    ses().curStep = (s + 1) % std::max(1, length());
    ensureVisible();
    grid_.refresh();
    return true;
}

void SeqWindow::hostChanged() {
    if (visible()) grid_.refresh();
}

void SeqWindow::recordNote(int note, int velocity) {
    // The Tracker in front, in Edit mode: it writes at its cursor, or, playing with Rec armed, leaves the note
    // to the recording below, at the line played.
    const bool tracker = m_.tracker_.takesInput();
    if (m_.tracker_.recordNote(note, velocity)) return;
    if (m_.iv(Global::Velocity) == 2) velocity = 127;  // Velocity Off: VOL stays 15
    // Step entry first; otherwise, while playing with Rec armed, the note is written at the played step.
    if (!tracker && stepRecord(note, velocity)) return;
    if (!(ses().record || hostRec_) || !playing_ || recStep_ < 0) {  // Capture host
        if (!tracker && !ses().record && !hostRec_) captureNote(note, velocity);  // kept for Capture
        return;
    }
    armChan();
    pushUndo();
    const int s = recStep_, t = cur(), p = proj().current;
    const bool hit = drum(), poly = chordsPlay(), monoChord = mono() && !mode3();
    // A key pressed while others recorded on the track are held, or with those written at this step, joins them as a
    // chord voice where the track plays chords. On a Monophonic track, the keys played together are all written
    // too, their chord voices greyed until the track is Polyphonic again, but a key pressed later ends the held note
    // there. In the 3-voice modes it is the only note: the held one ends here.
    bool chord = false;
    for (RecNote& r : recNotes_) {
        if (r.track != t || r.pattern != p || !(r.abs == recAbs_ || (r.held && !r.hit))) continue;
        if (poly || (monoChord && r.abs == recAbs_)) {
            chord = true;
            continue;
        }
        if (r.held && !r.hit) recordLength(r, int(recAbs_ - r.abs));
        r.held = false;
    }
    // The notes written at this step before this pass are replaced, its chord voices included, greyed or not; the
    // keys of this pass at the step join the first one. A drum track keeps its other hits.
    const bool fresh = !hit && std::none_of(recNotes_.begin(), recNotes_.end(), [&](const RecNote& r) {
        return r.track == t && r.pattern == p && r.step == s && r.abs == recAbs_;
    });
    int voice = 1, demoted = 0;
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        if (fresh) {
            for (int v = 2; v <= ymseq::kPolyMax; ++v) ed.delVoiceAt(s, v);
            if (chord && l.pat[size_t(s)] >= 0)  // the key joins a held note: the root of the step goes too
                for (int k = 0, n = ed.noteLenAt(s); k < n; ++k) {
                    l.pat[size_t(s + k)] = -1;
                    l.oct[size_t(s + k)] = 0;
                    l.tie[size_t(s + k)] = 0;
                }
        }
        if (chord) {
            voice = ed.recordVoiceAt(s, note);
            // Monophonic: the lowest key of the chord is the root, the note heard and drawn in black.
            if (voice > 1 && !poly && !hit && l.pat[size_t(s)] >= 0) {
                const int root = ed.relNote(s);
                const std::optional<int> row = ed.voiceRow(s, voice);
                if (row && *row < root && ed.promoteVoice(s, {s, voice})) {
                    demoted = ed.voiceAt(s, root);
                    voice = 1;
                }
            }
            return voice != 0;
        }
        ed.recordAt(s, note, velocity, m_.velocitySubtracts(cur()));
        if (const int ins = m_.writeIns(cur())) l.ins[size_t(s)] = uint16_t(ins);  // Write INS
        if (!hit) ed.setNoteLen(s, 1);  // its hold follows the key, not that of the note it replaces
        return true;
    });
    if (!voice) return;  // the eight voices of the step are taken
    if (demoted)  // the former root, now a chord voice, still follows its key
        for (RecNote& r : recNotes_)
            if (r.track == t && r.pattern == p && r.step == s && r.voice == 1) r.voice = demoted;
    RecNote r;
    r.note = note;
    r.track = t;
    r.pattern = p;
    r.step = s;
    r.voice = voice;
    r.abs = recAbs_;
    r.phase = recPhase();
    r.hit = hit;
    recNotes_.push_back(r);
}

// Key released while recording: the note it wrote keeps the time it was held.
void SeqWindow::recordRelease(int note) {
    m_.tracker_.recordRelease(note);  // the end of a chord typed in the Tracker
    captureRelease(note);
    // Length: the time held, rounded to the nearest step, one at least.
    for (RecNote& r : recNotes_) {
        if (!r.held || r.note != note) continue;
        r.held = false;
        if (!r.hit) recordLength(r, int(std::lround(double(recAbs_ - r.abs) + recPhase() - r.phase)));
    }
}

double SeqWindow::recPhase() const noexcept {
    if (recStepMs_ <= 0) return 0;
    return std::clamp((m_.nowMs_ - recStepAt_) / recStepMs_, 0.0, 0.99);
}

void SeqWindow::recordClock(const ymengine::Engine::SeqStatus& s) {
    // Length of a step measured between the steps seen (several at once when they are shorter than a frame).
    const int64_t abs = playing_ ? s.stepAbs : -1;
    if (abs == recAbs_) return;
    const int64_t k = abs - recAbs_;
    if (recAbs_ >= 0 && abs >= 0 && k >= 1 && k <= 16) {
        const double d = (m_.nowMs_ - recStepAt_) / double(k);
        recStepMs_ = recStepMs_ > 0 ? recStepMs_ + (d - recStepMs_) * 0.25 : d;
    }
    recAbs_ = abs;
    recStepAt_ = m_.nowMs_;
}

// At each status: the notes whose keys are still held are lengthened to the step played.
void SeqWindow::recordHold() {
    const bool on = playing_ && (ses().record || m_.hostCapture_) && recAbs_ >= 0;  // Capture host
    for (RecNote& r : recNotes_) {
        if (!r.held || r.hit) continue;
        // The note stops following its key when recording stops, or the track or the pattern changes.
        if (!on || r.track != cur() || r.pattern != proj().current || recAbs_ < r.abs) {
            r.held = false;
            continue;
        }
        recordLength(r, int(recAbs_ - r.abs) + 1);  // up to the played step
    }
    std::erase_if(recNotes_, [&](const RecNote& r) { return !on || (!r.held && r.abs != recAbs_); });
}

// ------------------------------------------------------------------------------------------- capture

// Indus, 12/12/2026 23:06 (lot 3, P11): the notes played without Rec, kept to be written afterwards, as Live's Capture
// MIDI. Playing: those of the current track's last loop (its length in steps), at the step played; stopped: the last
// 64, a step apart (those within 50 ms of each other a chord).
void SeqWindow::captureNote(int note, int velocity) {
    CapNote c;
    c.note = note;
    c.velocity = velocity;
    c.track = cur();
    c.pattern = proj().current;
    c.step = playing_ ? recStep_ : -1;
    c.abs = playing_ ? recAbs_ : -1;
    c.ms = m_.nowMs_;
    // Another track, pattern, or playing where it was stopped (or the reverse): the notes kept before are dropped.
    if (!capNotes_.empty()) {
        const CapNote& b = capNotes_.back();
        if (b.track != c.track || b.pattern != c.pattern || (b.step < 0) != (c.step < 0)) capNotes_.clear();
    }
    if (c.step >= 0) {
        const int64_t loop = std::max(1, length());
        std::erase_if(capNotes_, [&](const CapNote& o) { return o.abs < c.abs - loop + 1; });
    } else if (capNotes_.size() >= 64) {
        capNotes_.erase(capNotes_.begin());
    }
    capNotes_.push_back(c);
}

void SeqWindow::captureRelease(int note) {
    for (CapNote& c : capNotes_)
        if (c.note == note && c.len < 0)
            c.len = c.step >= 0 ? int(std::max<int64_t>(1, recAbs_ - c.abs)) : 1;
}

bool SeqWindow::capture() {
    std::vector<CapNote> notes;
    for (const CapNote& c : capNotes_)
        if (c.track == cur() && c.pattern == proj().current) notes.push_back(c);
    if (notes.empty()) return false;
    // Stopped: a step each, from the first step; the notes played within 50 ms of the one before on its step.
    if (notes.front().step < 0) {
        int s = -1;
        double at = -1e9;
        for (CapNote& c : notes) {
            if (c.ms - at > 50) ++s;
            at = c.ms;
            c.step = s % std::max(1, length());
            c.len = 1;
        }
    }
    armChan();
    pushUndo();
    const bool hit = drum();
    const int len = std::max(1, length());
    editLane([&](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        std::vector<int> used;  // the steps written by this capture: a second note there joins as a chord voice
        for (const CapNote& c : notes) {
            const int s = std::clamp(c.step, 0, len - 1);
            if (!hit && std::find(used.begin(), used.end(), s) != used.end()) {
                ed.recordVoiceAt(s, c.note);
                continue;
            }
            ed.recordAt(s, c.note, m_.iv(Global::Velocity) == 2 ? 127 : c.velocity, m_.velocitySubtracts(cur()));
            if (const int ins = m_.writeIns(cur())) l.ins[size_t(s)] = uint16_t(ins);
            if (!hit) ed.setNoteLen(s, std::clamp(c.len < 0 ? 1 : c.len, 1, len - s));
            used.push_back(s);
        }
        return true;
    });
    capNotes_.clear();
    grid_.refresh();
    return true;
}

void SeqWindow::toggleStepRec() {
    ses().stepRec = !ses().stepRec;
    refreshControls();
    m_.tracker_.refresh();
}

double SeqWindow::tempo() const {
    // As the BPM slider shows it, from the state (the slider of a closed window is not refreshed).
    const ymengine::SeqClock clock = m_.seqClock();
    const bool ticksRun = st().global.timing == ymengine::SeqTiming::Ticks && clock != ymengine::SeqClock::Midi &&
                          clock != ymengine::SeqClock::Host;
    return ticksRun ? std::clamp(tempoShown().bpm, bpm_.min(), bpm_.max()) : double(m_.pv(Global::FreeTempo));
}

// Writes length n (clamped to the end of the track) to a recorded note still in place; the track and pattern must not
// have changed.
void SeqWindow::recordLength(RecNote& r, int n) {
    if (r.track != cur() || r.pattern != proj().current) return;
    n = std::clamp(n, 1, std::max(1, length() - r.step));  // up to the end of the track
    if (n == r.len) return;
    r.len = n;
    const RecNote at = r;
    editLane([&at, n](ymseq::LaneEditor& ed, ymseq::Lane& l) {
        if (l.vp(at.voice, at.step) < 0) return false;  // taken away meanwhile
        if (at.voice == 1)
            ed.setNoteLen(at.step, n);
        else
            ed.setVoiceLen(at.step, at.voice, n);
        return true;
    });
}

// ------------------------------------------------------------------------------------------- keyboard

bool SeqWindow::clipKey(const gemui::KeyEvent& e) {
    // Window in front (Indus, 28/10/2026 02:09): ^A selects every note, ^C ^X ^V act on the box, the block of
    // steps or the note under the cursor, like Edit > Cut, Copy, Paste. Shift + ^ is left to the generators.
    if (!e.mods.ctrl || e.mods.shift || e.mods.alt) return false;
    // Letter of the key: its code when the host gives one, else the character typed, in capitals.
    const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
    switch (c) {
    case 'A': selectAll(); return true;
    case 'C': editClip(0); return true;
    case 'X': editClip(1); return true;
    case 'V': editClip(2); return true;
    case 'D': duplicateNotes(); return true;  // Ctrl+D duplicates the scope
    default: return false;
    }
}

bool SeqWindow::noteKey(const gemui::KeyEvent& e) {
    // Note under the cursor (window in front, no rectangular selection, melodic track).
    const int s = noteUnderCursor();
    if (e.mods.ctrl) return false;  // ^C ^X ^V: clipKey
    // Letter of the key: its code when the host gives one, else the character typed, in capitals.
    const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
    if (s < 0 || e.key != Key::Character) return false;
    ymseq::Lane copy = lane();
    const int len = ymseq::LaneEditor(copy, context()).noteLenAt(s);
    switch (e.ch) {
    case ']':  // lengthen by one step
        pushUndo();
        setNoteLen(s, len + 1);
        return true;
    case '[':  // shorten by one step
        pushUndo();
        setNoteLen(s, len - 1);
        return true;
    case '\\':  // split at the cursor
        splitNote(s, ses().curStep);
        return true;
    default: break;
    }
    if (c == 'J') {  // weld to the next note
        joinNote(s);
        return true;
    }
    return false;
}

// Box on the grid: arrows move it (Shift+Up/Down an octave), Delete clears it, Escape drops it.
bool SeqWindow::rectKey(const gemui::KeyEvent& e) {
    if (e.mods.ctrl) return false;  // ^C ^X ^V: clipKey
    switch (e.key) {
    case Key::Left: rectMove(-1, 0); return true;
    case Key::Right: rectMove(1, 0); return true;
    case Key::Up: rectMove(0, e.mods.shift ? 12 : 1); return true;
    case Key::Down: rectMove(0, e.mods.shift ? -12 : -1); return true;
    case Key::Delete:
    case Key::Backspace:
        pushUndo();
        rectClear();
        return true;
    case Key::Escape: grid_.clearRect(); return true;
    default: return false;
    }
}

// Edit cursor (session curStep/curRow): arrows move it (wrapping at the track's length; Shift+Left/Right is left to the
// change of track), Enter writes the note of the cursor's row or removes it when it is there, Delete and Backspace
// clear the step. Each change is one undo step.
bool SeqWindow::cursorKey(const gemui::KeyEvent& e) {
    EditorSession& s = ses();
    const int n = std::max(1, length());
    const bool dr = drum();
    switch (e.key) {
    case Key::Left:
    case Key::Right:
        if (e.mods.shift) return false;  // Shift: change channel
        s.curStep = mod(s.curStep + (e.key == Key::Right ? 1 : n - 1), n);
        ensureVisible();
        grid_.refresh();
        return true;
    case Key::Up:
    case Key::Down: {
        const bool up = e.key == Key::Up;
        if (dr) {  // rows = instruments, no scrolling
            s.curRow = std::clamp(s.curRow + (up ? -1 : 1), 12 - 7, 12);
        } else {
            // The keys scroll the view only while its bottom note stays within 24 to 84, as in the prototype's keydown
            // handler (the scroll bar goes from 23 to 108).
            s.curRow += up ? -1 : 1;
            if (s.curRow < 0) {  // leaving through the top: the view moves up
                s.curRow = 0;
                if (s.viewAbsBase < 84) setViewBase(s.viewAbsBase + 1);
            } else if (s.curRow > topRow()) {
                s.curRow = topRow();
                if (s.viewAbsBase > 24) setViewBase(s.viewAbsBase - 1);
            }
        }
        grid_.refresh();
        if (euclidSync_) euclidSync_();
        return true;
    }
    case Key::Enter: {
        pushUndo();
        const int c = s.curStep;
        if (dr) s.curRow = std::clamp(s.curRow, 12 - 7, 12);  // the eight instruments
        const int off = dr ? 12 - s.curRow : cursorRowOff();
        bool wrote = false;
        editLane([&](ymseq::LaneEditor& ed, ymseq::Lane& l) {
            const bool same = l.pat[size_t(c)] >= 0 && (dr ? l.pat[size_t(c)] : ed.relNote(c)) == off;
            if (same && !dr) {  // already there: remove it, with its hold (the hold went to the note before)
                ed.cutNoteAt(c);
            } else if (same) {
                l.pat[size_t(c)] = -1;
                l.oct[size_t(c)] = 0;
            } else {
                if (dr) l.pat[size_t(c)] = int16_t(off);
                else ed.writeNoteAt(c, off);
                wrote = true;
            }
            return true;
        });
        if (wrote) previewStep(c);
        return true;
    }
    case Key::Delete:
    case Key::Backspace: {
        pushUndo();
        const int c = s.curStep;
        editLane([c](ymseq::LaneEditor&, ymseq::Lane& l) {
            l.clearStep(c);
            return true;
        });
        return true;
    }
    default: return false;
    }
}

// ------------------------------------------------------------------------------------------- order column

bool SeqWindow::orderShown() const {
    return m_.host_.preference("seqOrder", "1") == "1" &&
           (!proj().song.empty() || sessionMode() || !m_.host_.preference("seqColumn", "").empty());
}

bool SeqWindow::orderSession() const {
    const std::string v = m_.host_.preference("seqColumn", "");
    return v.empty() ? sessionMode() : v == "session";
}

// The title's menu, as the Tracker's: Song or Session, then how the Loops read (shared with the Tracker and
// the Session window).
void SeqWindow::orderMenu(const gemui::Rect& at) {
    std::vector<MenuItem> items;
    const bool ses = orderSession();
    const auto view = [&](const char* label, const char* value, bool on) {
        MenuItem it;
        it.label = label;
        it.marked = on;
        it.pick = [this, v = std::string(value)] {
            m_.host_.setPreference("seqColumn", v);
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
            m_.tracker().refresh();
            m_.sessionWindow().refresh();
        };
        items.push_back(std::move(it));
    };
    loops("Loops as in the Song window: Back2x1", "0", !arrows);
    loops("Loops with arrows: \u21912 x2", "1", arrows);
    gemui::MenuList::open(m_.desk_, std::move(items), -1,
                          gemui::Box{double(at.x), double(at.y), double(at.w), double(at.h)}, false);
}

// A click on an entry: the Song jumps there, as from the Tracker's column.
void SeqWindow::jumpEntry(int i) {
    const int n = proj().song.size();
    if (n == 0) return;
    orderPos_ = std::clamp(i, 0, n - 1);
    m_.tracker().jumpEntry(orderPos_);
    order_.repaint();
}

// The Session's squares: a column per track of the voice mode, as the Session window.
std::vector<int> SeqWindow::orderColumns() const {
    std::vector<int> out;
    for (int t = 0; t < std::clamp(m_.voices(), 1, ymseq::kTracks); ++t) out.push_back(t);
    return out;
}

std::string SeqWindow::orderColumnName(int t) const { return m_.trackName(t); }

// ------------------------------------------------------------------------------------------- captures, tests

// Rectangle of a control by its prototype id, empty when it is hidden (captures and tests).
std::optional<Rect> SeqWindow::rectOf(std::string_view id) const {
    if (!isOpen() || id == "bpmVal" || id == "swingVal") return std::nullopt;
    if (id == "seqTrProto") return trProto_.snapped();
    const gemui::Widget* w = widgetOf(id);
    return w && w->showing() ? std::optional<Rect>(w->bounds()) : std::nullopt;
}

// ------------------------------------------------------------------------------------------- Session
// Indus, 25/11/2026 09:17 (« Tu implémentes tout ce que tu as proposé »): the Piano Roll for Session, P1 to P6.

bool SeqWindow::sessionMode() const { return m_.session_.isOpen() || sessionOn_; }

void SeqWindow::sessionShown() {
    refresh();
    if (m_.tracker_.isOpen()) m_.tracker_.refresh();
}

bool SeqWindow::followsSession() const {
    return (isOpen() && ses().follow) || (m_.tracker_.isOpen() && ses().trackerFollow);
}

std::string SeqWindow::clipTitle() const {
    const int p = proj().current;
    if (std::string name = m_.sessionWindow().nameOf(cur(), p); !name.empty()) return name;
    return "Clip " + std::string(1, ymseq::bankLetter(p)) + std::to_string(p % ymseq::kBankSize + 1) + " - " +
           m_.trackName(cur());
}

void SeqWindow::sessionSelected(int track, int pattern) {
    // A cell of a pattern not created yet has nothing to edit: a double click (openCell) creates it.
    if (!isOpen() || pattern < 0 || pattern >= ymseq::kPatterns || !proj().used[size_t(pattern)]) return;
    if (track == cur() && pattern == proj().current) return;
    editClip(track, pattern);
}

void SeqWindow::editClip(int track, int pattern) {
    if (track < 0 || track >= m_.voices() || pattern < 0 || pattern >= ymseq::kPatterns) return;
    // P2 waits for the track's next clip: the one it plays now is not followed over the cell picked.
    followTrack_ = track;
    followClip_ = sessionOn_ ? sessionClips_[size_t(track)] : -2;
    if (track != cur()) m_.focusTrack(track);
    if (pattern != proj().current) {
        edit([pattern](plugin::NonParamState& s) { s.seq.viewBank = pattern / ymseq::kBankSize; });
        // Playing in the Session view, nothing is queued: the tracks play their clips, the pattern only changes the
        // one edited. Stopped: as a pick of the pattern's button. The arrangement playing (R-1.2): the track
        // focused only; a pick of a cell would queue its pattern in the player (« pattern made current, nothing
        // launched »). Claude's choice PROPOSED.
        if (playing_ && sessionOn_) m_.followPattern(pattern);
        else if (!playing_) selectPattern(pattern);
    }
    refresh();
}

int SeqWindow::adjacentClip(int dir) const {
    const ymseq::Project& pr = proj();
    const int t = cur(), step = dir < 0 ? -1 : 1;
    for (int p = pr.current + step; p >= 0 && p < ymseq::kPatterns; p += step) {
        const ymseq::Pattern& pt = pr.patterns[size_t(p)];
        if (pr.used[size_t(p)] && pt.lanes[size_t(t)] && pt.lane(t).hasNotes(std::max(1, pt.steps))) return p;
    }
    return -1;
}

void SeqWindow::setClipEnd(int n) {
    const int t = cur();
    // The pattern's length again (0) when the end is dragged back onto it.
    n = std::clamp(n, 0, ymseq::kSteps);
    if (n == steps() && proj().tracks[size_t(t)].division < 0) n = 0;
    if (proj().tracks[size_t(t)].length == n) return;
    if (!loopUndo_) {
        UndoEntry e;  // a Grid step with the polymetry, as the Polymetry window's
        e.kind = UndoEntry::Kind::Grid;
        e.polymetry = true;
        ses().undo.push(m_.undoEntryLike(e));
        loopUndo_ = grid_.loopDrag_ != 0;
    }
    const int res = resolution();
    edit([t, n, res](plugin::NonParamState& s) {
        s.seq.tracks[size_t(t)].length = n;
        s.tracks[size_t(t)].seq.length = n;
        // The phase stays inside the loop.
        int& ph = s.seq.tracks[size_t(t)].phase;
        ph = std::min(ph, std::max(0, s.seq.trackLength(t, res) - 1));
        s.tracks[size_t(t)].seq.phase = ph;
    });
}

// R-1.1: the right button in the step numbers, the pattern's length and no start again, in one undo step
// pushed only when something changes (setClipStart left the step to setClipEnd, which then pushed none).
void SeqWindow::resetClipLoop() {
    const ymseq::TrackSeq& ts = proj().tracks[size_t(cur())];
    if (ts.phase == 0 && ts.length == 0) return;
    UndoEntry e;
    e.kind = UndoEntry::Kind::Grid;
    e.polymetry = true;
    ses().undo.push(m_.undoEntryLike(e));
    loopUndo_ = true;
    setClipStart(0);
    setClipEnd(0);
    loopUndo_ = false;
}

void SeqWindow::setClipStart(int step) {
    const int t = cur();
    const int ph = std::clamp(step, 0, std::max(0, length() - 1));
    if (proj().tracks[size_t(t)].phase == ph) return;
    if (!loopUndo_) {
        UndoEntry e;
        e.kind = UndoEntry::Kind::Grid;
        e.polymetry = true;
        ses().undo.push(m_.undoEntryLike(e));
        loopUndo_ = grid_.loopDrag_ != 0;
    }
    edit([t, ph](plugin::NonParamState& s) {
        s.seq.tracks[size_t(t)].phase = ph;
        s.tracks[size_t(t)].seq.phase = ph;
    });
}

void SeqWindow::launchThisClip() { m_.session_.launchClip(cur(), proj().current); }

void SeqWindow::stopThisTrack() { m_.session_.stopTrack(cur()); }

void SeqWindow::toggleOverdub() {
    if (ses().record) {
        ses().record = false;
    } else {
        // The clip launched when the track does not play it (an empty one too: the notes recorded fill it); Rec
        // armed without Rec's own Play, which the launch makes when stopped.
        const int t = cur();
        if (!(sessionOn_ && sessionClips_[size_t(t)] == proj().current))
            m_.session_.launchClip(t, proj().current, true);
        ses().record = true;
    }
    refreshTransport();
    refreshClipButtons();
}

void SeqWindow::refreshClipButtons() {
    if (!sessionMode()) return;
    const int t = cur();
    const bool plays = sessionOn_ && sessionClips_[size_t(t)] == proj().current;
    clipLaunch_.setOn(plays);
    clipStop_.setEnabled(sessionOn_ && sessionClips_[size_t(t)] >= 0);
    clipRec_.setOn(ses().record);
}

const gemui::Widget* SeqWindow::widgetOf(std::string_view id) const {
    struct Named {
        std::string_view id;
        const gemui::Widget* w;
    };
    const Named named[] = {
        {"seqWin", this},         {"seqgrid", &grid_},    {"seqTr", &tr_},          {"seqStepRec", &stepRec_},
        {"seqClear", &clear_},    {"euclidBtn", &euclid_}, {"rotL", &rotL_},        {"rotR", &rotR_},
        {"trDn", &trDn_},         {"trUp", &trUp_},       {"trOctDn", &trOctDn_},   {"trOctUp", &trOctUp_},
        {"seqFollow", &follow_},  {"plenBtn", &plen_},    {"songMode", &song_},
        {"seqToTracker", &toTracker_}, {"seqCapture", &capture_}, {"seqSteps", &steps_},
        {"bpm", &bpm_},           {"seqTap", &tap_},      {"gate", &gate_},       {"seqGateAll", &gateAll_}, {"swing", &swing_},
        {"scaleRoot", &scaleRoot_}, {"scaleSel", &scaleSel_}, {"scaleSnap", &scaleSnap_}, {"seqSig", &sig_},
        {"seqReso", &reso_},      {"seqFig", &fig_},      {"seqChord", &chord_},    {"seqPolySel", &poly_},
        {"seqGhost", &ghost_},  {"seqKeys", &keysBtn_}, {"seqKbd", &keys_.kbd}, {"seqPads", &keys_.pads}, {"seqKbdOctDown", &keys_.octDown}, {"seqKbdOctUp", &keys_.octUp}, {"seqKbdOctv", &keys_.octv}, {"seqKbdLatch", &keys_.latch}, {"seqKbdLayer", &keys_.layer}, {"seqKbdMap", &keys_.kbdMap},    {"seqOver", &over_},    {"trPlay", &play_}, {"trPause", &pause_}, {"trRec", &rec_},
        {"trLoop", &loop_},       {"seqMetro", &metro_},  {"seqLaunch", &launch_}, {"overMap", &overMap_},
        {"seqTrack", &trackSel_}, {"seqMute", &mute_},  {"seqSolo", &solo_},
        {"seqInsOpen", &insOpen_}, {"seqInsNum", &insNum_},
        {"bpmVal", &bpmv_},       {"swingVal", &swingv_}, {"seqScroll", &scroll_},
        {"seqClipLaunch", &clipLaunch_}, {"seqClipStop", &clipStop_}, {"seqClipRec", &clipRec_},
    };
    for (const Named& n : named)
        if (n.id == id) return n.w;
    // The tools, seqTool0 (Move) to seqTool5 (Select).
    if (id.size() == 8 && id.substr(0, 7) == "seqTool" && id[7] >= '0' && id[7] < char('0' + int(tools_.size())))
        return &tools_[size_t(id[7] - '0')];
    return nullptr;
}

}  // namespace stym::pluginui
