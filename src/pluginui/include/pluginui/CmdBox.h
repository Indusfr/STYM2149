// STYM2149 — pluginui: box of the step commands (CMD row of the Piano Roll)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Tenth DAW test, items 121, 122 and 128: every command of the step in a list, one row each with
// its own value and an On/Off button (a GEM check box before the name, with the Tracker's code): Envelope Restart (Rxx: tick of the line), Ticks per Line (Sxx), Sync Mark (Zxx),
// then the effects of item 130: Volume Slide (Axy), Buzzer Slide (Bxy), Noise Slide (Nxy), Sample Offset
// (Oxx) and Fine Tune (Fxx, shown in cents). Eleventh DAW test: Arpeggio (Xyz) and Pitch Slide (Pxy) are retired
// (items 131 and 135, the ARP and SLD rows do it); Vibrato, BPM, Envelope Shape, Note Delay and Note Cut
// have rows of their own in the Piano Roll (VIB, BPM, ENV, DLY, CUT: items 132, 133 and 138 to 140).
// Twelfth DAW test: Envelope Restart goes to the ENV row, Sample Offset and Fine Tune to rows of their
// own, SMP and TUN (items 146, 152 and 153). A slide has a speed from 0 (stop) to 15 and an
// Up/Down button, which write xy: x0 up, 0y down (one slider over xy from 0 to 255 before). In 16
// channels, the button of the Buzzer and Noise slides is their Curve: a menu of Up, Down and the shapes of the CRV row,
// written as Kxx and Qxx with the slide; it shows the direction and the shape (Up, Down EXP). Unchecked, a
// row's slider, value and button are greyed. Cancel is the default button (bold border, Enter and Escape); OK writes every row. A GEM box like
// the alerts: double frame, centred at 38 % of the desktop height, over the veil of the modal boxes.
#pragma once
#include <array>
#include <functional>
#include <memory>
#include <string>

#include "gemui/Controls.h"
#include "gemui/Desktop.h"
#include "ymengine/Sequence.h"

namespace stym::pluginui {

// A modal box made and owned by the desktop (open → Desktop::openModal), message thread only. It edits a copy of the
// step's commands (Spec::entries) and hands the whole set to Spec::ok on OK; Cancel, Enter and Escape drop it. The
// caller (the Piano Roll's CMD row) writes the step and its undo step from that callback.
class CmdBox : public gemui::WindowFrame {
public:
    // Command of one kind: present at the step, and its parameter xx (kept when the row is off).
    struct Entry {
        bool on = false;  // the command is in the step
        int value = 0;    // its byte xx, 0-255 (a slide's xy: x up, y down)
    };
    using Entries = std::array<Entry, ymengine::kSeqCmdKinds>;  // index: kind - 1
    // Rows on screen, in the order of the tenth DAW test (items 122 and 130): the kinds of the CMD row
    // (ymengine::seqCmdInBox; Sxx has the TIK row).
    // Digidrum Channel (Hxx), then STE Bass and STE Treble (bxx, txx), then the STE volumes and mix
    // (gxx, lxx, rxx, mxx), then SID depth and Timer B detune (sxx, dxx) last.
    // Strum (uxx) after them, then Step volume (vxx).
    static constexpr std::array<ymengine::SeqCmd, 15> kOrder = {
        ymengine::SeqCmd::Sync,        ymengine::SeqCmd::VolSlide,  ymengine::SeqCmd::EnvSlide,
        ymengine::SeqCmd::NoiseSlide,  ymengine::SeqCmd::DigiChannel, ymengine::SeqCmd::SteBass,
        ymengine::SeqCmd::SteTreble,   ymengine::SeqCmd::LmcMaster, ymengine::SeqCmd::LmcLeft,
        ymengine::SeqCmd::LmcRight,    ymengine::SeqCmd::LmcMix,    ymengine::SeqCmd::SidDepth,
        ymengine::SeqCmd::TimerBDetune, ymengine::SeqCmd::Strum,     ymengine::SeqCmd::VolMode};
    struct Spec {
        int step = 0;  // shown from 1
        Entries entries{};  // the step's commands when the box opens, every kind (those without a row included)
        // Rows of kOrder in the box: a slide that cannot act from the step is left out; its entry stays as
        // the step has it.
        std::array<bool, kOrder.size()> shown = {true, true, true, true, true, true, true,
                                                 true, true, true, true, true, true, true};
        // 16 to 64 channels: the Buzzer and Noise slides take a curve; OK then sets their EnvCurve and
        // NoiseCurve entries (on with a shape other than Linear and the slide on).
        bool curves = false;
        // Rows of kOrder the project's target format cannot export: the reason, its row greyed out unless the
        // step holds that command (which can then only be switched off).
        std::array<std::string, kOrder.size()> off{};
        std::function<void(const Entries&)> ok;  // OK: the entries edited (all kinds), after the box is closed
    };
    static constexpr int kCancel = 0, kOk = 1;  // button indices (button(), finish)

    // Makes the box, lays it out on `d` and opens it modally; the reference stays valid until the box closes.
    static CmdBox& open(gemui::Desktop& d, Spec spec);
    explicit CmdBox(Spec spec);
    ~CmdBox() override;

    // Controls (tests, screenshots). shown: the row of k is in the box.
    const Entry& entry(ymengine::SeqCmd k) const noexcept { return entries_[slot(k)]; }
    // The GEM check box before the name: the command is in the step (the On/Off button before).
    gemui::CheckBox& check(ymengine::SeqCmd k) noexcept { return rows_[row(k)].check; }
    // The command as the Tracker writes it, letter and xx in hexadecimal: Z00, A30, u12.
    gemui::Label& code(ymengine::SeqCmd k) noexcept { return rows_[row(k)].code; }
    gemui::Slider& slider(ymengine::SeqCmd k) noexcept { return rows_[row(k)].slider; }
    gemui::Button& direction(ymengine::SeqCmd k) noexcept { return rows_[row(k)].dir; }  // a slide's Up/Down or Curve
    int curve(ymengine::SeqCmd k) const noexcept { return rows_[row(k)].curve; }       // ymengine::SlideCurve
    bool shown(ymengine::SeqCmd k) const noexcept { return spec_.shown[row(k)]; }
    gemui::ValueField& field(ymengine::SeqCmd k) noexcept { return rows_[row(k)].field; }
    gemui::Button& button(int i) noexcept { return i == kOk ? ok_ : cancel_; }

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    bool keyDown(const gemui::KeyEvent& e) override;

private:
    struct Row {
        gemui::CheckBox check;  // and the name
        gemui::Label code;
        gemui::Slider slider;
        gemui::ValueField field;
        gemui::Button dir;  // a slide's Up/Down, or its Curve menu
        bool up = true;     // its direction, kept at speed 0
        int curve = 0;      // its shape (Linear)
    };
    static size_t slot(ymengine::SeqCmd k) noexcept { return size_t(int(k) - 1); }  // index in Entries
    static size_t row(ymengine::SeqCmd k) noexcept;  // index in kOrder (0 for a kind without a row)
    // Sizes the box to its widest row and title and centres it as an alert (at 38 % of the desktop height).
    void layout(const gemui::Desktop& d);
    // Shows entry k: its check box, its code, its slider and field, greyed while unchecked.
    void show(ymengine::SeqCmd k);
    void change(ymengine::SeqCmd k, int value);  // sets entry k's byte and checks it (a value chosen puts it in)
    // A slide's speed (0-15) in its row's direction.
    void changeSpeed(ymengine::SeqCmd k, int speed);
    // The Curve menu of a slide (16 to 64 channels), under its button.
    void curveMenu(ymengine::SeqCmd k);
    bool hasCurve(ymengine::SeqCmd k) const noexcept {
        return spec_.curves && ymengine::seqSlideCurve(k) != ymengine::SeqCmd::None;
    }
    // Writes the slide curves into their entries, closes (destroys) the box, then calls Spec::ok on kOk.
    void finish(int button);

    Spec spec_;
    Entries entries_;  // the copy being edited
    std::array<Row, kOrder.size()> rows_;
    gemui::Button cancel_{"Cancel", gemui::Button::Style::Default}, ok_{"OK"};
    std::string title_;      // "Commands - step N", drawn centred like an alert's first line
    double titleTop_ = 0;    // its top, set by layout
};

}  // namespace stym::pluginui
