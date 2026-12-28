// STYM2149 — pluginui: flex row of the prototype (.row: 8 px gap, centred items, wrapping)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// CSS layout of the rows of the floating windows (the prototype's #seqWin .row{flex-wrap:wrap}, a CSS flexbox): items
// from left to right, separated by the gap; an item that no longer fits goes to the next line (lines separated by the
// same gap); in each line, the free space goes first to the growable items (flex-grow, sliders with flex:1) in
// proportion, otherwise to the "auto" left margins in equal shares; each item is centred in the height of its line.
#pragma once
#include <span>
#include <string>
#include <vector>

// Controls.h, not forward declarations: TransportRow holds std::span<gemui::Button>, whose implicit move constructor
// checks the span's constraints with the complete type under the libc++ of macOS (osxcross build).
#include "gemui/Controls.h"
#include "gemui/Widget.h"

namespace stym::pluginui {

// One item of a flex row, in logical pixels of the desktop. The caller builds the list for each layout pass; the
// widget is not owned.
struct FlexItem {
    gemui::Widget* w = nullptr;  // nullptr: empty space (fixed-width span or auto margin alone)
    double width = 0, height = 0;  // base width (flex-basis; 0 for a slider with flex:1)
    double marginLeft = 0;       // fixed left margin, ignored when autoMargin is set
    bool autoMargin = false;     // margin-left:auto
    double grow = 0;             // flex-grow
    gemui::Box box{};            // result: place of the item
};

// Places the items in a row of width `width` starting at (x, y); returns its height. gap separates the items of a
// line and the lines; without wrap, all the items stay on one line, even if it overflows. Fills each item's box and
// sets the box of its widget.
double flexRow(double x, double y, double width, std::vector<FlexItem>& items, double gap = 8, bool wrap = true);

// The two rows at the top of the Digidrums and DMA windows: "Slot", the arrow before, the eight slots of the
// page (a hidden one keeps its place), the arrow after; then "Memory", the gauge and its text, only while the gauge is
// visible (the 3-channel modes; the RAM is chosen in Settings). The labels `lw` wide, the rows
// `width` wide from (x, y); returns the height taken, the gaps after them included.
// The widgets of those rows, owned by the window; placeSlotRows sets their boxes.
struct SlotRows {
    gemui::Label& labSlot;
    gemui::Button& prev;
    std::vector<gemui::Button*> slots;  // the eight slot buttons of the page
    gemui::Button& next;
    gemui::Label& labMemory;
    gemui::Widget& gauge;  // the MemoryGauge; its visibility decides whether the Memory row is placed
    gemui::Label& memText;
};
double placeSlotRows(const SlotRows& r, double x, double y, double width, double lw);

// The transport row of the Piano Roll, also the Tracker's (Indus, 13/11/2026 05:16, « STRICTEMENT
// identique »): Play, Rec, Loop, the Song arrows after a rule (nav), the metronome, Launch, Track and its button
// (trackW wide at most, the name curName shortened to fit), the Instrument button (not with nav) and the number, then
// Bank and Pattern at the right. Laid out `width` wide from (x, y); returns the row's height.
// The widgets of the row, owned by the Piano Roll or the Tracker; placeTransportRow sets their boxes.
struct TransportRow {
    gemui::Button &play, &pause, &rec, &loop, &start, &prev, &next;  // start, prev, next: the Song arrows (with nav)
    gemui::Widget& tbarSep;  // the rule before the Song arrows
    gemui::Button &metro, &launch;
    gemui::Label& labLaunch;  // Launch's name, before its check box
    gemui::Label& labTrack;
    gemui::Button &trackSel, &insOpen, &insNum;
    gemui::Label& labBank;
    gemui::Button& bankPrev;
    std::span<gemui::Button> banks;  // the bank buttons (A to D)
    gemui::Button& bankNext;
    gemui::Label& labPattern;
    std::span<gemui::Button> pats;  // the pattern buttons of the bank (1 to 8)
    // M and S of the track, right after its button (the Piano Roll, Indus 08/12/2026 03:23); none: nullptr.
    gemui::Button* mute = nullptr;
    gemui::Button* solo = nullptr;
    // Tap tempo right of the metronome, as big as the transport (Indus, 23/12/2026 10:00); none: nullptr.
    gemui::Button* tap = nullptr;
};
double placeTransportRow(const TransportRow& r, double x, double y, double width, bool nav, double trackW,
                         const std::string& curName);
// `name` shortened, whole UTF-8 characters, until the button shows it within `width`.
std::string fitName(const gemui::Button& b, std::string name, double width);

}  // namespace stym::pluginui
