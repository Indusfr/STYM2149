// STYM2149 — pluginui: what the Player view asks of the window that holds it
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// PlayerView and PlayerPanel live in a window that owns the desktop: the main window of the instrument (MainWindow,
// its Player view) or the window of the STYM2149 Player application (PlayerWindow). They reach it only through this
// interface: the host, the desktop, a menu under a control, an alert, the register monitor, a tune played, the layout
// and the size of the desktop, and the audio export.
#pragma once
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Alert.h"
#include "gemui/Desktop.h"
#include "gemui/Menu.h"
#include "plugincore/AudioExport.h"
#include "pluginui/BackgroundJob.h"
#include "pluginui/Host.h"

namespace stym::pluginui {

// A mix-in base of the window: never owned or deleted through it (protected destructor). Every call comes on the
// message thread.
class PlayerHost {
public:
    explicit PlayerHost(Host& host) : host_(host) {}  // `host` must outlive the window
    PlayerHost(const PlayerHost&) = delete;
    PlayerHost& operator=(const PlayerHost&) = delete;

    // The patterns of File > Play... and of the playlist's dialogues (a Quartet score or its samples).
    static constexpr const char* kPlayPatterns = "*.ym;*.ym2;*.ym3;*.ym5;*.ym6;*.sndh;*.snd;*.sc68;*.mys;*.myv;*.ymt;*.tpm;"
                                                 "*.aks;*.pt3;*.vgm;*.vgz;"
                                                 "*.xm;*.mod;*.s3m;*.okt;*.4v;*.set;*.stym;*.stympat;*.stymsng;*.bin;*.syr";

    // The desktop the view's menus and alerts open on.
    virtual gemui::Desktop& playerDesk() noexcept = 0;
    // A menu under `anchor`; `checked`: the index of the item ticked (-1 none); `columns`: a long list in as many
    // columns as the desktop's height needs.
    virtual void popup(gemui::Widget& anchor, std::vector<gemui::MenuItem> items, int checked,
                       bool columns = false) = 0;
    // Alert with one OK button.
    // An error by default, the stop sign at its left; an information with AlertIcon::Note.
    virtual void showMessage(std::string_view text, gemui::AlertIcon icon = gemui::AlertIcon::Stop) = 0;
    // The register monitor shown again (the channel of the view changed).
    virtual void refreshRegisters() = 0;
    // File > Play...: the host's dialogue, then the file played.
    virtual void playFile() = 0;
    // A file played by its path; `start`: playback starts once the file is loaded.
    virtual void playPath(const std::string& path, bool start = false) = 0;
    // The window laid out again (the playlist's height changed).
    virtual void layout() = 0;
    // The desktop takes the size the settings and the view want (Compact).
    virtual void fitDesk() = 0;
    // The register monitor shown (Options > Register monitor): the chosen voice in reverse video only then.
    virtual bool regsShown() const = 0;
    // Computer STE (machine 1): VOICES shows the DMA sound under A, B and C.
    virtual bool ste() const noexcept = 0;
    // A tune or a project that plays the STE's DMA sound has been loaded (Indus, 12/11/2026 00:49): the Player
    // and the Player view set Computer to STE; the Synth and Studio views leave it.
    virtual void steTuneLoaded() {}
    // The Player view's own Computer (Indus, 23/12/2026 11:06): 0 ST, 1 STE, kept in the preferences, in the
    // place of the project's for what the player plays; -1 the project's (the other views, the Player application,
    // whose project is its own). playerSte: an STE plays the title.
    virtual int playerComputer() const noexcept { return -1; }
    virtual void setPlayerComputer(int /*computer*/) {}
    bool playerSte() const noexcept { return playerComputer() >= 0 ? playerComputer() > 0 : ste(); }
    // The title played imported into the Studio's project (Indus, 27/11/2026): the view's "To Studio" button,
    // shown where there is a Studio (not in the STYM2149 Player application), enabled while the title played comes
    // from a file that File > Import reads; importPlayed offers to save the project first when it has changes.
    virtual bool hasStudio() const noexcept { return false; }
    // `y`: the player's state the caller already holds (a copy of ymPlayer() costs its vectors).
    virtual bool playedImportable(const Host::YmPlayer& y) const {
        (void)y;
        return false;
    }
    virtual void importPlayed() {}
    // Record of the export: the host's dialogue (`name` suggested, without its extension), then the render.
    virtual void exportPlayer(const plugin::PlayerExportSettings& settings, const std::string& name) = 0;
    // The window's worker thread (BackgroundJob), one job at a time: a job started (false and an alert when one
    // already runs), whether one runs, the running one asked to stop (Record all).
    virtual bool startJob(BackgroundJob::Work work, std::function<void()> done) = 0;
    virtual bool exporting() const = 0;
    virtual void cancelJob() = 0;

    Host& host_;  // the plugin's (or the Player application's) host: player, files, preferences

protected:
    ~PlayerHost() = default;
};

}  // namespace stym::pluginui
