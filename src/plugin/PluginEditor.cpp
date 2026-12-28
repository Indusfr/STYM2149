// STYM2149 — plugin: JUCE editor, GEM window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of PluginEditor.h, in this order: helpers (zoom, cursors), preferences, construction, size and full
// screen, drawing (paint, render, draw, flush, frame), mouse and keyboard, then the pluginui::Host functions
// (parameters, state, MIDI queues, grid, audio and MIDI devices of the standalone application, sample loading, YM
// Player, libraries, preferences, languages, configuration, file dialogs and files).
#include "PluginEditor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#if JucePlugin_Build_Standalone
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

#include "BuildId.h"
#include "DataFolders.h"
#include "KeyboardLayout.h"
#include "MediaKeys.h"
#include "PluginProcessor.h"
#include "StandaloneSlot.h"
#include "gemui/Alert.h"
#include "gemui/Language.h"
#include "plugincore/Digidrum.h"
#include "plugincore/DmaSample.h"
#include "plugincore/Mapping.h"
#include "plugincore/State.h"
#include "plugincore/SteMemory.h"
#include "pluginui/DeskSize.h"
#include "pluginui/IconData.h"
#include "pluginui/PlayerView.h"
#include "pluginui/Widgets.h"
#include "stymassets/Assets.h"

namespace stym::plugin {
// Everything in this file runs on JUCE's message thread (see PluginEditor.h); the audio thread is reached only through
// StymProcessor's lock-free queues and snapshots.
namespace {


// UTF-8 text of the core as a juce::String.
juce::String str(std::string_view s) { return juce::String::fromUTF8(s.data(), int(s.size())); }

// Folder of the preferences and of the installed files: the application's own (DataFolders.h).
const char* const kAppFolder = appFolderName();

// Window sizes offered, in percent (kZoomMax grows with the display: maxZoom)
constexpr int kZoomMin = 50, kZoomMax = 200;
// Size of the editor at a zoom: the 100 % zoom shows the desktop at 5/8 of its logical size, half of it (first DAW
// test, item 5) made 25 % larger (second DAW test, item 15); 160 % shows it at its logical size.
constexpr int kZoomFull = 160;
constexpr int zoomed(int logicalSize, int zoom) noexcept { return logicalSize * zoom / kZoomFull; }

// Largest zoom: the window grows until it fills the user area of the largest display (an 8K screen, for
// one), 200 % at least, as before.
int maxZoom(int deskW, int deskH) {
    int best = kZoomMax;
    for (const auto& d : juce::Desktop::getInstance().getDisplays().displays) {
        const auto a = d.userBounds;
        const double z = std::min(double(a.getWidth()) * kZoomFull / deskW, double(a.getHeight()) * kZoomFull / deskH);
        best = std::max(best, int(std::floor(z)));
    }
    return best;
}

// Starting size when the window was never resized (the prototype's autoZoom, from the main display). The thresholds
// are the prototype's, compared here with the display's user area in logical pixels instead of the browser window.
int autoZoom() {
    const auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    if (d == nullptr) return 100;
    const auto a = d->userBounds;
    if (a.getWidth() < 1100.f || a.getHeight() < 700.f) return 50;
    if (a.getWidth() < 1400.f || a.getHeight() < 850.f) return 75;
    if (a.getWidth() > 2400.f) return 125;
    return 100;
}

// Drawn cursor of the prototype (pencil, scissors, bee) as an ARGB image: black, white or transparent pixels.
juce::MouseCursor drawnCursor(const pluginui::icons::Cursor& c) {
    const gemui::Bitmap& mask = c.mask.bitmap();
    const gemui::Bitmap& ink = c.ink.bitmap();
    juce::Image img(juce::Image::ARGB, std::max(1, mask.w), std::max(1, mask.h), true);
    for (int y = 0; y < mask.h; ++y)
        for (int x = 0; x < mask.w; ++x)
            if (mask.at(x, y)) img.setPixelAt(x, y, ink.at(x, y) ? juce::Colours::black : juce::Colours::white);
    return {img, c.hotX(), c.hotY()};
}

// System cursor for a gemui pointer. JUCE has no "cell" (thick cross), "not-allowed" or "context-menu": the thin
// cross and the arrow replace them.
juce::MouseCursor systemCursor(gemui::Pointer p) {
    switch (p) {
    case gemui::Pointer::Hand: return juce::MouseCursor::PointingHandCursor;
    case gemui::Pointer::Move: return juce::MouseCursor::DraggingHandCursor;
    case gemui::Pointer::ResizeH: return juce::MouseCursor::LeftRightResizeCursor;
    case gemui::Pointer::ResizeDiag: return juce::MouseCursor::BottomRightCornerResizeCursor;
    case gemui::Pointer::Crosshair:
    case gemui::Pointer::Cell: return juce::MouseCursor::CrosshairCursor;
    case gemui::Pointer::Pencil: {
        static const juce::MouseCursor pencil = drawnCursor(pluginui::icons::kCursorPencil);
        return pencil;
    }
    case gemui::Pointer::Scissors: {
        static const juce::MouseCursor scissors = drawnCursor(pluginui::icons::kCursorScissors);
        return scissors;
    }
    case gemui::Pointer::Busy: {
        static const juce::MouseCursor bee = drawnCursor(pluginui::icons::kCursorBee);
        return bee;
    }
    case gemui::Pointer::Arrow:
    case gemui::Pointer::NotAllowed:
    case gemui::Pointer::ContextMenu: return juce::MouseCursor::NormalCursor;
    }
    return juce::MouseCursor::NormalCursor;
}

// The JUCE modifier keys as gemui's.
gemui::Modifiers mods(const juce::ModifierKeys& m) {
    gemui::Modifiers r;
    r.shift = m.isShiftDown();
    r.ctrl = m.isCommandDown();  // Ctrl on Windows and Linux, Cmd on macOS
    r.alt = m.isAltDown();
    return r;
}

#if JucePlugin_Build_Standalone
// The standalone application's holder (processor and devices); null in a plugin.
juce::StandalonePluginHolder* standaloneHolder() { return juce::StandalonePluginHolder::getInstance(); }
#endif

}  // namespace

// File specific to the interface: Preferences.settings in the STYM2149 folder (~/.config/STYM2149 on Linux,
// Application Support/STYM2149 on macOS, %APPDATA%\STYM2149 on Windows). The JUCE standalone application keeps its
// audio and MIDI devices in STYM2149.settings: on Windows, that file is in this same folder, and up to 0.9.0 the
// preferences were in it too; each JUCE save then put back the preferences read at its launch. The new file takes
// over the preferences of the old one once.
std::unique_ptr<juce::PropertiesFile> StymEditor::userPreferences() {
    juce::PropertiesFile::Options o;
    o.applicationName = "Preferences";
#if JUCE_LINUX || JUCE_BSD
    o.folderName = juce::String("~/.config/") + kAppFolder;
#else
    o.folderName = kAppFolder;
#endif
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    o.millisecondsBeforeSaving = -1;  // written by the editor itself, merged with the file (writePreferences)
    return openPreferences(o.getDefaultFile(), o);
}

std::unique_ptr<juce::PropertiesFile> StymEditor::openPreferences(const juce::File& file,
                                                                   const juce::PropertiesFile::Options& options) {
    const bool fresh = !file.existsAsFile();
    auto prefs = std::make_unique<juce::PropertiesFile>(file, options);
#if STYM_PLAYER_APP || STYM_SYNTH_APP
    (void)fresh;  // the Player and the Synth have no older file to take over
#else
    const juce::File old = file.getSiblingFile("STYM2149.settings");
    if (fresh && old.existsAsFile()) {
        // Keys of the JUCE standalone application (StandalonePluginHolder, StandaloneFilterWindow): left out.
        static const juce::StringArray kStandaloneKeys{"audioSetup", "shouldMuteInput", "filterState",
                                                       "lastStateFile", "windowX", "windowY"};
        juce::PropertiesFile previous(old, options);
        const juce::StringPairArray& all = previous.getAllProperties();
        for (int i = 0; i < all.size(); ++i)
            if (!kStandaloneKeys.contains(all.getAllKeys()[i]))
                prefs->setValue(all.getAllKeys()[i], all.getAllValues()[i]);
        prefs->saveIfNeeded();
    }
#endif
    return prefs;
}

// Every copy of the standalone application and every instance of the plugin in hosts keep their preferences
// in memory: the file is read again just before writing, so that only the keys changed here replace those in the
// file. Two copies writing within the same instant could still lose one change; a person changes one copy at a time.
void StymEditor::writePreferences(juce::PropertiesFile& file, const juce::StringPairArray& changed,
                                  const juce::StringArray& removed) {
    file.reload();  // values read over the ones in memory (JUCE keeps keys missing from the file)
    for (int i = 0; i < changed.size(); ++i) file.setValue(changed.getAllKeys()[i], changed.getAllValues()[i]);
    for (const juce::String& k : removed) file.removeValue(k);
    file.saveIfNeeded();
}

// Sets the value in memory now and schedules the file write half a second after the first unsaved change (frame() calls
// savePreferences), so that a slider dragged through many values writes the file once.
void StymEditor::storePreference(const juce::String& key, const juce::String& value) {
    if (!prefs_) return;
    prefs_->setValue(key, value);
    prefCache_.clear();  // the keys are compared without case: every value read again (OU1)
    if (unsavedPrefs_.size() == 0 && removedPrefs_.isEmpty()) prefsDueAt_ = juce::Time::getMillisecondCounterHiRes() + 500.0;
    unsavedPrefs_.set(key, value);
    removedPrefs_.removeString(key);
}

// A preference taken out: its default again for every reader, the file written as for a change.
void StymEditor::removePreference(std::string_view key) {
    if (!prefs_ || key == "midiMap") return;
    const juce::String k = str(key);
    prefs_->removeValue(k);
    prefCache_.clear();
    if (unsavedPrefs_.size() == 0 && removedPrefs_.isEmpty()) prefsDueAt_ = juce::Time::getMillisecondCounterHiRes() + 500.0;
    unsavedPrefs_.remove(juce::StringRef(k));
    removedPrefs_.addIfNotAlreadyThere(k);
    preferenceEffect(key);
}

void StymEditor::savePreferences() {
    if (!prefs_ || (unsavedPrefs_.size() == 0 && removedPrefs_.isEmpty())) return;
    writePreferences(*prefs_, unsavedPrefs_, removedPrefs_);
    prefCache_.clear();  // reload() took the values other copies wrote meanwhile
    unsavedPrefs_.clear();
    removedPrefs_.clear();
}

StymEditor::StymEditor(StymProcessor& owner) : StymEditor(owner, userPreferences()) {}

StymEditor::StymEditor(StymProcessor& owner, bool background) : StymEditor(owner, userPreferences(), background) {}

// Message thread (createEditor). Sizes the editor from the preferences and the display, empties the queues filled while
// the editor was closed, builds the GEM window and starts the frame timer.
StymEditor::StymEditor(StymProcessor& owner, std::unique_ptr<juce::PropertiesFile> preferences, bool background)
    : AudioProcessorEditor(owner), processor_(owner), prefs_(std::move(preferences)), background_(background) {
    if (!background_) processor_.stopBackground();  // the controllers back in this window
    // The grid's keyboard and drum pads straight to the engine, on the MIDI thread.
    grid_.setDirectSink([this](int kind, int target, int velocity, double ms) {
        processor_.pushGridPad(kind, target, velocity, ms);
    });
    const int stored = prefs_->getIntValue("zoom", 0);
#if STYM_PLAYER_APP
    deskW_ = pluginui::PlayerWindow::kDeskW;  // its height follows the main window's: set by applyDesktopSize
    deskH_ = 480;
#else
    deskW_ = pluginui::MainWindow::widthFor(pluginui::MainWindow::preferredColumns(*this));
    deskH_ = pluginui::MainWindow::heightFor(pluginui::MainWindow::preferredRows(*this));
#endif
    zoomMax_ = maxZoom(deskW_, deskH_);
    // Size the window was last given, otherwise one from the display, not remembered (prototype); no larger than
    // the largest display now.
    zoom_ = stored >= kZoomMin ? std::min(stored, zoomMax_) : autoZoom();
    fullPick_ = std::clamp(prefs_->getIntValue("fullZoom", 100), kZoomMin, kZoomMax);
    // Smooth pixels by default (Settings > Pixels; default again since the eleventh DAW test, item 130).
    cache_.setSharp(prefs_->getValue("pixels", "smooth") == "sharp");
    processor_.dropHostNotes();  // notes received while the window was closed: stale
    processor_.dropMonitorMidi();
    processor_.dropLearnMidi();  // likewise for learned messages (the window reads the map again and gives it back)
    processor_.setEditorOpen(true);  // the editor applies the map from now on
    restoreTaken();  // the inputs a controller held at the last quit, on again before it takes them
    window_ = std::make_unique<StymWindow>(static_cast<pluginui::Host&>(*this));
    setOpaque(true);
    setWantsKeyboardFocus(true);
    // Resizable by the host (or the standalone application's window), in the desktop's proportions, from 50 % up to
    // the largest display; without a handle drawn by JUCE in the GEM desktop.
    const juce::ScopedValueSetter<bool> applying(applyingZoom_, true);  // provisional sizes: nothing to remember
    setResizable(true, false);
    applyDesktopSize();
    window_->tick(juce::Time::getMillisecondCounterHiRes());
    flush();
    // Frame statistics on request: STYM2149_FRAME_STATS=<file> (an absolute path).
    if (const juce::String path = juce::SystemStats::getEnvironmentVariable("STYM2149_FRAME_STATS", {}).trim();
        juce::File::isAbsolutePath(path)) {
        stats_ = std::make_unique<FrameStats>();
        stats_->file = juce::File(path);
    }
    startTimerHz(frameHz_);
#if JucePlugin_Build_Standalone
    // A MIDI input unplugged while a key is held, then plugged back: told by the device manager.
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) {
        juce::StringArray available, enabled;
        scanMidiInputs(available, enabled);
        midiInputsSeen(available, enabled);
        holder->deviceManager.addChangeListener(this);
        holder->deviceManager.addMidiInputDeviceCallback({}, this);  // every input, with its port
    }
#endif
}

// Message thread (the host closes the window). The processor lives on: on-screen notes are cut, MIDI learn disarmed and
// the preferences written.
StymEditor::~StymEditor() {
    stopTimer();
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) {
        holder->deviceManager.removeMidiInputDeviceCallback({}, this);
        holder->deviceManager.removeChangeListener(this);
    }
#endif
    // Notes held with the mouse must not stay stuck: on-screen playing is cut (CC 120).
    processor_.pushScreenMidi(0xB0, 120, 0);
    window_.reset();
    processor_.disarmMidiLearn();  // learn mode ends with the window
    savePreferences();
    // The processor moves the learned parameters alone until the editor opens again.
    processor_.setEditorOpen(false, preference("midiMap", "[]"));
    if (prefs_) prefs_->saveIfNeeded();
    processor_.editorClosed(background_);  // the controllers on with the window closed
}

// Options > Zoom: in a window, its size, remembered as when it is resized by hand; in full screen, the
// desktop's pixels scaled from the automatic zoom, the desktop filling the screen again (MainWindow::setZoom).
void StymEditor::setZoom(int percent) {
    if (!fullScreen_) {
        applyZoom(percent);
        storePreference("zoom", juce::String(zoom_));
        return;
    }
    fullPick_ = std::clamp(percent, kZoomMin, kZoomMax);
    storePreference("fullZoom", juce::String(fullPick_));
    measureFullScreen();
    applyDesktopSize();
}

void StymEditor::applyZoom(int percent) {
    const juce::ScopedValueSetter<bool> applying(applyingZoom_, true);
    zoom_ = std::clamp(percent, kZoomMin, zoomMax_);
    setSize(zoomed(deskW_, zoom_), zoomed(deskH_, zoom_));
    // The standalone application's window moved up where its bottom left the screen, the compact view's desktop grown
    // for a window (a plugin's window is the host's).
    if (juce::Component* top = getTopLevelComponent(); top != this && top != nullptr && top->isOnDesktop() &&
                                                       standalone() && !fullScreen_)
        if (const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect(top->getScreenBounds())) {
            const juce::Rectangle<int> a = d->userArea, b = top->getBounds();
            if (b.getBottom() > a.getBottom())
                top->setTopLeftPosition(b.getX(), std::max(a.getY(), a.getBottom() - b.getHeight()));
        }
    repaint();
}

// The tallest desktop that the editor's window, its frame and title bar counted, shows whole on the user area of the
// display it is on, at its zoom (Indus, 06/12/2026 18:43, a window taller than that is cut, with a scroll
// bar); 0 while it is on none, and in full screen.
int StymEditor::screenDeskHeight() const {
    const juce::Component* top = getTopLevelComponent();
    if (top == nullptr || !top->isOnDesktop() || fullScreen_ || zoom_ <= 0) return 0;
    const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect(top->getScreenBounds());
    if (d == nullptr) return 0;
    juce::Rectangle<int> a = d->userArea;
    // What the window adds around the editor: its own title bar and border, then the system's frame.
    a = a.withTrimmedRight(top->getWidth() - getWidth()).withTrimmedBottom(top->getHeight() - getHeight());
    if (const juce::ComponentPeer* peer = top->getPeer())
        if (const auto frame = peer->getFrameSizeIfPresent()) a = frame->subtractedFrom(a);
    if (a.getHeight() <= 0) return 0;
    return a.getHeight() * kZoomFull / zoom_;
}

// Resize limits and fixed aspect ratio of the editor for the desktop's current size (and the full-screen zoom when on),
// then the size at the current zoom.
void StymEditor::applyDesktopSize() {
    deskW_ = window_->deskWidth();
    deskH_ = window_->deskHeight();
    const juce::ScopedValueSetter<bool> applying(applyingZoom_, true);
    zoomMax_ = maxZoom(deskW_, deskH_);
    if (fullScreen_) {  // the zoom measured on the screen, whatever the window's
        zoomMax_ = std::max(zoomMax_, fullZoom_);
        zoom_ = fullZoom_;
    }
    // The proportions first: JUCE's constrainer would otherwise keep the old ones for the new limits.
    getConstrainer()->setFixedAspectRatio(0.0);
    setResizeLimits(zoomed(deskW_, kZoomMin), zoomed(deskH_, kZoomMin), zoomed(deskW_, zoomMax_),
                    zoomed(deskH_, zoomMax_));
    getConstrainer()->setFixedAspectRatio(double(deskW_) / double(deskH_));
    dropImage();  // drawn again whole at the next paint, at the new size
    applyZoom(zoom_);
}

// JUCE: the host or the user resized the window. A size set by the editor itself (applyingZoom_) is ignored; any other
// becomes the remembered zoom.
void StymEditor::resized() {
#if !STYM_PLAYER_APP  // the Player's window has no full screen (canFullScreen), nor toggleFullScreen
    if (fullScreen_ && !applyingZoom_) {
        // The window's restore button (or a drag of its title bar) took it out of maximized: full screen off, as F11.
        if (const auto* top = dynamic_cast<const juce::ResizableWindow*>(getTopLevelComponent());
            top != nullptr && !top->isFullScreen()) {
            juce::Component::SafePointer<StymEditor> self(this);
            juce::MessageManager::callAsync([self] {
                if (self == nullptr || !self->fullScreen_) return;
                // The window left where the system or the drag put it, not moved back (review of 23/12/2026,
                // N2).
                self->keepPlace_ = true;
                self->window_->toggleFullScreen();
                self->keepPlace_ = false;
            });
        }
        return;
    }
#endif
    if (applyingZoom_ || fullScreen_) return;  // in full screen the zoom is the screen's, not a choice
    // Size given by the host or by the user: the zoom follows the width and becomes the remembered choice.
    zoom_ = std::clamp(int(std::lround(getWidth() * double(kZoomFull) / deskW_)), kZoomMin, zoomMax_);
    storePreference("zoom", juce::String(zoom_));
    repaint();
}

// JUCE: the editor was put on (or taken off) a window. The renderer can only be chosen once there is a peer; full
// screen is restored from the last session.
void StymEditor::parentHierarchyChanged() {
#if JUCE_WINDOWS && JUCE_VERSION < 0x090000
    // CLAP on Windows (Indus, 28/11/2026 05:01, FL Studio showed the top left of a window zoomed, the VST3
    // right): clap-juce-extensions scales the editor by the host's scale and gives the host the scaled size, while the
    // window JUCE made scales by the display's DPI too, so the scale was applied twice. As the wrapper does with JUCE 9,
    // its window stays 1:1, its native size pushed again.
    // Only when both scale: the host gave a scale (the editor's transform) and the window follows the DPI.
    if (processor_.is_clap && !getTransform().isIdentity())
        if (juce::ComponentPeer* peer = getPeer(); peer != nullptr && peer->getPlatformScaleFactor() != 1.0) {
            peer->setCustomPlatformScaleFactor(1.0);
            peer->setBounds(peer->getComponent().getBounds(), false);
        }
#endif
    applyRenderer();
#if !STYM_PLAYER_APP
    // Full screen kept from the last session, once the window is on the screen.
    if (!fullScreenAsked_ && canFullScreen() && getPeer() != nullptr && prefs_->getValue("fullScreen", "0") == "1") {
        fullScreenAsked_ = true;
        juce::Component::SafePointer<StymEditor> self(this);
        juce::MessageManager::callAsync([self] {
            if (self != nullptr && !self->fullScreen_) self->window_->toggleFullScreen();
        });
    }
#endif
}

// (The quoted remark below, in English: "I did not want a real full screen [...] but the Windows window to take the
// whole size of the Windows desktop. The window control is missing".)
// Full screen (Indus, 13/11/2026 23:42): the standalone application of the editor only; a plugin's window
// is the host's. Since 14/11/2026 09:03 (Indus: « je ne voulais pas un véritable fullscreen [...] mais que la fenêtre
// Windows prenne toute la taille du bureau Windows. Il manque le contrôle de fenêtre »): the window maximized, its
// title bar and buttons kept, the GEM desktop as large as what the window holds.
bool StymEditor::canFullScreen() const {
#if STYM_PLAYER_APP
    return false;
#else
    return standalone() && getTopLevelComponent() != nullptr && getTopLevelComponent() != this;
#endif
}

// Computes fullZoom_ and fullDesk_ for the display that holds the window (message thread, before maximizing).
void StymEditor::measureFullScreen() {
    const juce::Component* top = getTopLevelComponent();
    const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect(top->getScreenBounds());
    if (d == nullptr) d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    if (d == nullptr) return;
    // The window maximized (Indus, 14/11/2026 09:03): the work area of the screen (without the taskbar), less the
    // window's own frame and title bar, which stay.
    juce::Rectangle<int> a = d->userArea;
    if (const juce::ComponentPeer* peer = top->getPeer(); peer != nullptr && top->isOnDesktop()) {
        if (const auto* dw = dynamic_cast<const juce::DocumentWindow*>(top); dw != nullptr && !dw->isUsingNativeTitleBar()) {
            a.removeFromTop(dw->getTitleBarHeight());
            // The border the window will have once maximized: JUCE's ResizableWindow draws 1 px then, 4 px before;
            // measured before, 3 px were lost on each side.
            const juce::BorderSize<int> border = dw->isFullScreen() ? dw->getBorderThickness() : juce::BorderSize<int>(1);
            a = border.subtractedFrom(a);
        } else if (const auto frame = peer->getFrameSizeIfPresent()) {
            a = frame->subtractedFrom(a);
        }
    }
    // A whole multiple of the desktop's own size (160 %: one screen pixel per desktop pixel), the nearest to the
    // window's zoom, so that the pixels stay sharp; the desktop as large as the screen at that zoom. A screen too small for the smallest desktop of Settings (8 columns, 10 rows) shows that one, smaller.
    const int minW = pluginui::DeskSize::widthFor(pluginui::DeskSize::kMinColumns);
    const int minH = pluginui::DeskSize::heightFor(pluginui::DeskSize::kMinRows);
    int z = kFullZoom * std::max(1, int(std::lround(double(windowZoom_) / kFullZoom)));
    auto fits = [&](int zoom) { return a.getWidth() * kFullZoom / zoom >= minW && a.getHeight() * kFullZoom / zoom >= minH; };
    while (z > kFullZoom && !fits(z)) z -= kFullZoom;
    if (!fits(z)) z = std::max(kZoomMin, int(std::floor(std::min(double(a.getWidth()) * kFullZoom / minW,
                                                                   double(a.getHeight()) * kFullZoom / minH))));
    fullBase_ = z;
    fullArea_ = {a.getWidth(), a.getHeight()};
    // Options > Zoom: the desktop's pixels larger or smaller than that, the smallest desktop still held.
    if (fullPick_ != 100) {
        int pick = std::max(kZoomMin, z * fullPick_ / 100);
        while (pick > kZoomMin && !fits(pick)) pick -= 1;
        z = pick;
    }
    fullZoom_ = z;
    // At a whole multiple of 160 %, every desktop pixel is a whole number of screen pixels: the desktop takes all the
    // pixels the window holds, so that it reaches its right and bottom edges (Indus, 15/11/2026 12:20; rounded
    // down to a multiple of 8 before, up to 7 desktop pixels of the window's colour were left there). Only the smaller
    // zoom of a too small screen keeps the multiples of 8.
    // The zoom of Options > Zoom too (Indus, 22/11/2026 18:41-18:54): at 150 % on a 3840 × 2160 screen, the
    // desktop rounded down to 8 px left a band of the window's colour on the right and at the bottom, the windows
    // made full not reaching the screen's edges; now less than one desktop pixel at most.
    if (z % kFullZoom == 0 || fullPick_ != 100)
        fullDesk_ = {a.getWidth() * kFullZoom / z, a.getHeight() * kFullZoom / z};
    else fullDesk_ = {a.getWidth() * kFullZoom / z / 8 * 8, a.getHeight() * kFullZoom / z / 8 * 8};
}

std::array<int, 2> StymEditor::fullScreenDeskAt(int percent) const {
    if (!fullScreen_ || fullArea_[0] <= 0) return {0, 0};
    const int z = std::max(kZoomMin, fullBase_ * std::max(1, percent) / 100);
    return {fullArea_[0] * kFullZoom / z, fullArea_[1] * kFullZoom / z};
}

void StymEditor::toggleFullScreen() {
#if !STYM_PLAYER_APP
    if (canFullScreen()) window_->toggleFullScreen();
#endif
}

// Host override called by MainWindow::toggleFullScreen: maximizes or restores the standalone window and remembers the
// choice.
void StymEditor::setFullScreen(bool on) {
    if (on == fullScreen_ || !canFullScreen()) return;
    auto* top = dynamic_cast<juce::ResizableWindow*>(getTopLevelComponent());
    if (top == nullptr) return;
    storePreference("fullScreen", on ? "1" : "0");
    if (on) {
        windowZoom_ = zoom_;
        measureFullScreen();
        fullScreen_ = true;
        // The desktop's colour around the editor, in the few pixels the screen holds beyond it.
        top->setBackgroundColour(!pluginui::colorMode(*this) ? juce::Colours::white
                                                                                 : juce::Colour(juce::uint32(gemui::colors::kFalconDesktop)));
        top->setFullScreen(true);  // maximized: the title bar and its buttons stay (not a kiosk mode)
    } else {
        fullScreen_ = false;
        fullDesk_ = {0, 0};
        top->setFullScreen(false);
        top->setBackgroundColour(getLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId));
        zoom_ = windowZoom_;
    }
    // MainWindow::toggleFullScreen sizes the desktop next (fitDesk), then flush the editor (applyDesktopSize).
}

// Always on top: the standalone application's window, kept over the others or not.
bool StymEditor::canStayOnTop() const {
    return standalone() && getTopLevelComponent() != nullptr && getTopLevelComponent() != this;
}

void StymEditor::setOnTop(bool on) {
    if (!canStayOnTop()) return;
    if (juce::Component* top = getTopLevelComponent(); top->isAlwaysOnTop() != on) top->setAlwaysOnTop(on);
}

// The standalone window's top left corner, "" in full screen or in a host.
std::string StymEditor::windowPlace() const {
    const juce::Component* top = getTopLevelComponent();
    if (top == nullptr || top == this || !top->isOnDesktop() || !standalone() || fullScreen_) return {};
    return std::to_string(top->getX()) + "," + std::to_string(top->getY());
}

// Moved there once the window has its size again (after the resize of the desktop), kept on a display's user area.
void StymEditor::setWindowPlace(const std::string& place) {
    const size_t comma = place.find(',');
    if (comma == std::string::npos || !standalone() || keepPlace_) return;
    const int x = std::atoi(place.c_str()), y = std::atoi(place.c_str() + comma + 1);
    juce::Component::SafePointer<StymEditor> self(this);
    juce::MessageManager::callAsync([self, x, y] {
        if (self == nullptr || self->fullScreen_) return;
        juce::Component* top = self->getTopLevelComponent();
        if (top == nullptr || top == self.getComponent() || !top->isOnDesktop()) return;
        juce::Rectangle<int> b = top->getBounds().withPosition(x, y);
        if (const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect(b))
            b = b.constrainedWithin(d->userArea);
        top->setTopLeftPosition(b.getPosition());
    });
}

// Windows: JUCE 8 shows a window through Direct2D by default, which uploads the whole image of the desktop to
// the graphics card at each paint, the image being drawn by the CPU (render). JUCE's software renderer copies only the
// repainted areas; it is the default. (The copy of the window that flickered at the top right of the Windows desktop,
// 24/10/2026 22:27, came from a test runner, Indus, 03/11/2026 21:21.) In a host, the window is the plugin's own
// (JUCE's wrapper), never the host's.
//
// OpenGL: the image is sent to the graphics card, only the areas drawn, and shown at the display's refresh
// (GlScreen); not without the Assets folder, whose message JUCE paints.
void StymEditor::applyRenderer() {
    const juce::String renderer = prefs_->getValue("renderer", "software");
#if STYM_OPENGL
    const bool gl = renderer == "opengl" && assets::present();
    if (gl != (gl_ != nullptr)) {
        dropImage();
        if (gl) gl_ = std::make_unique<GlScreen>(*this, imageLock_, image_);
        else gl_.reset();
        repaint();
    }
#endif
#if JUCE_WINDOWS
    juce::ComponentPeer* peer = getPeer();
    if (peer == nullptr) return;
    const bool direct2d = renderer == "direct2d";
    const int engine = peer->getAvailableRenderingEngines().indexOf(direct2d ? "Direct2D" : "Software Renderer");
    if (engine >= 0 && engine != peer->getCurrentRenderingEngine()) {
        peer->setCurrentRenderingEngine(engine);
        dropImage();  // drawn again whole at the next paint
        repaint();
    }
#endif
}

bool StymEditor::rendererChoice() const { return rendererOffers("direct2d") || rendererOffers("opengl"); }

bool StymEditor::rendererOffers(const std::string& value) const {
    if (value == "software") return true;
#if JUCE_WINDOWS
    if (value == "direct2d") return true;
#endif
#if STYM_OPENGL
    if (value == "opengl") return true;
#endif
    return false;
}

void StymEditor::dropImage() {
#if STYM_OPENGL
    const std::lock_guard<std::mutex> guard(imageLock_);
#endif
    image_ = {};
}

juce::AffineTransform StymEditor::toScreen() const noexcept {
    return juce::AffineTransform::scale(float(getWidth()) / float(deskW_), float(getHeight()) / float(deskH_));
}

// Without the Assets folder (Indus 20/11/2026: « Fichiers seulement », "files only") the GEM desktop has no font
// or icon to draw with: the editor says so with JUCE's own font instead, in the interface language, naming the places
// it looked in (DataFolders.h).
void StymEditor::paintMissingAssets(juce::Graphics& g) {
    g.fillAll(juce::Colours::white);
    const juce::String app = appFolderName();
    const auto line = [&](std::string_view english) {
        return str(gemui::uiText(english)).replace("{1}", app);
    };
    juce::String text = line("The Assets folder of {1} is missing.") + "\n\n" +
                        line("It holds the fonts, the icons, the demo songs and the factory sounds.") + "\n\n" +
                        line("Looked for in:") + "\n";
    for (const juce::File& f : installedFolders("Assets")) text << "    " << f.getFullPathName() << "\n";
    text << "\n" << line("Install {1} again, or name the folder in the variable STYM2149_ASSETS.");
    g.setColour(juce::Colours::black);
    g.setFont(juce::FontOptions(16.0f));
    g.drawFittedText(text, getLocalBounds().reduced(24), juce::Justification::topLeft, 40);
}

// JUCE paint (message thread): copies the desktop image, re-rendering it whole when the component's size in screen
// pixels changed.
void StymEditor::paint(juce::Graphics& g) {
    const double paintStart = stats_ ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    if (!assets::present()) {
        paintMissingAssets(g);
        return;
    }
    // The image has the screen pixels of the component (display scale included): drawn without scaling, one
    // image pixel per screen pixel.
    const float s = g.getInternalContext().getPhysicalPixelScaleFactor();
    const int w = std::max(1, int(std::lround(float(getWidth()) * s)));
    const int h = std::max(1, int(std::lround(float(getHeight()) * s)));
    if (image_.getWidth() != w || image_.getHeight() != h) render(w, h);
    // A component spanning part of a screen pixel (1150 px at 125 %: 1437.5) leaves the image's last column or row
    // partly covered: black below it, as below a desktop of other proportions, rather than what lay there.
    if (std::abs(float(w) - float(getWidth()) * s) > 1e-3f || std::abs(float(h) - float(getHeight()) * s) > 1e-3f)
        g.fillAll(juce::Colours::black);
    g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
    g.drawImageTransformed(image_, juce::AffineTransform::scale(float(getWidth()) / float(w),
                                                                float(getHeight()) / float(h)));
    if (stats_) {
        const double t = juce::Time::getMillisecondCounterHiRes() - paintStart;
        const juce::Rectangle<int> clip = g.getClipBounds();
        ++stats_->paints;
        stats_->paintSum += t;
        stats_->paintMax = std::max(stats_->paintMax, t);
        stats_->pixels += double(clip.getWidth()) * clip.getHeight() * double(s) * double(s);
    }
}

// A new image of w × h screen pixels with the whole desktop drawn at d = w / deskW_.
void StymEditor::render(int w, int h) {
    image_ = JucePainter::makeImage(w, h);  // RGB in 32 bits: copied to the window without alpha blending
    image_.clear(image_.getBounds(), juce::Colours::black);  // below the desktop if the proportions differ
    cache_.setScale(double(w) / deskW_);  // d: screen pixels per desktop pixel, from the width
    // A dragged window moves by the fewest desktop pixels that make whole screen pixels, 6 screen pixels at most:
    // copied, not drawn again. Otherwise by 1 desktop pixel, drawn again at each move.
    const double sc = cache_.scale();
    int q = 1;
    while (q * sc <= 6 + 1e-6 && std::abs(q * sc - std::round(q * sc)) > 1e-6) ++q;
    // None fits (the 100 % zoom at 125 % or 150 %): by 1 desktop pixel, copied to the nearest screen pixel.
    const bool fits = q * sc <= 6 + 1e-6;
    window_->desktop().setMoveStep(fits ? q : 1, !fits);
    draw(window_->desktop().bounds());
}

// Redraws the desktop area r (desktop pixels) into image_ with a JucePainter limited to its screen pixels; returns the
// screen pixels of the image drawn.
juce::Rectangle<int> StymEditor::draw(const gemui::Rect& r) {
    if (!image_.isValid() || r.empty()) return {};
    gemui::Desktop& desk = window_->desktop();
    const double d = cache_.scale();
    // Only the screen pixels of r change, but the widgets around it are painted too: the anti-aliased edges of their
    // glyphs and icons can reach up to two screen pixels outside their boxes.
    const int margin = 2 + int(std::ceil(2 / d));  // desktop pixels: two screen pixels (2 / d), plus 2
    const gemui::Rect around = gemui::Rect{r.x - margin, r.y - margin, r.w + 2 * margin, r.h + 2 * margin}.intersect(
        desk.bounds());
    // The painter covers the whole desktop but may only change `area`, the screen pixels of r. A desktop pixel
    // narrower than a screen pixel still paints one (onScreen): the last pixel of r can land on the screen pixel after
    // r's, which is painted again too, or a dragged outline leaves traces (tenth DAW test, item 129). The screen pixel
    // before r's is painted again too: a widget at half a pixel (a label at x 1095.5, its bounds rounded to
    // 1096) draws its text from 1095.5, which at 2/3 or 3/8 lands on the screen pixel before its bounds' first one: the
    // "Note" readout changing between "-" and "TP=…" left there a column or a row of the previous text.
    juce::Rectangle<int> area = JucePainter::onScreen(r.intersect(desk.bounds()), d);
    area = area.expanded(1).getIntersection(image_.getBounds());
    {
        JucePainter p(image_, desk.bounds(), cache_, area);
        desk.draw(p, around);
    }
    return area;
}

// Component area of screen pixels of image_.
juce::Rectangle<int> StymEditor::toComponent(const juce::Rectangle<int>& area) const {
    const double kx = double(getWidth()) / image_.getWidth(), ky = double(getHeight()) / image_.getHeight();
    // Edges on whole screen pixels (Indus, 18/11/2026 07:51): at a display scale that is not whole (125 %,
    // 150 %...), a component pixel spans part of a screen pixel, and a repaint whose edge falls inside one blends it with
    // what the window held before, leaving traces in the GEM greys under the windows above an animated one. The area
    // grows to the next multiple of q component pixels, q × the scale being a whole number of screen pixels.
    const auto grid = [](double k) {
        const double sc = 1.0 / k;  // screen pixels per component pixel
        for (int q = 1; q <= 8; ++q)
            if (std::abs(q * sc - std::round(q * sc)) < 1e-3) return q;
        return 8;
    };
    const int qx = grid(kx), qy = grid(ky);
    const auto down = [](int v, int q) { return v / q * q; };
    const auto up = [](int v, int q) { return (v + q - 1) / q * q; };
    const int x0 = down(int(std::floor(area.getX() * kx)), qx), y0 = down(int(std::floor(area.getY() * ky)), qy);
    return juce::Rectangle<int>::leftTopRightBottom(x0, y0, up(int(std::ceil(area.getRight() * kx)), qx),
                                                    up(int(std::ceil(area.getBottom() * ky)), qy))
        .getIntersection(getLocalBounds());
}

// After every event and every frame: follows a desktop resize and the pointer shape, then draws the areas the desktop
// marked as changed (takePending) and asks JUCE to repaint just those.
void StymEditor::flush() {
    // Settings > Desktop columns and rows changed the desktop's size: the editor follows.
    if (window_->deskWidth() != deskW_ || window_->deskHeight() != deskH_) applyDesktopSize();
    const gemui::Pointer pointer = window_->desktop().pointer();
    if (pointer != pointer_) {
        pointer_ = pointer;
        setMouseCursor(systemCursor(pointer));
    }
#if STYM_OPENGL
    // OpenGL: the image is made here, at the screen pixels of the window, under the lock the graphics card's
    // thread reads it with; the areas drawn are sent to it, then a frame is shown.
    std::unique_lock<std::mutex> guard(imageLock_, std::defer_lock);
    if (gl_) {
        guard.lock();
        const double s = gl_->scale();
        const int w = std::max(1, int(std::lround(getWidth() * s))), h = std::max(1, int(std::lround(getHeight() * s)));
        if (image_.getWidth() != w || image_.getHeight() != h) {
            window_->desktop().takePending();
            render(w, h);
            gl_->changedAll();
            gl_->show();
            return;
        }
    }
#endif
    const std::vector<gemui::Rect>& zones = window_->desktop().takePending();
    if (zones.empty()) return;
    if (!image_.isValid()) {
        repaint();  // the first paint draws the whole desktop
        return;
    }
    // Screen pixels of the image drawn: repainted by JUCE, or sent to the graphics card.
    const auto shown = [this](const juce::Rectangle<int>& area) {
        if (area.isEmpty()) return;
#if STYM_OPENGL
        if (gl_) {
            gl_->changed(area);
            return;
        }
#endif
        if (const juce::Rectangle<int> c = toComponent(area); !c.isEmpty()) repaint(c);
    };
    // The moved windows' pixels first: moved in the image when the move is a whole number of screen pixels,
    // drawn again at their new place otherwise (a display scale that is not whole).
    const gemui::Desktop& desk = window_->desktop();
    const double d = cache_.scale();
    for (const gemui::Desktop::Copy& c : desk.copies()) {
        const double sx = c.by.x * d, sy = c.by.y * d;
        const gemui::Rect to = c.from.translated(c.by.x, c.by.y);
        const bool whole = std::abs(sx - std::round(sx)) <= 1e-6 && std::abs(sy - std::round(sy)) <= 1e-6;
        // A window at a scale with no whole step: its pixels go to the nearest screen pixel of its new place,
        // a ring of 2 desktop pixels around it drawn exactly (what the rounding uncovers or overlaps); drawn whole and
        // exact at the release (Desktop::dropped).
        const bool near = !whole && c.window && desk.approxMoves();
        if (!whole && !near) {
            shown(draw(to));
            continue;
        }
        const int mx = near ? int(std::lround(to.x * d)) - int(std::lround(c.from.x * d)) : int(std::lround(sx));
        const int my = near ? int(std::lround(to.y * d)) - int(std::lround(c.from.y * d)) : int(std::lround(sy));
        const juce::Rectangle<int> src = JucePainter::onScreen(c.from, d).getIntersection(
            image_.getBounds().getIntersection(image_.getBounds().translated(-mx, -my)));
        if (src.isEmpty()) continue;
        image_.moveImageSection(src.getX() + mx, src.getY() + my, src.getX(), src.getY(), src.getWidth(),
                                src.getHeight());
        shown(src.translated(mx, my));
        if (near) {
            const gemui::Rect r = to.intersect(desk.bounds());
            for (const gemui::Rect& e : {gemui::Rect{r.x - 2, r.y - 2, r.w + 4, 2}, gemui::Rect{r.x - 2, r.bottom(), r.w + 4, 2},
                                         gemui::Rect{r.x - 2, r.y, 2, r.h}, gemui::Rect{r.right(), r.y, 2, r.h}})
                if (const gemui::Rect in = e.intersect(desk.bounds()); !in.empty()) shown(draw(in));
        }
    }
    for (const gemui::Rect& r : zones) shown(draw(r));
#if STYM_OPENGL
    if (gl_) gl_->show();
#endif
}

// One frame for the statistics: the gap since the previous frame, the time of MainWindow::tick and of the
// drawing into the image (flush); a gap over 1.5 periods of the rate asked counts as late (a frame skipped).
void StymEditor::statsFrame(double start, double ticked, double drawn) {
    FrameStats& f = *stats_;
    if (f.since == 0) f.since = start;
    if (f.last > 0) {
        const double gap = start - f.last;
        f.gaps.push_back(gap);
        f.maxGap = std::max(f.maxGap, gap);
        if (gap > 1.5 * 1000.0 / std::max(1, frameHz_)) ++f.late;
    }
    f.last = start;
    ++f.frames;
    f.tickSum += ticked - start;
    f.tickMax = std::max(f.tickMax, ticked - start);
    f.drawSum += drawn - ticked;
    f.drawMax = std::max(f.drawMax, drawn - ticked);
    if (drawn - f.since >= 5000.0) statsWrite(drawn);
}

// Appends the period's line to the file and starts a new period.
void StymEditor::statsWrite(double now) {
    FrameStats& f = *stats_;
    std::vector<double> g = f.gaps;
    std::sort(g.begin(), g.end());
    const auto pct = [&g](double p) { return g.empty() ? 0.0 : g[std::min(g.size() - 1, size_t(p * double(g.size())))]; };
    const double secs = std::max(1e-3, (now - f.since) / 1000.0);
    const auto ms = [](double v) { return juce::String(v, 2); };
    juce::String line;
    line << juce::Time::getCurrentTime().toString(false, true, true, true) << "  " << getWidth() << "x" << getHeight()
         << " scale " << juce::String(image_.isValid() ? double(image_.getWidth()) / std::max(1, getWidth()) : 0.0, 2)
         << "  rate " << frameHz_ << (vblank_ ? " vblank" : " timer") << "  fps " << juce::String(f.frames / secs, 1)
         << "  gap ms median " << ms(pct(0.5)) << " p95 " << ms(pct(0.95)) << " max " << ms(f.maxGap) << "  late "
         << f.late << "  tick ms avg " << ms(f.frames ? f.tickSum / f.frames : 0) << " max " << ms(f.tickMax)
         << "  draw ms avg " << ms(f.frames ? f.drawSum / f.frames : 0) << " max " << ms(f.drawMax) << "  paint ms avg "
         << ms(f.paints ? f.paintSum / f.paints : 0) << " max " << ms(f.paintMax) << " count " << f.paints
         << "  Mpixel/s " << ms(f.pixels / secs / 1e6) << "\n";
    f.file.appendText(line, false, false, "\n");
    const juce::File file = f.file;
    f = FrameStats();
    f.file = file;
}

void StymEditor::timerCallback() {
    // The display's refresh drives the frames while the demo plays; the timer only if it stops coming (the
    // window hidden, a host without it).
    if (vblank_ && juce::Time::getMillisecondCounterHiRes() - lastFrame_ < 100.0) return;
    frame();
}

void StymEditor::frame() { frame(juce::Time::getMillisecondCounterHiRes()); }

// One frame of the timer: MainWindow::tick (it reads parameters, state, engine status, host notes and learn messages,
// and runs the windows' animations), then flush; also media keys, the delayed preference write and the timer rate the
// window wants.
void StymEditor::frame(double now) {
    if (background_) {  // the controllers only, nothing drawn
        lastFrame_ = now;
        window_->tick(now);
        if ((unsavedPrefs_.size() > 0 || !removedPrefs_.isEmpty()) && now >= prefsDueAt_) savePreferences();
        return;
    }
    lastFrame_ = now;
    const double start = stats_ ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    window_->tick(now);
    const double ticked = stats_ ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    flush();
    if (stats_) statsFrame(start, ticked, juce::Time::getMillisecondCounterHiRes());
    // The media keys without the focus while the Player view shows, in the standalone application.
    if (const bool want = standalone() && static_cast<const pluginui::SettingsOwner&>(*window_).player(); want != (mediaKeys_ != nullptr || mediaTried_)) {
        mediaTried_ = want;
        if (want) {
            juce::Component::SafePointer<StymEditor> self(this);
            mediaKeys_ = GlobalMediaKeys::start([self](int code) {
                if (!self) return;
                gemui::KeyEvent ev;
                ev.key = gemui::Key::Media;
                ev.code = code;
                self->window_->desktop().keyDown(ev);
                self->flush();
            });
        } else {
            mediaKeys_.reset();
        }
    }
    if ((unsavedPrefs_.size() > 0 || !removedPrefs_.isEmpty()) && now >= prefsDueAt_) savePreferences();
    // 50 frames a second while the demo of the Information box plays, one of its VBLs each.
    if (const int hz = window_->frameRate(); hz != frameHz_) {
        frameHz_ = hz;
        startTimerHz(hz);
        // The demo's frames at the display's refresh (Indus, 20/11/2026 01:33): « Le scrolling du texte donne
        // comme un effet d'à-coups ». At 50 frames a second on a 60 Hz screen, one picture in five stayed up twice;
        // synchronised with the screen, the scroller moves at each refresh, as on an ST its VBL.
        // The Tracker's and the Piano Roll's smooth scrolling the same way. A screen faster than the rate
        // asked (120, 144 Hz) gives a frame every other refresh or so, never two closer than the rate less 3 ms.
        if (hz > 30)
            vblank_ = std::make_unique<juce::VBlankAttachment>(this, [this] {
                const double at = juce::Time::getMillisecondCounterHiRes();
                if (at - lastFrame_ >= 1000.0 / std::max(1, frameHz_) - 3.0) frame(at);
            });
        else
            vblank_.reset();
    }
}

// Component coordinates → desktop pixels (inverse of toScreen), clamped to the desktop.
gemui::Point StymEditor::logical(const juce::MouseEvent& e) const noexcept {
    const auto p = e.position.transformedBy(toScreen().inverted());
    return {std::clamp(int(std::floor(p.x)), 0, deskW_ - 1), std::clamp(int(std::floor(p.y)), 0, deskH_ - 1)};
}

// JUCE mouse callbacks (message thread): converted to desktop pixels and gemui buttons and modifiers, given to the
// desktop, then flush() draws what changed.
void StymEditor::mouseMove(const juce::MouseEvent& e) {
    window_->desktop().mouseMove(logical(e), mods(e.mods));
    flush();
    frameIfDue();
}

// The mouse's messages come before the timer's (Windows gives WM_TIMER the lowest priority): while the mouse moves,
// the frames of the timer come late and the Tracker's smooth scrolling jerks (Indus, 18/11/2026 05:21). A
// frame is then drawn from the mouse's message once its time has come.
void StymEditor::frameIfDue() {
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (!vblank_ && now - lastFrame_ >= 1000.0 / std::max(1, frameHz_)) frame(now);
}

void StymEditor::mouseDown(const juce::MouseEvent& e) {
    if (!hasKeyboardFocus(true)) grabKeyboardFocus();
    const gemui::MouseButton b = e.mods.isPopupMenu()          ? gemui::MouseButton::Right
                                 : e.mods.isMiddleButtonDown() ? gemui::MouseButton::Middle
                                                               : gemui::MouseButton::Left;
    window_->desktop().mouseDown(logical(e), b, mods(e.mods));
    flush();
}

// JUCE drag and drop: accepts the drag when at least one file is something this application opens (audio or raw sample,
// MIDI file, tune, playlist or folder).
bool StymEditor::isInterestedInFileDrag(const juce::StringArray& files) {
    if (draggingOut_) return false;  // the playlist's own lines dragged out
#if !STYM_PLAYER_APP
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
#endif
    for (const juce::String& f : files) {
        const juce::File file(f);
#if !STYM_PLAYER_APP
        // An audio file for a sample slot; a MIDI file for the sequencer, which STYM2149 Synth has not.
        if (file.hasFileExtension("raw;spl;sam") || formats.findFormatForFileExtension(file.getFileExtension()) != nullptr)
            return true;
        if (!STYM_SYNTH_APP && pluginui::MainWindow::isMidiFile(f.toStdString())) return true;
#endif
#if !STYM_SYNTH_APP
        // A tune, a folder of tunes or a playlist file for the Player view's playlist.
        if (pluginui::PlayerView::playable(f.toStdString()) || pluginui::PlayerView::isPlaylist(f.toStdString()) ||
            file.isDirectory())
            return true;
#endif
    }
    return false;
}

void StymEditor::filesDropped(const juce::StringArray& files, int x, int y) {
    std::vector<std::string> paths;
    for (const juce::String& f : files) paths.push_back(f.toStdString());
    // The point of the drop in logical pixels, as for the mouse: the drawing of a sample under it takes the file.
    const auto p = juce::Point<float>(float(x), float(y)).transformedBy(toScreen().inverted());
    const gemui::Point at{std::clamp(int(std::floor(p.x)), 0, deskW_ - 1), std::clamp(int(std::floor(p.y)), 0, deskH_ - 1)};
#if STYM_PLAYER_APP
    window_->dropFiles(paths, at);
#else
    window_->dropFiles(paths, at, mods(juce::ModifierKeys::getCurrentModifiers()));  // Shift: notes replaced
#endif
    flush();
}

void StymEditor::openFiles(const std::vector<std::string>& paths) {
    window_->openArguments(paths);
    flush();
}

// A window dragged (Indus, 18/11/2026 08:40, by fits and starts with animated windows open): a mouse sends
// its moves at up to 1000 a second and each one drew the areas it changed, so the messages piled up behind the
// drawing. The desktop follows every move, but it is drawn at most every kDragDrawMs, and shown at once
// (performAnyPendingRepaintsNow: a repaint waits behind the mouse's messages on Windows, as the timer does).
void StymEditor::mouseDrag(const juce::MouseEvent& e) {
    window_->desktop().mouseDrag(logical(e), mods(e.mods));
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now - lastDragDraw_ >= kDragDrawMs || now < lastDragDraw_) {
        lastDragDraw_ = now;
        flush();
        if (juce::ComponentPeer* peer = getPeer()) peer->performAnyPendingRepaintsNow();
    }
    frameIfDue();
}

void StymEditor::mouseUp(const juce::MouseEvent& e) {
    window_->desktop().mouseUp(logical(e), mods(e.mods));
    flush();
}

void StymEditor::mouseDoubleClick(const juce::MouseEvent& e) {
    window_->desktop().mouseDoubleClick(logical(e), mods(e.mods));
    flush();
}

void StymEditor::mouseExit(const juce::MouseEvent&) {
    window_->desktop().mouseExit();
    flush();
}

void StymEditor::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    // Scroll step of juce::Viewport (14 × 16 px per wheel unit); deltaY > 0: wheel up.
    constexpr double kPixelsPerUnit = 14.0 * 16.0;
    window_->desktop().mouseWheel(logical(e), -wheel.deltaX * kPixelsPerUnit, -wheel.deltaY * kPixelsPerUnit,
                                  mods(e.mods));
    flush();
}

// JUCE key press → gemui::KeyEvent: named keys, media and function keys, otherwise a character with a
// layout-independent code (the key without Shift, keypad keys told apart). JUCE reports neither repeats nor releases
// per key, so keysDown_ tracks them (see releaseKeys).
bool StymEditor::keyPressed(const juce::KeyPress& key) {
    gemui::KeyEvent ev;
    ev.mods = mods(key.getModifiers());
    const int kc = key.getKeyCode();
    if (kc == juce::KeyPress::returnKey) ev.key = gemui::Key::Enter;
    else if (kc == juce::KeyPress::escapeKey) ev.key = gemui::Key::Escape;
    else if (kc == juce::KeyPress::backspaceKey) ev.key = gemui::Key::Backspace;
    else if (kc == juce::KeyPress::deleteKey || kc == juce::KeyPress::numberPadDelete) ev.key = gemui::Key::Delete;
    else if (kc == juce::KeyPress::tabKey) ev.key = gemui::Key::Tab;
    else if (kc == juce::KeyPress::leftKey) ev.key = gemui::Key::Left;
    else if (kc == juce::KeyPress::rightKey) ev.key = gemui::Key::Right;
    else if (kc == juce::KeyPress::upKey) ev.key = gemui::Key::Up;
    else if (kc == juce::KeyPress::downKey) ev.key = gemui::Key::Down;
    else if (kc == juce::KeyPress::homeKey) ev.key = gemui::Key::Home;
    else if (kc == juce::KeyPress::endKey) ev.key = gemui::Key::End;
    else if (kc == juce::KeyPress::pageUpKey) ev.key = gemui::Key::PageUp;
    else if (kc == juce::KeyPress::pageDownKey) ev.key = gemui::Key::PageDown;
    else if (kc == juce::KeyPress::insertKey) ev.key = gemui::Key::Insert;
    else if (kc == juce::KeyPress::playKey || kc == juce::KeyPress::stopKey || kc == juce::KeyPress::fastForwardKey ||
             kc == juce::KeyPress::rewindKey) {  // the media keys
        ev.key = gemui::Key::Media;
        ev.code = kc == juce::KeyPress::playKey   ? gemui::KeyEvent::kMediaPlay
                  : kc == juce::KeyPress::stopKey ? gemui::KeyEvent::kMediaStop
                  : kc == juce::KeyPress::fastForwardKey ? gemui::KeyEvent::kMediaNext
                                                         : gemui::KeyEvent::kMediaPrevious;
    }
    else if (kc >= juce::KeyPress::F1Key && kc <= juce::KeyPress::F12Key) {  // F1-F12: the trackers' shortcuts
        ev.key = gemui::Key::Function;
        ev.code = kc - juce::KeyPress::F1Key + 1;
    }
    else {
        ev.key = gemui::Key::Character;
        ev.ch = char32_t(key.getTextCharacter());
        // With Ctrl, some systems give no character: the key replaces it.
        if (ev.ch < 0x20 && kc > 0x20 && kc < 0x7F) ev.ch = char32_t(kc);
        // Key: numeric keypad digit, otherwise the character without Shift (letters in upper case, Latin-1 included).
        if (kc >= juce::KeyPress::numberPad0 && kc <= juce::KeyPress::numberPad9)
            ev.code = gemui::KeyEvent::kNumpad0 + (kc - juce::KeyPress::numberPad0);
        else if (kc == juce::KeyPress::numberPadDivide) ev.code = gemui::KeyEvent::kNumpadDivide;
        else if (kc == juce::KeyPress::numberPadMultiply) ev.code = gemui::KeyEvent::kNumpadMultiply;
        else if (kc == juce::KeyPress::numberPadSubtract) ev.code = gemui::KeyEvent::kNumpadSubtract;
        else if (kc == juce::KeyPress::numberPadAdd) ev.code = gemui::KeyEvent::kNumpadAdd;
        // Windows gives the keypad's / * - + as the characters, with no keypad key code (JUCE only marks the
        // keypad's digits): the key held tells them from the main keyboard's (Indus, 15/11/2026 15:44).
        else if (kc == '/' && juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::numberPadDivide))
            ev.code = gemui::KeyEvent::kNumpadDivide;
        else if (kc == '*' && juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::numberPadMultiply))
            ev.code = gemui::KeyEvent::kNumpadMultiply;
        else if (kc == '-' && juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::numberPadSubtract))
            ev.code = gemui::KeyEvent::kNumpadSubtract;
        else if (kc == '+' && juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::numberPadAdd))
            ev.code = gemui::KeyEvent::kNumpadAdd;
        // The keypad's decimal point (its Del with Num Lock on), given as a character too on Windows.
        else if (kc == juce::KeyPress::numberPadDecimalPoint ||
                 ((kc == '.' || kc == ',') && juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::numberPadDecimalPoint)))
            ev.code = gemui::KeyEvent::kNumpadDecimal;
        else if (kc >= 'a' && kc <= 'z') ev.code = kc - 'a' + 'A';
        else if (kc >= 0xE0 && kc <= 0xFE && kc != 0xF7) ev.code = kc - 0x20;  // à-þ → À-Þ
        else if (kc > 0x20 && kc != 0x7F && kc < 0x100) ev.code = kc;
    }
    // Auto-repeat: the key is still held since it was pressed.
    ev.repeat = !keysDown_.try_emplace(kc, ev).second;
    const bool used = window_->desktop().keyDown(ev);
    flush();
    return used;
}

bool StymEditor::keyStateChanged(bool isKeyDown) {
    if (!isKeyDown) releaseKeys(false);
    return false;
}

// Sends keyUp for the keys of keysDown_ that are no longer down (every one when `all`, for a focus loss).
void StymEditor::releaseKeys(bool all) {
    if (!window_) return;
    for (auto it = keysDown_.begin(); it != keysDown_.end();) {
        if (!all && juce::KeyPress::isKeyCurrentlyDown(it->first)) {
            ++it;
            continue;
        }
        const gemui::KeyEvent ev = it->second;
        it = keysDown_.erase(it);
        window_->desktop().keyUp(ev);
    }
    flush();
}

void StymEditor::modifierKeysChanged(const juce::ModifierKeys& m) {
    if (!window_) return;
    window_->setModifiers(mods(m));  // Alt held: scissors on the grid's notes
    flush();
}

void StymEditor::focusLost(FocusChangeType) {
    // No more releases to wait for: nothing must stay held (keyup missed outside the window).
    if (!window_) return;
    releaseKeys(true);
    window_->setModifiers({});
}

// ------------------------------------------------------------------------------------------------- Host
// pluginui::Host implementation (contract in pluginui/Host.h). Message thread. Parameter access goes through the JUCE
// parameters (the host sees each change, inside begin/endGesture); the state, notes and commands go to the processor.

float StymEditor::param(int index) const {
    const auto& p = processor_.parameter(index);
    // The plain value is a function of the normalised one alone (as in processBlock): converted again only
    // when its bits moved (O19).
    const float norm = p.getValue();
    const auto bits = std::bit_cast<uint32_t>(norm);
    if (bits != paramNorm_[size_t(index)]) {
        paramNorm_[size_t(index)] = bits;
        paramPlain_[size_t(index)] = clampToSpec(paramSpec(index), p.convertFrom0to1(norm));
    }
    return paramPlain_[size_t(index)];
}

void StymEditor::beginGesture(int index) { processor_.parameter(index).beginChangeGesture(); }

// Plain value in table units, clamped, then normalised for JUCE; the host is notified.
void StymEditor::setParam(int index, float plain) {
    auto& p = processor_.parameter(index);
    p.setValueNotifyingHost(p.convertTo0to1(clampToSpec(paramSpec(index), plain)));
}

void StymEditor::endGesture(int index) { processor_.parameter(index).endChangeGesture(); }

uint64_t StymEditor::extrasVersion() const { return processor_.extrasVersion(); }
uint64_t StymEditor::stateLoads() const { return processor_.stateLoads(); }

NonParamState StymEditor::extras() const { return processor_.extras(); }

void StymEditor::editExtras(const std::function<void(NonParamState&)>& edit) { processor_.editExtras(edit); }
bool StymEditor::followPattern(int idx) { return processor_.followPattern(idx); }

void StymEditor::programLoaded(int program) { processor_.programLoaded(program); }

void StymEditor::screenMidi(uint8_t status, uint8_t data1, uint8_t data2) {
    processor_.pushScreenMidi(status, data1, data2);
}

void StymEditor::controllerMidi(uint8_t status, uint8_t data1, uint8_t data2) {
    processor_.pushSeqCommand(UiCommand::ControllerMidi, status, data1, data2);
}

bool StymEditor::hostNote(std::array<uint8_t, 3>& message) { return processor_.popHostNote(message); }

// The host's MIDI, then what the grid, the other controllers and the Mackie surfaces received on their own ports,
// taken from the standalone's inputs.
bool StymEditor::monitorMidi(plugin::MonitorMessage& message, std::vector<uint8_t>& sysEx) {
    sysEx.clear();
    if (processor_.popMonitorMidi(message, sysEx)) return true;
    if (grid_.monitored(message, sysEx) || surface_.monitored(message, sysEx) || surfaceXt_.monitored(message, sysEx))
        return true;
    for (auto& [id, g] : extraGrids_)
        if (g && g->monitored(message, sysEx)) return true;
    return false;
}

void StymEditor::setMidiCapture(const MidiKeys& keys, bool armed) { processor_.setMidiCapture(keys, armed); }

bool StymEditor::learnMidi(std::array<uint8_t, 3>& message) { return processor_.popLearnMidi(message); }

// MIDI thread: the channel messages of an input, with its port; 1024 waiting at most.
void StymEditor::handleIncomingMidiMessage(juce::MidiInput* source, const juce::MidiMessage& message) {
    const juce::uint8* d = message.getRawData();
    if (source == nullptr || message.getRawDataSize() < 1 || d[0] < 0x80 || d[0] >= 0xF0) return;
    std::array<uint8_t, 3> m{d[0], message.getRawDataSize() > 1 ? d[1] : uint8_t(0),
                             message.getRawDataSize() > 2 ? d[2] : uint8_t(0)};
    const juce::ScopedLock lock(portMidiLock_);
    if (portMidi_.size() < 1024) portMidi_.emplace_back(source->getName(), m);
}

bool StymEditor::portMidi(std::string& port, std::array<uint8_t, 3>& message) {
    const juce::ScopedLock lock(portMidiLock_);
    if (portMidi_.empty()) return false;
    port = portMidi_.front().first.toStdString();
    message = portMidi_.front().second;
    portMidi_.pop_front();
    return true;
}

bool StymEditor::portsTagged() const {
#if JucePlugin_Build_Standalone
    return standalone() && standaloneHolder() != nullptr;
#else
    return false;
#endif
}

// Interface command → UiCommand on the on-screen playing queue, its arguments as bytes (0-255).
void StymEditor::seqCommand(SeqCommand command, int a, int b, int c) {
    // Indexed in the order of Host::SeqCommand.
    static constexpr std::array<UiCommand, 10> kCommands = {UiCommand::SeqPlay,      UiCommand::SeqStop,
                                                            UiCommand::SeqSelect,    UiCommand::SeqPreview,
                                                            UiCommand::SeqSongJump,  UiCommand::DrumPreview,
                                                            UiCommand::DmaPreview,   UiCommand::DigiPreview,
                                                            UiCommand::SeqLoopSteps, UiCommand::Session};
    auto byte = [](int v) { return uint8_t(std::clamp(v, 0, 255)); };
    if (command == SeqCommand::SongJump || command == SeqCommand::Play) {  // entry or step on two bytes
        const int entry = std::clamp(a, 0, 65535);
        // Play from a Song entry (b 1) or from where the Song stopped (b 2); c: bars of count-in.
        uint8_t flags = command == SeqCommand::Play && (b == 1 || b == 2) ? uint8_t(b) : 0;
        if (command == SeqCommand::Play) flags = uint8_t(flags | std::clamp(c, 0, 2) << 2);
        processor_.pushSeqCommand(kCommands[size_t(command)], uint8_t(entry & 0xff), uint8_t(entry >> 8), flags);
        return;
    }
    if (command == SeqCommand::Session) {  // track (255 all, 254 off), pattern + 1 on two bytes
        // c 1: launched with Alt, bit 7 of the third byte.
        const int p = std::clamp(b, -1, 0x7ffe) + 1;
        processor_.pushSeqCommand(UiCommand::Session, a == -2 ? 254 : a < 0 ? 255 : byte(a), uint8_t(p & 0xff),
                                  uint8_t(p >> 8 | (c ? 0x80 : 0)));
        return;
    }
    if (command == SeqCommand::InsPreview) {  // the instrument first, then the note it plays
        // c: the instrument on its low 16 bits, the velocity above them (0: 127; the Tracker's Audition).
        const int ins = c & 0xffff, velocity = (c >> 16) & 0x7f;
        processor_.pushSeqCommandPair({uint8_t(UiCommand::PreviewIns), uint8_t(ins & 0xff), uint8_t(ins >> 8), 0},
                                      {uint8_t(UiCommand::SeqPreview), byte(a), byte(b),
                                       uint8_t(velocity ? velocity : 127)});
        return;
    }
    if (command == SeqCommand::Locate) {  // the step first, then the entry
        // The step counted over the entry's repeats (up to 65535 × 256) on 24 bits, no longer cut to 16.
        const int entry = std::clamp(a, 0, 65535), step = std::clamp(b, 0, 0xffffff);
        processor_.pushSeqCommandPair({uint8_t(UiCommand::LocateStep), uint8_t(step & 0xff), uint8_t(step >> 8 & 0xff),
                                       uint8_t(step >> 16)},
                                      {uint8_t(UiCommand::SeqLocate), uint8_t(entry & 0xff), uint8_t(entry >> 8),
                                       uint8_t(std::clamp(c, 0, 255))});  // c: the pass
        return;
    }
    if (command == SeqCommand::Pause) {
        processor_.pushSeqCommand(UiCommand::SeqPause, a != 0 ? 1 : 0, 0, 0);
        return;
    }
    if (command == SeqCommand::SamplePreview) {  // the frames first, then the slot and its flags
        const auto u24 = [](int v, int shift) { return uint8_t(std::clamp(v, 0, 0xffffff) >> shift & 0xff); };
        processor_.pushSeqCommands({{uint8_t(UiCommand::PreviewFrom), u24(b, 0), u24(b, 8), u24(b, 16)},
                                    {uint8_t(UiCommand::PreviewTo), u24(c, 0), u24(c, 8), u24(c, 16)},
                                    {uint8_t(UiCommand::SamplePreview), byte(a & 0xff), byte(a >> 8 & 0xff), 0}});
        return;
    }
    if (command == SeqCommand::ListenTable) {
        processor_.pushSeqCommand(UiCommand::ListenTable, byte(a), byte(b), 0);
        return;
    }
    if (command == SeqCommand::Pad) {  // a grid's drum pad
        processor_.pushSeqCommand(UiCommand::DrumPad, byte(a), byte(b), 0);
        return;
    }
    if (command == SeqCommand::LoopSteps && a < 0) {  // no loop: first after last
        processor_.pushSeqCommand(kCommands[size_t(command)], 1, 0, 0);
        return;
    }
    processor_.pushSeqCommand(kCommands[size_t(command)], byte(a), byte(b), byte(c));
}

// The grid controller of the Session view: its own port, outside the device manager.
std::vector<std::string> StymEditor::gridPorts() {
    std::vector<std::string> v = enabledPorts(grid_);
    for (const auto& [id, p] : extraGrids_)  // those the other controllers hold (their inputs turned off)
        if (p->isOpen() && std::find(v.begin(), v.end(), p->name()) == v.end()) v.push_back(p->name());
    return v;
}

GridPort& StymEditor::selGrid() {
    if (gridSel_ == 0) return grid_;
    std::unique_ptr<GridPort>& p = extraGrids_[gridSel_];
    if (!p) {
        p = std::make_unique<GridPort>();
        p->setDirectSink([this](int kind, int target, int velocity, double ms) {
            processor_.pushGridPad(kind, target, velocity, ms);
        });
    }
    return *p;
}

// The ports a grid controller or a control surface may take (Indus, 20/11/2026 03:30): in the standalone
// application, those whose input is turned on in Audio/MIDI settings, and the one `port` holds (its input is turned off
// while it is open, GridPort::open); in a host, all of them.
std::vector<std::string> StymEditor::enabledPorts(const GridPort& port) const {
    std::vector<std::string> all = GridPort::ports();
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) {
        const auto inputs = juce::MidiInput::getAvailableDevices();
        std::vector<std::string> on;
        for (const std::string& p : all) {
            bool enabled = p == port.name();
            for (const auto& d : inputs)
                if (!enabled && d.name.toStdString() == p)
                    enabled = holder->deviceManager.isMidiInputDeviceEnabled(d.identifier) ||
                              takenInput(d.identifier);
            if (enabled) on.push_back(p);
        }
        return on;
    }
#endif
    return all;
}

std::vector<GridPort*> StymEditor::heldPorts() {
    std::vector<GridPort*> v{&grid_, &surface_, &surfaceXt_};
    for (auto& [id, g] : extraGrids_)
        if (g) v.push_back(g.get());
    for (auto& g : scouts_) v.push_back(g.get());
    return v;
}

bool StymEditor::takenInput(const juce::String& id) const {
    if (id.isEmpty()) return false;
    for (GridPort* g : const_cast<StymEditor*>(this)->heldPorts())
        if (g->takenInput() == id) return true;
    return false;
}

// The names of the inputs held now, one a line; kept while the controllers hold them, so that a quit with a
// controller open finds them on at the next start.
void StymEditor::rememberTaken() {
#if JucePlugin_Build_Standalone
    if (!standalone() || background_) return;
    std::string names;
    for (GridPort* g : heldPorts())
        if (g->takenInput().isNotEmpty() && names.find(g->name() + '\n') == std::string::npos) names += g->name() + '\n';
    setPreference("midiTaken", names);
#endif
}

void StymEditor::restoreTaken() {
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    if (!holder || background_) return;
    const std::string names = preference("midiTaken", "");
    if (names.empty()) return;
    for (const auto& d : juce::MidiInput::getAvailableDevices())
        if (names.find(d.name.toStdString() + '\n') != std::string::npos && !takenInput(d.identifier) &&
            !holder->deviceManager.isMidiInputDeviceEnabled(d.identifier))
            holder->deviceManager.setMidiInputDeviceEnabled(d.identifier, true);
#endif
}

bool StymEditor::openGridPort(const std::string& port) {
    if (port.empty()) {
        selGrid().close();
        if (gridSel_ != 0) extraGrids_.erase(gridSel_);  // made again on its next use
        rememberTaken();
        ++devicesVersion_;
        return true;
    }
    juce::AudioDeviceManager* manager = nullptr;
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) manager = &holder->deviceManager;
#endif
    const bool ok = selGrid().open(port, manager);
    rememberTaken();
    ++devicesVersion_;
    return ok;
}

bool StymEditor::gridMessage(std::vector<uint8_t>& message) { return selGrid().read(message); }

void StymEditor::sendGrid(const std::vector<uint8_t>& message) { selGrid().send(message); }

void StymEditor::copyText(const std::string& text) {
    juce::SystemClipboard::copyTextToClipboard(juce::String::fromUTF8(text.c_str()));
}

// The Mixer's Mackie Control surface: a port of its own, as the grid's.
std::vector<std::string> StymEditor::surfacePorts() { return enabledPorts(selSurface()); }

bool StymEditor::openSurfacePort(const std::string& port) {
    if (port.empty()) {
        selSurface().close();
        rememberTaken();
        return true;
    }
    juce::AudioDeviceManager* manager = nullptr;
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) manager = &holder->deviceManager;
#endif
    const bool ok = selSurface().open(port, manager);
    rememberTaken();
    ++devicesVersion_;
    return ok;
}

bool StymEditor::surfaceMessage(std::vector<uint8_t>& message) { return selSurface().read(message); }

void StymEditor::sendSurface(const std::vector<uint8_t>& message) { selSurface().send(message); }

// The port scout: each port named opened as a grid's is, those that do not open left out (a port held by
// another program, the grid's or the surface's own).
void StymEditor::openScout(const std::vector<std::string>& ports) {
    closeScout();
    juce::AudioDeviceManager* manager = nullptr;
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) manager = &holder->deviceManager;
#endif
    for (const std::string& p : ports) {
        if (p == grid_.name() || p == surface_.name() || p == surfaceXt_.name()) continue;
        if (std::any_of(extraGrids_.begin(), extraGrids_.end(), [&](const auto& e) { return e.second->name() == p; }))
            continue;  // another controller's
        auto port = std::make_unique<GridPort>(100);
        if (port->open(p, manager)) scouts_.push_back(std::move(port));
    }
    rememberTaken();
}

bool StymEditor::scoutMessage(std::string& port, std::vector<uint8_t>& message) {
    for (const auto& s : scouts_)
        if (s->read(message)) {
            port = s->name();
            return true;
        }
    return false;
}

void StymEditor::sendScout(const std::string& port, const std::vector<uint8_t>& message) {
    for (const auto& s : scouts_)
        if (s->name() == port) s->send(message);
}

void StymEditor::closeScout() {
    // Closed in the reverse order, so that each standalone input turned off is turned on again as it was.
    while (!scouts_.empty()) scouts_.pop_back();
    rememberTaken();
}

// MIDI learn feedback: a MIDI output of its own, by name, outside the device manager.
std::vector<std::string> StymEditor::feedbackPorts() {
    std::vector<std::string> out;
    for (const auto& d : juce::MidiOutput::getAvailableDevices()) out.push_back(d.name.toStdString());
    return out;
}

bool StymEditor::openFeedbackPort(const std::string& port) {
    feedbackOut_.reset();
    if (port.empty()) return true;
    for (const auto& d : juce::MidiOutput::getAvailableDevices())
        if (d.name.toStdString() == port) {
            feedbackOut_ = juce::MidiOutput::openDevice(d.identifier);
            break;
        }
    return feedbackOut_ != nullptr;
}

void StymEditor::sendFeedback(const std::vector<uint8_t>& message) {
    if (!feedbackOut_ || message.empty() || message.size() > 3) return;
    feedbackOut_->sendMessageNow(juce::MidiMessage(message.data(), int(message.size())));
}

// The latest engine status published by the audio thread, or nullptr when nothing new arrived since the last call.
// Its oscilloscope from the live ring at the pace of the clock: a status at each frame where it moved.
const EngineStatus* StymEditor::engineStatus() {
    const bool fresh = processor_.updateEngineStatus();
    if (fresh) {
        if (!live_) live_ = std::make_unique<EngineStatus>();
        *live_ = processor_.engineStatus();
    }
    if (!live_) return nullptr;
    const bool moved = liveScope_.update(processor_.statusTap(), lastFrame_, *live_, fresh);
    return fresh || moved ? live_.get() : nullptr;
}

void StymEditor::resetLoudness() { processor_.resetLoudness(); }

pluginui::EditorSession& StymEditor::session() { return processor_.editorSession(); }

bool StymEditor::standalone() const {
    return processor_.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
}

void StymEditor::showAlert(const std::vector<std::string>& lines) {
    gemui::Alert::Spec spec;
    for (const std::string& line : lines) spec.lines.push_back({line});
    spec.icon = gemui::AlertIcon::Note;  // the ASIO notice
    gemui::Alert::open(window_->desktop(), std::move(spec));
    flush();
}

int StymEditor::copyNumber() const { return standalone() ? standaloneCopyNumber() : 1; }

// The MIDI line of the main window: "host" in a plugin, otherwise the standalone's enabled inputs.
std::string StymEditor::midiStatus() const {
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) {
        // The prototype's hookMidiInputs: no input, the name of the only input, or their number.
        int n = 0;
        juce::String name;
        for (const auto& d : juce::MidiInput::getAvailableDevices())
            if (holder->deviceManager.isMidiInputDeviceEnabled(d.identifier)) {
                ++n;
                name = d.name;
            }
        if (n == 0) return "no inputs";
        if (n == 1) return name.toStdString();
        return std::to_string(n) + " input(s)";
    }
#endif
    return "host";  // in a host, MIDI comes through the track
}

void StymEditor::scanMidiInputs(juce::StringArray& available, juce::StringArray& enabled) const {
    available.clear();
    enabled.clear();
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr)
        for (const auto& d : juce::MidiInput::getAvailableDevices()) {
            available.add(d.identifier);
            if (holder->deviceManager.isMidiInputDeviceEnabled(d.identifier)) enabled.add(d.identifier);
        }
#endif
}

void StymEditor::changeListenerCallback(juce::ChangeBroadcaster*) {
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    if (!holder) return;
    ++devicesVersion_;  // the Audio/MIDI settings window reads the devices again
    juce::StringArray available, enabled;
    scanMidiInputs(available, enabled);
    // Closed, then opened on the device that came back; each change calls here again, and finds nothing more to do.
    for (const juce::String& id : midiInputsSeen(available, enabled)) {
        holder->deviceManager.setMidiInputDeviceEnabled(id, false);
        holder->deviceManager.setMidiInputDeviceEnabled(id, true);
    }
#endif
}

juce::StringArray StymEditor::midiInputsSeen(const juce::StringArray& available, const juce::StringArray& enabled) {
    juce::StringArray present, back;
    for (const juce::String& id : available)
        if (enabled.contains(id)) present.add(id);
    // Inputs are merged: which keys came from the one gone (unplugged or switched off) is not known, so every key held
    // is released.
    for (const juce::String& id : midiInputs_)
        if (!present.contains(id)) {
            processor_.releaseMidiKeys();
            break;
        }
    // Unplugged: JUCE keeps the input it had opened, closed by the system, and counts it as enabled; when the device
    // comes back under the same identifier, it does not open it again.
    for (const juce::String& id : midiInputs_)
        if (!available.contains(id)) midiGone_.addIfNotAlreadyThere(id);
    for (int i = midiGone_.size(); --i >= 0;)
        if (available.contains(midiGone_[i])) {
            if (enabled.contains(midiGone_[i])) back.add(midiGone_[i]);  // switched off meanwhile: stays off
            midiGone_.remove(i);
        }
    midiInputs_ = present;
    return back;
}

// Version and build: "0.9.0 build 412 (fe71c0d)" from the CI, "0.9.0 build dev" from a local build.
std::string StymEditor::version() const {
    std::string v = std::string(JucePlugin_VersionString) + " build " + kBuildNumber;
    if (*kBuildCommit) v += std::string(" (") + kBuildCommit + ")";
    return v;
}

void StymEditor::quit() {
    if (!standalone()) return;
    // The state is no longer kept at Quit, unlike JUCE's window and the prototype: the work not saved is lost,
    // as the Quit box says, and the next start reopens the configuration last saved or loaded (Indus, 01/11/2026
    // 18:25).
    juce::JUCEApplicationBase::quit();
}

bool StymEditor::askQuit() {
    if (!standalone()) return false;
    window_->requestQuit();
    return true;
}

bool StymEditor::hasAudioSettings() const {
#if JucePlugin_Build_Standalone
    return standalone() && standaloneHolder() != nullptr;
#else
    return false;
#endif
}

// The devices of the standalone application, for the GEM window Audio/MIDI settings (Indus, 07/11/2026 11:13),
// read and changed as JUCE's AudioDeviceSelectorComponent does it: the output on the first bus's channels, two by two
// (the Player's and the instrument's main bus are stereo), no audio input (the plugin has none), the MIDI inputs for
// the instrument only (the Player shows none).
namespace {

#if JucePlugin_Build_Standalone
// The most channels the first output bus takes (JUCE's maxNumOutputs of its dialogue).
int maxOutputs(juce::StandalonePluginHolder& holder) {
    if (holder.processor != nullptr)
        if (auto* bus = holder.processor->getBus(false, 0)) return std::max(0, bus->getDefaultLayout().size());
    return 2;
}

// JUCE's name of a pair: "Output 1 + 2" from "Output 1" and "Output 2" (getNameForChannelPair).
juce::String pairName(const juce::String& a, const juce::String& b) {
    juce::String common;
    for (int j = 0; j < a.length(); ++j)
        if (a.substring(0, j).equalsIgnoreCase(b.substring(0, j))) common = a.substring(0, j);
    while (common.isNotEmpty() && !juce::CharacterFunctions::isWhitespace(common.getLastCharacter()))
        common = common.dropLastCharacters(1);
    return a.trim() + " + " + b.substring(common.length()).trim();
}
#endif

}  // namespace

StymEditor::AudioDevices StymEditor::audioDevices() const {
    AudioDevices d;
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    if (!holder) return d;
    juce::AudioDeviceManager& dm = holder->deviceManager;
    const juce::OwnedArray<juce::AudioIODeviceType>& types = dm.getAvailableDeviceTypes();
    for (int i = 0; i < types.size(); ++i) {
        d.types.push_back(types[i]->getTypeName().toStdString());
        if (types[i]->getTypeName() == dm.getCurrentAudioDeviceType()) d.type = i;
    }
    juce::AudioIODeviceType* type = dm.getCurrentDeviceTypeObject();
    if (type == nullptr) return d;
    d.oneDevice = !type->hasSeparateInputsAndOutputs();
    const juce::StringArray outputs = type->getDeviceNames(false);
    for (const juce::String& n : outputs) d.outputs.push_back(n.toStdString());
    const juce::AudioDeviceManager::AudioDeviceSetup setup = dm.getAudioDeviceSetup();
    d.output = outputs.indexOf(setup.outputDeviceName);
    if (juce::AudioIODevice* device = dm.getCurrentAudioDevice()) {
        d.open = true;
        const juce::StringArray names = device->getOutputChannelNames();
        if (maxOutputs(*holder) > 0)
            for (int i = 0; i < names.size(); i += 2) {
                d.pairs.push_back((i + 1 < names.size() ? pairName(names[i], names[i + 1]) : names[i].trim()).toStdString());
                d.pairOn.push_back(setup.outputChannels[i] || setup.outputChannels[i + 1]);
            }
        for (double r : device->getAvailableSampleRates()) d.rates.push_back(juce::roundToInt(r));
        d.rate = juce::roundToInt(device->getCurrentSampleRate());
        for (int b : device->getAvailableBufferSizes()) d.buffers.push_back(b);
        d.buffer = device->getCurrentBufferSizeSamples();
        d.controlPanel = device->hasControlPanel();
    }
#if !STYM_PLAYER_APP
    for (const juce::MidiDeviceInfo& m : juce::MidiInput::getAvailableDevices())
        d.midi.push_back({m.name.toStdString(), m.identifier.toStdString(),
                          dm.isMidiInputDeviceEnabled(m.identifier) || takenInput(m.identifier)});
    d.bluetooth = juce::BluetoothMidiDevicePairingDialogue::isAvailable();
#endif
#endif
    return d;
}

void StymEditor::scanAudioDevices() {
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr)
        if (auto* type = holder->deviceManager.getCurrentDeviceTypeObject()) type->scanForDevices();
    ++devicesVersion_;
#endif
}

std::string StymEditor::setAudioType(int index) {
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    if (!holder) return {};
    if (auto* type = holder->deviceManager.getAvailableDeviceTypes()[index]) {
        type->scanForDevices();
        holder->deviceManager.setCurrentAudioDeviceType(type->getTypeName(), true);
    }
    ++devicesVersion_;
#else
    juce::ignoreUnused(index);
#endif
    return {};
}

std::string StymEditor::setAudioOutput(int output) {
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    if (!holder) return {};
    juce::AudioDeviceManager& dm = holder->deviceManager;
    juce::AudioIODeviceType* type = dm.getCurrentDeviceTypeObject();
    if (type == nullptr) return {};
    auto config = dm.getAudioDeviceSetup();
    const juce::StringArray outputs = type->getDeviceNames(false);
    config.outputDeviceName = output >= 0 && output < outputs.size() ? outputs[output] : juce::String();
    if (!type->hasSeparateInputsAndOutputs()) config.inputDeviceName = config.outputDeviceName;
    config.useDefaultOutputChannels = true;
    ++devicesVersion_;
    return dm.setAudioDeviceSetup(config, true).toStdString();
#else
    juce::ignoreUnused(output);
    return {};
#endif
}

std::string StymEditor::setAudioRate(int hz) {
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    if (!holder || hz <= 0) return {};
    auto config = holder->deviceManager.getAudioDeviceSetup();
    config.sampleRate = hz;
    ++devicesVersion_;
    return holder->deviceManager.setAudioDeviceSetup(config, true).toStdString();
#else
    juce::ignoreUnused(hz);
    return {};
#endif
}

std::string StymEditor::setAudioBuffer(int samples) {
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    if (!holder || samples <= 0) return {};
    auto config = holder->deviceManager.getAudioDeviceSetup();
    config.bufferSize = samples;
    ++devicesVersion_;
    return holder->deviceManager.setAudioDeviceSetup(config, true).toStdString();
#else
    juce::ignoreUnused(samples);
    return {};
#endif
}

// A pair switched as JUCE's list of channels does (flipBit with stereo pairs): off while another stays on; on, the
// first pair on taken off when the bus has no room for one more.
std::string StymEditor::flipAudioPair(int pair) {
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    if (!holder || pair < 0 || pair >= 128) return {};
    auto config = holder->deviceManager.getAudioDeviceSetup();
    juce::BigInteger bits;
    for (int i = 0; i < 256; i += 2) bits.setBit(i / 2, config.outputChannels[i] || config.outputChannels[i + 1]);
    const int maxPairs = maxOutputs(*holder) / 2;
    const int active = bits.countNumberOfSetBits();
    if (bits[pair]) {
        if (active > 0) bits.setBit(pair, false);  // JUCE's minimum: none
    } else {
        if (active >= maxPairs && active > 0) {  // none on (a device without outputs): no bit -1 to clear
            const int first = bits.findNextSetBit(0);
            bits.clearBit(pair > first ? first : bits.getHighestBit());
        }
        bits.setBit(pair, true);
    }
    config.useDefaultOutputChannels = false;
    for (int i = 0; i < 256; ++i) config.outputChannels.setBit(i, bits[i / 2]);
    ++devicesVersion_;
    return holder->deviceManager.setAudioDeviceSetup(config, true).toStdString();
#else
    juce::ignoreUnused(pair);
    return {};
#endif
}

void StymEditor::playTestSound() {
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) holder->deviceManager.playTestSound();
#endif
}

// The device's own panel (ASIO), modal as in JUCE's dialogue; the device opened again after it.
void StymEditor::showAudioControlPanel() {
#if JucePlugin_Build_Standalone
    auto* holder = standalone() ? standaloneHolder() : nullptr;
    juce::AudioIODevice* device = holder ? holder->deviceManager.getCurrentAudioDevice() : nullptr;
    if (device == nullptr) return;
    bool changed = false;
    {
        juce::Component modal;
        modal.setOpaque(true);
        modal.addToDesktop(0);
        modal.enterModalState();
        changed = device->showControlPanel();
    }
    if (changed) {
        holder->deviceManager.closeAudioDevice();
        holder->deviceManager.restartLastAudioDevice();
        if (auto* top = getTopLevelComponent()) top->toFront(true);
    }
    ++devicesVersion_;
#endif
}

void StymEditor::resetAudioDevice() {
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) {
        holder->deviceManager.closeAudioDevice();
        holder->deviceManager.restartLastAudioDevice();
    }
    ++devicesVersion_;
#endif
}

void StymEditor::setMidiInput(const std::string& id, bool on) {
#if JucePlugin_Build_Standalone
    if (auto* holder = standalone() ? standaloneHolder() : nullptr) {
        // An input a controller holds: turned off by the user, it stays off when the controller lets it go;
        // turned on, it is on again then. The controller keeps it meanwhile.
        bool held = false;
        for (GridPort* g : heldPorts())
            if (g->takenInput() == juce::String(id)) {
                held = true;
                if (!on) g->leaveInputOff();
            }
        if (held) rememberTaken();
        else holder->deviceManager.setMidiInputDeviceEnabled(juce::String(id), on);
    }
    ++devicesVersion_;
#else
    juce::ignoreUnused(id, on);
#endif
}

void StymEditor::pairBluetoothMidi() {
#if JucePlugin_Build_Standalone
    using juce::RuntimePermissions;
    if (RuntimePermissions::isGranted(RuntimePermissions::bluetoothMidi)) {
        juce::BluetoothMidiDevicePairingDialogue::open();
        return;
    }
    RuntimePermissions::request(RuntimePermissions::bluetoothMidi, [](bool) {
        if (RuntimePermissions::isGranted(RuntimePermissions::bluetoothMidi))
            juce::BluetoothMidiDevicePairingDialogue::open();
    });
#endif
}

std::string StymEditor::audioFilePatterns() const {
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    return formats.getWildcardForAllFormats().toStdString();
}

void StymEditor::loadDigidrum(int slot, const std::string& path) {
    // The prototype's loading at the slot's rate (7800 Hz by default); 8-bit source kept for the Digidrums editor,
    // name taken from the file, the whole sample played. The whole file (once 3 s at most), after an
    // alert when the samples would then go past the memory of the Atari. The file chosen by Load or dropped on the
    // drawing, after the alert that asks whether to replace the slot's sample.
    if (slot < 0 || slot >= ymengine::kDigidrumSlotsMax || !juce::File::isAbsolutePath(str(path))) return;
    const juce::File file(str(path));
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || reader->sampleRate <= 0 || reader->lengthInSamples <= 0) {
        window_->showMessage("Could not decode this audio file.");
        return;
    }
    DigidrumSlotState settings;  // the slot alone, not a copy of all the state
    processor_.readExtras([&](const NonParamState& s) { settings = s.digiSlots[size_t(slot)]; });
    const double rate = settings.play.rateHz;
    // Too long: more than kSampleLoadMax read or once converted.
    if (reader->lengthInSamples > juce::int64(kSampleLoadMax) ||
        double(reader->lengthInSamples) * rate / reader->sampleRate > double(kSampleLoadMax)) {
        window_->showMessage("This file is too long for a sample.");
        return;
    }
    const int len = int(reader->lengthInSamples);
    // A stereo file: the channel that the Stereo menu of the Digidrums window chooses, or both mixed.
    const int ch = reader->numChannels > 1 ? 2 : 1;
    juce::AudioBuffer<float> buf(ch, len);
    reader->read(&buf, 0, len, 0, true, ch > 1);
    const DigiStereo stereo = digiStereoOf(preference(kDigiStereoPref, "mix"));
    const std::vector<float> mono = digidrumChannel(
        {buf.getReadPointer(0), size_t(len)},
        ch > 1 ? std::span<const float>{buf.getReadPointer(1), size_t(len)} : std::span<const float>{}, stereo);
    const std::span<const float> channel{mono};
    std::vector<int8_t> source = toDigidrumSource(channel, reader->sampleRate, rate);
    std::vector<uint8_t> data = settings.convert == DigiConvert::Linear ? toDigidrum(channel, reader->sampleRate, rate)
                                                                        : digidrumNibbles(source, settings.convert);
    const std::string name = cleanDigidrumName(file.getFileNameWithoutExtension().toStdString());
    // Shared bytes: the alert and the edit copy the change without copying the sample.
    const SharedSamples<int8_t> src = std::move(source);
    const SharedSamples<uint8_t> values = std::move(data);
    window_->applySampleLoad([slot, name, src, values](NonParamState& s) {
        DigidrumSlotState& d = s.digiSlots[size_t(slot)];
        d.name = name;
        d.play.start = 0;
        d.play.end = uint32_t(values.size());
        d.play.loopStart = d.play.loopEnd = 0;  // the loop over the whole part
        d.source = src;
        s.digidrums[size_t(slot)] = values;
    });
}

pluginui::Host::Recorder StymEditor::recorder() const {
    Recorder r;
    r.state = Recorder::State(uint8_t(processor_.driver().recorderState()));
    r.chip = processor_.driver().recorderChip();
    r.frames = processor_.driver().recordedFrames();
    const StymProcessor::TakeInfo t = processor_.takeInfo();
    r.takeFrames = t.frames;
    r.takeHz = t.frameHz;
    r.takeChip = t.chip;
    return r;
}

std::string StymEditor::loadYm(std::string_view bytes, const std::string& fileName) {
    std::string error = processor_.loadYm({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, fileName);
    if (error.empty()) ++ymLoads_;
    return error;
}

bool StymEditor::ymQueue(std::string_view bytes, const std::string& fileName, int subsong) {
    return processor_.queueYm({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, fileName, subsong);
}

void StymEditor::ymUnqueue() { processor_.unqueueYm(); }

std::string StymEditor::playProject(const plugin::ParamValues& values, const plugin::NonParamState& extras, bool song,
                                    const std::string& name, const plugin::PlayerFileTags& tags,
                                    const plugin::ProjectLength* length) {
    processor_.playProject(values, extras, song, name, tags, length);
    ++ymLoads_;
    return {};
}

pluginui::Host::YmPlayer StymEditor::ymPlayer() const {
    YmPlayer y;
    processor_.syncYm();  // the title queued, once it plays, is the tune loaded
    y.loads = ymLoads_ + processor_.driver().ymSwitches();
    y.loop = processor_.driver().ymLooping();  // nothing loaded too: Loop set before Play (Indus, 23/12/2026 16:01)
    {
        plugin::Loudness l;  // Normalize
        y.loudness = processor_.loudnessOf(l);
        y.lufs = l.lufs;
        y.peak = l.peak;
    }
    const Driver& d = processor_.driver();
    if (const std::shared_ptr<const Driver::PlayerProject> p = d.ymProject()) {  // a project played
        const Driver::YmStatus st = d.ymStatus();
        y.loaded = true;
        y.project = true;
        y.playing = d.ymPlaying();
        y.name = p->name;
        y.file = p->name;
        y.tags = p->tags;
        y.title = p->tags.title;  // the title and author its file told, shown as a tune's
        y.author = p->tags.author;
        y.position = st.position;
        y.played = st.frames;  // the passes of Per title
        y.regs = st.regs;
        y.channels = st.channels;
        y.digi = st.digi;  // channels playing a Digidrum, for VOICES
        y.loop = d.ymLooping();
        y.entry = st.entry;
        y.entries = st.entries;
        y.frames = processor_.projectFrames(p.get());  // measured on a thread, 0 meanwhile
        y.clock = plugin::chipClock(p->values).hz();
        y.ended = d.ymEnded();
        y.speed = d.ymSpeedPercent();
        y.speedCenti = d.ymSpeedCenti();
        y.follows = d.ymPitchFollows();
        y.steDma = pluginui::projectPlaysDma(p->values, p->extras);  // plays STE DMA: Computer set to STE
        // The DMA tracks of a module on the STE, not those the YM plays.
        const ymengine::VoiceMode mode = plugin::voiceMode(p->values);
        const int ste = plugin::steMachine(p->values);
        for (int t = 0; t < int(st.tracks.size()); ++t)  // VOICES' DMA row: the loudest DMA track
            if (ymengine::trackRole(mode, ste, t).dma()) y.dmaLevel = std::max(y.dmaLevel, st.tracks[size_t(t)].level);
        if (p->extras.global.ymMix == 0)
            for (const int t : plugin::dmaOnlyTracks(p->values)) {
                const Driver::YmStatus::Track& k = st.tracks[size_t(t)];
                const bool named = k.slot >= 0 && k.slot < int(p->extras.dmaNames.size());
                const ymengine::TrackRole r = ymengine::trackRole(mode, ste, t);
                const int number =
                    r.dma() ? ymengine::kSteDmaTracks * ymengine::steRank(mode, ste, r.chip) + r.dmaRank() + 1 : t + 1;
                y.dma.push_back({number, k.level, k.slot, k.note,
                                 named ? p->extras.dmaNames[size_t(k.slot)] : std::string()});
            }
        // The voice mode: Multi-PSG's PSGs, 16 to 64 channels' tracks.
        y.voiceMode = int(mode);
        const int chips = ymengine::chipsOf(mode);
        if (chips > 1) {
            const int n = std::min(chips, st.chips);
            y.psgs.resize(size_t(std::max(0, n)));
            for (int k = 0; k < n; ++k) {
                YmPlayer::Psg& g = y.psgs[size_t(k)];
                g.regs = st.chipRegs[size_t(k)];
                for (int c = 0; c < 3; ++c) g.channels[size_t(c)] = st.chipChannels[size_t(3 * k + c)];
                g.digi = st.chipDigi[size_t(k)];
                if (ymengine::chipIsSte(mode, ste, k)) g.dmaLevel = 0;
                g.clock = plugin::machineClock(p->values, k).hz();
            }
            // Each DMA track to its chip, in one pass over the tracks.
            for (int t = 0; t < int(st.tracks.size()); ++t) {
                const ymengine::TrackRole r = ymengine::trackRole(mode, ste, t);
                if (!r.dma() || r.chip < 0 || r.chip >= n) continue;
                YmPlayer::Psg& g = y.psgs[size_t(r.chip)];
                g.dmaLevel = std::max(g.dmaLevel, st.tracks[size_t(t)].level);
                g.dmaTracks |= uint64_t(1) << t;
            }
        } else if (chips == 0) {
            y.tracks = ymengine::studioTracks(mode);
            y.now.assign(st.trackNow.begin(), st.trackNow.begin() + std::min<size_t>(size_t(y.tracks), st.trackNow.size()));
            // Stereo: a DMA track, by its generator or by what a command makes it play now, unless Mono.
            for (int t = 0; t < y.tracks; ++t) {
                if (p->values[size_t(plugin::paramIndex(t, plugin::Track::Mono))] >= 0.5) continue;
                const auto g = ymengine::Generator(int(p->values[size_t(plugin::paramIndex(t, plugin::Track::Generator))]));
                const bool dmaNow = t < int(y.now.size()) && y.now[size_t(t)].gen == int8_t(ymengine::Generator::Dma);
                if (g == ymengine::Generator::Dma || dmaNow) y.stereoTracks |= uint64_t(1) << t;
            }
        }
        return y;
    }
    const std::shared_ptr<const YmTune> tune = d.ymTune();
    if (!tune) return y;
    const Driver::YmStatus st = d.ymStatus();
    y.loaded = true;
    y.playing = d.ymPlaying();
    y.sndh = tune->sndh != nullptr;
    y.name = tune->displayName();
    y.title = tune->title();
    y.author = tune->author();
    y.file = tune->fileName;
    y.subsong = d.ymSubsong();
    y.subsongs = tune->subsongs();
    y.position = st.position;
    y.frames = tune->frames(y.subsong);
    y.measure = int(tune->measureState(y.subsong));
    y.loopFrame = tune->measuredLoop(y.subsong);
    if (tune->ym && tune->ym->frameCount > 0 && y.frames > 0)  // a YM dump's loop frame, in frames of a pass
        y.loopFrame = uint32_t(uint64_t(y.frames) * std::min<uint64_t>(tune->ym->loopFrame, tune->ym->frameCount - 1) /
                               tune->ym->frameCount);
    y.played = st.frames;
    y.rate = tune->frameRate(y.subsong);
    y.regs = st.regs;
    y.channels = st.channels;
    y.digi = st.digi;  // channels playing a Digidrum, for VOICES
    y.dmaLevel = st.dma;  // level of the DMA meter under A, B, C
    y.steDma = tune->steDma;  // plays STE DMA: Computer set to STE
    y.loop = d.ymLooping();
    y.clock = tune->clock().hz();
    y.ended = d.ymEnded();
    y.speed = d.ymSpeedPercent();
    y.speedCenti = d.ymSpeedCenti();
    y.follows = d.ymPitchFollows();
    return y;
}

void StymEditor::ymPlay(bool on) { processor_.ymPlay(on); }
void StymEditor::ymApart(bool on) { processor_.ymApart(on); }
void StymEditor::ymBorrow(bool on) { processor_.ymBorrow(on); }
void StymEditor::ymRewind() { processor_.ymRewind(); }
void StymEditor::ymSubsong(int subsong) { processor_.ymSubsong(subsong); }
void StymEditor::ymClose() { processor_.ymClose(); }
void StymEditor::ymLoop(bool on) { processor_.ymLoop(on); }
void StymEditor::ymSkip(int d) { processor_.ymSkip(d); }
void StymEditor::ymCrossfade(double seconds) { processor_.ymCrossfade(seconds); }
void StymEditor::ymFadeOut(double seconds) { processor_.ymFadeOut(seconds); }  // Player's Fade out/in
void StymEditor::ymFadeIn(double seconds) { processor_.ymFadeIn(seconds); }
void StymEditor::ymVolume(float gain) { processor_.ymVolume(gain); }
void StymEditor::ymNormalize(float gain) { processor_.ymNormalize(gain); }
void StymEditor::ymMeasureLoudness() { processor_.measureLoudness(); }
void StymEditor::ymMonitor(int model) { processor_.ymMonitor(model); }
void StymEditor::ymComputer(int computer) { processor_.ymComputer(computer); }
void StymEditor::ymVoiceMute(uint8_t mask) { processor_.ymVoiceMute(mask); }
void StymEditor::ymTrackMutes(uint64_t tracks, uint64_t channels) { processor_.ymTrackMutes(tracks, channels); }
void StymEditor::ymDmaScopeTracks(uint64_t tracks) { processor_.ymDmaScopeTracks(tracks); }
void StymEditor::focusScope(int track) { processor_.focusScope(track); }
void StymEditor::ymStereo(int percent, int layout) { processor_.ymStereo(percent, layout); }
void StymEditor::ymVbl(int preset) { processor_.ymVbl(preset); }
void StymEditor::ymSpeed(int percent, bool follows) { processor_.ymSpeedCenti(percent * 100, follows); }
void StymEditor::ymSpeedCenti(int centi, bool follows) { processor_.ymSpeedCenti(centi, follows); }
void StymEditor::ymSeek(uint32_t frame) { processor_.ymSeek(frame); }

pluginui::Host::YmExportJob StymEditor::ymExportJob() const { return processor_.ymExportJob(); }

void StymEditor::armRecorder(int chip) { processor_.armRecorder(chip); }
void StymEditor::disarmRecorder() { processor_.disarmRecorder(); }
void StymEditor::clearRecording() { processor_.clearTake(); }
RegisterTake StymEditor::recordedTake() const { return processor_.recordedTake(); }

void StymEditor::loadDmaSample(int slot, const std::string& path) {
    // DMA track: audio file resampled at the slot's rate, mono or stereo depending on its format; .raw, .spl
    // or .sam file: signed bytes taken as they are. The whole file (once 32 KB at most), after an alert when
    // the samples would then go past the memory of the Atari; chosen by Load or dropped on the drawing.
    if (slot < 0 || slot >= ymengine::kDmaSlotsMax || !juce::File::isAbsolutePath(str(path))) return;
    const juce::File file(str(path));
    ymengine::DmaSlot settings;  // the slot alone
    processor_.readExtras([&](const NonParamState& s) { settings = s.dma.slots[size_t(slot)]; });
    std::vector<int8_t> data;
    if (file.hasFileExtension("raw;spl;sam")) {
        if (uint64_t(file.getSize()) > kSampleLoadMax) {
            window_->showMessage("This file is too long for a sample.");
            return;
        }
        juce::MemoryBlock block;
        if (!file.loadFileAsData(block) || block.getSize() == 0) {
            window_->showMessage("Could not read this file.");
            return;
        }
        data = dmaRaw({static_cast<const uint8_t*>(block.getData()), block.getSize()}, settings.stereo);
    } else {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (reader == nullptr || reader->sampleRate <= 0 || reader->lengthInSamples <= 0) {
            window_->showMessage("Could not decode this audio file.");
            return;
        }
        const double rate = ymengine::kDmaRateHz[settings.rate];
        if (reader->lengthInSamples > juce::int64(kSampleLoadMax) ||
            double(reader->lengthInSamples) * rate / reader->sampleRate * (settings.stereo ? 2 : 1) >
                double(kSampleLoadMax)) {
            window_->showMessage("This file is too long for a sample.");
            return;
        }
        const int len = int(reader->lengthInSamples);
        const int ch = settings.stereo && reader->numChannels > 1 ? 2 : 1;
        juce::AudioBuffer<float> buf(ch, len);
        reader->read(&buf, 0, len, 0, true, ch > 1);
        const std::span<const float> left{buf.getReadPointer(0), size_t(len)};
        // Stereo from a mono file: the channel copied.
        const std::span<const float> right =
            settings.stereo ? std::span<const float>{buf.getReadPointer(ch - 1), size_t(len)} : std::span<const float>{};
        data = toDmaSample(left, right, reader->sampleRate, rate);
    }
    // Name taken from the file.
    const std::string name = cleanDigidrumName(file.getFileNameWithoutExtension().toStdString());
    const SharedSamples<int8_t> bytes = std::move(data);  // shared: the alert and the edit do not copy it
    window_->applySampleLoad([slot, name, bytes](NonParamState& s) {
        s.dmaSamples[size_t(slot)] = bytes;
        s.dma.slots[size_t(slot)].start = s.dma.slots[size_t(slot)].end = 0;  // the whole sample
        s.dma.slots[size_t(slot)].loopStart = s.dma.slots[size_t(slot)].loopEnd = 0;  // its loop too
        s.dmaNames[size_t(slot)] = name;
    });
}

// The MIDI learn map of a copy of the standalone application is its own, in the copy's settings file (Indus,
// 31/10/2026 11:03): each copy plays its own controller. In a host, it stays one of the shared preferences.
juce::PropertySet* StymEditor::copySettings() const { return standalone() ? standaloneSettings() : nullptr; }

// The values read are kept (optimisation review 27/11/2026, OU1): the interface reads preferences inside its paint and
// tick loops, thousands of times a frame, and each juce::PropertySet::getValue takes a lock, builds two juce::Strings
// and looks the key up through every key of the file without case. Each store, removal and file write empties the
// cache (storePreference, removePreference, savePreferences); prefs_ changes nowhere else. The fallback is applied
// after the lookup: the cache holds what the file has.
std::string StymEditor::preference(std::string_view key, std::string_view fallback) const {
    if (juce::PropertySet* copy = key == "midiMap" ? copySettings() : nullptr)
        return copy->getValue(str(key), str(fallback)).toStdString();
    auto it = prefCache_.find(key);
    if (it == prefCache_.end()) {
        const juce::String k = str(key);
        std::optional<std::string> v;
        if (prefs_->containsKey(k)) v = prefs_->getValue(k).toStdString();
        it = prefCache_.emplace(std::string(key), std::move(v)).first;
    }
    return it->second ? *it->second : std::string(fallback);
}

void StymEditor::setPreference(std::string_view key, std::string_view value) {
    if (juce::PropertySet* copy = key == "midiMap" ? copySettings() : nullptr) {
        copy->setValue(str(key), str(value));
        return;
    }
    storePreference(str(key), str(value));
    preferenceEffect(key);
}

// What a preference changes at once, from the value it now has: set, or taken out back to its default by a Preset
// (R1: a Preset's Pixels, Renderer and YM mixing back to their default stayed as they were until a restart).
void StymEditor::preferenceEffect(std::string_view key) {
    if (!prefs_) return;
    if (key == "pixels") {  // Settings > Pixels: the whole desktop drawn again
        cache_.setSharp(prefs_->getValue("pixels", "smooth") == "sharp");
        dropImage();
        repaint();
    } else if (key == "renderer") {  // Settings > Renderer (Windows)
        applyRenderer();
    } else if (key == "ymMixing") {  // Settings > YM mixing: the engines prepared again
        setYmMixing(prefs_->getValue("ymMixing", "measured") == "model" ? 1 : 0);
    }
}

std::string StymEditor::systemLanguage() const { return juce::SystemStats::getUserLanguage().toStdString(); }
std::string StymEditor::keyboardLayout() const {
    // Asked again at most once a second: the user can switch layouts while the editor is open.
    const juce::uint32 now = juce::Time::getMillisecondCounter();
    if (layout_.empty() || now - layoutAt_ >= 1000) {
        layout_ = systemKeyboardLayout();
        layoutAt_ = now;
    }
    return layout_;
}

// Folders of the tooltip languages installed with STYM2149: DataFolders.h.
static std::vector<juce::File> installedLanguageFolders() { return installedFolders("Languages"); }

// Tooltip languages: the .po files of the user's Languages folder, next to the preferences, then those of the
// installed folders (a name already read in an earlier installed folder is left out; a user's file and the installed
// file of the same name are both returned, and MainWindow::scanTipLanguages puts the user's lines first); at most 64
// files of 1 MB each, by name.
std::vector<pluginui::Host::TextFile> StymEditor::languageFiles() const {
    std::vector<TextFile> files;
    std::vector<juce::File> folders{prefs_->getFile().getSiblingFile("Languages")};
    for (juce::File& f : installedLanguageFolders()) folders.push_back(std::move(f));
    juce::StringArray installedNames;
    for (size_t k = 0; k < folders.size(); ++k) {
        if (!folders[k].isDirectory()) continue;
        juce::Array<juce::File> found = folders[k].findChildFiles(juce::File::findFiles, false, "*.po");
        found.sort();
        for (const juce::File& f : found) {
            if (files.size() >= 64) return files;
            if (k > 0 && installedNames.contains(f.getFileName())) continue;
            juce::MemoryBlock bytes;
            if (f.getSize() > (1 << 20) || !f.loadFileAsData(bytes)) continue;
            if (k > 0) installedNames.add(f.getFileName());
            files.push_back({f.getFileName().toStdString(),
                             std::string(static_cast<const char*>(bytes.getData()), bytes.getSize()), k > 0});
        }
    }
    return files;
}

std::string StymEditor::installedLanguagesFolder() const {
    return installedLanguageFolders().front().getFullPathName().toStdString();
}

// Writes the given files (read-me, template) into the user's Languages folder, then shows it in the system's file
// browser.
bool StymEditor::openLanguagesFolder(const std::vector<TextFile>& files) {
    const juce::File folder = prefs_->getFile().getSiblingFile("Languages");
    if (!folder.createDirectory()) return false;
    for (const TextFile& f : files) {
        const juce::File target = folder.getChildFile(str(f.name));
        target.getParentDirectory().createDirectory();
        target.replaceWithData(f.text.data(), f.text.size());
    }
    return folder.startAsProcess();
}

std::string StymEditor::patchLibrary() const {
    const juce::File f = prefs_->getFile().getSiblingFile("Patches.json");
    return f.existsAsFile() ? f.loadFileAsString().toStdString() : std::string();
}

void StymEditor::setPatchLibrary(const std::string& json) {
    // Shared by every instance: the last write wins, each window reads it again when it opens.
    const juce::File f = prefs_->getFile().getSiblingFile("Patches.json");
    f.getParentDirectory().createDirectory();
    f.replaceWithText(str(json));
}

std::string StymEditor::digidrumLibrary() const {
    const juce::File f = prefs_->getFile().getSiblingFile("Digidrums.json");
    return f.existsAsFile() ? f.loadFileAsString().toStdString() : std::string();
}

void StymEditor::setDigidrumLibrary(const std::string& json) {
    const juce::File f = prefs_->getFile().getSiblingFile("Digidrums.json");
    f.getParentDirectory().createDirectory();
    f.replaceWithText(str(json));
}

std::string StymEditor::dmaLibrary() const {
    const juce::File f = prefs_->getFile().getSiblingFile("DMA.json");
    return f.existsAsFile() ? f.loadFileAsString().toStdString() : std::string();
}

void StymEditor::setDmaLibrary(const std::string& json) {
    const juce::File f = prefs_->getFile().getSiblingFile("DMA.json");
    f.getParentDirectory().createDirectory();
    f.replaceWithText(str(json));
}

// ---- Files ----

void StymEditor::loadProject(const ParamValues& values, const NonParamState& extras) {
    processor_.loadProject(values, extras);
}

NonParamState StymEditor::newExtras() const {
    NonParamState s;
    s.global.seqClock = processor_.defaultSeqClock();
    return s;
}

// The configuration of the standalone application (Indus, 01/11/2026 18:25): the state a host would save, so
// that JUCE's holder reopens it at the next start as it did with the state it saved at each Quit.
std::string StymEditor::configuration() const {
    juce::MemoryBlock block;
    processor_.getStateInformation(block);
    return {static_cast<const char*>(block.getData()), block.getSize()};
}

std::string StymEditor::loadConfiguration(std::string_view bytes) {
    // Decoded once, on the heap.
    const std::unique_ptr<DecodeResult> decoded =
        decodeStateOnHeap({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
    const DecodeResult& r = *decoded;
    if (!r.ok) return r.error.empty() ? "unreadable" : r.error;
    if (r.kind != StateKind::State) return "not a configuration";
    processor_.applyState(r);
    return {};
}

void StymEditor::keepConfiguration(const std::string& path, std::string_view bytes) {
    juce::PropertySet* copy = copySettings();
    if (copy == nullptr) return;
    copy->setValue("configFile", str(path));
    copy->setValue("filterState", juce::MemoryBlock(bytes.data(), bytes.size()).toBase64Encoding());
}

// The automatic saves: beside the preferences, in an Autosave folder; the standalone application only.
std::string StymEditor::autosaveFolder() const {
    if (!standalone()) return {};
    juce::PropertiesFile::Options o;
    o.applicationName = "Preferences";
#if JUCE_LINUX || JUCE_BSD
    o.folderName = juce::String("~/.config/") + kAppFolder;
#else
    o.folderName = kAppFolder;
#endif
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    const juce::File dir = o.getDefaultFile().getParentDirectory().getChildFile("Autosave");
    if (!dir.isDirectory() && !dir.createDirectory()) return {};
    return dir.getFullPathName().toStdString();
}

// The user's controllers: beside the preferences, in a Controllers folder (created if needed), for the
// application and the plugins alike.
std::string StymEditor::controllersFolder() const {
    juce::PropertiesFile::Options o;
    o.applicationName = "Preferences";
#if JUCE_LINUX || JUCE_BSD
    o.folderName = juce::String("~/.config/") + kAppFolder;
#else
    o.folderName = kAppFolder;
#endif
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    const juce::File dir = o.getDefaultFile().getParentDirectory().getChildFile("Controllers");
    if (!dir.isDirectory() && !dir.createDirectory()) return {};
    return dir.getFullPathName().toStdString();
}

bool StymEditor::makeFolder(const std::string& path) {
    if (!juce::File::isAbsolutePath(str(path))) return false;
    const juce::File dir(str(path));
    return dir.isDirectory() || dir.createDirectory().wasOk();
}

std::string StymEditor::configurationFile() const {
    const juce::PropertySet* copy = copySettings();
    return copy != nullptr ? copy->getValue("configFile").toStdString() : std::string{};
}

void StymEditor::launchChooser(const FileDialog& d, Choose how,
                               std::function<void(const std::vector<std::string>& paths)> done) {
    // Suggested file: the last one of this kind, otherwise the suggested name in the last chosen folder (at first,
    // the user's documents). A folder dialog starts in the folder of the file suggested.
    juce::File initial;
    if (juce::File::isAbsolutePath(str(d.path))) {
        initial = juce::File(str(d.path));
        if (how == Choose::Folder && !initial.isDirectory()) initial = initial.getParentDirectory();
    } else {
        const juce::String last = prefs_->getValue("lastFolder");
        juce::File dir = juce::File::isAbsolutePath(last) ? juce::File(last) : juce::File();
        if (!dir.isDirectory()) dir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
        initial = d.name.empty() || how == Choose::Folder ? dir : dir.getChildFile(str(d.name));
    }
    // The title in the interface language, as the GEM texts.
    chooser_ = std::make_unique<juce::FileChooser>(str(gemui::uiString(d.title)), initial,
                                                   how == Choose::Folder ? juce::String() : str(d.patterns));
    using Browser = juce::FileBrowserComponent;
    int chooserFlags = Browser::openMode | Browser::canSelectFiles;
    if (how == Choose::Save) chooserFlags = Browser::saveMode | Browser::canSelectFiles | Browser::warnAboutOverwriting;
    if (how == Choose::Several) chooserFlags |= Browser::canSelectMultipleItems;
    if (how == Choose::Folder) chooserFlags = Browser::openMode | Browser::canSelectDirectories;
    const juce::Component::SafePointer<StymEditor> self(this);
    chooser_->launchAsync(chooserFlags, [self, how, done = std::move(done)](const juce::FileChooser& fc) {
        if (self == nullptr) return;
        std::vector<std::string> paths;
        for (const juce::File& file : fc.getResults())
            if (file != juce::File()) paths.push_back(file.getFullPathName().toStdString());
        if (paths.empty()) return;
        const juce::File first(str(paths.front()));
        const juce::File folder = how == Choose::Folder ? first : first.getParentDirectory();
        self->storePreference("lastFolder", folder.getFullPathName());
        done(paths);
        self->flush();
    });
}

void StymEditor::chooseFileToOpen(const FileDialog& dialog, std::function<void(const std::string& path)> done) {
    launchChooser(dialog, Choose::Open,
                  [done = std::move(done)](const std::vector<std::string>& p) { done(p.front()); });
}

void StymEditor::chooseFileToSave(const FileDialog& dialog, std::function<void(const std::string& path)> done) {
    launchChooser(dialog, Choose::Save,
                  [done = std::move(done)](const std::vector<std::string>& p) { done(p.front()); });
}

void StymEditor::choosePaths(const FileDialog& dialog, bool folder,
                             std::function<void(const std::vector<std::string>& paths)> done) {
    launchChooser(dialog, folder ? Choose::Folder : Choose::Several, std::move(done));
}

std::optional<std::string> StymEditor::readFile(const std::string& path, size_t maxBytes) const {
    if (!juce::File::isAbsolutePath(str(path))) return std::nullopt;
    const juce::File f(str(path));
    if (!f.existsAsFile() || f.getSize() < 0 || juce::uint64(f.getSize()) > maxBytes) return std::nullopt;
    juce::MemoryBlock data;
    if (!f.loadFileAsData(data)) return std::nullopt;
    return std::string(static_cast<const char*>(data.getData()), data.getSize());
}

bool StymEditor::writeFile(const std::string& path, std::string_view bytes) {
    if (!juce::File::isAbsolutePath(str(path))) return false;
    return juce::File(str(path)).replaceWithData(bytes.data(), bytes.size());
}

// The album's ReplayGain (review, O1): the head of a file read, a few bytes written over it in place.
std::optional<std::string> StymEditor::readFileHead(const std::string& path, size_t maxBytes) const {
    if (!juce::File::isAbsolutePath(str(path))) return std::nullopt;
    juce::FileInputStream in{juce::File(str(path))};
    if (!in.openedOk()) return std::nullopt;
    std::string out(size_t(std::min<juce::int64>(in.getTotalLength(), juce::int64(maxBytes))), '\0');
    out.resize(size_t(std::max(0, in.read(out.data(), int(out.size())))));
    return out;
}

bool StymEditor::patchFile(const std::string& path, uint64_t offset, std::string_view bytes) {
    if (!juce::File::isAbsolutePath(str(path))) return false;
    const juce::File f(str(path));
    if (!f.existsAsFile() || juce::uint64(f.getSize()) < offset + bytes.size()) return false;
    juce::FileOutputStream out(f);  // opened at its end, nothing cut
    return out.openedOk() && out.setPosition(juce::int64(offset)) && out.write(bytes.data(), bytes.size()) &&
           (out.flush(), out.getStatus().wasOk());
}

bool StymEditor::fileExists(const std::string& path) const {
    return juce::File::isAbsolutePath(str(path)) && juce::File(str(path)).existsAsFile();
}

// The installed documents: the docs folder the installers and the packages fill, beside the executable, one
// level above it (Windows' suite, the macOS zips beside the bundles), in the shared data folders (Linux packages:
// /usr/share/doc/<name>), or the repository's for a build.
static juce::File findDocument(const std::string& name) {
    const juce::String file = juce::String(name).upToFirstOccurrenceOf("/", false, false);
    if (file.isEmpty() || file.containsAnyOf("\\:")) return {};
    std::vector<juce::File> places;
    juce::File dir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
    for (int up = 0; up < 6 && dir.exists(); ++up, dir = dir.getParentDirectory()) places.push_back(dir.getChildFile("docs"));
    for (const juce::File& f : plugin::installedFolders("docs")) places.push_back(f);
    const juce::String pkg = juce::String(plugin::appFolderName()).toLowerCase().replaceCharacter(' ', '-');
    for (const char* share : {"/usr/share/doc/", "/usr/local/share/doc/"}) places.push_back(juce::File(share + pkg));
    for (const juce::File& d : places)
        if (const juce::File f = d.getChildFile(file); f.existsAsFile()) return f;
    return {};
}

bool StymEditor::hasDocument(const std::string& name) const { return findDocument(name) != juce::File(); }

bool StymEditor::openDocument(const std::string& name) {
    const juce::File f = findDocument(name);
    return f != juce::File() && f.startAsProcess();
}

void StymEditor::revealFile(const std::string& path) {
    if (juce::File::isAbsolutePath(str(path))) juce::File(str(path)).revealToUser();
}

// The playlist's lines dragged to the file manager (Indus, 16/11/2026 22:59): the files themselves, copied
// there; the window does not take them back.
bool StymEditor::dragFilesOut(const std::vector<std::string>& paths) {
    juce::StringArray files;
    for (const std::string& p : paths)
        if (juce::File::isAbsolutePath(str(p)) && juce::File(str(p)).existsAsFile()) files.addIfNotAlreadyThere(str(p));
    if (files.isEmpty()) return false;
    draggingOut_ = true;
    juce::Component::SafePointer<StymEditor> self(this);
    const bool started = juce::DragAndDropContainer::performExternalDragDropOfFiles(files, false, this, [self] {
        if (self) self->draggingOut_ = false;
    });
    if (!started) draggingOut_ = false;
    return started;
}

std::vector<std::string> StymEditor::filesInFolder(const std::string& folder) const {
    std::vector<std::string> out;
    if (!juce::File::isAbsolutePath(str(folder))) return out;
    const juce::File dir(str(folder));
    if (!dir.isDirectory()) return out;
    for (const juce::File& f : dir.findChildFiles(juce::File::findFiles, false, "*", juce::File::FollowSymlinks::no))
        if (!f.isHidden()) out.push_back(f.getFullPathName().toStdString());
    // By name, letter case aside (the Player view's playlist).
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return str(a).compareIgnoreCase(str(b)) < 0;
    });
    return out;
}

std::vector<std::string> StymEditor::foldersInFolder(const std::string& folder) const {
    std::vector<std::string> out;
    if (!juce::File::isAbsolutePath(str(folder))) return out;
    const juce::File dir(str(folder));
    if (!dir.isDirectory()) return out;
    // Links left out: one back up the tree would never end.
    for (const juce::File& f :
         dir.findChildFiles(juce::File::findDirectories, false, "*", juce::File::FollowSymlinks::no))
        if (!f.isHidden() && !f.isSymbolicLink()) out.push_back(f.getFullPathName().toStdString());
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        return str(a).compareIgnoreCase(str(b)) < 0;
    });
    return out;
}

namespace {

// File of a long export: written to a provisional copy next to the target file (juce::TemporaryFile), which replaces
// it only at commit; destroyed without a commit, the copy is deleted (export cancelled or failed). Created on the
// message thread (createFile), then filled by the export worker.
class TemporaryFileSink final : public ymio::ByteSink {
public:
    explicit TemporaryFileSink(const juce::File& target)
        : temp_(target, juce::TemporaryFile::useHiddenFile), stream_(temp_.getFile().createOutputStream()) {
        ok_ = stream_ != nullptr && stream_->openedOk();
    }
    bool write(std::span<const uint8_t> bytes) override {
        if (!ok_) return false;
        ok_ = stream_->write(bytes.data(), bytes.size());
        pos_ += bytes.size();
        size_ = std::max(size_, pos_);
        return ok_;
    }
    bool seek(uint64_t position) override {
        if (!ok_ || position > size_) return ok_ = false;
        ok_ = stream_->setPosition(juce::int64(position));
        pos_ = position;
        return ok_;
    }
    uint64_t position() const override { return pos_; }
    uint64_t size() const override { return size_; }
    bool ok() const override { return ok_; }
    bool commit() override {
        if (!ok_) return false;
        stream_->flush();
        ok_ = stream_->getStatus().wasOk();
        stream_.reset();  // closed before the replacement
        const bool done = ok_ && temp_.overwriteTargetFileWithTemporary();
        ok_ = false;  // the stream is gone: a write or a seek after the commit fails, never reaches it
        return done;
    }

private:
    juce::TemporaryFile temp_;
    std::unique_ptr<juce::FileOutputStream> stream_;
    uint64_t pos_ = 0, size_ = 0;  // write position; end of what was written (a seek may go back, not beyond it)
    bool ok_ = false;
};

}  // namespace

std::unique_ptr<ymio::ByteSink> StymEditor::createFile(const std::string& path) {
    if (!juce::File::isAbsolutePath(str(path))) return nullptr;
    auto sink = std::make_unique<TemporaryFileSink>(juce::File(str(path)));
    if (!sink->ok()) return nullptr;
    return sink;
}

uint32_t StymEditor::hostSampleRate() const {
    const double rate = processor_.getSampleRate();
    return rate > 0 ? uint32_t(std::lround(rate)) : 0;
}

}  // namespace stym::plugin
