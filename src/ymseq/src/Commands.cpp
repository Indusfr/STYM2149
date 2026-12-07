// STYM2149 — ymseq: effect commands of the CMD row (text of the cells)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymseq/Commands.h"

#include <array>

namespace stym::ymseq {

std::string_view cmdTag(ymengine::SeqCmd k) noexcept {
    static constexpr std::array<std::string_view, ymengine::kSeqCmds> kTags = {
        "",    "ARP", "TIK", "RST", "SYN", "BPM", "VIB", "VSL", "PSL", "DLY",
        "CUT", "BSL", "NSL", "SHP", "OFS", "FIN", "LFO", "MOD", "ARP", "VGL", "BCV", "NCV", "FX",  "SND", "FXS", "SNS", "DCH",
        "BAS", "TRE", "MVL", "LVL", "RVL", "MIX", "SDP", "TMB", "STR", "VMD"};
    // A command added without its tag left an empty cell (Strum): every command after None has one.
    static_assert(
        [] {
            for (size_t i = 1; i < kTags.size(); ++i)
                if (kTags[i].empty()) return false;
            return true;
        }(),
        "a tag for each sequencer command");
    return kTags[size_t(k)];
}

std::string cmdCellText(const ymengine::SeqLane& l, int s) {
    std::string_view tag = "-";
    for (int k = 1; k < ymengine::kSeqCmds; ++k) {
        const auto kind = ymengine::SeqCmd(k);  // a slide's curve goes with its slide
        if (!ymengine::seqCmdInBox(kind) || ymengine::seqCmdCurve(kind) || !l.cmdAt(kind, s)) continue;
        if (tag != "-") return "MUL";
        tag = cmdTag(ymengine::SeqCmd(k));
    }
    return std::string(tag);
}

}  // namespace stym::ymseq
