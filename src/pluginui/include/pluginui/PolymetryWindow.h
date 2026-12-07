// STYM2149 — pluginui: Polymetry window, every track's own length, division, phase and restart point
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The twelve additions of Indus, 18/11/2026 06:52 (« Tu me mets tout »): one window for the length and the division
// (the Track length box and the Resolution > Track n steps menu before), a row per track, editable without changing
// the focused track; where every track meets again (the least common multiple of their loops); a phase per track; the
// lengths in steps, beats or bars (5/8 typed: five eighths); presets (3, 5, 6, 7, 12, x2, /2) and favourites; what a
// longer or shorter loop does to the notes (left empty or the loop repeated; kept or cut); when a loop starts again
// (the Play, each Song entry, each start of the pattern); several tracks at once (their boxes checked); Listen; each
// track's progress in its loop. The edits go through SeqWindow::edit, heard at once; OK (or the close box) leaves one
// undo step for everything the window changed since it opened, Cancel puts it back and leaves one step that brings the
// cancelled changes back.
#pragma once
#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "plugincore/EngineStatus.h"
#include "ymengine/Params.h"
#include "ymseq/Project.h"
#include "pluginui/OkCancel.h"
#include "pluginui/Widgets.h"

namespace stym::plugin {
struct NonParamState;
}

namespace stym::pluginui {

class MainWindow;

// A track's progress in its loop: a framed bar filled up to its step (none while stopped).
class LoopBar : public gemui::Widget {
public:
    void set(int step, int len);
    void paint(gemui::Painter& p) override;
    int step() const noexcept { return step_; }
    int length() const noexcept { return len_; }

private:
    int step_ = -1, len_ = 0;
};

class PolymetryWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 300, kY = 120;  // top-left corner before the user moves it
    static constexpr int kRows = 16;          // tracks per page

    explicit PolymetryWindow(MainWindow& main);

    // Opens the window in front, on the page of the focused track; what it changes can be put back by Cancel.
    void show();
    // OK keeps the changes and closes; Cancel puts back the sequencer as it was when the window opened, then closes
    // (Indus, 18/11/2026 11:40).
    void ok();
    void cancel();
    // The project replaced (New, Load, another tab, a demo, the host's state): closes without putting anything back
    // nor leaving an undo step, the state of the opening forgotten.
    void forget();
    void refresh();  // reads the project again (MainWindow::refresh); nothing while closed
    void refreshEngineStatus(const plugin::EngineStatus& t);  // the progress of the loops and Listen

    // Units of the lengths (a preference, polyUnit): the track's own steps, beats, bars.
    enum class Unit { Steps, Beats, Bars };
    Unit unit() const;
    void setUnit(Unit u);
    // What a longer loop puts after the old one, what a shorter one does with the notes past it (polyLonger,
    // polyShorter).
    bool repeatLonger() const;
    bool cutShorter() const;
    void setRepeatLonger(bool on);
    void setCutShorter(bool on);

    // The tracks the typed values go to: those checked when `t` is, otherwise `t` alone.
    std::vector<int> targets(int t) const;
    // The tracks the presets and the favourites go to: every track checked, otherwise the focused one.
    std::vector<int> presetTargets() const;
    // Track t's own length (n steps, 0: the pattern's), the notes grown or cut as the options say; every target.
    void setLength(int t, int n);
    // Several tracks at once, each its own length (track, steps), in one edit.
    void setLengths(const std::vector<std::pair<int, int>>& lengths);
    // A length typed in the unit shown: in steps (Steps, without a fraction) or in beats, converted for each track
    // with its own division (a value in beats given to tracks of other divisions keeps its time).
    struct Typed {
        double value = 0;
        bool beats = false;
    };
    std::optional<Typed> parseTyped(const std::string& text) const;
    std::optional<int> stepsFor(int t, const Typed& v) const;  // nullopt: shorter than a step of track t
    void setDivision(int t, int div);
    void setPhase(int t, int phase);
    void setRestart(int t, int restart);
    // A length typed in the unit shown ("3", "1.5", "5/8": five eighths); nullopt: not a length.
    std::optional<int> parseLength(int t, const std::string& text) const;
    std::string lengthText(int t) const;  // the track's length in the unit shown
    // The steps after which every track with notes plays its first step again together (0: more than 65536); bars
    // (fractional) and the text shown.
    long long realign() const;
    std::string realignText() const;
    void preset(int k);  // 0-4: 3, 5, 6, 7, 12; 5: x2; 6: /2
    std::vector<int> favourites() const;  // lengths in steps (polyFavs)

    void setPage(int p);
    int page() const noexcept { return page_; }
    bool checked(int t) const noexcept { return t >= 0 && t < int(sel_.size()) && sel_[size_t(t)]; }
    void setChecked(int t, bool on);

    // Controls (tests, captures): by row on the page.
    struct Row {
        gemui::CheckBox sel;
        gemui::Button name;
        gemui::ValueField len;
        gemui::CheckBox global;  // checked: the pattern's length
        gemui::Button div;
        gemui::ValueField phase;
        gemui::Button restart;
        LoopBar bar;
    };
    Row& row(int r) noexcept { return rows_[size_t(r)]; }
    gemui::Button& listenButton() noexcept { return listen_; }
    gemui::Button& okButton() noexcept { return okCancel_.okButton(); }
    gemui::Button& cancelButton() noexcept { return okCancel_.cancelButton(); }
    gemui::Button& presetButton(int k) noexcept { return presets_[size_t(k)]; }
    gemui::Button& favButton() noexcept { return fav_; }
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

private:
    void build();
    void layout();
    void unitMenu();
    void longerMenu();
    void shorterMenu();
    void divMenu(int t, gemui::Widget& anchor);
    void restartMenu(int t, gemui::Widget& anchor);
    void favMenu();
    int trackAt(int r) const noexcept { return page_ * kRows + r; }
    double stepsPerBeat(int t) const;  // of the track's own steps
    double beatsPerBar() const;
    // The window's changes since it opened put back into `s` (Cancel), or the undo step for them (OK): the length,
    // division, phase and restart of the tracks it changed and the lanes it repeated or cut. keepRecorded
    // (Cancel): a lane changed since the window last wrote it stays as it is (review 22/11/2026, R61).
    void putBack(plugin::NonParamState& s, bool keepRecorded = false) const;
    void finish();  // closed by OK or the close box: the undo step, the opening forgotten
    void forgetOpening();  // the state at the opening, the tracks touched and the lanes kept, forgotten
    void touch(int t) noexcept {
        if (t >= 0 && t < int(touched_.size())) touched_[size_t(t)] = true;
    }

    MainWindow& m_;
    int page_ = 0;
    std::array<bool, 64> sel_{};
    gemui::Label labUnit_{"Unit"}, labLonger_{"Longer"}, labShorter_{"Shorter"}, labPresets_{"Presets"};
    gemui::Button unit_, longer_, shorter_;
    std::array<gemui::Button, 7> presets_;
    gemui::Button fav_{"Favourites"};
    gemui::Label hTrack_{"Track", 12}, hLen_{"Length", 12}, hGlobal_{"Global", 12}, hDiv_{"Steps", 12}, hPhase_{"Phase", 12},
        hRestart_{"Restart", 12}, hLoop_{"Loop", 12};
    std::array<Row, kRows> rows_;
    gemui::Button prev_{"<"}, next_{">"};
    gemui::Label pageLab_;
    gemui::Label realign_{"", 12};
    gemui::Button listen_{"Listen"};
    // The OK and Cancel row (OkCancel's buttons and layout; the window keeps its own state to put back).
    OkCancel okCancel_;
    // The tracks' settings when the window opened (Cancel), the tracks it changed since, and each lane (pattern, track)
    // as it was before the window first repeated or cut it; the notes recorded meanwhile elsewhere stay.
    std::optional<std::array<ymseq::TrackSeq, ymseq::kTracks>> before_;
    std::array<bool, ymseq::kTracks> touched_{};
    std::map<std::pair<int, int>, ymseq::LanePtr> lanes_;
    std::map<std::pair<int, int>, ymseq::LanePtr> wrote_;  // each of those lanes as the window last left it (R61)
};

}  // namespace stym::pluginui
