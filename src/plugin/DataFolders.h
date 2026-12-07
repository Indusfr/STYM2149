// STYM2149 — plugin: the folders that the installers fill (Languages; Assets)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#pragma once
#include <juce_core/juce_core.h>

#include <vector>

namespace stym::plugin {

// The folder of the application's preferences and installed files: "STYM2149", "STYM2149 Synth" or "STYM2149 Player".
const char* appFolderName();

// The places of an installed folder (`name`: "Languages", "Assets"), the first one first: on Windows, in the data
// folder chosen in the Inno Setup installer (Indus 04/11/2026 21:21), which it writes to the registry value
// HKLM\SOFTWARE\PRISM\<application folder>\DataDir, C:\ProgramData\<application folder> without it; on macOS,
// /Library/Application Support/<application folder>, then the bundle's Contents/Resources; on Linux, <application
// folder> in the XDG data folders, ~/.local/share first (install.sh), then /usr/local/share and /usr/share (more
// exactly: $XDG_DATA_HOME first when it is an absolute path, ~/.local/share otherwise, then each absolute folder of
// $XDG_DATA_DIRS, /usr/local/share:/usr/share when it is empty). Last, the folder next to the application (the
// archives without installer).
std::vector<juce::File> installedFolders(const char* name);

// Names the Assets folder for everything the program reads from it: the first of installedFolders("Assets")
// that holds the fonts (assets::present), else the first place, so that the message of a missing folder names it.
// Called by the processor's constructor and the command-line Player before anything is read; the environment
// variable STYM2149_ASSETS wins over it.
void findAssets();

}  // namespace stym::plugin
