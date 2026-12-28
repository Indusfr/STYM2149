# pluginui: the plugin's main window drawn with gemui, without JUCE (STYM2149_SPEC.md §6). The JUCE editor
# (src/plugin) and the capture tool (tools/gemshot) both use it.
add_library(stym_pluginui STATIC
  src/AppIcon.cpp
  src/ArpWindow.cpp
  src/BackgroundJob.cpp
  src/CmdBox.cpp
  src/CurveWindow.cpp
  src/DemoData.cpp
  src/DeskIcons.cpp
  src/DeskShortcuts.cpp
  src/DeskSize.cpp
  src/MasterFxWindow.cpp
  src/MasteringPanel.cpp
  src/StepSoundWindow.cpp
  src/PolymetryWindow.cpp
  src/MidiMapWindow.cpp
  src/ControllerSettings.cpp
  src/PortScout.cpp
  src/SessionWindow.cpp
  src/SurfaceLink.cpp
  src/HelpWindow.cpp
  src/InfoDemo.cpp
  src/InfoMusic.cpp
  src/IconData.cpp
  src/KbdWindow.cpp
  src/KitWindow.cpp
  src/Layout.cpp
  src/MainWindow.cpp
  src/MixerWindow.cpp
  src/ModulationWindow.cpp
  src/PatchesWindow.cpp
  src/InstrumentsWindow.cpp
  src/SequencesPanel.cpp
  src/LfoPanel.cpp
  src/Languages.cpp
  src/DigidrumWindow.cpp
  src/DmaWindow.cpp
  src/SampleEditorWindow.cpp
  src/FileMenu.cpp
  src/RecorderWindow.cpp
  src/ScopeWindow.cpp
  src/SeqGrid.cpp
  src/ToolBar.cpp
  src/SeqPopups.cpp
  src/SeqWindow.cpp
  src/AudioSettingsWindow.cpp
  src/SettingsWindow.cpp
  src/Shortcuts.cpp
  src/OkCancel.cpp
  src/SongWindow.cpp
  src/TrackerWindow.cpp
  src/ArrangeWindow.cpp
  src/ArrangeEdit.cpp
  src/TipCatalog.cpp
  src/TipLanguage.cpp
  src/Widgets.cpp
  src/BankMenu.cpp
  src/KeysPanel.cpp
  src/YmPlayerWindow.cpp
  src/PlayerPanel.cpp
  src/PlayerCli.cpp
  src/PlayerView.cpp
  src/PlayerWindow.cpp
  src/TunePlayback.cpp
  src/PlayerRecord.cpp
  src/TuneInfo.cpp)
target_include_directories(stym_pluginui PUBLIC include)
# The Information demo's pictures and tables, compiled in (Indus, 20/11/2026 21:28; DemoData.cpp).
stym_embed_files("${CMAKE_CURRENT_BINARY_DIR}/InfoDemoFiles.cpp" stym::pluginui::demo kFile
                 infodemo/crate.png infodemo/prism.png infodemo/stym.png infodemo/font.png infodemo/demo.txt)
target_sources(stym_pluginui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/InfoDemoFiles.cpp")
target_link_libraries(stym_pluginui PUBLIC gemui stym_plugincore)
target_compile_features(stym_pluginui PUBLIC cxx_std_20)
set_target_properties(stym_pluginui PROPERTIES POSITION_INDEPENDENT_CODE ON)
stym_warnings(stym_pluginui)
