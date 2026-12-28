# plugincore: the plugin core without JUCE (parameters, state, MIDI, engine driver).
add_library(stym_plugincore STATIC
  src/AudioExport.cpp
  src/Freeze.cpp
  src/Parameters.cpp
  src/Mapping.cpp
  src/State.cpp
  src/SteMemory.cpp
  src/Driver.cpp
  src/EngineStatus.cpp
  src/GridController.cpp
  src/Controllers.cpp
  src/ControllerScript.cpp
  src/MackieControl.cpp
  src/Digidrum.cpp
  src/DigidrumBanks.cpp
  src/DmaBanks.cpp
  src/DmaSample.cpp
  src/SampleEdit.cpp
  src/Json.cpp
  src/Patches.cpp
  src/FactoryBank.cpp
  src/ProjectFiles.cpp
  src/Instruments.cpp
  src/MidiFiles.cpp
  src/MidiLearn.cpp
  src/MonitorSpeaker.cpp
  src/Offline.cpp
  src/Parallel.cpp
  src/RegisterExport.cpp
  src/RegisterFiles.cpp
  src/ReplayBinImport.cpp
  src/ReplayExport.cpp
  src/MaxYmExport.cpp
  src/SongCapture.cpp
  src/SongTime.cpp
  src/MaxYmImport.cpp
  src/TTrakExport.cpp
  src/TargetFormat.cpp
  src/TTrakImport.cpp
  src/ArkosExport.cpp
  src/ArkosImport.cpp
  src/RegisterImport.cpp
  src/XmImport.cpp
  src/YmtExport.cpp
  src/YmtImport.cpp
  src/TempoGuess.cpp
  src/YmTune.cpp
  src/DemoSongs.cpp)
target_include_directories(stym_plugincore PUBLIC include)
# The version written in the header of a project file.
target_compile_definitions(stym_plugincore PRIVATE STYM_VERSION="${PROJECT_VERSION}")
target_link_libraries(stym_plugincore PUBLIC ymengine ymseq ymio PRIVATE stym_tempo stym_lua stym_assets)
target_compile_features(stym_plugincore PUBLIC cxx_std_20)
set_target_properties(stym_plugincore PROPERTIES POSITION_INDEPENDENT_CODE ON)
stym_warnings(stym_plugincore)
# The demo songs, embedded from src/plugincore/demos.
include("${PROJECT_SOURCE_DIR}/cmake/DemoSongs.cmake")
stym_embed_demo_songs(stym_plugincore)
# The factory controllers, embedded from src/plugincore/controllers.
include("${PROJECT_SOURCE_DIR}/cmake/Controllers.cmake")
stym_embed_controllers(stym_plugincore)
