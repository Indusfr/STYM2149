// STYM2149 — ymio: a file of the Assets folder named by the code
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The demo songs, the replays of sc68, the STYMREPL binaries and the factory controllers were embedded deflated in
// the binaries; they are now files of the Assets folder (stymassets/Assets.h), read at their first use and
// kept. cmake/AssetsFolder.cmake (stym_asset_ref) writes one static instance per file.
#pragma once
#include <cstdint>
#include <span>

#include "stymassets/Assets.h"

namespace stym::ymio {

struct AssetFile {
    const char* path;  // relative to the Assets folder: "stymrepl/STYMREPL.BIN"

    // The bytes of the file (empty when the folder or the file is missing).
    std::span<const uint8_t> data() const noexcept { return assets::file(path); }
};

}  // namespace stym::ymio
