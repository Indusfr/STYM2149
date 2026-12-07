// STYM2149 — pluginui: the Mastering page of MASTER FX
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The additions to MASTER FX that Indus approved on 16/11/2026 (20:16), on a second page of the window, "Mastering",
// beside "Effects" (the effects and the CHAIN frame of before):
// - EQ (point 2): a low cut, a low shelf, two parametric mids and a high shelf.
// - MULTIBAND (point 3): a compressor in three bands (two crossovers; threshold, ratio and gain of each band; attack
//   and release), the gain reduction of each band.
// - WIDTH (point 4): the stereo width (M/S, 0 mono to 200 %) and Mono bass below a frequency.
// - LIMITER (point 1): the final limiter, its ceiling in dBTP (the peaks between two samples counted), lookahead and
//   release, its gain reduction (point 13).
// - RETURN (points 6 and 7): the level and the low and high cuts of what the send buses add (Chorus, Reverb, Delay,
//   Reverb B), the pre-delay of the Reverb and the ducking of the returns under the dry mix.
// - SEND B (point 8): the second send bus, a Reverb of its own, fed by the Send B of each track (that of the focused
//   track here).
// - ANALYSER (points 9 and 10): the spectrum of the output, the goniometer and the phase correlation.
// The stage plays in a fixed order after the inserts and the returns: EQ, Multiband, Width, Limiter. Each setting is a
// host parameter (automatable); greyed out in 3ch and 2x3ch like the rest of MASTER FX. Compact folds the frames of
// the stages that are off (preference "masterFxCompact", point 14).
#pragma once
#include <span>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gemui/Controls.h"
#include "plugincore/EngineStatus.h"
#include "plugincore/Parameters.h"
#include "pluginui/MasterFxWindow.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class MainWindow;

// The spectrum of the output (point 9): bars of a sixth of an octave from 20 Hz to 20 kHz, -90 to 0 dB, falling
// slowly, a line at the highest of the last two seconds.
class SpectrumView : public gemui::Widget {
public:
    static constexpr int kBands = 60;         // log-spaced bands, 20 Hz to 20 kHz (about a sixth of an octave each)
    static constexpr double kFloorDb = -90;   // bottom of the scale
    // The last kScopeSamples samples of the mono mix at `rate` Hz (EngineStatus::scope): one Hann-windowed FFT, the
    // strongest bin of each band, scaled so that a full-scale sine reads 0 dB. About 30 calls a second (message
    // thread); allocates the FFT buffer.
    // Fewer samples (a track's 128 points at 6 kHz): the window spans them, the FFT is padded with zeros.
    void push(std::span<const float> mono, uint32_t rate);
    // Stereo (the Player's on the STE, as its oscilloscope: Indus, 18/11/2026 05:30): left = mid − side and
    // right = mid + side (EngineStatus::scope and scopeSide), each in its half of the view, framed apart.
    void push(std::span<const float> mid, std::span<const float> side, uint32_t rate);
    void setStereo(bool on);
    bool stereo() const noexcept { return stereo_; }
    void clear();  // every band and hold at kFloorDb
    double bandDb(int b, int channel = 0) const noexcept { return level_[size_t(channel)][size_t(b)]; }  // kFloorDb..0
    // The centre frequency of band b.
    static double bandHz(int b) noexcept;
    void paint(gemui::Painter& p) override;

    // The EQ curve and the multiband compressor over the spectrum of MASTER FX (Indus, 20/11/2026 15:40, « A
    // et B avec les points d'EQ éditable à la souris. L'affichage de la courbe EQ et du compresseur multibande sont
    // optionnel »). Mono only (the Mastering page's spectrum). Mono look (A): the curve black with a white halo, its
    // points squares, the reduction of each band hatched down from the top, the crossovers dotted. Color look (B): the
    // spectrum tinted per band (blue, green, orange), the curve yellow with round points, the reduction a veil of the
    // band's tint from the top.
    struct Overlay {
        bool showEq = false, showMulti = false;  // the analyser's EQ and Multiband check boxes
        ymengine::MasterStripParams strip{};     // the EQ and the crossovers; drawn while their stage is on
        std::array<double, 3> reduction{};       // dB of reduction of each band, 0 or more
        bool operator==(const Overlay&) const = default;
    };
    void setOverlay(const Overlay& o);  // repaints on a change
    const Overlay& overlay() const noexcept { return ov_; }
    static constexpr double kEqRangeDb = 18;  // the curve's scale: ±18 dB over the height, 0 dB in the middle
    // The points of the curve: the low cut (its frequency only), the low shelf, the two mids and the high shelf.
    enum EqPoint { kLowCut, kLowShelf, kMid1, kMid2, kHighShelf, kEqPoints };
    bool eqShown() const noexcept;                     // the curve drawn: mono, EQ on and its check box on
    std::optional<gemui::Point> eqPoint(int k) const;  // where point k is drawn; none when not drawn
    double eqDb(double hz) const;                      // the gain of the EQ at hz (dB), as the strip plays it
    double hzAt(double x) const;                       // the frequency at x, 20 Hz to 20 kHz across the inside
    double dbAt(double y) const;                       // the gain at y on the curve's scale
    // A point grabbed (then moved to hz and db, db ignored for the low cut) and let go; the wheel over a mid moves
    // its Q by steps (up: narrower).
    std::function<void(int)> onEqGrab;
    std::function<void(int, double, double)> onEqMove;
    std::function<void()> onEqRelease;
    std::function<void(int, double)> onEqWheel;
    bool acceptsMouse() const noexcept override { return eqShown(); }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;
    int grabbed() const noexcept { return grabbed_; }

private:
    using Bands = std::array<double, kBands>;
    gemui::Rect inner() const noexcept;  // inside the frame
    int pointAt(gemui::Point p) const;   // the point under p, -1 none
    int xOf(double hz) const noexcept;
    int yOf(double db) const noexcept;
    void paintOverlay(gemui::Painter& p, gemui::Rect in) const;
    gemui::Color bandTint(int b) const;  // Color: the tint of a band of the multiband, 0 without one
    Overlay ov_;
    int grabbed_ = -1;
    void analyse(const std::vector<double>& x, uint32_t rate, int channel);
    void paintBands(gemui::Painter& p, gemui::Rect r, int channel) const;
    // The Color look: lit segments from green to red on black, and the hold.
    void paintSegments(gemui::Painter& p, gemui::Rect r, int channel) const;
    // dB shown (falls 1.5 dB a call) and the hold line (60 calls), for the left (or mono) then the right channel.
    // At the floor from the start (Indus, 04/12/2026 21:00, in a plugin that had played nothing yet, they were
    // at 0 dB, the analyser full to the top until a status came; the standalone's statuses brought them down at once).
    static constexpr Bands floorBands() {
        Bands b{};
        for (double& v : b) v = kFloorDb;
        return b;
    }
    std::array<Bands, 2> level_{floorBands(), floorBands()}, hold_{floorBands(), floorBands()};
    std::array<std::array<int, kBands>, 2> age_{};  // calls since each hold was set
    bool stereo_ = false;
};

// The goniometer (point 10): the last samples, the mid upwards and the side across (a mono sound a vertical line), and
// under it the phase correlation from -1 to +1.
class Goniometer : public gemui::Widget {
public:
    // The mid and side of the output's last samples (EngineStatus::scope and scopeSide): keeps the last kPoints to
    // draw, scales to a peak that decays slowly, and smooths the correlation over calls.
    void push(const std::array<float, plugin::kScopeSamples>& mid, const std::array<float, plugin::kScopeSamples>& side);
    void clear();
    double correlation() const noexcept { return corr_; }  // -1..+1, smoothed
    void paint(gemui::Painter& p) override;

private:
    static constexpr int kPoints = 512;  // samples drawn as dots (the newest of kScopeSamples)
    std::array<float, kPoints> mid_{}, side_{};
    double corr_ = 0, peak_ = 0;  // peak_: scale of the drawing, the highest |mid| or |side|, decaying 5 % a call
};

// The phase correlation as a bar from the centre (0): to the right towards +1 (mono), to the left towards -1.
class CorrelationBar : public gemui::Widget {
public:
    void set(double c);  // clamped to -1..+1; repaints on a visible change only
    double value() const noexcept { return c_; }
    void paint(gemui::Painter& p) override;

private:
    double c_ = 0;
};

// Not a window: the widgets of the Mastering page, added to MASTER FX's FxWindow (addTo) and shown, laid out and
// refreshed by it. Every item is a global host parameter, set through MainWindow::set; the Send B slider is a track
// parameter of the focused track. Message thread only.
class MasteringPanel {
public:
    explicit MasteringPanel(MainWindow& main);
    MasteringPanel(const MasteringPanel&) = delete;
    MasteringPanel& operator=(const MasteringPanel&) = delete;

    // The frames of the page; ids of their widgets "fxMeq", ... (rectOf).
    enum Frame { kEq, kMulti, kWidth, kLimiter, kReturn, kSendB, kAnalyser, kFrames };
    static constexpr int kItems = 46;  // the 47 parameters but Compare (the A/B button of the window)

    void addTo(gemui::Widget& window);  // adds every widget to the window, hidden (once, by FxWindow's build)
    void setShown(bool on);             // the Mastering page shown or not; refresh and refreshStatus skip it when not
    bool shown() const noexcept { return shown_; }
    void refresh();  // the values of the parameters
    // About 30 times a second: the reductions of the bands and of the limiter, the analyser.
    void refreshStatus(const plugin::EngineStatus& t);
    // Lays the frames out from (x, y), in four columns and the ANALYSER under them, at least `minW` wide (the columns
    // share what is left); returns its width and height. compact: the frames of the stages that are off folded.
    std::pair<double, double> layout(double x, double y, double minW, bool compact);
    bool frameShown(int f, bool compact) const noexcept;  // compact: only the frames whose stage is on

    // Rectangle of a widget, by id: the check boxes "fxMEq", "fxMEqLowCut", "fxMMulti", "fxMWidth", "fxMMonoBass",
    // "fxMLimiter", "fxReverbB"; the sliders by the id of their parameter with "fx" before it ("fxMEqLowHz",
    // "fxReturnLevel", ...) and their fields with "v" after it; the frames "fxMEqBox", "fxMultiBox", "fxMWidthBox",
    // "fxLimiterBox", "fxReturnBox", "fxSendBBox", "fxAnalyserBox"; "fxSendB" and "fxSendBv" (the focused track's
    // Send B); the meters "fxLimitGr", "fxBandGr1" to "fxBandGr3"; "fxSpectrum", "fxGonio", "fxCorrelation".
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // The outline of a stage's button being dragged to another place of the order, over the window.
    void paintOver(gemui::Painter& p) const;
    int orderDrag() const noexcept { return orderDrag_; }
    // Widgets by the same ids (tests); nullptr if none.
    const gemui::Slider* slider(std::string_view id) const noexcept;
    const gemui::ValueField* field(std::string_view id) const noexcept;
    const gemui::Button* button(std::string_view id) const noexcept;
    const SpectrumView& spectrum() const noexcept { return spectrum_; }
    const Goniometer& gonio() const noexcept { return gonio_; }
    const ReductionMeter& limiterMeter() const noexcept { return limitGr_; }
    const ReductionMeter& bandMeter(int b) const noexcept { return bandGr_[size_t(b)]; }

    // The presets of Master FX (point 12): the effects it can save one by one (their names, as the Presets menu shows
    // them) and their parameters; group -1, the whole of Master FX (the effects, the chain and its Bypass, the
    // mastering stage, the returns and Send B's bus).
    static int groups() noexcept;
    static std::string_view groupName(int group) noexcept;
    static std::vector<plugin::Global> groupParams(int group);
    // A preset: {"block": the name of its group or "all", "values": {id: value}}; applying it sets those parameters
    // (one gesture each) and ignores the unknown ones. The group of a preset's text: -1 for "all", -2 if not one.
    static std::string presetText(const plugin::ParamValues& values, int group);
    static int presetGroup(std::string_view text);
    bool applyPreset(std::string_view text);  // false in 3-channel modes or for a text that is not a preset

private:
    // One item: its label and either a check box (a stage's switch) or a slider with its value field.
    struct Row {
        gemui::Label label;
        gemui::Slider slider;
        gemui::ValueField field;
        gemui::Button check;
    };
    void build();  // sets each row up from kItemSpecs and the parameter's ParamSpec
    void wire();   // a check box toggles its parameter, a slider or a typed value sets it (inside a host gesture)
    bool live(int item) const noexcept;  // its stage on, 16 to 64 ch
    // A value to its slider position and back: identity, or 0..kLogPositions for a logarithmic parameter.
    double position(int item, double v) const noexcept;
    double ofPosition(int item, double pos) const noexcept;
    std::string text(int item, double v) const;  // with the item's decimals and unit
    void setItem(int item, double v);            // clamped to the parameter's spec
    void setSendB(double v, bool undo);          // the focused track's Send B; `undo`: push a mixer step first
    std::vector<gemui::Widget*> frameWidgets(int f);  // every widget of a frame, the frame first

    MainWindow& m_;
    bool shown_ = false;
    std::array<Row, kItems> rows_;  // one per item of kItemSpecs (MasteringPanel.cpp)
    std::array<gemui::GroupBox, kFrames> frames_;
    // EQ and MULTIBAND COMPRESSOR by band (Indus, 22/11/2026): the band's name on its first row, short
    // names after it, a grey dotted rule in the gap between two groups.
    std::array<gemui::Label, 7> labBand_{gemui::Label{"Low"},  gemui::Label{"Mid 1"}, gemui::Label{"Mid 2"},
                                         gemui::Label{"High"}, gemui::Label{"Low"},   gemui::Label{"Mid"},
                                         gemui::Label{"High"}};
    std::array<gemui::Label, 3> labGr_{gemui::Label{"GR"}, gemui::Label{"GR"}, gemui::Label{"GR"}};
    std::array<ReductionMeter, 3> bandGr_;
    std::array<DottedRule, 9> rules_;  // 5 in EQ, 4 in MULTIBAND COMPRESSOR
    gemui::Label labLimitGr_{"Reduction"};
    ReductionMeter limitGr_;
    Row sendB_;                // the focused track's Send B, in the SEND B frame
    bool sendBArmed_ = false;  // one undo step per drag
    SpectrumView spectrum_;
    // Under the spectrum: the EQ curve and the multiband shown over it, the preferences "analyserEq" and
    // "analyserMulti" (on by default).
    gemui::CheckBox showEq_{"EQ"}, showMulti_{"Multiband"};
    // The order of the stages (Indus, 20/11/2026): "Order", the EQ, Multiband and Width buttons in the order
    // they play, pop-up menus also swapped by a drag as the places of a Chain, then "> Limiter",
    // always last.
    gemui::Label orderLab_{"Order"}, limiterLast_{"> Limiter"};
    std::array<gemui::Label, 2> orderSep_{gemui::Label{">"}, gemui::Label{">"}};
    std::array<gemui::Button, 3> orderBtn_;
    int orderDrag_ = -1, orderDrop_ = -1;
    gemui::Point orderGrab_, orderAt_;
    void wireOrder();
    void setOrder(const std::array<uint8_t, 3>& order);  // in the state (global.strip.order), no undo step
    void updateOverlay();  // the spectrum's overlay from the parameters, the check boxes and the last reductions
    std::array<double, 3> reduction_{};
    void wireSpectrum();   // the points of the curve dragged: their parameters set inside one host gesture
    int eqDrag_ = -1;      // the point dragged
    Goniometer gonio_;
    CorrelationBar corr_;
};

}  // namespace stym::pluginui
