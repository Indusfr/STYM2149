// STYM2149 — pluginui: YM PLAYER window (#ymWin of the prototype)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Opened by File > Play > YM or SNDH: the controls of PlayerPanel in a window of its own, whose
// height follows them. Closing stops playback and forgets the tune. The Player view shows the same controls
// in the main window instead: the window stays closed while it is shown.
#pragma once
#include <optional>
#include <string>
#include <string_view>

#include "gemui/Controls.h"
#include "pluginui/PlayerPanel.h"

namespace stym::pluginui {

class MainWindow;

// Owned by MainWindow, used on the message thread. The tune plays on the audio thread (plugincore Driver); the window
// only reads its state from the host (Host::ymPlayer) and sends Play, Stop, Loop, Begin, the steps, subsong and close.
class YmPlayerWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 200, kY = 120, kW = 400;  // #ymWin: left 200, top 120, width 400

    explicit YmPlayerWindow(MainWindow& main);

    // After a load: window opened in the foreground, position at 1.
    void show();
    // Message thread, at each tick: player state read again, window rebuilt if it has changed; closed when nothing is
    // loaded any more.
    void poll();
    // Closed without forgetting the tune (the Player view takes it).
    void hide();

    static std::string positionText(uint32_t position, uint32_t frames, int rate) {
        return PlayerPanel::positionText(position, frames, rate);
    }

    // Rectangle of an element (captures, tests): "ymWin", and those of the panel prefixed with "ym" ("ymPlay",
    // "ymExportBox"...: PlayerPanel::rectOf).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    const PlayerPanel& panel() const noexcept { return panel_; }
    std::string nameText() const { return panel_.nameText(); }
    std::string fileText() const { return panel_.fileText(); }
    std::string posText() const { return panel_.posText(); }
    const gemui::Slider& seekSlider() const noexcept { return panel_.seekSlider(); }
    std::string subsongText() const { return panel_.subsongText(); }
    bool playing() const noexcept { return panel_.playing(); }
    bool looping() const noexcept { return panel_.looping(); }
    bool exportShown() const noexcept { return panel_.exportShown(); }
    plugin::PlayerExportSettings exportSettings() const { return panel_.exportSettings(); }
    std::string rateText() const { return panel_.rateText(); }
    std::string lengthText() const { return panel_.lengthText(); }
    std::string fadeText() const { return panel_.fadeText(); }
    std::string exportName() const { return panel_.exportName(); }

private:
    void layout();

    MainWindow& m_;
    PlayerPanel panel_;
    bool hiding_ = false;  // hide(): the close keeps the tune
};

}  // namespace stym::pluginui
