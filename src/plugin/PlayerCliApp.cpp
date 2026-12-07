// STYM2149 — plugin: stym2149-player-cli, the STYM2149 Player without its window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// A console program on every system: on Windows the STYM2149 Player is a windowed program, which has no terminal to
// write to, so the command line has its own executable there (Indus, 15/11/2026 20:42, 👍 on the proposal); on Linux
// and macOS, "STYM2149 Player" --play does the same (StandaloneApp).
#include <juce_events/juce_events.h>

#include <string>
#include <vector>

#include "PlayerCliMain.h"

int main(int argc, char* argv[]) {
    const juce::ScopedJuceInitialiser_GUI juce;
    std::vector<std::string> args;
#if JUCE_WINDOWS
    // The arguments in UTF-8, whatever the console's code page.
    for (const juce::String& a : juce::JUCEApplicationBase::getCommandLineParameterArray()) args.push_back(a.toStdString());
    (void)argc;
    (void)argv;
#else
    for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
#endif
    if (args.empty()) args.emplace_back("--help");
    return stym::plugin::runPlayerCli(args, "stym2149-player-cli", STYM_CLI_VERSION);
}
