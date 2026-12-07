// STYM2149 — assets: the files the programs read at run time instead of carrying them in their binaries
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 20/11/2026: « pour les assets, il n'est pas nécessaire de les compiler. Ils peuvent être récupérés directement
// depuis les fichiers [...] C'est par exemple ce que fait Arturia » ("the assets need not be compiled: they can be read
// straight from the files, as Arturia does"), then « Fichiers seulement » ("files only"): the fonts, the icons, the demo
// songs, the replays of sc68, the STYMREPL binaries, the factory sounds and controllers and the pictures of the
// Information demo live in an Assets folder installed with the program, which reads them when it needs them. No copy
// is compiled in: without the folder the interface says which folder is missing.
//
// The host names the folder (setFolder) before anything is read: the plugins and applications look for it where the
// installer puts the Languages folder (PluginEditor.cpp, installedDataFolders); the environment variable
// STYM2149_ASSETS, when set, wins over it. The tests and tools of the build read the Assets folder that CMake assembles
// in the build directory (cmake/AssetsFolder.cmake).
#pragma once
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace stym::assets {

// The folder of the assets: STYM2149_ASSETS when it names a folder, else the one given to setFolder (empty: none).
std::filesystem::path folder();
// Names the folder (the host, at its start; the first call that finds a folder wins over the later ones, unless
// `replace`). An empty path is ignored.
void setFolder(const std::filesystem::path& dir, bool replace = false);
// Whether the folder exists and holds the fonts of the interface (the first files every program needs).
bool present();

// The bytes of a file of the folder, by its path relative to it ("fonts/gem-8x16.bdf"), read at the first call and
// kept for the program's life (thread-safe; the span stays valid). Empty when the file is missing or unreadable.
std::span<const uint8_t> file(std::string_view relative) noexcept;
// The same, as text (UTF-8, CR LF turned into LF).
std::string text(std::string_view relative);
// The names of the files of a sub-folder ("controllers"), sorted, without their folder; with `dirs`, its folders.
std::vector<std::string> list(std::string_view relative, bool dirs = false);

// Picture of a PNG file (8-bit grey, grey + alpha, RGB or RGBA, or indexed with 1 to 8 bits, without interlacing):
// RGBA bytes, row after row. Empty (w = h = 0) when the file is not such a PNG.
struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    std::vector<uint8_t> index;  // an indexed PNG's palette index of each pixel, row after row (empty otherwise)
    uint32_t at(int x, int y) const noexcept {  // 0xRRGGBBAA
        const uint8_t* p = &rgba[size_t((y * w + x) * 4)];
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    }
};
Picture decodePng(std::span<const uint8_t> bytes);
Picture png(std::string_view relative);

}  // namespace stym::assets
