// STYM2149 — pluginui: the STYM2149 Player on the command line, without its window
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 15/11/2026 20:42 (« le chargement et l'exécution de musique directement en ligne de commande dans STYM2149
// Player sans avoir à ouvrir l'interface »), then 👍 on the proposal: --play, --list, --export, --subsong, --loops,
// --forever, --speed, --machine, --volume-table. Everything the Player plays: a YM dump, an SNDH, an SC68 file read by
// the YM Player; a STYM2149 file, a maxYMiser, YM-Tracker, TTrak or Arkos Tracker song, an XM, MOD, S3M or OKT module
// converted into a project as File > Play converts it (TunePlayback); a playlist (.m3u, .m3u8) gives its files. Each
// file is rendered as the Player's export renders it (exportTune, exportProject), into a file (--export) or into the
// audio output (--play), through a stream of WAV bytes read back as it is written. Nothing here knows of JUCE: the
// audio output, the files and the terminal come from the caller (Io), the application of the Player
// (src/plugin/PlayerCliMain.cpp) or the tests.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "plugincore/AudioExport.h"
#include "ymengine/Params.h"

namespace stym::ymio {
class ByteSink;
}

namespace stym::pluginui::cli {

// What the command line asks: None when no action was given (an error), Play (--play: to the audio output), List
// (--list: the subsongs and lengths printed), Export (--export: into files), Playlist (--playlist-out: the list
// written, nothing played), Help, Version.
enum class Action : uint8_t { None, Play, List, Export, Playlist, Help, Version };

// The arguments once parsed (parse); the defaults are those of the Player's export.
struct Options {
    Action action = Action::None;
    std::vector<std::string> files;  // the arguments that are not options, in order (playlists not expanded yet)
    int subsong = 0;              // 0: the file's default subsong; --subsong all: every one (-1)
    int loops = 1;                // passes of each file
    bool loopsGiven = false;      // --loops given: it wins over a playlist's own Loops
    bool forever = false;         // the list again and again, until Ctrl+C
    int speed = 100;              // percent, kYmSpeedMin to kYmSpeedMax (a tune; a project plays at its tempo)
    std::optional<bool> ste;      // --machine st|ste; by default ST, STE for a tune that plays the DMA sound
    ymengine::YmTable table = ymengine::YmTable::Computed;  // --volume-table: a module on the ST
    double seconds = 180;         // --seconds: a tune of unknown length, a looped project (1 to 3600)
    double fade = 0;              // --fade: fade out over the last seconds (0 to 30)
    std::string output;           // --export: a file (one input), or a folder
    plugin::PlayerFormat format = plugin::PlayerFormat::Wav;  // --format, for the files written into a folder
    uint32_t rate = 0;            // --rate; 0: the device's (play) or 48000 (export)
    int speaker = 0;              // --speaker direct|12|14: Settings' Speaker models (MonitorSpeaker), direct by default
    bool raw = false;             // --raw: the chip's output flat, no Speaker nor STE Bass, Treble, Glide
    bool quiet = false;           // --quiet, -q: print nothing but the errors
    // The playlists (Indus, 27/12/2026 09:23): --shuffle, the titles in a random order (each once a round,
    // drawn again each round with --forever); --start N, the list from its title N; --playlist-out, the file written.
    bool shuffle = false;
    int start = 1;
    std::string playlistOut;
    // --no-length (Indus, 27/12/2026 10:35): --list measures no project; one whose file holds no length
    // counted as of unknown length.
    bool noLength = false;
    std::string error;            // the arguments refused, and why
    std::map<std::string, std::set<int>> removed;  // the subsongs the playlists removed, by file (run fills it)
    // A title's Loops kept in a playlist (#STYM2149-LOOPS; review of 23/12/2026, B4): "path" for a file of one
    // title, "path<TAB>subsong" for one of several, = passes (0: on and on, --seconds of music). run fills it.
    std::map<std::string, int> playlistLoops;
};

// Whether the arguments ask for the command line rather than the window: --play, --list, --export, --help, --version
// (-h, -V); the files alone open the window.
bool wanted(const std::vector<std::string>& args);
// args: the arguments after the program's name; a refused argument leaves its reason in Options::error.
Options parse(const std::vector<std::string>& args);
// The text of --help: every option with its default, `program` the name shown and `version` the Player's.
std::string usage(const std::string& program, const std::string& version);

// The audio output of --play: stereo frames written as they are rendered, write() waiting while the output is full.
class FrameSink {
public:
    virtual ~FrameSink() = default;
    virtual uint32_t rate() const = 0;  // Hz, the rate the frames are rendered at
    // False when the output has stopped (Ctrl+C, the device gone).
    virtual bool write(const float* left, const float* right, uint32_t frames) = 0;
    // Waits until everything written has been heard.
    virtual void drain() = 0;
};

// Everything run() needs of the outside world, given by the caller; the functions the action uses must be set.
struct Io {
    // A whole file, nullopt when it cannot be read or exceeds maxBytes.
    std::function<std::optional<std::string>(const std::string& path, size_t maxBytes)> read;
    std::function<void(const std::string&)> out, err;  // a line to stdout or stderr (without its '\n')
    // --play: the audio output opened at `rate` (0: the device's own); nullptr (and err) when there is none.
    std::function<std::unique_ptr<FrameSink>(uint32_t rate)> openAudio;
    // --export: a new file, made final by its commit; nullptr when it cannot be created.
    std::function<std::shared_ptr<ymio::ByteSink>(const std::string& path)> createFile;
    // Whether a path is a folder (--export into a folder).
    std::function<bool(const std::string& path)> isFolder;
    // --playlist-out: a path as the playlist writes it, from the current folder (review); unset: as given.
    std::function<std::string(const std::string& path)> absolute;
    const std::atomic<bool>* cancel = nullptr;  // Ctrl+C
    uint32_t seed = 0;                          // --shuffle's draw (tests); 0: a random one
    std::string version;                        // --version, --help
};

// Runs the action on the calling thread, blocking until it ends (rendering included; --play paces itself on the
// output's write()). Returns 0 when every file played, was listed or exported; 1 when one failed; 2 when the arguments
// are refused (with the usage); 130 when Ctrl+C stopped it.
int run(const Options& options, Io& io, const std::string& program = "stym2149-player-cli");

// The files of a playlist (.m3u, .m3u8: one path per line, # for comments, relative to the list's folder), as they
// are written; other files as they are.
std::vector<std::string> expandPlaylists(const std::vector<std::string>& files, Io& io,
                                         std::map<std::string, std::set<int>>* removed = nullptr,
                                         std::map<std::string, int>* loops = nullptr);  // #STYM2149-LOOPS (review B4)

}  // namespace stym::pluginui::cli
