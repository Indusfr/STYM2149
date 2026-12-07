// STYM2149 — plugin: the standalone application, its window's close box asking as File > Quit does, several
// copies running at once
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP replaces JUCE's StandaloneFilterApp with this one, so that the close box of
// the system's window (and Alt+F4) opens the GEM Quit box instead of quitting at once (Indus, 26/10/2026 03:57). The
// application is JUCE's own, adapted from juce_audio_plugin_client_Standalone.cpp of JUCE 8.0.15
// (© Raw Material Software Limited, used under the AGPLv3 as the rest of JUCE, see THIRD_PARTY.md): same settings
// file, same plugin holder; the window differs, and the state is saved only by File > Configuration. Several
// copies may run at once, each with its own settings file and its number in the title (Indus, 31/10/2026 10:17;
// StandaloneSlot.h). Threads: everything in this file runs on the message thread (JUCE's main thread); the audio thread
// is the device's, driven by JUCE's StandalonePluginHolder, which calls StymProcessor::processBlock.
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <memory>
#include <string>
#include <vector>

#include "PluginEditor.h"
#include "StandaloneSlot.h"
#include "pluginui/PlayerCli.h"
#if STYM_PLAYER_APP && !JUCE_WINDOWS
#include "PlayerCliMain.h"
#endif

#if JucePlugin_Build_Standalone && JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP

// Not self-contained: after the JUCE modules, as in JUCE's own application.
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

namespace stym::plugin {
namespace {

// The application's window: JUCE's standalone window (which owns the StandalonePluginHolder: processor, audio and MIDI
// devices) with STYM2149's close, maximise and title-bar behaviour.
class StandaloneWindow final : public juce::StandaloneFilterWindow {
public:
    // JUCE's Options button at the left of the title bar left out (Indus, 06/11/2026 08:20): Options > Audio settings
    // of the GEM menu does the same. The button is JUCE's own child, found by its text and hidden.
    template <typename... Args>
    explicit StandaloneWindow(Args&&... args) : StandaloneFilterWindow(std::forward<Args>(args)...) {
        for (juce::Component* c : getChildren())
            if (auto* b = dynamic_cast<juce::TextButton*>(c); b != nullptr && b->getButtonText() == "Options")
                b->setVisible(false);
#if !STYM_PLAYER_APP
        // The maximise button (Indus, 14/11/2026 09:03): the window as large as the screen's work area, its
        // title bar kept, the GEM desktop as large as it holds (F11).
        setTitleBarButtonsRequired(juce::DocumentWindow::allButtons, false);
#endif
    }

#if !STYM_PLAYER_APP
    void maximiseButtonPressed() override {
        if (auto* editor = dynamic_cast<StymEditor*>(pluginHolder->processor->getActiveEditor())) editor->toggleFullScreen();
    }

    // Maximized, the window keeps the screen's work area whatever the size of the editor: the GEM desktop is a whole
    // multiple of 8 pixels, the rest of the window its colour (StymEditor::setFullScreen).
    void childBoundsChanged(juce::Component* child) override {
        if (isFullScreen()) return;
        StandaloneFilterWindow::childBoundsChanged(child);
    }
#endif

    // The system's close box: the editor's Quit box, which quits on OK; without an editor, quits at once. The state is
    // not saved, unlike JUCE's window: the next start reopens the configuration last saved or loaded.
    void closeButtonPressed() override {
        if (askQuit()) return;
        juce::JUCEApplicationBase::quit();
    }

    // The editor's Quit box, if the editor is open (false otherwise).
    bool askQuit() {
        auto* editor = dynamic_cast<StymEditor*>(pluginHolder->processor->getActiveEditor());
        return editor != nullptr && editor->askQuit();
    }
};

// The application object JUCE creates at start-up (juce_CreateApplication below). Its constructor runs before
// initialise(): it takes the copy's number and prepares its settings file, which the plugin holder then reads.
class StandaloneApp final : public juce::JUCEApplication {
public:
    StandaloneApp() {
        if (commandLineMode()) return;  // "STYM2149 Player" --play ...: no settings, no window
#if STYM_PLAYER_APP
        // One STYM2149 Player at a time (Indus, 06/11/2026 08:03): a second one touches no settings and quits at once,
        // the first one brought to the front.
        if (slotNumber() > 1) {
            duplicate_ = true;
            return;
        }
#endif
        // Each running copy its own settings file: STYM2149.settings for the first, "STYM2149 (2).settings"
        // for the second... A copy started for the first time takes the first copy's audio device.
        const juce::PropertiesFile::Options options = settingsOptions(slotName(appName(), slotNumber()));
        const bool fresh = slotNumber() > 1 && !options.getDefaultFile().existsAsFile();
        appProperties_.setStorageParameters(options);
        juce::PropertiesFile& settings = *appProperties_.getUserSettings();
        if (fresh) {
            const juce::PropertiesFile first(settingsOptions(appName()));
            seedSlotSettings(first, settings, slotNumber());
            asioTaken_ = usesAsio(settings);  // said at the start (initialise)
        }
        // The copy's own MIDI learn map (Indus, 31/10/2026 11:03), read by createPluginFilter and the editor.
        adoptMidiMap(*StymEditor::userPreferences(), settings, slotNumber());
        // The session an earlier version saved at Quit is not reopened.
        forgetUnsavedSession(settings);
        settings.saveIfNeeded();
        setStandaloneSettings(&settings);
    }

    ~StandaloneApp() override { setStandaloneSettings(nullptr); }

    const juce::String getApplicationName() override { return appName(); }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    // A second start, or a file opened from the system (a double click on an associated file, the Finder's Open):
    // its files go to this window. STYM2149 Player stays one; STYM2149 receives here the files the Finder opens.
#if STYM_PLAYER_APP
    // The command line runs alone, beside a Player window open.
    bool moreThanOneInstanceAllowed() override { return commandLineMode(); }
#else
    bool moreThanOneInstanceAllowed() override { return true; }
#endif
    // Called by JUCE in the running application when a second start was refused (moreThanOneInstanceAllowed false) or
    // when the system opens files.
    void anotherInstanceStarted(const juce::String& commandLine) override {
        if (window_ == nullptr) return;
#if STYM_PLAYER_APP
        window_->setMinimised(false);
        window_->toFront(true);
#endif
        openFiles(commandLine);
    }

    // Second start-up step: makes the window (or, without a display, a holder alone, so that tests and headless runs
    // still have a processor) and opens the files of the command line.
    void initialise(const juce::String& commandLine) override {
#if STYM_PLAYER_APP && !JUCE_WINDOWS
        // "STYM2149 Player" --play, --list, --export: played or written in the terminal, then quits; on
        // Windows, stym2149-player-cli.exe, the Player having no terminal there.
        if (commandLineMode()) {
            std::vector<std::string> args;
            for (const juce::String& a : getCommandLineParameterArray()) args.push_back(a.toStdString());
            setApplicationReturnValue(runPlayerCli(args, "STYM2149 Player", JucePlugin_VersionString));
            quit();
            return;
        }
#endif
        if (duplicate_) {  // a second STYM2149 Player
            quit();
            return;
        }
        // The files of the command line, once the window and its editor exist.
        juce::MessageManager::callAsync([this, commandLine] { openFiles(commandLine); });
        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty()) {
            holder_ = createHolder();  // no display: no window
            return;
        }
        const juce::PropertiesFile& settings = *appProperties_.getUserSettings();
        const bool placed = settings.containsKey("windowX") && settings.containsKey("windowY");
        // The copy's number in the title from 2 on: "STYM2149 (2)".
        window_ = std::make_unique<StandaloneWindow>(
            slotName(getApplicationName(), slotNumber()),
            juce::LookAndFeel::getDefaultLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId),
            createHolder());
        if (!placed && slotNumber() > 1) {
            // Centred as the first copy's window would be: moved aside.
            const int step = slotWindowOffset(slotNumber());
            window_->setTopLeftPosition(window_->getX() + step, window_->getY() + step);
        }
        window_->setVisible(true);
        if (asioTaken_) {
            // A new copy that took the first copy's ASIO driver says so, opened or not (Indus, 31/10/2026 11:05).
            const juce::AudioDeviceManager& devices = window_->pluginHolder->deviceManager;
            const bool anyOpen = devices.getCurrentAudioDevice() != nullptr;
            const bool asioOpen = anyOpen && devices.getCurrentAudioDeviceType() == "ASIO";
            if (auto* editor = dynamic_cast<StymEditor*>(window_->pluginHolder->processor->getActiveEditor()))
                editor->showAlert(asioNotice(asioOpen, anyOpen));
        }
    }

    // The window (and with it the processor and devices) is destroyed before the settings are written.
    void shutdown() override {
        if (commandLineMode()) return;
        holder_ = nullptr;
        window_ = nullptr;
        setStandaloneSettings(nullptr);
        appProperties_.saveIfNeeded();
    }

    // Quit asked by the system (the application menu of macOS, the end of the session): the Quit box, as File > Quit
    // and the close box, since the state is no longer saved at Quit; the system waits for the answer (Windows
    // offers to end the session anyway). Without an editor, quits without saving.
    void systemRequestedQuit() override {
        if (window_ != nullptr && window_->askQuit()) return;
        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents()) {
            juce::Timer::callAfterDelay(100, [] {
                if (auto* app = juce::JUCEApplicationBase::getInstance()) app->systemRequestedQuit();
            });
        } else {
            quit();
        }
    }

private:
    // The paths of a command line (quoted or not), the options (-x, --x) and missing files left out, opened by the
    // editor as if they were dropped on it.
    void openFiles(const juce::String& commandLine) {
        if (window_ == nullptr) return;
        std::vector<std::string> paths;
        for (juce::String token : juce::StringArray::fromTokens(commandLine, true)) {
            token = token.unquoted();
            if (token.isEmpty() || token.startsWithChar('-')) continue;
            const juce::File f = juce::File::isAbsolutePath(token)
                                     ? juce::File(token)
                                     : juce::File::getCurrentWorkingDirectory().getChildFile(token);
            if (f.exists()) paths.push_back(f.getFullPathName().toStdString());
        }
        if (paths.empty()) return;
        if (auto* editor = dynamic_cast<StymEditor*>(window_->pluginHolder->processor->getActiveEditor()))
            editor->openFiles(paths);
    }

    static juce::String appName() { return juce::CharPointer_UTF8(JucePlugin_Name); }

    // The STYM2149 Player started with --play, --list, --export, --help or --version, on Linux and macOS.
    static bool commandLineMode() {
#if STYM_PLAYER_APP && !JUCE_WINDOWS
        std::vector<std::string> args;
        for (const juce::String& a : getCommandLineParameterArray()) args.push_back(a.toStdString());
        return pluginui::cli::wanted(args);
#else
        return false;
#endif
    }

    // The file of JUCE's standalone application: in ~/.config on Linux, Application Support on macOS,
    // %APPDATA%\STYM2149 on Windows, the same folder for every copy (JUCE would make one per name on Windows).
    static juce::PropertiesFile::Options settingsOptions(const juce::String& name) {
        juce::PropertiesFile::Options options;
        options.applicationName = name;
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support";
#if JUCE_LINUX || JUCE_BSD
        options.folderName = "~/.config";
#elif JUCE_WINDOWS
        options.folderName = appName();
#else
        options.folderName = "";
#endif
        return options;
    }

    // The plugin holder (processor, audio and MIDI devices) as JUCE's own standalone application makes it, on this
    // copy's settings file.
    std::unique_ptr<juce::StandalonePluginHolder> createHolder() {
#ifdef JucePlugin_PreferredChannelConfigurations
        constexpr juce::StandalonePluginHolder::PluginInOuts channels[]{JucePlugin_PreferredChannelConfigurations};
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig(channels,
                                                                                    juce::numElementsInArray(channels));
#else
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig;
#endif
        return std::make_unique<juce::StandalonePluginHolder>(appProperties_.getUserSettings(), false, juce::String{},
                                                               nullptr, channelConfig, false);
    }

    // First: the settings file depends on it. None on the command line, which is no copy of the window.
    std::unique_ptr<StandaloneSlot> slot_ = commandLineMode() ? nullptr : std::make_unique<StandaloneSlot>(appName());
    int slotNumber() const noexcept { return slot_ ? slot_->number() : 1; }
    bool duplicate_ = false;          // a second STYM2149 Player, which quits
    bool asioTaken_ = false;          // a new copy took the first copy's ASIO driver
    juce::ApplicationProperties appProperties_;  // this copy's settings file (devices, window place, configFile)
    std::unique_ptr<StandaloneWindow> window_;  // null without a display or on the command line
    std::unique_ptr<juce::StandalonePluginHolder> holder_;  // the holder when there is no window (no display)
};

}  // namespace
}  // namespace stym::plugin

juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication() { return new stym::plugin::StandaloneApp(); }

#endif
