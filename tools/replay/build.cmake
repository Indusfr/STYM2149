# Assembles the replay routine STYMREPL: cmake -P tools/replay/build.cmake
# Needs the GNU 68000 assembler (m68k-linux-gnu-as and m68k-linux-gnu-objcopy, Debian/Ubuntu package
# binutils-m68k-linux-gnu); writes the five modes of the routine into src/ymio/replay and the stamp
# STYMREPL.S.sha256 that cmake/Stymrepl.cmake checks. One source: the modes are its DIGIDRUM, DMA and YMMIX EQUs,
# set here for each binary (Indus, 11/11/2026).
#   STYMREPL.BIN  the whole routine (STE)
#   STYMRYM.BIN   without the Digidrum track and without the sample tracks (ST and STE)
#   STYMRDMA.BIN  without the Digidrum track, the sample tracks for the DMA (STE)
#   STYMRDRM.BIN  without the sample tracks (ST and STE)
#   STYMRMIX.BIN  the sample tracks mixed for the YM alone, Sample Mix YM (ST and STE)
# and the same five with self-modifying code, for the 68000 alone (SMC 1: an ST or an STE, not a TT or a Falcon;
# Indus, 11/11/2026): STYMREPS, STYMRYMS, STYMRDMS, STYMRDRS, STYMRMXS. And the ten with POLY (the channels'
# tracks with a length of their own; Indus, 16/11/2026: left out when the Songs have none, to save cycles):
# STYPREPL, STYPYM, STYPDMA, STYPDRM, STYPMIX, STYPREPS, STYPYMS, STYPDMS, STYPDRS, STYPMXS. And the ten with POLY
# and the effects of the notes, RTG first (Indus' card of 16/11/2026: left out when the Songs have none, to
# keep the others within their ceilings): STYFREPL, STYFYM, STYFDMA, STYFDRM, STYFMIX, STYFREPS to STYFMXS.
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(dir "${root}/src/ymio/replay")
find_program(AS NAMES m68k-linux-gnu-as m68k-elf-as m68k-atari-mint-as REQUIRED)
find_program(OBJCOPY NAMES m68k-linux-gnu-objcopy m68k-elf-objcopy m68k-atari-mint-objcopy REQUIRED)
# (a label left out of a mode by its IFNE assembles as an external symbol at address 0: refused below)
find_program(NM NAMES m68k-linux-gnu-nm m68k-elf-nm m68k-atari-mint-nm)
set(tmp "${CMAKE_CURRENT_BINARY_DIR}")
if(NOT tmp OR tmp STREQUAL root)
  set(tmp "${dir}")
endif()
file(READ "${dir}/STYMREPL.S" src)
string(REPLACE "\r\n" "\n" src "${src}")
foreach(mode "STYMREPL 1 1 1 0 0" "STYMRYM 0 0 0 0 0" "STYMRDMA 0 1 0 0 0" "STYMRDRM 1 0 0 0 0" "STYMRMIX 0 0 1 0 0"
             "STYMREPS 1 1 1 1 0" "STYMRYMS 0 0 0 1 0" "STYMRDMS 0 1 0 1 0" "STYMRDRS 1 0 0 1 0" "STYMRMXS 0 0 1 1 0"
             "STYPREPL 1 1 1 0 1" "STYPYM 0 0 0 0 1" "STYPDMA 0 1 0 0 1" "STYPDRM 1 0 0 0 1" "STYPMIX 0 0 1 0 1"
             "STYPREPS 1 1 1 1 1" "STYPYMS 0 0 0 1 1" "STYPDMS 0 1 0 1 1" "STYPDRS 1 0 0 1 1" "STYPMXS 0 0 1 1 1"
             "STYFREPL 1 1 1 0 1 1" "STYFYM 0 0 0 0 1 1" "STYFDMA 0 1 0 0 1 1" "STYFDRM 1 0 0 0 1 1" "STYFMIX 0 0 1 0 1 1"
             "STYFREPS 1 1 1 1 1 1" "STYFYMS 0 0 0 1 1 1" "STYFDMS 0 1 0 1 1 1" "STYFDRS 1 0 0 1 1 1" "STYFMXS 0 0 1 1 1 1")
  separate_arguments(mode)
  list(GET mode 0 name)
  list(GET mode 1 drum)
  list(GET mode 2 dma)
  list(GET mode 3 ymmix)
  list(GET mode 4 smc)
  list(GET mode 5 poly)
  set(fx 0)
  list(LENGTH mode n)
  if(n GREATER 6)
    list(GET mode 6 fx)
  endif()
  string(REGEX REPLACE "\nDIGIDRUM([ \t]+)equ([ \t]+)[01]" "\nDIGIDRUM\\1equ\\2${drum}" text "${src}")
  string(REGEX REPLACE "\nDMA([ \t]+)equ([ \t]+)[01]" "\nDMA\\1equ\\2${dma}" text "${text}")
  string(REGEX REPLACE "\nYMMIX([ \t]+)equ([ \t]+)[01]" "\nYMMIX\\1equ\\2${ymmix}" text "${text}")
  string(REGEX REPLACE "\nSMC([ \t]+)equ([ \t]+)[01]" "\nSMC\\1equ\\2${smc}" text "${text}")
  string(REGEX REPLACE "\nPOLY([ \t]+)equ([ \t]+)[01]" "\nPOLY\\1equ\\2${poly}" text "${text}")
  string(REGEX REPLACE "\nRTG([ \t]+)equ([ \t]+)[01]" "\nRTG\\1equ\\2${fx}" text "${text}")
  # (the bass and treble of the STE: with the DMA tracks, no use to a replay for the ST)
  string(REGEX REPLACE "\nMICROWIRE([ \t]+)equ([ \t]+)[01]" "\nMICROWIRE\\1equ\\2${dma}" text "${text}")
  set(one "${tmp}/stymrepl_${name}.s")
  set(obj "${tmp}/stymrepl_${name}.o")
  file(WRITE "${one}" "${text}")
  execute_process(COMMAND "${AS}" --mri -m68000 -o "${obj}" "${one}" RESULT_VARIABLE rc)
  if(rc)
    message(FATAL_ERROR "STYMREPL.S does not assemble (${name}: DIGIDRUM ${drum}, DMA ${dma}, YMMIX ${ymmix}, SMC ${smc}, POLY ${poly}, FX ${fx})")
  endif()
  if(NM)
    execute_process(COMMAND "${NM}" -u "${obj}" OUTPUT_VARIABLE undef)
    string(STRIP "${undef}" undef)
    if(undef)
      message(FATAL_ERROR "STYMREPL.S: undefined in ${name}: ${undef}")
    endif()
  endif()
  execute_process(COMMAND "${OBJCOPY}" -O binary "${obj}" "${dir}/${name}.BIN" RESULT_VARIABLE rc)
  file(REMOVE "${obj}" "${one}")
  if(rc)
    message(FATAL_ERROR "objcopy failed")
  endif()
  file(SIZE "${dir}/${name}.BIN" size)
  message(STATUS "${name}.BIN: ${size} bytes")
endforeach()
string(SHA256 hash "${src}")
file(WRITE "${dir}/STYMREPL.S.sha256" "${hash}\n")
