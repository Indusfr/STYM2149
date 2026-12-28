// STYM2149 — pluginui: the Player view of the main window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/PlayerView.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "gemui/Controls.h"
#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Look.h"
#include "gemui/Menu.h"
#include "pluginui/IconData.h"
#include "pluginui/PlayerHost.h"
#include "plugincore/RegisterImport.h"
#include "plugincore/ReplayBinImport.h"
#include "plugincore/YmTune.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Painter;
using gemui::Rect;
namespace colors = gemui::colors;

namespace {

constexpr const char* kListPref = "playerList";      // the playlist's paths, one per line
constexpr const char* kAddedPref = "playerAdded";    // the files' paths in the order they were added
constexpr const char* kSortPref = "playerSort";      // the sort of the list, -1 None to 5 Favourites
constexpr const char* kListAtPref = "playerListAt";  // the entry last played, -1: none
constexpr const char* kRandomPref = "playerRandom";  // Random: 1 on
constexpr const char* kPlayedPref = "playerPlayed";  // Random: the files played, one per line, in that order
constexpr const char* kRoundPref = "playerRoundFirst";  // Random + Repeat: the first title of the round (review, E3)
constexpr const char* kXfadePref = "playerXfade";    // cross-fade in seconds, 0: none
constexpr const char* kFadeModePref = "playerFadeMode";  // 0 No fade, 1 Cross-fade, 2 Fade out, 3 Fade out/in
constexpr std::array<const char*, 4> kFadeModes = {"No fade", "Cross-fade", "Fade out", "Fade out/in"};
constexpr const char* kListFilePref = "playerListFile";  // the playlist file of the list, for Save
// The list as last loaded from or saved to a playlist file (its M3U text): another one loaded asks first when the list
// differs from it.
constexpr const char* kListSavedPref = "playerListSaved";
constexpr const char* kFoldedPref = "playerFolded";      // the files whose subsongs are hidden, one per line
constexpr const char* kRegVoicePref = "playerRegVoice";  // the channel of the register monitor, 0 A to 2 C
constexpr const char* kScopeDmaPref = "playerScopeDma";  // the oscilloscope on the DMA sound, 1
constexpr const char* kRemovedPref = "playerRemoved";    // the subsongs removed, "path<TAB>2 4 5" per file
// What is known of the files: a line each, "path<TAB>subsongs<TAB>default<TAB>seconds seconds...
// <TAB>title<TAB>author<TAB>name of subsong 1<TAB>...".
constexpr const char* kInfoPref = "playerLengths";
constexpr const char* kLoudnessCachePref = "playerLoudnessCache";  // a line per title, key, LUFS, peak
constexpr const char* kLengthPref = "playerDuration";  // Settings > Duration: "m:ss" or "ss"
// Settings > Default length (seconds, 0: none), the stereo width (0 Mono, 1 ABC, 2 ACB; percent), the
// favourites (a key per line), Recent files and History (a line each, the latest first), Repeat (1 on).
constexpr const char* kDefaultLengthPref = "playerDefaultLength";
constexpr const char* kStereoPref = "playerStereo";
constexpr const char* kWidthPref = "playerWidth";
constexpr const char* kFavouritesPref = "playerFavourites";
constexpr const char* kLoopsPref = "playerLoops";  // the titles' own Loops, "path<TAB>subsong<TAB>passes"
constexpr const char* kRecentPref = "playerRecent";
constexpr const char* kHistoryPref = "playerHistory";
constexpr const char* kRepeatPref = "playerRepeat";
constexpr std::array<const char*, 3> kStereoNames = {"Mono", "ABC", "ACB"};
// VOICES' tooltip in Multi-PSG and 16 to 64 channels; the three voices' is set in the constructor.
constexpr const char* kPsgTip =
    "The voices of the PSG shown: level (hatched: the envelope, striped: a Digidrum), T tone, N noise, E envelope, D "
    "Digidrum, tone period and note; click a voice to show its registers in the register monitor. On an STE, the DMA "
    "row: click it to show that PSG's DMA sound alone in the oscilloscope\n"
    "Above them, every PSG: < and >, or a click on a PSG's bars, shows it\n"
    "M cuts a voice, S keeps it alone with the others soloed; never in the exports";
constexpr const char* kStudioTip =
    "The tracks: their level from -48 to 0 dB, under each T, N and E of what it plays now (D: a sample)\n"
    "Click a track to mute it, right click to solo it; never in the exports";
constexpr std::array<int, 6> kSleepMinutes = {15, 30, 45, 60, 90, 120};
constexpr int kProbesPerTick = 8;                      // files read at each tick
constexpr size_t kProbeMaxBytes = size_t(64) << 20;    // as File > Play (kMaxFileBytes)
constexpr double kGapAhead = 5;  // seconds before the end of a title, the next one queued
constexpr size_t kUndoSteps = 100;                     // Undo steps of the list kept
constexpr double kFramePad = 12;                     // the frames' content, from their edges
constexpr double kLegend = 26;                       // the content under the legend's line
constexpr double kGapY = 12;                         // between two frames

// The extensions of File > Play... (PlayerHost::kPlayPatterns); of Quartet, the score alone (its set found
// beside it).
constexpr std::array<std::string_view, 26> kPlayable = {
    ".ym",  ".ym2", ".ym3", ".ym5", ".ym6", ".sndh", ".snd",  ".sc68", ".pt3",  ".vgm",     ".vgz",    ".mys",    ".myv",
    ".ymt", ".tpm", ".aks", ".xm",  ".mod", ".s3m",  ".okt",  ".4v",   ".stym", ".stympat", ".stymsng", ".bin", ".syr"};

// The file's name, and its folder without the trailing separator ("" for a bare name).
std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string folderOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

constexpr size_t kM3uMaxBytes = 4 << 20;  // a playlist file, 4 MB at most
constexpr size_t kReplayBinMaxBytes = 4 << 20;  // a.bin of a folder read to tell a Replay BIN (review, E2)
constexpr const char* kM3uRemoved = "#STYM2149-REMOVED:";  // the line of a file's subsongs removed
constexpr const char* kM3uSubsong = "#STYM2149-SUBSONG:";  // the line of a subsong's entry
constexpr const char* kM3uLoops = "#STYM2149-LOOPS:";  // the line of a file's Loops, subsong=passes

// "$01C0": `digits` upper-case hexadecimal digits after a $, as the register monitor writes them.
std::string hex(unsigned v, int digits) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "$%0*X", digits, v);
    return buf;
}

// The text cut to `w` px, "..." at its end.
std::string fitted(std::string t, double w, int px) {
    if (gemui::Font::width(t, px, 0, gemui::Face::kSystem) <= w) return t;
    while (!t.empty() && gemui::Font::width(t + "...", px, 0, gemui::Face::kSystem) > w) {
        t.pop_back();
        while (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0x80) t.pop_back();  // a whole UTF-8 character
    }
    return t + "...";
}

// The icons of Previous, Next and Random under the playlist (Indus, 05/11/2026 04:49), those of the PLAYER
// transport above: Previous is Begin's bar and triangle, Next its mirror (Next file), Random two crossed arrows
// (shuffle) drawn on the same 20 × 20 grid, its strokes 2 px as the loop's.
constexpr uint8_t kShuffleBits[60] = {
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x02, 0x00,  // ..............#.....
    0x00, 0x03, 0x00,  // ..............##....
    0x38, 0x0F, 0x80,  // ..###.......#####...
    0x3C, 0x1F, 0x80,  // ..####.....######...
    0x06, 0x33, 0x00,  // .....##...##..##....
    0x03, 0x62, 0x00,  // ......##.##...#.....
    0x01, 0xC0, 0x00,  // .......###..........
    0x01, 0xC0, 0x00,  // .......###..........
    0x03, 0x62, 0x00,  // ......##.##...#.....
    0x06, 0x33, 0x00,  // .....##...##..##....
    0x3C, 0x1F, 0x80,  // ..####.....######...
    0x38, 0x0F, 0x80,  // ..###.......#####...
    0x00, 0x03, 0x00,  // ..............##....
    0x00, 0x02, 0x00,  // ..............#.....
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
};
const gemui::Bitmap kShuffle{20, 20, kShuffleBits};
// Repeat the playlist: a loop of two arrows, square, apart from the round Loop of PLAYER.
constexpr uint8_t kRepeatBits[60] = {
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x08, 0x00,  // ............#.......
    0x00, 0x0C, 0x00,  // ............##......
    0x3F, 0xFE, 0x00,  // ..#############.....
    0x3F, 0xFC, 0x00,  // ..############......
    0x30, 0x08, 0x00,  // ..##........#.......
    0x30, 0x00, 0xC0,  // ..##............##..
    0x30, 0x00, 0xC0,  // ..##............##..
    0x30, 0x00, 0xC0,  // ..##............##..
    0x31, 0x00, 0xC0,  // ..##...#........##..
    0x03, 0x00, 0xC0,  // ......##........##..
    0x07, 0xFF, 0xC0,  // .....#############..
    0x03, 0xFF, 0xC0,  // ......############..
    0x01, 0x00, 0x00,  // .......#............
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
};
const gemui::Bitmap kRepeat{20, 20, kRepeatBits};
// Favourites only: a star, its strokes 2 px.
constexpr uint8_t kStarBits[60] = {
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x60, 0x00,  // .........##.........
    0x00, 0x60, 0x00,  // .........##.........
    0x00, 0xF0, 0x00,  // ........####........
    0x00, 0xF0, 0x00,  // ........####........
    0x01, 0x98, 0x00,  // .......##..##.......
    0xFE, 0x0F, 0xE0,  // #######.....#######.
    0x60, 0x00, 0x60,  // .##..............##.
    0x30, 0x00, 0xC0,  // ..##............##..
    0x18, 0x01, 0x80,  // ...##..........##...
    0x0C, 0x03, 0x00,  // ....##........##....
    0x0C, 0x03, 0x00,  // ....##........##....
    0x18, 0x61, 0x80,  // ...##....##....##...
    0x18, 0xF1, 0x80,  // ...##...####...##...
    0x31, 0x98, 0xC0,  // ..##...##..##...##..
    0x36, 0x06, 0xC0,  // ..##.##......##.##..
    0x3C, 0x03, 0xC0,  // ..####........####..
    0x30, 0x00, 0xC0,  // ..##............##..
    0x00, 0x00, 0x00,  // ....................
    0x00, 0x00, 0x00,  // ....................
};
const gemui::Bitmap kStar{20, 20, kStarBits};
// The small star of a favourite's line, 7 × 7: the rows' runs (x, width).
constexpr std::array<std::array<std::pair<int, int>, 2>, 7> kLineStar = {{
    {{{3, 1}, {0, 0}}}, {{{3, 1}, {0, 0}}}, {{{0, 7}, {0, 0}}}, {{{1, 5}, {0, 0}}},
    {{{2, 3}, {0, 0}}}, {{{1, 2}, {4, 2}}}, {{{1, 1}, {5, 1}}}}};
// Padding and minimum width, a little less than those of the transport (.tbar.big .btn, 14 and 46) so that
// Play/Stop finds its place (Indus, 05/11/2026 09:04); the row keeps the text buttons' height.
constexpr int kIconPadX = 10, kIconButtonW = 38;

}  // namespace

namespace {

// The lists kept in the preferences are one entry per line: split (empty lines dropped) and joined back.
std::vector<std::string> splitLines(const std::string& all) {
    std::vector<std::string> out;
    for (size_t from = 0; from < all.size();) {
        const size_t nl = all.find('\n', from);
        std::string line = all.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
        if (!line.empty()) out.push_back(std::move(line));
        if (nl == std::string::npos) break;
        from = nl + 1;
    }
    return out;
}

std::string joined(const std::vector<std::string>& v) {
    std::string all;
    for (const std::string& p : v) all += (all.empty() ? "" : "\n") + p;
    return all;
}

}  // namespace

// ------------------------------------------------------------------------------------------- VoiceMeters

void VoiceMeters::setState(const std::array<uint8_t, 14>& regs, double clockHz, bool loaded, bool playing,
                           const std::array<float, 3>& channels, uint8_t digi) {
    if (regs == regs_ && clockHz == clock_ && loaded == loaded_ && playing == playing_ && channels == channels_ &&
        digi == digi_)
        return;
    if (loaded != loaded_ || playing != playing_) stripDirty_ = true;
    loaded_ = loaded;
    playing_ = playing;
    repaint();
    if (psgMode()) return;  // the PSG chosen's, from setPsgs
    digi_ = digi;
    regs_ = regs;
    clock_ = clockHz;
    channels_ = channels;
}

void PlayerView::readNoteNames() {
    static constexpr std::array<const char*, 12> kEnglish = {"C",  "C#", "D",  "D#", "E",  "F",
                                                             "F#", "G",  "G#", "A",  "A#", "B"};
    static constexpr std::array<const char*, 12> kLatin = {"Do",  "Do#", "Re",   "Re#", "Mi",  "Fa",
                                                           "Fa#", "Sol", "Sol#", "La",  "La#", "Si"};
    const bool latin = m_.host_.prefOn("noteNames", false);
    std::array<std::string, 12> names;
    for (size_t i = 0; i < 12; ++i) names[i] = latin ? kLatin[i] : kEnglish[i];
    setNoteNames(names);
}

void VoiceMeters::setNoteNames(const std::array<std::string, 12>& names) {
    if (names == names_) return;
    names_ = names;
    stripDirty_ = true;
    repaint();
}

// YM2149 registers: R7 is the mixer, bit v low = tone on for voice v, bit v + 3 low = noise on; R8 + v is the
// volume (bits 0-3) with bit 4 set for the envelope's mode; the tone period is 12 bits, R(2v) low and R(2v + 1) bits
// 0-3 high. The tone's frequency is clock / (16 × TP).
std::string VoiceMeters::voiceText(int v) const {
    if (!loaded_) return "--- - -";
    const uint8_t mix = regs_[7], vol = regs_[size_t(8 + v)];
    const bool tone = !(mix & (1u << v)), noise = !(mix & (8u << v)), env = (vol & 0x10) != 0;
    const unsigned tp = regs_[size_t(2 * v)] | unsigned(regs_[size_t(2 * v + 1)] & 0x0F) << 8;
    std::string s;
    s += tone ? 'T' : '-';
    s += noise ? 'N' : '-';
    s += env ? 'E' : '-';
    s += " " + hex(tp, 4) + " ";
    // The note nearest to the tone's frequency clock / (16 × TP), when the voice plays its tone and can be heard.
    if (tone && tp > 0 && ((vol & 0x0F) > 0 || env)) {
        const double hz = clock_ / (16.0 * tp);
        s += noteName(int(std::lround(69 + 12 * std::log2(hz / 440.0))));
    } else {
        s += "-";
    }
    return s;
}

bool VoiceMeters::digiShown(int v) const noexcept {
    return loaded_ && playing_ && v >= 0 && v < 3 && (digi_ >> v & 1u) && !(regs_[size_t(8 + v)] & 0x10);
}

int VoiceMeters::voiceCells(int v) const {
    if (!loaded_ || !playing_) return 0;  // stopped: at rest
    const uint8_t vol = regs_[size_t(8 + v)];
    if (vol & 0x10) return -1;  // envelope's mode: its level is not in the registers, the cells hatched
    const bool tone = !(regs_[7] & (1u << v)), noise = !(regs_[7] & (8u << v));
    // A Digidrum: what the voice sounds, as with its tone and noise off, whatever the mixer says.
    if (digiShown(v) || (!tone && !noise)) {
        // Its volume alone, which sounds as it moves: the highest volume whose level (2v + 1, one channel
        // alone) what the channel sounded reaches. kMixTable: the chip's measured mixing table, indexed by the three
        // channels' 5-bit levels; an index under 32 is one channel alone, and a 4-bit volume k sounds at level 2k + 1.
        const double a = double(channels_[size_t(v)]) * ymcore::tables::kMixTable[31];
        int cells = 0;
        for (int k = 1; k < 16; ++k)
            if (double(ymcore::tables::kMixTable[2 * k + 1]) <= a * 1.0001) cells = k;
        return cells;
    }
    // "$0000 -": no tone, no noise, no envelope.
    const unsigned tp = regs_[size_t(2 * v)] | unsigned(regs_[size_t(2 * v + 1)] & 0x0F) << 8;
    return tp > 0 || noise ? vol & 0x0F : 0;
}

std::string VoiceMeters::noteName(int note) const {
    if (note < 0 || note >= 128) return "-";
    return names_[size_t(note % 12)] + std::to_string(note / 12 - 1);
}

void VoiceMeters::setTracks(std::vector<Host::YmPlayer::DmaTrack> tracks) {
    if (tracks == tracks_) return;
    tracks_ = std::move(tracks);
    repaint();
}

int VoiceMeters::trackCells(float level) noexcept {
    if (!(level > 0)) return 0;
    return std::clamp(15 + int(std::floor(20 * std::log10(double(level)) / 3 + 0.5)), 0, 15);
}

std::string VoiceMeters::trackText(int row) const {
    if (row < 0 || row >= int(tracks_.size())) return "";
    const Host::YmPlayer::DmaTrack& t = tracks_[size_t(row)];
    std::string s = std::to_string(t.number) + " ";
    if (t.slot < 0) return s + "-- ---";
    const std::string n = std::to_string(t.slot + 1);
    s += (n.size() < 2 ? "0" + n : n) + " " + (t.note >= 0 ? noteName(t.note) : std::string("---"));
    if (!t.name.empty()) s += " " + t.name;
    return s;
}

std::string VoiceMeters::footText() const {
    if (!loaded_) return "Noise -  Env -  Shape -";
    const unsigned np = regs_[6] & 0x1F, ep = regs_[11] | unsigned(regs_[12]) << 8, shape = regs_[13] & 0x0F;
    return "Noise " + hex(np, 2) + "  Env " + hex(ep, 4) + "  Shape " + hex(shape, 1);
}

void VoiceMeters::setChosenShown(bool shown) {
    if (shown == chosenShown_) return;
    chosenShown_ = shown;
    repaint();
}

void VoiceMeters::setChosen(int voice) {
    voice = std::clamp(voice, 0, 2);
    if (voice == chosen_) return;
    chosen_ = voice;
    repaint();
}

void VoiceMeters::setDmaChosen(bool on) {
    if (on == dmaChosen_) return;
    dmaChosen_ = on;
    repaint();
}

void VoiceMeters::setMutes(uint8_t mute, uint8_t solo) {
    if (mute == mute_ && solo == solo_) return;
    mute_ = mute;
    solo_ = solo;
    repaint();
}

// M and S at the right end of a row, 16 px square as T, N, E and D.
Rect VoiceMeters::muteRect(int voice, bool solo) const noexcept {
    const Rect r = bounds();
    return {r.right() - (solo ? 16 : 34), r.y + rowsTop() + voice * kRow + 4, 16, 16};
}

// The row under the press: M or S (or Ctrl/Alt+click) mute or solo it, otherwise the voice is picked for the register
// monitor, or the DMA row toggles the oscilloscope on the DMA sound.
void VoiceMeters::mouseDown(const gemui::MouseEvent& e) {
    // 16 to 64 channels: a click on a track's meter mutes it, a right click solos it.
    if (studio()) {
        const int t = trackAt(e.pos);
        if (t >= 0 && onTrackMute) onTrackMute(t, e.button == gemui::MouseButton::Right);
        return;
    }
    if (!tracks_.empty()) return;  // the DMA tracks: no registers to show
    // Multi-PSG: a click in the strip shows that PSG.
    if (psgMode() && e.pos.y - bounds().y < rowsTop()) {
        const int k = stripAt(e.pos);
        if (k >= 0 && e.button == gemui::MouseButton::Left && onPsg) onPsg(k);
        return;
    }
    const int v = int(std::floor((e.pos.y - bounds().y - rowsTop()) / kRow));
    if (e.button != gemui::MouseButton::Left) return;
    // M or S, or Ctrl+click and Alt+click on the row.
    if (onMute && v >= 0 && (v < 3 || (v == 3 && dmaRow()))) {
        for (const bool solo : {false, true})
            if (muteRect(v, solo).contains(e.pos)) {
                onMute(v, solo);
                return;
            }
        if (e.mods.ctrl || e.mods.alt) {
            onMute(v, e.mods.alt);
            return;
        }
    }
    if (v >= 0 && v < 3 && onPick) onPick(v);
    if (v == 3 && dmaRow() && onDma) onDma();  // its name or its cells
}

namespace {

// A level LED of the Color look (Indus, 18/11/2026 05:40): in relief, in the colour of what plays (green the
// tone, noise and DMA, blue the envelope, orange a Digidrum), the top cells yellow then red as peaks; unlit, a dark
// shade of its colour, sunk. Lit, a white glint at the top left of its dome.
enum class LedKind { Tone, Envelope, Digi };
gemui::Color ledColour(LedKind k, int cell, bool peaks) {
    if (peaks && cell >= 13) return gemui::rgb(0xE8, 0x20, 0x20);
    if (peaks && cell >= 10) return gemui::rgb(0xF4, 0xD4, 0x20);
    switch (k) {
    case LedKind::Envelope: return gemui::rgb(0x38, 0x78, 0xF0);
    case LedKind::Digi: return gemui::rgb(0xF4, 0x8C, 0x18);
    case LedKind::Tone: break;
    }
    return gemui::rgb(0x30, 0xD0, 0x30);
}
gemui::Color shade(gemui::Color c, double f) {
    const auto ch = [&](int s) { return std::clamp(int(std::lround(double(c >> s & 0xFF) * f)), 0, 255); };
    return gemui::rgb(uint32_t(ch(16)), uint32_t(ch(8)), uint32_t(ch(0)));
}
gemui::Color lighten(gemui::Color c) {
    const auto ch = [&](int s) { const int v = int(c >> s & 0xFF); return v + (255 - v) / 2; };
    return gemui::rgb(uint32_t(ch(16)), uint32_t(ch(8)), uint32_t(ch(0)));
}
void colourLed(Painter& p, const Rect& cell, bool lit, gemui::Color c) {
    p.frame(cell, 1, colors::kBlack);
    const Rect in = cell.inset(1);
    if (in.w <= 0 || in.h <= 0) return;
    const gemui::Color face = lit ? c : shade(c, 0.28);
    p.fill(in, face);
    if (in.w < 3 || in.h < 3) return;
    // Light at the top left and shadow at the bottom right when lit (raised), the other way round when off (sunk).
    const gemui::Color hi = lit ? lighten(c) : shade(c, 0.12), lo = lit ? shade(c, 0.55) : shade(c, 0.4);
    p.fill({in.x, in.y, in.w, 1}, hi);
    p.fill({in.x, in.y, 1, in.h}, hi);
    p.fill({in.x, in.bottom() - 1, in.w, 1}, lo);
    p.fill({in.right() - 1, in.y, 1, in.h}, lo);
    // Lit, a glint at the top left of the dome, as on a varnished bulb (Indus, 18/11/2026 13:22).
    if (lit) {
        p.fill({in.x + 1, in.y + 1, std::min(2, in.w - 2), 1}, colors::kWhite);
        if (in.h > 4) p.pixel(in.x + 1, in.y + 2, colors::kWhite);
    }
}

}  // namespace

// The DMA tracks: eight rows of 11 px to a column, one to four columns across the width; in each, the number,
// the 15 cells as wide as they fit (those of the voices in one column), the sample and the note, and the name when
// there is room. Four columns leave the sample out.
void VoiceMeters::paintTracks(Painter& p) {
    const Rect r = bounds();
    constexpr int kTrackRow = kHeight / 8;
    const int n = int(tracks_.size()), cols = n > 16 ? 4 : n > 8 ? 2 : 1;
    const int cw = r.w / cols, textW = cols == 4 ? 24 : 48;
    const int pitch = std::clamp((cw - 20 - 8 - textW - 4) / 15, 3, 12);
    const gemui::RawText raw;  // numbers, note names and sample names: never translated
    for (int i = 0; i < n; ++i) {
        const Host::YmPlayer::DmaTrack& t = tracks_[size_t(i)];
        const int x = r.x + (i / 8) * cw, y = r.y + (i % 8) * kTrackRow;
        const std::string num = std::to_string(t.number);
        p.text(num, x + 16 - 8 * int(num.size()), y + 1, 12, colors::kBlack);
        const int lit = playing_ ? trackCells(t.level) : 0;  // stopped: at rest
        for (int c = 0; c < 15; ++c) {
            const Rect cell{x + 20 + c * pitch, y + 2, std::max(2, pitch - 2), 7};
            if (gemui::falconLook()) {
                colourLed(p, cell, c < lit, ledColour(LedKind::Tone, c, true));
                continue;
            }
            if (c < lit) p.fill(cell, colors::kBlack);
            p.frame(cell, 1, colors::kBlack);
        }
        const std::string row = trackText(i);
        std::string text = row.substr(num.size() + 1);  // without the number
        if (cols == 4) text = text.size() >= 6 ? text.substr(3, 3) : text;  // the note alone
        const int tx = x + 20 + 15 * pitch + 6;
        p.text(fitted(text, cw - (tx - x) - 4, 12), tx, y + 1, 12, colors::kBlack);
    }
}

void VoiceMeters::setDma(bool ste, float level) {
    if (psgMode()) return;  // each PSG's own (showPsg)
    if (ste == ste_ && (level == dmaLevel_ || !dmaRow())) return;
    ste_ = ste;
    dmaLevel_ = level;
    repaint();
}

// A row per voice (and the DMA row on the STE): its letter, T N E D, the 15 level cells, the period and note, M and S;
// the foot line under them. The DMA tracks of a module instead, by paintTracks.
void VoiceMeters::paint(Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    if (studio()) {
        paintStudio(p);
        return;
    }
    if (!tracks_.empty()) {
        paintTracks(p);
        return;
    }
    if (psgMode()) paintStrip(p);
    const int top = r.y + rowsTop();
    // Multi-PSG: the rows named after their PSG, A3, B3, C3.
    const std::string psgNo = psgMode() ? std::to_string(psg_ + 1) : std::string();
    // M and S of a row, in reverse video while on.
    const auto muteSolo = [&](int v) {
        const gemui::RawText raw;
        for (const bool solo : {false, true}) {
            const Rect b = muteRect(v, solo);
            const bool on = ((solo ? solo_ : mute_) >> v & 1) != 0;
            // In Color, buttons in relief, pressed while on (Indus, 18/11/2026 05:41).
            if (gemui::falconLook()) {
                const gemui::Color ink = gemui::gemButtonFace(p, b, on);
                p.text(solo ? "S" : "M", b.x + 4, b.y + 4, 12, ink, 0, gemui::Face::kSystem);
                continue;
            }
            if (on) p.fill(b, colors::kBlack);
            p.frame(b, 1, colors::kBlack);
            p.text(solo ? "S" : "M", b.x + 4, b.y + 4, 12, on ? colors::kWhite : colors::kBlack, 0, gemui::Face::kSystem);
        }
    };
    static const gemui::Tile hatch = gemui::tiles::halftone(colors::kBlack, colors::kWhite);
    // With the DMA row or a PSG's number, the cells further right, after the name.
    const int sx = nameShift();
    for (int v = 0; v < 3; ++v) {
        const int y = top + v * kRow;
        // The voice the register monitor shows: its letter in reverse video, within the widget, which repaints
        // only its own bounds (Indus, 05/11/2026 20:27).
        // Without the register monitor, no letter in reverse video.
        const bool marked = v == chosen_ && chosenShown_;
        const std::string name = std::string(1, char('A' + v)) + psgNo;
        if (marked) p.fill({r.x, y + 2, 6 + 8 * int(name.size()), 20}, colors::kBlack);
        p.text(name, r.x + 3, y + 4, 16, marked ? colors::kWhite : colors::kBlack);
        const int level = voiceCells(v);
        const bool env = level < 0, digi = digiShown(v);
        // The level in 15 cells of 10 × 16 px, 2 px apart; the envelope's mode hatched over all of them; a Digidrum's
        // in vertical stripes, one pixel column out of two.
        for (int c = 0; c < 15; ++c) {
            const Rect cell{r.x + 18 + sx + c * 12, y + 4, 10, 16};
            // Color: the envelope's mode all blue (its level is the envelope's), a Digidrum orange.
            if (gemui::falconLook()) {
                if (env) colourLed(p, cell, true, ledColour(LedKind::Envelope, c, false));
                else colourLed(p, cell, c < level, ledColour(digi ? LedKind::Digi : LedKind::Tone, c, true));
                continue;
            }
            if (env) p.tile(cell, hatch, {cell.x, cell.y});
            else if (c < level && digi)
                for (int k = 0; k < cell.w; k += 2) p.fill({cell.x + k, cell.y, 1, cell.h}, colors::kBlack);
            else if (c < level) p.fill(cell, colors::kBlack);
            p.frame(cell, 1, colors::kBlack);
        }
        // T, N, E and D (Digidrum): lit in reverse video.
        const std::string t = voiceText(v);
        int fx = r.x + 18 + sx + 15 * 12 + 8;
        for (int k = 0; k < 4; ++k) {
            const Rect box{fx, y + 4, 16, 16};
            const bool on = k < 3 ? t[size_t(k)] != '-' : digi;
            if (on) p.fill(box, colors::kBlack);
            p.frame(box, 1, colors::kBlack);
            p.text(std::string(1, "TNED"[k]), fx + 4, y + 8, 12, on ? colors::kWhite : colors::kBlack, 0,
                   gemui::Face::kSystem);
            fx += 18;
        }
        // The period and the note (note names are the same in every language).
        const gemui::RawText raw;
        p.text(t.substr(4), fx + 8, y + 4, 16, colors::kBlack);
        muteSolo(v);
    }
    int rows = 3;
    if (dmaRow()) {
        // DMA: the level of the STE's DMA sound, as a DMA track's (3 dB a cell); stopped, at rest.
        const int y = top + 3 * kRow;
        // The oscilloscope on the DMA sound alone: its name in reverse video, as a voice's letter.
        if (dmaChosen_) p.fill({r.x, y + 2, 30, 20}, colors::kBlack);
        p.text("DMA", r.x + 3, y + 4, 16, dmaChosen_ ? colors::kWhite : colors::kBlack);
        const int lit = playing_ && loaded_ ? trackCells(dmaLevel_) : 0;
        for (int c = 0; c < 15; ++c) {
            const Rect cell{r.x + 18 + sx + c * 12, y + 4, 10, 16};
            if (gemui::falconLook()) {
                colourLed(p, cell, c < lit, ledColour(LedKind::Tone, c, true));
                continue;
            }
            if (c < lit) p.fill(cell, colors::kBlack);
            p.frame(cell, 1, colors::kBlack);
        }
        muteSolo(3);
        rows = 4;
    }
    p.text(footText(), r.x, top + rows * kRow + 4, 12, colors::kBlack);
}

// ---- Multi-PSG (Indus, 27/11/2026)

void VoiceMeters::setPsgs(std::vector<Host::YmPlayer::Psg> psgs) {
    if (psgs == psgs_) return;
    psgs_ = std::move(psgs);
    stripDirty_ = true;
    psg_ = std::clamp(psg_, 0, std::max(0, int(psgs_.size()) - 1));
    if (psgMode()) showPsg();
    repaint();
}

void VoiceMeters::setPsg(int k) {
    k = std::clamp(k, 0, std::max(0, int(psgs_.size()) - 1));
    if (k == psg_) return;
    psg_ = k;
    if (psgMode()) showPsg();
    repaint();
}

// The rows show the PSG chosen: its registers, its channels and clock, its DMA row on an STE.
void VoiceMeters::showPsg() {
    const Host::YmPlayer::Psg& g = psgs_[size_t(psg_)];
    regs_ = g.regs;
    channels_ = g.channels;
    digi_ = g.digi;
    clock_ = g.clock;
    ste_ = g.dmaLevel >= 0;
    dmaLevel_ = std::max(0.0f, g.dmaLevel);
}

// The chooser at the bottom right, on the foot line: > at the right end, as S; "16 / 16" at most between.
Rect VoiceMeters::prevRect() const noexcept {
    const Rect n = nextRect();
    return {n.x - 6 - 7 * 8 - 6 - 20, n.y, 20, 20};
}

Rect VoiceMeters::nextRect() const noexcept {
    const Rect r = bounds();
    return {r.right() - 20, r.y + rowsTop() + (dmaRow() ? 4 : 3) * kRow, 20, 20};
}

std::string VoiceMeters::psgText() const {
    // « 1/4 », without spaces (Indus, 24/12/2026 08:57).
    return std::to_string(psg_ + 1) + "/" + std::to_string(psgs_.size());
}

namespace {
int stripBars(const std::vector<Host::YmPlayer::Psg>& psgs, int k) { return psgs[size_t(k)].dmaLevel >= 0 ? 4 : 3; }
const std::string kStripNoMarks = "----";
constexpr int kStripY = 12, kStripGap = 3, kStripBarH = 22;  // the strip under the PSGs' numbers
constexpr int kStripMarks = kStripBarH + 4;                  // its marks under the frame of the PSG shown
}  // namespace

// The bars of every PSG across the width, 3 to 10 px each, the PSGs kStripGap apart, centred; the names of the marks
// (and the frame of the PSG shown) at the left kept inside.
Rect VoiceMeters::stripRect(int k) const noexcept {
    const Rect r = bounds();
    const int n = int(psgs_.size());
    if (k < 0 || k >= n) return {};
    int bars = 0;
    for (int i = 0; i < n; ++i) bars += stripBars(psgs_, i);
    constexpr int kLeft = kLabelW + 3;
    const int bw = std::clamp((r.w - kLeft - kStripGap * (n - 1)) / std::max(1, bars), 3, 10);
    int x = std::max(r.x + kLeft, r.x + (r.w - (bw * bars + kStripGap * (n - 1))) / 2);
    for (int i = 0; i < k; ++i) x += bw * stripBars(psgs_, i) + kStripGap;
    return {x, r.y + kStripY, bw * stripBars(psgs_, k), kStripMarks + 4 * kMarkPitch};
}

int VoiceMeters::stripAt(gemui::Point p, int* voice) const noexcept {
    for (int k = 0; k < int(psgs_.size()); ++k) {
        const Rect s = stripRect(k);
        if (!Rect{s.x - 1, s.y, s.w + 2, s.h}.contains(p)) continue;
        if (voice) *voice = std::clamp(int((p.x - s.x) / (s.w / stripBars(psgs_, k))), 0, stripBars(psgs_, k) - 1);
        return k;
    }
    return -1;
}

// One widget per PSG works out its three voices as the rows would, once per change.
const VoiceMeters::StripVoice& VoiceMeters::stripVoice(int k, int v) const {
    if (stripDirty_) {
        strip_.assign(psgs_.size(), {});
        for (size_t i = 0; i < psgs_.size(); ++i) {
            const Host::YmPlayer::Psg& g = psgs_[i];
            VoiceMeters one;
            one.setNoteNames(names_);
            one.setState(g.regs, g.clock, true, playing_, g.channels, g.digi);
            for (int c = 0; c < 3; ++c) {
                StripVoice& s = strip_[i][size_t(c)];
                s.digi = one.digiShown(c);  // the LEDs' kind, even when nothing is loaded
                if (!loaded_) continue;     // no cells, "----", no note
                s.cells = playing_ ? one.voiceCells(c) : 0;
                const std::string t = one.voiceText(c);
                s.marks = t.substr(0, 3) + (s.digi ? "D" : "-");
                s.note = t.substr(t.rfind(' ') + 1);
            }
        }
        stripDirty_ = false;
    }
    return strip_[size_t(k)][size_t(v)];
}

int VoiceMeters::psgCells(int k, int v) const {
    if (k < 0 || k >= int(psgs_.size()) || !loaded_ || !playing_) return 0;
    const Host::YmPlayer::Psg& g = psgs_[size_t(k)];
    if (v == 3) return g.dmaLevel >= 0 ? trackCells(g.dmaLevel) : 0;
    return v >= 0 && v < 3 ? stripVoice(k, v).cells : 0;
}

std::string VoiceMeters::psgMarks(int k, int v) const {
    if (k < 0 || k >= int(psgs_.size()) || v < 0 || v > 2 || !loaded_) return "----";
    return stripVoice(k, v).marks;
}

std::string VoiceMeters::psgTip(int k, int v) const {
    if (k < 0 || k >= int(psgs_.size())) return "";
    const std::string no = std::to_string(k + 1);
    if (v == 3) return "DMA" + no;
    if (!loaded_) return std::string(1, char('A' + v)) + no;
    const StripVoice& s = stripVoice(k, v);
    return std::string(1, char('A' + v)) + no + " : " + s.marks + "  " + s.note;
}

// The chooser's texts around < and >, and the strip (no "ST" or "STE" any more).
void VoiceMeters::paintStrip(Painter& p) {
    const gemui::RawText raw;
    const Rect a = prevRect(), b = nextRect();
    p.text("PSG", a.x - 6 - 24, a.y + 2, 16, colors::kBlack);
    const std::string val = psgText();
    p.text(val, (a.right() + b.x) / 2.0 - 4.0 * double(val.size()), a.y + 2, 16, colors::kBlack);
    const bool colour = gemui::falconLook();
    static const gemui::Tile hatch = gemui::tiles::halftone(colors::kBlack, colors::kWhite);
    for (int k = 0; k < int(psgs_.size()); ++k) {
        const Rect s = stripRect(k);
        const int bars = stripBars(psgs_, k), bw = s.w / bars;
        for (int v = 0; v < bars; ++v) {
            const int x = s.x + v * bw;
            const Rect bar{x, s.y, bw - 1, kStripBarH};
            const int cells = loaded_ ? psgCells(k, v) : 0;
            const int lit = stripSegments(cells);
            const bool env = cells < 0, digi = v < 3 && stripVoice(k, v).digi;
            const LedKind kind = env ? LedKind::Envelope : digi ? LedKind::Digi : LedKind::Tone;
            p.frame(bar, 1, colors::kBlack);
            const Rect in = bar.inset(1);
            if (in.w > 0)
                for (int seg = 0; seg < 10; ++seg) {
                    const Rect cell{in.x, in.bottom() - 2 * (seg + 1), in.w, 2};
                    const bool on = seg < lit;
                    if (colour) {
                        const gemui::Color c = ledColour(kind, seg * 3 / 2, !env);
                        p.fill(cell, on ? c : shade(c, 0.28));
                    } else if (on && env) {
                        p.tile(cell, hatch, {cell.x, cell.y});
                    } else if (on && digi) {
                        for (int px = 0; px < cell.w; px += 2) p.fill({cell.x + px, cell.y, 1, 2}, colors::kBlack);
                    } else if (on) {
                        p.fill(cell, colors::kBlack);
                    }
                }
            if (v == 3) continue;  // the DMA: no marks
            // T, N, E and D under the bar, kMarkH px each, kMarkPitch px apart.
            const std::string& m = loaded_ ? stripVoice(k, v).marks : kStripNoMarks;
            static const std::array<gemui::Color, 4> kMark = {gemui::rgb(0x30, 0xD0, 0x30), colors::kWhite,
                                                              gemui::rgb(0x38, 0x78, 0xF0),
                                                              gemui::rgb(0xF4, 0x8C, 0x18)};
            for (int q = 0; q < 4; ++q) {
                const Rect mk{x, s.y + kStripMarks + kMarkPitch * q, bw - 1, kMarkH};
                const bool on = m[size_t(q)] != '-';
                if (colour) p.fill(mk, on ? kMark[size_t(q)] : gemui::rgb(0x5A, 0x5A, 0x5A));
                else if (on) p.fill(mk, colors::kBlack);
                else p.pixel(x + (bw - 1) / 2, mk.y + kMarkH / 2, colors::kBlack);
            }
        }
        // The marks' names at the left of the first PSG's (outside its frame), its number over each.
        if (k == 0)
            for (int q = 0; q < 4; ++q)
                p.textAt(std::string(1, "TNED"[q]), s.x - 3 - kLabelW,
                         s.y + kStripMarks + kMarkPitch * q + kMarkH / 2 + 3, 10, colors::kBlack, 0, gemui::Face::kSmall);
        if (k == psg_) p.frame({s.x - 3, s.y - 3, s.w + 5, kStripBarH + 6}, 2, colors::kBlack);  // 1 px apart
        const std::string no = std::to_string(k + 1);
        const double nw = gemui::Font::width(no, 10, 0, gemui::Face::kSmall);
        // Narrow PSGs (16 of them in a small window): every other number, or they would touch (bug review).
        if (nw + 2 <= s.w + kStripGap || k % 2 == 0)
            p.textAt(no, s.x + (s.w - 1) / 2.0 - nw / 2.0, s.y - 5, 10, colors::kBlack, 0, gemui::Face::kSmall);
    }
}

// ---- 16 to 64 channels (Indus, 27/11/2026)

void VoiceMeters::setStudio(int tracks, uint64_t stereo) {
    tracks = std::clamp(tracks, 0, plugin::kTracks);
    if (tracks == studioTracks_ && stereo == stereo_) return;
    studioTracks_ = tracks;
    stereo_ = stereo;
    repaint();
}

// As the Mixer's meters (MixerWindow::vuPct, refreshEngineStatus): -48 to 0 dB in percent of the height, the held
// peak falling by 50/30 % a publication.
void VoiceMeters::setPeaks(const std::array<float, plugin::kTracks>& peak,
                           const std::array<float, plugin::kTracks>& peakR, uint64_t serial) {
    const uint64_t steps = serial_ ? std::clamp<uint64_t>(serial - serial_, 0, 30) : 1;
    serial_ = serial;
    const double fall = 50.0 / 30.0 * double(steps);
    const auto pct = [](double a) {
        if (!(a > 0.0001)) return 0.0;
        return std::clamp((20 * std::log10(std::min(1.0, a)) + 48) / 48 * 100, 0.0, 100.0);
    };
    bool moved = false;
    for (int t = 0; t < plugin::kTracks; ++t) {
        const auto one = [&](double a, double& fill, double& hold, bool& clip) {
            const double f = playing_ ? pct(a) : 0, h = f > hold ? f : std::max(0.0, hold - fall);
            const bool c = playing_ && a >= 0.999;
            moved = moved || f != fill || h != hold || c != clip;
            fill = f;
            hold = h;
            clip = c;
        };
        one(peak[size_t(t)], fill_[size_t(t)], hold_[size_t(t)], clip_[size_t(t)]);
        one(peakR[size_t(t)], fillR_[size_t(t)], holdR_[size_t(t)], clipR_[size_t(t)]);
    }
    if (moved && studio()) repaint();
}

double VoiceMeters::meterFill(int track, bool right) const noexcept {
    if (track < 0 || track >= plugin::kTracks) return 0;
    return (right ? fillR_ : fill_)[size_t(track)];
}

void VoiceMeters::setTrackMutes(uint64_t mute, uint64_t solo) {
    if (mute == trackMute_ && solo == trackSolo_) return;
    trackMute_ = mute;
    trackSolo_ = solo;
    repaint();
}

void VoiceMeters::setNow(std::vector<ymengine::Engine::TrackNow> now) {
    if (now == now_) return;
    now_ = std::move(now);
    if (studio()) repaint();
}

std::string VoiceMeters::trackMarks(int t) const {
    if (t < 0 || t >= int(now_.size()) || now_[size_t(t)].gen < 0 || !playing_) return "";
    const uint8_t f = now_[size_t(t)].flags;
    using E = ymengine::Engine;
    return std::string(1, f & E::kNowTone ? 'T' : '-') + (f & E::kNowNoise ? 'N' : '-') +
           (f & E::kNowEnvelope ? 'E' : '-') + (f & E::kNowSample ? 'D' : '-');
}

std::string VoiceMeters::trackTip(int t) const {
    if (t < 0 || t >= studioTracks_) return "";
    std::string s = std::to_string(t + 1);
    if (t >= int(now_.size()) || now_[size_t(t)].gen < 0 || !playing_) return s;
    static constexpr std::array<const char*, 7> kGen = {"Chip Voice", "SID Voice", "Digidrum", "Sync Buzzer",
                                                        "Chipdrum",   "DMA",       "FM Voice"};
    const ymengine::Engine::TrackNow& n = now_[size_t(t)];
    if (n.ins > 0) {
        const std::string i = std::to_string(n.ins);
        s += " : INS " + (i.size() < 2 ? "0" + i : i);
    } else {
        s += " :";
    }
    if (n.gen < int(kGen.size())) s += std::string(" ") + kGen[size_t(n.gen)];
    const std::string m = trackMarks(t);
    if (m != "---D") s += "  " + m;
    return s + "  " + noteName(n.note);
}

std::string VoiceMeters::tipAt(gemui::Point p) const {
    if (studio()) return trackTip(trackAt(p));
    if (psgMode() && p.y - bounds().y < rowsTop()) {
        int v = 0;
        const int k = stripAt(p, &v);
        return k >= 0 ? psgTip(k, v) : std::string();
    }
    return Widget::tipAt(p);
}

// The meters across the width, groups of 8 tracks; in 48 and 64 channels a stereo DMA track over two places.
const std::vector<VoiceMeters::Place>& VoiceMeters::places() const {
    const Rect r = bounds();
    const std::array<int, 5> key{r.x, r.y, r.w, r.h, studioTracks_};
    if (key == placesKey_ && stereo_ == placesStereo_) return places_;
    placesKey_ = key;
    placesStereo_ = stereo_;
    const int n = studioTracks_, groups = (n + 7) / 8, ggap = n > 16 ? 4 : 6;
    const bool wide = n >= 48;
    int units = n;
    if (wide)
        for (int t = 0; t < n; ++t) units += int(stereo_ >> t & 1u);
    const int pitch = std::max(3, std::min(26, (r.w - kLabelW - ggap * (groups - 1)) / std::max(1, units)));
    const int mw = pitch - (pitch <= 8 ? 1 : pitch <= 14 ? 2 : 6);
    int x = r.x + kLabelW + (r.w - kLabelW - (pitch * units + ggap * (groups - 1))) / 2;
    std::vector<Place>& out = places_;
    out.clear();
    for (int t = 0; t < n; ++t) {
        if (t && t % 8 == 0) x += ggap;
        const bool st = (stereo_ >> t & 1u) != 0;
        if (st && wide) {
            out.push_back({x, pitch + mw, mw, true});
            x += 2 * pitch;
            continue;
        }
        out.push_back({x, mw, st ? (mw + 1) / 2 : 0, false});
        x += pitch;
    }
    return places_;
}

Rect VoiceMeters::meterRect(int track, bool right) const noexcept {
    if (track < 0 || track >= studioTracks_) return {};
    const Place& pl = places()[size_t(track)];
    const Rect r = bounds();
    if (!pl.split) return {pl.x, r.y, pl.w, kMeterH};
    // Over two places, two meters a gap apart; in one, L and R sharing the frame between them.
    const int w = pl.split;
    return right ? Rect{pl.x + pl.w - w, r.y, w, kMeterH} : Rect{pl.x, r.y, w, kMeterH};
}

int VoiceMeters::trackAt(gemui::Point p) const noexcept {
    if (!studio()) return -1;
    const Rect r = bounds();
    if (p.y < r.y || p.y >= r.bottom()) return -1;
    const std::vector<Place>& pl = places();
    for (int t = 0; t < int(pl.size()); ++t)
        if (p.x >= pl[size_t(t)].x - 1 && p.x < pl[size_t(t)].x + pl[size_t(t)].w + 1) return t;
    return -1;
}

void VoiceMeters::paintStudio(Painter& p) {
    const Rect r = bounds();
    const bool colour = gemui::falconLook();
    const gemui::RawText raw;
    const std::vector<Place>& pl = places();
    const auto meter = [&](const Rect& bar, double fill, double hold, bool clip) {
        p.frame(bar, 1, colors::kBlack);
        const Rect in = bar.inset(1);
        if (in.w <= 0 || in.h <= 0) return;
        if (colour) paintColourLevel(p, in, fill, hold, clip, true);
        else {
            p.fill(in, colors::kWhite);
            const int n = std::clamp(int(std::lround(in.h * fill / 100.0)), 0, in.h),
                      h = std::clamp(int(std::lround(in.h * hold / 100.0)), 0, in.h);
            if (n > 0) p.fill({in.x, in.bottom() - n, in.w, n}, colors::kBlack);
            if (h > 1) p.fill({in.x, in.bottom() - h, in.w, 2}, colors::kBlack);
        }
    };
    for (int t = 0; t < int(pl.size()); ++t) {
        const size_t i = size_t(t);
        if (pl[i].split) {
            meter(meterRect(t, false), fill_[i], hold_[i], clip_[i]);
            meter(meterRect(t, true), fillR_[i], holdR_[i], clipR_[i]);
        } else {
            meter(meterRect(t, false), std::max(fill_[i], fillR_[i]), std::max(hold_[i], holdR_[i]),
                  clip_[i] || clipR_[i]);
        }
        // T, N, E and D (a sample: a DMA, or a Digidrum by the Instrument command) of what the track plays now,
        // kMarkH px each, kMarkPitch px apart, named at the left in 6x6 (Indus, 27/11/2026 22:33).
        const std::string m = trackMarks(t);
        const int x = pl[i].x, w = pl[i].w, y = r.y + kMeterH + 2;
        static const std::array<gemui::Color, 4> kMark = {gemui::rgb(0x30, 0xD0, 0x30), colors::kWhite,
                                                          gemui::rgb(0x38, 0x78, 0xF0), gemui::rgb(0xF4, 0x8C, 0x18)};
        if (t == 0)
            for (int q = 0; q < 4; ++q)
                p.textAt(std::string(1, "TNED"[q]), x - kLabelW, y + kMarkPitch * q + kMarkH / 2 + 3, 10,
                         colors::kBlack, 0, gemui::Face::kSmall);
        // A DMA track, one stereo channel: its D mark only, playing or not.
        const bool dma = (stereo_ >> t & 1u) != 0;
        for (int q = dma ? 3 : 0; q < 4; ++q) {
            const Rect mk{x, y + kMarkPitch * q, w, kMarkH};
            const bool on = q < int(m.size()) && m[size_t(q)] != '-';
            if (colour) p.fill(mk, on ? kMark[size_t(q)] : gemui::rgb(0x5A, 0x5A, 0x5A));
            else if (on) p.fill(mk, colors::kBlack);
            else p.pixel(x + w / 2, mk.y + kMarkH / 2, colors::kBlack);
        }
        // The number: every track up to 16, one in four up to 32, one in eight above, and any muted (in reverse
        // video) or soloed (framed).
        const int n = studioTracks_;
        const bool muted = (trackMute_ >> t & 1u) != 0, solo = (trackSolo_ >> t & 1u) != 0;
        if (!(n <= 16 || (n <= 32 && t % 4 == 0) || t % 8 == 0 || muted || solo)) continue;
        const std::string num = std::to_string(t + 1);
        const double tw = gemui::Font::width(num, 10, 0, gemui::Face::kSmall);
        const double tx = x + w / 2.0 - tw / 2.0;
        const int base = r.y + kMeterH + 2 + 4 * kMarkPitch + 8;
        const Rect box{int(std::floor(tx)) - 2, base - 8, int(std::ceil(tw)) + 4, 10};
        if (muted) p.fill(box, colors::kBlack);
        if (solo) p.frame(box, 1, colors::kBlack);
        p.textAt(num, tx, base, 10, muted ? colors::kWhite : colors::kBlack, 0, gemui::Face::kSmall);
    }
}

// ------------------------------------------------------------------------------------------- PlaylistBox

PlaylistBox::PlaylistBox() {
    add(bar_);
    bar_.setRange(0, 0, 1);
    bar_.onChange = [this](double v) {
        const int maxFirst = std::max(0, int(items_.size()) - rows());
        first_ = std::clamp(maxFirst - int(std::lround(v)), 0, maxFirst);
        repaint();
    };
}

int PlaylistBox::rows() const noexcept { return std::max(1, int((box().h - 4) / kLine)); }

void PlaylistBox::place(const gemui::Box& b) {
    setBox(b);
    const Rect r = bounds();
    bar_.setBox({double(r.right() - kBarW), double(r.y), double(kBarW), double(r.h)});
    scrollTo(first_);
}

void PlaylistBox::scrollTo(int first) {
    const int maxFirst = std::max(0, int(items_.size()) - rows());
    first_ = std::clamp(first, 0, maxFirst);
    bar_.setRange(0, maxFirst, 1);
    bar_.setPage(rows(), std::max(1, rows()));
    bar_.setValue(maxFirst - first_);  // the maximum at the top
    repaint();
}

// The per-line vectors are padded to the number of lines; the folds are reset (setFolds comes after), the column of
// the lengths measured again, and an index past the new end forgotten.
void PlaylistBox::setItems(std::vector<std::string> names, std::vector<std::string> times, std::vector<bool> shifted,
                           std::vector<bool> translated) {
    items_ = std::move(names);
    times_ = std::move(times);
    shifted_ = std::move(shifted);
    translated_ = std::move(translated);
    times_.resize(items_.size());
    shifted_.resize(items_.size());
    translated_.resize(items_.size());
    marked_.resize(items_.size());
    folds_.assign(items_.size(), Fold::None);
    stars_.resize(items_.size(), false);
    loops_.resize(items_.size());
    loopOwn_.resize(items_.size(), false);
    timeW_ = 0;
    for (const std::string& t : times_)
        if (!t.empty()) timeW_ = std::max(timeW_, gemui::Font::width(t, 12, 0, gemui::Face::kSystem));
    if (current_ >= int(items_.size())) current_ = -1;
    if (selected_ >= int(items_.size())) selected_ = -1;
    if (anchor_ >= int(items_.size())) anchor_ = -1;
    scrollTo(first_);
}

void PlaylistBox::setStars(std::vector<bool> stars) {
    stars.resize(items_.size(), false);
    if (stars == stars_) return;
    stars_ = std::move(stars);
    repaint();
}

// Before the column of the lengths, itself before the Loops.
std::optional<Rect> PlaylistBox::starRect(int index) const {
    const std::optional<Rect> row = rowRect(index);
    if (!row) return std::nullopt;
    const int x = int(row->right() - 4 - loopW_ - (timeW_ > 0 ? timeW_ + 8 : 0)) - 10;
    return Rect{x, row->y, 10, row->h};
}

void PlaylistBox::setLoops(std::vector<std::string> loops, std::vector<bool> own, bool on) {
    loops.resize(items_.size());
    own.resize(items_.size(), false);
    if (loops == loops_ && own == loopOwn_ && on == loopsOn_) return;
    loops_ = std::move(loops);
    loopOwn_ = std::move(own);
    loopsOn_ = on;
    // As wide as its widest value, "x8" at least, 8 px from the lengths.
    double w = 0;
    for (const std::string& t : loops_)
        if (!t.empty()) w = std::max(w, gemui::Font::width(t, 12, 0, gemui::Face::kSystem));
    loopW_ = w > 0 ? std::max(w, gemui::Font::width("x8", 12, 0, gemui::Face::kSystem)) + 8 : 0;
    repaint();
}

// At the right of the line, after its length.
std::optional<Rect> PlaylistBox::loopsRect(int index) const {
    const std::optional<Rect> row = rowRect(index);
    if (!row || loopW_ <= 0 || index >= int(loops_.size()) || loops_[size_t(index)].empty()) return std::nullopt;
    const int w = int(loopW_);
    return Rect{row->right() - 4 - w + 4, row->y, w, row->h};
}

std::string PlaylistBox::tipAt(gemui::Point p) const {
    for (int i = first_; i < std::min(int(items_.size()), first_ + rows()); ++i)
        if (const std::optional<Rect> c = loopsRect(i); c && c->contains(p))
            return !loopsOn_ ? "Loops: how many times this title plays before the next one, with Loop on (Loop is off)"
                   : loopOwn(i) ? "Loops: how many times this title plays before the next one, its own number. Click: "
                                  "choose, or As Per title"
                                : "Loops: how many times this title plays before the next one, as Per title (grey). "
                                  "Click: a number of its own";
    return tip();
}

void PlaylistBox::reveal(int index) {
    if (index >= 0 && (index < first_ || index >= first_ + rows())) scrollTo(index < first_ ? index : index - rows() + 1);
}

void PlaylistBox::setFolds(std::vector<Fold> folds) {
    folds_ = std::move(folds);
    folds_.resize(items_.size(), Fold::None);
    repaint();
}

bool PlaylistBox::overTriangle(int index, const gemui::MouseEvent& e) const {
    const std::optional<Rect> row = rowRect(index);
    return row && foldOf(index) != Fold::None && e.pos.x < row->x + 11;
}

void PlaylistBox::setCurrent(int index, bool follow) {
    // The frame alone follows the line playing, the selection stays where the user put it (Indus, 05/11/2026
    // 09:07).
    current_ = index >= 0 && index < int(items_.size()) ? index : -1;
    if (follow) reveal(current_);
    repaint();
}

int PlaylistBox::fileLineOf(int index) const {
    while (index > 0 && shifted(index)) --index;
    return index;
}

void PlaylistBox::markSubsongs(int index, bool on) {
    // The lines of a file's subsongs shown under it (Indus, 05/11/2026 09:08).
    if (index < 0 || index >= int(marked_.size()) || shifted(index) || foldOf(index) != Fold::Open) return;
    for (int i = index + 1; i < int(marked_.size()) && shifted(i); ++i) marked_[size_t(i)] = on;
}

void PlaylistBox::setSelected(int index) {
    selected_ = anchor_ = index >= 0 && index < int(items_.size()) ? index : -1;
    std::fill(marked_.begin(), marked_.end(), false);
    if (selected_ >= 0) marked_[size_t(selected_)] = true;
    markSubsongs(selected_, true);  // a file's line: its subsongs with it
    reveal(selected_);
    repaint();
}

void PlaylistBox::select(int index, bool ctrl, bool shift) {
    if (index < 0 || index >= int(items_.size())) return;
    if (shift) {
        // From the anchor to the line, the others left (Shift) or kept (Ctrl+Shift); the anchor stays.
        const int from = anchor_ >= 0 ? anchor_ : index;
        if (!ctrl) std::fill(marked_.begin(), marked_.end(), false);
        for (int i = std::min(from, index); i <= std::max(from, index); ++i) marked_[size_t(i)] = true;
        // Their subsongs' lines too.
        for (int i = std::min(from, index); i <= std::max(from, index); ++i) markSubsongs(i, true);
        anchor_ = from;
    } else if (ctrl) {
        const bool on = marked_[size_t(index)] = !marked_[size_t(index)];
        markSubsongs(index, on);  // a file's line: its subsongs with it
        if (!on && shifted(index)) marked_[size_t(fileLineOf(index))] = false;  // a subsong taken away: not all of it
        anchor_ = index;
    } else {
        std::fill(marked_.begin(), marked_.end(), false);
        marked_[size_t(index)] = true;
        markSubsongs(index, true);  // its subsongs' lines too
        anchor_ = index;
    }
    selected_ = index;
    reveal(index);
    repaint();
}

void PlaylistBox::setSelection(const std::vector<int>& lines, int focus, int anchor) {
    std::fill(marked_.begin(), marked_.end(), false);
    for (int i : lines)
        if (i >= 0 && i < int(marked_.size())) marked_[size_t(i)] = true;
    const int n = int(items_.size());
    selected_ = focus >= 0 && focus < n ? focus : -1;
    anchor_ = anchor >= 0 && anchor < n ? anchor : selected_;
    repaint();
}

std::vector<int> PlaylistBox::selection() const {
    std::vector<int> out;
    for (int i = 0; i < int(marked_.size()); ++i)
        if (marked_[size_t(i)]) out.push_back(i);
    return out;
}

std::optional<Rect> PlaylistBox::rowRect(int index) const {
    if (index < first_ || index >= first_ + rows() || index >= int(items_.size())) return std::nullopt;
    const Rect r = bounds();
    return Rect{r.x + 2, r.y + 2 + int((index - first_) * kLine), r.w - 4 - kBarW, int(kLine)};
}

int PlaylistBox::rowAt(const gemui::MouseEvent& e) const {
    const double dy = e.pos.y - bounds().y - 2;
    const int row = int(std::floor(dy / kLine)), index = first_ + row;
    if (dy < 0 || row >= rows() || index >= int(items_.size())) return -1;
    return index;
}

// A click selects, the file playing goes on (Indus, 04/11/2026 20:34); a double click plays. With Ctrl,
// Shift or both, several lines. The right button selects too, a line not selected yet alone, then opens the
// file's menu.
void PlaylistBox::mouseDown(const gemui::MouseEvent& e) {
    const int index = rowAt(e);
    if (index < 0) return;
    // The Loops' place: its menu, the line selected unless it already is.
    if (e.button == gemui::MouseButton::Left && !e.mods.ctrl && !e.mods.shift && onLoops)
        if (const std::optional<Rect> c = loopsRect(index); c && c->contains(e.pos)) {
            if (!isSelected(index)) setSelected(index);
            onLoops(index, {double(c->x), double(c->y), double(c->w), double(c->h)});
            return;
        }
    // The star's place: the line a favourite or no longer.
    if (e.button == gemui::MouseButton::Left && !e.mods.ctrl && !e.mods.shift && onStar)
        if (const std::optional<Rect> star = starRect(index); star && star->contains(e.pos)) {
            onStar(index);
            return;
        }
    pressed_ = e.button == gemui::MouseButton::Left;
    if (e.button == gemui::MouseButton::Left && !e.mods.ctrl && !e.mods.shift && overTriangle(index, e) && onFold) {
        setSelected(index);
        onFold(index);  // its subsongs hidden or shown
        return;
    }
    if (e.button != gemui::MouseButton::Right) {
        select(index, e.mods.ctrl, e.mods.shift);
    } else if (!isSelected(index)) {
        setSelected(index);
    } else {
        selected_ = index;
        repaint();
    }
    if (e.button == gemui::MouseButton::Right && onMenu) {
        const Rect r = *rowRect(index);
        onMenu(index, {double(r.x), double(r.y), double(r.w), double(r.h)});
    }
}

// Pressed on a line, the pointer past the box's edge: the lines selected go out of the window.
void PlaylistBox::mouseDrag(const gemui::MouseEvent& e) {
    if (!pressed_ || bounds().contains(e.pos)) return;
    pressed_ = false;
    if (onDragOut) onDragOut();
}

void PlaylistBox::mouseUp(const gemui::MouseEvent&) { pressed_ = false; }

void PlaylistBox::mouseDoubleClick(const gemui::MouseEvent& e) {
    // On the triangle, each click of the two has folded or unfolded.
    if (const int index = rowAt(e); index >= 0 && !overTriangle(index, e) && onPick) onPick(index);
}

bool PlaylistBox::mouseWheel(const gemui::WheelEvent& e) {
    if (e.dy == 0) return false;
    scrollTo(first_ + (e.dy > 0 ? 3 : -3));  // three lines a notch
    return true;
}

// The rows shown from first_, clipped inside the frame left of the scroll bar: selection in reverse video, the fold
// triangle, the playing frame, the text, the star and the length.
void PlaylistBox::paint(Painter& p) {
    const Rect r = bounds();
    p.fill(r, colors::kWhite);
    const Rect saved = p.clip();
    p.setClip(saved.intersect({r.x + 2, r.y + 2, r.w - 4 - kBarW, r.h - 4}));
    // The lengths in a column at the right, as wide as the widest; the subsongs shifted under their file's
    // name.
    const double timeW = timeW_;
    // The star's column before the lengths.
    const double textW = r.w - 4 - kBarW - 8 - (timeW > 0 ? timeW + 8 : 0) - 12 - loopW_;
    for (int i = first_; i < std::min(int(items_.size()), first_ + rows()); ++i) {
        const Rect row = *rowRect(i);
        const bool on = marked_[size_t(i)];
        const gemui::Color ink = on ? colors::kWhite : colors::kBlack;
        if (on) p.fill(row, colors::kBlack);
        const int shift = shifted_[size_t(i)] ? kShift : 0;
        // A file of several subsongs (Indus, 05/11/2026 05:18): a triangle before its name, pointing right
        // (4 px wide, 7 high) while they are hidden, down (7 wide, 4 high) while they are shown.
        if (const Fold f = foldOf(i); f == Fold::Folded)
            for (int c = 0; c < 4; ++c) p.fill({row.x + 3 + c, row.y + 2 + c, 1, 7 - 2 * c}, ink);
        else if (f == Fold::Open)
            for (int c = 0; c < 4; ++c) p.fill({row.x + 2 + c, row.y + 4 + c, 7 - 2 * c, 1}, ink);
        // The line playing: a frame around it, solid to be seen better (Indus, 05/11/2026 09:10).
        if (i == current_) p.frame(row, 1, ink);
        {
            // File names, tags and subsong names are never translated; "Subsong 2" is.
            const gemui::RawText raw(!translated_[size_t(i)]);
            p.text(fitted(std::string(gemui::uiText(items_[size_t(i)])), textW - 8 - shift, 12), row.x + 11 + shift,
                   row.y, 12, ink);
        }
        if (starred(i)) {
            const Rect st = *starRect(i);
            for (int y = 0; y < 7; ++y)
                for (const auto& [x, w] : kLineStar[size_t(y)])
                    if (w > 0) p.fill({st.x + 1 + x, st.y + 2 + y, w, 1}, ink);
        }
        if (const std::string& t = times_[size_t(i)]; !t.empty()) {
            const gemui::RawText raw;
            const double tw = gemui::Font::width(t, 12, 0, gemui::Face::kSystem);
            p.text(t, int(row.right() - 4 - loopW_ - tw), row.y, 12, ink);
        }
        // Its Loops: its own in ink, as Per title in grey; all grey with Loop off.
        if (i < int(loops_.size()) && !loops_[size_t(i)].empty()) {
            const gemui::RawText raw;
            const std::string& t = loops_[size_t(i)];
            const double tw = gemui::Font::width(t, 12, 0, gemui::Face::kSystem);
            p.text(t, int(row.right() - 4 - tw), row.y, 12, loopsOn_ && loopOwn(i) ? ink : colors::kShadow);
        }
    }
    p.setClip(saved);
}

void PlaylistBox::paintOver(Painter& p) { p.frame(bounds(), 2, colors::kBlack); }

// ------------------------------------------------------------------------------------------- PlayerView

// The widgets' texts, tips, icons and callbacks; the list itself is read from the preferences when the view is first
// shown (setActive, load).
PlayerView::PlayerView(PlayerHost& main) : m_(main), panel_(main, true) {
    voicesTip_ = "The three voices of the chip played: level (hatched: the envelope, striped: a Digidrum), T tone, N "
                   "noise, E envelope, D Digidrum, "
                   "tone period and note; click a voice to show its registers in the register monitor (its letter in "
                   "reverse video). A module played on the STE: its DMA tracks instead, each with its level, the "
                   "sample it plays, the note and the sample's name. On the STE, a DMA row under them: the level of the DMA "
                   "sound; click it to show the DMA sound alone in the oscilloscope (DMA in reverse video), click it "
                   "again for the whole output\n"
                   "M cuts a voice, S keeps it alone with the others soloed (Ctrl+click and Alt+click on its row too); "
                   "never in the exports";
    meters_.setTip(voicesTip_);
    tipShown_ = voicesTip_.c_str();
    meters_.onPick = [this](int v) { setRegChannel(v); };
    meters_.onDma = [this] { setScopeDma(!scopeDma_); };
    box_.setTip("Playlist: click a file to select it (Shift, Ctrl: several), double click it to play the playlist from "
                "it (a file of several subsongs: to hide or show them); a tune that ends without Loop goes on to the next\n"
                "A click before the length makes the line a favourite (a star), or no longer; lines dragged out of the "
                "window copy their files there");
    prev_.setTip("Play the previous file of the playlist");
    next_.setTip("Play the next file of the playlist");
    for (auto [b, icon] : {std::pair{&listPlay_, &icons::kBigPlay.bitmap()}, {&prev_, &icons::kBigStart.bitmap()},
                           {&next_, &PlayerPanel::nextFileIcon()}, {&randomBtn_, &kShuffle}}) {
        b->setIcon(icon);
        b->setPadding(3, kIconPadX);
        b->setMinWidth(kIconButtonW);
    }
    add_.setTip("Add files to the playlist, or every file of a folder (files and folders dropped on the window are "
                "added too)");
    add_.setPopup(true);
    fileBtn_.setTip("Load a playlist (M3U) in the place of this one, add one at its end, or save this one");
    fileBtn_.setPopup(true);
    clear_.setTip("Empty the playlist");
    xfadeSl_.setRange(1, kMaxCrossfade, 1);
    xfadeSl_.setTip("The seconds of the fade: Cross-fade, the next file of the playlist starts that many seconds before the "
                    "end of the tune, over it; Fade out, the tune fades out over that many seconds; Fade out/in, the next "
                    "one fades in over as many after it (a tune of known length, without Loop)");
    fadeBtn_.setPopup(true);
    fadeBtn_.setTip("From a tune of the playlist to the next: No fade, the next one right after it; Cross-fade, the next "
                    "one over the end of the tune; Fade out, the tune fades out to silence, then the next one at full "
                    "volume; Fade out/in, the tune fades out, then the next one fades in");
    fadeBtn_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        for (int i = 0; i < int(kFadeModes.size()); ++i) {
            gemui::MenuItem e;
            e.label = kFadeModes[size_t(i)];
            e.pick = [this, i] { setFadeMode(FadeMode(i)); };
            items.push_back(std::move(e));
        }
        m_.popup(fadeBtn_, std::move(items), int(fadeMode_));
    };
    xfadeSl_.onChange = [this](double v) {
        xfade_ = std::clamp(int(std::lround(v)), 1, kMaxCrossfade);  // from 1 s, No fade for none
        m_.host_.setPreference(kXfadePref, std::to_string(xfade_));
        xfadev_.setText(std::to_string(xfade_) + " s");
    };
    // Typed too (Indus, 05/11/2026 16:32).
    xfadev_.setUnit(" s");
    xfadev_.setMinChars(4);
    xfadev_.onCommit = [this](const std::string& t) {
        const std::optional<double> v = gemui::typedNumber(t);
        if (!v || !std::isfinite(*v)) return false;
        xfadeSl_.input(*v);  // in its range, on its step, then its onChange
        return true;
    };
    randomBtn_.setTip("Random: play the files of the playlist and their subsongs in a random order, each once (lit: on)");
    for (gemui::GroupBox* f : {&playerFs_, &voicesFs_, &listFs_}) f->setLegendInset(10);
    listFs_.setHintFace(gemui::Face::kSystem);  // the playlist's length in 8x8 (Indus, 23/12/2026 09:00)
    panel_.onLayout = [this] {
        if (active_) m_.layout();
    };
    box_.onPick = [this](int i) { pickLine(i); };
    box_.onFold = [this](int i) { fold(i); };
    box_.onMenu = [this](int i, const gemui::Box& row) {
        if (i < 0 || i >= int(lines_.size())) return;
        gemui::MenuList::open(m_.playerDesk(), fileMenu(lines_[size_t(i)].entry, lines_[size_t(i)].subsong),
                              gemui::kNoMarks, row, false);
    };
    listPlay_.onClick = [this] { playList(); };
    panel_.onPlay = [this](bool on) {
        if (on) listMode_ = false;  // PLAYER's Play: the tune alone
    };
    prev_.onClick = [this] { step(-1); };
    next_.onClick = [this] { step(1); };
    // A click on the title playing (Indus, 24/12/2026 12:27): its Information, when it is the playlist's.
    panel_.setOnTitle([this] {
        if (at_ >= 0 && holds(m_.host_.ymPlayer(), at_)) showInfo(at_, atSub_);
    });
    panel_.onNextFile = [this] { step(1); };  // the icon at the right of Fast Forward
    // The slider let go in a pass after the first: that pass kept, the frame taken in it.
    panel_.onSeek = [this](uint32_t frame) {
        if (lastFrames_ == 0 || heardFrames_ < lastFrames_) {
            passBase_ = passFloor_ = 0;
            return;
        }
        const auto [again, from] = passShape();
        const uint64_t pass = 1 + (heardFrames_ - lastFrames_) / again;  // passes done: the first, then the loops
        const uint64_t start = lastFrames_ + (pass - 1) * again;     // where the pass played began
        passFloor_ = start;
        passBase_ = start > from ? start - from : 0;
        seekTo_ = frame;
    };
    // The position's pass clicked (Indus, 25/12/2026 18:15): Pass 1 to Pass n, the one played checked.
    panel_.onPassMenu = [this](const gemui::Rect& under, int pass, int of) {
        std::vector<gemui::MenuItem> items;
        for (int k = 1; k <= of; ++k) {
            gemui::MenuItem e;
            e.label = gemui::uiString("Pass") + " " + std::to_string(k);
            e.raw = true;
            e.pick = [this, k] { goToPass(k); };
            items.push_back(std::move(e));
        }
        gemui::MenuList::open(m_.playerDesk(), std::move(items), pass - 1, gemui::boxOf(under), false);
    };
    panel_.onPrevFile = [this] {  // a double click on Rewind (Indus, 06/11/2026 08:34)
        // Its first click began a fade back to the start: the previous file instead, with the same fade.
        if (std::exchange(rewinding_, false)) {
            fadeEnds_ = -1;
            pending_ = nullptr;
        }
        step(-1);
    };
    // Length > Playlist: the passes of the title playing, as the playlist plays it; 0: nothing to follow.
    panel_.listPasses = [this] {
        const auto& y = m_.host_.ymPlayer();
        return holds(y, at_) ? std::max(0, perTitleOf(at_, y.subsong)) : 0;
    };
    panel_.onBegin = [this] { return fadedRewind(); };  // Begin, a click on Rewind: with the playlist's fade
    panel_.onRecordAll = [this] { recordAll(); };  // Record all, the playlist exported
    randomBtn_.onClick = [this] { setRandom(!random_); };
    add_.onClick = [this] { m_.popup(add_, addMenu(), gemui::kNoMarks); };
    fileBtn_.onClick = [this] { m_.popup(fileBtn_, listMenu(), gemui::kNoMarks); };
    clear_.onClick = [this] { askClear(); };
    // mute and solo, the stereo width, the search, favourites, Repeat, the sleep timer, the A-B loop.
    meters_.onMute = [this](int v, bool solo) { toggleVoice(v, solo); };
    // VOICES in Multi-PSG and 16 to 64 channels.
    meters_.onTrackMute = [this](int t, bool solo) { toggleTrack(t, solo); };
    meters_.onPsg = [this](int k) { showPsg(k); };
    psgPrev_.onClick = [this] { showPsg(meters_.psg() - 1); };
    psgNext_.onClick = [this] { showPsg(meters_.psg() + 1); };
    psgPrev_.setTip("The previous PSG");
    psgNext_.setTip("The next PSG");
    stereoBtn_.setPopup(true);
    stereoBtn_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        for (int i = 0; i < int(kStereoNames.size()); ++i) {
            gemui::MenuItem e;
            e.label = kStereoNames[size_t(i)];
            e.pick = [this, i] { setStereo(Stereo(i), width_); };
            items.push_back(std::move(e));
        }
        m_.popup(stereoBtn_, std::move(items), int(stereo_));
    };
    widthSl_.setRange(0, 100, 1);
    widthSl_.setTip("Stereo width: how far A and the voice at the right go apart from the middle, 0 to 100 %");
    widthSl_.onChange = [this](double v) { setStereo(stereo_, int(std::lround(v))); };
    widthv_.setUnit(" %");
    widthv_.setMinChars(5);
    widthv_.onCommit = [this](const std::string& t) {
        const std::optional<double> v = gemui::typedNumber(t);
        if (!v || !std::isfinite(*v)) return false;
        widthSl_.input(*v);
        return true;
    };
    searchField_.setLeftAligned(true);
    searchField_.setPx(12);
    searchField_.setMaxChars(64);
    searchField_.setTip("Find: the lines of the playlist whose title, author, file name or subsong holds this text; "
                        "the playlist then plays them alone (empty: every line)");
    searchField_.onChange = [this] { setSearch(searchField_.text()); };
    searchField_.onEnter = [this] {
        if (!lines_.empty()) playLine(0);
    };
    favBtn_.setIcon(&kStar);
    favBtn_.setPadding(1, 6);
    favBtn_.setTip("Favourites only: the playlist shows and plays its favourites alone (a click on the place of a "
                   "line's star, or F, makes it one)");
    favBtn_.onClick = [this] { setFavouritesOnly(!favOnly_); };
    box_.onStar = [this](int i) { toggleFavourite(i); };
    box_.onLoops = [this](int i, const gemui::Box& cell) { loopsMenu(i, cell); };
    box_.onDragOut = [this] { dragOut(); };
    repeatBtn_.setIcon(&kRepeat);
    repeatBtn_.setPadding(3, kIconPadX);
    repeatBtn_.setMinWidth(kIconButtonW);
    repeatBtn_.setTip("Repeat the playlist: after its last title, the first one again (with Random, every title drawn "
                      "again); the title's own Loop is apart (lit: on)");
    repeatBtn_.onClick = [this] { setRepeat(!repeat_); };
    sleepBtn_.setPopup(true);
    sleepBtn_.setTip("Sleep timer: the playback fades out and stops after that many minutes, at the end of the title "
                     "playing, or at the end of the playlist");
    sleepBtn_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        const auto add = [&](std::string label, Sleep mode, int minutes, bool raw) {
            gemui::MenuItem e;
            e.label = std::move(label);
            e.raw = raw;
            e.pick = [this, mode, minutes] { setSleep(mode, minutes); };
            items.push_back(std::move(e));
        };
        add("Off", Sleep::Off, 0, false);
        for (int m : kSleepMinutes) add(std::to_string(m) + " min", Sleep::Minutes, m, true);
        // Custom... (Indus, 26/12/2026 11:45): minutes typed.
        gemui::MenuItem custom;
        custom.label = "Custom...";
        custom.pick = [this] { customSleep(false); };
        items.push_back(std::move(custom));
        items.push_back(gemui::MenuItem::separatorItem());
        add("End of the title", Sleep::Title, 0, false);
        // After N titles (Indus, 26/12/2026 11:46): the one playing the first.
        gemui::MenuItem titles;
        titles.label = "After N titles";
        for (const int n : {2, 3, 5, 10}) {
            gemui::MenuItem e;
            e.label = std::to_string(n) + " titles";
            e.pick = [this, n] { setSleep(Sleep::Titles, n); };
            titles.sub.push_back(std::move(e));
        }
        gemui::MenuItem more;
        more.label = "Custom...";
        more.pick = [this] { customSleep(true); };
        titles.sub.push_back(std::move(more));
        items.push_back(std::move(titles));
        add("End of the playlist", Sleep::List, 0, false);
        m_.popup(sleepBtn_, std::move(items), gemui::kNoMarks);
    };
    spectrum_.setTip("Spectrum of the output, 20 Hz to 20 kHz, 0 to -90 dB; dotted lines at 100 Hz, 1 kHz, 10 kHz, "
                     "-30 and -60 dB (Options > Spectrum analyser)");
    spectrum_.clear();
    for (gemui::Widget* w : widgets()) w->setVisible(false);
}

// -------------------------------------------------------------------------------------------

double PlayerView::now() const {
    if (clock_) return clock_();
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void PlayerView::toggleVoice(int voice, bool solo) {
    if (voice < 0 || voice > 3) return;
    if (meters_.psgMode()) {  // that voice of the PSG shown
        uint64_t& bits = solo ? psgSolo_ : psgMute_;
        bits ^= uint64_t(1) << (4 * meters_.psg() + voice);
        sendVoices();
        return;
    }
    uint8_t& bits = solo ? solo_ : mute_;
    bits = uint8_t(bits ^ (1u << voice));
    sendVoices();
}

void PlayerView::toggleTrack(int track, bool solo) {
    if (track < 0 || track >= 64) return;
    uint64_t& bits = solo ? trackSolo_ : trackMute_;
    bits ^= uint64_t(1) << track;
    sendVoices();
}

void PlayerView::showPsg(int k) {
    meters_.setPsg(k);
    syncPsgButtons();
    sendVoices();  // the M and S of the PSG shown
}

// < and > greyed out at the first and at the last PSG (Indus, 24/12/2026 08:57).
void PlayerView::syncPsgButtons() {
    psgPrev_.setEnabled(meters_.psg() > 0);
    psgNext_.setEnabled(meters_.psg() + 1 < meters_.psgCount());
}

uint8_t PlayerView::voiceMask() const noexcept {
    return uint8_t((mute_ | (solo_ != 0 ? uint8_t(~solo_) : 0)) & 15u);
}

void PlayerView::sendVoices() {
    // Multi-PSG: what is cut, every PSG's voices muted or not soloed while one is; a DMA voice, its tracks.
    if (meters_.psgMode()) {
        const int n = meters_.psgCount();
        const int k = meters_.psg();
        meters_.setMutes(uint8_t(psgMute_ >> (4 * k) & 15u), uint8_t(psgSolo_ >> (4 * k) & 15u));
        uint64_t tracks = 0, channels = 0;
        for (int g = 0; g < n && g < 16; ++g)
            for (int v = 0; v < 4; ++v) {
                const int b = 4 * g + v;
                const bool cut = (psgMute_ >> b & 1u) || (psgSolo_ && !(psgSolo_ >> b & 1u));
                if (!cut) continue;
                if (v < 3) channels |= uint64_t(1) << (3 * g + v);
                else if (g < int(psgDma_.size())) tracks |= psgDma_[size_t(g)];
            }
        m_.host_.ymVoiceMute(0);
        m_.host_.ymTrackMutes(tracks, channels);
        return;
    }
    if (meters_.studio()) {  // 16 to 64 channels
        meters_.setTrackMutes(trackMute_, trackSolo_);
        const int n = meters_.studioTracks();
        const uint64_t all = n >= 64 ? ~uint64_t(0) : (uint64_t(1) << n) - 1;
        m_.host_.ymVoiceMute(0);
        m_.host_.ymTrackMutes(trackMute_ | (trackSolo_ ? ~trackSolo_ & all : 0), 0);
        return;
    }
    meters_.setMutes(mute_, solo_);
    m_.host_.ymVoiceMute(voiceMask());
    m_.host_.ymTrackMutes(0, 0);
}

void PlayerView::setStereo(Stereo s, int width) {
    stereo_ = s;
    width_ = std::clamp(width, 0, 100);
    m_.host_.setPreference(kStereoPref, std::to_string(int(s)));
    m_.host_.setPreference(kWidthPref, std::to_string(width_));
    sendStereo();
}

void PlayerView::sendStereo() {
    stereoBtn_.setText(kStereoNames[size_t(stereo_)]);
    widthSl_.setValue(width_);
    widthv_.setText(std::to_string(width_) + " %");
    // Whatever Settings > Speaker (Indus, 26/12/2026 12:00, in the place): each channel through its
    // own monitor's speaker.
    const bool spread = stereo_ != Stereo::Mono;
    stereoBtn_.setTip("Stereo of the voices A, B and C: Mono, as an ST, or spread from left to right, ABC (B in the "
                      "middle) or ACB (C in the middle); never in the exports");
    widthSl_.setEnabled(spread);
    widthv_.setEnabled(spread);
    widthv_.setDim(!spread);  // the value greyed in Mono too (Indus, 27/11/2026)
    if (active()) m_.host_.ymStereo(stereoOut().first, stereoOut().second);  // the Studio's: MainWindow::tick
}

std::string PlayerView::favKey(int entry, int subsong) const {
    if (entry < 0 || entry >= int(list_.size())) return {};
    const std::string path = filePath(list_[size_t(entry)]);
    return subsong <= 0 ? path : path + '\t' + std::to_string(subsong);
}

bool PlayerView::favourite(int entry, int subsong) const {
    const std::string k = favKey(entry, subsong);
    return !k.empty() && favourites_.count(k) > 0;
}

void PlayerView::toggleFavourite(int line) {
    if (line < 0 || line >= int(lines_.size())) return;
    const Line l = lines_[size_t(line)];
    // A file of one subsong: its line is the title's.
    const std::string k = favKey(l.entry, l.subsong);
    if (k.empty()) return;
    if (!favourites_.erase(k)) favourites_.insert(k);
    std::vector<std::string> all(favourites_.begin(), favourites_.end());
    m_.host_.setPreference(kFavouritesPref, joined(all));
    refreshList();
}

// ------------------------------------------------------------------------------------------- Loops

// Indus, 23/12/2026 07:34 (« une colonne supplémentaire avec la possibilité de choisir un nombre de loop différent de
// celui défini dans l'interface »), 👍 on the proposal and on the mock-up.
int PlayerView::perTitleOf(int entry, int subsong) const {
    if (entry >= 0 && entry < int(list_.size())) {
        const TuneInfo* i = infoOf(list_[size_t(entry)]);
        const int k = i && i->subsongs > 1 ? std::max(1, subsong) : 0;  // a file of one title: its line's key
        if (const auto it = loops_.find(favKey(entry, k)); it != loops_.end()) return it->second;
    }
    return panel_.perTitle();
}

int PlayerView::loopsOf(int line) const {
    if (line < 0 || line >= int(lines_.size())) return -1;
    const Line l = lines_[size_t(line)];
    const auto it = loops_.find(favKey(l.entry, l.subsong));
    return it == loops_.end() ? -1 : it->second;
}

void PlayerView::setLoops(const std::vector<int>& lines, int passes) {
    ListState before = state();
    for (const int line : lines) {
        if (line < 0 || line >= int(lines_.size())) continue;
        const Line l = lines_[size_t(line)];
        const TuneInfo* i = infoOf(list_[size_t(l.entry)]);
        if (l.subsong <= 0 && i && i->subsongs > 1) continue;  // a file's line of several: its subsongs have theirs
        const std::string k = favKey(l.entry, l.subsong);
        if (k.empty()) continue;
        if (passes < 0) loops_.erase(k);
        else loops_[k] = std::clamp(passes, 0, 8);
    }
    if (loops_ == before.loops) return;
    remember(std::move(before));
    save();
    showLoops();
}

// The lines selected when the line clicked is one of them, else that line: As Per title, then the passes.
void PlayerView::loopsMenu(int line, const gemui::Box& cell) {
    if (line < 0 || line >= int(lines_.size())) return;
    std::vector<int> lines = box_.isSelected(line) ? box_.selection() : std::vector<int>{line};
    const int now = loopsOf(line);
    std::vector<gemui::MenuItem> items;
    gemui::MenuItem m;
    m.label = "As Per title";
    m.tip = "The number of Per title, in the PLAYER frame";
    m.marked = now < 0;
    m.pick = [this, lines] { setLoops(lines, -1); };
    items.push_back(std::move(m));
    items.push_back(gemui::MenuItem::separatorItem());
    for (const int n : PlayerPanel::kPerTitleChoices) {
        gemui::MenuItem c;
        c.label = n <= 0 ? std::string("\u221e") : std::to_string(n);
        c.raw = true;
        c.marked = now == n;
        c.pick = [this, lines, n] { setLoops(lines, n); };
        items.push_back(std::move(c));
    }
    gemui::MenuList::open(m_.playerDesk(), std::move(items), -1, cell, false);
}

// What the Loops column and the list's length are drawn with: Loop, Per title, Loop from Start.
int PlayerView::loopsKey() const {
    return (panel_.looping() ? 100 : 0) + (panel_.exportSettings().fromStart ? 1000 : 0) + panel_.perTitle();
}

// A line each: "x" and its passes, its own or Per title's; none on a file's line of several subsongs.
void PlayerView::showLoops() {
    loopsShown_ = loopsKey();
    const auto name = [](int n) { return "x" + (n <= 0 ? std::string("\u221e") : std::to_string(n)); };
    std::vector<std::string> text;
    std::vector<bool> own;
    text.reserve(lines_.size());
    own.reserve(lines_.size());
    for (const Line& l : lines_) {
        const TuneInfo* i = infoOf(list_[size_t(l.entry)]);
        if (l.subsong <= 0 && i && i->subsongs > 1) {
            text.emplace_back();
            own.push_back(false);
            continue;
        }
        const auto it = loops_.find(favKey(l.entry, l.subsong));
        own.push_back(it != loops_.end());
        text.push_back(name(it != loops_.end() ? it->second : panel_.perTitle()));
    }
    box_.setLoops(std::move(text), std::move(own), panel_.looping());
    // The length of the whole list after its legend (Indus, 05/11/2026 09:15); with Loop, the titles' Loops in it.
    // Before it the counter, "(2/6 - 3:00)": the lengths known only, no "+", the tooltip saying how
    // many are not counted.
    int unknown = 0;
    const std::string total = totalText(&unknown);
    const std::string counter = counterText();
    listFs_.setHint(counter.empty() ? std::string() : "(" + counter + (total.empty() ? "" : " - " + total) + ")");
    std::string tip;
    if (!counter.empty()) {
        const size_t slash = counter.find('/');
        tip = counter[0] == '-' ? "No title of the playlist playing, " + counter.substr(slash + 1) + " titles"
              : random_         ? "Title " + counter.substr(0, slash) + " of " + counter.substr(slash + 1) + " drawn"
                                : "Title " + counter.substr(0, slash) + " of " + counter.substr(slash + 1) + " in the playlist";
        if (!total.empty()) tip += "\nThe playlist lasts " + total;
        if (unknown == 1) tip += "\n1 title of unknown length not counted";
        else if (unknown > 1) tip += "\n" + std::to_string(unknown) + " titles of unknown length not counted";
    }
    if (tip != listFs_.tip()) listFs_.setTip(tip);
}

std::string PlayerView::lowerText(int entry, int subsong) const {
    std::string t;
    if (entry < 0 || entry >= int(list_.size())) return t;
    const std::string path = filePath(list_[size_t(entry)]);
    const TuneInfo* i = infoOf(path);
    if (subsong <= 0) {
        t = tuneLine(i, baseName(path)) + '\n' + baseName(path);
    } else if (i && size_t(subsong) <= i->names.size()) {
        t = i->names[size_t(subsong - 1)];
    }
    for (char& c : t) c = char(std::tolower(uint8_t(c)));
    return t;
}

// A title shown: its file's line or its own holds the text, and it or its file is a favourite.
bool PlayerView::titleShown(int entry, int subsong) const {
    if (!search_.empty()) {
        std::string q = search_;
        for (char& c : q) c = char(std::tolower(uint8_t(c)));
        if (lowerText(entry, 0).find(q) == std::string::npos &&
            (subsong <= 0 || lowerText(entry, subsong).find(q) == std::string::npos))
            return false;
    }
    if (favOnly_ && !favourite(entry, 0) && (subsong <= 0 || !favourite(entry, subsong))) return false;
    return true;
}

bool PlayerView::entryShown(int entry) const {
    if (!filtered()) return true;
    if (titleShown(entry, 0)) return true;
    const int n = subsongsOf(entry);
    for (int k = 1; k <= n && n > 1; ++k)
        if (kept(list_[size_t(entry)], k) && titleShown(entry, k)) return true;
    return false;
}

int PlayerView::shownSubsong(int entry, int after, int count) const {
    for (int k = nextSubsong(entry, after, count); k > 0; k = nextSubsong(entry, k, count))
        if (titleShown(entry, k)) return k;
    return -1;
}

void PlayerView::setSearch(const std::string& text) {
    if (text == search_) return;
    search_ = text;
    if (searchField_.text() != text) searchField_.setText(text);
    refreshList();
}

void PlayerView::setFavouritesOnly(bool on) {
    favOnly_ = on;
    favBtn_.setOn(on);
    refreshList();
}

void PlayerView::setRepeat(bool on) {
    repeat_ = on;
    repeatBtn_.setOn(on);
    m_.host_.setPreference(kRepeatPref, on ? "1" : "0");
    refreshList();
}

int PlayerView::defaultLength(const Host& host) {
    return std::clamp(std::atoi(host.preference(kDefaultLengthPref, "0").c_str()), 0, 3600);
}

std::vector<gemui::MenuItem> PlayerView::recentMenu() {
    std::vector<gemui::MenuItem> items;
    for (const std::string& p : recent_) {
        gemui::MenuItem e;
        e.label = baseName(p);
        e.raw = true;
        e.pick = [this, p] { playRecent(p, 0); };
        items.push_back(std::move(e));
    }
    if (items.empty()) {
        gemui::MenuItem e;
        e.label = "None";
        e.disabled = true;
        e.why = "No file played yet";
        items.push_back(std::move(e));
    }
    return items;
}

std::vector<gemui::MenuItem> PlayerView::historyMenu() {
    std::vector<gemui::MenuItem> items;
    // Each title after its rank, 1 the latest, right-aligned (Indus, 25/12/2026 16:57).
    const size_t digits = std::to_string(history_.size()).size();
    for (const std::string& key : history_) {
        const size_t tab = key.rfind('\t');
        const std::string path = key.substr(0, tab);
        const int k = tab == std::string::npos ? 0 : std::atoi(key.c_str() + tab + 1);
        const TuneInfo* i = infoOf(path);
        std::string label = tuneLine(i, baseName(path));
        if (k > 0) {
            const bool named = i && size_t(k) <= i->names.size() && !i->names[size_t(k - 1)].empty();
            label += " - " + (named ? i->names[size_t(k - 1)] : "#" + std::to_string(k));
        }
        gemui::MenuItem e;
        const std::string rank = std::to_string(items.size() + 1);
        e.label = std::string(digits - rank.size(), ' ') + rank + "  " + label;
        e.raw = true;
        e.pick = [this, path, k] { playRecent(path, k); };
        items.push_back(std::move(e));
    }
    if (!items.empty()) {
        items.push_back({});
        items.back().separator = true;
        gemui::MenuItem c;
        c.label = "Clear history";
        c.pick = [this] {
            history_.clear();
            recent_.clear();
            m_.host_.setPreference(kHistoryPref, "");
            m_.host_.setPreference(kRecentPref, "");
        };
        items.push_back(std::move(c));
    } else {
        gemui::MenuItem e;
        e.label = "None";
        e.disabled = true;
        e.why = "No title played yet";
        items.push_back(std::move(e));
    }
    return items;
}

// A file of Recent files or a title of History: the entry of its file plays, added at the end when there is none.
void PlayerView::playRecent(const std::string& path, int subsong) {
    int e = -1;
    for (int i = 0; i < int(list_.size()) && e < 0; ++i)
        if (filePath(list_[size_t(i)]) == path && (subsong <= 0 || listed(list_[size_t(i)], subsong))) e = i;
    if (e < 0) {
        addFiles({path}, false);
        for (int i = int(list_.size()) - 1; i >= 0 && e < 0; --i)
            if (list_[size_t(i)] == path) e = i;
    }
    if (e >= 0) playEntry(e, std::max(0, subsong));
}

void PlayerView::setSleep(Sleep mode, int count) {
    sleep_ = mode;
    sleepStop_ = -1;
    sleepAt_ = mode == Sleep::Minutes ? now() + 60.0 * std::max(1, count) : 0;
    // Nothing playing: the next title started is the first of the N (it takes one off as it starts).
    // A title paused is the first too (review of 26/12/2026).
    const Host::YmPlayer& y = m_.host_.ymPlayer();
    const bool current = y.loaded && (y.playing || panel_.paused());
    sleepTitles_ = mode == Sleep::Titles ? std::clamp(count, 1, kSleepTitlesMax) + (current ? 0 : 1) : 0;
    sleepBtn_.setText(sleepText());
    sleepBtn_.setOn(mode != Sleep::Off);
    refreshList();
}

double PlayerView::sleepLeft() const { return sleep_ == Sleep::Minutes ? std::max(0.0, sleepAt_ - now()) : 0; }

std::string PlayerView::sleepText() const {
    if (sleep_ == Sleep::Titles) return "Sleep " + std::to_string(std::max(1, sleepTitles_)) + " left";
    if (sleep_ != Sleep::Minutes) return "Sleep";
    const int left = int(std::ceil(sleepLeft()));
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d:%02d", left / 60, left % 60);
    return std::string("Sleep ") + buf;
}

// Sleep > Custom... (Indus, 26/12/2026 11:45) and After N titles > Custom..., as History size's:
// nothing typed changes nothing, out of range is clamped; the value typed is the next one offered.
void PlayerView::customSleep(bool titles) {
    const char* pref = titles ? "playerSleepTitles" : "playerSleepMinutes";
    const int most = titles ? kSleepTitlesMax : kSleepMinutesMax;
    gemui::Alert::Spec spec;
    spec.lines = {{titles ? "Stop after how many titles" : "Stop after how many minutes"},
                  {"(1 to " + std::to_string(most) + "):"}};
    spec.promptButtons();
    spec.inputText = m_.host_.preference(pref, titles ? "4" : "180");
    spec.inputChars = 6;
    spec.inputMax = 4;
    gemui::Alert::open(m_.playerDesk(), std::move(spec), [this, titles, pref, most](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        std::string digits;
        for (const char c : text)
            if (c >= '0' && c <= '9') digits += c;
            else if (c != ' ') return;
        if (digits.empty()) return;
        const int n = digits.size() > 4 ? most : std::clamp(std::stoi(digits), 1, most);
        m_.host_.setPreference(pref, std::to_string(n));
        setSleep(titles ? Sleep::Titles : Sleep::Minutes, n);
    });
}

// The timer's end: the playback fades out, then stops.
void PlayerView::sleepEnds() {
    sleep_ = Sleep::Off;
    sleepBtn_.setOn(false);
    sleepBtn_.setText(sleepText());
    if (!m_.host_.ymPlayer().playing) return;
    m_.host_.ymFadeOut(kSleepFade);
    sleepStop_ = now() + kSleepFade;
}

void PlayerView::dragOut() {
    std::vector<std::string> paths;
    for (int e : selectedEntries()) {
        const std::string p = filePath(list_[size_t(e)]);
        if (std::find(paths.begin(), paths.end(), p) == paths.end()) paths.push_back(p);
    }
    if (!paths.empty()) m_.host_.dragFilesOut(paths);
}

bool PlayerView::mediaKey(int code) {
    switch (code) {
    case gemui::KeyEvent::kMediaPlay:  // Play/Pause: what plays held, what Pause held taken up
        if (panel_.pause()) return true;
        if (!list_.empty()) playList();
        else panel_.press("Play");
        return true;
    case gemui::KeyEvent::kMediaStop:
        if (m_.host_.ymPlayer().playing || panel_.paused()) panel_.stop();  // back to its start
        return true;
    case gemui::KeyEvent::kMediaNext: step(1); return true;
    case gemui::KeyEvent::kMediaPrevious: step(-1); return true;
    default: return false;
    }
}

std::vector<gemui::Widget*> PlayerView::widgets() {
    // The frames first: what they hold is painted over them.
    return {&playerFs_,  &voicesFs_, &listFs_,     &meters_,   &box_,     &listPlay_, &prev_,  &next_,
            &randomBtn_, &add_,      &fileBtn_,    &clear_,    &fadeBtn_, &xfadeSl_,  &xfadev_,
            // Mute and solo, stereo, search, favourites, Repeat, sleep, A-B loop, spectrum
            &stereoLab_, &stereoBtn_, &widthSl_, &widthv_, &searchLab_, &searchField_, &favBtn_, &repeatBtn_, &sleepBtn_,
            &spectrum_,
            // VOICES' PSG chooser, over the meters
            &psgPrev_, &psgNext_};
}

bool PlayerView::owns(const gemui::Widget* w) {
    const std::vector<gemui::Widget*> all = widgets();
    return std::find(all.begin(), all.end(), w) != all.end() || panel_.owns(w);
}

void PlayerView::addTo(gemui::Widget& parent) {
    for (gemui::Widget* w : {static_cast<gemui::Widget*>(&playerFs_), static_cast<gemui::Widget*>(&voicesFs_),
                             static_cast<gemui::Widget*>(&listFs_)})
        parent.add(*w);
    panel_.addTo(parent);
    for (gemui::Widget* w : {static_cast<gemui::Widget*>(&meters_), static_cast<gemui::Widget*>(&box_),
                             static_cast<gemui::Widget*>(&listPlay_), static_cast<gemui::Widget*>(&prev_),
                             static_cast<gemui::Widget*>(&next_),
                             static_cast<gemui::Widget*>(&randomBtn_), static_cast<gemui::Widget*>(&add_),
                             static_cast<gemui::Widget*>(&fileBtn_), static_cast<gemui::Widget*>(&clear_),
                             static_cast<gemui::Widget*>(&fadeBtn_), static_cast<gemui::Widget*>(&xfadeSl_),
                             static_cast<gemui::Widget*>(&xfadev_)})
        parent.add(*w);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &stereoLab_, &stereoBtn_, &widthSl_, &widthv_, &searchLab_, &searchField_, &favBtn_, &repeatBtn_, &sleepBtn_,
             &spectrum_, &psgPrev_, &psgNext_})  // VOICES' PSG chooser over the meters
        parent.add(*w);
}

gemui::MenuItem PlayerView::onTopItem() {
    gemui::MenuItem m;
    m.label = "Always on top";
    m.checkable = true;
    m.marked = m_.host_.prefOn(kOnTopPref, false);
    m.tip = "Mini view: the window kept over the other windows";
    if (!m_.host_.canStayOnTop()) {
        m.disabled = true;
        m.why = "The host's window: its own settings keep it on top or not";
    }
    m.pick = [this] {
        m_.host_.setPreference(kOnTopPref, m_.host_.prefOn(kOnTopPref, false) ? "0" : "1");
        sendOnTop(onTopWanted());
    };
    return m;
}

bool PlayerView::onTopWanted() const { return active_ && panel_.mini() && m_.host_.prefOn(kOnTopPref, false); }

void PlayerView::sendOnTop(bool on) {
    if (int(on) == onTopSent_ || !m_.host_.canStayOnTop()) return;  // no window yet: at a later poll
    onTopSent_ = int(on);
    m_.host_.setOnTop(on);
}

void PlayerView::setActive(bool on) {
    sendOnTop(on && panel_.mini() && m_.host_.prefOn(kOnTopPref, false));  // in Mini only
    if (on == active_) return;
    for (gemui::Widget* w : widgets()) w->setVisible(on);
    if (on) load();
    if (on) panel_.setMinutes(lengthInMinutes(m_.host_));  // PLAYER's position as Settings > Duration
    panel_.setActive(on);  // before active_: its first layout is the main window's, under way
    active_ = on;
    wasPlaying_ = false;
    // The voices cut while the view shows only.
    if (!on) {
        mute_ = solo_ = 0;
        psgMute_ = psgSolo_ = trackMute_ = trackSolo_ = 0;
        // Normalize is the view's (review): the YM Player window of the Studio and the Information box
        // play at 0 dB, as Volume at 100 %; the gain is sent again when the view comes back.
        normGain_ = 1.0f;
        normSig_.reset();
        m_.host_.ymNormalize(1.0f);
    }
    sendVoices();
    if (on) refreshList();
}


// Every "player..." preference parsed back into the view's state (the formats are those save and saveInfo write);
// malformed lines are skipped.
void PlayerView::load() {
    list_ = splitLines(m_.host_.preference(kListPref, ""));
    added_ = splitLines(m_.host_.preference(kAddedPref, ""));
    lastSort_ = std::clamp(std::atoi(m_.host_.preference(kSortPref, "-1").c_str()), -2, 5);  // -2: none
    keepAdded();
    folded_.clear();
    for (std::string& p : splitLines(m_.host_.preference(kFoldedPref, ""))) folded_.insert(std::move(p));
    removed_.clear();
    for (const std::string& line : splitLines(m_.host_.preference(kRemovedPref, ""))) {
        const size_t tab = line.rfind('\t');
        if (tab == std::string::npos || tab == 0) continue;
        std::set<int> subs;
        for (size_t from = tab + 1; from < line.size();) {
            const size_t sp = line.find(' ', from);
            const int k = std::atoi(line.substr(from, sp == std::string::npos ? sp : sp - from).c_str());
            if (k >= 1 && k <= 256) subs.insert(k);
            if (sp == std::string::npos) break;
            from = sp + 1;
        }
        if (!subs.empty()) removed_[line.substr(0, tab)] = std::move(subs);
    }
    // The titles' Loops: "path<TAB>subsong<TAB>passes", subsong 0 for a file of one title.
    loops_.clear();
    for (const std::string& line : splitLines(m_.host_.preference(kLoopsPref, ""))) {
        const size_t t2 = line.rfind('\t');
        if (t2 == std::string::npos || t2 == 0) continue;
        const size_t t1 = line.rfind('\t', t2 - 1);
        if (t1 == std::string::npos || t1 == 0) continue;
        const int k = std::atoi(line.substr(t1 + 1, t2 - t1 - 1).c_str()), n = std::atoi(line.substr(t2 + 1).c_str());
        if (k < 0 || k > 256 || n < 0 || n > 8) continue;
        const std::string path = line.substr(0, t1);
        loops_[k == 0 ? path : path + '\t' + std::to_string(k)] = n;
    }
    random_ = m_.host_.prefOn(kRandomPref, false);
    regChannel_ = std::clamp(std::atoi(m_.host_.preference(kRegVoicePref, "0").c_str()), 0, 2);
    meters_.setChosen(regChannel_);
    scopeDma_ = m_.host_.prefOn(kScopeDmaPref, false);
    meters_.setDmaChosen(scopeDma_);
    played_.clear();
    roundFirst_.clear();
    for (std::string& p : splitLines(m_.host_.preference(kPlayedPref, "")))
        if (hasFile(filePath(p))) played_.push_back(std::move(p));
    if (std::string r = m_.host_.preference(kRoundPref, "");
        std::find(played_.begin(), played_.end(), r) != played_.end())
        roundFirst_ = std::move(r);
    const std::optional<double> at = gemui::typedNumber(m_.host_.preference(kListAtPref, "-1"));
    at_ = at ? int(std::lround(*at)) : -1;
    if (at_ < 0 || at_ >= int(list_.size())) at_ = -1;
    // No fade: the slider from 1 s; a 0 s kept from before is No fade, the slider at its default.
    const int savedFade = std::atoi(m_.host_.preference(kXfadePref, "0").c_str());
    xfade_ = savedFade < 1 ? kDefaultFade : std::min(savedFade, kMaxCrossfade);
    xfadeSl_.setValue(xfade_);
    // Normalize's measures: "<path>[\t<subsong>]\t<LUFS>\t<peak>", the two numbers last.
    for (const std::string& line : splitLines(m_.host_.preference(kLoudnessCachePref, ""))) {
        const size_t b = line.rfind('\t');
        const size_t a = b == std::string::npos || b == 0 ? std::string::npos : line.rfind('\t', b - 1);
        if (a == std::string::npos || a == 0) continue;
        const std::optional<double> lufs = gemui::typedNumber(line.substr(a + 1, b - a - 1));
        const std::optional<double> peak = gemui::typedNumber(line.substr(b + 1));
        if (lufs && peak) loud_[line.substr(0, a)] = {float(*lufs), float(*peak)};
    }
    // What is known of the files, read again only when it is not there: a line per file, its
    // fields separated by tabs (path, subsongs, default subsong, lengths separated by spaces, title, author, the name
    // of each subsong).
    for (const std::string& line : splitLines(m_.host_.preference(kInfoPref, ""))) {
        std::vector<std::string> f;
        for (size_t from = 0;;) {
            const size_t tab = line.find('\t', from);
            f.push_back(line.substr(from, tab == std::string::npos ? tab : tab - from));
            if (tab == std::string::npos) break;
            from = tab + 1;
        }
        if (f.size() < 4 || f[0].empty()) continue;
        TuneInfo i;
        i.subsongs = std::clamp(std::atoi(f[1].c_str()), 1, 256);
        i.defaultSubsong = std::clamp(std::atoi(f[2].c_str()), 1, i.subsongs);
        for (size_t from = 0; from < f[3].size();) {
            const size_t sp = f[3].find(' ', from);
            const std::string n = f[3].substr(from, sp == std::string::npos ? sp : sp - from);
            const size_t at = n.find('@');  // "length@again", what a loop plays again
            const std::optional<double> v = gemui::typedNumber(n.substr(0, at));
            i.seconds.push_back(v && *v > 0 ? *v : 0);
            if (at != std::string::npos)
                if (const std::optional<double> a = gemui::typedNumber(n.substr(at + 1)); a && *a != 0) {
                    i.again.resize(i.seconds.size());
                    i.again.back() = *a > 0 ? *a : -1;  // -1: read, no loop (O1)
                }
            if (sp == std::string::npos) break;
            from = sp + 1;
        }
        i.seconds.resize(size_t(i.subsongs));
        if (f.size() > 4) i.title = f[4];
        if (f.size() > 5) i.author = f[5];
        if (f.size() > 6) {
            i.names.assign(f.begin() + 6, f.end());
            i.names.resize(size_t(i.subsongs));
        }
        if (std::none_of(i.seconds.begin(), i.seconds.end(), [](double s) { return s > 0; })) recheck_.insert(f[0]);
        // A YM dump kept without its loop: read again, for the playlist's length with Loop.
        if (std::string e = f[0].size() > 3 ? f[0].substr(f[0].size() - 3) : std::string(); i.again.empty()) {
            for (char& c : e) c = char(std::tolower(uint8_t(c)));
            if (e == ".ym") recheck_.insert(f[0]);
        }
        info_[f[0]] = std::move(i);
    }
    xfadev_.setText(std::to_string(xfade_) + " s");
    // Without a choice kept, Cross-fade when the seconds were kept (as earlier), else No fade.
    const int mode = std::atoi(m_.host_.preference(kFadeModePref, savedFade < 1 ? "0" : "1").c_str());
    setFadeMode(savedFade < 1 || mode < 0 || mode >= int(kFadeModes.size()) ? FadeMode::None : FadeMode(mode));
    // Stereo, favourites, Recent and History, Repeat
    stereo_ = Stereo(std::clamp(std::atoi(m_.host_.preference(kStereoPref, "0").c_str()), 0, 2));
    width_ = std::clamp(std::atoi(m_.host_.preference(kWidthPref, "100").c_str()), 0, 100);
    sendStereo();
    favourites_.clear();
    for (std::string& k : splitLines(m_.host_.preference(kFavouritesPref, ""))) favourites_.insert(std::move(k));
    recent_ = splitLines(m_.host_.preference(kRecentPref, ""));
    history_ = splitLines(m_.host_.preference(kHistoryPref, ""));
    repeat_ = m_.host_.prefOn(kRepeatPref, false);
    repeatBtn_.setOn(repeat_);
    favBtn_.setOn(favOnly_);
    sleepBtn_.setText(sleepText());
}

void PlayerView::setFadeMode(FadeMode mode) {
    fadeMode_ = mode;
    fadeBtn_.setText(kFadeModes[size_t(mode)]);
    m_.host_.setPreference(kFadeModePref, std::to_string(int(mode)));
    // No fade: the slider and its value greyed, a clean cut from one title to the next.
    xfadeSl_.setEnabled(mode != FadeMode::None);
    xfadev_.setEnabled(mode != FadeMode::None);
    // The value and its "s" greyed too (Indus, 24/12/2026 17:29: only the slider was): a dim field, 30 %, no input.
    xfadev_.setDim(mode == FadeMode::None);
}

// The order added: the files gone left out, those new at the end in the list's order.
void PlayerView::keepAdded() {
    std::set<std::string> files;
    for (const std::string& p : list_) files.insert(filePath(p));
    std::vector<std::string> a;
    std::set<std::string> in;
    for (const std::string& f : added_)
        if (files.count(f) && in.insert(f).second) a.push_back(f);
    for (const std::string& p : list_)
        if (in.insert(filePath(p)).second) a.push_back(filePath(p));
    added_ = std::move(a);
}

void PlayerView::save() {
    keepAdded();
    m_.host_.setPreference(kListPref, joined(list_));
    m_.host_.setPreference(kAddedPref, joined(added_));
    m_.host_.setPreference(kSortPref, std::to_string(lastSort_));
    m_.host_.setPreference(kListAtPref, std::to_string(at_));
    m_.host_.setPreference(kRandomPref, random_ ? "1" : "0");
    m_.host_.setPreference(kPlayedPref, joined(played_));
    m_.host_.setPreference(kRoundPref, roundFirst_);
    std::vector<std::string> folded;
    for (const std::string& p : list_)
        if (folded_.count(p)) folded.push_back(p);
    m_.host_.setPreference(kFoldedPref, joined(folded));
    // The subsongs removed of the files still there; those of a file gone are forgotten.
    std::vector<std::string> removed;
    for (auto it = removed_.begin(); it != removed_.end();) {
        if (it->second.empty() || std::find(list_.begin(), list_.end(), it->first) == list_.end()) {
            it = removed_.erase(it);
            continue;
        }
        std::string line = it->first + "\t";
        for (int k : it->second) line += (line.back() == '\t' ? "" : " ") + std::to_string(k);
        removed.push_back(std::move(line));
        ++it;
    }
    m_.host_.setPreference(kRemovedPref, joined(removed));
    // The Loops of the files still there; those of a file gone are forgotten.
    std::set<std::string> paths;  // built only when a title has Loops of its own (review of 23/12/2026, O1)
    if (!loops_.empty())
        for (const std::string& e : list_) paths.insert(filePath(e));
    std::vector<std::string> loops;
    for (auto it = loops_.begin(); it != loops_.end();) {
        const size_t tab = it->first.rfind('\t');
        const bool sub = tab != std::string::npos && tab > 0 && it->first.find_first_not_of("0123456789", tab + 1) ==
                                                                    std::string::npos;
        const std::string path = sub ? it->first.substr(0, tab) : it->first;
        if (!paths.count(path)) {
            it = loops_.erase(it);
            continue;
        }
        loops.push_back(path + '\t' + (sub ? it->first.substr(tab + 1) : std::string("0")) + '\t' +
                        std::to_string(it->second));
        ++it;
    }
    m_.host_.setPreference(kLoopsPref, joined(loops));
}

void PlayerView::saveInfo() {
    infoDirty_ = false;
    std::string all;
    char num[32];
    std::set<std::string> done;
    for (const std::string& e : list_) {
        // Known by its file, whatever subsongs the entry names (79); once per file.
        const std::string p = filePath(e);
        if (!done.insert(p).second) continue;
        const auto it = info_.find(p);
        if (it == info_.end()) continue;
        const TuneInfo& i = it->second;
        all += (all.empty() ? "" : "\n") + p + "\t" + std::to_string(i.subsongs) + "\t" +
               std::to_string(i.defaultSubsong) + "\t";
        for (size_t k = 0; k < i.seconds.size(); ++k) {
            // The decimal point whatever the locale.
            std::snprintf(num, sizeof num, "%s", gemui::formatDecimal("%.3f", i.seconds[k]).c_str());
            all += (k ? " " : "") + std::string(num);
            if (k < i.again.size() && i.again[k] > 0)  // what a loop plays again
                all += "@" + gemui::formatDecimal("%.3f", i.again[k]);
            else if (k < i.again.size() && i.again[k] < 0)  // read, no loop: not read again (O1)
                all += "@-1";
        }
        all += "\t" + i.title + "\t" + i.author;  // without tab nor line break (TuneInfo.h)
        for (const std::string& n : i.names) all += "\t" + n;
    }
    m_.host_.setPreference(kInfoPref, all);
}

const TuneInfo* PlayerView::infoOf(const std::string& path) const {
    const auto it = info_.find(filePath(path));  // a subsong's entry: its file's
    return it == info_.end() ? nullptr : &it->second;
}

std::string PlayerView::filePath(const std::string& entry) {
    const size_t tab = entry.find('\t');
    return tab == std::string::npos ? entry : entry.substr(0, tab);
}

std::vector<int> PlayerView::entrySubsongs(const std::string& entry) {
    std::vector<int> out;
    const size_t tab = entry.find('\t');
    if (tab == std::string::npos) return out;
    for (size_t from = tab + 1; from < entry.size();) {
        const size_t comma = entry.find(',', from);
        const int k = std::atoi(entry.substr(from, comma == std::string::npos ? comma : comma - from).c_str());
        if (k >= 1 && k <= 256 && std::find(out.begin(), out.end(), k) == out.end()) out.push_back(k);
        if (comma == std::string::npos) break;
        from = comma + 1;
    }
    return out;
}

std::string PlayerView::entryText(const std::string& file, const std::vector<int>& subsongs) {
    std::string e = file;
    for (size_t n = 0; n < subsongs.size(); ++n) e += (n ? "," : "\t") + std::to_string(subsongs[n]);
    return e;
}

bool PlayerView::listed(const std::string& entry, int subsong) {
    const std::vector<int> l = entrySubsongs(entry);
    return l.empty() || std::find(l.begin(), l.end(), subsong) != l.end();
}

int PlayerView::subsongsOf(int entry) const {
    if (entry < 0 || entry >= int(list_.size())) return 1;
    const TuneInfo* i = infoOf(list_[size_t(entry)]);
    return i ? i->subsongs : 1;
}

std::string PlayerView::titleOf(int entry, int subsong) const {
    return titleKey(filePath(list_[size_t(entry)]), subsong);  // a subsong is the same title in any entry
}

int PlayerView::entryOf(const std::string& key, int sub) const {
    if (key.empty()) return -1;
    if (const auto it = std::find(list_.begin(), list_.end(), key); it != list_.end()) return int(it - list_.begin());
    const std::string file = filePath(key);
    int first = -1;
    for (int e = 0; e < int(list_.size()); ++e) {
        if (filePath(list_[size_t(e)]) != file) continue;
        if (sub > 0 && kept(list_[size_t(e)], sub)) return e;
        if (first < 0) first = e;
    }
    return first;
}

bool PlayerView::hasFile(const std::string& file) const {
    return std::any_of(list_.begin(), list_.end(), [&file](const std::string& e) { return filePath(e) == file; });
}

bool PlayerView::holds(const Host::YmPlayer& y, int entry) const {
    return entry >= 0 && entry < int(list_.size()) && y.loaded &&
           y.name.rfind(baseName(filePath(list_[size_t(entry)])), 0) == 0;
}

int PlayerView::lineOf(int entry, int subsong) const {
    if (entry < 0) return -1;
    const auto it = std::find(lines_.begin(), lines_.end(), Line{entry, subsong});
    return it == lines_.end() ? -1 : int(it - lines_.begin());
}

const std::set<int>* PlayerView::removedSubsongs(const std::string& path) const {
    const auto it = removed_.find(path);
    return it == removed_.end() || it->second.empty() ? nullptr : &it->second;
}

bool PlayerView::kept(const std::string& path, int subsong) const {
    if (!listed(path, subsong)) return false;  // an entry of some of its file's subsongs
    const std::set<int>* r = removedSubsongs(path);
    return !r || !r->count(subsong);
}

int PlayerView::firstSubsong(int entry) const {
    if (entry < 0 || entry >= int(list_.size())) return 1;
    const int k = nextSubsong(entry, 0, subsongsOf(entry));
    return k > 0 ? k : 1;
}

int PlayerView::nextSubsong(int entry, int after, int count) const {
    if (entry < 0 || entry >= int(list_.size())) return -1;
    // An entry of some subsongs: in its order, those of its duration.
    if (const std::vector<int> l = entrySubsongs(list_[size_t(entry)]); !l.empty()) {
        auto it = after > 0 ? std::find(l.begin(), l.end(), after) : l.begin();
        if (after > 0 && it != l.end()) ++it;
        for (; it != l.end(); ++it)
            if (*it <= count && kept(list_[size_t(entry)], *it)) return *it;
        return -1;
    }
    for (int k = std::max(after, 0) + 1; k <= count; ++k)
        if (kept(list_[size_t(entry)], k)) return k;
    return -1;
}

bool PlayerView::lengthInMinutes(const Host& host) { return host.preference(kLengthPref, "m:ss") != "ss"; }

PlayerView::Picked PlayerView::picked() const {
    const auto at = [this](int line) -> std::pair<std::string, int> {
        if (line < 0 || line >= int(lines_.size())) return {std::string(), -1};
        const Line& l = lines_[size_t(line)];
        if (l.entry < 0 || l.entry >= int(list_.size())) return {std::string(), -1};
        return {list_[size_t(l.entry)], l.subsong};
    };
    Picked p;
    for (int i : box_.selection())
        if (std::pair<std::string, int> k = at(i); k.second >= 0) p.lines.push_back(std::move(k));
    p.focus = at(box_.selected());
    p.anchor = at(box_.anchor());
    return p;
}

std::vector<int> PlayerView::selectedEntries() const {
    std::vector<int> out;
    for (int i : box_.selection())
        if (i < int(lines_.size()) && (out.empty() || out.back() != lines_[size_t(i)].entry))
            out.push_back(lines_[size_t(i)].entry);
    return out;
}

void PlayerView::selectAll() {
    if (!lines_.empty()) {
        std::vector<int> all(lines_.size());
        for (int i = 0; i < int(all.size()); ++i) all[size_t(i)] = i;
        box_.setSelection(all, box_.selected() >= 0 ? box_.selected() : 0, 0);
    }
}

void PlayerView::refreshList(const Picked* keep) {
    ++listGen_;
    // The selection, on the same files and subsongs after the change.
    const Picked before = keep ? *keep : picked();
    // A line per file, then one per subsong when it has several, with their lengths, the author and
    // title of a file, the name of a subsong, when they are known.
    std::vector<std::string> names, times;
    lines_.clear();
    panel_.setRecordAll(!list_.empty());  // greyed without a playlist
    const bool minutes = minutes_ = lengthInMinutes(m_.host_);
    std::vector<bool> shifted, translated;
    std::vector<PlaylistBox::Fold> folds;
    std::vector<bool> stars;  // a favourite's star, a line each
    for (int e = 0; e < int(list_.size()); ++e) {
        const TuneInfo* i = infoOf(list_[size_t(e)]);
        if (!entryShown(e)) continue;  // the search and Favourites only
        lines_.push_back({e, 0});
        stars.push_back(favourite(e, 0));
        names.push_back(tuneLine(i, baseName(filePath(list_[size_t(e)]))));  // author and title
        shifted.push_back(false);
        translated.push_back(false);
        if (!i || i->subsongs <= 1) {
            times.push_back(i && !i->seconds.empty() ? lengthText(i->seconds[0], minutes) : std::string());
            folds.push_back(PlaylistBox::Fold::None);
            continue;
        }
        times.emplace_back();
        const bool hidden = folded_.count(list_[size_t(e)]) > 0;
        // Its triangle: hidden or shown.
        folds.push_back(hidden ? PlaylistBox::Fold::Folded : PlaylistBox::Fold::Open);
        if (hidden) continue;  // its subsongs hidden
        // Its subsongs, or those of the entry in its order under the file's line (Indus, 06/11/2026 12:49).
        std::vector<int> order = entrySubsongs(list_[size_t(e)]);
        if (order.empty())
            for (int k = 1; k <= i->subsongs; ++k) order.push_back(k);
        for (int k : order) {
            if (k > i->subsongs || !kept(list_[size_t(e)], k)) continue;  // removed, the others keeping their numbers
            if (filtered() && !titleShown(e, k)) continue;                 // not matching the search
            const std::string* name = size_t(k) <= i->names.size() ? &i->names[size_t(k - 1)] : nullptr;
            const bool named = name && !name->empty();
            lines_.push_back({e, k});
            stars.push_back(favourite(e, k));
            folds.push_back(PlaylistBox::Fold::None);
            names.push_back(named ? *name : "Subsong " + std::to_string(k));
            shifted.push_back(true);
            translated.push_back(!named);
            const bool known = size_t(k) <= i->seconds.size();
            times.push_back(known ? lengthText(i->seconds[size_t(k - 1)], minutes) : std::string());
        }
    }
    box_.setItems(std::move(names), std::move(times), std::move(shifted), std::move(translated));
    box_.setFolds(std::move(folds));
    box_.setStars(std::move(stars));
    showLoops();  // with the length of the whole list
    const auto lineAt = [this](const std::pair<std::string, int>& k) {
        // The entry itself, else the entry of the subsong, else the file's (a list sorted by Duration (subsongs) or
        // again by another key).
        const int e = k.second < 0 ? -1 : entryOf(k.first, k.second);
        if (e < 0) return -1;
        const int l = lineOf(e, k.second);
        return l >= 0 ? l : lineOf(e, 0);  // a subsong's line gone: its file's
    };
    std::vector<int> sel;
    for (const std::pair<std::string, int>& k : before.lines)
        if (const int l = lineAt(k); l >= 0) sel.push_back(l);
    box_.setSelection(sel, lineAt(before.focus), lineAt(before.anchor));
    // The frame on the line playing, scrolled into view when another one starts; the selection stays.
    const int sub = subsongsOf(at_) > 1 ? atSub_ : 0;
    std::pair<std::string, int> playing = at_ >= 0 ? std::pair{list_[size_t(at_)], sub} : std::pair{std::string(), -1};
    const int playingLine = lineOf(at_, sub);
    box_.setCurrent(playingLine >= 0 ? playingLine : lineOf(at_, 0), playing != shownPlaying_);  // folded: the file
    shownPlaying_ = std::move(playing);
    const bool any = !list_.empty();
    bool back = any && at_ > 0, ahead = any && at_ + 1 < int(list_.size());
    if (random_) {
        // Random: back through the titles played, ahead while one is left (each subsong a title).
        const auto it = at_ >= 0 ? std::find(played_.begin(), played_.end(), titleOf(at_, atSub_))
                                 : played_.end();
        back = it != played_.end() && it != played_.begin();
        ahead = !titlesLeft().empty() || drawnAfter().entry >= 0;
    }
    // Repeat goes on past the last title.
    ahead = ahead || !queued_.empty() || (repeat_ && any && sleep_ != Sleep::List);
    prev_.setEnabled(back);
    next_.setEnabled(ahead);
    panel_.setNextFile(ahead);
    panel_.setPrevFile(back);  // Mini's
    randomBtn_.setOn(random_);
    randomBtn_.setEnabled(any);
    repeatBtn_.setOn(repeat_);
    clear_.setEnabled(any);
    showListPlay();
}

void PlayerView::showListPlay() {
    const int now = list_.empty() ? 2 : listMode_ && m_.host_.ymPlayer().playing ? 1 : 0;
    if (now == listPlayShown_) return;
    listPlayShown_ = now;
    listPlay_.setEnabled(now != 2);
    listPlay_.setOn(false);  // Stop while the list plays, never pressed
    listPlay_.setIcon(now == 1 ? &icons::kBigStop.bitmap() : &icons::kBigPlay.bitmap());
    listPlay_.setTip(now == 1 ? "Stop the playlist"
                              : "Play the playlist: the file where it stopped, else the line selected, then the next "
                                "ones (PLAYER's Play plays a tune alone)");
}

void PlayerView::setRegChannel(int channel) {
    regChannel_ = std::clamp(channel, 0, 2);
    meters_.setChosen(regChannel_);
    m_.host_.setPreference(kRegVoicePref, std::to_string(regChannel_));
    m_.refreshRegisters();
}

void PlayerView::setScopeDma(bool on) {
    scopeDma_ = on;
    meters_.setDmaChosen(on);
    m_.host_.setPreference(kScopeDmaPref, on ? "1" : "0");
}

// The main output, or the DMA sound alone: an SNDH's at the output's rate, a project's DMA tracks as the
// Mixer draws a track (its 128 points at 6 kHz, no trigger).
void PlayerView::feedScope(Scope& scope, const plugin::EngineStatus& t) {
    // The spectrum analyser: left and right on the STE, as the oscilloscope.
    if (spectrum_.visible()) {
        spectrum_.setStereo(scope.stereo());
        spectrum_.push(t.scope, t.scopeSide, t.sampleRate);
    }
    if (!scopeDma()) {
        scope.setSamples(t.scope, t.scopeSide, Scope::kMainGain, true);
        return;
    }
    const size_t n = size_t(std::clamp(t.dmaPoints, 0, plugin::kScopeSamples));
    const std::span<const float> mid(t.dmaScope.data(), n), side(t.dmaSide.data(), n);
    if (t.dmaPoints == plugin::kScopeSamples) scope.setSamples(mid, side, Scope::kMainGain, true);
    else scope.setSamples(mid, side, Scope::kTrackGain, false);
}

void PlayerView::playList() {
    const Host::YmPlayer y = m_.host_.ymPlayer();
    if (listMode_ && y.playing) {  // Stop: the title back to its start, as the Song's
        m_.host_.ymPlay(false);
        m_.host_.ymSeek(0);
        showListPlay();
        return;
    }
    if (list_.empty()) return;
    // The file of the list held: it goes on from where it stopped (at its end: from its start), as the playlist's.
    const bool holds = this->holds(y, at_);
    if (holds && y.ended) {
        const int line = lineOf(at_, subsongsOf(at_) > 1 ? atSub_ : 0);
        if (line >= 0) playLine(line);
        else playEntry(at_);
        return;
    }
    if (holds) {
        listMode_ = true;
        if (!y.playing) m_.host_.ymPlay(true);
        wasPlaying_ = true;
        showListPlay();
        return;
    }
    const int sel = box_.selected();
    if (sel >= 0 && box_.isSelected(sel)) playLine(sel);
    else if (const Title t = random_ ? nextRandom() : Title{lines_.empty() ? -1 : lines_[0].entry, 0}; t.entry >= 0)
        playEntry(t.entry, t.subsong);  // the first line shown
}

void PlayerView::setRandom(bool on) {
    random_ = on;
    played_.clear();
    roundFirst_.clear();
    drawn_ = {-1, 0};
    if (on) {
        // The file playing counts as played; none playing, one plays at once.
        if (m_.host_.ymPlayer().playing && at_ >= 0) {
            played_.push_back(titleOf(at_, atSub_));
        } else if (const Title t = nextRandom(); t.entry >= 0) {
            playEntry(t.entry, t.subsong);
            return;
        }
    }
    save();
    refreshList();
}

PlayerView::Title PlayerView::nextEntry() {
    if (!queued_.empty())
        if (const auto it = std::find(list_.begin(), list_.end(), queued_); it != list_.end())
            return {int(it - list_.begin()), 0};
    if (random_) {
        // Back through the titles played with Previous (Indus, 24/12/2026 11:10): forward again in the order
        // they were drawn, then new draws after the last.
        if (const Title t = drawnAfter(); t.entry >= 0) return t;
        return nextRandom();
    }
    if (list_.empty()) return {};
    // The next entry shown; after the last, the first with Repeat (not when the sleep timer waits for the end
    // of the playlist).
    const int n = int(list_.size());
    for (int d = 1; d <= n; ++d) {
        int e = at_ < 0 ? d - 1 : at_ + d;
        if (e >= n) {
            if (!repeat_ || sleep_ == Sleep::List) break;
            e -= n;
        }
        if (entryShown(e)) return {e, 0};
    }
    return {-1, 0};
}

std::string PlayerView::titleKey(const std::string& path, int subsong) {
    return subsong <= 1 ? path : path + '\t' + std::to_string(subsong);
}

// Every subsong kept of a file of several is a title of its own (Indus, 05/11/2026 12:59), drawn as a file is.
// Those of the round alone: the title before it, kept for Previous, is drawn again in it.
std::vector<PlayerView::Title> PlayerView::titlesLeft() const {
    auto first = roundFirst_.empty() ? played_.begin() : std::find(played_.begin(), played_.end(), roundFirst_);
    if (first == played_.end()) first = played_.begin();
    return titlesBut(std::set<std::string>(first, played_.end()));
}

std::vector<PlayerView::Title> PlayerView::titlesBut(const std::set<std::string>& done) const {
    std::vector<Title> left;
    for (int i = 0; i < int(list_.size()); ++i) {
        const int n = subsongsOf(i);
        for (int k = 1; k <= n; ++k)
            if (kept(list_[size_t(i)], k) && !done.count(titleOf(i, k)) && (n > 1 ? titleShown(i, k) : entryShown(i)))
                left.push_back({i, k});
    }
    return left;
}

PlayerView::Title PlayerView::drawnAfter() const {
    if (at_ < 0) return {-1, 0};
    auto it = std::find(played_.begin(), played_.end(), titleOf(at_, atSub_));
    if (it == played_.end()) return {-1, 0};
    for (++it; it != played_.end(); ++it) {
        const size_t tab = it->rfind('\t');
        const int k = tab == std::string::npos ? 1 : std::atoi(it->c_str() + tab + 1);
        const int e = entryOf(it->substr(0, tab), k);
        if (e >= 0 && (subsongsOf(e) > 1 ? titleShown(e, k) : entryShown(e))) return {e, k};
    }
    return {-1, 0};
}

// Repeat: every title drawn again, the one playing last; the new round starts once its first title plays
// (markPlayed), no longer as it is drawn: the next title is drawn ahead for the Next line and a gapless start,
// which started the round a title early (Indus, 26/12/2026 18:46-18:47).
PlayerView::Title PlayerView::nextRandom() { return drawnNext(); }

PlayerView::Title PlayerView::drawnNext() {
    std::vector<Title> left = titlesLeft();
    const bool round = left.empty() && repeat_ && sleep_ != Sleep::List && !list_.empty();
    if (round) {
        // A new round: every title kept again, the one playing last (alone, it plays again).
        if (at_ >= 0) left = titlesBut({titleOf(at_, atSub_)});
        if (left.empty()) left = titlesBut({});
    }
    drawnRound_ = round;
    const auto same = [](const Title& a, const Title& b) { return a.entry == b.entry && a.subsong == b.subsong; };
    if (drawn_.entry >= 0 && std::any_of(left.begin(), left.end(), [&](const Title& c) { return same(c, drawn_); }))
        return drawn_;
    if (left.empty()) return drawn_ = {-1, 0};
    std::uniform_int_distribution<size_t> pick(0, left.size() - 1);
    return drawn_ = left[pick(rng_)];
}

PlayerView::Title PlayerView::peekNext() {
    if (!queued_.empty())
        if (const auto it = std::find(list_.begin(), list_.end(), queued_); it != list_.end())
            return {int(it - list_.begin()), 0};
    if (random_) {
        if (const Title t = drawnAfter(); t.entry >= 0) return t;
        return drawnNext();
    }
    return nextEntry();
}

std::string PlayerView::titleText(int entry, int subsong) const {
    const std::string path = filePath(list_[size_t(entry)]);
    const TuneInfo* i = infoOf(path);
    const int n = subsongsOf(entry);
    const int k = subsong > 0 ? subsong : firstSubsong(entry);
    std::string number;
    if (n > 1) {
        const bool named = i && k >= 1 && size_t(k) <= i->names.size() && !i->names[size_t(k - 1)].empty();
        number = named ? " - " + i->names[size_t(k - 1)] : " #" + std::to_string(k);
    }
    const std::string title = i ? i->title : std::string(), author = i ? i->author : std::string();
    const std::string head = (title.empty() ? baseName(path) : title) + number;
    return author.empty() ? head : head + " - " + author;
}

void PlayerView::showNextLine(bool inList, int after) {
    // In every view of the Player (Indus, 25/12/2026 18:44), the place in the playlist in Mini alone (the
    // PLAYLIST legend shows it in the others).
    if (!inList || list_.empty()) {
        nextKey_.clear();
        panel_.setListPos({});
        return panel_.setNextLine({});
    }
    // Made again only when what it depends on changes (review of 25/12/2026, O1: every title left, at each tick).
    const auto key = [&] {
        return std::to_string(at_) + ',' + std::to_string(atSub_) + ',' + std::to_string(after) + ',' +
               std::to_string(int(random_)) + std::to_string(int(repeat_)) + std::to_string(int(sleep_)) +
               std::to_string(int(sleepLast())) + ',' +  // the last of N titles (review of 26/12/2026)
               std::to_string(played_.size()) + ',' + std::to_string(drawn_.entry) + ',' + std::to_string(drawn_.subsong) +
               ',' + std::to_string(listGen_) + ',' + std::to_string(info_.size()) + ',' + queued_ +
               (panel_.mini() ? "m" : "");
    };
    if (key() == nextKey_) return;
    // The place of the title in the playlist (Indus, 25/12/2026 16:05-16:13), as the PLAYLIST legend counts.
    const std::string counter = counterText();
    panel_.setListPos(!panel_.mini() || counter.empty() || counter[0] == '-' ? std::string() : "(" + counter + ")");
    // The sleep timer at the end of this title (review of 25/12/2026): nothing plays after it.
    if (sleepLast()) {
        nextKey_ = key();
        return panel_.setNextLine(gemui::uiString("Next: end of playlist"));
    }
    const Title t = after > 0 && queued_.empty() ? Title{at_, after} : peekNext();
    nextKey_ = key();  // drawn_ as peekNext left it
    if (t.entry < 0 || t.entry >= int(list_.size()))
        return panel_.setNextLine(gemui::uiString("Next: end of playlist"));
    panel_.setNextLine(gemui::uiString("Next:") + " " + titleText(t.entry, t.subsong));
}

std::pair<uint64_t, uint32_t> PlayerView::passShape() const {
    const bool whole = panel_.exportSettings().fromStart || lastLoopFrame_ == 0 || lastLoopFrame_ >= lastFrames_;
    return {std::max<uint64_t>(1, whole ? lastFrames_ : lastFrames_ - lastLoopFrame_), whole ? 0u : lastLoopFrame_};
}

void PlayerView::goToPass(int pass) {
    if (lastFrames_ == 0 || pass < 1) return;
    const auto [again, from] = passShape();  // (where a pass after the first begins in the tune)
    uint32_t frame = std::min(lastPos_, lastFrames_ - 1);
    if (pass == 1) {
        passBase_ = passFloor_ = 0;
    } else {
        frame = std::max(frame, from);  // the intro is played by the first pass only
        passFloor_ = lastFrames_ + uint64_t(pass - 2) * again;
        passBase_ = passFloor_ - from;
    }
    seekTo_ = frame;
    m_.host_.ymSeek(frame);
}

void PlayerView::markPlayed(int index, int subsong) {
    if (!random_ || index < 0 || index >= int(list_.size())) return;
    const std::string k = titleOf(index, subsong > 0 ? subsong : firstSubsong(index));
    const auto first = roundFirst_.empty() ? played_.begin() : std::find(played_.begin(), played_.end(), roundFirst_);
    const auto was = std::find(played_.begin(), played_.end(), k);
    if (was == played_.end()) return played_.push_back(k);
    if (first != played_.end() && was < first) {  // the title before the round, drawn in it: of this round now
        played_.erase(was);
        return played_.push_back(k);
    }
    // The title drawn for a new round (Repeat) played: the round starts with it, after the title before it (Previous
    // goes back to it); any other title played again is one gone back to (Previous).
    if (!drawnRound_ || drawn_.entry != index || titleOf(drawn_.entry, drawn_.subsong) != k || !titlesLeft().empty()) return;
    drawnRound_ = false;
    const std::string before = played_.empty() || played_.back() == k ? std::string() : played_.back();
    played_.clear();
    if (!before.empty()) played_.push_back(before);
    played_.push_back(k);
    roundFirst_ = k;
}

bool PlayerView::playable(std::string_view path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) return false;
    std::string ext(path.substr(dot));
    for (char& c : ext) c = char(std::tolower(uint8_t(c)));
    return std::find(kPlayable.begin(), kPlayable.end(), ext) != kPlayable.end();
}

void PlayerView::addFiles(const std::vector<std::string>& paths, bool play, const Removed* removed,
                          const Loops* loops) {
    int first = -1;
    ListState before = state();
    for (const std::string& p : paths) {
        if (!playable(filePath(p))) continue;
        const auto it = std::find(list_.begin(), list_.end(), p);
        const int index = it != list_.end() ? int(it - list_.begin()) : int(list_.size());
        if (it == list_.end()) {
            list_.push_back(p);
            removed_.erase(p);  // a file that joins the list: every subsong, or those the playlist file kept
            if (removed)
                if (const auto r = removed->find(p); r != removed->end() && !r->second.empty()) removed_[p] = r->second;
        }
        if (first < 0) first = index;
    }
    if (loops)  // a playlist file's Loops, over those the files had
        for (const auto& [k, n] : *loops) loops_[k] = n;
    // Added at the end of a sorted list: no sort ticked (review of 23/12/2026, N1); None stays true.
    if (lastSort_ >= 0 && list_.size() != before.list.size()) lastSort_ = -2;
    if (list_ != before.list || loops_ != before.loops) remember(std::move(before));
    save();
    refreshList();
    // The first one plays, unless a tune plays (adding does not cut it).
    if (play && first >= 0 && !m_.host_.ymPlayer().playing) playEntry(first);
}

bool PlayerView::folderFiles(const std::string& folder, std::vector<std::string>& out) const {
    const size_t start = out.size();
    std::vector<std::string> todo{folder};  // the next folder at its end: depth first, in the order of the names
    size_t folders = 0;
    while (!todo.empty()) {
        if (folders++ == kFolderMaxFolders) return false;
        const std::string f = std::move(todo.back());
        todo.pop_back();
        for (const std::string& file : m_.host_.filesInFolder(f)) {
            if (!playable(file)) continue;
            // A.bin of a folder: kept only if it is a Replay BIN, the extension of many other files (review, E2).
            std::string e = file.size() >= 4 ? file.substr(file.size() - 4) : std::string();
            for (char& c : e) c = char(std::tolower(uint8_t(c)));
            if (e == ".bin") {
                const std::optional<std::string> d = m_.host_.readFile(file, kReplayBinMaxBytes);
                if (!d || plugin::replayBinModule({reinterpret_cast<const uint8_t*>(d->data()), d->size()}).empty())
                    continue;
            }
            if (out.size() - start == kFolderMaxFiles) return false;
            out.push_back(file);
        }
        const std::vector<std::string> sub = m_.host_.foldersInFolder(f);
        todo.insert(todo.end(), sub.rbegin(), sub.rend());
    }
    return true;
}

std::vector<std::string> PlayerView::expand(const std::vector<std::string>& paths, Removed* removed, bool* capped,
                                            Loops* loops) const {
    std::vector<std::string> out;
    for (const std::string& p : paths) {
        if (playable(p)) {
            out.push_back(p);
        } else if (isPlaylist(p)) {  // its entries
            if (const std::optional<std::string> text = m_.host_.readFile(p, kM3uMaxBytes))
                for (const std::string& f : readM3u(*text, folderOf(p), removed, loops))
                    if (playable(f)) out.push_back(f);
        } else if (!folderFiles(p, out) && capped) {
            *capped = true;
        }
    }
    return out;
}

void PlayerView::addFolder(const std::string& folder, bool play) {
    bool capped = false;
    addFiles(expand({folder}, nullptr, &capped), play);
    if (capped) m_.showMessage(kFolderCapped, gemui::AlertIcon::Note);
}

std::vector<gemui::MenuItem> PlayerView::addMenu() {
    std::vector<gemui::MenuItem> items(2);
    items[0].label = "Files...";
    items[0].pick = [this] {
        Host::FileDialog d;
        d.title = "Add files to the playlist";
        d.patterns = PlayerHost::kPlayPatterns;
        d.path = m_.host_.session().playFile;
        m_.host_.choosePaths(d, false, [this](const std::vector<std::string>& paths) { addFiles(paths, true); });
    };
    items[1].label = "Folder...";
    items[1].pick = [this] {
        Host::FileDialog d;
        d.title = "Add the files of a folder";
        d.path = m_.host_.session().playFile;
        m_.host_.choosePaths(d, true, [this](const std::vector<std::string>& paths) {
            if (!paths.empty()) addFolder(paths.front(), true);
        });
    };
    return items;
}

std::vector<gemui::MenuItem> PlayerView::listMenu() {
    std::vector<gemui::MenuItem> items(4);
    items[0].label = "Load...";
    items[0].pick = [this] { choosePlaylist(false); };
    items[1].label = "Add...";
    items[1].pick = [this] { choosePlaylist(true); };
    // Save to the playlist file the list came from or went to, Save as... to another (Indus, 05/11/2026 02:14).
    items[2].label = "Save";
    items[2].pick = [this] { saveList(false); };
    items[3].label = "Save as...";
    items[3].pick = [this] { saveList(true); };
    for (size_t k : {size_t(2), size_t(3)}) {
        items[k].disabled = list_.empty();
        items[k].why = "The playlist is empty";
    }
    // Recent files and History.
    items.push_back(gemui::MenuItem::separatorItem());
    gemui::MenuItem recent;
    recent.label = "Recent files";
    recent.sub = recentMenu();
    items.push_back(std::move(recent));
    gemui::MenuItem history;
    history.label = "History";
    history.sub = historyMenu();
    items.push_back(std::move(history));
    return items;
}

gemui::MenuItem PlayerView::playlistMenu() {
    gemui::MenuItem m;
    m.label = "Playlist";
    gemui::MenuItem add;
    add.label = "Add";
    add.sub = addMenu();
    gemui::MenuItem list;
    list.label = "Playlist...";
    list.pick = [this] { choosePlaylist(true); };
    add.sub.push_back(std::move(list));
    std::vector<gemui::MenuItem> rest = listMenu();
    // Mini (Indus, 25/12/2026 10:40): the list unseen, nothing added nor saved; Load..., Recent files, History.
    if (panel_.mini()) {  // by their names (review of 25/12/2026, S1)
        for (gemui::MenuItem& it : rest)
            if (it.separator || it.label == "Load..." || it.label == "Recent files" || it.label == "History")
                m.sub.push_back(std::move(it));
        return m;
    }
    m.sub.push_back(std::move(add));
    m.sub.push_back(std::move(rest[0]));  // Load...
    m.sub.push_back(std::move(rest[2]));  // Save
    m.sub.push_back(std::move(rest[3]));  // Save as...
    m.sub.push_back(std::move(rest[4]));  // ---
    m.sub.push_back(std::move(rest[5]));  // Recent files
    m.sub.push_back(std::move(rest[6]));  // History
    return m;
}

bool PlayerView::listChanged() const {
    return !list_.empty() && m3uText() != m_.host_.preference(kListSavedPref, "");
}

// Load... in the place of a list changed since it was loaded or saved, or never saved: asked first (Indus, 11/11/2026
// 04:22); then `load`.
static void askReplaceList(PlayerHost& m, bool changed, std::function<void()> load) {
    if (!changed) return load();
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"The playlist was changed and not saved."}, {"Replace it with another one?"}};
    spec.confirmButtons("Replace");  // a destructive action: Cancel first, default
    gemui::Alert::open(m.playerDesk(), std::move(spec), [load = std::move(load)](int b, const std::string&) {
        if (b == gemui::Alert::kConfirmOk) load();
    });
}

void PlayerView::choosePlaylist(bool add) {
    if (add) return pickPlaylist(true);
    askReplaceList(m_, listChanged(), [this] { pickPlaylist(false); });
}

void PlayerView::loadPlaylist(const std::string& path) {
    askReplaceList(m_, listChanged(), [this, path] {
        if (!openPlaylist(path, false)) m_.showMessage("The playlist could not be read.");
    });
}

void PlayerView::pickPlaylist(bool add) {
    Host::FileDialog d;
    d.title = add ? "Add a playlist" : "Load a playlist";
    d.patterns = "*.m3u;*.m3u8";
    d.path = m_.host_.preference("playerM3u", "");
    m_.host_.chooseFileToOpen(d, [this, add](const std::string& path) {
        if (!openPlaylist(path, add)) m_.showMessage("The playlist could not be read.");
    });
}

void PlayerView::saveList(bool as) {
    if (list_.empty()) return;
    const std::string file = listFile();
    if (!as && !file.empty()) {
        if (!savePlaylist(file)) m_.showMessage("The playlist could not be saved.");
        return;
    }
    Host::FileDialog d;
    d.title = "Save the playlist";
    d.patterns = "*.m3u;*.m3u8";
    d.path = file.empty() ? m_.host_.preference("playerM3u", "") : file;
    d.name = file.empty() ? std::string("Playlist.m3u") : baseName(file);
    m_.host_.chooseFileToSave(d, [this](const std::string& path) {
        if (!savePlaylist(path)) m_.showMessage("The playlist could not be saved.");
    });
}

std::string PlayerView::listFile() const { return m_.host_.preference(kListFilePref, ""); }

bool PlayerView::isPlaylist(std::string_view path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) return false;
    std::string ext(path.substr(dot));
    for (char& c : ext) c = char(std::tolower(uint8_t(c)));
    return ext == ".m3u" || ext == ".m3u8";
}

bool PlayerView::onlyPlaylists(const std::vector<std::string>& paths) {
    return !paths.empty() && std::all_of(paths.begin(), paths.end(), [](const std::string& p) { return isPlaylist(p); });
}

std::vector<std::string> PlayerView::readM3u(std::string_view text, const std::string& folder, Removed* removed,
                                             Loops* loops) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);  // UTF-8 byte order mark
    std::vector<std::string> out;
    std::set<int> pending;  // the subsongs removed of the next file
    std::string only;       // the subsongs of the next entry, when it has some of them
    std::map<int, int> loopsNext;  // the Loops of the next file, subsong = passes
    while (!text.empty()) {
        const size_t end = text.find_first_of("\r\n");
        std::string line(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos) continue;
        if (line[start] == '#') {
            if (line.compare(start, std::strlen(kM3uLoops), kM3uLoops) == 0) {
                loopsNext.clear();
                for (size_t from = start + std::strlen(kM3uLoops); from < line.size();) {
                    const size_t comma = line.find(',', from);
                    const std::string kv = line.substr(from, comma == std::string::npos ? comma : comma - from);
                    if (const size_t eq = kv.find('='); eq != std::string::npos) {
                        const int k = std::atoi(kv.substr(0, eq).c_str()), n = std::atoi(kv.substr(eq + 1).c_str());
                        if (k >= 0 && k <= 256 && n >= 0 && n <= 8) loopsNext[k] = n;
                    }
                    if (comma == std::string::npos) break;
                    from = comma + 1;
                }
            } else if (line.compare(start, std::strlen(kM3uSubsong), kM3uSubsong) == 0) {
                only = entryText("", entrySubsongs("\t" + line.substr(start + std::strlen(kM3uSubsong))));
            } else if (line.compare(start, std::strlen(kM3uRemoved), kM3uRemoved) == 0) {
                pending.clear();
                for (size_t from = start + std::strlen(kM3uRemoved); from < line.size();) {
                    const size_t comma = line.find(',', from);
                    const int k = std::atoi(line.substr(from, comma == std::string::npos ? comma : comma - from).c_str());
                    if (k >= 1 && k <= 256) pending.insert(k);
                    if (comma == std::string::npos) break;
                    from = comma + 1;
                }
            }
            continue;
        }
        line.erase(0, start);
        // file:// address: its path, %xx decoded.
        if (line.compare(0, 7, "file://") == 0) {
            std::string p;
            for (size_t i = 7; i < line.size(); ++i) {
                if (line[i] == '%' && i + 2 < line.size() && std::isxdigit(uint8_t(line[i + 1])) &&
                    std::isxdigit(uint8_t(line[i + 2]))) {
                    p += char(std::stoi(line.substr(i + 1, 2), nullptr, 16));
                    i += 2;
                } else {
                    p += line[i];
                }
            }
            // file:///C:/... on Windows: no slash before the drive.
            if (p.size() > 2 && p[0] == '/' && std::isalpha(uint8_t(p[1])) && p[2] == ':') p.erase(0, 1);
            line = p;
        }
        const bool absolute = line[0] == '/' || line[0] == '\\' ||
                              (line.size() > 1 && std::isalpha(uint8_t(line[0])) && line[1] == ':');
        if (!absolute && !folder.empty()) {
            const char sep = folder.find('\\') != std::string::npos && folder.find('/') == std::string::npos ? '\\' : '/';
            line = folder + sep + line;
        }
        if (loops)
            for (const auto& [k, n] : loopsNext) (*loops)[k == 0 ? line : line + '\t' + std::to_string(k)] = n;
        loopsNext.clear();
        line += only;
        if (removed && !pending.empty()) (*removed)[line] = pending;
        pending.clear();
        only.clear();
        out.push_back(line);
    }
    return out;
}

std::string PlayerView::m3uText() const { return m3uOf(list_, removed_, loops_); }

// Also the command line's --playlist-out: the same file as the Player's Save playlist.
std::string PlayerView::m3uOf(const std::vector<std::string>& list, const Removed& removed, const Loops& loops) {
    std::string text = "#EXTM3U\n";
    std::set<std::string> looped;  // a file listed several times: its Loops line once (review of 23/12/2026, B4)
    for (const std::string& p : list) {
        const auto gone = removed.find(p);
        if (gone != removed.end() && !gone->second.empty()) {  // its removed subsongs kept in the file
            const std::set<int>* r = &gone->second;
            text += kM3uRemoved;
            for (auto it = r->begin(); it != r->end(); ++it) text += (it == r->begin() ? "" : ",") + std::to_string(*it);
            text += "\n";
        }
        // Its Loops: subsong=passes, 0 for a file of one title.
        {
            const std::string path = filePath(p);
            std::string l;
            if (const auto it = loops.find(path); it != loops.end()) l = "0=" + std::to_string(it->second);
            for (auto it = loops.lower_bound(path + '\t'); it != loops.end() && it->first.compare(0, path.size() + 1,
                                                                                              path + '\t') == 0;
                 ++it)
                l += (l.empty() ? "" : ",") + it->first.substr(path.size() + 1) + "=" + std::to_string(it->second);
            if (!l.empty() && looped.insert(path).second) text += kM3uLoops + l + "\n";
        }
        // An entry of some subsongs: their line, then the file (other players play it whole).
        if (const std::vector<int> l = entrySubsongs(p); !l.empty())
            text += kM3uSubsong + entryText("", l).substr(1) + "\n";
        text += filePath(p) + "\n";
    }
    return text;
}

bool PlayerView::openPlaylist(const std::string& path, bool add) {
    const std::optional<std::string> text = m_.host_.readFile(path, kM3uMaxBytes);
    if (!text) return false;
    m_.host_.setPreference("playerM3u", path);
    std::vector<std::string> files;
    Removed removed;  // the subsongs the playlist file removes
    Loops loops;      // its Loops
    for (const std::string& f : readM3u(*text, folderOf(path), &removed, &loops))
        if (playable(filePath(f)) && std::find(files.begin(), files.end(), f) == files.end()) files.push_back(f);
    // A playlist read never starts the player (Indus, 11/11/2026 04:17): Play, a double click or a drop of tunes
    // does.
    if (add) {
        addFiles(files, false, &removed, &loops);
        return true;
    }
    m_.host_.setPreference(kListFilePref, path);  // Save writes it again
    // In the place of the list: the tune playing goes on (its entry kept if the playlist holds it), Random starts
    // again; nothing starts when no tune plays.
    played_.clear();
    roundFirst_.clear();
    queued_.clear();
    replaceList(std::move(files), {}, &removed, &loops);  // a new list: the subsongs it removes alone
    m_.host_.setPreference(kListSavedPref, m3uText());  // as the file holds it
    return true;
}

bool PlayerView::savePlaylist(const std::string& path) {
    const std::string text = m3uText();
    if (!m_.host_.writeFile(path, text)) return false;
    m_.host_.setPreference(kListSavedPref, text);  // what Load compares the list with
    m_.host_.setPreference("playerM3u", path);
    m_.host_.setPreference(kListFilePref, path);
    return true;
}

void PlayerView::playEntry(int index, int subsong) {
    if (index < 0 || index >= int(list_.size())) return;
    gap_ = {};  // the load drops what was queued
    // The end of the fade out of the title before no longer ends this one (Indus, 24/12/2026 18:37, a title
    // started during that fade, by a click, was cut a few seconds later).
    fadedOut_ = false;
    fadeOutEnds_ = -1;
    at_ = index;
    if (list_[size_t(index)] == queued_) queued_.clear();
    listMode_ = true;  // the playlist goes on after it
    wasPlaying_ = false;
    atSub_ = subsong > 0 ? subsong : firstSubsong(index);
    // Another subsong of the same file is a new title too (Indus, 24/12/2026 11:29): its end not taken from
    // the last one's position, or its fade out came at once and Fade out/in left it silent.
    sawStart_ = false;
    markPlayed(index, atSub_);
    save();
    refreshList();
    m_.playPath(filePath(list_[size_t(index)]), true);  // and it plays
    // A file of several subsongs from its first, the first one kept, the others after it; or from the
    // subsong asked (a subsong's line, a title drawn by Random).
    const Host::YmPlayer y = m_.host_.ymPlayer();
    if (y.subsongs > 1 && holds(y, index)) {
        // The first subsong the search shows.
        const int shown = filtered() ? shownSubsong(index, 0, y.subsongs) : -1;
        const int first = shown > 0 ? shown : nextSubsong(index, 0, y.subsongs);
        atSub_ = subsong > 0 && subsong <= y.subsongs ? subsong : first > 0 ? first : 1;
        if (y.subsong != atSub_) m_.host_.ymSubsong(atSub_);
    }
    refreshList();
}

void PlayerView::playLine(int line) {
    if (line < 0 || line >= int(lines_.size())) return;
    const Line l = lines_[size_t(line)];
    playEntry(l.entry, l.subsong);
}

void PlayerView::pickLine(int line) {
    if (line < 0 || line >= int(lines_.size())) return;
    const Line l = lines_[size_t(line)];
    if (l.subsong != 0 || subsongsOf(l.entry) <= 1) playLine(line);
    else fold(line);
}

void PlayerView::fold(int line) {
    if (line < 0 || line >= int(lines_.size())) return;
    const Line l = lines_[size_t(line)];
    if (l.subsong != 0 || subsongsOf(l.entry) <= 1) return;
    const std::string& path = list_[size_t(l.entry)];
    if (!folded_.erase(path)) folded_.insert(path);
    save();
    refreshList();
    box_.setSelected(lineOf(l.entry, 0));
}

// Normalize. The title played: its measure kept (or asked for, once per load), its gain sent.
void PlayerView::updateNormalize(const Host::YmPlayer& y) {
    const int mode = panel_.normalize();
    const std::string& path = m_.host_.session().playFile;
    const std::string key = y.loaded && !path.empty() ? titleKey(path, y.project ? 1 : y.subsong) : std::string();
    if (!key.empty() && y.loudness == 2) {
        const TitleLoudness l{y.lufs, y.peak};
        auto it = loud_.find(key);
        if (it == loud_.end() || it->second.lufs != l.lufs || it->second.peak != l.peak) {
            loud_[key] = l;
            if (hasFile(path)) saveLoudness();
        }
    }
    const auto it = key.empty() ? loud_.end() : loud_.find(key);
    if (mode != 0 && !key.empty() && it == loud_.end() && y.loudness == 0 &&
        (y.loads != loudAsked_ || y.subsong != loudAskedSub_)) {
        loudAsked_ = y.loads;
        loudAskedSub_ = y.subsong;
        m_.host_.ymMeasureLoudness();
    }
    // Worked out again only when the title, its measure, the mode or the target change (review, O4).
    const int target = std::clamp(std::atoi(m_.host_.preference("playerLoudness", "-16").c_str()), -23, -11);
    const int peakTarget = std::clamp(std::atoi(m_.host_.preference("playerPeakTarget", "-1").c_str()), -6, 6);
    const TitleLoudness seen = it != loud_.end() ? it->second : TitleLoudness{};
    auto sig = std::make_tuple(key, mode, target * 16 + peakTarget, y.loudness, seen.lufs, seen.peak);
    if (normSig_ && *normSig_ == sig) return;
    normSig_ = std::move(sig);
    double db = 0;
    std::string tip;
    if (it != loud_.end()) {
        const plugin::Loudness l{it->second.lufs, it->second.peak};
        db = mode == 1 ? plugin::peakGain(l, peakTarget) : mode == 2 ? plugin::loudnessGain(l, target) : 0;
        char b[160];
        if (l.silent()) {
            std::snprintf(b, sizeof b, "This title: silent, played as it is");
        } else {
            const double peakDb = 20.0 * std::log10(double(l.peak));
            const bool capped = mode == 2 && db < target - double(l.lufs) - 0.05;
            std::snprintf(b, sizeof b, "This title: level %s dB (LUFS), peak %s dB, gain %s dB%s",
                          gemui::formatDecimal("%.1f", double(l.lufs)).c_str(),
                          gemui::formatDecimal("%.1f", peakDb).c_str(), gemui::formatDecimal("%+.1f", db).c_str(),
                          capped ? " (held by its peak or by +12 dB)" : "");
        }
        tip = b;
    } else if (!key.empty() && mode != 0) {
        tip = y.loudness == 1 ? "This title: measuring..." : "This title: not measured yet";
    }
    if (tip != normTip_) {
        normTip_ = tip;
        panel_.setNormalizeTip(tip);
    }
    const auto g = float(std::pow(10.0, db / 20.0));
    if (g != normGain_) {
        normGain_ = g;
        m_.host_.ymNormalize(g);
    }
}

void PlayerView::saveLoudness() {
    std::string all;
    for (const auto& [key, l] : loud_) {
        const size_t tab = key.find('\t');
        if (!hasFile(tab == std::string::npos ? key : key.substr(0, tab))) continue;  // the playlist's files only
        all += (all.empty() ? "" : "\n") + key + "\t" + gemui::formatDecimal("%.2f", double(l.lufs)) + "\t" +
               gemui::formatDecimal("%.6f", double(l.peak));
    }
    m_.host_.setPreference(kLoudnessCachePref, all);
}

// the playlist playing with a fade: Previous, Next and Begin fade as the end of a title does.
bool PlayerView::fades() const {
    return fadeSeconds() > 0 && listMode_ && at_ >= 0 && m_.host_.ymPlayer().playing;
}

void PlayerView::withFade(std::function<void()> jump) {
    const double t = now();
    rewinding_ = false;
    // Pressed again during the fade: at once, the one heard cut (a fade out going on, full again by the load).
    if (fadeEnds_ >= 0 && t < fadeEnds_) {
        fadeEnds_ = -1;
        pending_ = nullptr;
        fadedOut_ = false;
        jump();
        return;
    }
    fadeEnds_ = -1;
    pending_ = nullptr;
    if (!fades()) {
        jump();
        return;
    }
    fadeEnds_ = t + double(xfade_);
    if (fadeMode_ != FadeMode::Crossfade) {
        // The one heard fades out; at the end of the fade (tick), the jump, the next one fading in (Fade out/in) or at
        // full volume (Fade out).
        m_.host_.ymFadeOut(double(xfade_));
        pending_ = std::move(jump);
        return;
    }
    m_.host_.ymCrossfade(double(xfade_));  // the next load over the one heard
    jump();
}

void PlayerView::runPending() {
    auto jump = std::exchange(pending_, nullptr);
    fadedOut_ = false;
    if (!jump) return;
    if (fadeMode_ == FadeMode::OutIn) m_.host_.ymFadeIn(double(xfade_));
    jump();
}

bool PlayerView::fadedRewind() {
    if (!fades() && !(fadeEnds_ >= 0 && now() < fadeEnds_)) return false;
    // Cross-fade: asked for, the panel's rewind takes it; pressed again during the fade: the panel rewinds at once.
    withFade([] {});
    rewinding_ = fadeEnds_ >= 0;  // a fade begun by it: a double click on Rewind fades to the previous file instead
    if (!pending_) return false;
    pending_ = [this] { m_.host_.ymRewind(); };  // Fade out/in: at the end of the fade, the title from silence
    return true;
}

void PlayerView::step(int d) {
    if (list_.empty()) return;
    if (d > 0) {
        const Title t = nextEntry();
        if (t.entry < 0) return;
        withFade([this, t] { playEntry(t.entry, t.subsong); });
        return;
    }
    if (random_) {
        if (at_ >= 0) {
            const auto it = std::find(played_.begin(), played_.end(), titleOf(at_, atSub_));
            if (it != played_.end() && it != played_.begin()) {
                const std::string& key = *(it - 1);
                const size_t tab = key.rfind('\t');
                const int k = tab == std::string::npos ? 1 : std::atoi(key.c_str() + tab + 1);
                // The entry of the file holding that subsong.
                if (const int back = entryOf(key.substr(0, tab), k); back >= 0)
                    withFade([this, back, k] { playEntry(back, k); });
            }
        }
        return;
    }
    int i = at_ < 0 ? 0 : std::clamp(at_ + d, 0, int(list_.size()) - 1);
    while (i > 0 && i != at_ && !entryShown(i)) --i;  // the previous entry shown
    if (i != at_ && entryShown(i)) withFade([this, i] { playEntry(i); });
}

void PlayerView::askClear() {
    if (list_.empty()) return;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Empty the playlist?"}};
    spec.confirmButtons("Clear");  // a destructive action: Cancel first, default
    gemui::Alert::open(m_.playerDesk(), std::move(spec), [this](int b, const std::string&) {
        if (b == gemui::Alert::kConfirmOk) clear();
    });
}

// The rows of a title's Information: the English labels, each value translated where it is ours, the tags and
// names as they are; a row the file says nothing of left out.
std::vector<std::pair<std::string, std::string>> PlayerView::infoRows(int entry, int subsong) const {
    std::vector<std::pair<std::string, std::string>> rows;
    if (entry < 0 || entry >= int(list_.size())) return rows;
    const std::string path = filePath(list_[size_t(entry)]);
    const TuneInfo* info = infoOf(list_[size_t(entry)]);
    const std::string name = path.substr(path.find_last_of("/\\") == std::string::npos ? 0 : path.find_last_of("/\\") + 1);
    const std::optional<std::string> bytes = m_.host_.readFile(path, kProbeMaxBytes);
    const TuneSheet sheet = bytes ? readTuneSheet(*bytes, name) : TuneSheet{};
    const auto ui = [](const std::string& english) { return gemui::uiString(english); };
    const auto add = [&rows](const char* label, std::string value) {
        if (!value.empty()) rows.emplace_back(label, std::move(value));
    };
    add("Title:", info && !info->title.empty() ? info->title : name);
    if (info) add("Author:", info->author);
    add("Year:", sheet.year);
    add("Ripper:", sheet.ripper);
    add("Converter:", sheet.converter);
    std::string format;
    for (const std::string& part : sheet.format) format += (format.empty() ? "" : ", ") + ui(part);
    add("Format:", format);
    if (!sheet.replay.empty()) add("Replay:", ui(sheet.replay));
    if (!sheet.machine.empty()) add("Machine:", ui(sheet.machine));
    const int subsongs = info ? std::max(1, info->subsongs) : 1;
    const bool minutes = lengthInMinutes(m_.host_);
    const auto length = [minutes](double seconds) {
        const std::string t = lengthText(seconds, minutes);
        return t.empty() || minutes ? t : t + " s";
    };
    if (subsongs > 1 && subsong <= 0) {  // a file's line: its subsongs
        add("Subsongs:", std::to_string(subsongs) + " (" + ui("default: " + std::to_string(info->defaultSubsong)) + ")");
    } else {
        const int k = subsongs > 1 ? subsong : 1;
        if (subsongs > 1) {
            std::string s = std::to_string(k) + "/" + std::to_string(subsongs);
            if (size_t(k - 1) < info->names.size() && !info->names[size_t(k - 1)].empty())
                s += ": " + info->names[size_t(k - 1)];
            add("Subsong:", s);
        }
        const double seconds = info && size_t(k - 1) < info->seconds.size() ? info->seconds[size_t(k - 1)] : 0;
        if (seconds > 0) {
            std::string s = length(seconds);
            const bool tagged = size_t(k - 1) < sheet.tagged.size() && sheet.tagged[size_t(k - 1)];
            if (!tagged) s += " (" + ui("measured") + ")";
            const double again = info && size_t(k - 1) < info->again.size() ? info->again[size_t(k - 1)] : 0;
            if (again > 0 && again < seconds) s += ", " + ui("loop from " + length(seconds - again));
            add("Length:", s);
        } else {
            add("Length:", ui("unknown"));
        }
        // Loops: the title's own, else Per title's; with Loop off, one pass.
        const int key = subsongs > 1 ? k : 0;
        const auto own = loops_.find(favKey(entry, key));
        const int passes = own != loops_.end() ? own->second : panel_.perTitle();
        std::string s = passes == 0 ? "x\u221e" : "x" + std::to_string(passes);
        if (own == loops_.end()) s += " (" + ui("Per title") + ")";
        if (!panel_.looping()) s = ui("1 pass (Loop off)");
        add("Loops:", s);
    }
    add("File:", path);
    return rows;
}

void PlayerView::showInfo(int entry, int subsong) {
    const std::vector<std::pair<std::string, std::string>> rows = infoRows(entry, subsong);
    if (rows.empty()) return;
    gemui::Alert::Spec spec;
    spec.lines = {{"Information"}};
    for (const auto& [label, value] : rows) spec.pairs.push_back({label, value});
    // Copy text (an action: the box stays open), then OK at the bottom right, as on the mock-up.
    spec.buttons = {"Copy text", "OK"};
    spec.actionButton = 0;
    spec.cornerButton = 1;
    spec.defaultButton = spec.escapeButton = 1;
    spec.maxWidth = 760;
    std::string text;
    for (const auto& [label, value] : rows) text += gemui::uiString(label) + " " + value + "\n";
    spec.action = [this, text](const std::string&) {
        m_.host_.copyText(text);
        return false;
    };
    gemui::Alert::open(m_.playerDesk(), std::move(spec));
}

void PlayerView::clear() {
    if (!list_.empty()) remember(state());
    m_.host_.setPreference(kListFilePref, "");  // a new list: Save asks for its file
    list_.clear();
    played_.clear();
    roundFirst_.clear();
    queued_.clear();
    at_ = -1;
    save();
    refreshList();
}

// A tune with a subsong whose length is not known yet, and not known to have no loop.
bool PlayerView::unknownLength(const TuneInfo& i) {
    for (int k = 0; k < std::max(i.subsongs, 1); ++k) {
        const double s = size_t(k) < i.seconds.size() ? i.seconds[size_t(k)] : 0;
        const double a = size_t(k) < i.again.size() ? i.again[size_t(k)] : 0;
        if (!(s > 0) && !(a < 0)) return true;
    }
    return false;
}

void PlayerView::probe() {
    bool changed = false;
    int reads = 0;
    for (const std::string& entry : list_) {
        const std::string p = filePath(entry);  // a subsong's entry: its file
        if (reads >= kProbesPerTick) break;
        if (recheck_.erase(p) && info_.count(p) && p != measured_) {
            ++reads;
            const std::optional<std::string> bytes = m_.host_.readFile(p, kProbeMaxBytes);
            std::optional<TuneInfo> i = bytes ? readTuneInfo(*bytes, baseName(p)) : std::nullopt;
            if (i && std::any_of(i->seconds.begin(), i->seconds.end(), [](double s) { return s > 0; })) {
                info_[p] = std::move(*i);
                changed = true;
            }
            continue;
        }
        if (info_.count(p) || noInfo_.count(p) || p == measured_ ||
            std::find(toMeasure_.begin(), toMeasure_.end(), p) != toMeasure_.end())
            continue;
        ++reads;
        const std::optional<std::string> bytes = m_.host_.readFile(p, kProbeMaxBytes);
        if (!bytes) {
            noInfo_.insert(p);
        } else if (std::optional<TuneInfo> i = readTuneInfo(*bytes, baseName(p))) {
            if (unknownLength(*i)) toMeasureSndh_.push_back(p);
            info_[p] = std::move(*i);
            changed = true;
        } else if (measurable(*bytes)) {
            toMeasure_.push_back(p);
        } else {
            noInfo_.insert(p);
        }
    }
    // The next project or module measured, on the thread (one at a time), over copies of the project.
    while (!measure_.running() && !toMeasure_.empty()) {
        const std::string p = toMeasure_.front();
        toMeasure_.erase(toMeasure_.begin());
        if (!hasFile(p)) continue;
        const std::optional<std::string> bytes = m_.host_.readFile(p, kProbeMaxBytes);
        if (!bytes) {
            noInfo_.insert(p);
            continue;
        }
        plugin::ParamValues v{};
        for (int k = 0; k < plugin::kParamCount; ++k) v[size_t(k)] = m_.host_.param(k);
        InfoJob job = infoJob(*bytes, v, m_.host_.extras());
        if (!job) {
            noInfo_.insert(p);
            continue;
        }
        auto out = std::make_shared<TuneInfo>();
        measured_ = p;
        measure_.start([job = std::move(job), out](const std::atomic<bool>& cancel) { *out = job(cancel); },
                       [this, p, out] {
                           measured_.clear();
                           // The length the player learnt meanwhile stays.
                           const TuneInfo* known = infoOf(p);
                           if (known && !known->seconds.empty() && known->seconds[0] > 0)
                               out->seconds = known->seconds;
                           info_[p] = std::move(*out);
                           infoDirty_ = true;
                           refreshList();
                       });
    }
    // Then an SNDH's subsongs of unknown length, the same thread, one file at a time.
    while (!measure_.running() && toMeasure_.empty() && !toMeasureSndh_.empty()) {
        const std::string p = toMeasureSndh_.front();
        toMeasureSndh_.erase(toMeasureSndh_.begin());
        const auto known = info_.find(p);
        if (!hasFile(p) || known == info_.end() || !unknownLength(known->second)) continue;
        const std::optional<std::string> bytes = m_.host_.readFile(p, kProbeMaxBytes);
        if (!bytes) continue;
        const auto* data = reinterpret_cast<const uint8_t*>(bytes->data());
        std::shared_ptr<const plugin::YmTune> tune = plugin::loadYmTune({data, bytes->size()}, baseName(p)).tune;
        if (!tune || !tune->sndh) continue;
        const TuneInfo before = known->second;
        auto out = std::make_shared<TuneInfo>(before);
        measured_ = p;
        measure_.start(
            [tune, out](const std::atomic<bool>& cancel) {
                const int n = tune->subsongs();
                out->seconds.resize(size_t(n), 0.0);
                out->again.resize(size_t(n), 0.0);
                for (int k = 1; k <= n && !cancel.load(std::memory_order_relaxed); ++k) {
                    if (out->seconds[size_t(k - 1)] > 0 || out->again[size_t(k - 1)] < 0) continue;
                    const uint32_t frames = plugin::measureTuneLength(*tune, k, &cancel);
                    if (cancel.load(std::memory_order_relaxed)) return;
                    const double rate = double(std::max(1, tune->frameRate(k)));
                    if (frames == 0) {
                        out->again[size_t(k - 1)] = -1;  // no loop in its first 10 minutes: not measured again
                        continue;
                    }
                    const uint32_t loop = tune->measuredLoop(k);
                    out->seconds[size_t(k - 1)] = double(frames) / rate;
                    out->again[size_t(k - 1)] = loop > 0 && loop < frames ? double(frames - loop) / rate : 0.0;
                }
            },
            [this, p, out] {
                measured_.clear();
                // A length the player learnt meanwhile (the title played) stays.
                if (const TuneInfo* now = infoOf(p)) {
                    for (size_t k = 0; k < now->seconds.size() && k < out->seconds.size(); ++k)
                        if (now->seconds[k] > 0) {
                            out->seconds[k] = now->seconds[k];
                            if (k < now->again.size() && k < out->again.size()) out->again[k] = now->again[k];
                        }
                }
                info_[p] = std::move(*out);
                infoDirty_ = true;
                refreshList();
            });
    }
    if (changed) {
        infoDirty_ = true;
        refreshList();
    }
    // Written once the files of the list are all read (not at each one of a long folder).
    if (infoDirty_ && reads < kProbesPerTick) saveInfo();
}

void PlayerView::poll() {
    recordTick();  // Record all's box, even with the view hidden
    if (!active_) return;
    panel_.poll();
    sendOnTop(onTopWanted());  // Settings, Mini entered or left, or the window come
    // History size made smaller in Settings: the oldest titles dropped.
    if (const size_t most = size_t(historySize(m_.host_)); history_.size() > most) {
        history_.resize(most);
        m_.host_.setPreference(kHistoryPref, joined(history_));
    }
    measure_.poll();
    gapRead_.poll();  // review of 24/12/2026, O1
    probe();
    if (lengthInMinutes(m_.host_) != minutes_) refreshList();  // Settings > Duration
    panel_.setMinutes(minutes_);                                // and PLAYER's position
    Host::YmPlayer y = m_.host_.ymPlayer();
    // Multi-PSG and 16 to 64 channels, before the state; their cuts cleared with the voice mode. Their
    // vectors moved, not copied.
    meters_.setStudio(y.tracks, y.stereoTracks);
    psgDma_.clear();
    for (const Host::YmPlayer::Psg& g : y.psgs) psgDma_.push_back(g.dmaTracks);
    meters_.setNow(std::move(y.now));
    meters_.setPsgs(std::move(y.psgs));
    syncPsgButtons();
    // Every mute and solo cleared with a new title (Indus, 27/11/2026 16:52) or another voice mode; the title
    // compared field by field, kept only when it changes.
    // Any load counts, the same file loaded again too (Indus, 27/11/2026 18:19).
    const bool newTitle = y.loaded && (y.loads != titleLoads_ || y.file != titleFile_ || y.title != titleName_ ||
                                       y.subsong != titleSub_);
    if (y.voiceMode != voiceMode_ || newTitle) {
        if (newTitle) {
            titleLoads_ = y.loads;
            titleFile_ = y.file;
            titleName_ = y.title;
            titleSub_ = y.subsong;
        }
        voiceMode_ = y.voiceMode;
        mute_ = solo_ = 0;
        psgMute_ = psgSolo_ = trackMute_ = trackSolo_ = 0;
        sendVoices();
    }
    meters_.setState(y.regs, y.clock, y.loaded, y.playing, y.channels, y.digi);
    updateNormalize(y);
    // the tooltip of the layout shown; Multi-PSG, the oscilloscope's DMA alone that of the PSG shown. Each
    // set again only when it changes.
    const char* tip = meters_.psgMode() ? kPsgTip : meters_.studio() ? kStudioTip : voicesTip_.c_str();
    if (tip != tipShown_) {
        tipShown_ = tip;
        meters_.setTip(tip);
    }
    const uint64_t scope =
        meters_.psgMode() && meters_.psg() < int(psgDma_.size()) ? psgDma_[size_t(meters_.psg())] : 0;
    if (scope != dmaScope_) {
        dmaScope_ = scope;
        m_.host_.ymDmaScopeTracks(scope);
    }
    meters_.setChosenShown(m_.regsShown());  // the letter in reverse video only with the register monitor
    meters_.setTracks(y.dma);  // a module on the STE: its DMA tracks
    meters_.setDma(m_.playerSte(), y.dmaLevel);  // the DMA row on the STE, VOICES taller
    const bool many = meters_.psgMode() || meters_.studio();
    if (active() && (int(std::lround(meters_.box().h)) != meters_.height() || psgPrev_.visible() != meters_.psgMode() ||
                     stereoBtn_.visible() == many))
        m_.layout();
    showListPlay();
    // The entry of the file played (File > Play... too), none for another file.
    const std::string& played = m_.host_.session().playFile;
    if (played != lastPlayed_) {
        lastPlayed_ = played;
        sawStart_ = false;
        // The entry playing, when it is of that file (a subsong's entry), else the first one of the file.
        int at = at_ >= 0 && at_ < int(list_.size()) && filePath(list_[size_t(at_)]) == played ? at_ : -1;
        for (int e = 0; e < int(list_.size()) && at < 0; ++e)
            if (filePath(list_[size_t(e)]) == played) at = e;
        if (at != at_) {
            at_ = at;
            markPlayed(at, 0);
            save();
            refreshList();
        }
    }
    // The file of the list that the player holds: its subsong and what the player knows of it, its length, title and
    // author.
    const bool holds = this->holds(y, at_);
    if (holds) {
        const int subs = std::max(1, y.subsongs);
        if (subs > 1 && y.subsong != atSub_) {
            atSub_ = y.subsong;
            refreshList();
        }
        const std::string title = tagText(y.title), author = tagText(y.author);
        const bool tags = !title.empty() || !author.empty();
        if (y.frames > 0 || tags) {
            TuneInfo& i = info_[filePath(list_[size_t(at_)])];
            bool changed = false;
            if (i.subsongs != subs) {
                i.subsongs = subs;
                i.defaultSubsong = std::clamp(i.defaultSubsong, 1, subs);
                if (!i.names.empty()) i.names.resize(size_t(subs));
                changed = true;
            }
            i.seconds.resize(size_t(subs));
            if (tags && (title != i.title || author != i.author)) {
                i.title = title;
                i.author = author;
                changed = true;
            }
            if (y.frames > 0) {
                const double secs = double(y.frames) / double(std::max(y.rate, 1));
                double& known = i.seconds[size_t(std::clamp(y.subsong, 1, subs) - 1)];
                if (std::abs(known - secs) > 0.5) {
                    known = secs;
                    changed = true;
                }
                // What its loop plays again, as Per title counts it below: from the loop frame found.
                const double again = y.loopFrame > 0 && y.loopFrame < y.frames
                                         ? double(y.frames - y.loopFrame) / double(std::max(y.rate, 1))
                                         : 0;
                const size_t k = size_t(std::clamp(y.subsong, 1, subs) - 1);
                // Without a loop, -1: known, the whole pass played again (O1).
                const double known2 = again > 0 ? again : y.frames > 0 ? -1 : 0;
                if (known2 != 0 && (k >= i.again.size() || std::abs(i.again[k] - known2) > 0.5)) {
                    i.again.resize(size_t(subs));
                    i.again[k] = known2;
                    changed = true;
                }
            }
            if (changed) {
                saveInfo();
                refreshList();
            }
        }
    }
    // Recent files and History, the A-B loop, the sleep timer.
    // A file of several subsongs: the subsong played alone, with its number, its first one too (Indus, 24/12/2026
    // 18:50, the file's own title came before it); a title seen at two ticks in a row, not the file's default
    // subsong the player holds for a tick after the load, before the one the playlist asked for.
    if (y.loaded && y.playing && !played.empty()) {
        const std::string title = y.subsongs > 1 ? played + '\t' + std::to_string(std::max(1, y.subsong)) : played;
        const bool seen = std::exchange(seenTitle_, title) == title;
        // After N titles: one less as each title starts, the same one played again too (Repeat of one title:
        // a new load; review of 26/12/2026).
        if (std::string k = title + '\n' + std::to_string(y.loads); seen && k != startedKey_) {
            startedKey_ = std::move(k);
            if (sleep_ == Sleep::Titles && sleepTitles_ > 1) {
                --sleepTitles_;
                sleepBtn_.setText(sleepText());
                refreshList();
            }
        }
        if (seen && title != lastTitle_) {
            lastTitle_ = title;
            const auto front = [](std::vector<std::string>& v, const std::string& k, size_t most) {
                v.erase(std::remove(v.begin(), v.end(), k), v.end());
                v.insert(v.begin(), k);
                if (v.size() > most) v.resize(most);
            };
            front(history_, title, size_t(historySize(m_.host_)));
            front(recent_, played, kRecentMax);
            m_.host_.setPreference(kHistoryPref, joined(history_));
            m_.host_.setPreference(kRecentPref, joined(recent_));
        }
    }
    // Pause: the minutes of Sleep held with the title.
    if (sleep_ == Sleep::Minutes && panel_.paused()) {
        if (sleepHeld_ < 0) sleepHeld_ = now();
    } else if (sleepHeld_ >= 0) {
        if (sleep_ == Sleep::Minutes) sleepAt_ += now() - sleepHeld_;
        sleepHeld_ = -1;
    }
    if (sleep_ == Sleep::Minutes && sleepHeld_ < 0) {
        if (now() >= sleepAt_) sleepEnds();
        else if (const std::string t = sleepText(); t != sleepBtn_.text()) sleepBtn_.setText(t);
    }
    if (sleepStop_ >= 0 && now() >= sleepStop_) {
        sleepStop_ = -1;
        listMode_ = false;
        m_.host_.ymPlay(false);
        wasPlaying_ = false;
        return;
    }
    // the jump of Previous, Next or Begin at the end of its fade out (or at the end of the title, sooner);
    // Stop drops it.
    if (pending_) {
        if (!y.playing && !y.ended) {
            pending_ = nullptr;
            fadeEnds_ = -1;
        } else if (now() >= fadeEnds_ || !y.playing) {
            fadeEnds_ = -1;
            runPending();
            return;
        }
    }
    // Settings > Default length: a title of the playlist whose length is not known ends after it.
    const double rate = double(std::max(y.rate, 1));
    double length = double(y.frames) / rate;
    if (y.frames == 0 && holds) {
        const auto it = info_.find(filePath(list_[size_t(at_)]));
        const size_t sub = size_t(std::max(1, y.subsong) - 1);
        if (it != info_.end() && sub < it->second.seconds.size()) length = it->second.seconds[sub];
    }
    bool timedOut = false;
    // Per title (Indus, 18/12/2026 13:32): with Loop, a title of the playlist plays its first pass then its
    // loop until it has played through that many times, then the next one; ∞ (0) loops it as before. The A-B loop
    // keeps it looping. A title of unknown length ends after Settings > Default length, as without Loop.
    // A title's own Loops in its place.
    if (loopsKey() != loopsShown_) showLoops();
    const int perTitle = holds ? perTitleOf(at_, y.subsong) : panel_.perTitle();
    const bool ends = !y.loop || perTitle > 0;
    const bool counted = y.loop && perTitle > 0 && listMode_ && holds && y.frames > 0 && panel_.loopA() < 0;
    double heard = double(y.position) / rate;
    // The frames played, the passes before the slider's frame counted.
    if (y.loads != passLoads_ || (seekTo_ < 0 && y.played + uint64_t(rate) < lastRaw_)) {
        passLoads_ = y.loads;
        passBase_ = passFloor_ = 0;
        seekTo_ = -1;
    }
    if (seekTo_ >= 0 && std::abs(int64_t(y.played) - seekTo_) <= int64_t(2 * rate)) seekTo_ = -1;  // there
    lastRaw_ = y.played;
    const uint64_t frames = passBase_ ? std::max(y.played + passBase_, passFloor_) : y.played;
    heardFrames_ = frames;
    lastPos_ = y.position;
    lastFrames_ = y.frames;
    lastLoopFrame_ = y.loopFrame;
    // The pass played, after the time (Indus, 19/12/2026 08:39, « Pass 2 / 3 »): counted as Per title counts
    // it; "?" while the tune's length is measured; none when it cannot be (no loop found) or Per title does not count.
    {
        int pass = 0, of = 0;
        if (y.loop && perTitle > 0 && listMode_ && holds && panel_.loopA() < 0) {
            if (counted) {
                const bool whole = panel_.exportSettings().fromStart || y.loopFrame == 0 || y.loopFrame >= y.frames;
                const uint64_t again = std::max<uint64_t>(1, whole ? y.frames : y.frames - y.loopFrame);
                const uint64_t n = frames < y.frames ? 1 : 2 + (frames - y.frames) / again;
                pass = int(std::min<uint64_t>(n, uint64_t(perTitle)));
                of = perTitle;
            } else if (y.measure == 1) {
                pass = -1;
                of = perTitle;
            }
        }
        panel_.setPass(pass, of);
        // The length with its passes after the length (Indus, 24/12/2026 10:50 and 10:52): with Loop, 2 to 8
        // passes; "..." while the tune is measured.
        int64_t total = 0;
        if (of >= 2 && counted) {
            const bool whole = panel_.exportSettings().fromStart || y.loopFrame == 0 || y.loopFrame >= y.frames;
            const uint64_t again = whole ? y.frames : y.frames - y.loopFrame;
            total = int64_t(y.frames + uint64_t(of - 1) * again);
        } else if (of >= 2 && pass < 0) {
            total = -1;
        }
        panel_.setTotal(total, of);
    }
    if (counted) {
        const bool whole = panel_.exportSettings().fromStart || y.loopFrame == 0 || y.loopFrame >= y.frames;
        const uint64_t again = whole ? y.frames : y.frames - y.loopFrame;
        const uint64_t limit = y.frames + uint64_t(perTitle - 1) * again;
        if (y.loads != countLoads_) {
            countLoads_ = y.loads;
            countSawLow_ = false;
        }
        if (frames + uint64_t(rate) < limit) countSawLow_ = true;
        length = double(limit) / rate;
        heard = double(frames) / rate;
        timedOut = y.playing && countSawLow_ && frames >= limit;
    }
    if (const int dl = defaultLength(m_.host_); dl > 0 && length <= 0 && listMode_ && holds && ends) {
        length = dl;
        timedOut = y.playing && double(y.position) / rate >= dl;
    }
    // No fade without a gap: the title queued now plays, from the sample after the last one's end.
    if (tookGap(y)) return;
    // Fade out/in and Fade out (Indus, 24/12/2026 11:29-11:32): the fade out starts at the length the playlist
    // knows of the title, which the player may not (an SNDH measured in the background, a module, a project); a title
    // still playing once its fade out is over, silent, ends there, as at its end.
    if (!fadedOut_) fadeOutEnds_ = -1;
    if (fadeOutEnds_ >= 0 && y.playing && now() >= fadeOutEnds_) timedOut = true;
    // A tune or a project that stops at its end without Loop: the next entry plays, with Random one not played
    // yet; a file of several subsongs, its next subsong first. Stop leaves it there.
    const bool ended = (wasPlaying_ && !y.playing && y.loaded && y.ended) || timedOut;
    wasPlaying_ = y.playing;
    // The sleep timer at the end of the title, or of the last of N titles: it stops there.
    if (ended && sleepLast()) {
        setSleep(Sleep::Off);
        if (y.playing) m_.host_.ymPlay(false);
        wasPlaying_ = false;
        listMode_ = false;
        return;
    }
    // The playlist playing only: PLAYER's Play plays the tune alone.
    const bool inList = listMode_ && (at_ >= 0 || random_ || !queued_.empty());
    // The next subsong kept and shown; with Random, a title drawn among all the subsongs.
    const int after = listMode_ && holds && y.subsongs > 1 && !random_
                          ? (filtered() ? shownSubsong(at_, y.subsong, y.subsongs) : nextSubsong(at_, y.subsong, y.subsongs))
                          : -1;
    const bool nextSub = after > 0 && queued_.empty();
    // A tune played alone (PLAYER's Play) ended: nothing after it, After N titles is over (review of 26/12/2026, B4).
    if (ended && !inList && !nextSub && sleep_ == Sleep::Titles) setSleep(Sleep::Off);
    if (ended && nextSub) {
        // The next subsong after a fade out (Indus, 24/12/2026 18:37): the end of that fade no longer cuts it
        // a few seconds in (the title before ended on its own before it, and the subsong after was taken for it);
        // with Fade out/in, from silence, as the next file.
        if (std::exchange(fadedOut_, false) && fadeMode_ == FadeMode::OutIn) m_.host_.ymFadeIn(double(xfade_));
        fadeOutEnds_ = -1;
        atSub_ = after;
        sawStart_ = false;
        m_.host_.ymSubsong(atSub_);
        m_.host_.ymPlay(true);
        wasPlaying_ = true;
        refreshList();
        return;
    }
    if (ended && inList) {
        const Title t = nextEntry();
        // Fade out/in: the next one from silence, after the tune faded out.
        // Fade out: the next one at full volume, the load bringing the gain back.
        if (std::exchange(fadedOut_, false) && t.entry >= 0 && fadeMode_ == FadeMode::OutIn)
            m_.host_.ymFadeIn(double(xfade_));
        if (t.entry < 0 && (sleep_ == Sleep::List || sleep_ == Sleep::Titles)) setSleep(Sleep::Off);
        if (t.entry < 0 && timedOut) m_.host_.ymPlay(false);  // the last title, at its default length
        playEntry(t.entry, t.subsong);
        // The rest at the next tick, on the title loaded (Indus, 25/12/2026 11:46, with Fade out, Loop and Per
        // title, the fade out below started again on the next title with the last one's length and time, faded it out
        // from its start and ended it 3.5 seconds later).
        if (t.entry >= 0) return;
    }
    if (!y.playing) fadedOut_ = false;
    showNextLine(inList && y.loaded, after);
    queueGap(y, nextSub, after);
    // Cross-fade: xfade_ seconds before the end of a tune of known length, the next entry over it. The
    // position must first be seen far from the end: right after a load it can still be the last tune's.
    // A length the player does not tell (an SNDH without TIME nor FRMS, a project or a module still measured): the one
    // the playlist knows of the file; without either, no cross-fade.
    // (The length, with Settings > Default length, computed above.)
    if (fadeSeconds() > 0 && y.playing && ends && length > 0 && inList && !nextSub && !sleepLast() && !pending_ &&
        (!y.loop || counted || y.frames == 0)) {
        // In seconds heard: the tune's at its speed; with Per title, its passes.
        const double left = std::max(0.0, length - heard) * 100.0 / double(std::max(y.speed, 1));
        if (left > xfade_ + 0.5) {
            sawStart_ = true;
        } else if (sawStart_ && left <= xfade_) {
            sawStart_ = false;
            if (fadeMode_ != FadeMode::Crossfade) {
                // Fade out/in and Fade out: the tune fades out over its last seconds; its end plays
                // the next one.
                m_.host_.ymFadeOut(double(xfade_));
                fadedOut_ = true;
                fadeOutEnds_ = now() + double(xfade_) + 0.5;
            } else if (const Title next = nextEntry(); next.entry >= 0) {
                m_.host_.ymCrossfade(double(xfade_));
                playEntry(next.entry, next.subsong);
            }
        }
    }
}

// No fade without a gap (Indus, 24/12/2026 09:26, point 1). What the next title is drawn from: the list and
// its order, the subsongs removed, the title queued by Play next, Random, Repeat, the sleep timer and the search.
size_t PlayerView::gapToken() const {
    size_t h = std::hash<std::string>{}(queued_) ^ (size_t(random_) << 1) ^ (size_t(repeat_) << 2) ^
               (size_t(sleep_) << 3) ^ (size_t(favOnly_) << 6) ^ (std::hash<std::string>{}(search_) << 7) ^
               (removed_.size() << 9);
    for (const std::string& p : list_) h = h * 1000003u ^ std::hash<std::string>{}(p);
    return sleepLast() ? ~h : h;  // the last title Sleep lets play: nothing queued after it (review of 26/12/2026, N2)
}

void PlayerView::dropGap() {
    if (gap_.entry >= 0) m_.host_.ymUnqueue();
    gap_ = {};
}

// A few seconds before the end of the title heard (No fade, without Loop, a tune whose end the player knows), the next
// one is read and queued; another list, order or setting drops it (queued again at the next tick).
void PlayerView::queueGap(const Host::YmPlayer& y, bool nextSub, int after) {
    const bool apt = fadeMode_ == FadeMode::None && listMode_ && y.playing && !y.loop && !y.project && y.frames > 0 &&
                     at_ >= 0 && holds(y, at_) && !pending_ && !sleepLast() && panel_.loopA() < 0 &&
                     !panel_.paused();
    if (!apt) {
        dropGap();
        return;
    }
    if (gap_.entry >= 0) {
        if (gap_.token != gapToken() || gap_.loads != y.loads) dropGap();
        return;
    }
    const double rate = double(std::max(y.rate, 1));
    const double left = (double(y.frames) - double(y.position)) / rate * 100.0 / double(std::max(y.speed, 1));
    if (left < 0.25) return;
    const size_t token = gapToken();
    // The next title's file read ahead, off the message thread (a file on a network drive froze the interface for a
    // moment, review of 24/12/2026, O1): once per title heard and order.
    if (read_.loads != y.loads || read_.token != token) {
        if (gapRead_.running()) return;  // the read of the title before finishing first
        const Title next = nextSub ? Title{at_, after} : nextEntry();
        read_ = {};
        read_.loads = y.loads;
        read_.token = token;
        if (next.entry < 0) return;
        read_.entry = next.entry;
        read_.subsong = next.subsong > 0 ? next.subsong : firstSubsong(next.entry);
        read_.path = filePath(list_[size_t(next.entry)]);
        auto out = std::make_shared<std::optional<std::string>>();
        read_.bytes = out;
        const Host* host = &m_.host_;
        gapRead_.start(
            [host, path = read_.path, out](const std::atomic<bool>&) { *out = host->readFile(path, kProbeMaxBytes); },
            [this] { read_.done = true; });
        return;
    }
    if (left > kGapAhead || read_.entry < 0 || !read_.done || !read_.bytes || read_.entry >= int(list_.size())) return;
    if (gap_.loads == y.loads && gap_.token == token) return;  // tried for this title already
    gap_.loads = y.loads;  // once per title, queued or not
    gap_.token = token;
    const std::optional<std::string>& bytes = *read_.bytes;
    const TuneInfo* info = infoOf(list_[size_t(read_.entry)]);
    if (!bytes || (info && info->subsongs > 1 && read_.subsong < 1) ||
        !m_.host_.ymQueue(*bytes, baseName(read_.path), read_.subsong))
        return;
    gap_.entry = read_.entry;
    gap_.subsong = read_.subsong;
    gap_.file = baseName(read_.path);
}

// The title queued plays (the player's loads counted it, its file and subsong the ones queued): the playlist follows
// it as playEntry would, without loading it again.
bool PlayerView::tookGap(const Host::YmPlayer& y) {
    if (gap_.entry < 0 || y.loads == gap_.loads) return false;
    const Gap g = std::exchange(gap_, {});
    if (y.file != g.file || g.entry >= int(list_.size()) || (y.subsongs > 1 && y.subsong != g.subsong)) return false;
    gap_.loads = y.loads;
    gap_.token = gapToken();  // not queued again before this title's own end
    if (g.entry != at_) {
        at_ = g.entry;
        if (list_[size_t(at_)] == queued_) queued_.clear();
        m_.host_.session().playFile = filePath(list_[size_t(at_)]);
    }
    atSub_ = g.subsong;
    sawStart_ = false;
    wasPlaying_ = true;
    markPlayed(at_, atSub_);
    save();
    refreshList();
    return true;
}

void PlayerView::replaceList(std::vector<std::string> list, const std::string& select, const Removed* removed,
                             const Loops* loops) {
    if (list != list_ || (removed && *removed != removed_) || (loops && *loops != loops_) ||
        (sortingTo_ && *sortingTo_ != lastSort_))
        remember(state());
    if (loops) loops_ = *loops;  // a playlist file's
    // The sort given; else the same files in another order, moved by hand: that order the one added, the
    // sort None.
    if (sortingTo_) {
        lastSort_ = *sortingTo_;
    } else {
        // (a set: a list of thousands of files, review of 23/12/2026, O2)
        const auto files = [this](const std::vector<std::string>& l) {
            std::vector<std::string> f;
            std::set<std::string> in;
            for (const std::string& p : l)
                if (std::string fp = filePath(p); in.insert(fp).second) f.push_back(std::move(fp));
            return f;
        };
        std::vector<std::string> now = files(list_), then = files(list);
        const auto same = [](std::vector<std::string> a, std::vector<std::string> b) {
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
            return a == b;
        };
        if (now != then && same(now, then)) {
            // With Reverse order, None shows the newest first: the order shown read from its end.
            if (m_.host_.prefOn("playerSortReverse", false)) std::reverse(then.begin(), then.end());
            added_ = std::move(then);
            lastSort_ = -1;
        } else if (lastSort_ >= 0) {
            // Files added at the end of a sorted list: no sort ticked, the list no longer in its order (review of
            // 23/12/2026, N1); None (the order added) stays true with them.
            std::set<std::string> was(now.begin(), now.end());
            if (std::any_of(then.begin(), then.end(), [&](const std::string& f) { return !was.count(f); }))
                lastSort_ = -2;
        }
    }
    const Picked before = picked();
    const std::string playing = at_ >= 0 ? list_[size_t(at_)] : std::string();
    list_ = std::move(list);
    if (removed) removed_ = *removed;
    const auto indexOf = [this](const std::string& p) {
        const auto it = std::find(list_.begin(), list_.end(), p);
        return it == list_.end() ? -1 : int(it - list_.begin());
    };
    at_ = entryOf(playing, atSub_);  // its subsong's entry, or its file's again
    played_.erase(std::remove_if(played_.begin(), played_.end(),
                                 [&](const std::string& p) { return !hasFile(filePath(p)); }),
                  played_.end());
    if (!queued_.empty() && indexOf(queued_) < 0) queued_.clear();
    save();
    refreshList(&before);
    if (!select.empty()) box_.setSelected(lineOf(entryOf(select, 0), 0));
}

void PlayerView::remember(ListState before) {
    undo_.push_back(std::move(before));
    if (undo_.size() > kUndoSteps) undo_.erase(undo_.begin());
    redo_.clear();
}

void PlayerView::restore(ListState s) {
    // As replaceList, without a step of its own: the file playing goes on, its entry found again.
    const Picked before = picked();
    const std::string playing = at_ >= 0 ? list_[size_t(at_)] : std::string();
    list_ = std::move(s.list);
    removed_ = std::move(s.removed);
    loops_ = std::move(s.loops);
    added_ = std::move(s.added);
    lastSort_ = s.sort;
    at_ = entryOf(playing, atSub_);
    played_.erase(std::remove_if(played_.begin(), played_.end(),
                                 [&](const std::string& p) { return !hasFile(filePath(p)); }),
                  played_.end());
    if (!queued_.empty() && std::find(list_.begin(), list_.end(), queued_) == list_.end()) queued_.clear();
    save();
    refreshList(&before);
}

void PlayerView::sortList(int key, const std::string& select) {
    sortingTo_ = key;
    sortListBy(key, select);
    sortingTo_.reset();
}

void PlayerView::sortListBy(int key, const std::string& select) {
    const bool reverse = m_.host_.prefOn("playerSortReverse", false);
    const auto lower = [](std::string t) {
        for (char& c : t) c = char(std::tolower(uint8_t(c)));
        return t;
    };
    std::vector<std::string> list;
    Removed removed;
    if (key == 5) {
        // Favourites: the entries holding one first (last with Reverse order), each kind in its order.
        const auto fav = [this](int e) {
            if (favourite(e, 0)) return true;
            for (int k = 1, n = subsongsOf(e); k <= n && n > 1; ++k)
                if (favourite(e, k)) return true;
            return false;
        };
        for (const bool first : {true, false})
            for (int e = 0; e < int(list_.size()); ++e)
                if (fav(e) == (first != reverse)) list.push_back(list_[size_t(e)]);
        removed = removed_;
        replaceList(std::move(list), select, &removed);
        return;
    }
    if (key == 4) {
        // Duration (subsongs) (Indus, 06/11/2026 12:45 and 12:49): each subsong kept of a file of several a title
        // of its own, sorted among the others; those side by side of a file under one line of it, in that order.
        struct Unit {
            std::string entry;
            int subsong = 0;  // 0: the entry whole
            double seconds = 0;
            bool none = false;
        };
        std::vector<Unit> u;
        for (int e = 0; e < int(list_.size()); ++e) {
            const std::string& p = list_[size_t(e)];
            const TuneInfo* i = infoOf(p);
            if (i && i->subsongs > 1) {
                for (int k = 1; k <= i->subsongs; ++k) {
                    if (!kept(p, k)) continue;
                    const double s = size_t(k) <= i->seconds.size() ? i->seconds[size_t(k - 1)] : 0;
                    u.push_back({filePath(p), k, s, !(s > 0)});
                }
                continue;
            }
            bool unknown = false;
            const double s = lengthOf(e, unknown);
            u.push_back({p, 0, s, unknown && s <= 0});
            if (const std::set<int>* r = removedSubsongs(p)) removed[p] = *r;
        }
        std::stable_sort(u.begin(), u.end(), [reverse](const Unit& a, const Unit& b) {
            if (a.none != b.none) return b.none;
            return !a.none && (reverse ? b.seconds < a.seconds : a.seconds < b.seconds);
        });
        std::vector<int> run;  // the subsongs of the last entry
        std::string runFile;
        const auto flush = [&] {
            if (!run.empty()) list.push_back(entryText(runFile, run));
            run.clear();
        };
        for (const Unit& x : u) {
            if (x.subsong == 0) {
                flush();
                list.push_back(x.entry);
                continue;
            }
            if (!run.empty() && runFile != x.entry) flush();
            runFile = x.entry;
            run.push_back(x.subsong);
        }
        flush();
        replaceList(std::move(list), select, &removed);
        return;
    }
    // The other keys: a file's subsongs in one entry again, those of its entries, at the place of the first.
    std::map<std::string, std::set<int>> joined;  // the subsongs kept of a file of entries of some subsongs
    // The files with an entry of some subsongs: their whole entries join them too, before or after (78).
    std::set<std::string> split;
    for (const std::string& p : list_)
        if (!entrySubsongs(p).empty()) split.insert(filePath(p));
    for (const std::string& p : list_) {
        const std::string f = filePath(p);
        if (!split.count(f)) {
            if (std::find(list.begin(), list.end(), p) == list.end()) list.push_back(p);
            if (const std::set<int>* r = removedSubsongs(p)) removed[p] = *r;
            continue;
        }
        if (std::find(list.begin(), list.end(), f) == list.end()) list.push_back(f);
        std::set<int>& keep = joined[f];
        const TuneInfo* i = infoOf(p);
        for (int k = 1; k <= (i ? i->subsongs : 256); ++k)
            if (kept(p, k)) keep.insert(k);
    }
    for (const auto& [f, keep] : joined) {
        const TuneInfo* i = infoOf(f);
        std::set<int> gone;
        for (int k = 1; k <= (i ? i->subsongs : 0); ++k)
            if (!keep.count(k)) gone.insert(k);
        if (gone.empty()) removed.erase(f);
        else removed[f] = std::move(gone);
    }
    // The key of each file: a text ("" at the end) or a length (unknown at the end), then the file name.
    struct Keyed {
        std::string path, text, name;
        double seconds = 0;
        bool none = false;
    };
    std::vector<Keyed> k;
    for (const std::string& p : list) {
        const TuneInfo* i = infoOf(p);
        Keyed x{p, {}, lower(baseName(p))};
        if (key == 1) x.text = i ? lower(tagText(i->author)) : std::string();
        if (key == 2) x.text = i && !tagText(i->title).empty() ? lower(tagText(i->title)) : x.name;
        if (key == 3) {
            // As lengthOf, with the subsongs of the entries joined.
            bool unknown = !i || i->seconds.empty();
            const auto r = removed.find(p);
            const int n = i ? std::max(i->subsongs, 1) : 0;
            for (int s = 1; s <= n && i && !i->seconds.empty(); ++s) {
                if (n > 1 && r != removed.end() && r->second.count(s)) continue;
                const double v = size_t(s) <= i->seconds.size() ? i->seconds[size_t(s - 1)] : 0;
                if (v > 0) x.seconds += v;
                else unknown = true;
            }
            x.none = unknown && x.seconds <= 0;
        }
        if (key == 1) x.none = x.text.empty();
        k.push_back(std::move(x));
    }
    if (key < 0) {  // None: the order added, the newest first with Reverse order
        std::map<std::string, size_t> at;
        for (size_t n = 0; n < added_.size(); ++n) at.emplace(added_[n], n);
        for (Keyed& x : k) {
            const auto it = at.find(filePath(x.path));
            x.seconds = double(it == at.end() ? added_.size() : it->second);
        }
    }
    std::stable_sort(k.begin(), k.end(), [key, reverse](const Keyed& a, const Keyed& b) {
        if (key < 0) return reverse ? b.seconds < a.seconds : a.seconds < b.seconds;
        if (key == 0) return reverse ? b.name < a.name : a.name < b.name;
        if (a.none != b.none) return b.none;
        if (a.none) return false;
        if (key == 3) return reverse ? b.seconds < a.seconds : a.seconds < b.seconds;
        return reverse ? b.text < a.text : a.text < b.text;
    });
    std::vector<std::string> l;
    for (Keyed& x : k) l.push_back(std::move(x.path));
    replaceList(std::move(l), select, &removed);
}

double PlayerView::lengthOf(int entry, bool& unknown) const {
    unknown = true;
    if (entry < 0 || entry >= int(list_.size())) return 0;
    const TuneInfo* i = infoOf(list_[size_t(entry)]);
    if (!i || i->seconds.empty()) return 0;
    unknown = false;
    double total = 0;
    const int n = std::max(i->subsongs, 1);
    for (int k = 1; k <= n; ++k) {
        if (n > 1 && !kept(list_[size_t(entry)], k)) continue;  // removed
        const double s = size_t(k) <= i->seconds.size() ? i->seconds[size_t(k - 1)] : 0;
        if (s > 0) total += s;
        else unknown = true;
    }
    return total;
}

// With Loop (Indus, 23/12/2026 16:05): each title its first pass and its Loops' passes again, as Per title
// plays them (poll): a loop plays its part again, the whole pass with Loop from Start or no loop known; ∞ not counted.
double PlayerView::loopedLengthOf(int entry, bool& unknown) const {
    if (!panel_.looping()) return lengthOf(entry, unknown);
    unknown = true;
    if (entry < 0 || entry >= int(list_.size())) return 0;
    const TuneInfo* i = infoOf(list_[size_t(entry)]);
    if (!i || i->seconds.empty()) return 0;
    unknown = false;
    const bool whole = panel_.exportSettings().fromStart;
    double total = 0;
    const int n = std::max(i->subsongs, 1);
    for (int k = 1; k <= n; ++k) {
        if (n > 1 && !kept(list_[size_t(entry)], k)) continue;  // removed
        const double s = size_t(k) <= i->seconds.size() ? i->seconds[size_t(k - 1)] : 0;
        const int passes = perTitleOf(entry, k);
        if (!(s > 0) || passes <= 0) {
            unknown = true;
            continue;
        }
        const double a = size_t(k) <= i->again.size() ? i->again[size_t(k - 1)] : 0;
        total += s + double(passes - 1) * (whole || !(a > 0) ? s : a);
    }
    return total;
}

std::string PlayerView::counterText() const {
    // The titles shown, each subsong kept a title, as Random draws them.
    int n = 0, at = 0;
    const std::string playing = at_ >= 0 ? titleOf(at_, atSub_) : std::string();
    std::set<std::string> counted;  // Random: the titles counted, as titleOf names them
    for (int i = 0; i < int(list_.size()); ++i) {
        const int subs = subsongsOf(i);
        for (int k = 1; k <= subs; ++k)
            if (kept(list_[size_t(i)], k) && (subs > 1 ? titleShown(i, k) : entryShown(i))) {
                ++n;
                if (!random_ && at == 0 && i == at_ && (subs == 1 || k == atSub_)) at = n;
                if (random_) counted.insert(titleOf(i, k));
            }
    }
    if (n == 0) return {};
    // Random: its place in the round, counting the titles counted alone (Indus, 26/12/2026 18:46, « 128/127 »,
    // the titles played but no longer counted, hidden or measured since, were counted); the title before the round, its
    // last.
    if (random_ && !playing.empty()) {
        const auto it = std::find(played_.begin(), played_.end(), playing);
        auto first = roundFirst_.empty() ? played_.begin() : std::find(played_.begin(), played_.end(), roundFirst_);
        if (first == played_.end()) first = played_.begin();
        if (it != played_.end())
            at = it < first ? n : int(std::count_if(first, it + 1, [&](const std::string& t) { return counted.count(t) > 0; }));
        if (at > n) at = n;
    }
    return (at > 0 ? std::to_string(at) : std::string("-")) + "/" + std::to_string(n);
}

std::string PlayerView::totalText(int* unknownTitles) const {
    double total = 0;
    int some = 0;
    for (int e = 0; e < int(list_.size()); ++e) {
        bool unknown = false;
        total += loopedLengthOf(e, unknown);
        if (unknown) ++some;
    }
    if (unknownTitles) *unknownTitles = some;
    if (!(total > 0)) return {};
    const long t = long(std::floor(total));
    char buf[48];
    if (!lengthInMinutes(m_.host_)) std::snprintf(buf, sizeof buf, "%ld s", t);
    else if (t >= 3600) std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", t / 3600, t / 60 % 60, t % 60);
    else std::snprintf(buf, sizeof buf, "%ld:%02ld", t / 60, t % 60);
    return std::string(buf);
}

void PlayerView::moveEntries(int d) {
    // Each file selected one place further, unless the place is the end of the list or holds another file selected
    // that cannot move: the files keep their order, those that reach the end wait for the others.
    const std::vector<int> picked = selectedEntries();
    if (picked.empty()) return;
    std::vector<std::string> l = list_;
    std::vector<bool> on(l.size());
    for (int e : picked) on[size_t(e)] = true;
    const int n = int(l.size());
    for (int k = 0; k < n; ++k) {
        const int i = d < 0 ? k : n - 1 - k, j = i + d;
        if (!on[size_t(i)] || j < 0 || j >= n || on[size_t(j)]) continue;
        std::swap(l[size_t(i)], l[size_t(j)]);
        on[size_t(i)] = false;
        on[size_t(j)] = true;
    }
    if (l != list_) replaceList(std::move(l), std::string());  // the lines stay selected
}

void PlayerView::removeEntries() {
    // Every line selected, side by side or not (Indus, 05/11/2026 09:01): a file's line its file, a subsong's line
    // that subsong alone, the others keeping their numbers (08:57); a file without a subsong left goes too.
    // One step for Undo; the selection on the first line left after the first one removed (else the last before it).
    const std::vector<int> sel = box_.selection();
    if (sel.empty()) return;
    const int n = int(lines_.size());
    std::vector<bool> gone(list_.size()), on(size_t(std::max(n, 0)));
    Removed removed = removed_;
    for (int i : sel) {
        if (i < 0 || i >= n) continue;
        on[size_t(i)] = true;
        const Line& l = lines_[size_t(i)];
        if (l.entry < 0 || l.entry >= int(list_.size())) continue;
        if (l.subsong == 0) gone[size_t(l.entry)] = true;
        else removed[list_[size_t(l.entry)]].insert(l.subsong);
    }
    for (int e = 0; e < int(list_.size()); ++e) {
        const auto it = removed.find(list_[size_t(e)]);
        if (gone[size_t(e)] || it == removed.end()) continue;
        bool left = false;
        for (int k = 1; k <= subsongsOf(e) && !left; ++k) left = listed(list_[size_t(e)], k) && !it->second.count(k);
        if (!left) gone[size_t(e)] = true;  // every subsong removed: the file
    }
    // The line to select, as a file and subsong: the first one kept after the first removed, else the last before it.
    const int first = *std::min_element(sel.begin(), sel.end());
    const auto stays = [&](int i) {
        const Line& l = lines_[size_t(i)];
        return !on[size_t(i)] && l.entry >= 0 && l.entry < int(list_.size()) && !gone[size_t(l.entry)];
    };
    int target = -1;
    for (int i = first + 1; i < n && target < 0; ++i)
        if (stays(i)) target = i;
    for (int i = std::min(first, n) - 1; i >= 0 && target < 0; --i)
        if (stays(i)) target = i;
    std::pair<std::string, int> next{std::string(), -1};
    if (target >= 0) next = {list_[size_t(lines_[size_t(target)].entry)], lines_[size_t(target)].subsong};
    std::vector<std::string> l;
    for (int e = 0; e < int(list_.size()); ++e)
        if (!gone[size_t(e)]) l.push_back(list_[size_t(e)]);
        else removed.erase(list_[size_t(e)]);
    replaceList(std::move(l), std::string(), &removed);
    if (next.second >= 0) {
        const auto it = std::find(list_.begin(), list_.end(), next.first);
        const int e = it == list_.end() ? -1 : int(it - list_.begin()), line = lineOf(e, next.second);
        box_.setSelected(line >= 0 ? line : lineOf(e, 0));
    } else {
        box_.setSelection({}, -1, -1);
    }
}

bool PlayerView::key(const gemui::KeyEvent& e) {
    if (!active_ || e.mods.alt) return false;
    using gemui::Key;
    if (e.key == Key::Media) return mediaKey(e.code);  // the keyboard's media keys
    if (e.mods.ctrl) {
        // ^A: every line; the other ^ keys are the menus'.
        const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
        if (c != 'A' || e.mods.shift) return false;
        selectAll();
        return true;
    }
    const int n = int(lines_.size()), sel = box_.selected();
    const int from = sel >= 0 ? sel : box_.current();
    // A line alone, or with Shift the lines from the anchor to it.
    auto select = [&](int line) {
        if (n <= 0) return;
        if (e.mods.shift) box_.select(std::clamp(line, 0, n - 1), false, true);
        else box_.setSelected(std::clamp(line, 0, n - 1));
    };
    switch (e.key) {
    case Key::Up: select(from < 0 ? n - 1 : from - 1); return true;
    case Key::Down: select(from < 0 ? 0 : from + 1); return true;
    case Key::Home: select(0); return true;
    case Key::End: select(n - 1); return true;
    case Key::PageUp: select((from < 0 ? 0 : from) - box_.rows()); return true;
    case Key::PageDown: select((from < 0 ? 0 : from) + box_.rows()); return true;
    case Key::Enter:
        if (sel >= 0) playLine(sel);
        return true;
    case Key::Delete:
    case Key::Backspace: removeEntries(); return true;
    case Key::Left:
    case Key::Right:
        if (e.mods.shift) step(e.key == Key::Right ? 1 : -1);  // the previous or next file
        else if (e.key == Key::Right) panel_.press("Next");  // 5 seconds
        else if (panel_.canGoBack()) panel_.skip(-1);  // Rewind goes to the start since 06/11/2026
        return true;
    case Key::Character:
        switch (e.ch) {
        case U'+': moveEntries(-1); return true;  // up the list
        case U'-': moveEntries(1); return true;
        case U' ': panel_.press("Play"); return true;
        case U'l':
        case U'L': panel_.press("Loop"); return true;
        case U'r':
        case U'R':
            if (!list_.empty()) setRandom(!random_);
            return true;
        case U'f':
        case U'F':  // the line a favourite, or no longer
            toggleFavourite(sel);
            return true;
        default: return false;
        }
    default: return false;
    }
}

void PlayerView::undo() {
    if (undo_.empty()) return;
    redo_.push_back(state());
    ListState l = std::move(undo_.back());
    undo_.pop_back();
    restore(std::move(l));
}

void PlayerView::redo() {
    if (redo_.empty()) return;
    undo_.push_back(state());
    ListState l = std::move(redo_.back());
    redo_.pop_back();
    restore(std::move(l));
}

std::optional<std::vector<std::string>> PlayerView::subsongMoved(int entry, int subsong, int d) const {
    if (entry < 0 || entry >= int(list_.size()) || subsong <= 0 || (d != -1 && d != 1)) return std::nullopt;
    // The subsongs an entry shows, in their order (removed ones left out).
    const auto shown = [this](int e) {
        std::vector<int> order = entrySubsongs(list_[size_t(e)]);
        if (order.empty())
            for (int k = 1; k <= subsongsOf(e); ++k) order.push_back(k);
        std::vector<int> out;
        for (int k : order)
            if (k <= subsongsOf(e) && kept(list_[size_t(e)], k)) out.push_back(k);
        return out;
    };
    const std::string file = filePath(list_[size_t(entry)]);
    std::vector<int> mine = shown(entry);
    const auto at = std::find(mine.begin(), mine.end(), subsong);
    if (at == mine.end()) return std::nullopt;
    std::vector<std::string> l = list_;
    const int i = int(at - mine.begin());
    // Within its entry: its neighbour's place.
    if (i + d >= 0 && i + d < int(mine.size())) {
        std::swap(mine[size_t(i)], mine[size_t(i + d)]);
        l[size_t(entry)] = entryText(file, mine);
        return l;
    }
    const int next = entry + d;  // the neighbouring entry, past the title's line or the last subsong
    const bool alone = mine.size() == 1;
    if (next < 0 || next >= int(l.size())) {
        if (alone) return std::nullopt;  // at an end of the list already
        mine.erase(mine.begin() + i);
        l[size_t(entry)] = entryText(file, mine);
        l.insert(l.begin() + (d < 0 ? entry : entry + 1), entryText(file, {subsong}));
        return l;
    }
    if (filePath(l[size_t(next)]) == file) {
        // Back into the neighbouring entry of its file: at its end going up, at its start going down; the entry left
        // without subsongs goes.
        std::vector<int> theirs = shown(next);
        if (std::find(theirs.begin(), theirs.end(), subsong) != theirs.end()) return std::nullopt;
        theirs.insert(d < 0 ? theirs.end() : theirs.begin(), subsong);
        l[size_t(next)] = entryText(file, theirs);
        mine.erase(mine.begin() + i);
        if (mine.empty()) l.erase(l.begin() + entry);
        else l[size_t(entry)] = entryText(file, mine);
        return l;
    }
    if (alone) {  // its entry, its title and that subsong, past the neighbouring one
        std::swap(l[size_t(entry)], l[size_t(next)]);
        return l;
    }
    // Out of its entry: an entry of its own, its file's title and that subsong, at that place.
    mine.erase(mine.begin() + i);
    l[size_t(entry)] = entryText(file, mine);
    l.insert(l.begin() + (d < 0 ? entry : entry + 1), entryText(file, {subsong}));
    return l;
}

std::vector<gemui::MenuItem> PlayerView::fileMenu(int index, int subsong) {
    std::vector<gemui::MenuItem> items;
    if (index < 0 || index >= int(list_.size())) return items;
    const std::string path = list_[size_t(index)];
    const int last = int(list_.size()) - 1;
    const auto add = [&items](const char* label, bool on, std::function<void()> pick) {
        gemui::MenuItem m;
        m.label = label;
        m.disabled = !on;
        m.pick = std::move(pick);
        items.push_back(std::move(m));
    };
    const auto moved = [this, path](int d) {
        std::vector<std::string> l = list_;
        const auto it = std::find(l.begin(), l.end(), path);
        if (it == l.end()) return;
        const int i = int(it - l.begin()), j = i + d;
        if (j < 0 || j >= int(l.size())) return;
        std::swap(l[size_t(i)], l[size_t(j)]);
        replaceList(std::move(l), path);
    };
    add("Play", true, [this, path] {
        if (const auto it = std::find(list_.begin(), list_.end(), path); it != list_.end())
            playEntry(int(it - list_.begin()));
    });
    // After the file playing: moved there (without Random, where the order is drawn), and played first by Next and at
    // the end of the tune.
    add("Play next", index != at_, [this, path] {
        queued_ = path;
        std::vector<std::string> l = list_;
        if (!random_ && at_ >= 0) {
            const std::string playing = l[size_t(at_)];
            l.erase(std::find(l.begin(), l.end(), path));
            l.insert(std::find(l.begin(), l.end(), playing) + 1, path);
        }
        replaceList(std::move(l), path);
    });
    // A favourite, or no longer: the line clicked, a file or a subsong.
    {
        gemui::MenuItem m;
        m.label = "Favourite";
        m.checkable = true;
        m.marked = favourite(index, subsong);
        m.pick = [this, index, subsong] {
            if (const int l = lineOf(index, subsong); l >= 0) toggleFavourite(l);
        };
        items.push_back(std::move(m));
    }
    items.push_back(gemui::MenuItem::separatorItem());
    // Several files selected, the file among them: Move up, Move down and Remove act on all of them.
    const std::vector<int> picked = selectedEntries();
    if (picked.size() > 1 && std::binary_search(picked.begin(), picked.end(), index)) {
        const auto movable = [&picked](int d, int n) {
            for (int e : picked)
                if (const int j = e + d; j >= 0 && j < n && !std::binary_search(picked.begin(), picked.end(), j))
                    return true;
            return false;
        };
        add("Move up", movable(-1, last + 1), [this] { moveEntries(-1); });
        add("Move down", movable(1, last + 1), [this] { moveEntries(1); });
        add("Remove", true, [this] { removeEntries(); });
    } else if (subsong > 0) {
        // A subsong's line: that subsong alone (Indus, 12/11/2026 00:58).
        const auto movedSub = [this, path, subsong](int d) {
            const auto it = std::find(list_.begin(), list_.end(), path);
            if (it == list_.end()) return;
            const std::optional<std::vector<std::string>> l = subsongMoved(int(it - list_.begin()), subsong, d);
            if (!l) return;
            const std::string file = filePath(path);
            // The subsongs removed of an entry rewritten are left out of its new text: forgotten with its old one.
            Removed removed = removed_;
            for (auto r = removed.begin(); r != removed.end();)
                r = std::find(l->begin(), l->end(), r->first) == l->end() ? removed.erase(r) : std::next(r);
            replaceList(*l, std::string(), &removed);
            // The subsong's line selected, in the entry that holds it now.
            for (int e = 0; e < int(list_.size()); ++e)
                if (filePath(list_[size_t(e)]) == file && !entrySubsongs(list_[size_t(e)]).empty() &&
                    listed(list_[size_t(e)], subsong) && lineOf(e, subsong) >= 0) {
                    box_.setSelected(lineOf(e, subsong));
                    break;
                }
        };
        add("Move up", subsongMoved(index, subsong, -1).has_value(), [movedSub] { movedSub(-1); });
        add("Move down", subsongMoved(index, subsong, 1).has_value(), [movedSub] { movedSub(1); });
        const bool among = std::binary_search(picked.begin(), picked.end(), index);
        add("Remove", true, [this, path, among] {
            if (among) {
                removeEntries();
                return;
            }
            std::vector<std::string> l = list_;
            l.erase(std::remove(l.begin(), l.end(), path), l.end());
            replaceList(std::move(l), std::string());
        });
    } else {
        add("Move up", index > 0, [moved] { moved(-1); });
        add("Move down", index < last, [moved] { moved(1); });
        // The lines selected of the file (its own, or subsongs of it: those alone), else the file.
        const bool among = std::binary_search(picked.begin(), picked.end(), index);
        add("Remove", true, [this, path, among] {
            if (among) {
                removeEntries();
                return;
            }
            std::vector<std::string> l = list_;
            l.erase(std::remove(l.begin(), l.end(), path), l.end());
            replaceList(std::move(l), std::string());
        });
    }
    items.push_back(gemui::MenuItem::separatorItem());
    // Sorted or cleaned, the file clicked selected, or the files selected still selected.
    const std::string keepMany = picked.size() > 1 ? std::string() : path;
    // Sort by (Indus, 05/11/2026 09:15): the file name, the author, the title (a file's name without one) or the
    // length, those without one at the end, in the order they were in.
    gemui::MenuItem sortBy;
    sortBy.label = "Sort by";
    sortBy.disabled = last <= 0;
    for (int key = -1; key < 6; ++key) {
        gemui::MenuItem m;
        m.checkable = true;  // the sort of the list ticked
        m.marked = key == lastSort_;
        if (key < 0) {  // None (Indus, 23/12/2026 16:12-16:15): the order added, a line after it
            m.label = "None";
            m.tip = "The files in the order they were added (with Reverse order: the newest first)";
            m.pick = [this, keepMany] { sortList(-1, keepMany); };
            sortBy.sub.push_back(std::move(m));
            sortBy.sub.push_back(gemui::MenuItem::separatorItem());
            continue;
        }
        m.label = key == 0   ? "File name"
                  : key == 1 ? "Author"
                  : key == 2 ? "Title"
                  : key == 3 ? "Duration"
                  : key == 4 ? "Duration (subsongs)"  // each subsong a title of its own
                             : "Favourites";          // favourites first
        m.pick = [this, keepMany, key] { sortList(key, keepMany); };
        sortBy.sub.push_back(std::move(m));
    }
    // Reverse order (Indus, 07/11/2026 05:28): Z to A, the longest first; the list sorted again by the last key.
    sortBy.sub.push_back(gemui::MenuItem::separatorItem());
    {
        gemui::MenuItem m;
        m.label = "Reverse order";
        m.checkable = true;
        const bool reverse = m_.host_.prefOn("playerSortReverse", false);
        m.marked = reverse;
        m.pick = [this, keepMany, reverse] {
            m_.host_.setPreference("playerSortReverse", reverse ? "0" : "1");
            if (lastSort_ >= -1) sortList(lastSort_, keepMany);  // None too; not a list sorted by none
        };
        sortBy.sub.push_back(std::move(m));
    }
    items.push_back(std::move(sortBy));
    add("Remove missing files", true, [this, keepMany] {
        std::vector<std::string> l;
        for (const std::string& p : list_)
            if (m_.host_.fileExists(filePath(p))) l.push_back(p);
        replaceList(std::move(l), keepMany);
    });
    add("Show in folder", true, [this, path] { m_.host_.revealFile(filePath(path)); });
    add("Information...", true, [this, index, subsong] { showInfo(index, subsong); });
    return items;
}

bool PlayerView::spectrumShown(const Host& host) { return host.prefOn("playerSpectrum", false); }

double PlayerView::placeScope(Scope& scope, bool shown, double x, double y, double w) {
    if (panel_.mini()) shown = false;  // Mini: neither
    const bool spec = active_ && spectrumShown(m_.host_) && !panel_.mini();
    scope.setVisible(shown);
    spectrum_.setVisible(spec);
    if (!shown && !spec) return y;
    y += 12;
    const auto [left, right] = columnEdges();
    if (shown && spec) {
        scope.place({x, y, double(left) - x, 90});
        scope.setSplitEdges(0, 0);  // the halves of its own canvas
        spectrum_.setBox({double(right), y, x + w - double(right), 90});
    } else if (shown) {
        scope.place({x, y, w, 90});
        // The two frames under the columns above.
        scope.setSplitEdges(left - int(std::lround(x)), right - int(std::lround(x)));
    } else {
        spectrum_.setBox({x, y, w, 90});
    }
    return y + 90;
}

// Two columns: PLAYER then EXPORT at the left, VOICES then PLAYLIST at the right, the playlist's frame stretched to
// the bottom of EXPORT; the rows of the listening tools inside them.
// Options > View (Indus, 24/12/2026 09:46, mock-up E): Normal, Compact, Mini, the one shown checked; ^1 to ^3
// in STYM2149 Player.
gemui::MenuItem PlayerView::viewMenu(const char* label, bool keys) {
    gemui::MenuItem view;
    view.label = label;
    const char* names[] = {"Normal", "Compact", "Mini"};
    for (int k = 0; k < 3; ++k) {
        gemui::MenuItem m;
        m.label = names[k];
        if (keys) m.key = "^" + std::to_string(k + 1);
        m.pick = [this, k] { setViewOf(k); };
        view.sub.push_back(std::move(m));
    }
    view.subMarks = true;
    view.subCur = PlayerPanel::viewOf(m_.host_);
    return view;
}

double PlayerView::layout(double x, double y, double w) {
    // Mini (Indus, 24/12/2026 09:46-09:52, mock-up E): the panel's two lines alone; the rest shown again when
    // it ends, then placed below.
    const bool mini = active_ && PlayerPanel::viewOf(m_.host_) == 2;
    if (mini != panel_.mini()) {
        if (!mini && active_)
            for (gemui::Widget* v : widgets()) v->setVisible(true);
        panel_.setMini(mini);
    }
    if (mini) {
        for (gemui::Widget* v : widgets()) v->setVisible(false);
        panel_.setContentWidth(w);
        const double bottom = panel_.layoutMini(x, y, w);
        // The small Random of PLAYLIST after the subsong row (Indus, 25/12/2026 10:43).
        const gemui::Rect r = panel_.miniRandomBox();
        randomBtn_.setBox({double(r.x), double(r.y), double(r.w), double(r.h)});
        randomBtn_.setVisible(true);
        return bottom;
    }
    const double lw = std::floor((w - kGapY) / 2), rw = w - kGapY - lw, rx = x + lw + kGapY;
    // PLAYER: the panel's rows; EXPORT under it.
    panel_.setContentWidth(lw - 2 * kFramePad);
    const double panelBottom = panel_.layoutPlayer(x + kFramePad, y + kLegend, lw - 2 * kFramePad);
    const double rowH = add_.naturalHeight();  // the text buttons'; the icons are centred in it
    const double playerBottom = panelBottom + kFramePad;  // the A-B loop in the panel
    playerFs_.setBox({x, y, lw, playerBottom - y});
    const double left = panel_.layoutExport(x, playerBottom + kGapY, lw);
    // VOICES, then PLAYLIST down to the bottom of EXPORT (12 lines at least).
    // Taller with the STE's DMA row.
    meters_.setBox({rx + kFramePad, y + kLegend, rw - 2 * kFramePad, double(meters_.height())});
    const double fh = std::max(16, fadeBtn_.naturalHeight());
    const double lx = rx + kFramePad, right = rx + rw - kFramePad;
    // Multi-PSG: < and > of the PSG chooser; no stereo row in Multi-PSG nor 16 to 64 channels, whose
    // tracks have their own panning (Indus, 27/11/2026 15:54).
    const bool stereoRow = !meters_.psgMode() && !meters_.studio();
    for (gemui::Button* b : {&psgPrev_, &psgNext_}) {
        const Rect a = b == &psgPrev_ ? meters_.prevRect() : meters_.nextRect();
        b->setBox({double(a.x), double(a.y), double(a.w), double(a.h)});
        b->setVisible(active_ && meters_.psgMode());
    }
    for (gemui::Widget* sw : std::initializer_list<gemui::Widget*>{&stereoLab_, &stereoBtn_, &widthSl_, &widthv_})
        sw->setVisible(active_ && stereoRow);
    // The stereo width under the voices: its label, the pop-up of the layout, the slider and its value.
    {
        const double sy = y + kLegend + meters_.height() + 8, cy = sy + std::floor((fh - 16) / 2);
        const double vw = gemui::Label("100 %").naturalWidth();
        double bw = 0;
        for (const char* t : kStereoNames) bw = std::max(bw, stereoBtn_.widthFor(t));
        stereoLab_.setBox({lx, cy, stereoLab_.naturalWidth(), 16});
        const double bx0 = lx + stereoLab_.naturalWidth() + 8;
        stereoBtn_.setBox({bx0, sy, bw, fh});
        widthSl_.setBox({bx0 + bw + 8, cy, right - vw - 8 - (bx0 + bw + 8), 16});
        widthv_.setBox({right - vw, cy, vw, 16});
    }
    const double voicesBottom = y + kLegend + meters_.height() + (stereoRow ? 8 + fh : 0) + kFramePad;
    voicesFs_.setBox({rx, y, rw, voicesBottom - y});
    const double ly = voicesBottom + kGapY;
    // Cross-fade: its slider over the buttons, its value at the right; at its left the pop-up menu of the fade,
    // as wide as its longest choice, the slider and the value centred on its height; the sleep timer at the
    // right.
    const double bottom =
        std::max(left, ly + kLegend + fh + 8 + 12 * PlaylistBox::kLine + 4 + 8 + fh + 8 + rowH + kFramePad);
    const double buttonsY = bottom - kFramePad - rowH;
    const double xy = buttonsY - 8 - fh, vw = gemui::Label("10 s").naturalWidth();
    double labW = 0;
    for (const char* t : kFadeModes) labW = std::max(labW, fadeBtn_.widthFor(t));
    const double sw = std::max(sleepBtn_.widthFor("Sleep 720:00"), sleepBtn_.widthFor("Sleep 99 left"));
    const double sy = xy + std::floor((fh - 16) / 2);
    fadeBtn_.setBox({lx, xy, labW, fh});
    sleepBtn_.setBox({right - sw, xy, sw, fh});
    xfadeSl_.setBox({lx + labW + 8, sy, right - sw - 12 - vw - 8 - (lx + labW + 8), 16});
    xfadev_.setBox({right - sw - 12 - vw, sy, vw, 16});
    // The search over the list: its label, the field, Favourites only at its right.
    {
        const double fy = ly + kLegend, cy = fy + std::floor((fh - 16) / 2);
        const double fw = favBtn_.naturalWidth();
        searchLab_.setBox({lx, cy, searchLab_.naturalWidth(), 16});
        const double fx = lx + searchLab_.naturalWidth() + 8;
        searchField_.setBox({fx, cy, right - fw - 8 - fx, 16});
        favBtn_.setBox({right - fw, fy, fw, fh});
    }
    box_.place({rx + kFramePad, ly + kLegend + fh + 8, rw - 2 * kFramePad, xy - 8 - (ly + kLegend + fh + 8)});
    // The gaps narrowed from 6 down to 2 px when a translation makes Add, Playlist and Clear too wide for the row
    // ("Aggiungi").
    // Then the padding of the three text buttons cut, a pixel a side at a time ("Aggiungi" in 8x16).
    auto usedWidth = [&] {
        double u = 0;
        for (const Button* b : {&listPlay_, &prev_, &next_, &randomBtn_, &repeatBtn_, &clear_, &fileBtn_, &add_})
            u += b->naturalWidth();
        return u;
    };
    for (Button* b : {&clear_, &fileBtn_, &add_}) b->setPadCut(0);
    double used = usedWidth();
    for (int cut = 1; cut <= 6 && rw - 2 * kFramePad - used < 7 * 2; ++cut) {
        for (Button* b : {&clear_, &fileBtn_, &add_}) b->setPadCut(cut);
        used = usedWidth();
    }
    const double room = rw - 2 * kFramePad - used;
    const double gap = room >= 7 * 6 ? 6.0 : std::clamp(std::floor(room / 7), 2.0, 6.0);
    double bx = rx + kFramePad;
    for (Button* b : {&listPlay_, &prev_, &next_, &randomBtn_, &repeatBtn_}) {
        b->setBox({bx, buttonsY, b->naturalWidth(), rowH});
        bx += b->naturalWidth() + gap;
    }
    double ex = rx + rw - kFramePad;
    for (Button* b : {&clear_, &fileBtn_, &add_}) {
        ex -= b->naturalWidth();
        b->setBox({ex, buttonsY, b->naturalWidth(), rowH});
        ex -= gap;
    }
    listFs_.setBox({rx, ly, rw, bottom - ly});
    panel_.stretchExport(bottom);  // EXPORT down to the bottom of PLAYLIST
    return bottom;
}

std::optional<Rect> PlayerView::rectOf(std::string_view id) const {
    if (!active_) return std::nullopt;
    // Mini: its parts alone.
    if (panel_.mini()) {
        static constexpr std::string_view kMini[] = {"pvName",   "pvPause",  "pvPrevFile",  "pvBegin",  "pvNextFile",
                                                     "pvLoop",   "pvPos",    "pvSeek",      "pvSubPrev", "pvSubNext",
                                                     "pvVolume", "pvVolumeValue", "pvNextLine", "pvListRandom", "pvListPos"};
        if (std::find(std::begin(kMini), std::end(kMini), id) == std::end(kMini)) return std::nullopt;
    }
    // The stereo row, hidden in Multi-PSG and 16 to 64 channels.
    if ((id == "pvStereo" || id == "pvWidth" || id == "pvWidthValue") && !stereoBtn_.visible()) return std::nullopt;
    if (id == "pvPlayer") return playerFs_.bounds();
    if (id == "pvVoices") return voicesFs_.bounds();
    if (id == "pvList") return listFs_.bounds();
    if (id == "pvMeters") return meters_.bounds();
    // the PSG chooser's < and > (Multi-PSG only).
    if (id == "pvPsgPrev" || id == "pvPsgNext") {
        const Button& b = id == "pvPsgPrev" ? psgPrev_ : psgNext_;
        if (!b.visible()) return std::nullopt;
        return b.bounds();
    }
    if (id == "pvListBox") return box_.bounds();
    if (id == "pvListPlay") return listPlay_.bounds();
    if (id == "pvListPrev") return prev_.bounds();
    if (id == "pvListNext") return next_.bounds();
    if (id == "pvListRandom") return randomBtn_.bounds();
    if (id == "pvListAdd") return add_.bounds();
    if (id == "pvListFile") return fileBtn_.bounds();
    if (id == "pvXfade") return xfadeSl_.bounds();
    if (id == "pvFadeMode") return fadeBtn_.bounds();  // Cross-fade or Fade out/in
    if (id == "pvXfadeValue") return xfadev_.bounds();  // typed
    if (id == "pvListClear") return clear_.bounds();
    // the listening tools
    if (id == "pvStereo") return stereoBtn_.bounds();
    if (id == "pvWidth") return widthSl_.bounds();
    if (id == "pvWidthValue") return widthv_.bounds();
    if (id == "pvSearch") return searchField_.bounds();
    if (id == "pvFavOnly") return favBtn_.bounds();
    if (id == "pvRepeat") return repeatBtn_.bounds();
    if (id == "pvSleep") return sleepBtn_.bounds();
    if (id.substr(0, 11) == "pvVoiceMute" || id.substr(0, 11) == "pvVoiceSolo") {
        const std::optional<double> n = gemui::typedNumber(std::string(id.substr(11)));
        if (!n || *n < 0 || *n > 3 || !meters_.tracks().empty() || (*n == 3 && !meters_.dmaRow())) return std::nullopt;
        return meters_.muteRect(int(*n), id.substr(7, 4) == "Solo");
    }
    if (id.substr(0, 6) == "pvStar") {
        const std::optional<double> n = gemui::typedNumber(std::string(id.substr(6)));
        return n ? box_.starRect(int(*n)) : std::nullopt;
    }
    if (id.substr(0, 7) == "pvLoops" && id.size() > 7) {  // "pvLoops" alone, the export's
        const std::optional<double> n = gemui::typedNumber(std::string(id.substr(7)));
        return n ? box_.loopsRect(int(*n)) : std::nullopt;
    }
    if (id.substr(0, 5) == "pvRow") {
        const std::optional<double> n = gemui::typedNumber(std::string(id.substr(5)));
        return n ? box_.rowRect(int(*n)) : std::nullopt;
    }
    if (id.substr(0, 2) != "pv") return std::nullopt;
    return panel_.rectOf(id.substr(2));
}

}  // namespace stym::pluginui
