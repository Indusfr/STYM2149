// STYM2149 — pluginui: the interface and tooltip languages of a window (Languages.h)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/Languages.h"

#include <algorithm>
#include <iterator>
#include <optional>

#include "gemui/Language.h"

namespace stym::pluginui {

// The host lists the .po files of the user's Languages folder and of the installed one; each file is parsed once here,
// and gathered under its language code.
void Languages::scan(const Host& host) {
    choices_.clear();
    choices_.push_back({"en", "English", {}});
    // The user's files first: their lines come before those of the installed file of the same language.
    std::vector<Host::TextFile> files = host.languageFiles();
    std::stable_partition(files.begin(), files.end(), [](const Host::TextFile& f) { return !f.installed; });
    for (const Host::TextFile& f : files) {
        std::string_view stem = f.name;
        if (stem.size() > 3 && stem.substr(stem.size() - 3) == ".po") stem.remove_suffix(3);
        std::optional<TipFile> file = parseTipFile(f.text, stem);
        if (!file) continue;
        auto same = std::find_if(choices_.begin(), choices_.end(),
                                 [&file](const Choice& c) { return c.id == file->id; });
        if (same == choices_.end()) {
            choices_.push_back({file->id, file->name, {}});
            same = std::prev(choices_.end());
        } else if (same->name == same->id) {
            same->name = file->name;  // named by the first file that gives a name
        }
        same->files.push_back(std::move(*file));
    }
    std::stable_sort(choices_.begin() + 1, choices_.end(),
                     [](const Choice& a, const Choice& b) { return a.name < b.name; });
}

// The code is normalised first (tipLanguageCode); an exact match wins over the language without its region.
std::string Languages::known(std::string_view wanted) const {
    const std::string code = tipLanguageCode(wanted);
    if (code.empty()) return {};
    for (const Choice& c : choices_)
        if (c.id == code) return c.id;
    for (const Choice& c : choices_)  // "fr-FR": the language without its region
        if (c.id.size() == 2 && code.compare(0, 2, c.id) == 0 && code.size() > 2 && code[2] == '-') return c.id;
    return {};
}

// The order is the translation order: the first file that has a line wins (TipBook).
std::vector<const TipFile*> Languages::layers(std::string_view id) const {
    std::vector<const TipFile*> out;
    auto add = [this, &out](std::string_view code) {
        for (const Choice& c : choices_)
            if (c.id == code)
                for (const TipFile& f : c.files) out.push_back(&f);
    };
    add(id);
    if (const size_t dash = id.find('-'); dash != std::string_view::npos) add(id.substr(0, dash));
    return out;
}

// A preference naming a language whose files are gone falls back to English.
void Languages::chooseUi(const Host& host) {
    ui_ = known(host.preference("uiLanguage", ""));
    if (ui_.empty()) ui_ = "en";
    applyUi();
}

void Languages::setUi(Host& host, std::string_view id) {
    ui_ = std::string(id);
    host.setPreference("uiLanguage", ui_);
    applyUi();
}

// The book is copied into the process's translator (gemui::setUiLanguage), which outlives this window: another window
// of the process may still draw with it.
void Languages::applyUi() {
    const std::vector<const TipFile*> files = layers(ui_);
    if (files.empty()) {
        gemui::setUiLanguage({});
    } else {
        gemui::setUiLanguage(
            [book = TipBook::interfaceBook(files)](std::string_view line) { return book.line(line); });
    }
    uiGeneration_ = gemui::uiLanguageGeneration();
}

// gemui counts each change of the process's interface language; a count different from the one this window applied
// means another window of the process (another plugin instance, the Player) changed it.
bool Languages::followUi(const Host& host) {
    if (uiGeneration_ == gemui::uiLanguageGeneration()) return false;
    ui_ = host.preference("uiLanguage", "en");
    uiGeneration_ = gemui::uiLanguageGeneration();
    return true;
}

void Languages::chooseTip(const Host& host) {
    tip_ = known(host.preference("tipLanguage", ""));
    if (tip_.empty()) tip_ = known(host.systemLanguage());
    if (tip_.empty()) tip_ = "en";
    applyTip();
}

void Languages::setTip(Host& host, std::string_view id) {
    tip_ = std::string(id);
    host.setPreference("tipLanguage", tip_);
    applyTip();
}

// The files to put in the folder (the template and the installed languages, tipFolderFiles) are written by the host,
// which then opens the folder in the system's file manager.
bool Languages::openFolder(Host& host) {
    std::vector<Host::TextFile> files;
    for (auto& [name, text] : tipFolderFiles(host.version(), host.installedLanguagesFolder()))
        files.push_back({std::move(name), std::move(text)});
    return host.openLanguagesFolder(files);
}

}  // namespace stym::pluginui
