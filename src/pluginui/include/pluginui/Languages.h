// STYM2149 — pluginui: the interface and tooltip languages of a window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// English, built in, then the languages of the .po files by name, read again when the Settings window opens; the
// files of a language: the user's first, then the installed one. The interface language is one for the process
// (gemui::setUiLanguage): a window lays itself out again when another one changed it (stale). The tooltip language is
// the window's own (translate). Shared by the main window of the instrument and the window of the STYM2149 Player.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "pluginui/Host.h"
#include "pluginui/TipLanguage.h"

namespace stym::pluginui {

// One per window (MainWindow, PlayerWindow), used on the message thread. It holds the language list found on disk
// (scan), the interface language (applied process-wide through gemui) and the tooltip language (a TipBook of its own).
class Languages {
public:
    struct Choice {
        std::string id, name;        // language code ("fr", "pt-br") and name shown in Settings ("Français")
        std::vector<TipFile> files;  // its .po files parsed, the user's before the installed one
    };

    // Choices of the Settings window's languages: English, then one entry per language code of the .po files,
    // sorted by name; a file without a valid language code is skipped (parseTipFile).
    void scan(const Host& host);
    const std::vector<Choice>& choices() const noexcept { return choices_; }
    // The code of a choice for `wanted` ("fr", "fr-FR" read as "fr" when only "fr" is there); empty: none.
    std::string known(std::string_view wanted) const;

    // Interface language ("uiLanguage" preference): the chosen one, otherwise English; applied to the process.
    void chooseUi(const Host& host);
    const std::string& ui() const noexcept { return ui_; }
    void setUi(Host& host, std::string_view id);  // chosen and applied (the caller lays its windows out again)
    void applyUi();
    // Another window of the process changed the interface language since this one applied it: it is read again
    // (the caller then lays its windows out again).
    bool followUi(const Host& host);

    // Tooltip language ("tipLanguage" preference): the chosen one, otherwise the system's if there is a file for it,
    // otherwise English.
    void chooseTip(const Host& host);
    const std::string& tip() const noexcept { return tip_; }
    void setTip(Host& host, std::string_view id);
    void applyTip() { book_ = TipBook(layers(tip_)); }
    std::string translate(const std::string& tooltip) const { return book_.translate(tooltip); }

    // The user's Languages folder opened, with the template and the installed files copied in it; false: it cannot be.
    static bool openFolder(Host& host);

private:
    std::vector<Choice> choices_;
    std::string tip_ = "en";     // chosen code
    TipBook book_;               // its translations
    std::string ui_ = "en";      // interface language
    uint64_t uiGeneration_ = 0;  // the process's interface language the windows are laid out in

    // The files of a language, then, for a regional variant ("fr-ca"), those of its language; none (its files gone,
    // or English): English.
    std::vector<const TipFile*> layers(std::string_view id) const;
};

}  // namespace stym::pluginui
