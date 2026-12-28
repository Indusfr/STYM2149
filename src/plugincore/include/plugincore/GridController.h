// STYM2149 — plugincore: the grid controller of the Session view, a generic grid of notes
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The original request quoted below, in English: "no handling specific to a model, but a generic mode in which the size
// of the grid is defined in rows and columns".
// The Session window (pluginui::SessionWindow) on a grid controller. No handling of a given model (Indus, 16/11/2026
// 18:19: « il ne faut pas une gestion spécifique mais un mode générique dans lequel on définit la taille de la grille
// en rangées et en colonnes »): a grid of `rows` × `cols` pads that send and receive notes, the first note at the bottom
// left, the next ones to the right then row by row upwards (as most grids in their note mode: Launchpad, APC, Push,
// pads of a keyboard). A pad is a cell of the Session: its column a track, its row a pattern. Without JUCE: the notes
// read are decoded here, and the lights are written as note on messages (velocity = colour), only those that changed.
// Plain functions, no state and no thread of their own: src/plugin/GridPort reads the MIDI input and writes the
// messages built here, and pluginui::SessionWindow computes the lights.
//
// Colours: the velocities that most grids read as colours (0 off, 13 yellow: a clip, 21 green: playing, 5 red), the
// lights that wait for the next loop blinking (green while it starts, red while it stops) by the interface itself,
// so that no grid needs a blinking mode of its own.
#pragma once
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

namespace stym::plugin {

inline constexpr int kGridMaxSize = 16;  // rows and columns, 1 to 16

// A button around the grid (Indus, 10/12/2026 20:57-20:58, the grid controllers as in Ableton Live): a note
// or a CC of any channel, lit by the same kind of message.
struct GridKey {
    uint8_t kind = 0;    // 0 none, 1 a note, 2 a CC
    uint8_t number = 0;  // 0-127
    bool valid() const noexcept { return kind != 0; }
    bool operator==(const GridKey&) const = default;
};

// The buttons a controller has around its grid, as Live uses them: the scene buttons (from the top), the track buttons
// (from the left: Stop clip, Mute, Solo or Rec arm by the mode chosen), the buttons of those modes and of the fader
// modes (Volume, Pan, Sends: the grid's columns become faders), Shift, Session (held: the overview of the session),
// Delete, Duplicate, Quantize, Record and Stop all. "buttons" in the grid of controller.json.
enum class GridButton : uint8_t {
    None, Scene, Track, Stop, Mute, Solo, Arm, Volume, Pan, Sends, Shift, Session, Delete, Duplicate, Quantize, Record,
    StopAll, Mixer, Device, Projects, Alt, Count  // Mixer: the scene buttons choose the mixer's modes (Launchpad MK2 / S,
                                             //); Device: the knobs' page on the pads as faders (Launchpad Pro
                                             // MK3); Projects: held, a pad a project (P-A7);
                                             // Alt: the Fire's ALT
};
struct GridButtons {
    std::vector<GridKey> scenes, tracks;
    std::array<GridKey, size_t(GridButton::Count)> keys{};  // by GridButton, from Stop on
    GridKey key(GridButton b) const noexcept { return keys[size_t(b)]; }
    // Velocity of a button not active ("dim"): 3, white on a Launchpad (Indus, 11/12/2026 11:56, every button at
    // 100 % by default; 1, a dark grey, before), 0 for single colour LEDs.
    int dim = 3;
    int on = -1;     // velocity of a button lit ("on"); -1: its colour (the track colours, or `colors`)
    bool cc = false;  // lit by a CC of its number whatever it sends, never by the RGB message ("light": "cc")
    // Shift and Alt off at rest, lit only while held ("heldOnly": true; Indus, 27/12/2026 22:46, the Fire's).
    bool heldOnly = false;
    bool any() const noexcept;
    bool operator==(const GridButtons&) const = default;
};
// The JSON name of a named button ("stop", "mute"... "stopAll"); nullptr for Scene, Track and None.
const char* gridButtonName(GridButton b) noexcept;

// The RGB colours of the lights a controller's file can give (Indus, 12/12/2026 22:36, one table state →
// colour per controller, read by the pads, the buttons and the scripts alike): a clip of a track without a colour, a
// clip playing without one, the blink of a clip waiting to start, of one waiting to stop, of a clip recording, and a
// button not active. "rgbColors" in the grid of controller.json, "#RRGGBB" each.
enum class GridRgb : uint8_t { Clip, Playing, Queued, Stopping, Recording, Button, Count };
inline constexpr std::array<uint32_t, size_t(GridRgb::Count)> kGridRgbDefaults{0xF0C000, 0x00FF00, 0x00FF00,
                                                                             0xFF0000, 0xFF0000, 0xFFFFFF};

struct GridLayout {
    GridLayout() = default;
    GridLayout(int r, int c, int first) : rows(r), cols(c), firstNote(first) {}
    int rows = 8, cols = 8;  // grid size in pads, 1 to kGridMaxSize each
    int firstNote = 36;  // note of the bottom left pad, 0 to 127
    // A controller's file (plugincore/Controllers.h) can give more: the note of each pad (row by row from the
    // top, rows × cols of them; empty: from firstNote as above), the channel the lights are sent on (1-16; the pads are
    // read on any), and the velocity of each light (off, clip, playing, queued, stopping).
    std::vector<int> notes;
    int channel = 1;
    // off, clip, playing, queued, stopping, then recording and waiting to record (-1: as stopping), and a
    // note's held step (-1: the Launchpads' dim yellow 15 with the default clip, the clip's otherwise).
    std::array<int, 8> colors{0, 13, 21, 21, 5, -1, -1, -1};  // queued green as playing (red before)
    std::array<uint32_t, size_t(GridRgb::Count)> rgbColors = kGridRgbDefaults;
    int recColor() const noexcept { return colors[5] >= 0 ? colors[5] : colors[4]; }
    int recQueuedColor() const noexcept { return colors[6] >= 0 ? colors[6] : colors[4]; }
    int heldColor() const noexcept { return colors[7] >= 0 ? colors[7] : colors[1] == 13 ? 15 : colors[1]; }
    // Pads in the colours of the tracks (Indus, 19/11/2026 15:07): the velocity of each of the 16 track colours
    // (-1: not given; a clip of a track without a colour, or of a colour not given, keeps `colors`), and the channel a
    // playing clip is sent on in its colour (0: none, `colors` playing then; 3 makes a Launchpad's pad pulse).
    std::array<int, 16> trackColors{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    int pulseChannel = 0;
    // Pads lit in RGB by a message of the controller's own: its bytes, kRgbNote, kRgbIndex (the pad from the
    // top left, row by row), kRgbRed, kRgbGreen, kRgbBlue standing for the values, each colour 0 to rgbMax. Empty: the
    // velocities above. With it, a clip shows its track's colour dimmed, a playing one at full, the waiting ones blink.
    std::vector<int> rgb;
    int rgbMax = 127;
    // The RGB messages that follow one another sent as one SysEx (the Launchpad Pro MK3's 03h takes up to 106
    // colours): the bytes they share at their start ("batch" in "rgb"; 0: one message a pad), then each one's own
    // bytes up to its F7, at most rgbBatchMax of them.
    int rgbBatch = 0;
    int rgbBatchMax = 100;
    // Where the merged SysEx gives the length of what follows it, up to its F7 left out, in two 7-bit bytes, high first
    // ("batchLength" in "rgb", the Fire's 5; -1: none), written again as colours are added (O1).
    int rgbBatchLength = -1;
    static constexpr int kRgbNote = -1, kRgbIndex = -2, kRgbRed = -3, kRgbGreen = -4, kRgbBlue = -5;
    GridButtons buttons;
    // The Tracker's lines of one track (Indus, 13/12/2026 13:57, the FLkey's step sequencer as in FL Studio):
    // every pad a line of the current track, row after row ("lines": "track"), rather than a row a track.
    bool linesTrack = false;
    // The pad index the RGB message's {index} stands for, by pad (row by row from the top); empty: row * cols + col.
    // Set by transposed() so that a grid turned a quarter keeps each pad's own index.
    std::vector<int> index;
    bool operator==(const GridLayout&) const = default;
    // The grid turned a quarter (Indus, 20/12/2026 17:05-17:16, the patterns horizontal in the Session, the
    // Tracker's lines vertical): pad (col, row) of the result is pad (row, col) of this one, its notes and {index}
    // kept, the scene buttons (one a row) becoming the track buttons (one a column) and the other way round.
    GridLayout transposed() const;
    int indexOf(int col, int row) const noexcept {
        return index.empty() ? row * cols + col : index[size_t(row * cols + col)];
    }
    // Brought into range: 1 to kGridMaxSize rows and columns, the last pad's note at most 127 (the notes given kept
    // when there is one per pad, each 0-127; without them, at most 128 pads: the rows beyond dropped), the channel
    // 1-16, the velocities 0-127.
    GridLayout clamped() const noexcept;
    int pads() const noexcept { return rows * cols; }
    // Note of the pad at (col, row from the top); the pad of a note (-1: none).
    int noteOf(int col, int row) const noexcept;
    int padOf(int note) const noexcept;
};

// One raw MIDI message (3 bytes for a note on) to send to the grid.
using GridMessage = std::vector<uint8_t>;

// A press on a pad (a note on of velocity > 0, any channel): its column and its row from the top; false otherwise.
bool gridDecode(const GridLayout& g, const uint8_t* data, size_t size, int& col, int& row) noexcept;
// A pad released (a note off, or a note on of velocity 0): its column and row from the top; false otherwise.
bool gridDecodeOff(const GridLayout& g, const uint8_t* data, size_t size, int& col, int& row) noexcept;

// A pad off, holding a clip, playing it, waiting for the next loop to start or to stop; a clip recording, or waiting
// to start recording.
// Held (Indus, 13/12/2026 10:49): a step of the Piano Roll's grid that a note started before still holds,
// dimmed beside its start, as the Push's step sequencer shows a note's length.
enum class GridLight : uint8_t { Off, Clip, Playing, Queued, Stopping, Recording, RecQueued, Held };
// The lights of the pads, row by row from the top (rows × cols).
using GridLights = std::vector<GridLight>;
// The track colour of each pad, as the lights (0: none, 1-16 the palette of the tracks).
using GridTints = std::vector<uint8_t>;

// The colours of the 16 track colours (0xRRGGBB), as pluginui's trackColor (test_session_window checks they
// match).
inline constexpr std::array<uint32_t, 16> kGridTrackRgb = {
    0xE05858, 0xF09040, 0xF0B838, 0xE8E048, 0xB0D848, 0x60C060, 0x48B8A0, 0x58C8E0,
    0x70A8F0, 0x6880E8, 0x9080E8, 0xB078E0, 0xD870C8, 0xF098B8, 0xB88858, 0x989898};
// RGB colour (0xRRGGBB) of a pad's light with its track colour (0: none), for the layouts in RGB.
// `pulse` (0 to kGridPulses - 1): how far into the beat a playing clip is (Indus, 10/12/2026 02:20-02:29, the
// clips playing pulse at the tempo, as in Ableton Live; 0 when stopped): full at the beat, down by quarters to dark in
// the middle of the beat, then up again (Indus, 27/12/2026 22:07, 100, 75, 50, 25, 0, 25, 50, 75 %, « une
// véritable pulsation »; down to a quarter before). A clip not playing is at full.
constexpr int kGridPulses = 8;
// How far a pulse is from the beat, 0 (at the beat) to kGridPulses / 2 (the middle of the beat).
constexpr int gridPulseDepth(int pulse) noexcept {
    const int k = pulse < 0 ? 0 : pulse >= kGridPulses ? kGridPulses - 1 : pulse;
    return k <= kGridPulses / 2 ? k : kGridPulses - k;
}
uint32_t gridPadRgb(GridLight l, int tint, bool blinkOn, int pulse = 0) noexcept;
uint32_t gridPadRgb(const GridLayout& g, GridLight l, int tint, bool blinkOn, int pulse = 0) noexcept;  // its table

// The colour of a light, the one calculation of every light of a controller: its channel and velocity for
// the layouts lit by velocity, its RGB for those lit in RGB, as a pad's (`button` false: pulsing with `pulse`) or a
// button's (never pulsing; not active white, or the velocity buttons.dim). The renders below, the buttons' and the
// scripts' (stym.grid.light, on_lights) all read it.
struct GridColor {
    int channel = 1;
    int velocity = 0;
    uint32_t rgb = 0;
    bool operator==(const GridColor&) const = default;
};
GridColor gridLightColor(const GridLayout& g, GridLight l, int tint, bool blinkOn, int pulse = 0,
                         bool button = false) noexcept;

// Velocity of a light; `blinkOn`: the blinking lights' phase (lit or off).
int gridVelocity(GridLight l, bool blinkOn) noexcept;
// The same with the velocities of a layout (GridLayout::colors).
int gridVelocity(const GridLayout& g, GridLight l, bool blinkOn) noexcept;
// Message thread (the editor's timer); allocates the returned messages. `before` and `blinkBefore` are the lights and
// phase last sent, so that only the changes are written.
// The note on messages that light `now`: all of them without `before`, otherwise those whose velocity changed.
// `tints` (or nullptr) the track colours of `now`, `tintsBefore` those of `before`.
// The RGB SysEx of `msgs` that follow one another, with the layout's rgbBatch bytes in common, merged; the
// other messages kept, in their order.
std::vector<GridMessage> gridBatch(const GridLayout& g, std::vector<GridMessage> msgs);
std::vector<GridMessage> gridRender(const GridLayout& g, const GridLights& now, bool blinkOn,
                                    const GridLights* before, bool blinkBefore, const GridTints* tints = nullptr,
                                    const GridTints* tintsBefore = nullptr, int pulse = 0, int pulseBefore = 0);
// Channel (1-16) and velocity of a pad's light with its track colour (0: none).
// Without RGB nor a pulse channel, a playing clip shows the clip's light in the second half of the beat.
std::pair<int, int> gridPadLight(const GridLayout& g, GridLight l, int tint, bool blinkOn, int pulse = 0) noexcept;
// All the pads off.
std::vector<GridMessage> gridOff(const GridLayout& g);

// A button pressed or released: which one, its index among the scenes or tracks, and whether it is a press
// (a note on or a CC above 0); GridButton::None for a message that is no button of the layout's.
struct GridButtonHit {
    GridButton button = GridButton::None;
    int index = 0;
    bool press = false;
};
GridButtonHit gridButtonDecode(const GridLayout& g, const uint8_t* data, size_t size) noexcept;
// The light of a button, in a colour of the tracks' palette (0: the layout's colours), never pulsing: Clip dimmed (in
// RGB the colour at a quarter, by velocity buttons.dim), Playing at full (the colour's velocity), Queued and Stopping
// blinking as a pad's.
struct GridButtonLight {
    GridKey key;
    GridLight light = GridLight::Off;
    uint8_t tint = 0;
    bool operator==(const GridButtonLight&) const = default;
};
// The messages that light the buttons of `now`: all of them without `before` (or a `before` of other buttons),
// otherwise those whose message changed. A button lit by a note gets a note on, by a CC a CC; in RGB the layout's
// message with the button's number for {note} and {index}.
std::vector<GridMessage> gridButtonRender(const GridLayout& g, const std::vector<GridButtonLight>& now, bool blinkOn,
                                          const std::vector<GridButtonLight>* before, bool blinkBefore);

}  // namespace stym::plugin
