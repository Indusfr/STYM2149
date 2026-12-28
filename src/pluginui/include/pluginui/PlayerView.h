// STYM2149 — pluginui: the Player view of the main window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A third view next to Synth and Studio (Indus, 04/11/2026 08:19: « en plus de Studio et Synth, d'ajouter un mode
// Player ? », card of 08:21, with a playlist): the main window plays tunes instead of showing the
// instrument. In the place of the tabs and of the instrument's frames: PLAYER (the controls of the YM/MOD PLAYER
// window, larger: PlayerPanel), EXPORT (its export's options, always shown), VOICES (the three voices of the chip
// played: level, tone, noise and envelope, period and note; the noise and envelope periods) and PLAYLIST (files added
// by Add..., several at a time or every one of a folder, or dropped on the window; a double click plays one,
// Previous and Next step through them, and a tune that ends without Loop goes on to the next; Random plays them in a
// random order, each once). The oscilloscope and the register monitor stay under them and follow the player;
// the keyboard is not shown. The project is left as it is.
// The same view also fills the STYM2149 Player application's window (PlayerWindow): both hold it through PlayerHost.
// Everything here runs on the message thread; files are read through the Host, lengths are measured on a
// BackgroundJob (measure_) and Record all renders on the export worker.
#pragma once
#include <array>
#include <functional>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Controls.h"
#include "gemui/Menu.h"
#include "gemui/Scroll.h"
#include "pluginui/BackgroundJob.h"
#include "pluginui/Host.h"
#include "pluginui/MasteringPanel.h"
#include "pluginui/PlayerPanel.h"
#include "pluginui/TuneInfo.h"
#include "pluginui/Widgets.h"
#include "plugincore/EngineStatus.h"

namespace stym::pluginui {

class PlayerHost;

// The three voices of the chip played, from its registers: a row each (A, B, C) with its level in 15 cells (the
// envelope's mode hatched), T, N and E lit when the voice plays its tone, its noise or the envelope, its tone period
// and the note nearest to it; under them the noise period and the envelope's period and shape.
class VoiceMeters : public gemui::Widget {
public:
    static constexpr int kRow = 24, kHeight = 3 * kRow + 16;  // px: a voice's row; the three rows and the foot line
    // On the STE (Indus, 11/11/2026 05:24): a fourth row, DMA, the level of the DMA sound in the 15 cells of
    // a DMA track (3 dB each), the voices' cells moved right to leave room for its name; not with a module's DMA tracks.
    void setDma(bool ste, float level);  // level: 0 to 1, 1 a sample at full scale (Host::YmPlayer::dmaLevel)
    bool dmaRow() const noexcept { return ste_ && tracks_.empty() && !studio(); }
    float dmaLevel() const noexcept { return dmaLevel_; }
    int height() const noexcept {
        if (studio()) return kStudioHeight;
        if (psgMode()) return kPsgTop + (dmaRow() ? kHeight + kRow : kHeight) + kPsgFoot;
        return dmaRow() ? kHeight + kRow : kHeight;
    }

    // ---- Multi-PSG (Indus, 27/11/2026): one PSG at a time, chosen with < and > (buttons of PlayerView at
    // prevRect and nextRect) or a click in the strip of every voice above its rows. The strip: a bar per channel A, B
    // and C of each PSG (and its DMA on an STE), ten segments coloured as the LEDs, under each of A, B and C four marks
    // T, N, E and D (a Digidrum mixed in the channel); the PSG shown framed. Its rows as those of Authentic 3ch, named
    // A3, B3, C3 (and DMA). (Indus, 27/11/2026 23:24): the chooser "PSG < 1 / 4 >" at the bottom right, on the
    // line of Noise, Env and Shape; each PSG's number in 6x6 over its bars; the marks named T, N, E and D in 6x6 at
    // the left of the strip, kMarkH thick and kMarkPitch apart as those of 16 to 64 channels.
    static constexpr int kPsgTop = 68;   // the numbers (12), the strip (22), the frame's gap (4), the marks (24), 6
    static constexpr int kPsgFoot = 4;   // the chooser's 20 px buttons over the 16 px foot line
    // Every PSG of the project (Host::YmPlayer::psgs); fewer than two: the rows of one chip, as before.
    void setPsgs(std::vector<Host::YmPlayer::Psg> psgs);
    bool psgMode() const noexcept { return psgs_.size() > 1 && tracks_.empty() && !studio(); }
    int psgCount() const noexcept { return int(psgs_.size()); }
    // The registers the rows show (the PSG chosen's in Multi-PSG) and whether it is an STE: the register monitor
    // follows them.
    const std::array<uint8_t, 14>& shownRegs() const noexcept { return regs_; }
    bool shownSte() const noexcept { return psgMode() ? ste_ : false; }
    void setPsg(int k);  // the PSG shown, clamped
    int psg() const noexcept { return psg_; }
    std::function<void(int psg)> onPsg;  // a click in the strip
    gemui::Rect prevRect() const noexcept;  // where PlayerView puts its < and > buttons
    gemui::Rect nextRect() const noexcept;
    std::string psgText() const;  // "3 / 16"
    gemui::Rect stripRect(int k) const noexcept;  // the bars of PSG k in the strip (tests)
    // The cells of a voice of PSG k (as voiceCells; -1 the envelope's mode; v 3 its DMA, as the DMA row) and the
    // strip's segments they light (0 to 10); its marks "TNED" ('-' off) and its tooltip ("B3 : TN-- C#5").
    int psgCells(int k, int v) const;
    static int stripSegments(int cells) noexcept { return cells < 0 ? 10 : (cells * 10 + 7) / 15; }
    std::string psgMarks(int k, int v) const;
    std::string psgTip(int k, int v) const;
    int stripAt(gemui::Point p, int* voice = nullptr) const noexcept;  // the PSG under p in the strip, -1 none

    // ---- 16 to 64 channels (Indus, 27/11/2026): a meter per track, as the Mixer's (-48 to 0 dB, a held
    // peak falling by half a height a second, red at full scale); a stereo DMA track its L and R side by side in its
    // place (16 and 32 channels) or over two places (48 and 64); under each, three marks T, N and E of what the track
    // plays now (one, D, for a sample), then its number. A click mutes a track, a right click solos it.
    // four rows T, N, E and D, 5 px thick, 6 px apart, named in 6x6 in a column at the left.
    static constexpr int kMarkH = 5, kMarkPitch = 6, kLabelW = 8;
    static constexpr int kStudioHeight = 84 + 2 + 4 * kMarkPitch + 12, kMeterH = 84;
    void setStudio(int tracks, uint64_t stereo);  // tracks: 0, none (the other layouts)
    bool studio() const noexcept { return studioTracks_ > 0; }
    int studioTracks() const noexcept { return studioTracks_; }
    // The peaks of the tracks (EngineStatus::peak and peakR, 1 = full scale) and the publication's serial.
    void setPeaks(const std::array<float, plugin::kTracks>& peak, const std::array<float, plugin::kTracks>& peakR,
                  uint64_t serial);
    double meterFill(int track, bool right = false) const noexcept;  // 0 to 100 (tests)
    gemui::Rect meterRect(int track, bool right = false) const noexcept;  // the meter of a track (or its R side)
    int trackAt(gemui::Point p) const noexcept;  // the track under p, -1 none
    // The tracks muted and soloed (bit t), shown on their meters; a click calls onTrackMute.
    void setTrackMutes(uint64_t mute, uint64_t solo);
    std::function<void(int track, bool solo)> onTrackMute;
    // What each track plays now (Host::YmPlayer::now): its marks "TNED" ('-' off, "" nothing) and its tooltip
    // ("3 : INS 07 Chip Voice  TN--  C#4"; a sample alone without its marks).
    void setNow(std::vector<ymengine::Engine::TrackNow> now);
    std::string trackMarks(int track) const;
    std::string trackTip(int track) const;
    std::string tipAt(gemui::Point p) const override;
    // `playing` false: every level at 0 (Indus, 05/11/2026 20:28); `channels`: what each channel sounds
    // (Host::YmPlayer::channels).
    // `digi`: the channels playing a sample (Host::YmPlayer::digi). regs: R0 to R13 of the chip played;
    // clockHz: its clock, for the notes; loaded: something is in the player (otherwise every row shows "-").
    void setState(const std::array<uint8_t, 14>& regs, double clockHz, bool loaded, bool playing = true,
                  const std::array<float, 3>& channels = {}, uint8_t digi = 0);
    // A voice that plays a Digidrum (Indus, 12/11/2026 03:05-03:06): its D lit after T, N and E, and its level,
    // what it sounds (as a voice with its tone and noise off), in vertical stripes. Not in the envelope's mode.
    bool digiShown(int voice) const noexcept;
    void setNoteNames(const std::array<std::string, 12>& names);  // Settings > Note names, from C
    // Text of a voice's row after its cells (tests): "TN- $01C0 C#4", "---" flags when off.
    std::string voiceText(int voice) const;
    // The cells a voice's level lights (0 to 15; -1: the envelope's mode, hatched). A voice at period $0000 without
    // noise nor envelope plays no tone: none (Indus, 05/11/2026 14:08). A voice with its tone and noise off
    // sounds only as its volume moves (samples played through it, a module on the ST): the cells of what it
    // sounds, the volume whose level is the nearest under it. Stopped: none.
    int voiceCells(int voice) const;
    // The line under the rows: "Noise $1F  Env $0190  Shape $8" (R6, R11-R12, R13), dashes when nothing is loaded.
    std::string footText() const;
    // The voice the register monitor shows (Indus, 05/11/2026 10:51), its letter in reverse video; a click on a
    // voice's row calls onPick with it (0 A, 1 B, 2 C).
    void setChosen(int voice);
    int chosen() const noexcept { return chosen_; }
    // Its letter in reverse video only while the register monitor shows (Indus, 05/11/2026 20:51).
    void setChosenShown(bool shown);
    bool chosenShown() const noexcept { return chosenShown_; }
    std::function<void(int voice)> onPick;  // set by PlayerView: the register monitor follows that voice
    // The DMA row's name in reverse video while the oscilloscope shows the DMA sound alone (Indus, 12/11/2026 00:50);
    // a click on the DMA row (its name or its cells) calls onDma.
    void setDmaChosen(bool on);
    bool dmaChosen() const noexcept { return dmaChosen_; }
    std::function<void()> onDma;
    // Mute and solo of a voice (Indus, 16/11/2026 22:59): M and S at the right of the rows of A, B, C and DMA,
    // in reverse video while on (bit v: voice v, 3 the DMA row); a click on one of them, or Ctrl+click (mute) and
    // Alt+click (solo) on the row, calls onMute. Not with a module's DMA tracks.
    void setMutes(uint8_t mute, uint8_t solo);
    uint8_t muted() const noexcept { return mute_; }
    uint8_t soloed() const noexcept { return solo_; }
    std::function<void(int voice, bool solo)> onMute;
    gemui::Rect muteRect(int voice, bool solo) const noexcept;  // the M (solo false) or S button of a row (tests)
    // The DMA tracks of a module played on the STE (Indus, 05/11/2026 10:56), shown instead of the three
    // voices: a row each, eight to a column, with its number, its level in 15 cells (3 dB each, as the steps of a
    // voice's volume), the sample it plays, its note and, in one column, the sample's name. Empty: the voices.
    void setTracks(std::vector<Host::YmPlayer::DmaTrack> tracks);
    const std::vector<Host::YmPlayer::DmaTrack>& tracks() const noexcept { return tracks_; }
    // Tests: a track's row as text, "5 03 C#4 Bass" ("5 -- ---" silent), and the cells its level lights.
    std::string trackText(int row) const;
    static int trackCells(float level) noexcept;  // level 0 to 1 → 0 to 15 cells, 3 dB a cell
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void paint(gemui::Painter& p) override;

private:
    void paintTracks(gemui::Painter& p);  // the rows of setTracks, in place of the voices
    void paintStrip(gemui::Painter& p);   // Multi-PSG: the chooser's text and the strip
    void paintStudio(gemui::Painter& p);  // 16 to 64 channels: the meters
    void showPsg();                       // regs_, channels_, digi_, clock_ and the DMA row from psgs_[psg_]
    int rowsTop() const noexcept { return psgMode() ? kPsgTop : 0; }  // the rows of the voices start here
    int nameShift() const noexcept { return dmaRow() || psgMode() ? 16 : 0; }  // the cells after a wider name
    std::vector<ymengine::Engine::TrackNow> now_;
    std::vector<Host::YmPlayer::Psg> psgs_;
    int psg_ = 0;
    // What the strip shows of each voice A, B and C of each PSG (cells, marks "TNED", Digidrum, note), worked out
    // once after psgs_, loaded_, playing_ or the note names change rather than at each paint.
    struct StripVoice {
        int cells = 0;
        std::string marks = "----", note;
        bool digi = false;
    };
    const StripVoice& stripVoice(int k, int v) const;
    mutable std::vector<std::array<StripVoice, 3>> strip_;
    mutable bool stripDirty_ = true;
    int studioTracks_ = 0;
    uint64_t stereo_ = 0, trackMute_ = 0, trackSolo_ = 0;
    std::array<double, plugin::kTracks> fill_{}, fillR_{}, hold_{}, holdR_{};
    std::array<bool, plugin::kTracks> clip_{}, clipR_{};
    // A track's place: left edge, width, the width of L in stereo (0: mono), over two places (48 and 64 channels).
    struct Place { int x = 0, w = 0, split = 0; bool two = false; };
    const std::vector<Place>& places() const;  // worked out again only when the box, tracks or stereo change
    mutable std::vector<Place> places_;
    mutable std::array<int, 5> placesKey_{-1, -1, -1, -1, -1};  // x, y, w, h and tracks of places_
    mutable uint64_t placesStereo_ = 0;
    uint64_t serial_ = 0;
    std::string noteName(int note) const;  // "C#4" with the chosen names
    std::vector<Host::YmPlayer::DmaTrack> tracks_;
    // setState: the registers, what channels A, B and C sound, the channels playing a sample (bit c), the
    // chip's clock in Hz.
    std::array<uint8_t, 14> regs_{};
    std::array<float, 3> channels_{};
    uint8_t digi_ = 0;  // channels playing a Digidrum, bit c
    double clock_ = 2000000;
    bool loaded_ = false, playing_ = true;
    std::array<std::string, 12> names_{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    int chosen_ = 0;  // setChosen: 0 A, 1 B, 2 C
    bool chosenShown_ = true;
    bool ste_ = false;     // setDma
    float dmaLevel_ = 0;
    bool dmaChosen_ = false;  // the oscilloscope shows the DMA sound alone
    uint8_t mute_ = 0, solo_ = 0;  // setMutes: bit v voice v, bit 3 the DMA row
};

// The files of the playlist, one per line in the 8×8 font: the one selected in reverse video, the one playing marked
// by a triangle at its left. A click selects a file, a double click plays it; the wheel and the scroll bar at
// its right move through a long list. The subsongs of a file on lines of their own under its name, shifted to the
// right, and the length of each line in a column at the right.
class PlaylistBox : public gemui::Widget {
public:
    static constexpr double kLine = 12;  // px between two lines
    static constexpr int kShift = 16;  // a subsong's line, shifted
    // Its scroll bar half a GEM bar wide (Indus, 23/12/2026 07:41, 👍 on 14 px: the narrow bar of the Session's
    // Song column).
    static constexpr int kBarW = 14;
    PlaylistBox();
    // A line each: its text (a file's name or its tags, raw; a subsong's name, raw, or "Subsong 2", translated when
    // `translated`), its length ("": none), shifted or not (a subsong's line).
    void setItems(std::vector<std::string> names, std::vector<std::string> times = {}, std::vector<bool> shifted = {},
                  std::vector<bool> translated = {});
    const std::vector<std::string>& items() const noexcept { return items_; }
    const std::vector<std::string>& times() const noexcept { return times_; }
    bool shifted(int index) const noexcept {
        return index >= 0 && index < int(shifted_.size()) && shifted_[size_t(index)];
    }
    // The line playing, -1: none, framed; scrolled into view when `follow` (another line plays). The selection does
    // not follow it.
    void setCurrent(int index, bool follow = true);
    int current() const noexcept { return current_; }
    // Several lines selected (Indus, 05/11/2026 05:12), as in Windows: a click selects its line alone, Ctrl+click
    // adds it to the selection or takes it away, Shift+click selects the lines from the anchor (the line last clicked
    // without Shift) to it in the place of the others, Ctrl+Shift+click adds them; a right click on a line selected
    // keeps the selection. selected() is the line last clicked or reached with the keys (the focus). A file's line
    // selected or taken away, the lines of its subsongs shown under it with it; a subsong taken away, its file's line
    // too (Indus, 05/11/2026 09:08).
    void setSelected(int index);  // that line alone, the anchor; -1: none; scrolled into view
    int selected() const noexcept { return selected_; }
    void select(int index, bool ctrl, bool shift);  // as a click with those keys; scrolled into view
    void setSelection(const std::vector<int>& lines, int focus, int anchor);  // focus and anchor: -1, none
    std::vector<int> selection() const;  // the lines selected, from the top
    bool isSelected(int index) const noexcept {
        return index >= 0 && index < int(marked_.size()) && marked_[size_t(index)];
    }
    int anchor() const noexcept { return anchor_; }
    int rows() const noexcept;  // lines the box shows at its height (1 at least)
    int first() const noexcept { return first_; }  // the line at the top, scrolled
    void place(const gemui::Box& b);  // its box and its scroll bar's, the scroll clamped again
    std::optional<gemui::Rect> rowRect(int index) const;  // shown rows only
    // The line of a file of several subsongs (Indus, 05/11/2026 05:18): a triangle before its name, pointing
    // right when they are hidden, down when they are shown; a click on it calls onFold. The line playing has a frame
    // (in the place of the triangle), solid.
    enum class Fold : uint8_t { None, Open, Folded };
    void setFolds(std::vector<Fold> folds);  // a line each, after setItems
    Fold foldOf(int index) const noexcept {
        return index >= 0 && index < int(folds_.size()) ? folds_[size_t(index)] : Fold::None;
    }
    std::function<void(int index)> onFold;
    std::function<void(int index)> onPick;  // double click
    // Favourites (Indus, 16/11/2026 22:59): a star before the length of a line (a line each, after setItems);
    // a click on its place, starred or not, calls onStar.
    void setStars(std::vector<bool> stars);
    bool starred(int index) const noexcept {
        return index >= 0 && index < int(stars_.size()) && stars_[size_t(index)];
    }
    std::optional<gemui::Rect> starRect(int index) const;  // shown rows only
    std::function<void(int index)> onStar;
    // Loops (Indus, 23/12/2026 07:34): a column at the right of the lengths, a line each ("x2", "x∞", "": none);
    // `own` in ink, the others grey (as Per title), all grey when `on` is false (Loop off); a click on a line's calls
    // onLoops with its cell.
    void setLoops(std::vector<std::string> loops, std::vector<bool> own, bool on);
    const std::vector<std::string>& loops() const noexcept { return loops_; }
    bool loopOwn(int index) const noexcept {
        return index >= 0 && index < int(loopOwn_.size()) && loopOwn_[size_t(index)];
    }
    bool loopsOn() const noexcept { return loopsOn_; }
    std::optional<gemui::Rect> loopsRect(int index) const;  // shown rows only
    std::function<void(int index, const gemui::Box& cell)> onLoops;
    std::string tipAt(gemui::Point p) const override;
    // Lines dragged out of the box: pressed on a line, the pointer taken past the box's edge.
    std::function<void()> onDragOut;
    void mouseDrag(const gemui::MouseEvent& e) override;
    void mouseUp(const gemui::MouseEvent& e) override;
    // Right click on a file: it is selected, then its menu opens under its row.
    std::function<void(int index, const gemui::Box& row)> onMenu;
    bool acceptsMouse() const noexcept override { return true; }
    void mouseDown(const gemui::MouseEvent& e) override;
    void mouseDoubleClick(const gemui::MouseEvent& e) override;
    bool mouseWheel(const gemui::WheelEvent& e) override;
    void paint(gemui::Painter& p) override;
    void paintOver(gemui::Painter& p) override;  // its frame over the scroll bar's edges

private:
    void scrollTo(int first);  // clamped so that the box is full when it can be
    void reveal(int index);    // scrolled just enough for the line to show
    int rowAt(const gemui::MouseEvent& e) const;  // index of the row under the pointer, -1: none
    bool overTriangle(int index, const gemui::MouseEvent& e) const;  // the pointer on the line's triangle
    int fileLineOf(int index) const;          // a subsong's line: its file's; another line: itself
    void markSubsongs(int index, bool on);    // a file's line: the lines of its subsongs shown
    std::vector<std::string> items_, times_, loops_;
    std::vector<bool> shifted_, translated_, marked_, stars_, loopOwn_;  // a value per line; marked_: selected
    std::vector<Fold> folds_;
    double timeW_ = 0;        // the column of the lengths (setItems)
    double loopW_ = 0;        // the column of the Loops (setLoops), 0: none
    bool loopsOn_ = false;
    bool pressed_ = false;    // a line pressed: a drag may take it out
    int current_ = -1, selected_ = -1, anchor_ = -1, first_ = 0;
    gemui::ScrollBar bar_;
};

// Owned by the window that holds it (PlayerHost: MainWindow, PlayerWindow), which adds its widgets to its frame (addTo).
// The view's whole state: PLAYER (panel_), VOICES (meters_), PLAYLIST (box_ and the list of entries list_, each a path
// or a path with some of its subsongs), with what is known of each file (info_) and the playlist's settings
// (Random, fade, Repeat, favourites...), most of them kept in the user's preferences ("player..." keys).
class PlayerView {
public:
    explicit PlayerView(PlayerHost& main);  // `main` must outlive the view; the playlist is read from the preferences
    ~PlayerView();
    PlayerView(const PlayerView&) = delete;
    PlayerView& operator=(const PlayerView&) = delete;

    void addTo(gemui::Widget& parent);  // adds every widget of the view (and the panel's) as children of `parent`
    // Shown or hidden with the view; shown, the player's state and the playlist are read again.
    void setActive(bool on);
    bool active() const noexcept { return active_; }
    // Message thread, at each tick: the player's state (the panel, the voices) and the end of a tune.
    void poll();
    // Places the frames from (x, y), the window's content being w wide; returns their bottom.
    double layout(double x, double y, double w);
    // The Volume row at the bottom of the main window.
    // Mini: no volume row.
    double layoutVolume(double x, double y, double w) { return panel_.mini() ? y : panel_.layoutVolume(x, y, w); }
    bool mini() const noexcept { return panel_.mini(); }
    bool gapReading() const noexcept { return gapRead_.running(); }  // tests (review of 24/12/2026, O1)
    // Options > View: Normal, Compact or Mini; the View menu, its entries checked by viewOf.
    void setViewOf(int view) { panel_.setViewOf(view); }
    void miniBack() { panel_.miniBack(); }
    gemui::MenuItem viewMenu(const char* label, bool keys);
    // The widgets of the view (the main window leaves them out of what it hides in the view).
    std::vector<gemui::Widget*> widgets();
    bool owns(const gemui::Widget* w);  // w is one of widgets() or of the panel's

    // The playlist: full paths, kept in the settings ("playerList", "playerListAt").
    // Entries: a path, or a path, a tab and some subsongs; see filePath and entrySubsongs.
    const std::vector<std::string>& playlist() const noexcept { return list_; }
    int listAt() const noexcept { return at_; }  // the entry playing or last played, -1: none
    int firstSubsong(int entry) const;                      // the first subsong kept, 1 when none is known
    int nextSubsong(int entry, int after, int count) const; // the next one kept after `after` (of `count`), -1: none
    using Removed = std::map<std::string, std::set<int>>;  // subsongs removed, by file
    // The Loops of the titles (Indus, 23/12/2026 07:34): a title's own passes with Loop (0: ∞) in the place of
    // Per title, by its file's path, or path<TAB>subsong for a subsong of a file of several (favKey).
    using Loops = std::map<std::string, int>;
    // Adds files (those the player can play, by their extension) at the end; `play`: the first one added plays when
    // the player is not playing (a tune that plays goes on); `removed`: the subsongs removed of the files that
    // join the list (a playlist file's); `loops`: their Loops (a playlist file's).
    void addFiles(const std::vector<std::string>& paths, bool play, const Removed* removed = nullptr,
                  const Loops* loops = nullptr);
    // The files the player can play among `paths`, a folder giving those it holds (files dropped) and those of
    // its subfolders (folderFiles), a playlist file its files (`removed`: the subsongs it removes;
    // `loops`: its Loops). `capped`: set when a folder held more than folderFiles takes.
    std::vector<std::string> expand(const std::vector<std::string>& paths, Removed* removed = nullptr,
                                    bool* capped = nullptr, Loops* loops = nullptr) const;
    // A line's Loops: its own passes (0: ∞), -1 as Per title or a file's line of several subsongs; set for the
    // lines given (-1: as Per title again), one undo step. perTitleOf: the passes a title plays with Loop.
    int loopsOf(int line) const;
    void setLoops(const std::vector<int>& lines, int passes);
    int perTitleOf(int entry, int subsong) const;
    void loopsMenu(int line, const gemui::Box& cell);  // a click on a line's Loops
    // A folder's files the player can play, then those of each of its subfolders in turn, by name, down to theirs
    // (Indus, 05/11/2026 16:02): kFolderMaxFiles files and kFolderMaxFolders folders at most (a whole disk
    // chosen stops there); false if it stopped there.
    static constexpr size_t kFolderMaxFiles = 20000, kFolderMaxFolders = 5000;
    static constexpr const char* kFolderCapped = "The folder holds more than 20000 files: the first 20000 were added.";
    bool folderFiles(const std::string& folder, std::vector<std::string>& out) const;
    // Plays entry `index` of the playlist (read, then as File > Play...), the playlist going on after it; from
    // `subsong` (0: its first kept).
    void playEntry(int index, int subsong = 0);
    // Play/Stop of PLAYLIST, before Previous (Indus, 05/11/2026 09:04): the playlist plays, a tune that ends
    // without Loop going on to the next subsong or file; PLAYER's Play plays the tune alone (it stops at its end). Play
    // goes on with the file of the list held where it stopped, else plays the line selected, else the first line (with
    // Random, one at random); Stop stops. Lit, with the Stop icon, while the playlist plays. A double click, Enter,
    // Previous, Next and the file's menu play the playlist too.
    void playList();
    bool listPlaying() const noexcept { return listMode_; }
    bool listPlayStops() const noexcept { return listPlayShown_ == 1; }  // tests: Stop shown
    bool listPlayPressed() const noexcept { return listPlay_.on(); }      // tests
    bool playPressed() const noexcept { return panel_.playPressed(); }  // tests
    // The channel the register monitor shows in the view (Indus, 05/11/2026 10:51): a click on A, B or C in
    // VOICES; kept in the settings ("playerRegVoice"), A by default.
    int regChannel() const noexcept { return regChannel_; }
    void setRegChannel(int channel);
    // The oscilloscope on the DMA sound alone (Indus, 12/11/2026 00:50): a click on VOICES' DMA row turns it on,
    // its name in reverse video, and off again; kept in the settings ("playerScopeDma"). scopeDma(): on, with a DMA row.
    void setScopeDma(bool on);
    bool scopeDma() const noexcept { return scopeDma_ && meters_.dmaRow(); }
    // The oscilloscope fed by the window: the main output, or the DMA sound alone (scopeDma); the spectrum analyser
    // with the main output.
    void feedScope(Scope& scope, const plugin::EngineStatus& t);
    // The spectrum analyser at the right of the oscilloscope (Indus, 16/11/2026 22:59): Options > Spectrum
    // analyser ("playerSpectrum", off by default), the oscilloscope then over the left column, the analyser over the
    // right one (alone, over both). placeScope lays both out from y (the window's content x, w wide; `scope`: the
    // oscilloscope shown) and returns the bottom of their row, y when neither shows.
    static bool spectrumShown(const Host& host);
    double placeScope(Scope& scope, bool shown, double x, double y, double w);
    const SpectrumView& spectrum() const noexcept { return spectrum_; }
    // The length of the list (Indus, 05/11/2026 09:15), in its frame's legend: the subsongs kept of each file,
    // as Settings > Duration shows them (m:ss, h:mm:ss from an hour, or seconds), "+" when some are not known; "":
    // none known.
    std::string totalText(int* unknown = nullptr) const;  // without "+"; `unknown`: the titles not counted
    // The counter in the legend (Indus, 24/12/2026 11:12-11:18): "2/6", the title playing among the titles
    // shown, in Random its place in the order drawn; "-/6" when none of the list plays. With the total, the legend's
    // hint reads "(2/6 - 3:00)".
    std::string counterText() const;
    std::string listHint() const { return listFs_.hint(); }  // (tests)
    std::string listFrameTip() const { return listFs_.tip(); }  // (tests)
    // Subsongs and lengths (Indus, 05/11/2026 02:26-02:27): the lines of the box, a file's and, when it
    // has several subsongs, one per subsong under it (`subsong` 1 to n; 0 the file's line). A file's line shows its
    // author and title when it tells them, a subsong's its name (02:57). A YM dump or an SNDH is read when it
    // joins the list, a few files at each tick; a project or a tracker module is read and measured on a thread, one at
    // a time (TuneInfo.h); a file played gives what the player knows of it. Kept in the settings ("playerLengths").
    struct Line {
        int entry = -1;
        int subsong = 0;
        bool operator==(const Line&) const = default;
    };
    const std::vector<Line>& lines() const noexcept { return lines_; }
    const TuneInfo* infoOf(const std::string& path) const;
    bool measuring() const noexcept { return measure_.running(); }  // a file being measured on the worker
    // A line played (a double click, Enter): a file from its first subsong, a subsong where it is. A file of several
    // subsongs plays them one after the other, then the next file.
    void playLine(int line);
    // A double click on a line: on the line of a file of several subsongs, their lines hidden or shown again
    // (Indus, 05/11/2026 05:17), the files folded kept in the settings ("playerFolded"); on another line, played.
    void pickLine(int line);
    // The subsongs of the file of `line` hidden or shown (a double click on its line, a click on its triangle).
    void fold(int line);
    bool folded(const std::string& path) const { return folded_.count(path) > 0; }
    // Subsongs removed (Indus, 05/11/2026 08:57): Delete or Remove on a subsong's line takes it out of the list
    // alone, the others keeping their numbers; the file goes when none is left, or when its own line is removed. The
    // playlist leaves them out (the next subsong after one is the next one kept); kept in the settings
    // ("playerRemoved"), forgotten with their file (removed, Load of a playlist). An M3U file holds the files only.
    const std::set<int>* removedSubsongs(const std::string& path) const;
    // The keys of the playlist (Indus, 05/11/2026 02:24), the view shown: Up, Down, Home, End, Page Up and Page
    // Down select a line, with Shift the lines from the anchor to it; Enter plays the line; + moves the files
    // selected up, - down; Delete or Backspace removes them; Space plays or stops; Left and Right rewind or fast forward
    // (5 s), with Shift the previous or next file; L Loop, R Random; ^A selects every line. False for another
    // key.
    bool key(const gemui::KeyEvent& e);
    // Edit > Select all (^A) of the Player view: every line of the playlist.
    void selectAll();
    // The files of the lines selected (a subsong's line: its file), from the top.
    std::vector<int> selectedEntries() const;
    // Undo and Redo of the Player view's Edit menu: the changes of the list (added, removed, moved,
    // sorted, loaded, cleared, subsongs removed), 100 steps back.
    bool canUndo() const noexcept { return !undo_.empty(); }
    bool canRedo() const noexcept { return !redo_.empty(); }
    void undo();
    void redo();
    // Settings > Duration (Indus, 05/11/2026 02:32): the lengths as m:ss (by default) or seconds.
    static bool lengthInMinutes(const Host& host);
    // Previous or next entry; with Random, the next one not played yet, or the one played before. While the
    // playlist plays with Cross-fade or Fade out/in (Indus, 18/12/2026 14:14), as at the end of a title: the
    // next one over the one heard, or the one heard fading out then the next fading in; pressed again during the fade,
    // at once.
    void step(int d);
    // Normalize: the gain in dB applied to the title played now (0: none or not measured yet).
    double normalizeGain() const noexcept { return normGain_ > 0 ? 20.0 * std::log10(double(normGain_)) : 0.0; }
    // Begin, or a click on Rewind: back to the start of the title with the playlist's fade, as step; false
    // when no fade applies (the panel rewinds as before).
    bool fadedRewind();
    // Random (Indus, 04/11/2026 20:23): the entries in a random order, each once. The files played since it
    // was switched on are remembered (`played`, in the order played) and not played again; when every one has been,
    // playback stops at the end of the last. Switched on, a file plays at once when none is playing. Kept in the
    // settings ("playerRandom", "playerPlayed").
    void setRandom(bool on);
    bool random() const noexcept { return random_; }
    // The titles played, in that order: a file's path, or for subsong 2 and after of a file of several, its path, a tab
    // and the subsong's number (Random draws each subsong as a title of its own: Indus, 05/11/2026 12:59).
    const std::vector<std::string>& played() const noexcept { return played_; }
    static std::string titleKey(const std::string& path, int subsong);
    // Sort by > Duration (subsongs) (Indus, 06/11/2026 12:45 and 12:49): an entry can hold some of its file's
    // subsongs, shown under its line in that order: the file's path, a tab and their numbers separated by commas. A
    // file can then have several entries. filePath gives the path, entrySubsongs the numbers (none: every subsong).
    static std::string filePath(const std::string& entry);
    static std::vector<int> entrySubsongs(const std::string& entry);
    static std::string entryText(const std::string& file, const std::vector<int>& subsongs);
    static bool listed(const std::string& entry, int subsong);  // a subsong the entry holds
    void seedRandom(uint32_t seed) { rng_.seed(seed); }  // tests
    // The menu of a file of the playlist, right click (Indus, 04/11/2026 20:37): Play; Play next (it plays after
    // the file playing, moved there, with Random too); Move up, Move down; Remove; Sort by (File name, Author, Title,
    // Duration); Remove missing files; Show in folder. Entries as their labels, for the tests.
    // A subsong's line (`subsong` > 0, Indus, 12/11/2026 00:58): Move up and Move down move that subsong alone
    // (subsongMoved), the title's line its file with all its subsongs.
    std::vector<gemui::MenuItem> fileMenu(int index, int subsong = 0);
    // The list with subsong `subsong` of entry `entry` one line up (-1) or down (1), alone: among the
    // subsongs of its entry, in their order; past the first or the last, out of it, into an entry of its own (its
    // file's title and that subsong) at that place, or back into the neighbouring entry of the same file, whose title
    // then holds it (an entry left without subsongs goes). Alone in its entry, the entry moves past the neighbouring
    // one. Empty: it cannot move.
    std::optional<std::vector<std::string>> subsongMoved(int entry, int subsong, int d) const;
    const std::string& queued() const noexcept { return queued_; }  // Play next's entry, "" none
    void clear();  // empties the list at once (undoable), forgets Random's titles played and the playlist file
    // Clear (Indus, 04/11/2026 20:54): asks first, Cancel being the default.
    void askClear();
    // Information (Indus, 24/12/2026 11:51): a playlist title's sheet, its tags, format, replay, machine,
    // subsong, length, Loops and file; Copy text puts it on the clipboard. infoRows: those rows (label, value), tests.
    void showInfo(int entry, int subsong);
    std::vector<std::pair<std::string, std::string>> infoRows(int entry, int subsong) const;
    // Adds every file the player can play in `folder` and its subfolders (folderFiles), as addFiles; a message when
    // the folder held more.
    void addFolder(const std::string& folder, bool play);
    // Add... (Indus, 04/11/2026 20:48, in the place of Folder): a menu, Files... (several at a time) and
    // Folder... (every file the player can play in the folder chosen); entries as their labels, for the tests.
    std::vector<gemui::MenuItem> addMenu();
    // Playlists (Indus, 04/11/2026 20:56): the Playlist menu loads one in the place of the list, adds one at its
    // end or saves the list, as an M3U file (UTF-8, a path per line, "#" lines left out, a relative path read from the
    // playlist's folder); a playlist dropped on the window is added. The last one is kept in the settings
    // ("playerM3u"). Entries as their labels, for the tests: Load..., Add..., Save (to the file the list was loaded
    // from or saved to, "playerListFile"; asks for one otherwise) and Save as... (Indus, 05/11/2026 02:14).
    std::vector<gemui::MenuItem> listMenu();
    // File > Playlist of the Player view: Add (Files..., Folder..., Playlist...), Load..., Save, Save as....
    gemui::MenuItem playlistMenu();
    // The list differs from the playlist file last loaded or saved, or was never saved.
    bool listChanged() const;
    void pickPlaylist(bool add);  // the file dialogue of Load... or Add...
    void choosePlaylist(bool add);  // Load... or Add... of a playlist file
    // A playlist file loaded in the place of the list (a shortcut of the desktop): asked first as Load...
    // when the list was changed; a message when it cannot be read.
    void loadPlaylist(const std::string& path);
    void saveList(bool as);         // Save or Save as...
    std::string listFile() const;   // the playlist file of the list ("": none)
    bool openPlaylist(const std::string& path, bool add);  // false: unreadable
    bool savePlaylist(const std::string& path);            // the list written as M3U (m3uText); false: not written
    static bool isPlaylist(std::string_view path);         // by its extension (.m3u, .m3u8)
    // Every path a playlist file (M3U): read without starting the player.
    static bool onlyPlaylists(const std::vector<std::string>& paths);
    // The subsongs removed of a file kept in a playlist file (Indus, 05/11/2026 09:15): a comment line
    // before its path, "#STYM2149-REMOVED:2,4,5", which the other players leave out as any "#" line.
    // A title's Loops too: "#STYM2149-LOOPS:0=2" before a file of one title, "#STYM2149-LOOPS:1=0,3=4" (subsong
    // = passes, 0 for ∞) before a file of several.
    static std::vector<std::string> readM3u(std::string_view text, const std::string& folder,
                                            Removed* removed = nullptr, Loops* loops = nullptr);
    std::string m3uText() const;  // the list as an M3U file, with the #STYM2149-REMOVED lines
    // The same file for any list (the command line's --playlist-out).
    static std::string m3uOf(const std::vector<std::string>& list, const Removed& removed, const Loops& loops);
    static bool playable(std::string_view path);  // a file the player can play, by its extension
    // Cross-fade (Indus, 04/11/2026 20:33): the next entry of the playlist starts that many seconds (Off, 1 to
    // 10) before the end of a tune of known length played without Loop, over the end of it (Host::ymCrossfade); kept
    // in the settings ("playerXfade"). Stepping by hand cuts as before.
    int crossfade() const noexcept { return xfade_; }
    // Fade out/in (Indus, 12/11/2026 00:52): the pop-up menu at the left of the slider, Cross-fade (the default)
    // or Fade out/in, the slider's seconds for both; kept in the settings ("playerFadeMode", 0 or 1). Fade out/in: the
    // tune fades out over its last seconds (Host::ymFadeOut), then the next entry fades in over as many
    // (Host::ymFadeIn), one after the other instead of over each other.
    // No fade and Fade out (Indus, 24/12/2026 09:13 and 09:17): No fade, the next entry right after the end,
    // the slider greyed; Fade out, the tune fades out over its last seconds, then the next one at full volume. The
    // slider from 1 s; a 0 s kept from before reads as No fade. Kept as 0 to 3 in that order.
    enum class FadeMode : uint8_t { None, Crossfade, Out, OutIn };
    FadeMode fadeMode() const noexcept { return fadeMode_; }
    void setFadeMode(FadeMode mode);
    // Record all (Indus, 05/11/2026 16:07-16:22), at the right of Record in EXPORT, greyed while the list is
    // empty: every title of the playlist as it is, in its order, exported with the options of EXPORT into a folder
    // asked for (the last one kept in the settings, "playerRecordFolder"); a file per subsong kept (those removed are
    // left out), named by plugin::playerExportName, " (2)" when the name is taken (in the folder, or by a title
    // before it). Each file is read and made as File > Play makes it (playBytes: a module converted on the worker
    // thread; a maxYMiser song with the voiceset of the same name beside it, a voiceset whose song is in the list left
    // to it), then rendered by the worker thread (plugin::exportTune, exportProject). A box shows the file written and
    // "n / files" with Cancel, which drops the file being written and stops; then a box tells how many files were
    // written and their length, and which were not, with why. The player, the list and the project are left as they
    // are.
    // Record all (Indus, 18/12/2026 13:47): a box asks Playlist (a file per title, recordAllTo), Mix (the
    // playlist in one file, recordMixTo) or Folder... (the files of a folder and its subfolders, recordFolderTo); with
    // an empty playlist, nothing (Record all is greyed).
    void recordAll();
    void recordAllTo(const std::string& folder);  // starts Record all into `folder` (tests call it directly)
    void recordMixTo(const std::string& file);    // the playlist mixed into `file`
    void recordFolderTo(const std::string& source, const std::string& folder);  // its tree kept under `folder`
    bool recording() const noexcept { return rec_ != nullptr; }
    std::string crossfadeText() const { return xfadev_.text(); }  // the fade's value as shown (tests)
    bool fadeSliderEnabled() const noexcept { return xfadeSl_.enabled(); }  // greyed with No fade (tests)
    bool fadeValueDim() const noexcept { return xfadev_.dim(); }            // its value too (tests)
    static constexpr int kMaxCrossfade = 10;  // seconds
    static constexpr int kDefaultFade = 3;    // the slider's seconds before any choice
    // The seconds of the fade between two titles: 0 with No fade.
    int fadeSeconds() const noexcept { return fadeMode_ == FadeMode::None ? 0 : xfade_; }

    void setNoteNames(const std::array<std::string, 12>& names) { meters_.setNoteNames(names); }  // VOICES' notes
    // The names of Settings > Note names (preference "noteNames": English, or Latin when "1").
    void readNoteNames();
    const PlayerPanel& panel() const noexcept { return panel_; }
    // The right edge of the left column's frames and the left edge of the right column's (the oscilloscope's two frames
    // on them).
    std::pair<int, int> columnEdges() const noexcept { return {playerFs_.bounds().right(), voicesFs_.bounds().x}; }
    void toggleCompact() { panel_.toggleCompact(); }  // the full box of the STYM2149 Player
    const VoiceMeters& meters() const noexcept { return meters_; }  // tests
    const gemui::Button& psgPrevButton() const noexcept { return psgPrev_; }  // tests
    const gemui::Button& psgNextButton() const noexcept { return psgNext_; }
    // The engine's status: the tracks' peaks for the meters of 16 to 64 channels (those of the Player while
    // it is heard, PlayerMeters).
    void feedMeters(const plugin::EngineStatus& t) {
        if (active_) meters_.setPeaks(t.peak, t.peakR, t.serial);
    }
    const PlaylistBox& listBox() const noexcept { return box_; }    // tests
    // ---- (Indus, 16/11/2026 22:59: the twelve additions of the Player view, « OK pour tout »)
    // Mute and solo of the voices, a click on M or S in VOICES: bit v voice v (0 A to 2 C), 3 the DMA sound. The
    // voices cut (voiceMask: muted, or not soloed while one is) go to the player (Host::ymVoiceMute); kept until the
    // view is left.
    void toggleVoice(int voice, bool solo);  // voice 0 to 3; solo: S, otherwise M
    uint8_t voiceMask() const noexcept;      // bit v set: voice v cut
    // Multi-PSG, the voices of the PSG shown (toggleVoice) cut through Host::ymTrackMutes, every PSG's kept;
    // 16 to 64 channels, a track (a click on its meter mutes it, a right click solos it).
    void toggleTrack(int track, bool solo);
    uint64_t psgMuted() const noexcept { return psgMute_; }
    uint64_t psgSoloed() const noexcept { return psgSolo_; }
    uint64_t trackMuted() const noexcept { return trackMute_; }
    uint64_t trackSoloed() const noexcept { return trackSolo_; }
    // Stereo width of the YM voices (Host::ymStereo), under VOICES: Mono (as an ST, the default), ABC or ACB (A at the
    // left, then B or C in the middle), and the width in percent; kept in the settings ("playerStereo",
    // "playerWidth").
    enum class Stereo : uint8_t { Mono, Abc, Acb };
    void setStereo(Stereo s, int width);  // width in percent; sent to the player and kept
    Stereo stereo() const noexcept { return stereo_; }
    int width() const noexcept { return width_; }
    // Search over the playlist, above it: the lines whose title, author, file name or subsong name holds the text
    // typed (letter case aside), a file's line with its subsongs that do; with Favourites only (the star at the right
    // of the field), the favourites alone. The playlist then plays the titles shown only (Next, the end of a title,
    // Random). Neither is kept.
    void setSearch(const std::string& text);  // "" shows every line
    const std::string& search() const noexcept { return search_; }
    void setFavouritesOnly(bool on);
    bool favouritesOnly() const noexcept { return favOnly_; }
    bool titleShown(int entry, int subsong) const;  // subsong 0: the file's line, from its title
    // Favourites: a star at the right of a line (a click on its place, F, or the line's menu), a file or a subsong;
    // kept in the settings ("playerFavourites"). Sort by > Favourites puts them first.
    bool favourite(int entry, int subsong) const;  // subsong 0: the file itself
    void toggleFavourite(int line);                // line: a line of the box
    // Recent files and history (File > Playlist and the Playlist menu): the last kRecentMax files played, the last
    // titles (a subsong a title of its own) up to Settings > PLAYER > History size (historySize), the latest
    // first, numbered; kept in the settings ("playerRecent", "playerHistory"). One picked plays, added to the end of
    // the list when it is not in it.
    static constexpr size_t kRecentMax = 10;
    const std::vector<std::string>& recent() const noexcept { return recent_; }
    const std::vector<std::string>& history() const noexcept { return history_; }  // titleKey
    std::vector<gemui::MenuItem> recentMenu();   // a menu entry each, the latest first; "None" greyed when empty
    std::vector<gemui::MenuItem> historyMenu();
    void playRecent(const std::string& path, int subsong);  // subsong 0: its first kept
    // A-B loop under PLAYER: A and B take the position playing, the tune goes back to A when it reaches B; Off (or
    // another tune) forgets them.
    // The A-B loop: the panel's (in the YM/MOD PLAYER window too).
    void setLoopA() { panel_.setLoopA(); }
    void setLoopB() { panel_.setLoopB(); }
    void clearAb() { panel_.clearAb(); }
    int64_t loopA() const noexcept { return panel_.loopA(); }  // frames, -1: none
    int64_t loopB() const noexcept { return panel_.loopB(); }
    std::string abText() const { return panel_.abText(); }
    // Sleep timer (the pop-up at the right of the fade's slider): playback fades out and stops after that many
    // minutes, at the end of the title playing, after N titles, or at the end of the playlist (Repeat left
    // out); not kept.
    enum class Sleep : uint8_t { Off, Minutes, Title, List, Titles };
    void setSleep(Sleep mode, int count = 0);  // count: minutes for Sleep::Minutes, titles for Sleep::Titles
    Sleep sleep() const noexcept { return sleep_; }
    double sleepLeft() const;  // seconds, Minutes only
    int sleepTitlesLeft() const noexcept { return sleep_ == Sleep::Titles ? sleepTitles_ : 0; }  // the playing one too
    // Custom... of the minutes and of the titles: a prompt, the value kept as the next one offered.
    void customSleep(bool titles);
    static constexpr int kSleepMinutesMax = 720, kSleepTitlesMax = 99;
    static constexpr double kSleepFade = 5;  // seconds of the fade out before the sleep timer stops
    // Repeat the playlist (the icon after Random), apart from the title's Loop: after its last title, the first one;
    // with Random, every title drawn again. Kept in the settings ("playerRepeat").
    void setRepeat(bool on);
    bool repeat() const noexcept { return repeat_; }
    // Settings > Default length: the seconds the playlist gives a title whose length is not known (0: none).
    static int defaultLength(const Host& host);
    // The lines selected dragged out of the playlist (their files, Host::dragFilesOut).
    void dragOut();
    // Tests: the clock of the sleep timer, in seconds.
    void setClock(std::function<double()> clock) { clock_ = std::move(clock); }
    // A media key (gemui::Key::Media): Play/Pause the playlist, Stop, the next or previous title.
    bool mediaKey(int code);

    // Rectangle of an element (captures, tests): "pvPlayer", "pvExportBox", "pvVoices", "pvList" (the frames),
    // "pvMeters", "pvListBox", "pvListPrev", "pvListNext", "pvListRandom", "pvListAdd", "pvListFile", "pvListClear",
    // "pvXfade" (the cross-fade's slider),
    // "pvRow<n>" (a row of the playlist shown), "pvStar<n>" (its star), "pvVoiceMute<v>" and "pvVoiceSolo<v>"
    // (VOICES, v 0 A to 3 DMA), "pvStereo", "pvWidth", "pvWidthValue", "pvSearch", "pvFavOnly", "pvRepeat", "pvSleep",
    // "pvLoopA", "pvLoopB", "pvLoopOff", "pvAbText", and those of the panel prefixed with "pv" ("pvPlay",
    // "pvFormat0"...).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;

private:
    void load();   // the playlist from the settings
    void probe();  // poll: the files of the list not known yet read, the measure of the next one started
    void saveInfo();  // what is known of the files of the list into the preference "playerLengths" (tab-separated)
    int lineOf(int entry, int subsong) const;  // -1: none
    int subsongsOf(int entry) const;           // 1 when unknown, and for a subsong's entry
    std::string titleOf(int entry, int subsong) const;  // the titleKey of a subsong of an entry
    // The entry of `key` (an entry, the subsong `sub` playing), in the list as it is now: itself, else the entry of its
    // subsong `sub`, else the first entry of its file; -1: none.
    int entryOf(const std::string& key, int sub) const;
    bool holds(const Host::YmPlayer& y, int entry) const;  // the player holds the file of the entry (by its name line)
    bool hasFile(const std::string& file) const;  // an entry of the file
    struct ListState {  // what Undo and Redo give back
        std::vector<std::string> list;
        Removed removed;
        Loops loops;
        std::vector<std::string> added;
        int sort = -1;
        bool operator==(const ListState&) const = default;
    };
    ListState state() const { return {list_, removed_, loops_, added_, lastSort_}; }
    void remember(ListState before);  // the list before a change, for Undo
    void restore(ListState s);
    bool kept(const std::string& path, int subsong) const;  // a subsong not removed
    void save();   // the playlist and its state into the settings (load() reads them back)
    // The selection as files and subsongs, so that it stays on its lines when the list changes: taken before
    // the change, given back after it.
    struct Picked {
        std::vector<std::pair<std::string, int>> lines;  // (path, subsong; 0 the file's line)
        std::pair<std::string, int> focus{std::string(), -1}, anchor{std::string(), -1};
    };
    Picked picked() const;
    // The lines of the box again, the selection kept (`keep`: the one taken before a change of list_).
    void refreshList(const Picked* keep = nullptr);
    void moveEntries(int d);  // the files selected one place up (-1) or down (1), together (+, -, Move up, Move down)
    // Sort by: 0 the file name, 1 the author, 2 the title, 3 the length; 4 the length, each subsong an entry,
    // the others giving each file its subsongs again; 5 the favourites first; `select` selected
    // after.
    // Reverse order (Indus, 07/11/2026 05:28): preference playerSortReverse, the files without the key still at
    // the end; lastSort_ the key of the last sort, sorted again when Reverse order changes.
    // None (Indus, 23/12/2026 16:12-16:15): key -1, the files in the order they were added (added_, their
    // paths), the newest first with Reverse order; the sort kept (preference playerSort) and ticked in the menu. A
    // file moved by hand makes the order shown the one added, and the sort None.
    void sortList(int key, const std::string& select);
    void sortListBy(int key, const std::string& select);  // sortList's work, sortingTo_ set
    int lastSort_ = -1;
    std::optional<int> sortingTo_;    // the key of the sort that replaceList is given
    std::vector<std::string> added_;  // the files' paths in the order they were added
    void keepAdded();                 // added_ without the files gone, with those new at the end
    double lengthOf(int entry, bool& unknown) const;  // the subsongs kept, in seconds; `unknown`: one is not known
    double loopedLengthOf(int entry, bool& unknown) const;  // as lengthOf, with Loop its Loops too; ∞ unknown
    // The lines selected removed (Delete, Remove): a file's line its file, a subsong's that subsong; the line
    // after them selected.
    void removeEntries();
    struct Title {
        int entry = -1;
        int subsong = 0;  // 0: the entry's first subsong kept
    };
    std::vector<Title> titlesLeft() const;  // Random: the subsongs kept of every entry not played yet
    std::vector<Title> titlesBut(const std::set<std::string>& done) const;  // the titles kept and shown not in done
    Title nextRandom();         // a title not played yet, at random; entry -1: none left
    Title drawnAfter() const;  // Random: the title played after the one playing, back with Previous
    Title nextEntry();          // the one Next plays: the one queued, else the next entry or a title at random
    // Random: the next title drawn ahead, kept until it plays (or no longer can), so that Mini's Next line shows
    // the one that will play; with Repeat after the last, one of the new round (played_ kept until it starts).
    Title drawnNext();
    Title drawn_{-1, 0};
    Title peekNext();  // nextEntry without changing anything but drawn_
    // Mini's Next line (Indus, 25/12/2026 10:34-10:36).
    void showNextLine(bool inList, int after);
    std::string nextKey_;   // what the Next line was made of: made again when it changes (review of 25/12/2026, O1)
    uint64_t listGen_ = 0;  // refreshList calls, for nextKey_
public:
    // Options > Always on top (Indus, 25/12/2026 10:27-10:46), preference "playerOnTop": the entry, checked
    // while on, greyed in a plugin; the window kept over the others while the Player shows (its view in STYM2149).
    gemui::MenuItem onTopItem();
    // In the Mini view only (Indus, 25/12/2026 15:54): the window on top entering Mini, normal again leaving it.
    bool onTopWanted() const;
    static constexpr const char* kOnTopPref = "playerOnTop";
private:
    int onTopSent_ = -1;  // what setOnTop last got (-1: nothing yet)
    void sendOnTop(bool on);
    std::string titleText(int entry, int subsong) const;  // "Title #2 - Author", the panel's title line
    // The list in another order or with fewer files: the entry playing, the files played and the one queued follow,
    // `select` is selected; `removed`, the subsongs removed in their place.
    void replaceList(std::vector<std::string> list, const std::string& select, const Removed* removed = nullptr,
                     const Loops* loops = nullptr);
    void showLoops();  // the Loops column of the lines
    void markPlayed(int index, int subsong);  // Random: the title remembered as played (subsong 0: the first kept)

    PlayerHost& m_;  // the window holding the view; its host_ is the plugin's Host
    bool active_ = false;
    PlayerPanel panel_;
    gemui::GroupBox playerFs_{"PLAYER"}, voicesFs_{"VOICES"}, listFs_{"PLAYLIST"};
    VoiceMeters meters_;
    PlaylistBox box_;
    gemui::Button listPlay_, prev_, next_, randomBtn_;  // icons
    gemui::Button add_{"Add"}, fileBtn_{"Playlist"}, clear_{"Clear"};
    std::vector<std::string> list_;  // the entries (playlist())
    int at_ = -1;                    // listAt()
    bool wasPlaying_ = false;  // playing at the last tick: a stop at the end of the tune plays the next entry
    bool listMode_ = false;    // the playlist plays (its Play, a line played), not the tune alone
    int regChannel_ = 0;       // the voice the register monitor shows, 0 A to 2 C
    bool scopeDma_ = false;    // the oscilloscope on the DMA sound alone
    int listPlayShown_ = -1;   // Play/Stop as shown: 0 Play, 1 Stop (lit), 2 greyed
    void showListPlay();       // poll, refreshList: Play/Stop as the player and the list are
    std::string lastPlayed_;   // the file played at the last tick (Host::Session::playFile)
    bool random_ = false;      // Random
    std::vector<std::string> played_;  // Random: the titles played since it was switched on, in that order (titleKey)
    bool drawnRound_ = false;  // drawn_ drawn for a new round (Repeat), which starts as it plays
    std::string roundFirst_;  // Random with Repeat: the first title of the round playing ("": played_'s first)
    std::string queued_;               // Play next: the file Next and the end of a tune play first
    gemui::Button fadeBtn_{"Cross-fade"};  // the pop-up menu of the fade
    FadeMode fadeMode_ = FadeMode::Crossfade;
    bool fadedOut_ = false;  // Fade out/in: the tune playing fades out, the next one fades in
    // When that fade out is over (now(), -1: none): a title still playing then ends there.
    double fadeOutEnds_ = -1;
    // No fade without a gap: the title queued to follow the one heard (entry -1: none), the loads counted when
    // it was, and what it was drawn from (the list, its order, Random, Repeat, the search): another one drops it.
    struct Gap {
        int entry = -1, subsong = 0;
        uint32_t loads = 0;
        size_t token = 0;
        std::string file;
    };
    Gap gap_;
    // The next title's file, read ahead on a thread of its own as the title heard starts (review of 24/12/2026, O1),
    // for the title and the order it was read for (loads, token).
    struct GapRead {
        int entry = -1, subsong = 0;
        uint32_t loads = 0;
        size_t token = 0;
        std::string path;
        std::shared_ptr<std::optional<std::string>> bytes;
        bool done = false;
    };
    GapRead read_;
    BackgroundJob gapRead_;
    size_t gapToken() const;
    void queueGap(const Host::YmPlayer& y, bool nextSub, int after);
    bool tookGap(const Host::YmPlayer& y);
    void dropGap();
    // Previous, Next and Begin with the playlist's fade. fadeEnds_: the clock seconds where the fade asked by
    // one of them ends (a press before it jumps at once); pending_: with Fade out/in, the jump made at that end.
    double fadeEnds_ = -1;
    std::function<void()> pending_;
    bool rewinding_ = false;                  // the fade was begun by Begin or Rewind (fadedRewind)
    bool fades() const;                       // the playlist plays with a fade of more than 0 s
    // Normalize (Indus, 18/12/2026 15:25-16:34): the loudness of each title measured (once, kept in the
    // settings for the playlist's files: "playerLoudnessCache"), the gain of the title played sent to the player.
    struct TitleLoudness {
        float lufs = -200, peak = 0;
    };
    std::map<std::string, TitleLoudness> loud_;  // titleKey of the file played and its subsong
    uint32_t loudAsked_ = UINT32_MAX;            // the load whose measure was asked for
    int loudAskedSub_ = 0;
    float normGain_ = 1.0f;                      // the gain sent
    std::string normTip_;                        // what Normalize's tooltip says of the title played
    // What the gain and the tooltip were worked out from: the title, the mode, the target, the measure's state and it.
    std::optional<std::tuple<std::string, int, int, int, float, float>> normSig_;
    void updateNormalize(const Host::YmPlayer& y);
    void saveLoudness();
    void withFade(std::function<void()> jump);  // the jump with the playlist's fade, or at once
    void runPending();                          // pending_ now, the next title fading in
    gemui::ValueField xfadev_;             // typed too (Indus, 05/11/2026 16:32)
    gemui::Slider xfadeSl_;  // 1 to kMaxCrossfade seconds
    int xfade_ = 0;              // seconds, 0: Off
    bool sawStart_ = false;      // the file playing seen far enough from its end (not a position left from the last)
    // Per title: the load whose passes are counted, and whether it was seen before its last pass's end (not
    // the frames played of the title before it).
    uint32_t countLoads_ = 0;
    bool countSawLow_ = false;
    // The pass kept when the slider moves (Indus, 25/12/2026 18:10): the player counts its frames again from
    // the frame it goes to; passBase_ adds the passes before it, from passFloor_ at least (the start of that pass).
    // Forgotten when another title loads, or when the player goes back by itself (Stop, Begin, the A-B loop).
    uint64_t passBase_ = 0, passFloor_ = 0, heardFrames_ = 0, lastRaw_ = 0;
    uint32_t passLoads_ = 0, lastFrames_ = 0, lastLoopFrame_ = 0;
    int64_t seekTo_ = -1;
    // Pass n of the title, at the same place of the tune (the menu of the position's pass).
    void goToPass(int pass);
    // A pass after the first: its length in frames, and the frame of the tune it begins at (0 when the
    // whole tune plays again, the loop point otherwise).
    std::pair<uint64_t, uint32_t> passShape() const;
    uint32_t lastPos_ = 0;  // the slider's frame, until the player is seen there: its jump back is not a Stop
    std::mt19937 rng_{std::random_device{}()};  // Random's draws (seedRandom in the tests)
    // what is known of the files (by path), those that tell nothing, those waiting for their measure.
    std::map<std::string, TuneInfo> info_;
    std::set<std::string> noInfo_;
    std::vector<std::string> toMeasure_;
    // SNDHs with subsongs of unknown length, measured in the background from their addition (Indus, 24/12/2026 11:21):
    // played silently to their loop as the export does it, one file at a time.
    std::vector<std::string> toMeasureSndh_;
    static bool unknownLength(const TuneInfo& i);
    // Files kept without a length, read again once (a maxYMiser SNDH without TIME is measured).
    std::set<std::string> recheck_;
    std::string measured_;  // the file being measured
    BackgroundJob measure_;  // measures one project or module at a time off the message thread (TuneInfo.h)
    bool infoDirty_ = false;  // info_ changed since the last saveInfo
    std::vector<Line> lines_;  // the box's lines (lines())
    int atSub_ = 1;  // the subsong played of entry at_
    std::set<std::string> folded_;  // the files whose subsongs are hidden
    Removed removed_;               // the subsongs removed, by file
    std::pair<std::string, int> shownPlaying_{std::string(), -1};  // the line shown playing at the last refresh
    bool minutes_ = true;  // the lengths shown as m:ss
    std::vector<ListState> undo_, redo_;  // the list's Undo and Redo steps, kUndoSteps at most
    // Record all: the playlist as it was when it started, the file being recorded, what was written.
    struct Recording;
    struct RecordingDelete {
        void operator()(Recording* r) const noexcept;
    };
    std::unique_ptr<Recording, RecordingDelete> rec_;
    // The next subsongs (up to 4 at once) rendered by one job, else the next file read and made, else the end.
    void recordStep();
    // Record all's start (recordAllTo, recordMixTo, recordFolderTo): `setup` sets the recording up before its first step.
    void recordStart(const std::string& folder, const std::function<void(Recording&)>& setup);
    // The next file read: true for a tune (its subsongs pending); false for a project to make (Recording::make set)
    // or a file left out (refused, or nothing kept of it).
    bool recordFile();
    void recordMake();      // the project of the file read made by a job of its own, then recordStep
    void recordMix();       // Mix: the titles gathered rendered into one file
    void recordProgress();  // the box: the file written and "n / files"
    void recordTick();      // the box following the titles of the job running
    void recordEnd();       // the box closed, what was written told

    // mute and solo, stereo, search and favourites, Recent and History, A-B loop, sleep timer, Repeat.
    uint8_t mute_ = 0, solo_ = 0;  // bit v voice v, 3 the DMA sound
    void sendVoices();  // voiceMask() to Host::ymVoiceMute; Multi-PSG and 16 to 64 channels: Host::ymTrackMutes
    // Multi-PSG, bit 4k + v of PSG k's voice v (3 its DMA); 16 to 64 channels, bit t track t. Cleared with
    // the voice mode.
    uint64_t psgMute_ = 0, psgSolo_ = 0, trackMute_ = 0, trackSolo_ = 0;
    int voiceMode_ = -1;
    std::string voicesTip_;  // VOICES' tooltip with the three voices (others in Multi-PSG, 16 to 64 channels)
    // The title played (file, title, subsong): a new one clears every mute and solo (Indus 27/11 16:52).
    std::string titleFile_, titleName_;
    int titleSub_ = -1;
    uint32_t titleLoads_ = 0;  // Host::YmPlayer::loads of the title
    const char* tipShown_ = nullptr;  // VOICES' tooltip set last
    uint64_t dmaScope_ = 0;           // the DMA tracks last asked of the oscilloscope
    std::vector<uint64_t> psgDma_;  // each PSG's DMA tracks (Host::YmPlayer::Psg::dmaTracks)
    gemui::Button psgPrev_{"<"}, psgNext_{">"};  // VOICES' PSG chooser
    void showPsg(int k);
    void syncPsgButtons();  // < and > greyed out at either end
    Stereo stereo_ = Stereo::Mono;
    int width_ = 100;  // percent
    void sendStereo();  // to Host::ymStereo

public:
    // The stereo of the YM voices this view asks for: Host::ymStereo's width (0: mono) and layout (1: ACB).
    std::pair<int, int> stereoOut() const noexcept {
        return {stereo_ == Stereo::Mono ? 0 : width_, stereo_ == Stereo::Acb ? 1 : 0};
    }

private:
    gemui::Label stereoLab_{"Stereo"};
    gemui::Button stereoBtn_{"Mono"};
    gemui::Slider widthSl_;
    gemui::ValueField widthv_;
    std::string search_;
    bool favOnly_ = false;
    gemui::Label searchLab_{"Find"};
    gemui::TextField searchField_;
    gemui::Button favBtn_;
    std::set<std::string> favourites_;  // the file's path, or path<TAB>subsong
    Loops loops_;                       // the titles' own Loops
    int loopsKey() const;               // Loop, Loop from Start and Per title, as loopsShown_ keeps them
    int loopsShown_ = -2;               // the Per title and Loop the Loops column was drawn with
    std::string favKey(int entry, int subsong) const;  // the key of favourites_ for a title
    std::string lowerText(int entry, int subsong) const;  // what the search looks into
    bool filtered() const noexcept { return !search_.empty() || favOnly_; }
    int shownSubsong(int entry, int after, int count) const;  // the next subsong shown after `after`, -1: none
    bool entryShown(int entry) const;                         // a title of the entry shown
    std::vector<std::string> recent_, history_;
    std::string lastTitle_;  // the title last put in Recent and History (poll)
    std::string seenTitle_;  // the one playing at the tick before
    std::string startedKey_;  // the title last started and its load, After N titles counting them
    Sleep sleep_ = Sleep::Off;
    int sleepTitles_ = 0;  // Sleep::Titles: the titles left to play, the one playing included
    // The title playing is the last one Sleep lets play (End of the title, the last of N titles).
    bool sleepLast() const noexcept { return sleep_ == Sleep::Title || (sleep_ == Sleep::Titles && sleepTitles_ <= 1); }
    double sleepAt_ = 0, sleepStop_ = -1;  // clock seconds: the end of the timer, the stop after its fade
    double sleepHeld_ = -1;                 // clock seconds: since when Pause holds the timer
    gemui::Button sleepBtn_{"Sleep"};
    void sleepEnds();  // the fade out, then the stop
    std::string sleepText() const;  // the Sleep button's text: "Sleep", or "Sleep m:ss" left in Minutes
    bool repeat_ = false;
    gemui::Button repeatBtn_;
    std::function<double()> clock_;  // setClock; unset: the steady clock
    double now() const;              // seconds, from clock_ or the steady clock
    SpectrumView spectrum_;          // the spectrum analyser beside the oscilloscope
};

}  // namespace stym::pluginui
