// STYM2149 — pluginui: the shortcuts of the Player's desktop
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The desktop of the Player view and of the STYM2149 Player as a place for files and playlists (Indus, 27/11/2026):
// a tune or a playlist file dropped on the free desktop becomes an icon there, a shortcut to it. A double click plays
// the tune, or loads the playlist in the place of the list; the icon dragged to PLAYLIST adds its file at the end of the
// list; dragged to the trash, the icon goes and the file stays. The icons sit on the grid of the desktop's other icons,
// outside the main window, and keep their places and files in the preference "deskShortcuts" (a line per icon:
// "x,y,path"). Shown on the full desktop of the Player view only, as the floppy disks.
//
// MainWindow and PlayerWindow own one each: they add its icons under their windows (build), say what lies around them
// (the callbacks) and lay them out when the desktop or the view changes (layout).
#pragma once

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"

namespace stym::pluginui {

class Host;

class DeskShortcuts {
public:
    static constexpr int kMax = 32;  // icons on the desktop at most
    static constexpr const char* kPref = "deskShortcuts";

    explicit DeskShortcuts(Host& host) : host_(host) {}

    // What the owner says of the desktop around the icons.
    // No icon of the owner's (floppy disks, trash, projects) at that cell and, with `window`, the main window off it.
    std::function<bool(gemui::Point, bool window)> ownerCellFree;
    // The owner's desktop icon under the pointer: 0 and 1 the floppy disks, 2 the trash, -1 none; and the one to show
    // in reverse video while a shortcut is dragged over it (-1: none).
    std::function<int(gemui::Point)> ownerIconAt;
    std::function<void(int)> markOwnerIcon;
    // The pointer is on PLAYLIST (the frame of the list, shown); its file then goes at the end of the list.
    std::function<bool(gemui::Point)> overPlaylist;
    std::function<void(const std::string&)> addToPlaylist;
    // A double click: the tune played (File > Play), or the playlist loaded in the place of the list.
    std::function<void(const std::string&)> playTune;
    std::function<void(const std::string&)> loadPlaylist;

    // A file that can have a shortcut: a tune the player plays or a playlist file, by its extension.
    static bool takes(const std::string& path);
    // The icons added to `parent` (under the windows that come after), hidden; their places read from the preference.
    void build(gemui::Widget& parent);
    // Shown or hidden; shown, each in its cell inside `area` (the grid from its top-left corner), under the main window
    // too, when no other icon holds that cell, otherwise in the nearest free one off the window; an icon without a
    // free cell stays hidden.
    void layout(bool shown, const gemui::Rect& area);
    bool shown() const noexcept { return shown_; }
    // The files dropped at `pointer` on the free desktop that can have a shortcut, each an icon in the free cell
    // nearest to it, then in the next ones; a file that has one already keeps it. Returns those left over: the others,
    // and the ones that found no place.
    std::vector<std::string> drop(const std::vector<std::string>& paths, gemui::Point pointer);
    // An icon of the shortcuts other than `self` (shown) has its top-left corner at `at`.
    bool holds(gemui::Point at, const gemui::DeskIcon* self = nullptr) const;
    void paintDrag(gemui::Painter& p) const;  // the outline of the one being dragged
    bool owns(const gemui::Widget* w) const noexcept;  // w is one of the icons

    // Tests and captures.
    int count() const;
    int find(const std::string& path) const;  // the icon of that file, -1: none
    const std::string& path(int i) const { return paths_[size_t(i)]; }
    gemui::DeskIcon& icon(int i) { return icons_[size_t(i)]; }
    void remove(int i);  // the icon goes (the trash), the file stays
    // "deskShortcut<i>": the box of icon i when it is shown.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

private:
    void load();  // paths_ and places_ from the preference
    void save() const;
    void dress(int i);  // its picture, name and tip from its file
    bool cellFree(gemui::Point at, const gemui::DeskIcon* self) const;
    std::vector<gemui::Point> cells() const;  // the cells of the area, row after row
    bool place(int i, gemui::Point wanted);   // in the free cell nearest to `wanted`, then the next ones

    Host& host_;
    std::array<gemui::DeskIcon, kMax> icons_;
    std::array<std::string, kMax> paths_;   // "": a free slot
    std::array<gemui::Point, kMax> places_;  // where each was last, kept while it is hidden
    gemui::Rect area_;
    bool shown_ = false;
};

}  // namespace stym::pluginui
