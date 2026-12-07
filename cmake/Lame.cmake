# LAME 3.100 (third_party/lame, LGPL 2 or later; libmp3lame and include/lame.h unmodified, configured by
# third_party/lame/stym/config.h, see PROVENANCE.md): MP3 encoder of the YM Player's export, linked into ymio.
set(STYM_LAME_DIR "${CMAKE_SOURCE_DIR}/third_party/lame")
add_library(stym_lame STATIC
  "${STYM_LAME_DIR}/libmp3lame/VbrTag.c"
  "${STYM_LAME_DIR}/libmp3lame/bitstream.c"
  "${STYM_LAME_DIR}/libmp3lame/encoder.c"
  "${STYM_LAME_DIR}/libmp3lame/fft.c"
  "${STYM_LAME_DIR}/libmp3lame/gain_analysis.c"
  "${STYM_LAME_DIR}/libmp3lame/id3tag.c"
  "${STYM_LAME_DIR}/libmp3lame/lame.c"
  "${STYM_LAME_DIR}/libmp3lame/newmdct.c"
  "${STYM_LAME_DIR}/libmp3lame/presets.c"
  "${STYM_LAME_DIR}/libmp3lame/psymodel.c"
  "${STYM_LAME_DIR}/libmp3lame/quantize.c"
  "${STYM_LAME_DIR}/libmp3lame/quantize_pvt.c"
  "${STYM_LAME_DIR}/libmp3lame/reservoir.c"
  "${STYM_LAME_DIR}/libmp3lame/set_get.c"
  "${STYM_LAME_DIR}/libmp3lame/tables.c"
  "${STYM_LAME_DIR}/libmp3lame/takehiro.c"
  "${STYM_LAME_DIR}/libmp3lame/util.c"
  "${STYM_LAME_DIR}/libmp3lame/vbrquantize.c"
  "${STYM_LAME_DIR}/libmp3lame/version.c")
target_include_directories(stym_lame SYSTEM PUBLIC "${STYM_LAME_DIR}/include")
target_include_directories(stym_lame PRIVATE "${STYM_LAME_DIR}/stym" "${STYM_LAME_DIR}/libmp3lame")
target_compile_definitions(stym_lame PRIVATE HAVE_CONFIG_H NDEBUG)
if(MSVC)
  target_compile_options(stym_lame PRIVATE /W0)
  target_compile_definitions(stym_lame PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  # LAME shifts negative values left (VbrTag.c, SHIFT_IN_BITS_VALUE: -1 << n), defined by the compilers it targets but
  # undefined in C: left out of the sanitizer jobs' UBSan check, without changing LAME's sources.
  target_compile_options(stym_lame PRIVATE -w -fno-sanitize=shift)
endif()
if(UNIX)
  target_link_libraries(stym_lame PRIVATE m)
endif()
set_target_properties(stym_lame PROPERTIES POSITION_INDEPENDENT_CODE ON)
