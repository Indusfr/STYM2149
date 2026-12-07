// STYM2149 — pluginui: the banks menu and the confirmations of the Digidrums and DMA - STE windows
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/BankMenu.h"

#include "gemui/Alert.h"
#include "plugincore/Digidrum.h"

namespace stym::pluginui {

using gemui::MenuItem;

void confirmAction(gemui::Desktop& desk, const std::string& line, const std::string& button, std::function<void()> ok) {
    gemui::Alert::Spec spec;
    spec.icon = button == "Delete" ? gemui::AlertIcon::Stop : gemui::AlertIcon::Question;
    spec.lines = {{line}};
    spec.confirmButtons(button);
    gemui::Alert::open(desk, std::move(spec), [ok = std::move(ok)](int b, const std::string&) {
        if (b == gemui::Alert::kConfirmOk) ok();
    });
}

std::vector<MenuItem> bankMenu(gemui::Desktop& desk, const std::vector<std::string>& names, bool unreadable,
                               const std::string& what, std::function<void(const std::string&)> save,
                               std::function<void(const std::string&)> load,
                               std::function<void(const std::string&)> remove) {
    std::vector<MenuItem> items;
    MenuItem s;
    s.label = "Save bank...";
    // The desktop outlives the menu and its boxes: captured by reference. The name typed is passed as it is; the
    // callback decides what an empty or existing name does.
    s.pick = [&desk, save] {
        gemui::Alert::Spec spec;
        spec.lines = {{"Bank name, 16 chars (same name: replaced):"}};
        spec.promptButtons();
        spec.inputChars = int(plugin::kDigidrumNameMax);  // the 16 characters of a Digidrum name, for both windows
        gemui::Alert::open(desk, std::move(spec), [save](int button, const std::string& text) {
            if (button == gemui::Alert::kPromptOk) save(text);
        });
    };
    if (unreadable) {
        s.disabled = true;
        s.why = "The bank file could not be read";
    }
    items.push_back(std::move(s));
    MenuItem l, d;
    l.label = "Load bank";
    d.label = "Delete bank";
    // One submenu entry per bank in each of Load and Delete, each confirmed before it acts.
    for (const std::string& nm : names) {
        MenuItem a;
        a.label = nm;
        a.pick = [&desk, nm, what, load] {
            confirmAction(desk, "Replace the " + what + " with bank \"" + nm + "\"?", "Load", [nm, load] { load(nm); });
        };
        l.sub.push_back(std::move(a));
        MenuItem b;
        b.label = nm;
        b.pick = [&desk, nm, remove] {
            confirmAction(desk, "Delete bank \"" + nm + "\" from the library?", "Delete", [nm, remove] { remove(nm); });
        };
        d.sub.push_back(std::move(b));
    }
    for (MenuItem* m : {&l, &d})
        if (m->sub.empty()) {
            m->disabled = true;
            m->why = unreadable ? "The bank file could not be read" : "No bank saved yet";
        }
    items.push_back(std::move(l));
    items.push_back(MenuItem::separatorItem());
    items.push_back(std::move(d));
    return items;
}

}  // namespace stym::pluginui
