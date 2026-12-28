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
#include "gemui/Controls.h"
#include "plugincore/ArkosImport.h"
#include "plugincore/AudioExport.h"
#include "plugincore/MaxYmImport.h"
#include "plugincore/Parallel.h"
#include "plugincore/ProjectFiles.h"
#include "plugincore/RegisterImport.h"
#include "plugincore/ReplayBinImport.h"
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
    // Folder...: the subfolder of each file under the source folder, made again under `folder`; empty for
    // the playlist. fileFolder: where the titles of the file being read go.
    std::vector<std::string> subs;
    std::string fileFolder;
    // Mix: every title gathered, then rendered into one file by a single job.
    bool mix = false;
    std::string mixPath;
    std::vector<plugin::PlayerMixTitle> mixTitles;
    int perTitle = 0;
    Loops loops;  // the titles' own Loops then
    bool fromList = false;  // Length > Playlist: perTitle, loops and loopCount for each title
    int loopCount = 2;
    double crossfade = 0;
    plugin::MixJoin join = plugin::MixJoin::Cross;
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
    // Normalize > Tags: each file written, its meter and its peak, for the album's ReplayGain at the end.
    struct AlbumTrack {
        std::string path;
        std::shared_ptr<const plugin::LoudnessMeter> meter;
        float peak = 0;
    };
    std::vector<AlbumTrack> album;
    bool cancelled = false;  // Cancel pressed: the running job stops, and recordStep ends the recording
    gemui::Alert* box = nullptr;  // the box of the progress, until it closes
};

// Defined here, where Recording is a complete type, so that PlayerView.h needs only its declaration.
void PlayerView::RecordingDelete::operator()(Recording* r) const noexcept { delete r; }

PlayerView::~PlayerView() = default;

void PlayerView::recordAll() {
    if (rec_ || list_.empty()) return;  // greyed without a playlist
    if (m_.exporting()) {
        m_.showMessage("An export is already running.");
        return;
    }
    auto toFolder = [this] {
        Host::FileDialog d;
        d.title = "Record the playlist into a folder";
        d.path = m_.host_.preference(kRecordFolderPref, "");
        m_.host_.choosePaths(d, true, [this](const std::vector<std::string>& paths) {
            if (!paths.empty()) recordAllTo(paths.front());
        });
    };
    auto mix = [this] {
        Host::FileDialog d;
        d.title = "Record the playlist into one file";
        const plugin::PlayerExportSettings s = panel_.exportSettings();
        d.patterns = std::string("*") + kExtensions[size_t(s.format)];
        d.name = std::string("Playlist") + kExtensions[size_t(s.format)];
        m_.host_.chooseFileToSave(d, [this](const std::string& path) {
            if (!path.empty()) recordMixTo(path);
        });
    };
    auto folder = [this] {
        Host::FileDialog d;
        d.title = "Record the files of a folder";
        d.path = m_.host_.preference(kRecordFolderPref, "");
        m_.host_.choosePaths(d, true, [this](const std::vector<std::string>& from) {
            if (from.empty()) return;
            Host::FileDialog to;
            to.title = "Record them into a folder";
            to.path = m_.host_.preference(kRecordFolderPref, "");
            m_.host_.choosePaths(to, true, [this, source = from.front()](const std::vector<std::string>& paths) {
                if (!paths.empty()) recordFolderTo(source, paths.front());
            });
        });
    };
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Record all:"},
                  {"Playlist: a file per title, into a folder."},
                  {"Mix: the playlist in one file, as it plays."},
                  {"Folder: the files of a folder and its subfolders."}};
    // Cancel on the left and the default (Indus, 23/12/2026 17:18).
    spec.buttons = {"Cancel", "Playlist", "Mix", "Folder..."};
    spec.defaultButton = 0;
    spec.escapeButton = 0;
    gemui::Alert::open(m_.playerDesk(), std::move(spec),
                       [toFolder, mix, folder](int b, const std::string&) {
                           if (b == 1) toFolder();
                           else if (b == 2) mix();
                           else if (b == 3) folder();
                       });
}

void PlayerView::recordMixTo(const std::string& file) {
    if (list_.empty() || rec_) return;
    std::string folder = file;
    if (const size_t slash = folder.find_last_of("/\\"); slash != std::string::npos) folder.resize(slash);
    recordStart(folder, [&](Recording& r) {
        r.mix = true;
        r.mixPath = file;
        r.perTitle = panel_.perTitle();
        r.loops = loops_;
        r.crossfade = double(fadeSeconds());  // No fade: 0, one title right after the other
        r.join = fadeMode_ == FadeMode::OutIn ? plugin::MixJoin::OutIn
                 : fadeMode_ == FadeMode::Out ? plugin::MixJoin::Out
                                              : plugin::MixJoin::Cross;
    });
}

void PlayerView::recordFolderTo(const std::string& source, const std::string& folder) {
    if (rec_) return;
    bool capped = false;
    const std::vector<std::string> files = expand({source}, nullptr, &capped);
    if (files.empty()) {
        m_.showMessage("No file to play in that folder.");
        return;
    }
    // The files of the folder in place of the playlist, each with its subfolder under the source.
    const std::vector<std::string> list = std::exchange(list_, files);
    const Removed removed = std::exchange(removed_, Removed{});
    recordStart(folder, [&](Recording& r) {
        r.loops.clear();  // files out of the playlist: Per title, else Length's Loops
        for (const std::string& f : files) {
            std::string rel = f.size() > source.size() ? f.substr(source.size()) : std::string();
            while (!rel.empty() && (rel.front() == '/' || rel.front() == '\\')) rel.erase(rel.begin());
            const size_t slash = rel.find_last_of("/\\");
            r.subs.push_back(slash == std::string::npos ? std::string() : rel.substr(0, slash));
        }
    });
    list_ = list;
    removed_ = removed;
}

// Copies what the recording needs (the list, the options, the parameters and the project, as they are now: later
// changes do not reach it), opens the progress box with its Cancel, and starts the first step.
void PlayerView::recordAllTo(const std::string& folder) { recordStart(folder, {}); }

void PlayerView::recordStart(const std::string& folder, const std::function<void(Recording&)>& setup) {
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
    r.fromList = panel_.lengthFromList();
    r.loopCount = panel_.loopCount();
    r.perTitle = panel_.perTitle();
    r.loops = loops_;
    r.settings.albumTags = r.settings.normalize == plugin::PlayerNormalize::Tags;  // the album's too
    r.ext = kExtensions[size_t(r.settings.format)];
    r.values = playedValues(m_);  // the Player view's Computer
    r.base = std::make_shared<const plugin::NonParamState>(m_.host_.extras());
    r.how = modulePlay(m_);
    if (setup) setup(r);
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
                     {std::to_string(r.shown) + "/" + std::to_string(r.files.size())}});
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
        std::string path;  // where it is written (the album's tags)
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
        if (r.mix) {  // Mix: gathered, rendered into one file once all are
            plugin::PlayerMixTitle m;
            m.name = name;
            // Its own Loops, in the place of Per title: the key of its line, the file's for a file of one.
            if (const auto it = r.loops.find(r.subsongs > 1 ? r.path + '\t' + std::to_string(subsong) : r.path);
                it != r.loops.end())
                m.passes = it->second;
            if (r.tune)
                m.render = [tune = r.tune, subsong, values = r.values](const plugin::PlayerExportSettings& s,
                                                                      ymio::ByteSink& sink, const std::atomic<bool>* c) {
                    return plugin::exportTune(tune, subsong, values, s, sink, c);
                };
            else
                m.render = [project = r.project](const plugin::PlayerExportSettings& s, ymio::ByteSink& sink,
                                                 const std::atomic<bool>* c) {
                    const PlayedProject& p = *project;
                    return plugin::exportProject(p.song ? plugin::OfflineRender::Source::Song
                                                        : plugin::OfflineRender::Source::Pattern,
                                                 p.values, p.extras, s, p.tags, sink, c);
                };
            r.mixTitles.push_back(std::move(m));
            continue;
        }
        // A name not taken, in the folder or by a title before it in this recording: " (2)", " (3)"...
        std::string file = name + r.ext;
        const std::string& folder = r.fileFolder.empty() ? r.folder : r.fileFolder;
        for (int k = 2; r.taken.count(caseless(inFolder(folder, file))) || m_.host_.fileExists(inFolder(folder, file)); ++k)
            file = name + " (" + std::to_string(k) + ")" + r.ext;
        r.taken.insert(caseless(inFolder(folder, file)));
        if (folder != r.folder) m_.host_.makeFolder(folder);  // a subfolder of Folder...
        if (batch.empty()) {
            r.writing = file;
            r.shown = r.next;
        }
        std::shared_ptr<ymio::ByteSink> sink = m_.host_.createFile(inFolder(folder, file));
        if (!sink) {
            r.refused.emplace_back(file, kNotWritten);
            continue;
        }
        Task t{file, sink, {}, r.next, inFolder(folder, file)};
        // Length > Playlist: each title as the playlist plays it, its own Loops, else Per title, else Length's
        // Loops (Folder...: Per title, else Length's Loops).
        plugin::PlayerExportSettings settings = r.settings;
        if (r.fromList && settings.loop) {
            const auto it = r.loops.find(r.subsongs > 1 ? r.path + '\t' + std::to_string(subsong) : r.path);
            const int n = it != r.loops.end() ? it->second : r.perTitle;
            settings.loops = std::min(n > 0 ? n : r.loopCount, plugin::kPlayerLoopsMax);
        }
        if (r.tune)
            t.run = [tune = r.tune, subsong, values = r.values, settings, sink](const std::atomic<bool>& cancel) {
                return plugin::exportTune(tune, subsong, values, settings, *sink, &cancel);
            };
        else
            t.run = [project = r.project, settings, sink](const std::atomic<bool>& cancel) {
                const PlayedProject& p = *project;
                return plugin::exportProject(p.song ? plugin::OfflineRender::Source::Song
                                                    : plugin::OfflineRender::Source::Pattern,
                                             p.values, p.extras, settings, p.tags, *sink, &cancel);
            };
        batch.push_back(std::move(t));
    }
    if (!rec_) return;
    rec_->gathering = false;
    if (batch.empty() && rec_->mix && !rec_->cancelled) {  // every title gathered: the mix
        recordMix();
        return;
    }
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
                    if (rr.settings.albumTags && out->meter)
                        rr.album.push_back({(*tasks)[k].path, out->meter, out->loudness.peak});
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
    const size_t index = r.next++;
    const std::string entry = r.files[index];
    // Folder...: the file's subfolder made again under the destination.
    r.fileFolder = index < r.subs.size() && !r.subs[index].empty() ? inFolder(r.folder, r.subs[index]) : r.folder;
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
    } else if (!plugin::replayBinModule(bytesOf(*data)).empty()) {
        // A Replay BIN or a .SYR module of STYM2149, imported as the Studio imports it.
        make = [data, values, base](std::string& error) -> Made {
            return convertedProject([&](plugin::NonParamState& x) { return plugin::importReplayBin(bytesOf(*data), x); },
                                    values, *base, {}, error);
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

// Mix: the titles gathered rendered one after the other into one file, by a single job; the box follows
// them as Record all's titles.
void PlayerView::recordMix() {
    Recording& r = *rec_;
    auto titles = std::make_shared<std::vector<plugin::PlayerMixTitle>>(std::move(r.mixTitles));
    r.mixTitles.clear();
    r.mix = false;  // its end ends the recording
    if (titles->empty()) {
        recordEnd();
        return;
    }
    std::string file = r.mixPath;
    if (const size_t slash = file.find_last_of("/\\"); slash != std::string::npos) file = file.substr(slash + 1);
    std::shared_ptr<ymio::ByteSink> sink = m_.host_.createFile(r.mixPath);
    if (!sink) {
        r.refused.emplace_back(file, kNotWritten);
        recordEnd();
        return;
    }
    auto finished = std::make_shared<std::atomic<size_t>>(0);
    auto out = std::make_shared<std::optional<plugin::AudioExport>>();
    r.jobTitles.clear();
    for (size_t k = 0; k < titles->size(); ++k) r.jobTitles.emplace_back((*titles)[k].name, k + 1);
    r.jobDone = finished;
    r.jobShown = 0;
    r.writing = titles->front().name;
    r.shown = 1;
    r.files.assign(titles->size(), std::string());  // the box counts the titles of the mix
    recordProgress();
    const bool started = m_.startJob(
        [titles, out, finished, sink, settings = r.settings, perTitle = r.perTitle, crossfade = r.crossfade,
         join = r.join](const std::atomic<bool>& cancel) {
            *out = plugin::exportMix(*titles, settings, perTitle, crossfade, join, *sink, &cancel, finished.get());
        },
        [this, out, sink, file] {
            if (!rec_) return;
            Recording& rr = *rec_;
            rr.jobDone.reset();
            if (!*out) {
                rr.cancelled = true;
            } else if ((*out)->failed || !sink->commit()) {
                rr.refused.emplace_back(file, kNotWritten);
            } else {
                rr.written = 1;
                rr.seconds = (*out)->seconds;
            }
            recordEnd();
        });
    if (!started) {
        r.refused.emplace_back(file, kNotWritten);
        recordEnd();
    }
}

// The progress box closed and the summary shown: files written and their length, then up to kRefusedShown files
// not written with why.
void PlayerView::recordEnd() {
    if (!rec_) return;
    const std::unique_ptr<Recording, RecordingDelete> r = std::move(rec_);
    if (r->box) m_.playerDesk().closeModal(*r->box);
    // Normalize > Tags: the album's ReplayGain, all the files written together, filled in each of them.
    std::string albumLine;
    if (!r->cancelled && r->album.size() > 1) {
        std::vector<std::shared_ptr<const plugin::LoudnessMeter>> meters;
        std::vector<float> peaks;
        for (const Recording::AlbumTrack& t : r->album) {
            meters.push_back(t.meter);
            peaks.push_back(t.peak);
        }
        const plugin::Loudness a = plugin::albumLoudness(meters, peaks);
        const double db = plugin::replayGain(a);
        // Each file's head read and its few bytes written in place (review, O1: not the whole file).
        for (const Recording::AlbumTrack& t : r->album) {
            const std::optional<std::string> head = m_.host_.readFileHead(t.path, 65536);
            if (!head) continue;
            const std::span<const uint8_t> view(reinterpret_cast<const uint8_t*>(head->data()), head->size());
            for (const auto& [at, text] : ymio::replayGainPatches(view, true, db, a.peak))
                m_.host_.patchFile(t.path, at, text);
        }
        albumLine = "Album: level " + gemui::formatDecimal("%.1f", double(a.lufs)) + " dB, gain " +
                    gemui::formatDecimal("%+.1f", db) + " dB";
    }
    gemui::Alert::Spec spec;
    spec.icon = r->refused.empty() ? gemui::AlertIcon::Note : gemui::AlertIcon::Stop;
    // "Files written: 12 (1:23:45)", translated as the catalogue's "Files written: {1} ({2})".
    spec.lines = {{r->cancelled ? "Recording cancelled" : "Playlist recorded"},
                  {""},
                  {r->written ? "Files written: " + std::to_string(r->written) + " (" + clock(r->seconds) + ")"
                              : std::string("Files written: 0")}};
    if (!albumLine.empty()) spec.lines.push_back({albumLine});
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
