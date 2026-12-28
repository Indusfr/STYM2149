// STYM2149 — pluginui: Mixer window (strips, faders, VU meters, pan, mute, solo, outputs)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype functions quoted in comments (buildMixer, refreshMixer, refreshOutMeter,
// openMixer, closeMixer, drawScopes, drawMeters, vuPct, pushMixUndo).
//
// The faders, pans, sends, M and S are host parameters set through MainWindow (MainWindow::set, bindSlider). Undo: a
// drag or a click pushes one mixer step (UndoEntry::Kind::Mix) before its first change, except the fader of a chip
// channel in 3-channel mode, a setting of the track (Kind::Track), and the Masters, which have none. The meters
// and oscilloscopes read the engine status, published by the audio thread about 30 times per second.
#include "pluginui/MixerWindow.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "gemui/Controls.h"
#include "gemui/Alert.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "gemui/Menu.h"
#include "plugincore/Mapping.h"
#include "ymcore/Ym2149.h"
#include "pluginui/MainWindow.h"

namespace stym::pluginui {

using gemui::Box;
using gemui::Rect;
using plugin::Global;
using plugin::paramIndex;
using plugin::psgParam;
using plugin::Track;
namespace colors = gemui::colors;

namespace {

// Layout of a strip, in pixels, from the prototype's CSS at 100 % (.mstrip, flex as a centred column, 4 px gap):
// heights label 17, scope 22, fader and VU meter 96, pan 16 (16 to 64 channels), M 17, S 17.
// The strips' widths, Settings > DISPLAY > Mixer strips (Indus, 23-24/11/2026): Narrow, the original strips of
// 60 px (a fader 16 px wide, its meter 7 px); Medium, mock-up A, every strip of every mode, mono or stereo, 76 px (fader 20 px, meter 12 px, 6 px apart); Wide, mock-up B, 92 px (fader 24 px, meter 16 px). A stereo
// side: its fader and its meter 3 px apart, the two sides 4 px apart.
struct StripDims {
    double strip;             // every strip, mono or stereo (Indus, 24/11/2026 06:59)
    double fader, meter;      // widths of a fader and of its meter
    double monoGap, monoLeft; // a mono strip: between the fader and the meter; the fader's left edge from the centre
    double rowW;              // pan, send and insert
    double scope;             // an oscilloscope (a side's, stereo); 0: the strip's width
};
constexpr StripDims kStripDims[3] = {{60, 16, 7, 8, -13, 60, 30},
                                     {76, 20, 12, 6, -19, 72, 0},
                                     {92, 24, 16, 6, -23, 88, 0}};
constexpr double kSideGap = 3;
constexpr double kGap = 4;
constexpr double kLabelH = 17, kScopeH = 22, kRowH = 96, kPanH = 16;
// The YM voices of a PSG in stereo, as its button shows them.
constexpr std::array<const char*, 3> kYmStereo = {"Mono", "ABC", "ACB"};
constexpr double kPad = 8;                        // inner padding of the window's body (.mixbody: padding 8)
// Rows of the outputs under the strips: label width, gap, minimum width of the horizontal meter; row height, margin
// between rows, height of the horizontal meter.
constexpr double kOutLabelW = 44, kOutGap = 8, kOutMinW = 150;
constexpr double kOutRowH = 16, kOutRowMargin = 6, kVuhH = 11;
constexpr double kValueH = 8;  // value under a fader or a pan, 6×6 font
constexpr int kPaneStrips = 16;  // strips of 32 channels shown side by side before the pane scrolls
constexpr double kPeakW = 28;    // the peak under a meter
constexpr double kPeakH = 10;  // its row
constexpr double kStripTint = 0.3;  // how much of the track's colour on the ground of its strip

// A slider's value as shown under it: rounded to an integer, with a "+" for positive values when `sign` (pans).
std::string number(double v, bool sign) {
    const long n = std::lround(v);
    return (sign && n > 0 ? "+" : "") + std::to_string(n);
}

// A typed value: its first number, rounded and clamped to the slider's range; nothing when the text
// holds none.
std::optional<double> typedValue(const gemui::Slider& s, const std::string& text) {
    const auto typed = gemui::typedNumber(text);
    if (!typed) return std::nullopt;
    return std::clamp(std::round(*typed), s.min(), s.max());
}

}  // namespace

// ------------------------------------------------------------------------------------------- MiniScope

MiniScope::MiniScope() { setPoints({}); }

void MiniScope::setPoints(std::span<const float> points) {
    // 26 points taken every 128/26 points, y = H/2 - v × H × 0.85 (drawScopes). Without anti-aliasing
    // (STYM2149_SPEC.md §6.1): column x carries the segment from x to x + 1 (1 px canvas stroke, flat ends), from the
    // row of one to that of the other. Repainted only when the picture changed.
    const Canvas before = canvas_;
    canvas_.clear(colors::kWhite);
    const size_t n = points.size();
    auto row = [&](int x) {
        const double v = n ? double(points[size_t(x) * n / kW]) : 0.0;
        return int(std::floor(std::clamp(kH / 2.0 - v * kH * 0.85, -1.0, double(kH))));
    };
    int y0 = row(0);
    for (int x = 0; x + 1 < kW; ++x) {
        const int y1 = row(x + 1);
        canvas_.fill(x, std::min(y0, y1), 1, std::abs(y1 - y0) + 1, colors::kBlack);
        y0 = y1;
    }
    if (!(canvas_ == before)) repaint();
}

void MiniScope::paint(gemui::Painter& p) {
    const Rect r = bounds();
    p.frame(r, 2, colors::kBlack);
    canvas_.blit(p, r.inset(2));
}

void MiniScope::mouseDown(const gemui::MouseEvent& e) { pressed_ = e.button == gemui::MouseButton::Left; }

void MiniScope::mouseUp(const gemui::MouseEvent& e) {
    // Browser click: press and release on the canvas.
    const bool click = pressed_ && bounds().contains(e.pos);
    pressed_ = false;
    if (click && onClick) onClick();
}

// --------------------------------------------------------------------------------------------- VuMeter

void VuMeter::setLevel(double fill, double hold, bool clip) {
    if (fill == fill_ && hold == hold_ && clip == clip_) return;
    const double f0 = fill_, h0 = hold_;
    const bool whole = clip != clip_;
    fill_ = fill;
    hold_ = hold;
    clip_ = clip;
    if (whole) {
        repaint();
        return;
    }
    // Only the span that changes along the meter: between the old and new fill, and the old and new peak hold, plus
    // 2 px for the rounding. At 200 % a Mixer redraws a few lines per meter instead of whole columns.
    const Rect in = bounds().inset(2);
    const double len = horizontal_ ? in.w : in.h;
    double lo = len, hi = 0;
    if (f0 != fill) lo = len * std::min(f0, fill) / 100, hi = len * std::max(f0, fill) / 100;
    const auto mark = [&](double h) {
        if (h <= 1) return;
        lo = std::min(lo, len * h / 100 - 2);
        hi = std::max(hi, len * h / 100 + 2);  // the mark: 2 px before (Color) or after (ST) the level
    };
    if (h0 != hold) mark(h0), mark(hold);
    if (hi < lo) return;
    const int a = std::max(0, int(std::floor(lo)) - 2), b = std::min(int(len), int(std::ceil(hi)) + 2);
    if (b <= a) return;
    if (horizontal_) repaint({in.x + a, in.y, b - a, in.h});
    else repaint({in.x, in.bottom() - b, in.w, b - a});
}

// White ground and 2 px frame; the fill grows from the bottom (vertical) or the left (horizontal), the peak hold is a
// 2 px black line, hidden at 1 % and below.
void VuMeter::paint(gemui::Painter& p) {
    const Rect r = bounds();
    // In Color, the colours of the Tracker's VU meters (Indus, 18/11/2026 05:24).
    if (gemui::falconLook()) {
        p.frame(r, 2, colors::kBlack);
        paintColourLevel(p, r.inset(2), fill_, hold_, clip_, !horizontal_);
        return;
    }
    p.fill(r, colors::kWhite);
    p.frame(r, 2, colors::kBlack);
    // Fill and peak in % of the inner box (position:absolute, overflow:hidden).
    const Box b = box();
    const Box in{b.x + 2, b.y + 2, b.w - 4, b.h - 4};
    const Rect clipR = r.inset(2);
    const gemui::Color fillC = colors::kBlack;  // monochrome: no red, clipped or not (Indus, 02/12/2026)
    if (horizontal_) {
        const double w = in.w * fill_ / 100;
        p.fill(Box{in.x, in.y, w, in.h}.snapped().intersect(clipR), fillC);
        if (hold_ > 1) p.fill(Box{in.x + in.w * hold_ / 100, in.y, 2, in.h}.snapped().intersect(clipR), colors::kBlack);
    } else {
        const double h = in.h * fill_ / 100;
        p.fill(Box{in.x, in.bottom() - h, in.w, h}.snapped().intersect(clipR), fillC);
        if (hold_ > 1)
            p.fill(Box{in.x, in.bottom() - in.h * hold_ / 100 - 2, in.w, 2}.snapped().intersect(clipR), colors::kBlack);
    }
}

// ------------------------------------------------------------------------------------------- OutNeedle

void OutNeedle::setName(std::string name) {
    if (name == name_) return;
    name_ = std::move(name);
    repaint();
}

double OutNeedle::place(double db) noexcept {
    if (!std::isfinite(db) || db <= kFloorDb) return 0;
    const double floor = std::pow(10.0, kFloorDb / 20);
    return std::clamp((std::pow(10.0, std::min(db, 0.0) / 20) - floor) / (1 - floor), 0.0, 1.0);
}

// A VU meter's ballistics at about 30 calls a second: nearly half of the way up, a sixth of the way down.
void OutNeedle::push(double peak) {
    const double db = peak > 0 && std::isfinite(peak) ? std::max(kFloorDb, 20 * std::log10(peak)) : kFloorDb;
    const double level = level_, hold = hold_;
    level_ += (db - level_) * (db > level_ ? 0.45 : 0.16);
    if (std::abs(level_ - db) < 0.01) level_ = db;  // settled: no repaint at the floor in silence
    if (level_ >= hold_) {
        hold_ = level_;
        holdAge_ = 0;
    } else if (++holdAge_ >= 30) {
        hold_ = level_;
        holdAge_ = 0;
    }
    if (level_ != level || hold_ != hold) repaint();  // only when it moved (review 23/11/2026, B13)
}

void OutNeedle::reset() {
    level_ = hold_ = kFloorDb;
    holdAge_ = 0;
    repaint();
}

void OutNeedle::paint(gemui::Painter& p) {
    static const std::array<DialMark, 5> kMarks = {
        {{place(-20), "-20"}, {place(-10), "-10"}, {place(-6), "-6"}, {place(-3), "-3"}, {place(0), "0", 0.5}}};
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    p.frame(r, 2, colors::kBlack);
    paintNeedleDial(p, r, kMarks, place(-3), 1, place(level_), place(hold_), hold_ > level_ + 0.5);
    const int edge = gemui::falconLook() ? 4 : 2;
    p.textAt(name_, r.x + edge + 3, r.bottom() - edge - 3, 8, colors::kBlack, 0, gemui::Face::kSmall);
}

// ------------------------------------------------------------------------------------------- MixButton, PeakBox

// With onPress set, a left press acts at once (M and S toggle on the press, not on the release) and the drag that
// follows sweeps the row; otherwise the normal button behaviour.
void MixButton::mouseDown(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Left && onPress && enabled()) {
        pressing_ = true;
        onPress(e.mods);
        return;
    }
    gemui::Button::mouseDown(e);
}

void MixButton::mouseDrag(const gemui::MouseEvent& e) {
    if (pressing_ && onSweep) onSweep(e.pos);
}

void MixButton::mouseUp(const gemui::MouseEvent& e) {
    if (pressing_) {
        pressing_ = false;
        return;
    }
    gemui::Button::mouseUp(e);
}

void PeakBox::set(double db, bool clip) {
    if (db == db_ && clip == clip_) return;
    db_ = db;
    clip_ = clip;
    repaint();
}

std::string PeakBox::text() const { return MixerWindow::dbText(db_); }

// The dB text centred in the 6×6 font, white on red after a clip.
// Dark then light in the Color look (the Sequencer window's trackRule, turned upright); grey in the Mono look.
void StripRule::paint(gemui::Painter& p) {
    const gemui::Rect r = bounds();
    if (gemui::falconLook()) {
        p.fill({r.x, r.y, 1, r.h}, gemui::Color{0xFF333333});
        p.fill({r.x + 1, r.y, 1, r.h}, colors::kPaper);
    } else {
        p.fill({r.x, r.y, 1, r.h}, gemui::Color{0xFF808080});
    }
}

void PeakBox::paint(gemui::Painter& p) {
    const gemui::RawText raw;  // a number
    const Rect r = bounds();
    // A clipped peak on red in Color, on black in monochrome (Indus, 02/12/2026 05:15).
    p.fill(r, clip_ ? (gemui::falconLook() ? VuMeter::kClip : colors::kBlack) : colors::kWhite);
    p.frame(r, 1, colors::kBlack);
    const std::string t = text();
    const int w = int(t.size()) * 6;
    p.text(t, r.x + (r.w - w) / 2, r.y + (r.h - 6) / 2 - 1, int(kValueH), clip_ ? colors::kWhite : colors::kBlack, 0,
           gemui::Face::kSmall);
}

void PeakBox::mouseDown(const gemui::MouseEvent& e) {
    if (e.button == gemui::MouseButton::Left && onReset) onReset(e.mods);
}

// ------------------------------------------------------------------------------------------- construction

MixerWindow::MixerWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    // Initial size only: layout() resizes the window to its strips when it opens.
    place({double(kX), double(kY), 1048, 325});
    // Resizable (Indus, 23/11/2026): narrower, the strips scroll under their bar; wider, more strips side by
    // side; taller, longer faders and meters.
    setResizable(true);
    // The size asked, kept as the other resizable windows' ("mixerSize", 0x0: the content's; review 23/11/2026).
    if (const auto size = sizePreference(m_.host_, "mixerSize", 'x')) {
        userW_ = std::clamp(size->first, 0, kPrefSizeMax);
        userH_ = std::clamp(size->second, 0, kPrefSizeMax);
    }
    onResize = [this](int w, int h) {
        // The full box and back: the size asked before it comes back, the content's included (review 23/11/2026, B9).
        if (full()) {
            if (!fullWas_) savedW_ = userW_, savedH_ = userH_;
            fullWas_ = true;
            userW_ = w;
            userH_ = h;
        } else if (fullWas_) {
            fullWas_ = false;
            userW_ = savedW_;
            userH_ = savedH_;
        } else {
            userW_ = w;
            userH_ = h;
        }
        if (!full()) m_.host_.setPreference("mixerSize", std::to_string(userW_) + "x" + std::to_string(userH_));
        layout();
    };
}

void MixerWindow::build() {
    setTitle("MIXER");
    // Prototype ids of the sliders that MIDI learn can learn: volume and pan.
    for (size_t i = 0; i < strips_.size(); ++i) {
        strips_[i].fader.setId("mixFad" + std::to_string(i));
        strips_[i].faderR.setId("mixFadR" + std::to_string(i));
        strips_[i].pan.setId("mixPan" + std::to_string(i));
        strips_[i].send.setId("mixSend" + std::to_string(i));  // the V-Pots' Send mode
    }
    // .mstrip .btn: 11 px, margins 1 px / 4 px, 22 px at least; written three times before (O-C9).
    const auto styleButtons = [](std::initializer_list<gemui::Button*> bs) {
        for (gemui::Button* b : bs) {
            b->setPx(11);
            b->setPadding(1, 4);
            b->setMinWidth(22);
        }
    };
    // A value under its slider: the 6x6 font, centred, 3 characters at least (4 for a pan); the volumes under
    // the faders in 8x8.
    const auto styleValues = [](std::initializer_list<gemui::ValueField*> fs) {
        for (gemui::ValueField* f : fs) {
            f->setPx(int(kValueH));
            f->setFace(gemui::Face::kSmall);
            f->setCentered(true);
            f->setMinChars(3);
        }
    };
    auto style = [&](Strip& s) {
        styleButtons({&s.label, &s.mute, &s.solo, &s.muteR, &s.soloR, &s.mono, &s.link, &s.fx});
        styleValues({&s.faderVal, &s.faderRVal, &s.panVal, &s.sendVal, &s.insVal});
        s.panVal.setMinChars(4);
        // Label: name of the track in a 36 px strip in 3-channel mode ("Digi"): 6×6 font.
        s.label.setFace(gemui::Face::kSmall);
        s.fader.setVertical(true);
        s.fader.setRange(0, 100, 1);
        s.faderR.setVertical(true);
        s.faderR.setRange(0, 100, 1);
        s.faderR.setTip("Volume of the right side (both with Link)");
        s.muteR.setTip("Mute the right side (both with Link)");
        s.soloR.setTip("Solo the right side (both with Link)");
        s.link.setTip("Link: one Volume, M and S for both sides; off: each side its own");
        s.mono.setTip("Mono: one fader, M, S and oscilloscope for both sides; a stereo sample mixed");
        s.pan.setRange(-100, 100, 1);
        s.pan.setTip("Pan");
        s.send.setArrows(false);  // like the pan
        s.send.setRange(0, 100, 1);
        s.send.setTip("Send to the chorus and reverb of Master FX and to the delay, after the fader");
        s.ins.setArrows(false);
        s.ins.setRange(0, 100, 1);
        s.fx.setTip("Track FX: the effects of this track (Ctrl+J)");
        s.peak.setTip("Highest peak since a click on it, in dB; red after a clip (Alt+click: every strip)");
        s.peakR.setTip("Highest peak of the right side since a click on it, in dB; red after a clip");
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
                 &s.back, &s.label, &s.scope, &s.scopeR, &s.fader, &s.faderR, &s.vu, &s.vuR, &s.pan, &s.send, &s.ins,
                 &s.faderVal, &s.faderRVal, &s.panVal, &s.sendVal, &s.insVal, &s.mute, &s.solo, &s.muteR, &s.soloR,
                 &s.mono, &s.link, &s.fx, &s.peak, &s.peakR, &s.sep})
            pane_.add(*w);
    };
    add(pane_);  // the strips
    // Scrolled by the window's bottom edge bar (Indus, 23/11/2026), no more by a bar of its own.
    pane_.setOwnBars(false);
    setEdgeBars(kBarW);
    hbar_.setHorizontal(true);
    vbar_.setId("mixVBar");
    hbar_.setId("mixHBar");
    hbar_.setTip("The strips shown (Shift+wheel too)");
    add(vbar_);
    add(hbar_);
    hbar_.onChange = [this](double v) { pane_.scrollTo({int(std::lround(v)), pane_.scroll().y}); };
    pane_.onScroll = [this] { hbar_.setValue(pane_.scroll().x); };
    for (Strip& s : strips_) style(s);
    // PSG strips: label in the strips' font, fader, value, M and S.
    for (size_t k = 0; k < psgs_.size(); ++k) {
        PsgStrip& g = psgs_[k];
        g.label.setText("PSG " + std::to_string(k + 1));
        g.label.setPx(11);
        g.label.setFace(gemui::Face::kSmall);
        g.label.setAlign(gemui::Label::Align::Center);
        g.fader.setId("mixPsg" + std::to_string(k));
        g.fader.setVertical(true);
        g.fader.setRange(0, 100, 1);
        g.fader.setTip("PSG level: the whole PSG, before the Master");
        g.fader2.setId("mixPsgR" + std::to_string(k));
        g.fader2.setVertical(true);
        g.fader2.setRange(0, 100, 1);
        g.fader2.setTip("PSG level of the right side (both with Link)");
        g.pan.setRange(-100, 100, 1);
        g.pan.setTip("Balance of the PSG (double click: centre)");
        g.link.setTip("Link: one level for both sides of the PSG; off: a level for each");
        g.out.setId("mixPsgOut" + std::to_string(k));
        g.out.setTip("Output of the PSG on the stereo Master: left, right or both");
        g.scopeR.setTip("Right side of the PSG");
        g.peak.setTip("Highest peak of the PSG since a click on it, in dB; red after a clip (Alt+click: every strip)");
        g.peakR.setTip("Highest peak of the PSG's right side since a click on it, in dB; red after a clip");
        styleButtons({&g.mute, &g.solo, &g.link, &g.out, &g.ym});
        g.ym.setId("mixPsgYm" + std::to_string(k));
        g.ym.setPopup(true);  // a pop-up button (Indus, 06/12/2026 05:29)
        g.ym.setTip("The YM voices: in the middle as on an ST, or from left to right (ABC, ACB) as the ST's stereo "
                    "modification");
        g.width.setId("mixPsgYmWidth" + std::to_string(k));
        g.width.setRange(0, 100, 1);
        g.width.setTip("Width of the PSG's YM voices in ABC or ACB, in % (double click: 100)");
        g.mute.setTip("Mute the whole PSG");
        g.solo.setTip("Solo the whole PSG (with the other PSG soloed)");
        styleValues({&g.val, &g.val2, &g.panVal, &g.widthVal});
        g.widthVal.setMinChars(3);
        g.val.setFace(gemui::Face::kSystem);  // the volumes in 8x8
        g.val2.setFace(gemui::Face::kSystem);
        g.panVal.setMinChars(4);
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&g.label, &g.fader, &g.fader2, &g.val, &g.val2,
                                                                      &g.pan, &g.panVal, &g.scope, &g.scopeR, &g.mute,
                                                                      &g.solo, &g.link, &g.out, &g.ym, &g.rule, &g.vu,
                                                                      &g.vuR, &g.peak, &g.peakR, &g.width, &g.widthVal})
            pane_.add(*w);
    }
    master_.setVertical(true);
    master_.setRange(0, 100, 1);
    master_.setTip("Master: level of the mix, before the Output of the main window");
    // Two Masters (seventh DAW test, item 83): second fader, balance and Link, styled like the strips'.
    master2_.setVertical(true);
    master2_.setRange(0, 100, 1);
    masterPan_.setRange(-100, 100, 1);
    masterPan_.setTip("Balance of the outputs (double click: centre)");
    ymStereo_.setPopup(true);  // a pop-up button (Indus, 06/12/2026 05:29)
    ymWidth_.setId("mixYmWidth");
    ymWidth_.setRange(0, 100, 1);
    ymWidth_.setTip("Width of the YM voices in ABC or ACB, in % (double click: 100)");
    styleButtons({&link_, &masterMono_, &masterFx_, &ymStereo_});
    masterMono_.setTip("Mono: the outputs mixed to mono, one Master");
    masterFx_.setTip("Master FX: the effects of the main output (Ctrl+U)");
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&masterSep_, &stripsRule_, &masterLab_, &master_, &master1Lab_,
                                                                  &master2Lab_, &master2_, &masterPan_, &masterVal_,
                                                                  &master2Val_, &masterPanVal_, &masterMono_, &link_,
                                                                  &masterFx_, &ymStereo_, &ymWidth_, &ymWidthVal_})
        add(*w);
    // Values: typed in place, as wide as the widest value of the slider or as their text, plus a
    // pixel on each side. The strips' are styled by style() (O-C9), which saves the vector built here.
    styleValues({&masterVal_, &master2Val_, &masterPanVal_, &ymWidthVal_});
    ymWidthVal_.setMinChars(3);
    masterVal_.setFace(gemui::Face::kSystem);  // the volumes in 8x8
    master2Val_.setFace(gemui::Face::kSystem);
    masterPanVal_.setMinChars(4);
    add(outLab_);
    add(outRLab_);
    add(outL_);
    add(outR_);
    for (VuMeter& v : masterVu_) add(v);
    for (MiniScope& sc : masterScope_) add(sc);
    master_.setId("mixMaster");    // a controller's rightmost fader, MIDI learn
    master2_.setId("mixMaster2");
    masterScope_[0].setId("mixMasterScope");
    masterScope_[1].setId("mixMasterScopeR");
    // A click opens the Master's Scope window (Indus, 05/12/2026 15:57), as a track's.
    for (MiniScope& sc : masterScope_) sc.onClick = [this] { m_.openScope(MainWindow::kMasterScope); };
    // A click on the outputs' bars or needles switches between them (Indus, 24/11/2026), as the reduction
    // meters of MASTER FX do: the preference of Settings > Mixer output. The needles start again from their
    // floor (C-12): hidden, they are not fed, so they would come back frozen where they were left.
    const auto outputs = [this](const char* mode) {
        return [this, mode] {
            m_.host_.setPreference("mixerOutput", mode);
            for (OutNeedle& n : outNeedle_) n.reset();
            layout();
            repaint();
        };
    };
    outL_.onClick = outR_.onClick = outputs("needle");
    outNeedle_[0].onClick = outNeedle_[1].onClick = outputs("bar");
    // The Master's meters show the same outputs and switch the same way (C-12): they were mute and inert.
    for (VuMeter* v : {&masterVu_[0], &masterVu_[1]}) v->onClick = outputs("needle");
    for (VuMeter* v : {&outL_, &outR_, &masterVu_[0], &masterVu_[1]})  // one text for the four (O-C9)
        v->setTip("Level of the output (click: as needles)");
    for (OutNeedle& n : outNeedle_) {
        n.setTip("Level of the output, as a VU meter (click: as bars; Settings > Mixer output)");
        add(n);
    }
    // the outputs' peaks, the loudness and the dB values.
    for (PeakBox& b : outPeak_) b.setTip("Highest peak of the output since a click on it, in dB; red after a clip");
    lufs_.setRaw(true);
    // The three values in the 8x16 font, dB a check box after its name (Indus, 22/11/2026 16:45-17:34).
    lufs_.setText("LUFS   M -inf   S -inf   I -inf");
    lufs_.setTip("Loudness of the output (EBU R128): momentary, short-term, integrated since a click on it");
    db_.setCheckLook(true);
    db_.setTip("The faders' values in dB");
    labDb_.bind(db_);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&outPeak_[0], &outPeak_[1], &lufs_, &labDb_, &db_})
        add(*w);
    lufs_.setId("mixLufs");
    db_.setId("mixDb");
}

void MixerWindow::wire() {
    // Closed: the window button of the main window goes off (closeMixer).
    onClose = [this] { m_.syncWindowButtons(); };
    // ---- The track strips: each control of strip i writes a parameter of track i.
    for (int i = 0; i < plugin::kTracks; ++i) {
        Strip& s = strips_[size_t(i)];
        s.label.onClick = [this, i] { m_.focusTrack(i); };  // the name focuses the track (focusCh)
        // Right click on the name: Rename... and, in the Color look, the track's colour.
        s.label.onContext = [this, i](gemui::Point) {
            std::vector<gemui::MenuItem> items;
            gemui::MenuItem rn;
            rn.label = "Rename...";
            if (m_.mode3()) {
                rn.disabled = true;
                rn.why = "In the 3-channel modes each track is a voice of the chip and keeps its name (A1, B1, C1, Digi, DMA)";
            } else rn.pick = [this, i] { m_.renameTrack(i); };
            items.push_back(std::move(rn));
            // Freeze: the track's part of the pattern as a DMA sample, the track muted.
            gemui::MenuItem fz;
            fz.label = "Freeze to a DMA sample";
            fz.pick = [this, i] { m_.freezeTrack(i); };
            items.push_back(std::move(fz));
            if (gemui::falconLook()) items.push_back(m_.trackColorItem(i));
            gemui::MenuList::open(m_.desk_, std::move(items), -1, strips_[size_t(i)].label.box(), false);
        };
        // FX (Indus, 03/11/2026 19:30): the track becomes the focused one, whose effects TRACK FX shows.
        s.fx.onClick = [this, i] {
            m_.focusTrack(i);
            m_.trackFx_.show();
        };
        s.scope.onClick = [this, i] { m_.openScope(i); };
        s.scopeR.onClick = [this, i] { m_.openScope(i); };
        // One undo step at the first move of each drag (fArm, pArm). A chip channel in 3 channels: its Volume. The
        // gesture start arms the step, then calls the one of bindSlider (which marks the slider as held).
        m_.bindSlider(s.fader, [this, i](double v) {
            Strip& st = strips_[size_t(i)];
            const bool volume = !panned(i);
            if (st.faderArmed) {
                if (volume) pushTrackUndo(i);
                else pushUndo();
                st.faderArmed = false;
            }
            m_.set(paramIndex(i, volume ? Track::Volume : Track::Level), float(v));
        });
        s.fader.onGestureStart = [this, i, start = s.fader.onGestureStart] {
            strips_[size_t(i)].faderArmed = true;
            start();
        };
        m_.bindSlider(s.pan, [this, i](double v) {
            Strip& st = strips_[size_t(i)];
            if (st.panArmed) {
                pushUndo();
                st.panArmed = false;
            }
            m_.set(paramIndex(i, Track::Pan), float(v));
        });
        s.pan.onGestureStart = [this, i, start = s.pan.onGestureStart] {
            strips_[size_t(i)].panArmed = true;
            start();
        };
        // Double click: pan to the centre. The prototype did not undo it; here, one undo step.
        s.pan.onDoubleClick = [this, i] {
            if (m_.iv(i, Track::Pan) == 0) return;
            pushUndo();
            m_.set(paramIndex(i, Track::Pan), 0.0f);
        };
        m_.bindSlider(s.send, [this, i](double v) {
            Strip& st = strips_[size_t(i)];
            if (st.sendArmed) {
                pushUndo();
                st.sendArmed = false;
            }
            m_.set(paramIndex(i, Track::Send), float(v));
        });
        s.send.onGestureStart = [this, i, start = s.send.onGestureStart] {
            strips_[size_t(i)].sendArmed = true;
            start();
        };
        // Insert: a setting of the track's sound, one undo step of the track per drag, like its effects.
        m_.bindSlider(s.ins, [this, i](double v) {
            Strip& st = strips_[size_t(i)];
            if (st.insArmed) {
                pushTrackUndo(i);
                st.insArmed = false;
            }
            setInsert(i, v);
        });
        s.ins.onGestureStart = [this, i, start = s.ins.onGestureStart] {
            strips_[size_t(i)].insArmed = true;
            start();
        };
        s.mute.onClick = [this, i] { toggle(i, Track::Mute); };
        s.solo.onClick = [this, i] { toggle(i, Track::Solo); };
        // at the press, Ctrl on S a solo alone, Alt all the tracks, a drag along the row the others.
        s.mute.onPress = [this, i](gemui::Modifiers mods) { pressMs(i, Track::Mute, mods); };
        s.solo.onPress = [this, i](gemui::Modifiers mods) { pressMs(i, Track::Solo, mods); };
        s.muteR.onPress = [this, i](gemui::Modifiers mods) {
            pressMs(i, m_.iv(i, Track::Link) != 0 ? Track::Mute : Track::MuteR, mods);
        };
        s.soloR.onPress = [this, i](gemui::Modifiers mods) {
            pressMs(i, m_.iv(i, Track::Link) != 0 ? Track::Solo : Track::SoloR, mods);
        };
        for (MixButton* b : {&s.mute, &s.solo, &s.muteR, &s.soloR}) b->onSweep = [this](gemui::Point p) { sweepMs(p); };
        // A double click on the name renames the track (as the Tracker's).
        s.label.onDoubleClick = [this, i] {
            if (!m_.mode3()) m_.renameTrack(i);
        };
        s.peak.onReset = [this, i](gemui::Modifiers mods) { resetPeaks(i, mods.alt); };
        s.peakR.onReset = [this, i](gemui::Modifiers mods) { resetPeaks(i, mods.alt); };
        // The right side of a stereo sample: its fader, M, S, and Link, one undo step each like the others.
        m_.bindSlider(s.faderR, [this, i](double v) {
            Strip& st = strips_[size_t(i)];
            if (st.faderRArmed) {
                pushUndo();
                st.faderRArmed = false;
            }
            setRight(i, v);
        });
        s.faderR.onGestureStart = [this, i, start = s.faderR.onGestureStart] {
            strips_[size_t(i)].faderRArmed = true;
            start();
        };
        // Linked, the right side's M and S are the track's.
        s.muteR.onClick = [this, i] { toggle(i, m_.iv(i, Track::Link) != 0 ? Track::Mute : Track::MuteR); };
        s.soloR.onClick = [this, i] { toggle(i, m_.iv(i, Track::Link) != 0 ? Track::Solo : Track::SoloR); };
        s.link.onClick = [this, i] {
            // Unlinked, the right side keeps its level, M and S (the track's); linked again, it follows them.
            pushUndo();
            const bool on = m_.iv(i, Track::Link) != 0;
            using Side = std::pair<Track, Track>;
            if (on)
                for (const auto& [from, to] : {Side{Track::Level, Track::LevelR}, Side{Track::Mute, Track::MuteR},
                                               Side{Track::Solo, Track::SoloR}})
                    m_.set(paramIndex(i, to), float(m_.iv(i, from)));
            m_.set(paramIndex(i, Track::Link), on ? 0.0f : 1.0f);
        };
        s.mono.onClick = [this, i] { toggle(i, Track::Mono); };
        // Right click: typed value or default; a click on the value under the slider types it in place.
        // One undo step, like a drag.
        const auto fader = [this, i](double v) {
            const bool volume = !panned(i);
            if (volume) pushTrackUndo(i);
            else pushUndo();
            m_.set(paramIndex(i, volume ? Track::Volume : Track::Level), float(v));
        };
        const auto pan = [this, i](double v) {
            pushUndo();
            m_.set(paramIndex(i, Track::Pan), float(v));
        };
        const auto send = [this, i](double v) {
            pushUndo();
            m_.set(paramIndex(i, Track::Send), float(v));
        };
        const auto faderR = [this, i](double v) {
            pushUndo();
            setRight(i, v);
        };
        const auto ins = [this, i](double v) {
            pushTrackUndo(i);
            setInsert(i, v);
        };
        s.fader.onContext = [this, i, fader](gemui::Point at) {
            sliderMenu(
                strips_[size_t(i)].fader, at, "Volume",
                [this, i] { return paramIndex(i, panned(i) ? Track::Level : Track::Volume); }, fader);
        };
        s.pan.onContext = [this, i, pan](gemui::Point at) {
            sliderMenu(strips_[size_t(i)].pan, at, "Pan", [i] { return paramIndex(i, Track::Pan); }, pan);
        };
        s.send.onContext = [this, i](gemui::Point at) { sendMenu(i, at); };
        s.ins.onContext = [this, i, ins](gemui::Point at) {
            sliderMenu(strips_[size_t(i)].ins, at, "Insert", 100 * ymengine::TrackFx{}.mix, ins);
        };
        s.faderR.onContext = [this, i, faderR](gemui::Point at) {
            sliderMenu(
                strips_[size_t(i)].faderR, at, "Volume R",
                [this, i] { return paramIndex(i, m_.iv(i, Track::Link) != 0 ? Track::Level : Track::LevelR); }, faderR);
        };
        typeUnder(s.faderVal, s.fader, fader);
        typeUnder(s.faderRVal, s.faderR, faderR);
        // With the dB values, a typed value is in dB too.
        const auto dbCommit = [this, i](gemui::ValueField& f, gemui::Slider& sl, std::function<void(double)> apply) {
            f.onCommit = [this, i, &sl, apply = std::move(apply), plain = f.onCommit](const std::string& text) {
                if (!dbValues_) return plain(text);
                const auto db = gemui::typedNumber(text);
                if (!db) return false;
                double v = 0;
                if (panned(i)) {
                    v = std::clamp(std::round(100 * std::pow(10.0, *db / 20)), 0.0, 100.0);
                } else {  // the 4-bit volume nearest in dB
                    double best = 1e9;
                    for (int k = 0; k <= 15; ++k)
                        if (const double d = std::fabs(volumeDb(k) - *db); d < best) {
                            best = d;
                            v = k;
                        }
                }
                if (v != sl.value()) apply(v);
                return true;
            };
        };
        dbCommit(s.faderVal, s.fader, fader);
        dbCommit(s.faderRVal, s.faderR, faderR);
        typeUnder(s.panVal, s.pan, pan);
        typeUnder(s.sendVal, s.send, send);
        typeUnder(s.insVal, s.ins, ins);
    }
    // ---- The outputs' peaks, the LUFS line (a click restarts the integrated loudness) and the dB button.
    for (int k = 0; k < 2; ++k) outPeak_[size_t(k)].onReset = [this, k](gemui::Modifiers mods) {
        resetPeaks(-1 - k, mods.alt);
    };
    lufs_.onClick = [this] { m_.host_.resetLoudness(); };
    db_.onClick = [this] { setDbValues(!dbValues_); };
    dbValues_ = m_.host_.prefOn("mixDb", false);
    // ---- Master: the level of the SYSTEM frame, without an undo step like it; with two Masters, the left output's
    // or chip 1's, the second fader beside it, the balance and Link, without an undo step either.
    m_.bindSlider(master_, [this](double v) { setMaster(false, v); });
    m_.bindSlider(master2_, [this](double v) { setMaster(true, v); });
    m_.bindSlider(masterPan_, [this](double v) { m_.set(paramIndex(Global::MasterPan), float(v)); });
    masterPan_.onDoubleClick = [this] { m_.set(paramIndex(Global::MasterPan), 0.0f); };
    master_.onContext = [this](gemui::Point at) {
        sliderMenu(
            master_, at, "Master", [] { return paramIndex(Global::Master); },
            [this](double v) { setMaster(false, v); });
    };
    master2_.onContext = [this](gemui::Point at) {
        sliderMenu(
            master2_, at, "Master",
            [this] { return paramIndex(m_.iv(Global::MasterLink) != 0 ? Global::Master : Global::Master2); },
            [this](double v) { setMaster(true, v); });
    };
    masterPan_.onContext = [this](gemui::Point at) {
        sliderMenu(
            masterPan_, at, "Balance", [] { return paramIndex(Global::MasterPan); },
            [this](double v) { m_.set(paramIndex(Global::MasterPan), float(v)); });
    };
    // ---- PSG strips: host parameters, without an undo step, like the Master.
    for (int k = 0; k < int(psgs_.size()); ++k) {
        PsgStrip& g = psgs_[size_t(k)];
        const auto level = [this, k](double v) { m_.set(paramIndex(psgParam(k, plugin::PsgField::Level)), float(v)); };
        m_.bindSlider(g.fader, level);
        g.fader.onContext = [this, k, level](gemui::Point at) {
            sliderMenu(
                psgs_[size_t(k)].fader, at, "PSG " + std::to_string(k + 1),
                [k] { return paramIndex(psgParam(k, plugin::PsgField::Level)); }, level);
        };
        typeUnder(g.val, g.fader, level);
        // The right side (an STE): Level with Link, Level 2 without; the balance; Link.
        const auto right = [this, k](double v) {
            const bool linked = m_.iv(psgParam(k, plugin::PsgField::Link)) != 0;
            m_.set(paramIndex(psgParam(k, linked ? plugin::PsgField::Level : plugin::PsgField::Level2)), float(v));
        };
        const auto pan = [this, k](double v) { m_.set(paramIndex(psgParam(k, plugin::PsgField::Pan)), float(v)); };
        m_.bindSlider(g.fader2, right);
        m_.bindSlider(g.pan, pan);
        g.pan.onDoubleClick = [pan] { pan(0); };
        g.fader2.onContext = [this, k, right](gemui::Point at) {
            sliderMenu(
                psgs_[size_t(k)].fader2, at, "PSG " + std::to_string(k + 1) + " R",
                [this, k] {
                    const bool linked = m_.iv(psgParam(k, plugin::PsgField::Link)) != 0;
                    return paramIndex(psgParam(k, linked ? plugin::PsgField::Level : plugin::PsgField::Level2));
                },
                right);
        };
        g.pan.onContext = [this, k, pan](gemui::Point at) {
            sliderMenu(
                psgs_[size_t(k)].pan, at, "Balance", [k] { return paramIndex(psgParam(k, plugin::PsgField::Pan)); }, pan);
        };
        typeUnder(g.val2, g.fader2, right);
        typeUnder(g.panVal, g.pan, pan);
        g.link.onClick = [this, k] {
            // Unlinked, the right side keeps its level (the left's); linked again, it follows it.
            const Global link = psgParam(k, plugin::PsgField::Link);
            const bool on = m_.iv(link) != 0;
            if (on) m_.set(paramIndex(psgParam(k, plugin::PsgField::Level2)), float(m_.iv(psgParam(k, plugin::PsgField::Level))));
            m_.set(paramIndex(link), on ? 0.0f : 1.0f);
        };
        // Its YM voices in stereo (Indus, 05/12/2026 20:37): « cette option est par PSG ».
        g.ym.onClick = [this, k] { ymStereoMenu(k, psgs_[size_t(k)].ym); };
        // Their width: a slider under it, its value typed in place, 100 % at a double click.
        {
            auto width = [this, k](double v) { setYmWidth(k, v); };
            m_.bindSlider(g.width, width);
            g.width.onDoubleClick = [width] { width(100); };
            g.width.onContext = [this, k, width](gemui::Point at) {
                sliderMenu(psgs_[size_t(k)].width, at, "Width", 100.0, width);
            };
            typeUnder(g.widthVal, g.width, width);
        }
        // Out (Indus, 15/11/2026 22:35): the side of the stereo Master the PSG goes to.
        g.out.onClick = [this, k] {
            const Global out = psgParam(k, plugin::PsgField::Out);
            std::vector<gemui::MenuItem> items;
            for (const char* name : {"Left and right", "Left", "Right"}) {
                gemui::MenuItem it;
                it.label = name;
                const int v = int(items.size());
                it.pick = [this, out, v] {
                    pushUndo();
                    m_.set(paramIndex(out), float(v));
                };
                items.push_back(std::move(it));
            }
            m_.popup(psgs_[size_t(k)].out, std::move(items), std::clamp(m_.iv(out), 0, 2));
        };
        // Its peaks: a click resets them, with Alt every strip's.
        for (PeakBox* b : {&g.peak, &g.peakR})
            b->onReset = [this, k](gemui::Modifiers mods) {
                if (mods.alt) {
                    resetPeaks(0, true);
                    return;
                }
                psgs_[size_t(k)].peak.set(-1000, false);
                psgs_[size_t(k)].peakR.set(-1000, false);
            };
        for (const plugin::PsgField f : {plugin::PsgField::Mute, plugin::PsgField::Solo})
            (f == plugin::PsgField::Mute ? g.mute : g.solo).onClick = [this, k, f] {
                const Global p = psgParam(k, f);
                m_.set(paramIndex(p), m_.iv(p) ? 0.0f : 1.0f);
            };
    }
    // ---- Back to the Masters: their values typed in place, Link, Mono and FX.
    typeUnder(masterVal_, master_, [this](double v) { setMaster(false, v); });
    typeUnder(master2Val_, master2_, [this](double v) { setMaster(true, v); });
    typeUnder(masterPanVal_, masterPan_, [this](double v) { m_.set(paramIndex(Global::MasterPan), float(v)); });
    link_.onClick = [this] {
        // Unlinked, the second Master keeps its level (that of Master); linked again, it follows Master.
        const bool on = m_.iv(Global::MasterLink) != 0;
        if (on) m_.set(paramIndex(Global::Master2), float(m_.iv(Global::Master)));
        m_.set(paramIndex(Global::MasterLink), on ? 0.0f : 1.0f);
    };
    // Mono of the Master: like Link, without an undo step.
    masterMono_.onClick = [this] { m_.set(paramIndex(Global::MasterMono), masterMono() ? 0.0f : 1.0f); };
    // The Master's effects from the Mixer (Indus, 03/11/2026 19:27).
    masterFx_.onClick = [this] { m_.masterFx_.show(); };
    ymStereo_.onClick = [this] { ymStereoMenu(0, ymStereo_); };
    {  // the width
        auto width = [this](double v) { setYmWidth(0, v); };
        m_.bindSlider(ymWidth_, width);
        ymWidth_.onDoubleClick = [width] { width(100); };
        ymWidth_.onContext = [this, width](gemui::Point at) { sliderMenu(ymWidth_, at, "Width", 100.0, width); };
        typeUnder(ymWidthVal_, ymWidth_, width);
    }
}

void MixerWindow::setYmWidth(int chip, double v) {
    const size_t c = size_t(std::clamp(chip, 0, ymengine::kMaxChips - 1));
    const auto w = uint8_t(std::clamp<long>(std::lround(v), 0, 100));
    if (m_.extras_.global.ymWidth[c] == w) return;
    m_.host_.editExtras([c, w](plugin::NonParamState& s) { s.global.ymWidth[c] = w; });
    m_.pullExtras();
    refresh();
}

// The YM voices in stereo (Indus, 05/12/2026 16:03-16:07), as the ST's stereo modification: Mono (as an ST),
// ABC (A at the left, B in the middle, C at the right) or ACB; kept in the project. Their width: a slider under the
// button (Indus, 06/12/2026 05:07). Like Mono and
// Link, without an undo step. Each PSG its own (Indus, 20:37): Authentic 3ch on the Master's strip, Multi-PSG on its
// PSG's strip.
void MixerWindow::ymStereoMenu(int chip, gemui::Widget& anchor) {
    const size_t c = size_t(std::clamp(chip, 0, ymengine::kMaxChips - 1));
    auto set = [this, c](int stereo, int width) {
        m_.host_.editExtras([c, stereo, width](plugin::NonParamState& s) {
            s.global.ymStereo[c] = uint8_t(stereo);
            s.global.ymWidth[c] = uint8_t(width);
        });
        m_.pullExtras();
        refresh();
    };
    const ymengine::GlobalParams& g = m_.extras_.global;
    std::vector<gemui::MenuItem> items;
    for (const char* name : {"Mono", "ABC", "ACB"}) {
        gemui::MenuItem it;
        it.label = name;
        it.raw = true;
        const int v = int(items.size());
        it.pick = [set, v, w = int(g.ymWidth[c])] { set(v, w); };
        items.push_back(std::move(it));
    }
    m_.popup(anchor, std::move(items), std::clamp(int(g.ymStereo[c]), 0, 2));
}

void MixerWindow::setRight(int track, double v) {
    // Linked, the right side's fader sets the Volume, which the engine plays on both sides.
    m_.set(paramIndex(track, m_.iv(track, Track::Link) != 0 ? Track::Level : Track::LevelR), float(v));
}

void MixerWindow::setMaster(bool right, double v) {
    // Linked, either fader sets Master, which the engine plays on both sides (both chips).
    const bool apart = right && m_.iv(Global::MasterLink) == 0;
    m_.set(paramIndex(apart ? Global::Master2 : Global::Master), float(v));
}

// The menu's entries keep a reference to the slider: the sliders are members of the window, which outlives its menus.
void MixerWindow::sliderMenu(gemui::Slider& s, gemui::Point at, std::string name, std::function<int()> param,
                             std::function<void(double)> apply) {
    std::vector<gemui::MenuItem> items(2);
    items[0].label = "Value...";
    items[0].pick = [this, &s, name, apply] { typeValue(s, name, apply); };
    items[1].label = "Reset";
    items[1].pick = [&s, param, apply] {
        const double def = plugin::paramSpec(param()).def;
        if (def != s.value()) apply(def);
    };
    gemui::MenuList::open(m_.desk_, std::move(items), -1, gemui::Box{double(at.x), double(at.y), 0, 0}, false);
}

// The same for a slider that is not a host parameter (the Insert), with its default.
void MixerWindow::sliderMenu(gemui::Slider& s, gemui::Point at, std::string name, double def,
                             std::function<void(double)> apply) {
    std::vector<gemui::MenuItem> items(2);
    items[0].label = "Value...";
    items[0].pick = [this, &s, name, apply] { typeValue(s, name, apply); };
    items[1].label = "Reset";
    items[1].pick = [&s, def, apply] {
        if (def != s.value()) apply(def);
    };
    gemui::MenuList::open(m_.desk_, std::move(items), -1, gemui::Box{double(at.x), double(at.y), 0, 0}, false);
}

// Opens the Value... box (an alert with a field) prefilled with the slider's value; a number is applied only when it
// differs from the current value.
void MixerWindow::typeValue(gemui::Slider& s, const std::string& name, std::function<void(double)> apply) {
    gemui::Alert::Spec spec;
    spec.lines = {{name + " (" + number(s.min(), false) + " to " + number(s.max(), false) + "):"}};
    spec.promptButtons();
    spec.inputText = number(s.value(), false);
    spec.inputChars = 6;
    spec.inputMax = 4;
    gemui::Alert::open(m_.desk_, std::move(spec), [&s, apply](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        // Nothing typed: nothing changes. Out of range: clamped.
        const auto v = typedValue(s, text);
        if (v && *v != s.value()) apply(*v);
    });
}

// The same as the Value... box; a text without a number is refused, the field showing the value again.
void MixerWindow::typeUnder(gemui::ValueField& f, gemui::Slider& s, std::function<void(double)> apply) {
    f.onCommit = [&s, apply = std::move(apply)](const std::string& text) {
        const auto v = typedValue(s, text);
        if (!v) return false;
        if (*v != s.value()) apply(*v);
        return true;
    };
}

// ------------------------------------------------------------------------------------------- state

int MixerWindow::strips() const noexcept { return m_.voices(); }

// Multi-PSG only: the 3-channel modes with more than one chip have one strip per PSG.
int MixerWindow::psgStrips() const noexcept {
    const int n = ymengine::chipsOf(plugin::voiceMode(m_.values_));
    return m_.mode3() && n > 1 ? n : 0;
}

// An STE, or a PSG whose YM voices are in stereo: two sides.
bool MixerWindow::psgStereo(int k) const noexcept {
    if (k >= psgStrips()) return false;
    if (m_.extras_.global.ymStereo[size_t(k)] != 0) return true;
    return stereoOut() && ymengine::chipIsSte(plugin::voiceMode(m_.values_), plugin::steMachine(m_.values_), k);
}

// Sample Mix YM: the eight sample tracks of the first chip (PSG 1) are mixed by the 68000 and played by its
// three voices, which carry their level, so its strip must not add them a second time (C-1). Under Sample Mix
// DMA they go out by the DMA and count as any other sample track.
// The mode alone decides it (O-C1, O-C11): the caller tests the track's own role, which it already has.
bool MixerWindow::mixesSamplesIntoYm() const noexcept {
    return m_.mode3() && plugin::sampleMix(m_.values_) == plugin::SampleMix::Ym &&
           ymengine::steMixFits(plugin::voiceMode(m_.values_));
}

// A PSG's strip is placed after the last track that belongs to that chip (trackRole gives each track's chip).
int MixerWindow::psgOfStrip(int track) const noexcept {
    if (psgStrips() == 0 || track < 0 || track >= strips()) return -1;
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    const int ste = plugin::steMachine(m_.values_);
    const int k = ymengine::trackRole(mode, ste, track).chip;
    if (k < 0) return -1;
    const bool last = track + 1 >= strips() || ymengine::trackRole(mode, ste, track + 1).chip != k;
    return last ? k : -1;
}

// Both undo pushes take a snapshot of the current state through MainWindow::undoEntryLike: an undo puts the
// parameters (Mix) or the track's settings (Track) back as they were before the change.
void MixerWindow::pushUndo() {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Mix;
    m_.host_.session().undo.push(m_.undoEntryLike(e));
}

void MixerWindow::pushTrackUndo(int track) {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Track;
    e.index = track;
    m_.host_.session().undo.push(m_.undoEntryLike(e));
}

// Insert (Indus, 03/11/2026 19:36-19:38): how much of the track goes through its TRACK FX, saved with its
// sound like them; 16 to 64 ch only, where the tracks have their effects.
void MixerWindow::setInsert(int track, double percent) {
    if (m_.mode3()) return;
    const double v = std::clamp(percent, 0.0, 100.0) / 100;
    m_.host_.editExtras([track, v](plugin::NonParamState& s) { s.tracks[size_t(track)].patch.fx.mix = v; });
    m_.pullExtras();
}

double MixerWindow::insertOf(int track) const noexcept {
    return std::round(100 * m_.extras_.tracks[size_t(track)].patch.fx.mix);
}

bool MixerWindow::insertLive(int track) const noexcept { return m_.extras_.tracks[size_t(track)].patch.fx.fx.any(); }

void MixerWindow::toggle(int track, Track field) {
    pushUndo();
    m_.set(paramIndex(track, field), m_.iv(track, field) ? 0.0f : 1.0f);
}

// -------------------------------------------------------------------------------------------

// M or S pressed: one undo step for the whole gesture, then Ctrl+S (solo alone), Alt (every track, both sides) or a
// plain toggle that arms the sweep (sweepMs) with the new value.
void MixerWindow::pressMs(int track, Track field, gemui::Modifiers mods) {
    const int n = strips();
    const bool solo = field == Track::Solo || field == Track::SoloR;
    pushUndo();
    sweeping_ = false;
    if (mods.ctrl && solo) {
        // A solo of this track alone; again on the only one soloed, no solo at all.
        bool only = m_.iv(track, field) != 0;
        for (int j = 0; j < n && only; ++j)
            for (const Track f : {Track::Solo, Track::SoloR})
                if ((j != track || f != field) && m_.iv(j, f) != 0) only = false;
        for (int j = 0; j < n; ++j)
            for (const Track f : {Track::Solo, Track::SoloR})
                if (m_.iv(j, f) != 0) m_.set(paramIndex(j, f), 0.0f);
        if (!only) m_.set(paramIndex(track, field), 1.0f);
        return;
    }
    const float v = m_.iv(track, field) != 0 ? 0.0f : 1.0f;
    if (mods.alt) {  // every track as this one becomes, both sides
        const Track base = solo ? Track::Solo : Track::Mute, right = solo ? Track::SoloR : Track::MuteR;
        for (int j = 0; j < n; ++j)
            for (const Track f : {base, right})
                if (float(m_.iv(j, f)) != v) m_.set(paramIndex(j, f), v);
        return;
    }
    m_.set(paramIndex(track, field), v);
    sweeping_ = true;
    sweepField_ = solo ? Track::Solo : Track::Mute;
    sweepRight_ = field == Track::MuteR || field == Track::SoloR;
    sweepValue_ = v;
}

// The press dragged along the row: each track whose button of that row is under the pointer's column takes the value
// of the first.
void MixerWindow::sweepMs(gemui::Point p) {
    if (!sweeping_) return;
    const int n = strips();
    const bool solo = sweepField_ == Track::Solo;
    for (int j = 0; j < n; ++j) {
        Strip& s = strips_[size_t(j)];
        for (const bool right : {false, true}) {
            const MixButton& b = right ? (solo ? s.soloR : s.muteR) : (solo ? s.solo : s.mute);
            if (!b.showing() || (right != sweepRight_ && s.stereo)) continue;
            const Rect r = b.bounds();
            if (p.x < r.x || p.x >= r.x + r.w) continue;
            const bool linked = m_.iv(j, Track::Link) != 0;
            const Track f = right && !linked ? (solo ? Track::SoloR : Track::MuteR) : sweepField_;
            if (float(m_.iv(j, f)) != sweepValue_) m_.set(paramIndex(j, f), sweepValue_);
        }
    }
}

// The Send's menu: Value..., Reset and before the fader.
void MixerWindow::sendMenu(int track, gemui::Point at) {
    Strip& s = strips_[size_t(track)];
    std::vector<gemui::MenuItem> items(4);
    const auto apply = [this, track](double v) {
        pushUndo();
        m_.set(paramIndex(track, Track::Send), float(v));
    };
    items[0].label = "Value...";
    items[0].pick = [this, &s, apply] { typeValue(s.send, "Send", apply); };
    items[1].label = "Reset";
    items[1].pick = [&s, track, apply] {
        const double def = plugin::paramSpec(paramIndex(track, Track::Send)).def;
        if (def != s.send.value()) apply(def);
    };
    items[2].separator = true;
    items[3].label = "Before the fader";
    items[3].checkable = true;
    items[3].marked = m_.iv(track, Track::SendPre) != 0;
    items[3].tip = "Pre-fader: the send stays the same whatever the fader (down to 1)";
    items[3].pick = [this, track] { toggle(track, Track::SendPre); };
    gemui::MenuList::open(m_.desk_, std::move(items), -1, gemui::Box{double(at.x), double(at.y), 0, 0}, false);
}

// A level of 100 is 0 dB: the engine's gain is level / 100.
double MixerWindow::levelDb(double level) noexcept { return level > 0 ? 20 * std::log10(level / 100) : -1000; }

// A 4-bit volume of the 3-channel modes: the level 2v + 1 of one channel alone in the chip's measured mixing
// table, against its highest (31).
double MixerWindow::volumeDb(int volume) noexcept {
    const uint16_t* t = ymcore::tables::kMixTable;
    const double top = t[31], v = t[std::clamp(2 * volume + 1, 0, 31)];
    return v > 0 && top > 0 ? 20 * std::log10(v / top) : -1000;
}

// "-inf" at -100 dB and below; one decimal under 10 dB in magnitude, none above; an explicit sign but "0.0".
std::string MixerWindow::dbText(double db) {
    if (db <= -100) return "-inf";
    if (std::lround(db * 10) == 0) return "0.0";
    // The decimal point whatever the locale. formatDecimal already gives the string: it was copied through
    // a buffer and built again, twice per fader value at every refresh (O-C4).
    return gemui::formatDecimal(std::fabs(db) < 10 ? "%+.1f" : "%+.0f", db);
}

std::string MixerWindow::faderTip(int track, bool right) const {
    const Strip& s = strips_[size_t(track)];
    const double v = (right ? s.faderR : s.fader).value();
    const double db = panned(track) ? levelDb(v) : volumeDb(int(v));
    std::string base = !panned(track) ? "Volume: the channel's 4-bit volume, the same as in the SOURCE frame"
                       : s.stereo     ? (right ? "Volume of the right side (both with Link)"
                                               : "Volume of the left side (both with Link)")
                                      : "Volume";
    return base + "\n" + dbText(db) + " dB";
}

void MixerWindow::setDbValues(bool on) {
    dbValues_ = on;
    m_.host_.setPreference("mixDb", on ? "1" : "0");
    refresh();
}

bool MixerWindow::narrow() const noexcept { return !m_.mode3() && strips() > 32; }

const PeakBox& MixerWindow::peakBox(int strip, bool right) const noexcept {
    if (strip < 0) return outPeak_[size_t(strip == -1 ? 0 : 1)];
    const Strip& s = strips_[size_t(std::clamp(strip, 0, plugin::kTracks - 1))];
    return right ? s.peakR : s.peak;
}

void MixerWindow::resetPeaks(int strip, bool all) {
    for (int j = 0; j < plugin::kTracks; ++j)
        if (all || j == strip) {
            strips_[size_t(j)].peak.set(-1000, false);
            strips_[size_t(j)].peakR.set(-1000, false);
        }
    for (int k = 0; k < 2; ++k)
        if (all || strip == -1 - k) outPeak_[size_t(k)].set(-1000, false);
    if (all)
        for (PsgStrip& g : psgs_) {
            g.peak.set(-1000, false);
            g.peakR.set(-1000, false);
        }
}

// 3 channels: the ST is mono; with the STE, the DMA tracks have their pan and the output is stereo.
// Multi-PSG: a stereo Master, each PSG sent to its left, its right or both (Indus, 15/11/2026 22:35).
// The YM voices in stereo: the outputs stereo too, the ST's included.
bool MixerWindow::stereoOut() const noexcept { return monoButton() || ymStereoOn(); }
bool MixerWindow::monoButton() const noexcept { return !m_.mode3() || m_.ste() || psgStrips() > 0; }
bool MixerWindow::ymStereoOn() const noexcept {
    return m_.mode3() && psgStrips() == 0 && m_.extras_.global.ymStereo[0] != 0;
}
// Multi-PSG has no Master per chip, 2 PSG included: two Masters for the stereo outputs only.
bool MixerWindow::twoMasters() const noexcept { return stereoOut(); }

bool MixerWindow::masterStereo() const noexcept { return twoMasters() && !masterMono(); }

// The main output's last samples, one every sampleRate / kScopeRate as the tracks' points, over the same span; left =
// mean − side, right = mean + side, or their mean alone.
void MixerWindow::masterPoints(const plugin::EngineStatus& t, bool sides, ScopePoints& l, ScopePoints& r) noexcept {
    constexpr size_t kN = plugin::kTrackScopePoints;
    const size_t stride = t.sampleRate > 0
                              ? std::max<size_t>(1, size_t(std::lround(t.sampleRate / ymengine::Engine::kScopeRate)))
                              : 8;
    const size_t span = std::min(t.scope.size(), kN * stride);
    const size_t from = t.scope.size() - span;
    l.fill(0.0f);
    r.fill(0.0f);
    for (size_t j = 0; j < kN && j * stride < span; ++j) {
        const size_t i = from + j * stride;
        const float m = t.scope[i], d = t.scopeSide[i];
        l[j] = std::clamp(sides ? m - d : m, -1.0f, 1.0f);
        r[j] = std::clamp(m + d, -1.0f, 1.0f);
    }
}
// In % of the parameter's range: Level 0-100, a chip channel's Volume 0-15.
int MixerWindow::faderValue(int t) const noexcept {
    const int i = paramIndex(t, panned(t) ? Track::Level : Track::Volume);  // panned once (OU16)
    const plugin::ParamSpec& sp = plugin::paramSpec(i);
    const double v = m_.values_[size_t(i)];
    return sp.max > sp.min ? int(std::lround((v - sp.min) * 100 / (sp.max - sp.min))) : 0;
}
void MixerWindow::setFader(int t, double pct, bool undo) {
    const bool volume = !panned(t);
    const plugin::ParamSpec& sp = plugin::paramSpec(paramIndex(t, volume ? Track::Volume : Track::Level));
    const double v = std::round(sp.min + std::clamp(pct, 0.0, 100.0) * (sp.max - sp.min) / 100);
    if (undo) {
        if (volume) pushTrackUndo(t);
        else pushUndo();
    }
    m_.set(paramIndex(t, volume ? Track::Volume : Track::Level), float(v));
}
void MixerWindow::faderMenu(int t, gemui::Point at) {
    if (t < 0 || t >= plugin::kTracks) return;
    Strip& s = strips_[size_t(t)];
    const bool level = panned(t);
    s.fader.setRange(0, level ? 100 : 15, 1);
    s.fader.setValue(m_.iv(t, level ? Track::Level : Track::Volume));
    if (s.fader.onContext) s.fader.onContext(at);
}
int MixerWindow::faderDefault(int t) const noexcept {
    const plugin::ParamSpec& sp = plugin::paramSpec(paramIndex(t, panned(t) ? Track::Level : Track::Volume));
    return sp.max > sp.min ? int(std::lround((sp.def - sp.min) * 100 / (sp.max - sp.min))) : 0;
}
bool MixerWindow::panned(int track) const noexcept { return !m_.mode3() || m_.dmaTrack(track); }
// The DMA tracks only: the other generators are mono, whatever the mode (Indus, 31/10/2026 16:56).
bool MixerWindow::sided(int track) const noexcept {
    return panned(track) && plugin::effectiveGenerator(m_.values_, track) == ymengine::Generator::Dma;
}
bool MixerWindow::stereo(int track) const noexcept { return sided(track) && m_.iv(track, Track::Mono) == 0; }
bool MixerWindow::masterMono() const noexcept { return monoButton() && m_.iv(Global::MasterMono) != 0; }

void MixerWindow::show() {
    // Strips rebuilt (held peaks and VU meters at zero), window in front (openMixer).
    for (Strip& s : strips_) {
        s.hold = s.holdR = 0;
        s.vu.setLevel(0, 0, false);
        s.vuR.setLevel(0, 0, false);
    }
    for (PsgStrip& g : psgs_) {
        g.hold = g.holdR = 0;
        g.vu.setLevel(0, 0, false);
        g.vuR.setLevel(0, 0, false);
    }
    outHold_ = {};
    outL_.setLevel(0, 0, false);
    outR_.setLevel(0, 0, false);
    for (OutNeedle& n : outNeedle_) n.reset();
    revealed_ = -1;  // the focused track's strip in view
    open();
    refresh();
    m_.syncWindowButtons();
}

void MixerWindow::refresh() {
    // Every control set from the parameters, then the layout (refreshMixer, refreshOutMeter of the prototype).
    // A slider being dragged (m_.dragging_) keeps the value under the mouse.
    if (!isOpen()) return;
    const bool m3 = m_.mode3();
    const int n = strips();
    for (int i = 0; i < plugin::kTracks; ++i) {
        Strip& s = strips_[size_t(i)];
        s.label.setText(m_.trackName(i));
        s.label.setRaw(m_.trackNamed(i));
        s.label.setOn(i == m_.cur_);
        gemui::Color tint{};
        const bool tinted = m_.trackTint(i, tint);  // its colour in the Color look
        s.label.setTint(tinted, tint);
        s.back.setColor(tinted ? gemui::mix(tint, colors::kWhite, kStripTint) : 0);  // the whole strip
        if (narrow()) {  // 48 and 64 channels: the number, the name in the tooltip
            s.label.setText(std::to_string(i + 1));
            s.label.setRaw(true);
            s.label.setTip(m_.trackName(i));
        } else {
            s.label.setTip("");
        }
        // A chip channel in 3 channels (sixth DAW test, item 62): the fader is its 4-bit Volume, the one of the
        // SOURCE frame, both ways; greyed out with it on a Sync Buzzer.
        const bool level = panned(i);
        const bool buzzer = plugin::effectiveGenerator(m_.values_, i) == ymengine::Generator::SyncBuzzer;
        s.fader.setRange(0, level ? 100 : 15, 1);
        if (m_.dragging_ != &s.fader) s.fader.setValue(m_.iv(i, level ? Track::Level : Track::Volume));
        if (m_.dragging_ != &s.pan) s.pan.setValue(m_.iv(i, Track::Pan));
        if (m_.dragging_ != &s.send) s.send.setValue(m_.iv(i, Track::Send));
        if (m_.dragging_ != &s.ins) s.ins.setValue(insertOf(i));
        // Greyed while no block of the track's effects is on: it would change nothing.
        s.ins.setEnabled(insertLive(i));
        s.ins.setTip(s.ins.enabled() ? "Insert: how much of the track goes through its effects (TRACK FX), 0 none, "
                                       "100 all"
                                     : "Insert: no effect on in this track's TRACK FX (FX button below)");
        s.fader.setEnabled(level || !buzzer);
        s.fader.setTip(level    ? "Volume"
                       : buzzer ? "Sync Buzzer plays the hardware envelope alone: no square, no noise, no fixed volume"
                                : "Volume: the channel's 4-bit volume, the same as in the SOURCE frame");
        s.mute.setOn(m_.iv(i, Track::Mute) != 0);
        s.solo.setOn(m_.iv(i, Track::Solo) != 0);
        // Two sides: the right side's fader, M and S, and Link; the first ones are the left
        // side's, the track's while linked. Mono: one side, Link greyed. A DMA track only.
        s.sided = i < n && sided(i);
        s.stereo = s.sided && stereo(i);
        const bool linked = m_.iv(i, Track::Link) != 0;
        if (m_.dragging_ != &s.faderR) s.faderR.setValue(m_.iv(i, linked ? Track::Level : Track::LevelR));
        s.muteR.setOn(m_.iv(i, linked ? Track::Mute : Track::MuteR) != 0);
        s.soloR.setOn(m_.iv(i, linked ? Track::Solo : Track::SoloR) != 0);
        // In Mono, Link greyed on a white ground: its state stays in the parameter for the return to stereo (Indus,
        // 03/11/2026 20:02).
        s.link.setOn(linked && s.stereo);
        s.link.setEnabled(s.stereo);
        s.mono.setOn(m_.iv(i, Track::Mono) != 0);
        // A DMA track in Mono plays centred: its pan greyed, the value kept for the return to stereo.
        const bool centred = s.sided && !s.stereo;
        s.pan.setEnabled(!centred);
        s.pan.setTip(centred ? "Pan: a DMA track in Mono plays centred" : "Pan");
        if (s.stereo) s.fader.setTip("Volume of the left side (both with Link)");
        s.mute.setTip(s.stereo ? "Mute the left side (both with Link)"
                               : "Mute (Alt+click: every track; drag along the row)");
        s.solo.setTip(s.stereo ? "Solo the left side (both with Link)"
                               : "Solo (Ctrl+click: this track alone; Alt+click: every track; drag along the row)");
        // The dB of the faders on their tooltip, and as their values with the dB button.
        if (level || !buzzer) s.fader.setTip(faderTip(i, false));
        s.faderR.setTip(faderTip(i, true));
        const auto faderText = [&](double v) {
            if (!dbValues_) return number(v, false);
            return dbText(level ? levelDb(v) : volumeDb(int(v)));
        };
        // While a value is typed, its field keeps the input and shows the new value once it ends.
        // The volume in the 8x8 font (Indus, 03/12/2026); the dB values, up to "-12.5", stay in 6x6, the
        // width of a narrow stereo side.
        const gemui::Face face = dbValues_ ? gemui::Face::kSmall : gemui::Face::kSystem;
        s.faderVal.setFace(face);
        s.faderRVal.setFace(face);
        s.faderVal.setText(faderText(s.fader.value()));
        s.faderRVal.setText(faderText(s.faderR.value()));
        s.faderVal.setDim(!s.fader.enabled());
        // Named like the send (ninth DAW test); narrow, the numbers alone. Pre: the send before the
        // fader.
        const bool nw = narrow(), pre = m_.iv(i, Track::SendPre) != 0;
        s.panVal.setText((nw ? "" : "Pan ") + number(s.pan.value(), true));
        s.sendVal.setText((nw ? (pre ? "P" : "") : pre ? "Pre " : "Send ") + number(s.send.value(), false));
        s.insVal.setText((nw ? "" : "Ins ") + number(s.ins.value(), false));
        s.send.setTip(pre ? "Send to the chorus and reverb of Master FX and to the delay, before the fader"
                          : "Send to the chorus and reverb of Master FX and to the delay, after the fader");
        s.panVal.setDim(!s.pan.enabled());
        s.insVal.setDim(!s.ins.enabled());
        s.insVal.setEnabled(s.ins.enabled());
    }
    // The PSG strips: level, right level (or the left's while linked), balance, M, S and the Out side.
    for (int k = 0; k < int(psgs_.size()); ++k) {
        PsgStrip& g = psgs_[size_t(k)];
        const bool two = psgStereo(k);
        // A chip that has just gained or lost its right side would keep the hold of the side it had (C-12).
        // On the same pass as its controls (O-C8).
        if (two != g.stereoWas) {
            g.stereoWas = two;
            g.hold = g.holdR = 0;
            g.vu.setLevel(0, 0, false);
            g.vuR.setLevel(0, 0, false);
        }
        if (m_.dragging_ != &g.fader) g.fader.setValue(m_.iv(psgParam(k, plugin::PsgField::Level)));
        g.val.setText(number(g.fader.value(), false));
        const bool linked = m_.iv(psgParam(k, plugin::PsgField::Link)) != 0;
        if (m_.dragging_ != &g.fader2)
            g.fader2.setValue(m_.iv(psgParam(k, linked ? plugin::PsgField::Level : plugin::PsgField::Level2)));
        if (m_.dragging_ != &g.pan) g.pan.setValue(m_.iv(psgParam(k, plugin::PsgField::Pan)));
        g.val2.setText(number(g.fader2.value(), false));
        g.panVal.setText(number(g.pan.value(), true));
        g.link.setOn(linked);
        g.fader.setTip(two ? "PSG level of the left side (both with Link)"
                           : "PSG level: the whole PSG, before the Master");
        g.mute.setOn(m_.iv(psgParam(k, plugin::PsgField::Mute)) != 0);
        g.solo.setOn(m_.iv(psgParam(k, plugin::PsgField::Solo)) != 0);
        static constexpr std::array<const char*, 3> kOuts = {"L+R", "L", "R"};
        g.out.setText(kOuts[size_t(std::clamp(m_.iv(psgParam(k, plugin::PsgField::Out)), 0, 2))]);
        g.out.setRaw(true);
        g.ym.setText(kYmStereo[size_t(std::min<int>(m_.extras_.global.ymStereo[size_t(k)], 2))]);
        g.ym.setRaw(true);
        if (m_.dragging_ != &g.width) g.width.setValue(m_.extras_.global.ymWidth[size_t(k)]);
        g.widthVal.setText(number(g.width.value(), false));
    }
    // The Masters: the second fader shows Master while linked.
    if (m_.dragging_ != &master_) master_.setValue(m_.iv(Global::Master));
    const bool link = m_.iv(Global::MasterLink) != 0;
    if (m_.dragging_ != &master2_) master2_.setValue(m_.iv(link ? Global::Master : Global::Master2));
    if (m_.dragging_ != &masterPan_) masterPan_.setValue(m_.iv(Global::MasterPan));
    masterVal_.setText(number(master_.value(), false));
    master2Val_.setText(number(master2_.value(), false));
    masterPanVal_.setText(number(masterPan_.value(), true));
    link_.setOn(link && !masterMono());  // the same for the Master's
    masterMono_.setOn(masterMono());
    {  // the YM voices in stereo
        ymStereo_.setText(kYmStereo[size_t(std::min<int>(m_.extras_.global.ymStereo[0], 2))]);
        ymStereo_.setRaw(true);
        if (m_.dragging_ != &ymWidth_) ymWidth_.setValue(m_.extras_.global.ymWidth[0]);
        ymWidthVal_.setText(number(ymWidth_.value(), false));
        ymStereo_.setTip("The YM voices: in the middle as on an ST, or from left to right (ABC, ACB) as the ST's stereo "
                         "modification");
    }
    link_.setEnabled(!masterMono());
    // Tips of the two Masters: the outputs.
    master_.setTip(stereoOut() ? "Master: level of the left output (both with Link)"
                                 : "Master: level of the mix, before the Output of the main window");
    master2_.setTip("Master: level of the right output (both with Link)");
    link_.setTip("Link: one Master for both outputs; off: a level for each");
    outLab_.setText(stereoOut() ? "Out L" : "Out");
    db_.setOn(dbValues_);
    labDb_.follow();
    if (m3 != mode3_ || n != shown_) {
        // The number of strips changes with the mode: the meters start again from zero (buildMixer).
        mode3_ = m3;
        for (Strip& s : strips_) {
            s.hold = s.holdR = 0;
            s.vu.setLevel(0, 0, false);
            s.vuR.setLevel(0, 0, false);
        }
        for (PsgStrip& g : psgs_) {
            g.hold = g.holdR = 0;
            g.vu.setLevel(0, 0, false);
            g.vuR.setLevel(0, 0, false);
        }
    }
    // The levels of the PSG strips, read once here rather than at every status read (C-11): Multi-PSG only,
    // the only mode that has them.
    if (psgStrips() > 0) {
        const ymengine::GlobalParams gains = plugin::toGlobal(m_.values_, {});
        psgGain_ = gains.chipGain;
        psgGainR_ = gains.chipGainR;
    }
    layout();
    if (m_.cur_ != revealed_) reveal(m_.cur_);
}

std::pair<gemui::Rect, gemui::Rect> MixerWindow::ctrlFrame() const {
    const auto [width, master] = m_.session_.mixFrame();
    gemui::Rect tracks, mast;
    if (width <= 0 && !master) return {};
    const int first = m_.surface_.firstTrack();
    for (int t = first; t < std::min(first + width, shown_); ++t) {
        const gemui::Rect r = strips_[size_t(t)].back.bounds();
        if (r.w <= 0 || r.h <= 0) continue;
        tracks = tracks.w <= 0 ? r : tracks.unite(r);
    }
    tracks = tracks.intersect(pane_.viewport());
    if (master)
        if (const std::optional<gemui::Rect> a = rectOf("mixMasterArea")) mast = *a;
    return {tracks, mast};
}

void MixerWindow::paintOver(gemui::Painter& p) {
    gemui::FloatWindow::paintOver(p);
    const auto [tracks, mast] = ctrlFrame();
    for (const gemui::Rect& r : {tracks, mast}) {
        if (r.w <= 0 || r.h <= 0) continue;
        const gemui::Rect was = p.clip();
        p.setClip(was.intersect(bounds()));
        SessionGrid::paintFrame(p, gemui::Rect{r.x + 4, r.y + 4, r.w - 8, r.h - 8});  // inside the strips' edges
        p.setClip(was);
    }
}

// Scrolls the least needed: left edge on the strip's left when it is cut on the left, right edge otherwise.
void MixerWindow::reveal(int track) {
    revealed_ = track;
    if (track < 0 || track >= shown_) return;
    const double left = stripX_[size_t(track)], right = left + stripW_[size_t(track)];
    const gemui::Point at = pane_.scroll();
    const int w = pane_.viewport().w;
    if (left < at.x)
        pane_.scrollTo({int(std::floor(left)), at.y});
    else if (right > at.x + w)
        pane_.scrollTo({int(std::ceil(right)) - w, at.y});
}

void MixerWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    // Meters and oscilloscopes, open window only (drawScopes, drawMeters). The held peak falls by 2.5 % per message
    // at 20 Hz in the prototype, i.e. 50 % per second: 50/30 % per publication at 30 Hz, counted in publications (a
    // publication missed by the editor still makes it fall). steps: publications since the last one read, at most 30
    // (one second).
    const uint64_t steps = serial_ ? std::clamp<uint64_t>(t.serial - serial_, 0, 30) : 1;
    serial_ = t.serial;
    if (!isOpen()) return;
    const double fall = 50.0 / 30.0 * double(steps);
    const int n = strips();
    // The highest peak since a click, red from a clip until then.
    const auto keepPeak = [](PeakBox& b, double pk) {
        const double db = pk > 0.00001 ? 20 * std::log10(pk) : -1000;
        b.set(std::max(b.db(), db), b.clip() || pk >= 0.999);
    };
    auto meter = [fall](VuMeter& vu, double& hold, double pk) {
        const double p = vuPct(pk);
        hold = p > hold ? p : std::max(0.0, hold - fall);
        vu.setLevel(p, hold, pk >= 0.999);
    };
    // The track strips: a mono strip shows the louder side and the mean oscilloscope.
    for (int i = 0; i < n; ++i) {
        Strip& s = strips_[size_t(i)];
        const double pl = t.peak[size_t(i)], pr = t.peakR[size_t(i)];
        const auto& mean = t.trackScope[size_t(i)];
        if (!s.stereo) {
            keepPeak(s.peak, std::max(pl, pr));
            meter(s.vu, s.hold, std::max(pl, pr));
            s.scope.setPoints(mean);
            continue;
        }
        // Two sides: each its meter and its oscilloscope, mean ∓ half difference, after the pan as the outputs
        // receive them.
        const float gl = t.panL[size_t(i)], gr = t.panR[size_t(i)];
        meter(s.vu, s.hold, pl * gl);
        meter(s.vuR, s.holdR, pr * gr);
        keepPeak(s.peak, pl * gl);
        keepPeak(s.peakR, pr * gr);
        const auto& side = t.trackSide[size_t(i)];
        std::array<float, plugin::kTrackScopePoints> left{}, right{};
        for (size_t j = 0; j < left.size(); ++j) {
            left[j] = (mean[j] - side[j]) * gl;
            right[j] = (mean[j] + side[j]) * gr;
        }
        s.scope.setPoints(left);
        s.scopeR.setPoints(right);
    }
    // The PSG strips: the sum of the oscilloscopes of their tracks (each side of a stereo track after its pan),
    // after the PSG's level, muted or outside a solo of PSG flat.
    if (const int np = psgStrips(); np > 0) {
        using Points = std::array<float, plugin::kTrackScopePoints>;
        // On the stack, one slot per chip of the mode (C-11): no allocation at every status read. Only the
        // chips shown are cleared (O-C3): zeroing the whole array was 16 KiB at every read for two chips.
        std::array<Points, ymengine::kMaxChips> sumL, sumR;
        // Its meters (Indus, 25/11/2026): the peaks of its tracks added up (each side of a panned track after
        // its pan), after the PSG's level, so 0 dB is the PSG at full scale, its three channels at their highest level
        // (the DMA track of an STE can push it into the red, as Indus asked).
        std::array<double, ymengine::kMaxChips> pkL, pkR;
        for (int k = 0; k < np; ++k) {
            sumL[size_t(k)].fill(0);
            sumR[size_t(k)].fill(0);
            pkL[size_t(k)] = pkR[size_t(k)] = 0;
        }
        const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
        const int ste = plugin::steMachine(m_.values_);
        // Sample Mix YM: the first chip's voices play the mix of its sample tracks, so those tracks are
        // already in the levels of its channels; counting them again doubled the meter (C-1). The mode decides
        // it, not the track, so it is read once here (O-C1) instead of once per track.
        const bool mixYm = mixesSamplesIntoYm();
        for (int i = 0; i < n; ++i) {
            const ymengine::TrackRole role = ymengine::trackRole(mode, ste, i);
            const int k = role.chip;
            if (k < 0 || k >= np) continue;
            if (mixYm && k == 0 && role.dma()) continue;
            const Strip& s = strips_[size_t(i)];
            const auto& mean = t.trackScope[size_t(i)];
            const auto& side = t.trackSide[size_t(i)];
            // The pan of every track that has one (C-5): a mono DMA track panned to one side fed both sides.
            const bool pan = panned(i);
            const float gl = pan ? t.panL[size_t(i)] : 1.0f, gr = pan ? t.panR[size_t(i)] : 1.0f;
            const double pl = t.peak[size_t(i)], pr = t.peakR[size_t(i)];
            pkL[size_t(k)] += s.stereo ? pl * gl : std::max(pl, pr) * gl;
            pkR[size_t(k)] += s.stereo ? pr * gr : std::max(pl, pr) * gr;
            for (size_t j = 0; j < mean.size(); ++j) {
                sumL[size_t(k)][j] += s.stereo ? (mean[j] - side[j]) * gl : mean[j] * gl;
                sumR[size_t(k)][j] += s.stereo ? (mean[j] + side[j]) * gr : mean[j] * gr;
            }
        }
        for (int k = 0; k < np; ++k) {
            PsgStrip& g = psgs_[size_t(k)];
            const bool two = psgStereo(k);
            Points& l = sumL[size_t(k)];
            Points& r = sumR[size_t(k)];
            // The gains and the side read once, out of the 128 points (O-C2).
            const float gl = psgGain_[size_t(k)], gr = psgGainR_[size_t(k)];
            if (two)
                for (size_t j = 0; j < l.size(); ++j) {
                    l[j] = std::clamp(l[j] * gl, -1.0f, 1.0f);
                    r[j] = std::clamp(r[j] * gr, -1.0f, 1.0f);
                }
            else
                for (size_t j = 0; j < l.size(); ++j) l[j] = std::clamp((l[j] + r[j]) * 0.5f * gl, -1.0f, 1.0f);
            g.scope.setPoints(l);
            if (two) g.scopeR.setPoints(r);
            const double vl = pkL[size_t(k)] / 3 * double(psgGain_[size_t(k)]),
                         vr = pkR[size_t(k)] / 3 * double(psgGainR_[size_t(k)]);
            if (two) {
                meter(g.vu, g.hold, vl);
                meter(g.vuR, g.holdR, vr);
                keepPeak(g.peak, vl);
                keepPeak(g.peakR, vr);
            } else {
                const double v = std::max(vl, vr);
                meter(g.vu, g.hold, v);
                keepPeak(g.peak, v);
            }
        }
    }
    const bool mono = !stereoOut();
    for (int k = 0; k < 2; ++k) {
        // 3 channels: the ST is mono, the louder of the two outputs (except with the STE DMA).
        const double v = mono ? std::max(t.outPeak[0], t.outPeak[1]) : t.outPeak[size_t(k)];
        const double p = vuPct(v);
        outHold_[size_t(k)] = p > outHold_[size_t(k)] ? p : std::max(0.0, outHold_[size_t(k)] - fall);
        (k ? outR_ : outL_).setLevel(p, outHold_[size_t(k)], v >= 0.999);
        masterVu_[size_t(k)].setLevel(p, outHold_[size_t(k)], v >= 0.999);
        keepPeak(outPeak_[size_t(k)], v);
        if (outNeedle_[size_t(k)].visible()) outNeedle_[size_t(k)].push(v);
    }
    // The Master's oscilloscopes.
    if (masterScope_[0].visible()) {
        ScopePoints l{}, r{};
        const bool sides = masterScope_[1].visible();
        masterPoints(t, sides, l, r);
        masterScope_[0].setPoints(l);
        if (sides) masterScope_[1].setPoints(r);
    }
    // The loudness: M, S and I in LUFS, "-inf" under -70.
    const auto lu = [](float v) {
        // The decimal point whatever the locale. formatDecimal already gives the string: it was copied
        // through a buffer and built again (O-C4).
        return v <= -70.0f ? std::string("-inf") : gemui::formatDecimal("%.1f", double(v));
    };
    const std::string text = "LUFS   M " + lu(t.lufsM) + "   S " + lu(t.lufsS) + "   I " + lu(t.lufsI);
    lufs_.setText(text);  // as wide as its widest text (layout)
}

// Peak amplitude (1 = full scale) to the height of a meter: -48 dB (kVuDb) at 0 %, 0 dB and above at 100 %, linear in
// dB; nothing at -80 dB (0.0001) and below.
double MixerWindow::vuPct(double a) noexcept {
    if (!(a > 0.0001)) return 0;
    const double db = 20 * std::log10(std::min(1.0, a));
    return std::clamp((db + kVuDb) / kVuDb * 100, 0.0, 100.0);
}

const gemui::Slider* MixerWindow::slider(std::string_view id) const noexcept {
    if (id == "mixMaster") return &master_;
    if (id == "mixMaster2") return &master2_;
    if (id == "mixMasterPan") return &masterPan_;
    if (id == "mixYmWidth") return &ymWidth_;
    return nullptr;
}

const VuMeter& MixerWindow::meter(int strip, bool right) const noexcept {
    if (strip == -1) return outL_;
    if (strip == -2) return outR_;
    if (strip == -3 || strip == -4) return masterVu_[size_t(-3 - strip)];
    const Strip& s = strips_[size_t(std::clamp(strip, 0, plugin::kTracks - 1))];
    return right ? s.vuR : s.vu;
}

const VuMeter& MixerWindow::psgMeter(int k, bool right) const noexcept {
    const PsgStrip& g = psgs_[size_t(std::clamp(k, 0, int(psgs_.size()) - 1))];
    return right ? g.vuR : g.vu;
}

const PeakBox& MixerWindow::psgPeak(int k, bool right) const noexcept {
    const PsgStrip& g = psgs_[size_t(std::clamp(k, 0, int(psgs_.size()) - 1))];
    return right ? g.peakR : g.peak;
}

// ------------------------------------------------------------------------------------------- layout

// Places everything in desktop coordinates from the window's origin, top to bottom: the pane of the strips (track
// strips with the PSG strips between their chips), the Master column right of the pane, the output rows and the LUFS
// row under them; then resizes the window to fit. Heights are fixed per mode so the strips' rows line up.
void MixerWindow::layout() {
    const std::string widths = m_.host_.preference("mixerStrips", "medium");
    // Another width of the strips (Indus, 24/11/2026 07:14): the window takes its own width again, 16 strips
    // within the desktop, rather than the pixels asked for the former strips. The size kept goes with it
    // (C-8): layout() places the window itself, without onResize, so the pixels of the former strips would have come
    // back at the next opening.
    if (!stripsPref_.empty() && widths != stripsPref_) {
        userW_ = 0;
        m_.host_.setPreference("mixerSize", std::to_string(userW_) + "x" + std::to_string(userH_));
    }
    stripsPref_ = widths;
    const StripDims& dims = kStripDims[widths == "narrow" ? 0 : widths == "wide" ? 2 : 1];
    const double kStripW16 = dims.strip, kFaderW = dims.fader, kMeterW = dims.meter;
    const double kMonoGap = dims.monoGap;
    // Every oscilloscope as wide (Indus, 24/11/2026 03:45): a stereo side's, sharing its strip's middle line.
    const double scopeSideW = dims.scope > 0 ? dims.scope : kStripW16 / 2 - 1;
    const double ox = box().x, oy = box().y;
    const double x0 = ox + 14;  // .mixbody content (border 2, margin 4, padding 8)
    const double top = oy + 32; // title bar (6 + 26)
    const bool m3 = mode3_;
    const bool dma = m3 && m_.ste();  // DMA tracks in 3-channel mode
    const int n = strips();
    shown_ = n;
    // Taller than its content: the faders and their meters as much longer.
    const double rowH = kRowH + (userH_ > 0 && natH_ > 0 ? std::max(0, userH_ - natH_) : 0);

    // #mixBody: strips side by side (4 px gap), each as wide as its widest item. The DMA tracks have their pan: in
    // 3-channel mode, the YM strips take the same height. Under the fader and under the pan, their values.
    // Every strip as wide as a stereo one, in every mode (Indus, 24/11/2026 06:59): the YM strips of the
    // 3-channel modes, the PSG strips and the strips of 48 and 64 channels too.
    const double base = kStripW16;
    // A pan row too where a PSG's YM voices are in stereo: its balance.
    bool ymPsg = false;
    for (int k = 0; k < psgStrips(); ++k) ymPsg = ymPsg || m_.extras_.global.ymStereo[size_t(k)] != 0;
    const bool panRow = !m3 || dma || ymPsg;
    const double panRows = panRow ? kPanH + kValueH + 2 * kGap : 0;
    const double sendRows = m3 ? 0 : kPanH + kValueH + 2 * kGap;  // Send of the delay: 16 to 64 channels
    const double insRows = sendRows;  // the Insert under it
    // Two sides: Mono and Link on rows under S, on the DMA tracks' strips, the other
    // strips as tall.
    // M and S side by side, as in the Player (Indus, 18/11/2026 05:46); a stereo strip keeps each side's M
    // over its S, and the other strips then keep two rows so that their next rows stay aligned.
    // Both read on the same pass over the strips (O-C5).
    bool anySided = false, anyStereo = false;
    for (int i = 0; i < n; ++i) {
        anySided = anySided || strips_[size_t(i)].sided;
        anyStereo = anyStereo || strips_[size_t(i)].stereo;
    }
    const int np = psgStrips();  // read once (O-C7): it maps the voice mode at every call
    // Multi-PSG: Out under S on the PSG strips, Link of an STE under it; the Master's balance above its Mono.
    // The ST with its YM voices in stereo: the Master's balance on the row of M, the YM's stereo and Link under.
    const bool ymRows = m3 && !monoButton() && ymStereoOn();
    const double sideRows = anySided || np > 0 || ymRows ? 2 * (kLabelH + kGap) : 0;
    // FX under S: 16 to 64 ch, where the tracks have their effects.
    const double fxRows = m3 ? 0 : kLabelH + kGap;
    const double msRows = anyStereo ? 2 * (kLabelH + kGap) : kLabelH + kGap;
    // Label, scope, fader row, its value, pan, send and insert rows, M and S, and the 5 gaps between the fixed items.
    // the row of the peaks under the values; narrow strips in 48 and 64 channels.
    // Multi-PSG: each PSG's YM stereo a row under its Out and Link.
    const double ymExtra = m3 && np > 0 ? kLabelH + kGap : 0;
    // The width of the YM voices in ABC or ACB: a slider and its value on a row at the bottom of the strips,
    // under the Master in Authentic 3ch, under each PSG in ABC or ACB in Multi-PSG.
    const bool ymWidth0 = m3 && np == 0 && m_.extras_.global.ymStereo[0] != 0;
    const double widthRows = ymWidth0 || (m3 && np > 0 && ymPsg) ? kPanH + kValueH + 2 * kGap : 0;
    const double stripH = kLabelH + kScopeH + rowH + kValueH + kPeakH + kGap + panRows + sendRows + insRows +
                          3 * kGap + msRows + fxRows + sideRows + ymExtra + widthRows;
    const double wide = kStripW16;  // a strip with its pan, and its sliders (no narrow strips any more)
    const double y0 = top + kPad;
    const double widthY = y0 + stripH - widthRows + kGap;  // the row of the width sliders
    // The pane of the strips: as wide as the strips up to 16 strips of 32 channels; wider, they scroll under
    // a horizontal bar. Laid out from the pane's content origin, its offset kept within the new content.
    // A strip's width: its rows, its label, and M and S side by side on one side.
    // Widths, not widgets (O-C6): measuring a text goes through the catalogue and scans it, and the caller
    // has the three widths in hand.
    auto stripW = [](double minW, double labelW, double muteW, double soloW, bool stereo) {
        return std::max({minW, labelW, stereo ? 0.0 : muteW + soloW + 2});
    };
    // A stereo strip as wide as a strip of 16 to 32 channels, even among narrow ones (two faders and meters).
    auto minWidth = [&](int i) { return strips_[size_t(i)].stereo ? kStripW16 : panned(i) ? wide : base; };
    // Measured once here and read again by put() and putPsg() (O-C6): each strip's width used to be measured
    // three times per layout, and layout() runs at every parameter change.
    std::array<double, plugin::kTracks> stripWidth{};
    std::array<double, ymengine::kMaxChips> psgWidth{};
    double stripsTotal = 0;
    for (int i = 0; i < n; ++i) {
        const Strip& s = strips_[size_t(i)];
        stripWidth[size_t(i)] = stripW(minWidth(i), s.label.naturalWidth(), s.mute.naturalWidth(),
                                       s.solo.naturalWidth(), s.stereo);
        stripsTotal += stripWidth[size_t(i)] + (i ? kGap : 0);
        if (const int k = psgOfStrip(i); k >= 0) {  // its PSG's strip, a rule after it but the last
            const PsgStrip& g = psgs_[size_t(k)];
            psgWidth[size_t(k)] = stripW(psgStereo(k) ? kStripW16 : base, g.label.naturalWidth(),
                                         g.mute.naturalWidth(), g.solo.naturalWidth(), false);
            stripsTotal += kGap + psgWidth[size_t(k)] + (k + 1 < np ? 2 * kGap + 2 : 0);
        }
    }
    const int paneW = int(std::ceil(stripsTotal));
    // The Master's column, right of the pane: its width with the rule and the gaps (`other`).
    const bool twoM = twoMasters();
    const bool ymBeside0 = m3 && np == 0 && twoM && !monoButton();  // the YM's stereo in Mono's place
    const double monoLinkW0 = (monoButton() ? masterMono_.naturalWidth() + 2 : 0) +
                              (ymBeside0 ? ymStereo_.naturalWidth() + 2 : 0) + link_.naturalWidth();
    const double ymW0 = m3 && np == 0 ? std::max(ymStereo_.naturalWidth(), ymWidth0 ? dims.rowW : 0.0) : 0.0;
    const double colW0 = twoM ? std::max({masterLab_.naturalWidth(), kStripW16, monoLinkW0, masterFx_.naturalWidth(), ymW0})
                              : std::max(masterLab_.naturalWidth(), ymW0);
    const double other = 2 * kGap + 2 + kPad + colW0;
    // The Master's column wider or narrower (YM ABC or ACB on the ST gives it two faders): a size asked keeps
    // its strips, the window taking the difference, rather than losing the last strip (the Digi, Indus 05/12/2026).
    if (userW_ > 0 && !full() && lastOther_ > 0 && std::abs(other - lastOther_) > 0.01) {
        userW_ = std::clamp(int(std::lround(userW_ + other - lastOther_)), 0, kPrefSizeMax);
        m_.host_.setPreference("mixerSize", std::to_string(userW_) + "x" + std::to_string(userH_));
    }
    lastOther_ = other;
    // Resized: the strips as wide as the window leaves them, one strip at least, all of them at most.
    const double frameW = 2 * kPad + 12 + kBarW;  // padding, border and margin around the content, the right bar
    const int minView = std::min(paneW, int(kStripW16));
    // Its own size: 16 strips of 16 or 32 channels, within the desktop's width from where it stands.
    int ownView = std::min(paneW, kPaneStrips * int(kStripW16 + kGap) - int(kGap));
    if (const gemui::Desktop* d = desktop())
        ownView = std::max(minView, std::min(ownView, int(std::floor(d->width() - ox - frameW - other))));
    // A whole number of strips (Indus, 24/11/2026 07:11): the window takes the width of the strips it shows,
    // never a strip cut by its edge; all of them when they are fewer than it would show.
    const auto wholeStrips = [&](int w) {
        if (w >= paneW) return paneW;
        const int unit = int(kStripW16 + kGap);
        return std::clamp(std::max(1, (w + int(kGap)) / unit) * unit - int(kGap), minView, paneW);
    };
    // A size asked stays within the desktop from where the window stands too (07:14).
    int askedView = userW_ > 0 ? std::clamp(int(std::floor(userW_ - frameW - other)), minView, std::max(minView, paneW))
                               : ownView;
    if (const gemui::Desktop* d = desktop())
        askedView = std::max(minView, std::min(askedView, int(std::floor(d->width() - ox - frameW - other))));
    const int viewW = wholeStrips(askedView);
    // The strips scroll under the window's bottom bar: the pane is as tall as they are.
    const double paneH = stripH;
    pane_.setBox({x0, y0, double(viewW), paneH});
    pane_.setContentSize(paneW, int(std::ceil(stripH)));
    pane_.scrollTo(pane_.scroll());
    const double originX = pane_.contentOrigin().x;
    double sx = originX;
    // A value centred at c, as wide as its field.
    auto under = [&](gemui::ValueField& v, double c, double y) {
        const double w = v.naturalWidth() + 2;
        v.setBox({c - w / 2, y, w, kValueH});
    };
    // `sw`: the strip's width, measured by the loop above (O-C6); unused while the strip is hidden.
    auto put = [&](Strip& s, bool on, bool pan, double sw, bool sep) {
        s.back.setVisible(false);
        // The rule from the strip at its left, in the middle of the gap.
        s.sep.setVisible(on && sep);
        if (on && sep) s.sep.setBox({sx - kGap / 2 - 1, y0 - 2, 2, stripH + 2});
        s.peak.setVisible(on);
        s.peakR.setVisible(on && s.stereo);
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&s.label, &s.scope, &s.fader, &s.vu,
                                                                      &s.faderVal, &s.mute, &s.solo})
            w->setVisible(on);
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&s.scopeR, &s.vuR, &s.faderR, &s.faderRVal,
                                                                      &s.muteR, &s.soloR})
            w->setVisible(on && s.stereo);
        s.mono.setVisible(on && s.sided);
        s.link.setVisible(on && s.sided);
        s.scope.setTip(s.stereo ? "Left side, after the pan" : "");
        s.scopeR.setTip("Right side, after the pan");
        s.pan.setVisible(on && pan);
        s.panVal.setVisible(on && pan);
        s.send.setVisible(on && !m3);
        s.sendVal.setVisible(on && !m3);
        s.ins.setVisible(on && !m3);
        s.insVal.setVisible(on && !m3);
        s.fx.setVisible(on && !m3);
        if (!on) return;
        const double lw = s.label.naturalWidth();
        const double mw = s.mute.naturalWidth(), smw = s.solo.naturalWidth();
        const double c = sx + sw / 2;
        double y = y0;
        s.back.setBox({sx - kGap / 2, y0 - 2, sw + kGap, stripH + 2});
        s.back.setVisible(s.back.color() != 0);
        s.label.setBox({c - lw / 2, y, lw, kLabelH});
        y += kLabelH + kGap;
        // A stereo sample: the left and right sides' oscilloscopes side by side, sharing their frame's line.
        if (s.stereo) {
            const double hw = scopeSideW;  // sharing the middle line
            s.scope.setBox({c + 1 - hw, y, hw, kScopeH});
            s.scopeR.setBox({c - 1, y, hw, kScopeH});
        } else {
            // As wide as a stereo side's (Indus, 24/11/2026 03:45), centred; narrower only in a narrower strip.
            const double scw = std::min(scopeSideW, sw - 4);
            s.scope.setBox({c - scw / 2, y, scw, kScopeH});
        }
        y += kScopeH + kGap;
        // .vrow: 26 px .vwrap (slider rotated by 20 px, 16 px slider track in the middle), gap 3, 7 px .vu: 36 px
        // centred on the strip. A stereo sample: each side its fader and its meter 3 px apart, the right side
        // 4 px further, 56 px; each value under its fader and meter.
        // fader 20 px, meter 12 px, 6 px apart; a stereo side 3 px apart, the two sides 4 px apart.
        const double side = kFaderW + kSideGap + kMeterW;
        const double lc = c - 2 - side / 2, rc = c + 2 + side / 2;  // centres of the left and right sides
        if (s.stereo) {
            s.fader.setBox({c - 2 - side, y, kFaderW, rowH});
            s.vu.setBox({c - 2 - kMeterW, y, kMeterW, rowH});
            s.faderR.setBox({c + 2, y, kFaderW, rowH});
            s.vuR.setBox({c + 2 + kFaderW + kSideGap, y, kMeterW, rowH});
        } else {
            s.fader.setBox({c + dims.monoLeft, y, kFaderW, rowH});
            s.vu.setBox({c + dims.monoLeft + kFaderW + kMonoGap, y, kMeterW, rowH});
        }
        y += rowH + kGap;
        under(s.faderVal, s.stereo ? lc : c, y);
        if (s.stereo) under(s.faderRVal, rc, y);
        y += kValueH + kGap;
        // The peaks: under each side's value.
        const double pw = s.stereo ? std::min(kPeakW, sw / 2 - 1) : std::min(kPeakW, sw);
        s.peak.setBox({(s.stereo ? lc : c) - pw / 2, y, pw, kPeakH});
        if (s.stereo) s.peakR.setBox({rc - pw / 2, y, pw, kPeakH});
        y += kPeakH + kGap;
        const double rowW = dims.rowW;  // pan, send and insert, every strip alike
        if (pan) {
            s.pan.setBox({c - rowW / 2, y, rowW, kPanH});
            y += kPanH + kGap;
            under(s.panVal, c, y);
            y += kValueH + kGap;
        } else if (panRow) {
            y += panRows;  // YM channel next to the DMA tracks: M and S aligned with theirs
        }
        if (!m3) {
            s.send.setBox({c - rowW / 2, y, rowW, kPanH});
            y += kPanH + kGap;
            under(s.sendVal, c, y);
            y += kValueH + kGap;
            s.ins.setBox({c - rowW / 2, y, rowW, kPanH});
            y += kPanH + kGap;
            under(s.insVal, c, y);
            y += kValueH + kGap;
        }
        // M and S, each side's under its fader with two sides, then Mono and Link. One side: M and S
        // side by side.
        if (s.stereo) {
            s.mute.setBox({lc - mw / 2, y, mw, kLabelH});
            s.muteR.setBox({rc - s.muteR.naturalWidth() / 2, y, s.muteR.naturalWidth(), kLabelH});
            s.solo.setBox({lc - smw / 2, y + kLabelH + kGap, smw, kLabelH});
            s.soloR.setBox({rc - s.soloR.naturalWidth() / 2, y + kLabelH + kGap, s.soloR.naturalWidth(), kLabelH});
        } else {
            s.mute.setBox({c - mw - 1, y, mw, kLabelH});
            s.solo.setBox({c + 1, y, smw, kLabelH});
        }
        y += msRows;
        if (!m3) {
            s.fx.setBox({c - s.fx.naturalWidth() / 2, y, s.fx.naturalWidth(), kLabelH});
            y += kLabelH + kGap;
        }
        if (s.sided) {
            s.mono.setBox({c - s.mono.naturalWidth() / 2, y, s.mono.naturalWidth(), kLabelH});
            y += kLabelH + kGap;
            s.link.setBox({c - s.link.naturalWidth() / 2, y, s.link.naturalWidth(), kLabelH});
        }
        sx += sw + kGap;
    };
    // The strip of a PSG: label on the row of the tracks', fader, value, M and S on theirs; a rule after it.
    const double psgFaderY = y0 + kLabelH + kGap + kScopeH + kGap;
    const double psgMuteY = psgFaderY + rowH + kGap + kValueH + kGap + kPeakH + kGap + (panRow ? panRows : 0);
    auto putPsg = [&](PsgStrip& g, int k) {
        const bool two = psgStereo(k);
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&g.fader2, &g.val2, &g.pan, &g.panVal, &g.scopeR,
                                                                      &g.link, &g.vuR, &g.peakR})
            w->setVisible(two);
        g.scope.setTip(two ? "Left side of the PSG" : "The PSG: the sum of its tracks, after its level");
        const double lw = g.label.naturalWidth(), sw = psgWidth[size_t(k)],  // measured above (O-C6)
                     c = sx + sw / 2;
        g.label.setBox({c - lw / 2, y0, lw, kLabelH});
        const double scopeY = y0 + kLabelH + kGap;  // on the row of the tracks' oscilloscopes
        if (two) {
            const double hw = scopeSideW;
            g.scope.setBox({c + 1 - hw, scopeY, hw, kScopeH});
            g.scopeR.setBox({c - 1, scopeY, hw, kScopeH});
        } else {
            const double scw = std::min(scopeSideW, sw - 4);
            g.scope.setBox({c - scw / 2, scopeY, scw, kScopeH});
        }
        const double valY = psgFaderY + rowH + kGap;
        const double peakY = valY + kValueH + kGap;
        // Its faders and meters as a track's (Indus, 25/11/2026): each side its fader and its meter, the
        // values and the peaks under them.
        const double side = kFaderW + kSideGap + kMeterW;
        const double lc = c - 2 - side / 2, rc = c + 2 + side / 2;  // centres of the left and right sides
        if (two) {
            // Two sides, each under its side's oscilloscope; the balance on the pans' row, Link under S, or on the
            // row of the tracks' Link.
            g.fader.setBox({c - 2 - side, psgFaderY, kFaderW, rowH});
            g.vu.setBox({c - 2 - kMeterW, psgFaderY, kMeterW, rowH});
            g.fader2.setBox({c + 2, psgFaderY, kFaderW, rowH});
            g.vuR.setBox({c + 2 + kFaderW + kSideGap, psgFaderY, kMeterW, rowH});
            under(g.val, lc, valY);
            under(g.val2, rc, valY);
            const double pw = std::min(kPeakW, sw / 2 - 1);
            g.peak.setBox({lc - pw / 2, peakY, pw, kPeakH});
            g.peakR.setBox({rc - pw / 2, peakY, pw, kPeakH});
            const double py = peakY + kPeakH + kGap;
            g.pan.setBox({c - dims.rowW / 2, py, dims.rowW, kPanH});
            under(g.panVal, c, py + kPanH + kGap);
            const double kw = g.link.naturalWidth();
            // On the row of the tracks' Link (under their Mono) when a track has two sides (Indus, 10/11/2026).
            g.link.setBox({c - kw / 2, psgMuteY + msRows + kLabelH + kGap, kw, kLabelH});
        } else {
            g.fader.setBox({c + dims.monoLeft, psgFaderY, kFaderW, rowH});
            g.vu.setBox({c + dims.monoLeft + kFaderW + kMonoGap, psgFaderY, kMeterW, rowH});
            under(g.val, c, valY);
            const double pw = std::min(kPeakW, sw);
            g.peak.setBox({c - pw / 2, peakY, pw, kPeakH});
        }
        const double mw = g.mute.naturalWidth(), smw = g.solo.naturalWidth();
        g.mute.setBox({c - mw - 1, psgMuteY, mw, kLabelH});  // side by side
        g.solo.setBox({c + 1, psgMuteY, smw, kLabelH});
        const double ow = g.out.naturalWidth();
        g.out.setBox({c - ow / 2, psgMuteY + msRows, ow, kLabelH});
        // Its YM stereo: under Out, or under Link where the PSG has two sides.
        const double yw = g.ym.naturalWidth();
        g.ym.setVisible(true);
        g.ym.setBox({c - yw / 2, psgMuteY + msRows + (two ? 2 : 1) * (kLabelH + kGap), yw, kLabelH});
        const bool ymWide = m_.extras_.global.ymStereo[size_t(k)] != 0;  // its width in ABC or ACB
        g.width.setVisible(ymWide);
        g.widthVal.setVisible(ymWide);
        if (ymWide) {
            g.width.setBox({c - dims.rowW / 2, widthY, dims.rowW, kPanH});
            under(g.widthVal, c, widthY + kPanH + kGap);
        }
        sx += sw + kGap;
        const bool rule = k + 1 < np;
        g.rule.setVisible(rule);
        if (rule) {
            g.rule.setBox({sx + kGap - 2, y0, 2, stripH});
            sx += 2 * kGap + 2;
        }
    };
    for (int k = 0; k < int(psgs_.size()); ++k)
        for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
                 &psgs_[size_t(k)].label, &psgs_[size_t(k)].fader, &psgs_[size_t(k)].val, &psgs_[size_t(k)].mute,
                 &psgs_[size_t(k)].solo, &psgs_[size_t(k)].rule, &psgs_[size_t(k)].fader2, &psgs_[size_t(k)].val2,
                 &psgs_[size_t(k)].pan, &psgs_[size_t(k)].panVal, &psgs_[size_t(k)].scope, &psgs_[size_t(k)].scopeR,
                 &psgs_[size_t(k)].link, &psgs_[size_t(k)].out, &psgs_[size_t(k)].vu, &psgs_[size_t(k)].peak,
                 // The right side's too (C-2): putPsg hides them only for a chip that still has a strip, so
                 // they stayed over the tracks' strips when the mode lost that chip.
                 &psgs_[size_t(k)].vuR, &psgs_[size_t(k)].peakR, &psgs_[size_t(k)].ym, &psgs_[size_t(k)].width,
                 &psgs_[size_t(k)].widthVal})
            w->setVisible(k < np);
    int prevPsg = -1;  // psgOfStrip of the strip before (O-C7)
    for (int i = 0; i < plugin::kTracks; ++i) {
        Strip& s = strips_[size_t(i)];
        const double left = sx;
        // No rule after a chip's strip: its 2 px rule, or the Master's, comes there. The chip of the strip
        // before is the one the previous turn found (O-C7): psgOfStrip maps the voice mode and the roles of
        // two tracks at every call.
        put(s, i < n, panned(i), i < n ? stripWidth[size_t(i)] : 0, i > 0 && prevPsg < 0);
        stripX_[size_t(i)] = left - originX;
        stripW_[size_t(i)] = i < n ? sx - kGap - left : 0;
        const int k = psgOfStrip(i);
        prevPsg = k;
        if (k >= 0) putPsg(psgs_[size_t(k)], k);
    }
    // Master (sixth DAW test, item 78): a 2 px rule, then the label and the fader, at the height of the tracks'.
    // Two Masters: their faders 4 px apart, their letters (L and R) on the row of
    // the oscilloscopes, the balance (stereo outputs only) and Link on the rows of the pans and of M.
    // Mono, where the outputs are stereo: on the row of M, Link under it, a single fader while it is on.
    const bool monoBtn = monoButton(), one = masterMono();
    const bool two = twoMasters();
    // The YM voices in stereo, 3-channel modes: in Mono's place beside Link on the ST, on the row of the FX
    // where Mono is there, on the row of M while the ST is mono.
    ymStereo_.setVisible(m3 && np == 0);  // Multi-PSG: on each PSG's strip
    ymWidth_.setVisible(ymWidth0);
    ymWidthVal_.setVisible(ymWidth0);
    const bool ymBeside = m3 && np == 0 && two && !monoBtn;
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&master1Lab_, &master2Lab_, &master2_, &master2Val_})
        w->setVisible(two && !one);
    link_.setVisible(two);
    masterMono_.setVisible(monoBtn);
    // FX: in 16 to 64 ch, where the Master FX play, on the row of the tracks' FX.
    masterFx_.setVisible(!m3);
    masterPan_.setVisible(two);
    masterPanVal_.setVisible(masterPan_.visible());
    const double sepX = x0 + viewW + 2 * kGap;
    masterSep_.setBox({sepX, y0, 2, paneH});
    const double mlw = masterLab_.naturalWidth();
    // Mono and Link side by side, as M and S.
    const double monoLinkW = (monoBtn ? masterMono_.naturalWidth() + 2 : 0) + (ymBeside ? ymStereo_.naturalWidth() + 2 : 0) +
                             link_.naturalWidth();
    const double colW = colW0;
    const double mc = sepX + 2 + kPad + colW / 2;
    const double faderY = y0 + kLabelH + kScopeH + 2 * kGap;
    masterLab_.setBox({mc - mlw / 2, y0, mlw, kLabelH});
    const double valueY = faderY + rowH + kGap;  // the row of the faders' values
    // Its faders and the outputs' meters beside them, as a strip's (Indus, 24/11/2026): left fader and meter,
    // then right ones, as a stereo strip; one meter and one fader when the outputs are mono or mixed to mono.
    // Two faders go with two meters and one fader with one: twoMasters() is stereoOut(), so both follow !one
    // (C-6: a third case for two faders and one meter could never be reached).
    const bool faders2 = two && !one;
    const int meters = faders2 ? 2 : 1;
    masterVu_[0].setVisible(true);
    masterVu_[1].setVisible(meters == 2);
    const double side = kFaderW + kSideGap + kMeterW;
    double f1x = 0, f2x = 0;  // the faders' left edges
    if (faders2) {
        f1x = mc - 2 - side;
        f2x = mc + 2;
        masterVu_[0].setBox({mc - 2 - kMeterW, faderY, kMeterW, rowH});
        masterVu_[1].setBox({mc + 2 + kFaderW + kSideGap, faderY, kMeterW, rowH});
    } else {
        const double row = kFaderW + kMonoGap + kMeterW;
        f1x = mc - row / 2;
        masterVu_[0].setBox({mc + row / 2 - kMeterW, faderY, kMeterW, rowH});
    }
    master_.setBox({f1x, faderY, kFaderW, rowH});
    // Its oscilloscopes over the faders, on the row of the tracks'.
    {
        const double scopeY = y0 + kLabelH + kGap;
        masterScope_[0].setVisible(true);
        masterScope_[1].setVisible(meters == 2);
        masterScope_[0].setTip(meters == 2 ? "Left output" : "The output");
        masterScope_[1].setTip("Right output");
        if (meters == 2) {
            masterScope_[0].setBox({mc + 1 - scopeSideW, scopeY, scopeSideW, kScopeH});
            masterScope_[1].setBox({mc - 1, scopeY, scopeSideW, kScopeH});
        } else {
            const double scw = std::min(scopeSideW, colW - 4);
            masterScope_[0].setBox({mc - scw / 2, scopeY, scw, kScopeH});
        }
    }
    under(masterVal_, f1x + kFaderW / 2, valueY);
    if (faders2) {
        master2_.setBox({f2x, faderY, kFaderW, rowH});
        under(master2Val_, f2x + kFaderW / 2, valueY);
    }
    // The centres of the meters' sides: the outputs' peaks under them when the Mixer output is None.
    const double peakC0 = meters == 2 ? mc - 2 - side / 2 : f1x + (kFaderW + kMonoGap + kMeterW) / 2;
    const double peakC1 = mc + 2 + side / 2;
    if (two) {
        // The letters of the two faders only where they are both there (C-7: f2x had no value otherwise).
        if (faders2) {
            const double ly = y0 + kLabelH + kGap + 6, lw = master1Lab_.naturalWidth(), rw = master2Lab_.naturalWidth();
            master1Lab_.setBox({f1x + kFaderW / 2 - lw / 2, ly, lw, 11});
            master2Lab_.setBox({f2x + kFaderW / 2 - rw / 2, ly, rw, 11});
        }
        const double py = valueY + kValueH + kGap + kPeakH + kGap, kw = link_.naturalWidth();
        masterPan_.setBox({mc - dims.rowW / 2, py, dims.rowW, kPanH});
        under(masterPanVal_, mc, py + kPanH + kGap);
        // The row of M, Mono and Link side by side on it as M and S; in Multi-PSG without a pan row,
        // the balance there and Mono and Link under it.
        const double my = py + (panRow ? panRows : 2 * (kLabelH + kGap)) + sendRows + insRows;
        const double ow = masterMono_.naturalWidth(), fw = masterFx_.naturalWidth();
        const double lx = mc - monoLinkW / 2;
        masterMono_.setBox({lx, my, ow, kLabelH});
        link_.setBox({lx + monoLinkW - kw, my, kw, kLabelH});
        // FX on the row of the tracks' FX, under M and S.
        masterFx_.setBox({mc - fw / 2, my + msRows, fw, kLabelH});
        const double yw = ymStereo_.naturalWidth();
        if (ymBeside) ymStereo_.setBox({lx, my, yw, kLabelH});
        else ymStereo_.setBox({mc - yw / 2, my + msRows, yw, kLabelH});
    } else {
        const double yw = ymStereo_.naturalWidth();
        const double my = valueY + kValueH + kGap + kPeakH + kGap + (panRow ? panRows : 0) + sendRows + insRows;
        ymStereo_.setBox({mc - yw / 2, my, yw, kLabelH});
    }
    if (ymWidth0) {
        ymWidth_.setBox({mc - dims.rowW / 2, widthY, dims.rowW, kPanH});
        under(ymWidthVal_, mc, widthY + kPanH + kGap);
    }
    sx = mc + colW / 2 + kGap;
    const double stripsW = sx - kGap - x0;

    // Outputs (.mixbody as a block): Out L and Out R rows (6 px margins, collapsed between them), 44 px label (wider
    // for a longer text in the interface language), flex:1 VU meter of 150 px at least, centred on the 16 px row.
    const bool stereo = stereoOut();
    const double labW = std::max({kOutLabelW, outLab_.naturalWidth(), stereo ? outRLab_.naturalWidth() : 0.0});
    // At least the loudness row: its field, then the dB button at the right.
    const double lufsW = lufs_.widthFor("LUFS   M -00.0   S -00.0   I -00.0");
    const double dbW = labDb_.naturalWidth() + 8 + db_.naturalWidth();  // the name 8 px before its box
    // Settings > DISPLAY > Mixer output (Indus, 23/11/2026): Bar, the rows of Out L and Out R; Needle, the
    // needle VU meters of the outputs in their place, side by side, each with its peak under it.
    // None (Indus, 24/11/2026): neither, the Master's meters alone, the outputs' peaks under them.
    const std::string outMode = m_.host_.preference("mixerOutput", "bar");
    const bool needles = outMode == "needle", none = outMode == "none";
    const int nNeedles = stereo ? 2 : 1;
    const double needlesW = nNeedles * OutNeedle::kW + (nNeedles - 1) * kOutGap;
    const double outsMinW = std::max(needles ? needlesW : none ? 0.0 : labW + kOutGap + kOutMinW, lufsW + kOutGap + dbW);
    minW_ = int(std::ceil(std::max(minView + other, outsMinW) + frameW));
    maxW_ = int(std::ceil(std::max(paneW + other, outsMinW) + frameW));  // all the strips side by side
    // Never wider than all its strips (Indus, 24/11/2026 07:00), whatever size was asked or kept: a size kept
    // from a mode with more strips, or asked by the host, too.
    // The strips shown decide the width (07:11): a size asked is taken in whole strips (viewW), never kept as
    // an empty margin; the outputs' rows set a minimum.
    const double contentW = std::min(std::max(stripsW, outsMinW), double(maxW_) - frameW);
    const double rowsW = contentW;  // the rows of the outputs and the loudness
    // Under the strips' and the Master's buttons, in the gap before the outputs, across the window.
    stripsRule_.setBox({x0, top + kPad + paneH + kPad / 2 - 1, rowsW, 2});
    const double outTop = top + kPad + paneH + kPad;
    double ry = outTop + kPad + kOutRowMargin;
    const bool bars = !needles && !none;
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&outLab_, &outL_})
        w->setVisible(bars);
    outRLab_.setVisible(stereo && bars);
    outR_.setVisible(stereo && bars);
    outPeak_[1].setVisible(none ? meters == 2 : stereo);
    outNeedle_[0].setVisible(needles);
    outNeedle_[1].setVisible(needles && stereo);
    if (needles) {
        outNeedle_[0].setName(stereo ? "L" : "Out");
        double nx = x0 + (rowsW - needlesW) / 2;  // centred (Indus, 24/11/2026 03:29)
        for (int k = 0; k < nNeedles; ++k) {
            outNeedle_[size_t(k)].setBox({nx, ry, double(OutNeedle::kW), double(OutNeedle::kH)});
            outPeak_[size_t(k)].setBox({nx + (OutNeedle::kW - kPeakW) / 2, ry + OutNeedle::kH + kGap, kPeakW, kPeakH});
            nx += OutNeedle::kW + kOutGap;
        }
        ry += OutNeedle::kH + kGap + kPeakH + kOutRowMargin;
    } else if (none) {
        // The peaks under the Master's meters, on the row of the tracks' peaks.
        const double py = valueY + kValueH + kGap;
        outPeak_[0].setBox({peakC0 - kPeakW / 2, py, kPeakW, kPeakH});
        outPeak_[1].setBox({peakC1 - kPeakW / 2, py, kPeakW, kPeakH});
    } else {
        const double vuW = rowsW - labW - kOutGap - kPeakW - kOutGap;  // its peak at the right
        const double peakX = x0 + rowsW - kPeakW;
        outLab_.setBox({x0, ry, labW, kOutRowH});
        outL_.setBox({x0 + labW + kOutGap, ry + (kOutRowH - kVuhH) / 2, vuW, kVuhH});
        outPeak_[0].setBox({peakX, ry + (kOutRowH - kPeakH) / 2, kPeakW, kPeakH});
        if (stereo) {
            ry += kOutRowH + kOutRowMargin;
            outRLab_.setBox({x0, ry, labW, kOutRowH});
            outR_.setBox({x0 + labW + kOutGap, ry + (kOutRowH - kVuhH) / 2, vuW, kVuhH});
            outPeak_[1].setBox({peakX, ry + (kOutRowH - kPeakH) / 2, kPeakW, kPeakH});
        }
        ry += kOutRowH + kOutRowMargin;
    }
    // The loudness and the dB button, on a row under the outputs; the loudness centred (Indus, 24/11/2026
    // 03:29), moved left when it would reach the dB button.
    const double lh = lufs_.naturalHeight();
    const double lufsX = std::max(x0, std::min(x0 + (rowsW - lufsW) / 2, x0 + rowsW - dbW - kOutGap - lufsW));
    lufs_.setBox({lufsX, ry, lufsW, lh});
    db_.setBox({x0 + rowsW - db_.naturalWidth(), ry, db_.naturalWidth(), lh});
    labDb_.setBox({x0 + rowsW - dbW, ry + (lh - 16) / 2, labDb_.naturalWidth(), 16});
    ry += lh - kOutRowH;
    const double outBottom = ry + kOutRowH + kOutRowMargin + kPad;

    // Window: content, padding of 8, border and margin of .gwin (6 on each side); bottom: margin and border (4 + 2).
    const double w = contentW + frameW;
    const double h = outBottom + 6 + kBarW - oy;  // and the bottom bar
    // Its height with the faders at kRowH, the smallest; a change of it lays out again for the size asked.
    const int natH = int(std::lround(h - (rowH - kRowH)));
    const bool again = userH_ > 0 && natH != natH_ && !relayout_;
    natH_ = natH;
    if (again) {
        relayout_ = true;
        layout();
        relayout_ = false;
        return;
    }
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    // The edge bars: the bottom one over the strips' overflow, grey when they are all shown; the right one
    // grey, the window as tall as its content.
    // In pixels, a strip of 16 to 32 channels per arrow, a page of strips per press on the track. The range stops at
    // the pane's own maximum (C-4): rounded up to a whole strip, as it was, it went past what the pane can
    // scroll, so the thumb stopped a strip short of the end of its track and sprang back after a drag to it. The
    // overflow is a whole number of strips in every mode but Multi-PSG, whose PSG strips and their rules come between
    // them; there the step still snaps the bar to whole strips, so the last pixels of the overflow are reached by the
    // wheel or by reveal(), and the thumb then shows the whole strips scrolled. The thumb's length is right too, the
    // range plus the page being the width of the content again.
    const int over = pane_.maxScroll().x, unit = int(kStripW16 + kGap);
    hbar_.setRange(0, over > 0 ? double(over) : 1.0, unit);
    hbar_.setPage(over > 0 ? std::max(1, viewW) : 1000, std::max(unit, viewW / unit * unit));
    hbar_.setValue(pane_.scroll().x);
    hbar_.setEnabled(over > 0);
    hbar_.setBounds(edgeHBar());
    vbar_.setRange(0, 1, 1);
    vbar_.setPage(1000, 1);
    vbar_.setEnabled(false);
    vbar_.setBounds(edgeVBar());
    placeSizeBox();
    // No repaint of the whole window here: what moved or changed repaints itself (setBox, setText...).
}

const gemui::ValueField* MixerWindow::valueField(std::string_view id) const {
    if (id == "mixMasterVal") return &masterVal_;
    if (id == "mixMaster2Val") return &master2Val_;
    if (id == "mixMasterPanVal") return &masterPanVal_;
    if (id.substr(0, 9) == "mixPsgVal" && id.size() > 9 && id.size() <= 11 &&
        std::all_of(id.begin() + 9, id.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        const int k = std::stoi(std::string(id.substr(9)));
        return k < int(psgs_.size()) ? &psgs_[size_t(k)].val : nullptr;
    }
    using Prefix = std::pair<std::string_view, int>;
    for (const auto& [prefix, k] :
         {Prefix{"mixFadVal", 0}, Prefix{"mixPanVal", 1}, Prefix{"mixSendVal", 2}, Prefix{"mixFadRVal", 3},
          Prefix{"mixInsVal", 4}}) {
        if (id.substr(0, prefix.size()) != prefix) continue;
        const std::string_view num = id.substr(prefix.size());
        const auto digit = [](char c) { return c >= '0' && c <= '9'; };
        if (num.empty() || num.size() > 2 || !std::all_of(num.begin(), num.end(), digit)) return nullptr;
        const int i = std::stoi(std::string(num));
        if (i >= plugin::kTracks) return nullptr;
        const Strip& s = strips_[size_t(i)];
        return k == 4 ? &s.insVal : k == 3 ? &s.faderRVal : k == 2 ? &s.sendVal : k == 1 ? &s.panVal : &s.faderVal;
    }
    return nullptr;
}

std::string MixerWindow::valueText(std::string_view id) const {
    const gemui::ValueField* v = valueField(id);
    return v ? v->text() : std::string();
}

bool MixerWindow::lit(std::string_view id) const {
    if (id == "mixLink") return link_.on();
    if (id == "mixMasterMono") return masterMono_.on();
    for (const std::string_view prefix : {std::string_view("mixLink"), std::string_view("mixMono")}) {
        if (id.substr(0, prefix.size()) != prefix) continue;
        const std::string_view num = id.substr(prefix.size());
        if (num.empty() || num.size() > 2 || !std::all_of(num.begin(), num.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return false;
        const int i = std::stoi(std::string(num));
        if (i >= plugin::kTracks) return false;
        const Strip& s = strips_[size_t(i)];
        return prefix == "mixLink" ? s.link.on() : s.mono.on();
    }
    return false;
}

// Fixed ids first, then the value fields, the Master's, the PSG strips' prefixes and the strips' prefixes with their
// number. Longer prefixes are tested before the shorter ones they start with ("mixFadR" before "mixFad").
std::optional<Rect> MixerWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "mixWin") return bounds();
    for (int k = 0; k < 2; ++k)
        if (id == (k ? "mixMasterScopeR" : "mixMasterScope"))
            return masterScope_[size_t(k)].visible() ? std::optional<Rect>(masterScope_[size_t(k)].bounds())
                                                      : std::nullopt;
    if (id == "vuhL") return outL_.visible() ? std::optional<Rect>(outL_.bounds()) : std::nullopt;
    if (id == "vuhR") return outR_.visible() ? std::optional<Rect>(outR_.bounds()) : std::nullopt;
    if (id == "mixSep") return masterSep_.bounds();
    if (id == "mixRule") return stripsRule_.bounds();
    for (int k = 0; k < 2; ++k)
        if (id == (k ? "mixNeedleR" : "mixNeedleL"))
            return outNeedle_[size_t(k)].visible() ? std::optional<Rect>(outNeedle_[size_t(k)].bounds()) : std::nullopt;
    if (id == "mixStrips") return pane_.bounds();
    if (id == "mixHBar") return hbar_.bounds();
    if (id == "mixVBar") return vbar_.bounds();
    if (id == "mixMasterLab") return masterLab_.bounds();
    if (id == "mixMaster") return master_.bounds();
    for (int k = 0; k < 2; ++k)
        if (id == (k ? "mixMasterVuR" : "mixMasterVu"))
            return masterVu_[size_t(k)].visible() ? std::optional<Rect>(masterVu_[size_t(k)].bounds()) : std::nullopt;
    if (id == "mixPeakOutL") return outPeak_[0].bounds();
    if (id == "mixPeakOutR") return outPeak_[1].visible() ? std::optional<Rect>(outPeak_[1].bounds()) : std::nullopt;
    if (id == "mixLufs") return lufs_.bounds();
    if (id == "mixDb") return db_.bounds();
    if (const gemui::ValueField* v = valueField(id))
        return v->visible() ? std::optional<Rect>(v->bounds()) : std::nullopt;
    const std::pair<std::string_view, const gemui::Widget*> stereo[] = {{"mixMaster2", &master2_},
                                                                        {"mixMasterPan", &masterPan_},
                                                                        {"mixLink", &link_},
                                                                        {"mixMasterMono", &masterMono_},
                                                                        {"mixMasterFx", &masterFx_},
                                                                        {"mixYmStereo", &ymStereo_},
                                                                        {"mixYmWidth", &ymWidth_},
                                                                        {"mixMaster1Lab", &master1Lab_},
                                                                        {"mixMaster2Lab", &master2Lab_}};
    for (const auto& [name, w] : stereo)
        if (id == name) return w->visible() ? std::optional<Rect>(w->bounds()) : std::nullopt;
    if (id == "mixMasterArea") {
        // From the rule to the right edge of the widest Master element, over the height of the rule.
        const Rect sep = masterSep_.bounds();
        int right = std::max(masterLab_.bounds().right(), master_.bounds().right());
        for (const auto& [name, w] : stereo)
            if (w->visible()) right = std::max(right, w->bounds().right());
        return Rect{sep.x, sep.y, right - sep.x, sep.h};
    }
    // PSG strips.
    for (const std::string_view prefix : {"mixPsgVuR", "mixPsgVu", "mixPsgPeakR", "mixPsgPeak", "mixPsgLab", "mixPsgRVal", "mixPsgPanVal", "mixPsgVal", "mixPsgMute",
                                          "mixPsgSolo", "mixPsgRule", "mixPsgLink", "mixPsgOut", "mixPsgYmWidth", "mixPsgYm", "mixPsgPan", "mixPsgScopeR",
                                          "mixPsgScope", "mixPsgR", "mixPsg"}) {
        if (id.substr(0, prefix.size()) != prefix) continue;
        const std::string_view num = id.substr(prefix.size());
        if (num.empty() || num.size() > 2 || !std::all_of(num.begin(), num.end(), [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        const int k = std::stoi(std::string(num));
        if (k >= int(psgs_.size())) return std::nullopt;
        const PsgStrip& g = psgs_[size_t(k)];
        const gemui::Widget* w = &g.fader;
        if (prefix == "mixPsgLab") w = &g.label;
        else if (prefix == "mixPsgVal") w = &g.val;
        else if (prefix == "mixPsgMute") w = &g.mute;
        else if (prefix == "mixPsgSolo") w = &g.solo;
        else if (prefix == "mixPsgRule") w = &g.rule;
        else if (prefix == "mixPsgRVal") w = &g.val2;
        else if (prefix == "mixPsgPanVal") w = &g.panVal;
        else if (prefix == "mixPsgLink") w = &g.link;
        else if (prefix == "mixPsgOut") w = &g.out;
        else if (prefix == "mixPsgYm") w = &g.ym;
        else if (prefix == "mixPsgYmWidth") w = &g.width;
        else if (prefix == "mixPsgPan") w = &g.pan;
        else if (prefix == "mixPsgR") w = &g.fader2;
        else if (prefix == "mixPsgScopeR") w = &g.scopeR;
        else if (prefix == "mixPsgScope") w = &g.scope;
        else if (prefix == "mixPsgVuR") w = &g.vuR;
        else if (prefix == "mixPsgVu") w = &g.vu;
        else if (prefix == "mixPsgPeakR") w = &g.peakR;
        else if (prefix == "mixPsgPeak") w = &g.peak;
        return w->visible() ? std::optional<Rect>(w->bounds()) : std::nullopt;
    }
    struct Part {
        std::string_view prefix;
        const gemui::Widget* (*pick)(const Strip&);
    };
    static constexpr Part parts[] = {
        {"mixLab", [](const Strip& s) -> const gemui::Widget* { return &s.label; }},
        {"mixScopeR", [](const Strip& s) -> const gemui::Widget* { return &s.scopeR; }},  // before mixScope
        {"mixScope", [](const Strip& s) -> const gemui::Widget* { return &s.scope; }},
        {"mixFadR", [](const Strip& s) -> const gemui::Widget* { return &s.faderR; }},  // before mixFad
        {"mixFad", [](const Strip& s) -> const gemui::Widget* { return &s.fader; }},
        {"mixVuR", [](const Strip& s) -> const gemui::Widget* { return &s.vuR; }},  // before mixVu
        {"mixVu", [](const Strip& s) -> const gemui::Widget* { return &s.vu; }},
        {"mixPan", [](const Strip& s) -> const gemui::Widget* { return &s.pan; }},
        {"mixSend", [](const Strip& s) -> const gemui::Widget* { return &s.send; }},
        {"mixIns", [](const Strip& s) -> const gemui::Widget* { return &s.ins; }},
        {"mixMuteR", [](const Strip& s) -> const gemui::Widget* { return &s.muteR; }},  // before mixMute
        {"mixMute", [](const Strip& s) -> const gemui::Widget* { return &s.mute; }},
        {"mixSoloR", [](const Strip& s) -> const gemui::Widget* { return &s.soloR; }},  // before mixSolo
        {"mixSolo", [](const Strip& s) -> const gemui::Widget* { return &s.solo; }},
        {"mixLink", [](const Strip& s) -> const gemui::Widget* { return &s.link; }},  // "mixLink" alone: the Masters
        {"mixMono", [](const Strip& s) -> const gemui::Widget* { return &s.mono; }},
        {"mixFx", [](const Strip& s) -> const gemui::Widget* { return &s.fx; }},
        {"mixSep", [](const Strip& s) -> const gemui::Widget* { return &s.sep; }},
        {"mixPeakR", [](const Strip& s) -> const gemui::Widget* { return &s.peakR; }},  // before mixPeak
        {"mixPeak", [](const Strip& s) -> const gemui::Widget* { return &s.peak; }},
        {"mixBack", [](const Strip& s) -> const gemui::Widget* { return &s.back; }},
    };
    for (const Part& p : parts) {
        if (id.substr(0, p.prefix.size()) != p.prefix) continue;
        const std::string_view num = id.substr(p.prefix.size());
        if (num.empty() || num.size() > 2 || !std::all_of(num.begin(), num.end(), [](char c) { return c >= '0' && c <= '9'; }))
            return std::nullopt;
        const int i = std::stoi(std::string(num));
        if (i >= plugin::kTracks) return std::nullopt;
        const gemui::Widget* w = p.pick(strips_[size_t(i)]);
        return w->visible() ? std::optional<Rect>(w->bounds()) : std::nullopt;
    }
    return std::nullopt;
}

}  // namespace stym::pluginui
