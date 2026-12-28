// STYM2149 — plugin: JUCE editor, GEM window (pluginui) drawn with juce::Graphics at the screen's resolution
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The editor is the host of the main window (pluginui::Host): host parameters with gestures, the processor's
// non-automatable state and on-screen playing, engine status, user preferences (a file shared by every instance),
// a window size from 50 to 200 %, set by resizing the window (STYM2149_SPEC.md §6.6 without its Zoom menu, tenth DAW
// test, item 127; 100 % shows the desktop at 5/8 of its logical size). The GEM desktop is
// laid out in logical pixels (1600 × 1080 by default) and drawn into an image at the screen's resolution
// (JucePainter). A 30 Hz timer advances the window and redraws only the changed areas. Threads: the whole editor
// runs on JUCE's message thread (constructor, timer, mouse and keyboard callbacks, file dialog callbacks); it never
// runs on the audio thread. It talks to the audio thread only through the processor: lock-free FIFOs (screen notes,
// host notes, MIDI learn, MIDI monitor), the engine status triple buffer and the Driver's mailboxes; the
// non-automatable state is read and edited under the processor's controlLock_, which the audio thread never takes. Long
// jobs (exports) run on pluginui::BackgroundJob's worker thread, never here.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <deque>
#include <bit>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "GlScreen.h"
#include "GridPort.h"
#include "JucePainter.h"
#include "MediaKeys.h"
// STYM2149 Synth: its target defines STYM_SYNTH_APP=1, the others leave it at 0.
#ifndef STYM_SYNTH_APP
#define STYM_SYNTH_APP 0
#endif
#include "pluginui/Host.h"
#if STYM_PLAYER_APP
#include "pluginui/PlayerWindow.h"
#else
#include "pluginui/MainWindow.h"
#endif

namespace stym::plugin {

class StymProcessor;

// The window the editor shows: the instrument's main window, or the window of the STYM2149 Player application (a
// target of its own, built with STYM_PLAYER_APP).
#if STYM_PLAYER_APP
using StymWindow = pluginui::PlayerWindow;
#else
using StymWindow = pluginui::MainWindow;
#endif

// The AudioProcessorEditor of every format, and the pluginui::Host that the GEM window (MainWindow or PlayerWindow)
// uses to reach the processor, the files, the preferences and the audio devices. Created by StymProcessor::createEditor
// and destroyed when the host closes the plugin window; the processor (and its EditorSession) outlives it.
class StymEditor final : public juce::AudioProcessorEditor,
                         public juce::FileDragAndDropTarget,
                         private juce::Timer,
                         private juce::ChangeListener,
                         private juce::MidiInputCallback,
                         public pluginui::Host {
public:
    explicit StymEditor(StymProcessor& owner);  // preferences from the user's file
    // The editor that runs the controllers with the window closed: never shown, never drawn.
    StymEditor(StymProcessor& owner, bool background);
    // Preferences read from and written to `preferences` (tests) instead of the user's file.
    StymEditor(StymProcessor& owner, std::unique_ptr<juce::PropertiesFile> preferences, bool background = false);
    ~StymEditor() override;

    // The user's preferences file, specific to the interface (Preferences.settings).
    static std::unique_ptr<juce::PropertiesFile> userPreferences();
    // Opens `file`; if it does not exist yet, copies into it the preferences of the old STYM2149.settings in the same
    // folder, without the settings of the JUCE standalone application.
    static std::unique_ptr<juce::PropertiesFile> openPreferences(const juce::File& file,
                                                                 const juce::PropertiesFile::Options& options);
    // Writes the preferences `changed` into `file` after reading the file again: Preferences.settings is
    // shared by every copy of the standalone application and every instance of the plugin, and JUCE writes the whole
    // set it holds, which would put back the values another copy has changed since.
    // removed: the keys taken out (a Preset's settings back to their default).
    static void writePreferences(juce::PropertiesFile& file, const juce::StringPairArray& changed,
                                 const juce::StringArray& removed = {});

    // JUCE component callbacks (message thread): paint copies the desktop image; the mouse and keyboard events are
    // converted to desktop pixels and gemui events and passed to the window.
    void paint(juce::Graphics& g) override;
    void paintMissingAssets(juce::Graphics& g);  // without the Assets folder
    void resized() override;
    void parentHierarchyChanged() override;  // the window's renderer once the editor is on screen
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;
    void modifierKeysChanged(const juce::ModifierKeys& m) override;
    void focusLost(FocusChangeType cause) override;
    // A MIDI file dropped on the editor is imported into the sequencer; an audio file (or raw bytes, .raw,
    // .spl, .sam) dropped on the drawing of the Digidrums or DMA window loads into its slot.
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    // Files opened by the system (the standalone application's command line, an associated file).
    void openFiles(const std::vector<std::string>& paths);

    StymWindow& window() noexcept { return *window_; }  // the GEM window shown (owned)
    // A GEM alert with these lines (in the interface language) and OK: what the standalone application has to say at
    // its start.
    void showAlert(const std::vector<std::string>& lines);
    // The close box of the standalone application's window: the GEM Quit box, as File > Quit; false in a host,
    // where the editor does not quit.
    bool askQuit();
    // The maximise button of the standalone application's window: as F11 (no menu entry).
    void toggleFullScreen();
    // One editor frame (window tick, desktop drawing, copy): 30 Hz timer; also called by the tests, which have no
    // message loop. `nowMs` (millisecond counter): the tests' own clock, so that what a frame does with the time (the
    // register line refreshed every 120 ms) does not depend on how fast the machine runs them.
    void frame();
    void frame(double nowMs);
    // Standalone application: the MIDI inputs available now and those of them enabled (identifiers). One enabled and
    // present before that is gone, unplugged or switched off, releases every key held: its note offs will never
    // come. Returns the inputs unplugged then plugged back, still enabled, which the device manager must close and open
    // again.
    juce::StringArray midiInputsSeen(const juce::StringArray& available, const juce::StringArray& enabled);

private:
    void timerCallback() override;  // 30 Hz (frameHz_): frame()
    // The standalone application's device manager changed (a MIDI device plugged in or out, an input switched).
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    // Standalone: the MIDI inputs available and enabled now.
    void scanMidiInputs(juce::StringArray& available, juce::StringArray& enabled) const;
    // Draws the changed areas of the desktop into the image and has them repainted.
    void flush();
    // Image of w × h screen pixels, the whole desktop drawn into it.
    void render(int w, int h);
    // Draws area r of the desktop into the image; returns the changed area of the image (screen pixels).
    juce::Rectangle<int> draw(const gemui::Rect& r);
    void dropImage();  // the image drawn again whole at the next paint or frame
    juce::Rectangle<int> toComponent(const juce::Rectangle<int>& area) const;
    // Asynchronous file dialog: suggested file, folder remembered in the preferences ("lastFolder"); one file to
    // open or save, several files or a folder.
    enum class Choose { Open, Save, Several, Folder };
    void launchChooser(const FileDialog& dialog, Choose how,
                       std::function<void(const std::vector<std::string>& paths)> done);
    gemui::Point logical(const juce::MouseEvent& e) const noexcept;  // mouse → desktop pixel, clamped to the desktop
    // Rendering engine of the window that shows the editor, from the "renderer" preference (Windows).
    void applyRenderer();
    void applyZoom(int percent);  // editor size for this zoom (clamped); the caller stores the preference if needed
    // Resize limits, proportions and size for the desktop's current size (Settings > Desktop columns and rows),
    // at the same zoom.
    void applyDesktopSize();
    // A preference changed by this window: kept at once, written to the file half a second later (savePreferences).
    void storePreference(const juce::String& key, const juce::String& value);
    void savePreferences();  // writes the changed preferences now, if any (writePreferences)
    // Settings of this copy of the standalone application (its MIDI learn map); nullptr in a host.
    juce::PropertySet* copySettings() const;
    // Releases the held keys that the system no longer reports as pressed (all of them if `all`).
    void releaseKeys(bool all);
    juce::AffineTransform toScreen() const noexcept;  // logical pixels → component

    // pluginui::Host : the interface the GEM window uses, documented in pluginui/Host.h; each override forwards to the
    // processor, the preferences or JUCE. All are called on the message thread.
    float param(int index) const override;
    void beginGesture(int index) override;
    void setParam(int index, float plain) override;
    void endGesture(int index) override;
    uint64_t extrasVersion() const override;
    uint64_t stateLoads() const override;
    NonParamState extras() const override;
    void editExtras(const std::function<void(NonParamState&)>& edit) override;
    bool followPattern(int idx) override;
    void programLoaded(int program) override;
    void screenMidi(uint8_t status, uint8_t data1, uint8_t data2) override;
    void controllerMidi(uint8_t status, uint8_t data1, uint8_t data2) override;
    bool hostNote(std::array<uint8_t, 3>& message) override;
    bool monitorMidi(plugin::MonitorMessage& message, std::vector<uint8_t>& sysEx) override;
    void setMidiCapture(const MidiKeys& keys, bool armed) override;
    bool learnMidi(std::array<uint8_t, 3>& message) override;
    bool portMidi(std::string& port, std::array<uint8_t, 3>& message) override;
    bool portsTagged() const override;
    void seqCommand(SeqCommand command, int a, int b, int c) override;
    std::vector<std::string> gridPorts() override;  // grid controller of the Session view
    std::vector<std::string> allGridPorts() override { return GridPort::ports(); }
    bool openGridPort(const std::string& port) override;
    bool gridMessage(std::vector<uint8_t>& message) override;
    void sendGrid(const std::vector<uint8_t>& message) override;
    void setGridDirect(const std::array<int16_t, 128>& table) override { selGrid().setDirect(table); }
    int gridPlayed() override { return selGrid().played(); }
    void setGridRepeat(double periodMs, double phase, double beatMs) override {
        selGrid().setRepeat(periodMs, phase, beatMs);
    }
    void selectGrid(int id) override { gridSel_ = id; }
    bool shiftHeld() override { return juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown(); }
    void copyText(const std::string& text) override;  // the MIDI monitor's Copy
    std::vector<std::string> surfacePorts() override;  // Mackie Control surface of the Mixer
    std::vector<std::string> enabledPorts(const GridPort& port) const;
    // The standalone's inputs the grid, the controllers, the surfaces and the scouts turned off while they hold them
    // (Indus, 13/12/2026 23:47, « un port défini dans Audio/MIDI settings n'est pas conservé »): still on for
    // the user, in Audio/MIDI settings, in the ports offered and in the preference "midiTaken" that turns them on
    // again at the next start (the device manager's own state keeps them off).
    std::vector<GridPort*> heldPorts();
    bool takenInput(const juce::String& id) const;
    void rememberTaken();
    void restoreTaken();
    bool openSurfacePort(const std::string& port) override;
    bool surfaceMessage(std::vector<uint8_t>& message) override;
    void sendSurface(const std::vector<uint8_t>& message) override;
    void selectSurface(int unit) override { surfaceSel_ = unit; }
    void openScout(const std::vector<std::string>& ports) override;
    bool scoutMessage(std::string& port, std::vector<uint8_t>& message) override;
    void sendScout(const std::string& port, const std::vector<uint8_t>& message) override;
    void closeScout() override;
    std::vector<std::string> feedbackPorts() override;  // MIDI learn feedback
    bool openFeedbackPort(const std::string& port) override;
    void sendFeedback(const std::vector<uint8_t>& message) override;
    const EngineStatus* engineStatus() override;
    void resetLoudness() override;  // the Mixer's LUFS
    pluginui::EditorSession& session() override;
    bool standalone() const override;
    int screenDeskHeight() const override;
    bool synthApp() const override { return STYM_SYNTH_APP != 0; }  // the STYM2149 Synth build
    int copyNumber() const override;
    std::string midiStatus() const override;
    std::string version() const override;
    void quit() override;
    bool canFullScreen() const override;
    bool fullScreen() const override { return fullScreen_; }
    void setFullScreen(bool on) override;
    bool canStayOnTop() const override;
    void setOnTop(bool on) override;
    std::string windowPlace() const override;
    void setWindowPlace(const std::string& place) override;
    std::array<int, 2> fullScreenDesk() const override { return fullDesk_; }
    std::array<int, 2> fullScreenDeskAt(int percent) const override;
    int zoom() const override { return fullScreen_ ? fullPick_ : zoom_; }  // Options > Zoom
    void setZoom(int percent) override;
    bool hasAudioSettings() const override;
    AudioDevices audioDevices() const override;
    uint64_t audioDevicesVersion() const override { return devicesVersion_; }
    void scanAudioDevices() override;
    std::string setAudioType(int type) override;
    std::string setAudioOutput(int output) override;
    std::string setAudioRate(int hz) override;
    std::string setAudioBuffer(int samples) override;
    std::string flipAudioPair(int pair) override;
    void playTestSound() override;
    void showAudioControlPanel() override;
    void resetAudioDevice() override;
    void setMidiInput(const std::string& id, bool on) override;
    void pairBluetoothMidi() override;
    std::string audioFilePatterns() const override;
    void loadDigidrum(int slot, const std::string& path) override;
    void loadDmaSample(int slot, const std::string& path) override;
    Recorder recorder() const override;
    void armRecorder(int chip) override;
    void disarmRecorder() override;
    void clearRecording() override;
    RegisterTake recordedTake() const override;
    std::string loadYm(std::string_view bytes, const std::string& fileName) override;
    bool ymQueue(std::string_view bytes, const std::string& fileName, int subsong) override;
    void ymUnqueue() override;
    std::string playProject(const plugin::ParamValues& values, const plugin::NonParamState& extras, bool song,
                            const std::string& name, const plugin::PlayerFileTags& tags,
                            const plugin::ProjectLength* length = nullptr) override;
    YmPlayer ymPlayer() const override;
    void ymPlay(bool on) override;
    void ymApart(bool on) override;
    void ymBorrow(bool on) override;  // Information box's demo songs
    void ymRewind() override;
    void ymSubsong(int subsong) override;
    void ymLoop(bool on) override;
    void ymSkip(int d) override;
    void ymCrossfade(double seconds) override;
    void ymFadeOut(double seconds) override;  // Player's Fade out/in
    void ymFadeIn(double seconds) override;
    void ymVolume(float gain) override;
    void ymNormalize(float gain) override;
    void ymMeasureLoudness() override;
    void ymMonitor(int model) override;
    void ymComputer(int computer) override;
    void ymVoiceMute(uint8_t mask) override;
    void ymTrackMutes(uint64_t tracks, uint64_t channels) override;
    void ymDmaScopeTracks(uint64_t tracks) override;
    void focusScope(int track) override;
    void ymStereo(int percent, int layout) override;
    void ymVbl(int preset) override;
    void ymSpeed(int percent, bool follows) override;
    void ymSpeedCenti(int centi, bool follows) override;
    void ymSeek(uint32_t frame) override;
    YmExportJob ymExportJob() const override;
    void ymClose() override;
    std::string digidrumLibrary() const override;
    void setDigidrumLibrary(const std::string& json) override;
    std::string dmaLibrary() const override;
    void setDmaLibrary(const std::string& json) override;
    std::string preference(std::string_view key, std::string_view fallback) const override;
    void setPreference(std::string_view key, std::string_view value) override;
    void removePreference(std::string_view key) override;
    void preferenceEffect(std::string_view key);  // what the preference's value now changes at once
    std::string systemLanguage() const override;
    std::vector<TextFile> languageFiles() const override;
    std::string installedLanguagesFolder() const override;
    bool openLanguagesFolder(const std::vector<TextFile>& files) override;
    std::string keyboardLayout() const override;
    bool rendererChoice() const override;
    bool rendererOffers(const std::string& value) const override;
    // Files: whole project replaced (File > Load > Project), state of a new project (File > New), dialogs and
    // whole-file access with absolute UTF-8 paths, streamed exports (createFile).
    void loadProject(const ParamValues& values, const NonParamState& extras) override;
    NonParamState newExtras() const override;
    // Configuration of the standalone application: the processor's state as a host saves it, put back as a
    // host reads it, kept in this copy's settings ("configFile", and "filterState" for the next start).
    std::string configuration() const override;
    std::string loadConfiguration(std::string_view bytes) override;
    void keepConfiguration(const std::string& path, std::string_view bytes) override;
    std::string configurationFile() const override;
    std::string autosaveFolder() const override;
    std::string controllersFolder() const override;
    bool makeFolder(const std::string& path) override;
    void chooseFileToOpen(const FileDialog& dialog, std::function<void(const std::string& path)> done) override;
    void chooseFileToSave(const FileDialog& dialog, std::function<void(const std::string& path)> done) override;
    void choosePaths(const FileDialog& dialog, bool folder,
                     std::function<void(const std::vector<std::string>& paths)> done) override;
    std::optional<std::string> readFile(const std::string& path, size_t maxBytes) const override;
    bool writeFile(const std::string& path, std::string_view bytes) override;
    std::optional<std::string> readFileHead(const std::string& path, size_t maxBytes) const override;
    bool patchFile(const std::string& path, uint64_t offset, std::string_view bytes) override;
    std::vector<std::string> filesInFolder(const std::string& folder) const override;
    std::vector<std::string> foldersInFolder(const std::string& folder) const override;
    bool fileExists(const std::string& path) const override;
    void revealFile(const std::string& path) override;
    bool hasDocument(const std::string& name) const override;
    bool openDocument(const std::string& name) override;
    bool dragFilesOut(const std::vector<std::string>& paths) override;
    std::unique_ptr<ymio::ByteSink> createFile(const std::string& path) override;
    uint32_t hostSampleRate() const override;
    // Patches library: Patches.json, in the folder of the preferences file.
    std::string patchLibrary() const override;
    void setPatchLibrary(const std::string& json) override;

    StymProcessor& processor_;  // owns this editor's lifetime (host-managed)
    // param(): the plain value of each parameter, converted again only when the bits of its normalised value moved
    // (MainWindow::tick reads all 2 574 at each frame; optimisation review 22/11/2026, O19). Message thread only.
    // 0xFFFFFFFF, a NaN getValue never returns, until the first read.
    mutable std::array<uint32_t, kParamCount> paramNorm_ = [] {
        std::array<uint32_t, kParamCount> a;
        a.fill(0xFFFFFFFFu);
        return a;
    }();
    mutable std::array<float, kParamCount> paramPlain_{};
    // The user's preferences (Preferences.settings), shared by every instance.
    std::unique_ptr<juce::PropertiesFile> prefs_;
    bool background_ = false;  // runs the controllers with the window closed, never drawn
    juce::StringPairArray unsavedPrefs_{false};  // preferences changed and not written yet
    juce::StringArray removedPrefs_;             // and taken out
    // preference(): the values read, by key (none: the key is not in the file), until the next store, removal or
    // write (OU1). Message thread only.
    struct PrefHash {
        using is_transparent = void;
        size_t operator()(std::string_view k) const noexcept { return std::hash<std::string_view>{}(k); }
    };
    mutable std::unordered_map<std::string, std::optional<std::string>, PrefHash, std::equal_to<>> prefCache_;
    double prefsDueAt_ = 0;                      // when to write them (half a second after the first change)
    juce::Image image_;  // the desktop at the screen pixels of the component (made by the first paint)
    JucePainter::Cache cache_;  // masks and pattern cells at the image's scale (screen pixels per desktop pixel)
#if STYM_OPENGL
    // Settings > Renderer > OpenGL: the image shown by the graphics card, read on its thread under imageLock_
    // (taken here whenever the image changes); destroyed before them.
    std::mutex imageLock_;
    std::unique_ptr<GlScreen> gl_;
#endif
    int zoom_ = 100;            // window size in %, 50 to zoomMax_, remembered in the preference "zoom"
    int zoomMax_ = 200;         // the largest display filled, 200 at least
    int deskW_ = 0, deskH_ = 0;  // the size it is set for (the window's, from the constructor on)
    juce::StringArray midiInputs_;  // standalone: MIDI inputs enabled and present at the last look
    juce::StringArray midiGone_;    // enabled inputs unplugged, to open again when they come back
    uint64_t devicesVersion_ = 0;   // standalone: counts the changes of the device manager
    // Full screen: on, the zoom it shows at (a whole multiple of 160, or less on a screen smaller than the
    // smallest desktop), the desktop that fills the screen at that zoom, and the zoom of the window to come back to.
    bool fullScreen_ = false, fullScreenAsked_ = false;
    bool keepPlace_ = false;  // full screen left by the system (restore button, a drag): the window left there
    int fullZoom_ = kFullZoom, windowZoom_ = 100;
    // The MIDI inputs of the standalone application with their port: filled on the MIDI thread
    // (handleIncomingMidiMessage), read on the message thread (portMidi).
    void handleIncomingMidiMessage(juce::MidiInput* source, const juce::MidiMessage& message) override;
    juce::CriticalSection portMidiLock_;
    std::deque<std::pair<juce::String, std::array<uint8_t, 3>>> portMidi_;
    int fullBase_ = kFullZoom;            // the automatic zoom of full screen, before Options > Zoom
    std::array<int, 2> fullArea_{0, 0};  // the screen's area that full screen fills, in screen pixels
    int fullPick_ = 100;  // Options > Zoom in full screen: percent of the automatic zoom, "fullZoom"
    std::array<int, 2> fullDesk_{0, 0};
    static constexpr int kFullZoom = 160;
    void measureFullScreen();  // fullZoom_ and fullDesk_ from the display of the window
        bool applyingZoom_ = false;  // the editor is setting its own size: resized() does not store it as a choice
    gemui::Pointer pointer_ = gemui::Pointer::Arrow;  // last pointer given to JUCE (changed only when it differs)
    std::unique_ptr<juce::FileChooser> chooser_;  // the open file dialog; it must live until its callback has run
    // Held keys (JUCE code → press passed on): JUCE reports neither auto-repeat nor the release of a given key
    // (keyStateChanged only says that the keyboard state changed).
    std::map<int, gemui::KeyEvent> keysDown_;
    bool draggingOut_ = false;  // dragFilesOut
    std::unique_ptr<GlobalMediaKeys> mediaKeys_;  // the media keys without the focus
    bool mediaTried_ = false;                     // asked for (the Player view shows), taken or not
    mutable std::string layout_;  // system keyboard layout, asked again after a second
    mutable juce::uint32 layoutAt_ = 0;  // when it was last asked (juce::Time::getMillisecondCounter)
    int frameHz_ = 30;  // rate of the timer: MainWindow::frameRate
    double lastFrame_ = 0;  // time of the last frame (ms), for the frames the mouse moves give
    std::unique_ptr<EngineStatus> live_;  // the latest status, its oscilloscope from the live ring
    plugin::LiveScope liveScope_;
    std::unique_ptr<juce::VBlankAttachment> vblank_;  // the frames at the screen's refresh while the demo plays
    // Frame statistics: with the variable STYM2149_FRAME_STATS set to a file, every 5 s a line of what the
    // frames took (interval, tick, drawing, copy to the window, screen pixels painted) is appended to it.
    struct FrameStats {
        juce::File file;
        double since = 0, last = 0;  // start of the period, previous frame (ms)
        int frames = 0, late = 0, paints = 0;
        double maxGap = 0, tickSum = 0, tickMax = 0, drawSum = 0, drawMax = 0, paintSum = 0, paintMax = 0;
        double pixels = 0;
        std::vector<double> gaps;
    };
    std::unique_ptr<FrameStats> stats_;
    void statsFrame(double start, double ticked, double drawn);
    void statsWrite(double now);
    double lastDragDraw_ = 0;              // the desktop drawn last during a drag
    uint32_t ymLoads_ = 0;                 // tunes and projects loaded by the Player (Host::YmPlayer::loads)
    static constexpr double kDragDrawMs = 8;  // at most 125 drawings a second while dragging
    void frameIfDue();      // a frame now if the timer is late
    GridPort grid_;  // the grid controller of the Session view
    // The other controllers' ports, by their id (Host::selectGrid), and the one selected (0: grid_).
    std::map<int, std::unique_ptr<GridPort>> extraGrids_;
    int gridSel_ = 0;
    GridPort& selGrid();
    std::vector<std::unique_ptr<GridPort>> scouts_;  // the ports scouted for a moment
    GridPort surface_{100};  // the Mixer's Mackie Control surface: echoes dropped within 100 ms
    GridPort surfaceXt_{100};  // its extender
    int surfaceSel_ = 0;
    GridPort& selSurface() noexcept { return surfaceSel_ == 1 ? surfaceXt_ : surface_; }
    std::unique_ptr<juce::MidiOutput> feedbackOut_;  // the values of the learned controls sent back
    std::unique_ptr<StymWindow> window_;  // last: destroyed first

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StymEditor)
};

}  // namespace stym::plugin
