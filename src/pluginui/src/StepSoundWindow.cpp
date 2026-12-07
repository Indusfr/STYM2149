// STYM2149 — pluginui: settings of the sound a step chooses (right click on GEN, SRC or ENV)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/StepSoundWindow.h"

#include <algorithm>
#include <cmath>

#include "gemui/Font.h"
#include "pluginui/IconData.h"
#include "pluginui/MainWindow.h"
#include "ymengine/Params.h"

namespace stym::pluginui {

using gemui::Rect;
using ymengine::Generator;

namespace {

using plugin::Track;

// The parameters of track t that the window's controls drive for a kind of cell: GEN the SID / FM Timer
// ratio and SID min vol, and the shape that a Sync Buzzer preset sets; SRC Period (in 3 channels, every track's: one
// noise generator), Volume and Level; ENV Env freq and EP.
bool mirroredParam(int index, int t, const std::array<bool, 3>& kinds, bool mode3) {
    const auto is = [index, t](Track f) { return index == plugin::paramIndex(t, f); };
    if (kinds[0] && (is(Track::SidRatio) || is(Track::SidVmin) || is(Track::EnvShape))) return true;
    if (kinds[1]) {
        if (is(Track::Volume) || is(Track::Level) || is(Track::NoisePeriod)) return true;
        if (mode3)
            for (int k = 0; k < plugin::kTracks; ++k)
                if (index == plugin::paramIndex(k, Track::NoisePeriod)) return true;
    }
    return kinds[2] && is(Track::EnvPeriod);
}

// The fields of the track's patch that those controls change: the SID wave and its form, the FM wave, the Sync
// Buzzer's tuning, pad, steps and shapes (GEN); Attack noise (SRC). ENV has none.
void putBackPatch(ymengine::TrackPatch& now, const ymengine::TrackPatch& was, const std::array<bool, 3>& kinds) {
    if (kinds[0]) {
        now.sidWave = was.sidWave;
        now.sidWaveLen = was.sidWaveLen;
        now.sidForm = was.sidForm;
        now.sidWavePhase = was.sidWavePhase;
        now.sidWavePeriod = was.sidWavePeriod;
        now.sidWidth = was.sidWidth;
        now.fmWave = was.fmWave;
        now.fmWaveLen = was.fmWaveLen;
        now.fmScale = was.fmScale;
        now.fmSemi = was.fmSemi;
        now.envTuned = was.envTuned;
        now.envRatioN = was.envRatioN;
        now.envRatioD = was.envRatioD;
        now.envFineCents = was.envFineCents;
        now.ymPad = was.ymPad;
        now.buzzShapes = was.buzzShapes;
        now.buzzLen = was.buzzLen;
    }
    if (kinds[1]) now.attackNoise = was.attackNoise;
}

constexpr double kFrameW = 204.5;  // the usable width of a main window frame: the narrowest row
// Content padding, gap between the items of a row, gap between lines (px).
constexpr double kPad = 12, kGap = 8, kRowMargin = 6;
constexpr double kStepGap = 4;  // between the Sync Buzzer step buttons

}  // namespace

// Hidden until openFor; the first size is provisional, layout fits it.
StepSoundWindow::StepSoundWindow(MainWindow& main) : m_(main) {
    hint_.setColor(gemui::colors::kHint);
    hint_.setFace(gemui::Face::kSmall);
    none_.setFace(gemui::Face::kSmall);
    place({double(kX), double(kY), kFrameW + 2 * kPad + 2 * kInset, 120});
    // OK and Cancel (Indus, 18/11/2026, point 9): Cancel puts back the track's settings that the cell shows,
    // those the window's controls drive and nothing else (not the whole track and its patch).
    okCancel_.build(*this, "step",
                    "Cancel: put back the track's settings as they were when the window opened, then close it",
                    [this] {
                        okCancel_.end();
                        kinds_.fill(false);
                        close();
                    },
                    [this] {
                        const int t = track_;
                        const std::array<bool, 3> kinds = kinds_;
                        const bool m3 = m_.mode3();
                        okCancel_.putBack(m_, {[t, kinds, m3](int i) { return mirroredParam(i, t, kinds, m3); },
                                               [t, kinds](plugin::NonParamState& now, const plugin::NonParamState& before) {
                                                   putBackPatch(now.tracks[size_t(t)].patch,
                                                                before.tracks[size_t(t)].patch, kinds);
                                               }});
                        // Its instrument follows it back (non-regression review 27/11/2026, N-UI2).
                        m_.pullExtras();
                        m_.syncInstrument(t);
                        kinds_.fill(false);
                        close();
                    });
}

StepSoundWindow::~StepSoundWindow() { clear(); }

void StepSoundWindow::clear() {
    lines_.clear();
    // The controls are owned here: detach them before they go.
    for (auto& r : rows_)
        for (gemui::Widget* w :
             std::initializer_list<gemui::Widget*>{&r->label, &r->slider, &r->pre, &r->field, &r->unit})
            if (w->parent() == this) remove(*w);
    for (auto& b : buttons_)
        if (b->button.parent() == this) remove(b->button);
    for (auto& h : headings_)
        if (h->parent() == this) remove(*h);
    for (auto& l : switches_)
        if (l->parent() == this) remove(*l);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&wave_, &none_, &fmLegend_, &hint_, &srcRule_})
        if (w->parent() == this) remove(*w);
    rows_.clear();
    buttons_.clear();
    headings_.clear();
    switches_.clear();
}

// The controls are made again for this cell (a GEN cell of another generator shows other rows).
void StepSoundWindow::openFor(Kind kind, int step, int value) {
    kind_ = kind;
    track_ = m_.cur_;
    step_ = step;
    value_ = value;
    clear();
    build();
    // Cancel goes back to the track as it was when the window opened (for another cell of the same track, the first).
    if (!isOpen() || track_ != snapTrack_) {
        okCancel_.end();
        kinds_.fill(false);
    }
    snapTrack_ = track_;
    okCancel_.begin(m_);
    kinds_[size_t(kind)] = true;  // Cancel puts back the settings of every kind of cell shown since
    open();
    refresh();
}

void StepSoundWindow::forget() {
    okCancel_.end();
    kinds_.fill(false);
    snapTrack_ = -1;
    close();
}

// The row's slider takes the main window's range (refresh follows it if it changes); the field keeps its own width,
// mask and padding (spec).
StepSoundWindow::SliderRow& StepSoundWindow::addSlider(std::string id, const char* label, gemui::Slider& src,
                                                       gemui::ValueField& srcField, gemui::Label* srcLabel,
                                                       FieldSpec spec, bool above) {
    auto row = std::make_unique<SliderRow>();
    SliderRow& r = *row;
    r.id = std::move(id);
    r.label.setText(label);
    r.src = &src;
    r.srcField = &srcField;
    r.srcLabel = srcLabel;
    r.above = above;
    r.slider.setRange(src.min(), src.max(), src.step());  // Timer B's Detune by 0.1 cent
    r.slider.setTip(src.tip());
    r.label.setTip(src.tip());
    r.field.setMinChars(spec.minChars);
    if (spec.pad) r.field.setPadChars(spec.pad);
    if (!spec.mask.empty()) r.field.setMask(spec.mask);
    r.field.setUnit(srcField.unit());  // out of the reverse video, as in the main window
    r.field.setTip(srcField.tip());
    // The main window's callbacks: its parameter, its gesture, its undo step.
    gemui::Slider* s = &src;
    r.slider.onGestureStart = [&r, s] {
        r.held = true;
        if (s->onGestureStart) s->onGestureStart();
    };
    r.slider.onChange = [s](double v) {
        if (s->onChange) s->onChange(v);
    };
    r.slider.onGestureEnd = [&r, s] {
        r.held = false;
        if (s->onGestureEnd) s->onGestureEnd();
    };
    gemui::ValueField* f = &srcField;
    r.field.onCommit = [f](const std::string& t) { return f->onCommit && f->onCommit(t); };
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&r.label, &r.slider, &r.pre, &r.field, &r.unit})
        add(*w);
    rows_.push_back(std::move(row));
    return r;
}

StepSoundWindow::ButtonItem& StepSoundWindow::addButton(std::string id, gemui::Button& src,
                                                        std::function<void(gemui::Button&)> click) {
    auto item = std::make_unique<ButtonItem>();
    ButtonItem& b = *item;
    b.id = std::move(id);
    b.src = &src;
    b.button.setTip(src.tip());
    b.button.setPopup(src.popup());  // the GEM shadow of a pop-up button
    b.button.setCheckLook(src.checkLook());  // a check box stays one
    if (click) b.button.onClick = [&b, click] { click(b.button); };
    else b.button.onClick = [s = &src] { if (s->onClick) s->onClick(); };
    b.button.onContext = [s = &src](gemui::Point p) { if (s->onContext) s->onContext(p); };
    add(b.button);
    buttons_.push_back(std::move(item));
    return b;
}

SwitchLabel& StepSoundWindow::addSwitch(const char* text, gemui::Button& box) {
    switches_.push_back(std::make_unique<SwitchLabel>(text));
    SwitchLabel& l = *switches_.back();
    l.bind(box);
    add(l);
    return l;
}

gemui::Label& StepSoundWindow::addHeading(const char* text) {
    headings_.push_back(std::make_unique<gemui::Label>(text));
    add(*headings_.back());
    return *headings_.back();
}

void StepSoundWindow::build() {
    MainWindow& m = m_;
    // A slider row placed at (x, y): the label before it, or on a line of its own above it.
    const auto placeSlider = [this](SliderRow& r, double x, double y) {
        double h = 0;
        if (r.above) {
            r.label.setBox({x, y, r.label.naturalWidth(), 16});
            y += 16 + kRowMargin;
            h += 16 + kRowMargin;
        }
        double cx = x;
        const double lw = r.above ? 0 : std::max(r.labelW, r.label.naturalWidth());
        if (!r.above) {
            r.label.setBox({cx, y, lw, 16});
            cx += lw + kGap;
        }
        const auto tail = [](const SliderRow& t) {  // what follows the slider: "x", the field, the unit
            return (t.pre.text().empty() ? 0 : t.pre.naturalWidth() + kGap) + t.field.naturalWidth() +
                   (t.unit.text().empty() ? 0 : t.unit.naturalWidth());
        };
        const double tailW = std::max(tail(r), r.alignTo ? tail(*r.alignTo) : 0);
        const double sw = std::max(0.0, x + rowW_ - cx - tailW - kGap);
        r.slider.setBox({cx, y, sw, 16});
        if (!r.pre.text().empty()) r.pre.setBox({cx + sw + kGap, y, r.pre.naturalWidth(), 16});
        // The field and its unit at the end of the row.
        const double unitW = r.unit.text().empty() ? 0 : r.unit.naturalWidth();
        const double fw = r.field.naturalWidth(), fx = x + rowW_ - unitW - fw;
        r.field.setBox({fx, y, fw, 16});
        r.unit.setBox({fx + fw, y, unitW, 16});
        return h + 16;
    };
    // A line with one slider row.
    const auto sliderLine = [this, placeSlider](SliderRow& r) {
        lines_.push_back([&r, placeSlider](double x, double y) { return placeSlider(r, x, y); });
    };
    const auto headingLine = [this](gemui::Label& l) {
        lines_.push_back([&l](double x, double y) {
            l.setBox({x, y, l.naturalWidth(), 16});
            return 16.0;
        });
    };

    if (kind_ == Kind::Generator) {
        gen_ = value_ >= 0 ? value_ : m.seq_.stepSound(step_).gen;
        if (gen_ == int(Generator::Sid)) {
            SliderRow& ratio =
                addSlider("ratio", "Timer ratio", m.ratio_, m.ratiov_, &m.labRatio_, {4, 0, "9.99"}, true);
            ratio.pre.setText("x");
            sliderLine(ratio);
            SliderRow& vmin = addSlider("vmin", "SID min vol", m.vmin_, m.vminv_, &m.labVmin_, {2, 3, ""}, true);
            vmin.alignTo = &ratio;
            sliderLine(vmin);
            // The menu of its forms after its name (24/10/2026), as in the main window.
            gemui::Label& waveHead = addHeading("SID wave");
            ButtonItem& form = addButton("waveForm", m.waveForm_, [&m](gemui::Button& b) { m.waveFormMenu(b); });
            form.button.setMinWidth(m.waveForm_.naturalWidth());  // as wide as the widest form
            lines_.push_back([&waveHead, &form](double x, double y) {
                const double h = form.button.naturalHeight();
                waveHead.setBox({x, y + (h - 16) / 2, waveHead.naturalWidth(), 16});
                form.button.setBox({x + waveHead.naturalWidth() + kGap, y, form.button.naturalWidth(), h});
                return h;
            });
            wave_.setScale(15, 3, false);
            wave_.tipFor = nullptr;
            wave_.onSet = m.sidWave_.onSet;
            wave_.onWheel = m.sidWave_.onWheel;
            wave_.onMenu = m.sidWave_.onMenu;
            wave_.setTip(m.sidWave_.tip());
            add(wave_);
            lines_.push_back([this](double x, double y) {
                wave_.setBox({x + std::round((rowW_ - SidWaveGrid::kWidth) / 2), y, double(SidWaveGrid::kWidth),
                              double(SidWaveGrid::kHeight)});
                return double(SidWaveGrid::kHeight) + 2;
            });
            // Steps on the line of its label, then right under it, in the same place, the period of the sine with
            // Sine or Bounce, or the width of the square with Square, the three sliders lined up after the widest
            // label, as in the main window (Indus, 24/10/2026 15:50 to 18:41). The
            // line keeps its place when neither shows: the window does not change size. With Base, the bars and Steps
            // are hidden too, in their places (20:30).
            SliderRow& steps =
                addSlider("waveSteps", "Steps", m.waveSteps_, m.waveStepsv_, &m.labWaveSteps_, {2, 3, "99"}, false);
            SliderRow& period = addSlider("wavePeriod", "Period", m.wavePeriod_, m.wavePeriodv_, &m.labWavePeriod_,
                                          {2, 3, "99"}, false);
            SliderRow& width =
                addSlider("waveWidth", "Width", m.waveWidth_, m.waveWidthv_, &m.labWaveWidth_, {2, 3, "99"}, false);
            steps.showWith = [&m] { return m.waveForm() != MainWindow::WaveForm::Base; };
            period.showWith = [&m] { return ymengine::sineForm(m.waveForm()); };
            width.showWith = [&m] { return m.waveForm() == MainWindow::WaveForm::Square; };
            for (SliderRow* r : {&steps, &period, &width}) {
                r->labelW =
                    std::max({steps.label.naturalWidth(), period.label.naturalWidth(), width.label.naturalWidth()});
                r->alignTo = &ratio;
            }
            sliderLine(steps);
            lines_.push_back([&period, &width, placeSlider](double x, double y) {
                placeSlider(period, x, y);
                return placeSlider(width, x, y);
            });
        } else if (gen_ == int(Generator::Fm)) {
            // Timer ratio, the FM wave and its steps, as in the GENERATOR frame (01/11/2026).
            SliderRow& ratio =
                addSlider("ratio", "Timer ratio", m.ratio_, m.ratiov_, &m.labRatio_, {4, 0, "9.99"}, true);
            ratio.pre.setText("x");
            sliderLine(ratio);
            // The menu of its scales after its name, as in the main window.
            gemui::Label& fmHead = addHeading("FM wave");
            ButtonItem& scale = addButton("fmScale", m.fmScale_, [&m](gemui::Button& b) { m.fmScaleMenu(b); });
            scale.button.setMinWidth(m.fmScale_.naturalWidth());  // as wide as the widest scale
            lines_.push_back([&fmHead, &scale](double x, double y) {
                const double h = scale.button.naturalHeight();
                fmHead.setBox({x, y + (h - 16) / 2, fmHead.naturalWidth(), 16});
                scale.button.setBox({x + fmHead.naturalWidth() + kGap, y, scale.button.naturalWidth(), h});
                return h;
            });
            wave_.copyScale(m.fmWave_);
            wave_.tipFor = m.fmWave_.tipFor;
            wave_.onSet = m.fmWave_.onSet;
            wave_.onWheel = m.fmWave_.onWheel;
            wave_.onMenu = m.fmWave_.onMenu;
            wave_.setTip(m.fmWave_.tip());
            add(wave_);
            lines_.push_back([this](double x, double y) {  // two rows of values in Semitones
                wave_.setBox({x + std::round((rowW_ - SidWaveGrid::kWidth) / 2), y, double(SidWaveGrid::kWidth),
                              double(wave_.height())});
                return double(wave_.height()) + 2;
            });
            SliderRow& steps =
                addSlider("fmSteps", "Steps", m.fmSteps_, m.fmStepsv_, &m.labFmSteps_, {2, 3, "99"}, false);
            steps.alignTo = &ratio;
            sliderLine(steps);
            fmLegend_.setText(m.fmHint_.text());
            add(fmLegend_);
            lines_.push_back([this](double x, double y) {
                fmLegend_.setBox({x, y, rowW_, 12});  // the width first: the line count follows it
                const double h = 12.0 * fmLegend_.lineCount();
                fmLegend_.setBox({x, y, rowW_, h});
                return h;
            });
        } else if (gen_ == int(Generator::SyncBuzzer)) {
            // Tuning's name toggles its box, as YM Pad's and Timer B's (bug review).
            ButtonItem& tuned = addButton("buzTuned", m.buzTuned_);
            SwitchLabel& tune = addSwitch("Tuning", tuned.button);
            const double lw = tune.naturalWidth();
            lines_.push_back([&tune, &tuned](double x, double y) {
                const double h = tuned.button.naturalHeight();
                tune.setBox({x, y + (h - 16) / 2, tune.naturalWidth(), 16});
                tuned.button.setBox({x + tune.naturalWidth() + kGap, y, tuned.button.naturalWidth(), h});
                return h;
            });
            const struct {
                const char* id;
                const char* label;
                gemui::Slider& s;
                gemui::ValueField& f;
                gemui::Label& l;
                FieldSpec spec;
            } rows[] = {{"buzN", "N", m.buzN_, m.buzNv_, m.labBuzN_, {2, 0, "99"}},
                        {"buzD", "D", m.buzD_, m.buzDv_, m.labBuzD_, {2, 0, "99"}},
                        {"buzFine", "Fine", m.buzFine_, m.buzFinev_, m.labBuzFine_, {4, 0, ""}}};
            for (const auto& d : rows) {
                SliderRow& r = addSlider(d.id, d.label, d.s, d.f, &d.l, d.spec, false);
                r.labelW = lw;
                sliderLine(r);
            }
            // YM Pad, a check box after its name at the left; Presets, a menu, at the right, as in the main window
            // (Indus, 23/11/2026 09:03).
            ButtonItem& pad = addButton("buzPad", m.buzPad_);
            ButtonItem& presets =
                addButton("buzPresets", m.buzPresets_, [&m](gemui::Button& b) { m.buzPresetsMenu(b); });
            SwitchLabel& padLab = addSwitch("YM Pad", pad.button);
            // A check box after its name at the left, a menu at the right (YM Pad and Presets, Timer B and its shape).
            const auto switchMenuLine = [this](SwitchLabel& name, ButtonItem& box, ButtonItem& menu) {
                lines_.push_back([this, &name, &box, &menu](double x, double y) {
                    const double h = menu.button.naturalHeight(), ch = box.button.naturalHeight();
                    name.setBox({x, y + (h - 16) / 2, name.naturalWidth(), 16});
                    box.button.setBox(
                        {x + name.naturalWidth() + kGap, y + std::round((h - ch) / 2), box.button.naturalWidth(), ch});
                    const double mw = menu.button.naturalWidth();
                    menu.button.setBox({x + rowW_ - mw, y, mw, h});
                    return h;
                });
            };
            switchMenuLine(padLab, pad, presets);
            // Timer B, its shape and its detune, as in the GENERATOR frame (item 5 of the review: the track's every
            // other Sync Buzzer setting is here).
            ButtonItem& tb = addButton("buzTbOn", m.buzTbOn_);
            ButtonItem& tbShape =
                addButton("buzTbShape", m.buzTbShape_, [&m](gemui::Button& b) { m.buzTbShapeMenu(b); });
            switchMenuLine(addSwitch("Timer B", tb.button), tb, tbShape);
            SliderRow& det =
                addSlider("buzTbDet", "Detune", m.buzTbDet_, m.buzTbDetv_, &m.labBuzTbDet_, {5, 0, ""}, false);
            sliderLine(det);
            std::vector<ButtonItem*> steps;
            for (int k = 0; k < ymengine::kBuzzSteps; ++k)
                steps.push_back(&addButton("buzzStep" + std::to_string(k), m.buzzStep_[size_t(k)],
                                           [&m, k](gemui::Button& b) { m.buzzStepMenu(k, b); }));
            lines_.push_back([this, steps](double x, double y) {
                // Four buttons of the GENERATOR frame's size, centred.
                const double bw = std::floor((kFrameW - 3 * kStepGap) / 4), bh = icons::kShapes[0].bitmap().h + 8;
                const double bx = x + std::round((rowW_ - (4 * bw + 3 * kStepGap)) / 2);
                for (size_t k = 0; k < steps.size(); ++k)
                    steps[k]->button.setBox({bx + double(k % 4) * (bw + kStepGap), y + double(k / 4) * (bh + kStepGap),
                                             bw, bh});
                const double stepRows = double((steps.size() + 3) / 4);  // four rows of four
                return stepRows * bh + (stepRows - 1) * kStepGap;
            });
            // Steps, then the R13 / EP switch at the end of the row, no title over the steps nor unit, as in the
            // GENERATOR frame (item 6 of the review).
            SliderRow& len = addSlider("buzzLen", "Steps", m.buzzLen_, m.buzzLenv_, &m.labBuzzLen_, {2, 0, "99"}, false);
            ButtonItem& view = addButton("buzzView", m.buzzView_);
            lines_.push_back([this, &len, &view](double x, double y) {
                const double h = view.button.naturalHeight(), vw = view.button.naturalWidth();
                const double ry = y + std::round((h - 16) / 2);
                const double lw = len.label.naturalWidth(), fw = len.field.naturalWidth();
                const double vx = x + rowW_ - vw, fx = vx - kGap - fw;
                len.label.setBox({x, ry, lw, 16});
                len.slider.setBox({x + lw + kGap, ry, std::max(0.0, fx - kGap - (x + lw + kGap)), 16});
                len.field.setBox({fx, ry, fw, 16});
                len.unit.setBox({fx + fw, ry, 0, 16});
                view.button.setBox({vx, y, vw, h});
                return h;
            });
        } else {
            add(none_);
            lines_.push_back([this](double x, double y) {
                none_.setBox({x, y, rowW_, 12});
                return 12.0;
            });
        }
    } else if (kind_ == Kind::Source) {
        gen_ = m.seq_.stepSound(step_).gen;
        // The cell's source, or the track's (0): what it uses (SRC menu: Tone, Noise, Tone+Noise, then the same with
        // the envelope, and Off).
        bool noise = false, env = false;
        if (value_ > 0) {
            noise = (ymengine::seqMixBits(value_) & 2) != 0;
            env = ymengine::seqMixEnv(value_);
        } else {
            noise = m.iv(plugin::Track::Noise) != 0;
            env = m.iv(plugin::Track::VolMode) == 1;
        }
        const bool buzzer = gen_ == int(Generator::SyncBuzzer);  // the envelope alone (restoreMix)
        // As the SOURCE frame of the main window (Indus, 04/11/2026 03:56): the Noise title over Period and
        // Attack, in the label column of Volume and Level, then a rule before Volume.
        headingLine(addHeading("Noise"));
        SliderRow& np = addSlider("np", "Period", m.np_, m.npv_, nullptr, {2, 1, ""}, false);
        np.ownDim = true;
        // The noise of the source, or Attack's on a source without it: both play on the noise period.
        const bool srcNoise = noise && !buzzer;
        np.ownDimmed = !srcNoise && m.extras_.tracks[size_t(m.cur_)].patch.attackNoise == 0;
        np.labelW = 58;  // the label column of the SOURCE frame, px
        sliderLine(np);
        // Attack noise: greyed on a source that plays noise already.
        SliderRow& atk = addSlider("atk", "Attack", m.atkNoise_, m.atkNoisev_, nullptr, {2, 1, ""}, false);
        atk.ownDim = true;
        atk.ownDimmed = srcNoise;
        atk.labelW = 58;
        sliderLine(atk);
        add(srcRule_);
        lines_.push_back([this](double x, double y) {
            srcRule_.setBox({x, y, rowW_, 2});
            return 2.0;
        });
        SliderRow& vol = addSlider("vol", "Volume", m.vol_, m.volv_, nullptr, {2, 1, ""}, false);
        vol.ownDim = true;
        vol.ownDimmed = (env && gen_ != int(Generator::Sid)) || buzzer;
        vol.labelW = 58;
        sliderLine(vol);
        SliderRow& level = addSlider("level", "Level", m.level_, m.levelv_, nullptr, {3, 0, ""}, false);
        level.labelW = 58;
        sliderLine(level);
    } else {
        gen_ = m.seq_.stepSound(step_).gen;
        // ENV: the envelope frequency, then the EP (R11-R12 period) field, which has no slider of its own.
        SliderRow& ef = addSlider("ef", "Env freq", m.ef_, m.efv_, &m.labEf_, {4, 0, "999.9"}, true);
        ef.unit.setText("Hz");
        sliderLine(ef);
        gemui::Label& ep = addHeading("EP =");
        auto epRow = std::make_unique<SliderRow>();
        SliderRow& r = *epRow;
        r.id = "ep";
        r.srcField = &m.epv_;
        r.srcLabel = &m.labEp_;
        r.field.setMinChars(8);
        r.field.setTip(m.epv_.tip());
        r.field.onCommit = [f = &m.epv_](const std::string& t) { return f->onCommit && f->onCommit(t); };
        add(r.field);
        rows_.push_back(std::move(epRow));
        lines_.push_back([&ep, &r](double x, double y) {
            ep.setBox({x, y, ep.naturalWidth(), 16});
            r.field.setBox({x + ep.naturalWidth() + kGap, y, r.field.naturalWidth(), 16});
            return 16.0;
        });
    }
    add(hint_);
    lines_.push_back([this](double x, double y) {
        hint_.setBox({x, y + 4, rowW_, 12});
        return 16.0;
    });
}

std::string StepSoundWindow::titleText() const {
    static constexpr const char* kKinds[] = {"GENERATOR", "SOURCE", "ENVELOPE"};
    std::string t = std::string(kKinds[int(kind_)]) + " - " + std::to_string(m_.cur_ + 1);
    if (kind_ == Kind::Generator) {
        static constexpr const char* kGens[] = {"Chip Voice", "SID Voice", "Digidrum", "Sync Buzzer",
                                                "Chipdrum",   "DMA",       "FM Voice"};
        t += std::string(" [") + kGens[std::clamp(gen_, 0, 6)] + "]";
    }
    return t;
}

// Copies the main window's state into the mirrors: slider ranges and values (not one being dragged), field texts (not
// one being typed), greying (the cell's own for the SRC rows), visibility of the SID wave rows, the buttons, the wave
// grid; then the layout.
void StepSoundWindow::refresh() {
    if (!visible()) return;
    if (m_.cur_ != track_) {  // the cell was the other track's
        close();
        return;
    }
    setTitle(titleText());
    for (auto& rp : rows_) {
        SliderRow& r = *rp;
        const bool dimmed = r.ownDim && r.ownDimmed;
        if (r.src) {
            // The range too: Width goes up to Steps - 1.
            if (r.slider.min() != r.src->min() || r.slider.max() != r.src->max())
                r.slider.setRange(r.src->min(), r.src->max(), r.src->step());
            if (!r.held) r.slider.setValue(r.src->value());
            r.slider.setEnabled(r.ownDim ? !dimmed : r.src->enabled());  // the cell's source, not the track's
        }
        if (r.srcField) {
            if (!r.field.editing()) r.field.setText(r.srcField->text());
            r.field.setDim(r.ownDim ? dimmed : r.srcField->opacity() < 1);
        }
        r.label.setDim((!r.ownDim && r.srcLabel && r.srcLabel->dim()) || dimmed);
        r.pre.setDim(r.label.dim());
        r.unit.setDim(r.label.dim());
        // Steps hidden with Base, Period with Sine or Bounce, Width with Square: the
        // form of the track's SID wave, whatever its generator, unlike the visibility of the main window's rows.
        const bool shown = !r.showWith || r.showWith();
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&r.label, &r.slider, &r.pre, &r.field, &r.unit})
            w->setVisible(shown);
    }
    for (auto& bp : buttons_) {
        ButtonItem& b = *bp;
        b.button.setText(b.src->text());
        b.button.setIcon(b.src->icon());
        b.button.setOn(b.src->on());
        b.button.setEnabled(b.src->enabled());
    }
    for (auto& l : switches_) l->follow();  // bound to this build's boxes
    if (wave_.parent() == this && gen_ == int(Generator::Fm)) {
        wave_.copyScale(m_.fmWave_);  // its scale
        wave_.setState(m_.fmWave_.state());
    } else if (wave_.parent() == this) {
        wave_.setState(m_.sidWave_.state());
        wave_.setVisible(m_.waveForm() != MainWindow::WaveForm::Base);
    }
    hint_.setText("Shared by every step of track " + std::to_string(m_.cur_ + 1));
    layout();
}

void StepSoundWindow::layout() {
    // Wide enough for the hint and for the title between the boxes of the bar.
    const double titleW = gemui::Font::width(titleText(), 16) + 2 * gemui::TitleBar::kBox + 16;
    rowW_ = std::max({kFrameW, std::ceil(hint_.naturalWidth()), std::ceil(titleW - 2 * kPad)});
    const Rect b = bounds();
    const gemui::Point o = contentOrigin();
    double y = o.y + kPad;
    for (size_t i = 0; i < lines_.size(); ++i)
        y += lines_[i](o.x + kPad, y) + (i + 1 < lines_.size() ? kRowMargin : 0);
    y = okCancel_.layout(o.x + kPad, o.x + kPad + rowW_, y + kPad, 24);
    const double w = rowW_ + 2 * kPad + 2 * kInset, h = y + kPad - b.y + kInset;
    if (std::abs(h - b.h) > 0.5 || std::abs(w - b.w) > 0.5) {
        place({double(b.x), double(b.y), w, h});
        repaint();
    }
}

gemui::Slider* StepSoundWindow::slider(std::string_view id) noexcept {
    for (auto& r : rows_)
        if (r->id == id && r->src) return &r->slider;
    return nullptr;
}

gemui::ValueField* StepSoundWindow::field(std::string_view id) noexcept {
    for (auto& r : rows_)
        if ((r->src ? r->id + "v" : r->id) == id) return &r->field;
    return nullptr;
}

gemui::Button* StepSoundWindow::button(std::string_view id) noexcept {
    for (auto& b : buttons_)
        if (b->id == id) return &b->button;
    return nullptr;
}

const gemui::Label* StepSoundWindow::label(std::string_view id) const noexcept {
    for (auto& r : rows_)
        if (r->id == id) return &r->label;
    return nullptr;
}

std::optional<Rect> StepSoundWindow::rectOf(std::string_view id) const {
    if (!visible()) return std::nullopt;
    if (id == "stepWin") return bounds();
    if (id == "stepWave" && wave_.parent() == this && wave_.visible()) return wave_.bounds();
    if (id == "stepNone" && none_.parent() == this) return none_.bounds();
    if (id == "stepRule" && srcRule_.parent() == this) return srcRule_.bounds();
    if (id == "stepCancel") return okCancel_.cancelButton().bounds();
    if (id == "stepOk") return okCancel_.okButton().bounds();
    auto* self = const_cast<StepSoundWindow*>(this);
    const auto shown = [](const gemui::Widget& w) {
        return w.showing() ? std::optional<Rect>(w.bounds()) : std::nullopt;
    };
    if (gemui::Slider* s = self->slider(id)) return shown(*s);
    if (gemui::ValueField* f = self->field(id)) return shown(*f);
    if (gemui::Button* b = self->button(id)) return shown(*b);
    return std::nullopt;
}

}  // namespace stym::pluginui
