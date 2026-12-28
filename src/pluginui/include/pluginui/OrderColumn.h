// STYM2149 — pluginui: the order column of the Tracker and of the Piano Roll
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The Song's entries or the Session's scenes in a column: at the left of the Tracker's lines, and at the left
// of the Piano Roll's note grid (Indus, 04/12/2026 04:31-04:33), the same widget reading its window through
// OrderHost.
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "gemui/Menu.h"
#include "gemui/Widget.h"
#include "ymseq/Project.h"

namespace stym::pluginui {

class MainWindow;

// A Song entry's label in the order lists: as in the Song window ("Back2x1"), or with arrows ("\u21912 x2",
// two entries back, two passes) when the preference "loopArrows" is "1"; one choice for the Tracker and the Session.
std::string orderLabel(const ymseq::SongEntry& e, bool arrows);

// What the order column reads from the window it stands in (the Tracker's lines, then the Piano Roll's note
// grid, Indus 04/12/2026 04:31-04:33: « Pas à gauche du clavier mais à gauche de la grille de notes », « On peut y
// mettre la partie Session avec la bascule Song/Session comme dans le tracker »).
class OrderHost {
public:
    virtual ~OrderHost() = default;
    virtual MainWindow& orderMain() const = 0;
    virtual const ymseq::Project& orderProject() const = 0;
    virtual int orderHeadH() const = 0;     // from the column's top to its first line (the title and its rule)
    virtual int orderTitleY() const = 0;    // from the column's top to the title's line
    virtual int orderRowH() const = 0;      // a line's height
    virtual int orderBottomH() const = 0;   // below the last line
    virtual bool orderSmallFont() const = 0;  // lines in the 8x8 font
    virtual bool orderSession() const = 0;  // the Session's scenes rather than the Song's entries
    virtual void orderMenu(const gemui::Rect& at) = 0;  // the title's menu
    virtual int orderSongPos() const = 0;   // the Song entry played, or last jumped to
    virtual bool orderPlaying() const = 0;
    virtual void jumpEntry(int i) = 0;
    virtual std::vector<int> orderColumns() const = 0;  // the tracks of the Session's squares, in order
    virtual int orderCursorColumn() const = 0;          // the track edited
    virtual int orderDigiOf(int) const { return -1; }   // the Digidrum track merged into a column (Merge Digi)
    virtual std::string orderColumnName(int t) const = 0;
};

// The order list of the Song at the left of the lines (Indus, 15/11/2026 20:53), as the Order column of
// FastTracker 2 and ProTracker: the Song's entries one per line, the one played (or last jumped to) in reverse video,
// green while it plays; a click jumps to an entry, the wheel scrolls. Shown with a Song, Settings > Tracker order list.
class TrackerOrder : public gemui::Widget {
public:
    static constexpr int kCharW = 8;  // the Tracker's characters (TrackerGrid::kCharW)
    static constexpr int kChars = 9;  // "Rest16x1", then a space
    static constexpr int kW = kChars * kCharW + 6;
    // The Session's grid twice as wide, its squares twice as wide (Indus, 26/11/2026 08:39).
    static constexpr int kSessionW = 2 * kW - 3 * kCharW - 6;
    int width() const;  // kW for the Song, kSessionW for the Session
    // Reads the Song and the entry played through `w`: the Tracker, or the Piano Roll.
    explicit TrackerOrder(OrderHost& w) : w_(w) {}
    // Draws the entries; a click jumps to one (TrackerWindow::jumpEntry), a right click opens its menu;
    // the wheel scrolls the list.
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    std::string tipAt(gemui::Point p) const override;
    int entryAt(gemui::Point p) const;  // -1: none
    int first = 0;                      // first entry shown
    // Drag and drop of entries from another window: the place between two lines nearest p (0 to the Song's
    // size), -1 outside the list or in Session; the bar that shows it.
    int dropAt(gemui::Point p) const;
    void showDrop(int at);
    int drop = -1;

    // T2 (Indus, 25/11/2026 09:17): in Session, a small grid of the session in the list's place, the scenes
    // (the patterns created) one per line, a square per column of the Tracker: a click launches the clip (on a
    // scene's name, the scene), a double click puts the cursor on it (the clip edited); Enter launches the scene
    // clicked last (T4), until a click in the lines.
    struct MiniHit {
        int track = -1, pattern = -1;  // track -1: the scene's name
    };
    std::optional<MiniHit> miniAt(gemui::Point p) const;
    gemui::Rect miniRect(int track, int pattern) const;  // a square (track -1: the scene's name), empty when not shown
    gemui::Rect miniRect(int track, int pattern, const std::vector<int>& scenes, const std::vector<int>& cols) const;
    std::vector<int> scenes() const;                     // the patterns created, in order
    void mouseDoubleClick(const gemui::MouseEvent& e) override;
    int sceneFirst = 0;  // first scene shown
    int sceneSel = -1;   // the scene clicked last, -1 none
    bool sceneKeys = false;  // Enter launches it (T4)
    // The column of track t holds notes in pattern pat: its track's, or its merged Digidrum's (T-1.5).
    bool columnNotes(int t, int pat) const;
    // A column's clip launched, as a click on its square (with Merge Digi, the Digidrum track merged into it too;
    // both stopped when neither has notes there): the click and the grid controller.
    void launchColumn(int track, int pat);
    // The menu of the entry at a point, or of the line after the last one (Indus, 07/12/2026 22:08).
    void entryMenu(gemui::Point at);
    std::vector<gemui::MenuItem> insertItems(int after);  // New pattern, then those created, inserted after `after`

private:
    OrderHost& w_;
    int seen_ = -1;  // the entry played at the last paint: kept in view when it changes
    int sceneSeen_ = -1;  // the same for the scene of the clip edited
    void paintSession(gemui::Painter& p);
    void paintTitleArrow(gemui::Painter& p, const std::string& title);
    gemui::Rect titleRect() const;  // the title band, a click opens TrackerWindow::orderMenu
};

}  // namespace stym::pluginui
