// STYM2149 — gemui: GEM desktop (layers, mouse, keyboard, tooltips, timers, area to repaint)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Three layers, from bottom to top:
// - the root (desktop background and windows), provided and owned by the caller; its children that are windows
//   (WindowFrame) are stacked: a press in one brings it in front of the others (the prototype's focusWin);
// - the drop-down menus, owned by the desktop, closed by a press outside them;
// - the modal boxes (alerts), owned by the desktop, each on a 25 % black veil that covers everything below it (the
//   prototype's #msgWin); only the last one receives mouse and keyboard, apart from the menus opened over it (a menu of
//   a box, such as the Curve menu of the Commands box), which come above it until they close.
// The desktop only knows logical pixels and a time in milliseconds given by the caller (tick): it does not depend on
// any window system.
// Cycle of the host (StymEditor, gemshot, the tests), all on one thread: it forwards the input events, calls tick()
// regularly (timers and tooltips), then either paint() into the framebuffer, or takePending() and draw() each area
// with its own Painter backend.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "gemui/Surface.h"
#include "gemui/Widget.h"

namespace stym::gemui {

// The GEM desktop: owns the framebuffer (Surface), the menus and the modal boxes, and routes every input event to the
// widget tree. One per editor (MainWindow owns it); used on the message/UI thread only.
class Desktop {
public:
    // Size in logical pixels (the framebuffer is allocated here, at that size).
    Desktop(int width, int height);
    ~Desktop();
    Desktop(const Desktop&) = delete;
    Desktop& operator=(const Desktop&) = delete;

    int width() const noexcept { return surface_.width(); }
    int height() const noexcept { return surface_.height(); }
    // New size (Settings > Desktop columns and rows): the surface is made again and painted whole at the next
    // paint; the menus close. The root widget's bounds are the caller's.
    void resize(int width, int height);
    Rect bounds() const noexcept { return surface_.bounds(); }
    const Surface& surface() const noexcept { return surface_; }

    // Root widget (not owned; nullptr: none): forgets hover, mouse capture and focus, and repaints everything.
    void setRoot(Widget* root);
    Widget* root() const noexcept { return root_; }

    // Top of the work area: the windows are not moved above it (the GEM desktop's menu bar is there, ninth DAW test,
    // item 101).
    void setWorkTop(int y) noexcept { workTop_ = y; }
    int workTop() const noexcept { return workTop_; }

    // Step of a window dragged by its bar, in desktop pixels: the fewest that make whole screen pixels at the
    // image's scale, 6 screen pixels at most (4 at 125 %, 2 at 150 %, 8 at the 100 % zoom's 5/8), else 1. Moved by
    // steps, a window's pixels are copied, not drawn again; it lands exactly under the pointer when released.
    // approx (Indus, 25/11/2026 22:12): no such step fits (the 100 % zoom at 125 % or 150 %: 25 or 15 screen
    // pixels): the window moves by 1 desktop pixel and its pixels are copied anyway, to the nearest screen pixel of
    // its place (copies() marks them `window`); the editor draws a ring around it exactly, and dropped() draws it
    // whole, exact, at the release.
    void setMoveStep(int q, bool approx = false) noexcept {
        moveStep_ = q < 1 ? 1 : q;
        approxMoves_ = approx;
    }
    int moveStep() const noexcept { return moveStep_; }
    bool approxMoves() const noexcept { return approxMoves_; }
    // A window released after a drag: with copies to the nearest screen pixel, drawn again whole.
    void dropped(const Widget& w) noexcept;
    // Where a window grabbed at `from` goes while the pointer would put it at `want`: from `from` by whole steps.
    Point stepFrom(Point from, Point want) const noexcept;

    // Drop-down menus: the desktop takes the menu and shows it above those already open; closing destroys it. A menu
    // opened while a modal box is open lies over that box and takes the mouse before it (24/10/2026); closing
    // the box closes it.
    Widget& openPopup(std::unique_ptr<Widget> popup);
    void closePopup(Widget& popup);  // also closes those opened after it
    void closePopups();
    // The menus of the top layer only: those under a modal box opened since stay (a menu opened in an alert).
    void closeActivePopups();
    // An overlay is a popup opened over others that stay open (MenuList::openOver): a press on a popup below it closes
    // it and those opened after it.
    void markOverlay(Widget& popup);
    bool hasPopups() const noexcept { return !popups_.empty(); }
    Widget* topPopup() const noexcept { return popups_.empty() ? nullptr : popups_.back().get(); }
    // First open menu (below its submenus).
    Widget* firstPopup() const noexcept { return popups_.empty() ? nullptr : popups_.front().get(); }
    // Called when the menus close (menu bar title to put back in normal video).
    std::function<void()> onPopupsClosed;

    // Modal boxes: opening one closes the menus, ends a press in progress (the widget that had it gets mouseCancel)
    // and repaints the whole desktop (veil); closing destroys the box, whichever it is in the stack. With keepPopups,
    // the menus stay under the veil and come back once the box is closed.
    Widget& openModal(std::unique_ptr<Widget> modal, bool keepPopups = false);
    void closeModal(Widget& modal);
    bool hasModal() const noexcept { return !modals_.empty(); }
    Widget* topModal() const noexcept { return modals_.empty() ? nullptr : modals_.back().get(); }

    // Timers, run by tick(). after() calls fn once, at the first tick() at or after now() + ms; its id is never 0, so
    // 0 can mean "no timer". cancel() removes a pending timer (nothing for 0 or a timer already run) and sets id to 0.
    // tick() sets the time (milliseconds from any origin) and runs the due timers in the order they were created.
    using TimerId = uint32_t;
    TimerId after(double ms, std::function<void()> fn);
    void cancel(TimerId& id) noexcept;
    // A held arrow's repeat: `step` after firstMs, then every everyMs while it returns true; `id` holds the
    // pending timer (cancel(id) stops it; it must live as long as the timer).
    void repeat(TimerId& id, double firstMs, double everyMs, std::function<bool()> step);
    void tick(double nowMs);
    double now() const noexcept { return now_; }

    // Mouse (position in logical pixels). Moves with a button held go through mouseDrag.
    // A press goes to the widget under the pointer, which keeps the mouse (drags, release) until the release, wherever
    // the pointer goes.
    void mouseMove(Point p, Modifiers m);
    void mouseDown(Point p, MouseButton b, Modifiers m);
    void mouseDrag(Point p, Modifiers m);
    void mouseUp(Point p, Modifiers m);
    // Called on each press, before the widget hit receives it (and after the change of focus and of front window):
    // the widget hit, nullptr outside any widget.
    std::function<void(Widget*)> onPress;
    // Left press taken before everything else, with no menu or box open (pointerdown listener in the document's
    // capture phase, MIDI learn): true = the press stops there (no focus, no window brought forward, no widget hit).
    std::function<bool(Widget*)> interceptPress;
    // Double click, after the second release (the host decides on the delay and the distance: system settings).
    void mouseDoubleClick(Point p, Modifiers m);
    // The pointer left the desktop: hover ends and the tooltip hides.
    void mouseExit();
    // Wheel: to the widget under the pointer, then to its parents.
    void mouseWheel(Point p, double dx, double dy, Modifiers m);
    // Pointer to show: the bee when busy, otherwise that of the widget holding the mouse or under the pointer.
    Pointer pointer() const noexcept;
    // Long processing in progress (the prototype's body.busy): the bee replaces any other pointer.
    void setBusy(bool on) noexcept { busy_ = on; }
    bool busy() const noexcept { return busy_; }

    // Keyboard: modal box, otherwise focus (then its parents), otherwise root. true = key taken.
    bool keyDown(const KeyEvent& e);
    // Release: always to the root, modal box open or not (a note played on the keyboard must stop).
    void keyUp(const KeyEvent& e);
    // Keyboard focus (nullptr: none); the widget that loses it is told (focusLost). A press outside the focused
    // widget also takes the focus away.
    void setKeyFocus(Widget* w);
    Widget* keyFocus() const noexcept { return focus_; }

    // Tooltips (the prototype's Options > Tooltips menu).
    // On: tooltips show after kTipDelayMs over a widget whose tipAt() is not empty; off hides the one shown.
    void setTooltips(bool on);
    bool tooltips() const noexcept { return tipsOn_; }
    // Translation of a tooltip when it is shown (language chosen by the host); without it, the widget's text as
    // it is.
    std::function<std::string(const std::string&)> translateTip;
    // Text added after a widget's tooltip, once translated (the message a control learned by MIDI answers).
    std::function<std::string(const Widget&)> tipSuffix;
    static constexpr double kTipDelayMs = 700;

    // Painting: the invalidated rectangles stay separate, disjoint areas (two areas that touch or overlap are merged),
    // at most kMaxDirty; beyond that, the new one joins the area it grows the least. Distant animated windows
    // (oscilloscopes, VU meters, playing step) thus do not make the whole desktop repaint.
    static constexpr size_t kMaxDirty = 16;
    void invalidate(const Rect& r) noexcept;
    void invalidateAll() noexcept { invalidate(bounds()); }
    // What widget w repaints, less what an opaque window above w's window hides (Indus, 20/11/2026 02:46): an
    // animation partly under another window draws only its visible part, none of it when hidden. Counted for tests.
    void invalidateFrom(const Widget& w, const Rect& r) noexcept;
    long long occludedPixels() const noexcept { return occluded_; }
    // A window of the desktop moved by d (Indus, 20/11/2026 03:20), as the AES does: when nothing lies over it
    // and it is opaque, its pixels are copied to the new place (copies(), applied before the pending areas are drawn)
    // and only what it uncovers, and what of it was off the desktop, is painted again. False when it cannot be copied:
    // the caller then repaints both places.
    bool moveWindow(const Widget& w, Point d) noexcept;
    // The content of `area` of widget w moved by d inside it (the smooth scrolling of the Tracker and the Piano
    // Roll in Centered), as moveWindow does for a window: the pixels still shown are copied (copies()) and only what d
    // uncovers is painted again; the caller invalidates whatever else changed (a fixed band over the lines). False when
    // it cannot be copied (w's window not opaque, a window, menu, modal box or tooltip over the area): the caller then
    // repaints the area.
    bool scrollArea(const Widget& w, const Rect& area, Point d) noexcept;
    // A copy to make in the framebuffer: the pixels of `from` moved by `by`.
    struct Copy {
        Rect from;
        Point by;
        bool window = false;  // a window moved (moveWindow), not an area scrolled
    };
    // The copies taken with the pending areas (takePending, paint), in order; to apply before drawing those areas.
    const std::vector<Copy>& copies() const noexcept { return copied_; }
    // A modal box moved (Alert): everything painted again at the next frame, its veil included, even for an
    // animated box whose surroundings are otherwise held.
    void modalMoved() noexcept {
        shownAnimated_ = nullptr;
        invalidateAll();
    }
    // Offset of the invalidated rectangles: widgets laid out at another place than the one they are moved to (the
    // moved main window, laid out at its home place).
    void setInvalidateShift(Point d) noexcept { shift_ = d; }
    bool needsPaint() const noexcept { return !dirty_.empty(); }
    // Repaints the pending areas and returns their union (empty if there is nothing to do); the repainted areas are in
    // painted() until the next call.
    Rect paint();
    const std::vector<Rect>& painted() const noexcept { return painted_; }
    // Drawing with another backend (the plugin's juce::Graphics): takes the pending areas without painting the
    // framebuffer (they are in painted() until the next call); the caller then draws each one with draw().
    const std::vector<Rect>& takePending() noexcept;
    // Draws area r of the desktop with p, whose drawing area becomes r.
    void draw(Painter& p, const Rect& r);

    // Called by ~Widget, Widget::remove and Widget::setVisible(false): forgets a destroyed, detached or hidden widget
    // and its descendants (hover, mouse, focus).
    void forget(const Widget* w) noexcept;
    // Called by Widget::remove and Widget::setVisible(false) before forget, on a widget still alive: a press it holds
    // ends (mouseCancel), an input it has the focus for is cancelled (focusDropped).
    void release(const Widget* w);
    // Widget that a press at p would reach (files dropped on a sample's drawing), nullptr if none.
    const Widget* widgetAt(Point p) const { return target(p); }

private:
    struct Timer {
        TimerId id;
        double due;
        std::function<void()> fn;
    };

    void paintTree(Painter& p, Widget& w);
    void paintTooltip(Painter& p);
    // Deepest widget of w's tree at p that takes the mouse (front first), nullptr if none.
    Widget* find(Widget& w, Point p) const;
    // Widget that receives the mouse at p, layer by layer: the top modal box alone, else the menus, else the root.
    Widget* target(Point p) const;
    // Widget whose tooltip shows at p (a disabled widget still shows its own).
    Widget* tipTarget(Widget& w, Point p) const;
    // Over the open menus that take the mouse: those over the top modal box, or all of them without a box.
    bool insidePopups(Point p) const;
    // Menu i is over the top modal box (or there is none): it takes the mouse and Esc.
    bool activePopup(size_t i) const noexcept { return popupLevel_[i] == modals_.size(); }
    // First of those (popups_.size() if none): they are the last ones opened.
    size_t firstActivePopup() const noexcept;
    // Sends mouseExit / mouseEnter when the widget under the pointer (or holding the mouse) changes.
    void updateHover(Point p);
    void hideTip();
    // After a move: starts the tooltip delay for what is under the pointer.
    void armTip();
    const std::vector<std::string>& tipLines() const noexcept { return tipLines_; }
    Rect tipRect() const;
    // Makes w a root of this desktop (its desktop() is this one) and repaints it.
    void adopt(Widget& w);

    Surface surface_;
    Widget* root_ = nullptr;
    long long occluded_ = 0;  // pixels left out by invalidateFrom (tests)
    int workTop_ = 0;
    int moveStep_ = 1;
    bool approxMoves_ = false;
    const Widget* approxMoved_ = nullptr;  // the window copied to the nearest screen pixel, until its dropped()
    std::vector<std::unique_ptr<Widget>> popups_, modals_;
    std::vector<size_t> popupLevel_;  // for each menu, the number of modal boxes open when it opened
    std::vector<const Widget*> overlays_;
    std::vector<Timer> timers_;
    TimerId nextTimer_ = 1;
    double now_ = 0;

    Point mouse_{-1, -1};  // last pointer position; (-1, -1) once it has left the desktop
    bool busy_ = false;
    Widget* hover_ = nullptr;    // widget under the pointer (the one holding the mouse during a press)
    Widget* capture_ = nullptr;  // widget that took the press: drags and release go to it
    Widget* lastPressed_ = nullptr;  // widget of the last released press (double click)
    Widget* pressing_ = nullptr;     // widget of the press being dispatched, cleared if it goes away meanwhile
    Widget* focus_ = nullptr;

    bool tipsOn_ = true;
    TimerId tipTimer_ = 0;
    bool tipShown_ = false;
    std::string tipKey_, tipText_;  // text of the widget, text shown
    std::string tipPending_;              // text of the tooltip waiting for its delay
    std::string tipExtra_, tipExtraPending_;  // tipSuffix of the tooltip shown, of the one waiting
    std::vector<std::string> tipLines_;  // tipText_ wrapped, once when it shows
    Rect tipBox_;                         // its box, measured then
    Point tipAt_;                   // pointer position when the tooltip appeared: it stays there

    std::vector<Rect> dirty_, painted_;
    std::vector<Copy> copies_, copied_;  // pending copies (moveWindow), those taken by takePending
    // The areas outside an animated modal box, held while it is open: the windows below its veil are not
    // repainted at each of its frames, which made its animation stutter with many windows open.
    std::vector<Rect> held_;
    const Widget* shownAnimated_ = nullptr;  // the animated box painted with its veil
    static void merge(std::vector<Rect>& v, Rect c);  // kMaxDirty capacity reserved: invalidate does not allocate
    Point shift_{};
    // invalidateFrom's pieces of the area, kept between calls so that a repaint does not allocate (optimisation
    // review 27/11/2026, OU7).
    std::vector<Rect> parts_, nextParts_;
    // The extent of each of the root's windows (empty when hidden), measured once per frame by takePending for every
    // area paintTree draws (optimisation review 27/11/2026, OU14). Valid while extentsValid_ and the tree's generation
    // is extentsGeneration_: any invalidation, a moved window or a new root drops it (a widget changes its place,
    // size or visibility only with a repaint), and paintTree then measures them as before.
    std::vector<Rect> rootExtents_;
    uint64_t extentsGeneration_ = 0;
    bool extentsValid_ = false;
    void measureRootExtents() noexcept;
};

}  // namespace stym::gemui
