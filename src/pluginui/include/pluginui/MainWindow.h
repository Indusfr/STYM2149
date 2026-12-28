// STYM2149 — pluginui: GEM main window (#mainWin of the prototype)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The editor desktop (1600 × 1080 logical px) and the prototype's main window (980 px wide,
// centred, 18 px from the top): title bar, menu bar and CHIP / MIDI indicators, track tabs, SOURCE, ENVELOPE, VIBRATO, ADSR,
// GENERATOR, ADSR curve and SYSTEM panels, window buttons, oscilloscope, register monitor, keyboard or pads, bottom
// row. Positions and sizes: the prototype's CSS boxes at 100 % (STYM2149_SPEC.md §6).
//
// The window reads everything from its host (Host.h) at each tick() and keeps of its own only the screen state:
// notes held with the mouse, Latch, keyboard octave. Everything happens on the message thread.
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "gemui/Alert.h"
#include "gemui/Controls.h"
#include "gemui/Desktop.h"
#include "gemui/Menu.h"
#include "plugincore/AudioExport.h"
#include "plugincore/Controllers.h"
#include "plugincore/DemoSongs.h"
#include "plugincore/MidiFiles.h"
#include "plugincore/Parameters.h"
#include "plugincore/RegisterFiles.h"
#include "plugincore/State.h"
#include "pluginui/ArpWindow.h"
#include "pluginui/BackgroundJob.h"
#include "pluginui/CurveWindow.h"
#include "pluginui/MidiMapWindow.h"
#include "pluginui/PolymetryWindow.h"
#include "pluginui/SessionWindow.h"
#include "pluginui/PortScout.h"
#include "pluginui/SurfaceLink.h"
#include "pluginui/MasterFxWindow.h"
#include "pluginui/StepSoundWindow.h"
#include "pluginui/HelpWindow.h"
#include "pluginui/OkCancel.h"
#include "pluginui/KbdWindow.h"
#include "pluginui/Host.h"
#include "pluginui/MixerWindow.h"
#include "pluginui/KitWindow.h"
#include "pluginui/Languages.h"
#include "pluginui/ModulationWindow.h"
#include "pluginui/InstrumentsWindow.h"
#include "pluginui/PatchesWindow.h"
#include "pluginui/ScopeWindow.h"
#include "pluginui/SeqWindow.h"
#include "pluginui/AudioSettingsWindow.h"
#include "pluginui/SettingsWindow.h"
#include "pluginui/TipLanguage.h"
#include "pluginui/TunePlayback.h"
#include "pluginui/DeskIcons.h"
#include "pluginui/DeskShortcuts.h"
#include "pluginui/DeskSize.h"
#include "pluginui/DigidrumWindow.h"
#include "pluginui/DmaWindow.h"
#include "pluginui/SampleEditorWindow.h"
#include "pluginui/RecorderWindow.h"
#include "pluginui/PlayerView.h"
#include "pluginui/YmPlayerWindow.h"
#include "pluginui/SongWindow.h"
#include "pluginui/TrackerWindow.h"
#include "pluginui/ArrangeWindow.h"
#include "pluginui/Widgets.h"

namespace stym::plugin {
struct MidiImport;
struct RegisterTune;
struct RegisterGrid;
struct RegisterImport;
struct RegisterImportResult;
struct YmTune;
struct NativeRead;
struct XmImport;
enum class ModuleFormat : uint8_t;
}  // namespace stym::plugin

namespace stym::ymio {
struct MaxYmSong;
struct TtrakModule;
struct ArkosSong;
struct YmtSong;
}  // namespace stym::ymio

namespace stym::pluginui {

class InfoDemo;
class InfoMusic;

// Root widget of its own desktop (desk_): owned by the host (StymEditor keeps it in a unique_ptr), which paints the
// desktop and passes it the input. The floating windows are members built with a reference to it, and friends: they
// read and write its state (values_, extras_, cur_, the undo helpers...) directly.
class MainWindow : public gemui::Widget, public SettingsOwner, public DeskSize {
public:
    // The default name of an export (Indus, 24/12/2026 07:04): the song's title (Title of its tags, else the
    // Song's name) with its spaces as _, then `suffix` and the extension of `fallback`; `fallback` without a title.
    std::string titledName(const std::string& fallback, const std::string& suffix = {}) const;
    // Editor desktop (DeskSize): 1272 × 944, 1344 × 984, then a whole number of cells of the desktop
    // icons across and down below the GEM menu bar: ten columns and twelve rows by default, 1600 × 1176,
    // A and B side by side at the left of the centred main window, and a band of desktop under it for the other
    // windows (Indus, 19:09). Eight columns, 1280 px (the ST's 640 doubled), hold the widest window, the Step
    // Sequencer's (A and B may then lie under the main window: they are only decorative); ten rows hold the main
    // window. deskWidth() and deskHeight() give the current one.
    int deskWidth() const noexcept { return deskW_; }
    int deskHeight() const noexcept { return deskH_; }
    // The tallest a window may be on the desktop: the desktop under its menu bar; in the compact view, which
    // grows for a larger window, what the screen holds under it (unbounded where the host does not know).
    int windowRoom() const;
    // F11 (no Options entry): the host's full screen switched, the desktop sized for it.
    void toggleFullScreen();
    void setZoom(int percent);  // Options > Zoom: the host's zoom of the mode shown
    // Full screen at zoom `percent` holds the main window whole, under the menu bar; true out of full screen
    // or where the host does not say.
    bool zoomFits(int percent) const;
    void fitZoom();
    // Menu bar at the top of the desktop, as on a GEM desktop (ninth DAW test, item 101): the windows stay below it.
    static constexpr int kMenuH = gemui::MenuBar::kHeight;
    // Main window: 980 px wide, centred as in the prototype's page (body flex, align-items:center), 18 px below the
    // menu bar. It lost the menu row it had under its title, so its content keeps the prototype's places. The
    // positions in MainWindow.cpp count from its left edge. kWinX is its home place on the default desktop, where it is
    // laid out (layoutHome); on a wider one it opens centred too, at centredX().
    static constexpr int kWinW = 980, kWinX = (kWidth - kWinW) / 2, kWinY = kMenuH + 18;
    int centredX() const noexcept { return (deskW_ - kWinW) / 2; }
    // The compact Player view's desktop: as wide as Settings, the main window right under the menu bar and
    // stretched to the desktop's edges, without any band of desktop around it (Indus, 11/11/2026 04:07).
    static constexpr int kCompactW = 1000;
    static_assert(kCompactW % 8 == 0 && kCompactW >= kWinW);
    // Glide, Sweep and Time rows of the PITCH frame: three slider rows and their gaps, and the 4 px that the
    // rule between Delay and Glide adds. The four columns of frames are that much longer, and what lies under
    // them that much lower.
    static constexpr int kPitchGrowth = 3 * (16 + 6) + 4;
    static constexpr double kWheelSlot = 44;  // the place of each wheel of the keyboard
    // The INSTRUMENT frame (Indus, 05/11/2026 17:28-17:29), under GENERATOR since 20:21 (under ADSR
    // ENVELOPE before): its height (the first row 30 px under its top edge, the Instrument button, 6 px, the name, a
    // 12 px margin). GENERATOR is shorter by it and its 10 px gap: the columns end where they did, and the window keeps
    // its height (ten rows of the desktop hold it).
    static constexpr int kInstrumentFrame = 30 + 20 + 6 + 16 + 12;

    explicit MainWindow(Host& host);
    ~MainWindow() override;

    gemui::Desktop& desktop() noexcept { return desk_; }
    const gemui::MenuBar& menuBar() const noexcept { return menu_; }  // tests: the places of its titles

    // Message thread, at the editor's rate: reads the parameters, the non-automatable state and the engine status
    // again, advances the desktop's timers (menus, tooltips).
    void tick(double nowMs);
    // Frames a second the host asks for: 50 while the demo of the Information box plays, 30 otherwise.
    // Frames a second the editor asks for: 60, every animation at the screen's refresh (Indus, 20/11/2026 02:46;
    // 50 for the Information demo, then 60 for the Tracker and the Piano Roll Centered, and 30
    // otherwise before). Above 30, the frames come from the screen's refresh (StymEditor).
    int frameRate() const noexcept { return 60; }
    // The text of the demo's scroller.
    static std::string_view demoText() noexcept;
    // STYM2149 Synth's.
    static std::string_view synthDemoText() noexcept;

    // Window commands, also used by the capture tool and the tests.
    void pickGenerator(int generator);   // setEffect of the prototype
    void openMenu(int title);            // 0 Fuji, 1 File, 2 Edit, 3 Windows, 4 Options
    // The floating windows, in the order of the Windows menu: those of the Edit menu, then the scopes made.
    std::vector<gemui::FloatWindow*> floatWindows() noexcept;
    // Tooltip language (Settings window, Language, "tipLanguage" preference): "en", built in, or the code
    // of a language file, installed or in the user's Languages folder.
    const std::string& tipLanguage() const noexcept override { return langs_.tip(); }
    void setTipLanguage(std::string_view id) override;
    // Interface language (Settings window, Interface language, "uiLanguage" preference; Indus, 28/10/2026 03:06),
    // chosen apart from the tooltip language: "en", the base language built in, or the code of a language
    // file, whose entries of context "ui" translate the texts of the interface (gemui/Language.h). One for the process:
    // the windows are laid out again in it, those of another editor at its next tick.
    const std::string& uiLanguage() const noexcept override { return langs_.ui(); }
    void setUiLanguage(std::string_view id) override;
    void showChipAlert();
    // Target format (Indus, 10/11/2026 14:28): the tracker the project is written for, chosen in Options >
    // Target format (None in the Synth and Player views, which have no Song); what it cannot export is greyed out.
    // Choosing one asks whether the settings already in place that it cannot export stay (greyed out) or go. Its
    // indicator in the menu bar counts them with what its export, run without a file, would not play as heard.
    plugin::TargetFormat target() const noexcept override;
    void chooseTarget(plugin::TargetFormat t);
    void showTargetAlert();
    // Alert with one OK button (host errors: unreadable audio file...).
    void showMessage(std::string_view text, gemui::AlertIcon icon = gemui::AlertIcon::Stop) override;
    gemui::Desktop& playerDesk() noexcept override { return desk_; }
    // The Player view's with its own Computer: what its Settings and its rows read.
    const plugin::ParamValues& values() const noexcept override;
    // The project's own values, the host's: values() shows those the Song's curves play; a Cancel keeps
    // these (review of 26/11/2026).
    plugin::ParamValues projectValues() const;
    const plugin::NonParamState& extras() const noexcept override { return extras_; }
    // The host's notes shown live and Capture host.
    static constexpr double kHostFadeMs = 2000;  // a released note's frame stays that long in the Piano Roll
    void hostNoteIn(const std::array<uint8_t, 3>& message) { hostNote(message); }  // as the host sends it (tests)
    bool hostCapture() const noexcept { return hostCapture_; }
    bool hostLiveOn(int track, int note) const noexcept {  // a note the host holds on a track
        return track >= 0 && track < ymseq::kTracks && note >= 0 && note < 128 && hostLive_[size_t(track)][size_t(note)];
    }
    size_t hostSpanCount() const noexcept { return hostSpans_.size(); }
    void setHostCapture(bool on);  // both windows' buttons follow
    // Cancel of a window with OK and Cancel: the parameters `what` accepts set back to the snapshot's, and its
    // part of the non-automatable state put back, then everything read again.
    void putBack(const EditSnapshot& s, const PutBack& what);
    const Languages& languages() const noexcept override { return langs_; }
    // A sample file loaded by the host (Digidrums or DMA window): `fn` writes it into the state, after an alert when
    // the samples would then go past the memory of the Atari.
    void applySampleLoad(std::function<void(plugin::NonParamState&)> fn);
    // Octave of the keys (baseOct, from 0 to 9; the piano shows at most 6 of them): piano and keyboard drawing
    // rebuilt, notes held on the keyboard transposed in Follow unless `retune` is false (octave keys of the drawing).
    void setBaseOctave(int oct, bool retune = true);
    int baseOctave() const noexcept { return baseOct_; }
    // File > Demo songs (Indus, 14/11/2026, in place of Demo pattern): Frost Moon and Red Quartz (Authentic
    // YM, STE), Neon Tide and Pulse Engine (Extended YM, 16 ch), built by plugincore (DemoSongs.h) and loaded as a whole project, editable in the
    // Tracker, the sequencer and the Song window. In the standalone application a project with work in it stays: the
    // song opens in a new tab while one is free; otherwise it replaces the project, after a confirmation if that one
    // has work in it (demoSong). loadDemoSong: without the confirmation.
    void demoSong(plugin::DemoSong which);
    void loadDemoSong(plugin::DemoSong which);
    // The parameters or the non-automatable state differ from those of a new project (File > New, Close tab).
    // ignoreView: the view shown (Player, Studio, Synth) does not count, as for the Player view's To Studio.
    bool projectEdited(bool ignoreView = false) const;
    // New project (File > New, ^N): confirmation if anything differs from a new project (newProject), then
    // every setting, pattern, instrument and sample back to its default (doNew). The preferences stay.
    void newProject();
    void doNew();
    // Several projects open in the standalone application, one tab each at the bottom of the desktop when
    // there are two or more: File > New tab opens a new project beside the others, File > Close tab closes the
    // current one (after a confirmation when it differs from a new project), a tab's click switches to its project.
    // The project shown plays; the others wait with their undo history and their files. Not in a plugin.
    void newTab();
    // confirm: ask even when the project is unchanged (a project icon dropped on the trash).
    void closeTab(bool confirm = false);
    void switchProject(int i);
    int projectCount() const noexcept { return projects_.empty() ? 1 : int(projects_.size()); }
    int projectIndex() const noexcept { return projectIndex_; }
    static constexpr int kProjectsMenu = 6;  // number of the Projects menu, shown after File
    std::string projectName(int i) const;
    void lightKey(int note, bool on);    // key lit without playing (sequencer, captures)
    // Layout the computer keyboard plays and the Computer Keyboard window draws: the one chosen in Settings > Keyboard
    // layout, or the system's for Auto.
    std::string keyLayout() const;
    // Box of a control, by the prototype's id ("fxSel", "shapeSel", "srcSel", "chipTxt", "mFile", "seqWin"...); empty
    // if unknown or hidden.
    std::optional<gemui::Rect> rectOf(std::string_view id) const;
    // SOURCE controls greyed out because the sound does not use them, which the prototype left
    // black: the visual test compares them with the capture under their veil.
    std::vector<const gemui::Widget*> greyedSource() const;
    // Controls greyed out inside a dimmed frame (ADSR, ADSR ENVELOPE, VIBRATO of a percussion track), which the
    // prototype left as they are: compared under both veils.
    std::vector<const gemui::Widget*> greyedInert() const;
    // Control of the page by the prototype's id ($(): main window, then floating windows; tests).
    const gemui::Widget* widgetOf(std::string_view id) const { return findById(id); }
    // SID wave and Sync Buzzer steps of the GENERATOR frame (tests): the grid, the form of the SID wave
    // chosen in its menu, a step button, the Steps sliders ("waveSteps", "buzzSteps"), the Period slider of
    // the sine ("wavePeriod") and the Width slider of the square ("waveWidth").
    // The forms of the SID wave menu (24/10/2026): Base, the prototype's square, without settings; Square, a
    // square of Steps steps, the note's volume over Width of them; Sine, a Sine-SID of Period bars; Bounce, the
    // Sine-SID on the chip's levels; Custom, the bars drawn.
    using WaveForm = ymengine::SidForm;  // form of the SID wave
    static WaveForm waveFormOf(const ymengine::TrackPatch& p) noexcept;
    WaveForm waveForm() const noexcept;  // of the focused track
    const gemui::Button& waveFormButton() const noexcept { return waveForm_; }
    const gemui::Button& fmScaleButton() const noexcept { return fmScale_; }
    const SidWaveGrid& fmWave() const noexcept { return fmWave_; }
    const SidWaveGrid& sidWave() const noexcept { return sidWave_; }
    const gemui::Button& buzzStep(int k) const { return buzzStep_[size_t(k)]; }
    const gemui::Slider* stepsSlider(std::string_view id) const noexcept {
        return id == "waveSteps"   ? &waveSteps_
               : id == "buzzSteps"  ? &buzzLen_
               : id == "wavePeriod" ? &wavePeriod_
               : id == "waveWidth"  ? &waveWidth_
                                    : nullptr;
    }
    // Name of a track in its tab (YM channels in 3-channel mode, DMA1 to DMA8 for the DMA tracks).
    std::string trackTitle(int track) const { return trackName(track); }
    // Instrument row of the GENERATOR frame (tests): the number ("1" to "127"; "--") and the name field.
    const std::string& instrumentNumber() const noexcept { return insNum_.text(); }
    const gemui::TextField& instrumentName() const noexcept { return insName_; }
    // The close box of the standalone application's window (Indus, 26/10/2026 03:57): the Quit box of
    // File > Quit, once (a second click while it is open does nothing); nothing in a plugin.
    void requestQuit();
    bool quitAsked() const noexcept { return quitAsked_; }
    // Value of the SYSTEM "Note" line: "TP=… -> … Hz" of the newest note, "-" when no voice sounds.
    const std::string& noteReadout() const noexcept { return tpread_.text(); }
    // Lines of the SYSTEM MIDI monitor, oldest first, and the monitor (its history and scroll bar).
    std::vector<std::string> midiLog() const { return midiLog_.lines(); }
    MidiLog& midiMonitor() noexcept { return midiLog_; }
    // Floating windows.
    SeqWindow& sequencer() noexcept { return seq_; }
    void setTempo(double bpm);  // a script's
    SongWindow& songWindow() noexcept { return song_; }
    TrackerWindow& tracker() noexcept { return tracker_; }
    ArrangeWindow& arrange() noexcept { return arrange_; }
    // Drag and drop of Song entries between the windows that show the Song (Indus, 22/12/2026 03:26-03:29):
    // the Song window, the Sequencer's Song row, the Song column of the Tracker and of the Piano Roll, the Session's.
    // The window under `at` other than `source` comes in front and shows where an entry dropped there goes; returns
    // that place (0 to the Song's size), -1 none. A point far away clears every bar.
    int songDragOver(gemui::Point at, const gemui::Widget* source);
    // The menu of Song entry `line` of a Song column (Tracker, Piano Roll, Session): Jump to it, New
    // pattern, the patterns to insert before or after it, then the Song window's menu of that entry; after the last
    // entry, the patterns to add at the end.
    void songEntryMenu(int line, gemui::Box anchor, std::function<void()> jump);
    // New pattern of the toolbars: after the selected Song entry, at the end without one.
    void newPatternAfterSelection();
    // Track colours (Indus, 15/11/2026 18:35): one of a palette of 16 (trackColor), stored in the project and
    // shared by the Tracker, the Sequencer window and the Mixer; shown in the Color look only. trackTint: the track's
    // colour when one is set and the look is Color. trackColorItem: the Color submenu of a track's menu ("None" and the
    // 16 swatches), the entries of the track menus of these windows.
    bool trackTint(int track, gemui::Color& c) const;
    gemui::MenuItem trackColorItem(int track);
    // The track's own Step volume: Project (the setting's value named), Subtracted, Scaled; checkable items
    // for the menus of VOL in the Piano Roll and of a track's name in the Tracker.
    std::vector<gemui::MenuItem> stepVolItems(int track);
    void setTrackColor(int track, int index);
    // Pattern names and colours (Indus, 15/11/2026 23:25). patternTint: in the Color look, the pattern's own
    // colour, otherwise that of its first coloured track holding steps. colorMenu: a Color submenu ("None" and the 16
    // swatches) marking `cur`, each entry calling `pick` with its index.
    bool patternTint(int pattern, gemui::Color& c) const;
    gemui::MenuItem colorMenu(int cur, const std::function<void(int)>& pick);
    MixerWindow& mixer() noexcept { return mix_; }
    SurfaceLink& surface() noexcept { return surface_; }  // the Mixer's Mackie Control surface
    SurfaceLink& surfaceXt() noexcept { return surfaceXt_; }  // its extender
    const std::string& soundButtonText() const noexcept { return soundName_.text(); }  // Synth view
    ArpWindow& arpeggiator() noexcept { return arp_; }
    ModulationWindow& modulation() noexcept { return orn_; }
    KitWindow& drumKit() noexcept { return kit_; }
    PatchesWindow& patches() noexcept { return lib_; }
    InstrumentsWindow& instruments() noexcept { return ins_; }
    // The INS that a note typed in the Tracker or drawn in the Piano Roll takes: the track's instrument while
    // the Instruments window's Write INS is on (a preference), 0 otherwise.
    int writeIns(int track) const;
    DmaWindow& dmaWindow() noexcept { return dma_; }
    RecorderWindow& recorderWindow() noexcept { return recWin_; }
    YmPlayerWindow& ymPlayerWindow() noexcept { return ymWin_; }
    PlayerView& playerView() noexcept { return playerView_; }
    // The patterns of File > Play... and of the playlist's dialogues: PlayerHost::kPlayPatterns.
    // Main window moved by its title bar (third DAW test, item 25): top-left corner of its frame, kept on the
    // desktop, below the menu bar and never past its right and bottom edges; the plugin keeps the place as
    // long as it lives.
    void moveMainTo(int x, int y);
    // Desktop icons (floppy disks A and B, trash; ninth DAW test, item 102), for the tests and the capture tool.
    const std::array<gemui::DeskIcon, 3>& deskIcons() const noexcept { return deskIcons_; }
    // The shortcuts of the Player view's desktop, for the tests and the capture tool.
    DeskShortcuts& deskShortcuts() noexcept { return shortcuts_; }
    // The black and white desktop of the ST in high resolution, shown in Settings > Color mode > Monochrome; the
    // green one of the prototype in Color.
    bool monoDesktop() const;
    gemui::Point mainPlace() const noexcept { return {frame_.bounds().x, frame_.bounds().y}; }
    // Title of the main window: STYM2149, with the copy's number from 2 on, then the view: "STYM2149 [Synth]",
    // "STYM2149 (2) [Studio]", "STYM2149 [Player]" (Indus, 05/11/2026 02:18).
    const std::string& mainTitle() const noexcept { return title_.title(); }
    const gemui::WindowFrame& mainFrame() const noexcept { return frame_; }
    // Content of a file loaded into the YM Player (end of File > Play > YM or SNDH): YM PLAYER window opened, or an
    // alert if it is refused.
    void loadYmBytes(std::string_view bytes, const std::string& fileName);
    // Content of an imported MIDI file (end of File > Import > MIDI file, midiImport of the prototype): patterns,
    // Song, tracks and tempo replaced in one undo step, then the alert "MIDI imported", or "Unsupported MIDI file".
    // Patterns it replaces that hold notes: an alert asks first; then, for drums (channel 10) on a track that
    // plays neither Chipdrum nor Digidrum, a second one asks which of the two.
    // `box`: the choices of the box of File > Import > MIDI file (channels, drums, first pattern, merge,
    // velocities, Song, pattern length), `tempo` whether the file's tempo is set; no drum question then, and the
    // question about the notes replaced only without merge. Without it, the choices of a dropped file, as before.
    void loadMidiBytes(std::string_view bytes, const std::string& fileName,
                       std::optional<plugin::MidiImportOptions> box = std::nullopt, bool tempo = true);
    // The box of File > Import > MIDI file (Indus, 26/12/2026 06:49): a row per channel with notes (its
    // number, name and notes, then its track or Off), the drums' generator (with channel 10), the first pattern, Replace
    // or Merge, then Velocities as VOL, the file's tempo, Song entries and the pattern length; Import calls
    // loadMidiBytes with them, Cancel imports nothing. "Unsupported MIDI file" for a file without notes.
    void askMidiImport(const std::string& bytes, const std::string& fileName);
    // Files dropped on the window at `at`: on the drawing of the Digidrums or DMA window, the first file that
    // is not a MIDI file loads into its slot as Load does; in the Player view, the files the player plays go to
    // its playlist; on the lines of the Tracker or the grid of the Piano Roll, the first MIDI file writes only
    // its notes there (Shift in `mods`: the range is replaced); otherwise the first MIDI file is imported as by
    // File > Import > MIDI file. False if none applies.
    bool dropFiles(const std::vector<std::string>& paths, std::optional<gemui::Point> at = std::nullopt,
                   gemui::Modifiers mods = {});
    // Notes of a MIDI file dropped on the Tracker or the Piano Roll: written into the current pattern from
    // `track` and `step` (plugin::importMidiNotes), one undo step; "Unsupported MIDI file" when it has no notes.
    void dropMidiNotes(std::string_view bytes, int track, int step, bool replace);
    // Files given by the system: the command line, a double click on an associated file. A file of STYM2149
    // loads as by File > Load, the others go to dropFiles. False if none applies.
    bool openArguments(const std::vector<std::string>& paths);
    // inTab: a project read opens in a new tab (review 22/11/2026, R15).
    void loadPath(const std::string& path, std::optional<plugin::FileKind> kind, bool inTab = false);
    // A file chosen or dropped for a slot: when the slot holds a sample, a GEM box (Cancel by default) asks
    // first whether to replace it (Indus, 30/10/2026 02:50); then the host loads the file.
    void loadSampleFile(bool dma, int slot, const std::string& path);
    static bool isMidiFile(std::string_view path);
    // Content of a file imported by File > Import > Tracker song (Indus, 29/10/2026 21:37), whose format its
    // content gives: a maxYMiser song or voiceset (maxYmPair, then loadMaxYmBytes), a YM-Tracker song (loadYmtBytes),
    // a TTrak module (loadTtrakBytes), an Arkos Tracker song (loadArkosBytes), an XM, MOD, S3M or OKT
    // module (loadXmBytes); anything else is refused
    // with an alert.
    void loadTrackerBytes(const std::string& bytes, const std::string& path);
    // Content of an imported module (B5; MOD; S3M; OKT): patterns, Song, instruments and
    // DMA slots, tracks, STE machine and rate replaced in one undo step, then the alert "XM imported" ("MOD imported",
    // "S3M imported", "OKT imported"), or "XM not imported" (…) with the reason.
    // `subsong`: that of an Arkos Tracker song of samples.
    void loadXmBytes(std::string_view bytes, const std::string& fileName, plugin::ModuleFormat format,
                     int subsong = 0);
    // Content of a YM or SNDH file imported as patterns (end of File > Import > SNDH / YM file), its
    // format from its content: the subsong asked for an SNDH that has several, the tune read (the Atari emulated for an
    // SNDH) under the bee, the grid dialogue (frames per step, steps per pattern), then the conversion: patterns, Song,
    // instruments, Authentic 3ch with tracks 1 to 3, VBL rate and Tuning A4 replaced in one undo step, then the alert
    // "YM imported" or "SNDH imported", or "... not imported" with the reason. An SNDH that maxYMiser saved, one song
    // per subsong, is imported from the song it holds as loadMaxYmBytes does; the routine is played as above
    // if that song is refused.
    // `subsong`: the one the subsong box shows first (0: the file's default; To Studio, the one played).
    // known: the subsong `subsong` imported without its box (To Studio).
    void loadRegisterBytes(std::string_view bytes, const std::string& fileName, int subsong = 0, bool known = false);
    // Content of a maxYMiser song and of its voiceset (File > Import > Tracker song): converted under
    // the bee as a YM file is, without the grid dialogue (the rows are the steps), digidrums on track 4; then the alert
    // "maxYMiser song imported", or "maxYMiser song not imported" with the reason.
    void loadMaxYmBytes(std::string_view song, std::string_view voices, const std::string& fileName);
    // Export in progress (worker thread, bee): File > Export > Pattern and Song.
    bool exporting() const noexcept override { return job_.running(); }
    void cancelJob() override { job_.cancel(); }
    // Line of the register monitor: channel, sound (generator, or instrument chosen by Program Change), mode.
    const std::string& registerInfo() const noexcept { return regs_.info(); }
    const std::string& registerComputer() const noexcept { return regs_.computer(); }  // the Player view's
    const RegisterMonitor& registerMonitor() const noexcept { return regs_; }  // tests
    DigidrumWindow& digidrums() noexcept { return digi_; }
    SampleEditorWindow& sampleEditor() noexcept { return sampleEd_; }  // 
    CurveWindow& slideCurve() noexcept { return curveWin_; }
    // The Sync Buzzer's Timer B window: a second timer restarting the envelope with its own shape.
    PolymetryWindow& polymetry() noexcept { return poly_; }
    MidiMapWindow& midiMapWindow() noexcept { return midiWin_; }
    // The Session view: the clips (one pattern of one track) on a grid of tracks × patterns.
    SessionWindow& sessionWindow() noexcept { return session_; }
    KbdWindow& keyboardWindow() noexcept { return kbdWin_; }
    FxWindow& masterFxWindow() noexcept { return masterFx_; }  // Edit > Master FX
    FxWindow& trackFxWindow() noexcept { return trackFx_; }    // Edit > Track FX
    // TRACK FX (master false) or MASTER FX for one FX or SND cell of the Piano Roll, opened by its right click.
    FxWindow& stepFxWindow(bool master) noexcept { return master ? stepMasterFx_ : stepTrackFx_; }
    SettingsWindow& settingsWindow() noexcept { return settings_; }  // Options > Settings
    AudioSettingsWindow& audioSettingsWindow() noexcept { return audio_; }  // Options > Audio/MIDI settings
    // Settings > ST table of the Player view: pluginui::stTable, kStTableIds (TunePlayback.h).
    // A module (MOD, XM, S3M, OKT) the player holds plays again from its start, on the machine and through the table
    // now set.
    void replayModule() override { tunes_.replayModule(); }
    // State of the MIDI clock with Clock MIDI ext, shown under Clock in Settings > MIDI: waiting for
    // the engine status, then STOP or SYNC; empty with Clock Internal.
    // kClockStates: SettingsOwner.
    std::string clockState() const override;
    StepSoundWindow& stepSoundWindow() noexcept { return stepWin_; }  // right click on GEN, SRC, ENV
    // Pads of the main window (tests).
    const Pads& pads() const noexcept { return pads_; }
    const Scope& scope() const noexcept { return scope_; }
    const Keyboard& piano() const noexcept { return kbd_; }
    Keyboard& piano() noexcept { return kbd_; }
    // SHORTCUTS window (#helpWin, openHelp): ^/, ^? and the Shortcuts entry of the Fuji menu.
    HelpWindow& help() noexcept { return help_; }
    // Oscilloscope of a track (openScope): opened, or brought to the front if it already is; kMasterScope the main
    // output's, from the Master's oscilloscope in the Mixer (Indus, 05/12/2026 15:57).
    static constexpr int kMasterScope = plugin::kTracks;
    void openScope(int track);
    ScopeWindow* scopeWindow(int track) noexcept { return scopes_[size_t(track)].get(); }
    // Modifier keys held (Alt: scissors on the grid's notes, setCutCursor of the prototype).
    void setModifiers(const gemui::Modifiers& m);
    // MIDI learn (Options > MIDI learn): mode, learned map (shared by every project), text of the banner
    // (empty if it is hidden).
    void setMidiLearn(bool on);  // setLearn
    bool midiLearn() const noexcept { return learn_; }
    // Escape with a control armed: the control disarmed, MIDI learn still on to arm another.
    void disarmLearn();
    void clearMidiMap();         // Options > Clear MIDI map (the map shown in the MIDI map window)
    const plugin::MidiMap& midiMap() const noexcept { return midiMap_; }  // the user's
    // the project's map, the map in use (both merged, the one that comes first winning), the map the MIDI map
    // window shows and learns into, which map comes first (0 the user's, 1 the project's, kept with the project).
    const plugin::MidiMap& projectMidiMap() const noexcept { return projMidi_; }
    const plugin::MidiMap& activeMidiMap() const noexcept { return midiActive_; }
    // Controllers described by files: the factory's merged with the user's (Host::controllersFolder), read at
    // the start, by reloadControllers and when a file of the user's folder changes (looked at every 2 s); the user's
    // folders that do not read, with the reason. openControllersFolder shows the folder; copyControllerToUser copies a
    // controller's files there (its folder named by its id) and returns the folder ("" if it cannot be written).
    const std::vector<plugin::ControllerDef>& controllers() const noexcept { return controllers_; }
    const std::vector<std::pair<std::string, std::string>>& controllerErrors() const noexcept {
        return controllerErrors_;
    }
    void reloadControllers();
    void openControllersFolder();
    // A controller in one .stymctl file (Indus, 13/12/2026 14:20): the one in use exported (its name and
    // author asked), a file installed in the user's folder (Replace or Keep both when its id is there).
    void exportController();
    void chooseControllerToImport();
    void importController(const std::string& path);
    // The controllers' ports and roles of the project: those of now, as NonParamState::controllers keeps them
    // (the lines of ports not there now kept); given back to the ports there (preference ctrlProject).
    // The controller dedicated to each window: its port, "" for none; one controller a window.
    std::string windowController(const std::string& window) const;
    void setWindowController(const std::string& window, const std::string& port);
    std::string controllerSetup() const;
    void applyControllerSetup(const std::string& setup);
    std::string copyControllerToUser(const std::string& id);
    // A controller's map: the event applied by its bindings as the map in use would (applyMidiEvent); false
    // when none takes it.
    bool applyBindings(plugin::MidiMap& map, std::vector<plugin::MidiFollow>& follow, const plugin::LearnEvent& e,
                       bool keepParam = false);
    // The MIDI map by window (Indus, 27/12/2026): the windows a control can be in, in the menu's order, and
    // the window of a control's id ("Commands" for a command or a menu entry, "Other" when it is found nowhere).
    static const std::vector<std::string>& midiWindowNames();
    std::string midiWindowOf(std::string_view id) const;
    // A click on a control's text in the MIDI map: its window opened, the green frame around it for 2 s.
    void showMidiTarget(const std::string& id);
    void openMidiWindow(const std::string& id);  // the window of a control opened, if closed
    bool midiTargetShown() const noexcept { return !midiShow_.empty(); }
    const plugin::MidiMap& shownMidiMap() const noexcept { return midiProjectShown() ? projMidi_ : midiMap_; }
    bool midiProjectShown() const;
    void setMidiProjectShown(bool on);
    int midiFirst() const noexcept { return extras_.midiFirst ? 1 : 0; }
    void setMidiFirst(int first);
    // An edit of the map shown: saved (preferences or project), the map in use rebuilt and given to the host.
    void editMidiMap(const std::function<void(plugin::MidiMap&)>& edit);
    // The binding `index` of the map shown learned again by the next message (MIDI learn turned on); the one waiting.
    void relearnBinding(int index);
    std::optional<int> relearning() const;
    // A control, menu entry or command armed by its id, MIDI learn turned on.
    void armMidiLearn(const std::string& id, bool range);
    void saveMidiPreset();                         // a name asked, the map shown kept under it
    void deleteMidiPreset(const std::string& name);
    void setFeedbackPort(const std::string& port);  // "" none
    // A learned command ("cmd:playStop") or menu entry ("menu:3/Undo"); false when it is unknown or unavailable.
    bool runMidiCommand(const std::string& id);
    // The messages learned for a control, for its tooltip ("" none).
    std::string midiTip(const gemui::Widget& w) const;
    void openMidiMap();
    // Settings > Controllers (Indus, 12/12/2026 20:46-21:01, every choice about a controller in one place, a tab
    // of Settings): the window opened on that tab, and the tab's rows (SettingsOwner, ControllerSettings.cpp).
    void openControllers();
    std::vector<gemui::MenuItem> controllerItems(std::string_view id, int& checked) override;
    static std::string brandOf(const plugin::ControllerDef& d);
    std::string controllerBrand() const;
    void settingsClosed() override;  // a brand picked without its model forgotten
    std::string controllerValue(std::string_view id) const override;
    double mainWindowWidth() const override { return frame_.box().w; }
    bool controllerEnabled(std::string_view id) const override;
    std::string controllerSaved(std::string_view id) const override;
    void controllerRestore(std::string_view id, const std::string& value) override;
    // Settings of: the rows of one controller run with it as the Session's own.
    static bool perController(std::string_view id);
    bool controllerRowOfOne(std::string_view id) const override { return perController(id); }
    void controllerReadAll(bool begin) override;
    std::string editedController() const;
    // Runs `f` with the controller of Settings of as the Session's own (S1 of review).
    template <class F> void onController(const std::string& port, F&& f) const {
        const_cast<SessionWindow&>(session_).asController(port, std::forward<F>(f));
    }
    std::string ctrlEdited_;  // the controller chosen in Settings of ("": the first one)
    // The rows of the controller shown, read once for a whole refresh of Settings (O1 of review).
    struct CtrlRead {
        std::map<std::string, std::string, std::less<>> value;
        std::map<std::string, bool, std::less<>> enabled;
        std::map<std::string, std::pair<std::vector<gemui::MenuItem>, int>, std::less<>> items;
        std::string port;
        int depth = 0;
    };
    mutable CtrlRead ctrlRead_;
    std::vector<gemui::MenuItem> controllerItemsOf(std::string_view id, int& checked);
    std::string controllerValueOf(std::string_view id) const;
    bool controllerEnabledOf(std::string_view id) const;
    std::string controllerSavedOf(std::string_view id) const;
    void controllerRestoreOf(std::string_view id, const std::string& value);
    int controllerPorts() const override;  // the PORTS frame
    std::string controllerLabel(std::string_view id) const override;
    PortScout& scout() noexcept { return scout_; }
    std::string learnBadge() const { return badge_.visible() ? badge_.text() : std::string(); }

    void paint(gemui::Painter& p) override;      // desktop background
    void paintOver(gemui::Painter& p) override;  // outline of a desktop icon being dragged, above the windows
    bool keyDown(const gemui::KeyEvent& e) override;
    void keyUp(const gemui::KeyEvent& e) override;

private:
    friend class SeqWindow;
    friend class SeqGrid;
    friend class SeqOverview;
    friend class SongWindow;
    friend class TrackerWindow;
    friend class ArrangeWindow;
    friend class ArrangeView;
    friend class ArrangeMap;
    friend class TrackerGrid;
    friend class MixerWindow;
    friend class ArpWindow;
    friend class ModulationWindow;
    friend class KitWindow;
    friend class PatchesWindow;
    friend class InstrumentsWindow;
    friend class SequencesPanel;
    friend class LfoPanel;
    friend class DmaWindow;
    friend class SampleEditorWindow;
    friend class RecorderWindow;
    friend class YmPlayerWindow;
    friend class PlayerPanel;
    friend class PlayerView;
    friend class DigidrumWindow;
    friend class CurveWindow;
    friend class PolymetryWindow;
    friend class MidiMapWindow;
    friend class SessionWindow;
    friend class ControllerLink;
    friend class SurfaceLink;
    friend class PortScout;
    friend class KbdWindow;
    friend class FxWindow;
    friend class MasteringPanel;
    friend class StepSoundWindow;
    friend class SettingsWindow;
    friend class KeysPanel;

    struct Held {
        bool mouse;  // played on the piano (otherwise the Computer Keyboard or a pad); with Latch, one at a time
    };

    // Reading from the host.
    float pv(plugin::Global g) const noexcept override { return values_[size_t(plugin::paramIndex(g))]; }
    float pv(plugin::Track f) const noexcept { return values_[size_t(plugin::paramIndex(cur_, f))]; }
    int iv(plugin::Global g) const noexcept override;
    int iv(plugin::Track f) const noexcept;
    int iv(int track, plugin::Track f) const noexcept;
    // Clock that the sequencer follows: MIDI when the Clock selector is "MIDI ext", otherwise the state's.
    ymengine::SeqClock seqClock() const noexcept;
    bool mode3() const noexcept override;
    int studioTracks() const noexcept;  // tracks of the studio mode, 16 to 64; 0 in Authentic
    int ledsShown() const noexcept;     // LEDs of the Voices row: 16 to 64
    int chips() const noexcept;
    int voices() const noexcept;  // available tracks (4 per chip in 3-channel mode, + 8 DMA with the STE; or 16)
    bool ste() const noexcept override;    // STE machine (Computer)
    int steCount() const noexcept;         // STE machines: up to 5 in Multi-PSG
    int steMask() const noexcept;          // the chips whose machine is an STE
    bool mixSilenced(int track) const noexcept;  // a YM track of chip 1 under Sample Mix YM
    void setSampleMix(int mix);                  // Off, YM, DMA
    bool dmaTrack(int track) const noexcept;  // DMA track in 3-channel mode with the STE
    // The track's VOL takes steps off (Subtracted step volume), and the VOL a MIDI velocity records there
    // (Scaled or Subtracted, so that the note plays back as it sounded; bug review 04/12/2026).
    bool velocitySubtracts(int track) const noexcept;
    int velocityVol(int track, int velocity) const noexcept;
    bool scopeShown() const;                  // Options > Oscilloscope (preference "mainScope", on by default)
    bool spectrumShown() const;  // Options > Spectrum analyser (preference "mainSpectrum", off by default)
    bool scopeTrack() const;                  // the oscilloscope shows the focused track, the main output by default
    bool scopeMerged() const;                 // one trace of a stereo source, off by default
    bool scopeStereo() const;                 // the oscilloscope's source can be stereo: Merge enabled
    void refreshScope();                      // the oscilloscope's buttons and trace from scopeFeed_
    bool regsShown() const override;                   // Options > Register monitor (preference "mainRegs", on by default)
    bool keysShown() const;  // Options > Keyboard (preference "mainKeys", on by default)
    bool noteShown() const;                   // Options > Note monitor (preference "mainNote", on by default)
    bool midiShown() const;                   // Options > MIDI monitor (preference "mainMidi", on by default)
    bool infoDemoShown() const;  // Options > Information demo (preference "infoDemo", on by default)
    int midiLines() const override;  // Settings > MIDI monitor: lines it keeps ("midiLines"; Custom)
    int dmaSlot(int track) const noexcept;    // DMA sample played by the track
    // Digidrum played by pad (drum row) `pad` of track `track` (TrackPatch::digiPads).
    int digiPad(int track, int pad) const noexcept;
    // Memory of the Atari the samples take now, and with a state, voice mode and machine to come.
    plugin::SteMemory memory() const noexcept;
    // Before a change of the samples, the voice mode, the machine or the memory: when it would silence samples
    // that are heard now, a GEM box (Cancel by default) says so first, and `apply` runs on Proceed; otherwise at once.
    void confirmMemory(const plugin::NonParamState& next, ymengine::VoiceMode mode, bool ste,
                       std::function<void()> apply);
    void confirmMemory(const std::function<void(plugin::NonParamState&)>& change, std::function<void()> apply) override;
    // "1234 KB of 3968 KB": the memory line of the Digidrums and DMA windows in the 3-channel modes.
    std::string memoryText() const;
    int generator() const noexcept;
    bool drumTrack() const noexcept;
    bool chipdrumTrack() const noexcept;
    bool adsrChip() const noexcept;
    double msPerTick() const noexcept;
    int srcIndex() const noexcept;  // entry of the Source menu; -1: no square, no noise, fixed volume

    // Writing: one setting = one gesture.
    void set(int index, float plain) override;
    void set(plugin::Global g, float plain) { set(plugin::paramIndex(g), plain); }
    void set(plugin::Track f, float plain) { set(plugin::paramIndex(cur_, f), plain); }
    void bindSlider(gemui::Slider& s, std::function<void(double)> apply);

    // Building and updating.
    void build();
    void buildMenus();
    void wireControls();
    void refresh() override;
    void layout() override;
    void layoutHome();  // layout at the window's home place (kWinX, kWinY)
    void placeEnvHz();  // the Env freq value and its unit at the right end of the row of EP =
    void refreshEngineStatus(const plugin::EngineStatus& t);
    void refreshRegisters() override;
    void refreshChip();

    // Actions.
    void focusTrack(int track);
    // The mixer's Mute or Solo of a track switched (the M and S of the Tracker's heads and of the Sequencer window).
    void toggleTrackMix(int track, bool solo);
    void tabClicked(int track);
    void tabMenu(int track, gemui::Point at);
    void setAllEnabled(bool on);
    void copyTrack(int track);
    void pasteTrack(int track);
    void renameTrack(int track);
    // Freeze: the track's part of the current pattern rendered into a DMA sample that a DMA track plays,
    // the track muted (Freeze.h); one undo step. The render runs on the worker thread.
    void freezeTrack(int track);
    void trackMenu(const gemui::Box& anchor);  // chanMenu: track played from the keyboard, under the key or the pad
    // `sounded`: already played by the grid's port on its MIDI thread: no screen MIDI, the rest as usual.
    void press(int note, int velocity, bool mouse, bool sounded = false);
    int lastNote() const noexcept { return lastNote_; }  // the last note played (-1 none)
    void release(int note, bool sounded = false);
    // The pitch bend and modulation wheels of the piano keyboard: v from -8192 to 8191 sent as a pitch bend,
    // v from 0 to 127 as CC 1, both through the host as screen MIDI.
    void wheelBend(int v);
    void wheelMod(int v);
    void followWheel(const std::array<uint8_t, 3>& m);
    int computerSent_ = -2;
    mutable plugin::ParamValues viewValues_{};  // values() in the Player view
    void sendPlayerComputer();  // the Player view's Computer given to the player // a keyboard's pitch bend or CC 1, shown
    // Pad of a percussion track (pads, Computer Keyboard): note kPadNote + pad; a Digidrum pad selects its slot.
    static constexpr int kPadNote = ymengine::kPadNote;
    void pressPad(int pad);
    void forceRelease(int note, bool sounded = false);
    void unlightPad(int pad);
    void hostNote(const std::array<uint8_t, 3>& message);  // host note (onMIDI: press, release)
    void padHit(int pad, bool down, int velocity);          // a drum pad 0-15 lit and recorded
    void followOctave(int note);  // the piano brought to a note played on a MIDI keyboard
    // seqKbdLight, seqKbdClear: notes of the focused track's played step lit on the piano (the pads for percussion)
    // and the keyboard drawing; a tie keeps the root, a chord voice stays lit for its steps; step < 0
    // (stop): everything goes dark.
    void seqKbdLight(int step);
    bool seqLit(int note) const;  // piano key lit by the sequencer
    void releaseAll();
    void manPanic();
    void panic();
    void notAvailable(std::string_view what);
    // File menu: Load, Save and Save as of a project, a pattern, a Song or a kit, in the binary
    // format (no JSON). Save rewrites the file of the last Save or Save as of that kind, otherwise opens
    // the dialog like Save as.
    void loadFile(plugin::FileKind kind);
    // `saved`: called once the file is written (To Studio after its save).
    void saveFile(plugin::FileKind kind, bool ask, std::function<void()> saved = {});
    void putFile(const plugin::NativeRead& r);  // file read put in place
    // File > Configuration of the standalone application: Load, Save and Save as of the whole state it reopens
    // at its start (.stymcfg); Save rewrites this copy's configuration file, otherwise asks like Save as.
    void loadConfiguration();
    void saveConfiguration(bool ask);
    // Host dialogs (FileChooser) of the patch library (JSON, Import and Export of the Patches window): file chosen then
    // read (its text to `read`); file chosen then written, ".json" added if it is missing (ensureJson), and remembered
    // for the next dialog. writeFile: an alert if the file cannot be written.
    void openPatchLibrary(std::function<void(const std::string& text)> read);
    void savePatchLibrary(std::string text);
    bool writeFile(const std::string& path, std::string_view bytes);
    // File > Play..., a file of the Player view's playlist, the content of a file
    // played: TunePlayback (tunes_).
    void playFile() override { tunes_.playFile(); }
    // The Player view's To Studio (Indus, 27/11/2026): the title played read again from its file and imported
    // as File > Import does (a STYM2149 file loaded as File > Load), the Studio shown; a project with changes first
    // offers Save, Don't save or Cancel.
    bool hasStudio() const noexcept override { return !host_.synthApp(); }
    bool playedImportable(const Host::YmPlayer& y) const override;
    void importPlayed() override;
    void playBytes(const std::string& bytes, const std::string& path) { tunes_.playBytes(bytes, path); }
    void playPath(const std::string& path, bool start = false) override { tunes_.playPath(path, start); }
    // A tune loaded: shown in the Player view when it is the one shown, otherwise in the YM/MOD PLAYER window.
    void showPlayer();
    // File > Import > MIDI file: host dialog, file read then given to loadMidiBytes.
    void importMidi();
    // The converted project put in place; `drums`: generator of the channel 10 track.
    // Start of the transport after an import that replaced the Song while playing in Song mode.
    void restartImportedSong(bool wasPlaying);
    // tempo: -1 the file's tempo unless other tracks hold notes, 0 never, 1 always (the box).
    void applyMidiImport(const ymseq::Project& converted, const plugin::MidiImport& r, const std::string& fileName,
                         ymengine::Generator drums, int tempo = -1);
    // File > Import > Tracker song (Indus, 29/10/2026 21:37): one host dialog for every tracker format, the file
    // read then given to loadTrackerBytes.
    void importTracker();
    // File > Import > Replay BIN: a Replay BIN or a .SYR module written by STYM2149, back into a project.
    void importReplayBin();
    void loadReplayBinBytes(std::span<const uint8_t> data, const std::string& fileName);
    // File > Import > SNDH / YM file (one entry): host dialog, file read then given to
    // loadRegisterBytes; the steps after it.
    void importRegisters();
    void readRegisterTune(std::shared_ptr<const plugin::YmTune> tune, int subsong);
    // Several subsongs: the box that picks them, then their frames, each imported as a Song of its own.
    void askSubsong(std::shared_ptr<const plugin::YmTune> tune, const std::string& bytes, const std::string& fileName,
                    int value, bool known = false);
    // back: what Cancel does (the Subsong to import box again).
    void chooseSubsongs(std::shared_ptr<const plugin::YmTune> tune, std::function<void()> back = {});
    void readRegisterTunes(std::shared_ptr<const plugin::YmTune> tune, std::vector<int> subsongs);
    // `subsongs`: the number of each of `tunes` when several are imported, empty for one; `guesses`: the
    // grid guessed for each, offered in its own tab; `dropped`, those picked that could not be read.
    void registerGridDialog(std::vector<std::shared_ptr<const plugin::RegisterTune>> tunes, std::vector<int> subsongs,
                            std::vector<plugin::RegisterGrid> guesses, const std::string& fileName, char kind,
                            std::vector<int> dropped = {},
                            std::vector<std::shared_ptr<const plugin::RegisterTune>> ticks = {},
                            std::vector<plugin::RegisterGrid> tickGuesses = {},
                            std::vector<std::string> droppedWhy = {});  // the reason of each of `dropped`
    // `message`: the lines of the alert that ends the import; `tabs`: a tab per subsong under them.
    void applyRegisterImport(const plugin::NonParamState& converted, const plugin::RegisterImport& r,
                             std::vector<std::string> message, std::vector<gemui::Alert::Spec::Tab> tabs = {});
    // After the memory alert, if any: the import written in one undo step, then the alert that ends it.
    void commitRegisterImport(const plugin::NonParamState& converted, const plugin::RegisterImport& r,
                              std::vector<std::string> message, std::vector<gemui::Alert::Spec::Tab> tabs = {});
    // The memory alert of the converted module, if any, then applyXmImport.
    void confirmXmImport(std::shared_ptr<plugin::NonParamState> converted, std::shared_ptr<const plugin::XmImport> m,
                         const std::string& fileName);
    void applyXmImport(const plugin::NonParamState& converted, const plugin::XmImport& m, const std::string& fileName);
    // Parameters that a YM, SNDH or maxYMiser import sets besides On and Generator, in the order of its undo step.
    static std::vector<int> registerImportParams();
    // A maxYMiser song (.MYS) or its voiceset (.MYV) chosen: the other one of the same name read beside it, or
    // asked for in a second dialogue (File > Import > Tracker song and File > Play).
    using MaxYmUse = TunePlayback::MaxYmUse;
    void maxYmPair(const std::string& path, const std::string& bytes, MaxYmUse use) {
        TunePlayback::maxYmPair(*this, path, bytes, std::move(use));
    }
    // The same for the score and the samples of a Quartet song.
    void quartetPair(const std::string& path, const std::string& bytes, TunePlayback::QuartetUse use) {
        TunePlayback::quartetPair(*this, path, bytes, std::move(use));
    }
    // A maxYMiser song and its voiceset converted under the bee, on a copy of the project, then put in place with the
    // alert "maxYMiser song imported"; if the conversion refuses them, `orElse` runs, or without it the alert "maxYMiser
    // song not imported" says why.
    void convertMaxYm(std::shared_ptr<const ymio::MaxYmSong> song, const std::string& fileName,
                      std::function<void()> orElse = {});
    // A YM-Tracker song given to File > Import > Tracker song: read here, converted under the bee on a copy of
    // the project, then put in place with the alert "YM-Tracker song imported" (or "not imported" and why).
    void loadYmtBytes(std::span<const uint8_t> data, const std::string& fileName);
    // A TTrak module given to File > Import > Tracker song: read here, played once through by our model of its
    // routine and converted under the bee on a copy of the project, then put in place with the alert "TTrak module
    // imported" (or "not imported" and why).
    void loadTtrakBytes(std::span<const uint8_t> data, const std::string& fileName);
    // An Arkos Tracker song given to File > Import > Tracker song: read here, its subsong asked for when it has
    // several, played once through by the port of Arkos Tracker 3's player and converted under the bee on a copy of
    // the project, then put in place with the alert "Arkos Tracker song imported" (or "not imported" and why).
    void loadArkosBytes(std::span<const uint8_t> data, const std::string& fileName);
    // A subsong of samples goes to loadXmBytes as a module.
    void importArkosSubsong(std::shared_ptr<const ymio::ArkosSong> song, std::shared_ptr<const std::string> bytes,
                            int subsong, const std::string& fileName);
    // Alert for a file written by a newer version of STYM2149.
    void newerFileAlert();
    // File > Export > Pattern > MIDI and Export > Song > MIDI (exportMidi, exportSongMidi of the prototype): host
    // dialog, then offline render and file written by the worker thread, alert at the end. `track` (MIDI track):
    // the focused track alone.
    void exportMidi(bool song, bool track = false);
    // File > Export > Pattern and Song, WAV and Stems (ZIP): GEM dialog of the format and the
    // rate, kept in the preferences, then host dialog and render by the worker thread.
    // range: entries of the Song rendered alone (Song window), {-1, -1} the whole Song.
    void exportAudio(bool stems, bool song, std::pair<int, int> range = {-1, -1});
    void saveAudio(bool stems, bool song, const plugin::WavSettings& settings, std::pair<int, int> range = {-1, -1});
    // File > Export > Song > MP3 and FLAC, and the Song window's Export as MP3 / FLAC of a range of entries:
    // a GEM dialogue (bitrate or bits, rate, title and author kept in the project's tags), the host's dialogue, then
    // plugin::exportProject on the worker thread (one pass of the Song, tagged as the Player's export tags it).
    void exportSongCompressed(plugin::PlayerFormat format, std::pair<int, int> range = {-1, -1});
    void saveSongCompressed(const plugin::PlayerExportSettings& settings, const plugin::PlayerFileTags& tags,
                            std::pair<int, int> range);
    // An audio file chosen, written by writeAudioFile (S-1): its render on the worker thread, and the alert's
    // title, its line of what was written, and its note when the file's size limit cut it.
    struct AudioFile {
        std::string path;
        std::pair<int, int> range{-1, -1};  // Song entries kept, -1: all
        bool stems = false;                 // no stem written: "No tracks with notes."
        std::string title, limit;
        std::function<std::optional<plugin::AudioExport>(const plugin::ParamValues&, const plugin::NonParamState&,
                                                          ymio::ByteSink&, const std::atomic<bool>&)>
            render;
        std::function<std::string(const plugin::AudioExport&)> what;
    };
    void writeAudioFile(AudioFile file);
    // Record of the YM PLAYER window's export: dialogue of the host (`name` suggested, without its extension),
    // then the render written as it goes by the worker thread, alert at the end.
    void exportPlayer(const plugin::PlayerExportSettings& settings, const std::string& name) override {
        tunes_.exportPlayer(settings, name);
    }
    // File > Export > Song > VBL dump, YM3, YM6, SNDH and the recorder's take from the Recorder
    // window: host dialog, capture and file written by the worker thread, alert at the end.
    void exportRegisters(plugin::RegisterFormat format);
    // The headers of an SNDH or a YM6, kept in the project, then `then`; the host dialog of the file.
    void tuneTagsBox(plugin::RegisterFormat format, std::function<void()> then);
    void chooseRegisterFile(plugin::RegisterFormat format);
    // File > Export > Song > Replay BIN: the box of the routine's parts (GEM check boxes), host dialog for
    // the .BIN, routine and module put together by the worker thread, alert at the end.
    void exportReplayBin();
    // File > Export > Song > maxYMiser: host dialog for the song (.MYS), its voiceset (.MYV) written beside it
    // under the same name; capture and conversion by the worker thread, alert at the end.
    void exportMaxYm();
    // File > Export > Song > YM-Tracker: host dialog for the song (.ymt), named after the file; conversion by
    // the worker thread, alert at the end.
    void exportYmt();
    // File > Export > Song > TTrak: host dialog for the module (.TPM), its title the name of the file; capture,
    // conversion and comparison by the worker thread, alert at the end.
    void exportTtrak();
    // File > Export > Song > Arkos Tracker: host dialog for the song (.aks), its title the name of the file;
    // capture, conversion and comparison by the worker thread, alert at the end; one PSG per chip or per group of
    // four tracks.
    void exportArkos();
    void exportTakeFile(plugin::RegisterFormat format);
    void finishRegisters(plugin::RegisterFormat format, const std::string& path, const plugin::RegisterFile& file);
    // Starts a long job (bee); alert if one is already running.
    bool startJob(BackgroundJob::Work work, std::function<void()> done) override;
    void confirmQuit();
    // Tab: the open window at the back comes to the front, Shift+Tab sends the front one to the back.
    bool cycleWindows(bool back);
    void showInfo();
    void selectSlot(int slot);
    void selectDmaSlot(int slot);
    // Right click on a Digidrum pad of the GENERATOR frame: the Digidrum it plays, from a menu of those loaded
    // or by its number.
    void digiPadMenu(int pad, gemui::Widget& anchor);
    // ST channel of Digidrum `slot` (0 to 2, or ymengine::kDigidrumChannelTrack: the Digidrum track's), one undo step.
    void setDigiChannel(int slot, int channel);
    void setDigiPad(int pad, int slot);
    // Pages of the pads: page p gives pads 1 to 8 the Digidrums from digiPageStart(p) + 1, the last page ending
    // on the last slot of the project (127 by default, up to 255). digiPageOf: the page whose Digidrums the pads
    // of `track` play, otherwise that of pad 1.
    int digiPages() const noexcept;
    int digiPageStart(int page) const noexcept;
    int digiPageOf(int track) const noexcept;
    void setDigiPage(int page);
    void setComputer(int machine) override;  // 0 ST, 1 STE, of the machine chosen
    int machines() const override;
    int machine() const override;
    void setMachine(int chip) override;
    void setMachineComputer(int chip, int ste) override;
    // Settings > Chip clock > Custom: frequency typed in a prompt box, then the Custom clock.
    void customClock() override;
    // Settings > MIDI monitor > Custom: the lines it keeps, typed in a prompt box, 1 to MidiLog::kKeptMax.
    void customMidiLines() override;
    void customVbl() override;  // Settings > VBL frequency > Custom
    void customFrames() override;  // Settings > Frames played > n of m
    // Clear of the MIDI monitor's row: a GEM box asks first, then every line goes.
    void midiLogMenu(gemui::Point at);  // right click on the MIDI monitor
    void clearMidiLog();
    // kFirstAyClock, kTimerFree, clockMHz, paramItems: SettingsOwner.
    // The generators of the focused track (the GENERATOR button and Edit > Generator), with their Shift + ^
    // keys; one this track cannot play is greyed with the reason. `checked` gets the entry of the current one.
    std::vector<gemui::MenuItem> generatorItems(int& checked);
    // columns: a long list (the 127 instruments) in as many columns as the desktop's height needs.
    void popup(gemui::Widget& anchor, std::vector<gemui::MenuItem> items, int checked, bool columns = false) override;
    // Menu whose entries write into the focused track: they act only while that track is still the focused one.
    void trackPopup(gemui::Widget& anchor, std::vector<gemui::MenuItem> items, int checked, bool columns = false);
    // Factory menus: only the sounds that Authentic 3ch and Multi-PSG play whole (preference).
    bool factoryAuthenticOnly() const;
    static constexpr std::string_view kFactoryAuthenticPref = "factoryAuthentic3ch";
    // Preference of Options > Compact view in the Synth view: the compact desktop of the Player view.
    static constexpr std::string_view kSynthCompactPref = "synthCompact";
    // Settings > Color mode: st (Monochrome) or falcon (Color).
    static constexpr std::string_view kLookPref = "look";
    std::function<bool()> stillFocused() const;
    // SID Voice and Sync Buzzer settings of the focused track: a patch edit, one undo step
    // (nothing on a percussion track); a preset (BuzzerPresets.h) in one undo step; the shape of a Sync Buzzer step.
    void editPatch(const std::function<void(ymengine::TrackPatch&)>& fn);
    void applyBuzzerPreset(int k);
    // Menus of a Sync Buzzer step's shape and of the buzzer presets, at `anchor` (the GENERATOR frame's button, or
    // that of the step settings window).
    void buzzStepMenu(int step, gemui::Widget& anchor);
    void buzPresetsMenu(gemui::Widget& anchor);
    void buzTbShapeMenu(gemui::Button& anchor);  // pop-up of the R13 shapes of Timer B under its menu
    void waveFormMenu(gemui::Widget& anchor);  // Base, Square, Sine, Bounce, Custom
    void fmScaleMenu(gemui::Widget& anchor);   // Ratios, Semitones
    void subMenu();                            // the sub-oscillator: Off, -1 oct, -2 oct
    void kitInstMenu();                        // the drums of the kit, Kick to Tom 2
    bool fmSemitones() const noexcept;         // the focused track's FM wave is in semitones
    void setWaveForm(WaveForm f);

    // Floating windows and sequencer.
    void pullExtras() override;        // reads the non-automatable state again at once (after a modification)
    // The player switched to pattern idx: the state follows it through Host::followPattern and the window's
    // copy changes the same way in place, without reading the whole state again; editExtras and pullExtras otherwise.
    void followPattern(int idx);
    void syncWindowButtons() override; // each window button pressed while its window is open
    // A click on a window's button: opens it, or closes it when open; the buttons and their windows.
    void toggleWindow(gemui::FloatWindow& win, const std::function<void()>& show);
    std::vector<std::pair<gemui::Button*, gemui::FloatWindow*>> windowButtons();
    void openSong();
    void openCurve();
    void songStep(int dir);     // previous or next entry of the Song
    void previewNote(int note, int velocity = 110); // short preview of a note written in the grid (melodic track)
    // An undo entry of e's kind and target (a track or the mix) holding their current state (chanUndoEntry,
    // mixUndoEntry).
    UndoEntry undoEntryLike(const UndoEntry& e) const;
    // The undo step of a Cancel (UndoEntry::kCancelStep): the parts of `e` as they are now, and put back.
    UndoEntry cancelEntryLike(const UndoEntry& e) const;
    void applyCancelEntry(const UndoEntry& e);
    // Undo step of the focused track (curSnap of the prototype): armCur keeps its state (at each press in the main
    // window or the Arpeggiator, at each key), pushCur pushes it if it has changed since, then forgets it.
    void armCur();
    void pushCur();
    // The Modulation window on a pitch table of the bank (EditorSession::ornTable, 0 when that table is
    // empty or gone): modPatch is then the focused track's sound with the ARP, PER and FIX rows, the length, the loop
    // and the speed of that table, which is what the window and its sequence rows show; editModPatch writes those
    // back to the table and leaves the sound alone. With no table, the sound itself. The undo step of the track
    // holds the bank while a table is edited; editBank is one such step around a change of the bank itself.
    int modTable() const noexcept;
    // Pitch table k of the bank as the menus and the tooltips name it, "3 Major" (its Mxx is one more: M04); empty:
    // no such table, or an empty slot.
    std::string pitchTableLabel(int k) const;
    const ymengine::TrackPatch& modPatch() const noexcept;
    void editModPatch(const std::function<void(ymengine::TrackPatch&)>& fn);
    void editBank(const std::function<void(std::vector<ymseq::PitchSlot>&)>& fn);
    // Loads a Patches entry into the focused track (libApply), one undo step of the track: the Patches window, the
    // factory sounds and the SOUND buttons. program >= 0: the program of the host that the entry is.
    void applyPatchEntry(const plugin::PatchEntry& e, int program = -1);
    // The SOUND buttons (Edit > Sound earlier): the previous or next program of the host (Init, then the factory sounds, round), the
    // sound of a new track, a random sound (both after a confirmation).
    void stepProgram(int delta);
    // View (Indus, 02/11/2026 10:43-10:57): Synth, one sound played from the keyboard, without the tabs, the
    // sequencer, the Song and the Mixer; Studio, everything. Saved with the project (NonParamState::view).
    bool synth() const noexcept;
    void setView(bool synth);
    // The Player view (Indus, 04/11/2026 08:19-08:21): the main window plays tunes (PlayerView). chooseView:
    // plugin::kViewSynth, kViewStudio or kViewPlayer (setView: Synth or Studio).
    bool player() const noexcept override;
    void steTuneLoaded() override;  // Computer on STE, in the Player view only
    int playerComputer() const noexcept override;  // the Player view's own Computer, -1 in the other views
    void setPlayerComputer(int computer) override;
    void chooseView(uint8_t view);
    std::string soundName() const;  // the program last chosen, followed by " *" when the sound changed since
    std::vector<gemui::MenuItem> factoryItems();  // the factory sounds by category, for their menus
    // User in that menu: the patch library's sounds by category; only3 as Real YM only.
    gemui::MenuItem userItem(bool only3);
    static constexpr int kUserMenuRows = 24;  // the sounds a category lists before it splits by generator
    void initSound();
    void randomizeSound();
    void pressed(gemui::Widget* w);  // press on the desktop (Desktop::onPress)
    void applyUndoEntry(const UndoEntry& e);            // Track and Mix steps
    // MIDI learn: press in learn mode (the prototype's pointerdown listener), message caught by the host (midiBind,
    // applyMidiMap), control by id, keys and armed control given back to the host.
    bool learnPress(gemui::Widget* w);
    // port: the controller's port it came from, "" the host's stream.
    void learnMessage(const std::array<uint8_t, 3>& m, const std::string& port = {});
    // A message of a controller's port: taken, as learnMessage, when a control is armed or when it is
    // one of the keys learned for that port, an NRPN's or a 14-bit CC's own CCs included (review); false:
    // left to the controller's script, file and protocol.
    bool takeLearned(const std::array<uint8_t, 3>& m, const std::string& port);
    // A message of a MIDI input with its port, from the host (Host::portMidi): learned with that port when a
    // control is armed, otherwise the bindings of that port alone (the others hear it in the host's stream). Not for
    // the ports of controllers and surfaces, which have their own way.
    void portMessage(const std::array<uint8_t, 3>& m, const std::string& port);
    bool applyMidiMap(const std::string& key, int value);  // a key at a 7-bit value on any channel (tests)
    bool applyMidiEvent(const plugin::LearnEvent& e);         // false when no binding takes it
    void learnFrom(const std::array<uint8_t, 3>& m, const std::vector<plugin::LearnEvent>& events,
                   const std::string& port);
    void rebuildMidi();     // the map in use from the user's and the project's, the bindings' memories reset
    void saveMidiMap(bool project);
    void sendMidiFeedback();
    void sendMapFeedback(const plugin::MidiMap& map, std::vector<plugin::MidiFollow>& follow,
                         const std::function<void(const std::vector<uint8_t>&)>& send);
    void paintMidiMarks(gemui::Painter& p);
    void learnMenus(std::vector<gemui::MenuItem>& items, const std::string& path);
    gemui::Widget* findById(std::string_view id) const;
    // The Mixer's controllers by bank (Indus, 11/12/2026 16:00, the Launch Control XL, the nanoKONTROLs): an
    // id "<prefix>@<n>" is the strip n of the bank of 8 tracks from the Mackie surface's first (the same bank):
    // "mixFad@0" the fader of that track; "mixTrk@n" its mute, solo or focus by the mode chosen (cmd:mixModeMute,
    // Solo, Arm, Select); "mixArm@n" and "mixSel@n" its focus (lit on the current track). bankTrack: -1 outside.
    enum class MixMode { Mute, Solo, Arm, Select };
    int bankTrack(std::string_view id, std::string& prefix) const;
    // "mixFad@n"... as the control it stands for now: a track's, or the Master's on a controller without a Master
    // fader; "" none.
    std::string bankId(std::string_view id) const;
    bool bankPress(std::string_view id);              // a virtual button of the bank pressed; false: not one
    std::optional<bool> bankLight(std::string_view id) const;  // its light, or a mode's; nullopt: not one
    void moveMixBank(int by);                         // by tracks, the Mixer scrolled to show them
public:
    // The knobs' pages (Indus, 12/12/2026 23:06, lot 3, P10): "knob@n" is knob n of the page chosen (Sound,
    // Envelope, Mixer, Pan, Track FX, Modulation), cmd:knobPage / cmd:knobPagePrev step it (preference "knobPage");
    // a knob of a page or a strip of the bank turned, or a page chosen, shows its name and value 1 s in a bubble at the
    // bottom of the desktop, on the screens of the controllers that have one and to their scripts (on_param).
    static int knobPages() noexcept;
    static const char* knobPageName(int page) noexcept;
    // A tempo with its decimals, two at most, without trailing zeros ("125", "125.5", "125.25"): the Tempo bubble and
    // the Fire's screen.
    static std::string tempoText(double bpm);
    int knobPage() const;
    void setKnobPage(int page);
    // Indus, 13/12/2026 00:25 (lot 4): each controller its own page. While a controller's messages, script
    // and lights run (SessionWindow::tickController), knobOwner_ is its port: cmd:knobPage then steps that
    // controller's page alone (preference "ctrlKnobPages", a port and its page a line), the others keep theirs;
    // Settings > Controllers > Knobs sets every controller's page again. Knobs > Follow the window
    // (preference "knobFollow"): the page follows the window in front (the Mixer and the Session: Mixer; Track FX:
    // Track FX; Modulation: Modulation; the others: Sound), the controllers' own pages dropped at each change.
    std::string knobOwner_;
    // Indus, 13/12/2026 00:25 (lot 4): a knob, fader or V-Pot of a controller moved while Rec plays the Song
    // writes the Song's automation curve of the parameter it moves, at the step played (as a drawn point, replacing
    // the points it passes over in that take; a new curve for a parameter without one); one undo step a take (Rec
    // on to Rec off or Stop). In Authentic 3ch and Multi-PSG, only the parameters a curve drives there.
    // controlInput: the slider set as a controller does it, and recorded; the parameter it wrote (-1: none or several).
    int controlInput(gemui::Slider& s, double v);
    void recordMove(int param, float value);
    std::map<int, int> autoTake_;  // the parameters written in the take, and the last step of each
    bool autoTakeUndo_ = false;    // its undo step pushed
    bool knobFollow() const { return host_.preference("knobFollow", "0") == "1"; }
    void setKnobFollow(bool on);
    int frontKnobPage() const;  // the page of the window in front
    int ownKnobPage(const std::string& port) const;  // -1: none of its own
    void tickKnobFollow();
    mutable std::optional<std::map<std::string, int>> ownPages_;  // read from "ctrlKnobPages" once
    std::map<std::string, int>& ownPages() const;
    void saveOwnPages();
    int followPage_ = 0, followFront_ = -1;
    std::string knobTarget(std::string_view id) const;  // "knob@n": the id it stands for now, "" none
    static const char* knobId(int page, int k) noexcept;     // knob k of a page's id ("" outside)
    static const char* knobLabel(int page, int k) noexcept;  // its name, in English
    void showParam(const std::string& name, const std::string& value);
    std::string paramName(std::string_view id) const;  // a bound id's name for the bubble ("Volume 3")
    // A drum pad's name (0-7 the Chipdrum kit's, 8-15 the current track's Digidrum pads), as its pad shows it.
    std::string drumPadLabel(int pad) const;
    std::string paramBubble() const { return knobBadge_.visible() ? knobBadge_.text() : std::string(); }
    LearnBadge knobBadge_;
    double knobBadgeUntil_ = 0;
    // The edition commands of the controllers (P11): the arrows and pages of the window in front as its keys,
    // and the Capture of the notes played without Rec (SeqWindow::capture).
    bool editCommand(std::string_view id);

private:
    MixMode mixMode_ = MixMode::Mute;
    // findById's index: the first widget of each id, in findById's order, while Widget::treeGeneration is
    // idGeneration_; the feedback of the MIDI map and its marks look their controls up at every tick and paint.
    mutable std::map<std::string, gemui::Widget*, std::less<>> idIndex_;
    mutable uint64_t idGeneration_ = ~uint64_t(0);
    mutable ymengine::TrackPatch modPatch_;  // modPatch() on a table of the bank
    // Gives the host the MIDI keys the editor takes (the learned map, and the Launch keys while Launch is on).
    void pushCapture();
    // The default Launch keys: each note and its target, 0-7 the pattern of the bank shown, 8-11 the
    // bank of the group shown (chromatic layout), kLaunchBank + b the bank b (white and black keys).
    static constexpr int kLaunchBank = 100;
    std::vector<std::pair<int, int>> launchKeys() const;
    // Places, open state and stacking order of the floating windows, saved into and restored from the host's
    // EditorSession (kept as long as the plugin lives).
    void saveWindows();
    void restoreWindows();

    std::string trackName(int track) const;
    // A window's title with the title of Projects > Project info after its name, those given (Indus, 11/12/2026 17:56):
    // "NAME - Title" then rest (" - A1", " - Bass [Chip Voice]"...); the project's title, never rest, cut with
    // "..." to fit width pixels between the close and full boxes.
    std::string projectTitled(const std::string& name, const std::string& rest, int width) const;
    // The menu of the Track buttons of the Piano Roll and the Modulation window: the tracks of the mode, each with
    // its generator; the one picked is edited, as a click on its tab does.
    std::vector<gemui::MenuItem> trackItems();
    // The track's instrument of the GENERATOR frame: its number (1 to 255), 0 when it has none or its slot was
    // cleared; the menu of the number; the name typed, committed.
    int trackInstrument(int track) const;
    // A sound setting of the main window changed on `track` (Indus, 27/11/2026): its instrument, which its
    // steps play (INS row), takes the track's sound, as Store would, under its own name.
    // index ≥ 0: only that track parameter reaches the instrument; -1: the track's whole sound.
    void syncInstrument(int track, int index = -1);
    bool holdSync_ = false;  // set() leaves the instrument alone (Paste settings syncs it once at the end)
    // Slots of the project of a kind (plugin::slotCount): the windows and the GENERATOR frame show these.
    int slotCount(plugin::SlotKind kind) const noexcept;
    // A row of the track's instrument (GENERATOR frame, Modulation window): the number's menu loads an
    // instrument, the name typed renames it or stores the track's sound (for nameTrack, the track it was typed for).
    void wireInstrument(gemui::Button& num, NameField& name, const int& nameTrack);
    void showInstrument(gemui::Button& num, gemui::TextField& name, int& nameTrack) const;
    // track -1: the focused one; the Piano Roll and the Tracker pass the track they edit.
    void showInstrumentNumber(gemui::Button& num, int track = -1) const;  // without a name field: the Piano Roll
    // The menu of the instruments, greyed by the family of `track`'s generator (-1: the focused track), the one
    // picked loaded into that track (the Piano Roll's track, the Tracker's column or its merged Digidrum part).
    void instrumentMenu(gemui::Button& anchor, int track = -1);
    static int generatorFamily(ymengine::Generator g);  // 0 YM voices, 1 Chipdrums, 2 Digidrums, 3 DMA
    void commitInstrumentName(const gemui::TextField& field, int track);
    bool trackNamed(int track) const;  // its name is the user's, shown as it is
    std::string scopeName(int track) const;  // title of an oscilloscope (scopeName)
    std::string tabTip(int track) const;
    std::vector<std::string> chipIssues() const;
    void refreshTarget();
    void tickTarget(double nowMs);  // runs the export of the target a second after the project last changed

    // host_: PlayerHost's.
    int deskW_ = kWidth, deskH_ = kHeight;  // current size of the desktop
    bool compactDesk_ = false;              // the desktop is the compact Player view's
    int roomSeen_ = -1;                     // windowRoom at the last tick
    // The main window stretched over the compact desktop: its frame and title bar to the desktop's edges, the
    // content where it was; natFrame_ and natTitle_ are their own places, given back before any layout or move.
    bool stretched_ = false;
    gemui::Rect natFrame_{}, natTitle_{};
    void stretchMain();
    void unstretchMain();
    gemui::Desktop desk_{kWidth, kHeight};
    // Tooltip languages: English, built in, then the languages of the files by name, read again when
    // the Options menu opens. The files of a language: the user's first, then the installed one.
    Languages langs_;
    void scanTipLanguages() override { langs_.scan(host_); }
    void applyTipLanguage() override { langs_.applyTip(); }
    void relayoutLanguage();
    // Desktop icons: pictures and places ("deskIconPlaces" preference, x and y of each), names in the tooltip language.
    void buildDeskIcons();
    // The desktop changes size (Settings > Desktop columns and rows): the editor follows (StymEditor reads
    // deskWidth() and deskHeight()), the main window stays centred if it was, the icons of the last column and row
    // stay in them, the windows stay on the desktop.
    void resizeDesktop(int width, int height);
    // Compact Player view (Indus, 04/11/2026 20:44-20:45; the Compact button of the view, on by default,
    // 05/11/2026 02:03, "playerCompact"): in the Player view the desktop is as small as the main window and the
    // menu bar, a margin around (as wide as Settings, so that its window fits), without the desktop's icons; the
    // editor follows. A wider window opened meanwhile is cut at the right.
    // The compact view in the Synth view too (Indus, 14/11/2026): the same compact desktop, chosen by
    // Options > Compact view ("synthCompact", on by default in STYM2149 Synth, off in STYM2149) or, in STYM2149 Synth,
    // by the full box of the title bar, as in the STYM2149 Player. compactPlayer() covers both.
    bool compactPlayer() const override;
    std::string gridMidiPort() const override { return session_.gridPort(); }
    void gridFollowInput(const std::string& name, bool on) override;
    bool compactSynth() const;
    void toggleCompactSynth();
    gemui::Point wantedDesk() const;  // the desktop's size for the settings and the view
    void fitDesk() override;          // resizeDesktop to it when it changes

    // The icons' grid for the current height: the area below the menu bar and the home places.
    gemui::Rect deskArea() const;
    std::array<gemui::Point, 3> deskHomes() const;
    void saveDeskIcons();
    void nameDeskIcons();
    void openLanguagesFolder() override;

    plugin::ParamValues values_{};  // the host's, with the Song's curves over them while it plays
    std::vector<std::pair<int, float>> automated_;  // tick's curvesShown, kept for its capacity
    ymengine::Engine::SeqStatus playedSeq_{};       // the sequencer's last status (curvesShown)
    void curvesShown(std::vector<std::pair<int, float>>& out) const;
    void sessionCurvesShown(std::vector<std::pair<int, float>>& out) const;  // in the Session
    plugin::NonParamState extras_;
    uint64_t extrasVersion_ = ~uint64_t(0);  // version of extras_ last read (~0: none yet)
    bool first_ = true;                      // the first tick refreshes everything
    int cur_ = 0;               // focused track
    int lastNote_ = -1;         // the last note played on the keyboard or the pads (P-C2)
    int machine_ = -1, machineTrack_ = -1;  // machine chosen in Settings while the focus was on machineTrack_
    gemui::Slider* dragging_ = nullptr;  // held slider: its position is not read again
    // A drag that is not a slider's (the EQ points of the analyser): set() opens one gesture per parameter
    // touched, endHeldGestures() closes them.
    bool holdGestures_ = false;
    void endHeldGestures();
    std::vector<int> gestures_;          // parameters opened by the gesture in progress (held slider)
    int baseOct_ = 2;
    bool latch_ = false;
    // Where a keyboard given a window writes its notes while they are played: 0 the window in front, as
    // ever; 1 the Tracker; 2 the Piano Roll; 3 neither (played only: the main window, the Session, the Sequencer).
    int noteTo_ = 0;
    std::map<int, Held> held_;  // notes held on screen
    std::array<bool, 128> hostHeld_{};  // host notes held on the focused track
    // The host's notes shown live (Indus, 04/12/2026 23:02): each track's notes held by the host (velocity,
    // 0 none), for the Tracker's HOST line; the focused track's as spans of pattern steps for the Piano Roll, from
    // the step played at the press to the one played at the release, faded kHostFadeMs after it.
    struct HostSpan {
        int note = 0, pattern = 0, start = 0, end = 0;
        bool held = true;
        double offMs = 0;
    };
    std::vector<HostSpan> hostSpans_;
    int hostSpanTrack_ = -1;  // the track hostSpans_ belong to (the focused one)
    std::array<std::array<uint8_t, 128>, ymseq::kTracks> hostLive_{};
    bool hostSeen_ = false;     // a note came from the host since the window opened: the Tracker shows its HOST line
    bool hostCapture_ = false;  // Capture host: the host's notes written while playing, without Rec
    int hostTrackOf(int channel) const;  // the track a channel's notes reach (routing), -1 none
    void hostLiveNote(int track, int note, bool on, int velocity);
    void hostLiveTick();
    void hostLiveChanged();
    uint16_t hostPads_ = 0;  // drum pads of the controller held (bit = pad)
    std::array<uint16_t, 16> hostKeyPads_{};  // keys 36 to 51 of each channel held as drum pads
    std::vector<int> seqLitKeys_, seqLitPads_;  // lit by the sequencer (seqLitKeys, seqLitPads)
    int seqRootKey_ = -1;                       // root lit by the sequencer, kept while a tie holds it
    // Copy Track (copyTrack): the track's parameters, and its non-automatable part in tracks[0] of a default state.
    std::optional<plugin::NonParamState> clipboardExtras_;
    std::optional<std::array<float, plugin::kTrackParams>> clipboard_;
    uint64_t noteSerial_ = 0;   // last EngineStatus::noteSerial seen
    std::array<uint8_t, 128> manualCut_{};  // last EngineStatus::manualCut seen
    uint16_t lastTp_ = 284;     // last period attacked (lastTP of the prototype)
    std::array<uint8_t, plugin::kTracks> program_{};  // instrument chosen by Program Change (engine status)
    double lastRegs_ = -1e9;    // register monitor: every 120 ms
    double nowMs_ = 0;          // time of the current tick
    std::string midiShow_;      // the control framed for a moment from the MIDI map, until midiShowUntil_
    double midiShowUntil_ = 0;
    // The MIDI ports of the PORTS frame, read again at most every 500 ms: name, input id (the standalone's,
    // empty in a host) and whether that input is turned on.
    struct MidiPortRow {
        std::string name, id;
        bool on = true;
    };
    const std::vector<MidiPortRow>& midiPortRows() const;
    void setPortRole(const std::string& port, const std::string& role);
    std::string portRole(const MidiPortRow& p) const;
    mutable std::vector<MidiPortRow> portRows_;
    mutable double portRowsAt_ = -1e9;
    // The brand picked in Settings > Controllers before its model, for the grid's port ctrlBrandPort_.
    std::string ctrlBrand_, ctrlBrandPort_;
    bool brandPending() const;  // ctrlBrand_ for the grid's port, Settings open
    int frameTrackSeen_ = -2;  // the first track of the grid's frame last seen
    std::weak_ptr<InfoDemo> demo_;  // the demo of the Information box, while the box is open
    std::shared_ptr<InfoMusic> music_;  // its music, the demo songs in turn
    std::string midiText_;      // text of the MIDI indicator, set again only when it changes
    int targetIndicator_ = -1;  // the target format's, hidden without one
    int chipIndicator_ = -1, midiIndicator_ = -1;  // indices of the CHIP and MIDI indicators in the menu bar
    bool midiClockShown_ = false;  // Clock = MIDI ext shown
    int clockRun_ = -1;            // MIDI clock: -1 waiting for the engine status, 0 STOP, 1 SYNC

    // Desktop: menu bar and icons (floppy disks A and B, trash), decorative (ninth DAW test, items 101 and 102).
    gemui::MenuBar menu_;
    std::array<gemui::DeskIcon, 3> deskIcons_;
    bool monoDesk_ = false;  // the desktop painted in black and white
    bool applyLook();  // the look of Settings, true when it changed
    // Projects open in the standalone application: projects_ holds them all (empty with one), the entry of the
    // shown one only its number; their tabs at the bottom of the desktop.
    struct OpenProject {
        plugin::ParamValues values{};
        plugin::NonParamState extras;
        ymseq::UndoHistory<UndoEntry> undo;
        std::array<std::string, plugin::kFileKinds> files{};
        int number = 1;      // "Project n" while it has no file
        std::string title;   // the project file last loaded or saved
        // The patch last loaded into each track, for Compare (review 22/11/2026, R16).
        std::array<std::optional<EditorSession::PatchLoad>, plugin::kTracks> patchLoads{};
    };
    std::vector<OpenProject> projects_;
    int projectIndex_ = 0;
    int projectNumbers_ = 1;  // numbers given so far
    std::string projectTitle_;  // the shown project's file last loaded or saved
    static constexpr int kMaxProjects = 16;
    // An icon on the desktop for each open project when there are two or more, the shown one selected.
    std::array<gemui::DeskIcon, kMaxProjects> projectIcons_;
    // The tunes and playlists dropped on the full desktop of the Player view, under the windows.
    DeskShortcuts shortcuts_{host_};
    void layoutShortcuts();  // shown in the Player view on the full desktop only
    bool shortcutsWanted() const;
    // `at` lies on the desktop itself, or on a shortcut: no window, no other icon, no menu there.
    bool onFreeDesk(gemui::Point at) const;
    void stashProject();          // the shown project into its entry
    void showProject(int i);      // project i into the host and the session
    // The shown project replaced by another (File > New, a tab, a project loaded, a configuration, a demo song, the
    // recovery; a state the host reads back is not seen: Host tells nothing of it): the windows with OK and Cancel close without their Cancel and forget their snapshot, the
    // MIDI map window too, the sequencer's popups close (SeqWindow::projectReplaced), a MIDI relearn of the project's
    // map is dropped; projectGen_ counts the replacements (a freeze rendered meanwhile is refused).
    void projectReplaced();
    uint64_t projectGen_ = 0;
    uint64_t stateLoadsSeen_ = 0;  // Host::stateLoads at the last tick: a state restored by the host replaces the project
    void layoutProjectIcons();
    bool deskCellFree(gemui::Point at, const gemui::DeskIcon* self, bool shortcuts = true, bool window = true) const;
    // The floppy disk (0, 1) or the trash (2) under the pointer, -1 none (a project icon dragged there).
    int deskIconAt(gemui::Point pointer) const;
    // A project icon dragged: the icon under the pointer in reverse video, as the GEM desktop shows a drop place.
    void markDropPlace(int k);
    // Project i dropped where the pointer is: on a floppy disk Save (Save as the first time), on the trash Close.
    bool dropProject(int i, gemui::Point pointer);
public:
    void projectInfoBox();  // Projects > Project info
private:

    // Window.
    gemui::WindowFrame frame_;
    gemui::TitleBar title_;
    std::string baseTitle_;  // STYM2149 or STYM2149 (n), without the view
    void syncTitle();        // the base and the view

    // Tabs. In 32 channels, those that do not fit before All on scroll with < and >: tabFirst_ is the first
    // tab shown; the focused track's tab is brought into view when the focus changes (tabRevealed_).
    std::array<gemui::Button, plugin::kTracks> tabs_;
    gemui::Button allOn_{"All on", gemui::Button::Style::Tab}, allOff_{"All off", gemui::Button::Style::Tab};
    gemui::Button tabPrev_{"<", gemui::Button::Style::Tab}, tabNext_{">", gemui::Button::Style::Tab};
    int tabFirst_ = 0, tabRevealed_ = -1;
    // Synth view: in the place of the tabs, the sound of the track: its name (the factory sounds by category),
    // the previous and next programs, Init and Random.
    gemui::Label labSound_{"Sound"};
    gemui::Button soundPrev_{"<"}, soundNext_{">"}, soundName_, soundInit_{"Init"}, soundRandom_{"Random"};
    gemui::Button fxBtn_{"Master FX"};      // the Synth view's window button
    gemui::Button arrBtn_{"Sequencer"};     // between Piano Roll and Tracker (Indus, 16/11/2026 08:30)
    gemui::Button songBtn_{"Song"};         // after Sequencer, the Song window (Indus, 20/11/2026 02:14)
    gemui::Button sessionBtn_{"Session"};   // after Song, the Session window (Indus, 20/11/2026 02:32)

    // SOURCE.
    gemui::GroupBox srcFs_{"SOURCE", "(per channel)"};
    // Attack noise: the noise on the first replay ticks of the sound (TrackPatch::attackNoise), moved here from the
    // Articulation window. The noise rows under a "Noise" title, never greyed, their labels Period and Attack
    // greyed with their sliders (Indus, 04/11/2026 01:29).
    gemui::Label labSrc_{"Source"}, labPoly_{"Voicing"}, labNoise_{"Noise"}, labNp_{"Period"}, labAtkNoise_{"Attack"},
        labVol_{"Volume"}, labVm_{"Mode"}, labLevel_{"Level"};
    gemui::Button srcSel_, polySel_, vmSel_;
    gemui::Slider np_, atkNoise_, vol_, level_;
    // Rules between Voicing and Noise period and between Attack noise and Volume (Indus, 03/11/2026 21:26).
    std::array<DottedRule, 2> srcSeps_;  // grey rules (Indus, 22/11/2026), as Mastering's
    gemui::ValueField npv_, atkNoisev_, volv_, levelv_;

    // ENVELOPE.
    gemui::GroupBox envFs_{"ENVELOPE", "(per channel)"};
    gemui::Label labEf_{"Env freq"}, efUnit_{"Hz"}, labEp_{"EP ="}, shapeLab_{"Shape R13"};
    gemui::Slider ef_;
    gemui::ValueField efv_, epv_;
    gemui::Button shapeSel_;

    // VIBRATO (On/Off: sixth DAW test).
    gemui::GroupBox vibFs_{"PITCH", "(per channel)"};
    // PITCH since the Articulation window went (Indus, 03/11/2026). Delay: the vibrato delay of the sound
    // (TrackPatch::vibDelayMs); Glide, Sweep and its Time: TrackPatch::glideMs, sweepSemis, sweepMs.
    gemui::Label labVibOn_{"Vibrato"}, labDepth_{"Depth"}, labRate_{"Rate"}, labDelay_{"Delay"}, depthUnit_{"ct"},
        rateUnit_{"Hz"}, delayUnit_{"ms"};
    gemui::Label labGlide_{"Glide"}, labSweep_{"Sweep"}, labTime_{"Time"}, glideUnit_{"ms"}, sweepUnit_{"st"},
        timeUnit_{"ms"};
    gemui::Button vibOn_{"On"};
    gemui::Slider vibDepth_, vibRate_, vibDelay_, glide_, sweep_, sweepTime_;
    gemui::ValueField vibDepthv_, vibRatev_, vibDelayv_, glidev_, sweepv_, sweepTimev_;
    DottedRule vibSep_;  // between Delay and Glide: the vibrato above, the slides of the pitch under it

    // ADSR.
    gemui::GroupBox adsrFs_{"ADSR", "(per channel)"};
    // Initials only, the sliders get their width (ninth DAW test, item 106).
    std::array<gemui::Label, 4> adsrLab_{gemui::Label{"A"}, gemui::Label{"D"}, gemui::Label{"S"}, gemui::Label{"R"}};
    std::array<gemui::Slider, 4> adsr_;
    std::array<gemui::ValueField, 4> adsrv_;
    std::array<gemui::Label, 4> adsrUnit_;
    gemui::Label adsrModeLab_{"Mode"}, adsrHint_{"", 12};
    gemui::Button adsrMode_;

    // GENERATOR.
    gemui::GroupBox genFs_{"GENERATOR", "(per channel)"};
    gemui::Label labType_{"Type"};
    gemui::Button fxSel_;
    DottedRule genSep_;
    gemui::Label labRatio_{"Timer ratio"}, ratioX_{"x"}, labVmin_{"SID min vol"};
    // Own rate of the timer: on the line of Timer ratio (SID, FM) or of Tuning (Sync Buzzer); empty: none.
    gemui::Label labOwnHz_{"Own"};
    gemui::ValueField ownHzv_;
    // Chip Voice: the sync square, its timer at Timer ratio or Own.
    gemui::Label labSyncSq_{"Sync square"};
    gemui::Button syncSq_{"Off"};
    gemui::Slider ratio_, vmin_;
    gemui::ValueField ratiov_, vminv_;
    // SID Voice: the SID wave of the former Timer Wave window (sixth DAW test, items 53 and 80).
    gemui::Label labSidWave_{"SID wave"}, labWaveSteps_{"Steps"}, labWavePeriod_{"Period"}, labWaveWidth_{"Width"};
    SidWaveGrid sidWave_;
    gemui::Slider waveSteps_, wavePeriod_, waveWidth_;  // Period of the Sine-SID, width of the square
    gemui::ValueField waveStepsv_, wavePeriodv_, waveWidthv_;
    gemui::Button waveForm_;  // menu of the forms
    // FM Voice: its wave, a multiple of the note per timer interrupt as TTrak's FM timers, over Steps steps.
    gemui::Label labFmWave_{"FM wave"}, labFmSteps_{"Steps"};
    gemui::Button fmScale_;  // menu of its scales, Ratios or Semitones
    SidWaveGrid fmWave_;
    gemui::Slider fmSteps_;
    gemui::ValueField fmStepsv_;
    Paragraph fmHint_;
    // Sync Buzzer: the tuning, YM Pad and presets of the former Buzzer window.
    gemui::Label labBuzTune_{"Tuning"}, labBuzN_{"N"}, labBuzD_{"D"}, labBuzFine_{"Fine"};
    gemui::Button buzTuned_{"Off"}, buzPad_{"Off"}, buzPresets_{"Presets"};
    // YM Pad, a check box after its name, the SID Voice's too; Presets a menu.
    SwitchLabel labBuzPad_{"YM Pad"};
    // Timer B in the frame, no longer in a window of its own: its check box after its name, the menu
    // of its R13 shape at the right of the row, its detune in cents under it.
    SwitchLabel labBuzTb_{"Timer B"};
    gemui::Label labBuzTbDet_{"Detune"};
    gemui::Button buzTbOn_{"Off"}, buzTbShape_{""};
    gemui::Slider buzTbDet_;
    gemui::ValueField buzTbDetv_;
    gemui::Slider buzN_, buzD_, buzFine_;
    gemui::ValueField buzNv_, buzDv_, buzFinev_;  // typed too (sixth DAW test, item 66)
    // Its steps, from the Timer Wave window (items 54 and 80).
    gemui::Label labBuzzLen_{"Steps"};  // no title over the steps nor unit
    std::array<gemui::Button, ymengine::kBuzzSteps> buzzStep_;
    // What the steps show and edit: R13, their shapes; EP, the semitones of their envelope period.
    gemui::Button buzzView_{"R13"};
    bool buzzEp_ = false;
    gemui::Slider buzzLen_;
    gemui::ValueField buzzLenv_;
    // Sub-oscillator: a square one or two octaves under the note, with its own volume, for the generators that
    // play a square (Chip Voice, SID Voice, FM Voice), at the bottom of the frame; 16 to 64 ch only.
    gemui::Label labSub_{"Sub osc"}, labSubVol_{"Sub vol"};
    gemui::Button subSel_;
    // Sub osc as a check box, then its octave (Indus, 22/11/2026 13:37); the octave last chosen on each track,
    // given back when the box is ticked again (0: none yet, -1 oct).
    gemui::Button subOn_{"Off"};
    std::array<uint8_t, plugin::kTracks> subLast_{};
    gemui::Slider subVol_;
    gemui::ValueField subVolv_;
    // The Drum Kit window's content in the frame of a Chipdrum track, in place of its Drum Kit button (Indus,
    // 04/11/2026 01:45): the drum in a menu, its settings, Audition, Reset, Kits, then the kit's name in the
    // 8x8 font. The window stays behind Ctrl+K (Edit > Drum kit earlier).
    struct KitRow {
        gemui::Label label;
        gemui::Slider slider;
        gemui::ValueField value;
        bool armed = false;  // drag started: the first movement makes the undo step
    };
    gemui::Label labKitInst_{"Drum"};
    gemui::Button kitInstSel_;
    std::array<KitRow, KitWindow::kMaxRows> kitRows_;
    gemui::Button kitPlay_{"Audition"}, kitReset_{"Reset"}, kitBank_{"Kits"};
    gemui::Label kitName_{"", 12};
    gemui::CheckBox kitChoke_{"Choke"};  // the hats' choke, with the Open Hat and the Closed Hat
    gemui::Label labSlot_{"Slots"}, labDigiCh_{"ST channel"};
    Paragraph digiChHint_;
    // The eight pads of the Digidrum track (each shows the Digidrum it plays, chosen with a right click).
    std::array<gemui::Button, ymengine::kDigidrumPads> slots_;
    // The eight Digidrums before or after for the pads, over the pages of digiPages().
    gemui::Button digiPrev_{"<"}, digiNext_{">"};
    gemui::Button digiChSel_;
    gemui::Button digiEdit_{"Digidrum samples"};
    DrumWave drumWave_;
    Paragraph digiHint_;
    gemui::Label labDmaSlot_{"Slots"};  // "Sample", then "Slot" (Indus, 29/10/2026 20:48; 09/11/2026 02:42)
    // Eight samples at a time out of the project's (127 by default, up to 255), the arrows turning the pages (sixteen for a while,
    // back to eight: Indus, 30/10/2026 02:06).
    static constexpr int kDmaPageSlots = 8;
    std::array<gemui::Button, kDmaPageSlots> dmaSlots_;
    gemui::Button dmaPrev_{"<"}, dmaNext_{">"};
    int dmaPage_ = 0;
    int dmaSeen_ = -1, dmaSeenTrack_ = -1;  // sample and track the page last followed
    gemui::Button dmaEdit_{"DMA samples"};
    DmaWave dmaWave_{false};
    Paragraph dmaHint_;
    // The rule just above Sub osc (Indus, 05/11/2026 17:29).
    DottedRule subSep_;
    // The track's instrument in its own INSTRUMENT frame under ADSR ENVELOPE: the Instruments window,
    // the number (1 to 255 in decimal; "--" when the track plays its own sound) and the name, typed in
    // place in the 8x8 font.
    gemui::GroupBox insFs_{"INSTRUMENT", "(per channel)"};
    gemui::Button insOpen_{"Instrument"}, insNum_;
    NameField insName_;
    int insNameTrack_ = 0;  // track whose instrument name the field shows

    // ADSR curve.
    gemui::GroupBox curveFs_{"ADSR ENVELOPE"};
    AdsrCurve curve_;

    // SYSTEM.
    gemui::GroupBox sysFs_{"SYSTEM"};
    gemui::Label labVoices_{"Voices"}, labMaster_{"Output"}, labLeds_{"Voices"}, labNote_{"Note"}, tpread_{"-"},
        labMidi_{"MIDI"};
    gemui::Button modeSel_;
    gemui::Label labComputer_{"Computer"};
    gemui::Button compSel_;
    gemui::Slider master_;
    gemui::ValueField masterv_;
    VoiceLeds leds_;
    MidiLog midiLog_;
    gemui::Button midiClear_{"Clear"};  // right of the MIDI label

    // Window buttons, oscilloscope, registers, keyboard.
    // Effects after Modulation, as in the Edit menu (ninth DAW test, items 110 and 111); Track FX in its
    // place since the Effects window went into the FX windows (Indus, 04/11/2026 01:50).
    // Tracker after Piano Roll.
    std::array<gemui::Button, 7> winBtns_{gemui::Button{"Mixer"},          gemui::Button{"Arpeggiator"},
                                          gemui::Button{"Modulation"},     gemui::Button{"Track FX"},
                                          gemui::Button{"Piano Roll"}, gemui::Button{"Tracker"},
                                          gemui::Button{"Patches"}};
    Scope scope_;
    // The spectrum analyser of the main output beside it, as the Player's (Indus, 18/11/2026 06:06): Options >
    // Spectrum analyser ("mainSpectrum", off by default).
    SpectrumView spectrum_;
    // At the right of the oscilloscope (Indus, 29/10/2026 10:54): its source, the main output or the focused track,
    // and Merge, one trace of a stereo source; preferences "scopeSource" ("main", "track") and
    // "scopeMerge" ("0", "1"). The last engine status, for a redraw when one of them changes.
    // Check boxes under their titles (Indus, 19/11/2026 05:32): Main checked, the main output (unchecked: the
    // focused track); Merge checked, one trace of left and right. The oscilloscope and the spectrum follow both.
    gemui::Button scopeSrc_{"Main"}, scopeMerge_{"Merge"};
    gemui::Label labScopeSrc_{"Main"}, labScopeMerge_{"Merge"};
    std::unique_ptr<plugin::EngineStatus> scopeFeed_;
    int focusScope_ = -1;  // the track asked of Host::focusScope, -1 none
    RegisterMonitor regs_;
    Keyboard kbd_;
    Pads pads_;
    gemui::Button latchBtn_{"Latch"}, layerBtn_{"Layer"}, octDown_{"-"}, octUp_{"+"},
        kbdMap_{"Computer keyboard"};
    SwitchLabel labLatch_{"Latch"}, labLayer_{"Layer"};  // before their check boxes
    gemui::Label octv_;

    // Preview of a grid note (previewN, previewT).
    int previewN_ = -1;
    gemui::Desktop::TimerId previewTimer_ = 0;

    std::optional<UndoEntry> curSnap_;  // state of the track before the modification in progress
    int menuExtra_ = -1;                // open menu: first entry added by STYM2149 (rectOf "menuExtra")
    int menuNew_ = -1;                  // open menu: File > New, added by STYM2149 (rectOf "menuNew")
    const gemui::Widget* popupAnchor_ = nullptr;  // control under the last popup menu (rectOf "shapeMenu")
    gemui::Point grab_{}, off_{};  // main window: grab point in its frame, offset from its home place
    gemui::Point mainFrom_{}, mainWant_{};  // main window: place at the grab, place under the pointer

    // MIDI learn.
    struct LearnTarget {
        std::string id;    // prototype id of the control
        bool range;        // slider (otherwise button)
        int relearn = -1;  // binding of the map shown learned again
        // the map of that binding (the project's or the user's) and the binding as it was when armed, checked
        // again when the message comes (the row may have gone, the other map be shown).
        bool project = false;
        plugin::MidiBinding binding{};
    };
    bool learn_ = false;
    bool quitAsked_ = false;  // the Quit box is open
    std::optional<LearnTarget> learnTarget_;  // armed control
    void dropRelearn();
    plugin::MidiMap midiMap_;
    // the project's map (and its text, to see it change), the map in use and what each of its bindings
    // remembers, the decoder of NRPNs and 14-bit CCs, the parameter a slider moved by a binding writes, the ticks the
    // capture stays open after a CC 0-31 is learned (its LSB, CC + 32, makes it a 14-bit one), the menus' builder.
    plugin::MidiMap projMidi_;
    std::string projMidiText_;
    plugin::MidiMap midiActive_;
    std::vector<plugin::MidiFollow> midiFollow_;
    std::vector<plugin::ControllerDef> controllers_;
    std::vector<std::pair<std::string, std::string>> controllerErrors_;
    int currentPattern() const;  // the pattern being edited (a controller's script)
    bool patternOccupied(int p) const;  // a note, a command or a BPM in it (a controller's script)
    // Track t plays something: one of the mode's tracks, On, a note in one of its patterns (the controllers' lights).
    // The notes read once per state version.
    bool trackUsed(int t) const;
    mutable std::vector<int8_t> notesOf_;  // per track: -1 not read yet, 0 no note, 1 notes
    mutable uint64_t notesAt_ = ~uint64_t(0);
    std::string controllersSeen_;  // the texts of the user's files last read (reloaded when they change)
    double controllersAt_ = -1e9;
    // The user's controllers read (their texts appended to `seen`).
    std::vector<plugin::ControllerDef> readUserControllers(std::string& seen,
                                                           std::vector<std::pair<std::string, std::string>>& errors);
    // The same in two steps (optimisation review 27/11/2026, OU15): the files read and `seen` made, then, only when
    // `seen` changed, the controllers parsed from those texts.
    struct ControllerFiles {
        std::string folder, json;
        std::optional<std::string> script;
    };
    std::vector<ControllerFiles> readControllerFiles(std::string& seen);
    std::vector<plugin::ControllerDef> parseControllerFiles(const std::vector<ControllerFiles>& files,
                                                            std::vector<std::pair<std::string, std::string>>& errors);
    // The script each folder's controller.json names, by folder, with the text it was read from: the JSON parsed
    // again only when it changed (the script's name is needed to read the script before `seen` is complete).
    std::map<std::string, std::pair<std::string, std::string>, std::less<>> controllerScripts_;
    plugin::MidiDecoder midiDecoder_;  // the host's stream
    // The controllers' own ports (review): an NRPN or a 14-bit CC of one never mixed with another's; and
    // the keys learned on each (portKeys, emptied by rebuildMidi).
    std::map<std::string, plugin::MidiDecoder, std::less<>> portDecoders_;
    mutable std::map<std::string, plugin::MidiKeys, std::less<>> portKeys_;
    std::map<std::string, plugin::MidiKeys, std::less<>> ownKeys_;  // the bindings of each port alone
    bool portOnly_ = false;  // applyBindings: only the bindings of the event's port
    plugin::MidiDecoder& decoderOf(const std::string& port);
    struct ParamProbe {
        bool on = false;
        int index = -1, count = 0;
        float plain = 0;
    } probe_;
    int learnSettle_ = 0;
    struct LastLearn {
        std::string key;
        int channel = 0;
        int index = -1;  // in the map it went to
        bool project = false;
    } lastLearn_;
    std::function<std::vector<gemui::MenuItem>(int)> menuBuild_;
    std::string feedbackPort_;  // opened
    uint8_t midiFirstSeen_ = 0;
    bool marksShown_ = false;
    // Automatic saves: the time of the next one, the bytes last written (nothing written while unchanged),
    // whether the recovery of the previous session was asked.
    double autosaveNext_ = -1;
    std::vector<size_t> autosaveHashes_;  // of each project tab's file (review 22/11/2026, R66)
    // the parameters and the version of the state last written (or found unchanged); while both are the same,
    // the project is not encoded again.
    plugin::ParamValues autosaveValues_{};
    uint64_t autosaveVersion_ = ~uint64_t(0);
    bool autosaveStarted_ = false;
    // the recovery alert waits for its answer (no automatic save meanwhile: it would overwrite the file it
    // offers), and a file given by the system was opened (openArguments: the recovered project then opens in a tab).
    bool recoveryPending_ = false;
    bool argumentsOpened_ = false;
    void tickAutosave(double nowMs);
    std::string autosavePath(int tab = 0) const;  // the file of project tab `tab` (R66)
    std::string autosaveTabsKey() const;  // the preference of the number of tab files written
    std::string autosaveCleanKey() const;  // the MIDI marks preference last drawn: changed (Settings, MIDI map), all repainted  // the project's midiFirst the map in use was built with
    LearnBadge badge_;
    BackgroundJob job_;  // exports (worker thread)
    // The length of a pass written into the project and Song files (Indus, 27/12/2026 10:35): measured on a
    // worker after the Save, then the file written again with it when it still holds what was saved; the last
    // measured file's bytes (without the length) give it at once to the next Save of the same content.
    struct LengthSave {
        plugin::FileKind kind = plugin::FileKind::Project;
        std::string path;
        std::vector<uint8_t> plain;  // the file as saved, without LENG
        plugin::ParamValues values{};
        std::unique_ptr<plugin::NonParamState> extras;
        std::optional<plugin::ProjectLength> length;  // the worker's result
        bool cancelled = false;                        // a later Save of the same file took its place
    };
    std::unique_ptr<LengthSave> lengthDone_;                // the last measured
    std::deque<std::unique_ptr<LengthSave>> lengthQueue_;  // waiting for the worker
    std::shared_ptr<LengthSave> lengthNow_;              // the one being measured
    BackgroundJob lengthJob_;
    std::vector<uint8_t> savedBytes(plugin::FileKind kind, const plugin::ParamValues& v, const plugin::NonParamState& x,
                                    const plugin::PresetExtras& preset, std::vector<uint8_t>* plain);
    void measureSaved(std::unique_ptr<LengthSave> s);
    std::unique_ptr<plugin::NonParamState> savedExtras(plugin::FileKind kind) const;
    std::vector<uint8_t> bytesToSave(plugin::FileKind kind, const plugin::ParamValues& v) const;
    // Closing (Indus, 27/12/2026 12:02): the length of the files just saved measured to its end and written,
    // within kLengthWaitMs.
    void finishLengths();
    static constexpr int kLengthWaitMs = 10000;
public:
    // Tests: the length's worker still running or waiting.
    bool measuringSave() const noexcept { return lengthJob_.running() || !lengthQueue_.empty(); }
private:
    // The export of the target format run without a file: on a thread of its own, so that it never holds up an
    // export of the File menu; due a second after the parameters, the state or the target last changed.
    BackgroundJob checkJob_;
    double checkDue_ = -1;
    plugin::ParamValues checkValues_{};
    uint64_t checkVersion_ = ~uint64_t(0);
    plugin::TargetFormat checkTarget_ = plugin::TargetFormat::None;
    std::optional<plugin::TargetCheck> check_;  // the last result, for checkTarget_

    // Floating windows, in front of the main window (declared last: they read everything before them).
    SeqWindow seq_{*this};
    SongWindow song_{*this};
    TrackerWindow tracker_{*this};
    ArrangeWindow arrange_{*this};  // Windows > Arrange: the Song on a time line
    MixerWindow mix_{*this};
    ArpWindow arp_{*this};
    ModulationWindow orn_{*this};
    KitWindow kit_{*this};
    PatchesWindow lib_{*this};
    InstrumentsWindow ins_{*this};
    DmaWindow dma_{*this};
    SampleEditorWindow sampleEd_{*this};  // the SAMPLE EDITOR
    RecorderWindow recWin_{*this};  // register recorder
    YmPlayerWindow ymWin_{*this};   // YM Player (#ymWin)
    PlayerView playerView_{*this};  // the Player view, in the main window
    std::pair<int, int> ymStereoSent_{-1, -1};  // Host::ymStereo sent last
    std::vector<gemui::Widget*> playerHidden_;  // the main window's widgets the Player view hid, shown again after it
    // The floating windows open when the Player view was entered, hidden by it in their stacking order (Indus,
    // 05/11/2026 02:03), and shown again when Synth or Studio is chosen (Synth without the Studio windows).
    std::vector<gemui::FloatWindow*> playerWindows_;
    void hidePlayerWindows();
    void showPlayerWindows();
    void showWindow(gemui::FloatWindow* f);  // with the window's own show() where it has one (restoreWindows)
    // The Studio windows (Piano Roll, Song, Mixer) open when the Synth view closed them, or that a return from the
    // Player view or restoreWindows would have shown in it, in their stacking order: opened again at their places
    // when the Studio view comes back (Indus, 08/11/2026 03:44).
    std::vector<gemui::FloatWindow*> synthClosed_;
    bool studioWindow(const gemui::FloatWindow* f) const noexcept;
    void rememberStudioWindow(gemui::FloatWindow* f);
    void reopenStudioWindows();
    // File > Play..., the playlist's files and the player's export.
    TunePlayback tunes_{*this,
                        {[this] { showPlayer(); },
                         [this](BackgroundJob::Work w, std::function<void()> d) {
                             return startJob(std::move(w), std::move(d));
                         },
                         [this] { return exporting(); }}};
    void layoutPlayerView();  // layoutHome in the Player view
    void leavePlayerView();   // the Player view left (refresh): the widgets it hid shown again
    DigidrumWindow digi_{*this};
    CurveWindow curveWin_{*this};
    KbdWindow kbdWin_{*this};
    FxWindow masterFx_{*this, false};  // the effects of the main output
    FxWindow trackFx_{*this, true};    // those of the focused track
    FxWindow stepTrackFx_{*this, true, true};    // those of an FX cell of the Piano Roll
    FxWindow stepMasterFx_{*this, false, true};  // those of an SND cell
    SettingsWindow settings_{*this};  // Options > Settings
    AudioSettingsWindow audio_{*this, true};  // Options > Audio/MIDI settings, in GEM
    StepSoundWindow stepWin_{*this};  // a step's sound settings: right click on GEN, SRC, ENV
    SessionWindow session_{*this};  // the clips of the tracks on a grid
    PortScout scout_{*this};        // the ports scouted for a surface or a gesture
    SurfaceLink surface_{*this};    // the Mixer on a Mackie Control surface
    SurfaceLink surfaceXt_{*this, 1};  // its extender, the 8 strips after its own
    PolymetryWindow poly_{*this};  // every track's length, division, phase and restart
    MidiMapWindow midiWin_{*this};  // the learned bindings
    ShortcutKeys keys_;             // the letters of the Ctrl shortcuts (Settings > Keys)
    HelpWindow help_;               // SHORTCUTS (#helpWin)
    // Created at the first opening; the last one the Master's.
    std::array<std::unique_ptr<ScopeWindow>, plugin::kTracks + 1> scopes_;
};

}  // namespace stym::pluginui
