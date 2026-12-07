// STYM2149 — pluginui: the on-screen keyboard or pads under the Piano Roll and the Tracker
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 12/11/2026 04:16-04:23: « ajouter, en option, le clavier piano ou du pad virtuel en bas du séquenceur et du
// tracker ». The main window's keyboard (with its wheels) or its eight pads on a percussion track, the same
// octave, names, labels and lit keys, playing the focused track as the main window's do. Shown by the window's Keys
// button, kept in the preferences for each window.
#pragma once
#include <string>

#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;

// Not a widget: a bundle of widgets that the sequencer (SeqWindow) and tracker (TrackerWindow) windows add to
// themselves (addTo), wire (wire), place under their toolbar (place) and keep in step with the main window at each
// refresh (sync). Every action is forwarded to MainWindow, so the main window's keyboard state (octave, latch, layer,
// held keys) is the only one. Message thread only.
class KeysPanel {
public:
    // kOctH: the row of Oct - / Oct + under the keyboard (Indus, 13/11/2026).
    // Heights in logical pixels: the piano keyboard, the eight pads (in place of the keyboard on a percussion track).
    static constexpr int kKbdH = 110, kPadsH = 56, kOctH = 30;
    explicit KeysPanel(MainWindow& main);

    Keyboard kbd;
    Pads pads;
    // The main window's Oct - / Oct + and its octaves shown, under the keyboard (not the pads); the wheel over the keys
    // does the same. The octave is the main window's, shared by the three keyboards.
    gemui::Button octDown{"-"}, octUp{"+"};  // around "Octave 2-5"
    gemui::Label octv;
    // The main window's Latch, Layer and Computer keyboard on the same row, the same state (Indus, 13/11/2026 13:17);
    // under the pads too, without the octaves.
    gemui::Button latch{"Latch"}, layer{"Layer"}, kbdMap{"Computer keyboard"};
    // Latch and Layer check boxes after their names, as in the main window (Indus, 22/11/2026).
    SwitchLabel labLatch{"Latch"}, labLayer{"Layer"};

    // Adds its widgets to the window.
    template <class W>
    void addTo(W& w) {
        w.add(kbd);
        w.add(pads);
        w.add(octDown);
        w.add(octUp);
        w.add(octv);
        w.add(labLatch);
        w.add(latch);
        w.add(labLayer);
        w.add(layer);
        w.add(kbdMap);
    }

    // The callbacks to the main window's playing.
    void wire();
    // As the main window shows them: percussion or not, octave, names, pad labels, keys and pads lit, the mod wheel.
    void sync();
    // Under the window's toolbar, at `top`, `w` wide: its height (0 when hidden), kKbdH + kOctH. `extraW`: the width
    // the window has beyond its minimum, where the keyboard shows more keys of the same width.
    int place(int x, int top, int w, bool shown, int extraW = 0);

private:
    std::string octText() const;  // "Octave 2-5": the octaves this keyboard draws, in the interface language

    MainWindow& m_;
};

}  // namespace stym::pluginui
