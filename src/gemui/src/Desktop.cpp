// STYM2149 — gemui: GEM desktop
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of Desktop (Desktop.h): the three layers, mouse and keyboard dispatch, timers, tooltips, and the
// dirty rectangles that paint() or takePending() consume.
#include "gemui/Desktop.h"

#include <algorithm>
#include <cmath>

#include "gemui/Controls.h"
#include "gemui/Font.h"
#include "gemui/Language.h"

namespace stym::gemui {
namespace {

// Tooltip: 2 px frame, 12 px text (size of the prototype's .hint) in the 8×8 font, one line per "\n", wrapped
// at spaces beyond half of the desktop (like the alerts).
constexpr int kTipPx = 12;
constexpr int kTipLine = 14;
constexpr int kTipPadX = 6, kTipPadY = 4;

// Lines of s cut at '\n' (an empty string gives one empty line).
std::vector<std::string_view> splitLines(std::string_view s) {
    std::vector<std::string_view> out;
    size_t a = 0;
    for (;;) {
        const size_t b = s.find('\n', a);
        out.push_back(s.substr(a, b == std::string_view::npos ? std::string_view::npos : b - a));
        if (b == std::string_view::npos) break;
        a = b + 1;
    }
    return out;
}

// Greedy wrapping at spaces by measured width; a word wider than maxWidth stays whole on a line of its own.
std::vector<std::string> wrapTip(std::string_view s, double maxWidth) {
    std::vector<std::string> out;
    for (std::string_view l : splitLines(s)) {
        std::string line;
        for (size_t a = 0;;) {
            const size_t b = l.find(' ', a);
            const std::string_view word = l.substr(a, b == std::string_view::npos ? std::string_view::npos : b - a);
            std::string longer = line.empty() ? std::string(word) : line + ' ' + std::string(word);
            if (!line.empty() && Font::width(longer, kTipPx) > maxWidth) {
                out.push_back(std::move(line));
                line = std::string(word);
            } else {
                line = std::move(longer);
            }
            if (b == std::string_view::npos) break;
            a = b + 1;
        }
        out.push_back(std::move(line));
    }
    return out;
}

// True when w is `ancestor` or one of its descendants (false for a null w).
bool within(const Widget* w, const Widget* ancestor) noexcept {
    for (; w; w = w->parent())
        if (w == ancestor) return true;
    return false;
}

}  // namespace

Desktop::Desktop(int width, int height) : surface_(width, height, colors::kBlack) {
    dirty_.reserve(kMaxDirty);
    painted_.reserve(kMaxDirty);
    dirty_.push_back(surface_.bounds());  // the first paint covers the whole desktop
}

void Desktop::resize(int width, int height) {
    if (width == this->width() && height == this->height()) return;
    closePopups();
    hideTip();
    surface_.resize(width, height, colors::kBlack);
    dirty_.clear();
    painted_.clear();
    held_.clear();
    copies_.clear();
    copied_.clear();
    shownAnimated_ = nullptr;
    // The boxes still open are placed for the new size (an alert stayed where the old size centred it).
    for (const std::unique_ptr<Widget>& m : modals_) m->desktopResized();
    invalidateAll();
}

Desktop::~Desktop() {
    // The owned widgets (menus, boxes) go away before the rest of the desktop, the last opened first: a submenu still
    // reads its parent menu when it is destroyed.
    while (!modals_.empty()) {
        std::unique_ptr<Widget> w = std::move(modals_.back());
        modals_.pop_back();
    }
    while (!popups_.empty()) {
        std::unique_ptr<Widget> w = std::move(popups_.back());
        popups_.pop_back();
        popupLevel_.pop_back();
    }
    if (root_) root_->owner_ = nullptr;
}

void Desktop::adopt(Widget& w) {
    w.owner_ = this;
    invalidate(w.drawnBounds());  // a menu's shadow too
}

void Desktop::setRoot(Widget* root) {
    // What the old root was doing ends as when it is hidden: the press (repeat timers), the input, the hover.
    if (root_) release(root_);
    if (Widget* h = hover_) {
        hover_ = nullptr;
        h->mouseExit();
    }
    if (root_) root_->owner_ = nullptr;
    root_ = root;
    hover_ = capture_ = focus_ = lastPressed_ = pressing_ = nullptr;
    if (root_) adopt(*root_);
    invalidateAll();
}

Widget& Desktop::openPopup(std::unique_ptr<Widget> popup) {
    hideTip();
    adopt(*popup);
    popups_.push_back(std::move(popup));
    popupLevel_.push_back(modals_.size());
    updateHover(mouse_);
    return *popups_.back();
}

void Desktop::closePopup(Widget& popup) {
    const auto it = std::find_if(popups_.begin(), popups_.end(), [&](const auto& p) { return p.get() == &popup; });
    if (it == popups_.end()) return;
    // By index: popping the element that `it` points at invalidates it, and comparing it afterwards is undefined
    // (a checked standard library, such as MSVC's in Debug, stops there).
    const auto keep = size_t(it - popups_.begin());
    while (popups_.size() > keep) {
        // Destroy outside the vector: the destructor calls forget() and invalidate() back.
        std::unique_ptr<Widget> w = std::move(popups_.back());
        popups_.pop_back();
        popupLevel_.pop_back();
        overlays_.erase(std::remove(overlays_.begin(), overlays_.end(), w.get()), overlays_.end());
        w.reset();
    }
    updateHover(mouse_);
    if (popups_.empty() && onPopupsClosed) onPopupsClosed();
}

void Desktop::closePopups() {
    if (popups_.empty()) return;
    closePopup(*popups_.front());
}

void Desktop::closeActivePopups() {
    const size_t first = firstActivePopup();
    if (first < popups_.size()) closePopup(*popups_[first]);
}

void Desktop::markOverlay(Widget& popup) { overlays_.push_back(&popup); }

Widget& Desktop::openModal(std::unique_ptr<Widget> modal, bool keepPopups) {
    if (!keepPopups) closePopups();
    hideTip();
    adopt(*modal);
    modals_.push_back(std::move(modal));
    invalidateAll();  // the veil covers the whole desktop
    if (Widget* c = capture_) {
        capture_ = nullptr;
        c->mouseCancel();
    }
    lastPressed_ = nullptr;
    updateHover(mouse_);
    return *modals_.back();
}

void Desktop::closeModal(Widget& modal) {
    auto it = std::find_if(modals_.begin(), modals_.end(), [&](const auto& p) { return p.get() == &modal; });
    if (it == modals_.end()) return;
    // The menus opened over the box (or over those above it) close first: their entries act on it.
    const size_t level = size_t(it - modals_.begin());
    for (size_t i = 0; i < popups_.size(); ++i)
        if (popupLevel_[i] > level) {
            closePopup(*popups_[i]);
            break;
        }
    it = modals_.begin() + std::ptrdiff_t(level);
    std::unique_ptr<Widget> w = std::move(*it);
    modals_.erase(it);
    w.reset();
    invalidateAll();
    updateHover(mouse_);
}

Desktop::TimerId Desktop::after(double ms, std::function<void()> fn) {
    const TimerId id = nextTimer_++;
    if (nextTimer_ == 0) nextTimer_ = 1;  // on wrap-around, skip 0 ("no timer")
    timers_.push_back({id, now_ + ms, std::move(fn)});
    return id;
}

void Desktop::cancel(TimerId& id) noexcept {
    if (!id) return;
    timers_.erase(std::remove_if(timers_.begin(), timers_.end(), [&](const Timer& t) { return t.id == id; }),
                  timers_.end());
    id = 0;
}

// Each step re-arms a new one-shot timer through `id`, so cancel(id) stops the chain at any point.
void Desktop::repeat(TimerId& id, double firstMs, double everyMs, std::function<bool()> step) {
    cancel(id);
    id = after(firstMs, [this, &id, everyMs, step = std::move(step)]() mutable {
        id = 0;
        if (step()) repeat(id, everyMs, everyMs, std::move(step));
    });
}

void Desktop::tick(double nowMs) {
    now_ = nowMs;
    // A timer can create or cancel others: each due timer is removed before it is called.
    for (;;) {
        auto it = std::find_if(timers_.begin(), timers_.end(), [&](const Timer& t) { return t.due <= now_; });
        if (it == timers_.end()) break;
        std::function<void()> fn = std::move(it->fn);
        timers_.erase(it);
        fn();
    }
}

// -------------------------------------------------------------------------------------------------- Mouse

// A hidden, disabled or inert widget hides its whole subtree from the mouse. A widget that blocks the mouse (a window)
// is returned even if it does not accept it, so that nothing it covers gets the press.
Widget* Desktop::find(Widget& w, Point p) const {
    if (!w.visible_ || !w.enabled_ || w.inert_) return nullptr;
    if (!w.clipsChildren() || w.childArea().contains(p))
        for (auto it = w.children_.rbegin(); it != w.children_.rend(); ++it)
            if (Widget* f = find(**it, p)) return f;
    return (w.acceptsMouse() || w.blocksMouse()) && w.hit(p) ? &w : nullptr;
}

size_t Desktop::firstActivePopup() const noexcept {
    size_t i = popups_.size();
    while (i > 0 && activePopup(i - 1)) --i;
    return i;
}

bool Desktop::insidePopups(Point p) const {
    for (size_t i = firstActivePopup(); i < popups_.size(); ++i)
        if (popups_[i]->visible() && popups_[i]->hit(p)) return true;
    return false;
}

// Topmost active menus first (the last opened), then the top modal box, then the root.
Widget* Desktop::target(Point p) const {
    for (size_t i = popups_.size(); i-- > firstActivePopup();)
        if (Widget* f = find(*popups_[i], p)) return f;
    if (insidePopups(p)) return nullptr;  // background of a menu: nothing below
    if (!modals_.empty()) return find(*modals_.back(), p);
    return root_ ? find(*root_, p) : nullptr;
}

void Desktop::updateHover(Point p) {
    Widget* t = capture_ ? capture_ : target(p);
    if (t != hover_) {
        Widget* old = hover_;
        hover_ = t;
        if (old) old->mouseExit();
        if (hover_) hover_->mouseEnter();
    }
}

void Desktop::mouseMove(Point p, Modifiers m) {
    const bool moved = !(p == mouse_);
    mouse_ = p;
    updateHover(p);
    if (hover_) hover_->mouseMove({p, MouseButton::Left, m});
    if (moved) armTip();
}

// Order of a press: end a lost press, close the menus it falls outside of, MIDI learn interception, focus change,
// window brought to the front, onPress, then the widget's mouseDown.
void Desktop::mouseDown(Point p, MouseButton b, Modifiers m) {
    mouse_ = p;
    hideTip();
    cancel(tipTimer_);
    // A press still held (its release lost: another button, the host's window left) ends first: an arrow's repeat
    // would otherwise never stop.
    if (Widget* c = capture_) {
        capture_ = nullptr;
        c->mouseCancel();
    }
    // A press outside the menus closes them; the press then goes to what is below (as in the prototype). A value field
    // of a popup being typed into confirms first, as a press elsewhere does (closing would only forget it).
    // Over a modal box, the menus opened over it close the same way, the press going to the box.
    const size_t active = firstActivePopup();
    if (active < popups_.size() && !insidePopups(p)) {
        // The confirmation may itself close popups (an alert's field, Enter): the first active one is looked for again.
        const Widget* first = popups_[active].get();
        if (std::any_of(popups_.begin() + std::ptrdiff_t(active), popups_.end(),
                        [this](const auto& w) { return within(focus_, w.get()); }))
            setKeyFocus(nullptr);
        const auto still = std::find_if(popups_.begin(), popups_.end(), [first](const auto& w) { return w.get() == first; });
        if (still != popups_.end()) closePopup(**still);
    }
    // A press on a popup below an overlay closes the overlay (and what was opened after it).
    for (size_t i = popups_.size(); i-- > firstActivePopup();) {
        if (std::find(overlays_.begin(), overlays_.end(), popups_[i].get()) == overlays_.end()) continue;
        bool hit = false;
        for (size_t j = i; j < popups_.size() && !hit; ++j) hit = popups_[j]->visible() && popups_[j]->hit(p);
        if (!hit) closePopup(*popups_[i]);
        break;
    }
    Widget* t = target(p);
    // Then, in this order: interception, loss of focus, window brought to the front, onPress, the widget's mouseDown.
    if (b == MouseButton::Left && modals_.empty() && popups_.empty() && interceptPress && interceptPress(t)) {
        capture_ = nullptr;
        lastPressed_ = nullptr;
        updateHover(p);
        return;
    }
    // A press outside the focused widget takes the focus away (a value field being typed into confirms: focusLost).
    // The confirmation may rebuild or hide what was under the pointer: forget() then clears pressing_.
    pressing_ = t;
    if (focus_ && t != focus_ && !within(t, focus_)) setKeyFocus(nullptr);
    t = pressing_;
    // Window hit: in front of the others, before it receives the press (the prototype's capture listener).
    if (modals_.empty() && root_)
        for (Widget* w = t; w; w = w->parent_)
            if (w->parent_ == root_) {
                if (dynamic_cast<WindowFrame*>(w)) w->toFront();
                break;
            }
    capture_ = t;
    updateHover(p);
    if (onPress) onPress(t);
    t = pressing_;
    pressing_ = nullptr;
    if (t) t->mouseDown({p, b, m});
}

void Desktop::mouseDrag(Point p, Modifiers m) {
    mouse_ = p;
    if (capture_) capture_->mouseDrag({p, MouseButton::Left, m});
}

void Desktop::mouseUp(Point p, Modifiers m) {
    mouse_ = p;
    Widget* t = capture_;
    capture_ = nullptr;
    lastPressed_ = t;  // a double click that follows goes to it
    if (t) t->mouseUp({p, MouseButton::Left, m});
    updateHover(p);
}

void Desktop::mouseDoubleClick(Point p, Modifiers m) {
    // The second click has already gone through (press, release): the double click goes to the widget that received
    // it, if it is still under the pointer (the browser's dblclick, on the element of both clicks).
    mouse_ = p;
    Widget* t = lastPressed_;
    if (t && target(p) == t) t->mouseDoubleClick({p, MouseButton::Left, m});
}

void Desktop::mouseExit() {
    mouse_ = {-1, -1};
    hideTip();
    cancel(tipTimer_);
    // During a press, the widget that holds the mouse keeps its hover until the release.
    if (!capture_ && hover_) {
        Widget* old = hover_;
        hover_ = nullptr;
        old->mouseExit();
    }
}

void Desktop::mouseWheel(Point p, double dx, double dy, Modifiers m) {
    mouse_ = p;
    hideTip();
    cancel(tipTimer_);
    if (capture_) return;  // button held down: the wheel waits
    for (Widget* w = target(p); w; w = w->parent_)
        if (w->mouseWheel({p, dx, dy, m})) break;
    updateHover(p);
}

Pointer Desktop::pointer() const noexcept {
    if (busy_) return Pointer::Busy;
    const Widget* w = capture_ ? capture_ : hover_;
    return w ? w->pointerAt(mouse_) : Pointer::Arrow;
}

// ----------------------------------------------------------------------------------------------- Keyboard

bool Desktop::keyDown(const KeyEvent& e) {
    hideTip();
    // Esc closes the menus first, those over a modal box included.
    if (firstActivePopup() < popups_.size() && e.key == Key::Escape) {
        closePopup(*popups_[firstActivePopup()]);
        return true;
    }
    // Esc during a drag that asks for it: the drag is dropped, nothing done.
    if (e.key == Key::Escape && capture_ && capture_->escapeCancels()) {
        Widget* c = capture_;
        capture_ = nullptr;
        c->mouseCancel();
        return true;
    }
    if (!modals_.empty()) {
        Widget& top = *modals_.back();
        for (Widget* w = focus_ && within(focus_, &top) ? focus_ : &top; w; w = w->parent())
            if (w->keyDown(e)) return true;
        return true;  // a modal box keeps the keyboard
    }
    for (Widget* w = focus_; w; w = w->parent())
        if (w->keyDown(e)) return true;
    // With a focus, the walk up from it has already offered the key to the root (when the focus is in its tree).
    return root_ && !focus_ ? root_->keyDown(e) : false;
}

void Desktop::keyUp(const KeyEvent& e) {
    if (root_) root_->keyUp(e);
}

void Desktop::setKeyFocus(Widget* w) {
    if (w == focus_) return;
    Widget* old = focus_;
    focus_ = w;
    if (old) old->focusLost();
}

void Desktop::release(const Widget* w) {
    if (within(hover_, w)) {  // its hover lit goes out
        Widget* h = hover_;
        hover_ = nullptr;
        h->mouseExit();
    }
    if (within(capture_, w)) {
        Widget* c = capture_;
        capture_ = nullptr;
        c->mouseCancel();
    }
    if (within(focus_, w)) {
        Widget* f = focus_;
        focus_ = nullptr;
        f->focusDropped();
    }
}

void Desktop::forget(const Widget* w) noexcept {
    if (root_ == w) root_ = nullptr;  // root destroyed before the desktop: ~Desktop must not touch it any more
    if (within(hover_, w)) hover_ = nullptr;
    if (within(capture_, w)) capture_ = nullptr;
    if (within(lastPressed_, w)) lastPressed_ = nullptr;
    if (within(pressing_, w)) pressing_ = nullptr;
    if (within(focus_, w)) focus_ = nullptr;
}

// ------------------------------------------------------------------------------------------------- Tooltips

void Desktop::setTooltips(bool on) {
    tipsOn_ = on;
    if (!on) {
        hideTip();
        cancel(tipTimer_);
    }
}

// Unlike find(), the enabled state does not count: a greyed-out control still shows its tooltip.
Widget* Desktop::tipTarget(Widget& w, Point p) const {
    if (w.inert_) return nullptr;
    const bool inChildren = !w.clipsChildren() || w.childArea().contains(p);
    if (!w.visible_ || !w.bounds_.contains(p)) {
        // A child can overflow its parent: look for it anyway.
        for (auto it = w.children_.rbegin(); w.visible_ && inChildren && it != w.children_.rend(); ++it)
            if (Widget* f = tipTarget(**it, p)) return f;
        return nullptr;
    }
    for (auto it = w.children_.rbegin(); inChildren && it != w.children_.rend(); ++it)
        if (Widget* f = tipTarget(**it, p)) return f;
    // A window stops the search even without a tooltip: nothing it covers shows one.
    return w.hit(p) && (w.blocksMouse() || !w.tipAt(p).empty()) ? &w : nullptr;
}

// Called on each move of the pointer: a shown tooltip stays while the text under the pointer is the same; otherwise
// the delay starts again, so a tooltip appears after kTipDelayMs without movement. The translation is made
// when it appears, the comparison on the widget's own text.
void Desktop::armTip() {
    std::string text, extra;
    if (tipsOn_ && !capture_) {
        Widget* t = nullptr;
        for (size_t i = popups_.size(); !t && i-- > firstActivePopup();) t = tipTarget(*popups_[i], mouse_);
        if (!t && !insidePopups(mouse_)) {
            if (!modals_.empty()) t = tipTarget(*modals_.back(), mouse_);
            else if (root_) t = tipTarget(*root_, mouse_);
        }
        if (t) text = t->tipAt(mouse_);
        if (t && !text.empty() && tipSuffix) extra = tipSuffix(*t);
    }
    if (tipShown_ && text == tipKey_ && extra == tipExtra_) return;  // same tooltip: it stays
    hideTip();
    if (text.empty()) {
        cancel(tipTimer_);
        return;
    }
    // The delay starts again; the text is kept in the desktop, not copied into the timer.
    cancel(tipTimer_);
    tipPending_ = std::move(text);
    tipExtraPending_ = std::move(extra);
    tipTimer_ = after(kTipDelayMs, [this] {
        tipTimer_ = 0;
        tipKey_ = tipPending_;
        tipExtra_ = tipExtraPending_;
        tipText_ = (translateTip ? translateTip(tipKey_) : tipKey_) + tipExtra_;
        tipAt_ = mouse_;
        // Wrapped and measured once, not at each repaint.
        {
            const RawText raw;
            tipLines_ = wrapTip(tipText_, width() / 2 - 2 * (kTipPadX + 2));
        }
        tipShown_ = true;
        tipBox_ = tipRect();
        invalidate(tipBox_);
    });
}

void Desktop::hideTip() {
    if (!tipShown_) return;
    invalidate(tipBox_);
    tipShown_ = false;
    tipKey_.clear();
    tipExtra_.clear();
    tipText_.clear();
    tipLines_.clear();
}

// Box of the tooltip: its lines (wrapped so that the box fits in half the desktop's width), padding and 2 px frame;
// 12 px right of and 20 px below the pointer, pushed left to stay 4 px inside the desktop, or put above the pointer
// (8 px gap) when it would run past the bottom.
Rect Desktop::tipRect() const {
    const RawText raw;
    int w = 0, n = 0;
    for (const std::string& l : tipLines()) {
        w = std::max(w, int(Font::width(l, kTipPx)));
        ++n;
    }
    Rect r{tipAt_.x + 12, tipAt_.y + 20, w + 2 * (kTipPadX + 2), n * kTipLine + 2 * (kTipPadY + 2)};
    if (r.right() > width() - 4) r.x = std::max(4, width() - 4 - r.w);
    if (r.bottom() > height() - 4) r.y = std::max(4, tipAt_.y - 8 - r.h);
    return r;
}

// The tooltip has its own language (translateTip): its text is measured and drawn as it is.
void Desktop::paintTooltip(Painter& p) {
    const RawText raw;
    const Rect r = tipBox_;
    // White in every look (Indus, 06/12/2026 05:18): kPaper, which the Color look keeps white.
    p.fill(r, colors::kPaper);
    p.frame(r, 2, colors::kBlack);
    // Each 12 px line of text centred in its 14 px row.
    int y = r.y + 2 + kTipPadY + (kTipLine - kTipPx) / 2;
    for (const std::string& l : tipLines()) {
        p.text(l, r.x + 2 + kTipPadX, y, kTipPx, colors::kBlack);
        y += kTipLine;
    }
}

// ----------------------------------------------------------------------------------------------- Painting

void Desktop::invalidate(const Rect& r) noexcept {
    extentsValid_ = false;  // something changed: the windows' extents measured again (OU14)
    // While a window is laid out at its home place (setInvalidateShift), what is invalidated may also be a widget
    // that is not moved (another window): both places are repainted.
    if (shift_.x != 0 || shift_.y != 0) {
        const Point s = shift_;
        shift_ = {};
        invalidate(r);
        shift_ = s;
    }
    const Rect c = r.translated(shift_.x, shift_.y).intersect(bounds());
    if (c.empty()) return;
    merge(dirty_, c);
}

void Desktop::invalidateFrom(const Widget& w, const Rect& r) noexcept {
    // While a window is laid out at its home place, the places are shifted (setInvalidateShift): all of it.
    if (shift_.x != 0 || shift_.y != 0 || !root_) return invalidate(r);
    // The window holding w: its ancestor that is a child of the root. Popups, modal boxes and the root itself are
    // painted whole.
    const Widget* top = &w;
    while (top->parent_ && top->parent_ != root_) top = top->parent_;
    if (top->parent_ != root_) return invalidate(r);
    extentsValid_ = false;
    std::vector<Rect>& parts = parts_;
    std::vector<Rect>& next = nextParts_;
    parts.clear();
    parts.push_back(r.intersect(bounds()));
    const auto& kids = root_->children_;
    auto it = std::find(kids.begin(), kids.end(), top);
    if (it == kids.end()) return invalidate(r);
    // Each opaque window above it cuts its box out of the parts (up to four pieces each: above, below, left, right).
    for (++it; it != kids.end() && !parts.empty(); ++it) {
        const Widget& above = **it;
        if (!above.visible_) continue;
        const Rect b = above.bounds();
        next.clear();
        for (const Rect& q : parts) {
            const Rect in = q.intersect(b);
            if (in.empty()) {
                next.push_back(q);
                continue;
            }
            if (!above.covers(in)) {
                next.push_back(q);
                continue;
            }
            occluded_ += (long long)in.w * in.h;
            if (in.y > q.y) next.push_back({q.x, q.y, q.w, in.y - q.y});
            if (in.bottom() < q.bottom()) next.push_back({q.x, in.bottom(), q.w, q.bottom() - in.bottom()});
            if (in.x > q.x) next.push_back({q.x, in.y, in.x - q.x, in.h});
            if (in.right() < q.right()) next.push_back({in.right(), in.y, q.right() - in.right(), in.h});
        }
        parts.swap(next);
    }
    for (const Rect& q : parts)
        if (!q.empty()) invalidate(q);
}

bool Desktop::moveWindow(const Widget& w, Point d) noexcept {
    // Copied only with nothing over it: no menu, modal box, tooltip or held area, no window above on either place;
    // opaque, painting nothing outside its box; not laid out at another place (setInvalidateShift).
    if (!root_ || w.parent_ != root_ || !w.visible_ || shift_.x != 0 || shift_.y != 0) return false;
    if (!popups_.empty() || !modals_.empty() || tipShown_ || !held_.empty()) return false;
    extentsValid_ = false;  // the window is moved without a repaint (translate)
    const Rect from = w.bounds();
    if (!(w.extent() == from) || !(w.drawnBounds() == from) || !w.covers(from)) return false;
    const Rect to = from.translated(d.x, d.y), both = from.unite(to);
    const auto& kids = root_->children_;
    auto it = std::find(kids.begin(), kids.end(), &w);
    if (it == kids.end()) return false;
    for (++it; it != kids.end(); ++it)
        if ((*it)->visible_ && !(*it)->extent().intersect(both).empty()) return false;
    // What can be copied: the part of the old place on the desktop that lands on it.
    const Rect desk = bounds();
    const Rect src = from.intersect(desk).intersect(to.intersect(desk).translated(-d.x, -d.y));
    const Rect dst = src.translated(d.x, d.y);
    // Pending areas inside the source are not drawn yet: drawn again where they land.
    std::vector<Rect> stale;
    for (const Rect& r : dirty_)
        if (const Rect s = r.intersect(src); !s.empty()) stale.push_back(s.translated(d.x, d.y));
    if (!src.empty()) copies_.push_back({src, d, true});
    if (approxMoves_) approxMoved_ = &w;
    for (const Rect& s : stale) invalidate(s);
    // a less b, in up to four pieces (above, below, left, right).
    const auto less = [this](const Rect& a, const Rect& b) {
        const Rect in = a.intersect(b);
        if (in.empty()) return invalidate(a);
        if (in.y > a.y) invalidate({a.x, a.y, a.w, in.y - a.y});
        if (in.bottom() < a.bottom()) invalidate({a.x, in.bottom(), a.w, a.bottom() - in.bottom()});
        if (in.x > a.x) invalidate({a.x, in.y, in.x - a.x, in.h});
        if (in.right() < a.right()) invalidate({in.right(), in.y, a.right() - in.right(), in.h});
    };
    less(from, to);  // what it uncovers
    less(to, dst);   // what of it was not on the desktop
    return true;
}

bool Desktop::scrollArea(const Widget& w, const Rect& area, Point d) noexcept {
    if (!root_ || shift_.x != 0 || shift_.y != 0 || (d.x == 0 && d.y == 0)) return false;
    if (!popups_.empty() || !modals_.empty() || tipShown_ || !held_.empty()) return false;
    // w's window: its ancestor that is a child of the root, opaque over the area and fully drawn (no opacity group).
    const Widget* top = &w;
    Rect shown = area;
    for (const Widget* a = &w; a; a = a->parent_) {
        if (!a->visible_ || a->opacity() < 1) return false;
        if (a->clipsChildren() && a != &w) shown = shown.intersect(a->childArea());
        if (a->parent_ == root_) top = a;
    }
    if (top->parent_ != root_) return false;
    shown = shown.intersect(top->bounds()).intersect(bounds());
    if (shown.empty() || !top->covers(shown)) return false;
    const auto& kids = root_->children_;
    auto it = std::find(kids.begin(), kids.end(), top);
    if (it == kids.end()) return false;
    for (++it; it != kids.end(); ++it)
        if ((*it)->visible_ && !(*it)->extent().intersect(shown).empty()) return false;
    // What is copied: the part of the area shown that stays shown once moved.
    const Rect src = shown.intersect(shown.translated(-d.x, -d.y));
    const Rect dst = src.translated(d.x, d.y);
    std::vector<Rect> stale;  // pending areas inside the source, not drawn yet: drawn again where they land
    for (const Rect& r : dirty_)
        if (const Rect s = r.intersect(src); !s.empty()) stale.push_back(s.translated(d.x, d.y));
    if (!src.empty()) copies_.push_back({src, d});
    for (const Rect& s : stale) invalidate(s);
    // The area shown less what was copied into it, in up to four pieces.
    const Rect in = shown.intersect(dst);
    if (in.empty()) {
        invalidate(shown);
        return true;
    }
    if (in.y > shown.y) invalidate({shown.x, shown.y, shown.w, in.y - shown.y});
    if (in.bottom() < shown.bottom()) invalidate({shown.x, in.bottom(), shown.w, shown.bottom() - in.bottom()});
    if (in.x > shown.x) invalidate({shown.x, in.y, in.x - shown.x, in.h});
    if (in.right() < shown.right()) invalidate({in.right(), in.y, shown.right() - in.right(), in.h});
    return true;
}

void Desktop::dropped(const Widget& w) noexcept {
    // Only the window moved: a window closed during its drag leaves nothing for another one (B-4, review 25/11/2026).
    if (approxMoved_ != &w) return;
    approxMoved_ = nullptr;
    if (!w.visible_) return;
    const Rect b = w.extent();
    invalidateFrom(w, {b.x - 2, b.y - 2, b.w + 4, b.h + 4});
}

Point Desktop::stepFrom(Point from, Point want) const noexcept {
    const auto step = [q = moveStep_](int v) { return int(std::lround(double(v) / q)) * q; };
    return {from.x + step(want.x - from.x), from.y + step(want.y - from.y)};
}

void Desktop::merge(std::vector<Rect>& v, Rect c) {
    // Merge with each area touched (shared edge included); the union can touch others: start again from the beginning.
    const auto area = [](const Rect& r) { return (long long)std::max(0, r.w) * std::max(0, r.h); };
    for (size_t i = 0; i < v.size();) {
        const Rect& d = v[i];
        // Touching or overlapping, and their union not much larger than what they cover: the two strips a moved
        // window uncovers (an L) stay apart, or their union would be its whole old place.
        const Rect u = c.unite(d);
        const long long covered = area(c) + area(d) - area(c.intersect(d));
        if (c.x <= d.right() && d.x <= c.right() && c.y <= d.bottom() && d.y <= c.bottom() &&
            area(u) <= covered + covered / 4) {
            c = c.unite(d);
            v[i] = v.back();
            v.pop_back();
            i = 0;
        } else {
            ++i;
        }
    }
    if (v.size() == kMaxDirty) {
        // Full: c joins the area whose union with it grows the least, then the union is merged again. The
        // meters of a Mixer far apart no longer turn into the whole window every frame they all move.
        size_t best = 0;
        long long grow = -1;
        for (size_t i = 0; i < v.size(); ++i) {
            const long long g = area(c.unite(v[i])) - area(v[i]) - area(c);
            if (grow < 0 || g < grow) grow = g, best = i;
        }
        c = c.unite(v[best]);
        v[best] = v.back();
        v.pop_back();
        merge(v, c);
        return;
    }
    v.push_back(c);
}

// paint(), the children (clipped to childArea() when the widget clips them), then paintOver(). A widget outside the
// clip is not painted, but its children are still visited: they can overflow it.
void Desktop::paintTree(Painter& p, Widget& w) {
    if (!w.visible_) return;
    const double a = w.opacity();
    // The group blends the children that overflow the widget too (CSS opacity).
    const Rect area = a < 1 ? w.extent().intersect(p.clip()) : Rect{};
    const bool group = !area.empty();
    if (group) p.beginOpacity(area, a);
    // The topmost child that hides the whole area (an opaque window, WindowFrame::covers) leaves out what lies below it:
    // w's own painting and the children under it.
    size_t first = w.children_.size();
    while (first > 0 && !(w.children_[first - 1]->visible_ && w.children_[first - 1]->covers(p.clip()))) --first;
    const bool hidden = first > 0;
    if (hidden) --first;
    if (!hidden && !w.drawnBounds().intersect(p.clip()).empty()) w.paint(p);
    const Rect clip = p.clip();
    if (w.clipsChildren()) p.setClip(clip.intersect(w.childArea()));
    if (!p.clip().empty())
        for (size_t k = first; k < w.children_.size(); ++k) {
            Widget& c = *w.children_[k];
            // The desktop's windows (Indus, 20/11/2026 02:57): one whose part in the area is outside it, or
            // hidden by an opaque window above, is not painted at all.
            if (&w == root_ && c.visible_) {
                const bool known = extentsValid_ && extentsGeneration_ == Widget::treeGeneration() &&
                                   rootExtents_.size() == w.children_.size();
                const Rect e = (known ? rootExtents_[k] : c.extent()).intersect(p.clip());
                if (e.empty()) continue;
                bool under = false;
                for (size_t j = k + 1; j < w.children_.size() && !under; ++j)
                    under = w.children_[j]->visible_ && w.children_[j]->covers(e);
                if (under) continue;
                // Its greys from its own corner.
                p.setDitherOrigin({c.bounds().x, c.bounds().y});
                paintTree(p, c);
                p.setDitherOrigin({});
                continue;
            }
            paintTree(p, c);
        }
    p.setClip(clip);
    if (!w.drawnBounds().intersect(p.clip()).empty()) w.paintOver(p);
    if (group) p.endOpacity();
}

// Software backend: repaints the pending areas into the desktop's own framebuffer (gemshot, tests).
Rect Desktop::paint() {
    Rect all;
    takePending();
    // The moved windows' pixels first, then the areas on and around them.
    for (const Copy& c : copied_) {
        surface_.copy(c.from, c.by);
        all = all.unite(c.from.translated(c.by.x, c.by.y).intersect(bounds()));
    }
    // One Painter per area: each starts with its own clip and no open opacity group.
    for (const Rect& r : painted_) {
        Painter p(surface_);
        draw(p, r);
        all = all.unite(r);
    }
    return all;
}

// The extents of the root's windows for the areas of this frame (OU14).
void Desktop::measureRootExtents() noexcept {
    extentsValid_ = false;
    if (!root_) return;
    rootExtents_.clear();
    for (const Widget* c : root_->children_) rootExtents_.push_back(c->visible_ ? c->extent() : Rect{});
    extentsGeneration_ = Widget::treeGeneration();
    extentsValid_ = true;
}

const std::vector<Rect>& Desktop::takePending() noexcept {
    extentsValid_ = false;
    painted_.clear();
    copied_.swap(copies_);
    copies_.clear();
    // An animated modal box on top, with no menu or tooltip over it: once it and its veil are painted, only
    // what falls on it is, the rest waits; closed, the areas held are painted.
    const Widget* m = topModal();
    const bool popupOver = !popups_.empty() && popupLevel_.back() == modals_.size();
    const bool hold = m && m->visible_ && m->animated() && !popupOver && !tipShown_ && m == shownAnimated_;
    // Remembered only on a frame with nothing over it: a tooltip or a menu closed over the box is then painted away in
    // full on the next frame, its pixels outside the box included (review 22/11/2026, R18).
    shownAnimated_ = m && m->visible_ && m->animated() && !popupOver && !tipShown_ ? m : nullptr;
    if (hold) {
        const Rect box = m->drawnBounds();
        for (const Rect& r : dirty_) {
            const Rect in = r.intersect(box);
            if (!in.empty()) merge(painted_, in);
            if (!(in == r)) merge(held_, r);
        }
        dirty_.clear();
        if (!painted_.empty()) measureRootExtents();
        return painted_;
    }
    for (const Rect& r : held_) merge(dirty_, r);
    held_.clear();
    painted_.swap(dirty_);  // invalidations made during painting go to the next frame
    if (!painted_.empty()) measureRootExtents();
    return painted_;
}

// Layers from the bottom: the root and its windows, the menus, then each modal box over its own veil with the menus
// opened over it, and the tooltip on top of everything. The highest box that covers r hides the layers below it.
void Desktop::draw(Painter& p, const Rect& r) {
    p.setClip(r);
    size_t first = modals_.size();  // level painted first (0: the root)
    while (first > 0 && !(modals_[first - 1]->visible_ && modals_[first - 1]->covers(r))) --first;
    size_t i = 0;
    if (first == 0) {
        if (root_) paintTree(p, *root_);
        else p.fill(r, colors::kBlack);
    } else {
        while (i < popups_.size() && popupLevel_[i] < first) ++i;
    }
    for (size_t level = first; level <= modals_.size(); ++level) {
        if (level > 0) {
            if (level > first) p.shade(r, colors::kBlack, 0.25);  // veil rgba(0, 0, 0, 0.25) below each box
            paintTree(p, *modals_[level - 1]);
        }
        for (; i < popups_.size() && popupLevel_[i] <= level; ++i) paintTree(p, *popups_[i]);
    }
    if (tipShown_) paintTooltip(p);
}

}  // namespace stym::gemui
