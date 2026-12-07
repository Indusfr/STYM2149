// STYM2149 — pluginui: LFO of the focused track (sixth DAW test, item 59), a part of the Modulation window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A STYM2149 addition (the prototype has none), below the settings of the sequences, under a rule: On / Off, shape
// and target (menus), Sync (rate in Hz, or one cycle per division of the tempo), rate and depth (sliders, the values
// typed too). The rate slider is logarithmic in Hz (0.1 to 20); with Sync, a menu button takes its place and picks a
// division (4/1 to 1/64, ninth DAW test, item 119). The depth is in the unit of the target, and keeps its share
// of the range when the target changes. Each setting is one undo step of the track; nothing applies on a percussion
// track; a target that moves nothing on the track (Pan in 3 channels, Volume of a Sync Buzzer...) is greyed in the
// menu, and if chosen before, greys the other settings (item 120). Off, only "LFO" and its button show.
// Two LFOs per sound (Indus, 03/11/2026 01:50), each in a block of its own, "LFO 1" above "LFO 2" (21:44):
// the window holds two panels. Phase, after the shape: where the cycle starts, typed in degrees. LFO 2
// can also move the rate or the depth of LFO 1 (21:46): two more entries of its To menu.
#pragma once
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "pluginui/Layout.h"
#include "pluginui/Widgets.h"
#include "ymengine/Params.h"

namespace stym::pluginui {

class MainWindow;

// Not a window: a group of widgets that the Modulation window holds, adds to itself (addTo) and places (layout), on
// the message thread. The LFO lives in the focused track's patch (TrackPatch::lfo, lfo2) in MainWindow's
// non-automatable state; every edit goes through MainWindow::editPatch.
class LfoPanel {
public:
    // which: 0 for LFO 1, 1 for LFO 2.
    LfoPanel(MainWindow& main, int which);
    LfoPanel(const LfoPanel&) = delete;
    LfoPanel& operator=(const LfoPanel&) = delete;

    // Adds the widgets to the window that holds them (once).
    void addTo(gemui::Widget& window);
    // Values of the focused track (the window's refresh).
    void refresh();
    // Places a rule from edge to edge of the content (x - pad to x + width + pad), then the LFO, from `y` down;
    // returns its bottom.
    double layout(double x, double y, double width, double pad);

    // Its LFO: 0 (LFO 1) or 1 (LFO 2).
    int which() const noexcept { return which_; }

    // Rectangle of an element (captures, tests): "lfoOn", "lfoShape", "lfoTo", "lfoSync", "lfoRetrig", "lfoRate",
    // "lfoDepth", the division "lfoDiv"; the typed values "lfoRateV", "lfoDepthV", "lfoPhaseV". Those of LFO 2 start
    // with "lfo2" ("lfo2On", "lfo2To"...); nullopt for an id of the other panel.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // Slider of a setting (tests): "lfoRate", "lfoDepth" ("lfo2Rate", "lfo2Depth").
    const gemui::Slider* slider(std::string_view id) const noexcept;
    // Button of a setting (tests): "lfoOn", "lfoSync", "lfoRetrig", "lfoTo", "lfoDiv" ("lfo2On"...).
    const gemui::Button* button(std::string_view id) const noexcept;

    // Slider position of a rate in Hz and back (logarithmic, 0 to kRatePositions), division labels, depth shown.
    // Rates: two decimals below 1 Hz, one above. Divisions: index of ymengine::kLfoDivisionTicks, "4/1" to "1/64".
    // Depth: a bare number for volume and noise period steps, "c" for cents, "%" for pan.
    static constexpr int kRatePositions = 200;  // positions of the rate slider from kLfoMinHz to kLfoMaxHz
    static double rateOfPosition(int pos) noexcept;
    static int positionOfRate(double hz) noexcept;
    static std::string rateText(double hz);
    static std::string divisionText(int division);
    // Start phase shown in whole degrees, 0 to 359, and the turns of a typed number of degrees.
    static std::string phaseText(double turns);
    static double phaseOfDegrees(double degrees) noexcept;  // rounded to a degree, wrapped to 0..1 turn
    static std::string depthText(ymengine::LfoTarget target, double depth);  // rounded, with depthUnit
    // "", "c" or "%" (out of the reverse video); % for the pan and for the rate and the depth of LFO 1.
    static std::string depthUnit(ymengine::LfoTarget target);
    // Typed division ("1/8T", any case) or -1.
    static int divisionOf(std::string_view text);
    // Why a target moves nothing on the focused track (its generator, its source, the mode; LFO 1 off for its rate and
    // depth), empty if it applies.
    std::string whyOff(ymengine::LfoTarget target) const;
    // Why an effect of Track FX cannot be moved (it is off on the focused track), empty if it can.
    std::string fxBlockWhy(ymengine::FxBlock block) const;
    // "Flanger Rate": the name of a setting of kFxMods, its effect first.
    static std::string fxModName(int mod);

    // Drawing of a shape, 36 × 16 like the envelope shapes of Shape R13: two cycles (seventh DAW test, item 90);
    // a pointed triangle, a round sine (ninth DAW test, item 118).
    static const gemui::Bitmap& shapeIcon(ymengine::LfoShape shape) noexcept;

private:
    void build();  // ranges, tooltips, the "LFO 1" / "LFO 2" label
    void wire();   // every control to edit(); sliders apply at each move, one undo step per gesture
    const ymengine::TrackLfo& lfo() const noexcept;  // the focused track's LFO, as MainWindow last read it
    // Changes it (MainWindow::editPatch: nothing on a percussion track, one undo step of the track).
    void edit(const std::function<void(ymengine::TrackLfo&)>& fn);
    void shapeMenu();     // the shapes, each with its drawing
    // The targets (LFO 2 also LFO 1's rate and depth); Track FX as a submenu of effects and their settings; a target
    // that moves nothing greyed with its reason. A new target keeps the depth's share of its range.
    void targetMenu();
    void divisionMenu();  // the tempo divisions, with Sync on
    // The part of an id of this panel after its prefix ("On" of "lfoOn", or of "lfo2On" for LFO 2), empty for an id of
    // the other panel.
    std::string_view ownId(std::string_view id) const noexcept;

    MainWindow& m_;      // owner of the state; the Modulation window owns the panel
    const int which_;    // 0: LFO 1, 1: LFO 2
    Rule sep_;           // the rule above the panel
    gemui::Label labLfo_{"LFO", 14}, labShape_{"Shape", 14}, labTo_{"To", 14}, labRate_{"Rate", 14},
        labDepth_{"Depth", 14}, labPhase_{"Phase", 14};
    gemui::Button on_{"Off"}, sync_{"Sync"}, retrig_{"Retrig"}, shape_, to_{"Volume"};  // shape: a drawing
    gemui::Button div_{"1/4"};  // with Sync, in place of the rate slider
    SwitchLabel labSync_{"Sync", 14}, labRetrig_{"Retrig", 14};  // their names, before their check boxes
    gemui::Slider rate_, depth_;
    gemui::ValueField ratev_, depthv_;
    gemui::ValueField phasev_;  // start phase in degrees, typed
};

}  // namespace stym::pluginui
