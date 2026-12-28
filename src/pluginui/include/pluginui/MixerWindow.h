// STYM2149 — pluginui: Mixer window (#mixWin of the prototype), level, pan, mute and solo of each track
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// One strip per track (.mstrip: label, oscilloscope, vertical fader and VU meter, pan, M, S) and the VU meters of
// the outputs (Out L, Out R; a single "Out" output in 3-channel mode, the ST is mono). In 3-channel mode, one strip
// per chip channel and one for the Digidrum (A, B, C, Digi; eight with two chips): faders inactive (the level comes
// from the 4-bit volume), no pan. Positions and sizes: the prototype's CSS boxes at 100 % (window at 110, 110, as
// wide as its strips or as the row of outputs). Placed or grown near the desktop's right or bottom edge, it moves
// back inside. The strips lie in a pane as wide as 16 strips of 32 channels at most: the 32 tracks
// scroll under a horizontal scroll bar, Indus's choice against the rule of no scroll bars, the Master and the
// outputs staying in place; the focused track's strip is scrolled into view when the window opens and when the focus
// changes.
//
// VU meters (drawMeters): 48 dB scale, peak hold that falls by 50 % of the height per second (2.5 % per message at
// 20 Hz in the prototype; here counted by the publications of the engine status), red #B00000 from 0.999.
// Oscilloscopes (drawScopes): 26 points taken from the last 128 of the track, y = 9 - v × 15.3.
//
// DMA strip: with the STE output chain only, after the track strips, in both modes (fader and pan
// active: parameters DMA Level, DMA Pan, DMA Mute, DMA Solo); its label opens the DMA window. In 3-channel mode, the
// DMA track can be stereo: Out L and Out R are then shown.
//
// A DMA track playing a stereo sample, then every DMA track (Indus, 30/10/2026 03:29-03:52):
// two oscilloscopes, two faders each with its meter, two values, two M and two S, the left side's then the right
// side's, then Mono and Link on rows of their own. Link: one Volume, M and S for both sides. The meters and
// oscilloscopes of the two sides are taken after the pan, as the outputs receive them. Mono: one fader, meter,
// oscilloscope, M and S, Link greyed; a stereo sample plays its two channels mixed. A Mono on the Master too, where
// the outputs are stereo: the outputs mixed, one Master, its Link greyed. The other generators are mono, in every
// mode: one fader, meter and oscilloscope, the pan and the send (16 to 64 channels), one M and one S, without Mono
// or Link (Indus, 30/10/2026 03:52 for the YM channels of the 3-channel modes, 31/10/2026 16:56 for the tracks of 16
// and 32 channels).
//
// Values (eighth DAW test, item 99): each fader's and pan's value under it, in the 6×6 font; a right click on
// any of the window's sliders opens a menu: Value... (typed) and Reset (the parameter's default). A click on a value
// types it in place, Enter confirms, Escape cancels (24/10/2026), as the Value... box does.
//
// Send (eighth DAW test, item 98): in 16 to 64 channels, under the pan, the level that each track sends to the
// delay (Edit > Effects), after its fader, with its value ("Send 35").
//
// PSG strips (Indus, 09/11/2026 02:56-02:57): in Multi-PSG, after the tracks of each PSG, a strip of its own
// with its level (0-100 %), M and S, host parameters, before the Master of the whole mix; an STE in stereo, L and R
// faders, balance and Link, as the Master (Indus, 04:01). Above the fader, the oscilloscope of the PSG (04:04): the
// sum of its tracks' after its level, an STE in stereo its two sides.
//
// Insert (Indus, 03/11/2026 19:36-19:38): under the Send, how much of the track goes through its TRACK FX
// ("Ins 100"), a setting of its sound; greyed while no block of them is on. FX under S opens them.
//
// The additions of Indus, 16/11/2026 16:46-16:47: in the Color look, each strip on a pale tint of its
// track's colour, its name in the full colour (1); Ctrl+click on S a solo of that track alone, Alt+click on M or S all
// the tracks, a press dragged along the row of M or S sets the others as the first (2); under each meter its highest
// peak in dB since a click on it, red from a clip until that click (3), the outputs' too; the faders' values in dB
// with the dB button, and on their tooltip at all times, the 4-bit volume of the 3-channel modes after the chip's
// table (4); a double click on a track's name renames it (5); narrower strips in 48 and 64 channels (7); the Send
// before or after the fader, in its menu (8); the loudness of the main output in LUFS (EBU R128: momentary,
// short-term, integrated since a click on it) under the outputs (9).
#pragma once
#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "gemui/Controls.h"
#include "gemui/Scroll.h"
#include "plugincore/Parameters.h"
#include "plugincore/EngineStatus.h"
#include "pluginui/Session.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;

// The small oscilloscope at the top of a strip: a 26 × 18 px canvas inside a 2 px line, redrawn from the points of
// the engine status; a click opens the track's big oscilloscope window (canvas.mscope, openScope).
class MiniScope : public gemui::Widget {
public:
    static constexpr int kW = 26, kH = 18;  // inner canvas, in pixels

    MiniScope();  // starts flat (no points)
    // Points of the track's oscilloscope, from the oldest to the newest, in -1..1 (full scale); any count, sampled
    // down to kW columns. Message thread.
    void setPoints(std::span<const float> points);

    std::function<void()> onClick;  // left press and release on the canvas

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override { pressed_ = false; }  // no click
    gemui::Pointer pointer() const noexcept override { return gemui::Pointer::Hand; }

private:
    Canvas canvas_{kW, kH};
    bool pressed_ = false;
};

// A level meter: vertical (7 × 96, on the strips) or horizontal (11 px high, the outputs); 2 px line, black fill
// from the bottom (the left), red #B00000 when clipping, 2 px peak-hold line (.vu, .vuh). It only draws the values it
// is given: MixerWindow::refreshEngineStatus computes them.
class VuMeter : public gemui::Widget {
public:
    static constexpr gemui::Color kClip = gemui::rgb(0xB0, 0x00, 0x00);  // fill colour once the peak reaches 0.999

    explicit VuMeter(bool horizontal = false) : horizontal_(horizontal) {}
    // Height (width) of the fill and of the peak hold, in % of the inside; peak hold hidden at 1 % and below.
    void setLevel(double fill, double hold, bool clip);
    double fill() const noexcept { return fill_; }
    double hold() const noexcept { return hold_; }
    bool clip() const noexcept { return clip_; }
    // A click on it (the outputs' bars, to the needles); none on the strips' meters.
    std::function<void()> onClick;

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return bool(onClick); }
    void mouseDown(const gemui::MouseEvent& e) override {
        if (e.button == gemui::MouseButton::Left && onClick) onClick();
    }

private:
    bool horizontal_;
    double fill_ = 0, hold_ = 0;
    bool clip_ = false;
};

// A needle VU meter of an output (Indus, 23/11/2026; Settings > Mixer output): the dial of the reduction
// meter (paintNeedleDial), its needle over -30 to 0 dBFS of the peak, as far as the amplitude (a VU meter's scale),
// marked -20, -10, -6, -3 and 0, red from -3 dB; it rises and falls as a VU meter's (about 300 ms), a mark at the
// highest of the last second, the output's name in a corner.
class OutNeedle : public gemui::Widget {
public:
    static constexpr int kW = 110, kH = 56;  // as the needle of the reduction meters
    static constexpr double kFloorDb = -30;
    explicit OutNeedle(std::string name) : name_(std::move(name)) {}
    void setName(std::string name);
    // Highest peak since the previous call (1: full scale), about 30 calls a second.
    void push(double peak);
    void reset();
    double levelDb() const noexcept { return level_; }
    // Where `db` falls along the arc, 0 (kFloorDb and below, left) to 1 (0 dB and above, right).
    static double place(double db) noexcept;
    // A click on it: back to the bars, as the reduction meters switch.
    std::function<void()> onClick;
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return bool(onClick); }
    void mouseDown(const gemui::MouseEvent& e) override {
        if (e.button == gemui::MouseButton::Left && onClick) onClick();
    }

private:
    std::string name_;
    double level_ = kFloorDb, hold_ = kFloorDb;
    int holdAge_ = 0;
};

// The pan (or balance) slider, -100..100: a double click puts it back in the centre. Without the arrows of the
// other horizontal sliders (input.pfader).
class PanSlider : public gemui::Slider {
public:
    PanSlider() { setArrows(false); }

    std::function<void()> onDoubleClick;  // called on a double click while enabled; the owner sets the value to 0
    void mouseDoubleClick(const gemui::MouseEvent&) override {
        if (enabled() && onDoubleClick) onDoubleClick();
    }
};

// M and S of a strip: acts at the press, with its modifiers, and reports the moves of the press so that a
// drag along the row sets the other tracks' as the first. A click without the mouse (MIDI learn) is onClick.
class MixButton : public gemui::Button {
public:
    explicit MixButton(std::string text) : gemui::Button(std::move(text)) {}
    // Left press while enabled, with its modifiers; when set, the normal click (onClick) does not fire for the mouse.
    std::function<void(gemui::Modifiers)> onPress;
    // Each drag of that press, in desktop coordinates.
    std::function<void(gemui::Point)> onSweep;
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;

private:
    bool pressing_ = false;
};

// The highest peak of a meter in dB since a click on it, on red from a clip until that click.
class PeakBox : public gemui::Widget {
public:
    void set(double db, bool clip);  // db: -1000 for "nothing yet" (shown "-inf"); repaints on a change only
    double db() const noexcept { return db_; }
    bool clip() const noexcept { return clip_; }
    std::string text() const;  // as MixerWindow::dbText
    std::function<void(gemui::Modifiers)> onReset;  // a left click; Alt resets every strip's peak
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    gemui::Pointer pointer() const noexcept override { return gemui::Pointer::Hand; }

private:
    double db_ = -1000;
    bool clip_ = false;
};

// The ground of a strip in its track's colour, paled.
// The rule between two strips (Indus, 24/11/2026 04:47), as the Sequencer window's between its tracks: in the
// Color look an engraved line, a dark one beside a light one; in the Mono look a grey line.
class StripRule : public gemui::Widget {
public:
    void paint(gemui::Painter& p) override;
};

class StripBack : public gemui::Widget {
public:
    void setColor(gemui::Color c) {
        if (c == c_) return;
        c_ = c;
        repaint();
    }
    gemui::Color color() const noexcept { return c_; }
    void paint(gemui::Painter& p) override { p.fill(bounds(), c_); }

private:
    gemui::Color c_ = 0;
};

// The Mixer window, a member of MainWindow (message thread). Its kTracks strips always exist; layout() shows the
// first strips() of them. Every control writes a host parameter through MainWindow::set (or, for the Insert, the
// track's sound in NonParamState); refresh() reads them back, so the window holds no state of its own besides the
// meters' peak holds and the dB preference.
class MixerWindow : public gemui::FloatWindow {
public:
    static constexpr int kX = 110, kY = 110;  // opening position on the desktop, in pixels (#mixWin: left 110, top 110)
    static constexpr double kVuDb = 48;       // VU_DB: range of the meters in dB, from -48 dB to 0 dB

    explicit MixerWindow(MainWindow& main);

    // Opens the window in front of the others (openMixer): strips rebuilt, peak holds at zero.
    void show();
    // The track shows two sides (stereo): its Scope window two oscilloscopes, one otherwise.
    bool trackStereo(int track) const noexcept { return stereo(track); }
    // The Master's oscilloscopes, on its strip and in its Scope window (Indus, 05/12/2026 15:57): two
    // sides with two Masters, otherwise their mean; the points of the main output, left in `l`, right in `r`.
    bool masterStereo() const noexcept;
    using ScopePoints = std::array<float, plugin::kTrackScopePoints>;
    static void masterPoints(const plugin::EngineStatus& t, bool sides, ScopePoints& l, ScopePoints& r) noexcept;
    // Track t's fader from elsewhere (the Session's Level row): its value (Level, or the Volume of a chip
    // channel in 3 channels, as the strip's fader), a change of it with one undo step when `undo`, and its default;
    // all three in % of the parameter's range.
    int faderValue(int t) const noexcept;
    void setFader(int t, double v, bool undo);
    int faderDefault(int t) const noexcept;
    // The menu of track t's fader (Value..., Reset) at `at`, from the Session, the Tracker or the Sequencer window's
    // volume slider (Indus, 21/11/2026 05:13): the Mixer's own, the fader brought up to date first.
    void faderMenu(int t, gemui::Point at);
    // Re-reads the parameters (faders, pans, sends, M/S, Link, Mono, the PSG strips and the Masters), the track names
    // and colours, then lays the strips out again. Called by MainWindow::refresh after any change of parameters or
    // state; does nothing while closed.
    void refresh();
    // Called by MainWindow::refreshEngineStatus for every status read (about 30 Hz): counts the publications even
    // while closed (so the peak holds fall by elapsed time), then, open, updates meters, peaks, oscilloscopes and the
    // LUFS line.
    void refreshEngineStatus(const plugin::EngineStatus& t);

    // Rectangle of a control by the prototype's id (captures, tests): "mixWin", "mixFad3", "mixPan3", "vuhL",
    // "vuhR"; "mixLab3", "mixScope3", "mixVu3", "mixMute3", "mixSolo3" for the other elements of the fourth strip;
    // with two sides, "mixScopeR3" and "mixVuR3" for the right side's, "mixFadR3", "mixFadRVal3",
    // "mixMuteR3", "mixSoloR3" and "mixLink3", "mixMono3";
    // "mixSep", "mixMasterLab", "mixMaster" for the Master fader; with two Masters, "mixMaster2", "mixLink",
    // the labels "mixMaster1Lab" / "mixMaster2Lab" and, with stereo outputs, "mixMasterPan" and
    // "mixMasterMono"; "mixMasterArea":
    // all of them. Values: "mixFadVal3", "mixPanVal3", "mixMasterVal", "mixMaster2Val", "mixMasterPanVal".
    // Send of the delay: "mixSend3", "mixSendVal3"; Insert: "mixIns3", "mixInsVal3"; FX:
    // "mixFx3", "mixMasterFx". "mixStrips": the pane of the strips. PSG strips, from 0:
    // "mixPsgLab0", "mixPsg0" (its fader), "mixPsgVal0", "mixPsgMute0", "mixPsgSolo0", "mixPsgRule0"; an STE's
    // "mixPsgR0", "mixPsgRVal0", "mixPsgPan0", "mixPsgPanVal0", "mixPsgLink0"; "mixPsgOut0";
    // "mixPsgScope0", "mixPsgScopeR0".
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // Whether a button is lit (tests): "mixLink", "mixMasterMono", "mixLink3", "mixMono3".
    bool lit(std::string_view id) const;
    // Text of a value (tests): the ids of rectOf ending in "Val".
    std::string valueText(std::string_view id) const;
    // Its field, typed in place (tests).
    const gemui::ValueField* field(std::string_view id) const { return valueField(id); }
    // VU meter of a strip, of the left (-1) or right (-2) output (tests); `right`: the right side's of a stereo
    // sample.
    const VuMeter& meter(int strip, bool right = false) const noexcept;
    // VU meter and peak of the strip of PSG k in Multi-PSG (tests); `right`: an STE's right side.
    const VuMeter& psgMeter(int k, bool right = false) const noexcept;
    const PeakBox& psgPeak(int k, bool right = false) const noexcept;
    // Needle VU meter of the left (0) or right (1) output (tests).
    const OutNeedle& needle(int k) const noexcept { return outNeedle_[size_t(std::clamp(k, 0, 1))]; }
    // A Master slider (tests): "mixMaster", "mixMaster2", "mixMasterPan".
    const gemui::Slider* slider(std::string_view id) const noexcept;
    bool stereoOut() const noexcept;  // Out L and Out R (the main oscilloscope's stereo)
    // The pane of the strips: scrolled by its bar, the wheel with Shift, or reveal().
    gemui::ScrollPane& stripPane() noexcept { return pane_; }
    gemui::ScrollBar& edgeHBarWidget() noexcept { return hbar_; }  // the window's edge bars
    gemui::ScrollBar& edgeVBarWidget() noexcept { return vbar_; }
    // Scrolls the strips so that the strip of `track` shows whole.
    void reveal(int track);
    // The tracks the controllers' faders drive, in a red frame as the Session's (Indus, 13/12/2026 23:52, « un
    // cadre rouge qui montre quelles sont les pistes gérées par le contrôleur »), and the Master when one drives it;
    // dotted black in Mono. ctrlFrame(): the frame of the tracks, the Master's (tests; empty: none).
    void paintOver(gemui::Painter& p) override;
    std::pair<gemui::Rect, gemui::Rect> ctrlFrame() const;

    // Peak amplitude (1 = full scale) -> height of a meter in %, linear in dB over kVuDb (vuPct).
    static double vuPct(double amplitude) noexcept;
    // Fader values in dB: the dB button; a level 0-100 or a 4-bit volume of the 3-channel modes in dB.
    bool dbValues() const noexcept { return dbValues_; }
    void setDbValues(bool on);  // also saved as the host preference "mixDb"
    static double levelDb(double level) noexcept;  // level 0-100 (100 = 0 dB); -1000 for 0
    // A 4-bit volume 0-15 in dB through the chip's mixing table; -1000 for silence.
    static double volumeDb(int volume) noexcept;
    static std::string dbText(double db);           // "-inf" at -100 dB and below, one decimal under 10 dB
    // The peaks under the meters: strip -1 and -2 the outputs; reset all with `all`.
    const PeakBox& peakBox(int strip, bool right = false) const noexcept;
    void resetPeaks(int strip, bool all);
    // The Master's LUFS line.
    std::string loudnessText() const { return lufs_.text(); }
    bool narrow() const noexcept;  // narrower strips: 48 and 64 channels

private:
    // One track's strip (.mstrip). The fader is the track's Level (0-100), or its 4-bit Volume (0-15) for a chip
    // channel in 3-channel mode.
    // Two sides: two oscilloscopes and two meters, the left side's (scope, vu) and the right side's
    // (scopeR, vuR); the right side's fader, value, M and S, and Link; Mono above Link.
    struct Strip {
        gemui::Button label;
        MiniScope scope, scopeR;
        gemui::Slider fader, faderR;
        VuMeter vu, vuR;
        PanSlider pan;
        gemui::Slider send;
        gemui::Slider ins;               // Insert of the track's effects
        gemui::ValueField faderVal, faderRVal, panVal, sendVal, insVal;  // typed in place
        MixButton mute{"M"}, solo{"S"}, muteR{"M"}, soloR{"S"};
        gemui::Button mono{"Mono"}, link{"Link"};
        PeakBox peak, peakR;  // under the meters
        StripBack back;       // its colour
        StripRule sep;        // before it, from the strip at its left
        gemui::Button fx{"FX"};  // the track's TRACK FX, under S
        double hold = 0, holdR = 0;  // peak hold of the meters, in % of their height
        bool stereo = false;  // two sides shown
        bool sided = false;   // a DMA track: Mono and Link shown
        // fArm, pArm: one undo step per drag
        bool faderArmed = false, faderRArmed = false, panArmed = false, sendArmed = false, insArmed = false;
    };

    // The strip of a PSG in Multi-PSG: its level, value, M and S; a rule after it, before the next PSG. An
    // STE where the outputs are stereo: L and R faders, the balance and Link, as the Master's.
    struct PsgStrip {
        gemui::Label label;
        gemui::Slider fader, fader2;
        gemui::ValueField val, val2, panVal;
        PanSlider pan;
        MiniScope scope, scopeR;  // the sum of its tracks, after its level; an STE's left and right sides
        VuMeter vu, vuR;          // its level, beside its faders (Indus, 25/11/2026)
        PeakBox peak, peakR;      // under its values, as a track's
        double hold = 0, holdR = 0;
        bool stereoWas = false;  // psgStereo at the last refresh: a change resets its meters (C-12)
        gemui::Button mute{"M"}, solo{"S"}, link{"Link"};
        gemui::Button out{"L+R"};  // the side of the stereo Master it goes to
        gemui::Button ym{"Mono"};  // its YM voices in stereo, per PSG
        PanSlider width;           // their width in ABC or ACB, under it
        gemui::ValueField widthVal;
        Rule rule;
    };
    bool psgStereo(int k) const noexcept;  // PSG k an STE with stereo outputs
    // Sample Mix YM: the first chip's voices play the mix of its sample tracks, so those tracks' peaks and
    // oscilloscopes are already in those of its channels (C-1).
    bool mixesSamplesIntoYm() const noexcept;

    void build();  // creates and styles the widgets (once, from the constructor)
    void wire();   // connects every control to its parameter, undo step and menus (once)
    int psgStrips() const noexcept;           // PSG strips shown: the chips of Multi-PSG, none otherwise
    int psgOfStrip(int track) const noexcept;  // the PSG whose block of tracks ends at this strip, or -1
    // Places every widget for the current mode and number of tracks and resizes the window to its content.
    void layout();
    int strips() const noexcept;  // strips shown: the number of tracks of the mode (NVOICES)
    friend class SessionWindow;  // M and S of its columns
    friend class SurfaceLink;    // M and S of a Mackie Control surface
    friend class SeqWindow;      // M and S of the Piano Roll
    friend class TrackerWindow;  // the same on the Tracker's transport row
    friend class MainWindow;     // M and S of the controllers' track buttons by bank
    void pushUndo();              // pushes one mixer step (UndoEntry::Kind::Mix) before a change (pushMixUndo)
    void pushTrackUndo(int track);  // fader of a chip channel: its Volume, a setting of the track
    void setInsert(int track, double percent);  // the Insert, a setting of the track's sound
    double insertOf(int track) const noexcept;  // in percent
    bool insertLive(int track) const noexcept;  // a block of the track's effects on
    void toggle(int track, plugin::Track field);  // flips a 0/1 track parameter (M, S, Mono...) with one undo step
    // M or S pressed: Ctrl on S a solo alone, Alt all the tracks, otherwise this one and a sweep.
    void pressMs(int track, plugin::Track field, gemui::Modifiers mods);
    void sweepMs(gemui::Point p);
    void sendMenu(int track, gemui::Point at);         // right click on a Send: Value..., Reset, Before the fader
    std::string faderTip(int track, bool right) const;  // the fader's tooltip, with its value in dB
    bool twoMasters() const noexcept;          // two Master faders: stereo outputs (left, right), or one per chip
    bool panned(int track) const noexcept;     // pan and fader: 32-channel mode, or DMA track in 3-channel mode
    bool sided(int track) const noexcept;      // a DMA track: two sides unless Mono, Mono and Link
    bool stereo(int track) const noexcept;     // two sides: a DMA track without Mono
    bool masterMono() const noexcept;          // the Master's Mono, where the outputs are stereo
    bool ymStereoOn() const noexcept;          // the YM voices in stereo, Authentic 3ch: on the Master
    bool monoButton() const noexcept;          // the Master's Mono shown: stereo outputs but for the YM's
    void ymStereoMenu(int chip, gemui::Widget& anchor);  // Mono, ABC, ACB and the width of a PSG
    void setMaster(bool right, double v);       // a Master fader, both with Link
    void setRight(int track, double v);         // the right side's fader of a stereo sample, both with Link
    // Right click on a slider: Value... and Reset, applied like a move of the slider (its undo step); `param`
    // gives the default.
    void sliderMenu(gemui::Slider& s, gemui::Point at, std::string name, std::function<int()> param,
                    std::function<void(double)> apply);
    void sliderMenu(gemui::Slider& s, gemui::Point at, std::string name, double def, std::function<void(double)> apply);
    // The Value... box: asks for a number, rounded and clamped to the slider's range, applied through `apply`.
    void typeValue(gemui::Slider& s, const std::string& name, std::function<void(double)> apply);
    // A value under its slider typed in place: through `apply`, like Value....
    static void typeUnder(gemui::ValueField& f, gemui::Slider& s, std::function<void(double)> apply);
    const gemui::ValueField* valueField(std::string_view id) const;  // by the ids of rectOf ending in "Val"

    MainWindow& m_;  // owner; the window lives as long as it
    gemui::ScrollPane pane_;  // the strips
    // GEM's bars on the window's edges (Indus, 22/11 and 23/11/2026): the bottom one scrolls the strips, the
    // right one stays grey (the window is never lower than its content).
    static constexpr int kBarW = gemui::TitleBar::kBox;
    gemui::ScrollBar vbar_, hbar_;
    std::array<Strip, plugin::kTracks> strips_;
    std::array<PsgStrip, ymengine::kMaxChips> psgs_;
    // Left edge and width of each strip shown in the pane's content, set by layout() (reveal).
    std::array<double, plugin::kTracks> stripX_{}, stripW_{};
    int revealed_ = -1;  // focused track last scrolled into view
    Rule masterSep_;  // Master fader set apart from the tracks (sixth DAW test, item 78)
    // A horizontal rule under the strips and the Master, below their buttons, over the outputs (Indus, 24/11/2026
    // 03:53 and 04:09).
    Rule stripsRule_;
    gemui::Label masterLab_{"Master"};
    gemui::Slider master_;
    // Two Masters (seventh DAW test, item 83): with stereo outputs, left (master_) and right faders and the
    // balance; in 2x3 channels, chip 1 (master_) and chip 2 faders, without balance; Link.
    gemui::Label master1Lab_{"L", 11}, master2Lab_{"R", 11};
    gemui::Slider master2_;
    PanSlider masterPan_;
    gemui::ValueField masterVal_, master2Val_, masterPanVal_;
    gemui::Button link_{"Link"};
    gemui::Button masterMono_{"Mono"};
    gemui::Button masterFx_{"FX"};      // opens MASTER FX, on the row of the tracks' FX
    // The YM voices in stereo, 3-channel modes (Indus, 05/12/2026 16:03-16:07): Mono, ABC or ACB and the
    // width, a menu; on the ST, ABC or ACB gives the Master two faders.
    gemui::Button ymStereo_{"Mono"};
    // Their width in ABC or ACB (Indus, 06/12/2026 05:07): a slider under the Master, rather than a menu.
    PanSlider ymWidth_;
    gemui::ValueField ymWidthVal_;
    void setYmWidth(int chip, double v);  // ymWidth of PSG `chip` (0: Authentic 3ch's), without an undo step
    gemui::Label outLab_{"Out L"}, outRLab_{"Out R"};
    VuMeter outL_{true}, outR_{true};
    std::array<VuMeter, 2> masterVu_;  // the Master's meters beside its faders (Indus, 24/11/2026)
    // The Master's oscilloscopes over its faders, as a strip's (Indus, 02/12/2026): the outputs, left and
    // right, or one where they are mono or mixed to mono.
    std::array<MiniScope, 2> masterScope_;
    std::array<double, 2> outHold_{};  // peak holds of Out L and Out R, in %
    std::array<PeakBox, 2> outPeak_;
    std::array<OutNeedle, 2> outNeedle_{OutNeedle{"L"}, OutNeedle{"R"}};
    gemui::Button lufs_{"LUFS"}, db_{"dB"};
    SwitchLabel labDb_{"dB"};  // the dB check box's name (Indus, 22/11/2026)
    bool dbValues_ = false;
    bool sweeping_ = false;  // a press of M or S dragged along its row
    plugin::Track sweepField_ = plugin::Track::Mute;
    bool sweepRight_ = false;
    float sweepValue_ = 0;
    uint64_t serial_ = 0;  // last engine status read
    bool mode3_ = false;   // 3-channel mode at the last refresh (a change resets the meters)
    int shown_ = -1;       // strips placed by the last layout
    // Levels of the PSG strips of Multi-PSG, read from the parameters by refresh() (C-11): every change of a
    // parameter reaches refresh() (MainWindow::set and MainWindow::tick), so refreshEngineStatus, called about 30
    // times a second, never maps the whole GlobalParams again.
    std::array<float, ymengine::kMaxChips> psgGain_{}, psgGainR_{};
    // Resizable (Indus, 23/11/2026): the size asked by the size box or the full box (0: the content's), the
    // smallest size of the content and its height with the faders at kRowH, from the last layout.
    int userW_ = 0, userH_ = 0;
    double lastOther_ = 0;  // the Master's column and margins at the last layout
    int minW_ = 0, natH_ = 0;
    int maxW_ = 0;  // all the strips shown: no wider
    std::string stripsPref_;  // Settings > Mixer strips at the last layout: a change fits the window again
    bool relayout_ = false;  // laid out again inside layout()
    bool fullWas_ = false;   // the full box on: the size asked before it in savedW_, savedH_
    int savedW_ = 0, savedH_ = 0;
    int minWidth() const override { return minW_ > 0 ? minW_ : bounds().w; }
    int minHeight() const override { return natH_ > 0 ? natH_ : bounds().h; }
    int maxWidth() const override { return maxW_ > 0 ? std::max(maxW_, minWidth()) : 1 << 30; }
};

}  // namespace stym::pluginui
