// STYM2149 — pluginui: flex row of the prototype
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The flexbox algorithm of Layout.h (flexRow) and the two rows built on it that several windows share. All of it runs
// on the message thread during a window's layout; nothing is kept between calls.
#include "pluginui/Layout.h"

#include <algorithm>

#include "gemui/Controls.h"

namespace stym::pluginui {

double flexRow(double x, double y, double width, std::vector<FlexItem>& items, double gap, bool wrap) {
    // Lines: an item moves to the next line if it would overflow (auto margins counted as 0), except the first of a
    // line. The 1e-6 tolerance keeps an item that fits exactly, up to rounding, on its line.
    std::vector<std::vector<FlexItem*>> lines(1);
    double used = 0;
    for (FlexItem& it : items) {
        const double outer = it.width + (it.autoMargin ? 0 : it.marginLeft);
        auto& line = lines.back();
        if (wrap && !line.empty() && used + gap + outer > width + 1e-6) {
            lines.emplace_back();
            used = 0;
        }
        used += (lines.back().empty() ? 0 : gap) + outer;
        lines.back().push_back(&it);
    }
    // Each line: its height is that of its tallest item; the free space (width less the base widths, fixed margins
    // and gaps) goes to the growable items in proportion to grow, or, if there are none, in equal shares to the
    // auto margins; with neither, it stays on the right.
    double top = y;
    for (size_t li = 0; li < lines.size(); ++li) {
        const auto& line = lines[li];
        double fixed = 0, h = 0, grow = 0;
        int autos = 0;
        for (size_t i = 0; i < line.size(); ++i) {
            const FlexItem& it = *line[i];
            fixed += it.width + (it.autoMargin ? 0 : it.marginLeft) + (i ? gap : 0);
            autos += it.autoMargin ? 1 : 0;
            grow += it.grow;
            h = std::max(h, it.height);
        }
        const double free = std::max(0.0, width - fixed);
        const double share = grow > 0 || !autos ? 0 : free / autos;
        double cx = x;
        for (size_t i = 0; i < line.size(); ++i) {
            FlexItem& it = *line[i];
            if (i) cx += gap;
            cx += it.autoMargin ? share : it.marginLeft;
            const double w = it.width + (grow > 0 ? free * it.grow / grow : 0);
            it.box = {cx, top + (h - it.height) / 2, w, it.height};
            if (it.w) it.w->setBox(it.box);
            cx += w;
        }
        top += h + (li + 1 < lines.size() ? gap : 0);
    }
    return top - y;
}

double placeSlotRows(const SlotRows& r, double x, double y, double width, double lw) {
    auto btn = [](gemui::Button& b) { return FlexItem{&b, b.naturalWidth(), double(b.naturalHeight())}; };
    auto lab = [](gemui::Label& l, double w) { return FlexItem{&l, w, 16}; };
    // Slot row: 4 px between the buttons, never wrapped; then 6 px down to the Memory row (the gauge 160 × 12 px) and
    // 10 px under the last row.
    std::vector<FlexItem> slots = {lab(r.labSlot, lw), btn(r.prev)};
    for (gemui::Button* b : r.slots) slots.push_back(btn(*b));
    slots.push_back(btn(r.next));
    double h = flexRow(x, y, width, slots, 4, false);
    if (!r.gauge.visible()) return h + 10;
    std::vector<FlexItem> mem = {lab(r.labMemory, lw), {&r.gauge, 160, 12}, lab(r.memText, r.memText.naturalWidth())};
    h += 6 + flexRow(x, y + h + 6, width, mem, 8, false) + 10;
    return h;
}

std::string fitName(const gemui::Button& b, std::string name, double width) {
    if (width <= 0) return name;  // not laid out yet: the layout shortens it
    while (!name.empty() && b.widthFor(name) > width) {
        while ((static_cast<unsigned char>(name.back()) & 0xC0) == 0x80 && name.size() > 1) name.pop_back();
        name.pop_back();  // the last character, its continuation bytes removed just before
    }
    return name;
}

double placeTransportRow(const TransportRow& r, double x, double y, double w, bool nav, double trackW,
                         const std::string& curName) {
    const auto btn = [](gemui::Button& b, double ml = 0) {
        FlexItem it{&b, b.naturalWidth(), double(b.naturalHeight())};
        it.marginLeft = ml;
        return it;
    };
    const auto lab = [](gemui::Label& l, double ml = 0) {
        FlexItem it{&l, l.naturalWidth(), double(l.px())};
        it.marginLeft = ml;
        return it;
    };
    // The Song arrows (start, previous, next) only in Song mode with entries. Transport: Play, Pause, Rec and
    // Loop, buttons 6 px apart, and before the arrows a 2 px rule; the arrows narrower than the transport, so that the
    // track's instrument keeps its number on the row and the longest track name ("Digi1") its characters.
    for (gemui::Button* b : {&r.start, &r.prev, &r.next}) b->setVisible(nav);
    r.tbarSep.setVisible(nav);
    constexpr double kArrowW = 30;  // 34 before Pause
    // Play, Pause, Rec and Loop 38 px wide since Pause (52 before), the rule's margins 6 px: the row keeps
    // its room.
    constexpr double kTransW = 38;
    const double tbarW = nav ? 4 * kTransW + 3 * kArrowW + 7 * 6 + 2 + 12 : 4 * kTransW + 3 * 6;
    const double banksW = r.bankPrev.naturalWidth() + r.bankNext.naturalWidth() + 2 * 2 +
                          double(r.banks.size()) * r.banks[0].naturalWidth() + double(r.banks.size() - 1) * 6,
                 patsW = double(r.pats.size()) * r.pats[0].naturalWidth() + double(r.pats.size() - 1) * 6;
    // The track button right after its label, the 8 px gap of the other label + button pairs (Indus, 29/10/2026
    // 10:54, an extra 8 px margin before). Then the track's instrument (Indus, 01/11/2026 20:43): the
    // Instrument button and the number, as wide as "127"; with the Song arrows, the number alone, its menu opening
    // the Instruments window too.
    r.insOpen.setVisible(!nav);
    r.insNum.setMinWidth(std::max(40.0, r.insNum.widthFor("127")));
    std::vector<FlexItem> rt = {{nullptr, tbarW, 38}, btn(r.metro, 14), lab(r.labLaunch, 14), btn(r.launch),
                                lab(r.labTrack, 14), btn(r.trackSel)};
    // Tap after the metronome: the two as wide as the transport, 4 px apart, their room one item, placed by
    // hand below; the row keeps its room (52 px for the metronome before, the Piano Roll's row full).
    constexpr double kTapGap = 4;
    const double metroW = r.tap ? kTransW : rt[1].width;
    if (r.tap) rt[1].width = metroW + kTapGap + kTransW;
    // M over S of the track, in a column as wide as one of them, 2 px apart: placed by hand below.
    constexpr double kMsW = 18, kMsH = 18;
    const size_t msAt = rt.size();
    if (r.mute && r.solo) rt.push_back({nullptr, kMsW, 2 * kMsH + 2});
    const size_t insAt = rt.size();
    // After M and S, the instrument 8 px away only: the row keeps its room.
    const double insMargin = r.mute && r.solo ? 0 : 14;
    if (!nav) rt.push_back(btn(r.insOpen, insMargin));
    rt.push_back(btn(r.insNum, nav ? insMargin : 0));
    const size_t bankAt = rt.size();  // Bank's label, its buttons, Pattern's label, its buttons
    rt.insert(rt.end(), {lab(r.labBank), {nullptr, banksW, 31}, lab(r.labPattern, 8), {nullptr, patsW, 31}});
    rt[bankAt].autoMargin = true;
    // The track button keeps the width of the mode's longest track name, so that Bank and Pattern stay put whatever
    // the track ("Digi", "DMA1" are wider than "A"). Where the row lacks room (the Song arrows), the margins before
    // Metronome, Launch, Track and the instrument shrink to 8 px, then the name is shortened: Bank and Pattern never
    // wrap under the transport (Indus, 29/10/2026 15:43). Launch: its name then its box.
    constexpr size_t kTrackSel = 5;
    rt[kTrackSel].width = trackW;
    const auto rowWidth = [&rt] {
        double sum = 8.0 * double(rt.size() - 1);
        for (const FlexItem& it : rt) sum += it.width + (it.autoMargin ? 0 : it.marginLeft);
        return sum;
    };
    if (rowWidth() > w)
        for (size_t i : {size_t(1), size_t(2), size_t(4), insAt}) rt[i].marginLeft = std::min(rt[i].marginLeft, 8.0);
    rt[kTrackSel].width = std::max(r.trackSel.widthFor(""), trackW - std::max(0.0, rowWidth() - w));
    r.trackSel.setText(fitName(r.trackSel, curName, rt[kTrackSel].width));
    const double th = flexRow(x, y, w, rt);
    // The row was laid out with empty spaces (nullptr items) for the transport, the banks and the patterns: their
    // buttons are placed by hand inside those spaces.
    double bx = rt[0].box.x;
    const double by = rt[0].box.y;
    for (gemui::Button* b : {&r.play, &r.pause, &r.rec, &r.loop}) {
        b->setBox({bx, by, kTransW, 38});
        bx += kTransW + 6;
    }
    if (nav) {
        r.tbarSep.setBox({bx + 6, by, 2, 38});
        bx += 6 + 2 + 6 + 6;
        for (gemui::Button* b : {&r.start, &r.prev, &r.next}) {
            b->setBox({bx, by, kArrowW, 38});
            bx += kArrowW + 6;
        }
    }
    if (r.tap) {
        const gemui::Box mt = rt[1].box;
        r.metro.setBox({mt.x, mt.y, metroW, mt.h});
        r.tap->setBox({mt.x + metroW + kTapGap, mt.y, kTransW, mt.h});
    }
    if (r.mute && r.solo) {
        const gemui::Box ms = rt[msAt].box;
        r.mute->setBox({ms.x, ms.y, kMsW, kMsH});
        r.solo->setBox({ms.x, ms.y + kMsH + 2, kMsW, kMsH});
    }
    bx = rt[bankAt + 1].box.x;
    std::vector<gemui::Button*> row{&r.bankPrev};
    for (gemui::Button& b : r.banks) row.push_back(&b);
    row.push_back(&r.bankNext);
    for (size_t k = 0; k < row.size(); ++k) {
        gemui::Button* b = row[k];
        b->setBox({bx, rt[bankAt + 1].box.y, b->naturalWidth(), 31});
        bx += b->naturalWidth() + (k == 0 || k + 2 == row.size() ? 2 : 6);  // 2 px beside the arrows
    }
    bx = rt[bankAt + 3].box.x;
    for (gemui::Button& b : r.pats) {
        b.setBox({bx, rt[bankAt + 3].box.y, b.naturalWidth(), 31});
        bx += b.naturalWidth() + 6;
    }
    return th;
}

}  // namespace stym::pluginui
