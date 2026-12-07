// STYM2149 — pluginui: the shortcuts of the Player's desktop
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/DeskShortcuts.h"

#include <charconv>

#include "FileText.h"
#include "pluginui/DeskIcons.h"
#include "pluginui/Host.h"
#include "pluginui/PlayerView.h"

namespace stym::pluginui {

namespace {

constexpr int kCellW = gemui::DeskIcon::kCellW, kCellH = gemui::DeskIcon::kCellH;

// "x,y,path": false when the line holds no two numbers before its path.
bool parseLine(std::string_view line, gemui::Point& at, std::string& path) {
    const char* p = line.data();
    const char* const end = p + line.size();
    auto [a, ea] = std::from_chars(p, end, at.x);
    if (ea != std::errc() || a == end || *a != ',') return false;
    auto [b, eb] = std::from_chars(a + 1, end, at.y);
    if (eb != std::errc() || b == end || *b != ',') return false;
    path.assign(b + 1, end);
    return !path.empty();
}

}  // namespace

bool DeskShortcuts::takes(const std::string& path) {
    return PlayerView::playable(path) || PlayerView::isPlaylist(path);
}

void DeskShortcuts::build(gemui::Widget& parent) {
    for (int i = 0; i < kMax; ++i) {
        gemui::DeskIcon& ic = icons_[size_t(i)];
        parent.add(ic);
        ic.setVisible(false);
        ic.canLand = [this, i](gemui::Point to) { return cellFree(to, &icons_[size_t(i)]); };
        ic.onMoved = [this, i](gemui::Point to) {
            places_[size_t(i)] = to;
            save();
        };
        ic.onDoubleClick = [this, i] {
            const std::string file = paths_[size_t(i)];  // a copy: loading may change the icons
            if (file.empty()) return;
            if (PlayerView::isPlaylist(file)) {
                if (loadPlaylist) loadPlaylist(file);
            } else if (playTune) {
                playTune(file);
            }
        };
        // Dragged: the trash under the pointer in reverse video; dropped on it, the icon goes; on PLAYLIST, its file
        // joins the list and the icon stays where it was.
        ic.onDragOver = [this](gemui::Point pt) {
            if (markOwnerIcon) markOwnerIcon(ownerIconAt && ownerIconAt(pt) == 2 ? 2 : -1);
        };
        ic.onDragEnd = [this] {
            if (markOwnerIcon) markOwnerIcon(-1);
        };
        ic.onDrop = [this, i](gemui::Point pt) {
            if (ownerIconAt && ownerIconAt(pt) == 2) {
                remove(i);
                return true;
            }
            if (overPlaylist && overPlaylist(pt)) {
                if (addToPlaylist) addToPlaylist(paths_[size_t(i)]);
                return true;
            }
            return false;
        };
    }
    load();
}

void DeskShortcuts::load() {
    const std::string pref = host_.preference(kPref, "");
    size_t at = 0;
    int n = 0;
    while (at < pref.size() && n < kMax) {
        size_t nl = pref.find('\n', at);
        if (nl == std::string::npos) nl = pref.size();
        gemui::Point p;
        std::string path;
        if (parseLine(std::string_view(pref).substr(at, nl - at), p, path) && takes(path) && find(path) < 0) {
            paths_[size_t(n)] = path;
            places_[size_t(n)] = p;
            dress(n);
            ++n;
        }
        at = nl + 1;
    }
}

void DeskShortcuts::save() const {
    std::string v;
    for (int i = 0; i < kMax; ++i) {
        if (paths_[size_t(i)].empty()) continue;
        if (!v.empty()) v += '\n';
        v += std::to_string(places_[size_t(i)].x) + ',' + std::to_string(places_[size_t(i)].y) + ',' +
             paths_[size_t(i)];
    }
    host_.setPreference(kPref, v);
}

void DeskShortcuts::dress(int i) {
    gemui::DeskIcon& ic = icons_[size_t(i)];
    const bool list = PlayerView::isPlaylist(paths_[size_t(i)]);
    if (list) ic.setPicture(&icons::kPlaylist.bitmap(), &icons::kPlaylistMask.bitmap());
    else ic.setPicture(&icons::kTune.bitmap(), &icons::kTuneMask.bitmap());
    // Its file's name, cut to the 12 characters of a GEM file name, as the projects'.
    // Whole characters only (review: a name cut inside a UTF-8 character drew a wrong glyph).
    std::string name = filetext::baseName(paths_[size_t(i)]);
    size_t end = 0;
    for (int n = 0; end < name.size() && n < 12; ++n)
        do ++end;
        while (end < name.size() && (uint8_t(name[end]) & 0xC0) == 0x80);
    name.resize(end);
    ic.setName(name, true);
    ic.setTip(list ? "Playlist: double click loads it; drag it to PLAYLIST to add it, to the trash to remove the icon"
                   : "Tune: double click plays it; drag it to PLAYLIST to add it, to the trash to remove the icon");
}

bool DeskShortcuts::holds(gemui::Point at, const gemui::DeskIcon* self) const {
    for (const gemui::DeskIcon& d : icons_)
        if (&d != self && d.visible() && d.bounds().x == at.x && d.bounds().y == at.y) return true;
    return false;
}

bool DeskShortcuts::cellFree(gemui::Point at, const gemui::DeskIcon* self) const {
    return !holds(at, self) && (!ownerCellFree || ownerCellFree(at, true));
}

std::vector<gemui::Point> DeskShortcuts::cells() const {
    std::vector<gemui::Point> out;
    const int rows = std::max(0, (area_.h - gemui::DeskIcon::kH) / kCellH + 1);
    const int cols = std::max(0, (area_.w - gemui::DeskIcon::kW) / kCellW + 1);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) out.push_back({area_.x + c * kCellW, area_.y + r * kCellH});
    return out;
}

// The free cell nearest to `wanted` (by the squares of the distances, the first in reading order between equals).
bool DeskShortcuts::place(int i, gemui::Point wanted) {
    gemui::DeskIcon& ic = icons_[size_t(i)];
    ic.setVisible(false);  // its own cell counts as free
    bool found = false;
    gemui::Point best{};
    long bestD = 0;
    for (const gemui::Point c : cells()) {
        if (!cellFree(c, &ic)) continue;
        const long dx = c.x - wanted.x, dy = c.y - wanted.y, d = dx * dx + dy * dy;
        if (!found || d < bestD) {
            found = true;
            best = c;
            bestD = d;
        }
    }
    if (!found) return false;
    ic.setBounds({best.x, best.y, gemui::DeskIcon::kW, gemui::DeskIcon::kH});
    places_[size_t(i)] = best;
    ic.setVisible(true);
    return true;
}

void DeskShortcuts::layout(bool shown, const gemui::Rect& area) {
    shown_ = shown;
    area_ = area;
    bool moved = false;
    for (int i = 0; i < kMax; ++i) {
        gemui::DeskIcon& ic = icons_[size_t(i)];
        if (!shown || paths_[size_t(i)].empty()) {
            ic.setVisible(false);
            continue;
        }
        if (ic.dragging()) continue;  // where the drag puts it
        ic.setLimits(area);
        ic.setGrid({area.x, area.y});
        // Kept at its place, under the main window too when the window was moved over it (as the floppy disks);
        // brought to the nearest free cell only when the desktop shrank or another icon took the cell (before,
        // it jumped away, and lost its place for good, at the next layout after a move of the window).
        const gemui::Point want = ic.snapped(places_[size_t(i)]);
        if (!holds(want, &ic) && (!ownerCellFree || ownerCellFree(want, false))) {
            ic.setBounds({want.x, want.y, gemui::DeskIcon::kW, gemui::DeskIcon::kH});
            ic.setVisible(true);
            moved = moved || !(want == places_[size_t(i)]);
            places_[size_t(i)] = want;
        } else {
            place(i, want);
            moved = true;
        }
    }
    if (moved) save();
}

std::vector<std::string> DeskShortcuts::drop(const std::vector<std::string>& paths, gemui::Point pointer) {
    std::vector<std::string> rest;
    if (!shown_) return paths;
    // The icon's top-left corner under the pointer as it would be grabbed by its middle.
    gemui::Point want{pointer.x - gemui::DeskIcon::kW / 2, pointer.y - gemui::DeskIcon::kH / 2};
    bool changed = false;
    for (const std::string& f : paths) {
        if (!takes(f) || find(f) >= 0) {
            if (!takes(f)) rest.push_back(f);
            continue;
        }
        int slot = -1;
        for (int i = 0; i < kMax && slot < 0; ++i)
            if (paths_[size_t(i)].empty()) slot = i;
        if (slot < 0) {
            rest.push_back(f);
            continue;
        }
        gemui::DeskIcon& ic = icons_[size_t(slot)];
        ic.setLimits(area_);
        ic.setGrid({area_.x, area_.y});
        paths_[size_t(slot)] = f;
        if (!place(slot, ic.snapped(want))) {
            paths_[size_t(slot)].clear();
            rest.push_back(f);
            continue;
        }
        dress(slot);
        want = places_[size_t(slot)];  // the next file in the free cell nearest to this one
        changed = true;
    }
    if (changed) save();
    return rest;
}

void DeskShortcuts::remove(int i) {
    if (i < 0 || i >= kMax || paths_[size_t(i)].empty()) return;
    paths_[size_t(i)].clear();
    icons_[size_t(i)].setVisible(false);
    save();
}

bool DeskShortcuts::owns(const gemui::Widget* w) const noexcept {
    for (const gemui::DeskIcon& d : icons_)
        if (w == &d) return true;
    return false;
}

void DeskShortcuts::paintDrag(gemui::Painter& p) const {
    for (const gemui::DeskIcon& d : icons_) d.paintDrag(p);
}

std::optional<gemui::Rect> DeskShortcuts::rectOf(std::string_view id) const {
    constexpr std::string_view kId = "deskShortcut";
    if (id.substr(0, kId.size()) != kId) return std::nullopt;
    int i = -1;
    const std::string_view n = id.substr(kId.size());
    const auto [end, ec] = std::from_chars(n.data(), n.data() + n.size(), i);
    if (ec != std::errc() || end != n.data() + n.size() || i < 0 || i >= kMax) return std::nullopt;
    if (!icons_[size_t(i)].visible()) return std::nullopt;
    return icons_[size_t(i)].bounds();
}

int DeskShortcuts::count() const {
    int n = 0;
    for (const std::string& s : paths_) n += s.empty() ? 0 : 1;
    return n;
}

int DeskShortcuts::find(const std::string& path) const {
    for (int i = 0; i < kMax; ++i)
        if (!path.empty() && paths_[size_t(i)] == path) return i;
    return -1;
}

}  // namespace stym::pluginui
