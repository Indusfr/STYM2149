// STYM2149 — pluginui: the toolbar of the Piano Roll, the Tracker, the Sequencer and the Song window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/ToolBar.h"

#include <algorithm>
#include <cmath>

namespace stym::pluginui {

void ToolBar::setGroups(std::vector<std::vector<Tool>> groups) {
    for (gemui::Button& b : buttons_) remove(b);
    buttons_.clear();
    tools_.clear();
    groups_ = std::move(groups);
    for (const auto& g : groups_)
        for (const Tool& t : g) {
            gemui::Button& b = buttons_.emplace_back(t.icon ? std::string() : t.text);
            if (t.icon) {
                b.setIcon(t.icon);
                b.setPadding(small_ ? 1 : 5, small_ ? 4 : 8);  // the row of tools (.tools .btn), smaller in the Song
                b.setMinWidth(small_ ? 20 : 30);
            } else {
                b.setPopup(true);  // a GEM pop-up button, with its shadow
            }
            b.setTip(t.tip);
            const size_t i = tools_.size();
            b.onClick = [this, i] { click(i); };
            tools_.push_back(&t);
            add(b);
        }
}

double ToolBar::place(double x, double y, double w) {
    if (!visible()) return 0;
    const double bw = small_ ? 25 : 35, rowH = small_ ? 21 : 29, gap = small_ ? 2 : 3, between = 10;
    const auto width = [&](size_t i) { return tools_[i]->icon ? bw : buttons_[i].naturalWidth(); };
    double cx = 0, cy = 0;
    size_t i = 0;
    for (size_t g = 0; g < groups_.size(); ++g) {
        // A group that does not fit goes whole to the next line.
        double gw = 0;
        for (size_t k = 0; k < groups_[g].size(); ++k) gw += width(i + k) + (k ? gap : 0);
        if (cx > 0 && cx + gw > w) {
            cx = 0;
            cy += rowH + 4;
        }
        for (size_t k = 0; k < groups_[g].size(); ++k, ++i) {
            gemui::Button& b = buttons_[i];
            const double bwi = width(i), bh = tools_[i]->icon ? rowH : b.naturalHeight();
            b.setBox({x + cx, y + cy + std::floor((rowH - bh) / 2), bwi, bh});
            cx += bwi + gap;
        }
        cx += between - gap;
    }
    const double h = cy + rowH;
    setBox({x, y, w, h});
    return h;
}

void ToolBar::refresh() {
    if (beforeRefresh) beforeRefresh();
    for (size_t i = 0; i < buttons_.size(); ++i) {
        const Tool& t = *tools_[i];
        const gemui::MenuItem m = t.item ? t.item() : gemui::MenuItem{};
        const bool on = !m.disabled && (m.pick || !m.sub.empty());
        buttons_[i].setEnabled(on);
        buttons_[i].setTip(!on && !m.why.empty() ? t.tip + "\n" + m.why : t.tip);
    }
    if (afterRefresh) afterRefresh();
}

gemui::Button* ToolBar::find(std::string_view tip) {
    for (gemui::Button& b : buttons_)
        if (b.tip().starts_with(tip)) return &b;
    return nullptr;
}

void ToolBar::click(size_t i) {
    const Tool& t = *tools_[i];
    if (!t.item) return;
    gemui::MenuItem m = t.item();
    if (m.disabled) return;
    if (!m.sub.empty()) {
        if (popup) popup(buttons_[i], std::move(m.sub));
    } else if (m.pick) {
        m.pick();
    }
    refresh();
}

}  // namespace stym::pluginui
