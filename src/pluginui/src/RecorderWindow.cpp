// STYM2149 — pluginui: Recorder window (register recorder)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/RecorderWindow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "gemui/Alert.h"
#include "plugincore/Mapping.h"
#include "plugincore/Parameters.h"
#include "pluginui/Layout.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Face;
using gemui::Font;
using gemui::Rect;
using plugin::Global;
namespace colors = gemui::colors;

namespace {

constexpr double kPad = 8, kGap = 8;  // padding of the content and gap between the items of a row (px)

// Export row: YM6, SNDH and VBL dump.
constexpr std::array<plugin::RegisterFormat, 3> kExports = {plugin::RegisterFormat::Ym6, plugin::RegisterFormat::Sndh,
                                                            plugin::RegisterFormat::Vbl};
constexpr std::array<const char*, 3> kExportNames = {"YM6", "SNDH", "VBL"};
constexpr std::array<const char*, 3> kExportTips = {"Export the take as a compressed YM6 file",
                                                    "Export the take as an SNDH file for the Atari ST",
                                                    "Export the take as a VBL register dump (assembler source)"};

}  // namespace

// `frames` replay ticks at `hz` ticks per second, in hundredths of a second rounded to the nearest (64-bit: no
// overflow of frames × 100), then written m:ss.cc.
std::string RecorderWindow::duration(uint32_t frames, uint32_t hz) {
    const uint64_t cs = hz ? (uint64_t(frames) * 100 + hz / 2) / hz : 0;  // hundredths, rounded
    char buf[32];
    std::snprintf(buf, sizeof buf, "%u:%02u.%02u", unsigned(cs / 6000), unsigned(cs / 100 % 60), unsigned(cs % 100));
    return buf;
}

RecorderWindow::RecorderWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), 300, 90});  // provisional size: layout() sets the real one at the first refresh
}

void RecorderWindow::build() {
    setTitle("RECORDER");
    for (gemui::Label* l : {&hint_, &hint2_}) {
        l->setFace(Face::kSmall);
        l->setColor(colors::kHint);
    }
    chipSel_.setPopup(true);  // a GEM pop-up button, with its shadow
    chipSel_.setPadding(2, 6);
    rec_.setTip("Arm a take: it starts and stops with the host's playback (click again to stop)");
    clear_.setTip("Delete the take saved with the project");
    for (size_t k = 0; k < exports_.size(); ++k) {
        exports_[k].setText(kExportNames[k]);
        exports_[k].setTip(kExportTips[k]);
    }
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&status_, &hint_, &hint2_, &sep_, &labChip_, &chipSel_,
                                                                  &rec_, &clear_, &labTake_, &takev_,
                                                                  &labExport_, &exports_[0], &exports_[1], &exports_[2]})
        add(*w);
}

void RecorderWindow::wire() {
    onClose = [this] { m_.syncWindowButtons(); };
    // The chip of the next take: a pop-up of the chips of the Authentic mode.
    chipSel_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        for (int k = 0; k < m_.chips(); ++k) {
            gemui::MenuItem it;
            it.label = "Chip " + std::to_string(k + 1);
            it.pick = [this, k] {
                chip_ = k;
                refresh();
            };
            items.push_back(std::move(it));
        }
        m_.popup(chipSel_, std::move(items), chip_);
    };
    // Rec: idle, arms a take on the chosen chip; armed or rolling, stops it. The state is read back at once.
    rec_.onClick = [this] {
        if (m_.host_.recorder().state == Host::Recorder::State::Idle) m_.host_.armRecorder(chip_);
        else m_.host_.disarmRecorder();
        poll();
    };
    clear_.onClick = [this] { confirmClear(); };
    for (size_t k = 0; k < exports_.size(); ++k) exports_[k].onClick = [this, k] { m_.exportTakeFile(kExports[k]); };
}

void RecorderWindow::confirmClear() {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Delete the recorded take?"}, {"It cannot be undone."}};
    spec.confirmButtons("Delete");  // the safest choice (Cancel) is the default
    gemui::Alert::open(m_.desk_, std::move(spec), [this](int button, const std::string&) {
        if (button != gemui::Alert::kConfirmOk) return;
        m_.host_.clearRecording();
        poll();
    });
}

// The state is read at once so that refresh does not show the last one read before the window was closed.
void RecorderWindow::show() {
    open();
    last_ = m_.host_.recorder();
    refresh();
    m_.syncWindowButtons();
}

// Host::Recorder is a small value (state, chip, frames, take); the window is redrawn only when it changes.
void RecorderWindow::poll() {
    if (!isOpen()) return;
    const Host::Recorder r = m_.host_.recorder();
    if (r == last_) return;
    last_ = r;
    refresh();
}

// Maps the recorder state to the controls: the chip pop-up, the status line, Rec lit while armed or rolling, the take
// line, and Clear and the exports enabled only when a take is kept.
void RecorderWindow::refresh() {
    if (!isOpen()) return;
    using State = Host::Recorder::State;
    const Host::Recorder& r = last_;
    const bool regs = m_.mode3();
    const bool several = m_.chips() > 1;
    chip_ = std::clamp(chip_, 0, m_.chips() - 1);
    // Idle, the chip pop-up shows the choice for the next take; armed or rolling, the take's chip, locked.
    const int shown = r.state == State::Idle ? chip_ : r.chip;
    chipSel_.setText(std::to_string(shown + 1));
    chipSel_.setEnabled(r.state == State::Idle && several);
    chipSel_.setTip(several ? "Chip recorded by the next take" : "Several chips: Multi-PSG 2 to 16 only");
    // A take rolling is timed at the current replay rate (VBL Rate parameter); a kept take at its own (takeHz).
    const int vbl = int(plugin::vblHz(m_.values_));
    const char* who = m_.host_.standalone() ? "the sequencer plays" : "the host plays";
    std::string text;
    if (r.state == State::Rolling)
        text = "Recording chip " + std::to_string(r.chip + 1) + ": " + duration(r.frames, uint32_t(vbl)) + ", " +
               std::to_string(r.frames) + " frames.";
    else if (!regs)
        text = "16 to 64 ch have no YM registers: switch to Authentic 3ch or Multi-PSG.";
    else if (r.state == State::Armed)
        text = std::string("Armed: the take starts when ") + who + ".";
    else
        text = "Ready.";
    status_.setText(text);
    rec_.setOn(r.state != State::Idle);
    rec_.setEnabled(regs || r.state != State::Idle);  // in 16 to 64 ch, still able to stop a take armed before
    takev_.setText(r.takeFrames ? std::to_string(r.takeFrames) + " frames, " + duration(r.takeFrames, r.takeHz) +
                                      " at " + std::to_string(r.takeHz) + " Hz, chip " + std::to_string(r.takeChip + 1)
                                : std::string("none"));
    clear_.setEnabled(r.takeFrames > 0);
    for (Button& b : exports_) b.setEnabled(r.takeFrames > 0);
    layout();
}

// ------------------------------------------------------------------------------------------- layout

void RecorderWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // content (border 2, margin 4, padding 8)
    auto btn = [](Button& b) { return FlexItem{&b, b.naturalWidth(), double(b.naturalHeight())}; };
    auto lab = [](gemui::Label& l, double w = 0) { return FlexItem{&l, w > 0 ? w : l.naturalWidth(), 16}; };

    // Fixed width: the status text changes during the take without moving the window.
    const double col = std::max({364.0, hint_.naturalWidth(), hint2_.naturalWidth()});
    double y = oy + 32 + kPad;  // below the frame (6) and the title bar (26)
    status_.setBox({x, y, col, 16});
    y += 16 + 6;
    hint_.setBox({x, y, hint_.naturalWidth(), 12});
    y += 12;
    hint2_.setBox({x, y, hint2_.naturalWidth(), 12});
    y += 12 + 8;
    sep_.setBox({x - kPad, y, col + 2 * kPad, 2});
    y += 2 + 8;

    const double lw = std::max({Font::width("Chip", 14), Font::width("Take", 14), Font::width("Export", 14)});
    std::vector<FlexItem> ch = {lab(labChip_, lw), btn(chipSel_)};
    std::vector<FlexItem> act = {btn(rec_), btn(clear_)};
    act.front().marginLeft = 24;  // Rec and Clear on the chip row, set apart from the chip buttons
    for (FlexItem& f : act) ch.push_back(f);
    y += flexRow(x, y, col, ch, 4, false) + 6;
    std::vector<FlexItem> tk = {lab(labTake_, lw), lab(takev_)};
    y += flexRow(x, y, col, tk, kGap, false) + 6;
    std::vector<FlexItem> ex = {lab(labExport_, lw), btn(exports_[0]), btn(exports_[1]), btn(exports_[2])};
    y += flexRow(x, y, col, ex, 4, false);

    // Window: content, padding of 8, border and margin (6 on each side); placed again only when its size changes.
    const double w = col + 2 * kPad + 12;
    const double h = y + kPad + 6 - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    repaint();
}

// Ids of the header: "recYm6", "recSndh", "recVbl" for the exports in the order of kExports.
std::optional<Rect> RecorderWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "recWin") return bounds();
    if (id == "recChip") return chipSel_.bounds();
    if (id == "recRec") return rec_.bounds();
    if (id == "recClear") return clear_.bounds();
    for (size_t k = 0; k < exports_.size(); ++k)
        if (id == std::string("rec") + (k == 0 ? "Ym6" : k == 1 ? "Sndh" : "Vbl")) return exports_[k].bounds();
    return std::nullopt;
}

}  // namespace stym::pluginui
