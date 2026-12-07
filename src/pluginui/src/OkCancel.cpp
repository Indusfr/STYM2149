// STYM2149 — pluginui: OK and Cancel of the windows that change the project
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence: AGPLv3 (see LICENSE).
#include "pluginui/OkCancel.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using plugin::Global;

namespace {
// Every OK and Cancel alive, for forgetAll; message thread only, like the windows.
std::vector<OkCancel*>& live() {
    static std::vector<OkCancel*> all;
    return all;
}
}  // namespace

OkCancel::OkCancel() { live().push_back(this); }

OkCancel::~OkCancel() {
    auto& all = live();
    all.erase(std::remove(all.begin(), all.end(), this), all.end());
}

void OkCancel::forgetAll(const MainWindow& m) {
    const std::vector<OkCancel*> all = live();  // a copy: a window's onClose may open or close others
    for (OkCancel* oc : all) {
        if (oc->owner_ != &m) continue;
        const bool held = oc->snap_.taken();
        oc->end();
        if (!held) continue;
        if (oc->window_ && oc->window_->isOpen()) oc->window_->close();
    }
}

void OkCancel::build(gemui::FloatWindow& window, const std::string& prefix, const std::string& cancelTip,
                     std::function<void()> onOk, std::function<void()> onCancel, gemui::Widget* into) {
    if (!onOk)
        onOk = [this] {
            end();
            window_->close();
        };
    cancel_.setId(prefix + "Cancel");
    cancel_.setTip(cancelTip);
    cancel_.onClick = std::move(onCancel);
    ok_.setId(prefix + "Ok");
    ok_.setTip("OK: keep the changes and close the window");
    ok_.setExit(true);  // GEM's EXIT border
    ok_.onClick = std::move(onOk);
    (into ? *into : static_cast<gemui::Widget&>(window)).add(cancel_);
    (into ? *into : static_cast<gemui::Widget&>(window)).add(ok_);
    window_ = &window;
}

void OkCancel::begin(const MainWindow& m) {
    if (window_ && !window_->isOpen()) end();
    owner_ = &m;
    if (snap_.taken()) return;
    snap_.values = std::make_shared<const plugin::ParamValues>(m.projectValues());  // not the curves'
    snap_.extras = std::make_shared<const plugin::NonParamState>(m.extras());
}

void OkCancel::putBack(MainWindow& m, const PutBack& what) {
    if (snap_.taken()) m.putBack(snap_, what);
    end();
}

double OkCancel::width() const { return cancel_.naturalWidth() + 16 + ok_.naturalWidth(); }

double OkCancel::layout(double x0, double right, double y, double h) {
    const double cw = cancel_.naturalWidth(), okw = ok_.naturalWidth();
    const double bx = std::round(x0 + (right - x0 - width()) / 2);
    cancel_.setBox({bx, y, cw, h});
    ok_.setBox({bx + cw + 16, y, okw, h});
    return y + h;
}

bool masterFxParam(int index) noexcept {
    auto in = [index](Global a, Global b) { return index >= int(a) && index <= int(b); };
    return in(Global::DelayOn, Global::DelayPingPong) || in(Global::MasterMono, Global::FxChorusDiv) ||
           in(Global::FxDist, Global::FxChain9) || in(Global::MEq, Global::FxCompare);
}

}  // namespace stym::pluginui
