// STYM2149 — pluginui: the STYM2149 Player on the command line (PlayerCli.h)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// parse() turns the arguments into Options; run() opens each file as the Player's File > Play does (openItem: a tune
// for the YM Player or a converted project), then lists it, exports it with the Player's export (render) or plays it
// by exporting a 32-bit float WAV into a StreamSink that feeds the caller's FrameSink. Everything runs on the caller's
// thread; Ctrl+C is the caller's atomic flag (Io::cancel), polled between files and inside the renders.
#include "pluginui/PlayerCli.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <span>
#include <set>
#include <utility>

#include "FileText.h"
#include "plugincore/ArkosImport.h"
#include "plugincore/Mapping.h"
#include "plugincore/MaxYmImport.h"
#include "plugincore/Offline.h"
#include "plugincore/ProjectFiles.h"
#include "plugincore/ReplayBinImport.h"
#include "plugincore/RegisterImport.h"
#include "plugincore/TTrakImport.h"
#include "plugincore/XmImport.h"
#include "plugincore/YmTune.h"
#include "plugincore/YmtImport.h"
#include "pluginui/PlayerView.h"
#include "pluginui/TuneInfo.h"
#include "pluginui/TunePlayback.h"
#include "ymio/Arkos.h"
#include "ymio/ByteSink.h"
#include "ymio/MaxYm.h"
#include "ymio/TTrak.h"
#include "ymio/Wav.h"
#include "ymio/YmTracker.h"

namespace stym::pluginui::cli {

namespace {

using namespace filetext;

// ASCII lower case (extensions, option values).
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ".ext" in lower case, "" when the name has no dot.
std::string extensionOf(const std::string& path) {
    const std::string name = baseName(path);
    const size_t dot = name.find_last_of('.');
    return dot == std::string::npos ? std::string() : lower(name.substr(dot));
}

// The folder of a path with its trailing separator ("" for a bare name): relative playlist entries are joined to it.
std::string folderOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
}

// A plain decimal number of at most 9 digits (no sign, no blank), so that it fits an int.
std::optional<int> number(const std::string& s) {
    if (s.empty() || s.size() > 9) return std::nullopt;
    int n = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return std::nullopt;
        n = n * 10 + (c - '0');
    }
    return n;
}

std::optional<double> seconds(const std::string& s) {
    // "90", "1:30", "2.5"
    const size_t colon = s.find(':');
    if (colon != std::string::npos) {
        const std::optional<int> m = number(s.substr(0, colon)), sec = number(s.substr(colon + 1));
        if (!m || !sec || *sec >= 60) return std::nullopt;
        return *m * 60.0 + *sec;
    }
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || end == nullptr || *end != 0 || !(v >= 0)) return std::nullopt;
    return v;
}

// "m:ss", or "h:mm:ss" from an hour.
std::string clock(double s) {
    const int t = int(s + 0.5);
    char buf[32];
    if (t >= 3600) std::snprintf(buf, sizeof buf, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    else std::snprintf(buf, sizeof buf, "%d:%02d", t / 60, t % 60);
    return buf;
}

bool cancelled(const Io& io) { return io.cancel && io.cancel->load(std::memory_order_relaxed); }

// A file opened: a tune for the YM Player, or a project as File > Play converts it.
struct Item {
    std::string path, name, kind;  // kind: the format shown ("YM6", "SNDH", "XM", "maxYMiser"...)
    std::string title, author;
    std::shared_ptr<const plugin::YmTune> tune;  // a tune for the YM Player, or
    std::shared_ptr<PlayedProject> project;      // a project (on the heap, 46); exactly one is set
};

// The parameters a file plays with: the plugin's defaults, the Computer as --machine says.
plugin::ParamValues baseValues(const Options& o, bool steTune) {
    plugin::ParamValues v = plugin::defaultValues();
    // The Player's Computer: ST by default, STE for a tune that plays the DMA sound unless told.
    const bool ste = o.ste.value_or(steTune);
    v[size_t(plugin::paramIndex(plugin::Global::Computer))] = ste ? 1.0f : 0.0f;
    return v;
}

// Reads and recognises one file; nullopt with `error` (lower case, for "path: error") when it cannot be played. The
// conversions run here, on the caller's thread, over the default project (no host, no current project).
std::optional<Item> openItem(const std::string& path, const Options& o, Io& io, std::string& error) {
    const std::optional<std::string> read = io.read(path, kMaxFileBytes);
    if (!read) {
        error = "cannot be read";
        return std::nullopt;
    }
    const std::string& bytes = *read;
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    Item it;
    it.path = path;
    it.name = baseName(path);
    const plugin::ParamValues values = baseValues(o, false);
    const plugin::NonParamState base;
    auto converted = [&](const std::function<plugin::RegisterImportResult(plugin::NonParamState&)>& convert,
                         plugin::PlayerFileTags tags, const char* kind) -> std::optional<Item> {
        it.project = convertedProject(convert, values, base, std::move(tags), error);
        if (!it.project) return std::nullopt;
        it.kind = kind;
        it.title = it.project->tags.title;
        it.author = it.project->tags.author;
        return it;
    };
    // The order of TunePlayback::playBytes: the content decides, never the extension.
    if (plugin::isNativeFile(bytes)) {
        const std::unique_ptr<plugin::NativeRead> r = plugin::readNativeFileOnHeap(bytes);
        if (!r->ok) {
            error = r->newer ? "it comes from a newer STYM2149" : "not a valid STYM2149 file";
            return std::nullopt;
        }
        it.project = stymProject(*r, values, base, error);
        if (!it.project) return std::nullopt;
        it.kind = "STYM2149";
        return it;
    }
    if (isMys(bytes) || isMyv(bytes)) {
        // The song and its voiceset, the other one the file of the same name beside it.
        const bool song = isMys(bytes);
        const size_t dot = path.find_last_of('.');
        const std::string stem = dot != std::string::npos && dot > folderOf(path).size() ? path.substr(0, dot) : path;
        std::optional<std::string> other;
        if (auto p = maxYmPartner(stem, song, [&](const std::string& f) { return io.read(f, kMaxYmBytes); }))
            other = std::move(p->first);
        if (!other) {
            error = song ? "its voiceset (.MYV) is not beside it" : "its song (.MYS) is not beside it";
            return std::nullopt;
        }
        const std::string& s = song ? bytes : *other;
        const std::string& v = song ? *other : bytes;
        auto span = [](const std::string& b) {
            return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(b.data()), b.size());
        };
        ymio::MaxYmResult<ymio::MysSong> ms = ymio::parseMys(span(s));
        ymio::MaxYmResult<ymio::MyvVoiceset> mv = ymio::parseMyv(span(v));
        if (!ms.value || !mv.value) {
            error = ms.value ? mv.error : ms.error;
            return std::nullopt;
        }
        auto tune = std::make_shared<const ymio::MaxYmSong>(ymio::MaxYmSong{std::move(*ms.value), std::move(*mv.value)});
        return converted([tune](plugin::NonParamState& x) { return plugin::importMaxYm(tune->song, tune->voices, x); },
                         {}, "maxYMiser");
    }
    const ModulePlay how{ymengine::VoiceMode::Authentic3, !o.ste.value_or(false), o.table};
    auto module = [&](plugin::ModuleFormat format) -> std::optional<Item> {
        it.project = moduleProject(data, format, how, values, base, error);
        if (!it.project) return std::nullopt;
        it.kind = plugin::moduleFormatName(format);
        it.title = it.project->tags.title;
        return it;
    };
    const std::optional<plugin::ModuleFormat> mod = plugin::moduleFormat(data);
    if (mod && *mod != plugin::ModuleFormat::Mod) return module(*mod);
    if (bytes.rfind("YMT1", 0) == 0) {
        ymio::YmtParseResult parsed = ymio::parseYmt(data);
        if (!parsed.song) {
            error = parsed.error;
            return std::nullopt;
        }
        auto song = std::make_shared<const ymio::YmtSong>(std::move(*parsed.song));
        return converted([song](plugin::NonParamState& x) { return plugin::importYmt(*song, x); },
                         {tagText(song->title), {}, false}, "YM-Tracker");
    }
    if (ymio::isTtrakModule(data)) {
        ymio::TtrakResult<ymio::TtrakModule> parsed = ymio::parseTtrakModule(data);
        if (!parsed.value) {
            error = parsed.error;
            return std::nullopt;
        }
        auto m = std::make_shared<const ymio::TtrakModule>(std::move(*parsed.value));
        return converted([m](plugin::NonParamState& x) { return plugin::importTtrak(*m, x); },
                         {tagText(m->titleText()), tagText(m->authorText()), false}, "TTrak");
    }
    if (ymio::isArkosSong(data)) {
        ymio::ArkosParseResult parsed = ymio::parseArkos(data);
        if (!parsed.song) {
            error = parsed.error;
            return std::nullopt;
        }
        if (plugin::arkosModule(*parsed.song)) return module(plugin::ModuleFormat::Arkos);
        auto song = std::make_shared<const ymio::ArkosSong>(std::move(*parsed.song));
        return converted([song](plugin::NonParamState& x) { return plugin::importArkos(*song, x); },
                         {tagText(song->title), tagText(song->author), false}, "Arkos Tracker");
    }
    // Replay BIN or .SYR module of STYM2149: imported as the Studio imports it.
    if (!plugin::replayBinModule(data).empty()) {
        auto bin = std::make_shared<const std::vector<uint8_t>>(data.begin(), data.end());
        return converted([bin](plugin::NonParamState& x) { return plugin::importReplayBin(*bin, x); }, {},
                         replayBinKind(data));
    }
    plugin::YmTuneLoad load = plugin::loadYmTune(data, it.name);
    if (load.tune) {
        it.tune = std::move(load.tune);
        it.kind = it.tune->ym ? (it.tune->ym->source.empty() ? ymio::formatName(it.tune->ym->format)
                                                             : it.tune->ym->source.c_str())
                  : it.tune->sndh->format == ymio::SndhFile::Format::Sc68 ? "SC68"
                                                                           : "SNDH";
        it.title = tagText(it.tune->title());
        it.author = tagText(it.tune->author());
        return it;
    }
    if (load.error == "Unsupported file" && mod) return module(*mod);
    error = load.error == "Unsupported file"
                ? "not a YM, SNDH, SC68, PT3, VGM, maxYMiser, YM-Tracker, TTrak, Arkos Tracker, XM, MOD, S3M, OKT, Replay BIN or "
                  "STYM2149 file"
                : load.error;
    return std::nullopt;
}

// Length of one pass of a tune's subsong at the speed asked, in seconds (0: unknown).
double passSeconds(const plugin::YmTune& t, int subsong, int speed) {
    const uint32_t frames = t.ym ? t.ym->frameCount : t.frames(subsong);
    const int rate = std::max(1, t.frameRate(subsong));
    return frames == 0 ? 0.0 : double(frames) / rate * 100.0 / speed;
}

// A WAV in 32-bit float written by the export, read back as it comes into the audio output. The bytes after the
// header are interleaved stereo float32 frames (little-endian, read with memcpy, so a little-endian host is assumed);
// they are gathered 1024 frames at a time and handed to FrameSink::write, which blocks while the output is full.
class StreamSink final : public ymio::ByteSink {
public:
    explicit StreamSink(FrameSink& out) : out_(out) {}
    bool write(std::span<const uint8_t> bytes) override {
        // The header first (58 bytes in float), then the frames; its rewrite at the end (a seek back) is dropped.
        uint64_t at = pos_;
        pos_ += bytes.size();
        size_ = std::max(size_, pos_);
        if (at < end_) return ok_;  // a rewrite of what was already played (the header at the end)
        end_ = pos_;
        size_t skip = 0;
        if (at < kHeader) skip = size_t(std::min<uint64_t>(kHeader - at, bytes.size()));
        for (size_t i = skip; i < bytes.size(); ++i) {
            pending_[fill_++] = bytes[i];
            if (fill_ == 8) {
                float l, r;
                std::memcpy(&l, pending_, 4);
                std::memcpy(&r, pending_ + 4, 4);
                left_.push_back(l);
                right_.push_back(r);
                fill_ = 0;
                if (left_.size() >= 1024) ok_ = flush() && ok_;
            }
        }
        return ok_;
    }
    bool seek(uint64_t position) override {
        pos_ = position;
        return true;
    }
    uint64_t position() const override { return pos_; }
    uint64_t size() const override { return size_; }
    bool ok() const override { return ok_; }
    bool commit() override { return flush() && ok_; }
    bool flush() {
        if (left_.empty()) return ok_;
        const bool w = out_.write(left_.data(), right_.data(), uint32_t(left_.size()));
        left_.clear();
        right_.clear();
        if (!w) ok_ = false;
        return ok_;
    }

private:
    static constexpr uint64_t kHeader = 58;  // ymio::wavHeader in float
    FrameSink& out_;
    uint64_t pos_ = 0, size_ = 0, end_ = 0;
    uint8_t pending_[8] = {};
    int fill_ = 0;
    std::vector<float> left_, right_;
    bool ok_ = true;
};

// The extension of an export format, and the format of an extension or a --format value ("flac", ".flac").
const char* formatExtension(plugin::PlayerFormat f) {
    switch (f) {
    case plugin::PlayerFormat::Flac: return ".flac";
    case plugin::PlayerFormat::Mp3: return ".mp3";
    default: return ".wav";
    }
}

std::optional<plugin::PlayerFormat> formatOf(const std::string& s) {
    const std::string e = lower(s);
    if (e == "wav" || e == ".wav") return plugin::PlayerFormat::Wav;
    if (e == "flac" || e == ".flac") return plugin::PlayerFormat::Flac;
    if (e == "mp3" || e == ".mp3") return plugin::PlayerFormat::Mp3;
    return std::nullopt;
}

// One render: a subsong of a tune, or the project, into `sink`.
std::optional<plugin::AudioExport> render(const Item& it, int subsong, const Options& o,
                                          const plugin::PlayerExportSettings& s, ymio::ByteSink& sink, Io& io) {
    if (it.tune) {
        const plugin::ParamValues v = baseValues(o, it.tune->steDma);
        return plugin::exportTune(it.tune, subsong, v, s, sink, io.cancel);
    }
    const PlayedProject& p = *it.project;
    const bool song = p.song && !p.extras.seq.song.entries.empty();
    const auto heap = std::make_unique<plugin::NonParamState>(p.extras);  // over 250 KB: not on a stack (46)
    plugin::NonParamState& x = *heap;
    x.seq.viewBank = 0;
    return plugin::exportProject(song ? plugin::OfflineRender::Source::Song : plugin::OfflineRender::Source::Pattern,
                                 p.values, x, s, p.tags, sink, io.cancel);
}

// The subsongs to play of a file.
// A playlist's entry (83, Indus 26/11/2026 21:23 « Oui »): the subsongs it names (#STYM2149-SUBSONG) play in
// their order unless --subsong says otherwise; those it removed (#STYM2149-REMOVED) are left out of every one.
std::vector<int> subsongsOf(const Item& it, const Options& o, const std::string& entry) {
    if (!it.tune) return {1};
    const int n = it.tune->subsongs();
    const auto gone = o.removed.find(PlayerView::filePath(entry));
    const auto kept = [&](int k) { return k >= 1 && k <= n && (gone == o.removed.end() || !gone->second.count(k)); };
    if (const std::vector<int> only = PlayerView::entrySubsongs(entry); !only.empty() && o.subsong <= 0) {
        std::vector<int> out;
        for (const int k : only)
            if (kept(k)) out.push_back(k);
        return out;
    }
    if (o.subsong < 0) {
        std::vector<int> all;
        for (int k = 1; k <= n; ++k)
            if (kept(k)) all.push_back(k);
        return all;
    }
    if (o.subsong > 0) return {std::min(o.subsong, n)};
    return {it.tune->defaultSubsong()};
}

// The line printed before a file: "name  [kind]  title - author  (subsong n/total)".
std::string heading(const Item& it, int subsong) {
    std::string s = it.name + "  [" + it.kind + "]";
    if (!it.title.empty()) s += "  " + it.title;
    if (!it.author.empty()) s += " - " + it.author;
    if (it.tune && it.tune->subsongs() > 1)
        s += "  (subsong " + std::to_string(subsong) + "/" + std::to_string(it.tune->subsongs()) + ")";
    return s;
}

// The passes of a title: --loops, otherwise the playlist's own (0: on and on), otherwise 1.
int loopsOf(const Item& it, int subsong, const Options& o) {
    if (o.loopsGiven || o.playlistLoops.empty()) return o.loops;
    if (const auto f = o.playlistLoops.find(it.path + '\t' + std::to_string(subsong)); f != o.playlistLoops.end())
        return f->second;
    if (const auto f = o.playlistLoops.find(it.path); f != o.playlistLoops.end()) return f->second;
    return o.loops;
}

// The settings of one pass, or of `loops` passes of a tune of known length.
plugin::PlayerExportSettings settingsFor(const Item& it, int subsong, const Options& o, uint32_t rate) {
    plugin::PlayerExportSettings s;
    s.rate = rate;
    s.speed = o.speed;
    s.seconds = o.seconds;
    s.fade = o.fade;
    s.asHeard = !o.raw;
    s.speaker = o.raw ? 0 : o.speaker;  // --raw wins over --speaker
    if (it.tune) {
        double pass = passSeconds(*it.tune, subsong, o.speed);
        // A tune without its length: measured until its loop, else --seconds of music.
        if (pass <= 0 && plugin::measureTuneLength(*it.tune, subsong) > 0) pass = passSeconds(*it.tune, subsong, o.speed);
        const int loops = loopsOf(it, subsong, o);
        if (pass <= 0 || loops == 0) {
            s.loop = true;  // unknown length, or on and on: --seconds of music
        } else if (loops > 1) {
            s.loop = true;
            s.seconds = std::min(plugin::kOfflineMaxSeconds, pass * loops);
        }
    }
    return s;
}

// --list: what each file is, its tags, and for a tune the length and replay rate of each subsong (nothing rendered).
// A list of several titles (a playlist): each one numbered, then their count and total length (a pass of
// each subsong that plays), the titles of unknown length told apart.
int list(const std::vector<std::string>& files, const Options& o, Io& io) {
    int status = 0;
    const bool numbered = files.size() > 1;
    double total = 0;
    int unknown = 0;
    for (size_t at = 0; at < files.size(); ++at) {
        const std::string& f = files[at];
        if (cancelled(io)) return 130;
        std::string error;
        const std::optional<Item> it = openItem(PlayerView::filePath(f), o, io, error);
        if (!it) {
            io.err(PlayerView::filePath(f) + ": " + error);
            status = 1;
            ++unknown;
            continue;
        }
        std::string line = (numbered ? std::to_string(at + 1) + "/" + std::to_string(files.size()) + "  " : "") +
                           it->name + "\n  format: " + it->kind;
        if (!it->title.empty()) line += "\n  title: " + it->title;
        if (!it->author.empty()) line += "\n  author: " + it->author;
        if (it->tune) {
            const int n = it->tune->subsongs();
            line += "\n  subsongs: " + std::to_string(n) + " (default " + std::to_string(it->tune->defaultSubsong()) +
                    ")";
            for (int k = 1; k <= n; ++k) {
                const double pass = passSeconds(*it->tune, k, 100);
                line += "\n    " + std::to_string(k) + "  " + (pass > 0 ? clock(pass) : std::string("length unknown")) +
                        "  " + std::to_string(it->tune->frameRate(k)) + " Hz";
            }
            if (it->tune->steDma) line += "\n  plays the STE DMA sound";
            for (const int k : subsongsOf(*it, o, f)) {
                const double pass = passSeconds(*it->tune, k, o.speed);
                if (pass > 0) total += pass;
                else ++unknown;
            }
        } else {
            const bool song = it->project->song && !it->project->extras.seq.song.entries.empty();
            line += "\n  plays as a project (" + std::string(song ? "its Song" : "its pattern") + ")";
            // Its length measured (about a hundred times faster than real time) for a list, or its file's.
            if (numbered || (it->project->length && it->project->song)) {
                // The one its file holds, else measured, unless --no-length.
                const std::atomic<bool> never{false};
                const std::optional<plugin::ProjectLength> l =
                    it->project->length && it->project->song ? it->project->length
                    : o.noLength ? std::nullopt
                                 : plugin::measureProject(it->project->values, it->project->extras, song,
                                                          io.cancel ? *io.cancel : never);
                if (l && l->frames) {
                    const double pass = l->frames / 50.0 * 100.0 / o.speed;
                    line += "\n  length: " + clock(pass);
                    total += pass;
                } else {
                    ++unknown;
                }
            }
        }
        io.out(line);
    }
    if (numbered)
        io.out(std::to_string(files.size()) + " titles, " + clock(total) + " in all (a pass of each)" +
               (unknown ? ", " + std::to_string(unknown) + " of unknown length not counted" : std::string()));
    return status;
}

// --playlist-out: the list, playlists opened and --shuffle/--start applied, written as the Player writes its
// playlists (#EXTM3U, its #STYM2149 lines), nothing played.
int writePlaylist(const std::vector<std::string>& files, const Options& o, Io& io) {
    // Each path from the current folder, as the Player's Save playlist writes them (review): a relative one
    // would be read from the playlist's own folder. Its subsongs, removed subsongs and Loops follow it.
    std::vector<std::string> list;
    std::map<std::string, std::set<int>> removed;
    std::map<std::string, int> loops;
    const auto full = [&io](const std::string& p) { return io.absolute ? io.absolute(p) : p; };
    for (const std::string& e : files) {
        const std::string path = PlayerView::filePath(e), to = full(path);
        list.push_back(to + e.substr(path.size()));
        if (const auto r = o.removed.find(path); r != o.removed.end()) removed[to] = r->second;
    }
    for (const auto& [k, n] : o.playlistLoops) {
        const size_t tab = k.find('\t');
        loops[full(k.substr(0, tab)) + (tab == std::string::npos ? std::string() : k.substr(tab))] = n;
    }
    const std::string text = PlayerView::m3uOf(list, removed, loops);
    const std::shared_ptr<ymio::ByteSink> out = io.createFile ? io.createFile(o.playlistOut) : nullptr;
    if (!out || !out->write(std::span(reinterpret_cast<const uint8_t*>(text.data()), text.size())) || !out->commit()) {
        io.err(o.playlistOut + ": cannot be written");
        return 1;
    }
    if (!o.quiet) io.out(o.playlistOut + ": " + std::to_string(files.size()) + " titles");
    return 0;
}

// --shuffle: the titles in a random order, `first` (an index, -1: none) kept at the head.
std::vector<std::string> shuffled(std::vector<std::string> files, int first, std::mt19937& draw) {
    if (first >= 0 && first < int(files.size())) std::rotate(files.begin(), files.begin() + first, files.begin() + first + 1);
    std::shuffle(files.begin() + (first >= 0 ? 1 : 0), files.end(), draw);
    return files;
}

// --export: every file opened first (the jobs: a file and a subsong each), then rendered one after the other.
int exportFiles(const std::vector<std::string>& files, const Options& o, Io& io) {
    int status = 0;
    const uint32_t rate = o.rate ? o.rate : 48000;
    // One input and a file named: that file; otherwise a folder, each file named as Record all names them.
    std::vector<std::pair<Item, int>> jobs;
    for (const std::string& f : files) {
        std::string error;
        std::optional<Item> it = openItem(PlayerView::filePath(f), o, io, error);
        if (!it) {
            io.err(PlayerView::filePath(f) + ": " + error);
            status = 1;
            continue;
        }
        for (int k : subsongsOf(*it, o, f)) jobs.emplace_back(*it, k);
    }
    const bool folder = io.isFolder(o.output) || (!o.output.empty() && (o.output.back() == '/' || o.output.back() == '\\'));
    if (!folder && jobs.size() > 1) {
        io.err("--export: several files to write, give a folder");
        return 2;
    }
    std::set<std::string> taken;  // the names written by this run, caseless (57)
    for (const auto& [it, subsong] : jobs) {
        if (cancelled(io)) return 130;
        plugin::PlayerExportSettings s = settingsFor(it, subsong, o, rate);
        std::string path = o.output;
        if (folder) {
            s.format = o.format;
            const int subs = it.tune ? it.tune->subsongs() : 1;
            std::string dir = o.output;
            if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') dir += '/';
            // Two titles of the same name: " (2)", " (3)"... as Record all names them.
            const std::string name = plugin::playerExportName(it.title, it.author, it.name, subsong, subs);
            const std::string ext = formatExtension(s.format);
            std::string file = name + ext;
            auto low = [](std::string x) {
                for (char& c : x) c = char(std::tolower(static_cast<unsigned char>(c)));
                return x;
            };
            for (int k = 2; taken.count(low(file)); ++k) file = name + " (" + std::to_string(k) + ")" + ext;
            taken.insert(low(file));
            path = dir + file;
        } else {
            s.format = formatOf(extensionOf(path)).value_or(o.format);
            if (!formatOf(extensionOf(path))) path += formatExtension(s.format);
        }
        if (s.format == plugin::PlayerFormat::Mp3) s.rate = plugin::playerExportRate(s);
        std::shared_ptr<ymio::ByteSink> sink = io.createFile(path);
        if (!sink) {
            io.err(path + ": cannot be written");
            status = 1;
            continue;
        }
        if (!o.quiet) io.out(heading(it, subsong) + "  ->  " + path);
        const std::optional<plugin::AudioExport> a = render(it, subsong, o, s, *sink, io);
        if (!a) return 130;
        if (a->failed || !sink->commit()) {
            io.err(path + ": cannot be written");
            status = 1;
            continue;
        }
        if (!o.quiet) io.out("  " + clock(a->seconds) + (a->truncated ? " (cut at one hour)" : ""));
    }
    return status;
}

// --play: each file rendered straight into the audio output, at the output's rate; with --forever the list again.
int play(const std::vector<std::string>& files, const Options& o, Io& io) {
    std::unique_ptr<FrameSink> out = io.openAudio(o.rate);
    if (!out) return 1;
    int status = 0;
    bool any = false;
    // --start N: the first round from its title N (in a random order, that title first), the next ones whole.
    std::mt19937 draw(io.seed ? io.seed : std::random_device{}());
    int first = o.start - 1;
    do {
        const std::vector<std::string> round =
            o.shuffle ? shuffled(files, first, draw)
                      : std::vector<std::string>(files.begin() + std::min<size_t>(size_t(first), files.size()), files.end());
        first = o.shuffle ? -1 : 0;
        for (const std::string& f : round) {
            if (cancelled(io)) return 130;
            std::string error;
            const std::optional<Item> it = openItem(PlayerView::filePath(f), o, io, error);
            if (!it) {
                io.err(PlayerView::filePath(f) + ": " + error);
                status = 1;
                continue;
            }
            for (int subsong : subsongsOf(*it, o, f)) {
                plugin::PlayerExportSettings s = settingsFor(*it, subsong, o, out->rate());
                s.format = plugin::PlayerFormat::Wav;
                s.wav = ymio::WavFormat::Float32;
                s.tags = false;
                if (!o.quiet) io.out(heading(*it, subsong));
                // A tune of known length plays its loops in one render; a project, one pass each time.
                const int passes = it->tune ? 1 : std::max(1, loopsOf(*it, subsong, o));
                for (int k = 0; k < passes; ++k) {
                    StreamSink sink(*out);
                    const std::optional<plugin::AudioExport> a = render(*it, subsong, o, s, sink, io);
                    if (!a || cancelled(io)) return 130;
                    // The audio output gone (a device unplugged or closed): said, and nothing more is played, not
                    // even with --forever (review 22/11/2026, R58).
                    if (a->failed || !sink.commit()) {
                        io.err("The audio output stopped.");
                        return 1;
                    }
                    any = true;
                    if (!o.quiet && k + 1 == passes) io.out("  " + clock(a->seconds * passes));
                }
            }
        }
    } while (o.forever && any && !cancelled(io));
    out->drain();
    return cancelled(io) ? 130 : status;
}

}  // namespace

// Only the action options count: a bare file name, or any other option alone, opens the window.
bool wanted(const std::vector<std::string>& args) {
    for (const std::string& a : args)
        if (a == "--play" || a == "--list" || a == "--export" || a.rfind("--export=", 0) == 0 || a == "--help" ||
            a == "-h" || a == "--version" || a == "-V" || a == "--playlist-out" || a.rfind("--playlist-out=", 0) == 0)
            return true;
    return false;
}

Options parse(const std::vector<std::string>& args) {
    Options o;
    // Only the first error is kept. --help wins over everything, --version over the actions; two different actions
    // are an error.
    auto fail = [&o](std::string why) {
        if (o.error.empty()) o.error = std::move(why);
    };
    auto set = [&o, &fail](Action a) {
        if (o.action != Action::None && o.action != a && o.action != Action::Help && o.action != Action::Version)
            fail("--play, --list, --export and --playlist-out cannot be combined");
        if (o.action != Action::Help && o.action != Action::Version) o.action = a;
    };
    for (size_t i = 0; i < args.size(); ++i) {
        // "--opt=value" or "--opt value"; next() takes the value from either form.
        std::string a = args[i], value;
        bool inlineValue = false;
        if (a.rfind("--", 0) == 0) {
            const size_t eq = a.find('=');
            if (eq != std::string::npos) {
                value = a.substr(eq + 1);
                a = a.substr(0, eq);
                inlineValue = true;
            }
        }
        auto next = [&](const char* what) -> std::optional<std::string> {
            if (inlineValue) return value;
            if (i + 1 >= args.size()) {
                fail(std::string(a) + ": " + what + " expected");
                return std::nullopt;
            }
            return args[++i];
        };
        if (a == "--play") {
            set(Action::Play);
        } else if (a == "--list") {
            set(Action::List);
        } else if (a == "--export") {
            set(Action::Export);
            if (const auto v = next("a file or a folder")) o.output = *v;
        } else if (a == "--playlist-out") {
            set(Action::Playlist);
            if (const auto v = next("a playlist file (.m3u)")) o.playlistOut = *v;
        } else if (a == "--shuffle") {
            o.shuffle = true;
        } else if (a == "--no-length") {
            o.noLength = true;
        } else if (a == "--start") {
            if (const auto v = next("a title's number")) {
                if (const std::optional<int> n = number(*v); n && *n >= 1) o.start = *n;
                else fail("--start: a title's number, from 1");
            }
        } else if (a == "--help" || a == "-h") {
            o.action = Action::Help;
        } else if (a == "--version" || a == "-V") {
            if (o.action != Action::Help) o.action = Action::Version;
        } else if (a == "--subsong") {
            if (const auto v = next("a number or all")) {
                if (lower(*v) == "all") o.subsong = -1;
                else if (const std::optional<int> n = number(*v); n && *n >= 1) o.subsong = *n;
                else fail("--subsong: a number from 1, or all");
            }
        } else if (a == "--loops") {
            if (const auto v = next("a number")) {
                if (const std::optional<int> n = number(*v); n && *n >= 1 && *n <= 99) {
                    o.loops = *n;
                    o.loopsGiven = true;
                } else {
                    fail("--loops: 1 to 99");
                }
            }
        } else if (a == "--forever") {
            o.forever = true;
        } else if (a == "--speed") {
            if (const auto v = next("a percentage")) {
                std::string t = *v;
                if (!t.empty() && t.back() == '%') t.pop_back();
                const std::optional<int> n = number(t);
                if (n && *n >= plugin::kYmSpeedMin && *n <= plugin::kYmSpeedMax) o.speed = *n;
                else fail("--speed: " + std::to_string(plugin::kYmSpeedMin) + " to " + std::to_string(plugin::kYmSpeedMax));
            }
        } else if (a == "--machine") {
            if (const auto v = next("st or ste")) {
                const std::string m = lower(*v);
                if (m == "st") o.ste = false;
                else if (m == "ste") o.ste = true;
                else fail("--machine: st or ste");
            }
        } else if (a == "--volume-table") {
            if (const auto v = next("a table")) {
                const std::string t = lower(*v);
                bool found = false;
                for (size_t k = 0; k < kStTableIds.size(); ++k)
                    if (t == kStTableIds[k] || (t == "dnt-crew" && k == 3)) {  // k 3: DNT Crew, "dnt" or "dnt-crew"
                        o.table = ymengine::YmTable(k);
                        found = true;
                    }
                if (!found) fail("--volume-table: computed, wizzcat, terence, dnt or hextracker");
            }
        } else if (a == "--seconds") {
            if (const auto v = next("a length")) {
                const std::optional<double> s = seconds(*v);
                if (s && *s >= 1 && *s <= plugin::kOfflineMaxSeconds) o.seconds = *s;
                else fail("--seconds: 1 to 3600, or m:ss");
            }
        } else if (a == "--fade") {
            if (const auto v = next("a length")) {
                const std::optional<double> s = seconds(*v);
                if (s && *s <= plugin::kPlayerMaxFade) o.fade = *s;
                else fail("--fade: 0 to 30 seconds");
            }
        } else if (a == "--rate") {
            if (const auto v = next("a rate in Hz")) {
                const std::optional<int> n = number(*v);
                if (n && *n >= 8000 && *n <= 384000) o.rate = uint32_t(*n);
                else fail("--rate: 8000 to 384000 Hz");
            }
        } else if (a == "--format") {
            if (const auto v = next("wav, flac or mp3")) {
                if (const std::optional<plugin::PlayerFormat> f = formatOf(*v)) o.format = *f;
                else fail("--format: wav, flac or mp3");
            }
        } else if (a == "--speaker") {
            if (const auto v = next("direct, 12 or 14")) {
                const std::string m = lower(*v);
                if (m == "direct") o.speaker = 0;
                else if (m == "12") o.speaker = 1;
                else if (m == "14") o.speaker = 2;
                else fail("--speaker: direct, 12 or 14");
            }
        } else if (a == "--raw") {
            o.raw = true;
        } else if (a == "--quiet" || a == "-q") {
            o.quiet = true;
        } else if (a.size() > 1 && a[0] == '-') {
            fail("unknown option " + a);
        } else {
            o.files.push_back(a);
        }
    }
    if (o.action == Action::None) fail("--play, --list, --export or --playlist-out expected");
    if ((o.action == Action::Play || o.action == Action::List || o.action == Action::Export ||
         o.action == Action::Playlist) &&
        o.files.empty())
        fail("no file given");
    if (o.action == Action::Playlist && o.playlistOut.empty()) fail("--playlist-out: a playlist file (.m3u) expected");
    if (o.action == Action::Export && o.output.empty()) fail("--export: a file or a folder expected");
    if (o.forever && o.action != Action::Play) fail("--forever plays: with --play only");
    return o;
}

std::string usage(const std::string& program, const std::string& version) {
    return "STYM2149 Player " + version +
           " - plays Atari ST music without its window\n"
           "\n"
           "usage: " + program + " --play FILE... [options]\n"
           "       " + program + " --export OUT FILE... [options]\n"
           "       " + program + " --list FILE...\n"
           "       " + program + " --playlist-out OUT.m3u FILE...\n"
           "\n"
           "FILE: YM, SNDH, SC68, PT3, VGM, maxYMiser, YM-Tracker, TTrak, Arkos Tracker, XM, MOD, S3M, OKT,\n"
           "      Replay BIN (.BIN, .SYR), STYM2149, or a playlist (.m3u, .m3u8)\n"
           "\n"
           "  --play                 play the files on the audio output, one after the other (Ctrl+C stops)\n"
           "  --export OUT           render into OUT (.wav, .flac, .mp3), or into the folder OUT for several\n"
           "  --list                 show the format, title, author, subsongs and lengths (a playlist: its\n"
           "                         titles numbered and its total length)\n"
           "  --no-length            --list measures no project: one saved without its length is unknown\n"
           "  --playlist-out OUT     write the list, playlists opened, into the playlist OUT (nothing played)\n"
           "  --shuffle              the titles in a random order, each once a round (again each round)\n"
           "  --start N              the list from its title N\n"
           "  --subsong N|all        the subsong to play (the file's default one otherwise)\n"
           "  --loops N              play each file N times (1)\n"
           "  --forever              play the list again and again (--play)\n"
           "  --speed P              speed of a tune in percent, the pitch kept (25 to 400, 100)\n"
           "  --machine st|ste       the Atari: ST, or STE (a tune that plays the DMA sound picks STE)\n"
           "  --volume-table T       a module on the ST: computed, wizzcat, terence, dnt, hextracker\n"
           "  --seconds S            length of a tune of unknown length (180, or m:ss)\n"
           "  --fade S               fade out over the last S seconds (0 to 30)\n"
           "  --rate HZ              output rate (the device's when playing, 48000 when exporting)\n"
           "  --format wav|flac|mp3  format of the files written into a folder (wav)\n"
           "  --speaker direct|12|14 through the 12\" or 14\" monitor's speaker (direct)\n"
           "  --raw                  the chip's output flat: no speaker, no STE bass, treble nor glide\n"
           "  --quiet, -q            print nothing but the errors\n"
           "  --help, -h             this help\n"
           "  --version, -V          the version\n"
           "\n"
           "The audio output and the YM mixing are those of the STYM2149 Player's settings.\n";
}

std::vector<std::string> expandPlaylists(const std::vector<std::string>& files, Io& io,
                                         std::map<std::string, std::set<int>>* removed, std::map<std::string, int>* loops) {
    std::vector<std::string> out;
    for (const std::string& f : files) {
        const std::string ext = extensionOf(f);
        if (ext != ".m3u" && ext != ".m3u8") {
            out.push_back(f);
            continue;
        }
        const std::optional<std::string> text = io.read(f, size_t(4) << 20);  // a playlist of 4 MB at most
        if (!text) {
            io.err(f + ": cannot be read");
            continue;
        }
        // Read as the Player reads it (83): file:// addresses decoded, a relative path from the playlist's
        // folder, the Player's #STYM2149-SUBSONG and #STYM2149-REMOVED lines kept (an entry "path<TAB>2,1").
        std::string folder = folderOf(f);
        if (!folder.empty()) folder.pop_back();
        PlayerView::Removed gone;
        PlayerView::Loops passes;  // its titles' Loops (review B4)
        for (std::string& e : PlayerView::readM3u(*text, folder, &gone, &passes)) out.push_back(std::move(e));
        if (loops)
            for (auto& [k, n] : passes) (*loops)[k] = n;
        if (removed)
            for (auto& [path, set] : gone) (*removed)[PlayerView::filePath(path)].insert(set.begin(), set.end());
    }
    return out;
}

// Help and version first (they need no file), then the parse error, then the action over the files once the
// playlists are expanded.
int run(const Options& o, Io& io, const std::string& program) {
    if (o.action == Action::Help) {
        io.out(usage(program, io.version));
        return 0;
    }
    if (o.action == Action::Version) {
        io.out("STYM2149 Player " + io.version);
        return 0;
    }
    if (!o.error.empty()) {
        io.err(program + ": " + o.error);
        io.err("Try " + program + " --help");
        return 2;
    }
    Options x = o;
    std::vector<std::string> files = expandPlaylists(o.files, io, &x.removed, &x.playlistLoops);
    if (files.empty()) {
        io.err(program + ": no file to play");
        return 1;
    }
    if (o.start > int(files.size())) {
        io.err(program + ": --start: the list has " + std::to_string(files.size()) + " title" +
               (files.size() > 1 ? "s" : ""));
        return 2;
    }
    // --play draws each round itself; the other actions take the list once drawn, or from its title N.
    if (o.action != Action::Play) {
        if (o.shuffle) {
            std::mt19937 draw(io.seed ? io.seed : std::random_device{}());
            files = shuffled(std::move(files), o.start > 1 ? o.start - 1 : -1, draw);
        } else {
            files.erase(files.begin(), files.begin() + (o.start - 1));
        }
    }
    switch (o.action) {
    case Action::List: return list(files, x, io);
    case Action::Export: return exportFiles(files, x, io);
    case Action::Play: return play(files, x, io);
    case Action::Playlist: return writePlaylist(files, x, io);
    default: return 2;
    }
}

}  // namespace stym::pluginui::cli
