// STYM2149 — the tests and tools of the build read the Assets folder that CMake assembles
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Linked only into the test programs and the tools (cmake/AssetsFolder.cmake, stym_dev_assets): never into a plugin or
// an application, which find the folder where their installer put it.
#include <string>
#include <string_view>

#include "stymassets/Assets.h"

namespace {
const bool kNamed = [] {
    const std::string_view dir = STYM_DEV_ASSETS_DIR;
    stym::assets::setFolder(std::filesystem::path(std::u8string(dir.begin(), dir.end())));
    return true;
}();
}  // namespace
