// STYM2149 — pluginui: the controls of the YM Player, in its window and in the Player view
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// What the YM/MOD PLAYER window shows: the title and author of the tune, centred (its file's name when it has
// no tags), the file's name under them, the transport at the size of the Piano Roll's (Play / Stop, Loop, Begin,
// Rewind, Fast Forward; Rewind and Fast Forward move a tune 5 seconds, and a project played as a Song by
// entries), the subsong of an SNDH, the position "n / total (s)" centred, a slider that follows it and moves the tune
// where it is let go, then Load at the left (the dialogue of File > Play...), Close in the middle and Export at
// the right. Export (Indus 04/11/2026 07:40-07:49): the button, lit, shows the export's options (format WAV,
// FLAC or MP3, resolution or bitrate, rate, length with Loop, loop from the start or the loop point, fade out) and
// Record, which asks for the file and renders it on the worker thread (plugin::exportTune, exportProject). The options
// are kept in the settings. Tags (Indus, 05/11/2026 15:51-16:05): On or Off, Genre (Auto, Chip, Module) and
// the two genres written, Chip genre and Module genre, typed in place; greyed for a WAV.
// The same controls make the PLAYER and EXPORT frames of the Player view (Indus, 04/11/2026 08:19-08:21): the
// title in the 8×16 font and the file's name in 8×8, no Close, and the export's options always shown in a frame of
// their own.
#pragma once
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "gemui/Controls.h"
#include "plugincore/AudioExport.h"
#include "pluginui/Host.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

class PlayerHost;

// Not a window: a group of widgets that the YM PLAYER window or the Player view holds, adds to itself (addTo) and
// places (layoutPlayer, layoutExport), on the message thread. The tune plays on the audio thread (plugincore Driver);
// the panel only reads its state from the host (Host::ymPlayer) and sends Play, Stop, Loop, Begin, the steps, the
// subsong and the seeks.
class PlayerPanel {
public:
    // view: the panel of the Player view (ids "pv...", larger texts, the export's options always shown, no Close);
    // otherwise that of the YM PLAYER window (ids "ym..."). `main` must outlive the panel.
    PlayerPanel(PlayerHost& main, bool view);
    PlayerPanel(const PlayerPanel&) = delete;
    PlayerPanel& operator=(const PlayerPanel&) = delete;

    // Adds the widgets to the window that holds them (once).
    void addTo(gemui::Widget& parent);
    // Asked when the rows shown or their texts change: the owner places the panel again.
    std::function<void()> onLayout;
    // Close (the window's panel only).
    std::function<void()> onClose;
    // Next file, at the right of Fast Forward (the view's panel only): the next file of the playlist; greyed
    // when there is none (setNextFile).
    std::function<void()> onNextFile;
    // 5 seconds back or forward in a tune, the previous or next entry of a Song (Fast Forward; Left and Right).
    void skip(int d);
    // skip(-1) does something: a tune is loaded, or a project of several Song entries.
    bool canGoBack() const noexcept { return last_.loaded && (tune() || last_.entries > 1); }
    // A double click on Rewind (Indus, 06/11/2026 08:34): the previous file of the playlist, if the view has one.
    std::function<void()> onPrevFile;
    void setNextFile(bool enabled) { nextFile_.setEnabled(enabled); }  // Next file greyed when false
    // Play or Stop pressed (`on`: Play), before the player is told (the view's panel: the tune alone).
    std::function<void(bool on)> onPlay;
    // Record all, at the right of Record in the view's EXPORT frame (Indus, 05/11/2026 16:07-16:22): the
    // playlist exported (PlayerView::recordAll); greyed while it is empty (setRecordAll).
    std::function<void()> onRecordAll;
    void setRecordAll(bool enabled);  // and its tip, which tells why it is greyed

    // Shown or not: hidden, every widget of the panel is, and the state is no longer read. Shown, Loop and the
    // export's options are read from the settings and the player's state from the host.
    void setActive(bool on);
    bool active() const noexcept { return active_; }
    // Message thread, at each tick: the player's state read again; true if it changed (the panel refreshed).
    bool poll();
    // The width of the content, which the title and the file's name are cut to.
    void setContentWidth(double w) noexcept { contentW_ = w; }

    // Places the player's rows from (x, y) over the width w; returns their bottom.
    double layoutPlayer(double x, double y, double w);
    // Places the export's frame from (x, y) over the width w (its legend at y); returns its bottom.
    double layoutExport(double x, double y, double w);
    // The view: Volume and Compact on one row from (x, y) over the width w, at the bottom of the main window (Indus,
    // 05/11/2026 02:19); returns its bottom.
    double layoutVolume(double x, double y, double w);
    // The export's frame down to `bottom` (the view: as low as the playlist beside it), its rows where they are.
    void stretchExport(double bottom);
    // A widget of the panel (the main window leaves them out of what the Player view hides).
    bool owns(const gemui::Widget* w);
    // The button of rectOf's `id` ("Play", "Loop", "Prev", "Next"...) pressed from the keyboard (the Player view's
    // keys); false if it is not there or greyed.
    bool press(std::string_view id);

    // Text of the position (the prototype's #ymPos): "(n + 1) / frames (duration s)". `position` and `frames` in frames
    // of the tune, `rate` in frames per second; frames 0 (an SNDH of unknown length): "?".
    static std::string positionText(uint32_t position, uint32_t frames, int rate);
    // The view's (Indus, 05/11/2026 09:12): the time played and the length as Settings > Duration shows those of
    // the playlist, "(n + 1) / frames (0:24 / 3:00)" or "(n + 1) / frames (24 / 180 s)"; "?" unknown.
    static std::string positionText(uint32_t position, uint32_t frames, int rate, bool minutes);
    // Settings > Duration changed: the position shown again (the view).
    void setMinutes(bool on);

    // Rectangle of an element (captures, tests), without the window's or the view's prefix: "Play", "Loop", "Begin",
    // "Prev", "Next", "NextFile" (the view), "Transport" (the icons), "Pos", "Load", "Close", "Export", "Name" (title
    // line), "File", "Seek", "SubPrev", "SubNext", "Speed", "Pitch"; with the export's options shown: "ExportBox" (their
    // frame), "Format0" to "Format2" (WAV, FLAC, MP3), "Res0" to "Res3", "Rate" and "From" (pop-up buttons),
    // "Length", "Fade", "Tags", "Genre", "ChipGenre", "ModuleGenre", "Record", "RecordAll" (the view);
    // the values typed: "LengthValue", "FadeValue", "VolumeValue" (the view); "Mute" (the view).
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // The title line (title and author, one line or two), the line of the file.
    std::string nameText() const;
    std::string fileText() const { return file_.text(); }
    // What the panel shows (tests): the position, the seek slider, the subsong "n / total".
    std::string posText() const { return pos_.text(); }
    const gemui::Slider& seekSlider() const noexcept { return seek_; }
    std::string subsongText() const { return subv_.text(); }
    // Speed and Pitch (Indus, 05/11/2026 13:40-13:41): the pop-up button of the speeds (plugin::kYmSpeeds,
    // 100 % with each tune loaded), and Pitch, Fixed (the tempo alone) or Follows (the pitch with it, as a turntable),
    // kept in the settings ("playerPitch"). The view: on the row of Load, Speed at the left and Pitch at the right; the
    // window: a row of their own above it.
    // Under a rule, Custom types any speed from 25 to 400 % (Indus, 05/11/2026 20:45), checked with it
    // ("Custom 37 %...") while it plays.
    // The Player view: the VBL frequencies of the ST above them (Indus, 06/11/2026 08:43), speeds as the %
    // (10:18): 50 Hz 100 %, 59.96 Hz 119.92 %, 71.2 Hz 142.4 %; the button showing it without the machine
    // ("59.96 Hz").
    std::string speedText() const { return speedSel_.text(); }
    int speedVbl() const;  // the VBL speed shown, 0 to 2, or -1
    std::string pitchText() const { return pitch_.text(); }
    void customSpeed();  // Speed > Custom...: a prompt for the percent, then Host::ymSpeed
    // The player's state as last read by poll (or changed at once by a button).
    const Host::YmPlayer& state() const noexcept { return last_; }
    bool playing() const noexcept { return last_.playing; }
    bool looping() const noexcept { return last_.loop; }
    // The export's options: shown or not, and the settings Record would use (the player's Loop included).
    bool exportShown() const noexcept { return extended_; }
    plugin::PlayerExportSettings exportSettings() const;
    // The texts of the export's controls, as shown (tests).
    std::string rateText() const { return rateSel_.text(); }
    std::string loopFromText() const { return fromSel_.text(); }
    // Loop from, under the transport (Indus, 19/11/2026 23:27): Start or Loop point, for Loop while listening
    // as for the export. Start: at the end of each pass of a tune or a project of known length, the playback goes back
    // to its start (the panel seeks there, at the next tick); Loop point: the tune's own loop, as before.
    bool loopFromStart() const noexcept { return ex_.fromStart; }
    // The A-B loop (in the panel, so in the YM/MOD PLAYER window too): A and B set at the position
    // playing, Off; the tune goes back to A when it gets to B. Forgotten when another file plays.
    void setLoopA();
    void setLoopB();
    void clearAb();
    int64_t loopA() const noexcept { return abA_; }  // frames, -1: none
    int64_t loopB() const noexcept { return abB_; }
    std::string abText() const;  // what the label at the right of Off shows
    std::string lengthText() const { return lengthv_.text(); }
    std::string loopsText() const { return loopsSel_.text(); }  // Length's Time or Loops
    std::string fadeText() const { return fadev_.text(); }
    // Tags: "On" or "Off", the genre chosen ("Auto", "Chip", "Module"), the fields of the genres.
    std::string tagsText() const { return tags_.text(); }
    std::string genreText() const { return genreSel_.text(); }
    const gemui::TextField& chipGenreField() const noexcept { return chipGenre_; }
    const gemui::TextField& moduleGenreField() const noexcept { return moduleGenre_; }
    // Volume of the Player view (Indus, 04/11/2026 21:15): 0 to 100 %, on the playback heard and never on the
    // export, kept in the settings ("playerVolume"); the gain is the square of the fraction. The YM/MOD PLAYER window
    // plays at full volume.
    std::string volumeText() const { return volv_.text(); }
    bool muted() const noexcept { return mute_.on(); }  // Mute checked
    static float volumeGain(int percent) noexcept;  // (percent / 100)², percent clamped to 0-100
    void applyVolume();  // the gain and speaker of the settings given to the player (the view shown), or 1 and Direct
    // Compact, in the view (Indus, 05/11/2026 02:03, in the place of Settings > Player view), at the
    // right of the volume at the bottom of the main window: lit, the window is as small as the main window and
    // the menu bar, without the desktop; on by default, kept in the settings ("playerCompact").
    static bool compactOn(const Host& host);
    // Settings > Speaker, preference "playerSpeaker": 0 Direct, 1 and 2 the 12- and 14-inch monitors.
    static int speakerOf(const Host& host);
    // Settings > VBL replay, preference "playerVblReplay": 0 50 Hz (PAL), 1 59.96 Hz (NTSC), 2 71.2 Hz
    // (Monochrome).
    static int vblReplayOf(const Host& host);
    // The icon of Next file: Begin's mirrored, a triangle then a bar; Next of the PLAYLIST's too.
    static const gemui::Bitmap& nextFileIcon();
    bool compactLit() const noexcept { return compact_.on(); }  // Compact as its button shows it
    // Compact switched on or off, as its button does: also the full box of the STYM2149 Player's title bar.
    void toggleCompact();
    // The file suggested to Record: "Author - Title", "Title #2" for a subsong of an SNDH of several, or the
    // file's name without its extension ("wings-2"), as plugin::playerExportName names it.
    std::string exportName() const;
    bool recordAllEnabled() const noexcept { return recordAll_.enabled(); }  // tests

private:
    void build();          // the constructor: texts, icons, tips and ranges of the widgets
    void wire();           // the constructor: the callbacks of the widgets
    void refresh();        // every widget from last_ (texts, greyed, visible), then onLayout if the rows changed
    void refreshExport();  // the export's widgets from ex_ and extended_
    std::string shownPosition(uint32_t position) const;  // positionText, the view's as Settings > Duration
    bool tune() const noexcept { return last_.loaded && !last_.project; }  // a YM or SNDH tune, not a project
    void loadExport();  // options read from the settings
    void saveExport();  // and written back at each change
    std::vector<gemui::Widget*> widgets();  // every widget of the panel (addTo, owns, setActive)
    void showAb();     // the A, B and Off buttons and abText_ as the A-B loop is
    void loopTicks(const Host::YmPlayer& y);  // poll: the A-B loop and Loop from Start, on the position not rounded

    PlayerHost& m_;
    const bool view_;  // the Player view's panel (constructor's `view`)
    bool active_ = false;
    int speakerSent_ = 0;  // Settings > Speaker given to the player
    int vblSent_ = -1;     // Settings > VBL replay given to the player
    double contentW_ = 372;  // setContentWidth, px
    std::string layoutKey_;  // what the last layout placed (refresh asks for another only when it changes)
    // State last read (position rounded down to 8 frames, registers left out): poll compares the new one with it. The
    // buttons update it at once, before the host's next state.
    Host::YmPlayer last_{};
    gemui::Label title_{"", 12}, author_{"", 12};  // the 8x8 font (8x16 in the view); the author on a line of its own
                                                   // when both are long
    gemui::Label file_{"", 12};                    // the 6x6 font (8x8 in the view)
    gemui::Label pos_{"-"};  // positionText, in the body font (16 px; the prototype's .readout)
    gemui::Button play_, loop_, begin_, prev_, next_, load_{"Load"}, close_{"Close"};
    gemui::Button nextFile_;  // Next file (the view)
    gemui::Button toStudio_{"To Studio"};  // the view: the title played imported into the Studio
    gemui::Label labSub_{"Subsong"}, subv_{""};  // the subsong row (a tune of several only)
    gemui::Button subPrev_{"-"}, subNext_{"+"};
    gemui::Label labSpeed_{"Speed"}, labPitch_{"Pitch"};  // the playback's speed and pitch
    gemui::Button speedSel_{"100 %"}, pitch_{"Fixed"};
    gemui::Slider seek_;      // position in seconds
    gemui::Button mute_{"Mute"};     // left of Volume, the playback silent while lit (Indus, 07/11/2026 11:36)
    gemui::Label labMute_{"Mute"};   // Mute: a check box after its label, as Compact (Indus, 19/11/2026 04:32)
    gemui::Label labVol_{"Volume"};  // the view
    gemui::ValueField volv_;         // typed too (Indus, 05/11/2026 16:32)
    gemui::Button compact_{"Compact"};          // the view: a check box after its label
    gemui::Label labCompact_{"Compact"};
    gemui::Slider vol_;       // Volume, 0 to 100 % (the view)
    bool held_ = false;       // the slider held: it does not follow the playback meanwhile
    bool minutes_ = true;     // the view: the times as m:ss, else seconds

    // Export.
    gemui::Button export_{"Export"};
    bool extended_ = false;  // the export's options shown (always in the view)
    plugin::PlayerExportSettings ex_;  // the options (Loop is the player's)
    int loopCount_ = 2;  // Length's Loops: the passes, kept while Time is shown
    gemui::GroupBox exportFs_{"Export"};
    gemui::Label labFormat_{"Format"}, labRes_{"Resolution"}, labRate_{"Rate"}, labLength_{"Length"},
        labFrom_{"Loop from"}, labFade_{"Fade out"}, kbps_{"kbps"};
    std::array<gemui::Button, 3> fmt_;  // WAV, FLAC, MP3
    std::array<gemui::Button, 4> res_;  // WAV: 16-bit, 24-bit, 32-bit float; FLAC: 16-bit, 24-bit; MP3: 128 to 320
    gemui::Button rateSel_;  // pop-up button of the rates
    gemui::ValueField lengthv_, fadev_;  // typed too: "3:00" or seconds; "5 s"
    gemui::Slider length_, fade_;
    gemui::Button fromSel_;  // pop-up button: Start or Loop point, under the transport
    gemui::Button loopsSel_;  // pop-up button of Length: Time, or 1 to 8 loops
    // The A-B loop.
    gemui::Label abLab_{"A-B loop"};
    gemui::Button abSetA_{"A"}, abSetB_{"B"}, abOff_{"Off"};
    gemui::Label abText_;
    int64_t abA_ = -1, abB_ = -1;
    std::string abFile_;  // the file the A-B loop is for, a tab and its subsong
    std::string lastFile_;  // the file playing at the last tick
    bool wrapped_ = false;  // Loop from Start: the seek to the start sent, not seen yet
    // Tags: On/Off, the pop-up button of the genre, the genres of a chip tune and of a module of samples.
    gemui::Label labTags_{"Tags"}, labGenre_{"Genre"}, labChip_{"Chip genre"}, labModule_{"Module genre"};
    gemui::Button tags_{"On"}, genreSel_{"Auto"};
    gemui::TextField chipGenre_, moduleGenre_;
    gemui::Button record_{"Record"}, recordAll_{"Record all"};
};

}  // namespace stym::pluginui
