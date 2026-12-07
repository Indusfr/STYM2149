// STYM2149 — pluginui: the size of the editor's desktop (DeskSize.h)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/DeskSize.h"

#include <charconv>
#include <string>
#include <string_view>
#include <system_error>

namespace stym::pluginui {

namespace {
// A whole number of the preference within [lo, hi]; anything else, the default.
int prefCount(const Host& host, std::string_view key, int fallback, int lo, int hi) {
    const std::string v = host.preference(key, "");
    int n = 0;
    const auto [end, ec] = std::from_chars(v.data(), v.data() + v.size(), n);
    return ec == std::errc() && end == v.data() + v.size() && n >= lo && n <= hi ? n : fallback;
}
}  // namespace

int DeskSize::preferredColumns(const Host& host) {
    return prefCount(host, "desktopColumns", kDefaultColumns, kMinColumns, kMaxColumns);
}

int DeskSize::preferredRows(const Host& host) { return prefCount(host, "desktopRows", kDefaultRows, kMinRows, kMaxRows); }

}  // namespace stym::pluginui
