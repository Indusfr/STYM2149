// STYM2149 — plugincore: WAV and stem exports of the File menu (STYM2149_SPEC.md §8)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// exportWav, exportSongWav, exportStems, exportSongStems, wavBlobDv, isolate and stemName are the names of the
// prototype's functions that this file reproduces.
// exportWav, exportSongWav, exportStems and exportSongStems of the prototype: the current pattern (one pass) or the
// Song (from its first entry to its end) rendered offline by a second instance of the engine (OfflineRender),
// in the format chosen in the WAV dialog (16-bit, 24-bit or 32-bit float, 44.1 to 192 kHz). Clean cut when
// the sequencer stops, without a release tail, like the prototype; the resampling delay is compensated, so that the
// file starts and ends with the music.
// Stems: one isolated track per WAV, like isolate() of the prototype (only that track audible, even when muted, with
// its level and pan; here through solo), in a stored ZIP. Tracks: those that play at least one note during the
// render (the prototype took the tracks of the current pattern that have notes, even for the Song). Names
// "stym2149-track-<track>.wav", with the channel names of the prototype (A, B, C, Digi; 01 to 16 in 32-channel mode).
// The files are written as the render goes (ymio::ByteSink); they stop at one hour of music (kOfflineMaxSeconds) or
// at the limit of their format (4 GiB for a WAV or for the ZIP), and the export reports it.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "plugincore/Offline.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "plugincore/YmTune.h"
#include "ymio/ByteSink.h"
#include "ymio/Flac.h"
#include "ymio/Sndh.h"
#include "ymio/Wav.h"

namespace stym::plugin {

// Rates offered by the WAV dialog, in addition to the host's.
inline constexpr std::array<uint32_t, 6> kWavRates = {44100, 48000, 88200, 96000, 176400, 192000};

// The choice of the WAV dialog.
struct WavSettings {
    ymio::WavFormat format = ymio::WavFormat::Pcm16;  // wavBlobDv of the prototype: 16-bit
    uint32_t rate = 48000;                             // Hz; the exports raise a rate below 8000 Hz to 8000 Hz
    bool dither = false;  // a 16-bit file dithered (TPDF, ymio::WavDither; Master FX)
};

// Result of an audio export, for the end-of-export alert.
struct AudioExport {
    int files = 0;            // WAVs written (stems: 0 if no track plays)
    std::vector<int> tracks;  // stems: tracks written, in order
    double seconds = 0;       // length of each WAV
    bool truncated = false;   // cut at one hour or at the format limit
    bool failed = false;      // write refused by the destination
};

// Name of a track in the stems (stemName of the prototype): channels A, B, C, Digi with 3 channels (A1 … Digi2 with
// two chips), DMA1 to DMA8 for the DMA tracks, otherwise the number on two digits.
std::string stemName(const ParamValues& values, int track);

// The export functions below render offline for up to an hour of music: run them on the export worker thread
// (pluginui::BackgroundJob), never on the audio or message thread. They allocate. `sink` receives the file bytes as the
// render goes; `cancel` (may be null) is polled between render blocks.
// Stereo WAV of the current pattern or of the Song. nullopt if `cancel` becomes true.
std::optional<AudioExport> exportWav(OfflineRender::Source source, const ParamValues& values,
                                     const NonParamState& extras, const WavSettings& settings, ymio::ByteSink& sink,
                                     const std::atomic<bool>* cancel = nullptr);
// ZIP of the stems. nullopt if `cancel` becomes true.
std::optional<AudioExport> exportStems(OfflineRender::Source source, const ParamValues& values,
                                       const NonParamState& extras, const WavSettings& settings, ymio::ByteSink& sink,
                                       const std::atomic<bool>* cancel = nullptr);

// ------------------------------------------------------------------------------------------- YM Player
// Export of the YM PLAYER window (Indus, 04/11/2026 07:40-07:49): what the player holds, rendered offline into a WAV,
// FLAC or MP3 file, with the player's output (a tune: mono, the output law of the engine in 3 channels and the STE
// bass and treble, as Driver::renderYm; a project: its own stereo render, as Driver::renderYmProject).
// Length: one pass of the tune (or of the project, until its sequencer stops) without Loop; with Loop, or for a tune
// whose length is unknown (an SNDH without a TIME or FRMS tag), `seconds` of music, or `loops` whole passes and the
// fade after them. With Loop, a tune plays its loop
// (a YM dump's loop frame, an SNDH's routine going on) or, `fromStart`, starts again from its start at the end of each
// pass (a YM dump from its first frame, an SNDH from the init of its subsong); a project starts again from its
// beginning. `fade`: the last seconds fade out linearly to silence. One hour at most (kOfflineMaxSeconds).

// File format of a Player export.
enum class PlayerFormat : uint8_t { Wav, Flac, Mp3 };

// Tags (Indus, 05/11/2026 15:51-16:05): a FLAC or an MP3 carries the title and author of what plays when it
// tells them (a subsong of a tune that has several: "<title> #<subsong>"), and a genre: `chipGenre` for a chip tune
// (a YM dump, an SNDH, a TTrak, maxYMiser or YM-Tracker song, a STYM2149 file), `moduleGenre` for a module of samples
// (MOD, XM, S3M, OKT, and an SNDH whose routine plays samples all along: sndhPlaysSamples). Genre Auto follows the
// file; Chip or Module names the genre whatever the file. An empty genre writes none; `tags` off, nothing is
// written. A WAV has no tags.
enum class PlayerGenre : uint8_t { Auto, Chip, Module };
inline constexpr const char* kChipGenre = "Chiptune";
inline constexpr const char* kModuleGenre = "Tracker";

struct PlayerExportSettings {
    PlayerFormat format = PlayerFormat::Wav;
    ymio::WavFormat wav = ymio::WavFormat::Pcm16;  // WAV
    bool dither = false;                           // a 16-bit WAV or FLAC dithered (B-6)
    int flacBits = 16;                             // FLAC: 16 or 24
    int mp3Kbps = 320;                             // MP3: constant bitrate (ymio::Mp3Writer::kBitrates)
    uint32_t rate = 48000;                         // Hz; an MP3's is the nearest MPEG-1 rate (playerExportRate)
    bool loop = false;                             // the player's Loop
    double seconds = 180;                          // length with Loop, or of a tune of unknown length
    // With Loop (Indus, 06/12/2026 04:38-04:40): 0 plays `seconds` (Time); 1 to kPlayerLoopsMax plays the
    // tune or project that many times through (its first pass, then the loops from its loop point or its start, Loop
    // from), whole, then the fade out over the next seconds. A tune of unknown length plays `seconds`.
    int loops = 0;
    bool fromStart = false;                        // with Loop: again from the start of the tune, not its loop point
    double fade = 0;                               // fade out over the last seconds (0: none)
    bool tags = true;                              // FLAC, MP3: title, author and genre
    PlayerGenre genre = PlayerGenre::Auto;  // Auto: from the file (see above); Chip or Module: forced
    // Genre texts written for each case (editable in the window)
    std::string chipGenre = kChipGenre, moduleGenre = kModuleGenre;
    // A tune's speed in percent, kYmSpeedMin to kYmSpeedMax, the pitch kept (the Player's Speed): the command
    // line's --speed; the Player's window exports at 100 %.
    int speed = 100;
};

// The tags written: none without `settings.tags` or in a WAV; the genre of `module` (or that Genre names).
ymio::AudioTags playerTags(const PlayerExportSettings& settings, const PlayerFileTags& file);

// An SNDH whose routine plays samples (Genre Auto): over its first 10 seconds (or its length when shorter), at
// least half of the 1/50 s windows hear the STE's DMA (20 changes of its level at least) or the YM's volumes
// written as a replay of samples writes them (240 writes of R8 to R10 at least, 12 000 a second: a tracker's
// routine; SIDs and digidrums write fewer). Runs the routine in an AtariAudio machine: a worker thread. False if
// `cancel` becomes true.
bool sndhPlaysSamples(const ymio::SndhFile& file, int subsong, const std::atomic<bool>* cancel = nullptr);

// Name of an exported file, without its extension (Indus, 05/11/2026 16:21-16:22, Record and Record all of the
// Player): "Author - Title", or "Title" without an author; a subsong of a file of several, "... #2", its number with
// zeros before it from 10 subsongs ("#02") so that the files sort in order. Without a title, the name of the source
// file without its extension, "-2" for a subsong ("wings-2"). The characters Windows refuses (\ / : * ? " < > | and
// the control characters) become "_", the name has no blank at its start nor blank or dot at its end, and its title
// part is cut to keep it within kExportNameMax characters (UTF-8 characters, the subsong's number kept). The same
// with the tags off: they decide what the file holds, not its name. "stym2149-player" when nothing is left.
inline constexpr size_t kExportNameMax = 100;
std::string playerExportName(const std::string& title, const std::string& author, const std::string& fileName,
                             int subsong, int subsongs);

// Lengths offered by the window (seconds): 5 s to one hour, in steps of 5 s; fade outs from 0 (none) to 30 s.
inline constexpr int kPlayerMinSeconds = 5, kPlayerSecondsStep = 5, kPlayerMaxFade = 30;
// Passes offered by Length's Loops.
inline constexpr int kPlayerLoopsMax = 8;

// Rate the file is written at: settings.rate raised to 8000 Hz; an MP3 at the nearest of 32, 44.1 and 48 kHz.
uint32_t playerExportRate(const PlayerExportSettings& settings) noexcept;

// A tune at `subsong`, with the plugin's output settings `values` (chain, resampling, master, soft clip, bass and
// treble). nullopt if `cancel` becomes true. `files` is 1 on success; `seconds` the length written.
std::optional<AudioExport> exportTune(std::shared_ptr<const YmTune> tune, int subsong, const ParamValues& values,
                                      const PlayerExportSettings& settings, ymio::ByteSink& sink,
                                      const std::atomic<bool>* cancel = nullptr);
// A project played in the YM Player: its Song or its current pattern, with its own settings; `file` for the
// tags.
std::optional<AudioExport> exportProject(OfflineRender::Source source, const ParamValues& values,
                                         const NonParamState& extras, const PlayerExportSettings& settings,
                                         const PlayerFileTags& file, ymio::ByteSink& sink,
                                         const std::atomic<bool>* cancel = nullptr);

}  // namespace stym::plugin
