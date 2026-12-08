# STYM2149 plugin: formats per system (VST2 everywhere), identity and codes (author and
# copyright; vendor PRISM). Pro Tools, the only AAX host, has been 64-bit only since its version 11: the
# Windows x86 build leaves AAX out.
if(APPLE)
  set(STYM_FORMATS AU VST3 VST AAX Standalone)
elseif(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(STYM_FORMATS VST3 VST Standalone)
elseif(WIN32)
  set(STYM_FORMATS VST3 VST AAX Standalone)
else()
  set(STYM_FORMATS VST3 VST LV2 Standalone)
endif()

# macOS cross-compiled from Linux (osxcross, cmake/toolchains/macos-osxcross.cmake): JUCE writes the VST3
# moduleinfo.json by running a helper built for the target, which cannot run on the build machine. Without the file
# the hosts scan the VST3 as before VST3 3.7.5.
if(CMAKE_CROSSCOMPILING)
  set(STYM_VST3_MANIFEST VST3_AUTO_MANIFEST FALSE)
else()
  set(STYM_VST3_MANIFEST)
endif()

juce_add_plugin(STYM2149
  PRODUCT_NAME "STYM2149"
  VERSION ${PROJECT_VERSION}
  COMPANY_NAME "PRISM"
  COMPANY_COPYRIGHT "Copyright © 2026 Indus / PRISM"
  COMPANY_WEBSITE "https://github.com/Indusfr/STYM2149"
  DESCRIPTION "Atari ST YM2149F synthesizer. Programming: Pascal 'Indus' Nowak (with Claude's help)"
  BUNDLE_ID io.github.indusfr.stym2149
  PLUGIN_MANUFACTURER_CODE Inds
  PLUGIN_CODE Stym
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT FALSE
  IS_MIDI_EFFECT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS TRUE
  COPY_PLUGIN_AFTER_BUILD FALSE
  VST3_CATEGORIES Instrument Synth
  VST2_CATEGORY kPlugCategSynth
  AU_MAIN_TYPE kAudioUnitType_MusicDevice
  AAX_CATEGORY AAX_ePlugInCategory_SWGenerators
  LV2URI https://github.com/Indusfr/STYM2149
  # Application icon: JUCE builds the standalone application's .ico and .icns from the drawn 16 px icon and the
  # 256 px one (the 32 px drawing enlarged); packaging/icon/STYM2149.ico, for the installer, holds the four sizes as
  # drawn (tools/icon/make_ico.py).
  ICON_SMALL "${PROJECT_SOURCE_DIR}/packaging/icon/STYM2149-16.png"
  ICON_BIG "${PROJECT_SOURCE_DIR}/packaging/icon/STYM2149-256.png"
  # macOS: the projects listed for STYM2149 in the Finder (Info.plist CFBundleDocumentTypes).
  DOCUMENT_EXTENSIONS stym stympat stymsng
  ${STYM_VST3_MANIFEST}
  FORMATS ${STYM_FORMATS})

# Build identifier shown in Fuji > Information: the CI passes its run number and the commit it builds; a local
# build is "dev", without commit.
set(STYM_BUILD_NUMBER "dev" CACHE STRING "Build number shown in Fuji > Information (the CI run number)")
set(STYM_BUILD_COMMIT "" CACHE STRING "Commit of the build shown in Fuji > Information")
string(SUBSTRING "${STYM_BUILD_COMMIT}" 0 7 STYM_BUILD_COMMIT_SHORT)
configure_file(BuildId.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/BuildId.cpp @ONLY)

# Settings > Renderer > OpenGL: with JUCE's OpenGL module, the window shown by the graphics card. On Linux it
# needs the OpenGL development files (pkg-config "gl": libgl-dev, mesa-libGL-devel); without them, the renderers stay
# Software (and Direct2D on Windows).
option(STYM_OPENGL "Settings > Renderer > OpenGL" ON)
if(STYM_OPENGL AND UNIX AND NOT APPLE)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(STYM_GL QUIET gl)
  endif()
  if(NOT STYM_GL_FOUND)
    message(WARNING "OpenGL development files not found (pkg-config gl): Settings > Renderer without OpenGL")
    set(STYM_OPENGL OFF)
  endif()
endif()

# Sources, libraries and settings shared by the instrument and the STYM2149 Player application.
function(stym_plugin_target target)
  target_sources(${target} PRIVATE PluginProcessor.cpp PluginEditor.cpp JucePainter.cpp KeyboardLayout.cpp GridPort.cpp
                                  MediaKeys.cpp DataFolders.cpp StandaloneApp.cpp StandaloneSlot.cpp GlScreen.cpp
                                  ${CMAKE_CURRENT_BINARY_DIR}/BuildId.cpp)
  if(STYM_OPENGL)
    target_link_libraries(${target} PRIVATE juce::juce_opengl)
    target_compile_definitions(${target} PUBLIC STYM_OPENGL=1)
  endif()
  # Keyboard layout of the system: Carbon's input sources on macOS, Xlib loaded at run time on Linux.
  if(APPLE)
    target_link_libraries(${target} PRIVATE "-framework Carbon")
  elseif(UNIX)
    target_link_libraries(${target} PRIVATE ${CMAKE_DL_LIBS})
  endif()
  target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(${target} PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_ASIO=$<IF:$<PLATFORM_ID:Windows>,1,0>
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    # MP3 files read by JUCE's decoder, as a sample loaded into a DMA or Digidrum slot (Indus, 22/11/2026 19:50);
    # FLAC (libFLAC) and WAV/AIFF were already among the basic formats.
    JUCE_USE_MP3AUDIOFORMAT=1
    # The standalone application of StandaloneApp.cpp: its window's close box asks as File > Quit.
    JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)
  target_link_libraries(${target}
    PRIVATE
      stym_plugincore
      stym_pluginui
      juce::juce_audio_utils
    PUBLIC
      juce::juce_recommended_config_flags)
endfunction()

stym_plugin_target(STYM2149)

# The STYM2149 Player: the Player view on its own, as a standalone application (YM, SNDH, maxYMiser, TTrak, YM-Tracker,
# XM, MOD, S3M, OKT), without the instrument. Its own name, codes, settings folder and icon.
option(STYM_BUILD_PLAYER "Build the STYM2149 Player application (standalone)" ON)
if(STYM_BUILD_PLAYER)
  juce_add_plugin(STYM2149Player
    PRODUCT_NAME "STYM2149 Player"
    VERSION ${PROJECT_VERSION}
    COMPANY_NAME "PRISM"
    COMPANY_COPYRIGHT "Copyright © 2026 Indus / PRISM"
    COMPANY_WEBSITE "https://github.com/Indusfr/STYM2149-Player"
    DESCRIPTION "Atari ST YM2149F music player. Programming: Pascal 'Indus' Nowak (with Claude's help)"
    BUNDLE_ID io.github.indusfr.stym2149player
    PLUGIN_MANUFACTURER_CODE Inds
    PLUGIN_CODE StyP
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    ICON_SMALL "${PROJECT_SOURCE_DIR}/packaging/icon/STYM2149Player-16.png"
    ICON_BIG "${PROJECT_SOURCE_DIR}/packaging/icon/STYM2149Player-256.png"
    # macOS: the tunes, playlists and projects the Player opens, listed for it in the Finder.
    DOCUMENT_EXTENSIONS sndh sc68 snd ym ym2 ym3 ym5 ym6 mys myv ymt tpm aks xm mod s3m okt m3u m3u8 stym stympat stymsng
    FORMATS Standalone)
  stym_plugin_target(STYM2149Player)
  target_compile_definitions(STYM2149Player PUBLIC STYM_PLAYER_APP=1)
  target_link_libraries(STYM2149Player PRIVATE clap_juce_extensions)  # the processor's clap_properties base
  # "STYM2149 Player" --play ... on Linux and macOS.
  target_sources(STYM2149Player PRIVATE PlayerCliMain.cpp)

  # stym2149-player-cli: the Player without its window, a console program on every system (on Windows the
  # Player itself has no terminal).
  juce_add_console_app(STYM2149PlayerCli
    PRODUCT_NAME "stym2149-player-cli"
    VERSION ${PROJECT_VERSION}
    COMPANY_NAME "PRISM")
  target_sources(STYM2149PlayerCli PRIVATE PlayerCliApp.cpp PlayerCliMain.cpp DataFolders.cpp)
  # Beside the Player's Standalone folder, where the packagers take it: STYM2149Player_artefacts/<config>.
  set_target_properties(STYM2149PlayerCli PROPERTIES OUTPUT_NAME "stym2149-player-cli"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/STYM2149Player_artefacts/$<CONFIG>")
  target_include_directories(STYM2149PlayerCli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(STYM2149PlayerCli PRIVATE
    STYM_CLI_VERSION="${PROJECT_VERSION}"
    STYM_APP_FOLDER="STYM2149 Player"  # its Assets folder: the Player's (DataFolders.cpp)
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_ASIO=$<IF:$<PLATFORM_ID:Windows>,1,0>)
  target_link_libraries(STYM2149PlayerCli
    PRIVATE
      stym_plugincore
      stym_pluginui
      juce::juce_audio_devices
      juce::juce_data_structures
      juce::juce_events
    PUBLIC
      juce::juce_recommended_config_flags)
endif()

# STYM2149 Synth (Indus, 14/11/2026): the instrument alone, the Synth view of STYM2149 as it is (the same
# MainWindow, locked in that view), without the Studio (Step Sequencer, Tracker, Song, Mixer) or the Player view. A
# plugin in every format of STYM2149 but AAX, and a standalone application. Its own name, codes, settings
# folder and icon.
option(STYM_BUILD_SYNTH "Build STYM2149 Synth (plugin and standalone)" ON)
if(STYM_BUILD_SYNTH)
  set(STYM_SYNTH_FORMATS ${STYM_FORMATS})
  list(REMOVE_ITEM STYM_SYNTH_FORMATS AAX)
  juce_add_plugin(STYM2149Synth
    PRODUCT_NAME "STYM2149 Synth"
    VERSION ${PROJECT_VERSION}
    COMPANY_NAME "PRISM"
    COMPANY_COPYRIGHT "Copyright © 2026 Indus / PRISM"
    COMPANY_WEBSITE "https://github.com/Indusfr/STYM2149"
    DESCRIPTION "Atari ST YM2149F synthesizer, instrument alone. Programming: Pascal 'Indus' Nowak (with Claude's help)"
    BUNDLE_ID io.github.indusfr.stym2149synth
    PLUGIN_MANUFACTURER_CODE Inds
    PLUGIN_CODE StyS
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Synth
    VST2_CATEGORY kPlugCategSynth
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    LV2URI https://github.com/Indusfr/STYM2149/synth
    ICON_SMALL "${PROJECT_SOURCE_DIR}/packaging/icon/STYM2149Synth-16.png"
    ICON_BIG "${PROJECT_SOURCE_DIR}/packaging/icon/STYM2149Synth-256.png"
    ${STYM_VST3_MANIFEST}
    FORMATS ${STYM_SYNTH_FORMATS})
  stym_plugin_target(STYM2149Synth)
  target_compile_definitions(STYM2149Synth PUBLIC STYM_SYNTH_APP=1)
  clap_juce_extensions_plugin(TARGET STYM2149Synth
    CLAP_ID "io.github.indusfr.stym2149synth"
    CLAP_FEATURES instrument synthesizer)
endif()

# The standalone applications on Windows: 8 MB of stack for the main thread instead of the 1 MB of the linker, as on
# macOS and Linux. The editor's large states go on the heap; this is the margin. A plugin runs on its host's
# threads, whose stack it does not choose.
if(MSVC)
  foreach(app IN ITEMS STYM2149_Standalone STYM2149Player_Standalone STYM2149Synth_Standalone)
    if(TARGET ${app})
      target_link_options(${app} PRIVATE /STACK:8388608)
    endif()
  endforeach()
endif()

# Project warnings on its own code only: the JUCE modules compiled into the target keep the JUCE settings, and their
# headers are system headers for the project's code.
set_source_files_properties(PluginProcessor.cpp PluginEditor.cpp JucePainter.cpp KeyboardLayout.cpp GridPort.cpp MediaKeys.cpp GlScreen.cpp
                            DataFolders.cpp
                            PROPERTIES COMPILE_OPTIONS "${STYM_WARNING_OPTIONS}")
foreach(module IN ITEMS juce_core juce_events juce_data_structures juce_graphics juce_gui_basics juce_gui_extra juce_opengl
                        juce_audio_basics juce_audio_devices juce_audio_formats juce_audio_processors
                        juce_audio_processors_headless juce_audio_utils juce_audio_plugin_client)
  if(TARGET ${module})
    set_target_properties(${module} PROPERTIES SYSTEM TRUE)
  endif()
endforeach()

clap_juce_extensions_plugin(TARGET STYM2149
  CLAP_ID "io.github.indusfr.stym2149"
  CLAP_FEATURES instrument synthesizer)

# The Assets folder: copied beside each product's artefacts, <base>_artefacts/<config>/Assets, where the
# installers, archives and packages take it (packaging/); on macOS also into each bundle's Contents/Resources/Assets,
# where the plugin finds it when no installer put it in /Library/Application Support (DataFolders.cpp). The tooltip
# languages (languages/*.po) go into Contents/Resources/Languages the same way: the macOS packages are zips of bundles,
# with no installer to put them in /Library/Application Support.
file(GLOB STYM_LANGUAGE_FILES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/languages/*.po")
foreach(base IN ITEMS STYM2149 STYM2149Player STYM2149Synth)
  if(TARGET ${base})
    set(_dest "${CMAKE_CURRENT_BINARY_DIR}/${base}_artefacts/$<CONFIG>/Assets")
    add_custom_command(TARGET ${base} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E remove_directory "${_dest}"
      COMMAND ${CMAKE_COMMAND} -E copy_directory "${STYM_ASSETS_DIR}" "${_dest}"
      VERBATIM)
    if(APPLE)
      foreach(fmt IN ITEMS AU VST3 VST AAX Standalone CLAP)
        if(TARGET ${base}_${fmt})
          add_custom_command(TARGET ${base}_${fmt} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${STYM_ASSETS_DIR}"
                    "$<TARGET_BUNDLE_CONTENT_DIR:${base}_${fmt}>/Resources/Assets"
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:${base}_${fmt}>/Resources/Languages"
            COMMAND ${CMAKE_COMMAND} -E copy ${STYM_LANGUAGE_FILES}
                    "$<TARGET_BUNDLE_CONTENT_DIR:${base}_${fmt}>/Resources/Languages"
            VERBATIM)
        endif()
      endforeach()
    endif()
  endif()
endforeach()
unset(_dest)

# Light plugin: on macOS, the Release binaries are linked without their local symbols and debug notes
# (ld64 -x -S), as the Linux packages strip theirs; stripping after the link would break the ad hoc signature.
if(APPLE)
  foreach(base IN ITEMS STYM2149 STYM2149Player STYM2149Synth)
    foreach(fmt IN ITEMS AU VST3 VST AAX Standalone CLAP)
      if(TARGET ${base}_${fmt})
        target_link_options(${base}_${fmt} PRIVATE "$<$<CONFIG:Release>:LINKER:-x,-S>")
      endif()
    endforeach()
  endforeach()
  if(TARGET STYM2149PlayerCli)
    target_link_options(STYM2149PlayerCli PRIVATE "$<$<CONFIG:Release>:LINKER:-x,-S>")
  endif()
endif()
