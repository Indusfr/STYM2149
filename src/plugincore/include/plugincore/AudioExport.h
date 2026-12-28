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
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "plugincore/EngineStatus.h"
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

// ------------------------------------------------------------------------------------------- Normalize
// Normalize of the Player (Indus, 18/12/2026 15:25-16:34): the loudness of a title (BS.1770 integrated, as the Master's
// meter, LoudnessMeter) and its sample peak (linear, 1 = full scale) bring it to a target. On playback and with the
// export's Audio, the gain is at most +12 dB and keeps the peak at -1 dBFS at most; Peak brings the peak to -1 dBFS.
// The export's Tags write ReplayGain 2.0's gain (to -18 LUFS) and peak instead, the audio left as it is.
struct Loudness {
    float lufs = kLufsSilent;  // integrated, kLufsSilent for silence
    float peak = 0;            // sample peak of both channels
    bool silent() const noexcept { return lufs <= -70.0f || peak <= 0.0f; }
};
inline constexpr double kReplayGainReference = -18.0;  // LUFS, ReplayGain 2.0
inline constexpr double kNormalizeCeiling = -1.0;      // dBFS, the peak at most after the gain
// An MP3 written with Audio: its decoded peak can go a little over the samples' (review, N2).
inline constexpr double kNormalizeCeilingMp3 = -1.5;
inline constexpr double kNormalizeMaxGain = 12.0;      // dB
// Loudness targets of Settings > PLAYER, named (Indus, 16:34: in dB rather than LUFS) by their use: Broadcast,
// Podcast (default), Streaming, Loud.
inline constexpr std::array<int, 4> kLoudnessTargets = {-23, -16, -14, -11};
inline constexpr int kDefaultLoudnessTarget = -16;
// The gain in dB that brings `l` to `target` LUFS, at most +12 dB and the peak at -1 dBFS at most; 0 for silence.
double loudnessGain(const Loudness& l, double target, double ceiling = kNormalizeCeiling) noexcept;
// The gain that brings the peak to `ceiling` dBFS (Settings > Peak target, 0 to -6 dB), at most +12 dB; 0 for
// silence.
double peakGain(const Loudness& l, double ceiling = kNormalizeCeiling) noexcept;
// ReplayGain's track or album gain: to -18 LUFS, without a limit (the player keeps the peak); 0 for silence.
double replayGain(const Loudness& l) noexcept;

// Result of an audio export, for the end-of-export alert.
struct AudioExport {
    int files = 0;            // WAVs written (stems: 0 if no track plays)
    std::vector<int> tracks;  // stems: tracks written, in order
    double seconds = 0;       // length of each WAV
    bool truncated = false;   // cut at one hour or at the format limit
    bool failed = false;      // write refused by the destination
    // The Player's exports: the loudness of what was written, and its meter for an album's (merge).
    Loudness loudness;
    std::shared_ptr<const LoudnessMeter> meter;
    double gain = 0;  // dB applied to the audio (Normalize Audio), or written as ReplayGain (Tags)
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

// Normalize of an export: Tags is a WAV's Off.
enum class PlayerNormalize : uint8_t { Off, Tags, Audio };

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
    // Normalize: Off; Tags, ReplayGain's track gain and peak in a FLAC or an MP3 (and the album's, filled in by
    // Record all, `albumTags`); Audio, the gain to `target` LUFS applied, measured by a first render.
    PlayerNormalize normalize = PlayerNormalize::Off;
    double target = kDefaultLoudnessTarget;
    bool albumTags = false;
    double gainDb = 0;  // applied to every sample written (Audio's second render)
    // The loudness of what is written measured (AudioExport::loudness, meter): a render measured, Tags; otherwise left
    // out, the export as fast as before Normalize (review, O3).
    bool measure = false;
    // As heard (Indus, 23/12/2026 16:39-16:42): the export as the Player plays it, with Settings' Speaker
    // (MonitorSpeaker::Model, after the render) and the STE's Bass, Treble and Glide of `values`; off, the chip's
    // output flat (Speaker direct, Bass and Treble 0 dB, no Glide). The chain, YM mixing and resampling apply either way.
    bool asHeard = true;
    int speaker = 0;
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
// The loudness of a tune's subsong or of a project as the Player plays it: `seconds` of it rendered from its
// start (with its loop, a YM dump's or an SNDH's routine going on), without a file; nullopt if `cancel` becomes true.
std::optional<Loudness> measureTuneLoudness(std::shared_ptr<const YmTune> tune, int subsong, const ParamValues& values,
                                            double seconds, const std::atomic<bool>* cancel = nullptr);
std::optional<Loudness> measureProjectLoudness(OfflineRender::Source source, const ParamValues& values,
                                               const NonParamState& extras, double seconds,
                                               const std::atomic<bool>* cancel = nullptr);
// The ReplayGain of an album: the loudness of all its tracks together (their meters merged) and the highest
// peak; the tracks' meters may be null (left out).
Loudness albumLoudness(const std::vector<std::shared_ptr<const LoudnessMeter>>& meters,
                       const std::vector<float>& peaks);

// A project played in the YM Player: its Song or its current pattern, with its own settings; `file` for the
// tags.
std::optional<AudioExport> exportProject(OfflineRender::Source source, const ParamValues& values,
                                         const NonParamState& extras, const PlayerExportSettings& settings,
                                         const PlayerFileTags& file, ymio::ByteSink& sink,
                                         const std::atomic<bool>* cancel = nullptr);

// Record all > Mix (Indus, 18/12/2026 13:47): the titles of the playlist in one file, as the playlist plays
// them. Each title renders itself (`render`, with the settings it is given: a 32-bit float WAV at the mix's rate, no
// tags, no fade) into memory, one at a time; `crossfade` seconds join two titles, overlapped with the equal-power
// curve of the player's Cross-fade (`join` Cross), or the first fading out then the next one fading in (OutIn, Fade
// out/in) or starting at full volume (Out, Fade out); `crossfade` 0: one right after the other (No
// fade). `perTitle` with the settings' Loop: each title its first pass and its loops that many times; 0 or
// without Loop: one pass (a title of unknown length: `seconds`). The settings' Fade out ends the mix. `done` (may be
// null) counts the titles rendered. nullopt if `cancel` becomes true; `files` 1 and `seconds` the mix's length.
enum class MixJoin : uint8_t { Cross, OutIn, Out };
struct PlayerMixTitle {
    std::string name;  // shown while it renders
    std::function<std::optional<AudioExport>(const PlayerExportSettings& settings, ymio::ByteSink& sink,
                                              const std::atomic<bool>* cancel)>
        render;
    int passes = -1;  // its own passes with Loop (0: ∞, one pass in the mix), -1: perTitle
};
std::optional<AudioExport> exportMix(const std::vector<PlayerMixTitle>& titles, const PlayerExportSettings& settings,
                                     int perTitle, double crossfade, MixJoin join, ymio::ByteSink& sink,
                                     const std::atomic<bool>* cancel = nullptr, std::atomic<size_t>* done = nullptr);

}  // namespace stym::plugin
