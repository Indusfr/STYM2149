# STYM2149 — macOS cross-compilation from Linux with osxcross (WSL runner, compile only).
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#
# osxcross (https://github.com/tpoechtrager/osxcross, commit 8d45794 on the runner) built in OSXCROSS_ROOT (default /opt/osxcross), with the
# macOS SDK extracted from Xcode and compiler-rt for macOS installed in clang (__isPlatformVersionAtLeast, used by
# @available). The SDK is never part of the repository (Xcode's licence).
# The binaries are not run: no tests, auval, pluginval nor clap-validator; those stay on a real Mac (macos.yml).
#
#   cmake --preset macos-cross     (CMakePresets.json)

set(CMAKE_SYSTEM_NAME Darwin)

if(NOT OSXCROSS_ROOT)
  if(DEFINED ENV{OSXCROSS_ROOT})
    set(OSXCROSS_ROOT "$ENV{OSXCROSS_ROOT}")
  else()
    set(OSXCROSS_ROOT /opt/osxcross)
  endif()
endif()
set(OSXCROSS_ROOT "${OSXCROSS_ROOT}" CACHE PATH "osxcross installation (TARGET_DIR of its build.sh)")
# try_compile projects read the toolchain again: they get the same root.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES OSXCROSS_ROOT)

# The tool prefix, x86_64-apple-darwin<N>, from the installed ar (the Darwin version follows the SDK: 23 for 14.x).
file(GLOB _osxcross_ar "${OSXCROSS_ROOT}/bin/x86_64-apple-darwin*-ar")
list(LENGTH _osxcross_ar _n)
if(NOT _n EQUAL 1)
  message(FATAL_ERROR "osxcross: x86_64-apple-darwin*-ar not found (or found ${_n} times) in ${OSXCROSS_ROOT}/bin")
endif()
string(REGEX REPLACE "-ar$" "" _osxcross_prefix "${_osxcross_ar}")

file(GLOB _osxcross_sdk LIST_DIRECTORIES TRUE "${OSXCROSS_ROOT}/SDK/MacOSX*.sdk")
list(SORT _osxcross_sdk COMPARE NATURAL ORDER DESCENDING)
list(GET _osxcross_sdk 0 _osxcross_sdk)
if(NOT IS_DIRECTORY "${_osxcross_sdk}")
  message(FATAL_ERROR "osxcross: no MacOSX*.sdk in ${OSXCROSS_ROOT}/SDK")
endif()

# The wrappers of osxcross (o64-clang, o64-clang++) set the SDK, ld64 and the libc++ of the SDK; -arch given by
# CMAKE_OSX_ARCHITECTURES overrides their default x86_64, two -arch make a universal binary (lipo of osxcross).
set(CMAKE_C_COMPILER "${OSXCROSS_ROOT}/bin/o64-clang")
set(CMAKE_CXX_COMPILER "${OSXCROSS_ROOT}/bin/o64-clang++")
set(CMAKE_OBJC_COMPILER "${OSXCROSS_ROOT}/bin/o64-clang")
set(CMAKE_OBJCXX_COMPILER "${OSXCROSS_ROOT}/bin/o64-clang++")
set(CMAKE_AR "${_osxcross_prefix}-ar" CACHE FILEPATH "")
set(CMAKE_RANLIB "${_osxcross_prefix}-ranlib" CACHE FILEPATH "")
set(CMAKE_LIPO "${_osxcross_prefix}-lipo" CACHE FILEPATH "")
set(CMAKE_INSTALL_NAME_TOOL "${_osxcross_prefix}-install_name_tool" CACHE FILEPATH "")
set(CMAKE_OSX_SYSROOT "${_osxcross_sdk}" CACHE PATH "")

set(CMAKE_FIND_ROOT_PATH "${_osxcross_sdk}" "${OSXCROSS_ROOT}/macports/pkgs/opt/local")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
