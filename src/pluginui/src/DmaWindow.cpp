// STYM2149 — pluginui: DMA window (sample bank of the STE DMA sound)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The STE DMA sound plays 8-bit signed samples straight from the Atari's memory at one of four fixed rates
// (ymengine::kDmaRateHz); a stereo sample interleaves left and right bytes, one frame being two bytes. The window
// edits the slots in MainWindow's NonParamState (dma: settings; dmaSamples: bytes; dmaNames: names) through
// Host::editExtras after an UndoEntry of kind Dma. Its structure follows DigidrumWindow.cpp closely; the overview is in
// the header.
#include "pluginui/DmaWindow.h"

#include <memory>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "gemui/Alert.h"
#include "gemui/Language.h"
#include "plugincore/SteMemory.h"
#include "pluginui/KbdWindow.h"
#include "plugincore/Digidrum.h"
#include "plugincore/DmaBanks.h"
#include "plugincore/DmaSample.h"
#include "plugincore/Mapping.h"
#include "plugincore/Parameters.h"
#include "pluginui/BankMenu.h"
#include "pluginui/Layout.h"
#include "pluginui/MainWindow.h"
#include "ymengine/Params.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Face;
using gemui::Font;
using gemui::MenuItem;
using gemui::Rect;
using plugin::Global;
using ymengine::DmaParams;
using ymengine::DmaSlot;
namespace colors = gemui::colors;

namespace {

constexpr double kPad = 8, kGap = 8;  // padding of the content and gap between the items of a row (px)
constexpr double kGainDb = 3;         // step of the -3 dB and +3 dB tools
// Labels of the rate buttons, ymengine::kDmaRateHz rounded (6258, 12517, 25033 and 50066 Hz).
constexpr std::array<const char*, ymengine::kDmaRates> kRateText = {"6.3k", "12.5k", "25k", "50k"};

// Cutoffs of the More menu's filters.
constexpr std::array<int, 5> kLowPassHz = {2000, 4000, 6000, 8000, 12000}, kHighPassHz = {50, 100, 200, 400, 800};

// Loop start and Loop end kept inside the part, 0 where they meet its edges.
void normalizeLoop(DmaSlot& s, uint32_t n) {
    const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, n);
    if (s.loopStart && (s.loopStart <= part.start || s.loopStart >= part.end)) s.loopStart = 0;
    if (s.loopEnd && (s.loopEnd >= part.end || s.loopEnd <= part.start)) s.loopEnd = 0;
    if (s.loopStart && s.loopEnd && s.loopEnd <= s.loopStart) s.loopEnd = 0;
}

// The bytes cut to frames [a, b), Start, End and the loop moved with them (Trim, Cut silence).
void cropSlot(DmaSlot& s, std::vector<int8_t>& b, uint32_t a, uint32_t e) {
    const size_t ch = s.stereo ? 2 : 1;
    const auto n0 = uint32_t(b.size() / ch);
    e = std::min(e, n0);
    if (a >= e) return;
    const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, n0);
    const ymengine::SampleSpan lp = ymengine::loopSpan(part, s.loopStart, s.loopEnd);
    const bool own = s.loopStart || s.loopEnd;
    b = std::vector<int8_t>(b.begin() + ptrdiff_t(a * ch), b.begin() + ptrdiff_t(e * ch));
    const uint32_t len = e - a;
    auto m = [a, len](uint32_t v) { return uint32_t(std::clamp<int64_t>(int64_t(v) - int64_t(a), 0, len)); };
    uint32_t ns = m(part.start), ne = m(part.end);
    if (ne <= ns) {
        ns = 0;
        ne = len;
    }
    s.start = ns;
    s.end = ne;
    s.loopStart = s.loopEnd = 0;
    if (own) {
        const uint32_t ls = m(lp.start), le = m(lp.end);
        if (le > ls) {
            s.loopStart = ls == ns ? 0 : ls;
            s.loopEnd = le == ne ? 0 : le;
        }
    }
}

// Slots in a new order: slot i takes what slot order[i] held; the tracks and instruments that name a slot follow it.
// autos: per track, the slot it plays by its rank (no slot of its own, a DMA track), -1 otherwise: a track whose slot
// moves takes the slot its sample went to as its own (55).
void permuteSlots(plugin::NonParamState& s, const std::vector<int>& order, const std::vector<int>& autos) {
    const auto slots = s.dma.slots;
    const auto bytes = s.dmaSamples;
    const auto names = s.dmaNames;
    std::vector<int> inv(slots.size());
    for (size_t i = 0; i < inv.size(); ++i) inv[i] = int(i);
    for (size_t i = 0; i < order.size() && i < slots.size(); ++i) {
        const auto k = size_t(order[i]);
        s.dma.slots[i] = slots[k];
        s.dmaSamples[i] = bytes[k];
        s.dmaNames[i] = names[k];
        inv[k] = int(i);
    }
    auto remap = [&inv](int16_t& k) {
        if (k >= 0 && size_t(k) < inv.size()) k = int16_t(inv[size_t(k)]);
    };
    for (auto& t : s.tracks) remap(t.patch.dmaSlot);
    for (auto& x : s.instruments) remap(x.patch.dmaSlot);
    for (size_t t = 0; t < autos.size() && t < s.tracks.size(); ++t)
        if (const int a = autos[t]; a >= 0 && size_t(a) < inv.size() && inv[size_t(a)] != a && s.tracks[t].patch.dmaSlot < 0)
            s.tracks[t].patch.dmaSlot = int16_t(inv[size_t(a)]);
}

// How many tracks (DMA generator) and used DMA instruments play each slot; one without a slot of its own plays the
// one of its rank, counted for each of the first eight.
std::vector<int> usages(const plugin::ParamValues& values, const plugin::NonParamState& s) {
    std::vector<int> n(size_t(ymengine::kDmaSlotsMax), 0);
    auto count = [&n](int16_t k) {
        if (k >= 0 && size_t(k) < n.size()) ++n[size_t(k)];
        else if (k < 0)
            for (size_t j = 0; j < 8; ++j) ++n[j];
    };
    for (int t = 0; t < plugin::kTracks; ++t)
        if (plugin::effectiveGenerator(values, t) == ymengine::Generator::Dma) count(s.tracks[size_t(t)].patch.dmaSlot);
    for (const auto& x : s.instruments)
        if (x.used && x.patch.generator == ymengine::Generator::Dma) count(x.patch.dmaSlot);
    return n;
}

// A slot's rate lowered to rate index k, its bytes resampled and its frames scaled (Fit memory, Advised).
void lowerRate(DmaSlot& s, std::vector<int8_t>& b, int k) {
    const double from = ymengine::kDmaRateHz[s.rate], to = ymengine::kDmaRateHz[size_t(k)];
    b = plugin::dmaResample(b, s.stereo, from, to);
    auto scale = [&](uint32_t v) { return uint32_t(std::lround(double(v) * to / from)); };
    const auto n = uint32_t(b.size() / (s.stereo ? 2 : 1));
    s.end = std::min(scale(s.end), n);
    // End 0 is the whole sample: Start stays below its last frame (review 22/11/2026, R10).
    const uint32_t last = s.end ? s.end : n;
    s.start = std::min(scale(s.start), last ? last - 1 : 0);
    s.loopStart = scale(s.loopStart);
    s.loopEnd = scale(s.loopEnd);
    s.rate = uint8_t(k);
    normalizeLoop(s, n);
}

}  // namespace

std::string DmaWindow::rateName(int k) { return kRateText[size_t(std::clamp(k, 0, ymengine::kDmaRates - 1))]; }

DmaWindow::DmaWindow(MainWindow& main) : m_(main) {
    build();
    wire();
    place({double(kX), double(kY), 300, 90});  // provisional size: layout() sets the real one at the first refresh
}

// Creates and styles every control once (ids, tooltips, ranges); refresh() fills them in.
void DmaWindow::build() {
    setTitle("DMA - STE");
    for (gemui::Label* l : {&hint_, &hint2_}) {
        l->setFace(Face::kSmall);
        l->setColor(colors::kHint);
    }
    useSte_.setTip("Set Computer to STE (SYSTEM panel, or Options > Settings)");
    play_.setId("dmaPlay");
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
    load_.setTip("Load an audio file (resampled to the rate) or raw 8-bit bytes (.raw, .spl, .sam) into this slot; a "
                 "file dropped on the drawing loads too");
    play_.setTip("Play this sample at its rate, from Start to End: once, or with Loop on in a loop until Play or "
                 "Loop is clicked again");
    clear_.setTip("Empty this slot (name, sample, Start and End)");
    // The name typed in place (Indus, 30/10/2026 02:55), in the font of the labels, from the left.
    name_.setPx(14);
    name_.setLeftAligned(true);
    name_.setTip("Name of this sample, 16 characters (taken from the file loaded): type it, Enter keeps it");
    name_.setId("dmaName");
    start_.setTip("First frame played (and of the loop)");
    end_.setTip("End of the part played (the frame after its last one)");
    start_.setId("dmaStart");
    end_.setId("dmaEnd");
    for (gemui::ValueField* f : {&startv_, &endv_}) f->setPx(14);
    for (int k = 0; k < ymengine::kDmaRates; ++k) {
        Button& b = rates_[size_t(k)];
        b.setText(kRateText[size_t(k)]);
        char tip[128];
        std::snprintf(tip, sizeof tip,
                      "Play this sample at %.0f Hz (Resample off: the bytes are kept, the pitch moves)",
                      ymengine::kDmaRateHz[size_t(k)]);
        b.setTip(tip);
    }
    resample_.setTip("Resample on: a new rate resamples the sample, which keeps its length and its pitch");
    format_.setTip("Mono: one byte per frame (stereo mixed down); Stereo: bytes left, right (mono doubled)");
    loop_.setTip("Repeat the part from Start to End while the note sounds; otherwise the part plays once");
    root_.setRange(0, 127, 1);
    root_.setTip("Root note: the note that plays the sample at its rate");
    root_.setId("dmaRoot");
    rootv_.setPx(14);
    rootv_.setWholeText(true);  // a note name: C#4, Sol3 or a MIDI number
    rootv_.setTip("Click to type a note (C#4, Sol3) or a MIDI note number");
    // Fine tune, as in the Digidrums window: its unit stays in normal video under the pointer.
    fine_.setRange(-ymengine::kDmaCentsMax, ymengine::kDmaCentsMax, 1);
    fine_.setTip("Fine tuning of this slot in cents");
    fine_.setId("dmaFine");
    finev_.setPx(14);
    finev_.setPadChars(1);
    finev_.setUnit(" ct");
    rootv_.onCommit = [this](const std::string& t) {
        const auto n = ymseq::parseAbsNote(t);
        if (!n) return false;
        root_.input(*n);
        return true;
    };
    normalize_.setTip("Raise the sample to full scale");
    reverse_.setTip("Reverse the sample: it plays from its end");
    fade_.setTip("Fade the sample out to its end");
    sign_.setTip("Flip the top bit of each byte (signed <-> unsigned)");
    gainDown_.setTip("Lower the sample by 3 dB");
    gainUp_.setTip("Raise the sample by 3 dB (clipped)");
    chanL_.setTip("Stereo: the tools work on the left channel");
    chanR_.setTip("Stereo: the tools work on the right channel");
    banksBtn_.setTip("Save the samples as a named bank, load or delete a bank (library shared by all projects)");
    wave_.setTip("Click to load a file into this slot; drag Start, End or the loop's lines (Shift: the loop's where "
                 "they meet); wheel: zoom, Shift+wheel: scroll");
    load_.setTip("Load audio files (resampled to the rate) or raw 8-bit bytes (.raw, .spl, .sam): one into this slot, "
                 "several into the slots that follow; a file dropped on the drawing loads too");
    more_.setPopup(true);
    more_.setTip("More tools: fade in, low-pass and high-pass filters, invert the phase, swap left and right, trim to "
                 "Start and End, cut the silence at both ends");
    slotBtn_.setPopup(true);
    slotBtn_.setTip("Copy, paste, duplicate or move this slot; delete the unused slots, compact them, fit them in the "
                    "memory; export this slot as a WAV file or as raw bytes");
    listBtn_.setTip("Show every slot as a list: number, name, length, rate, format, bytes and how many tracks or "
                    "instruments play it");
    advised_.setTip("Resample this slot to the lowest rate that keeps its sound");
    tone_.setTip("Play the preview through the bass and treble of the Microwire (STE), as set for the first chip");
    zoomOut_.setTip("Zoom out of the drawing");
    zoomIn_.setTip("Zoom into the drawing, around the part played");
    zoomAll_.setTip("Show the whole sample");
    zero_.setTip("A handle dragged on the drawing stops on the nearest zero crossing (no click)");
    loopStartV_.setTip("First frame of the loop, inside Start to End; click to type it");
    loopEndV_.setTip("End of the loop (the frame after its last one), inside Start to End; click to type it");
    wholeLoop_.setTip("The loop over the whole part, Start to End");
    for (gemui::ValueField* f : {&loopStartV_, &loopEndV_}) f->setPx(14);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &slotBtn_, &listBtn_, &advised_, &more_, &tone_, &labView_, &zoomOut_, &zoomIn_, &zoomAll_, &zero_,
             &labLoopStart_, &loopStartV_, &labLoopEnd_, &loopEndV_, &wholeLoop_, &listView_})
        add(*w);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &status_, &useSte_, &hint_, &hint2_, &sep_, &labSlot_, &labName_, &name_, &labRate_, &labRoot_, &root_,
             &rootv_, &labFine_, &fine_, &finev_, &labSample_, &wave_, &load_, &play_, &clear_, &loop_, &labStart_,
             &start_, &startv_, &labEnd_, &end_, &endv_, &labFormat_, &resample_, &labTools_,
             &normalize_, &reverse_, &fade_, &sign_, &gainDown_, &gainUp_, &chanL_, &chanR_, &banksBtn_, &prev_,
             &next_, &labMemory_, &gauge_, &memText_})
        add(*w);
    // Resample, Loop and Zero as check boxes, their names clickable; Format a pop-up menu.
    for (auto [l, b] : std::initializer_list<std::pair<SwitchLabel*, gemui::Button*>>{
             {&labResampleX_, &resample_}, {&labLoopX_, &loop_}, {&labZeroX_, &zero_}}) {
        add(*l);
        b->setCheckLook(true);
        l->bind(*b);
    }
    add(format_);
    format_.setPopup(true);
    format_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        for (const bool st : {false, true}) {
            gemui::MenuItem m;
            m.label = st ? "Stereo" : "Mono";
            m.pick = [this, st] { setStereo(st); };
            items.push_back(std::move(m));
        }
        m_.popup(format_, std::move(items), params().slots[size_t(sel_)].stereo ? 1 : 0);
    };
    for (auto& b : slots_) add(b);
    for (auto& b : rates_) add(b);
}

// Connects every control: settings through edit (one undo step, per gesture for a slider), the bytes through
// editBytes, the rate through setRate, slot operations through editAll.
void DmaWindow::wire() {
    onClose = [this] {
        stopPreview();  // a loop never plays on behind a closed window
        m_.syncWindowButtons();
    };
    useSte_.onClick = [this] { m_.setComputer(1); };  // 1: STE
    // Loading goes through the host (file dialog, decoding or raw bytes), asynchronous; MainWindow::applySampleLoad
    // pushes the undo step of the slot it changes. The preview is a command to the engine on the
    // audio thread.
    // The page of eight slots: a slot of it, or the arrows, which move the choice by eight.
    auto select = [this](int k) {
        sel_ = std::clamp(k, 0, count() - 1);
        refresh();
    };
    for (int k = 0; k < 8; ++k) slots_[size_t(k)].onClick = [this, k, select] { select(sel_ / 8 * 8 + k); };
    prev_.onClick = [this, select] { select(sel_ - 8); };
    next_.onClick = [this, select] { select(sel_ + 8); };
    name_.onChange = [this] {  // 16 characters at most
        if (name_.text().size() > plugin::kDigidrumNameMax)
            name_.setText(name_.text().substr(0, plugin::kDigidrumNameMax));
    };
    name_.onEnter = [this] { m_.desk_.setKeyFocus(nullptr); };  // the field left: onCommit
    name_.onCommit = [this] { commitName(); };
    // A click on the drawing opens the SAMPLE EDITOR on the slot (Indus, 22/11/2026 19:39); Load stays.
    wave_.onClick = [this] { m_.sampleEd_.show(SampleSlotRef{true, sel_}); };
    load_.onClick = [this] { loadSamples(); };
    // With Loop on, Play starts the part in a loop and a click while it loops stops it, as does Loop switched off
    // (the engine stops a looping preview whose Loop goes off); otherwise each click plays the part once.
    play_.onClick = [this] {
        if (looping()) return stopPreview();
        preview(-1);
    };
    clear_.onClick = [this] {
        editBytes([](DmaSlot& s, std::vector<int8_t>& b) {
            b.clear();
            s.loopStart = s.loopEnd = 0;
        });
    };
    // The part played, in frames, with or without Loop: Start stays before End (at least one frame). End 0
    // (never set) or past a shorter sample is its end (sampleSpan): a moved Start writes End too.
    bindSlider(start_, startArmed_, [this](DmaSlot& s, double v) {
        const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, frames());
        s.end = part.end;
        s.start = uint32_t(std::clamp(v, 0.0, part.end ? double(part.end - 1) : 0.0));
    });
    bindSlider(end_, endArmed_, [this](DmaSlot& s, double v) {
        const double n = double(frames());
        const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, frames());
        s.start = part.start;
        s.end = uint32_t(std::clamp(v, std::min(n, double(part.start) + 1), n));
    });
    auto typeInto = [](gemui::Slider& sl) {
        return [&sl](const std::string& t) {
            const auto v = gemui::typedNumber(t);
            if (!v) return false;
            sl.input(*v);
            return true;
        };
    };
    bindSlider(fine_, fineArmed_, [](DmaSlot& s, double v) { s.cents = std::round(v); });
    startv_.onCommit = typeInto(start_);
    finev_.onCommit = typeInto(fine_);
    endv_.onCommit = typeInto(end_);
    for (int k = 0; k < ymengine::kDmaRates; ++k)
        rates_[size_t(k)].onClick = [this, k] { setRate(k); };
    // An option of the window, kept in the preferences like the other settings of the interface.
    banksBtn_.onClick = [this] { banksMenu(); };
    resample_.onClick = [this] {
        m_.host_.setPreference("dmaResample", resample_.on() ? "0" : "1");
        refresh();
    };
    loop_.onClick = [this] { edit([](DmaSlot& s) { s.loop = !s.loop; }); };

    // Root note: one undo step per gesture (armed on press). While it is held, MainWindow::dragging_ points to it so
    // that refresh() does not move it under the pointer; a change without a gesture (typed value) makes its own step.
    root_.onGestureStart = [this] {
        m_.dragging_ = &root_;
        rootArmed_ = true;
    };
    root_.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        refresh();
    };
    root_.onChange = [this](double v) {
        DmaParams p = params();
        DmaSlot& s = p.slots[size_t(sel_)];
        const auto root = uint8_t(std::clamp(int(v), 0, 127));
        if (s.root == root) return;
        s.root = root;
        if (rootArmed_ || m_.dragging_ != &root_) pushUndo(-1);
        rootArmed_ = false;
        m_.host_.editExtras([&p](plugin::NonParamState& st) { st.dma = p; });
        m_.pullExtras();
    };

    // The tools of the Digidrums window and Sign and Gain, each one undo step; L and R choose the channels of a
    // stereo sample they work on, one of them always lit.
    normalize_.onClick = [this] { tool(plugin::DmaTool::Normalize); };
    reverse_.onClick = [this] { tool(plugin::DmaTool::Reverse); };
    fade_.onClick = [this] { tool(plugin::DmaTool::FadeOut); };
    sign_.onClick = [this] { tool(plugin::DmaTool::Sign); };
    gainDown_.onClick = [this] { tool(plugin::DmaTool::Gain, -kGainDb); };
    gainUp_.onClick = [this] { tool(plugin::DmaTool::Gain, kGainDb); };
    auto channel = [this](unsigned bit) {
        return [this, bit] {
            if (toolCh_ != bit) toolCh_ ^= bit;
            refresh();
        };
    };
    chanL_.onClick = channel(1);
    chanR_.onClick = channel(2);

    // The slot buttons dragged onto one another swap the slots.
    for (int k = 0; k < 8; ++k)
        slots_[size_t(k)].onDrop = [this, k](gemui::Point at) {
            for (int j = 0; j < 8; ++j)
                if (j != k && slots_[size_t(j)].visible() && slots_[size_t(j)].bounds().contains(at)) {
                    const int base = sel_ / 8 * 8;
                    swapSlots(base + k, base + j);
                    sel_ = base + j;
                    refresh();
                    return;
                }
        };
    // The handles of the drawing: one undo step per drag.
    wave_.onHandleStart = [this](int) { handleArmed_ = true; };
    wave_.onHandle = [this](int h, uint32_t v) { dragHandle(h, v); };
    wave_.onHandleEnd = [this] {
        handleArmed_ = false;
        refresh();
    };
    zoomIn_.onClick = [this] {
        const DmaSlot& s = params().slots[size_t(sel_)];
        const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, frames());
        wave_.zoom(0.5, (part.start + part.end) / 2.0);
    };
    zoomOut_.onClick = [this] { wave_.zoom(2, (wave_.viewStart() + wave_.viewEnd()) / 2.0); };
    zoomAll_.onClick = [this] { wave_.showAll(); };
    zero_.onClick = [this] {
        m_.host_.setPreference("dmaSnapZero", snapZero() ? "0" : "1");
        refresh();
    };
    tone_.onClick = [this] {
        m_.host_.setPreference("dmaPreviewTone", toneOn() ? "0" : "1");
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
    wholeLoop_.onClick = [this] { edit([](DmaSlot& s) { s.loopStart = s.loopEnd = 0; }); };
    more_.onClick = [this] { moreMenu(); };
    slotBtn_.onClick = [this] { slotMenu(); };
    listBtn_.onClick = [this] { setListShown(!listShown()); };
    advised_.onClick = [this] { setAdvisedRate(); };
    listView_.onPick = [this](int k) {
        sel_ = std::clamp(k, 0, count() - 1);
        refresh();
    };
    listView_.onSort = [this](const std::string& key) {
        const std::string now = m_.host_.preference("dmaListSort", "num");
        m_.host_.setPreference("dmaListSort", now == key ? "-" + key : key);
        refresh();
    };
}

// Gain keeps a run (gainRun_, keyed by slot and channels) so that -3 dB after +3 dB starts again from the bytes before
// the run; the other tools apply plugin::dmaTool once.
void DmaWindow::tool(plugin::DmaTool t, double db) {
    const unsigned ch = toolCh_;
    if (t == plugin::DmaTool::Gain) {
        // The run's total from the bytes before its first step: a step down gives back the peaks a step up clipped.
        const std::vector<int8_t> from = gainRun_.step(sel_ * 4 + int(ch), bytes().vec(), db);
        const double total = gainRun_.total();
        editBytes([&](DmaSlot& s, std::vector<int8_t>& b) {
            b = from;
            plugin::dmaTool(b, s.stereo, ch, t, total);
        });
        gainRun_.gave(bytes().vec());
        return;
    }
    editBytes([t, db, ch](DmaSlot& s, std::vector<int8_t>& b) {
        plugin::dmaTool(b, s.stereo, ch, t, db);
        // The part played stays the same sound, now read backwards, when every frame turns round.
        if (t == plugin::DmaTool::Reverse && (!s.stereo || ch == 3)) {
            const auto n = uint32_t(b.size() / (s.stereo ? 2 : 1));
            const ymengine::SampleSpan lp =
                ymengine::loopSpan(ymengine::sampleSpan(s.start, s.end, n), s.loopStart, s.loopEnd);
            const bool own = s.loopStart || s.loopEnd;
            ymengine::mirrorSpan(s.start, s.end, n);
            if (own && lp.size()) {  // the loop of its own mirrored too
                const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, n);
                s.loopStart = n - lp.end == part.start ? 0 : n - lp.end;
                s.loopEnd = n - lp.start == part.end ? 0 : n - lp.start;
            }
        }
    });
}

// While a slider is held, MainWindow::dragging_ points to it so that refresh() does not move it under the pointer;
// its release reads the state back.
void DmaWindow::bindSlider(gemui::Slider& s, bool& armed, std::function<void(DmaSlot&, double)> set) {
    s.onGestureStart = [this, &s, &armed] {
        m_.dragging_ = &s;
        armed = true;
    };
    s.onGestureEnd = [this] {
        m_.dragging_ = nullptr;
        refresh();
    };
    s.onChange = [this, &s, &armed, set = std::move(set)](double v) {
        // One undo step at the first change of a gesture; a value coming from elsewhere (typed) makes one too.
        const bool push = armed || m_.dragging_ != &s;
        DmaSlot next = params().slots[size_t(sel_)];
        set(next, v);
        if (next == params().slots[size_t(sel_)]) return;
        armed = false;
        edit([&next](DmaSlot& st) { st = next; }, push);
    };
}

// ------------------------------------------------------------------------------------------- state

bool DmaWindow::ste() const noexcept { return m_.ste(); }
const DmaParams& DmaWindow::params() const noexcept { return m_.extras_.dma; }
const plugin::SharedSamples<int8_t>& DmaWindow::bytes() const noexcept {
    return m_.extras_.dmaSamples[size_t(sel_)];
}
uint32_t DmaWindow::frames() const noexcept {
    return uint32_t(bytes().size() / (params().slots[size_t(sel_)].stereo ? 2 : 1));
}

// The step records the bank as it is now, before the change (undoEntryLike reads the current state), and the bytes of
// `slot` when it is one.
void DmaWindow::pushUndo(int slot) {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Dma;
    e.index = slot;
    m_.host_.session().undo.push(m_.undoEntryLike(e));
}

// A setting of the chosen slot (no bytes changed).
void DmaWindow::edit(const std::function<void(DmaSlot&)>& fn, bool push) {
    // Nothing changes (button already chosen): no undo step.
    DmaParams p = params();
    fn(p.slots[size_t(sel_)]);
    if (p == params()) return;
    if (push) pushUndo(-1);
    // The host publishes the new state to the audio thread; pullExtras copies it back and refreshes every window.
    m_.host_.editExtras([&p](plugin::NonParamState& s) { s.dma = p; });
    m_.pullExtras();
}

// The bytes of the chosen slot changed by `fn` (with its settings), the part and the loop brought back inside the new
// length; one undo step that keeps the bytes, none when nothing changed.
void DmaWindow::editBytes(const std::function<void(DmaSlot&, std::vector<int8_t>&)>& fn) {
    DmaParams p = params();
    const int slot = sel_;
    std::vector<int8_t> b = bytes().vec();
    std::string name = m_.extras_.dmaNames[size_t(slot)];
    DmaSlot& s = p.slots[size_t(slot)];
    fn(s, b);
    // Start and End within the new length: End at most the frames, Start before the end; an empty slot plays
    // the whole of its next sample.
    const auto n = uint32_t(b.size() / (s.stereo ? 2 : 1));
    s.end = std::min(s.end, n);
    const uint32_t last = s.end ? s.end : n;
    s.start = std::min(s.start, last ? last - 1 : 0);
    normalizeLoop(s, n);  // the loop of its own inside the part
    if (n == 0) {
        s.start = s.end = 0;
        s.loopStart = s.loopEnd = 0;
        name.clear();  // the name goes with the sample
    }
    if (p == params() && bytes() == b && name == m_.extras_.dmaNames[size_t(slot)]) return;
    pushUndo(slot);
    m_.host_.editExtras([&](plugin::NonParamState& st) {
        st.dma = p;
        st.dmaSamples[size_t(slot)] = std::move(b);
        st.dmaNames[size_t(slot)] = name;
    });
    m_.pullExtras();
}

void DmaWindow::setStereo(bool stereo) {
    // Bytes kept: mono → stereo doubles each byte (the memory of the Atari limiting the samples, once 16 KB per
    // channel at most); stereo → mono averages the two channels.
    editBytes([stereo](DmaSlot& s, std::vector<int8_t>& b) {
        if (s.stereo == stereo) return;
        s.stereo = stereo;
        std::vector<int8_t> out;
        if (stereo) {
            const size_t n = b.size();
            out.reserve(2 * n);
            for (size_t i = 0; i < n; ++i) {
                out.push_back(b[i]);
                out.push_back(b[i]);
            }
        } else {
            // Mean of each left/right pair rounded down (an odd last byte is dropped).
            out.reserve(b.size() / 2);
            for (size_t i = 0; i + 1 < b.size(); i += 2)
                out.push_back(int8_t(std::floor((int(b[i]) + int(b[i + 1])) / 2.0)));
        }
        b = std::move(out);
    });
}

// Without Resample (or for an empty slot) only the rate index changes, so the sample plays faster or slower; with it,
// the bytes are resampled so that the sample keeps its pitch and duration.
void DmaWindow::setRate(int k) {
    const DmaSlot& now = params().slots[size_t(sel_)];
    if (k == now.rate) return;
    if (!resample_.on() || bytes().empty()) return edit([k](DmaSlot& s) { s.rate = uint8_t(k); });
    // One undo step with the bytes; Start and End stay on the same moments of the sample (End 0 stays at the end).
    editBytes([k](DmaSlot& s, std::vector<int8_t>& b) {
        const double from = ymengine::kDmaRateHz[s.rate], to = ymengine::kDmaRateHz[size_t(k)];
        b = plugin::dmaResample(b, s.stereo, from, to);
        auto scale = [&](uint32_t v) { return uint32_t(std::lround(double(v) * to / from)); };
        s.start = scale(s.start);
        s.end = scale(s.end);
        s.loopStart = scale(s.loopStart);  // 
        s.loopEnd = scale(s.loopEnd);
        s.rate = uint8_t(k);
    });
}

// The name goes to the slot the field was showing when the typing began (nameSlot_).
void DmaWindow::commitName() {
    const int slot = nameSlot_;
    const std::string name = plugin::cleanDigidrumName(name_.text());
    if (slot < 0 || slot >= ymengine::kDmaSlotsMax || name == m_.extras_.dmaNames[size_t(slot)]) {
        refresh();  // the name as it is again (spaces trimmed, nothing typed)
        return;
    }
    pushUndo(-1);  // the step keeps the names
    m_.host_.editExtras([&](plugin::NonParamState& s) { s.dmaNames[size_t(slot)] = name; });
    m_.pullExtras();
}

// ------------------------------------------------------------------------------------------- banks

// As in the Digidrums window: the library is a file shared by every project and every instance (Host::dmaLibrary), so
// each bank action reads it again first. An empty text is an empty library; a text that does not parse marks it
// unreadable.
void DmaWindow::loadLibrary() {
    const std::string text = m_.host_.dmaLibrary();
    unreadable_ = false;
    banks_.clear();
    if (text.empty()) return;
    if (auto lib = plugin::parseDmaBanks(text)) banks_ = std::move(*lib);
    else unreadable_ = true;
}

// Writes the library through the host; refused (with an alert) when the existing file could not be parsed.
void DmaWindow::storeLibrary() {
    if (unreadable_) {
        // The existing file could not be read: it is not overwritten.
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"The DMA bank file could not be read."}, {"It was left unchanged."}};
        gemui::Alert::open(m_.desk_, std::move(spec));
        loadLibrary();
        return;
    }
    m_.host_.setDmaLibrary(plugin::dumpDmaBanks(banks_));
}

const std::vector<plugin::DmaBank>& DmaWindow::banks() {
    loadLibrary();
    return banks_;
}

// The current samples captured under a cleaned name, replacing a bank of the same name.
void DmaWindow::saveBank(const std::string& name) {
    const std::string clean = plugin::cleanDigidrumName(name);
    if (clean.empty()) return;
    loadLibrary();
    if (!unreadable_) {
        plugin::DmaBank b = plugin::captureDmaBank(clean, m_.extras_);
        const auto it = std::find_if(banks_.begin(), banks_.end(),
                                     [&clean](const plugin::DmaBank& x) { return x.name == clean; });
        if (it != banks_.end()) *it = std::move(b);
        else banks_.push_back(std::move(b));
    }
    storeLibrary();
}

void DmaWindow::loadBank(const std::string& name) {
    // The samples replaced in one undo step, after an alert when samples would then go past the memory of the
    // Atari; a looping preview stops with its sample.
    loadLibrary();
    const auto it = std::find_if(banks_.begin(), banks_.end(),
                                 [&name](const plugin::DmaBank& x) { return x.name == name; });
    if (it == banks_.end()) return;
    auto apply = [bank = *it](plugin::NonParamState& s) {
        plugin::applyDmaBank(bank, s);
        plugin::sanitize(s);
    };
    stopPreview();
    editAll(apply);
}

void DmaWindow::deleteBank(const std::string& name) {
    loadLibrary();
    const auto it = std::find_if(banks_.begin(), banks_.end(),
                                 [&name](const plugin::DmaBank& x) { return x.name == name; });
    if (unreadable_ || it == banks_.end()) return;
    banks_.erase(it);
    storeLibrary();
}

void DmaWindow::confirm(const std::string& line, const std::string& button, std::function<void()> ok) {
    confirmAction(m_.desk_, line, button, std::move(ok));
}

// Save bank..., Load bank and Delete bank, the last two with a submenu of the banks, as in the Digidrums window.
void DmaWindow::banksMenu() {
    loadLibrary();
    std::vector<std::string> names;
    for (const auto& b : banks_) names.push_back(b.name);
    m_.popup(banksBtn_,
             bankMenu(
                 m_.desk_, names, unreadable_, "samples", [this](const std::string& nm) { saveBank(nm); },
                 [this](const std::string& nm) { loadBank(nm); }, [this](const std::string& nm) { deleteBank(nm); }),
             gemui::kNoMarks);
}

// -------------------------------------------------------------------------------------------

bool DmaWindow::snapZero() const { return m_.host_.preference("dmaSnapZero", "1") == "1"; }
bool DmaWindow::toneOn() const { return m_.host_.prefOn("dmaPreviewTone", false); }
bool DmaWindow::listShown() const { return m_.host_.prefOn("dmaList", false); }

void DmaWindow::setListShown(bool on) {
    m_.host_.setPreference("dmaList", on ? "1" : "0");
    refresh();
}

// Asks the engine (audio thread) to play the chosen slot through a sequencer command.
void DmaWindow::preview(int note) {
    if (bytes().empty()) return;
    // data[1] bit 1: through the Microwire; data[2]: the note + 1, 0 at the slot's rate.
    m_.host_.seqCommand(Host::SeqCommand::DmaPreview, sel_, toneOn() ? 2 : 0, note < 0 ? 0 : note + 1);
    previewing_ = sel_;
    play_.setOn(looping());
}

void DmaWindow::previewNote(int note) { preview(std::clamp(note, 0, 127)); }

// A note key of the computer keyboard (the main window's layout and octave) previews the chosen sample at that note.
bool DmaWindow::key(const gemui::KeyEvent& e) {
    if (!isOpen() || bytes().empty() || e.mods.ctrl || e.mods.alt) return false;
    const KbdAction a = kbdAction(e, m_.keyLayout());
    if (a.kind != KbdAction::Kind::Note) return false;
    if (heldKey_ == a.value) return true;  // auto-repeat
    heldKey_ = a.value;
    previewNote((m_.baseOct_ + 1) * 12 + a.value);
    return true;
}

void DmaWindow::keyUp(const gemui::KeyEvent& e) {
    if (heldKey_ < 0) return;
    const KbdAction a = kbdAction(e, m_.keyLayout());
    if (a.kind != KbdAction::Kind::Note || a.value != heldKey_) return;
    heldKey_ = -1;
    if (looping()) stopPreview();  // a looping sample sounds while its key is held
}

void DmaWindow::dragHandle(int handle, uint32_t v) {
    const uint32_t n = frames();
    if (n == 0) return;
    // The nearest zero crossing within about 6 px of the drawing (Zero on), on the left channel of a stereo sample; the
    // sample's two edges are kept as they are (review 22/11/2026, R56).
    if (snapZero() && v > 0 && v < n) {
        const DmaSlot& s0 = params().slots[size_t(sel_)];
        std::vector<int8_t> mono = bytes().vec();
        if (s0.stereo) {
            std::vector<int8_t> left(n);
            for (uint32_t i = 0; i < n; ++i) left[i] = mono[2 * size_t(i)];
            mono = std::move(left);
        }
        const uint32_t radius = std::max<uint32_t>(2, (wave_.viewEnd() - wave_.viewStart()) * 6 / DmaWave::kW);
        v = plugin::digiZeroCrossing(mono, std::min(v, n - 1), radius);
    }
    const bool push = handleArmed_;
    handleArmed_ = false;
    if (handle == DmaWave::kLoopStart) return setLoopStart(v, push);
    if (handle == DmaWave::kLoopEnd) return setLoopEnd(v, push);
    edit(
        [handle, v, n](DmaSlot& s) {
            const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, n);
            s.start = part.start;
            s.end = part.end;
            if (handle == DmaWave::kStart) s.start = std::min(v, part.end - 1);
            else s.end = std::clamp(v, part.start + 1, n);
            normalizeLoop(s, n);
        },
        push);
}

// Kept between the part's Start and the loop's end; stored as 0 when it falls on the part's Start.
void DmaWindow::setLoopStart(uint32_t v, bool push) {
    const uint32_t n = frames();
    if (n == 0) return;
    edit(
        [v, n](DmaSlot& s) {
            const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, n);
            const ymengine::SampleSpan lp = ymengine::loopSpan(part, s.loopStart, s.loopEnd);
            const uint32_t x = std::clamp(v, part.start, lp.end - 1);
            s.loopStart = x == part.start ? 0 : x;
        },
        push);
}

// Kept between the loop's start and the part's End; stored as 0 when it falls on the part's End.
void DmaWindow::setLoopEnd(uint32_t v, bool push) {
    const uint32_t n = frames();
    if (n == 0) return;
    edit(
        [v, n](DmaSlot& s) {
            const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, n);
            const ymengine::SampleSpan lp = ymengine::loopSpan(part, s.loopStart, s.loopEnd);
            const uint32_t x = std::clamp(v, lp.start + 1, part.end);
            s.loopEnd = x == part.end ? 0 : x;
        },
        push);
}

// Fade in and Invert as tools on the chosen channels; the filters at the slot's rate; Swap, Trim and Cut silence on
// the whole sample (Cut silence looks at the louder side of each frame).
void DmaWindow::moreTool(std::string_view name, double hz) {
    if (bytes().empty()) return;
    const DmaSlot& now = params().slots[size_t(sel_)];
    const double rate = ymengine::kDmaRateHz[now.rate];
    if (name == "fadein") return tool(plugin::DmaTool::FadeIn);
    if (name == "invert") return tool(plugin::DmaTool::Invert);
    if (name == "lowpass" || name == "highpass") {
        const unsigned ch = toolCh_;
        const auto t = name == "lowpass" ? plugin::DmaTool::LowPass : plugin::DmaTool::HighPass;
        return editBytes([ch, t, hz, rate](DmaSlot& s, std::vector<int8_t>& b) {
            plugin::dmaTool(b, s.stereo, ch, t, hz, rate);
        });
    }
    const std::string n(name);
    editBytes([n](DmaSlot& s, std::vector<int8_t>& b) {
        const auto frames = uint32_t(b.size() / (s.stereo ? 2 : 1));
        if (n == "swap") {
            if (s.stereo) plugin::dmaSwapSides(b);
        } else if (n == "trim") {
            const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, frames);
            cropSlot(s, b, part.start, part.end);
        } else if (n == "silence") {
            // The frames whose louder side passes the threshold.
            std::vector<int8_t> peak(frames);
            for (uint32_t f = 0; f < frames; ++f) {
                const int a = b[f * (s.stereo ? 2 : 1)];
                const int c = s.stereo ? b[2 * size_t(f) + 1] : a;
                peak[f] = std::abs(a) >= std::abs(c) ? int8_t(a) : int8_t(c);
            }
            const ymengine::SampleSpan sound = plugin::digiSoundSpan(peak);
            if (sound.size()) cropSlot(s, b, sound.start, sound.end);
        }
    });
}

int DmaWindow::advisedRate() const {
    const DmaSlot& s = params().slots[size_t(sel_)];
    return plugin::dmaAdvisedRate(bytes().span(), s.stereo, s.rate);
}

// Resampled whatever Resample says: the advice is about the bytes the sample takes.
void DmaWindow::setAdvisedRate() {
    if (bytes().empty()) return;
    const int k = advisedRate();
    if (k == params().slots[size_t(sel_)].rate) return;
    editBytes([k](DmaSlot& s, std::vector<int8_t>& b) { lowerRate(s, b, k); });
}

void DmaWindow::editAll(const std::function<void(plugin::NonParamState&)>& fn, std::function<void()> then) {
    // More memory taken asks first; the undo step keeps every slot as it is when the change is made.
    m_.confirmMemory(fn, [this, fn, then = std::move(then)] {
        UndoEntry e;
        e.kind = UndoEntry::Kind::Dma;
        e.index = -2;
        m_.host_.session().undo.push(m_.undoEntryLike(e));
        m_.host_.editExtras(fn);
        m_.pullExtras();
        if (then) then();
    });
}

// Settings, bytes and name into the window's clipboard.
void DmaWindow::copySlot() {
    if (bytes().empty()) return;
    clip_ = Clip{params().slots[size_t(sel_)], bytes(), m_.extras_.dmaNames[size_t(sel_)]};
    refresh();
}

// Into the chosen slot, after the memory check; one undo step with its bytes.
void DmaWindow::pasteSlot() {
    if (!clip_) return;
    const int k = sel_;
    const Clip c = *clip_;
    m_.confirmMemory(
        [k, c](plugin::NonParamState& s) {
            s.dma.slots[size_t(k)] = c.slot;
            s.dmaSamples[size_t(k)] = c.bytes;
            s.dmaNames[size_t(k)] = c.name;
        },
        [this, k, c] {
            pushUndo(k);
            m_.host_.editExtras([k, &c](plugin::NonParamState& s) {
                s.dma.slots[size_t(k)] = c.slot;
                s.dmaSamples[size_t(k)] = c.bytes;
                s.dmaNames[size_t(k)] = c.name;
            });
            m_.pullExtras();
        });
}

// Into the first empty slot after the chosen one, which becomes the chosen slot.
void DmaWindow::duplicateSlot() {
    const int k = sel_;
    if (bytes().empty()) return;
    int to = -1;
    for (int j = k + 1; j < count() && to < 0; ++j)
        if (m_.extras_.dmaSamples[size_t(j)].empty()) to = j;
    if (to < 0) return m_.showMessage("No empty slot after this one.", gemui::AlertIcon::Note);
    editAll([k, to](plugin::NonParamState& s) {
        s.dma.slots[size_t(to)] = s.dma.slots[size_t(k)];
        s.dmaSamples[size_t(to)] = s.dmaSamples[size_t(k)];
        s.dmaNames[size_t(to)] = s.dmaNames[size_t(k)];
    }, [this, to] {  // the copy is selected only once it exists
        sel_ = to;
        refresh();
    });
}

// A permutation that swaps a and b; permuteSlots makes the tracks and instruments follow.
void DmaWindow::swapSlots(int a, int b) {
    const int n = count();
    if (a == b || a < 0 || b < 0 || a >= n || b >= n) return;
    std::vector<int> order(static_cast<size_t>(ymengine::kDmaSlotsMax));
    for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    std::swap(order[size_t(a)], order[size_t(b)]);
    editAll([order, autos = autoSlots()](plugin::NonParamState& s) { permuteSlots(s, order, autos); });
}

std::vector<int> DmaWindow::autoSlots() const {
    std::vector<int> out(size_t(plugin::kTracks), -1);
    for (int t = 0; t < plugin::kTracks; ++t)
        if (plugin::effectiveGenerator(m_.values_, t) == ymengine::Generator::Dma &&
            m_.extras_.tracks[size_t(t)].patch.dmaSlot < 0)
            out[size_t(t)] = m_.dmaSlot(t);
    return out;
}

int DmaWindow::usage(int k) const {
    if (k < 0 || k >= ymengine::kDmaSlotsMax) return 0;
    return usages(m_.values_, m_.extras_)[size_t(k)];
}

// After a confirmation, empties every slot with a sample that no track or used instrument plays.
void DmaWindow::deleteUnused() {
    const std::vector<int> use = usages(m_.values_, m_.extras_);
    std::vector<int> unused;
    for (int k = 0; k < count(); ++k)
        if (!m_.extras_.dmaSamples[size_t(k)].empty() && use[size_t(k)] == 0) unused.push_back(k);
    if (unused.empty()) return m_.showMessage("Every slot with a sample is played.", gemui::AlertIcon::Note);
    confirm("Empty the " + std::to_string(unused.size()) + " slots that no track or instrument plays?", "Delete",
            [this, unused] {
                editAll([unused](plugin::NonParamState& s) {
                    for (int k : unused) {
                        s.dma.slots[size_t(k)] = DmaSlot{};
                        s.dmaSamples[size_t(k)] = plugin::SharedSamples<int8_t>{};
                        s.dmaNames[size_t(k)].clear();
                    }
                });
            });
}

// The used slots first in their order, the empty ones after; the chosen slot follows its sample.
void DmaWindow::compact() {
    std::vector<int> order;
    for (int k = 0; k < ymengine::kDmaSlotsMax; ++k)
        if (!m_.extras_.dmaSamples[size_t(k)].empty()) order.push_back(k);
    for (int k = 0; k < ymengine::kDmaSlotsMax; ++k)
        if (m_.extras_.dmaSamples[size_t(k)].empty()) order.push_back(k);
    bool moves = false;
    for (size_t i = 0; i < order.size(); ++i) moves = moves || order[i] != int(i);
    if (!moves) return;
    int now = sel_;
    for (size_t i = 0; i < order.size(); ++i)
        if (order[i] == sel_) now = int(i);
    editAll([order, autos = autoSlots()](plugin::NonParamState& s) { permuteSlots(s, order, autos); });
    sel_ = std::clamp(now, 0, count() - 1);
    refresh();
}

// One rate step at a time, the largest sample first, until the samples fit what the memory of the Atari leaves them;
// never below the lowest rate.
void DmaWindow::fitMemory() {
    const plugin::SteMemory mem = m_.memory();
    if (!mem.over()) return m_.showMessage("The samples already fit in the memory of the Atari.", gemui::AlertIcon::Note);
    const ymengine::VoiceMode mode = plugin::voiceMode(m_.values_);
    const bool ste = m_.ste();
    const auto nextHeap = std::make_unique<plugin::NonParamState>(m_.extras_);  // on the heap: about 251 KB each (review 22/11/2026, R17)
    plugin::NonParamState& next = *nextHeap;
    for (int round = 0; round < ymengine::kDmaSlotsMax * ymengine::kDmaRates; ++round) {
        if (!plugin::steMemory(next, mode, ste).over()) break;
        int big = -1;
        uint64_t most = 0;
        for (int k = 0; k < ymengine::kDmaSlotsMax; ++k) {
            const uint64_t b = plugin::dmaBytes(next, k);
            if (b > most && next.dma.slots[size_t(k)].rate > 0) {
                most = b;
                big = k;
            }
        }
        if (big < 0) break;
        DmaSlot& s = next.dma.slots[size_t(big)];
        std::vector<int8_t> b = next.dmaSamples[size_t(big)].vec();
        lowerRate(s, b, s.rate - 1);
        next.dmaSamples[size_t(big)] = std::move(b);
    }
    if (next.dma == m_.extras_.dma)
        return m_.showMessage("The DMA samples alone cannot make the samples fit.", gemui::AlertIcon::Note);
    if (plugin::steMemory(next, mode, ste).over())
        m_.showMessage("Even at the lowest rate, the samples do not all fit.", gemui::AlertIcon::Note);
    editAll([dma = next.dma, samples = next.dmaSamples](plugin::NonParamState& s) {
        s.dma = dma;
        s.dmaSamples = samples;
    });
}

// A WAV file of the bytes at the slot's rate, or the bytes as they are (signed 8-bit, interleaved in stereo).
void DmaWindow::exportSample(bool raw) {
    const plugin::SharedSamples<int8_t>& b = bytes();
    if (b.empty()) return;
    const DmaSlot& s = params().slots[size_t(sel_)];
    const std::string data = raw ? std::string(reinterpret_cast<const char*>(b.data()), b.size())
                                 : plugin::digiWav(b.span(), ymengine::kDmaRateHz[s.rate], s.stereo ? 2 : 1);
    const std::string& nm = m_.extras_.dmaNames[size_t(sel_)];
    Host::FileDialog d;
    d.title = raw ? "Export the sample as raw bytes" : "Export the sample as WAV";
    d.patterns = raw ? "*.raw;*.spl" : "*.wav";
    d.name = (nm.empty() ? "slot " + std::to_string(sel_ + 1) : nm) + (raw ? ".raw" : ".wav");
    m_.host_.chooseFileToSave(d, [this, data](const std::string& path) {
        if (path.empty()) return;
        if (!m_.host_.writeFile(path, data)) m_.showMessage("The file could not be written.");
    });
}

// One file: the usual load into the chosen slot; several: the slots from the chosen one, after one confirmation if
// some of them hold a sample.
void DmaWindow::loadSamples() {
    const int from = sel_;
    Host::FileDialog d;
    d.title = "Load a DMA sample into slot " + std::to_string(from + 1);
    d.patterns = m_.host_.audioFilePatterns() + ";*.raw;*.spl;*.sam";
    m_.host_.choosePaths(d, false, [this, from](const std::vector<std::string>& paths) {
        if (paths.empty()) return;
        if (paths.size() == 1) return m_.loadSampleFile(true, from, paths.front());
        // Several files: the slots that follow, as many as the project has.
        const int n = std::min(int(paths.size()), count() - from);
        int full = 0;
        for (int i = 0; i < n; ++i) full += m_.extras_.dmaSamples[size_t(from + i)].empty() ? 0 : 1;
        auto load = [this, from, n, paths] {
            for (int i = 0; i < n; ++i) m_.host_.loadDmaSample(from + i, paths[size_t(i)]);
        };
        if (full == 0) return load();
        confirm("Slots " + std::to_string(from + 1) + " to " + std::to_string(from + n) + ": " + std::to_string(full) +
                    " hold a sample. Replace them?",
                "Replace", load);
    });
}

void DmaWindow::moreMenu() {
    std::vector<MenuItem> items;
    auto item = [this](const std::string& label, std::string_view name, double hz = 0) {
        MenuItem m;
        m.label = label;
        m.pick = [this, n = std::string(name), hz] { moreTool(n, hz); };
        return m;
    };
    const DmaSlot& s = params().slots[size_t(sel_)];
    items.push_back(item("Fade in", "fadein"));
    MenuItem lp, hp;
    lp.label = "Low-pass";
    hp.label = "High-pass";
    const double nyquist = ymengine::kDmaRateHz[s.rate] / 2;
    for (int hz : kLowPassHz) {
        MenuItem m = item(std::to_string(hz) + " Hz", "lowpass", hz);
        m.disabled = hz >= nyquist;
        if (m.disabled) m.why = "Above half the rate";
        lp.sub.push_back(std::move(m));
    }
    for (int hz : kHighPassHz) hp.sub.push_back(item(std::to_string(hz) + " Hz", "highpass", hz));
    items.push_back(std::move(lp));
    items.push_back(std::move(hp));
    items.push_back(item("Invert phase", "invert"));
    MenuItem sw = item("Swap L and R", "swap");
    sw.disabled = !s.stereo;
    if (sw.disabled) sw.why = "A mono sample";
    items.push_back(std::move(sw));
    items.push_back(MenuItem::separatorItem());
    items.push_back(item("Trim to Start-End", "trim"));
    items.push_back(item("Cut silence", "silence"));
    m_.popup(more_, std::move(items), gemui::kNoMarks);
}

void DmaWindow::slotMenu() {
    const bool has = !bytes().empty();
    const int k = sel_;
    std::vector<MenuItem> items;
    auto item = [](const std::string& label, std::function<void()> pick, bool off = false, std::string why = {}) {
        MenuItem m;
        m.label = label;
        m.pick = std::move(pick);
        m.disabled = off;
        if (off) m.why = std::move(why);
        return m;
    };
    auto moveTo = [this, k](int to) {
        swapSlots(k, to);
        sel_ = to;
        refresh();
    };
    items.push_back(item("Copy", [this] { copySlot(); }, !has, "This slot is empty"));
    items.push_back(item("Paste", [this] { pasteSlot(); }, !clip_, "Nothing copied yet"));
    items.push_back(item("Duplicate", [this] { duplicateSlot(); }, !has, "This slot is empty"));
    items.push_back(item("Move before", [moveTo, k] { moveTo(k - 1); }, k == 0, "The first slot"));
    items.push_back(item("Move after", [moveTo, k] { moveTo(k + 1); }, k + 1 >= count(), "The last slot"));
    items.push_back(MenuItem::separatorItem());
    items.push_back(item("Delete unused...", [this] { deleteUnused(); }));
    items.push_back(item("Compact", [this] { compact(); }));
    items.push_back(item("Fit memory", [this] { fitMemory(); }, !m_.memory().over(),
                         "The samples fit in the memory of the Atari"));
    items.push_back(MenuItem::separatorItem());
    items.push_back(item("Export WAV...", [this] { exportSample(false); }, !has, "This slot is empty"));
    items.push_back(item("Export raw bytes...", [this] { exportSample(true); }, !has, "This slot is empty"));
    m_.popup(slotBtn_, std::move(items), gemui::kNoMarks);
}

std::vector<DigiList::Row> DmaWindow::listRows() const {
    const std::vector<int> use = usages(m_.values_, m_.extras_);
    const plugin::SteMemory mem = m_.memory();
    std::vector<DigiList::Row> rows;
    for (int k = 0; k < count(); ++k) {
        const DmaSlot& s = params().slots[size_t(k)];
        DigiList::Row r;
        r.slot = k;
        r.name = m_.extras_.dmaNames[size_t(k)];
        r.stereo = s.stereo;
        r.values = uint32_t(m_.extras_.dmaSamples[size_t(k)].size() / (s.stereo ? 2 : 1));
        r.rate = ymengine::kDmaRateHz[s.rate];
        r.bytes = m_.extras_.dmaSamples[size_t(k)].size();
        r.used = use[size_t(k)];
        r.muted = mem.dmaMuted[size_t(k)];
        rows.push_back(std::move(r));
    }
    const std::string sort = m_.host_.preference("dmaListSort", "num");
    const bool down = !sort.empty() && sort[0] == '-';
    const std::string key = down ? sort.substr(1) : sort;
    // Empty slots after the others whatever the sort, by number; ties by number.
    auto less = [&key](const DigiList::Row& a, const DigiList::Row& b) {
        if (key == "name") return a.name < b.name;
        if (key == "len") return a.values / std::max(a.rate, 1.0) < b.values / std::max(b.rate, 1.0);
        if (key == "rate") return a.rate < b.rate;
        if (key == "fmt") return a.stereo < b.stereo;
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

int DmaWindow::count() const noexcept { return plugin::slotCount(m_.extras_, plugin::SlotKind::Dma); }

void DmaWindow::showSlot(int slot) {
    sel_ = std::clamp(slot, 0, count() - 1);
    show();
}

void DmaWindow::show() {
    open();
    refresh();
    m_.syncWindowButtons();
}

bool DmaWindow::looping() const noexcept { return previewing_ == sel_ && params().slots[size_t(sel_)].loop; }

void DmaWindow::stopPreview() {
    if (previewing_ < 0) return;
    m_.host_.seqCommand(Host::SeqCommand::DmaPreview, previewing_, 1);
    previewing_ = -1;
    play_.setOn(false);
}

// Play stays lit while the engine reports a looping preview of the chosen slot.
void DmaWindow::refreshEngineStatus(const plugin::EngineStatus& t) {
    if (t.dmaPreview == previewing_) return;
    previewing_ = t.dmaPreview;
    if (isOpen()) play_.setOn(looping());
}

// Every control from the chosen slot; a held slider and a field being typed keep what the user is doing.
void DmaWindow::refresh() {
    if (!isOpen()) return;
    const bool steOn = ste();
    const DmaSlot& s = params().slots[size_t(sel_)];
    const plugin::SharedSamples<int8_t>& b = bytes();
    const int steCount = plugin::steCount(m_.values());
    const plugin::SampleMix mix = m_.mode3() ? plugin::sampleMix(m_.values()) : plugin::SampleMix::Off;
    std::string text = steOn ? "Computer: STE, any track can use the DMA type." : "Computer: ST. The DMA sound needs the STE.";
    if (m_.mode3()) {
        // 3 channels: four tracks per chip (A, B, C and the Digidrum track), each STE its DMA track after them:
        // track 5 with one; with Sample Mix, chip 1's eight sample tracks, 5 to 12.
        const ymengine::VoiceMode mode = plugin::voiceMode(m_.values());
        const int ste = plugin::steMachine(m_.values());
        const int first = ymengine::chipTrack(mode, ste, std::max(0, ymengine::steChip(mode, ste, 0)), 4) + 1;
        const std::string a = std::to_string(first), z = std::to_string(first + 7);
        if (mix == plugin::SampleMix::Ym)
            text = "Sample Mix YM: sample tracks " + a + " to " + z + ", mixed and played by the YM.";
        else if (mix == plugin::SampleMix::Dma) text = "Computer: STE, sample tracks " + a + " to " + z + ".";
        else if (steCount > 1) text = "Computer: " + std::to_string(steCount) + " STE, one DMA track each.";
        else if (steOn) text = "Computer: STE, DMA track " + a + ".";
    }
    status_.setText(text);
    useSte_.setVisible(!steOn && mix != plugin::SampleMix::Ym);

    const bool latin = m_.host_.prefOn("noteNames", false);
    const auto names = latin ? ymseq::NoteNames::Latin : ymseq::NoteNames::English;
    // The page of the chosen slot: its eight slots, one past the memory of the Atari crossed out (silent).
    const plugin::SteMemory mem = m_.memory();
    const int slots = count();
    sel_ = std::min(sel_, slots - 1);  // a count lowered in Settings
    const int page = sel_ / 8, last = (slots - 1) / 8;
    const std::vector<int> use = usages(m_.values_, m_.extras_);  // 
    for (int j = 0; j < 8; ++j) {
        const int k = page * 8 + j;
        Button& sb = slots_[size_t(j)];
        sb.setVisible(k < slots);
        if (k >= slots) continue;
        sb.setText(std::to_string(k + 1));
        sb.setOn(k == sel_);
        sb.setCrossed(mem.dmaMuted[size_t(k)]);
        const size_t n = m_.extras_.dmaSamples[size_t(k)].size();
        sb.setMarked(n > 0);  // a sample in the slot
        const std::string& nm = m_.extras_.dmaNames[size_t(k)];
        sb.setTip("Slot " + std::to_string(k + 1) + (nm.empty() ? "" : " \"" + nm + "\"") + ": " +
                  (n ? std::to_string(n) + " bytes" : "empty") +  // the name too
                  (n ? ", played by " + std::to_string(use[size_t(k)]) : std::string()) +  // 
                  (mem.dmaMuted[size_t(k)] ? ", silent: past the memory of the Atari" : ""));
    }
    prev_.setEnabled(page > 0);
    next_.setEnabled(page < last);
    // The memory in the 3-channel modes only (Indus, 30/10/2026 02:47): none limits the others.
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labMemory_, &gauge_, &memText_})
        w->setVisible(mem.limited);
    gauge_.set(mem.used, mem.total, mem.budget, mem.limited);
    {  // each slot's bytes, the Digidrums' first as they are counted
        std::vector<uint64_t> bytes;
        std::vector<std::string> tips;
        int chosen = -1;
        for (int i = 0; i < ymengine::kDigidrumSlotsMax; ++i) {
            const uint64_t b = plugin::digidrumBytes(m_.extras_, i);
            if (!b) continue;
            bytes.push_back(b);
            const std::string& nm = m_.extras_.digiSlots[size_t(i)].name;
            tips.push_back("Digidrum " + std::to_string(i + 1) + (nm.empty() ? "" : " \"" + nm + "\"") + ": " +
                           std::to_string(b) + " bytes");
        }
        for (int i = 0; i < ymengine::kDmaSlotsMax && steOn; ++i) {
            const uint64_t b = plugin::dmaBytes(m_.extras_, i);
            if (!b) continue;
            if (i == sel_) chosen = int(bytes.size());
            bytes.push_back(b);
            const std::string& nm = m_.extras_.dmaNames[size_t(i)];
            tips.push_back("Slot " + std::to_string(i + 1) + (nm.empty() ? "" : " \"" + nm + "\"") + ": " +
                           std::to_string(b) + " bytes");
        }
        gauge_.setSegments(std::move(bytes), std::move(tips), chosen);
    }
    memText_.setText(m_.memoryText());
    memText_.setColor(mem.over() ? colors::kClip : colors::kBlack);
    // The name, unless it is being typed.
    const std::string& name = m_.extras_.dmaNames[size_t(sel_)];
    if (m_.desk_.keyFocus() != &name_) {
        name_.setText(name);
        nameSlot_ = sel_;
    }
    const uint32_t n = frames();
    const ymengine::SampleSpan part = ymengine::sampleSpan(s.start, s.end, n);
    wave_.setSample(sel_, b, ymengine::kDmaRateHz[s.rate], s.stereo, s.loop, part.start, part.end, name);
    const ymengine::SampleSpan lp = ymengine::loopSpan(part, s.loopStart, s.loopEnd);  // 
    wave_.setLoopPart(lp.start, lp.end);
    // Start runs over the frames (0 to frames - 1), End over the positions after them (1 to frames); the ranges keep
    // at least one step for an empty slot. They set the part played with or without Loop (Indus, 26/10/2026).
    const bool has = n > 0;
    start_.setRange(0, std::max(1.0, double(n) - 1), 1);
    end_.setRange(std::min(1.0, double(n)), std::max(1.0, double(n)), 1);
    if (m_.dragging_ != &start_) start_.setValue(part.start);
    if (m_.dragging_ != &end_) end_.setValue(part.end);
    if (!startv_.editing()) startv_.setText(std::to_string(part.start));
    if (!endv_.editing()) endv_.setText(std::to_string(part.end));
    for (gemui::Slider* sl : {&start_, &end_}) sl->setEnabled(has);
    for (gemui::Label* l : {&labStart_, &labEnd_}) l->setDim(!has);
    for (gemui::ValueField* f : {&startv_, &endv_}) f->setDim(!has);
    for (int k = 0; k < ymengine::kDmaRates; ++k) rates_[size_t(k)].setOn(k == s.rate);
    resample_.setOn(m_.host_.prefOn("dmaResample", false));
    loop_.setOn(s.loop);
    play_.setOn(looping());
    if (m_.dragging_ != &root_) root_.setValue(s.root);
    if (!rootv_.editing()) rootv_.setText(ymseq::absNoteName(s.root, names));
    if (m_.dragging_ != &fine_) fine_.setValue(s.cents);
    if (!finev_.editing()) {
        const int c = int(std::lround(s.cents));
        finev_.setText((c > 0 ? "+" : "") + std::to_string(c) + " ct");
    }
    for (Button* t : {&play_, &clear_, &normalize_, &reverse_, &fade_, &sign_, &gainDown_, &gainUp_})
        t->setEnabled(!b.empty());
    chanL_.setOn(toolCh_ & 1u);
    chanR_.setOn(toolCh_ & 2u);
    for (Button* c : {&chanL_, &chanR_}) c->setEnabled(s.stereo && !b.empty());
    // the loop of its own, the view, the menus, the list.
    if (!loopStartV_.editing()) loopStartV_.setText(std::to_string(lp.start));
    if (!loopEndV_.editing()) loopEndV_.setText(std::to_string(lp.end));
    for (gemui::ValueField* f : {&loopStartV_, &loopEndV_}) f->setDim(!has || !s.loop);
    for (gemui::Label* l : {&labLoopStart_, &labLoopEnd_}) l->setDim(!has || !s.loop);
    wholeLoop_.setEnabled(has && (s.loopStart || s.loopEnd));
    zero_.setOn(snapZero());
    tone_.setOn(toneOn());
    for (Button* t : {&zoomOut_, &zoomIn_, &zoomAll_, &more_, &advised_}) t->setEnabled(has);
    labView_.setDim(!has);
    listBtn_.setOn(listShown());
    listView_.setVisible(listShown());
    if (listShown()) listView_.set(listRows(), sel_, m_.host_.preference("dmaListSort", "num"));
    if (has) {
        const int adv = advisedRate();
        advised_.setEnabled(adv < s.rate);
        advised_.setTip("Resample this slot to the lowest rate that keeps its sound: " +
                        gemui::formatDecimal("%.0f Hz", ymengine::kDmaRateHz[size_t(adv)]));
    }
    layout();
}

// ------------------------------------------------------------------------------------------- layout

// The status line, the notes and a rule across the window, then two columns side by side as in the Digidrums window:
// the slot settings (col1 px wide) and the sample (col2); the window takes the height of the taller column. Rows are
// flexRow lines without wrapping.
void DmaWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x = ox + 14;  // content (border 2, margin 4, padding 8)
    auto btn = [](Button& b) { return FlexItem{&b, b.naturalWidth(), double(b.naturalHeight())}; };
    auto lab = [](gemui::Label& l, double w = 0) { return FlexItem{&l, w > 0 ? w : l.naturalWidth(), 16}; };
    auto sld = [](gemui::Slider& s, double w) { return FlexItem{&s, w, 16}; };

    // Slot column: its labels as wide as the widest of them in the interface language, the column wider
    // by what they add to the English ones.
    const double lw = std::max({labSlot_.naturalWidth(), labName_.naturalWidth(), labRate_.naturalWidth(),
                                labRoot_.naturalWidth(), labFine_.naturalWidth(), labMemory_.naturalWidth()});
    double englishLw = 0;
    {
        const gemui::RawText raw;
        englishLw = Font::width("Name", 14);
    }
    const double col1 = 262 + std::max(0.0, lw - englishLw), col2 = 360;
    const double x2 = x + col1 + 24;
    std::vector<FlexItem> head = {lab(status_)};
    if (useSte_.visible()) head.push_back(btn(useSte_));
    double headW = 0;
    for (const FlexItem& f : head) headW += f.width;
    headW += kGap * double(head.size() - 1);
    const double contentW = std::max({col1 + 24 + col2, headW, hint_.naturalWidth(), hint2_.naturalWidth()});

    double y = oy + 32 + kPad;  // below the frame (6) and the title bar (26)
    y += flexRow(x, y, contentW, head, kGap, false) + 6;
    hint_.setBox({x, y, hint_.naturalWidth(), 12});
    y += 12;
    hint2_.setBox({x, y, hint2_.naturalWidth(), 12});
    y += 12 + 8;
    sep_.setBox({x - kPad, y, contentW + 2 * kPad, 2});
    y += 2 + 8;
    // Across the window, as in the Digidrums window: the page of eight slots between its arrows; the memory
    // the samples take and its gauge in the 3-channel modes.
    y += placeSlotRows({labSlot_, prev_, slotPtrs(), next_, labMemory_, gauge_, memText_}, x, y, contentW, lw);

    // On the model of the Digidrums window (Indus, 26/10/2026). Slot column: labels as wide as the widest of
    // them, the name, the four rates and the root note. Sample column: its label, with Load, Play and
    // Clear flush right on the same line; the 360 × 72 drawing; Loop, Start and End, End's slider under Start's;
    // format and tools.
    const double y0 = y;
    double y1 = y0;
    const double nameW = std::round(Font::advance(name_.px())) * double(plugin::kDigidrumNameMax);
    std::vector<FlexItem> nm = {lab(labName_, lw), {&name_, nameW, 16}};
    y1 += flexRow(x, y1, col1, nm, kGap, false) + 10;
    std::vector<FlexItem> rt = {lab(labRate_, lw)};
    for (auto& b : rates_) rt.push_back(btn(b));
    y1 += flexRow(x, y1, col1, rt, 4, false) + 4;
    // Under the rates; Resample a check box, its name clickable.
    std::vector<FlexItem> rs = {lab(labResampleX_), btn(resample_), btn(advised_)};
    rs[2].marginLeft = 8;
    rs.front().marginLeft = lw + 4;
    y1 += flexRow(x, y1, col1, rs, 4, false) + 6;
    std::vector<FlexItem> rr = {lab(labRoot_, lw), sld(root_, 134), {&rootv_, Font::width("C#10", 14), 16}};
    y1 += flexRow(x, y1, col1, rr, kGap, false) + 6;
    std::vector<FlexItem> fn = {lab(labFine_, lw), sld(fine_, 134), {&finev_, Font::width("+100 ct", 14), 16}};
    y1 += flexRow(x, y1, col1, fn, kGap, false) + 10;
    std::vector<FlexItem> bk = {btn(banksBtn_), btn(slotBtn_), btn(listBtn_)};  // 
    y1 += flexRow(x, y1, col1, bk, kGap, false);

    double y2 = y0;
    labSample_.setBox({x2, y2 + 2, labSample_.naturalWidth(), 16});
    // The buttons' padding cut, a pixel a side at a time, when a translation of Sample reaches them ("Échantillon").
    auto ioWidth = [&] {
        return load_.naturalWidth() + play_.naturalWidth() + tone_.naturalWidth() + clear_.naturalWidth() + 12;
    };
    for (Button* b : {&load_, &play_, &tone_, &clear_}) b->setPadCut(0);
    for (int cut = 1; cut <= 6 && labSample_.naturalWidth() + 8 > col2 - ioWidth(); ++cut)
        for (Button* b : {&load_, &play_, &tone_, &clear_}) b->setPadCut(cut);
    std::vector<FlexItem> io = {btn(load_), btn(play_), btn(tone_), btn(clear_)};  // Tone
    const double ioW = ioWidth();
    y2 += flexRow(x2 + col2 - ioW, y2, ioW, io, 4, false) + 6;
    wave_.setBox({x2, y2, col2, 72});
    y2 += 72 + 6;
    // The view of the drawing.
    std::vector<FlexItem> vw2 = {lab(labView_), btn(zoomOut_), btn(zoomIn_), btn(zoomAll_), lab(labZeroX_), btn(zero_)};
    vw2[4].marginLeft = 8;
    y2 += flexRow(x2, y2, col2, vw2, 4, false) + 8;
    const double lw2 = std::max(labFormat_.naturalWidth(), labTools_.naturalWidth());
    const double vw = Font::width("0000000", 14);  // typed frames: 4 MB of memory at most in the 3-channel modes
    std::vector<FlexItem> lp = {lab(labLoopX_), btn(loop_), lab(labStart_), sld(start_, 104), {&startv_, vw, 16}};
    lp[2].marginLeft = 8;
    y2 += flexRow(x2, y2, col2, lp, kGap, false) + 6;
    std::vector<FlexItem> le = {lab(labEnd_), sld(end_, 104), {&endv_, vw, 16}};
    le.front().marginLeft = labLoopX_.naturalWidth() + 4 + loop_.naturalWidth() + 8 + labStart_.naturalWidth() -
                            labEnd_.naturalWidth();
    y2 += flexRow(x2, y2, col2, le, kGap, false) + 6;
    // The loop of its own, its fields as wide as Start's.
    std::vector<FlexItem> ll = {lab(labLoopStart_), {&loopStartV_, vw, 16}, lab(labLoopEnd_), {&loopEndV_, vw, 16},
                                btn(wholeLoop_)};
    // Whole at the right of the next row when a translation leaves it no room on this one ("Entière").
    double llW = 4 * kGap;
    for (const FlexItem& f : ll) llW += f.width + f.marginLeft;
    const bool wholeBelow = llW > col2;
    if (wholeBelow) ll.pop_back();
    y2 += flexRow(x2, y2, col2, ll, kGap, false) + 10;
    format_.setText(params().slots[size_t(sel_)].stereo ? "Stereo" : "Mono");
    format_.setMinWidth(std::max(format_.widthFor("Mono"), format_.widthFor("Stereo")));
    std::vector<FlexItem> fm = {lab(labFormat_, lw2), btn(format_)};
    if (wholeBelow) {
        const double ww = wholeLoop_.naturalWidth();
        std::vector<FlexItem> wh = {btn(wholeLoop_)};
        flexRow(x2 + col2 - ww, y2, ww, wh, 4, false);
    }
    y2 += flexRow(x2, y2, col2, fm, 4, false) + 6;
    std::vector<FlexItem> tl = {lab(labTools_, lw2), btn(normalize_), btn(reverse_), btn(fade_)};
    y2 += flexRow(x2, y2, col2, tl, 4, false) + 6;
    // Sign and Gain under them; L and R flush right.
    std::vector<FlexItem> gn = {btn(sign_), btn(gainDown_), btn(gainUp_), btn(more_)};  // More
    gn.front().marginLeft = lw2 + 4;
    const double gnH = flexRow(x2, y2, col2, gn, 4, false);
    std::vector<FlexItem> ch = {btn(chanL_), btn(chanR_)};
    const double chW = chanL_.naturalWidth() + chanR_.naturalWidth() + 4;
    // L and R under the row when a translation leaves them no room at its right ("Mehr", "Mais").
    double gnW = lw2 + 4 + 3 * 4;
    for (const Button* b : {&sign_, &gainDown_, &gainUp_, &more_}) gnW += b->naturalWidth();
    if (gnW + 8 > col2 - chW) y2 += gnH + 6;
    y2 += flexRow(x2 + col2 - chW, y2, chW, ch, 4, false);
    y = std::max(y1, y2);
    // The list of the slots across the window.
    const double listW = std::max(contentW, double(listView_.width()));
    if (listView_.visible()) {
        y += 10;
        listView_.setBox({x, y, listW, double(DigiList::kHeight)});
        y += DigiList::kHeight;
    }

    // Window: content, padding of 8, border and margin (6 on each side); placed again only when its size changes.
    const double w = (listView_.visible() ? listW : contentW) + 2 * kPad + 12;
    const double h = y + kPad + 6 - oy;
    if (std::abs(h - box().h) > 0.01 || std::abs(w - box().w) > 0.01) place({ox, oy, w, h});
    repaint();
}

std::optional<Rect> DmaWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "dmaWin") return bounds();
    // Index k of an id written `prefix` then one digit k below n; -1 otherwise.
    auto digit = [&](std::string_view prefix, int n) -> int {
        if (id.size() != prefix.size() + 1 || id.substr(0, prefix.size()) != prefix) return -1;
        const int k = id.back() - '0';
        return k >= 0 && k < n ? k : -1;
    };
    if (const int k = digit("dmaSlot", int(slots_.size())); k >= 0)
        return slots_[size_t(k)].visible() ? std::optional<Rect>(slots_[size_t(k)].bounds()) : std::nullopt;
    if (const int k = digit("dmaRate", ymengine::kDmaRates); k >= 0) return rates_[size_t(k)].bounds();
    struct Named {
        std::string_view id;
        const gemui::Widget* w;
    };
    const Named named[] = {{"dmaUseSte", &useSte_},     {"dmaWave", &wave_},     {"dmaLoad", &load_},
                           {"dmaName", &name_},
                           {"dmaPlay", &play_},         {"dmaClear", &clear_},   {"dmaFormat", &format_},
                           {"dmaLoop", &loop_},         {"dmaRoot", &root_},
                           {"dmaRootV", &rootv_},       {"dmaSign", &sign_},     {"dmaGainDown", &gainDown_},
                           {"dmaGainUp", &gainUp_},     {"dmaStart", &start_},   {"dmaEnd", &end_},
                           {"dmaStartV", &startv_},     {"dmaEndV", &endv_},     {"dmaNormalize", &normalize_},
                           {"dmaReverse", &reverse_},   {"dmaFade", &fade_},     {"dmaChanL", &chanL_},
                           {"dmaChanR", &chanR_},       {"dmaResample", &resample_},
                           {"dmaFine", &fine_},         {"dmaFineV", &finev_},   {"dmaBanks", &banksBtn_},
                           {"dmaPrev", &prev_},         {"dmaNext", &next_},     {"dmaMemory", &memText_},
                           {"dmaGauge", &gauge_},       {"dmaMore", &more_},     {"dmaSlotMenu", &slotBtn_},
                           {"dmaList", &listBtn_},      {"dmaAdvised", &advised_}, {"dmaTone", &tone_},
                           {"dmaZoomOut", &zoomOut_},   {"dmaZoomIn", &zoomIn_}, {"dmaZoomAll", &zoomAll_},
                           {"dmaZero", &zero_},         {"dmaLoopStartV", &loopStartV_},
                           {"dmaLoopEndV", &loopEndV_}, {"dmaWhole", &wholeLoop_}, {"dmaListView", &listView_}};
    for (const Named& n : named)
        if (id == n.id) return n.w->visible() ? std::optional<Rect>(n.w->bounds()) : std::nullopt;
    return std::nullopt;
}

const gemui::Slider* DmaWindow::slider(std::string_view id) const noexcept {
    if (id == "dmaRoot") return &root_;
    if (id == "dmaFine") return &fine_;
    if (id == "dmaStart") return &start_;
    if (id == "dmaEnd") return &end_;
    return nullptr;
}

}  // namespace stym::pluginui
