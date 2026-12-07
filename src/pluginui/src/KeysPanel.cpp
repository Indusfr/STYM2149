// STYM2149 — pluginui: the on-screen keyboard or pads under the Piano Roll and the Tracker
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/KeysPanel.h"
#include "gemui/Language.h"

#include "pluginui/MainWindow.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace stym::pluginui {

KeysPanel::KeysPanel(MainWindow& main) : m_(main) {}

// Keys and pads play the focused track through the main window (velocity 127 for a mouse press); a right click opens
// the main window's track menu at the key or pad; the octave stays within 0 to 6, as the main window's.
void KeysPanel::wire() {
    kbd.onPress = [this](int note) { m_.press(note, 127, true); };
    kbd.onRelease = [this](int note) { m_.release(note); };
    kbd.onContext = [this](gemui::Point p) { m_.trackMenu(kbd.keyBoxAt(p)); };
    kbd.onBend = [this](int v) { m_.wheelBend(v); };
    kbd.onMod = [this](int v) { m_.wheelMod(v); };
    pads.onPress = [this](int pad) { m_.pressPad(pad); };
    pads.onRelease = [this](int pad) { m_.release(MainWindow::kPadNote + pad); };
    pads.onContext = [this](gemui::Point p) { m_.trackMenu(pads.padBoxAt(p)); };
    const auto shift = [this](int d) { m_.setBaseOctave(std::clamp(m_.baseOct_ + d, 0, 6)); };
    octDown.onClick = [shift] { shift(-1); };
    octUp.onClick = [shift] { shift(1); };
    kbd.onWheel = shift;
    octDown.setTip("Move the virtual keyboard one octave down (key Z)");
    octUp.setTip("Move the virtual keyboard one octave up (key X)");
    octv.setTip("Octaves shown on the virtual keyboard");
    // Through the main window's buttons: one state for the three keyboards.
    latch.onClick = [this] { m_.latchBtn_.onClick(); };
    layer.onClick = [this] { m_.layerBtn_.onClick(); };
    kbdMap.onClick = [this] { m_.kbdMap_.onClick(); };
    for (auto [l, b] : {std::pair{&labLatch, &latch}, std::pair{&labLayer, &layer}}) {
        b->setCheckLook(true);
        l->bind(*b);
    }
}

// Copies what the main window's keyboard and pads show: octave, note names, mod wheel, Latch and Layer, the 128 keys
// held, and the label, tooltip, empty state and lit state of each of the 8 pads.
void KeysPanel::sync() {
    const Keyboard& k = m_.kbd_;
    const Pads& pd = m_.pads_;
    kbd.setBaseOctave(k.baseOctave());
    octv.setText(octText());
    kbd.setNoteNames(k.noteNames());
    kbd.setMod(k.mod());
    latch.setOn(m_.latch_);
    layer.setOn(m_.layerBtn_.on());
    // Their tooltips: the main window's, set after this panel was wired (Indus, 22/11/2026 15:25).
    latch.setTip(m_.latchBtn_.tip());
    layer.setTip(m_.layerBtn_.tip());
    kbdMap.setTip(m_.kbdMap_.tip());
    labLatch.follow();
    labLayer.follow();
    for (int n = 0; n < 128; ++n) kbd.setHeld(n, k.held(n));
    std::array<std::string, 8> labels, tips;
    std::array<bool, 8> empty{};
    for (int i = 0; i < 8; ++i) {
        labels[size_t(i)] = pd.label(i);
        tips[size_t(i)] = pd.tip(i);
        empty[size_t(i)] = pd.empty(i);
        pads.setHeld(i, pd.held(i));
    }
    pads.setLabels(labels);
    pads.setTips(tips);
    pads.setEmpty(empty);
}

std::string KeysPanel::octText() const {
    // The octaves this keyboard draws, as the main window's "Oct 2-5".
    const int first = kbd.firstOctave();
    return gemui::uiString("Octave") + " " + std::to_string(first) + "-" +
           std::to_string(first + kbd.octavesShown() - 1);
}

int KeysPanel::place(int x, int top, int w, bool shown, int extraW) {
    const bool drum = m_.drumTrack();
    kbd.setVisible(shown && !drum);
    pads.setVisible(shown && drum);
    for (gemui::Widget* b : {static_cast<gemui::Widget*>(&octDown), static_cast<gemui::Widget*>(&octUp),
                             static_cast<gemui::Widget*>(&octv)})
        b->setVisible(shown && !drum);
    for (gemui::Widget* b : std::initializer_list<gemui::Widget*>{&labLatch, &latch, &labLayer, &layer, &kbdMap})
        b->setVisible(shown);
    if (!shown) return 0;
    // The keys as wide as at the window's minimum width; more of them in a wider one.
    // 28 white keys (four octaves) at the minimum width, the key width rounded to 1/64 px; 0: the 28 keys across.
    kbd.setKeyWidth(extraW > 0 ? std::round(double(w - extraW) / 28 * 64) / 64 : 0);
    kbd.setBox({double(x), double(top), double(w), double(kKbdH)});
    pads.setBox({double(x), double(top), double(w), double(kPadsH)});
    // As in the main window, 6 px under the keyboard: Latch, Layer, then [-] Octave 2-5 [+] 18 px further,
    // Computer keyboard at the right. At the same place under the pads, the window keeping its height.
    const double y = top + kKbdH + 6;
    double bx = x;
    // The text before its width: placed before the first sync, the label was 0 px wide until the octave changed.
    octv.setText(octText());
    octv.setRaw(true);
    // Latch and Layer: each its name then its check box, Layer 12 px further.
    for (gemui::Widget* b : std::initializer_list<gemui::Widget*>{&labLatch, &latch, &labLayer, &layer, &octDown, &octv,
                                                                   &octUp}) {
        if (b == &octDown) bx += 18;
        if (b == &labLayer) bx += 12;
        const auto* l = dynamic_cast<const gemui::Label*>(b);
        const bool name = b == &labLatch || b == &labLayer, box = b == &latch || b == &layer;
        const double bw = l     ? l->naturalWidth()
                          : box ? static_cast<gemui::Button*>(b)->naturalWidth()
                                : std::max(24.0, static_cast<gemui::Button*>(b)->naturalWidth());
        b->setBox({bx, y + (l ? 4 : 0), bw, l ? 16.0 : 24.0});
        bx += bw + (name ? 8 : 6);
    }
    const double mapW = kbdMap.naturalWidth();
    kbdMap.setBox({x + w - mapW, y, mapW, 24});
    return kKbdH + kOctH;
}

}  // namespace stym::pluginui
