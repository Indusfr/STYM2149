// STYM2149 — plugin: the folders that the installers fill (Languages; Assets)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "DataFolders.h"

#include <filesystem>
#include <string>

#include "stymassets/Assets.h"

namespace stym::plugin {

const char* appFolderName() {
#if defined(STYM_APP_FOLDER)
    return STYM_APP_FOLDER;  // the command-line Player (src/plugin/CMakeLists.txt)
#elif STYM_PLAYER_APP
    return "STYM2149 Player";
#elif STYM_SYNTH_APP
    return "STYM2149 Synth";  // the Synth view as an application of its own
#else
    return "STYM2149";
#endif
}

std::vector<juce::File> installedFolders(const char* name) {
    const juce::String app = appFolderName();
    const juce::File exe = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    const juce::File beside = exe.getSiblingFile(name);
    // The build's own copy: <base>_artefacts/<config>/Assets, one level above Standalone/ (src/plugin/CMakeLists.txt).
    const juce::File built = exe.getParentDirectory().getSiblingFile(name);
#if JUCE_WINDOWS
    // HKLM\SOFTWARE\PRISM\<application folder>\DataDir: written by the installer.
    const juce::String chosen =
        juce::WindowsRegistry::getValue(juce::String("HKEY_LOCAL_MACHINE\\SOFTWARE\\PRISM\\") + app + "\\DataDir", {})
            .trim();
    const juce::File data = juce::File::isAbsolutePath(chosen)
                                ? juce::File(chosen)
                                : juce::File::getSpecialLocation(juce::File::commonApplicationDataDirectory)
                                      .getChildFile(app);
    return {data.getChildFile(name), beside, built};
#elif JUCE_MAC
    // The executable is <bundle>/Contents/MacOS/<name>: its Resources folder is two levels up.
    return {juce::File("/Library/Application Support").getChildFile(app).getChildFile(name),
            exe.getParentDirectory().getSiblingFile("Resources").getChildFile(name), beside, built};
#else
    std::vector<juce::File> folders;
    const juce::String home = juce::SystemStats::getEnvironmentVariable("XDG_DATA_HOME", {});
    const juce::File data(home.startsWithChar('/') ? home : "~/.local/share");
    folders.push_back(data.getChildFile(app).getChildFile(name));
    juce::String dirs = juce::SystemStats::getEnvironmentVariable("XDG_DATA_DIRS", {});
    if (dirs.isEmpty()) dirs = "/usr/local/share:/usr/share";
    for (const juce::String& d : juce::StringArray::fromTokens(dirs, ":", {}))
        if (d.startsWithChar('/')) folders.push_back(juce::File(d).getChildFile(app).getChildFile(name));
    folders.push_back(beside);
    folders.push_back(built);
    return folders;
#endif
}

void findAssets() {
    const std::vector<juce::File> places = installedFolders("Assets");
    for (const juce::File& f : places)
        if (f.getChildFile("fonts").getChildFile("gem-8x16.bdf").existsAsFile()) {
            const std::string p = f.getFullPathName().toStdString();
            assets::setFolder(std::filesystem::path(std::u8string(p.begin(), p.end())));
            return;
        }
    // None: the first place, which the message of the editor names (and a folder installed later is found there).
    const std::string p = places.front().getFullPathName().toStdString();
    assets::setFolder(std::filesystem::path(std::u8string(p.begin(), p.end())));
}

}  // namespace stym::plugin
