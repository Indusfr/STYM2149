// STYM2149 — pluginui: YM PLAYER window (#ymWin of the prototype)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/YmPlayerWindow.h"

#include <cmath>

#include "pluginui/MainWindow.h"

namespace stym::pluginui {

namespace {

constexpr double kPad = 8;  // padding of the content (px)

}  // namespace

// The panel (PlayerPanel, `false`: not the Player view's) owns every control; the window only adds them, gives them
// its content width (kW less the frame, 12, and the padding) and lays itself out when the panel asks (onLayout).
YmPlayerWindow::YmPlayerWindow(MainWindow& main) : m_(main), panel_(main, false) {
    setTitle("YM/MOD PLAYER");
    panel_.addTo(*this);
    panel_.setContentWidth(kW - 12 - 2 * kPad);
    panel_.onLayout = [this] { layout(); };
    panel_.onClose = [this] { close(); };
    // #ymClose: playback stops; the tune is forgotten (the prototype reopens it only by loading), unless the Player
    // view takes it (hide).
    onClose = [this] {
        panel_.setActive(false);
        if (!hiding_) m_.host_.ymClose();
    };
    place({double(kX), double(kY), double(kW), 100});  // provisional height: layout() sets the real one
}

// Nothing to show while no tune is loaded; the panel starts following the player once the window is open.
void YmPlayerWindow::show() {
    if (!m_.host_.ymPlayer().loaded) return;
    open();
    panel_.setActive(true);
}

// hiding_ tells onClose to keep the tune loaded.
void YmPlayerWindow::hide() {
    hiding_ = true;
    close();
    hiding_ = false;
}

// PlayerPanel::poll is true when the player state changed; a tune unloaded elsewhere closes the window.
void YmPlayerWindow::poll() {
    if (!isOpen()) return;
    if (panel_.poll() && !panel_.state().loaded) close();
}

// The panel's rows from the top of the content, the export options under them when shown, then the window's height
// fitted to them (its width is fixed).
void YmPlayerWindow::layout() {
    if (!isOpen()) return;
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // .mixbody content (border, padding 8)
    const double contentW = kW - 12 - 2 * kPad;
    double y = panel_.layoutPlayer(x, oy + 32 + kPad + 4, contentW);  // below the frame (6) and the title bar (26)
    // The export's options under them, in a frame across the content.
    if (panel_.exportShown()) y = panel_.layoutExport(x, y + 10, contentW);
    // Height: content, padding of 8, border and margin (6); the width stays kW.
    const double h = y + kPad + 6 - oy;
    if (std::abs(h - box().h) > 0.01) place({ox, oy, double(kW), h});
    repaint();
}

// "ymWin", or a panel id with the "ym" prefix taken off ("ymPlay" -> PlayerPanel's "Play").
std::optional<gemui::Rect> YmPlayerWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "ymWin") return bounds();
    if (id.substr(0, 2) != "ym") return std::nullopt;
    return panel_.rectOf(id.substr(2));
}

}  // namespace stym::pluginui
