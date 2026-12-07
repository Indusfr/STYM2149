// STYM2149 — plugin: the STYM2149 Player on the command line
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
// Entry point shared by the command-line executable (PlayerCliApp.cpp) and "STYM2149 Player --play ..." on Linux and
// macOS (StandaloneApp.cpp); the work is in pluginui::cli, this file only supplies JUCE's audio device, file access and
// terminal.
#pragma once
#include <string>
#include <vector>

namespace stym::plugin {

// Runs pluginui::cli with JUCE's audio output, files and the terminal; the exit status. Needs a MessageManager (a
// ScopedJuceInitialiser_GUI, or the application's). Ctrl+C stops it.
// Message thread (the main thread). `args`: the arguments without the program name; `program`: the name shown in the
// usage text; `version`: the version printed by --version.
int runPlayerCli(const std::vector<std::string>& args, const std::string& program, const std::string& version);

}  // namespace stym::plugin
