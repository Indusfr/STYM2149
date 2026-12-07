// STYM2149 — DemoSongs: the six demo songs, read from their embedded .stym files; see DemoSongs.h
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
// The songs themselves (src/plugincore/demos) are licensed CC BY-NC-SA 4.0 (docs/demos/LICENSE.md).
#include "plugincore/DemoSongs.h"

#include <string_view>

#include "plugincore/ProjectFiles.h"

namespace stym::plugin {

const char* demoSongTitle(DemoSong which) noexcept {
    switch (which) {
    case DemoSong::NeonTide: return "Neon Tide";
    case DemoSong::RedQuartz: return "Red Quartz";
    case DemoSong::PulseEngine: return "Pulse Engine";
    case DemoSong::BinaryStar: return "Binary Star";
    case DemoSong::JadeLancer: return "Jade Lancer";
    default: return "Frost Moon";
    }
}

const char* demoSongFileName(DemoSong which) noexcept {
    switch (which) {
    case DemoSong::NeonTide: return "Neon_Tide";
    case DemoSong::RedQuartz: return "Red_Quartz";
    case DemoSong::PulseEngine: return "Pulse_Engine";
    case DemoSong::BinaryStar: return "Binary_Star";
    case DemoSong::JadeLancer: return "Jade_Lancer";
    default: return "Frost_Moon";
    }
}

// Message thread (File > Demo songs, the Information box): parses the embedded .stym file; allocates.
std::unique_ptr<DemoProject> demoSong(DemoSong which) {
    auto p = std::make_unique<DemoProject>();
    p->title = demoSongTitle(which);
    p->fileName = demoSongFileName(which);
    const std::span<const uint8_t> file = demoSongFile(which);
    // Read straight into the heap. A NativeRead holds a whole project (hundreds of KB): on a thread's stack it
    // could overflow it.
    const std::unique_ptr<NativeRead> r = readNativeFileOnHeap({reinterpret_cast<const char*>(file.data()), file.size()});
    p->ok = r->ok && r->kind == FileKind::Project;
    if (p->ok) {
        p->values = r->values;
        p->extras = r->extras;
    } else {
        p->values = defaultValues();
    }
    return p;
}

}  // namespace stym::plugin
