// STYM2149 — pluginui: the banks menu and the confirmations of the Digidrums and DMA - STE windows
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Both windows had their own copy; one here since the optimisation review (Indus, 17/11/2026).
// The Digidrums window keeps banks of its sample slots, the DMA - STE window banks of its samples; both build their
// Bank menu with bankMenu below and pass the actual file work (save, load, delete a named bank) as callbacks. Message
// thread only: the menu entries and the GEM boxes run on the desktop.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "gemui/Menu.h"

namespace stym::gemui {
class Desktop;
}

namespace stym::pluginui {

// A confirmation (gemConfirm rule for a destructive action: Cancel first, default and with the focus); the Stop icon
// for "Delete", the question otherwise; `ok` on the button.
void confirmAction(gemui::Desktop& desk, const std::string& line, const std::string& button, std::function<void()> ok);

// Save bank... (a name of 16 characters asked for, the same name replaced), Load bank and Delete bank, the last two
// with a submenu of the banks `names`, each confirmed; `what` is what a bank replaces ("slots", "samples");
// `unreadable`: the bank file could not be read.
std::vector<gemui::MenuItem> bankMenu(gemui::Desktop& desk, const std::vector<std::string>& names, bool unreadable,
                                      const std::string& what, std::function<void(const std::string&)> save,
                                      std::function<void(const std::string&)> load,
                                      std::function<void(const std::string&)> remove);

}  // namespace stym::pluginui
