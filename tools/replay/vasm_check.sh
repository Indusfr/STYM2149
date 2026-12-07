#!/usr/bin/env bash
# Assembles the replay routine STYMREPL with vasm in Devpac mode, as a developer of a demo or a game would
# (Indus, 11/11/2026: what vasm -devpac assembles, Devpac assembles too), in each of the modes that
# tools/replay/build.cmake assembles with the GNU assembler. Fails on any error or warning of vasm; tells for each mode
# whether the binary is the same as the one in src/ymio/replay.
#   tools/replay/vasm_check.sh [path of vasmm68k_mot]
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
vasm="${1:-vasmm68k_mot}"
src="$root/src/ymio/replay/STYMREPL.S"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fail=0
# The thirty modes of build.cmake, POLY and RTG included (review 22/11/2026, R52: without them, every mode was
# assembled with the source's POLY 1 and RTG 1, and the STYP and STYF variants were never checked).
#            name      DIGIDRUM DMA YMMIX SMC POLY RTG
for mode in "STYMREPL 1 1 1 0 0 0" "STYMRYM 0 0 0 0 0 0" "STYMRDMA 0 1 0 0 0 0" "STYMRDRM 1 0 0 0 0 0" \
            "STYMRMIX 0 0 1 0 0 0" "STYMREPS 1 1 1 1 0 0" "STYMRYMS 0 0 0 1 0 0" "STYMRDMS 0 1 0 1 0 0" \
            "STYMRDRS 1 0 0 1 0 0" "STYMRMXS 0 0 1 1 0 0" \
            "STYPREPL 1 1 1 0 1 0" "STYPYM 0 0 0 0 1 0" "STYPDMA 0 1 0 0 1 0" "STYPDRM 1 0 0 0 1 0" \
            "STYPMIX 0 0 1 0 1 0" "STYPREPS 1 1 1 1 1 0" "STYPYMS 0 0 0 1 1 0" "STYPDMS 0 1 0 1 1 0" \
            "STYPDRS 1 0 0 1 1 0" "STYPMXS 0 0 1 1 1 0" \
            "STYFREPL 1 1 1 0 1 1" "STYFYM 0 0 0 0 1 1" "STYFDMA 0 1 0 0 1 1" "STYFDRM 1 0 0 0 1 1" \
            "STYFMIX 0 0 1 0 1 1" "STYFREPS 1 1 1 1 1 1" "STYFYMS 0 0 0 1 1 1" "STYFDMS 0 1 0 1 1 1" \
            "STYFDRS 1 0 0 1 1 1" "STYFMXS 0 0 1 1 1 1"; do
  read -r name drum dma ymmix smc poly rtg <<<"$mode"
  # The EQUs set as build.cmake sets them (MICROWIRE follows DMA).
  sed -E -e "s/^(DIGIDRUM[ \t]+equ[ \t]+)[01]/\1$drum/" -e "s/^(DMA[ \t]+equ[ \t]+)[01]/\1$dma/" \
         -e "s/^(YMMIX[ \t]+equ[ \t]+)[01]/\1$ymmix/" -e "s/^(SMC[ \t]+equ[ \t]+)[01]/\1$smc/" \
         -e "s/^(POLY[ \t]+equ[ \t]+)[01]/\1$poly/" -e "s/^(RTG[ \t]+equ[ \t]+)[01]/\1$rtg/" \
         -e "s/^(MICROWIRE[ \t]+equ[ \t]+)[01]/\1$dma/" "$src" | tr -d '\r' > "$tmp/$name.s"
  if ! "$vasm" -devpac -m68000 -Fbin -quiet -o "$tmp/$name.bin" "$tmp/$name.s" > "$tmp/$name.log" 2>&1 ||
     grep -qi "warning\|error" "$tmp/$name.log"; then
    echo "$name: vasm -devpac FAILED"
    cat "$tmp/$name.log"
    fail=1
    continue
  fi
  if cmp -s "$tmp/$name.bin" "$root/src/ymio/replay/$name.BIN"; then
    echo "$name: assembled, the same binary as the GNU assembler's"
  else
    echo "$name: assembled, $(stat -c %s "$tmp/$name.bin") bytes (the GNU assembler's: $(stat -c %s "$root/src/ymio/replay/$name.BIN"))"
  fi
done
exit $fail
