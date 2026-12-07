// STYM2149 — pluginui: Digidrum editor
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The window edits the slots in MainWindow's NonParamState (digiSlots: settings and 8-bit source; digidrums: the
// 4-bit values the engine plays) through Host::editExtras, after pushing an UndoEntry of kind Digi. The 4-bit values
// are always recomputed from the 8-bit source (editBytes). Several-slot changes go through editAll, which asks first
// when the memory of the Atari would overflow. The overview of the window is in the header.
#include "pluginui/DigidrumWindow.h"

#include <memory>
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "gemui/Controls.h"
#include "gemui/Alert.h"
#include "gemui/Language.h"
#include "plugincore/DmaSample.h"
#include "plugincore/Mapping.h"
#include "plugincore/Parameters.h"
#include "plugincore/SteMemory.h"
#include "pluginui/BankMenu.h"
#include "pluginui/Layout.h"
#include "pluginui/MainWindow.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Face;
using gemui::Font;
using gemui::MenuItem;
using gemui::Rect;
using plugin::DigiConvert;
using plugin::DigidrumSlotState;
namespace colors = gemui::colors;

namespace {

constexpr double kPad = 8, kGap = 8;  // padding of the content and gap between the items of a row (px)
constexpr double kGainDb = 3;         // step of the -3 dB and +3 dB tools
// Rate presets in Hz; the first is the prototype's rate (its tooltip says so).
constexpr std::array<double, 3> kPresetHz = {7800, 8000, 11025};
// Entries of the Stereo menu, in the order of plugin::DigiStereo.
constexpr std::array<const char*, 3> kStereoNames = {"Left", "Right", "Mix"};

// An integer with a "+" when positive (fine tune).
std::string signedText(int v) { return v > 0 ? "+" + std::to_string(v) : std::to_string(v); }

// Cutoffs of the More menu's filters.
constexpr std::array<int, 4> kLowPassHz = {1000, 2000, 3000, 4000}, kHighPassHz = {50, 100, 200, 400};

// Loop start and Loop end kept inside the part, 0 where they meet its edges.
void normalizeLoop(ymengine::DigidrumSlot& p, uint32_t len) {
    const ymengine::SampleSpan part = ymengine::sampleSpan(p.start, p.end, len);
    if (p.loopStart && (p.loopStart <= part.start || p.loopStart >= part.end)) p.loopStart = 0;
    if (p.loopEnd && (p.loopEnd >= part.end || p.loopEnd <= part.start)) p.loopEnd = 0;
    if (p.loopStart && p.loopEnd && p.loopEnd <= p.loopStart) p.loopEnd = 0;
}

// The source cut to values [a, b), Start, End and the loop moved with it (Trim, Cut silence).
void cropSlot(DigidrumSlotState& s, std::vector<int8_t>& src, uint32_t a, uint32_t b) {
    const auto n0 = uint32_t(src.size());
    b = std::min(b, n0);
    if (a >= b) return;
    const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, n0);
    const ymengine::SampleSpan lp = ymengine::loopSpan(part, s.play.loopStart, s.play.loopEnd);
    const bool own = s.play.loopStart || s.play.loopEnd;
    src = std::vector<int8_t>(src.begin() + a, src.begin() + b);
    const uint32_t len = b - a;
    auto m = [a, len](uint32_t v) { return uint32_t(std::clamp<int64_t>(int64_t(v) - int64_t(a), 0, len)); };
    uint32_t ns = m(part.start), ne = m(part.end);
    if (ne <= ns) {
        ns = 0;
        ne = len;
    }
    s.play.start = ns;
    s.play.end = ne;
    s.play.loopStart = s.play.loopEnd = 0;
    if (own) {
        const uint32_t ls = m(lp.start), le = m(lp.end);
        if (le > ls) {
            s.play.loopStart = ls == ns ? 0 : ls;
            s.play.loopEnd = le == ne ? 0 : le;
        }
    }
}

// Slots in a new order: slot i takes what slot order[i] held; the pads of every track and instrument follow
// their sample.
void permuteSlots(plugin::NonParamState& s, const std::vector<int>& order) {
    const auto slots = s.digiSlots;
    const auto drums = s.digidrums;
    std::vector<int> inv(slots.size());
    for (size_t i = 0; i < inv.size(); ++i) inv[i] = int(i);
    for (size_t i = 0; i < order.size() && i < slots.size(); ++i) {
        const auto k = size_t(order[i]);
        s.digiSlots[i] = slots[k];
        s.digidrums[i] = drums[k];
        inv[k] = int(i);
    }
    auto remap = [&inv](std::array<uint8_t, ymengine::kDigidrumPads>& pads) {
        for (uint8_t& p : pads)
            if (p < inv.size()) p = uint8_t(inv[p]);
    };
    for (auto& t : s.tracks) remap(t.patch.digiPads);
    for (auto& x : s.instruments) remap(x.patch.digiPads);
}

// How many tracks (Digidrum generator) and used Digidrum instruments play each slot.
std::vector<int> usages(const plugin::ParamValues& values, const plugin::NonParamState& s) {
    std::vector<int> n(size_t(ymengine::kDigidrumSlotsMax), 0);
    auto count = [&n](const std::array<uint8_t, ymengine::kDigidrumPads>& pads) {
        std::array<bool, ymengine::kDigidrumSlotsMax> seen{};
        for (uint8_t p : pads)
            if (p < n.size() && !seen[p]) {
                seen[p] = true;
                ++n[p];
            }
    };
    for (int t = 0; t < plugin::kTracks; ++t)
        if (plugin::effectiveGenerator(values, t) == ymengine::Generator::Digidrum)
            count(s.tracks[size_t(t)].patch.digiPads);
    for (const auto& x : s.instruments)
        if (x.used && x.patch.generator == ymengine::Generator::Digidrum) count(x.patch.digiPads);
    return n;
}

// Baseline of a line of text of `px` in a line box of `lineH`.
int baselineIn(double lineTop, double lineH, int px) {
    const Font::LineBox lb = Font::lineBox("0", px);
    return gemui::snap(lineTop + std::floor((lineH - lb.height()) / 2) + lb.ascent);
}

}  // namespace

// ------------------------------------------------------------------------------------------- DigiSlotButton, DigiList

// Released outside the button: a drop (the press is cancelled, no click); inside: a normal click.
void DigiSlotButton::mouseUp(const gemui::MouseEvent& e) {
    if (!bounds().contains(e.pos) && onDrop && enabled()) {
        Button::mouseCancel();
        onDrop(e.pos);
        return;
    }
    Button::mouseUp(e);
}

void DigiList::set(std::vector<Row> rows, int chosen, std::string sort) {
    if (rows == rows_ && chosen == chosen_ && sort == sort_) return;
    rows_ = std::move(rows);
    chosen_ = chosen;
    sort_ = std::move(sort);
    top_ = std::clamp(top_, 0, std::max(0, int(rows_.size()) - kRows));
    repaint();
}

std::vector<std::string_view> DigiList::keys() const {
    if (format_) return {"num", "name", "len", "rate", "fmt", "bytes", "used"};
    return {"num", "name", "len", "rate", "bytes", "used"};
}

int DigiList::width() const noexcept { return format_ ? 590 : 520; }

// Column edges in pixels from the list's left, for 6 columns (7 edges) or 7 with Format (8 edges).
int DigiList::colX(int c) const noexcept {
    static constexpr std::array<int, 7> kX = {4, 44, 200, 280, 360, 440, 500};
    static constexpr std::array<int, 8> kXFormat = {4, 44, 200, 280, 360, 440, 520, 570};
    return bounds().x + (format_ ? kXFormat[size_t(std::clamp(c, 0, 7))] : kX[size_t(std::clamp(c, 0, 6))]);
}

Rect DigiList::headRect(int col) const noexcept {
    const Rect r = bounds();
    return {colX(col) - 2, r.y, colX(col + 1) - colX(col), kHeadH};
}

Rect DigiList::rowRect(int line) const noexcept {
    const Rect r = bounds();
    return {r.x + 1, r.y + kHeadH + line * kRowH, r.w - 2, kRowH};
}

// Header (a triangle after the sorted column's head), then the rows from top_: the chosen one inverted, a slot past
// the memory of the Atari in the clip red; an empty slot shows its number only.
void DigiList::paint(gemui::Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    p.frame(r, 1, colors::kBlack);
    const std::vector<const char*> heads = format_
                                               ? std::vector<const char*>{"#", "Name", "Length", "Rate", "Format",
                                                                          "Bytes", "Used"}
                                               : std::vector<const char*>{"#", "Name", "Length", "Rate", "Bytes", "Used"};
    const std::vector<std::string_view> ks = keys();
    const int cols = int(ks.size());
    const bool down = !sort_.empty() && sort_[0] == '-';
    const std::string key = down ? sort_.substr(1) : sort_;
    for (int c = 0; c < cols; ++c) {
        const int x = colX(c);
        p.textAt(heads[size_t(c)], x, baselineIn(r.y + 1, kHeadH - 2, 14), 14, colors::kBlack);
        if (key == ks[size_t(c)]) {  // the sort: a small triangle after the head, pointing its way
            const double w = Font::width(heads[size_t(c)], 14);
            const int tx = x + int(std::ceil(w)) + 4, ty = r.y + 6;
            for (int i = 0; i < 4; ++i) {
                const int row = down ? ty + i : ty + 3 - i;
                p.fill({tx + i, row, 7 - 2 * i, 1}, colors::kBlack);
            }
        }
    }
    p.fill({r.x, r.y + kHeadH - 1, r.w, 1}, colors::kBlack);
    const std::string mono(gemui::uiText("Mono")), stereo(gemui::uiText("Stereo"));  // 
    const gemui::RawText raw(true);  // numbers and names, the same in every language
    for (int line = 0; line < kRows; ++line) {
        const int i = top_ + line;
        if (i >= int(rows_.size())) break;
        const Row& row = rows_[size_t(i)];
        const Rect rr = rowRect(line);
        const bool sel = row.slot == chosen_;
        if (sel) p.fill(rr, colors::kBlack);
        const gemui::Color ink = sel ? colors::kWhite : row.muted ? colors::kClip : colors::kBlack;
        const int base = baselineIn(rr.y, kRowH, 14);
        char b[32];
        auto text = [&](int c, const std::string& t) { p.textAt(t, colX(c), base, 14, ink); };
        text(0, std::to_string(row.slot + 1));
        text(1, row.values ? (row.name.empty() ? std::string("-") : row.name) : std::string(""));
        if (!row.values) continue;
        // The decimal point whatever the locale.
        std::snprintf(b, sizeof b, "%s",
                      gemui::formatDecimal("%.2f s", row.rate > 0 ? row.values / row.rate : 0.0).c_str());
        text(2, b);
        std::snprintf(b, sizeof b, "%.0f", row.rate);
        text(3, b);
        const int f = format_ ? 1 : 0;
        if (format_) text(4, row.stereo ? stereo : mono);
        text(4 + f, std::to_string(row.bytes));
        text(5 + f, std::to_string(row.used));
    }
}

// A click in the header sorts by its column; on a row, picks its slot.
void DigiList::mouseUp(const gemui::MouseEvent& e) {
    if (e.button != gemui::MouseButton::Left || !bounds().contains(e.pos)) return;
    if (e.pos.y < bounds().y + kHeadH) {
        const std::vector<std::string_view> ks = keys();
        for (int c = 0; c < int(ks.size()); ++c)
            if (headRect(c).contains(e.pos) && onSort) return onSort(std::string(ks[size_t(c)]));
        return;
    }
    const int line = (e.pos.y - bounds().y - kHeadH) / kRowH, i = top_ + line;
    if (line >= 0 && line < kRows && i < int(rows_.size()) && onPick) onPick(rows_[size_t(i)].slot);
}

bool DigiList::mouseWheel(const gemui::WheelEvent& e) {
    if (e.dy == 0) return false;
    const int last = std::max(0, int(rows_.size()) - kRows);
    top_ = std::clamp(top_ + (e.dy > 0 ? 3 : -3), 0, last);
    repaint();
    return true;
}

DigidrumWindow::DigidrumWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), 300, 90});  // provisional size: layout() sets the real one at the first refresh
}

// Creates and styles every control once (ids, tooltips, ranges); refresh() fills them in.
void DigidrumWindow::build() {
    setTitle("DIGIDRUMS");
    for (gemui::Label* l : {&hint_, &hint2_}) {
        l->setFace(Face::kSmall);
        l->setColor(colors::kHint);
    }
    // Eight slots to a page, each as wide as "255" (the widest number: 255 slots at the most).
    for (int k = 0; k < 8; ++k) {
        Button& b = slots_[size_t(k)];
        b.setText(std::to_string(k + 1));
        b.setPadding(2, 6);
        b.setMinWidth(b.widthFor("255"));
    }
    prev_.setTip("The eight slots before");
    next_.setTip("The eight slots after");
    gauge_.setTip("Memory the samples take out of what the Atari leaves them; red: some do not fit and are silent");
    // The name typed in place (Indus, 30/10/2026 02:55), in the font of the labels, from the left.
    name_.setPx(14);
    name_.setLeftAligned(true);
    name_.setTip("Name of this slot, 16 characters (shown in its tip and kept in banks): type it, Enter keeps it");
    banksBtn_.setTip("Save the slots as a named bank, load or delete a bank (library shared by all projects)");
    rate_.setRange(ymengine::kDigidrumRateMin, ymengine::kDigidrumRateMax, 1);
    rate_.setTip("Timer rate at the root note (Resample off: the values are kept, the pitch moves). A file loads at "
                 "this rate.");
    rate_.setId("digRate");
    for (size_t k = 0; k < presets_.size(); ++k) {
        presets_[k].setText(std::to_string(int(kPresetHz[k])));
        presets_[k].setTip("Rate " + std::to_string(int(kPresetHz[k])) + " Hz" +
                           (k == 0 ? " (the prototype's rate)" : ""));
    }
    resample_.setTip("Resample on: a new rate resamples the sample, which keeps its length and its pitch");
    root_.setRange(0, 127, 1);
    root_.setTip("Root note: the note that plays this slot at its rate");
    root_.setId("digRoot");
    fine_.setRange(-ymengine::kDigidrumCentsMax, ymengine::kDigidrumCentsMax, 1);
    fine_.setTip("Fine tuning of this slot in cents");
    fine_.setId("digFine");
    // Typed values: as many dashes as the longest value ("20000 Hz", "Sol#-1", "+100 ct").
    for (gemui::ValueField* f : {&ratev_, &rootv_, &finev_, &startv_, &endv_}) f->setPx(14);
    rootv_.setPadChars(2);
    rootv_.setWholeText(true);  // a note name: C#4, Sol3 or a MIDI number
    rootv_.setTip("Click to type a note (C#4, Sol3) or a MIDI note number");
    finev_.setPadChars(1);
    ratev_.setUnit(" Hz");  // the units stay in normal video under the pointer
    finev_.setUnit(" ct");
    load_.setTip("Load an audio file into this slot (a stereo file as Stereo says, resampled to the rate); a file "
                 "dropped on the drawing loads too");
    stereo_.setTip("What Load takes from a stereo file: its left channel, its right channel, or both mixed");
    play_.setTip("Play this slot's part at its rate, through the chip's volume table: once, or with Loop on in a loop "
                 "until Play or Loop is clicked again");
    play_.setId("digPlay");
    clear_.setTip("Empty this slot (name, sample, Start, End and Loop)");
    loop_.setTip("Repeat the part from Start to End while the note is held; at note off it plays on to End");
    start_.setTip("First value played (and of the loop)");
    end_.setTip("End of the part played (the value after its last one)");
    start_.setId("digStart");
    end_.setId("digEnd");
    convert_.setTip("Linear: 4-bit values as the prototype; YM levels: matched to the chip's measured output levels");
    normalize_.setTip("Raise the 8-bit source to full scale");
    reverse_.setTip("Reverse the sample: it plays from its end");
    fade_.setTip("Fade the sample out to its end");
    sign_.setTip("Flip the top bit of each byte (signed <-> unsigned)");
    gainDown_.setTip("Lower the 8-bit source by 3 dB");
    gainUp_.setTip("Raise the 8-bit source by 3 dB (clipped)");
    wave_.setTip("Click to load a file into this slot; drag Start, End or the loop's lines (Shift: the loop's where "
                 "they meet); wheel: zoom, Shift+wheel: scroll");
    more_.setPopup(true);
    more_.setTip("More tools: fade in, low-pass and high-pass filters, light compression, 4-bit dither, trim to Start "
                 "and End, cut the silence at both ends");
    slotBtn_.setPopup(true);
    slotBtn_.setTip("Copy, paste, duplicate or move this slot; delete the unused slots, compact them, fit them in the "
                    "memory; export this slot as a WAV file");
    listBtn_.setTip("Show every slot as a list: number, name, length, rate, bytes and how many tracks or instruments "
                    "play it");
    advised_.setTip("Resample this slot to the lowest rate that keeps its sound as well as the 4-bit conversion does");
    zoomOut_.setTip("Zoom out of the drawing");
    zoomIn_.setTip("Zoom into the drawing, around the part played");
    zoomAll_.setTip("Show the whole sample");
    zero_.setTip("A handle dragged on the drawing stops on the nearest zero crossing (no click)");
    source8_.setTip("Draw and play the 8-bit source instead of the 4-bit values, to compare them");
    loopStartV_.setTip("First value of the loop, inside Start to End; click to type it");
    loopEndV_.setTip("End of the loop (the value after its last one), inside Start to End; click to type it");
    wholeLoop_.setTip("The loop over the whole part, Start to End");
    for (gemui::ValueField* f : {&loopStartV_, &loopEndV_}) f->setPx(14);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &hint_,   &hint2_,  &sep_,     &labSlot_,  &labName_, &name_,      &labRate_,  &rate_,   &ratev_,
             &labRoot_, &root_,  &rootv_,   &labFine_,  &fine_,    &finev_,     &banksBtn_, &labStereo_, &stereo_, &labSample_, &wave_,
             &load_,   &play_,   &clear_,   &loop_,     &labStart_, &start_,    &startv_,   &labEnd_, &end_,
             &endv_,   &labConvert_, &labTools_, &normalize_, &reverse_, &fade_,   &sign_,
             &gainDown_, &gainUp_, &prev_, &next_, &labMemory_, &gauge_, &memText_, &resample_, &more_, &slotBtn_,
             &listBtn_, &advised_, &labView_, &zoomOut_, &zoomIn_, &zoomAll_, &zero_, &source8_, &labLoopStart_,
             &loopStartV_, &labLoopEnd_, &loopEndV_, &wholeLoop_, &listView_})
        add(*w);
    // Resample, Loop, Zero and 8-bit as check boxes, their names clickable; 4-bit a pop-up menu.
    for (auto [l, b] : std::initializer_list<std::pair<SwitchLabel*, gemui::Button*>>{
             {&labResampleX_, &resample_}, {&labLoopX_, &loop_}, {&labZeroX_, &zero_}, {&labSourceX_, &source8_}}) {
        add(*l);
        b->setCheckLook(true);
        l->bind(*b);
    }
    add(convert_);
    convert_.setPopup(true);
    convert_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        for (const DigiConvert c : {DigiConvert::Linear, DigiConvert::YmLevels}) {
            gemui::MenuItem m;
            m.label = c == DigiConvert::Linear ? "Linear" : "YM levels";
            m.pick = [this, c] {
                if (state().convert == c) return;
                editBytes([c](DigidrumSlotState& s, std::vector<int8_t>&) { s.convert = c; });
            };
            items.push_back(std::move(m));
        }
        m_.popup(convert_, std::move(items), state().convert == DigiConvert::YmLevels ? 1 : 0);
    };
    for (auto& b : slots_) add(b);
    for (auto& b : presets_) add(b);
}

// Connects every control: settings through edit (one undo step, per gesture for a slider), sample changes through
// editBytes, the rate through setRate, slot operations through editAll.
void DigidrumWindow::wire() {
    onClose = [this] {
        stopPreview();  // a loop never plays on behind a closed window
        m_.syncWindowButtons();
    };
    for (int k = 0; k < 8; ++k) {
        slots_[size_t(k)].onClick = [this, k] { selectSlot(slot() / 8 * 8 + k); };
        // A slot dragged onto another swaps them.
        slots_[size_t(k)].onDrop = [this, k](gemui::Point at) {
            for (int j = 0; j < 8; ++j)
                if (j != k && slots_[size_t(j)].visible() && slots_[size_t(j)].bounds().contains(at)) {
                    const int base = slot() / 8 * 8;
                    swapSlots(base + k, base + j);
                    selectSlot(base + j);
                    return;
                }
        };
    }
    prev_.onClick = [this] { selectSlot(std::max(0, slot() - 8)); };
    next_.onClick = [this] { selectSlot(std::min(count() - 1, slot() + 8)); };
    name_.onChange = [this] {  // 16 characters at most
        if (name_.text().size() > plugin::kDigidrumNameMax)
            name_.setText(name_.text().substr(0, plugin::kDigidrumNameMax));
    };
    name_.onEnter = [this] { m_.desk_.setKeyFocus(nullptr); };  // the field left: onCommit
    name_.onCommit = [this] { commitName(); };
    banksBtn_.onClick = [this] { banksMenu(); };
    // Stereo: an option of the window, kept in the preferences like the other settings of the interface; it
    // applies to the next file loaded.
    stereo_.setPopup(true);  // a GEM pop-up button, with its shadow
    stereo_.onClick = [this] {
        std::vector<MenuItem> items;
        for (size_t k = 0; k < kStereoNames.size(); ++k) {
            MenuItem m;
            m.label = kStereoNames[k];
            m.pick = [this, k] {
                m_.host_.setPreference(plugin::kDigiStereoPref, plugin::digiStereoName(plugin::DigiStereo(k)));
                refresh();
            };
            items.push_back(std::move(m));
        }
        m_.popup(stereo_, std::move(items), int(stereoChoice()));
    };

    // The rate: one undo step per gesture, the source resampled from the slot as the gesture found it with
    // Resample on; a preset or a typed rate makes one step each.
    rate_.onGestureStart = [this] {
        m_.dragging_ = &rate_;
        rateArmed_ = true;
    };
    rate_.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        rateFrom_.reset();
        refresh();
    };
    rate_.onChange = [this](double v) {
        const bool push = rateArmed_ || m_.dragging_ != &rate_;
        if (std::round(v) == state().play.rateHz) return;
        rateArmed_ = false;
        setRate(v, push);
    };
    for (size_t k = 0; k < presets_.size(); ++k) presets_[k].onClick = [this, k] { setRate(kPresetHz[k], true); };
    // An option of the window, kept in the preferences like Resample of the DMA window.
    resample_.onClick = [this] {
        m_.host_.setPreference("digiResample", resampling() ? "0" : "1");
        refresh();
    };
    bindSlider(root_, rootArmed_,
               [](DigidrumSlotState& s, double v) { s.play.root = uint8_t(std::clamp(int(v), 0, 127)); });
    bindSlider(fine_, fineArmed_, [](DigidrumSlotState& s, double v) { s.play.cents = std::round(v); });
    auto typeInto = [](gemui::Slider& sl) {
        return [&sl](const std::string& t) {
            const auto v = gemui::typedNumber(t);
            if (!v) return false;
            sl.input(*v);
            return true;
        };
    };
    ratev_.onCommit = typeInto(rate_);
    rootv_.onCommit = [this](const std::string& t) {
        const auto n = ymseq::parseAbsNote(t);
        if (!n) return false;
        root_.input(*n);
        return true;
    };
    finev_.onCommit = typeInto(fine_);
    startv_.onCommit = typeInto(start_);
    endv_.onCommit = typeInto(end_);
    // The part played, with or without Loop: Start stays before End (at least one value). End 0 (never set) or
    // past a shorter sample is its end (sampleSpan): a moved Start writes End too.
    bindSlider(start_, startArmed_, [this](DigidrumSlotState& s, double v) {
        const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, uint32_t(nibbles().size()));
        s.play.end = part.end;
        s.play.start = uint32_t(std::clamp(v, 0.0, part.end ? double(part.end - 1) : 0.0));
    });
    bindSlider(end_, endArmed_, [this](DigidrumSlotState& s, double v) {
        const double len = double(nibbles().size());
        const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, uint32_t(len));
        s.play.start = part.start;
        s.play.end = uint32_t(std::clamp(v, std::min(len, double(part.start) + 1), len));
    });
    loop_.onClick = [this] { edit([](DigidrumSlotState& s) { s.play.loop = !s.play.loop; }); };

    // Loading goes through the host (file dialog, audio decoding), asynchronous; MainWindow::applySampleLoad pushes
    // the undo step of the slots it changes. The preview is a command to the engine on the audio thread.
    wave_.onClick = [this] { m_.sampleEd_.show(SampleSlotRef{false, slot()}); };  // the SAMPLE EDITOR
    load_.onClick = [this] { loadSamples(); };
    // The handles of the drawing: one undo step per drag.
    wave_.onHandleStart = [this](int) { handleArmed_ = true; };
    wave_.onHandle = [this](int h, uint32_t v) { dragHandle(h, v); };
    wave_.onHandleEnd = [this] {
        handleArmed_ = false;
        refresh();
    };
    zoomIn_.onClick = [this] {
        const ymengine::SampleSpan part =
            ymengine::sampleSpan(state().play.start, state().play.end, uint32_t(nibbles().size()));
        wave_.zoom(0.5, (part.start + part.end) / 2.0);
    };
    zoomOut_.onClick = [this] { wave_.zoom(2, (wave_.viewStart() + wave_.viewEnd()) / 2.0); };
    zoomAll_.onClick = [this] { wave_.showAll(); };
    zero_.onClick = [this] {
        m_.host_.setPreference("digiSnapZero", snapZero() ? "0" : "1");
        refresh();
    };
    source8_.onClick = [this] {
        m_.host_.setPreference("digiShowSource", showSource() ? "0" : "1");
        refresh();
    };
    auto typed = [](const std::string& t) -> std::optional<uint32_t> {
        const auto v = gemui::typedNumber(t);
        if (!v || *v < 0) return std::nullopt;
        return uint32_t(std::min(*v, 4.0e9));
    };
    loopStartV_.onCommit = [this, typed](const std::string& t) {
        const auto v = typed(t);
        if (v) setLoopStart(*v);
        return v.has_value();
    };
    loopEndV_.onCommit = [this, typed](const std::string& t) {
        const auto v = typed(t);
        if (v) setLoopEnd(*v);
        return v.has_value();
    };
    wholeLoop_.onClick = [this] {
        edit([](DigidrumSlotState& s) { s.play.loopStart = s.play.loopEnd = 0; });
    };
    more_.onClick = [this] { moreMenu(); };
    slotBtn_.onClick = [this] { slotMenu(); };
    listBtn_.onClick = [this] { setListShown(!listShown()); };
    advised_.onClick = [this] { setAdvisedRate(); };
    listView_.onPick = [this](int k) { selectSlot(k); };
    listView_.onSort = [this](const std::string& key) {
        const std::string now = m_.host_.preference("digiListSort", "num");
        m_.host_.setPreference("digiListSort", now == key ? "-" + key : key);
        refresh();
    };
    // With Loop on, Play starts the part in a loop and a click while it loops stops it, as does Loop switched off
    // (the engine stops a looping preview whose Loop goes off); otherwise each click plays the part once.
    play_.onClick = [this] {
        if (looping()) return stopPreview();
        // With 8-bit on, the source.
        m_.host_.seqCommand(Host::SeqCommand::DigiPreview, slot(), 0, showSource() ? 1 : 0);
        previewing_ = slot();
        play_.setOn(looping());
    };
    clear_.onClick = [this] {
        editBytes([](DigidrumSlotState& s, std::vector<int8_t>& src) {
            src.clear();
            s.name.clear();
            s.play.loop = false;
            s.play.loopStart = s.play.loopEnd = 0;
        });
    };
    // The conversion and the tools work on the 8-bit source; editBytes converts it again into the 4-bit values.
    normalize_.onClick = [this] {
        editBytes([](DigidrumSlotState&, std::vector<int8_t>& src) { plugin::digiNormalize(src); });
    };
    // Reverse mirrors Start and End, so that the part played stays the same sound read backwards.
    reverse_.onClick = [this] {
        editBytes([](DigidrumSlotState& s, std::vector<int8_t>& src) {
            const auto n = uint32_t(src.size());
            const ymengine::SampleSpan lp =
                ymengine::loopSpan(ymengine::sampleSpan(s.play.start, s.play.end, n), s.play.loopStart, s.play.loopEnd);
            const bool own = s.play.loopStart || s.play.loopEnd;
            plugin::digiReverse(src);
            ymengine::mirrorSpan(s.play.start, s.play.end, n);
            if (own && lp.size()) {  // the loop of its own mirrored too
                const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, n);
                s.play.loopStart = n - lp.end == part.start ? 0 : n - lp.end;
                s.play.loopEnd = n - lp.start == part.end ? 0 : n - lp.start;
            }
        });
    };
    fade_.onClick = [this] {
        editBytes([](DigidrumSlotState&, std::vector<int8_t>& src) { plugin::digiFadeOut(src); });
    };
    sign_.onClick = [this] {
        editBytes([](DigidrumSlotState&, std::vector<int8_t>& src) { plugin::dmaSign(src); });
    };
    gainDown_.onClick = [this] { gain(-kGainDb); };
    gainUp_.onClick = [this] { gain(kGainDb); };
}

// Gain steps in a row: the run's total from the source before its first step, so that a step down gives back
// the peaks a step up clipped.
void DigidrumWindow::gain(double db) {
    const DigidrumSlotState& s0 = state();
    const std::vector<int8_t> now = s0.source.empty() ? plugin::digidrumSourceOf(nibbles(), s0.convert) : s0.source.vec();
    const std::vector<int8_t> from = gainRun_.step(slot(), now, db);
    const double total = gainRun_.total();
    editBytes([&](DigidrumSlotState&, std::vector<int8_t>& src) {
        src = from;
        plugin::dmaGain(src, total);
    });
    gainRun_.gave(state().source.vec());
}

// While a slider is held, MainWindow::dragging_ points to it so that refresh() does not move it under the pointer;
// its release reads the state back.
void DigidrumWindow::bindSlider(gemui::Slider& s, bool& armed,
                                std::function<void(DigidrumSlotState&, double)> set) {
    s.onGestureStart = [this, &s, &armed] {
        m_.dragging_ = &s;
        armed = true;
    };
    s.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        refresh();
    };
    s.onChange = [this, &s, &armed, set = std::move(set)](double v) {
        // One undo step at the first change of a gesture; a value coming from elsewhere (without a gesture) makes one
        // too.
        const bool push = armed || m_.dragging_ != &s;
        DigidrumSlotState next = state();
        set(next, v);
        if (next == state()) return;
        armed = false;
        edit([&next](DigidrumSlotState& st) { st = next; }, push);
    };
}

// ------------------------------------------------------------------------------------------- state

int DigidrumWindow::count() const noexcept { return plugin::slotCount(m_.extras_, plugin::SlotKind::Digidrums); }

// The chosen slot is editor state (EditorSession::digiSlot), kept while the window is closed.
int DigidrumWindow::slot() const noexcept { return std::clamp(m_.host_.session().digiSlot, 0, count() - 1); }

void DigidrumWindow::selectSlot(int k) {
    m_.host_.session().digiSlot = std::clamp(k, 0, count() - 1);
    refresh();
}

plugin::DigiStereo DigidrumWindow::stereoChoice() const {
    return plugin::digiStereoOf(m_.host_.preference(plugin::kDigiStereoPref, "mix"));
}

bool DigidrumWindow::looping() const noexcept { return previewing_ == slot() && state().play.loop; }

void DigidrumWindow::stopPreview() {
    if (previewing_ < 0) return;
    m_.host_.seqCommand(Host::SeqCommand::DigiPreview, previewing_, 1);
    previewing_ = -1;
    play_.setOn(false);
}

// Play stays lit while the engine reports a looping preview of the chosen slot.
void DigidrumWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    if (t.digiPreview == previewing_) return;
    previewing_ = t.digiPreview;
    if (isOpen()) play_.setOn(looping());
}

const DigidrumSlotState& DigidrumWindow::state() const noexcept { return m_.extras_.digiSlots[size_t(slot())]; }
const plugin::SharedSamples<uint8_t>& DigidrumWindow::nibbles() const noexcept {
    return m_.extras_.digidrums[size_t(slot())];
}

// The step records the slot as it is now, before the change (undoEntryLike reads the current state); with `bytes`,
// its source and 4-bit values too, otherwise its settings only.
void DigidrumWindow::pushUndo(bool bytes) {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Digi;
    e.index = slot();
    e.digiBytes = bytes;
    m_.host_.session().undo.push(m_.undoEntryLike(e));
}

void DigidrumWindow::edit(const std::function<void(DigidrumSlotState&)>& fn, bool push) {
    // Nothing changes (button already chosen): no undo step.
    DigidrumSlotState s = state();
    fn(s);
    normalizeLoop(s.play, uint32_t(nibbles().size()));  // the loop kept inside the part
    if (s == state()) return;
    if (push) pushUndo(false);
    // The host publishes the new state to the audio thread; pullExtras copies it back and refreshes every window.
    const size_t k = size_t(slot());
    m_.host_.editExtras([&s, k](plugin::NonParamState& st) { st.digiSlots[k] = std::move(s); });
    m_.pullExtras();
}

void DigidrumWindow::editBytes(const std::function<void(DigidrumSlotState&, std::vector<int8_t>&)>& fn) {
    // Slot without a source (older state): source inferred from the values; kept as soon as it is used.
    const DigidrumSlotState s0 = state();
    const std::vector<int8_t> src0 = s0.source.empty() ? plugin::digidrumSourceOf(nibbles(), s0.convert) : s0.source.vec();
    DigidrumSlotState s = s0;
    std::vector<int8_t> src = src0;
    fn(s, src);
    std::vector<uint8_t> n = plugin::digidrumNibbles(src, s.convert);
    // Start and End within the new length: End at most the length, Start before End; an empty slot has no loop.
    const auto len = uint32_t(n.size());
    s.play.end = std::min(s.play.end, len);
    // End 0 is the whole sample: Start before its last byte (as R26 and the DMA window, 58).
    const uint32_t last = s.play.end ? s.play.end : len;
    s.play.start = std::min(s.play.start, last ? last - 1 : 0);
    normalizeLoop(s.play, len);
    if (len == 0) {
        s.play.loop = false;
        s.play.start = s.play.end = 0;
        s.play.loopStart = s.play.loopEnd = 0;
    }
    if (s == s0 && src == src0 && nibbles() == n) return;
    s.source = std::move(src);
    pushUndo(true);
    const size_t k = size_t(slot());
    m_.host_.editExtras([&](plugin::NonParamState& st) {
        st.digiSlots[k] = std::move(s);
        st.digidrums[k] = std::move(n);
    });
    m_.pullExtras();
}

// The name goes to the slot the field was showing when the typing began (nameSlot_), even if the choice moved since.
void DigidrumWindow::commitName() {
    const int k = nameSlot_;
    const std::string name = plugin::cleanDigidrumName(name_.text());
    if (k < 0 || k >= ymengine::kDigidrumSlotsMax || name == m_.extras_.digiSlots[size_t(k)].name) {
        refresh();  // the name as it is again (spaces trimmed, nothing typed)
        return;
    }
    UndoEntry e;
    e.kind = UndoEntry::Kind::Digi;
    e.index = k;
    m_.host_.session().undo.push(m_.undoEntryLike(e));
    m_.host_.editExtras([k, &name](plugin::NonParamState& st) { st.digiSlots[size_t(k)].name = name; });
    m_.pullExtras();
}

bool DigidrumWindow::resampling() const { return m_.host_.prefOn("digiResample", false); }

// Without Resample (or for an empty slot) only the rate setting changes, so the sample plays higher or lower; with it,
// the source is resampled to keep the pitch and the 4-bit values are converted again.
void DigidrumWindow::setRate(double hz, bool push) {
    hz = std::clamp(std::round(hz), ymengine::kDigidrumRateMin, ymengine::kDigidrumRateMax);
    if (!resampling() || nibbles().empty()) {
        rateFrom_.reset();
        return edit([hz](DigidrumSlotState& s) { s.play.rateHz = hz; }, push);
    }
    // The slot before the change, its source inferred from the values for a slot from an older version: each change of the
    // gesture resamples from it, so that the moves do not add up their losses.
    if (push || !rateFrom_) {
        rateFrom_ = state();
        if (rateFrom_->source.empty()) rateFrom_->source = plugin::digidrumSourceOf(nibbles(), rateFrom_->convert);
    }
    const DigidrumSlotState& from = *rateFrom_;
    if (hz == state().play.rateHz) return;
    DigidrumSlotState s = state();
    std::vector<int8_t> src = plugin::dmaResample(from.source.vec(), false, from.play.rateHz, hz);
    std::vector<uint8_t> n = plugin::digidrumNibbles(src, s.convert);
    // Start and End on the same moments of the sample (End 0 stays at the end), within the new length.
    const double ratio = hz / from.play.rateHz;
    const auto len = uint32_t(n.size());
    auto scale = [ratio](uint32_t v) { return uint32_t(std::lround(double(v) * ratio)); };
    s.play.rateHz = hz;
    s.play.end = std::min(scale(from.play.end), len);
    // End 0 is the whole sample: Start stays below its last frame (review 22/11/2026, R26).
    const uint32_t last = s.play.end ? s.play.end : len;
    s.play.start = std::min(scale(from.play.start), last ? last - 1 : 0);
    s.play.loopStart = scale(from.play.loopStart);
    s.play.loopEnd = scale(from.play.loopEnd);
    normalizeLoop(s.play, len);
    s.source = std::move(src);
    if (push) pushUndo(true);
    const size_t k = size_t(slot());
    m_.host_.editExtras([&](plugin::NonParamState& st) {
        st.digiSlots[k] = std::move(s);
        st.digidrums[k] = std::move(n);
    });
    m_.pullExtras();
}

// ------------------------------------------------------------------------------------------- banks

// The library is a file shared by every project and every instance (Host::digidrumLibrary), so each bank action
// reads it again first. An empty text is an empty library; a text that does not parse marks it unreadable.
void DigidrumWindow::loadLibrary() {
    const std::string text = m_.host_.digidrumLibrary();
    unreadable_ = false;
    banks_.clear();
    if (text.empty()) return;
    if (auto lib = plugin::parseDigidrumBanks(text)) banks_ = std::move(*lib);
    else unreadable_ = true;
}

// Writes the library through the host; refused (with an alert) when the existing file could not be parsed.
void DigidrumWindow::storeLibrary() {
    if (unreadable_) {
        // The existing file could not be read: it is not overwritten (like the Patches library).
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"The Digidrum bank file could not be read."}, {"It was left unchanged."}};
        gemui::Alert::open(m_.desk_, std::move(spec));
        loadLibrary();
        return;
    }
    m_.host_.setDigidrumLibrary(plugin::dumpDigidrumBanks(banks_));
}

const std::vector<plugin::DigidrumBank>& DigidrumWindow::banks() {
    loadLibrary();
    return banks_;
}

// The current slots captured under a cleaned name, replacing a bank of the same name.
void DigidrumWindow::saveBank(const std::string& name) {
    const std::string clean = plugin::cleanDigidrumName(name);
    if (clean.empty()) return;
    loadLibrary();
    if (!unreadable_) {
        plugin::DigidrumBank b = plugin::captureBank(clean, m_.extras_);
        const auto it = std::find_if(banks_.begin(), banks_.end(),
                                     [&clean](const plugin::DigidrumBank& x) { return x.name == clean; });
        if (it != banks_.end()) *it = std::move(b);
        else banks_.push_back(std::move(b));
    }
    storeLibrary();
}

void DigidrumWindow::loadBank(const std::string& name) {
    // The slots replaced, as one undo step (before, none, like loading a sample); after an alert when
    // samples would then go past the memory of the Atari.
    loadLibrary();
    const auto it = std::find_if(banks_.begin(), banks_.end(),
                                 [&name](const plugin::DigidrumBank& x) { return x.name == name; });
    if (it == banks_.end()) return;
    auto apply = [bank = *it](plugin::NonParamState& s) {
        plugin::applyBank(bank, s);
        plugin::sanitize(s);
    };
    editAll(apply);  // one undo step
}

void DigidrumWindow::deleteBank(const std::string& name) {
    loadLibrary();
    const auto it = std::find_if(banks_.begin(), banks_.end(),
                                 [&name](const plugin::DigidrumBank& x) { return x.name == name; });
    if (unreadable_ || it == banks_.end()) return;
    banks_.erase(it);
    storeLibrary();
}

void DigidrumWindow::confirm(const std::string& line, const std::string& button, std::function<void()> ok) {
    confirmAction(m_.desk_, line, button, std::move(ok));
}

void DigidrumWindow::banksMenu() {
    loadLibrary();
    std::vector<std::string> names;
    for (const auto& b : banks_) names.push_back(b.name);
    m_.popup(banksBtn_,
             bankMenu(
                 m_.desk_, names, unreadable_, "slots", [this](const std::string& nm) { saveBank(nm); },
                 [this](const std::string& nm) { loadBank(nm); }, [this](const std::string& nm) { deleteBank(nm); }),
             gemui::kNoMarks);
}

// -------------------------------------------------------------------------------------------

bool DigidrumWindow::snapZero() const { return m_.host_.preference("digiSnapZero", "1") == "1"; }
bool DigidrumWindow::showSource() const { return m_.host_.prefOn("digiShowSource", false); }
bool DigidrumWindow::listShown() const { return m_.host_.prefOn("digiList", false); }

void DigidrumWindow::setListShown(bool on) {
    m_.host_.setPreference("digiList", on ? "1" : "0");
    refresh();
}

// A handle of the drawing moved to value v: snapped to a zero crossing with Zero, then Start / End kept apart by at
// least one value, or the loop's ends through setLoopStart / setLoopEnd.
void DigidrumWindow::dragHandle(int handle, uint32_t v) {
    const plugin::SharedSamples<uint8_t>& n = nibbles();
    const auto len = uint32_t(n.size());
    if (len == 0) return;
    // The nearest zero crossing within about 6 px of the drawing (Zero on); the sample's two edges are kept as they are
    // (review 22/11/2026, R56).
    if (snapZero() && v > 0 && v < len) {
        const DigidrumSlotState& s0 = state();
        const std::vector<int8_t> src =
            s0.source.size() == n.size() ? s0.source.vec() : plugin::digidrumSourceOf(n, s0.convert);
        const uint32_t radius = std::max<uint32_t>(2, (wave_.viewEnd() - wave_.viewStart()) * 6 / DigiWave::kW);
        v = plugin::digiZeroCrossing(src, std::min(v, len - 1), radius);
    }
    const bool push = handleArmed_;
    handleArmed_ = false;
    if (handle == DigiWave::kLoopStart) return setLoopStart(v, push);
    if (handle == DigiWave::kLoopEnd) return setLoopEnd(v, push);
    edit(
        [handle, v, len](DigidrumSlotState& s) {
            const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, len);
            s.play.start = part.start;
            s.play.end = part.end;
            if (handle == DigiWave::kStart) s.play.start = std::min(v, part.end - 1);
            else s.play.end = std::clamp(v, part.start + 1, len);
        },
        push);
}

// Kept between the part's Start and the loop's end; stored as 0 when it falls on the part's Start.
void DigidrumWindow::setLoopStart(uint32_t v, bool push) {
    const auto len = uint32_t(nibbles().size());
    if (len == 0) return;
    edit(
        [v, len](DigidrumSlotState& s) {
            const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, len);
            const ymengine::SampleSpan lp = ymengine::loopSpan(part, s.play.loopStart, s.play.loopEnd);
            const uint32_t x = std::clamp(v, part.start, lp.end - 1);
            s.play.loopStart = x == part.start ? 0 : x;
        },
        push);
}

// Kept between the loop's start and the part's End; stored as 0 when it falls on the part's End.
void DigidrumWindow::setLoopEnd(uint32_t v, bool push) {
    const auto len = uint32_t(nibbles().size());
    if (len == 0) return;
    edit(
        [v, len](DigidrumSlotState& s) {
            const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, len);
            const ymengine::SampleSpan lp = ymengine::loopSpan(part, s.play.loopStart, s.play.loopEnd);
            const uint32_t x = std::clamp(v, lp.start + 1, part.end);
            s.play.loopEnd = x == part.end ? 0 : x;
        },
        push);
}

// The More tools, on the 8-bit source (the plugincore digi* functions), then converted again by editBytes.
void DigidrumWindow::tool(std::string_view name, double hz) {
    if (nibbles().empty()) return;
    const double rate = state().play.rateHz;
    const std::string n(name);
    editBytes([n, hz, rate](DigidrumSlotState& s, std::vector<int8_t>& src) {
        if (n == "fadein") plugin::digiFadeIn(src);
        else if (n == "lowpass") plugin::digiLowPass(src, rate, hz);
        else if (n == "highpass") plugin::digiHighPass(src, rate, hz);
        else if (n == "compress") plugin::digiCompress(src, rate);
        else if (n == "dither") plugin::digiDither(src);
        else if (n == "trim") {
            const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, uint32_t(src.size()));
            cropSlot(s, src, part.start, part.end);
        } else if (n == "silence") {
            const ymengine::SampleSpan sound = plugin::digiSoundSpan(src);
            if (sound.size()) cropSlot(s, src, sound.start, sound.end);
        }
    });
}

double DigidrumWindow::advisedRate() const {
    const DigidrumSlotState& s = state();
    const plugin::SharedSamples<uint8_t>& n = nibbles();
    if (n.empty()) return s.play.rateHz;
    const std::vector<int8_t> src = s.source.size() == n.size() ? s.source.vec() : plugin::digidrumSourceOf(n, s.convert);
    return plugin::digiAdvisedRate(src, s.play.rateHz, s.convert);
}

// Resampled whatever Resample says: the advice is about the bytes the sample takes.
void DigidrumWindow::setAdvisedRate() {
    if (nibbles().empty()) return;
    const double hz = advisedRate();
    if (hz == state().play.rateHz) return;
    const std::string before = m_.host_.preference("digiResample", "0");
    m_.host_.setPreference("digiResample", "1");
    setRate(hz, true);
    rateFrom_.reset();
    m_.host_.setPreference("digiResample", before);
    refresh();
}

void DigidrumWindow::editAll(const std::function<void(plugin::NonParamState&)>& fn, std::function<void()> then) {
    // More memory taken asks first; the undo step keeps every slot as it is when the change is made.
    m_.confirmMemory(fn, [this, fn, then = std::move(then)] {
        UndoEntry e;
        e.kind = UndoEntry::Kind::Digi;
        e.index = -1;
        m_.host_.session().undo.push(m_.undoEntryLike(e));
        m_.host_.editExtras(fn);
        m_.pullExtras();
        if (then) then();
    });
}

// The clipboard holds the source too (inferred from the 4-bit values for a slot of an early version).
void DigidrumWindow::copySlot() {
    if (nibbles().empty()) return;
    DigidrumSlotState s = state();
    if (s.source.size() != nibbles().size()) s.source = plugin::digidrumSourceOf(nibbles(), s.convert);
    clip_.emplace(std::move(s), nibbles());
    refresh();
}

// Into the chosen slot, after the memory check; one undo step of that slot with its bytes.
void DigidrumWindow::pasteSlot() {
    if (!clip_) return;
    const int k = slot();
    const auto c = *clip_;
    m_.confirmMemory(
        [k, c](plugin::NonParamState& s) {
            s.digiSlots[size_t(k)] = c.first;
            s.digidrums[size_t(k)] = c.second;
        },
        [this, k, c] {
            UndoEntry e;
            e.kind = UndoEntry::Kind::Digi;
            e.index = k;
            e.digiBytes = true;
            m_.host_.session().undo.push(m_.undoEntryLike(e));
            m_.host_.editExtras([k, &c](plugin::NonParamState& s) {
                s.digiSlots[size_t(k)] = c.first;
                s.digidrums[size_t(k)] = c.second;
            });
            m_.pullExtras();
        });
}

// Into the first empty slot after the chosen one, which becomes the chosen slot.
void DigidrumWindow::duplicateSlot() {
    const int k = slot();
    if (nibbles().empty()) return;
    int to = -1;
    for (int j = k + 1; j < count() && to < 0; ++j)
        if (m_.extras_.digidrums[size_t(j)].empty()) to = j;
    if (to < 0) return m_.showMessage("No empty slot after this one.", gemui::AlertIcon::Note);
    editAll([k, to](plugin::NonParamState& s) {
        s.digiSlots[size_t(to)] = s.digiSlots[size_t(k)];
        s.digidrums[size_t(to)] = s.digidrums[size_t(k)];
    }, [this, to] { selectSlot(to); });  // the copy is selected only once it exists
}

// A permutation that swaps a and b; permuteSlots makes the pads follow.
void DigidrumWindow::swapSlots(int a, int b) {
    const int n = count();
    if (a == b || a < 0 || b < 0 || a >= n || b >= n) return;
    std::vector<int> order(static_cast<size_t>(ymengine::kDigidrumSlotsMax));
    for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    std::swap(order[size_t(a)], order[size_t(b)]);
    editAll([order](plugin::NonParamState& s) { permuteSlots(s, order); });
}

int DigidrumWindow::usage(int k) const {
    if (k < 0 || k >= ymengine::kDigidrumSlotsMax) return 0;
    return usages(m_.values_, m_.extras_)[size_t(k)];
}

// After a confirmation, empties every slot with a sample that no track or used instrument plays.
void DigidrumWindow::deleteUnused() {
    const std::vector<int> use = usages(m_.values_, m_.extras_);
    std::vector<int> unused;
    for (int k = 0; k < count(); ++k)
        if (!m_.extras_.digidrums[size_t(k)].empty() && use[size_t(k)] == 0) unused.push_back(k);
    if (unused.empty()) return m_.showMessage("Every slot with a sample is played.", gemui::AlertIcon::Note);
    confirm("Empty the " + std::to_string(unused.size()) + " slots that no track or instrument plays?", "Delete",
            [this, unused] {
                editAll([unused](plugin::NonParamState& s) {
                    for (int k : unused) {
                        s.digiSlots[size_t(k)] = DigidrumSlotState{};
                        s.digidrums[size_t(k)] = plugin::SharedSamples<uint8_t>{};
                    }
                });
            });
}

// The used slots first in their order, the empty ones after; the chosen slot follows its sample.
void DigidrumWindow::compact() {
    std::vector<int> order;
    for (int k = 0; k < ymengine::kDigidrumSlotsMax; ++k)
        if (!m_.extras_.digidrums[size_t(k)].empty()) order.push_back(k);
    for (int k = 0; k < ymengine::kDigidrumSlotsMax; ++k)
        if (m_.extras_.digidrums[size_t(k)].empty()) order.push_back(k);
    bool moves = false;
    for (size_t i = 0; i < order.size(); ++i) moves = moves || order[i] != int(i);
    if (!moves) return;
    const int was = slot();
    int now = was;
    for (size_t i = 0; i < order.size(); ++i)
        if (order[i] == was) now = int(i);
    editAll([order](plugin::NonParamState& s) { permuteSlots(s, order); });
    selectSlot(now);
}

// Every rate lowered by the same ratio, the sources resampled, until the samples fit what the memory of the Atari
// leaves them; never below the lowest rate.
void DigidrumWindow::fitMemory() {
    const plugin::SteMemory mem = m_.memory();
    if (!mem.over()) return m_.showMessage("The samples already fit in the memory of the Atari.", gemui::AlertIcon::Note);
    uint64_t digi = 0;
    for (int k = 0; k < ymengine::kDigidrumSlotsMax; ++k) digi += plugin::digidrumBytes(m_.extras_, k);
    const uint64_t others = mem.total - digi;
    if (digi == 0 || others >= mem.budget)
        return m_.showMessage("The Digidrums alone cannot make the samples fit.", gemui::AlertIcon::Note);
    const auto baseHeap = std::make_unique<const plugin::NonParamState>(m_.extras_);  // on the heap: about 251 KB each (review 22/11/2026, R17)
    const plugin::NonParamState& base = *baseHeap;
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    const bool ste = m_.ste();
    const auto nextHeap = std::make_unique<plugin::NonParamState>(base);
    plugin::NonParamState& next = *nextHeap;
    // First try every rate scaled by the share of the memory left (with 0.5 % of margin), then 3 % lower each round,
    // up to 12 rounds; the rounding of the lengths and the lowest rate can keep a round from fitting.
    double f = double(mem.budget - others) / double(digi) * 0.995;
    for (int round = 0; round < 12; ++round, f *= 0.97) {
        next = base;
        for (int k = 0; k < ymengine::kDigidrumSlotsMax; ++k) {
            const plugin::SharedSamples<uint8_t>& n = base.digidrums[size_t(k)];
            if (n.empty()) continue;
            DigidrumSlotState s = base.digiSlots[size_t(k)];
            const double from = s.play.rateHz,
                         to = std::max(ymengine::kDigidrumRateMin, std::floor(from * f));
            if (to >= from) continue;
            const std::vector<int8_t> src0 = s.source.size() == n.size() ? s.source.vec() : plugin::digidrumSourceOf(n, s.convert);
            std::vector<int8_t> src = plugin::dmaResample(src0, false, from, to);
            std::vector<uint8_t> values = plugin::digidrumNibbles(src, s.convert);
            const double ratio = to / from;
            const auto len = uint32_t(values.size());
            auto scale = [ratio](uint32_t v) { return uint32_t(std::lround(double(v) * ratio)); };
            s.play.rateHz = to;
            s.play.end = std::min(scale(s.play.end), len);
            const uint32_t last = s.play.end ? s.play.end : len;  // End 0: the whole sample (review 22/11/2026, R26)
            s.play.start = std::min(scale(s.play.start), last ? last - 1 : 0);
            s.play.loopStart = scale(s.play.loopStart);
            s.play.loopEnd = scale(s.play.loopEnd);
            normalizeLoop(s.play, len);
            s.source = std::move(src);
            next.digiSlots[size_t(k)] = std::move(s);
            next.digidrums[size_t(k)] = std::move(values);
        }
        if (!plugin::steMemory(next, mode, ste).over()) break;
    }
    editAll([slots = next.digiSlots, drums = next.digidrums](plugin::NonParamState& s) {
        s.digiSlots = slots;
        s.digidrums = drums;
    });
}

// The 8-bit source, or the 4-bit values turned back into the levels the chip plays (`render`), at the slot's rate.
void DigidrumWindow::exportWav(bool render) {
    const plugin::SharedSamples<uint8_t>& n = nibbles();
    if (n.empty()) return;
    const DigidrumSlotState& s = state();
    std::vector<int8_t> bytes = render ? plugin::digidrumSourceOfLevels(n)
                                       : (s.source.size() == n.size() ? s.source.vec() : plugin::digidrumSourceOf(n, s.convert));
    const std::string wav = plugin::digiWav(bytes, s.play.rateHz);
    Host::FileDialog d;
    d.title = render ? "Export the 4-bit render as WAV" : "Export the 8-bit source as WAV";
    d.patterns = "*.wav";
    d.name = (s.name.empty() ? "slot " + std::to_string(slot() + 1) : s.name) + (render ? " 4-bit" : "") + ".wav";
    m_.host_.chooseFileToSave(d, [this, wav](const std::string& path) {
        if (path.empty()) return;
        if (!m_.host_.writeFile(path, wav)) m_.showMessage("The file could not be written.");
    });
}

// One file: the usual load into the chosen slot (it asks before replacing a sample); several: the slots from the
// chosen one, after one confirmation if some of them hold a sample.
void DigidrumWindow::loadSamples() {
    const int from = slot();
    Host::FileDialog d;
    d.title = "Load a sample into slot " + std::to_string(from + 1);
    d.patterns = m_.host_.audioFilePatterns();
    m_.host_.choosePaths(d, false, [this, from](const std::vector<std::string>& paths) {
        if (paths.empty()) return;
        if (paths.size() == 1) return m_.loadSampleFile(false, from, paths.front());
        // Several files: the slots that follow, as many as the project has.
        const int n = std::min(int(paths.size()), count() - from);
        int full = 0;
        for (int i = 0; i < n; ++i) full += m_.extras_.digidrums[size_t(from + i)].empty() ? 0 : 1;
        auto load = [this, from, n, paths] {
            for (int i = 0; i < n; ++i) m_.host_.loadDigidrum(from + i, paths[size_t(i)]);
        };
        if (full == 0) return load();
        confirm("Slots " + std::to_string(from + 1) + " to " + std::to_string(from + n) + ": " + std::to_string(full) +
                    " hold a sample. Replace them?",
                "Replace", load);
    });
}

// Fade in, Low-pass and High-pass (fixed cutoffs; a low-pass at or above half the rate greyed), Compress, Dither,
// Trim, Cut silence.
void DigidrumWindow::moreMenu() {
    std::vector<MenuItem> items;
    auto item = [this](const std::string& label, std::string_view name, double hz = 0) {
        MenuItem m;
        m.label = label;
        m.pick = [this, n = std::string(name), hz] { tool(n, hz); };
        return m;
    };
    items.push_back(item("Fade in", "fadein"));
    MenuItem lp, hp;
    lp.label = "Low-pass";
    hp.label = "High-pass";
    const double nyquist = state().play.rateHz / 2;
    for (int hz : kLowPassHz) {
        MenuItem m = item(std::to_string(hz) + " Hz", "lowpass", hz);
        m.disabled = hz >= nyquist;
        if (m.disabled) m.why = "Above half the rate";
        lp.sub.push_back(std::move(m));
    }
    for (int hz : kHighPassHz) hp.sub.push_back(item(std::to_string(hz) + " Hz", "highpass", hz));
    items.push_back(std::move(lp));
    items.push_back(std::move(hp));
    items.push_back(item("Compress", "compress"));
    items.push_back(item("Dither 4-bit", "dither"));
    items.push_back(MenuItem::separatorItem());
    items.push_back(item("Trim to Start-End", "trim"));
    items.push_back(item("Cut silence", "silence"));
    m_.popup(more_, std::move(items), gemui::kNoMarks);
}

// Copy, Paste, Duplicate, Move before / after, Delete unused, Compact, Fit memory and the two WAV exports.
void DigidrumWindow::slotMenu() {
    const bool has = !nibbles().empty();
    const int k = slot();
    std::vector<MenuItem> items;
    auto item = [](const std::string& label, std::function<void()> pick, bool off = false, std::string why = {}) {
        MenuItem m;
        m.label = label;
        m.pick = std::move(pick);
        m.disabled = off;
        if (off) m.why = std::move(why);
        return m;
    };
    items.push_back(item("Copy", [this] { copySlot(); }, !has, "This slot is empty"));
    items.push_back(item("Paste", [this] { pasteSlot(); }, !clip_, "Nothing copied yet"));
    items.push_back(item("Duplicate", [this] { duplicateSlot(); }, !has, "This slot is empty"));
    items.push_back(item("Move before", [this, k] {
        swapSlots(k, k - 1);
        selectSlot(k - 1);
    }, k == 0, "The first slot"));
    items.push_back(item("Move after", [this, k] {
        swapSlots(k, k + 1);
        selectSlot(k + 1);
    }, k + 1 >= count(), "The last slot"));
    items.push_back(MenuItem::separatorItem());
    items.push_back(item("Delete unused...", [this] { deleteUnused(); }));
    items.push_back(item("Compact", [this] { compact(); }));
    items.push_back(item("Fit memory", [this] { fitMemory(); }, !m_.memory().over(),
                         "The samples fit in the memory of the Atari"));
    items.push_back(MenuItem::separatorItem());
    items.push_back(item("Export WAV, 8-bit source...", [this] { exportWav(false); }, !has, "This slot is empty"));
    items.push_back(item("Export WAV, 4-bit render...", [this] { exportWav(true); }, !has, "This slot is empty"));
    m_.popup(slotBtn_, std::move(items), gemui::kNoMarks);
}

std::vector<DigiList::Row> DigidrumWindow::listRows() const {
    const std::vector<int> use = usages(m_.values_, m_.extras_);
    const plugin::SteMemory mem = m_.memory();
    std::vector<DigiList::Row> rows;
    for (int k = 0; k < count(); ++k) {
        DigiList::Row r;
        r.slot = k;
        r.name = m_.extras_.digiSlots[size_t(k)].name;
        r.values = uint32_t(m_.extras_.digidrums[size_t(k)].size());
        r.rate = m_.extras_.digiSlots[size_t(k)].play.rateHz;
        r.bytes = plugin::digidrumBytes(m_.extras_, k);
        r.used = use[size_t(k)];
        r.muted = mem.digiMuted[size_t(k)];
        rows.push_back(std::move(r));
    }
    std::string sort = m_.host_.preference("digiListSort", "num");
    const bool down = !sort.empty() && sort[0] == '-';
    const std::string key = down ? sort.substr(1) : sort;
    // Empty slots after the others whatever the sort, by number; ties by number.
    auto less = [&key](const DigiList::Row& a, const DigiList::Row& b) {
        if (key == "name") return a.name < b.name;
        if (key == "len") return a.values / std::max(a.rate, 1.0) < b.values / std::max(b.rate, 1.0);
        if (key == "rate") return a.rate < b.rate;
        if (key == "bytes") return a.bytes < b.bytes;
        if (key == "used") return a.used < b.used;
        return a.slot < b.slot;
    };
    std::stable_sort(rows.begin(), rows.end(), [&](const DigiList::Row& a, const DigiList::Row& b) {
        if ((a.values == 0) != (b.values == 0)) return a.values != 0;
        if (a.values == 0) return a.slot < b.slot;
        return down ? less(b, a) : less(a, b);
    });
    return rows;
}

// ------------------------------------------------------------------------------------------- display

void DigidrumWindow::show() {
    open();
    refresh();
    m_.syncWindowButtons();
}

// The held slider (MainWindow::dragging_) and a field being typed into keep what the user is doing; everything else
// shows the state.
void DigidrumWindow::refresh() {
    if (!isOpen()) return;
    const int k = slot();
    const DigidrumSlotState& s = state();
    const plugin::SharedSamples<uint8_t>& n = nibbles();
    const bool latin = m_.host_.prefOn("noteNames", false);
    const auto names = latin ? ymseq::NoteNames::Latin : ymseq::NoteNames::English;
    stereo_.setText(kStereoNames[size_t(stereoChoice())]);

    // The page of the chosen slot: its eight slots, one past the memory of the Atari crossed out (silent).
    const plugin::SteMemory mem = m_.memory();
    const std::vector<int> use = usages(m_.values_, m_.extras_);  // 
    const int slots = count(), page = k / 8, last = (slots - 1) / 8;  // the slots of the project
    for (int j = 0; j < 8; ++j) {
        const int i = page * 8 + j;
        Button& b = slots_[size_t(j)];
        b.setVisible(i < slots);
        if (i >= slots) continue;
        b.setText(std::to_string(i + 1));
        b.setOn(i == k);
        b.setCrossed(mem.digiMuted[size_t(i)]);
        const DigidrumSlotState& o = m_.extras_.digiSlots[size_t(i)];
        const size_t len = m_.extras_.digidrums[size_t(i)].size();
        b.setMarked(len > 0);  // a sample in the slot
        std::string tip = "Slot " + std::to_string(i + 1);
        if (!o.name.empty()) tip += " \"" + o.name + "\"";
        tip += len ? ": " + std::to_string(len) + " values" : std::string(": empty");
        if (len) tip += ", played by " + std::to_string(use[size_t(i)]);  // tracks and instruments
        if (mem.digiMuted[size_t(i)]) tip += ", silent: past the memory of the Atari";
        b.setTip(tip);
    }
    prev_.setEnabled(page > 0);
    next_.setEnabled(page < last);
    // The memory in the 3-channel modes only (Indus, 30/10/2026 02:47): none limits the others.
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labMemory_, &gauge_, &memText_})
        w->setVisible(mem.limited);
    gauge_.set(mem.used, mem.total, mem.budget, mem.limited);
    {  // each slot's bytes
        std::vector<uint64_t> bytes;
        std::vector<std::string> tips;
        int chosen = -1;
        for (int i = 0; i < ymengine::kDigidrumSlotsMax; ++i) {
            const uint64_t b = plugin::digidrumBytes(m_.extras_, i);
            if (!b) continue;
            if (i == k) chosen = int(bytes.size());
            bytes.push_back(b);
            const std::string& nm = m_.extras_.digiSlots[size_t(i)].name;
            tips.push_back("Slot " + std::to_string(i + 1) + (nm.empty() ? "" : " \"" + nm + "\"") + ": " +
                            std::to_string(b) + " bytes");
        }
        gauge_.setSegments(std::move(bytes), std::move(tips), chosen);
    }
    memText_.setText(m_.memoryText());
    memText_.setColor(mem.over() ? colors::kClip : colors::kBlack);
    // The name, unless it is being typed.
    if (m_.desk_.keyFocus() != &name_) {
        name_.setText(s.name);
        nameSlot_ = k;
    }
    const ymengine::SampleSpan part = ymengine::sampleSpan(s.play.start, s.play.end, uint32_t(n.size()));
    wave_.setSample(k, n, s.play.rateHz, s.play.loop, part.start, part.end, s.name);
    const ymengine::SampleSpan lp = ymengine::loopSpan(part, s.play.loopStart, s.play.loopEnd);  // 
    wave_.setLoopPart(lp.start, lp.end);
    wave_.setSource(s.source.span(), showSource());

    if (m_.dragging_ != &rate_) rate_.setValue(s.play.rateHz);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.0f Hz", s.play.rateHz);
    if (!ratev_.editing()) ratev_.setText(buf);
    for (size_t i = 0; i < presets_.size(); ++i) presets_[i].setOn(s.play.rateHz == kPresetHz[i]);
    resample_.setOn(resampling());
    if (m_.dragging_ != &root_) root_.setValue(s.play.root);
    if (!rootv_.editing()) rootv_.setText(ymseq::absNoteName(s.play.root, names));
    if (m_.dragging_ != &fine_) fine_.setValue(s.play.cents);
    if (!finev_.editing()) finev_.setText(signedText(int(std::lround(s.play.cents))) + " ct");

    // Start runs over the values (0 to length - 1), End over the positions after them (1 to length); the ranges keep
    // at least one step for an empty slot. They set the part played with or without Loop (Indus, 26/10/2026).
    const bool has = !n.empty();
    const double len = double(n.size());
    start_.setRange(0, std::max(1.0, len - 1), 1);
    end_.setRange(std::min(1.0, len), std::max(1.0, len), 1);
    if (m_.dragging_ != &start_) start_.setValue(part.start);
    if (m_.dragging_ != &end_) end_.setValue(part.end);
    if (!startv_.editing()) startv_.setText(std::to_string(part.start));
    if (!endv_.editing()) endv_.setText(std::to_string(part.end));
    loop_.setOn(s.play.loop);
    play_.setOn(looping());
    // the loop of its own, the view, the menus, the list.
    if (!loopStartV_.editing()) loopStartV_.setText(std::to_string(lp.start));
    if (!loopEndV_.editing()) loopEndV_.setText(std::to_string(lp.end));
    for (gemui::ValueField* f : {&loopStartV_, &loopEndV_}) f->setDim(!has || !s.play.loop);
    for (gemui::Label* l : {&labLoopStart_, &labLoopEnd_}) l->setDim(!has || !s.play.loop);
    wholeLoop_.setEnabled(has && (s.play.loopStart || s.play.loopEnd));
    zero_.setOn(snapZero());
    source8_.setOn(showSource());
    for (Button* b : {&zoomOut_, &zoomIn_, &zoomAll_, &more_, &advised_}) b->setEnabled(has);
    labView_.setDim(!has);
    listBtn_.setOn(listShown());
    listView_.setVisible(listShown());
    if (listShown()) listView_.set(listRows(), k, m_.host_.preference("digiListSort", "num"));
    if (has) {
        char adv[48];
        std::snprintf(adv, sizeof adv, "%.0f Hz", advisedRate());
        advised_.setTip("Resample this slot to the lowest rate that keeps its sound as well as the 4-bit conversion "
                        "does: " + std::string(adv));
    }
    loop_.setEnabled(has);
    for (gemui::Slider* sl : {&start_, &end_}) sl->setEnabled(has);
    for (gemui::Label* l : {&labStart_, &labEnd_}) l->setDim(!has);
    for (gemui::ValueField* f : {&startv_, &endv_}) f->setDim(!has);
    for (Button* b : {&play_, &clear_, &convert_, &normalize_, &reverse_, &fade_, &sign_, &gainDown_, &gainUp_})
        b->setEnabled(has);
    labTools_.setDim(!has);
    labConvert_.setDim(!has);
    layout();
}

// ------------------------------------------------------------------------------------------- layout

// The two notes and a rule across the window, then two columns side by side: the slot settings (col1 px wide) and the
// sample (col2); the window takes the height of the taller column. Rows are flexRow lines without wrapping.
void DigidrumWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // content (border 2, margin 4, padding 8)
    auto btn = [](Button& b) { return FlexItem{&b, b.naturalWidth(), double(b.naturalHeight())}; };
    auto lab = [](gemui::Label& l, double w = 0) { return FlexItem{&l, w > 0 ? w : l.naturalWidth(), 16}; };
    auto sld = [](gemui::Slider& s, double w) { return FlexItem{&s, w, 16}; };
    auto val = [](gemui::ValueField& v, double w) { return FlexItem{&v, w, 16}; };

    // Slot column: its labels as wide as the widest of them in the interface language, the column wider
    // by what they add to the English ones.
    const double lw = std::max({labSlot_.naturalWidth(), labName_.naturalWidth(), labRate_.naturalWidth(),
                                labRoot_.naturalWidth(), labFine_.naturalWidth(), labStereo_.naturalWidth(),
                                labMemory_.naturalWidth()});
    double englishLw = 0;
    {
        const gemui::RawText raw;
        englishLw = Font::width("Name", 14);
    }
    const double col1 = 262 + std::max(0.0, lw - englishLw), col2 = 360;
    const double x2 = x + col1 + 24;
    const double contentW = std::max({col1 + 24 + col2, hint_.naturalWidth(), hint2_.naturalWidth()});

    double y = oy + 32 + kPad;  // below the frame (6) and the title bar (26)
    hint_.setBox({x, y, hint_.naturalWidth(), 12});
    y += 12;
    hint2_.setBox({x, y, hint2_.naturalWidth(), 12});
    y += 12 + 8;
    sep_.setBox({x - kPad, y, contentW + 2 * kPad, 2});
    y += 2 + 8;

    // Across the window: the page of eight slots between its arrows; the memory the samples take and its gauge
    // in the 3-channel modes.
    y += placeSlotRows({labSlot_, prev_, slotPtrs(), next_, labMemory_, gauge_, memText_}, x, y, contentW, lw);

    // Slot column: labels as wide as the widest of them, typed values as wide as the longest rate; the presets line
    // up under the Rate slider.
    const double y0 = y;
    double y1 = y0;
    const double vw = Font::width("20000 Hz", 14);
    const double nameW = std::round(Font::advance(name_.px())) * double(plugin::kDigidrumNameMax);
    std::vector<FlexItem> nm = {lab(labName_, lw), {&name_, nameW, 16}};
    y1 += flexRow(x, y1, col1, nm, kGap, false) + 10;
    std::vector<FlexItem> rt = {lab(labRate_, lw), sld(rate_, 134), val(ratev_, vw)};
    y1 += flexRow(x, y1, col1, rt, kGap, false) + 6;
    std::vector<FlexItem> pr;
    for (auto& b : presets_) pr.push_back(btn(b));
    pr.front().marginLeft = lw + kGap;
    y1 += flexRow(x, y1, col1, pr, 4, false) + 4;
    std::vector<FlexItem> rs = {lab(labResampleX_), btn(resample_), btn(advised_)};  // under the presets
    rs[2].marginLeft = 8;
    rs.front().marginLeft = lw + kGap;
    y1 += flexRow(x, y1, col1, rs, 4, false) + 6;
    std::vector<FlexItem> rr = {lab(labRoot_, lw), sld(root_, 134), val(rootv_, vw)};
    y1 += flexRow(x, y1, col1, rr, kGap, false) + 6;
    std::vector<FlexItem> fn = {lab(labFine_, lw), sld(fine_, 134), val(finev_, vw)};
    y1 += flexRow(x, y1, col1, fn, kGap, false) + 10;
    std::vector<FlexItem> st = {lab(labStereo_, lw), btn(stereo_)};
    y1 += flexRow(x, y1, col1, st, kGap, false) + 10;
    std::vector<FlexItem> bk = {btn(banksBtn_), btn(slotBtn_), btn(listBtn_)};  // 
    y1 += flexRow(x, y1, col1, bk, kGap, false);

    // Sample column: its label, with Load, Play and Clear flush right on the same line; the 360 × 72 drawing; Loop,
    // Start and End, End's slider under Start's; conversion and tools.
    double y2 = y0;
    labSample_.setBox({x2, y2 + 2, labSample_.naturalWidth(), 16});
    std::vector<FlexItem> io = {btn(load_), btn(play_), btn(clear_)};
    const double ioW = load_.naturalWidth() + play_.naturalWidth() + clear_.naturalWidth() + 8;
    y2 += flexRow(x2 + col2 - ioW, y2, ioW, io, 4, false) + 6;
    wave_.setBox({x2, y2, 360, 72});
    y2 += 72 + 6;
    // The view of the drawing.
    std::vector<FlexItem> vw2 = {lab(labView_), btn(zoomOut_), btn(zoomIn_), btn(zoomAll_), lab(labZeroX_),
                                 btn(zero_), lab(labSourceX_), btn(source8_)};
    vw2[4].marginLeft = vw2[6].marginLeft = 8;
    y2 += flexRow(x2, y2, col2, vw2, 4, false) + 8;
    const double lw2 = std::max(labConvert_.naturalWidth(), labTools_.naturalWidth());
    const double fw = Font::width("0000000", 14);  // typed values: 4 MB of memory at most in the 3-channel modes
    std::vector<FlexItem> lp = {lab(labLoopX_), btn(loop_), lab(labStart_), sld(start_, 104), val(startv_, fw)};
    lp[2].marginLeft = 8;
    y2 += flexRow(x2, y2, col2, lp, kGap, false) + 6;
    std::vector<FlexItem> le = {lab(labEnd_), sld(end_, 104), val(endv_, fw)};
    le.front().marginLeft = labLoopX_.naturalWidth() + kGap + loop_.naturalWidth() + 8 + labStart_.naturalWidth() -
                            labEnd_.naturalWidth();
    y2 += flexRow(x2, y2, col2, le, kGap, false) + 6;
    // The loop of its own, its fields as wide as Start's.
    std::vector<FlexItem> ll = {lab(labLoopStart_), val(loopStartV_, fw), lab(labLoopEnd_), val(loopEndV_, fw),
                                btn(wholeLoop_)};
    // Whole at the right of the next row when a translation leaves it no room on this one ("Entière").
    double llW = 4 * kGap;
    for (const FlexItem& f : ll) llW += f.width + f.marginLeft;
    const bool wholeBelow = llW > col2;
    if (wholeBelow) ll.pop_back();
    y2 += flexRow(x2, y2, col2, ll, kGap, false) + 10;
    convert_.setText(state().convert == DigiConvert::YmLevels ? "YM levels" : "Linear");
    convert_.setMinWidth(std::max(convert_.widthFor("Linear"), convert_.widthFor("YM levels")));
    std::vector<FlexItem> cv = {lab(labConvert_, lw2), btn(convert_)};
    if (wholeBelow) {
        const double ww = wholeLoop_.naturalWidth();
        std::vector<FlexItem> wh = {btn(wholeLoop_)};
        flexRow(x2 + col2 - ww, y2, ww, wh, 4, false);
    }
    y2 += flexRow(x2, y2, col2, cv, 4, false) + 6;
    std::vector<FlexItem> tl = {lab(labTools_, lw2), btn(normalize_), btn(reverse_), btn(fade_)};
    y2 += flexRow(x2, y2, col2, tl, 4, false) + 6;
    std::vector<FlexItem> gn = {btn(sign_), btn(gainDown_), btn(gainUp_), btn(more_)};
    gn.front().marginLeft = lw2 + 4;
    y2 += flexRow(x2, y2, col2, gn, 4, false);
    y = std::max(y1, y2);
    // The list of the slots across the window.
    if (listView_.visible()) {
        y += 10;
        listView_.setBox({x, y, std::max(contentW, double(listView_.width())), double(DigiList::kHeight)});
        y += DigiList::kHeight;
    }

    // Window: content, padding of 8, border and margin (6 on each side); placed again only when its size changes.
    const double w = (listView_.visible() ? std::max(contentW, double(listView_.width())) : contentW) + 2 * kPad + 12;
    const double h = y + kPad + 6 - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    repaint();
}

// The slot buttons of the page shown ("digSlot0" to "digSlot7") and the presets first, then the fixed ids.
std::optional<Rect> DigidrumWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "digWin") return bounds();
    // Index k of an id written `prefix` then one digit k below n; -1 otherwise.
    auto digit = [&](std::string_view prefix, int n) -> int {
        if (id.size() != prefix.size() + 1 || id.substr(0, prefix.size()) != prefix) return -1;
        const int k = id.back() - '0';
        return k >= 0 && k < n ? k : -1;
    };
    if (const int k = digit("digSlot", int(slots_.size())); k >= 0)
        return slots_[size_t(k)].visible() ? std::optional<Rect>(slots_[size_t(k)].bounds()) : std::nullopt;
    if (const int k = digit("digPreset", int(presets_.size())); k >= 0) return presets_[size_t(k)].bounds();
    struct Named {
        std::string_view id;
        const gemui::Widget* w;
    };
    const Named named[] = {{"digName", &name_},         {"digBanks", &banksBtn_},   {"digWave", &wave_},
                           {"digLoad", &load_},         {"digPlay", &play_},        {"digClear", &clear_},
                           {"digRate", &rate_},         {"digRoot", &root_},        {"digFine", &fine_},
                           {"digLoop", &loop_},         {"digStart", &start_},      {"digEnd", &end_},
                           {"digConvert", &convert_},            {"digNormalize", &normalize_},
                           {"digReverse", &reverse_},   {"digFade", &fade_},        {"digSign", &sign_},
                           {"digGainDown", &gainDown_}, {"digGainUp", &gainUp_},    {"digRateV", &ratev_},
                           {"digRootV", &rootv_},       {"digFineV", &finev_},      {"digStartV", &startv_},
                           {"digEndV", &endv_},         {"digStereo", &stereo_},    {"digPrev", &prev_},
                           {"digNext", &next_},         {"digMemory", &memText_},   {"digGauge", &gauge_},
                           {"digResample", &resample_}, {"digMore", &more_},         {"digSlotMenu", &slotBtn_},
                           {"digList", &listBtn_},      {"digAdvised", &advised_},  {"digZoomOut", &zoomOut_},
                           {"digZoomIn", &zoomIn_},     {"digZoomAll", &zoomAll_},  {"digZero", &zero_},
                           {"digSource", &source8_},    {"digLoopStartV", &loopStartV_},
                           {"digLoopEndV", &loopEndV_}, {"digWhole", &wholeLoop_},  {"digListView", &listView_}};
    for (const Named& n : named)
        if (id == n.id) return n.w->visible() ? std::optional<Rect>(n.w->bounds()) : std::nullopt;
    return std::nullopt;
}

const gemui::Slider* DigidrumWindow::slider(std::string_view id) const noexcept {
    if (id == "digRate") return &rate_;
    if (id == "digRoot") return &root_;
    if (id == "digFine") return &fine_;
    if (id == "digStart") return &start_;
    if (id == "digEnd") return &end_;
    return nullptr;
}

std::string DigidrumWindow::valueText(std::string_view id) const {
    if (id == "digRate") return ratev_.text();
    if (id == "digRoot") return rootv_.text();
    if (id == "digFine") return finev_.text();
    if (id == "digStart") return startv_.text();
    if (id == "digEnd") return endv_.text();
    return {};
}

}  // namespace stym::pluginui
