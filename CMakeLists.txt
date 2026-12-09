# STYM2149
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
cmake_minimum_required(VERSION 3.22)
project(STYM2149 VERSION 0.9.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# The development tools and the tests are not part of this repository: these options stay OFF.
option(STYM_BUILD_TOOLS "Build the development tools (not in this repository)" OFF)
option(STYM_BUILD_TESTS "Build the tests (not in this repository)" OFF)
if((STYM_BUILD_TOOLS AND NOT EXISTS "${CMAKE_SOURCE_DIR}/tools/common") OR (STYM_BUILD_TESTS AND NOT EXISTS "${CMAKE_SOURCE_DIR}/tests"))
  message(FATAL_ERROR "The development tools and the tests are not part of this repository: leave STYM_BUILD_TOOLS and STYM_BUILD_TESTS OFF.")
endif()
option(STYM_BUILD_PLUGIN "Build the plugin (JUCE 8: VST3, AU, AAX, LV2, CLAP, Standalone)" OFF)

# 32-bit Windows: the programs see the 4 GB of address space a 64-bit Windows gives a 32-bit process,
# not 2 GB. The editor's tests draw it at 200 % on a 125 % display (images of tens of MB each), which ran out of room
# in 2 GB; the Standalone, the Player and the Synth get the same room for large projects and samples. On a DLL (the
# plugins) the flag is ignored: the host's own decides.
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  add_link_options(/LARGEADDRESSAWARE)
endif()

include(cmake/Warnings.cmake)
include(cmake/AtariAudio.cmake)
include(cmake/Lame.cmake)
include(cmake/Tempo.cmake)
include(cmake/Lua.cmake)
include(cmake/AssetsFolder.cmake)

add_subdirectory(src/assets)
add_subdirectory(src/ymcore)
add_subdirectory(src/ymengine)
add_subdirectory(src/ymio)
add_subdirectory(src/ymseq)
add_subdirectory(src/plugincore)
add_subdirectory(src/gemui)
add_subdirectory(src/pluginui)
if(STYM_BUILD_PLUGIN)
  include(cmake/Juce.cmake)
  add_subdirectory(src/plugin)
endif()
if(STYM_BUILD_TOOLS OR STYM_BUILD_TESTS)
  add_subdirectory(tools/common)
  add_subdirectory(tools/gemshot)  # scenes shared with the visual regression test
endif()
if(STYM_BUILD_TOOLS)
  add_subdirectory(tools/ym2wav)
  add_subdirectory(tools/ymbench)
  add_subdirectory(tools/ymimport)
  add_subdirectory(tools/mymimport)
  add_subdirectory(tools/ttrakimport)
  add_subdirectory(tools/arkosimport)
  add_subdirectory(tools/demosong)
endif()
if(STYM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
