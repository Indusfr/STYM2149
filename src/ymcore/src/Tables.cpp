// STYM2149 — ymcore
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Tables of AtariAudio 1.26 (ym2149_tables.h, © 2026 Arnaud Carré, MIT licence): envelope shapes
// and mixing table measured by Paulo Simoes on an Atari ST, interpolated to 32×32×32 by A. Carré.
// The original file is included as is from third_party/AtariAudio/src.
//
// The circuit model of the mix: David Savinkoff's, as Hatari computes it (sound.c,
// YM2149_BuildModelVolumeTable, Hatari main branch consulted on 15/11/2026, GPL v2 or later), its constants and its
// formula. Each output pin of the YM is a pull-up resistance set by its 5-bit level, the three in parallel into the
// 1 kΩ resistor of the ST board: Vout = MaxVol × WARP / (1 + 1 / (g[a] + g[b] + g[c])), the conductances g relative to
// 1 kΩ, a step of the fourth root of two (1.19) between levels, WARP 5/3 (measured as 1.65932).
#include <array>
#include <cstddef>
#include <cstdint>
#include "ymcore/Ym2149.h"

namespace stym::ymcore::tables {
namespace atariaudio {
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-const-variable"
#endif
#include "ym2149_tables.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
}  // namespace atariaudio

const uint8_t (&kEnvData)[10 * 128] = atariaudio::s_envData;
const uint16_t (&kMixTable)[32 * 32 * 32] = atariaudio::s_ym2149RecordedMixTable;

namespace {
// Hatari's model, 0..65535 as Hatari builds it, then scaled to the full level of the measured table.
// Built in place in static storage: the 320 KB of the former locals no longer sit on the stack of the first thread
// that asks for the table, a host's worker or audio thread among them (review 22/11/2026, R38).
struct ModelTable {
    std::array<uint16_t, 32 * 32 * 32> v{};
    ModelTable() noexcept {
        constexpr double kMaxVol = 65535.0;
        constexpr double kFourth2 = 1.19;
        constexpr double kWarp = 1.666666666666666667;
        std::array<double, 32> g{};
        double conductance = 2.0 / 3.0 / (1.0 - 1.0 / kWarp) - 2.0 / 3.0;  // 1.0
        for (int i = 31; i >= 1; --i) {
            g[std::size_t(i)] = conductance / 2.0;
            conductance = 1.0 / (1.0 - 1.0 / kFourth2 / (1.0 / conductance + 1.0)) - 1.0;
        }
        g[0] = 1.0e-8;  // no division by zero
        const auto raw = [&](std::size_t lv) {
            return kMaxVol * kWarp / (1.0 + 1.0 / (g[lv & 31] + g[(lv >> 5) & 31] + g[(lv >> 10) & 31]));
        };
        const double scale = double(kMixTable[v.size() - 1]) / raw(v.size() - 1);
        for (std::size_t lv = 0; lv < v.size(); ++lv) v[lv] = uint16_t(raw(lv) * scale + 0.5);
    }
};
}  // namespace

const uint16_t* mixTable(MixModel model) noexcept {
    if (model == MixModel::Measured) return kMixTable;
    static const ModelTable table;
    return table.v.data();
}
}  // namespace stym::ymcore::tables
