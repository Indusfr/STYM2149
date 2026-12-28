// STYM2149 — pluginui: LFO of the focused track (sixth DAW test, item 59), a part of the Modulation window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/LfoPanel.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <vector>

#include "pluginui/Layout.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Font;
using gemui::MenuItem;
using gemui::Rect;
using plugin::Track;
using ymengine::Generator;
using ymengine::LfoShape;
using ymengine::LfoTarget;
using ymengine::TrackLfo;

namespace {

constexpr double kGap = 8;  // between the items of a row (px)
// Names in the order of ymengine::LfoShape and ymengine::LfoTarget.
constexpr std::array<const char*, ymengine::kLfoShapes> kShapes = {"Triangle", "Sine",     "Square",
                                                                   "Saw up",   "Saw down", "Random"};
constexpr std::array<const char*, ymengine::kLfoTargets> kTargets = {
    "Volume", "Noise period", "Env period", "SID ratio", "Pitch", "Pan", "Cutoff", "LFO 1 Rate", "LFO 1 Depth",
    "Track FX"};
// In the order of kLfoDivisionTicks.
constexpr std::array<const char*, ymengine::kLfoDivisions> kDivisions = {
    "4/1", "2/1", "1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64"};
constexpr const char* kPanWhy = "Pan: 16 to 64 channels only; the 3-channel modes are mono";
constexpr const char* kCutoffWhy = "Cutoff: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play";
constexpr const char* kToTip = "What the LFO moves: volume, noise period, envelope period, SID ratio, pitch, or pan, "
                               "the cutoff of the track's filter and a setting of its Track FX (16 to 64 channels)";
constexpr const char* kFxWhy = "Track FX: 16 to 64 ch only. Authentic 3ch and Multi-PSG play what real YM chips can play";
// The blocks of Track FX in the To menu, in the default order of the chain.
constexpr std::array<ymengine::FxBlock, ymengine::kFxBlocks> kFxMenuBlocks = {
    ymengine::FxBlock::Drive, ymengine::FxBlock::Filter, ymengine::FxBlock::Phaser, ymengine::FxBlock::Flanger,
    ymengine::FxBlock::Tape,  ymengine::FxBlock::Chorus, ymengine::FxBlock::Reverb, ymengine::FxBlock::Comp,
    ymengine::FxBlock::Gate,  ymengine::FxBlock::Eq,     ymengine::FxBlock::Crusher, ymengine::FxBlock::Delay,
    ymengine::FxBlock::Width};
constexpr const char* kToTip2 = "What LFO 2 moves: a setting of the sound, as LFO 1, or the rate or the depth of LFO 1 "
                                "(in percent on either side)";
constexpr const char* kDivTip = "LFO cycle: a division of the tempo";

// Rate to the hundredth below 1 Hz, to the tenth above, within its range.
double roundRate(double hz) noexcept {
    hz = std::clamp(hz, ymengine::kLfoMinHz, ymengine::kLfoMaxHz);
    return hz < 1 ? std::round(hz * 100) / 100 : std::round(hz * 10) / 10;
}

// The depth's range for a target, in the target's unit (ymengine::kLfoDepthMax).
double depthMax(LfoTarget t) noexcept { return ymengine::kLfoDepthMax[size_t(t)]; }

// Drawings of the shapes: 36 × 16, two cycles of 16 px from x = 1 between rows 1 (top) and 14 (bottom), a
// 2 px stroke whose jumps are joined by vertical runs, like the envelope shapes of Shape R13. Triangle and Sine (ninth
// DAW test, item 118, after a single cycle): the triangle in straight steep runs meeting in a point,
// the sine with its crests rounded off (the square root of the sine, its sign kept), so that the one is sharp and the
// other round.
constexpr int kIconW = 36, kIconH = 16, kIconBytes = (kIconW + 7) / 8 * kIconH;
using IconBits = std::array<std::array<uint8_t, kIconBytes>, ymengine::kLfoShapes>;

IconBits makeIcons() {
    // Random: one held value per 4 px, a fixed draw.
    constexpr std::array<double, 8> kHeld = {0.6, 0.15, 0.9, 0.35, 1.0, 0.0, 0.7, 0.45};
    IconBits out{};
    for (int k = 0; k < ymengine::kLfoShapes; ++k) {
        auto level = [k, &kHeld](int x) {  // 0 bottom to 1 top, at column x of the two cycles
            const double t = (x + 0.5) / 16.0, f = t - std::floor(t);
            const double u = x / 16.0 + 0.25;  // triangle: from the middle upward, the apex on one column
            const double s = std::sin(2 * 3.141592653589793 * t);
            switch (LfoShape(k)) {
            case LfoShape::Triangle: return 1 - std::abs(2 * (u - std::floor(u)) - 1);
            case LfoShape::Sine: return 0.5 + 0.5 * std::copysign(std::sqrt(std::abs(s)), s);
            case LfoShape::Square: return f < 0.5 ? 1.0 : 0.0;
            case LfoShape::SawUp: return f;
            case LfoShape::SawDown: return 1 - f;
            case LfoShape::Random: return kHeld[size_t(x / 4)];
            }
            return 0.0;
        };
        auto set = [&out, k](int x, int y) {
            out[size_t(k)][size_t(y * ((kIconW + 7) / 8) + x / 8)] |= uint8_t(0x80 >> (x % 8));
        };
        // Each of the 32 columns is drawn 2 px wide (x + 1 and x + 2), from the previous column's row to its own:
        // level 0 is row 14, level 1 row 1.
        int prev = -1;
        for (int x = 0; x < 32; ++x) {
            const int y = 14 - int(std::lround(level(x) * 13));
            const int lo = prev < 0 ? y : std::min(prev, y), hi = prev < 0 ? y : std::max(prev, y);
            for (int r = lo; r <= hi; ++r) {
                set(1 + x, r);
                set(2 + x, r);
            }
            prev = y;
        }
    }
    return out;
}

}  // namespace

// Drawn once, at the first call; the bitmaps point into the static bits.
const gemui::Bitmap& LfoPanel::shapeIcon(LfoShape shape) noexcept {
    static const IconBits bits = makeIcons();
    static const std::array<gemui::Bitmap, ymengine::kLfoShapes> icons = [] {
        std::array<gemui::Bitmap, ymengine::kLfoShapes> a{};
        for (size_t k = 0; k < a.size(); ++k) a[k] = {kIconW, kIconH, bits[k].data()};
        return a;
    }();
    return icons[size_t(std::clamp(int(shape), 0, ymengine::kLfoShapes - 1))];
}

LfoPanel::LfoPanel(MainWindow& main, int which) : m_(main), which_(std::clamp(which, 0, ymengine::kLfos - 1)) {
    build();
    wire();
}

// ------------------------------------------------------------------------------------------- values

// Position p gives kLfoMinHz × (kLfoMaxHz / kLfoMinHz)^(p / kRatePositions): the same ratio for each step of the
// slider, rounded as the rate is shown.
double LfoPanel::rateOfPosition(int pos) noexcept {
    const double t = std::clamp(pos, 0, kRatePositions) / double(kRatePositions);
    return roundRate(ymengine::kLfoMinHz * std::pow(ymengine::kLfoMaxHz / ymengine::kLfoMinHz, t));
}

// The inverse of rateOfPosition, rounded to the nearest position.
int LfoPanel::positionOfRate(double hz) noexcept {
    hz = std::clamp(std::isfinite(hz) ? hz : ymengine::kLfoMinHz, ymengine::kLfoMinHz, ymengine::kLfoMaxHz);
    const double t = std::log(hz / ymengine::kLfoMinHz) / std::log(ymengine::kLfoMaxHz / ymengine::kLfoMinHz);
    return std::clamp(int(std::lround(t * kRatePositions)), 0, kRatePositions);
}

std::string LfoPanel::rateText(double hz) {
    return gemui::formatDecimal(hz < 1 ? "%.2f Hz" : "%.1f Hz", roundRate(hz));
}

std::string LfoPanel::divisionText(int division) {
    return kDivisions[size_t(std::clamp(division, 0, ymengine::kLfoDivisions - 1))];
}

// Volume and noise period move by steps (no unit); the envelope period, the SID ratio, the pitch and the cutoff in
// cents; the pan, LFO 1's rate and depth and the Track FX settings in percent.
std::string LfoPanel::depthUnit(LfoTarget target) {
    switch (target) {
    case LfoTarget::Volume:
    case LfoTarget::NoisePeriod: return {};
    case LfoTarget::EnvPeriod:
    case LfoTarget::SidRatio:
    case LfoTarget::Pitch:
    case LfoTarget::Cutoff: return "c";
    case LfoTarget::Pan:
    case LfoTarget::Lfo1Rate:
    case LfoTarget::Lfo1Depth:
    case LfoTarget::TrackFx: return "%";
    }
    return {};
}

std::string LfoPanel::depthText(LfoTarget target, double depth) {
    return std::to_string(int(std::lround(depth))) + depthUnit(target);
}

std::string LfoPanel::phaseText(double turns) {
    const double t = std::isfinite(turns) ? turns - std::floor(turns) : 0;
    return std::to_string(int(std::lround(t * 360)) % 360);
}

double LfoPanel::phaseOfDegrees(double degrees) noexcept {
    if (!std::isfinite(degrees)) return 0;
    const double d = std::fmod(std::round(degrees), 360.0);
    return (d < 0 ? d + 360 : d) / 360;
}

// Spaces ignored, any case ("1/8t" is 1/8T).
int LfoPanel::divisionOf(std::string_view text) {
    std::string t;
    for (char c : text)
        if (c != ' ') t += char(std::toupper(static_cast<unsigned char>(c)));
    for (int k = 0; k < ymengine::kLfoDivisions; ++k)
        if (t == kDivisions[size_t(k)]) return k;
    return -1;
}

// ------------------------------------------------------------------------------------------- widgets

// Ranges and tooltips that do not depend on the track; refresh() sets the rest.
void LfoPanel::build() {
    // Learnable by MIDI learn and the knobs' Modulation page: "lfoRate", "lfoDepth", "lfo2Rate", "lfo2Depth".
    rate_.setId(which_ ? "lfo2Rate" : "lfoRate");
    depth_.setId(which_ ? "lfo2Depth" : "lfoDepth");
    rate_.setRange(0, kRatePositions, 1);
    depth_.setRange(0, depthMax(LfoTarget::Volume), 1);
    sync_.setTip("Sync to the tempo: one LFO cycle per division, at the host's tempo in a DAW, the sequencer's "
                 "otherwise; off: Rate in Hz");
    retrig_.setTip("Retrig: the LFO restarts at each note; off: it runs free and a note takes it where it is");
    depth_.setTip(which_ ? "LFO depth on either side: volume steps, noise period steps, cents, or percent of the pan or "
                           "of the rate or the depth of LFO 1"
                         : "LFO depth on either side: volume steps, noise period steps, cents or percent of pan");
    labLfo_.setText(which_ ? "LFO 2" : "LFO 1");  // a block each
    for (gemui::ValueField* f : {&ratev_, &depthv_, &phasev_}) f->setPx(14);
    phasev_.setTip("LFO start phase in degrees (0 to 359): where the cycle starts at each note, or with Retrig off "
                   "at the start of the playback. Click to type");
    ratev_.setWholeText(true);  // a division (1/8T) as well as a number
    ratev_.setUnit(" Hz");      // out of the reverse video, as the depth's unit
    ratev_.setTip("Click to type a rate in Hz, or a division (1/8T)");
    div_.setTip(kDivTip);
}

void LfoPanel::addTo(gemui::Widget& window) {
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&sep_, &labLfo_, &on_, &labSync_, &sync_, &labRetrig_,
                                                                  &retrig_, &labShape_, &shape_, &labTo_, &to_,
                                                                  &labRate_, &rate_, &ratev_, &div_, &labDepth_,
                                                                  &depth_, &depthv_, &labPhase_, &phasev_})
        window.add(*w);
}

// LFO 1 is TrackPatch::lfo, LFO 2 TrackPatch::lfo2.
const TrackLfo& LfoPanel::lfo() const noexcept {
    const ymengine::TrackPatch& p = m_.extras_.tracks[size_t(m_.cur_)].patch;
    return which_ ? p.lfo2 : p.lfo;
}

void LfoPanel::edit(const std::function<void(TrackLfo&)>& fn) {
    const int j = which_;
    m_.editPatch([&fn, j](ymengine::TrackPatch& p) { fn(j ? p.lfo2 : p.lfo); });  // nothing on a percussion track
}

// Every control writes the focused track's TrackLfo through edit() (one undo step of the track per click or gesture).
void LfoPanel::wire() {
    on_.onClick = [this] { edit([](TrackLfo& l) { l.on = !l.on; }); };
    on_.setCheckLook(true);  // a check box after LFO 1 / LFO 2 (Indus, 19/11/2026 05:34)
    sync_.onClick = [this] { edit([](TrackLfo& l) { l.sync = !l.sync; }); };
    retrig_.onClick = [this] { edit([](TrackLfo& l) { l.retrig = !l.retrig; }); };
    // Sync and Retrig: their names, then check boxes (Indus, 22/11/2026 15:04); a click on a name as on its
    // box.
    for (auto [l, b] : {std::pair{&labSync_, &sync_}, std::pair{&labRetrig_, &retrig_}}) {
        b->setCheckLook(true);
        l->bind(*b);
    }
    shape_.setPopup(true);  // a GEM pop-up button, with its shadow
    shape_.onClick = [this] { shapeMenu(); };
    to_.setPopup(true);  // a GEM pop-up button, with its shadow
    to_.onClick = [this] { targetMenu(); };
    div_.setPopup(true);  // a GEM pop-up button, with its shadow
    div_.onClick = [this] { divisionMenu(); };
    // Sliders: every move applies, one undo step per gesture (armed on press, MainWindow::pressed). While a slider is
    // held, MainWindow::dragging_ points to it so that refresh() does not move it under the pointer.
    for (gemui::Slider* s : {&rate_, &depth_}) {
        s->onGestureStart = [this, s] { m_.dragging_ = s; };
        s->onGestureEnd = [this] {
            m_.dragging_ = nullptr;
            refresh();
        };
    }
    rate_.onChange = [this](double v) { edit([v](TrackLfo& l) { l.hz = rateOfPosition(int(std::lround(v))); }); };
    depth_.onChange = [this](double v) {
        edit([v](TrackLfo& l) { l.depth = std::clamp(std::round(v), 0.0, depthMax(l.target)); });
    };
    // Typed: a division turns Sync on, a number gives a rate in Hz (Sync off).
    ratev_.onCommit = [this](const std::string& t) {
        if (const int d = divisionOf(t); d >= 0) {
            edit([d](TrackLfo& l) {
                l.sync = true;
                l.division = uint8_t(d);
            });
            return true;
        }
        const auto v = gemui::typedNumber(t);
        if (!v) return false;
        const double hz = roundRate(*v);
        edit([hz](TrackLfo& l) {
            l.sync = false;
            l.hz = hz;
        });
        return true;
    };
    depthv_.onCommit = [this](const std::string& t) {
        const auto v = gemui::typedNumber(t);
        if (!v) return false;
        depth_.input(*v);
        return true;
    };
    phasev_.onCommit = [this](const std::string& t) {
        const auto v = gemui::typedNumber(t);
        if (!v) return false;
        const double ph = phaseOfDegrees(*v);
        edit([ph](TrackLfo& l) { l.phase = ph; });
        return true;
    };
}

void LfoPanel::shapeMenu() {
    std::vector<MenuItem> items;
    for (int k = 0; k < ymengine::kLfoShapes; ++k) {
        MenuItem m;
        m.label = kShapes[size_t(k)];
        m.icon = &shapeIcon(LfoShape(k));  // the drawing, then its name
        m.pick = [this, k] { edit([k](TrackLfo& l) { l.shape = LfoShape(k); }); };
        items.push_back(std::move(m));
    }
    m_.trackPopup(shape_, std::move(items), int(lfo().shape));
}

// Synced: the divisions in a menu, in place of the slider (ninth DAW test, item 119), like the Division of the
// Arpeggiator.
void LfoPanel::divisionMenu() {
    std::vector<MenuItem> items;
    for (int k = 0; k < ymengine::kLfoDivisions; ++k) {
        MenuItem m;
        m.label = kDivisions[size_t(k)];
        m.pick = [this, k] { edit([k](TrackLfo& l) { l.division = uint8_t(k); }); };
        items.push_back(std::move(m));
    }
    m_.trackPopup(div_, std::move(items), std::min<int>(lfo().division, ymengine::kLfoDivisions - 1));
}

// A target that moves nothing on the focused track, from its settings: generator, source, mode (ninth DAW test, item
// 120). The rows of the sequences (MIX, GEN) can change them during a note; the menu goes by the track. The rate
// and the depth of LFO 1: while it is on.
std::string LfoPanel::whyOff(LfoTarget target) const {
    const Generator g = Generator(m_.generator());
    const bool buzzer = g == Generator::SyncBuzzer, sid = g == Generator::Sid, dma = g == Generator::Dma;
    const bool envVolume = g == Generator::Chip && m_.iv(Track::VolMode) == 1;  // a source with Env
    switch (target) {
    case LfoTarget::Volume:
        if (buzzer)
            return "Volume: a Sync Buzzer takes its level from the hardware envelope, the 4-bit volume is ignored";
        if (envVolume) return "Volume: the source plays the hardware envelope, the 4-bit volume is ignored";
        return {};
    case LfoTarget::NoisePeriod:
        if (buzzer) return "Noise period: a Sync Buzzer plays the hardware envelope alone, without noise";
        if (dma) return "Noise period: a DMA track plays a sample, without noise";
        if (m_.iv(Track::Noise) == 0) return "Noise period: no noise in this track's source";
        return {};
    case LfoTarget::EnvPeriod:
        // A SID Voice on the envelope plays it on its steps at 15 (Indus, 11/11/2026 03:13).
        if (dma) return "Env period: a DMA track plays a sample, without the envelope";
        if (!buzzer && !envVolume && !(sid && m_.iv(Track::VolMode) == 1)) return "Env period: the source uses the fixed volume, not the envelope";
        return {};
    case LfoTarget::SidRatio: return sid ? std::string() : "SID ratio: SID Voice only";
    case LfoTarget::Pitch: return {};
    case LfoTarget::Pan: return m_.mode3() ? kPanWhy : std::string();
    case LfoTarget::Cutoff:  // the filter of the track's effects
        if (m_.mode3()) return kCutoffWhy;
        if (m_.extras_.tracks[size_t(m_.cur_)].patch.fx.fx.filter == ymengine::FilterType::Off)
            return "Cutoff: the track's filter is Off (Edit > Track FX)";
        return {};
    case LfoTarget::Lfo1Rate:
    case LfoTarget::Lfo1Depth: {
        // Greyed only while LFO 1 is Off (Indus, 05/11/2026 17:16): at a depth of 0 too, they can be chosen
        // before LFO 1 gets one.
        if (m_.extras_.tracks[size_t(m_.cur_)].patch.lfo.on) return {};
        return target == LfoTarget::Lfo1Rate ? "LFO 1 Rate: LFO 1 is Off" : "LFO 1 Depth: LFO 1 is Off";
    }
    case LfoTarget::TrackFx:  // a setting of the track's effects
        if (m_.mode3()) return kFxWhy;
        return fxBlockWhy(ymengine::kFxMods[std::min<size_t>(lfo().fxParam, ymengine::kFxModCount - 1)].block);
    }
    return {};
}

std::string LfoPanel::fxBlockWhy(ymengine::FxBlock b) const {
    if (ymengine::fxBlockOn(m_.extras_.tracks[size_t(m_.cur_)].patch.fx.fx, b)) return {};
    return std::string(ymengine::kFxBlockNames[size_t(b)]) + ": off on this track (Edit > Track FX)";
}

std::string LfoPanel::fxModName(int mod) {
    const ymengine::FxMod& m = ymengine::kFxMods[size_t(std::clamp(mod, 0, ymengine::kFxModCount - 1))];
    return std::string(ymengine::kFxBlockNames[size_t(m.block)]) + " " + m.name;
}

// The To menu: each entry greyed with its reason when it would move nothing (whyOff, fxBlockWhy).
void LfoPanel::targetMenu() {
    std::vector<MenuItem> items;
    // LFO 1: the settings of the sound; LFO 2: LFO 1's rate and depth too.
    for (int k = 0; k < ymengine::kLfoTargets; ++k) {
        if (!which_ && ymengine::lfoTargetLfo(LfoTarget(k))) continue;
        MenuItem m;
        m.label = kTargets[size_t(k)];
        if (LfoTarget(k) == LfoTarget::TrackFx) {
            // Track FX: an effect, then its setting; an effect that is off greyed, its reason in the tip.
            if (m_.mode3()) {
                m.why = kFxWhy;
                m.disabled = true;
            }
            const TrackLfo& now = lfo();
            for (const ymengine::FxBlock b : kFxMenuBlocks) {
                MenuItem fx;
                fx.label = ymengine::kFxBlockNames[size_t(b)];
                fx.why = fxBlockWhy(b);
                fx.disabled = !fx.why.empty();
                for (int i = 0; i < ymengine::kFxModCount; ++i) {
                    if (ymengine::kFxMods[size_t(i)].block != b) continue;
                    MenuItem s;
                    s.label = ymengine::kFxMods[size_t(i)].name;
                    s.checkable = true;
                    s.marked = now.target == LfoTarget::TrackFx && now.fxParam == i;
                    fx.marked |= s.marked;
                    s.pick = [this, i] {
                        edit([i](TrackLfo& l) {
                            if (l.target != LfoTarget::TrackFx)
                                l.depth = std::round(l.depth / depthMax(l.target) * depthMax(LfoTarget::TrackFx));
                            l.target = LfoTarget::TrackFx;
                            l.fxParam = uint8_t(i);
                        });
                    };
                    fx.sub.push_back(std::move(s));
                }
                fx.checkable = true;
                m.sub.push_back(std::move(fx));
            }
            items.push_back(std::move(m));
            continue;
        }
        m.why = whyOff(LfoTarget(k));
        m.disabled = !m.why.empty();
        // The depth keeps its share of the range of the target.
        m.pick = [this, k] {
            edit([k](TrackLfo& l) {
                const LfoTarget to = LfoTarget(k);
                if (to == l.target) return;
                l.depth = std::round(l.depth / depthMax(l.target) * depthMax(to));
                l.target = to;
            });
        };
        items.push_back(std::move(m));
    }
    // The entry of the target in place (LFO 1 has no entries for LFO 1's rate and depth).
    int checked = int(lfo().target);
    if (!which_ && lfo().target == LfoTarget::TrackFx) checked -= 2;
    m_.trackPopup(to_, std::move(items), checked);
}

// Every control from the focused track's LFO; a held slider and a field being typed are left alone.
void LfoPanel::refresh() {
    const bool dr = m_.drumTrack();
    const TrackLfo& l = lfo();
    const bool live = l.on && !dr;
    on_.setEnabled(!dr);
    on_.setOn(live);
    on_.setText(live ? "On" : "Off");
    on_.setTip(dr        ? "Percussion tracks do not use the LFO"
               : which_ ? "LFO 2: a second slow wave, on a setting of the sound or on the rate or the depth of LFO 1; "
                          "on the same target, the two add up"
                        : "LFO 1: a slow wave that moves one setting of the sound");
    // A target that moves nothing on this track: the other settings greyed, To left to pick another one, the
    // reason in its tip.
    const std::string off = live ? whyOff(l.target) : std::string();
    const bool moves = live && off.empty();
    for (gemui::Widget* w :
         std::initializer_list<gemui::Widget*>{&sync_, &retrig_, &shape_, &rate_, &div_, &depth_})
        w->setEnabled(moves);
    // A target whose unit is switched off: LFO 2 on the rate or the depth of LFO 1 while LFO 1 is Off (Indus,
    // 05/11/2026 17:20), Cutoff while the track's filter is Off (17:25). To greyed with the rest, the
    // reason in its tip, its menu still open to pick another target (20:38); the unit switched on gives it
    // back. A target the sound cannot move keeps To, to pick another one.
    const bool unitOff = !off.empty() && (ymengine::lfoTargetLfo(l.target) ||
                                          ((l.target == LfoTarget::Cutoff || l.target == LfoTarget::TrackFx) &&
                                           !m_.mode3()));
    to_.setEnabled(live);
    to_.setLookOff(live && unitOff);
    labLfo_.setDim(dr);
    labTo_.setDim(!live || unitOff);
    for (gemui::Label* lb : {&labShape_, &labRate_, &labDepth_, &labPhase_}) lb->setDim(!moves);
    for (gemui::ValueField* f : {&ratev_, &depthv_, &phasev_}) f->setDim(!moves);
    if (!phasev_.editing()) phasev_.setText(phaseText(l.phase));

    // The drawing of the shape in place of its name, named by the tooltip.
    const int shape = std::min<int>(int(l.shape), ymengine::kLfoShapes - 1);
    shape_.setIcon(&shapeIcon(LfoShape(shape)));
    shape_.setTip(std::string("LFO shape: ") + kShapes[size_t(shape)]);
    to_.setText(l.target == LfoTarget::TrackFx ? fxModName(l.fxParam)  // "Flanger Rate"
                                               : kTargets[size_t(std::min<int>(int(l.target), ymengine::kLfoTargets - 1))]);
    to_.setTip(off.empty() ? (which_ ? kToTip2 : kToTip) : off);
    sync_.setOn(l.sync);
    retrig_.setOn(l.retrig);
    labSync_.follow();
    labRetrig_.follow();
    // Synced, the division in a menu button; otherwise the rate in Hz, slider and typed value.
    div_.setText(divisionText(l.division));
    rate_.setTip("LFO rate in Hz (0.1 to 20)");
    if (m_.dragging_ != &rate_) rate_.setValue(positionOfRate(l.hz));
    if (!ratev_.editing()) ratev_.setText(rateText(l.hz));
    if (m_.dragging_ != &depth_) {
        depth_.setRange(0, depthMax(l.target), 1);
        depth_.setValue(l.depth);
    }
    depthv_.setUnit(depthUnit(l.target));
    if (!depthv_.editing()) depthv_.setText(depthText(l.target, l.depth));
}

// ------------------------------------------------------------------------------------------- layout

double LfoPanel::layout(double x, double y, double width, double pad) {
    auto btn = [](Button& b) { return FlexItem{&b, b.naturalWidth(), double(b.naturalHeight())}; };
    auto lab = [](gemui::Label& l, double w) { return FlexItem{&l, w, 16}; };

    // Off (or on a percussion track): only "LFO" and its button, like the table above when it is off (eighth DAW
    // test, item 97).
    const bool live = lfo().on && !m_.drumTrack(), synced = lfo().sync;
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labShape_, &shape_, &labTo_, &to_, &sync_, &retrig_,
                                                                  &labSync_, &labRetrig_, &labRate_, &labDepth_,
                                                                  &depth_, &depthv_, &labPhase_, &phasev_})
        w->setVisible(live);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&rate_, &ratev_}) w->setVisible(live && !synced);
    div_.setVisible(live && synced);

    // Rule up to the edges of the window, like the one above the settings of the sequences.
    y += 8;
    sep_.setBox({x - pad, y, width + 2 * pad, 2});
    y += 2 + 8;

    // The columns of the settings above: On / Off and Sync; shape and target; rate and depth (sliders aligned with
    // those of the vibrato table, values of a fixed width: the row does not move). The x + 260 and x + 452 columns,
    // the "Detune" and "Cycles" label widths and the 150 px sliders are those of SequencesPanel::layout.
    const double lw1 = Font::width("Detune", 14);
    const double x2 = x + 260, lw2 = Font::width("Shape", 14);
    const double x3 = x + 452, lw3 = Font::width("Cycles", 14);
    const double vw3 = std::max(Font::width("0.10 Hz", 14), Font::width("2400c", 14)), sw3 = 150;
    const double w1 = 252, w2 = 184, w3 = 272;  // width of the rows of each column

    // "LFO 1" then its check box, above Sync's (LFO 1 and LFO 2 one under the other again).
    std::vector<FlexItem> a1 = {lab(labLfo_, lw1), btn(on_)};
    // The drawing of the shape (16 px, blank top and bottom rows) in a button as high as those with a text.
    const FlexItem shape{&shape_, shape_.naturalWidth(), double(to_.naturalHeight())};
    // Phase after it: its label and its typed degrees.
    std::vector<FlexItem> a2 = {lab(labShape_, lw2), shape, lab(labPhase_, Font::width("Phase", 14)),
                                FlexItem{&phasev_, Font::width("359", 14), 16}};
    std::vector<FlexItem> a3 = {lab(labRate_, lw3), FlexItem{&rate_, sw3, 16}, FlexItem{&ratev_, vw3, 16}};
    if (synced) a3 = {lab(labRate_, lw3), btn(div_)};  // the division in a menu
    const double r1 = flexRow(x, y, w1, a1, kGap, false);
    if (!live) return y + r1;
    y += std::max({r1, flexRow(x2, y, w2, a2, kGap, false), flexRow(x3, y, w3, a3, kGap, false)}) + 6;

    // Sync and Retrig under On / Off.
    // Sync and Retrig under LFO and On / Off, each its name then its box: Sync's box under On's, Retrig
    // 16 px after it.
    FlexItem retrigName = lab(labRetrig_, labRetrig_.naturalWidth());
    retrigName.marginLeft = 16;
    std::vector<FlexItem> b1 = {lab(labSync_, lw1), btn(sync_), retrigName, btn(retrig_)};
    std::vector<FlexItem> b2 = {lab(labTo_, lw2), btn(to_)};
    std::vector<FlexItem> b3 = {lab(labDepth_, lw3), FlexItem{&depth_, sw3, 16}, FlexItem{&depthv_, vw3, 16}};
    const double h2 = std::max({flexRow(x, y, w1, b1, kGap, false), flexRow(x2, y, w2, b2, kGap, false),
                                flexRow(x3, y, w3, b3, kGap, false)});
    return y + h2;
}

// "lfo2On" of LFO 2 is its "On", "lfoOn" LFO 1's; an id of LFO 2 is none of LFO 1's. Empty: not this panel's.
std::string_view LfoPanel::ownId(std::string_view id) const noexcept {
    const bool second = id.substr(0, 4) == "lfo2";
    if (second != (which_ == 1) || id.substr(0, 3) != "lfo") return {};
    return id.substr(second ? 4 : 3);
}

// Only the ids of this panel (ownId); a hidden widget has no rectangle.
std::optional<Rect> LfoPanel::rectOf(std::string_view id) const {
    struct Named {
        std::string_view id;
        const gemui::Widget* w;
    };
    const Named named[] = {{"On", &on_},          {"Shape", &shape_},           {"To", &to_},
                           {"Sync", &sync_},      {"Retrig", &retrig_},         {"SyncName", &labSync_},
                           {"RetrigName", &labRetrig_}, {"Rate", &rate_},       {"Depth", &depth_},
                           {"RateV", &ratev_},    {"DepthV", &depthv_},         {"Div", &div_},
                           {"PhaseV", &phasev_}};
    const std::string_view own = ownId(id);
    for (const Named& n : named)
        if (!own.empty() && own == n.id) return n.w->visible() ? std::optional<Rect>(n.w->bounds()) : std::nullopt;
    return std::nullopt;
}

const gemui::Slider* LfoPanel::slider(std::string_view id) const noexcept {
    const std::string_view own = ownId(id);
    if (own == "Rate") return &rate_;
    if (own == "Depth") return &depth_;
    return nullptr;
}

const gemui::Button* LfoPanel::button(std::string_view id) const noexcept {
    const std::string_view own = ownId(id);
    if (own == "On") return &on_;
    if (own == "Sync") return &sync_;
    if (own == "Retrig") return &retrig_;
    if (own == "To") return &to_;
    if (own == "Div") return &div_;
    return nullptr;
}

}  // namespace stym::pluginui
