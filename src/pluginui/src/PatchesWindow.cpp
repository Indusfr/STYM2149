// STYM2149 — pluginui: Patches window (Save current, list, Load, Rename, Overwrite, Delete; additions)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype: saveLib, libSnap, libApply, refreshLib, openLib, closeLib, the handlers of
// #libSave, #libImport and #libExport, the context menu of a patch.
#include "pluginui/PatchesWindow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <ctime>

#include "gemui/Alert.h"
#include "gemui/Look.h"
#include "plugincore/FactoryPatches.h"
#include "plugincore/Instruments.h"
#include "pluginui/Layout.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::MenuItem;
using gemui::Rect;

namespace {
// Padding of the content, gap in the rows of buttons, gap between the patch buttons of a column (px).
constexpr double kPad = 8, kGap = 8, kRowGap = 4;
constexpr int kRows = PatchesWindow::kRows;
// Width a column takes in a wider window: the two columns of kWidth.
constexpr double kColumnW = (PatchesWindow::kWidth - 12 - 2 * kPad - kGap) / 2;
constexpr double kHintLine = 16;       // #libHint: inline text in the 16 px lines of .mixbody
constexpr double kTypeAheadMs = 1000;  // letters typed further apart start a new search

// ASCII lower case, for the type-ahead, the sorts and the category order.
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

// The star of a favourite, 7 x 7 pixels.
constexpr const char* kStar[7] = {"...X...", "..XXX..", "XXXXXXX", ".XXXXX.", "..XXX..", ".XX.XX.", ".X...X."};
}  // namespace

// ------------------------------------------------------------------------------------------- PatchSlot

void PatchSlot::setFavourite(bool on) {
    if (on == fav_) return;
    fav_ = on;
    repaint();
}

void PatchSlot::setSelected(bool on) {
    if (on == sel_) return;
    sel_ = on;
    repaint();
}

// The Instruments slot's drawing, then the star and the selection frame, in the button's ink.
void PatchSlot::paint(gemui::Painter& p) {
    InsSlot::paint(p);
    if (!visible() || (!fav_ && !sel_)) return;
    const Rect r = bounds();
    const gemui::Color ink = on() ? (gemui::falconLook() ? gemui::colors::kPaper : gemui::colors::kWhite)
                                  : gemui::colors::kBlack;
    if (fav_) {
        const int x0 = int(r.right()) - 4 - 7, y0 = int(r.bottom()) - 3 - 7;
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 7; ++x)
                if (kStar[y][x] == 'X') p.pixel(x0 + x, y0 + y, ink);
    }
    if (sel_) p.frame({r.x + 3, r.y + 3, r.w - 6, r.h - 6}, 1, ink);  // selected for Export (Ctrl+click)
}

// Ctrl+click selects (no press, no load); any other press is an Instruments slot's (click, Alt+click, drag).
void PatchSlot::mouseDown(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Left && e.mods.ctrl && !e.mods.alt) {
        if (onSelect) onSelect();
        return;
    }
    InsSlot::mouseDown(e);
}

// ------------------------------------------------------------------------------------------- window

PatchesWindow::PatchesWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), double(kWidth), 90});  // provisional height: layout() sets the real one
}

void PatchesWindow::build() {
    // Prototype ids of the sliders and buttons that MIDI learn can learn.
    for (const auto& [w, id] : std::initializer_list<std::pair<gemui::Widget*, const char*>>{
            {&save_, "libSave"}, {&import_, "libImport"}, {&export_, "libExport"}, {&factory_, "libFactory"}})
        w->setId(id);
    setTitle("PATCHES");
    save_.setTip("Save the current patch to the library");
    import_.setTip("Load a patch library from a file: merged with this one, or in its place");
    export_.setTip("Write the patch library to a file: every patch, those shown, or those selected (Ctrl+click)");
    factory_.setTip("Factory sounds: load one into the focused track");
    factory_.setPopup(true);  // a GEM pop-up button, with its shadow
    export_.setPopup(true);
    prevPatch_.setTip("Load the patch before the focused track's (among those shown)");
    nextPatch_.setTip("Load the patch after the focused track's (among those shown)");
    compare_.setTip("Compare: the sound the track had before the patch was loaded, and back");
    cat_.setPopup(true);
    cat_.setTip("Show the patches of one category");
    fav_.setTip("Show only the favourites (right click on a patch: Add to favourites)");
    sort_.setPopup(true);
    sort_.setTip("Sort the library by name, category, generator or date");
    pageLab_.setRaw(true);  // numbers
    pageLab_.setTip("The patches of the page");
    pagePrev_.setTip("The patches before (Page Up; the wheel)");
    pageNext_.setTip("The patches after (Page Down; the wheel)");
    empty_.setLineHeight(kHintLine);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&save_, &import_, &export_, &factory_, &hint_,
                                                                   &prevPatch_, &nextPatch_, &compare_, &cat_, &fav_,
                                                                   &sort_, &sep_, &empty_})
        add(*w);
    for (PatchSlot& b : slots_) {
        b.setRaw(true);  // the patch's name, as the user gave it
        add(b);
    }
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&pagePrev_, &pageLab_, &pageNext_}) add(*w);
    setResizable(true);  // 3 or 4 columns when wider
    // The bars on the edges, as the Session's: the vertical one the pages, the first at the top.
    setEdgeBars(kBarW);
    hbar_.setHorizontal(true);
    vbar_.setId("libVBar");
    hbar_.setId("libHBar");
    vbar_.setTip(pagePrev_.tip());
    add(vbar_);
    add(hbar_);
}

void PatchesWindow::wire() {
    onClose = [this] { m_.syncWindowButtons(); };  // closeLib
    onResize = [this](int w, int) {
        userW_ = std::max(kWidth, w - kBarW);
        m_.host_.setPreference("libWidth", std::to_string(userW_));
        refresh();
    };
    save_.onClick = [this] {
        // gemPrompt "Patch name:"; an empty name saves nothing.
        prompt("Patch name:", "Patch " + std::to_string(lib_.size() + 1), [this](const std::string& n) {
            if (n.empty()) return;
            plugin::PatchEntry e = plugin::snapPatch(n, m_.projectValues(), m_.extras_, m_.cur_);  // not the curves' (73)
            plugin::setPatchDate(e, double(std::time(nullptr)));
            // The category shown is the new patch's, so that it stays in sight.
            if (const auto& c = m_.host_.session().libCategory) plugin::setPatchCategory(e, *c);
            append(std::move(e));  // the file read again first
        });
    };
    // Library files: Import asks Merge or Replace, Export writes the library in the prototype's
    // format.
    import_.onClick = [this] {
        m_.openPatchLibrary([this](const std::string& text) { importText(text); });
    };
    // Factory sounds (Indus, 02/11/2026 11:56): a submenu per category (Edit > Sound's earlier), the sound last
    // loaded checked; a pick loads it into the focused track and makes it the host's program.
    factory_.onClick = [this] { m_.trackPopup(factory_, m_.factoryItems(), -1); };
    export_.onClick = [this] { exportMenu(); };
    prevPatch_.onClick = [this] { step(-1); };
    nextPatch_.onClick = [this] { step(1); };
    compare_.onClick = [this] { compare(); };
    cat_.onClick = [this] { categoryMenu(); };
    fav_.onChange = [this](bool on) { setFavouritesOnly(on); };
    sort_.onClick = [this] { sortMenu(); };
    pagePrev_.onClick = [this] { setPage(page_ - 1); };
    pageNext_.onClick = [this] { setPage(page_ + 1); };
    vbar_.onChange = [this](double v) { setPage(pages() - 1 - int(std::lround(v))); };
    for (int i = 0; i < kMaxPageSlots; ++i) {
        PatchSlot& b = slots_[size_t(i)];
        b.onClick = [this, i] {
            if (const int k = slotAt(i); k >= 0) {
                m_.host_.session().libCursor = k;
                loadInto(k);
            }
        };
        b.onContext = [this, i](gemui::Point) {
            if (const int k = slotAt(i); k >= 0) patchMenu(k);
        };
        b.onAlt = [this, i] {
            if (const int k = slotAt(i); k >= 0) audition(k);
        };
        b.onSelect = [this, i] {
            if (const int k = slotAt(i); k >= 0) select(k);
        };
        b.onDrop = [this, i](gemui::Point p, bool) {
            const int from = slotAt(i);
            for (int j = 0; j < pageSlots(); ++j)
                if (j != i && slots_[size_t(j)].visible() && slots_[size_t(j)].bounds().contains(p)) {
                    if (const int to = slotAt(j); from >= 0 && to >= 0) move(from, to);
                    return;
                }
        };
    }
}

// ------------------------------------------------------------------------------------------- library

// An empty text is an empty library; a text that does not parse marks the file unreadable (store then refuses to
// overwrite it).
void PatchesWindow::load() {
    const std::string text = m_.host_.patchLibrary();
    unreadable_ = false;
    const size_t before = lib_.size();
    lib_.clear();
    if (!text.empty()) {
        if (auto lib = plugin::parsePatchLibrary(text)) lib_ = std::move(*lib);
        else unreadable_ = true;
    }
    if (lib_.size() != before || sel_.size() != lib_.size()) sel_.assign(lib_.size(), false);
    tags();
    filter();
}

// Each patch is converted to an instrument to read its generator; done when the library changes, not at each refresh.
void PatchesWindow::tags() {
    tags_.clear();
    tags_.reserve(lib_.size());
    for (const plugin::PatchEntry& e : lib_) {
        std::string t = generatorTag(plugin::instrumentFromEntry(e).patch.generator);
        if (!plugin::authenticPatch(e)) t += "*";
        tags_.push_back(std::move(t));
    }
}

// The filters live in the session (libCategory: nullopt all, "" without a category; libFavOnly).
void PatchesWindow::filter() {
    const EditorSession& s = m_.host_.session();
    shown_.clear();
    for (int k = 0; k < int(lib_.size()); ++k) {
        const plugin::PatchEntry& e = lib_[size_t(k)];
        if (s.libCategory && plugin::patchCategory(e) != *s.libCategory) continue;
        if (s.libFavOnly && !plugin::patchFavourite(e)) continue;
        shown_.push_back(k);
    }
}

// The library may have changed on disk (another plugin instance): read again before it is used.
const std::vector<plugin::PatchEntry>& PatchesWindow::reload() {
    load();
    refresh();
    return lib_;
}

void PatchesWindow::append(plugin::PatchEntry e) {
    load();
    if (!unreadable_) lib_.push_back(std::move(e));
    store();
}

// The imported file is checked before the library is read again; a file written by a newer version is taken for what
// is known, and an alert says so. Merge or Replace is asked first.
void PatchesWindow::importText(const std::string& text) {
    if (!plugin::parsePatchLibrary(text)) {
        m_.showMessage("Not a valid patch library file.");
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Add the patches of the file to the library,"}, {"or replace the library with them?"}};
    spec.buttons = {"Cancel", "Merge", "Replace"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    gemui::Alert::open(m_.desk_, std::move(spec), [this, text](int button, const std::string&) {
        if (button == 1) importMerge(text);
        else if (button == 2) importReplace(text);
    });
}

void PatchesWindow::importMerge(const std::string& text) {
    bool newer = false;
    std::optional<std::vector<plugin::PatchEntry>> read = plugin::parsePatchLibrary(text, nullptr, &newer);
    if (!read) {
        m_.showMessage("Not a valid patch library file.");
        return;
    }
    change([&](std::vector<plugin::PatchEntry>& lib) { lib.insert(lib.end(), read->begin(), read->end()); });
    if (newer && !unreadable_) m_.newerFileAlert();
}

void PatchesWindow::importReplace(const std::string& text) {
    bool newer = false;
    std::optional<std::vector<plugin::PatchEntry>> read = plugin::parsePatchLibrary(text, nullptr, &newer);
    if (!read) {
        m_.showMessage("Not a valid patch library file.");
        return;
    }
    change([&](std::vector<plugin::PatchEntry>& lib) { lib = std::move(*read); });
    if (newer && !unreadable_) m_.newerFileAlert();
}

// The patches of `set`, in library order, as a library file (plugin::dumpPatchLibrary).
std::string PatchesWindow::exportText(ExportSet set) const {
    std::vector<plugin::PatchEntry> out;
    for (int k = 0; k < int(lib_.size()); ++k) {
        const bool in = set == ExportSet::All ||
                        (set == ExportSet::Shown && std::find(shown_.begin(), shown_.end(), k) != shown_.end()) ||
                        (set == ExportSet::Selected && selected(k));
        if (in) out.push_back(lib_[size_t(k)]);
    }
    return plugin::dumpPatchLibrary(out);
}

// Writes lib_ through the host (Host::setPatchLibrary), then rebuilds the tags and the filter; an unreadable file is
// left alone (alert).
void PatchesWindow::store() {
    if (unreadable_) {
        // The existing file could not be read: it is not overwritten (the prototype started again from an empty list).
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"The patch library file could not be read."}, {"It was left unchanged."}};
        gemui::Alert::open(m_.desk_, std::move(spec));
        load();
    } else {
        m_.host_.setPatchLibrary(plugin::dumpPatchLibrary(lib_));
        tags();
        filter();
    }
    refresh();
}

// Read, change, write: another instance may have written the file since this one read it. A change that leaves the
// library equal makes no undo step. The selection follows the patches it marks: after a sort, a move or a delete, each
// selected patch is found again by its content; one changed in place (rename, category) keeps its index.
void PatchesWindow::change(const std::function<void(std::vector<plugin::PatchEntry>&)>& fn) {
    load();
    if (unreadable_) {
        store();  // the alert for the unreadable file
        return;
    }
    std::vector<plugin::PatchEntry> before = lib_;
    const std::vector<bool> sel = sel_;
    fn(lib_);
    if (lib_ == before) {
        refresh();
        return;
    }
    std::vector<bool> kept(lib_.size(), false);
    std::vector<size_t> lost;  // selected patches not found again by their content
    for (size_t i = 0; i < sel.size() && i < before.size(); ++i) {
        if (!sel[i]) continue;
        size_t j = 0;
        while (j < lib_.size() && (kept[j] || !(lib_[j] == before[i]))) ++j;
        if (j < lib_.size()) kept[j] = true;
        else lost.push_back(i);
    }
    if (lib_.size() == before.size())
        for (size_t i : lost)
            if (!kept[i]) kept[i] = true;
    sel_ = std::move(kept);
    undo_.push_back(std::move(before));
    if (undo_.size() > kUndoMax) undo_.erase(undo_.begin());
    store();
}

// The library before the last change replaces the file's current content (a change made meanwhile by another instance
// is lost with it); the selection is cleared.
bool PatchesWindow::undo() {
    if (undo_.empty()) return false;
    load();
    if (unreadable_) {
        store();
        return true;
    }
    lib_ = std::move(undo_.back());
    undo_.pop_back();
    sel_.assign(lib_.size(), false);
    store();
    return true;
}

bool PatchesWindow::stillAt(int k, const std::string& name) {
    // The library is one file shared by every instance of the plugin: it is read again before a change, and patch k is
    // changed only if it is still the one the menu was opened on; otherwise the list is shown as it now is.
    load();
    if (unreadable_) {
        store();  // the alert for the unreadable file
        return false;
    }
    if (k >= 0 && k < int(lib_.size()) && plugin::patchName(lib_[size_t(k)]) == name) return true;
    refresh();
    return false;
}

// ------------------------------------------------------------------------------------------- the focused track

// The host parameters and the track's patch from the entry; MainWindow makes the track's undo step.
void PatchesWindow::applyEntry(const plugin::PatchEntry& e) { m_.applyPatchEntry(e); }

void PatchesWindow::loadInto(int k) {
    // libApply on the focused track: one undo step of the track (the prototype made none). The sound before is kept
    // for Compare, the sound after to see whether it changes since.
    if (k < 0 || k >= int(lib_.size())) return;
    const int t = m_.cur_;
    const std::string name = plugin::patchName(lib_[size_t(k)]);
    EditorSession::PatchLoad l;
    l.name = name;
    l.before = plugin::snapPatch(name, m_.projectValues(), m_.extras_, t);
    applyEntry(lib_[size_t(k)]);
    l.after = plugin::snapPatch(name, m_.projectValues(), m_.extras_, t);
    m_.host_.session().patchLoads[size_t(t)] = std::move(l);
    m_.host_.session().libCursor = k;
    refresh();
}

void PatchesWindow::audition(int k) {
    // The track's octave, C, as the Instruments window's Alt+click: the track keeps its sound; the patch is
    // the engine's audition instrument, not part of the project.
    if (k < 0 || k >= int(lib_.size())) return;
    plugin::Instrument ins = plugin::instrumentFromEntry(lib_[size_t(k)]);
    m_.host_.editExtras([&ins](plugin::NonParamState& s) { s.audition = std::move(ins); });
    m_.host_.session().libCursor = k;
    const int note = std::clamp((m_.seq_.trackOct() + 1) * 12, 0, 127);
    m_.host_.seqCommand(Host::SeqCommand::InsPreview, m_.cur_, note, ymengine::kAuditionIns);
    refresh();
}

// Found by name: the session remembers the name of the patch last loaded into each track (patchLoads).
int PatchesWindow::current() const {
    const auto& l = m_.host_.session().patchLoads[size_t(m_.cur_)];
    if (!l) return -1;
    for (int k = 0; k < int(lib_.size()); ++k)
        if (plugin::patchName(lib_[size_t(k)]) == l->name) return k;
    return -1;
}

// The track's sound now compared with the one just after the load (or after the last Compare switch).
bool PatchesWindow::modified() const {
    const auto& l = m_.host_.session().patchLoads[size_t(m_.cur_)];
    return l && !l->comparing && !(plugin::snapPatch(l->name, m_.projectValues(), m_.extras_, m_.cur_) == l->after);
}

bool PatchesWindow::comparing() const {
    const auto& l = m_.host_.session().patchLoads[size_t(m_.cur_)];
    return l && l->comparing;
}

// No current patch among those shown: > takes the first, < the last.
void PatchesWindow::step(int by) {
    load();
    if (shown_.empty()) {
        refresh();
        return;
    }
    const int c = current();
    const auto it = std::find(shown_.begin(), shown_.end(), c);
    int pos = 0;
    if (it == shown_.end()) pos = by > 0 ? 0 : int(shown_.size()) - 1;
    else pos = std::clamp(int(it - shown_.begin()) + by, 0, int(shown_.size()) - 1);
    loadInto(shown_[size_t(pos)]);
    goTo(shown_[size_t(pos)]);
}

void PatchesWindow::compare() {
    // A: the patch (with what was changed since), B: the sound before it. Each switch is one undo step of the track.
    const int t = m_.cur_;
    auto& slot = m_.host_.session().patchLoads[size_t(t)];
    if (!slot) return;
    EditorSession::PatchLoad l = *slot;
    if (!l.comparing) {
        l.after = plugin::snapPatch(l.name, m_.projectValues(), m_.extras_, t);
        l.comparing = true;
        m_.host_.session().patchLoads[size_t(t)] = l;
        applyEntry(l.before);
    } else {
        l.comparing = false;
        m_.host_.session().patchLoads[size_t(t)] = l;
        applyEntry(l.after);
    }
    refresh();
}

// ------------------------------------------------------------------------------------------- library changes

void PatchesWindow::rename(int k, const std::string& name) {
    if (name.empty() || k < 0 || k >= int(lib_.size())) return;
    const std::string old = plugin::patchName(lib_[size_t(k)]);
    if (!stillAt(k, old)) return;
    change([&](std::vector<plugin::PatchEntry>& lib) { plugin::renamePatch(lib[size_t(k)], name); });
    // The tracks that had it loaded keep it under its new name.
    for (auto& l : m_.host_.session().patchLoads)
        if (l && l->name == old) l->name = name;
    refresh();
}

// Delete: no confirmation, since Ctrl+Z takes it back (the window's own undo).
void PatchesWindow::remove(int k) {
    if (k < 0 || k >= int(lib_.size())) return;
    if (!stillAt(k, plugin::patchName(lib_[size_t(k)]))) return;
    change([k](std::vector<plugin::PatchEntry>& lib) { lib.erase(lib.begin() + k); });
}

void PatchesWindow::duplicate(int k) {
    // Placed after the original, " copy" after its name and the date of now.
    if (k < 0 || k >= int(lib_.size())) return;
    if (!stillAt(k, plugin::patchName(lib_[size_t(k)]))) return;
    change([k](std::vector<plugin::PatchEntry>& lib) {
        plugin::PatchEntry e = lib[size_t(k)];
        plugin::renamePatch(e, plugin::patchName(e) + " copy");
        plugin::setPatchDate(e, double(std::time(nullptr)));
        lib.insert(lib.begin() + k + 1, std::move(e));
    });
    goTo(k + 1);
}

// "" removes the category.
void PatchesWindow::setCategory(int k, const std::string& category) {
    if (k < 0 || k >= int(lib_.size())) return;
    if (!stillAt(k, plugin::patchName(lib_[size_t(k)]))) return;
    change([&](std::vector<plugin::PatchEntry>& lib) { plugin::setPatchCategory(lib[size_t(k)], category); });
}

void PatchesWindow::toggleFavourite(int k) {
    if (k < 0 || k >= int(lib_.size())) return;
    if (!stillAt(k, plugin::patchName(lib_[size_t(k)]))) return;
    change([k](std::vector<plugin::PatchEntry>& lib) {
        plugin::setPatchFavourite(lib[size_t(k)], !plugin::patchFavourite(lib[size_t(k)]));
    });
}

// The patch leaves `from` and is inserted at `to`, the others moving up or down by one.
void PatchesWindow::move(int from, int to) {
    if (from == to || from < 0 || to < 0 || from >= int(lib_.size()) || to >= int(lib_.size())) return;
    if (!stillAt(from, plugin::patchName(lib_[size_t(from)]))) return;
    change([from, to](std::vector<plugin::PatchEntry>& lib) {
        plugin::PatchEntry e = std::move(lib[size_t(from)]);
        lib.erase(lib.begin() + from);
        lib.insert(lib.begin() + to, std::move(e));
    });
    m_.host_.session().libCursor = to;
    refresh();
}

void PatchesWindow::sort(Sort by) {
    // Stable: patches that compare equal keep their order. Name in either case; category and generator, then the name;
    // date: the most recent first, the patches without one last.
    change([by](std::vector<plugin::PatchEntry>& lib) {
        struct Key {
            std::string name, cat;
            int gen;
            double date;
            plugin::PatchEntry e;
        };
        std::vector<Key> keys;
        keys.reserve(lib.size());
        for (plugin::PatchEntry& e : lib)
            keys.push_back({lower(plugin::patchName(e)), lower(plugin::patchCategory(e)),
                            by == Sort::Generator ? int(plugin::instrumentFromEntry(e).patch.generator) : 0,
                            plugin::patchDate(e), std::move(e)});
        std::stable_sort(keys.begin(), keys.end(), [by](const Key& a, const Key& b) {
            switch (by) {
            case Sort::Name: return a.name < b.name;
            case Sort::Category:
                if (a.cat.empty() != b.cat.empty()) return b.cat.empty();  // without a category last
                return a.cat != b.cat ? a.cat < b.cat : a.name < b.name;
            case Sort::Generator: return a.gen != b.gen ? a.gen < b.gen : a.name < b.name;
            case Sort::Date: return a.date > b.date;
            }
            return false;
        });
        lib.clear();
        for (Key& k : keys) lib.push_back(std::move(k.e));
    });
    page_ = 0;
    refresh();
}

// The project's first empty instrument slot (InstrumentsWindow::storeEntry, one undo step of the project).
void PatchesWindow::sendToInstruments(int k) {
    if (k < 0 || k >= int(lib_.size())) return;
    const int slot = m_.ins_.storeEntry(lib_[size_t(k)]);
    if (slot < 0) m_.showMessage("Every instrument slot is taken.");
    else if (!m_.ins_.isOpen())
        m_.showMessage("Stored in instrument " + std::to_string(slot + 1) + ".", gemui::AlertIcon::Note);
}

// Ctrl+click toggles one patch in the Export selection.
void PatchesWindow::select(int k) {
    if (k < 0 || k >= int(sel_.size())) return;
    sel_[size_t(k)] = !sel_[size_t(k)];
    refresh();
}

bool PatchesWindow::selected(int k) const { return k >= 0 && k < int(sel_.size()) && sel_[size_t(k)]; }

// The filters start again at the first page.
void PatchesWindow::showCategory(std::optional<std::string> category) {
    m_.host_.session().libCategory = std::move(category);
    page_ = 0;
    filter();
    refresh();
}

void PatchesWindow::setFavouritesOnly(bool on) {
    m_.host_.session().libFavOnly = on;
    page_ = 0;
    filter();
    refresh();
}

// The distinct non-empty categories, sorted case-insensitively.
std::vector<std::string> PatchesWindow::categories() const {
    std::vector<std::string> out;
    for (const plugin::PatchEntry& e : lib_) {
        std::string c = plugin::patchCategory(e);
        if (!c.empty() && std::find(out.begin(), out.end(), c) == out.end()) out.push_back(std::move(c));
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    return out;
}

// ------------------------------------------------------------------------------------------- menus

void PatchesWindow::patchMenu(int k) {
    if (k < 0 || k >= int(lib_.size())) return;
    const std::string name = plugin::patchName(lib_[size_t(k)]);
    std::vector<MenuItem> items;
    auto item = [&](const char* label, std::function<void()> pick) {
        MenuItem m;
        m.label = label;
        m.pick = std::move(pick);
        items.push_back(std::move(m));
    };
    item("Load", [this, k] { loadInto(k); });
    item("Rename", [this, k, name] {
        prompt("Rename patch:", name, [this, k](const std::string& n) { rename(k, n); });
    });
    item("Overwrite", [this, k, name] {
        if (!stillAt(k, name)) return;
        change([&](std::vector<plugin::PatchEntry>& lib) {
            // The library's own keys stay: category, favourite; the date is now.
            plugin::PatchEntry e = plugin::snapPatch(name, m_.projectValues(), m_.extras_, m_.cur_);
            plugin::setPatchCategory(e, plugin::patchCategory(lib[size_t(k)]));
            plugin::setPatchFavourite(e, plugin::patchFavourite(lib[size_t(k)]));
            plugin::setPatchDate(e, double(std::time(nullptr)));
            lib[size_t(k)] = std::move(e);
        });
    });
    items.push_back(MenuItem::separatorItem());
    item("Duplicate", [this, k] { duplicate(k); });
    item(plugin::patchFavourite(lib_[size_t(k)]) ? "Remove from favourites" : "Add to favourites",
         [this, k] { toggleFavourite(k); });
    {
        MenuItem m;
        m.label = "Category";
        const std::string mine = plugin::patchCategory(lib_[size_t(k)]);
        int checked = -1;
        MenuItem none;
        none.label = "None";
        none.pick = [this, k] { setCategory(k, ""); };
        m.sub.push_back(std::move(none));
        if (mine.empty()) checked = 0;
        for (const std::string& c : categories()) {
            MenuItem s;
            s.label = c;
            s.raw = true;
            s.pick = [this, k, c] { setCategory(k, c); };
            if (c == mine) checked = int(m.sub.size());
            m.sub.push_back(std::move(s));
        }
        m.sub.push_back(MenuItem::separatorItem());
        MenuItem add;
        add.label = "New category...";
        add.pick = [this, k, mine] {
            prompt("Category:", mine, [this, k](const std::string& c) { setCategory(k, c); });
        };
        m.sub.push_back(std::move(add));
        for (int i = 0; i < int(m.sub.size()); ++i) m.sub[size_t(i)].marked = i == checked;
        items.push_back(std::move(m));
    }
    item("Send to Instruments", [this, k] { sendToInstruments(k); });
    items.push_back(MenuItem::separatorItem());
    item("Delete", [this, k] { remove(k); });
    if (!undo_.empty()) item("Undo library change", [this] { undo(); });
    if (PatchSlot* b = buttonOf(k)) m_.trackPopup(*b, std::move(items), -1);
}

// All, No category, then each category of the library (read again first), the one shown checked.
void PatchesWindow::categoryMenu() {
    load();
    const auto& now = m_.host_.session().libCategory;
    std::vector<MenuItem> items;
    int checked = -1;
    auto item = [&](std::string label, bool raw, std::optional<std::string> value) {
        MenuItem m;
        m.label = std::move(label);
        m.raw = raw;
        if (now == value) checked = int(items.size());
        m.pick = [this, value] { showCategory(value); };
        items.push_back(std::move(m));
    };
    item("All", false, std::nullopt);
    item("No category", false, std::string());
    const std::vector<std::string> cats = categories();
    if (!cats.empty()) items.push_back(MenuItem::separatorItem());
    for (const std::string& c : cats) item(c, true, c);
    checked = MenuItem::pickIndex(items, checked);  // the categories after a rule
    m_.popup(cat_, std::move(items), checked);
}

void PatchesWindow::sortMenu() {
    std::vector<MenuItem> items(4);
    const char* labels[4] = {"By name", "By category", "By generator", "By date"};
    const Sort sorts[4] = {Sort::Name, Sort::Category, Sort::Generator, Sort::Date};
    for (int i = 0; i < 4; ++i) {
        items[size_t(i)].label = labels[i];
        items[size_t(i)].pick = [this, s = sorts[i]] { sort(s); };
    }
    items[3].tip = "The most recent first";
    m_.popup(sort_, std::move(items), -1);
}

void PatchesWindow::exportMenu() {
    // The library read again first: the buttons follow it, their indices are those of lib_.
    load();
    if (unreadable_) {
        store();  // the alert for the unreadable file
        return;
    }
    refresh();
    std::vector<MenuItem> items(3);
    items[0].label = "All patches...";
    items[0].pick = [this] { m_.savePatchLibrary(exportText(ExportSet::All)); };
    items[1].label = "Patches shown...";
    items[1].tip = "Those of the category shown, or the favourites alone";
    items[1].pick = [this] { m_.savePatchLibrary(exportText(ExportSet::Shown)); };
    items[2].label = "Patches selected...";
    items[2].tip = "Those picked with Ctrl+click";
    items[2].pick = [this] { m_.savePatchLibrary(exportText(ExportSet::Selected)); };
    if (std::find(sel_.begin(), sel_.end(), true) == sel_.end()) {
        items[2].disabled = true;
        items[2].why = "Ctrl+click patches to select them";
    }
    m_.popup(export_, std::move(items), -1);
}

void PatchesWindow::prompt(const std::string& message, const std::string& text,
                           std::function<void(const std::string&)> ok) {
    gemui::Alert::Spec spec;
    spec.lines = {{message}};
    spec.promptButtons();
    spec.inputText = text;
    spec.inputChars = 30;  // width of the field in characters, as the prototype's prompt field (size 30)
    spec.inputMax = -1;  // no limit, as the prototype's gemPrompt without maxLen: the field shows the end of the name
    gemui::Alert::open(m_.desk_, std::move(spec), [ok = std::move(ok)](int button, const std::string& t) {
        if (button == gemui::Alert::kPromptOk) ok(t);
    });
}

// ------------------------------------------------------------------------------------------- keyboard and pages

int PatchesWindow::pages() const noexcept {
    return std::max(1, (int(shown_.size()) + pageSlots() - 1) / pageSlots());
}

void PatchesWindow::setPage(int page) {
    page_ = std::clamp(page, 0, pages() - 1);
    refresh();
}

// Button i of the page shows shown_[page_ * pageSlots() + i].
int PatchesWindow::slotAt(int i) const noexcept {
    const size_t at = size_t(page_ * pageSlots() + i);
    return i >= 0 && i < pageSlots() && at < shown_.size() ? shown_[at] : -1;
}

PatchSlot* PatchesWindow::buttonOf(int k) {
    for (int i = 0; i < pageSlots(); ++i)
        if (slotAt(i) == k) return &slots_[size_t(i)];
    return nullptr;
}

int PatchesWindow::cursor() const noexcept {
    const int k = m_.host_.session().libCursor;
    return k >= 0 && k < int(lib_.size()) ? k : -1;
}

// The cursor on patch k, and its page shown if the filters list it.
void PatchesWindow::goTo(int k) {
    if (k < 0 || k >= int(lib_.size())) return;
    m_.host_.session().libCursor = k;
    const auto it = std::find(shown_.begin(), shown_.end(), k);
    if (it != shown_.end()) page_ = int(it - shown_.begin()) / pageSlots();
    refresh();
}

// Within the patches listed; no cursor yet: the page's first patch.
void PatchesWindow::moveCursor(int by) {
    if (shown_.empty()) return;
    const auto it = std::find(shown_.begin(), shown_.end(), cursor());
    int pos = it == shown_.end() ? page_ * pageSlots() : int(it - shown_.begin()) + by;
    pos = std::clamp(pos, 0, int(shown_.size()) - 1);
    goTo(shown_[size_t(pos)]);
}

void PatchesWindow::search(char32_t c) {
    // The first letters of a name, among the patches shown, from the cursor on.
    const double now = m_.desk_.now();
    if (now - typedAt_ > kTypeAheadMs) typed_.clear();
    typedAt_ = now;
    typed_.push_back(char(c));
    if (shown_.empty()) return;
    const std::string want = lower(typed_);
    const auto it = std::find(shown_.begin(), shown_.end(), cursor());
    const int from = it == shown_.end() ? 0 : int(it - shown_.begin()), n = int(shown_.size());
    for (int d = 0; d < n; ++d) {
        const int k = shown_[size_t((from + d) % n)];
        if (lower(plugin::patchName(lib_[size_t(k)])).rfind(want, 0) == 0) {
            goTo(k);
            return;
        }
    }
}

// Ctrl+Z (the library's undo; false when empty, so the project's undo takes it), Ctrl+D; the arrows (Left/Right: a
// column), Page Up/Down, Home/End move the cursor; Enter loads, Delete removes, F2 renames; a letter searches.
bool PatchesWindow::key(const gemui::KeyEvent& e) {
    using gemui::Key;
    const int k = cursor();
    if (e.mods.ctrl && !e.mods.alt && e.key == Key::Character) {
        const char32_t c = e.ch < 128 ? char32_t(std::tolower(int(e.ch))) : e.ch;
        if (c == U'z' && !e.mods.shift) return undo();  // the library's change, or the project's undo
        if (c == U'd' && k >= 0) duplicate(k);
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
        loadInto(k);
        return true;
    case Key::Delete:
        if (k < 0) return false;
        remove(k);
        return true;
    case Key::Function:
        if (e.code != 2 || k < 0) return false;
        prompt("Rename patch:", plugin::patchName(lib_[size_t(k)]), [this, k](const std::string& n) { rename(k, n); });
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
bool PatchesWindow::mouseWheel(const gemui::WheelEvent& e) {
    if (e.dy == 0) return false;
    setPage(page_ + (e.dy > 0 ? 1 : -1));
    return true;
}

// ------------------------------------------------------------------------------------------- display

void PatchesWindow::show() {
    // openLib: the window comes to the front, the library is read again (shared by all projects).
    // Within the window's width and the largest size read back.
    userW_ = std::clamp(std::atoi(m_.host_.preference("libWidth", std::to_string(kWidth)).c_str()), kWidth,
                        kPrefSizeMax);
    fav_.setChecked(m_.host_.session().libFavOnly);
    load();
    open();
    if (const int c = current(); c >= 0) goTo(c);
    else refresh();
    m_.syncWindowButtons();
}

void PatchesWindow::refresh() {
    // refreshLib: the buttons of the page, the note when the library is empty.
    if (!isOpen()) return;
    const double contentW = userW_ - 12 - 2 * kPad;
    columns_ = std::clamp(int((contentW + kGap) / (kColumnW + kGap)), 2, kMaxColumns);
    if (sel_.size() != lib_.size()) sel_.assign(lib_.size(), false);
    if (tags_.size() != lib_.size()) tags();
    page_ = std::clamp(page_, 0, pages() - 1);
    const int cur = current(), cursorK = cursor();
    const bool mod = cur >= 0 && modified();
    const double colW = (contentW - (columns_ - 1) * kGap) / columns_;
    const double maxW = colW - 30;  // the tag's place at the right
    for (int i = 0; i < kMaxPageSlots; ++i) {
        PatchSlot& b = slots_[size_t(i)];
        const int k = slotAt(i);
        b.setVisible(k >= 0);
        if (k < 0) continue;
        const plugin::PatchEntry& e = lib_[size_t(k)];
        std::string name = plugin::patchName(e);
        const std::string whole = name;
        const std::string mark = k == cur && mod ? " *" : "";
        b.setMinWidth(0);  // the text's own width to measure; layout() gives the column's again
        b.setText(name + mark);
        b.setOn(k == cur);           // the patch of the focused track, pressed
        b.setPending(k == cursorK);  // the keyboard's cursor
        b.setTag(k < int(tags_.size()) ? tags_[size_t(k)] : std::string(), std::string());
        b.setFavourite(plugin::patchFavourite(e));
        b.setSelected(selected(k));
        std::string tip;
        // A name wider than its column is cut with "..." on its button, the tooltip giving it whole.
        if (b.naturalWidth() > maxW) {
            tip = whole;
            while (!name.empty()) {
                size_t n = name.size() - 1;  // last UTF-8 character
                while (n > 0 && (uint8_t(name[n]) & 0xC0) == 0x80) --n;
                name.resize(n);
                b.setText(name + "..." + mark);
                if (b.naturalWidth() <= maxW) break;
            }
        }
        const std::string cat = plugin::patchCategory(e);
        if (!cat.empty()) tip += (tip.empty() ? "" : "\n") + cat;
        b.setTip(tip);
    }
    const auto& l = m_.host_.session().patchLoads[size_t(m_.cur_)];
    compare_.setEnabled(bool(l));
    compare_.setOn(l && l->comparing);
    prevPatch_.setEnabled(!shown_.empty());
    nextPatch_.setEnabled(!shown_.empty());
    const auto& c = m_.host_.session().libCategory;
    cat_.setRaw(c && !c->empty());
    cat_.setText(!c ? "All" : c->empty() ? "No category" : *c);
    fav_.setChecked(m_.host_.session().libFavOnly);
    const int first = page_ * pageSlots();
    const int last = std::min(first + pageSlots(), int(shown_.size()));
    pageLab_.setText(shown_.empty() ? "0" : std::to_string(first + 1) + "-" + std::to_string(last) + " / " +
                                               std::to_string(shown_.size()));
    pagePrev_.setEnabled(page_ > 0);
    pageNext_.setEnabled(page_ < pages() - 1);
    layout();
}

void PatchesWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // .mixbody content (border 2, margin 4, padding 8)
    const double width = std::max(kWidth, userW_);
    const double contentW = width - 12 - 2 * kPad;

    // Row of buttons (flex, wrap, gap 8): Save current, Import, Export, then Factory on a row of its own.
    double y = oy + 32 + kPad;  // below the frame (6) and the title bar (26)
    std::vector<FlexItem> row;
    for (Button* b : {&save_, &import_, &export_, &factory_})
        row.push_back({b, b->naturalWidth(), double(b->naturalHeight())});
    y += flexRow(x, y, contentW, row, kGap);
    // The note, folded across the width of the content.
    y += 6;
    hint_.setBox({x, y, contentW, 12});
    const double hintH = 12.0 * hint_.lineCount();
    hint_.setBox({x, y, std::min(hint_.naturalWidth(), contentW), hintH});
    y += hintH + kPad;

    // < > Compare, then the category and Favourites at the right (wrapping when narrow).
    std::vector<FlexItem> tools;
    for (Button* b : {&prevPatch_, &nextPatch_, &compare_})
        tools.push_back({b, b->naturalWidth(), double(b->naturalHeight())});
    const double h = save_.naturalHeight();
    tools.push_back({&cat_, cat_.naturalWidth(), h, 0, true});
    tools.push_back({&fav_, fav_.naturalWidth(), h});
    y += flexRow(x, y, contentW, tools, kGap);
    fav_.setBox({double(fav_.bounds().x), fav_.bounds().y + (h - fav_.naturalHeight()) / 2,
                 double(fav_.naturalWidth()), double(fav_.naturalHeight())});

    // 2 px rule up to the edges of the window (margin 8px -8px).
    y += kPad;
    sep_.setBox({ox + 6, y, contentW + 2 * kPad, 2});
    y += 2 + kPad;

    // The page: column by column, i / kRows the column, i % kRows the row; each button as wide as its column.
    const double colW = (contentW - (columns_ - 1) * kGap) / columns_;
    const double bh = slots_[0].naturalHeight();
    for (int i = 0; i < kMaxPageSlots; ++i) {
        PatchSlot& b = slots_[size_t(i)];
        if (i >= pageSlots()) {
            b.setVisible(false);
            continue;
        }
        b.setMinWidth(colW);
        b.setBox({x + (i / kRows) * (colW + kGap), y + (i % kRows) * (bh + kRowGap), colW, bh});
    }
    // #libHint: inline, in 16 px lines (empty library only), at the top of the page.
    empty_.setVisible(lib_.empty());
    if (lib_.empty()) {
        empty_.setBox({x, y, contentW, kHintLine});
        const double eh = kHintLine * empty_.lineCount();
        empty_.setBox({x, y, std::min(empty_.naturalWidth(), contentW), eh});
    }
    y += kRows * bh + (kRows - 1) * kRowGap;

    // The pages: < and > at the ends of the row, the patches of the page between them; Sort after <.
    y += kPad;
    const double aw = std::max(pagePrev_.naturalWidth(), pageNext_.naturalWidth());
    pagePrev_.setBox({x, y, aw, bh});
    pageNext_.setBox({x + contentW - aw, y, aw, bh});
    sort_.setBox({x + aw + kGap, y, sort_.naturalWidth(), bh});
    const double lw = pageLab_.naturalWidth();
    pageLab_.setBox({x + (contentW - lw) / 2, y, lw, bh});
    y += bh;

    // Height: content, padding of 8, border and margin (6), the horizontal bar; the width the user gave and the
    // vertical bar.
    const double wh = y + kPad + 6 + kBarW - oy, ww = width + kBarW;
    if (std::abs(wh - box().h) > 0.01 || std::abs(ww - box().w) > 0.01) place({ox, oy, ww, wh});
    // The vertical bar: the pages, the first at the top (its minimum at the bottom); one page: greyed.
    const int n = pages();
    vbar_.setRange(0, std::max(1, n - 1), 1);
    vbar_.setPage(n > 1 ? 1 : 1000, 1);  // one page: the thumb fills the bar
    vbar_.setValue(n - 1 - page_);
    vbar_.setEnabled(n > 1);
    vbar_.setBounds(edgeVBar());
    hbar_.setRange(0, 1, 1);
    hbar_.setPage(1000, 1);
    hbar_.setEnabled(false);
    hbar_.setBounds(edgeHBar());
    placeSizeBox();
    repaint();
}

std::optional<Rect> PatchesWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "libWin") return bounds();
    if (id.substr(0, 8) == "libPatch") {
        const std::string num(id.substr(8));
        const int k = num.empty() || num.size() > 2 ? -1 : std::atoi(num.c_str());
        if (k >= 0 && k < kMaxPageSlots && slots_[size_t(k)].visible()) return slots_[size_t(k)].bounds();
        return std::nullopt;
    }
    struct Named {
        std::string_view id;
        const gemui::Widget* w;
    };
    const Named named[] = {{"libSave", &save_},         {"libImport", &import_},     {"libExport", &export_},
                           {"libFactory", &factory_},   {"libHint", &empty_},        {"libNote", &hint_},
                           {"libPrevPatch", &prevPatch_}, {"libNextPatch", &nextPatch_}, {"libCompare", &compare_},
                           {"libCat", &cat_},           {"libFav", &fav_},           {"libSort", &sort_},
                           {"libPagePrev", &pagePrev_}, {"libPage", &pageLab_},      {"libPageNext", &pageNext_},
                           {"libVBar", &vbar_},         {"libHBar", &hbar_}};
    for (const Named& n : named)
        if (id == n.id) return n.w->visible() ? std::optional<Rect>(n.w->bounds()) : std::nullopt;
    return std::nullopt;
}

}  // namespace stym::pluginui
