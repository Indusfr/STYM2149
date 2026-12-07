// STYM2149 — pluginui: texts and limits shared by the File menu and the tune playback (internal header)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Small helpers included by FileMenu.cpp, TunePlayback.cpp, PlayerRecord.cpp and PlayerCli.cpp (not installed with the
// public headers): the size limits of the files read, the names of the WAV formats, the texts of the alerts and the
// signatures of the maxYMiser files.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "gemui/Controls.h"
#include "plugincore/ProjectFiles.h"

namespace stym::pluginui::filetext {

// Maximum size of a STYM2149 file or a patch library read: a project with all 256 patterns created and its samples is a
// few MB.
inline constexpr size_t kMaxFileBytes = size_t(64) << 20;
// YM or SNDH dump: an SNDH fits in the memory of the machine (4 MB); an uncompressed YM6 of several minutes, with its
// digidrums, is a few MB.
inline constexpr size_t kMaxYmBytes = size_t(32) << 20;

// The last component of a path, after its last '/' or '\\' (either separator, whatever the system).
inline std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// Duration of an export ("1:05", "0:00.5" under one second).
inline std::string duration(double seconds) {
    char buf[32];
    if (seconds < 1) {
        std::snprintf(buf, sizeof buf, "0:00.%d", int(seconds * 10));
    } else {
        const int s = int(seconds + 0.5);
        std::snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
    }
    return buf;
}

// WAV dialogue: the names of the formats.
inline constexpr std::array<const char*, 3> kWavFormatNames = {"16-bit", "24-bit", "32-bit float"};

// A rate in Hz as the dialogues show it: "48 kHz", "44.1 kHz" (formatDecimal: a '.' whatever the C locale).
inline std::string kHz(uint32_t rate) {
    if (rate % 1000 == 0) return std::to_string(rate / 1000) + " kHz";
    return gemui::formatDecimal("%.1f kHz", rate / 1000.0);
}

// Kind of content of a STYM2149 file, in the alerts of Load and Play (by FileKind; a patch library is never a binary
// file).
inline constexpr std::array<const char*, plugin::kFileKinds> kHolds = {
    "This file holds a project.", "This file holds a pattern.", "This file holds a song.", "This file holds a drum kit.",
    "This file holds a patch library.", "This file holds a preset."};

// maxYMiser song and voiceset, by their signatures: "MYM0TRAK" at the start of a song (.mys), "MYM1INST" at offset
// 32 of a voiceset (.myv).
inline bool isMys(std::string_view b) { return b.substr(0, 8) == "MYM0TRAK"; }
inline bool isMyv(std::string_view b) { return b.size() >= 40 && b.substr(32, 8) == "MYM1INST"; }
// The other file of a maxYMiser pair, beside it: `stem` with .MYV, .myv or .Myv for a song, .MYS, .mys or .Mys for a
// voiceset, read by `read` (path -> optional bytes); its bytes and its path. (Once in the File menu, the Player's
// recorder and the command line; optimisation review, Indus 17/11/2026.)
template <class Read>
std::optional<std::pair<std::string, std::string>> maxYmPartner(const std::string& stem, bool song, Read&& read) {
    for (const char* ext : song ? std::array{".MYV", ".myv", ".Myv"} : std::array{".MYS", ".mys", ".Mys"})
        if (std::optional<std::string> b = read(stem + ext)) return std::pair{std::move(*b), stem + ext};
    return std::nullopt;
}

}  // namespace stym::pluginui::filetext
