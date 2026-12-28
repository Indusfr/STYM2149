// STYM2149 — pluginui: a file played by the YM Player (File > Play..., the playlist) and the player's export
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The content of a file decides how it plays, never its extension: a YM dump, an SNDH or an SC68 file
// goes to the YM Player (Host::loadYm); a STYM2149 file, a maxYMiser song, a YM-Tracker song, a TTrak module, an Arkos
// Tracker song, an XM, MOD, S3M or OKT module becomes a copy of the project that a second engine plays
// (Host::playProject), the tracker songs converted on the worker thread. Anything else is refused with an alert. Shared
// by the main window of the instrument and the window of the STYM2149 Player application, through PlayerHost.
#pragma once
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "plugincore/AudioExport.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "pluginui/BackgroundJob.h"
#include "pluginui/PlayerHost.h"
#include "plugincore/RegisterImport.h"
#include "ymengine/Params.h"

namespace stym::plugin {
struct NativeRead;
enum class ModuleFormat : uint8_t;
}  // namespace stym::plugin

namespace stym::ymio {
struct ArkosSong;
struct TtrakModule;
struct YmtSong;
}  // namespace stym::ymio

namespace stym::pluginui {

// The parameter values of the host, as a copy (Host::param for each index).
plugin::ParamValues hostValues(const Host& host);

// Settings > ST table (Indus, 05/11/2026 12:51-12:56): the volume table through which the YM plays a module on
// the ST (preference "playerStTable", one of kStTableIds, "computed" by default).
inline constexpr std::array<const char*, ymengine::kYmTableCount> kStTableIds = {"computed", "wizzcat", "terence",
                                                                                "dnt", "hextracker"};
inline constexpr std::array<const char*, ymengine::kYmTableCount> kStTableNames = {"Computed", "WizzCat", "Terence",
                                                                                  "DNT Crew", "Hextracker"};
ymengine::YmTable stTable(const Host& host);  // the preference "playerStTable" as a table (Computed when unknown)

// The project a file plays as, shared by File > Play and Record all of the Player view, which converts it on
// the worker thread: pure functions of their copies. Its settings and state, from the start of its Song or of its
// current pattern (`song`), what its file tells of itself. Empty when refused, `error` saying why.
struct PlayedProject {
    plugin::ParamValues values{};
    plugin::NonParamState extras;
    bool song = true;              // play from the start of its Song, otherwise its current pattern
    plugin::PlayerFileTags tags;   // title, author... the file told of itself
    // A STYM2149 project or Song file: the length of a pass it holds, so that nothing measures it again.
    std::optional<plugin::ProjectLength> length;
};
// How a module plays: in the project's voice mode, on the ST through the YM with its table.
struct ModulePlay {
    ymengine::VoiceMode mode = ymengine::VoiceMode::Authentic3;
    bool st = false;  // the Computer is an ST (no DMA sound): the samples go through the YM's volume
    ymengine::YmTable table = ymengine::YmTable::Computed;  // the volume table of the YM for those samples
};
// The host's parameters with the Player view's own Computer.
plugin::ParamValues playedValues(const PlayerHost& m);
ModulePlay modulePlay(const PlayerHost& m);  // from those parameters and the preference of the ST table
// A project that plays the STE's DMA sound: an STE among its machines and a DMA sample loaded. A module on the
// ST, mixed for the YM, plays none.
bool projectPlaysDma(const plugin::ParamValues& values, const plugin::NonParamState& extras) noexcept;
// A STYM2149 file: a project as it is, a pattern or a Song over `values` and `base`; a kit or a patch library is
// refused (`error`: what it holds).
// On the heap (bug review 26/11/2026, 46): a whole project is over 250 KB, more than the stack of a worker thread
// on macOS (512 KB) holds two of.
using PlayedPtr = std::unique_ptr<PlayedProject>;
PlayedPtr stymProject(const plugin::NativeRead& r, const plugin::ParamValues& values,
                                         const plugin::NonParamState& base, std::string& error);
// An XM, MOD, S3M or OKT module converted as File > Import converts it, over `values` and `base`.
PlayedPtr moduleProject(std::span<const uint8_t> data, plugin::ModuleFormat format,
                                           const ModulePlay& how, const plugin::ParamValues& values,
                                           const plugin::NonParamState& base, std::string& error);
// A tracker song converted (maxYMiser, YM-Tracker, TTrak) over `values` and `base`.
// "Replay BIN" for a Replay BIN, "SYR" for a .SYR module alone, the kind the Players show.
const char* replayBinKind(std::span<const uint8_t> data) noexcept;
PlayedPtr convertedProject(
    const std::function<plugin::RegisterImportResult(plugin::NonParamState&)>& convert,
    const plugin::ParamValues& values, const plugin::NonParamState& base, plugin::PlayerFileTags tags, std::string& error);

// Owned by the window (MainWindow or PlayerWindow) and used on the message thread only. The conversions run as jobs on
// the window's worker thread with copies of what they need; their `done` part comes back on the message thread.
class TunePlayback {
public:
    // What the owner lends besides PlayerHost: all three must be set.
    struct Hooks {
        std::function<void()> shown;  // a tune loaded: shown in the player (after its start, when asked)
        // One job at a time on the worker thread, under the busy bee; false (and an alert) when one already runs.
        std::function<bool(BackgroundJob::Work, std::function<void()>)> startJob;
        std::function<bool()> exporting;  // a job runs
    };
    TunePlayback(PlayerHost& owner, Hooks hooks) : m_(owner), hooks_(std::move(hooks)) {}
    TunePlayback(const TunePlayback&) = delete;
    TunePlayback& operator=(const TunePlayback&) = delete;

    // File > Play...: the host's dialogue, then playPath.
    void playFile();
    // A file played by its path: read, then playBytes; an alert if it cannot be. `start`: playback starts once the
    // file is loaded (a converted file after its conversion).
    void playPath(const std::string& path, bool start = false);
    // The content of a file played: `bytes` the whole file, `path` for its name (and a maxYMiser song's voiceset).
    void playBytes(const std::string& bytes, const std::string& path);
    // A module (MOD, XM, S3M, OKT) the player holds plays again from its start, on the machine and through the table
    // now set.
    void replayModule();
    // Record of the export: the host's dialogue (`name` suggested, without its extension), then the render
    // written as it goes by the worker thread, alert at the end.
    void exportPlayer(const plugin::PlayerExportSettings& settings, const std::string& name);

    // The song and the voiceset of a maxYMiser file chosen (`bytes`, read from `path`, one or the other): the other one
    // is the file of the same name beside it (extension in capitals or not), or the one chosen in a second dialogue.
    using MaxYmUse = std::function<void(std::string_view song, std::string_view voices, const std::string& name)>;
    // `use` is called on the message thread with both files, possibly later (after the second dialogue), or never if
    // the user cancels it.
    static void maxYmPair(PlayerHost& m_, const std::string& path, const std::string& bytes, MaxYmUse use);
    // The score (.4V) and the samples (.SET) of a Quartet song chosen, one or the other: the other one beside
    // it or asked for; `use` gets the score then the set as one block, and the song's name.
    using QuartetUse = std::function<void(const std::string& both, const std::string& name)>;
    static void quartetPair(PlayerHost& m_, const std::string& path, const std::string& bytes, QuartetUse use);

private:
    PlayerHost& m_;  // the window: its host, desktop and alerts
    Hooks hooks_;
    bool playOnLoad_ = false;  // playPath(.., true): the next file shown in the player starts

    // A file loaded in the player: started if playOnLoad_, Computer set to STE for a DMA tune, then hooks_.shown.
    void shown();
    bool exporting() const { return hooks_.exporting && hooks_.exporting(); }
    bool startJob(BackgroundJob::Work work, std::function<void()> done) {
        return hooks_.startJob(std::move(work), std::move(done));
    }
    // One per kind of file playBytes recognises: each builds the project to play (on the worker for the tracker songs)
    // and ends in playProject; `name` is the name line shown in the player.
    void playStym(const plugin::NativeRead& r, const std::string& name);
    void playModule(std::span<const uint8_t> data, const std::string& name, plugin::ModuleFormat format);
    void playMaxYm(std::string_view songBytes, std::string_view voiceBytes, const std::string& name);
    void playYmt(std::shared_ptr<const ymio::YmtSong> song, const std::string& name);
    void playTtrak(std::shared_ptr<const ymio::TtrakModule> module, const std::string& name);
    void playArkos(std::shared_ptr<const ymio::ArkosSong> song, const std::string& name);
    void playReplayBin(std::span<const uint8_t> data, const std::string& name);
    void playConverted(std::function<plugin::RegisterImportResult(plugin::NonParamState&)> convert,
                       const std::string& name, plugin::PlayerFileTags tags);
    // Host::playProject with the project built; an alert when the host refuses it, otherwise shown().
    void playProject(const plugin::ParamValues& values, plugin::NonParamState& x, bool song, const std::string& name,
                     const plugin::PlayerFileTags& tags, const plugin::ProjectLength* length = nullptr);
};

}  // namespace stym::pluginui
