# The Assets folder (Indus 20/11/2026: « Fichiers seulement », "files only"): the files the programs read at
# run time instead of carrying them in their binaries. CMake assembles it in the build directory, STYM_ASSETS_DIR:
#   fonts/, icons/, factory/             the folders of assets/ as they are (assets/README.md); infodemo/ is compiled
#                                        into the programs instead (stym_embed_files, Indus 20/11/2026 21:28)
#   icons/app/                           the 32 × 32 application icons of packaging/icon
#   demos/                               the demo songs, src/plugincore/demos (cmake/DemoSongs.cmake)
#   sc68/                                the replays of sc68, third_party/sc68/Replay (cmake/Sc68Replays.cmake)
#   stymrepl/                            the STYMREPL binaries, src/ymio/replay (cmake/Stymrepl.cmake)
#   controllers/<id>/                    the factory controllers, src/plugincore/controllers (cmake/Controllers.cmake)
# The installers, archives and packages copy this folder as Assets next to Languages (packaging/), and on macOS each
# bundle carries it in Contents/Resources/Assets (src/plugin/CMakeLists.txt). The tests and tools of the build read
# it through stym_dev_assets(<target>).
set(STYM_ASSETS_DIR "${CMAKE_BINARY_DIR}/Assets" CACHE INTERNAL "Assets folder assembled by the build")

# Copies <source> to <relative> in the Assets folder (again whenever <source> changes).
function(stym_asset_copy relative source)
  configure_file("${source}" "${STYM_ASSETS_DIR}/${relative}" COPYONLY)
endfunction()

# Appends to <out> the C++ definition « const ::stym::ymio::AssetFile <cname>{"<relative>"}; » and copies <source>
# there: the program reads the file from the Assets folder at its first use (ymio/AssetFile.h).
function(stym_asset_ref out cname relative source)
  stym_asset_copy("${relative}" "${source}")
  set(${out} "${${out}}const ::stym::ymio::AssetFile ${cname}{\"${relative}\"};\n" PARENT_SCOPE)
endfunction()

# Writes <output>, a C++ source that holds each of <files> (paths relative to assets/) as bytes: « extern const
# ::std::span<const uint8_t> <cname>; » for each, <cname> the file's name in CamelCase after <prefix>. For the data
# kept in the programs (Indus, 20/11/2026 21:28: the Information demo's); written again when a file changes.
function(stym_embed_files output namespace prefix)
  set(text "// Written by cmake/AssetsFolder.cmake (stym_embed_files) from assets/: do not edit.\n#include <cstdint>\n#include <span>\n\nnamespace ${namespace} {\n")
  foreach(rel IN LISTS ARGN)
    set(src "${PROJECT_SOURCE_DIR}/assets/${rel}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}")
    get_filename_component(stem "${rel}" NAME_WE)
    get_filename_component(ext "${rel}" EXT)
    string(SUBSTRING "${stem}" 0 1 first)
    string(TOUPPER "${first}" first)
    string(SUBSTRING "${stem}" 1 -1 rest)
    string(REPLACE "." "" ext "${ext}")
    string(SUBSTRING "${ext}" 0 1 e1)
    string(TOUPPER "${e1}" e1)
    string(SUBSTRING "${ext}" 1 -1 e2)
    set(cname "${prefix}${first}${rest}${e1}${e2}")
    file(READ "${src}" hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    string(REPEAT "0x..," 32 line)
    string(REGEX REPLACE "(${line})" "\\1\n" bytes "${bytes}")
    string(APPEND text "\nconst uint8_t ${cname}Bytes[] = {\n${bytes}\n};\nextern const std::span<const uint8_t> ${cname}{${cname}Bytes};\n")
  endforeach()
  string(APPEND text "\n}  // namespace ${namespace}\n")
  file(CONFIGURE OUTPUT "${output}" CONTENT "${text}" @ONLY)
endfunction()

# The tests and tools of the build read the Assets folder of the build (unless STYM2149_ASSETS names another).
function(stym_dev_assets target)
  target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/src/assets/dev/DevAssets.cpp")
  target_compile_definitions(${target} PRIVATE STYM_DEV_ASSETS_DIR="${STYM_ASSETS_DIR}")
  target_link_libraries(${target} PRIVATE stym_assets)
endfunction()

# The folders of assets/ that the programs read as they are.
file(GLOB_RECURSE _asset_files LIST_DIRECTORIES false RELATIVE "${PROJECT_SOURCE_DIR}/assets" CONFIGURE_DEPENDS
     "${PROJECT_SOURCE_DIR}/assets/*")
foreach(_rel IN LISTS _asset_files)
  if(NOT _rel STREQUAL "README.md" AND NOT _rel MATCHES "^infodemo/")
    stym_asset_copy("${_rel}" "${PROJECT_SOURCE_DIR}/assets/${_rel}")
  endif()
endforeach()
foreach(_app STYM2149 STYM2149Synth STYM2149Player)
  stym_asset_copy("icons/app/${_app}-32.png" "${PROJECT_SOURCE_DIR}/packaging/icon/${_app}-32.png")
endforeach()
unset(_asset_files)
unset(_app)
