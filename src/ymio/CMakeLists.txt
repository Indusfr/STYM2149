# ymio: file formats. Reading YM2/YM3/YM3b/YM5/YM6 (LHA-compressed or not) and frame player with timer effects;
# reading SNDH files through the AtariAudio Atari machine, Ice-packed or not; standard MIDI files;
# WAV and ZIP exports, written as the render goes; writing VBL, YM3, YM6 and SNDH dumps;
# reading XM modules, MOD modules, S3M modules and Oktalyzer modules; reading and writing maxYMiser songs and voicesets and
# YM-Tracker songs; reading and writing TTrak modules and instruments; FLAC (our encoder) and MP3
# (LAME 3.100) files of the YM Player's export; reading and playing Arkos Tracker 2 and 3 songs, writing Arkos Tracker 3 songs; reading Quartet songs, alone or in an SNDH.
find_package(Threads REQUIRED)
add_library(ymio STATIC
  src/Arkos.cpp
  src/ArkosPlayer.cpp
  src/ArkosWriter.cpp
  src/ByteSink.cpp
  src/Flac.cpp
  src/Gzip.cpp
  src/Ice.cpp
  src/Lzh.cpp
  src/LzhPack.cpp
  src/MaxYm.cpp
  src/MaxYmPlayer.cpp
  src/Mod.cpp
  src/Sym.cpp
  src/Mp3.cpp
  src/Okt.cpp
  src/Quartet.cpp
  src/S3m.cpp
  src/Smf.cpp
  src/Sc68.cpp
  src/Sc68Replays.cpp
  src/Sc68Writer.cpp
  src/CpuLoad.cpp
  src/Sndh.cpp
  src/SndhWriter.cpp
  src/SyrWriter.cpp
  src/Asm68k.cpp
  src/ReplayModel.cpp
  src/ReplaySndh.cpp
  src/StymreplTailor.cpp
  src/Pt3.cpp
  src/TTrak.cpp
  src/Vgm.cpp
  src/TTrakPlayer.cpp
  src/Wav.cpp
  src/Xm.cpp
  src/YmFile.cpp
  src/YmPlayer.cpp
  src/YmTracker.cpp
  src/YmWriter.cpp
  src/Zip.cpp
  src/Ym2Drums.cpp)
target_include_directories(ymio PUBLIC include)
include("${PROJECT_SOURCE_DIR}/cmake/Stymrepl.cmake")
stym_embed_stymrepl(ymio)
include("${PROJECT_SOURCE_DIR}/cmake/Sc68Replays.cmake")
stym_embed_sc68_replays(ymio)
target_link_libraries(ymio PUBLIC ymcore ymengine stym_assets Threads::Threads PRIVATE stym_atariaudio_tables stym_atariaudio_machine stym_lame)
set_target_properties(ymio PROPERTIES POSITION_INDEPENDENT_CODE ON)
stym_warnings(ymio)
