// STYM2149 — pluginui: elements specific to the main window (oscilloscope, register monitor, voice LEDs, keyboard,
// pads, ADSR curve, Digidrum waveform, SID wave, rule, memory gauge, paragraph)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Each one reproduces an element of the prototype (CSS and canvas drawing), named at the head of its class. The
// prototype's canvases are drawn smoothed; here, without anti-aliasing (STYM2149_SPEC.md §6.1): Bresenham lines, same
// coordinates and same rounding.
// The CSS selector or canvas id at the head of a class comment (".kbd", "canvas#scope", "#volmenu"...) and the
// function names in parentheses (drawScope, buildKbd...) name the element of the HTML prototype it reproduces; the
// prototype is not part of this repository, so each comment also says what the element looks like and does.
// Every widget here lives on the message thread (gemui is single-threaded): setters are called from the window's tick
// with values read from the Host and the EngineStatus, and repaint only when what is shown changes.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Scroll.h"
#include "gemui/Widget.h"
#include "plugincore/EngineStatus.h"
#include "ymengine/Params.h"

namespace stym::pluginui {

class Host;

// Settings > Color mode (preference `look`): "st", Monochrome, the ST's GEM on the black and white
// desktop; "falcon", Color, the Falcon's colour GEM on the cyan desktop of TOS 4. kColorModeDefault when it was never set.
inline constexpr std::string_view kColorModeDefault = "st";
bool colorMode(const Host& host);  // true in Color
// The theme of the Color mode made the current one; true when it changed. The instrument, the Synth and the Player
// apply it.
bool applyLookPreference(const Host& host);

// The palette of the track colours: index 1 to plugin::kTrackColors, mid tones under black text; 0 none.
gemui::Color trackColor(int index) noexcept;
const char* trackColorName(int index) noexcept;  // its English name for the colour menu; "None" for 0

// The coloured level of the Color look inside `in` (fill and hold in %, from the left or the bottom): on a dark ground,
// green, yellow past 70 %, red past 90 %; the held peak 2 px, red past 90 % or when it clips. The Tracker's and the
// Sequencer's VU meters, and the Mixer's in Color (Indus, 18/11/2026 05:24).
void paintColourLevel(gemui::Painter& p, gemui::Rect in, double fill, double hold, bool clip, bool vertical);

// The largest window size read back from the preferences, in pixels: a value written by hand or damaged no
// longer asks for a window of millions of pixels.
inline constexpr int kPrefSizeMax = 16384;
// A window's size kept in preference `key`: the two numbers on either side of `sep` ("W×H": 'x'; the
// Piano Roll's "W+H": '+'), read with atoi, each window clamping them itself; nullopt without the separator.
std::optional<std::pair<int, int>> sizePreference(const Host& host, std::string_view key, char sep,
                                                  std::string_view fallback = "");

// A track's volume slider (the Session's Level row; the Tracker and the Sequencer window): the GEM
// slider's dots in a 2 px frame, the thumb inside it as high as the track; pct 0 to 100 as the Mixer's fader.
void paintLevelSlider(gemui::Painter& p, const gemui::Rect& tr, int pct);
// The value under x of the slider drawn in tr: the thumb's centre there, 0 at the left, 100 at the right.
int levelSliderValue(const gemui::Rect& tr, int x) noexcept;
// The same over a range of whole values (the BPM and TK sliders): lo at the left, hi at the right.
int levelSliderValue(const gemui::Rect& tr, int x, int lo, int hi) noexcept;

// A small VU meter per track, the Tracker's under its track buttons and the Sequencer window's beside
// M and S: as the Mixer's (vuPct), the held peak falling 50 % per second; in Color green, yellow past 70 %, red past
// 90 % and when the track clips, in Mono black.
struct TrackVu {
    std::array<double, plugin::kTracks> level{}, hold{};  // per track, in percent of the bar (MixerWindow::vuPct)
    std::array<bool, plugin::kTracks> clip{};             // the track's peak reached full scale in the last status
    uint64_t serial = 0;  // EngineStatus::serial last read: the hold falls by the statuses since (30 a second)
    // From the engine's status; true when a meter moved.
    bool update(const plugin::EngineStatus& t);
    void reset() noexcept { *this = {}; }
    // Track t's meter in bar (its frame included): from the left, or from the bottom when vertical.
    void paint(gemui::Painter& p, gemui::Rect bar, int t, bool vertical) const;
};

// The 2 px outline of the oscilloscopes and spectrum analysers in the Color look (Indus, 19/11/2026 05:11): the
// engraved rule between the sequencer's tracks (a dark line over a light one) drawn along each edge, inside r.
void engravedFrame(gemui::Painter& p, const gemui::Rect& r) noexcept;
// The phosphor screen of the oscilloscopes in the Color look (the track's Scope window too).
inline constexpr gemui::Color kPhosphorScreen = gemui::rgb(0x0A, 0x0E, 0x0A);
inline constexpr gemui::Color kPhosphorHalo = gemui::rgb(0x12, 0x3A, 0x10);  // outer glow, ±2 px
inline constexpr gemui::Color kPhosphorGlow = gemui::rgb(0x2C, 0x8A, 0x1C);  // inner glow, ±1 px
inline constexpr gemui::Color kPhosphorCore = gemui::rgb(0xA8, 0xFF, 0x48);  // the beam
// The dotted marks of the screen: brighter than the halo, which hid them (Indus, 02/12/2026); lighter still,
// and the marks of the spectrum analyser's segments too (Indus, 03/12/2026: « éclaircir un peu la grille de
// l'oscilloscope en color et appliquer la même pour l'analyseur de spectre »; 3C8C30 before).
inline constexpr gemui::Color kPhosphorMark = gemui::rgb(0x58, 0xB4, 0x44);

// Working image of a prototype canvas (canvas size), enlarged or reduced with nearest-neighbour scaling into its
// display box (image-rendering:pixelated). Owned by the widget that draws into it; pixels and fills outside the
// canvas are dropped.
// The name of a switch shown as a check box: a click on it as on the box, while the box is enabled. Its
// tooltip is the box's.
class SwitchLabel : public gemui::Label {
public:
    using gemui::Label::Label;
    std::function<void()> onClick;
    // The box it names: a click toggles it (its onClick, read at the click), the tooltip follows it on refresh.
    void bind(gemui::Button& box) {
        box_ = &box;
        onClick = [this] {
            if (box_->enabled() && box_->onClick) box_->onClick();
        };
    }
    // Dimmed and with the box's tooltip, the box's state of the moment; visible with it.
    void follow() {
        if (!box_) return;
        setDim(!box_->enabled());
        setTip(box_->tip());
        setVisible(box_->visible());
    }
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override {
        if (e.button == gemui::MouseButton::Left && onClick) onClick();
    }

private:
    gemui::Button* box_ = nullptr;
};

class Canvas {
public:
    Canvas(int w, int h);  // white
    int width() const noexcept { return w_; }
    int height() const noexcept { return h_; }
    void clear(gemui::Color c);  // the whole canvas in c
    // One pixel, and a rectangle clipped to the canvas, in canvas coordinates (top-left 0, 0).
    void pixel(int x, int y, gemui::Color c) noexcept;
    void fill(int x, int y, int w, int h, gemui::Color c) noexcept;
    // Bresenham line between two pixels.
    void line(int x0, int y0, int x1, int y1, gemui::Color c) noexcept;
    // 2 px line centred on the path (lineWidth 2 of the canvas): a 2 × 2 square whose top-left corner is at
    // (x - 1, y - 1), at each pixel of the Bresenham line.
    void line2(int x0, int y0, int x1, int y1, gemui::Color c) noexcept;
    // Text in the GEM font, baseline at y: monospaced, px the font size, face the system (8×8/8×16) or small (6×6)
    // font.
    void text(std::string_view s, double x, int baseline, int px, gemui::Color c,
              gemui::Face face = gemui::Face::kSystem);
    // Copy into r with nearest-neighbour scaling (centre of the destination pixel mapped back into the canvas).
    void blit(gemui::Painter& p, const gemui::Rect& r) const;
    gemui::Color at(int x, int y) const noexcept { return px_[size_t(y * w_ + x)]; }  // no bounds check (tests)
    bool operator==(const Canvas&) const = default;  // the same size and pixels: nothing to repaint

private:
    int w_, h_;
    std::vector<gemui::Color> px_;  // row-major, w_ × h_
};

// The oscilloscope of the main window and of the Player view (the prototype's canvas#scope): 920 × 90 inside a 2 px
// line, stretched to 940 × 86 with nearest-neighbour scaling (a narrower box keeps the 24 px between the box and its
// canvas). 2 px black line: rising edge searched in the first half of the samples, then at most 1024 samples across the
// width, y = 45 - v × gain × 40.5 (drawScope of the prototype, gain 1). The whole trace stays inside its frame,
// kMargin px of white between the frame and its highest and lowest points: a louder trace is drawn smaller, all of it
// at the same scale (Indus, 03/11/2026 02:32). A stereo source (Indus, 29/10/2026 10:54): the left
// channel in the left half, the right one in the right half, each with its own rising edge and its own 2 px frame,
// kSplitGap px of white between the two frames (Indus, 29/10/2026 14:37 and 15:37), and "L" / "R" at their top
// left; Merge draws (left + right) / 2 across the width instead.
class Scope : public gemui::Widget {
public:
    // Gains of the trace: a single voice at volume 15, at the track's default level and velocity (75 %, 100),
    // reaches 90 % of the half height: 0.287 on the main output (Master 70 %), 0.591 on a track's oscilloscope; a
    // louder one is scaled down to fit. The prototype's gain was 1.
    static constexpr double kMainGain = 3.5, kTrackGain = 1.7;
    // Canvas rows of white between the frame and the trace, above and below: 2 or 3 px on screen once the
    // 90 rows are drawn in 86.
    static constexpr int kMargin = 3;
    // Largest distance of the trace from the centre line, in canvas pixels: the 2 px pen covers rows y − 1 and y,
    // from row kMargin to row 89 − kMargin.
    static constexpr double kReach = 45 - 1 - kMargin;
    // Stereo: each half in a frame of its own, kSplitGap canvas pixels of white between the two frames.
    static constexpr int kSplitGap = 10;
    // Width of each half of a stereo trace on a canvas `width` px wide: the left one starts at 0, the right one at
    // width − splitHalf(width); between them, the 2 px inner edges of the two frames and the gap.
    static constexpr int splitHalf(int width) noexcept { return (width - 4 - kSplitGap) / 2; }

    Scope();
    // Box and canvas: the canvas is 24 px narrower than the box (920 in 944), 90 px high.
    void place(const gemui::Box& b);
    // Redraws the trace from samples ordered from oldest to most recent, ±1 at full scale: mid = (left + right) / 2,
    // side = (right − left) / 2 (empty: the same on both sides). trigger: start at the first rising zero
    // crossing of the first half, at most 1024 samples across (the main output at the host's rate); otherwise every
    // sample across (a track's 128 points).
    void setSamples(std::span<const float> mid, std::span<const float> side, double gain, bool trigger);
    // One trace of the mean even when the source is stereo; redraws the last samples.
    void setMerge(bool merge);
    // The source is stereo (MainWindow::scopeStereo): two halves whatever the sound, a centred one too, unless Merge is
    // on (Indus, 29/10/2026 20:03); a mono source, one trace.
    void setStereo(bool stereo);
    bool merged() const noexcept { return merge_; }  // setMerge
    bool stereo() const noexcept { return stereo_; }  // setStereo
    // The last trace was drawn in two halves, left and right (tests).
    bool split() const noexcept { return split_; }
    // Frames of the left and right halves on screen, the gap between them (split).
    std::pair<gemui::Rect, gemui::Rect> splitFrames() const noexcept;
    // The two frames of a split trace on the columns of the frames above (the Player view, Indus, 11/11/2026 05:29):
    // the left frame's right edge and the right frame's left edge, in px from the box's left edge; 0, the
    // halves of the canvas.
    void setSplitEdges(int leftRight, int rightLeft) noexcept {
        splitLeftRight_ = leftRight;
        splitRightLeft_ = rightLeft;
    }
    const Canvas& canvas() const noexcept { return canvas_; }  // the working image (tests)
    void paint(gemui::Painter& p) override;

private:
    void redraw();  // draws the kept samples into canvas_ again (split or merged, triggered or not)
    int splitLeftRight_ = 0, splitRightLeft_ = 0;  // setSplitEdges
    // The last redraw: done since the canvas was made, and the split edges it was repainted with; setSamples
    // with the same samples then changes nothing on screen.
    bool drawn_ = false;
    int drawnLeftRight_ = 0, drawnRightLeft_ = 0;
    // The canvas was drawn in the Color look (phosphor green on near-black): redrawn when the look changes.
    bool drawnColor_ = false;
    void render();  // redraw without repaint (paint, after a change of look)
    void flat(int x0, int w);  // the flat trace on the centre line, in the canvas's look
    void graticule(int x0, int w);  // the dotted marks under a trace across [x0, x0 + w)
    // First sample and number of samples of a channel drawn across the width: from the trigger, at most 1024.
    std::pair<int, int> window(std::span<const float> v) const noexcept;
    // One channel across [x0, x0 + w) of the canvas, `scale` canvas pixels for 1.
    void trace(std::span<const float> v, int x0, int w, double scale);

    Canvas canvas_{920, 90};  // resized by place() to the box's width less 24
    // The screen with its dotted marks: its look (-1: none yet) and the width of a half when split (0: not).
    Canvas back_{0, 0};
    int backColor_ = -1, backHalf_ = -1;
    std::vector<float> mid_, side_;  // the last samples given, kept to redraw on a change of Merge, stereo or size
    double gain_ = kMainGain;
    bool trigger_ = true, merge_ = false, stereo_ = false, split_ = false;
};

// The register monitor strip under the oscilloscope (the prototype's .regstrip): 14 columns, 10 px headers in reverse
// video (R0 TPlo … R13 SHP, then "YM2149F REGISTER MONITOR" across six columns), 14 px hexadecimal values after a $,
// 2 px rules.
class RegisterMonitor : public gemui::Widget {
public:
    // Values of R0, R1, R6, R7, R8, R11, R12 and R13, in the order of the columns.
    void setValues(const std::array<uint8_t, 8>& v);
    const std::array<uint8_t, 8>& values() const noexcept { return values_; }
    // Text of the wide cell on the right: channel, sound and voice mode of the focused track, or the YM Player.
    void setInfo(std::string info);
    const std::string& info() const noexcept { return info_; }
    // The Player view (Indus, 05/11/2026 05:21): the computer, ST or STE, in a last cell at the right, under a
    // COMPUTER header, the info text one column narrower; "": none (the other views).
    void setComputer(std::string computer);
    const std::string& computer() const noexcept { return computer_; }
    // The channel whose tone period and volume the monitor shows (Indus, 05/11/2026 10:51): 0 A (R0, R1, R8),
    // 1 B (R2, R3, R9), 2 C (R4, R5, R10); the headers of those columns follow.
    void setChannel(int channel);
    int channel() const noexcept { return channel_; }
    gemui::Rect infoRect() const noexcept;      // the cell of the info text, under its header
    void paint(gemui::Painter& p) override;

private:
    double columnX(int k) const noexcept;  // left edge of column k (0 to 14) in px from the box, in 1/64 px units
    // Until the first setValues: TP 284 (0x11C), NP 8, tone on and noise off, volume 13, EP 400 (0x190), shape 8.
    std::array<uint8_t, 8> values_{0x1C, 0x01, 0x08, 0x3E, 0x0D, 0x90, 0x01, 0x08};
    std::string info_ = "-";
    std::string computer_;  // setComputer; "" no COMPUTER cell
    int channel_ = 0;       // setChannel: 0 A, 1 B, 2 C
};

// The VOICES box (the prototype's .voices): one LED per track, #CC0000 lit, #440000 off; LED without a channel
// (3-channel mode) at 25 %. The prototype's 16 were a grid of 8 × 2 LEDs of 12 px (4 px gap, 2 px line); the 32 tracks
// are 16 × 2 LEDs of 6 × 12 px (2 px gap, 1 px line), in the same height.
class VoiceLeds : public gemui::Widget {
public:
    static constexpr int kCount = 64;  // the most tracks a mode has (64 ch)
    // on: lit LED of each voice; available: number of voices that have a channel, the LEDs from that one on are faded;
    // shown: 32 in 32 ch, two rows of sixteen narrow LEDs, 1-16 on top; 48 and 64 in 48 and 64 ch, three and
    // four rows of sixteen, shorter, in the same 28 px; 16 in the other modes, two rows of eight as in the
    // prototype (Indus, 30/10/2026 02:20).
    void setState(const std::array<bool, kCount>& on, int available, int shown);
    void setAvailable(int available, int shown) { setState(on_, available, shown); }  // the lit LEDs kept
    int shown() const noexcept { return shown_; }  // 16, 32, 48 or 64 (setState rounds up to one of them)
    void paint(gemui::Painter& p) override;

private:
    std::array<bool, kCount> on_{};
    int available_ = 16, shown_ = 16;
};

// MIDI monitor of the SYSTEM frame (Options > MIDI monitor): white box with a 2 px line, the messages received
// from the host one per line in the GEM's 8×8 font, the most recent at the bottom. It keeps the number of lines
// chosen in Settings, the oldest leaving first, and scrolls back through them with the scroll bar at its right
// edge or the wheel; scrolled back, the lines shown stay put while new ones arrive. A message may take several lines
// (a SysEx); one that comes again just after itself is counted on a line under it, "repeated xN". The Clear
// button of its row empties it (Indus, 28/10/2026 10:20). Lines are selected with the mouse (a click, a drag,
// Shift + click), copied with Ctrl+C, all selected with Ctrl+A; the right click opens its menu (Copy, Select all,
// Export as text..., Clear) through onMenu (Indus, 19/11/2026 16:38). A SysEx is cut on the screen only
// (Indus, 27/12/2026 21:52): its bytes kept whole go into the copy and the export, 16 a line, and the pointer
// over its lines shows them in a bubble (8 lines at most, in the 8×8 font of the tooltips).
class MidiLog : public gemui::Widget {
public:
    static constexpr std::array kKeptChoices = {100, 500, 1000, 5000};  // Settings > MIDI monitor
    static constexpr int kKeptDefault = 500;
    // Custom, typed (Indus, 28/10/2026 10:02): 1 to 100 000 lines, about 8 MB at the most (Indus's choice
    // on the card, 10:20).
    static constexpr int kKeptMin = 1, kKeptMax = 100000;
    static constexpr double kLine = 10;  // line pitch of the 8×8 font
    MidiLog();
    void setKept(int lines);  // kKeptMin to kKeptMax lines; the oldest beyond leave
    int kept() const noexcept { return kept_; }
    // Its lines separated by '\n'; `stamp`: when it came, in seconds since 1970 (0: unknown), for the export.
    // `sysEx`: the bytes of a SysEx (F0 and F7 included), its first ones when `length` (its whole length) is
    // more; they take the place of its cut line (the last) in the copy and the export.
    void push(const std::string& message, double stamp = 0, std::span<const uint8_t> sysEx = {}, int length = 0);
    static constexpr int kWholeLine = 16;  // bytes a line of a SysEx kept whole
    static constexpr int kBubbleLines = 8;  // lines of bytes the bubble shows
    // The bytes in hexadecimal, kWholeLine a line ('\n' between them), "... (n bytes)" when `length` is more.
    static std::string hexLines(std::span<const uint8_t> bytes, int length);
    std::string tipAt(gemui::Point p) const override;  // a SysEx kept whole: its bytes
    void clear();  // every line gone
    bool empty() const noexcept { return lines_.empty(); }
    std::vector<std::string> lines() const { return {lines_.begin(), lines_.end()}; }  // oldest first
    int rows() const noexcept;  // lines the box shows at its height
    // Lines scrolled back from the most recent (0: the most recent at the bottom), clamped to what is kept.
    int back() const noexcept { return back_; }
    void scrollBack(int lines);
    // Its box and its scroll bar's (the children do not follow setBox).
    void place(const gemui::Box& b);
    gemui::ScrollBar& bar() noexcept { return bar_; }
    const gemui::ScrollBar& bar() const noexcept { return bar_; }
    bool acceptsMouse() const noexcept override { return true; }  // the wheel, the selection
    bool mouseWheel(const gemui::WheelEvent& e) override;
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    bool keyDown(const gemui::KeyEvent& e) override;  // Ctrl+C, Ctrl+A
    // The selection: lines kept, oldest first; empty when none is selected.
    bool hasSelection() const noexcept;
    void selectAll();
    void selectNone();
    std::vector<std::string> selectedLines() const;
    // The text of the selected lines (all of them with `all`), one per line; with `stamps`, each line after the
    // time it came ("hh:mm:ss.mmm  ", local time; the lines of a SysEx or a count carry their message's).
    std::string text(bool all, bool stamps) const;
    std::function<void(gemui::Point)> onMenu;  // right click, at the pointer (desktop coordinates)
    std::function<void()> onCopy;              // Ctrl+C with lines selected
    void paint(gemui::Painter& p) override;
    void paintOver(gemui::Painter& p) override;  // its line over the scroll bar's edges

private:
    int maxBack() const noexcept { return std::max(0, int(lines_.size()) - rows()); }
    void syncBar();
    void addLine(std::string line, double stamp);
    void dropFront(size_t n);  // the oldest lines leave, the selection follows
    long long lineAt(gemui::Point p) const;  // the line under the pointer (its serial), clamped to those shown
    std::deque<std::string> lines_;
    std::deque<double> stamps_;   // when each line's message came
    // A SysEx kept whole: its first line and its bytes (hexLines), shared by each of its lines; null for the
    // other lines.
    struct Whole {
        std::string head, hex;
    };
    std::deque<std::shared_ptr<const Whole>> wholes_;
    long long base_ = 0;          // serial of lines_.front(): lines that left before it
    long long selA_ = -1, selB_ = -1;  // the selection, from the anchor to the line under the pointer (serials)
    int kept_ = kKeptDefault;
    int back_ = 0;
    std::string last_;  // the last message, while its lines are the last ones kept
    int repeats_ = 0;   // times it came in a row
    gemui::ScrollBar bar_;
};

// The on-screen keyboard of the main window, the Tracker and the Piano Roll (the prototype's .kbd): four octaves of
// white keys (flex, 2 px line at the top and bottom, 1 px on the sides, 9 px name at the
// bottom) and black keys (62 % of a white key wide, as buildKbd sets it, 58 % high); played key in halftone; key out
// of the chip's range (B0 to C9) hatched. Press: plays; drag with the button held: the note follows the pointer; right
// click: menu of the played track.
class Keyboard : public gemui::Widget {
public:
    static constexpr int kPlayLo = 23, kPlayHi = 120;  // B0 to C9 (PLAY_LO, MAP_HI)
    static constexpr int kPressFrames = 2;              // the press drawn in 2 frames of 15 ms

    Keyboard() = default;
    Keyboard(const Keyboard&) = delete;
    Keyboard& operator=(const Keyboard&) = delete;
    ~Keyboard() override { *alive_ = false; }
    int depth(int note) const noexcept { return note >= 0 && note < 128 ? depth_[size_t(note)] : 0; }  // tests

    // Octave of the leftmost C (clamped to 0-9, C4 = MIDI 60); the four octaves drawn start at C6 at most.
    void setBaseOctave(int oct);
    int baseOctave() const noexcept { return oct_; }
    // Shows the key of a MIDI note (0-127) as played or not.
    void setHeld(int note, bool held);
    bool held(int note) const noexcept { return note >= 0 && note < 128 && held_[size_t(note)]; }
    void clearHeld();  // every key shown up (a panic, a change of track)
    // Names of the 12 notes from C, written on the keys and in the tips (Settings > Note names: English, German...).
    void setNoteNames(const std::array<std::string, 12>& names);
    const std::array<std::string, 12>& noteNames() const noexcept { return names_; }

    std::function<void(int note)> onPress;    // press or drag on a key
    std::function<void(int note)> onRelease;  // end of the press (the latch decides whether to release)
    std::function<void(gemui::Point)> onContext;  // right click at a desktop point: the played track's menu
    // The pitch bend and modulation wheels in place of the two white keys at the left (Indus, 12/11/2026 04:25-04:44),
    // drawn as cylinders in 17 levels of 4 x 4 halftone with their ridges and a mark. A drag up or down moves
    // them; the pitch bend wheel springs back to the centre on release. onBend: -8192 to 8191; onMod: 0 to 127.
    std::function<void(int value)> onBend, onMod;
    // The mouse wheel over the keys (Indus, 13/11/2026): +1 an octave up (wheel up), -1 down; unset, the
    // wheel goes to the window.
    std::function<void(int dir)> onWheel;
    bool wheels() const noexcept { return wheels_; }  // the two wheels shown in place of the first keys
    int bend() const noexcept { return bend_; }  // -8192 to 8191, 0 centre
    int mod() const noexcept { return mod_; }    // 0 to 127
    void setMod(int v);  // shown, not sent
    void setBend(int v);  // shown, not sent (captures)
    gemui::Rect wheelRect(int wheel) const;  // 0 pitch bend, 1 modulation (tests)
    // The width of a white key (Indus, 14/11/2026 09:30): 0, the 28 keys of four octaves across the box (the
    // main window); otherwise that width, as many keys as the box holds (28 at least), the wheels as wide: a wider
    // window shows more keys, not wider ones.
    void setKeyWidth(double w);
    // The width of the place of each wheel (Indus, 15/11/2026 12:33): 0, a white key's; otherwise that width,
    // the white keys after the wheels sharing the rest of the box (the main window, whose wheels are as wide as those
    // of the Tracker and the Piano Roll).
    void setWheelSlot(double w);
    // White keys drawn, octaves they reach (the last one perhaps in part), octave of the leftmost C.
    int whiteKeys() const noexcept;
    int octavesShown() const noexcept { return (whiteKeys() + 6) / 7; }
    int firstOctave() const noexcept { return std::min(oct_, std::max(0, 10 - octavesShown())); }

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    void mouseCancel() override { mouseUp({}); }  // the held note or pad is released
    gemui::Pointer pointer() const noexcept override { return gemui::Pointer::Hand; }
    std::string tipAt(gemui::Point p) const override;
    // Box of the key under the point, otherwise that of the keyboard: anchor of the right-click menu
    // (closest('.wk, .bk, .pad') || #kbd of the prototype).
    gemui::Box keyBoxAt(gemui::Point p) const;

private:
    struct Key {
        int note;        // MIDI note
        bool black;
        gemui::Box box;  // in desktop pixels
    };
    std::vector<Key> keys() const;  // every key drawn, laid out for the current box
    std::optional<Key> keyAt(gemui::Point p) const;  // black keys first, laid over the white ones
    int noteAt(gemui::Point p) const;  // -1 outside the keys
    std::string noteName(int note) const;  // "C4" with the chosen names

    int wheelAt(gemui::Point p) const;  // 0 pitch bend, 1 modulation, -1 none
    void wheelTo(int wheel, int y);     // the wheel set from a y on the desktop, its callback called
    // A drag on a wheel (Indus, 13/11/2026 22:09): the press keeps the value, the vertical move changes it.
    void wheelDrag(int wheel, int y);
    void paintWheelFrame(gemui::Painter& p, int wheel, bool color) const;  // the wheel at its value: its picture
    void paintWheel(gemui::Painter& p, int wheel) const;
    // The Color look (Indus, 15/11/2026 20:14-20:28, proposal B): black rubber wheels shaded in colour, the
    // pitch bend's notch drawn; keys white and black in relief, a held key pushed in and tinted blue, in two frames.
    void paintWheelColor(gemui::Painter& p, int wheel) const;
    void paintColor(gemui::Painter& p);  // the keys in the Color look
    void animateKeys();  // depth_ towards held_, a frame every 15 ms

private:
    double keyUnit() const noexcept;  // the width of a white key
    double wheelSlot() const noexcept;  // the width of the place of a wheel
    bool wheels_ = true;
    double keyW_ = 0;  // setKeyWidth
    double wheelSlot_ = 0;  // setWheelSlot
    int bend_ = 0, mod_ = 0;
    int dragWheel_ = -1;  // wheel being dragged, -1 none
    int dragY0_ = 0;      // y of the press on it
    double dragT0_ = 0;  // the wheel's position (0 bottom, 1 top) at the press
    int oct_ = 2;  // setBaseOctave
    std::array<bool, 128> held_{};  // keys shown played, by MIDI note
    std::array<uint8_t, 128> depth_{};  // 0 up, 2 pushed in
    uint32_t animTimer_ = 0;  // the desktop timer of animateKeys, 0 none
    // Shared with the timer's callback, set false by the destructor so that a timer firing late does nothing.
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::array<std::string, 12> names_{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int dragNote_ = -1;  // note held by the press or the drag, -1 none
};

// The drum pads (the prototype's .pads): eight pads (8-column grid, 4 px gap, 56 px high, 11 px text) that replace the
// keyboard for percussion; held pad grey (#AAAAAA), Digidrum pad without a sample at 45 %.
class Pads : public gemui::Widget {
public:
    void setLabels(const std::array<std::string, 8>& labels);  // text of each pad (instrument or sample name)
    void setTips(const std::array<std::string, 8>& tips);      // tooltip of each pad
    void setEmpty(const std::array<bool, 8>& empty);           // Digidrum slots without a sample, drawn faded
    void setHeld(int pad, bool held);                          // pad 0 to 7 shown pressed
    void clearHeld();

    std::function<void(int pad)> onPress, onRelease;  // pad 0 to 7; a drag moves the press from pad to pad
    std::function<void(gemui::Point)> onContext;      // right click at a desktop point

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override { mouseUp({}); }  // the held note or pad is released
    gemui::Pointer pointer() const noexcept override { return gemui::Pointer::Hand; }
    std::string tipAt(gemui::Point p) const override;
    // Box of the pad under the point, otherwise that of the pads: anchor of the right-click menu.
    gemui::Box padBoxAt(gemui::Point p) const noexcept;
    // Pad (tests): box, label, Digidrum slot without a sample, held.
    gemui::Rect padRect(int i) const noexcept { return padBox(i).snapped(); }
    const std::string& label(int i) const noexcept { return labels_[size_t(i)]; }
    const std::string& tip(int i) const noexcept { return tips_[size_t(i)]; }
    bool empty(int i) const noexcept { return empty_[size_t(i)]; }
    bool held(int i) const noexcept { return held_[size_t(i)]; }

private:
    gemui::Box padBox(int i) const noexcept;  // pad i in the 8-column grid
    int padAt(gemui::Point p) const noexcept;  // -1 outside the pads

    std::array<std::string, 8> labels_{}, tips_{};
    std::array<bool, 8> empty_{}, held_{};
    int down_ = -1;  // pad pressed by the mouse, -1 none
};

// The ADSR curve of the ENVELOPE frame (the prototype's canvas#adsrCurve, drawAdsrCurve): real time axis (A, D, a
// nominal 400 ms sustain, R), grey marks, continuous trace (Smooth) or in steps of 16 levels (Chip), letters under the
// segments wide enough, position of the followed voice (green bar and dot).
class AdsrCurve : public gemui::Widget {
public:
    struct Shape {
        double attackMs = 0, decayMs = 0, sustain = 1, releaseMs = 0;  // sustain: level, 0 to 1
        bool chip = false;  // Chip mode: drawn in steps of 16 levels (the YM's volume), otherwise Smooth
        bool off = false;  // Sync Buzzer in Chip mode or percussion: the ADSR drives nothing (no position)
        bool operator==(const Shape&) const = default;
    };
    void setShape(const Shape& s);  // repaints when it changed
    // Stage (1 attack, 2 decay, 3 sustain, 4 release) and level (0 to 1) of a voice sounding on the track, from
    // EngineStatus::env; stage < 0: none.
    struct LivePoint {
        int stage = -1;
        double level = 0;
    };
    // One point per note sounding (24/10/2026), the first one, the newest, drawn over the others.
    void setLive(std::span<const LivePoint> points);
    const std::vector<LivePoint>& live() const noexcept { return live_; }  // tests
    // Time (ms, on the drawing's axis, its 400 ms sustain included) of a voice's point, found back from its level;
    // < 0: no point.
    static double liveTime(const Shape& s, int stage, double level) noexcept;
    static constexpr double kHoldMs = 400;  // time drawn for the sustain
    void paint(gemui::Painter& p) override;

private:
    Shape shape_;                  // setShape
    std::vector<LivePoint> live_;  // the points with a stage
};

// The Digidrum sample of the GENERATOR frame (canvas#drumwave of the prototype), 360 × 48 inside a 2 px line: empty
// slot, frame; otherwise the sample, its length and its playback rate (drawDrum of the prototype, which always wrote
// 7800 Hz; the rate is set in the Digidrums window), after the name of the slot when it has one. The
// sample is drawn at the box's pixels, under the line of text (the prototype's canvas, a value every n / 360
// reduced into the box, dropped most of them). A drawing only: the samples are loaded in the Digidrums window (the
// prototype loaded a file on a click). The line of text is in the GEM 6×6 font.
class DrumWave : public gemui::Widget {
public:
    static constexpr int kW = 360, kH = 48;  // the prototype's canvas: columns and rows of the design

    DrumWave();
    // 4-bit values (0 to 15) of Digidrum slot `slot` (0-based), played at rateHz; `name`: the slot's name, empty for
    // none. Always repaints.
    void setSample(int slot, std::span<const uint8_t> nibbles, double rateHz = 7800, std::string_view name = {});
    // Line of text written in the frame (tests).
    const std::string& caption() const noexcept { return caption_; }

    void paint(gemui::Painter& p) override;

private:
    std::vector<uint8_t> nibbles_;  // a copy of the slot's values
    std::string caption_, name_;    // caption_: the line of text; name_: the slot's name
    int baseline_ = 14;  // of the line of text, in the rows of the design
};

// A sample whose part and loop are edited with the mouse, shared by DigiWave and DmaWave: Start,
// End, Loop start and Loop end are dragged (the loop's lines, black, drawn apart when the loop is not the whole part;
// Shift takes the loop's line where both meet); the wheel zooms around the pointer, Shift+wheel scrolls. Positions are
// in frames (a value of a Digidrum, a frame of a DMA sample), ends excluded.
class EditableWave : public gemui::Widget {
public:
    enum Handle : int { kNone = -1, kStart, kEnd, kLoopStart, kLoopEnd };

    std::function<void()> onClick;  // a press that grabs no handle (load a file)
    // The loop inside the part (its frames, end excluded).
    void setLoopPart(uint32_t loopStart, uint32_t loopEnd);  // repaints when it changed
    // The frames shown, [viewStart, viewEnd): zoom by `factor` (below 1: in) around frame `at`, scroll by `frames`,
    // the whole sample again. A new slot or a new length shows the whole sample.
    void zoom(double factor, double at);
    void scroll(double frames);
    void showAll();
    uint32_t viewStart() const noexcept { return viewA_; }
    uint32_t viewEnd() const noexcept { return viewB_; }
    // The handle under x (kNone: none within 4 px); `loopFirst`: the loop's line where both meet.
    int handleAt(int x, bool loopFirst) const noexcept;
    uint32_t valueAt(int x) const noexcept;       // the frame under x, in the view
    int columnAt(uint32_t value) const noexcept;  // its column (tests)
    // A handle dragged: its first move, each frame (the one after the last for the End handles), its release.
    std::function<void(int handle)> onHandleStart;
    std::function<void(int handle, uint32_t value)> onHandle;
    std::function<void()> onHandleEnd;

    bool acceptsMouse() const noexcept override { return editable(); }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    gemui::Pointer pointer() const noexcept override {
        return editable() ? gemui::Pointer::Hand : gemui::Pointer::Arrow;
    }
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;

protected:
    virtual uint32_t count() const noexcept = 0;   // frames of the sample
    virtual gemui::Rect area() const noexcept = 0;  // the band of the frames
    virtual bool editable() const noexcept { return true; }
    // A new part: the whole sample shown again and the loop reset to the part when `whole` (new slot or length).
    void setPart(bool loop, uint32_t start, uint32_t end, bool whole);
    // Under the sample: the part played (grey lines at Start and End) and the loop of its own, over `band`, for the
    // frames of the view.
    void paintPart(gemui::Painter& p, const gemui::Rect& band) const;
    // Frames [a, b) of the view, clamped to the sample, and whether frames [i, j) of the view are played.
    std::pair<uint32_t, uint32_t> view() const noexcept;
    bool played(uint32_t a, size_t i, size_t j) const noexcept;

    bool loop_ = false;  // the part loops
    uint32_t start_ = 0, end_ = 0, loopA_ = 0, loopB_ = 0;  // the part and its loop, in frames, ends excluded
    uint32_t viewA_ = 0, viewB_ = 0;  // frames shown, [viewA_, viewB_)

private:
    int grabbed_ = kNone;  // handle held
};

// Sample of the DMA track: 360 × 56 inside a 2 px line in the design. Empty slot: frame (and an invitation
// to load when it loads); otherwise the envelope around zero, the left channel at the top and the right one at the
// bottom for a stereo sample, marked L and R, the part played (grey lines at Start and End, the frames
// outside it grey, the top of the band when it loops) and a line of text (name of the sample when it has one;
// size, duration, rate, format). The sample is drawn at the box's pixels. In the DMA window, a click loads a
// file and the part, the loop and the view are edited with the mouse; in the GENERATOR frame, it is a drawing
// only. The line of text is in the GEM 6×6 font, at the screen's pixels.
class DmaWave : public EditableWave {
public:
    static constexpr int kW = 360, kH = 56;  // columns and rows of the design, stretched to the box

    explicit DmaWave(bool loads = true);  // loads: a click calls onClick (DMA window), otherwise a drawing only
    // Signed 8-bit bytes of sample `slot` (0-based; the slot buttons show its number, the caption does not),
    // interleaved left then right when stereo; rateHz is the playback rate written in the caption. The part played
    // covers frames start to end - 1 and is drawn like that of a DigiWave when start < end <= the number of
    // frames; `name` (empty: none) opens the line of text. Repaints only when something changed.
    void setSample(int slot, std::span<const int8_t> bytes, double rateHz, bool stereo, bool loop = false,
                   uint32_t start = 0, uint32_t end = 0, std::string_view name = {});
    // Line of text written in the frame (tests).
    const std::string& caption() const noexcept { return caption_; }

    void paint(gemui::Painter& p) override;

protected:
    uint32_t count() const noexcept override { return uint32_t(bytes_.size() / (stereo_ ? 2 : 1)); }
    gemui::Rect area() const noexcept override;
    bool editable() const noexcept override { return loads_; }

private:
    bool loads_;  // constructor's `loads`
    std::string caption_;
    int baseline_ = 16;  // of the line of text, in the rows of the design
    // What is drawn (the drawing is repainted only if one of them changes).
    int slot_ = -1;
    double rate_ = 0;
    bool stereo_ = false;
    std::string name_;
    std::vector<int8_t> bytes_;
};

// Digidrum sample of the editor: 360 × 72 inside a 2 px line. Empty slot: frame and an invitation to
// load; otherwise the 4-bit values (0 at the bottom, 15 at the top) drawn at the box's pixels, the part played
// (two grey lines at Start and End, the values outside it grey, the top of the band when it loops) and a line of
// text (values, duration, rate) in the GEM 6×6 font. A click loads a file. The part, the loop and the view are
// edited with the mouse (EditableWave); the 8-bit source can be drawn in place of the 4-bit values.
class DigiWave : public EditableWave {
public:
    static constexpr int kW = 360, kH = 72;  // columns and rows of the design, stretched to the box

    DigiWave();
    // 4-bit values (0 to 15) of slot `slot` (0-based; its number is on the slot buttons, not in the caption);
    // the part played covers values start to end - 1 and is drawn only when start < end <= the number of values (the
    // lines when it is not the whole sample or it loops); `name` (empty: none) opens the line of text.
    // Repaints only when something changed.
    void setSample(int slot, std::span<const uint8_t> nibbles, double rateHz, bool loop, uint32_t start,
                   uint32_t end, std::string_view name = {});
    // The 8-bit source drawn instead of the values when `show`.
    void setSource(std::span<const int8_t> source, bool show);

    void paint(gemui::Painter& p) override;

protected:
    uint32_t count() const noexcept override { return uint32_t(nibbles_.size()); }
    gemui::Rect area() const noexcept override;

private:
    std::string caption_;
    int baseline_ = 24;  // of the line of text, in the rows of the design
    // What is drawn (the drawing is repainted only if one of them changes).
    int slot_ = -1;
    double rate_ = 0;
    std::string name_;
    std::vector<uint8_t> nibbles_;
    std::vector<int8_t> source_;  // setSource: the 8-bit source of the values
    bool showSource_ = false;
};

// Bars of the SID wave of a SID Voice, in the GENERATOR frame (formerly in the Timer Wave window): 16 columns
// of 11 px spaced by 1 px; a bar rises from the bottom by 3 px per volume step (0 to 15), the volume is written in
// hexadecimal under the column (6×6 text). Beyond the length of the wave, or with the square wave, the columns are
// faded as in #orngrid. The FM wave of an FM Voice takes the same grid on another scale: values 0 to 7 (the
// multiples of the note), 5 px per notch with a 5 px floor, its own tips. In semitones (0 to 127) the values are
// written in hexadecimal on two digits ($00 to $7F, like the other values; Indus, 01/11/2026 17:52) on two rows, the
// even steps on the first and the odd steps on the second, so that neighbouring values do not run together.
class SidWaveGrid : public gemui::Widget {
public:
    static constexpr int kSteps = 16;  // ymengine::kSidWaveSteps
    static constexpr int kCellW = 11, kGap = 1, kBarH = 47, kDigitH = 9;
    static constexpr int kWidth = kSteps * (kCellW + kGap) - kGap;  // 191
    static constexpr int kHeight = kBarH + kGap + kDigitH;          // 57, one row of digits

    struct State {
        std::array<uint8_t, kSteps> wave{};  // value of each step (0 to 15, or the FM scale set by setScale)
        int length = 0;  // bars played, the others faded
        // The square wave played, drawn in `wave` (24/10/2026; Base and Square): the mouse without
        // effect.
        bool square = false;
        bool operator==(const State&) const = default;
    };
    void setState(const State& s);  // repaints when it changed
    const State& state() const noexcept { return st_; }
    // Scale of the bars: highest value, pixels per notch, a floor of one notch under value 0 (the FM wave's ½). The
    // value under each bar: one hexadecimal digit up to 15; beyond (the FM wave in semitones, 0 to 127, whose bar as
    // high as the column shows 45 and more), two hexadecimal digits on two rows.
    void setScale(int maxValue, int notchPx, bool floor) noexcept {
        if (maxValue == max_ && notchPx == notch_ && floor == floor_) return;
        max_ = maxValue;
        notch_ = notchPx;
        floor_ = floor;
        repaint();
    }
    void copyScale(const SidWaveGrid& o) noexcept { setScale(o.max_, o.notch_, o.floor_); }
    int maxValue() const noexcept { return max_; }
    // Rows of digits under the bars, and the height of the grid with them (kHeight with one row).
    int digitRows() const noexcept { return max_ > 15 ? 2 : 1; }
    int height() const noexcept { return kBarH + kGap + digitRows() * kDigitH; }
    // Tip of a step, in place of the SID wave's.
    std::function<std::string(int step, int value)> tipFor;

    // Column of a step, on the desktop.
    gemui::Rect cellRect(int step) const noexcept;

    // Writes requested by the mouse; one wheel notch is one on its own (onWheel, otherwise onSet).
    std::function<void(int step, int value)> onSet, onWheel;
    // Right click on a step: its slider (seventh DAW test, item 84); without it, the step returns to 0.
    std::function<void(int step, const gemui::Rect& cell)> onMenu;

    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    void mouseCancel() override { mouseUp({}); }  // the stroke stops where it is
    bool mouseWheel(const gemui::WheelEvent& e) override;
    gemui::Pointer pointerAt(gemui::Point p) const noexcept override;
    std::string tipAt(gemui::Point p) const override;

private:
    int stepAt(gemui::Point p) const noexcept;  // -1 outside the columns
    int valueAt(double y) const noexcept;       // the value of a bar whose top is at desktop y, 0 to max_

    State st_;
    bool painting_ = false;  // a stroke of the mouse in progress: each column crossed is set
    int max_ = 15, notch_ = 3;  // setScale
    bool floor_ = false;
};

// 2 px horizontal rule between the parts of the GENERATOR frame (the prototype's #genSep).
class Rule : public gemui::Widget {
public:
    void paint(gemui::Painter& p) override;
};

// A grey rule of GEM's monochrome: one pixel in two of its top line (between the bands of the Mastering page).
class DottedRule : public gemui::Widget {
public:
    void paint(gemui::Painter& p) override;
};

// Memory of the Atari the samples take, in the Digidrums and DMA windows: a bar inside a 2 px line, black up
// to the bytes heard out of those the samples can take; red across when samples do not fit (silent); grey in
// 32-channel mode, which has no limit.
class MemoryGauge : public gemui::Widget {
public:
    // `used` and `total` bytes (SteMemory), out of `budget`; `limited`: a 3-channel mode.
    void set(uint64_t used, uint64_t total, uint64_t budget, bool limited);
    // The bytes of each slot in the order they are counted: a white notch between two, the slot `chosen`
    // (an index into `bytes`, -1: none) in grey; its tip names the slot under the pointer (`names`: "Slot n ...").
    void setSegments(std::vector<uint64_t> bytes, std::vector<std::string> names, int chosen);
    void paint(gemui::Painter& p) override;
    std::string tipAt(gemui::Point p) const override;

private:
    int segmentAt(int x) const noexcept;  // the segment under desktop x, -1 none
    uint64_t used_ = 0, total_ = 0, budget_ = 1;  // set()
    bool limited_ = true;
    std::vector<uint64_t> seg_;           // setSegments
    std::vector<std::string> segNames_;
    int chosen_ = -1;
};

// Name typed in place (the instrument of the GENERATOR frame): Enter, or a press elsewhere that takes the focus,
// commits it; the field hidden or detached drops what was typed.
class NameField : public gemui::TextField {
public:
    std::function<void()> onCommit;  // reads text() and applies it
    // Focus taken by another widget: the name is committed. Dropped (the field hidden or detached): not committed.
    void focusLost() override {
        gemui::TextField::focusLost();
        if (onCommit) onCommit();
    }
    void focusDropped() override { gemui::TextField::focusLost(); }
};

// Block without a drawing of its own whose opacity applies to all its content, like a CSS group (.inert: 40 %). Its
// box must cover those of its children (the group is rendered within its box).
class Layer : public gemui::Widget {
public:
    void setOpacity(double a);  // 0 to 1; repaints when it changed
    double opacity() const noexcept override { return opacity_; }

private:
    double opacity_ = 1;
};

// A note over several lines (the prototype's div.hint): wrapped at spaces and after a hyphen between letters within the
// width of the box, 12 px, #222; 6×6 font, which keeps the line breaks of the prototype.
class Paragraph : public gemui::Widget {
public:
    explicit Paragraph(std::string text = {}) : text_(std::move(text)) {}
    void setText(std::string t);  // English source text, translated when drawn unless setRaw
    // Height of a line (line-height; 12 px by default, 16.8 px for line-height:1.4).
    void setLineHeight(double h);
    double lineHeight() const noexcept { return lineHeight_; }
    const std::string& text() const noexcept { return text_; }
    int lineCount() const;        // lines once wrapped at the box's width
    double naturalWidth() const;  // width of the longest line unwrapped; "\n": line break (<br>)
    // The text is a name (a tune's title): measured and drawn as it is, never translated.
    void setRaw(bool raw);
    void paint(gemui::Painter& p) override;

private:
    std::vector<std::string> lines() const;  // the text wrapped at the box's width
    std::string text_;
    double lineHeight_ = 12;
    bool raw_ = false;
};

// The MIDI learn banner (the prototype's #learnBadge): at the bottom left of the desktop (left 8, bottom 8), in front
// of the windows (z-index 95, below the menus and the dialog boxes): white background, 2 px line, 4 px / 10 px
// margins, 16 px text. It takes the presses (nothing goes through to what is below).
class LearnBadge : public gemui::Widget {
public:
    LearnBadge();
    // Shows `text` on a desktop `deskH` px high.
    void show(std::string text, int deskH);
    const std::string& text() const noexcept { return label_.text(); }
    void paint(gemui::Painter& p) override;
    bool acceptsMouse() const noexcept override { return true; }

private:
    gemui::Label label_;
};

// The slider popup of a sequencer cell (the prototype's #volmenu, openVolMenu): vertical slider from `min` to `max`
// under the `anchor` cell (above it if there is not enough room), each movement passed at once to `set`; its value
// below can be typed (sixth DAW test, item 76) and a right click on the slider sets `reset` (item 75). To
// be opened by Desktop::openPopup (SeqPopups.cpp).
struct SliderPopupSpec {
    int min = 0, max = 15, value = 15, reset = 15;  // range, starting value, value of a right click
    std::function<void(int)> set;                   // called at every move (message thread)
    // A toggle button under the value (the Slide of a VOL cell): its text (none when empty), state, help, and
    // the action given the new state; greyed when not enabled.
    std::string toggle, toggleTip;
    bool toggleOn = false, toggleEnabled = true;
    std::function<void(bool)> onToggle;
    // Keys typed while the box is open (the Tracker's VOL): when set, sliderPopupKey gives the digits to the
    // value, and Enter sets it, closes the box and then calls this.
    std::function<void()> onTyped;
    // After the right click that sets the value back (the VOL of a held step set to nothing again).
    std::function<void()> onReset;
};
// The Windows menu (Indus, 02/12/2026): the first `n` windows in the alphabetical order of their titles as
// shown, in the interface language, letter case and accents ignored; those after them keep their order.
void sortWindowsMenu(std::vector<gemui::FloatWindow*>& windows, size_t n);
// The key that order: lower case, the accented letters of the GEM font as their base letter (also the MIDI map's
// Window menu).
std::string windowSortKey(std::string_view title);
// A key for an open slider box made with onTyped: the digits go into its value, Backspace erases, Enter sets
// the value typed and closes it; false for any other key or box, which the caller then handles.
bool sliderPopupKey(gemui::Widget& popup, const gemui::KeyEvent& e);
// anchor: the cell the popup opens under, in desktop pixels; deskW, deskH: the desktop's size, to keep it inside.
std::unique_ptr<gemui::Widget> makeSliderPopup(SliderPopupSpec spec, const gemui::Rect& anchor, int deskW, int deskH);
// Volume 0 to 15, back to 15 on a right click.
std::unique_ptr<gemui::Widget> makeVolumePopup(int value, std::function<void(int)> set, const gemui::Rect& anchor,
                                               int deskW, int deskH);
// The Gate box of a GAT cell (the Piano Roll's, the Arpeggiator's): a slider from min to 100 %, a field, then
// the left button (chanLabel: Channel in the Piano Roll) and Set; apply(chan, value typed or 0 when unreadable).
std::unique_ptr<gemui::Widget> makeGatePopup(int value, int min, std::string chanLabel, std::string chanTip,
                                             std::function<void(bool chan, int value)> apply,
                                             const gemui::Rect& anchor, int deskW);

// Abbreviation of a generator on an Instruments slot and on a Patches button.
inline const char* generatorTag(ymengine::Generator g) noexcept {
    switch (g) {
    case ymengine::Generator::Chip: return "CV";
    case ymengine::Generator::Sid: return "SID";
    case ymengine::Generator::Digidrum: return "DR";
    case ymengine::Generator::SyncBuzzer: return "BZ";
    case ymengine::Generator::Chipdrum: return "CD";
    case ymengine::Generator::Dma: return "DMA";
    case ymengine::Generator::Fm: return "FM";
    }
    return "";
}

// The dial of a needle VU meter (shared with the Mixer's outputs), drawn in `r`: in Color a bezel
// and a yellow face, an arc around a pivot below the meter from 130° (u = 0, left) to 50° (u = 1, right), its marks
// outside it with their text in the 6×6 font, thick and red from `redFrom` to `redTo` in Color; the needle at `needle`
// from the bottom edge to the arc, a short mark at `hold` when `showHold`, both red in Color with their shadow.
inline constexpr gemui::Color kDialFace = gemui::rgb(0xF4, 0xE8, 0xC0);  // the face in Color
struct DialMark {
    double at = 0;      // place on the arc, 0 (left) to 1 (right)
    std::string text;   // its number
    double nudge = 0;   // pixels added to the text's left edge
};
void paintNeedleDial(gemui::Painter& p, const gemui::Rect& r, std::span<const DialMark> marks, double redFrom,
                     double redTo, double needle, double hold, bool showHold);

}  // namespace stym::pluginui
