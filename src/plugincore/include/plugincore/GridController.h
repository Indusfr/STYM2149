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
    std::array<int, 5> colors{0, 13, 21, 21, 5};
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
    static constexpr int kRgbNote = -1, kRgbIndex = -2, kRgbRed = -3, kRgbGreen = -4, kRgbBlue = -5;
    bool operator==(const GridLayout&) const = default;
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

// A pad off, holding a clip, playing it, waiting for the next loop to start or to stop.
enum class GridLight : uint8_t { Off, Clip, Playing, Queued, Stopping };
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
uint32_t gridPadRgb(GridLight l, int tint, bool blinkOn) noexcept;

// Velocity of a light; `blinkOn`: the blinking lights' phase (lit or off).
int gridVelocity(GridLight l, bool blinkOn) noexcept;
// The same with the velocities of a layout (GridLayout::colors).
int gridVelocity(const GridLayout& g, GridLight l, bool blinkOn) noexcept;
// Message thread (the editor's timer); allocates the returned messages. `before` and `blinkBefore` are the lights and
// phase last sent, so that only the changes are written.
// The note on messages that light `now`: all of them without `before`, otherwise those whose velocity changed.
// `tints` (or nullptr) the track colours of `now`, `tintsBefore` those of `before`.
std::vector<GridMessage> gridRender(const GridLayout& g, const GridLights& now, bool blinkOn,
                                    const GridLights* before, bool blinkBefore, const GridTints* tints = nullptr,
                                    const GridTints* tintsBefore = nullptr);
// Channel (1-16) and velocity of a pad's light with its track colour (0: none).
std::pair<int, int> gridPadLight(const GridLayout& g, GridLight l, int tint, bool blinkOn) noexcept;
// All the pads off.
std::vector<GridMessage> gridOff(const GridLayout& g);

}  // namespace stym::plugin
