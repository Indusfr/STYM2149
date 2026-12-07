// STYM2149 — pluginui: the effects windows, MASTER FX (main output) and TRACK FX (focused track)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// STYM2149 additions. MASTER FX opens by Edit > Master FX (^U) and by the Master FX button of the window row (both
// views); TRACK FX by Edit > Track FX (^J), after Master FX, and the Track FX button. The same effects in both:
// first the Drive (Indus, 04/11/2026 02:23, its type in a pop-up button, Off, Saturation, Overdrive,
// Distortion, Fuzz; Drive, Tone, Mix), then the seven of Indus, 03/11/2026 01:36-01:46: Filter (its
// type in a pop-up button: Off, LP12, LP24, BP12, HP12, Notch, Comb; Cutoff, Resonance), Phaser and Flanger (Rate,
// Depth, Feedback, Mix), Tape (Drive, Wow), Chorus (Mode in a pop-up button: Free, Slow, Fast, Slow+Fast, Ensemble;
// Rate and Depth set only in Free; Mix), Reverb (Size, Damping, Mix) and Compressor (Threshold, Ratio, Attack,
// Release, Makeup, and the meter of its gain reduction, a bar or a needle).
// Phaser, Flanger and Chorus: a Sync button after On/Off, which turns Rate into a pop-up button of the divisions of the
// tempo, 4/1 to 1/64 like the LFO (Indus, 04/11/2026 01:42).
// The Effects window's echo and delay moved into these windows, the Effects window gone (Indus, 04/11/2026
// 01:50): MASTER FX has the Delay on its send bus after the Chorus and the Reverb (On/Off and Sync, Ping-pong,
// Time or its division, Feedback, Hi cut, Level: host parameters); TRACK FX the Echo of the notes of the focused
// track's sound (On/Off, Division, To, Repeats, Drop), the one frame of TRACK FX that plays in 3ch and 2x3ch too: its
// repeats are notes of the chip. Neither in a step window, whose cells hold effects only.
// Each effect in a titled frame like those of the main window, in three columns, every setting always shown: greyed
// out while its effect is off, like those of Vibrato (Indus, 03/11/2026 20:14). The first row of a frame
// switches its effect on and off ("Phaser On"), those of the Drive and the Filter choose their type.
// - MASTER FX: each setting is a host parameter (FX ...), automatable. Drive, Filter, Phaser, Flanger, Tape and
//   Compressor are inserts on the main output; the Chorus and the Reverb play on the send bus, fed by the Send of each track in
//   the Mixer, their Mix the level they add (Indus, 03/11/2026 19:37). A SEND frame above them sets that of
//   the focused track, the Mixer's (20:13): the Synth view, without a Mixer, reaches the send bus through it. The
//   Delay plays there too, after them.
// - TRACK FX: settings of the focused track's sound (TrackPatch::fx: saved with the project, the patches and the
//   instruments, one undo step of the track each), all eight as inserts, and its filter has an envelope (Env in
//   octaves at its top, Attack, Decay, Sustain, Release) and Key tracking; the LFO's Cutoff target moves it
//   too (Modulation window).
// - For one step (Indus, 03/11/2026 20:36-20:41): a right click on an FX cell of the Piano Roll opens
//   TRACK FX for that cell ("TRACK FX - 1 - step 5"), on an SND cell MASTER FX; they show what the cell plays (its
//   effects, or those of the track and of MASTER FX), and a change gives the cell effects of its own, marked by a dot
//   in it, which play from that step until the next FX (SND) of the track. Each click, typed value or drag writes
//   them to a new slot of the project, the cell pointing to it in one undo step of its pattern. MASTER FX for a step
//   sets the Send of the cell in its SEND frame.
// - The chain (Indus, 05/11/2026 13:46-14:11): a CHAIN frame under the columns sets the order the effects
//   play in, each track its own in TRACK FX (a setting of the sound), the inserts of MASTER FX theirs (the send bus
//   stays apart): a numbered pop-up button per place, 8 in TRACK FX and 6 in MASTER FX, the effect a place plays;
//   choosing one placed elsewhere swaps the two. After each, an On/Off button, the same switch as the first row of
//   the effect's frame (the Filter and the Drive: Off, or back to the type they had). **Bypass** lets the sound go
//   around the whole chain, every setting kept; **Default** gives the order back (Drive, Filter, Phaser, Flanger,
//   Tape, Chorus, Reverb, Compressor). Both, and a new order, fade over 10 ms. The Compressor has a Mix.
// 16 to 64 ch only: greyed out in 3ch and 2x3ch, which play what a real ST can play (Indus, 03/11/2026 02:01);
// plugin and standalone application.
#pragma once
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gemui/Controls.h"
#include "pluginui/OkCancel.h"
#include "plugincore/EngineStatus.h"
#include "plugincore/Parameters.h"
#include "pluginui/Widgets.h"
#include "ymengine/Params.h"

namespace stym::pluginui {

class MainWindow;
class MasteringPanel;

// Gain reduction of a compressor: a bar inside a 2 px line, black from the right edge over the dB of
// reduction (0 to kRangeDb), a 2 px line at the deepest of the last second. Or a needle VU meter (Indus, 04/11/2026
// 02:19): an arc marked 0, -3, -6, -12 and -24 dB, its needle going left from 0 on the right, a mark at the
// deepest of the last second. A click on it switches between the two, for MASTER FX and TRACK FX alike, as Settings >
// Reduction meter does (the bar by default).
class ReductionMeter : public gemui::Widget {
public:
    static constexpr double kRangeDb = 24;  // dB of reduction at the full width of the bar or the left end of the arc
    static constexpr int kNeedleH = 56;  // height of the needle meter; the bar is as high as a slider (16 px)
    // Width of the needle meter, whatever the width of its column (Indus, 23/11/2026).
    static constexpr int kNeedleW = 110;
    static constexpr std::array<int, 5> kMarks = {0, 3, 6, 12, 24};  // dB of reduction marked on the arc
    // Deepest reduction since the previous call (0 or less), at about 30 calls per second.
    // The shown level falls by 1.5 dB per call (45 dB a second), the hold mark stays 30 calls (one second).
    void push(double reductionDb);
    double level() const noexcept { return level_; }  // dB of reduction shown, 0 to kRangeDb
    double hold() const noexcept { return hold_; }
    bool needle() const noexcept { return needle_; }  // needle meter rather than the bar
    void setNeedle(bool on);  // the owner follows the preference "reductionMeter" ("bar" or "needle")
    // Its place in the row `b` (from the left edge of `b`): the bar as wide as `b`, the needle kNeedleW wide at most
    // and kNeedleH high.
    void place(const gemui::Box& b);
    // Where `db` of reduction falls along the needle's arc, from 0 (0 dB, right end) to 1 (kRangeDb, left end): the
    // square root of its share of kRangeDb, so that 3 and 6 dB stand apart from 0 (6 dB at the top).
    static double sweep(double db) noexcept;
    std::function<void()> onClick;  // a click: the other display
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void paint(gemui::Painter& p) override;

private:
    void paintNeedle(gemui::Painter& p) const;
    double level_ = 0, hold_ = 0;  // dB of reduction shown, 0 or more
    int holdAge_ = 0;              // calls since the hold was last set
    bool needle_ = false;
};

// A level: a bar inside a 2 px line, black from the left edge over -60 to 0 dB of the peak, a 2 px line at the
// highest of the last second; the In and Out of a track's effects.
class LevelBar : public gemui::Widget {
public:
    static constexpr double kRangeDb = 60;  // dB shown, from -60 (empty) to 0 dB (full)
    void push(double peak);  // highest peak since the previous call (1: full scale), about 30 calls a second
    double levelDb() const noexcept { return level_ - kRangeDb; }  // -kRangeDb: nothing
    void paint(gemui::Painter& p) override;

private:
    double level_ = 0, hold_ = 0;  // dB above -kRangeDb
    int holdAge_ = 0;
};

// Owned by MainWindow, used on the message thread. MASTER FX sets global host parameters through MainWindow::set,
// inside host gestures (MainWindow::bindSlider); TRACK FX edits the focused track's patch like the LFO.
class FxWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 170, kY = 110;  // top-left corner before the user moves the window (logical pixels)
    // The Delay, MASTER FX only, then the Drive, shown first; then those of TRACK FX only:
    // Gate, EQ, Bitcrusher, Delay of the track and Width.
    static constexpr int kBlocks = 14, kRows = 58;
    // Places of the CHAIN frame, one per effect the window switches (Indus, 05/11/2026 20:32): nine in
    // TRACK FX (its eight blocks and the Echo) and in MASTER FX (its six inserts, the Chorus, the Reverb and the
    // Delay); eight in a step window, which has neither the Echo nor the Delay. The effect of each place: an
    // ymengine::FxBlock, or plugin::kFxChainNinth for the Echo or the Delay. fourteen in TRACK FX (its
    // thirteen blocks and the Echo), thirteen in its step window; MASTER FX keeps its nine (eight for a step).
    static constexpr int kPlaces = ymengine::kFxBlocks + 1;
    using ChainOrder = std::array<uint8_t, kPlaces>;
    static constexpr int kSyncs = 5;  // Phaser, Flanger and Chorus, Delay, the track's Delay
    static constexpr int kLogPositions = 200;  // positions of a logarithmic slider (Cutoff, rates, times)

    // track: TRACK FX (false: MASTER FX); step: a window for one cell of the Piano Roll. MainWindow owns one
    // of each of the four kinds. MASTER FX alone (not for a step) creates its MasteringPanel.
    FxWindow(MainWindow& main, bool track, bool step = false);
    ~FxWindow() override;

    bool forTrack() const noexcept { return track_; }  // TRACK FX (or its step window)
    // A step window: the cell of pattern `pattern`, track `track`, step `step` (0 to 255).
    struct Cell {
        int pattern = -1, track = -1, step = -1;
    };
    const Cell& cell() const noexcept { return cell_; }
    // Step windows only: shows the effects that cell plays and opens; does nothing when the cell holds no Insert
    // (TRACK FX) or Send (MASTER FX) command.
    void openStep(int pattern, int track, int step);
    void show();  // opens in front and refreshes
    // Follows the parameters and the focused track (called by MainWindow::refresh).
    void refresh();
    // Deepest gain reduction of the compressor since the previous status (MainWindow::refreshEngineStatus).
    void refreshMeter(double reductionDb);
    // TRACK FX: the peaks before and after the focused track's effects since the previous status, and whether
    // an FX cell of the Piano Roll plays its own effects in their place now.
    void refreshLevels(double in, double out, bool cell);
    // MASTER FX: its In and Out levels, the reductions of its limiter and multiband, its analyser.
    void refreshMaster(const plugin::EngineStatus& t);
    // MASTER FX's pages: 0 Effects (the effects and the chain), 1 Mastering (MasteringPanel); preference
    // "masterFxPage".
    int page() const noexcept;
    void setPage(int page);  // MASTER FX only; saves the preference and refreshes
    const MasteringPanel* mastering() const noexcept { return mastering_.get(); }
    const LevelBar& inMeter() const noexcept { return in_; }
    const LevelBar& outMeter() const noexcept { return out_; }
    bool cellPlaying() const noexcept { return cellNow_; }
    // Compact: the frames of the effects that are off folded away (preference "fxCompact"; MASTER FX's
    // "masterFxCompact").
    bool compact() const noexcept;
    // The chain's note: the effects on, bypassed, solo, and an FX cell playing (tests).
    const std::string& chainNote() const noexcept { return chainNote_.text(); }
    // Presets and clipboard of an effect (b: an ymengine::FxBlock) or of the chain (-1), TRACK FX; in MASTER
    // FX, b a group of MasteringPanel (-1: the whole of Master FX), preference "masterFxPresets".
    void copyFx(int block);
    bool pasteFx();  // false: nothing to paste
    void savePreset(int block, const std::string& name);
    // A preset is its name and its block (an effect, or the chain: -1): two effects may each have a "Soft"
    // (77). kAnyBlock: the first of that name.
    static constexpr int kAnyBlock = -1000;
    bool loadPreset(const std::string& name, int block = kAnyBlock);  // false: none of that name
    void deletePreset(const std::string& name, int block = kAnyBlock);
    int presetBlock(const std::string& text) const;  // of a preset's JSON text
    std::vector<std::pair<std::string, int>> presets() const;  // name and block, in the order saved
    void setBypass(int block, bool on);  // TRACK FX: bypass of one ymengine::FxBlock (bit of FxParams::bypassMask)
    void setSolo(int block);  // TRACK FX: hear that block alone (not saved, no undo step); kFxNoSolo: none

    // Rectangle of a control (captures, tests): "fxWin"; the buttons of the effects "fxFilter" (the type of the
    // filter), "fxPhaser", "fxFlanger", "fxTape", "fxChorus", "fxReverb", "fxComp", the chorus mode "fxChorusMode";
    // their frames, the same ids with "Box" after them ("fxFilterBox", ...); MASTER FX's Send of the focused track
    // "fxSend", "fxSendv" and its frame "fxSendBox"; the sliders and their fields by the id of their row
    // ("fxCutoff", "fxCutoffv", ...; the envelope of a track's filter "fxEnv", "fxEnvA", "fxEnvD", "fxEnvS", "fxEnvR",
    // "fxKey"); the meter "fxGr", its label "fxGrLabel" and its value "fxGrValue"; the Sync buttons "fxPhaserSync", "fxFlangerSync", "fxChorusSync" and their
    // divisions "fxPhaserDiv", "fxFlangerDiv", "fxChorusDiv"; MASTER FX's Delay "fxDelay", "fxDelayBox",
    // "fxDelaySync", "fxDelayDiv", "fxDelayPing", "fxDelayTime", "fxDelayFeedback", "fxDelayHiCut", "fxDelayLevel";
    // TRACK FX's Echo "fxEcho", "fxEchoBox", "fxEchoDiv", "fxEchoTo", "fxEchoRep", "fxEchoDrop"; the Drive
    // "fxDist" (its type), "fxDistBox", "fxDistDrive", "fxDistTone", "fxDistMix"; the CHAIN frame "fxChainBox",
    // its places "fxChain1" to "fxChain8" and their On/Off "fxChainOn1" to "fxChainOn8", "fxBypass" and
    // "fxChainDefault". In TRACK FX,
    // these ids with a "t" before them ("tfxWin", "tfxCutoff"), those of its widgets too; slider, field and button take them without it. The step windows: "s" before the ids of
    // MASTER FX, "st" before those of TRACK FX.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // Widgets by the ids of rectOf without the prefix of the window (tests); nullptr if none. MASTER FX passes the ids
    // it does not know to its MasteringPanel.
    const gemui::Slider* slider(std::string_view id) const noexcept;
    const gemui::ValueField* field(std::string_view id) const noexcept;
    const gemui::Button* button(std::string_view id) const noexcept;
    const gemui::GroupBox* frame(std::string_view id) const noexcept;  // by the id of its button, or "fxSend"
    const ReductionMeter& meter() const noexcept { return gr_; }
    // The places of the CHAIN frame (kPlaces) and the effect at each, the first places() of them.
    int places() const noexcept;
    ChainOrder chainOrder() const noexcept;

    // Value of the parameter of a row of MASTER FX at a slider position and back (logarithmic rows: kLogPositions
    // positions).
    static double valueOfPosition(plugin::Global g, double pos) noexcept;
    static double positionOfValue(plugin::Global g, double v) noexcept;
    // The place being dragged onto another, -1 none; the place under the pointer, -1 none.
    int dragPlace() const noexcept { return dragPlace_; }
    int dropPlace() const noexcept { return dropPlace_; }
    void paintOver(gemui::Painter& p) override;  // the dotted outline of the place dragged

private:
    // A place of the Chain dragged onto another swaps their effects (Indus, 20/11/2026): the dotted outline
    // of the place follows the pointer, the place under it in reverse video; a click without moving keeps its menu.
    int dragPlace_ = -1, dropPlace_ = -1;
    gemui::Point dragGrab_, dragAt_;  // where the place was grabbed (from its corner), the pointer
    int placeAt(gemui::Point p) const;  // the place under p (its button), -1 none
    const ymengine::FxParams& chainFx() const noexcept;  // the effects of the B and S of the places
    void markDrop(int place);
    // One setting: its label, its slider (in the unit shown, or in kLogPositions positions for a logarithmic row) and
    // its value, typed in place. Described by kRowSpecs in the .cpp, indexed like rows_.
    struct Row {
        gemui::Label label;
        gemui::Slider slider;
        gemui::ValueField field;
    };
    void build();   // creates the frames, rows and buttons from the tables kBlockSpecs, kRowSpecs and kSyncSpecs
    void wire();    // connects them to the host parameters (MASTER FX) or to the TrackFx edited (fxBased)
    void layout();  // places the frames in columns, the CHAIN frame under them, and resizes the window
    bool blockOn(int b) const noexcept;     // effect b on in what the window shows
    bool blockShown(int b) const noexcept;  // the Delay: MASTER FX only, not for a step
    bool sendBlock(int b) const noexcept;   // MASTER FX: the Chorus and the Reverb, on the send bus
    bool rowShown(int row) const noexcept;  // the envelope of the filter: TRACK FX only
    bool rowFixed(int row) const noexcept;  // Rate and Depth of a chorus in a fixed mode
    double rowValue(int row) const noexcept;  // in the unit shown
    void setRow(int row, double v);           // v in the unit shown, snapped to the row's step and range
    void setSend(double v, bool undo);  // MASTER FX: the focused track's Send, 0 to 100
    // TRACK FX, or a step window: the settings are FxParams (fxShown), not host parameters.
    bool fxBased() const noexcept { return track_ || step_; }
    const ymengine::TrackFx& fxShown() const noexcept;
    void editTrack(const std::function<void(ymengine::TrackFx&)>& fn);
    void editFx(const std::function<void(ymengine::TrackFx&)>& fn);  // that of the track, or of the cell
    bool pullStep();         // the effects the cell plays; false when it no longer holds its Insert (Send)
    int sendValue() const;  // MASTER FX: the Send of the focused track, or that of the cell
    void filterMenu();
    void driveMenu();
    void chorusMenu();
    // The chain: a new order, a place's pop-up, the On/Off of an effect from its place, the Bypass; the
    // effects of the places in the default order, and of an effect of a place: its name, whether it is on, its
    // On/Off.
    void setChain(const ChainOrder& order);
    void placeMenu(int place);
    ChainOrder defaultChain() const noexcept;
    std::string chainName(uint8_t e) const;
    bool chainOn(uint8_t e) const noexcept;
    void switchChain(uint8_t e);
    void switchBlock(int b);  // b: a block of this window (0 the Filter... 8 the Drive, 9 the Gate... 13 the Width)
    std::vector<int> blockRows(int b) const;  // its rows, in their order (the Mix of the Filter and the Tape last)
    bool frameShown(int f) const noexcept;   // in the columns: shown, and on when Compact
    void showFrame(int f, bool on);
    void keyMenu();      // the key of the Compressor
    void presetsMenu();  // the chain's presets and clipboard
    void prompt(const std::string& message, std::function<void(const std::string&)> ok);
    std::string keyName() const;      // the Compressor's key: "Own" or the track's name
    bool bypassed() const noexcept;   // the whole chain's Bypass
    // Sync of the Phaser, the Flanger and the Chorus, s from 0 to kSyncs - 1: on, its division (an index of
    // kLfoDivisionTicks), whether its Sync can be set (its effect on, the chorus in Free), its menu of divisions.
    bool syncOn(int s) const noexcept;
    int syncDiv(int s) const noexcept;
    bool syncUsable(int s) const noexcept;
    void divMenu(int s);
    std::string text(int row, double v) const;  // a value with its row's decimals and unit
    // TRACK FX's Echo: the focused track's, a Sync Buzzer in 3 channels having none; a change is one
    // undo step of the track, in every voice mode.
    bool echoShown() const noexcept { return track_ && !step_; }
    void wireEcho();
    bool buzzer3() const noexcept;  // the focused track is a Sync Buzzer in 3 channels: no Echo
    const ymengine::TrackEcho& echo() const noexcept;  // the focused track's
    void editEcho(const std::function<void(ymengine::TrackEcho&)>& fn);
    std::string echoTarget(int target) const;  // the To track's name; "Same track" for -1 or a track out of range
    // A row's value to its slider position and back (identity for linear rows, kLogPositions for logarithmic ones).
    double rowPosition(int row, double v) const noexcept;
    double rowOfPosition(int row, double pos) const noexcept;

    MainWindow& m_;      // owner
    bool track_, step_;  // see the constructor
    std::string pre_;  // "t" before the ids of TRACK FX, "s" and "st" before those of the step windows
    Cell cell_;
    OkCancel okCancel_;
    // Step window: every cell of the pattern shown while the snapshot is kept, all put back by Cancel (review
    // 22/11/2026, R64).
    std::vector<Cell> cancelCells_;
    ymengine::TrackFx shown_;  // step window: the effects the cell plays (pullStep)
    bool stepFresh_ = false;  // step window: the slot of the drag in progress is made, its next moves change it
    std::array<gemui::GroupBox, kBlocks> frames_;  // one per effect
    std::array<gemui::Label, kBlocks> names_;      // "Type" for the Filter, the name of the effect for the others
    std::array<gemui::Button, kBlocks> on_;        // the Filter's: its type, a pop-up button
    gemui::Label labMode_{"Mode"}, labGr_{"Reduction"};
    gemui::Button mode_{"Free"};
    gemui::Label grText_{"0.0 dB"};
    ReductionMeter gr_;
    std::array<Row, kRows> rows_;
    // Sync (Indus, 04/11/2026 01:42): a Sync button after the On/Off one of the Phaser, the Flanger and the
    // Chorus; while it is on, a pop-up button of the division in place of the Rate slider and its value.
    std::array<gemui::Button, kSyncs> sync_, div_;
    // Sync a check box after its name (Indus, 23/11/2026 09:03, points 11 and 14; a button before).
    std::array<SwitchLabel, kSyncs> syncLab_{SwitchLabel{"Sync"}, SwitchLabel{"Sync"}, SwitchLabel{"Sync"},
                                             SwitchLabel{"Sync"}, SwitchLabel{"Sync"}};
    gemui::GroupBox sendFs_{"SEND", "(focused track)"};  // MASTER FX: the Send of the focused track
    Row send_;
    bool sendArmed_ = false;  // one undo step per drag, like the Mixer's
    // MASTER FX: Ping-pong of the Delay, under its On/Off and Sync.
    gemui::Label labPing_{"Ping-pong"};
    gemui::Button ping_{"Off"};
    // Ping-pong of the track's Delay, the key of the Compressor.
    gemui::Label labTPing_{"Ping-pong"}, labKey_{"Key"};
    gemui::Button tping_{"Off"}, key_;
    // TRACK FX: the Echo.
    gemui::GroupBox echoFs_{"ECHO", "(all modes)"};
    gemui::Label labEcho_{"Echo"}, labEchoDiv_{"Division"}, labEchoTo_{"To"};
    gemui::Button echoOn_{"Off"}, echoDiv_, echoTo_;
    Row echoRep_, echoDrop_;
    // The CHAIN frame: for each place its number, the pop-up of its effect and that effect's On/Off.
    gemui::GroupBox chainFs_{"CHAIN"};
    std::array<gemui::Label, kPlaces> placeNum_;
    std::array<gemui::Button, kPlaces> place_, placeOn_;
    gemui::Button bypass_{"Off"}, default_{"Default"};
    SwitchLabel labBypass_{"Bypass"};  // Bypass a check box after its name (points 12 and 15)
    // (TRACK FX): the bypass and the solo of each place's effect, Presets, Compact, the In and Out levels and
    // the chain's note.
    std::array<gemui::Button, kPlaces> placeB_, placeS_;
    gemui::Button presets_{"Presets"}, compact_{"Compact"};
    // (MASTER FX): the two pages, Mono, A/B (Compare), the Mastering page and the clipboard of its presets.
    std::array<gemui::Button, 2> pageBtn_{gemui::Button{"Effects"}, gemui::Button{"Mastering"}};
    gemui::Button mono_{"Mono"}, ab_{"A/B"};  // check boxes (Indus, 23/11/2026), named by labMono_ and labAb_
    SwitchLabel labMono_{"Mono"}, labAb_{"A/B"};
    std::unique_ptr<MasteringPanel> mastering_;
    std::string masterClip_;  // MASTER FX's clipboard: a preset's JSON text (MasteringPanel::presetText)
    bool masterTop() const noexcept { return !track_ && !step_; }  // the MASTER FX window itself, not a step one
    void showChain(bool on);  // shows or hides the CHAIN frame and its places (hidden on the Mastering page)
    gemui::Label labIn_{"In"}, labOut_{"Out"}, chainNote_, labCompact_{"Compact"};
    LevelBar in_, out_;
    bool cellNow_ = false;  // TRACK FX: an FX cell of the Piano Roll plays its own effects now (see refreshLevels)
    // The type the Filter and the Drive go back to when their place switches them on again.
    int shownFilter() const noexcept;
    int shownDrive() const noexcept;
    ymengine::FilterType lastFilter_ = ymengine::FilterType::Lp12;
    ymengine::DriveType lastDrive_ = ymengine::DriveType::Saturation;
    // The Filter's and the Drive's check boxes above their Type, the menus without Off (Indus, 15/11/2026 16:08):
    // 0 the Filter, 1 the Drive.
    std::array<gemui::Label, 2> labTypeOn_{gemui::Label{"Filter"}, gemui::Label{"Drive"}};
    std::array<gemui::Button, 2> typeOn_;
};

using MasterFxWindow = FxWindow;

}  // namespace stym::pluginui
