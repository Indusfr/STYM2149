// STYM2149 — ymio: a small 68000 assembler for STYMREPL.S
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. AGPLv3.
//
// Assembles the source of the replay routine (src/ymio/replay/STYMREPL.S) into a flat binary, as
// m68k-linux-gnu-as --mri -m68000 followed by objcopy -O binary does, to the byte (the test assembles the thirty
// variants and compares them with the binaries of the repository): so that the Replay BIN export can assemble a
// routine with only the parts a module needs, its EQUs set to 0 for the others (Indus' card of 17/12/2026 10:53,
// Paris: « Maintenant, dans la 0.9.0 »).
//
// What it reads is the subset of the Motorola syntax that STYMREPL.S uses: one statement a line, labels ending with
// a colon at the start of the line, NAME equ expr, ifne/ifeq/else/endc, rept/endr, dc.b/dc.w/dc.l, ds.b, even;
// comments after ';' (or a line starting with '*'); the 68000's instructions and addressing modes; expressions of
// numbers (decimal, $hex, %binary), symbols, unary - and ~, and the binary operators of GNU as with its precedence
// (* / % << >> above | & ^ above + -). As GNU as does, an unsized branch takes the short form where it reaches, a
// displacement of 0 from an address register becomes (An), an unsized absolute address within 16 bits takes the
// short form, an immediate of 1 to 8 added or subtracted becomes ADDQ/SUBQ, MOVE.L of -128 to 127 to a data
// register MOVEQ, an immediate source of CMP/AND/OR/EOR (to anything else than an address register) the
// immediate instruction, and DC.W/DC.L and instructions are aligned on an even address.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace stym::ymio {

struct Asm68kResult {
    std::vector<uint8_t> bytes;  // the binary; empty on error
    std::string error;           // why nothing was assembled ("line 12: ..."), empty on success
};

// `equs`: values given to some of the source's EQUs in place of theirs (their first definition, the way
// tools/replay/build.cmake rewrites them); a name the source does not define is an error. Pure function.
Asm68kResult assemble68k(std::string_view source, std::span<const std::pair<std::string, int32_t>> equs = {});

}  // namespace stym::ymio
