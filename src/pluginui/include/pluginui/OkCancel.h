// STYM2149 — pluginui: OK and Cancel of the windows that change the project
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence: AGPLv3 (see LICENSE).
//
// Indus, 18/11/2026 (Paris), « OK pour les points 1 à 5 et 7 à 9 » (point 9) and 15:49, « C'est OK pour tous »: the
// Step Sound, Slide Curve, Timer B, Drum Kit, Arpeggiator, Modulation, Track FX / Master FX and MIDI map windows get
// OK and Cancel, as the Polymetry window and the Euclidean generator. The window keeps the state of
// the project when it opened (EditSnapshot); OK keeps the changes and closes, Cancel puts back what the window changes
// (its parameters and its part of the non-automatable state, nothing else, so that notes recorded meanwhile stay),
// then closes. The close box keeps the changes, as before. The edits made meanwhile stay live, heard at once.
#pragma once
#include <array>
#include <functional>
#include <memory>
#include <string>

#include "gemui/Controls.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"

namespace stym::pluginui {

class MainWindow;

// The project when a window opened: its parameters and its non-automatable state.
struct EditSnapshot {
    // On the heap, both: eight windows keep one each, and the main window is often built on the stack.
    std::shared_ptr<const plugin::ParamValues> values;
    std::shared_ptr<const plugin::NonParamState> extras;
    bool taken() const noexcept { return values && extras; }
};

// What Cancel puts back: the parameters `param` accepts (by index) and, through `extras`, the window's part of the
// non-automatable state from the snapshot's (`now`, `before`).
struct PutBack {
    std::function<bool(int index)> param;
    std::function<void(plugin::NonParamState& now, const plugin::NonParamState& before)> extras;
};

// The two buttons of a window, Cancel (the default, as in Settings) left of OK, centred in their row; and the
// snapshot. The window adds them to itself, calls begin() when it opens and layout() under its content.
class OkCancel {
public:
    OkCancel();
    ~OkCancel();
    OkCancel(const OkCancel&) = delete;
    OkCancel& operator=(const OkCancel&) = delete;
    // `prefix`: their ids, prefix + "Cancel" and prefix + "Ok"; `what`: what Cancel puts back, for its tooltip. Without
    // onOk, OK forgets the snapshot and closes the window.
    // `into`: the widget that holds the buttons, the window's content when it scrolls; the window otherwise.
    void build(gemui::FloatWindow& window, const std::string& prefix, const std::string& cancelTip,
               std::function<void()> onOk, std::function<void()> onCancel, gemui::Widget* into = nullptr);
    // The snapshot, unless one is kept (the window opened again while open); a closed window forgets the one it kept.
    void begin(const MainWindow& m);
    void end() {
        snap_ = {};
        touched_.fill(false);
    }
    // The tracks the window was on while open (it follows the focused track): Cancel puts back theirs.
    void touch(int track) noexcept {
        if (snap_.taken() && track >= 0 && track < plugin::kTracks) touched_[size_t(track)] = true;
    }
    bool touched(int track) const noexcept { return track >= 0 && track < plugin::kTracks && touched_[size_t(track)]; }
    // Puts back what `what` names from the snapshot, then forgets it. MainWindow::putBack first pushes one undo step
    // holding the state before the Cancel: Undo brings the cancelled changes back as a whole.
    void putBack(MainWindow& m, const PutBack& what);
    // The project of `m` replaced by another: every OK and Cancel whose snapshot `m` took forgets it, and its
    // window, open, closes without putting anything back (MainWindow::projectReplaced).
    static void forgetAll(const MainWindow& m);
    const EditSnapshot& snapshot() const noexcept { return snap_; }
    // Lays out the row centred between x0 and right at y, buttons `h` high; returns its bottom.
    double layout(double x0, double right, double y, double h);
    double width() const;  // both buttons and their gap
    gemui::Button& okButton() noexcept { return ok_; }
    gemui::Button& cancelButton() noexcept { return cancel_; }
    const gemui::Button& okButton() const noexcept { return ok_; }
    const gemui::Button& cancelButton() const noexcept { return cancel_; }

private:
    gemui::Button cancel_{"Cancel", gemui::Button::Style::Default}, ok_{"OK"};
    EditSnapshot snap_;
    std::array<bool, plugin::kTracks> touched_{};
    gemui::FloatWindow* window_ = nullptr;  // build()'s window, closed by forgetAll
    const MainWindow* owner_ = nullptr;     // the main window of the last begin()
};

// The parameters of the master effects and the delay (the Master FX window).
bool masterFxParam(int index) noexcept;

}  // namespace stym::pluginui
