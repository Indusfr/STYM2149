// STYM2149 — pluginui: Computer Keyboard window (#kbdWin of the prototype), playing from the computer keyboard
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Octave of the keys (Oct -, Oct +, from 0 to 9), notes held during an octave change (Keep, Follow), played range,
// drawing of a TKL keyboard and its numeric keypad (#tkl, #tklnum): keys that play a note (white, black), that
// change the octave (grey), shortcuts (light grey), keys without effect; held keys in halftone.
// The computer keyboard plays only while the window is open (kbdWinOn); closing it cuts on-screen playing.
//
// Keys: the prototype reads the physical position (KeyboardEvent.code); a plugin receives only the character.
// The layout chosen in Settings > Keyboard layout says which character each position carries; Auto takes the
// layout of the system keyboard (Host::keyboardLayout; QWERTY before). Positions and sizes: the
// prototype's CSS boxes at 100 % (window at 120, 120).
// Percussion track (Chipdrum, Digidrum): the eight keys of the middle row from A to K play pads 1 to 8 like the
// pads of the main window, engraved with their sound; the other note keys, the octave keys and the octave settings
// have no role.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;

// Effect of a computer keyboard key (physical codes of the prototype: CODEMAP, KeyZ, KeyX, KeyM, keypad).
struct KbdAction {
    enum class Kind { None, Note, OctDown, OctUp, Metro, Numpad } kind = Kind::None;
    int value = 0;  // Note: CODEMAP offset (0 = C, 17 = F of the next octave); Numpad: digit
};
// Layout: "auto", "qwerty", "azerty" or "qwertz" (kbdLayout preference).
KbdAction kbdAction(const gemui::KeyEvent& e, std::string_view layout);
// Tracker: the two rows of piano keys of the layout, semitones above the octave typed (bottom row Z S X D C
// V..., 0 to 16; top row Q 2 W 3 E R..., 12 to 28, QWERTY positions), kTrackerNoteOff for the key left of 2 (1, & in
// AZERTY) and the one left of 1 (`, ² in AZERTY): "===". -1: none of them.
inline constexpr int kTrackerNoteOff = 100;
int trackerNoteKey(const gemui::KeyEvent& e, std::string_view layout);
// Hexadecimal digit of a key (0-9, A-F, the keypad's digits, the digit row of AZERTY without Shift), -1 otherwise.
int trackerHexKey(const gemui::KeyEvent& e, std::string_view layout);

// #tkl and #tklnum: one key per cell, drawn and clicked here.
class TklDrawing : public gemui::Widget {
public:
    // Role of a key, which sets its colour: no role, white note (or pad), black note, octave key (Z, X), shortcut
    // (transport and edit), keypad digit choosing the octave.
    enum class Kind { Dead, Note, Sharp, Oct, Tr, OctNum };
    struct Key {
        std::string code;   // KeyboardEvent.code of the prototype
        gemui::Box box;     // CSS box (fractional), from the top left corner of the drawing
        Kind kind = Kind::Dead;
        std::string label, sub, tip;  // engraving (in the layout), role under it ("C#", "Oct -", "Kick"), tooltip
        bool nope = false;  // note out of the chip's range (B0 to C9)
        bool cur = false;   // keypad digit: current octave
        int offset = -1;    // CODEMAP offset (key that plays)
        int pad = -1;       // percussion track: pad played (0 to 7)
        int octave = -1;    // keypad digit: chosen octave
    };

    void setKeys(std::vector<Key> keys);  // replaces the drawing (KbdWindow::buildKeys)
    const std::vector<Key>& keys() const noexcept { return keys_; }
    const Key* key(std::string_view code) const noexcept;
    // Box of a key on the desktop (the drawing follows the moved window).
    gemui::Box keyBox(const Key& k) const noexcept;
    // Key held (manual hold: press, piano, MIDI) and played by the sequencer: halftone.
    void setDown(std::string_view code, bool down);
    void setSeqDown(const std::vector<std::string>& codes);
    void clearDown();
    bool down(std::string_view code) const;

    std::function<void(const Key&)> onPress;    // press (left button) on a playing, octave or keypad key
    std::function<void(const Key&)> onRelease;  // release of a playing key (or pointer moved out of the key)

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override { mouseUp({}); }  // the held note is released
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;
    std::string tipAt(gemui::Point p) const override;

private:
    const Key* keyAt(gemui::Point p) const noexcept;
    void paintKey(gemui::Painter& p, const Key& k) const;

    std::vector<Key> keys_;
    std::map<std::string, bool, std::less<>> down_, seqDown_;  // keys lit by hand (setDown) and by the sequencer
    std::string pressed_;  // playing key held with the mouse
};

// Legend square (.klg): 11 px, 2 px black line.
class LegendSwatch : public gemui::Widget {
public:
    void setFill(gemui::Color c) { fill_ = c; }
    void paint(gemui::Painter& p) override;

private:
    gemui::Color fill_ = gemui::colors::kWhite;
};

// The Computer Keyboard window, a member of MainWindow (message thread). MainWindow hands it the keys of the computer
// keyboard (notePressed, keyReleased) and the notes played elsewhere (light, lightSeq, lightSeqPads).
class KbdWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 120, kY = 120;  // #kbdWin: left 120, top 120

    explicit KbdWindow(MainWindow& main);

    // Opens the window in front of the others (openKbdWin).
    void show();
    // Octave, layout, held notes: reads everything again (buildTkl, refreshKbdOct).
    void refresh();
    // Open window under Auto: drawing rebuilt when the system's layout changes.
    void followLayout();

    // Keyboard playing (window open): CODEMAP key pressed (`offset`, already held: ignored) and released.
    void notePressed(int offset);
    void keyReleased(const gemui::KeyEvent& e);
    // Notes held on the keyboard transposed to the current octave (Follow only: retuneHeld).
    void retune();
    // Keys lit by a played note (piano, pads, MIDI: tklNote) and by the sequencer (tklNotes).
    void light(int note, bool on);
    void lightSeq(const std::vector<int>& notes);
    // Percussion track: pads played by the sequencer.
    void lightSeqPads(const std::vector<int>& pads);

    // Rectangle of a control by the prototype's id (captures, tests): "kbdWin", "kbdOctDn", "kbdOctUp", "kbdOctV",
    // "kbdHeldSel", "kbdRange", "tkl", "tklnum", or the code of a key ("KeyA", "Numpad3"...).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    const TklDrawing& drawing() const noexcept { return tkl_; }
    const gemui::Label& range() const noexcept { return range_; }

private:
    void build();      // creates the controls, the legend and the drawing
    void wire();       // octave buttons, Keep/Follow menu, clicks on the drawing; closing releases every note
    void layout();     // the octave row, the drawing at (14, 82) in the window, the legend; fits the window to them
    void buildKeys();  // makes every key of the drawing for the octave, layout and track kind of now
    std::string layoutName() const;  // the kbdLayout preference as chosen ("auto" included), for the title
    // Key of the drawing that plays `note` at the current octave (tklCodeOf); on a percussion track, the key of its
    // pad.
    std::string codeOf(int note) const;
    // 0: melodic track, 1: Chipdrum, 2: Digidrum (pads).
    int drumKind() const noexcept;
    // Percussion track: what the pad keys show (kind, empty Digidrum slots), to rebuild the drawing when it changes.
    // [0]: drumKind() (3: not built yet); [1 + i]: pad i of a Digidrum track (see padSignature).
    using PadSignature = std::array<uint16_t, 9>;
    PadSignature padSignature() const;

    MainWindow& m_;
    int mouseNote_ = -1;  // the note of the drawing's key held with the mouse, as played (72)
    Rule top_;  // 2 px border-top of .mixbody
    gemui::Label labOct_{"Octave"};
    gemui::Button octDn_{"-"}, octUp_{"+"};  // around "Octave 2"
    gemui::Label octV_{"Octave 2"};
    gemui::Label labHeld_{"Held notes"};
    gemui::Button heldSel_{"Keep"};
    gemui::Label range_{"", 12};
    TklDrawing tkl_;
    // Legend: square (white, black, grey, light grey) and 11 px text.
    std::array<LegendSwatch, 4> swatch_;
    std::array<gemui::Label, 4> legend_;
    // CODEMAP key held on the keyboard → played note (kbdHeld) and pad (-1: a note of the melodic keyboard).
    struct Held {
        int note = 0, pad = -1;
    };
    std::map<int, Held> held_;
    // Octave, pads (padSignature) and layout the drawing was built for: refresh() rebuilds it when one changes.
    int builtOct_ = -1;
    PadSignature builtPads_{3};
    std::string builtLayout_;
};

}  // namespace stym::pluginui
