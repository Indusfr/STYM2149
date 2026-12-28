// STYM2149 — pluginui: a file played by the YM Player and the player's export (TunePlayback.h)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/TunePlayback.h"
#include "pluginui/TuneInfo.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "FileText.h"
#include "gemui/Alert.h"
#include "plugincore/ArkosImport.h"
#include "plugincore/Mapping.h"
#include "plugincore/MaxYmImport.h"
#include "plugincore/ProjectFiles.h"
#include "plugincore/ReplayBinImport.h"
#include "plugincore/TTrakImport.h"
#include "plugincore/XmImport.h"
#include "plugincore/YmtImport.h"
#include "ymio/Arkos.h"
#include "ymio/MaxYm.h"
#include "ymio/Quartet.h"
#include "ymio/TTrak.h"
#include "ymio/YmTracker.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using plugin::FileKind;
using namespace filetext;

plugin::ParamValues hostValues(const Host& host) {
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host.param(i);
    return v;
}

ymengine::YmTable stTable(const Host& host) {
    const std::string id = host.preference("playerStTable", kStTableIds[0]);
    for (size_t i = 0; i < kStTableIds.size(); ++i)
        if (id == kStTableIds[i]) return ymengine::YmTable(i);
    return ymengine::YmTable::Computed;
}

namespace {

// The alert of a file the player cannot take: its name and why.
void playRefusal(gemui::Desktop& desk, const std::string& fileName, const std::string& why) {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"The file cannot be played."}, {""}, {fileName}, {why}};
    gemui::Alert::open(desk, std::move(spec));
}

}  // namespace

void TunePlayback::shown() {
    // A file of the playlist starts once loaded: loading leaves the player stopped.
    if (std::exchange(playOnLoad_, false)) m_.host_.ymPlay(true);
    // A tune or a project with the STE's DMA sound (Indus, 12/11/2026 00:49): Computer on STE, in the Player and
    // the Player view (not in the Synth and Studio views, whose YM/MOD PLAYER window plays it as it is).
    if (m_.host_.ymPlayer().steDma) m_.steTuneLoaded();
    if (hooks_.shown) hooks_.shown();
}

// The player's project is recognised as a module by the end of its name line ("name  -  XM"); the file is read and
// converted again from session().playFile, starting at once if it was playing.
void TunePlayback::replayModule() {
    const Host::YmPlayer y = m_.host_.ymPlayer();
    const std::string file = m_.host_.session().playFile;
    if (!y.project || file.empty()) return;
    for (const plugin::ModuleFormat f :
         {plugin::ModuleFormat::Mod, plugin::ModuleFormat::Xm, plugin::ModuleFormat::S3m, plugin::ModuleFormat::Okt,
          plugin::ModuleFormat::Quartet}) {
        const std::string tail = std::string("  -  ") + plugin::moduleFormatName(f);
        if (y.name.size() > tail.size() && y.name.compare(y.name.size() - tail.size(), tail.size(), tail) == 0) {
            playPath(file, y.playing);
            return;
        }
    }
}

// File > Play...: one dialogue that shows every format the YM Player plays; the content of the file decides,
// never its extension (playBytes).
void TunePlayback::playFile() {
    Host::FileDialog d;
    d.title = "Play a file";
    d.patterns = PlayerHost::kPlayPatterns;
    d.path = m_.host_.session().playFile;
    m_.host_.chooseFileToOpen(d, [this](const std::string& path) { playPath(path); });
}

// Remembers the path as the last file played (the next dialogue opens there) and reads it whole, up to kMaxFileBytes.
void TunePlayback::playPath(const std::string& path, bool start) {
    playOnLoad_ = start;
    m_.host_.session().playFile = path;
    const std::optional<std::string> bytes = m_.host_.readFile(path, kMaxFileBytes);
    if (!bytes) {
        m_.showMessage("The file could not be read.");
        return;
    }
    playBytes(*bytes, path);
}

// The content of a file played: a YM dump, an SNDH file (a maXYmizer .SND too, played by its own
// routine) or an SC68 file goes to the YM Player as before (loadYm); a STYM2149 file (binary), a maxYMiser
// song, a YM-Tracker song, a TTrak module, an Arkos Tracker song, an XM, MOD, S3M or OKT module becomes a copy of the
// project that a second engine plays (playProject); anything else is refused with an alert. The tests go from the
// most specific signature to the least: a MOD has none, so it comes after the YM Player has refused the file.
void TunePlayback::playBytes(const std::string& bytes, const std::string& path) {
    const std::string name = baseName(path);
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    // STYM2149 file.
    if (plugin::isNativeFile(bytes)) {
        // On the heap: a NativeRead holds a whole project, over 200 KB.
        const std::unique_ptr<plugin::NativeRead> heap = plugin::readNativeFileOnHeap(bytes);
        const plugin::NativeRead& r = *heap;
        if (!r.ok) {
            playRefusal(m_.playerDesk(), name, r.newer ? "It comes from a newer STYM2149." : "Not a valid STYM2149 file.");
            return;
        }
        playStym(r, name);
        return;
    }
    // maxYMiser song and its voiceset, converted on the worker thread.
    if (isMys(bytes) || isMyv(bytes)) {
        maxYmPair(m_, path, bytes, [this](std::string_view song, std::string_view voices, const std::string& songName) {
            playMaxYm(song, voices, songName);
        });
        return;
    }
    // XM, OKT or S3M module: a signature.
    const std::optional<plugin::ModuleFormat> module = plugin::moduleFormat(data);
    if (module && *module != plugin::ModuleFormat::Mod) {
        playModule(data, name, *module);
        return;
    }
    // YM-Tracker song: "YMT1".
    if (bytes.rfind("YMT1", 0) == 0) {
        ymio::YmtParseResult parsed = ymio::parseYmt(data);
        if (!parsed.song) {
            playRefusal(m_.playerDesk(), name, parsed.error);
            return;
        }
        playYmt(std::make_shared<const ymio::YmtSong>(std::move(*parsed.song)), name);
        return;
    }
    // TTrak module: "GODMOD30".
    if (ymio::isTtrakModule(data)) {
        ymio::TtrakResult<ymio::TtrakModule> parsed = ymio::parseTtrakModule(data);
        if (!parsed.value) {
            playRefusal(m_.playerDesk(), name, parsed.error);
            return;
        }
        playTtrak(std::make_shared<const ymio::TtrakModule>(std::move(*parsed.value)), name);
        return;
    }
    // Arkos Tracker song: a ZIP archive of its XML, or the XML itself; a song of samples plays as a module.
    if (ymio::isArkosSong(data)) {
        ymio::ArkosParseResult parsed = ymio::parseArkos(data);
        if (!parsed.song) {
            playRefusal(m_.playerDesk(), name, parsed.error);
            return;
        }
        if (plugin::arkosModule(*parsed.song)) playModule(data, name, plugin::ModuleFormat::Arkos);
        else playArkos(std::make_shared<const ymio::ArkosSong>(std::move(*parsed.song)), name);
        return;
    }
    // Quartet score or samples: the other file beside it or asked for, then played as a module, through the YM
    // on the ST as a MOD is (Indus, 05/12/2026 15:45).
    if (ymio::looksLikeQuartetScore(data) || ymio::looksLikeQuartetSet(data)) {
        quartetPair(m_, path, bytes, [this](const std::string& both, const std::string& song) {
            const std::span<const uint8_t> d(reinterpret_cast<const uint8_t*>(both.data()), both.size());
            playModule(d, song, plugin::ModuleFormat::Quartet);
        });
        return;
    }
    // Replay BIN or .SYR module written by STYM2149 (Indus, 27/12/2026 09:25): imported as File > Import >
    // Replay BIN imports it, then played as a project.
    if (!plugin::replayBinModule(data).empty()) {
        playReplayBin(data, name);
        return;
    }
    // YM dump, SNDH or SC68 file, which the YM Player reads itself.
    const std::string error = m_.host_.loadYm(bytes, name);
    if (error.empty()) {
        shown();
        return;
    }
    if (error != "Unsupported file") {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{error}};
        gemui::Alert::open(m_.playerDesk(), std::move(spec));
        return;
    }
    // MOD module: no signature at its start, tried last.
    if (module) {
        playModule(data, name, *module);
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Unsupported file"},
                  {""},
                  {"Expected a YM, SNDH, SC68, maxYMiser, YM-Tracker,"},
                  {"TTrak, Arkos Tracker, XM, MOD, S3M, OKT, Replay BIN or STYM2149 file."}};
    gemui::Alert::open(m_.playerDesk(), std::move(spec));
}

bool projectPlaysDma(const plugin::ParamValues& values, const plugin::NonParamState& extras) noexcept {
    if ((plugin::steMachine(values) & ~ymengine::kSteMix) == 0) return false;
    return std::any_of(extras.dmaSamples.begin(), extras.dmaSamples.end(), [](const auto& s) { return !s.empty(); });
}

plugin::ParamValues playedValues(const PlayerHost& m) {
    plugin::ParamValues v = hostValues(m.host_);
    if (const int c = m.playerComputer(); c >= 0) {  // the Player view's own Computer
        v[size_t(plugin::paramIndex(plugin::Global::Computer))] = float(c);
        plugin::clockFollowsComputer(v, 0);
    }
    return v;
}

ModulePlay modulePlay(const PlayerHost& m) {
    const plugin::ParamValues v = playedValues(m);
    return {plugin::voiceMode(v), !plugin::steMachine(v), stTable(m.host_)};
}

PlayedPtr stymProject(const plugin::NativeRead& r, const plugin::ParamValues& values,
                      const plugin::NonParamState& base, std::string& error) {
    auto heap = std::make_unique<PlayedProject>();
    PlayedProject& p = *heap;
    p.values = values;
    p.extras = base;
    switch (r.kind) {
    case FileKind::Project:
        p.values = r.values;
        p.extras = r.extras;
        p.length = r.length;
        break;
    case FileKind::Pattern: {
        p.extras.seq.cur() = r.pattern;
        // The pattern's per-step effects (a step's own TRACK FX and MASTER FX) come with it.
        ymseq::StepFxSource src{&r.stepFx, &r.stepMaster, &r.pitchBank};
        ymseq::adoptStepFx(p.extras.seq, p.extras.seq.cur(), src);
        p.song = false;
        break;
    }
    case FileKind::Song: {
        bool on = false;
        plugin::applySongFile(r.song, p.extras.seq, on);
        if (r.song.hasTags) p.extras.tags = r.song.tags;  // its title, composer...
        if (r.length && plugin::lengthFits(*r.length, p.values)) p.length = r.length;  // B1
        break;
    }
    case FileKind::Kit:
    case FileKind::Patches:
    case FileKind::Preset: error = kHolds[size_t(r.kind)]; return nullptr;  // no music in a preset
    }
    return heap;
}

// A STYM2149 file played: a project as it is; a pattern or a Song over a copy of the current project.
void TunePlayback::playStym(const plugin::NativeRead& r, const std::string& name) {
    std::string holds;
    const PlayedPtr p = stymProject(r, playedValues(m_), m_.host_.extras(), holds);
    if (!p) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"Nothing to play in this file."}, {holds}};
        gemui::Alert::open(m_.playerDesk(), std::move(spec));
        return;
    }
    // Its title and composer from its header (Indus, 28/11/2026 00:13), not its file's name; a pattern, or a
    // Song without tags, played over the current project: not that project's.
    const bool own = r.kind == FileKind::Project || (r.kind == FileKind::Song && r.song.hasTags);
    plugin::PlayerFileTags tags;
    if (own) tags = {tagText(p->extras.tags.title), tagText(p->extras.tags.composer), false};
    playProject(p->values, p->extras, p->song, name + "  -  STYM2149", tags, p->length ? &*p->length : nullptr);
}

PlayedPtr moduleProject(std::span<const uint8_t> data, plugin::ModuleFormat format, const ModulePlay& how,
                        const plugin::ParamValues& values, const plugin::NonParamState& base, std::string& error) {
    auto heap = std::make_unique<PlayedProject>();
    PlayedProject& p = *heap;
    plugin::NonParamState& x = p.extras;
    // Computer ST (Indus, 05/11/2026 10:54-11:06): the YM plays the samples, mixed in software as the ST's
    // trackers do, so the copy plays in 3 channels (in 2x3 channels, the first chip); the STE plays them on its DMA.
    ymengine::VoiceMode mode = how.mode;
    if (how.st && ymengine::studioMode(mode)) mode = ymengine::VoiceMode::Authentic3;
    // Mixed for the YM: the STE's eight mix tracks (the import reads ymMix).
    auto convertSt = [&](ymengine::VoiceMode m) {
        x = base;
        if (how.st && !ymengine::studioMode(m)) x.global.ymMix = ymengine::kYmReplays[size_t(how.table)].volume;
        return plugin::importModule(format, data, m, x);
    };
    plugin::XmImportResult r = convertSt(mode);
    // More channels than the mode plays: the copy plays in 16 or 32 ch, without asking; on the ST too,
    // all its channels heard on the voices of those modes rather than eight through the YM.
    if (r.import && plugin::xmWantsStudio(*r.import)) r = convertSt(plugin::xmStudioMode(*r.import));
    if (!r.import) {
        error = r.error;
        return nullptr;
    }
    p.values = values;
    p.tags = {tagText(r.import->title), {}, true};
    plugin::xmImportValues(*r.import, p.values);
    // The DMA tracks it fills, mixed as WizzCat's Replay ST does at its recommended main volume, through the table of
    // Settings > ST table with its routine's replay.
    if (how.st && !ymengine::studioMode(r.import->mode)) {
        x.global.ymTable = how.table;
        x.global.ymMix = ymengine::kYmReplays[size_t(how.table)].volume;
        x.global.ymMixHz = ymengine::kYmReplays[size_t(how.table)].hz;
    }
    x.seq.select(0, false);
    return heap;
}

// An XM, MOD, S3M or OKT module played: converted as File > Import does it, on a copy of the project.
void TunePlayback::playModule(std::span<const uint8_t> data, const std::string& name, plugin::ModuleFormat format) {
    std::string error;
    const PlayedPtr p =
        moduleProject(data, format, modulePlay(m_), playedValues(m_), m_.host_.extras(), error);
    if (!p) {
        playRefusal(m_.playerDesk(), name, error);
        return;
    }
    playProject(p->values, p->extras, true, name + "  -  " + plugin::moduleFormatName(format), p->tags);
}

// A maxYMiser song played: read, then converted under the bee on a copy of the project as File > Import does it.
void TunePlayback::playMaxYm(std::string_view songBytes, std::string_view voiceBytes, const std::string& name) {
    auto span = [](std::string_view b) {
        return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(b.data()), b.size());
    };
    ymio::MaxYmResult<ymio::MysSong> song = ymio::parseMys(span(songBytes));
    ymio::MaxYmResult<ymio::MyvVoiceset> voices = ymio::parseMyv(span(voiceBytes));
    if (!song.value || !voices.value) {
        playRefusal(m_.playerDesk(), name, song.value ? voices.error : song.error);
        return;
    }
    auto tune = std::make_shared<const ymio::MaxYmSong>(ymio::MaxYmSong{std::move(*song.value), std::move(*voices.value)});
    playConverted([tune](plugin::NonParamState& x) { return plugin::importMaxYm(tune->song, tune->voices, x); },
                  name + "  -  maxYMiser", {});
}

// YM-Tracker, TTrak and Arkos Tracker songs, already parsed: converted on the worker thread with the tags they carry.
void TunePlayback::playYmt(std::shared_ptr<const ymio::YmtSong> song, const std::string& name) {
    playConverted([song](plugin::NonParamState& x) { return plugin::importYmt(*song, x); }, name + "  -  YM-Tracker",
                  {tagText(song->title), {}, false});
}

void TunePlayback::playTtrak(std::shared_ptr<const ymio::TtrakModule> module, const std::string& name) {
    playConverted([module](plugin::NonParamState& x) { return plugin::importTtrak(*module, x); }, name + "  -  TTrak",
                  {tagText(module->titleText()), tagText(module->authorText()), false});
}

void TunePlayback::playArkos(std::shared_ptr<const ymio::ArkosSong> song, const std::string& name) {
    playConverted([song](plugin::NonParamState& x) { return plugin::importArkos(*song, x); },
                  name + "  -  Arkos Tracker", {tagText(song->title), tagText(song->author), false});
}

// Its kind in the name: "Replay BIN" for the program, "SYR" for the module alone.
void TunePlayback::playReplayBin(std::span<const uint8_t> data, const std::string& name) {
    auto bytes = std::make_shared<const std::vector<uint8_t>>(data.begin(), data.end());
    playConverted([bytes](plugin::NonParamState& x) { return plugin::importReplayBin(*bytes, x); },
                  name + "  -  " + replayBinKind(data), {});
}

const char* replayBinKind(std::span<const uint8_t> data) noexcept {
    return plugin::replayBinModule(data).data() == data.data() ? "SYR" : "Replay BIN";
}

PlayedPtr convertedProject(const std::function<plugin::RegisterImportResult(plugin::NonParamState&)>& convert,
                           const plugin::ParamValues& values, const plugin::NonParamState& base,
                           plugin::PlayerFileTags tags, std::string& error) {
    auto heap = std::make_unique<PlayedProject>();
    PlayedProject& p = *heap;
    p.extras = base;
    const plugin::RegisterImportResult r = convert(p.extras);
    if (!r.import) {
        error = r.error;
        return nullptr;
    }
    p.values = values;
    p.tags = std::move(tags);
    plugin::registerImportValues(*r.import, p.values);
    p.extras.seq.select(0, false);
    return heap;
}

// A tracker song converted on the worker thread (registerImportValues for the settings), then played.
void TunePlayback::playConverted(std::function<plugin::RegisterImportResult(plugin::NonParamState&)> convert,
                                 const std::string& name, plugin::PlayerFileTags tags) {
    if (exporting()) {
        m_.showMessage("An export is already running.");
        return;
    }
    auto out = std::make_shared<PlayedPtr>();
    auto error = std::make_shared<std::string>();
    startJob(
        [convert = std::move(convert), v = playedValues(m_),
         x = std::make_shared<const plugin::NonParamState>(m_.host_.extras()), tags = std::move(tags), out,
         error](const std::atomic<bool>&) { *out = convertedProject(convert, v, *x, tags, *error); },
        [this, out, error, name] {
            if (!*out) {
                playRefusal(m_.playerDesk(), name.substr(0, name.find("  -  ")), *error);
                return;
            }
            PlayedProject& p = **out;
            playProject(p.values, p.extras, true, name, p.tags);
        });
}

// The copy of a project given to the YM Player, from the start of its Song, or of its current pattern when
// it has no Song (or `song` is false).
void TunePlayback::playProject(const plugin::ParamValues& values, plugin::NonParamState& x, bool song,
                               const std::string& name, const plugin::PlayerFileTags& tags,
                               const plugin::ProjectLength* length) {
    x.seq.viewBank = 0;
    const std::string error = m_.host_.playProject(values, x, song && !x.seq.song.entries.empty(), name, tags, length);
    if (!error.empty()) {
        playRefusal(m_.playerDesk(), name.substr(0, name.find("  -  ")), error);
        return;
    }
    shown();
}

// The song and the voiceset of a maxYMiser file chosen (`bytes`, read from `path`, one or the other): the other one is
// the file of the same name beside it (extension in capitals or not), or the one chosen in a second dialogue.
void TunePlayback::maxYmPair(PlayerHost& m_, const std::string& path, const std::string& bytes, MaxYmUse use) {
    const bool song = isMys(bytes);
    const size_t dot = path.find_last_of('.');
    const size_t slash = path.find_last_of("/\\");
    const std::string stem =
        dot != std::string::npos && (slash == std::string::npos || dot > slash) ? path.substr(0, dot) : path;
    auto load = [song, use](const std::string& first, const std::string& firstPath, const std::string& other,
                            const std::string& otherPath) {
        const std::string& songPath = song ? firstPath : otherPath;
        use(song ? first : other, song ? other : first, baseName(songPath));
    };
    if (const auto other = maxYmPartner(stem, song, [&](const std::string& f) { return m_.host_.readFile(f, kMaxYmBytes); })) {
        load(bytes, path, other->first, other->second);
        return;
    }
    Host::FileDialog o;
    o.title = song ? "Choose the voiceset (.MYV) of the song" : "Choose the song (.MYS) of the voiceset";
    o.patterns = song ? "*.myv;*.MYV" : "*.mys;*.MYS";
    o.path = path;
    auto first = std::make_shared<const std::string>(bytes);
    m_.host_.chooseFileToOpen(o, [&m_, first, path, load](const std::string& otherPath) {
        const std::optional<std::string> other = m_.host_.readFile(otherPath, kMaxYmBytes);
        if (!other) {
            m_.showMessage("The file could not be read.");
            return;
        }
        load(*first, path, *other, otherPath);
    });
}

// A Quartet file, its score (.4V) or its samples (.SET), one or the other (File > Import > Tracker song,
// File > Play): the other one is the file of the same name beside it (extension in capitals or not), otherwise the only one of its kind
// in the folder, otherwise the one chosen in a second dialogue (Indus, 05/12/2026 05:36). The score then the set go to
// `use` as one block of bytes, named after the score.
void TunePlayback::quartetPair(PlayerHost& m_, const std::string& path, const std::string& bytes, QuartetUse use) {
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    const bool score = ymio::looksLikeQuartetScore(data);
    const auto isOther = [score](const std::string& b) {
        const std::span<const uint8_t> d(reinterpret_cast<const uint8_t*>(b.data()), b.size());
        return score ? ymio::looksLikeQuartetSet(d) : ymio::looksLikeQuartetScore(d);
    };
    auto load = [score, use](const std::string& first, const std::string& firstPath, const std::string& other,
                              const std::string& otherPath) {
        const std::string& s = score ? first : other;
        const std::string& set = score ? other : first;
        std::string name = baseName(score ? firstPath : otherPath);
        if (const size_t dot = name.find_last_of('.'); dot != std::string::npos && dot > 0) name.resize(dot);
        use(s + set, name);
    };
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of("/\\");
    const bool hasDot = dot != std::string::npos && (slash == std::string::npos || dot > slash);
    const std::string stem = hasDot ? path.substr(0, dot) : path;
    const std::string folder = slash == std::string::npos ? std::string(".") : path.substr(0, slash);
    const std::vector<std::string> exts = score ? std::vector<std::string>{".SET", ".set", ".Set"}
                                                : std::vector<std::string>{".4V", ".4v"};
    for (const std::string& e : exts) {
        const std::optional<std::string> other = m_.host_.readFile(stem + e, plugin::kXmMaxBytes);
        if (other && isOther(*other)) {
            load(bytes, path, *other, stem + e);
            return;
        }
    }
    // The only file of the other kind in the folder.
    std::optional<std::pair<std::string, std::string>> only;
    int found = 0;
    for (const std::string& f : m_.host_.filesInFolder(folder)) {
        const size_t fd = f.find_last_of('.');
        if (fd == std::string::npos) continue;
        std::string ext = f.substr(fd);
        for (char& c : ext) c = char(std::toupper(uint8_t(c)));
        if (ext != (score ? ".SET" : ".4V")) continue;
        const std::optional<std::string> other = m_.host_.readFile(f, plugin::kXmMaxBytes);
        if (!other || !isOther(*other)) continue;
        if (++found > 1) break;
        only = std::pair{*other, f};
    }
    if (found == 1) {
        load(bytes, path, only->first, only->second);
        return;
    }
    Host::FileDialog o;
    o.title = score ? "Choose the samples (.SET) of the score" : "Choose the score (.4V) of the samples";
    o.patterns = score ? "*.set;*.SET" : "*.4v;*.4V";
    o.path = path;
    auto first = std::make_shared<const std::string>(bytes);
    m_.host_.chooseFileToOpen(o, [&m_, first, path, load, isOther](const std::string& otherPath) {
        const std::optional<std::string> other = m_.host_.readFile(otherPath, plugin::kXmMaxBytes);
        if (!other || !isOther(*other)) {
            m_.showMessage("The file could not be read.");
            return;
        }
        load(*first, path, *other, otherPath);
    });
}

// Record of the YM PLAYER window: like saveAudio, with the player's job (the tune or project it holds).
void TunePlayback::exportPlayer(const plugin::PlayerExportSettings& settings, const std::string& name) {
    if (exporting()) {
        m_.showMessage("An export is already running.");
        return;
    }
    Host::YmExportJob job = m_.host_.ymExportJob();
    if (!job) {
        m_.showMessage("Nothing to export.");
        return;
    }
    static constexpr std::array<const char*, 3> kExtensions = {".wav", ".flac", ".mp3"};
    const std::string ext = kExtensions[size_t(settings.format)];
    Host::FileDialog d;
    d.title = "Export the player's tune";
    d.patterns = "*" + ext;
    d.name = name + ext;
    m_.host_.chooseFileToSave(d, [this, settings, job, ext](const std::string& chosen) {
        const std::string path = plugin::ensureExtension(chosen, {ext});
        if (path.empty()) return;
        std::shared_ptr<ymio::ByteSink> sink = m_.host_.createFile(path);
        if (!sink) {
            gemui::Alert::Spec spec;
            spec.icon = gemui::AlertIcon::Stop;
            spec.lines = {{"The file could not be written:"}, {path}};
            gemui::Alert::open(m_.playerDesk(), std::move(spec));
            return;
        }
        auto out = std::make_shared<std::optional<plugin::AudioExport>>();
        startJob([job, settings, sink, out](const std::atomic<bool>& cancel) { *out = job(settings, *sink, cancel); },
                 [this, path, out, sink, settings] {
                     if (!*out) return;  // cancelled: the temporary copy is dropped
                     const plugin::AudioExport& a = **out;
                     gemui::Alert::Spec spec;
                     spec.icon = gemui::AlertIcon::Stop;
                     if (a.failed || !sink->commit()) {
                         spec.lines = {{"The file could not be written:"}, {path}};
                         gemui::Alert::open(m_.playerDesk(), std::move(spec));
                         return;
                     }
                     // "FLAC, 24-bit, 44.1 kHz, 3:00."
                     std::string what;
                     switch (settings.format) {
                     case plugin::PlayerFormat::Wav:
                         what = std::string("WAV, ") + kWavFormatNames[size_t(settings.wav)];
                         break;
                     case plugin::PlayerFormat::Flac:
                         what = std::string("FLAC, ") + (settings.flacBits == 24 ? "24-bit" : "16-bit");
                         break;
                     case plugin::PlayerFormat::Mp3: what = "MP3, " + std::to_string(settings.mp3Kbps) + " kbps"; break;
                     }
                     what += ", " + kHz(plugin::playerExportRate(settings)) + ", " + duration(a.seconds) + ".";
                     spec.icon = gemui::AlertIcon::Note;
                     spec.lines = {{"Audio exported"}, {""}, {baseName(path)}, {what}};
                     if (a.truncated)
                         spec.lines.push_back({a.seconds >= plugin::kOfflineMaxSeconds - 1
                                                   ? "The tune was longer than one hour and has been cut."
                                                   : "The file reached its 4 GB limit and has been cut."});
                     gemui::Alert::open(m_.playerDesk(), std::move(spec));
                 });
    });
}

}  // namespace stym::pluginui
