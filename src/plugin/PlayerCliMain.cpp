// STYM2149 — plugin: the STYM2149 Player on the command line, its audio output, files and terminal
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// stym2149-player-cli (all systems), and "STYM2149 Player --play ..." on Linux and macOS (StandaloneApp): what
// pluginui::cli needs from JUCE. The audio output is the one the STYM2149 Player's settings name (its audioSetup, as
// JUCE's standalone application saves it), else the system's default; the YM mixing is the Player's preference.
// The render runs on the calling thread, ahead of the device by half a second, through a FIFO.
#include "PlayerCliMain.h"

#include "DataFolders.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

#include "plugincore/Mapping.h"
#include "pluginui/PlayerCli.h"
#include "ymio/ByteSink.h"

namespace stym::plugin {

namespace {

std::atomic<bool> gStop{false};  // set by Ctrl+C (SIGINT) or SIGTERM: the CLI stops at its next check

extern "C" void onInterrupt(int) { gStop.store(true); }

// The JUCE PropertiesFile options under which the STYM2149 Player application stores a file named `name` in `folder`,
// so that the CLI reads the same files as the windowed Player.
juce::PropertiesFile::Options playerOptions(const juce::String& name, const juce::String& folder) {
    juce::PropertiesFile::Options o;
    o.applicationName = name;
    o.filenameSuffix = ".settings";
    o.osxLibrarySubFolder = "Application Support";
    o.folderName = folder;
    return o;
}

// The settings of the STYM2149 Player application (StandaloneApp::settingsOptions) and its preferences
// (StymEditor::userPreferences).
juce::File playerSettingsFile() {
#if JUCE_LINUX || JUCE_BSD
    return playerOptions("STYM2149 Player", "~/.config").getDefaultFile();
#elif JUCE_WINDOWS
    return playerOptions("STYM2149 Player", "STYM2149 Player").getDefaultFile();
#else
    return playerOptions("STYM2149 Player", "").getDefaultFile();
#endif
}

juce::File playerPreferencesFile() {
#if JUCE_LINUX || JUCE_BSD
    return playerOptions("Preferences", "~/.config/STYM2149 Player").getDefaultFile();
#else
    return playerOptions("Preferences", "STYM2149 Player").getDefaultFile();
#endif
}

// Audio output for pluginui::cli: the render (calling thread) writes into a lock-free JUCE AbstractFifo of half a
// second; the device's audio callback (JUCE's audio thread) copies it out without locking or allocating, and pads with
// silence when the render falls behind.
// The device's callback reads what the render wrote; write() waits while the FIFO is full.
class DeviceOutput final : public pluginui::cli::FrameSink, private juce::AudioIODeviceCallback {
public:
    DeviceOutput(std::unique_ptr<juce::AudioDeviceManager> devices, const std::atomic<bool>& stop)
        : devices_(std::move(devices)), stop_(stop) {
        juce::AudioIODevice* d = devices_->getCurrentAudioDevice();
        rate_ = uint32_t(d->getCurrentSampleRate() + 0.5);
        const int size = std::max(4096, int(rate_ / 2));
        fifo_.setTotalSize(size);
        left_.assign(size_t(size), 0.0f);
        right_.assign(size_t(size), 0.0f);
        devices_->addAudioCallback(this);
    }
    ~DeviceOutput() override { devices_->removeAudioCallback(this); }

    juce::String deviceName() const { return devices_->getCurrentAudioDevice()->getName(); }
    uint32_t rate() const override { return rate_; }
    bool write(const float* left, const float* right, uint32_t frames) override {
        uint32_t done = 0;
        while (done < frames) {
            if (stop_.load() || failed_.load()) return false;
            const int n = std::min(int(frames - done), fifo_.getFreeSpace());
            if (n == 0) {
                juce::Thread::sleep(5);
                continue;
            }
            int s1, n1, s2, n2;
            fifo_.prepareToWrite(n, s1, n1, s2, n2);
            std::copy_n(left + done, n1, left_.data() + s1);
            std::copy_n(right + done, n1, right_.data() + s1);
            std::copy_n(left + done + uint32_t(n1), n2, left_.data() + s2);
            std::copy_n(right + done + uint32_t(n1), n2, right_.data() + s2);
            fifo_.finishedWrite(n1 + n2);
            done += uint32_t(n1 + n2);
        }
        return true;
    }
    // drain(): waits until the device has played what the FIFO holds (end of a tune).
    void drain() override {
        while (fifo_.getNumReady() > 0 && !stop_.load() && !failed_.load()) juce::Thread::sleep(10);
        juce::Thread::sleep(100);  // the device's own buffer
    }

private:
    // Audio thread (the device's): left to even outputs, right to odd ones.
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const* out, int channels, int frames,
                                          const juce::AudioIODeviceCallbackContext&) override {
        int s1, n1, s2, n2;
        fifo_.prepareToRead(frames, s1, n1, s2, n2);
        for (int c = 0; c < channels; ++c) {
            if (out[c] == nullptr) continue;
            const std::vector<float>& src = (c % 2) == 0 ? left_ : right_;
            std::copy_n(src.data() + s1, n1, out[c]);
            std::copy_n(src.data() + s2, n2, out[c] + n1);
            std::fill(out[c] + n1 + n2, out[c] + frames, 0.0f);
        }
        fifo_.finishedRead(n1 + n2);
    }
    void audioDeviceAboutToStart(juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}
    // An error of the device (unplugged...) makes write() and drain() give up.
    void audioDeviceError(const juce::String&) override { failed_.store(true); }

    std::unique_ptr<juce::AudioDeviceManager> devices_;
    const std::atomic<bool>& stop_;
    std::atomic<bool> failed_{false};
    uint32_t rate_ = 48000;
    juce::AbstractFifo fifo_{4096};
    std::vector<float> left_, right_;
};

// A file written through a hidden temporary next to the target, which replaces the target only at commit(): an export
// that fails or is cancelled leaves no half-written file.
class FileSink final : public ymio::ByteSink {
public:
    explicit FileSink(const juce::File& target)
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
        stream_.reset();
        const bool done = ok_ && temp_.overwriteTargetFileWithTemporary();
        ok_ = false;
        return done;
    }

private:
    juce::TemporaryFile temp_;
    std::unique_ptr<juce::FileOutputStream> stream_;
    uint64_t pos_ = 0, size_ = 0;
    bool ok_ = false;
};

// A path given on the command line, relative to the current folder unless absolute.
juce::File fileOf(const std::string& path) {
    const juce::String p = juce::String::fromUTF8(path.c_str());
    return juce::File::isAbsolutePath(p) ? juce::File(p) : juce::File::getCurrentWorkingDirectory().getChildFile(p);
}

}  // namespace

int runPlayerCli(const std::vector<std::string>& args, const std::string& program, const std::string& version) {
    gStop.store(false);
    findAssets();  // the replays of sc68
    std::signal(SIGINT, onInterrupt);
#ifdef SIGTERM
    std::signal(SIGTERM, onInterrupt);
#endif
    // The YM mixing of the Player's preferences.
    {
        juce::PropertiesFile prefs(playerPreferencesFile(), playerOptions("Preferences", ""));
        setYmMixing(prefs.getValue("ymMixing") == "model" ? 1 : 0);
    }
    // What pluginui::cli (JUCE-free) needs from the system, as callbacks.
    pluginui::cli::Io io;
    io.version = version;
    io.cancel = &gStop;
    io.read = [](const std::string& path, size_t maxBytes) -> std::optional<std::string> {
        const juce::File f = fileOf(path);
        if (!f.existsAsFile() || f.getSize() > juce::int64(maxBytes)) return std::nullopt;
        juce::MemoryBlock block;
        if (!f.loadFileAsData(block)) return std::nullopt;
        return std::string(static_cast<const char*>(block.getData()), block.getSize());
    };
    io.out = [](const std::string& s) {
        std::fputs((s + "\n").c_str(), stdout);
        std::fflush(stdout);
    };
    io.err = [](const std::string& s) {
        std::fputs((s + "\n").c_str(), stderr);
        std::fflush(stderr);
    };
    io.isFolder = [](const std::string& path) { return fileOf(path).isDirectory(); };
    io.absolute = [](const std::string& path) { return fileOf(path).getFullPathName().toStdString(); };
    io.createFile = [](const std::string& path) -> std::shared_ptr<ymio::ByteSink> {
        const juce::File f = fileOf(path);
        if (!f.getParentDirectory().isDirectory()) return nullptr;
        auto sink = std::make_shared<FileSink>(f);
        if (!sink->ok()) return nullptr;
        return sink;
    };
    // Opens the audio output on demand (only the commands that play need it); `rate` 0 keeps the device's rate.
    io.openAudio = [&io](uint32_t rate) -> std::unique_ptr<pluginui::cli::FrameSink> {
        auto devices = std::make_unique<juce::AudioDeviceManager>();
        // The Player's output, as its window last saved it; else the default one.
        std::unique_ptr<juce::XmlElement> saved;
        const juce::File settings = playerSettingsFile();
        if (settings.existsAsFile()) {
            juce::PropertiesFile p(settings, playerOptions("STYM2149 Player", ""));
            saved = p.getXmlValue("audioSetup");
        }
        juce::String error = devices->initialise(0, 2, saved.get(), true);
        if (devices->getCurrentAudioDevice() == nullptr && saved != nullptr)
            error = devices->initialise(0, 2, nullptr, true);
        if (devices->getCurrentAudioDevice() == nullptr) {
            io.err("No audio output" + (error.isEmpty() ? std::string() : ": " + error.toStdString()));
            return nullptr;
        }
        if (rate != 0) {
            juce::AudioDeviceManager::AudioDeviceSetup setup = devices->getAudioDeviceSetup();
            setup.sampleRate = rate;
            devices->setAudioDeviceSetup(setup, true);
        }
        return std::make_unique<DeviceOutput>(std::move(devices), gStop);
    };
    const int status = pluginui::cli::run(pluginui::cli::parse(args), io, program);
    std::signal(SIGINT, SIG_DFL);
    return status;
}

}  // namespace stym::plugin
