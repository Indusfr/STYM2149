// STYM2149 — pluginui: Record all of the Player view, the playlist exported into a folder
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 05/11/2026 16:07: « On pourrait ajouter un option de batch record d'après la playlist », 16:08: « Je préfère
// qu'il exporte directement la playlist [...] cela permet de supprimer les subsongs de bruitage », 16:09: « Pas de
// playlist, Record All est grisé », and the names of the files accepted at 16:22 (plugin::playerExportName). One title
// at a time, a chain of jobs of the worker thread (PlayerHost::startJob): a file read on the message thread, made into
// what the player plays (a project converted by the worker), then its subsongs kept rendered by the worker into their
// files, up to 4 at once, those of the next files with them (Indus, 25/11/2026 22:15); the next ones started
// when they are written.
// This file holds the Record all part of PlayerView (PlayerView.h); the rest of the class is in PlayerView.cpp. The
// state of a recording lives in PlayerView::Recording, defined here only (rec_ is a pointer to it).
#include <algorithm>
#include <array>
#include <cctype>
#include <deque>
#include <atomic>
#include <functional>
#include <memory>
#include <span>
#include <utility>

#include "FileText.h"
#include "gemui/Alert.h"
#include "plugincore/ArkosImport.h"
#include "plugincore/AudioExport.h"
#include "plugincore/MaxYmImport.h"
#include "plugincore/Parallel.h"
#include "plugincore/ProjectFiles.h"
#include "plugincore/RegisterImport.h"
#include "plugincore/TTrakImport.h"
#include "plugincore/XmImport.h"
#include "plugincore/YmtImport.h"
#include "plugincore/YmTune.h"
#include "pluginui/PlayerHost.h"
#include "pluginui/PlayerView.h"
#include "pluginui/TuneInfo.h"
#include "pluginui/TunePlayback.h"
#include "ymio/Arkos.h"
#include "ymio/MaxYm.h"
#include "ymio/TTrak.h"
#include "ymio/YmTracker.h"

namespace stym::pluginui {

namespace {

constexpr const char* kRecordFolderPref = "playerRecordFolder";  // the folder of the last Record all
constexpr size_t kReadMaxBytes = size_t(64) << 20;               // as File > Play (kMaxFileBytes)
constexpr size_t kRefusedShown = 3;                              // files not written named in the last box
constexpr std::array<const char*, 3> kExtensions = {".wav", ".flac", ".mp3"};
constexpr const char* kNotWritten = "The file could not be written.";

// The file's name, after the last '/' or '\\'.
std::string nameOf(const std::string& path) {
    const size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// The path without the extension of its file.
std::string stemOf(const std::string& path) {
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of("/\\");
    return dot != std::string::npos && (slash == std::string::npos || dot > slash) ? path.substr(0, dot) : path;
}

// A file of the folder, with the folder's separator.
std::string inFolder(const std::string& folder, const std::string& name) {
    if (folder.empty()) return name;
    if (folder.back() == '/' || folder.back() == '\\') return folder + name;
    const bool windows = folder.find('\\') != std::string::npos && folder.find('/') == std::string::npos;
    return folder + (windows ? '\\' : '/') + name;
}

// Names compared as Windows and macOS compare them, without the case.
std::string caseless(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

using filetext::isMys;
using filetext::isMyv;

// The bytes of a file read as a string, as the parsers take them.
std::span<const uint8_t> bytesOf(std::string_view b) { return {reinterpret_cast<const uint8_t*>(b.data()), b.size()}; }

// "m:ss", "h:mm:ss" from an hour.
std::string clock(double seconds) {
    const long s = std::max(0L, long(seconds + 0.5));
    char buf[32];
    if (s >= 3600) std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(buf, sizeof buf, "%ld:%02ld", s / 60, s % 60);
    return buf;
}

}  // namespace

// Everything a Record all needs between its jobs; it lives from recordAllTo to recordEnd.
struct PlayerView::Recording {
    std::string folder;
    std::vector<std::string> files;  // the playlist when it started
    Removed removed;                         // the subsongs removed then, left out
    plugin::PlayerExportSettings settings;   // EXPORT's options then
    std::string ext;                         // ".wav", ".flac" or ".mp3"
    // What a file is made over (copies): the parameters, the project, how a module plays.
    plugin::ParamValues values{};
    std::shared_ptr<const plugin::NonParamState> base;
    ModulePlay how;
    size_t next = 0;  // the next file of `files`
    // The file being recorded: its path, the name its titles are named after (a maxYMiser song's for its voiceset),
    // the tune or the project it plays, its tags, its subsongs and those left to write.
    std::string path, named;
    std::shared_ptr<const plugin::YmTune> tune;
    std::shared_ptr<const PlayedProject> project;
    std::string title, author;
    int subsongs = 1;
    std::deque<int> pending;      // subsongs of the current file still to render, in order
    std::vector<int> only;        // the subsongs its entry names (none: every one), in their order
    // A project to make (recordFile, for a file that is not a YM or SNDH tune), by a job of its own (recordMake).
    std::function<PlayedPtr(std::string&)> make;
    std::set<std::string> taken;  // the names given (folded)
    std::string writing;          // the file shown in the box
    size_t shown = 0;             // its number in `files` (1 for the first), shown "n / files"
    bool gathering = false;       // recordStep reading the next files for a batch: the box keeps the batch's first
    // The job running (N-1): its titles and the number of their files, in order, and how many are written;
    // the box follows them at each tick (recordTick).
    std::vector<std::pair<std::string, size_t>> jobTitles;
    std::shared_ptr<std::atomic<size_t>> jobDone;
    size_t jobShown = 0;
    int written = 0;     // files written
    double seconds = 0;  // their total length
    std::vector<std::pair<std::string, std::string>> refused;  // a file not written and why
    bool cancelled = false;  // Cancel pressed: the running job stops, and recordStep ends the recording
    gemui::Alert* box = nullptr;  // the box of the progress, until it closes
};

// Defined here, where Recording is a complete type, so that PlayerView.h needs only its declaration.
void PlayerView::RecordingDelete::operator()(Recording* r) const noexcept { delete r; }

PlayerView::~PlayerView() = default;

void PlayerView::recordAll() {
    if (list_.empty() || rec_) return;
    if (m_.exporting()) {
        m_.showMessage("An export is already running.");
        return;
    }
    Host::FileDialog d;
    d.title = "Record the playlist into a folder";
    d.path = m_.host_.preference(kRecordFolderPref, "");
    m_.host_.choosePaths(d, true, [this](const std::vector<std::string>& paths) {
        if (!paths.empty()) recordAllTo(paths.front());
    });
}

// Copies what the recording needs (the list, the options, the parameters and the project, as they are now: later
// changes do not reach it), opens the progress box with its Cancel, and starts the first step.
void PlayerView::recordAllTo(const std::string& folder) {
    if (list_.empty() || rec_) return;
    if (m_.exporting()) {
        m_.showMessage("An export is already running.");
        return;
    }
    m_.host_.setPreference(kRecordFolderPref, folder);
    rec_.reset(new Recording);
    Recording& r = *rec_;
    r.folder = folder;
    r.files = list_;
    r.removed = removed_;
    r.settings = panel_.exportSettings();
    r.ext = kExtensions[size_t(r.settings.format)];
    r.values = hostValues(m_.host_);
    r.base = std::make_shared<const plugin::NonParamState>(m_.host_.extras());
    r.how = modulePlay(m_.host_);
    gemui::Alert::Spec spec;
    spec.lines = {{"Recording the playlist"}, {""}, {"-"}, {"0 / " + std::to_string(r.files.size())}};
    spec.buttons = {"Cancel"};
    spec.markDefault = false;
    // Cancel (or Escape): the job running stops and drops its file; its end closes the recording.
    r.box = &gemui::Alert::open(m_.playerDesk(), std::move(spec), [this](int, const std::string&) {
        if (!rec_) return;
        rec_->box = nullptr;
        rec_->cancelled = true;
        m_.cancelJob();
    });
    recordStep();
}

void PlayerView::recordProgress() {
    if (!rec_ || !rec_->box || rec_->gathering) return;
    Recording& r = *rec_;
    r.box->setLines({{"Recording the playlist"},
                     {""},
                     {r.writing},
                     {std::to_string(r.shown) + " / " + std::to_string(r.files.size())}});
}

// At each tick (N-1): the box follows the titles of the job as they are written, the next one shown (the
// threads take them in order).
void PlayerView::recordTick() {
    if (!rec_ || !rec_->jobDone || rec_->jobTitles.empty()) return;
    Recording& r = *rec_;
    const size_t done = std::min(r.jobDone->load(std::memory_order_relaxed), r.jobTitles.size() - 1);
    if (done == r.jobShown) return;
    r.jobShown = done;
    r.writing = r.jobTitles[done].first;
    r.shown = r.jobTitles[done].second;
    recordProgress();
}

// The driver of the chain, called again at the end of each job: either starts one job (the renders of up to 4
// subsongs, or the making of a project by recordMake) and returns, or ends the recording. Files refused at once are
// skipped in the loop.
void PlayerView::recordStep() {
    // A title to render: its file (in the folder), the sink, and the render.
    struct Task {
        std::string file;
        std::shared_ptr<ymio::ByteSink> sink;
        std::function<std::optional<plugin::AudioExport>(const std::atomic<bool>&)> run;
        size_t at = 0;  // the number of its file in the list (1 for the first)
    };
    std::vector<Task> batch;
    // 2 to 4 titles at once (Indus, 25/11/2026 22:14-22:15): one thread per core but one, 4 at most; up to 4
    // titles per thread gathered in a job, each thread taking the next title as soon as it is free (O-2: a
    // thread no longer waits for the longest title of a batch as small as the threads).
    const int threads = std::min(4, plugin::parallelWorkers(4));
    const size_t most = size_t(4 * threads);
    // While titles are gathered, the files read after the first one do not show in the box (B-3 of the review of
    // 25/11/2026): it shows the batch's first title and the number of its file.
    if (rec_) rec_->gathering = false;
    while (rec_) {
        Recording& r = *rec_;
        r.gathering = !batch.empty();
        if (r.cancelled) {
            recordEnd();
            return;
        }
        if (r.make) {  // a project to make, by a job of its own once the titles gathered are written
            if (!batch.empty()) break;
            recordMake();
            return;
        }
        if (r.pending.empty()) {
            // The next file: read (a tune: its subsongs pending; a project: made by recordMake).
            if (r.next >= r.files.size()) break;
            r.tune.reset();
            r.project.reset();
            recordFile();
            continue;
        }
        if (batch.size() >= most) break;
        // The next subsong kept: its file named, then rendered by the worker thread.
        const int subsong = r.pending.front();
        r.pending.pop_front();
        const std::string name = plugin::playerExportName(r.title, r.author, r.named, subsong, r.subsongs);
        // A name not taken, in the folder or by a title before it in this recording: " (2)", " (3)"...
        std::string file = name + r.ext;
        for (int k = 2; r.taken.count(caseless(file)) || m_.host_.fileExists(inFolder(r.folder, file)); ++k)
            file = name + " (" + std::to_string(k) + ")" + r.ext;
        r.taken.insert(caseless(file));
        if (batch.empty()) {
            r.writing = file;
            r.shown = r.next;
        }
        std::shared_ptr<ymio::ByteSink> sink = m_.host_.createFile(inFolder(r.folder, file));
        if (!sink) {
            r.refused.emplace_back(file, kNotWritten);
            continue;
        }
        Task t{file, sink, {}, r.next};
        if (r.tune)
            t.run = [tune = r.tune, subsong, values = r.values, settings = r.settings, sink](const std::atomic<bool>& cancel) {
                return plugin::exportTune(tune, subsong, values, settings, *sink, &cancel);
            };
        else
            t.run = [project = r.project, settings = r.settings, sink](const std::atomic<bool>& cancel) {
                const PlayedProject& p = *project;
                return plugin::exportProject(p.song ? plugin::OfflineRender::Source::Song
                                                    : plugin::OfflineRender::Source::Pattern,
                                             p.values, p.extras, settings, p.tags, *sink, &cancel);
            };
        batch.push_back(std::move(t));
    }
    if (!rec_) return;
    rec_->gathering = false;
    if (batch.empty()) {  // nothing left to write
        recordEnd();
        return;
    }
    recordProgress();
    auto tasks = std::make_shared<std::vector<Task>>(std::move(batch));
    auto outs = std::make_shared<std::vector<std::optional<plugin::AudioExport>>>(tasks->size());
    auto finished = std::make_shared<std::atomic<size_t>>(0);
    rec_->jobTitles.clear();
    for (const Task& t : *tasks) rec_->jobTitles.emplace_back(t.file, t.at);
    rec_->jobDone = finished;
    rec_->jobShown = 0;
    // The worker refusing the job (another export running): the recording ends there, these files listed as not
    // written, instead of waiting with its progress box open for an end that never comes.
    const bool started = m_.startJob(
        [tasks, outs, threads, finished](const std::atomic<bool>& cancel) {
            plugin::parallelFor(tasks->size(), std::min(threads, int(tasks->size())), [&](size_t k) {
                (*outs)[k] = (*tasks)[k].run(cancel);
                finished->fetch_add(1, std::memory_order_relaxed);
            });
        },
        [this, tasks, outs] {
            if (!rec_) return;
            Recording& rr = *rec_;
            rr.jobDone.reset();
            for (size_t k = 0; k < tasks->size(); ++k) {
                const std::optional<plugin::AudioExport>& out = (*outs)[k];
                if (!out) {  // cancelled: the temporary copy is dropped
                    rr.cancelled = true;
                    continue;
                }
                if (out->failed || !(*tasks)[k].sink->commit()) {
                    rr.refused.emplace_back((*tasks)[k].file, kNotWritten);
                } else {
                    ++rr.written;
                    rr.seconds += out->seconds;
                }
            }
            if (rr.cancelled) {
                recordEnd();
                return;
            }
            recordStep();
        });
    if (!started) {
        for (const Task& t : *tasks) rec_->refused.emplace_back(t.file, kNotWritten);
        recordEnd();
    }
}

// Reads the next file of the list. A tune: true with its subsongs kept in `pending`. A project: a job started that
// makes it on the worker thread (false; its end calls recordStep). Refused, or a voiceset whose song is in the list:
// false and nothing pending.
bool PlayerView::recordFile() {
    Recording& r = *rec_;
    // An entry is a path, or a path and some subsongs: the file read, those subsongs in their order (54).
    const std::string entry = r.files[r.next++];
    r.path = filePath(entry);
    r.only = entrySubsongs(entry);
    r.named = nameOf(r.path);
    r.title.clear();
    r.author.clear();
    r.subsongs = 1;
    if (!r.gathering) {  // read for a batch already started: the box keeps its first title (B-3)
        r.writing = r.named;
        r.shown = r.next;
        recordProgress();
    }
    auto refuse = [&r](std::string why) {
        r.refused.emplace_back(r.named, std::move(why));
        return false;
    };
    std::optional<std::string> read = m_.host_.readFile(r.path, kReadMaxBytes);
    if (!read) return refuse("The file could not be read.");
    auto data = std::make_shared<const std::string>(std::move(*read));
    const plugin::ParamValues values = r.values;
    const std::shared_ptr<const plugin::NonParamState> base = r.base;
    // What the file plays as, in the order of File > Play (TunePlayback::playBytes).
    using Made = PlayedPtr;
    std::function<Made(std::string&)> make;
    const std::optional<plugin::ModuleFormat> module = plugin::moduleFormat(bytesOf(*data));
    auto moduleMaker = [&](plugin::ModuleFormat format) {
        return [data, values, base, format, how = r.how](std::string& error) {
            return moduleProject(bytesOf(*data), format, how, values, *base, error);
        };
    };
    if (plugin::isNativeFile(*data)) {
        make = [data, values, base](std::string& error) -> Made {
            // On the heap: a NativeRead holds a whole project, over 200 KB.
            const std::unique_ptr<plugin::NativeRead> heap = plugin::readNativeFileOnHeap(*data);
            const plugin::NativeRead& n = *heap;
            if (!n.ok) {
                error = n.newer ? "It comes from a newer STYM2149." : "Not a valid STYM2149 file.";
                return nullptr;
            }
            return stymProject(n, values, *base, error);
        };
    } else if (isMys(*data) || isMyv(*data)) {
        // A maxYMiser song and its voiceset, the file of the same name beside it (TunePlayback::maxYmPair, without its
        // dialogue); a voiceset whose song is in the list is recorded with it.
        const bool song = isMys(*data);
        const std::string stem = stemOf(r.path);
        if (!song)
            for (const std::string& e : r.files)
                if (const std::string f = filePath(e);
                    f != r.path && caseless(stemOf(f)) == caseless(stem) && caseless(f.substr(stem.size())) == ".mys")
                    return false;
        std::optional<std::string> other;
        std::string otherPath;
        if (auto p = filetext::maxYmPartner(stem, song,
                                            [&](const std::string& f) { return m_.host_.readFile(f, kReadMaxBytes); })) {
            other = std::move(p->first);
            otherPath = std::move(p->second);
        }
        if (!other) return refuse(song ? "Its voiceset (.MYV) was not found." : "Its song (.MYS) was not found.");
        if (!song) r.named = nameOf(otherPath);  // named after the song, as File > Play names it
        auto pair = std::make_shared<const std::string>(std::move(*other));
        make = [data, pair, song, values, base](std::string& error) -> Made {
            ymio::MaxYmResult<ymio::MysSong> s = ymio::parseMys(bytesOf(song ? *data : *pair));
            ymio::MaxYmResult<ymio::MyvVoiceset> v = ymio::parseMyv(bytesOf(song ? *pair : *data));
            if (!s.value || !v.value) {
                error = s.value ? v.error : s.error;
                return nullptr;
            }
            return convertedProject(
                [&](plugin::NonParamState& x) { return plugin::importMaxYm(*s.value, *v.value, x); }, values, *base,
                {}, error);
        };
    } else if (module && *module != plugin::ModuleFormat::Mod) {
        make = moduleMaker(*module);
    } else if (data->rfind("YMT1", 0) == 0) {
        make = [data, values, base](std::string& error) -> Made {
            ymio::YmtParseResult parsed = ymio::parseYmt(bytesOf(*data));
            if (!parsed.song) {
                error = parsed.error;
                return nullptr;
            }
            const ymio::YmtSong& song = *parsed.song;
            return convertedProject([&](plugin::NonParamState& x) { return plugin::importYmt(song, x); },
                                                values, *base, {tagText(song.title), {}, false}, error);
        };
    } else if (ymio::isTtrakModule(bytesOf(*data))) {
        make = [data, values, base](std::string& error) -> Made {
            ymio::TtrakResult<ymio::TtrakModule> parsed = ymio::parseTtrakModule(bytesOf(*data));
            if (!parsed.value) {
                error = parsed.error;
                return nullptr;
            }
            const ymio::TtrakModule& m = *parsed.value;
            return convertedProject(
                [&](plugin::NonParamState& x) { return plugin::importTtrak(m, x); }, values, *base,
                {tagText(m.titleText()), tagText(m.authorText()), false}, error);
        };
    } else if (ymio::isArkosSong(bytesOf(*data))) {
        make = [data, values, base, samples = moduleMaker(plugin::ModuleFormat::Arkos)](std::string& error) -> Made {
            ymio::ArkosParseResult parsed = ymio::parseArkos(bytesOf(*data));
            if (!parsed.song) {
                error = parsed.error;
                return nullptr;
            }
            const ymio::ArkosSong& song = *parsed.song;
            if (plugin::arkosModule(song)) return samples(error);  // a song of samples, as a module
            return convertedProject(
                [&](plugin::NonParamState& x) { return plugin::importArkos(song, x); }, values, *base,
                {tagText(song.title), tagText(song.author), false}, error);
        };
    } else {
        // A YM dump or an SNDH file, which the player reads itself (on the message thread); a MOD module last.
        plugin::YmTuneLoad t = plugin::loadYmTune(bytesOf(*data), r.named);
        if (t.tune) {
            r.tune = std::move(t.tune);
            r.title = tagText(r.tune->title());
            r.author = tagText(r.tune->author());
            r.subsongs = std::max(1, r.tune->subsongs());
            const auto gone = r.removed.find(r.path);
            auto keep = [&](int s) { return s >= 1 && s <= r.subsongs && (gone == r.removed.end() || !gone->second.count(s)); };
            if (!r.only.empty()) {
                for (const int s : r.only)
                    if (keep(s)) r.pending.push_back(s);
            } else {
                for (int s = 1; s <= r.subsongs; ++s)
                    if (keep(s)) r.pending.push_back(s);
            }
            return true;
        }
        if (t.error != "Unsupported file") return refuse(t.error);
        if (!module) return refuse("Unsupported file");
        make = moduleMaker(*module);
    }
    // A project, made by the worker thread (recordMake); recordStep goes on once it is.
    r.make = std::move(make);
    return false;
}

void PlayerView::recordMake() {
    Recording& r = *rec_;
    auto make = std::move(r.make);
    r.make = nullptr;
    auto out = std::make_shared<PlayedPtr>();
    auto error = std::make_shared<std::string>();
    r.writing = r.named;  // read while a batch was gathered: shown now (B-3)
    r.shown = r.next;
    recordProgress();
    const bool started = m_.startJob([make = std::move(make), out, error](const std::atomic<bool>&) { *out = make(*error); },
                [this, out, error] {
                    if (!rec_) return;
                    Recording& rr = *rec_;
                    if (!*out) {
                        rr.refused.emplace_back(rr.named, error->empty() ? std::string("Unsupported file") : *error);
                    } else {
                        std::shared_ptr<PlayedProject> p = std::move(*out);
                        // As TunePlayback::playProject gives it to the player: from its Song when it has one.
                        p->song = p->song && !p->extras.seq.song.entries.empty();
                        p->extras.seq.viewBank = 0;
                        rr.title = p->tags.title;
                        rr.author = p->tags.author;
                        rr.project = std::move(p);
                        rr.pending = {1};
                    }
                    recordStep();
                });
    if (!started) {  // another export running: the recording ends
        r.refused.emplace_back(r.named, std::string(kNotWritten));
        recordEnd();
    }
}

// The progress box closed and the summary shown: files written and their length, then up to kRefusedShown files
// not written with why.
void PlayerView::recordEnd() {
    if (!rec_) return;
    const std::unique_ptr<Recording, RecordingDelete> r = std::move(rec_);
    if (r->box) m_.playerDesk().closeModal(*r->box);
    gemui::Alert::Spec spec;
    spec.icon = r->refused.empty() ? gemui::AlertIcon::Note : gemui::AlertIcon::Stop;
    // "Files written: 12 (1:23:45)", translated as the catalogue's "Files written: {1} ({2})".
    spec.lines = {{r->cancelled ? "Recording cancelled" : "Playlist recorded"},
                  {""},
                  {r->written ? "Files written: " + std::to_string(r->written) + " (" + clock(r->seconds) + ")"
                              : std::string("Files written: 0")}};
    if (!r->refused.empty()) {
        spec.lines.push_back({"Not written: " + std::to_string(r->refused.size())});
        for (size_t i = 0; i < std::min(r->refused.size(), kRefusedShown); ++i) {
            spec.lines.push_back({r->refused[i].first, 12});
            spec.lines.push_back({r->refused[i].second, 12});
        }
        if (r->refused.size() > kRefusedShown)
            spec.lines.push_back({"And " + std::to_string(r->refused.size() - kRefusedShown) + " more.", 12});
    }
    gemui::Alert::open(m_.playerDesk(), std::move(spec));
}

}  // namespace stym::pluginui
