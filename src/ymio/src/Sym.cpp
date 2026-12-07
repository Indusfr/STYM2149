// STYM2149 — ymio: the 'SYM' file of a Multi-PSG Song for STYMREPL's MIDI sync
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. The .SYR format and STYMREPL are under the MIT licence; the rest of
// STYM2149 under AGPLv3 (voir LICENSE).
#include "ymio/Syr.h"

namespace stym::ymio {

// The 8-byte header and the table of module offsets (Syr.h), then each module at an even offset.
std::vector<uint8_t> writeSym(std::span<const std::vector<uint8_t>> modules, int psgs, int first, int psg) {
    std::vector<uint8_t> o = {'S', 'Y', 'M', kSymVersion, uint8_t(psg), uint8_t(psgs), uint8_t(first),
                              uint8_t(modules.size())};
    const size_t table = o.size();
    o.resize(table + 4 * modules.size());
    for (size_t k = 0; k < modules.size(); ++k) {
        if (o.size() & 1) o.push_back(0);  // the 68000 reads the module by words
        const uint32_t at = uint32_t(o.size());
        for (int b = 0; b < 4; ++b) o[table + 4 * k + size_t(b)] = uint8_t(at >> (24 - 8 * b));
        o.insert(o.end(), modules[k].begin(), modules[k].end());
    }
    if (o.size() & 1) o.push_back(0);
    return o;
}

// Looks the PSG up in the table (first PSG to first + n - 1): the module runs from its offset to the end of the file
// (the modules after it included); an offset outside the file gives none.
std::span<const uint8_t> symModule(std::span<const uint8_t> f, int psg) noexcept {
    if (f.size() >= 4 && f[0] == 'S' && f[1] == 'Y' && f[2] == 'R') return f;
    if (!isSym(f)) return {};
    const int k = (psg < 0 ? int(f[4]) : psg) - int(f[6]);
    if (k < 0 || k >= int(f[7]) || kSymHeaderSize + 4 * size_t(k) + 4 > f.size()) return {};
    const size_t at = syrU32(f, kSymHeaderSize + 4 * size_t(k));
    return at < f.size() ? f.subspan(at) : std::span<const uint8_t>();
}

}  // namespace stym::ymio
