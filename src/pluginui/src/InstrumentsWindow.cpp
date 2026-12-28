// STYM2149 — pluginui: Instruments window (slots, Store, Load, Rename, Clear, exchange with Patches, bank tools)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/InstrumentsWindow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "plugincore/FactoryPatches.h"
#include "plugincore/Mapping.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::MenuItem;
using gemui::Rect;

namespace {
// Padding of the content, gap between the columns, gap between the slot buttons of a column (px).
constexpr double kPad = 8, kGap = 8, kRowGap = 4;
constexpr int kRows = InstrumentsWindow::kRows;  // 16 rows: 1-16, 17-32 on the first page
// Width a column takes in a wider window: the two columns of kWidth.
constexpr double kColumnW = (InstrumentsWindow::kWidth - 12 - 2 * kPad - kGap) / 2;
constexpr int kSmallPx = 8;          // the small font (6x6) of the tags
constexpr double kTypeAheadMs = 1000;  // letters typed further apart start a new search

// ASCII lower case, for the type-ahead (names are compared case-insensitively).
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}
}  // namespace

// ------------------------------------------------------------------------------------------- InsSlot

void InsSlot::setTag(std::string tag, std::string uses) {
    if (tag == tag_ && uses == uses_) return;
    tag_ = std::move(tag);
    uses_ = std::move(uses);
    repaint();
}

void InsSlot::setLabel(std::string full) {
    full_ = std::move(full);
    fit();
}

void InsSlot::fit() {
    std::string t = full_;
    const double tagW = std::max(gemui::Font::width(tag_, kSmallPx, 0, gemui::Face::kSmall),
                                 gemui::Font::width(uses_, kSmallPx, 0, gemui::Face::kSmall));
    // A name the user gave only (a translated text shortened would not be found in its language); measured as drawn.
    const gemui::RawText rawScope(raw());
    // The button's border and padding (2 + 8 px on either side), then the tags' column (4 px from the edge).
    const double room = bounds().w - 20 - (tagW > 0 ? tagW + 4 : 0);
    if (raw() && bounds().w > 0)
        while (t.size() > 3 && gemui::Font::width(t, px()) > room) {
            t.pop_back();
            while (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0x80) t.pop_back();  // a whole UTF-8 character
        }
    setText(t);
}

int InsSlot::rowHeight() const noexcept {
    const gemui::Font::LineBox dash = gemui::Font::lineBox("\u2014", px()), plain = gemui::Font::lineBox({}, px());
    const gemui::RawText scope(raw());
    const gemui::Font::LineBox own = gemui::Font::lineBox(text(), px());
    return naturalHeight() - (own.height() - plain.height()) + std::max(0, dash.height() - plain.height());
}

// The button, then its two small tags at the right, in the button's ink (white on a pressed or held button).
void InsSlot::paint(gemui::Painter& p) {
    Button::paint(p);
    if (!visible() || (tag_.empty() && uses_.empty())) return;
    const Rect r = bounds();
    const bool inverse = on() || (held_ && !dragging_);
    const gemui::Color ink = inverse ? (gemui::falconLook() ? gemui::colors::kPaper : gemui::colors::kWhite)
                                     : gemui::colors::kBlack;
    const gemui::RawText raw(true);  // abbreviations and numbers
    const double inset = 4;
    if (!tag_.empty()) {
        const double w = gemui::Font::width(tag_, kSmallPx, 0, gemui::Face::kSmall);
        p.text(tag_, r.right() - inset - w, r.y + 3, kSmallPx, ink, 0, gemui::Face::kSmall);
    }
    if (!uses_.empty()) {
        const double w = gemui::Font::width(uses_, kSmallPx, 0, gemui::Face::kSmall);
        p.text(uses_, r.right() - inset - w, r.bottom() - 3 - 6, kSmallPx, ink, 0, gemui::Face::kSmall);
    }
}

// Alt+click is taken here (no press shown); otherwise the press is noted as the possible start of a drag.
void InsSlot::mouseDown(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Left && e.mods.alt) {  // listen, without loading
        if (onAlt) onAlt();
        return;
    }
    down_ = e.pos;
    dragging_ = false;
    held_ = e.button == gemui::MouseButton::Left && enabled() && !greyed();
    Button::mouseDown(e);
}

void InsSlot::mouseDrag(const gemui::MouseEvent& e) {
    if (!held_ || dragging_) return;
    if (std::hypot(e.pos.x - down_.x, e.pos.y - down_.y) < 5) return;
    dragging_ = true;
    copy_ = e.mods.ctrl;
    repaint();
}

// A release after a drag is a drop, never a click; otherwise the button handles it (onClick).
void InsSlot::mouseUp(const gemui::MouseEvent& e) {
    const bool drop = held_ && dragging_;
    held_ = false;
    dragging_ = false;
    if (!drop) {
        Button::mouseUp(e);
        return;
    }
    Button::mouseCancel();  // no click
    if (onDrop) {
        const auto f = onDrop;  // the drop rebuilds the page
        f(e.pos, copy_ || e.mods.ctrl);
    }
}

void InsSlot::mouseCancel() {
    held_ = false;
    dragging_ = false;
    Button::mouseCancel();
}

gemui::Pointer InsSlot::pointer() const noexcept { return dragging_ ? gemui::Pointer::Move : Button::pointer(); }

// ------------------------------------------------------------------------------------------- window

InstrumentsWindow::InstrumentsWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), double(kWidth), 90});  // provisional height: layout() sets the real one
}

void InstrumentsWindow::build() {
    setTitle("INSTRUMENTS");
    add(hint_);
    add(sep_);
    for (Button& b : slots_) add(b);
    add(prev_);
    add(pageLab_);
    add(next_);
    add(hex_);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&used_, &write_, &clean_, &bank_}) add(*w);
    hex_.setTip("Show the instrument numbers in hexadecimal, 001 to FFF as in the Tracker's INS column");
    pageLab_.setRaw(true);  // slot numbers
    pageLab_.setTip("The slots of the page: click to type the number of a slot to go to");
    prev_.setTip("The instruments before (Page Up; right click: the first page; the wheel)");
    next_.setTip("The instruments after (Page Down; right click: the last page; the wheel)");
    used_.setTip("Show only the slots that hold an instrument");
    write_.setTip("The notes typed in the Tracker or drawn in the Piano Roll take the track's instrument in their INS "
                  "row, as in a tracker");
    clean_.setPopup(true);
    clean_.setTip("Remove the instruments no step uses, or renumber them from 1");
    bank_.setPopup(true);
    bank_.setTip("Export the instruments to a file, or import them from one");
    setResizable(true);  // 3 or 4 columns when wider
    // The bars on the edges (Indus, 02/12/2026 21:04), as the Patches window's: the vertical one the pages.
    setEdgeBars(kBarW);
    hbar_.setHorizontal(true);
    vbar_.setId("insVBar");
    hbar_.setId("insHBar");
    hbar_.setTip(prev_.tip());  // the pages, as < and > (Indus, 04/12/2026 04:47)
    add(vbar_);
    add(hbar_);
}

void InstrumentsWindow::wire() {
    onClose = [this] { m_.syncWindowButtons(); };
    onResize = [this](int w, int) {
        userW_ = std::max(kWidth, w - kBarW);
        m_.host_.setPreference("insWidth", std::to_string(userW_));
        refresh();
    };
    for (int i = 0; i < kMaxPageSlots; ++i) {
        InsSlot& b = slots_[size_t(i)];
        b.onClick = [this, i] {
            const int k = slotAt(i);
            if (k < 0) return;
            m_.host_.session().insCursor = k;
            if (at(k).used) loadIntoChannel(k);
            else storeChannel(k);
        };
        b.onDoubleClick = [this, i] {
            if (const int k = slotAt(i); k >= 0 && at(k).used) openSound(k);
        };
        b.onContext = [this, i](gemui::Point) {
            if (const int k = slotAt(i); k >= 0) slotMenu(k);
        };
        b.onAlt = [this, i] {
            if (const int k = slotAt(i); k >= 0) audition(k);
        };
        b.onDrop = [this, i](gemui::Point p, bool copy) {
            const int from = slotAt(i);
            for (int j = 0; j < pageSlots(); ++j)
                if (j != i && slots_[size_t(j)].visible() && slots_[size_t(j)].bounds().contains(p)) {
                    if (const int to = slotAt(j); from >= 0 && to >= 0) move(from, to, copy);
                    return;
                }
        };
    }
    prev_.onClick = [this] { setPage(page_ - 1); };
    next_.onClick = [this] { setPage(page_ + 1); };
    hbar_.onChange = [this](double v) { setPage(int(std::lround(v))); };
    prev_.onContext = [this](gemui::Point) { setPage(0); };
    next_.onContext = [this](gemui::Point) { setPage(pages() - 1); };
    pageLab_.onClick = [this] { typeSlot(); };
    hex_.onChange = [this](bool on) {  // a preference of the interface
        m_.host_.setPreference("insHex", on ? "1" : "0");
        refresh();
    };
    used_.onChange = [this](bool on) {
        m_.host_.session().insUsedOnly = on;
        page_ = 0;
        if (const int k = cursor(); k >= 0) goTo(k);
        else refresh();
    };
    write_.onChange = [this](bool on) { m_.host_.setPreference("insWrite", on ? "1" : "0"); };
    clean_.onClick = [this] {
        std::vector<MenuItem> items(2);
        items[0].label = "Remove unused";
        items[0].tip = "Empty the slots that no step and no track uses (one undo step)";
        items[0].pick = [this] { removeUnused(); };
        items[1].label = "Compact";
        items[1].tip = "Renumber the instruments from 1 without gaps; the INS rows and the tracks follow (one undo step)";
        items[1].pick = [this] { compact(); };
        m_.popup(clean_, std::move(items), -1);
    };
    bank_.onClick = [this] {
        std::vector<MenuItem> items(2);
        items[0].label = "Export...";
        items[0].tip = "Write every instrument of the project to a file, with its slot";
        items[0].pick = [this] { exportBank(); };
        items[1].label = "Import...";
        items[1].tip = "Read the instruments of a file into their slots (into empty ones when they name none)";
        items[1].pick = [this] {
            m_.openPatchLibrary([this](const std::string& text) { importBankText(text); });
        };
        m_.popup(bank_, std::move(items), -1);
    };
}

// 1-based, in decimal or as three hexadecimal digits ("00A") like the Tracker's INS column.
std::string InstrumentsWindow::number(int k) const {
    if (!hex_.checked()) return std::to_string(k + 1);
    char s[8];
    std::snprintf(s, sizeof s, "%03X", unsigned(k + 1));
    return s;
}

int InstrumentsWindow::count() const noexcept { return plugin::slotCount(m_.extras_, plugin::SlotKind::Instruments); }

void InstrumentsWindow::shownSlots(std::vector<int>& out) const {
    out.clear();
    const int n = count();
    const bool usedOnly = m_.host_.session().insUsedOnly;
    for (int k = 0; k < n; ++k)
        if (!usedOnly || at(k).used) out.push_back(k);
}

int InstrumentsWindow::pages() const noexcept {
    int n = count();  // the slots shown, counted again: the window may be closed (shown_ not filled)
    if (m_.host_.session().insUsedOnly) {
        n = 0;
        for (int k = 0, c = count(); k < c; ++k) n += at(k).used ? 1 : 0;
    }
    return std::max(1, (n + pageSlots() - 1) / pageSlots());
}

// Button i of the page shows shown_[page_ * pageSlots() + i].
int InstrumentsWindow::slotAt(int i) const noexcept {
    const size_t at = size_t(page_ * pageSlots() + i);
    return i >= 0 && i < pageSlots() && at < shown_.size() ? shown_[at] : -1;
}

int InstrumentsWindow::cursor() const noexcept {
    const int k = m_.host_.session().insCursor;
    return k >= 0 && k < count() ? k : -1;
}

void InstrumentsWindow::setPage(int page) {
    page_ = std::clamp(page, 0, pages() - 1);
    refresh();
}

void InstrumentsWindow::goTo(int k) {
    if (k < 0 || k >= count()) return;
    m_.host_.session().insCursor = k;
    shownSlots(shown_);
    const auto it = std::find(shown_.begin(), shown_.end(), k);
    if (it != shown_.end()) page_ = int(it - shown_.begin()) / pageSlots();
    refresh();
}

const plugin::Instrument& InstrumentsWindow::at(int k) const { return m_.extras_.instruments[size_t(k)]; }

int InstrumentsWindow::stepLoaded(int by) {
    const int n = count();
    if (n <= 0 || by == 0) return -1;
    const int fam = MainWindow::generatorFamily(plugin::effectiveGenerator(m_.values_, m_.cur_));
    int k = stepped_ >= 0 && stepped_ < n ? stepped_ : (cursor() >= 0 ? cursor() : (by > 0 ? -1 : n));
    for (int i = 0; i < n; ++i) {
        k += by > 0 ? 1 : -1;
        if (k < 0 || k >= n) return -1;  // no wrap: the first or last instrument stays
        if (at(k).used && MainWindow::generatorFamily(at(k).patch.generator) == fam) {
            loadIntoChannel(k);
            stepped_ = k;
            if (isOpen()) goTo(k);
            return k;
        }
    }
    return -1;
}

// The undo step keeps the slots listed as they are now (and, with renumber, the INS rows and the tracks' instruments);
// then the change goes to the host, which publishes it to the audio thread, and the state is read back.
void InstrumentsWindow::edit(std::vector<int> slots, bool renumber,
                             const std::function<void(plugin::NonParamState&)>& fn) {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Instr;
    e.index = renumber ? 1 : 0;
    e.insSlots = std::move(slots);
    m_.host_.session().undo.push(m_.undoEntryLike(e));
    m_.host_.editExtras(fn);
    m_.pullExtras();  // windows refreshed (INS row of the Piano Roll included)
}

// ------------------------------------------------------------------------------------------- actions

void InstrumentsWindow::storeChannel(int k) {
    // Name asked as for a patch; an empty name stores nothing. The slot keeps its proposed name.
    const std::string name = at(k).used ? at(k).name : "Instrument " + std::to_string(k + 1);
    prompt("Instrument " + std::to_string(k + 1) + " name:", name, [this, k](const std::string& n) {
        const std::string clean = plugin::cleanInstrumentName(n);
        if (clean.empty()) return;
        // The slot becomes the track's instrument.
        plugin::Instrument ins = plugin::captureInstrument(clean, m_.projectValues(), m_.extras_, m_.cur_);  // not the curves' (73)
        edit({k}, true, [k, t = m_.cur_, &ins](plugin::NonParamState& s) {
            s.instruments[size_t(k)] = std::move(ins);
            s.trackInstruments[size_t(t)] = uint16_t(k + 1);
        });
    });
}

void InstrumentsWindow::loadIntoChannel(int k, int track) {
    // Like loading a patch (libApply): one undo step of the focused track.
    if (!at(k).used) return;
    const int t = track >= 0 && track < plugin::kTracks ? track : m_.cur_;
    // An instrument of another family than the track's generator is not loaded (B-5): the INSTRUMENT
    // menu greys it, and a click on the slot of this window loaded it all the same.
    if (MainWindow::generatorFamily(at(k).patch.generator) !=
        MainWindow::generatorFamily(plugin::effectiveGenerator(m_.values_, t))) {
        m_.showMessage("This track does not play instruments of this kind: change its sound generator first.");
        return;
    }
    const plugin::PatchChange c = plugin::instrumentChange(at(k), m_.extras_, t);
    // armCur takes the track as it is; pushCur at the end pushes it once. Each host parameter that differs is set in
    // a host gesture of its own, and values_ is read back from the host.
    // Another track than the focused one (the Digidrum part of a merged column of the Tracker): its own undo
    // step, taken the same way.
    std::optional<UndoEntry> other;
    if (t != m_.cur_) {
        UndoEntry e;
        e.kind = UndoEntry::Kind::Track;
        e.index = t;
        other = m_.undoEntryLike(e);
    } else {
        m_.armCur();
    }
    for (const auto& [i, v] : c.params) {
        if (m_.host_.param(i) == v) continue;
        m_.host_.beginGesture(i);
        m_.host_.setParam(i, v);
        m_.host_.endGesture(i);
        m_.values_[size_t(i)] = m_.host_.param(i);
    }
    m_.host_.editExtras([&](plugin::NonParamState& s) {
        s.tracks[size_t(t)] = c.track;
        s.trackInstruments[size_t(t)] = uint16_t(k + 1);  // shown in the GENERATOR frame
    });
    m_.pullExtras();
    if (!other) m_.pushCur();
    else if (!(m_.undoEntryLike(*other) == *other)) m_.host_.session().undo.push(std::move(*other));
}

void InstrumentsWindow::rename(int k) {
    if (!at(k).used) return;
    const std::string title = "Rename instrument " + std::to_string(k + 1) + ":";
    prompt(title, plugin::instrumentLabel(at(k), k), [this, k](const std::string& n) {
        const std::string clean = plugin::cleanInstrumentName(n);
        if (clean.empty() || !at(k).used || clean == at(k).name) return;
        edit({k}, false, [k, &clean](plugin::NonParamState& s) { s.instruments[size_t(k)].name = clean; });
    });
}

void InstrumentsWindow::clear(int k) {
    // The steps that point to it play the sound of their track; their INS row keeps the number.
    if (at(k).used) edit({k}, false, [k](plugin::NonParamState& s) { s.instruments[size_t(k)] = plugin::Instrument{}; });
}

void InstrumentsWindow::saveToPatches(int k) {
    if (!at(k).used) return;
    plugin::Instrument ins = at(k);
    ins.name = plugin::instrumentLabel(ins, k);
    m_.patches().append(plugin::instrumentEntry(ins));
}

// Search over every slot (plugin::kInstruments), past the count set in Settings: the count grows to the last used one.
int InstrumentsWindow::storeEntry(const plugin::PatchEntry& e) {
    for (int k = 0; k < plugin::kInstruments; ++k) {
        if (at(k).used) continue;
        plugin::Instrument ins = plugin::instrumentFromEntry(e);
        edit({k}, false, [k, &ins](plugin::NonParamState& s) { s.instruments[size_t(k)] = std::move(ins); });
        if (isOpen()) goTo(k);
        return k;
    }
    return -1;
}

// The library is read from disk again; the menu opens under slot k's button when it is on the page.
void InstrumentsWindow::loadFromPatches(int k) {
    const std::vector<plugin::PatchEntry> lib = m_.patches().reload();
    std::vector<MenuItem> items;
    for (const plugin::PatchEntry& e : lib) {
        MenuItem m;
        m.label = plugin::patchName(e);
        m.pick = [this, k, e] {
            plugin::Instrument ins = plugin::instrumentFromEntry(e);
            edit({k}, false, [k, &ins](plugin::NonParamState& s) { s.instruments[size_t(k)] = std::move(ins); });
        };
        items.push_back(std::move(m));
    }
    if (items.empty()) {
        MenuItem m;
        m.label = "Library is empty";
        m.disabled = true;
        m.why = "Patches: Save current stores the focused channel sound";
        items.push_back(std::move(m));
    }
    gemui::Widget& anchor = slotAt(0) >= 0 ? static_cast<gemui::Widget&>(slots_[0]) : *this;
    for (int i = 0; i < pageSlots(); ++i)
        if (slotAt(i) == k) {
            m_.popup(slots_[size_t(i)], std::move(items), -1, true);
            return;
        }
    m_.popup(anchor, std::move(items), -1, true);
}

// ----------------------------------------

void InstrumentsWindow::audition(int k) {
    // The track's octave, C: the note the Piano Roll's keys start from. The track's sound stays (SeqPreview with an
    // instrument).
    if (!at(k).used) return;
    m_.host_.session().insCursor = k;
    const int note = std::clamp((m_.seq_.trackOct() + 1) * 12, 0, 127);
    m_.host_.seqCommand(Host::SeqCommand::InsPreview, m_.cur_, note, k + 1);
    refresh();
}

// Copy and paste go through the session's clipboard (insClip), kept while the plugin instance lives.
void InstrumentsWindow::copy(int k) {
    if (at(k).used) m_.host_.session().insClip = at(k);
}

void InstrumentsWindow::paste(int k) {
    const std::optional<plugin::Instrument>& clip = m_.host_.session().insClip;
    if (!clip || k < 0 || k >= plugin::kInstruments || at(k) == *clip) return;
    plugin::Instrument ins = *clip;
    edit({k}, false, [k, &ins](plugin::NonParamState& s) { s.instruments[size_t(k)] = std::move(ins); });
}

void InstrumentsWindow::duplicate(int k) {
    if (!at(k).used) return;
    const int n = plugin::kInstruments;
    for (int d = 1; d < n; ++d) {
        const int to = (k + d) % n;
        if (at(to).used) continue;
        plugin::Instrument ins = at(k);
        edit({to}, false, [to, &ins](plugin::NonParamState& s) { s.instruments[size_t(to)] = std::move(ins); });
        goTo(to);
        return;
    }
}

// renumber: the INS rows and tracks that name a or b follow the swap (plugin::swapInstruments).
void InstrumentsWindow::swap(int a, int b) {
    if (a == b || a < 0 || b < 0 || a >= plugin::kInstruments || b >= plugin::kInstruments) return;
    if (!at(a).used && !at(b).used) return;
    edit({a, b}, true, [a, b](plugin::NonParamState& s) { plugin::swapInstruments(s, a, b); });
    goTo(b);
}

void InstrumentsWindow::move(int from, int to, bool copyIt) {
    if (from == to || !at(from).used) return;
    if (!copyIt) {
        swap(from, to);  // onto an empty slot: a move; onto another instrument: the two exchanged
        return;
    }
    plugin::Instrument ins = at(from);
    edit({to}, false, [to, &ins](plugin::NonParamState& s) { s.instruments[size_t(to)] = std::move(ins); });
    goTo(to);
}

// Unused: no step names it and no track has it as its instrument.
void InstrumentsWindow::removeUnused() {
    const std::vector<int> use = plugin::instrumentUse(m_.extras_);
    std::vector<int> slots;
    for (int k = 0; k < plugin::kInstruments; ++k) {
        if (!at(k).used || use[size_t(k)] > 0) continue;
        const auto& ti = m_.extras_.trackInstruments;
        if (std::find(ti.begin(), ti.end(), uint16_t(k + 1)) != ti.end()) continue;  // a track plays it
        slots.push_back(k);
    }
    if (slots.empty()) return;
    edit(slots, false, [&slots](plugin::NonParamState& s) {
        for (int k : slots) s.instruments[size_t(k)] = plugin::Instrument{};
    });
}

// The undo step keeps every slot up to the last used one, which compactInstruments may move.
void InstrumentsWindow::compact() {
    std::vector<int> slots;
    int last = -1;
    for (int k = 0; k < plugin::kInstruments; ++k)
        if (at(k).used) last = k;
    for (int k = 0; k <= last; ++k) slots.push_back(k);
    int used = 0;  // no gap: no undo step
    for (int k = 0; k <= last; ++k) used += at(k).used ? 1 : 0;
    if (used == last + 1) return;
    edit(std::move(slots), true, [](plugin::NonParamState& s) { plugin::compactInstruments(s); });
    page_ = 0;
    refresh();
}

void InstrumentsWindow::exportBank() {
    Host::FileDialog d;
    d.title = "Export the instruments";
    d.patterns = "*.json";
    d.path = m_.host_.session().patchFile;
    d.name = "stym2149-instruments.json";
    std::string text = plugin::dumpInstrumentBank(m_.extras_);
    m_.host_.chooseFileToSave(d, [this, text = std::move(text)](const std::string& path) {
        const std::string file = plugin::ensureJson(path);
        if (!file.empty()) m_.writeFile(file, text);
    });
}

// `newer`: the file was written by a newer version of STYM2149; the user is told after the import.
void InstrumentsWindow::importBankText(const std::string& text) {
    bool newer = false;
    const auto read = plugin::parseInstrumentBank(text, &newer);
    if (!read || read->empty()) {
        m_.showMessage("Not a valid instrument file.");
        return;
    }
    // The slots the file names, then the others into the empty slots in order.
    std::vector<std::pair<int, plugin::Instrument>> put;
    std::vector<bool> taken(size_t(plugin::kInstruments), false);
    for (const auto& [k, ins] : *read)
        if (k >= 0) {
            put.emplace_back(k, ins);
            taken[size_t(k)] = true;
        }
    int free = 0;
    for (const auto& [k, ins] : *read) {
        if (k >= 0) continue;
        while (free < plugin::kInstruments && (taken[size_t(free)] || at(free).used)) ++free;
        if (free >= plugin::kInstruments) break;
        put.emplace_back(free, ins);
        taken[size_t(free)] = true;
    }
    std::vector<int> slots;
    for (const auto& p : put) slots.push_back(p.first);
    edit(slots, false, [&put](plugin::NonParamState& s) {
        for (const auto& [k, ins] : put) s.instruments[size_t(k)] = ins;
    });
    if (newer) m_.newerFileAlert();
}

void InstrumentsWindow::openSound(int k) {
    // The first click loaded it into the focused track: its sound is the GENERATOR frame's, and the Modulation window
    // shows its table. Store channel on the slot keeps the changes in the instrument.
    if (m_.trackInstrument(m_.cur_) != k + 1) loadIntoChannel(k);
    m_.modulation().show();
}

// The number is typed in the base shown (Hexadecimal box).
void InstrumentsWindow::typeSlot() {
    prompt("Go to instrument:", number(std::max(0, cursor())), [this](const std::string& t) {
        const long n = std::strtol(t.c_str(), nullptr, hex_.checked() ? 16 : 10);
        if (n >= 1 && n <= count()) goTo(int(n - 1));
    }, 4);
}

// The cursor moves within the slots listed (Used only skips the empty ones); no cursor yet: the page's first slot.
void InstrumentsWindow::moveCursor(int by) {
    if (shown_.empty()) return;
    const int k = cursor();
    auto it = std::find(shown_.begin(), shown_.end(), k);
    int pos = it == shown_.end() ? page_ * pageSlots() : int(it - shown_.begin()) + by;
    pos = std::clamp(pos, 0, int(shown_.size()) - 1);
    goTo(shown_[size_t(pos)]);
}

// Letters typed within kTypeAheadMs of each other build one prefix; the search starts at the cursor and wraps.
void InstrumentsWindow::search(char32_t c) {
    const double now = m_.desk_.now();
    if (now - typedAt_ > kTypeAheadMs) typed_.clear();
    typedAt_ = now;
    typed_.push_back(char(c));
    const std::string want = lower(typed_);
    const int n = count(), from = std::max(0, cursor());
    for (int d = 0; d < n; ++d) {
        const int k = (from + d) % n;
        if (at(k).used && lower(plugin::instrumentLabel(at(k), k)).rfind(want, 0) == 0) {
            goTo(k);
            return;
        }
    }
}

// Ctrl+C/V/D on the cursor's slot; arrows (Left/Right: a column), Page Up/Down, Home/End; Enter loads or stores,
// Delete clears, F2 renames; a printable character searches the names.
bool InstrumentsWindow::key(const gemui::KeyEvent& e) {
    using gemui::Key;
    const int k = cursor();
    if (e.mods.ctrl && !e.mods.alt && e.key == Key::Character) {
        const char32_t c = e.ch < 128 ? char32_t(std::tolower(int(e.ch))) : e.ch;
        if (c == U'c' && k >= 0) copy(k);
        else if (c == U'v' && k >= 0) paste(k);
        else if (c == U'd' && k >= 0) duplicate(k);
        else return false;
        return true;
    }
    if (e.mods.ctrl || e.mods.alt) return false;
    switch (e.key) {
    case Key::Up: moveCursor(-1); return true;
    case Key::Down: moveCursor(1); return true;
    case Key::Left: moveCursor(-kRows); return true;
    case Key::Right: moveCursor(kRows); return true;
    case Key::PageUp: moveCursor(-pageSlots()); return true;
    case Key::PageDown: moveCursor(pageSlots()); return true;
    case Key::Home: moveCursor(-int(shown_.size())); return true;
    case Key::End: moveCursor(int(shown_.size())); return true;
    case Key::Enter:
        if (k < 0) return false;
        if (at(k).used) loadIntoChannel(k);
        else storeChannel(k);
        return true;
    case Key::Delete:
        if (k < 0) return false;
        clear(k);
        return true;
    case Key::Function:
        if (e.code != 2 || k < 0) return false;
        rename(k);
        return true;
    case Key::Character:
        if (e.ch > U' ' && e.ch < 127) {
            search(e.ch);
            return true;
        }
        return false;
    default: return false;
    }
}

// The wheel turns the pages.
bool InstrumentsWindow::mouseWheel(const gemui::WheelEvent& e) {
    if (e.dy == 0) return false;
    setPage(page_ + (e.dy > 0 ? 1 : -1));
    return true;
}

// Actions needing an instrument are greyed on an empty slot, Paste while nothing was copied.
void InstrumentsWindow::slotMenu(int k) {
    const bool used = at(k).used;
    std::vector<MenuItem> items;
    auto item = [&](const char* label, bool needs, std::function<void()> pick) {
        MenuItem m;
        m.label = label;
        m.pick = std::move(pick);
        if (needs && !used) {
            m.disabled = true;
            m.why = "Empty slot";
        }
        items.push_back(std::move(m));
    };
    item("Store channel", false, [this, k] { storeChannel(k); });
    item("Load into channel", true, [this, k] { loadIntoChannel(k); });
    item("Rename", true, [this, k] { rename(k); });
    items.push_back(MenuItem::separatorItem());
    item("Copy", true, [this, k] { copy(k); });
    item("Paste", false, [this, k] { paste(k); });
    if (!m_.host_.session().insClip) {
        items.back().disabled = true;
        items.back().why = "Nothing copied";
    }
    item("Duplicate", true, [this, k] { duplicate(k); });
    item("Swap with...", true, [this, k] {
        prompt("Swap instrument " + std::to_string(k + 1) + " with:", "", [this, k](const std::string& t) {
            const long n = std::strtol(t.c_str(), nullptr, hex_.checked() ? 16 : 10);
            if (n >= 1 && n <= plugin::kInstruments) swap(k, int(n - 1));
        }, 4);
    });
    items.push_back(MenuItem::separatorItem());
    item("Save to Patches", true, [this, k] { saveToPatches(k); });
    item("Load from Patches", false, [this, k] { loadFromPatches(k); });
    items.push_back(MenuItem::separatorItem());
    item("Clear", true, [this, k] { clear(k); });
    for (int i = 0; i < pageSlots(); ++i)
        if (slotAt(i) == k) {
            m_.trackPopup(slots_[size_t(i)], std::move(items), -1);
            return;
        }
}

// A GEM prompt box (Cancel, OK) over the desktop; `ok` runs only on OK.
void InstrumentsWindow::prompt(const std::string& message, const std::string& text,
                               std::function<void(const std::string&)> ok, int chars) {
    gemui::Alert::Spec spec;
    spec.lines = {{message}};
    spec.promptButtons();
    spec.inputText = text;
    spec.inputChars = chars;
    gemui::Alert::open(m_.desk_, std::move(spec), [ok = std::move(ok)](int button, const std::string& t) {
        if (button == gemui::Alert::kPromptOk) ok(t);
    });
}

// ------------------------------------------------------------------------------------------- display

void InstrumentsWindow::show() {
    // Opened on the page of the focused track's instrument, if it has one.
    hex_.setChecked(m_.host_.prefOn("insHex", false));
    write_.setChecked(m_.host_.prefOn("insWrite", false));
    used_.setChecked(m_.host_.session().insUsedOnly);
    // Within the window's width and the largest size read back.
    userW_ = std::clamp(std::atoi(m_.host_.preference("insWidth", std::to_string(kWidth)).c_str()), kWidth,
                        kPrefSizeMax);
    open();
    if (const int n = m_.trackInstrument(m_.cur_)) goTo(n - 1);
    else refresh();
    m_.syncWindowButtons();
}

// Columns from the width, the slots listed (Used only), use counts, then each button: number and name, pressed for
// the focused track's instrument, the cursor, tags and tooltip; the page row; then the layout.
void InstrumentsWindow::refresh() {
    if (!isOpen()) return;
    // Columns: 2 in the window's first width, up to 4 as it is made wider.
    const double contentW = userW_ - 12 - 2 * kPad;
    columns_ = std::clamp(int((contentW + kGap) / (kColumnW + kGap)), 2, kMaxColumns);
    shownSlots(shown_);
    use_ = plugin::instrumentUse(m_.extras_);
    page_ = std::clamp(page_, 0, pages() - 1);  // a count lowered in Settings
    const int current = m_.trackInstrument(m_.cur_) - 1, cur = cursor();
    for (int i = 0; i < kMaxPageSlots; ++i) {
        InsSlot& b = slots_[size_t(i)];
        const int k = slotAt(i);
        b.setVisible(k >= 0);  // the last page ends at the project's count (127 by default)
        if (k < 0) continue;
        const plugin::Instrument& ins = at(k);
        // A slot without a name: "Instrument" and its number in the same base.
        const std::string label = ins.name.empty() ? "Instrument " + number(k) : ins.name;
        b.setRaw(ins.used && !ins.name.empty());  // a name the user gave, not translated
        b.setOn(ins.used && k == current);        // the focused track's instrument, pressed
        b.setPending(k == cur);                   // the keyboard's cursor
        const int uses = use_[size_t(k)];
        std::string tag;
        if (ins.used) {
            tag = generatorTag(ins.patch.generator);
            if (!plugin::authenticPatch(plugin::instrumentEntry(ins))) tag += "*";
        }
        b.setTag(tag, ins.used || uses > 0 ? std::to_string(uses) : "");
        b.setLabel(number(k) + (ins.used ? " " + label : " —"));
        std::string tip = ins.used ? "Click: load into the focused channel" : "Click: store the focused channel here";
        if (ins.used || uses > 0) tip += uses == 1 ? "\nUsed by 1 step" : "\nUsed by " + std::to_string(uses) + " steps";
        b.setTip(tip);
    }
    const int first = page_ * pageSlots();
    const int last = std::min(first + pageSlots(), int(shown_.size())) - 1;
    pageLab_.setText(shown_.empty() ? "-" : number(shown_[size_t(first)]) + "-" + number(shown_[size_t(std::max(first, last))]));
    prev_.setEnabled(page_ > 0);
    next_.setEnabled(page_ < pages() - 1);
    layout();
}

void InstrumentsWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // content like that of the Patches window (border 2, margin 4, padding 8)
    const double width = std::max(kWidth, userW_);
    const double contentW = width - 12 - 2 * kPad;

    // The note wraps within the width of its box: given the content width first, it then counts its lines.
    double y = oy + 32 + kPad;  // below the frame (6) and the title bar (26)
    hint_.setBox({x, y, contentW, 12});
    const double hintH = 12.0 * hint_.lineCount();
    hint_.setBox({x, y, std::min(hint_.naturalWidth(), contentW), hintH});
    y += hintH + kPad;
    sep_.setBox({ox + 6, y, contentW + 2 * kPad, 2});
    y += 2 + kPad;

    // Slots column by column: i / kRows is the column, i % kRows the row; each button as wide as its column.
    const double colW = (contentW - (columns_ - 1) * kGap) / columns_;
    const double h = slots_[0].rowHeight();  // the same on every page
    for (int i = 0; i < kMaxPageSlots; ++i) {
        InsSlot& b = slots_[size_t(i)];
        if (i >= pageSlots()) {
            b.setVisible(false);
            continue;
        }
        b.setMinWidth(colW);
        b.setBox({x + (i / kRows) * (colW + kGap), y + (i % kRows) * (h + kRowGap), colW, h});
        b.fit();  // its name within its new width
    }
    y += kRows * h + (kRows - 1) * kRowGap;

    // The pages: < and > at the ends of the row, the numbers of the page between them.
    y += kPad;
    const double aw = std::max(prev_.naturalWidth(), next_.naturalWidth());
    prev_.setBox({x, y, aw, h});
    next_.setBox({x + contentW - aw, y, aw, h});
    hex_.setBox({x + aw + kGap, y + (h - hex_.naturalHeight()) / 2, hex_.naturalWidth(), double(hex_.naturalHeight())});
    const double lw = pageLab_.naturalWidth();
    // Centred, clear of the Hexadecimal box.
    pageLab_.setBox({std::max(x + (contentW - lw) / 2, hex_.bounds().right() + 2 * kGap), y, lw, h});
    y += h + kPad;

    // Used only, Write INS, then Clean up and Bank at the right.
    used_.setBox({x, y + (h - used_.naturalHeight()) / 2, used_.naturalWidth(), double(used_.naturalHeight())});
    write_.setBox({used_.bounds().right() + 2 * kGap, y + (h - write_.naturalHeight()) / 2, write_.naturalWidth(),
                   double(write_.naturalHeight())});
    const double bw = bank_.naturalWidth(), cw = clean_.naturalWidth();
    // Clean up and Bank on a row of their own when a translation of Write INS reaches them.
    if (write_.box().right() + 2 * kGap > x + contentW - bw - kGap - cw) y += h + kRowGap;
    bank_.setBox({x + contentW - bw, y, bw, h});
    clean_.setBox({x + contentW - bw - kGap - cw, y, cw, h});
    y += h;

    // Height: content, padding of 8, border and margin (6), the horizontal bar; the width the user gave and the
    // vertical bar.
    const double wh = y + kPad + 6 + kBarW - oy, ww = width + kBarW;
    if (std::abs(wh - box().h) > 0.01 || std::abs(ww - box().w) > 0.01) place({ox, oy, ww, wh});
    // The vertical bar: the pages, the first at the top (its minimum at the bottom); one page: greyed.
    const int n = pages();
    // The horizontal bar turns the pages, as < and > do; the vertical one full and greyed, the 16 rows all shown
    // (Indus, 04/12/2026 04:47).
    hbar_.setRange(0, std::max(1, n - 1), 1);
    hbar_.setPage(n > 1 ? 1 : 1000, 1);  // one page: the thumb fills the bar
    hbar_.setValue(page_);
    hbar_.setEnabled(n > 1);
    hbar_.setBounds(edgeHBar());
    vbar_.setRange(0, 1, 1);
    vbar_.setPage(1000, 1);
    vbar_.setEnabled(false);
    vbar_.setBounds(edgeVBar());
    placeSizeBox();
    repaint();
}

std::optional<Rect> InstrumentsWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "insWin") return bounds();
    if (id == "insHint") return hint_.bounds();
    if (id == "insPrev") return prev_.bounds();
    if (id == "insNext") return next_.bounds();
    if (id == "insPage") return pageLab_.bounds();
    if (id == "insHex") return hex_.bounds();
    if (id == "insUsed") return used_.bounds();
    if (id == "insWrite") return write_.bounds();
    if (id == "insClean") return clean_.bounds();
    if (id == "insBank") return bank_.bounds();
    if (id == "insVBar") return vbar_.bounds();
    if (id == "insHBar") return hbar_.bounds();
    if (id.substr(0, 7) == "insSlot") {
        const std::string num(id.substr(7));
        const int k = num.empty() || num.size() > 2 ? -1 : std::atoi(num.c_str());
        if (k >= 0 && k < kMaxPageSlots && slots_[size_t(k)].visible()) return slots_[size_t(k)].bounds();
    }
    return std::nullopt;
}

}  // namespace stym::pluginui
