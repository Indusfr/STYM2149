// STYM2149 — pluginui: File menu, STYM2149 files and the other formats
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Load, Save and Save as of a preset, a pattern, a Song and a kit (File menu of the prototype) in the binary format,
// through the file dialogues of the host; Play... in the YM Player; Import > MIDI file,
// Export > Pattern > MIDI and Export > Song > MIDI; Import > Tracker song: XM, MOD,
// S3M and OKT modules, maxYMiser songs and YM-Tracker songs, with Export >
// Song > YM-Tracker, TTrak and Arkos Tracker; Import > SNDH / YM file as patterns. The
// refusals reuse the alerts of the prototype; loading a pattern, a Song or a kit and the MIDI, tracker, YM and SNDH
// imports take an undo step (pushUndo, pushSongUndo, pushKitUndo). The exports (MIDI, WAV and stems, registers,
// trackers) and the reading of a YM, SNDH, maxYMiser or YM-Tracker tune run on a worker thread, under the busy bee,
// and end with an alert (PLAN_M7).
//
// Every host dialogue is asynchronous: the function returns at once, and the callback comes later on the message
// thread with the chosen path (never if the user cancels or the editor closes). An export follows the same pattern
// each time: copy the parameter values and the non-automatable state, start the job (startJob) with a `work` that
// renders on the worker thread from those copies only, and a `done` that runs on the message thread (from tick, through
// BackgroundJob::poll) to write the file or commit it and open the final alert. Both lambdas hold the same shared_ptr
// to the result: `work` fills it, `done` reads it (empty when the render was cancelled).
#include "pluginui/MainWindow.h"

#include "FileText.h"
#include "pluginui/SettingsWindow.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <ctime>
#include <memory>
#include <span>
#include <utility>

#include "gemui/Alert.h"
#include "plugincore/Parallel.h"
#include "plugincore/ArkosImport.h"
#include "plugincore/ArkosExport.h"
#include "plugincore/AudioExport.h"
#include "plugincore/Mapping.h"
#include "plugincore/MaxYmExport.h"
#include "plugincore/MaxYmImport.h"
#include "plugincore/MidiFiles.h"
#include "plugincore/Offline.h"
#include "plugincore/ProjectFiles.h"
#include "plugincore/RegisterFiles.h"
#include "plugincore/RegisterImport.h"
#include "plugincore/SongTime.h"
#include "plugincore/TempoGuess.h"
#include "plugincore/ReplayBinImport.h"
#include "plugincore/ReplayExport.h"
#include "plugincore/XmImport.h"
#include "plugincore/TTrakExport.h"
#include "plugincore/TTrakImport.h"
#include "plugincore/YmtExport.h"
#include "plugincore/YmtImport.h"
#include "plugincore/YmTune.h"
#include "pluginui/TuneInfo.h"
#include "ymio/Arkos.h"
#include "ymio/Lzh.h"
#include "ymio/MaxYm.h"
#include "ymio/Sndh.h"
#include "ymio/Mp3.h"
#include "ymio/Quartet.h"
#include "ymio/Sc68.h"
#include "ymio/Stymrepl.h"
#include "ymio/Syr.h"
#include "ymio/TTrak.h"
#include "ymio/YmTracker.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using plugin::FileKind;
using plugin::Track;
using namespace filetext;

namespace {
// Colours of the tracks of an import (Indus, 07/12/2026 22:04): the tracks that patterns `first` to
// `first + n - 1` of `pats` fill take the colours of the palette drawn at random, none twice while the palette has some
// left (16 tracks at least of other colours, so the three voices of each chip too). The draw is seeded with `seed`
// (the file's name or the tune's title): the same file, the same colours. With `others`, the tracks the import leaves
// empty lose theirs.
void importTrackColors(std::array<uint8_t, plugin::kTracks>& colors, const std::vector<ymseq::Pattern>& pats, int first,
                       int n, std::string_view seed, bool others) {
    uint32_t x = 2166136261u;
    for (const char c : seed) x = (x ^ uint8_t(c)) * 16777619u;
    if (!x) x = 1;
    auto draw = [&x] {  // xorshift32: the same draws on every platform
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        return x;
    };
    std::array<uint8_t, plugin::kTrackColors> palette{};
    for (int k = 0; k < plugin::kTrackColors; ++k) palette[size_t(k)] = uint8_t(k + 1);
    for (int k = plugin::kTrackColors - 1; k > 0; --k) std::swap(palette[size_t(k)], palette[draw() % uint32_t(k + 1)]);
    int next = 0;
    for (int t = 0; t < plugin::kTracks; ++t) {
        bool filled = false;
        for (int k = first; k < first + n && k < int(pats.size()) && !filled; ++k)
            filled = !pats[size_t(k)].lane(t).empty();
        if (filled) colors[size_t(t)] = palette[size_t(next++ % plugin::kTrackColors)];
        else if (others) colors[size_t(t)] = 0;
    }
}

// Why a subsong was not put with the first one (appendRegisterImport's reason), as a sentence.
std::string appendRefusal(const std::string& why) {
    static const std::pair<const char*, const char*> kSentences[] = {
        {"another DMA track", "Its DMA sound is on another track than the first subsong's."},
        {"another replay rate or speed", "It plays at another replay rate or speed than the first subsong."},
        {"another resolution or time signature", "It has another resolution or time signature than the first subsong."},
        {"another table of notes", "It plays another table of notes than the first subsong."},
        {"no DMA slot left", "No DMA slot is left in the project."},
        {"no Digidrum slot left", "No Digidrum slot is left in the project."},
        {"no instrument left", "No instrument is left in the project."},
        {"no pattern or Song left", "No pattern or Song is left in the project."},
        {"no pitch table left", "No pitch table is left in the project."},
        {"other digidrum tracks", "Its digidrums are on other tracks than the first subsong's."},
        {"other frames played", "Its routine plays other frames than the first subsong's."},
        {"other voices", "Its voices are on other tracks than the first subsong's."},
    };
    for (const auto& [code, sentence] : kSentences)
        if (why == code) return sentence;
    return why;
}

// The instrument slots up to the last one used (an import empties those past its own).
int usedInstruments(const stym::plugin::NonParamState& s) {
    int n = 0;
    for (int k = 0; k < int(s.instruments.size()); ++k)
        if (s.instruments[size_t(k)].used || !s.instruments[size_t(k)].name.empty()) n = k + 1;
    return n;
}
}  // namespace

namespace {

// Configuration file of the standalone application: the state as a host saves it.
constexpr const char* kConfigExtension = ".stymcfg";

std::string_view kindName(FileKind k) {
    switch (k) {
    case FileKind::Project: return "project";  // the whole project, .stym (Indus, 26/11/2026 08:38)
    case FileKind::Pattern: return "pattern";
    case FileKind::Song: return "song";
    case FileKind::Kit: return "drum kit";
    case FileKind::Patches: break;  // Patches window
    case FileKind::Preset: return "preset";  // the sounds, the banks and Settings
    }
    return "file";
}

// Alerts of the prototype's readers (unreadable or refused file).
std::string_view readError(FileKind k) {
    switch (k) {
    case FileKind::Project: return "Project read error.";
    case FileKind::Pattern: return "Pattern read error.";
    case FileKind::Song: return "Song read error.";
    case FileKind::Kit: return "Not a valid drum kit file.";
    case FileKind::Patches: return "Not a valid patch library file.";
    case FileKind::Preset: return "Preset read error.";
    }
    return "Read error.";
}

// WAV dialogue: formats and rates, and their keys in the preferences ("host": the host's own rate, like the
// prototype, which rendered at the rate of its AudioContext).
constexpr std::array<const char*, 3> kWavFormatKeys = {"16", "24", "32f"};
constexpr std::array<const char*, plugin::kWavRates.size() + 1> kWavRateNames = {"44.1", "48",  "88.2", "96",
                                                                                 "176.4", "192", "Host"};

// The rate of the WAV and FLAC boxes (S-2): its index in kWavRateNames from its preference ("host" and anything
// else: Host, the entry after the rates), its preference from the index, and the rate an index gives (Host: the
// host's rate, 48 kHz when the host tells none).
int wavRateIndex(const std::string& pref) noexcept {
    for (size_t i = 0; i < plugin::kWavRates.size(); ++i)
        if (pref == std::to_string(plugin::kWavRates[i])) return int(i);
    return int(plugin::kWavRates.size());
}
std::string wavRateKey(size_t index) {
    return index < plugin::kWavRates.size() ? std::to_string(plugin::kWavRates[index]) : "host";
}
uint32_t wavRateOf(size_t index, uint32_t hostRate) noexcept {
    return index < plugin::kWavRates.size() ? plugin::kWavRates[index] : hostRate ? hostRate : 48000;
}

// Length, Loop from and Fade out of the Song's WAV, FLAC and MP3 exports, as the Player's export (Indus, 07/12/2026
// 03:14): Length Time (the seconds typed, the Song starting again at its end) or Loops (the Song that many
// times through, 1 = once, as before), the two entries of the Player's; Loop from its loop point or its
// start; the fade out over the last seconds typed (0: none). Kept in the preferences.
// Appends the two pop-ups and, as the Player's export (Indus, 07/12/2026 04:29), the slider of the Length picked (Time
// in steps of 5 seconds, or Loops) and the Fade out's; readSongLength reads them from its result, `pick` the index of
// the Length row.
std::string songClock(int seconds) {
    return std::to_string(seconds / 60) + ":" + (seconds % 60 < 10 ? "0" : "") + std::to_string(seconds % 60);
}
void addSongLength(gemui::Alert::Spec& spec, Host& host) {
    const int lengthRow = int(spec.choices.size());
    spec.choices.push_back({"Length", {"Time", "Loops"}, host.prefOn("songLengthTime", false) ? 0 : 1, true});
    spec.choices.push_back({"Loop from", {"Loop point", "Start"}, host.prefOn("songLoopStart", false) ? 1 : 0, true});
    const int step = plugin::kPlayerSecondsStep;
    gemui::Alert::Spec::SliderRow time;
    time.label = "Time";
    time.min = plugin::kPlayerMinSeconds / step;
    time.max = int(plugin::kOfflineMaxSeconds) / step;
    time.value = std::atoi(host.preference("songTime", "180").c_str()) / step;
    time.text = [step](int v) { return songClock(v * step); };
    time.line = 0;
    time.choice = lengthRow;
    time.option = 0;
    gemui::Alert::Spec::SliderRow loops;
    loops.label = "Loops";
    loops.min = 1;
    loops.max = plugin::kPlayerLoopsMax;
    loops.value = std::atoi(host.preference("songLoops", "1").c_str());
    loops.line = 0;
    loops.choice = lengthRow;
    loops.option = 1;
    gemui::Alert::Spec::SliderRow fade;
    fade.label = "Fade out";
    fade.min = 0;
    fade.max = plugin::kPlayerMaxFade;
    fade.value = std::atoi(host.preference("songFade", "0").c_str());
    fade.text = [](int v) { return std::to_string(v) + " s"; };
    fade.line = 1;
    spec.sliders = {time, loops, fade};
}
void readSongLength(const gemui::Alert::Result& res, size_t pick, Host& host, plugin::PlayerExportSettings& s) {
    const bool time = res.picks[pick] == 0;
    s.fromStart = res.picks[pick + 1] == 1;
    const int seconds = std::clamp(res.sliders[0] * plugin::kPlayerSecondsStep, plugin::kPlayerMinSeconds,
                                   int(plugin::kOfflineMaxSeconds));
    const int loops = std::clamp(res.sliders[1], 1, plugin::kPlayerLoopsMax);
    const int fade = std::clamp(res.sliders[2], 0, plugin::kPlayerMaxFade);
    // One pass (Loops 1): the render of the WAV export, until the sequencer stops; the loop otherwise.
    s.loop = time || loops > 1;
    s.loops = time ? 0 : loops;
    s.seconds = seconds;
    s.fade = fade;
    host.setPreference("songLengthTime", time ? "1" : "0");
    host.setPreference("songLoopStart", s.fromStart ? "1" : "0");
    host.setPreference("songTime", std::to_string(seconds));
    host.setPreference("songLoops", std::to_string(loops));
    host.setPreference("songFade", std::to_string(fade));
}

}  // namespace

// Open dialogue of a patch library (Import of the Patches window, JSON): suggests the library file last exported, reads
// it whole (refused beyond kMaxFileBytes) and gives its text to `read`.
void MainWindow::openPatchLibrary(std::function<void(const std::string& text)> read) {
    Host::FileDialog d;
    d.title = "Import a patch library";
    d.patterns = "*.json";
    d.path = host_.session().patchFile;
    host_.chooseFileToOpen(d, [this, read = std::move(read)](const std::string& path) {
        const std::optional<std::string> text = host_.readFile(path, kMaxFileBytes);
        if (!text) {
            showMessage(readError(FileKind::Patches));
            return;
        }
        read(*text);
    });
}

void MainWindow::showPlayer() {
    // (A file of the playlist started first, when asked: TunePlayback.)
    if (player()) playerView_.poll();  // the Player view shows the tune at once
    else ymWin_.show();
}

void MainWindow::loadYmBytes(std::string_view bytes, const std::string& fileName) {
    const std::string error = host_.loadYm(bytes, fileName);
    if (error.empty()) {
        showPlayer();
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    if (error == "Unsupported file")  // ymLoad of the prototype, without the mention of PRISM
        spec.lines = {{error}, {""}, {"Expected a YM register dump (YM2 / YM3 / YM5 / YM6) or an SNDH file."}};
    else
        spec.lines = {{error}};
    gemui::Alert::open(desk_, std::move(spec));
}

// File > Import > MIDI file (the prototype's #midiInFile): the host's open dialogue, then loadMidiBytes.
void MainWindow::importMidi() {
    Host::FileDialog d;
    d.title = "Import a MIDI file";
    d.patterns = "*.mid;*.midi";
    d.path = host_.session().midiFile;
    host_.chooseFileToOpen(d, [this](const std::string& path) {
        host_.session().midiFile = path;
        const std::optional<std::string> bytes = host_.readFile(path, plugin::kMidiMaxBytes);
        if (!bytes) {
            showMessage("The file could not be read.");
            return;
        }
        askMidiImport(*bytes, baseName(path));
    });
}

void MainWindow::askMidiImport(const std::string& bytes, const std::string& fileName) {
    using ymengine::Generator;
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    const std::optional<ymio::SmfSong> m = ymio::readSmf(data);
    if (!m || m->notes.empty()) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"Unsupported MIDI file"}, {""}, {"Expected a standard MIDI file (format 0 or 1) with notes."}};
        gemui::Alert::open(desk_, std::move(spec));
        return;
    }
    const ymengine::VoiceMode mode = plugin::voiceMode(values_);
    plugin::MidiImportOptions o;
    o.track = cur_;
    o.trackDrums = drumTrack();
    o.volSubtract = extras_.global.volSubtract;
    const plugin::MidiPlan plan = plugin::midiImportPlan(*m, mode, o);
    // The drums' generator: the one the drum channel's track plays, Chipdrum otherwise.
    const int drumAt = plan.track[size_t(plan.drumChannel)];
    const Generator now = drumAt >= 0 ? plugin::effectiveGenerator(values_, drumAt) : Generator::Chip;
    const bool digi = now == Generator::Digidrum;
    // Length of the file in bars of the sequencer, for the summary.
    const int reso = std::clamp<int>(extras_.global.resolution, 0, ymseq::kResolutionCount - 1);
    int sig = ymseq::kDefaultSignature;
    for (int i = 0; i < ymseq::kSignatureCount; ++i)
        if (ymseq::kSignatures[size_t(i)].numerator == extras_.global.sigNum &&
            ymseq::kSignatures[size_t(i)].denominator == extras_.global.sigDen)
            sig = i;
    const double spq = m->division / std::max(ymseq::kResolutions[size_t(reso)].stepsPerBeat, 0.25);
    int64_t endTick = 0;
    for (const ymio::SmfNote& n : m->notes) endTick = std::max(endTick, n.end);
    const int bar = std::max(1, ymseq::barSteps(sig, reso));
    const int64_t bars = std::max<int64_t>(1, (int64_t(std::ceil(double(endTick) / spq)) + bar - 1) / bar);
    std::vector<int> chans;
    for (int c = 0; c < 16; ++c)
        if (plan.notes[size_t(c)] > 0) chans.push_back(c);

    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Import the MIDI file"},
                  {fileName},
                  {"Channels: " + std::to_string(chans.size()) + ", bars: " + std::to_string(bars) + ", " +
                       std::to_string(m->bpm) + " BPM.",
                   12}};
    // The tracks a channel may go to: those of the mode.
    const int count = plugin::trackCount(values_);
    std::vector<std::string> tracks = {"Off"};
    for (int t = 0; t < count; ++t) tracks.push_back("Track " + std::to_string(t + 1));
    // Each channel: its name, editable, that of the file's track (the name the track filled takes, 8 characters
    // as a track's), its notes, its track; 8 rows at most, then a scroll bar (Indus, 26/12/2026 11:15).
    for (int c : chans) {
        std::string label = "Ch " + std::to_string(c + 1);
        label.resize(5, ' ');
        const std::string notes = std::to_string(plan.notes[size_t(c)]);
        const int t = plan.track[size_t(c)];
        gemui::Alert::Choice ch{label, tracks, t >= 0 && t < count ? t + 1 : 0};
        ch.popup = true;
        ch.fieldChars = ch.fieldMax = int(plugin::kTrackNameMax);
        ch.text = plugin::cleanTrackName(m->names[size_t(c)]);
        ch.after = std::string(size_t(std::max(0, 5 - int(notes.size()))), ' ') + notes + " notes";
        spec.choices.push_back(std::move(ch));
    }
    spec.scrollChoices = chans.size();
    spec.choiceRows = 8;
    const bool drums = plan.notes[size_t(plan.drumChannel)] > 0;
    if (drums) {
        gemui::Alert::Choice ch{"Drums played by", {"Chipdrum", "Digidrum"}, digi ? 1 : 0};
        ch.popup = true;
        spec.choices.push_back(std::move(ch));
    }
    std::vector<std::string> patterns;
    for (int k = 0; k < ymseq::kPatterns; ++k)
        patterns.push_back(std::string(1, ymseq::bankLetter(k)) + std::to_string(k % ymseq::kBankSize + 1) +
                           (k == extras_.seq.current ? " (current)" : ""));
    {
        gemui::Alert::Choice ch{"From pattern", patterns, extras_.seq.current};
        ch.popup = true;
        spec.choices.push_back(std::move(ch));
        gemui::Alert::Choice how{"Notes in place", {"Replace", "Merge"}, 0};
        how.popup = true;
        spec.choices.push_back(std::move(how));
    }
    // The tempo checked unless the current pattern holds notes on a track the file leaves alone; Song
    // entries only for an empty Song.
    bool others = false;
    {
        const ymseq::Pattern& q = extras_.seq.cur();
        for (int t = 0; t < plugin::kTracks && !others; ++t)
            others = std::find(plan.track.begin(), plan.track.end(), t) == plan.track.end() && q.lane(t).hasNotes(q.steps);
    }
    const bool songEmpty = extras_.seq.song.entries.empty();
    // The tracks' names from the channels: not in the 3-channel modes, whose channels the chip names.
    const bool named = !mode3();
    spec.checks = {{"Velocities as VOL", true},
                   {"Tempo of the file (" + std::to_string(m->bpm) + " BPM)", !others},
                   {songEmpty ? "Song entries (the Song is empty)" : "Song entries (the Song is not empty)",
                    songEmpty, songEmpty},
                   {"Pattern length from the file", true},
                   {named ? "Track names from the channels" : "Track names from the channels (not in 3 channels)",
                    named, named}};
    spec.buttons = {"Cancel", "Import"};
    spec.defaultButton = spec.focusButton = 1;
    spec.escapeButton = 0;
    gemui::Alert::open(desk_, std::move(spec), [this, bytes, fileName, chans, drums, o](const gemui::Alert::Result& res) {
        if (res.button != 1) return;
        const std::vector<int>& picks = res.picks;
        const auto check = [&res](size_t k) { return k < res.checks.size() && res.checks[k]; };
        plugin::MidiImportOptions box = o;
        box.pick = true;
        box.channels.fill(-1);
        size_t i = 0;
        for (int c : chans) {
            const int pick = i < picks.size() ? picks[i] : 0;
            box.channels[size_t(c)] = pick - 1;
            if (i < res.choiceTexts.size()) box.names[size_t(c)] = plugin::cleanTrackName(res.choiceTexts[i]);
            ++i;
        }
        if (drums) box.drums = i < picks.size() && picks[i++] == 1 ? Generator::Digidrum : Generator::Chipdrum;
        box.first = i < picks.size() ? picks[i] : -1;
        ++i;
        box.merge = i < picks.size() && picks[i] == 1;
        box.velocities = check(0);
        box.song = check(2);
        box.fit = check(3);
        box.nameTracks = check(4);
        if (std::none_of(box.channels.begin(), box.channels.end(), [](int t) { return t >= 0; }))
            return;  // every channel Off: nothing to import
        loadMidiBytes(bytes, fileName, box, check(1));
    });
}

bool MainWindow::isMidiFile(std::string_view path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) return false;
    std::string ext(path.substr(dot + 1));
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext == "mid" || ext == "midi";
}

// A MIDI file dropped on the window, the Piano Roll's or any other (Indus, 27/10/2026 21:02); a sample
// dropped on the drawing of the Digidrums or DMA window (Indus, 30/10/2026 02:42).
bool MainWindow::dropFiles(const std::vector<std::string>& paths, std::optional<gemui::Point> at,
                           gemui::Modifiers mods) {
    // A controller to install, wherever it is dropped.
    const auto controllerFile = [](const std::string& f) {
        if (f.size() <= 8) return false;
        std::string ext = f.substr(f.size() - 8);
        for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
        return ext == ".stymctl";
    };
    if (std::any_of(paths.begin(), paths.end(), controllerFile)) {
        for (const std::string& f : paths)
            if (controllerFile(f)) importController(f);
        return true;
    }
    if (at) {
        const gemui::Widget* w = desk_.widgetAt(*at);
        const auto sample =
            std::find_if(paths.begin(), paths.end(), [](const std::string& f) { return !isMidiFile(f); });
        if (sample != paths.end() && w && sampleEd_.isWave(*w)) {  // the SAMPLE EDITOR's slot
            loadSampleFile(sampleEd_.slotRef().dma, sampleEd_.slotRef().slot, *sample);
            return true;
        }
        if (sample != paths.end() && w && (digi_.isWave(*w) || dma_.isWave(*w))) {
            const bool dma = dma_.isWave(*w);
            loadSampleFile(dma, dma ? dma_.slot() : digi_.slot(), *sample);
            return true;
        }
    }
    // STYM2149 Synth: samples only, dropped on the drawing of a slot; no MIDI file for the patterns, no tune.
    if (host_.synthApp()) return false;
    // A MIDI file on the lines of the Tracker or the grid of the Piano Roll (Indus, 26/12/2026): its notes
    // alone, from the track and the step under the pointer.
    if (at && !player()) {
        const auto midi = std::find_if(paths.begin(), paths.end(), [](const std::string& f) { return isMidiFile(f); });
        const gemui::Widget* w = desk_.widgetAt(*at);
        int track = -1, step = -1;
        if (midi != paths.end() && w == &tracker_.grid_) {
            if (const std::optional<TrackerGrid::Hit> h = tracker_.grid_.hitAt(*at); h && h->track >= 0) {
                track = h->track;
                step = h->step;
            }
        } else if (midi != paths.end() && w == &seq_.grid_) {
            step = seq_.dropStep(*at);
            if (step >= 0) track = cur_;
        }
        if (track >= 0 && step >= 0) {
            const std::optional<std::string> bytes = host_.readFile(*midi, plugin::kMidiMaxBytes);
            if (!bytes) showMessage("The file could not be read.");
            else dropMidiNotes(*bytes, track, step, mods.shift);
            return true;
        }
    }
    // The Player view: the files the player plays go to the end of the playlist, those of a folder too;
    // the first of them plays when no tune plays.
    if (player()) {
        // On the free desktop (Indus, 27/11/2026): the tunes and playlist files become shortcuts there; the
        // others (folders) and those that find no free cell go on as dropped on the window.
        if (at && shortcuts_.shown() && onFreeDesk(*at)) {
            const std::vector<std::string> rest = shortcuts_.drop(paths, *at);
            repaint();
            if (rest.empty()) return true;
            if (rest.size() < paths.size()) {
                dropFiles(rest);
                return true;
            }
        }
        PlayerView::Removed removed;  // the subsongs a playlist file removes
        bool capped = false;          // a folder's subfolders down to kFolderMaxFiles files
        PlayerView::Loops loops;      // its Loops
        const std::vector<std::string> tunes = playerView_.expand(paths, &removed, &capped, &loops);
        if (!tunes.empty()) {
            // Playlist files alone: added without playing; tunes: the first plays when none plays.
            playerView_.addFiles(tunes, !PlayerView::onlyPlaylists(paths), &removed, &loops);
            if (capped) showMessage(PlayerView::kFolderCapped, gemui::AlertIcon::Note);
            return true;
        }
    }
    const auto it = std::find_if(paths.begin(), paths.end(), [](const std::string& f) { return isMidiFile(f); });
    if (it == paths.end()) return false;
    host_.session().midiFile = *it;
    const std::optional<std::string> bytes = host_.readFile(*it, plugin::kMidiMaxBytes);
    if (!bytes) showMessage("The file could not be read.");
    else loadMidiBytes(*bytes, baseName(*it));
    return true;
}

void MainWindow::dropMidiNotes(std::string_view bytes, int track, int step, bool replace) {
    using ymengine::Generator;
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    const int reso = std::clamp<int>(extras_.global.resolution, 0, ymseq::kResolutionCount - 1);
    plugin::MidiNotesOptions options;
    options.stepsPerQuarter = ymseq::kResolutions[size_t(reso)].stepsPerBeat;
    options.track = track;
    options.step = step;
    options.replace = replace;
    options.volSubtract = extras_.global.volSubtract;
    for (int t = 0; t < plugin::kTracks; ++t) {
        const Generator g = plugin::effectiveGenerator(values_, t);
        options.drums[size_t(t)] = g == Generator::Chipdrum || g == Generator::Digidrum;
    }
    ymseq::Project p = extras_.seq;
    const std::optional<plugin::MidiNotes> r = plugin::importMidiNotes(data, plugin::voiceMode(values_), p, options);
    if (!r) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"Unsupported MIDI file"}, {""}, {"Expected a standard MIDI file (format 0 or 1) with notes."}};
        gemui::Alert::open(desk_, std::move(spec));
        return;
    }
    const int idx = p.current;
    if (p.patterns[size_t(idx)].sameContent(extras_.seq.patterns[size_t(idx)]) && extras_.seq.used.test(size_t(idx)))
        return;
    seq_.pushUndo();  // one undo step for the whole drop
    seq_.edit([&p, idx](plugin::NonParamState& s) {
        s.seq.patterns[size_t(idx)] = p.patterns[size_t(idx)];
        s.seq.used.set(size_t(idx));
    });
}

void MainWindow::loadSampleFile(bool dma, int slot, const std::string& path) {
    const int count = dma ? ymengine::kDmaSlotsMax : ymengine::kDigidrumSlotsMax;
    if (slot < 0 || slot >= count || path.empty()) return;
    auto load = [this, dma, slot, path] {
        if (dma) host_.loadDmaSample(slot, path);
        else host_.loadDigidrum(slot, path);
    };
    const bool full = dma ? !extras_.dmaSamples[size_t(slot)].empty() : !extras_.digidrums[size_t(slot)].empty();
    if (!full) return load();
    // The sample in place, named when it has a name, and the file that would replace it.
    const std::string& name = dma ? extras_.dmaNames[size_t(slot)] : extras_.digiSlots[size_t(slot)].name;
    std::string file = baseName(path);
    if (const size_t dot = file.find_last_of('.'); dot != std::string::npos && dot > 0) file.resize(dot);
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    const std::string where = "Slot " + std::to_string(slot + 1);
    spec.lines = {{name.empty() ? where + " already holds a sample." : where + " already holds \"" + name + "\"."},
                  {"Replace it with \"" + file + "\"?"}};
    spec.confirmButtons("Replace");  // Cancel, the safest choice, by default
    gemui::Alert::open(desk_, std::move(spec), [load](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk) load();
    });
}

void MainWindow::loadMidiBytes(std::string_view bytes, const std::string& fileName,
                               std::optional<plugin::MidiImportOptions> box, bool tempo) {
    // midiImport: the file is converted on a copy of the project; if refused, nothing changes. Its steps are those of
    // the sequencer's resolution, its patterns as long as the file in the sequencer's bars.
    using ymengine::Generator;
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    const ymengine::VoiceMode mode = plugin::voiceMode(values_);
    const int reso = std::clamp<int>(extras_.global.resolution, 0, ymseq::kResolutionCount - 1);
    int sig = ymseq::kDefaultSignature;
    for (int i = 0; i < ymseq::kSignatureCount; ++i)
        if (ymseq::kSignatures[size_t(i)].numerator == extras_.global.sigNum &&
            ymseq::kSignatures[size_t(i)].denominator == extras_.global.sigDen)
            sig = i;
    plugin::MidiImportOptions options = box ? *box : plugin::MidiImportOptions{};
    options.stepsPerQuarter = ymseq::kResolutions[size_t(reso)].stepsPerBeat;
    options.barSteps = ymseq::barSteps(sig, reso);
    // A file with one channel goes to the focused track, as drums on a drum track.
    options.track = cur_;
    options.trackDrums = drumTrack();
    options.volSubtract = extras_.global.volSubtract;  // (bug review 04/12/2026)
    auto convert = [&](Generator drums) {
        auto p = std::make_shared<ymseq::Project>(extras_.seq);
        options.drums = drums;
        std::optional<plugin::MidiImport> r = plugin::importMidi(data, mode, *p, options);
        return std::make_pair(std::shared_ptr<const ymseq::Project>(std::move(p)), std::move(r));
    };
    const auto chip = convert(box ? box->drums : Generator::Chipdrum);
    const std::shared_ptr<const ymseq::Project> p = chip.first;
    const std::optional<plugin::MidiImport>& r = chip.second;
    if (!r) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"Unsupported MIDI file"}, {""}, {"Expected a standard MIDI file (format 0 or 1) with notes."}};
        gemui::Alert::open(desk_, std::move(spec));
        return;
    }
    // Drums (channel 10, Indus, 27/10/2026 21:18): a track that already plays Chipdrum or Digidrum keeps it;
    // otherwise, or with no track left for them, an alert asks which of the two plays them (Digidrum in 3 channels:
    // the Digidrum track, converted apart). Cancel imports nothing.
    int drumAt = -1;
    for (int t = 0; t < plugin::kTracks; ++t)
        if (r->drum[size_t(t)]) drumAt = t;
    const Generator now = drumAt >= 0 ? plugin::effectiveGenerator(values_, drumAt) : Generator::Chip;
    std::function<void()> place;
    std::array<bool, plugin::kTracks> fills = r->on;  // tracks the import fills, whichever generator plays the drums
    if (box) {  // the box chose the drums and the tempo
        place = [this, p, r = *r, fileName, drums = box->drums, tempo] {
            applyMidiImport(*p, r, fileName, drums, tempo ? 1 : 0);
        };
    } else if (!r->percussion || now == Generator::Chipdrum || now == Generator::Digidrum) {
        place = [this, p, r = *r, fileName, now] {
            applyMidiImport(*p, r, fileName, now == Generator::Digidrum ? Generator::Digidrum : Generator::Chipdrum);
        };
    } else {
        const bool chips = !ymengine::studioMode(mode);
        const auto digi = chips ? convert(Generator::Digidrum) : chip;
        if (!digi.second) return;  // the same file: cannot happen
        int digiAt = -1;
        for (int t = 0; t < plugin::kTracks; ++t) {
            fills[size_t(t)] = fills[size_t(t)] || digi.second->on[size_t(t)];
            if (digi.second->drum[size_t(t)]) digiAt = t;
        }
        place = [this, p, r = *r, pd = digi.first, rd = *digi.second, fileName, chips, digiAt] {
            gemui::Alert::Spec spec;
            spec.icon = gemui::AlertIcon::Question;
            spec.lines = {{"The MIDI file holds drums (channel 10)."}, {"Play them with Chipdrum or Digidrum?"}};
            if (chips)
                spec.lines.push_back({"Digidrum: on track " + std::to_string(digiAt + 1) + ", the Digidrum track.", 12});
            spec.buttons = {"Cancel", "Chipdrum", "Digidrum"};
            spec.defaultButton = spec.focusButton = 1;
            spec.escapeButton = 0;
            gemui::Alert::open(desk_, std::move(spec), [this, p, r, pd, rd, fileName](int button, const std::string&) {
                if (button == 1) applyMidiImport(*p, r, fileName, Generator::Chipdrum);
                if (button == 2) applyMidiImport(*pd, rd, fileName, Generator::Digidrum);
            });
        };
    }
    // Notes that the file replaces, on the tracks it fills in the patterns it takes: asked first (Indus, 27/10/2026
    // 21:02); the other tracks keep theirs, so a file on an empty track asks nothing (Indus, 28/10/2026
    // 02:06). Cancel, the default button, imports nothing.
    std::vector<int> held;
    for (int t = 0; t < plugin::kTracks; ++t) {
        if (!fills[size_t(t)] || options.merge) continue;  // merged: nothing replaced
        bool notes = false;
        for (int k = r->first; k < r->first + r->patterns && !notes; ++k) {
            const ymseq::Pattern& q = extras_.seq.patterns[size_t(k)];
            if (extras_.seq.used.test(size_t(k)) || k == extras_.seq.current) notes = q.lane(t).hasNotes(q.steps);
        }
        if (notes) held.push_back(t + 1);
    }
    if (held.empty()) {
        place();
        return;
    }
    std::string tracks = held.size() == 1 ? "Track " + std::to_string(held[0]) + " holds"
                         : held.size() > 3 ? std::to_string(held.size()) + " tracks hold"
                                           : "Tracks ";
    if (held.size() == 2 || held.size() == 3) {
        for (size_t i = 0; i < held.size(); ++i)
            tracks += (i == 0 ? "" : i + 1 == held.size() ? " and " : ", ") + std::to_string(held[i]);
        tracks += " hold";
    }
    const std::string which = r->patterns > 1 ? "patterns " + std::to_string(r->first + 1) + " to " +
                                                    std::to_string(r->first + r->patterns)
                                              : "pattern " + std::to_string(r->first + 1);
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{tracks + " notes. Replace them?"}, {"The MIDI file fills " + which + ".", 12}};
    spec.confirmButtons("Replace");
    gemui::Alert::open(desk_, std::move(spec), [place](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk) place();
    });
}

// A song imported while the sequencer plays in Song mode is played from its start (Indus, 08/11/2026): Start
// of the transport, its first entry and its first step, rather than the position of the song it replaces. Outside
// Song mode, the first pattern of the import waits for the end of the loop, like a pattern choice.
void MainWindow::restartImportedSong(bool wasPlaying) {
    if (!wasPlaying || !extras_.global.songMode || extras_.seq.song.empty()) return;
    seq_.transportStart();
}

void MainWindow::applyMidiImport(const ymseq::Project& p, const plugin::MidiImport& r, const std::string& fileName,
                                 ymengine::Generator drums, int tempo) {
    // One undo step for the whole import (the prototype kept only the current pattern, pushUndo): the patterns up to
    // the last one filled.
    UndoEntry e;
    e.kind = UndoEntry::Kind::Import;
    e.index = r.first + r.patterns;
    host_.session().undo.push(undoEntryLike(e));
    // The filled tracks switched on, Chipdrum or Digidrum for the drums (channel 10); a melodic track keeps a
    // melodic generator, Chip Voice instead of a drum one. The other tracks stay as they are. Tempo of the
    // file (GLOB.bpm) unless the file joins notes of other tracks. One host gesture per parameter that changes,
    // values_ updated at once; the import's undo step holds them all.
    auto gesture = [this](int idx, float v) {
        if (host_.param(idx) == v) return;
        host_.beginGesture(idx);
        host_.setParam(idx, v);
        host_.endGesture(idx);
        values_[size_t(idx)] = host_.param(idx);
    };
    for (int t = 0; t < plugin::kTracks; ++t) {
        if (!r.on[size_t(t)]) continue;
        gesture(plugin::paramIndex(t, Track::On), 1.0f);
        const auto g = ymengine::Generator(plugin::intValue(values_, t, Track::Generator));
        const bool drumNow = g == ymengine::Generator::Chipdrum || g == ymengine::Generator::Digidrum;
        if (r.drum[size_t(t)]) gesture(plugin::paramIndex(t, Track::Generator), float(int(drums)));
        else if (drumNow) gesture(plugin::paramIndex(t, Track::Generator), float(int(ymengine::Generator::Chip)));
    }
    if (tempo < 0 ? !r.kept : tempo > 0)
        gesture(plugin::paramIndex(plugin::Global::FreeTempo), plugin::midiImportTempo(r));
    // Patterns and Song; the first pattern filled becomes current (while playing, at the end of the loop, like a
    // pattern choice).
    const bool play = seq_.playing();
    bool changed = false;
    host_.editExtras([&](plugin::NonParamState& s) {
        for (int k = r.first; k < r.first + r.patterns; ++k) s.seq.patterns[size_t(k)] = p.patterns[size_t(k)];
        for (int t = 0; t < plugin::kTracks; ++t)  // the filled tracks lose their own length
            if (r.on[size_t(t)]) s.seq.tracks[size_t(t)].length = p.tracks[size_t(t)].length;
        s.seq.used |= p.used;
        if (r.song) s.seq.song = p.song;
        // Colours of the tracks filled: those of the tracks imported only.
        std::array<uint8_t, plugin::kTracks> colors = s.trackColors;
        importTrackColors(colors, p.patterns, r.first, r.patterns, fileName, false);
        for (int t = 0; t < plugin::kTracks; ++t)
            if (r.on[size_t(t)]) s.trackColors[size_t(t)] = colors[size_t(t)];
        for (int t = 0; t < plugin::kTracks; ++t)  // the channels' names of the box
            if (!r.names[size_t(t)].empty()) s.trackNames[size_t(t)] = r.names[size_t(t)];
        s.seq.viewBank = r.first / ymseq::kBankSize;
        changed = s.seq.select(r.first, play);
    });
    if (changed) host_.seqCommand(Host::SeqCommand::Select, r.first);
    pullExtras();
    if (r.song) restartImportedSong(play);
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    for (std::string& l : plugin::midiImportMessage(r, fileName)) {
        // The box's tempo: the line of the tracks kept says what became of it.
        if (r.kept && tempo > 0 && l == "The other tracks and the tempo stay.") l = "The other tracks stay.";
        spec.lines.push_back({std::move(l)});
    }
    if (!r.kept && tempo == 0) spec.lines.push_back({"The tempo stays."});
    gemui::Alert::open(desk_, std::move(spec));
}

// File > Import > Tracker song (Indus, 29/10/2026 21:37): one entry for the trackers, the format given by the
// content of the file: XM, MOD, S3M and OKT modules, maxYMiser songs,
// YM-Tracker songs, TTrak modules, Arkos Tracker songs, Quartet songs.
void MainWindow::importTracker() {
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    Host::FileDialog d;
    d.title = "Import a tracker song";
    d.patterns = "*.xm;*.mod;*.s3m;*.okt;*.mys;*.myv;*.ymt;*.tpm;*.aks;*.4v;*.set;*.XM;*.MOD;*.S3M;*.OKT;*.MYS;*.MYV;"
                 "*.YMT;*.TPM;*.AKS;*.4V;*.SET";
    d.path = host_.session().trackerFile;
    host_.chooseFileToOpen(d, [this](const std::string& path) {
        host_.session().trackerFile = path;
        const std::optional<std::string> bytes = host_.readFile(path, std::max(plugin::kXmMaxBytes, kMaxYmBytes));
        if (!bytes) {
            showMessage("The file could not be read.");
            return;
        }
        loadTrackerBytes(*bytes, path);
    });
}

// File > Import > Replay BIN (Indus, 16/11/2026 09:20): a Replay BIN (or its .SYR module) exported by
// STYM2149, read back into patterns, Songs and instruments on the worker thread.
void MainWindow::importReplayBin() {
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    Host::FileDialog d;
    d.title = "Import a Replay BIN";
    d.patterns = "*.bin;*.syr;*.BIN;*.SYR";
    d.path = host_.session().trackerFile;
    host_.chooseFileToOpen(d, [this](const std::string& path) {
        host_.session().trackerFile = path;
        const std::optional<std::string> bytes = host_.readFile(path, 1u << 20);
        if (!bytes) {
            showMessage("The file could not be read.");
            return;
        }
        loadReplayBinBytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size()),
                           baseName(path));
    });
}

void MainWindow::loadReplayBinBytes(std::span<const uint8_t> data, const std::string& fileName) {
    const auto refuse = [this, fileName](const std::string& why) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"Replay BIN not imported"}, {""}, {fileName}, {why}};
        gemui::Alert::open(desk_, std::move(spec));
    };
    if (plugin::replayBinModule(data).empty()) {
        refuse("Not a Replay BIN or a .SYR module of STYM2149.");
        return;
    }
    auto bytes = std::make_shared<const std::vector<uint8_t>>(data.begin(), data.end());
    auto x = std::make_shared<plugin::NonParamState>(host_.extras());
    auto out = std::make_shared<plugin::RegisterImportResult>();
    startJob([bytes, x, out](const std::atomic<bool>&) { *out = plugin::importReplayBin(*bytes, *x); },
             [this, x, out, fileName, refuse] {
                 if (out->import)
                     applyRegisterImport(*x, *out->import, plugin::replayBinImportMessage(*out->import, fileName));
                 else
                     refuse(out->error);
             });
}

void MainWindow::loadTrackerBytes(const std::string& bytes, const std::string& path) {
    const std::string name = baseName(path);
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    if (isMys(bytes) || isMyv(bytes)) {
        maxYmPair(path, bytes, [this](std::string_view song, std::string_view voices, const std::string& songName) {
            loadMaxYmBytes(song, voices, songName);
        });
        return;
    }
    if (bytes.rfind("YMT1", 0) == 0) {
        loadYmtBytes(data, name);
        return;
    }
    if (ymio::isTtrakModule(data)) {
        loadTtrakBytes(data, name);
        return;
    }
    if (ymio::isArkosSong(data)) {
        loadArkosBytes(data, name);
        return;
    }
    if (const std::optional<plugin::ModuleFormat> format = plugin::moduleFormat(data)) {
        loadXmBytes(bytes, name, *format);
        return;
    }
    if (ymio::looksLikeQuartetScore(data) || ymio::looksLikeQuartetSet(data)) {
        quartetPair(path, bytes, [this](const std::string& both, const std::string& song) {
            loadXmBytes(both, song, plugin::ModuleFormat::Quartet);
        });
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Tracker song not imported"},
                  {""},
                  {name},
                  {"Expected an XM, MOD, S3M, OKT, maxYMiser,"},
                  {"YM-Tracker, TTrak, Arkos Tracker or Quartet file."}};
    gemui::Alert::open(desk_, std::move(spec));
}

void MainWindow::loadXmBytes(std::string_view bytes, const std::string& fileName, plugin::ModuleFormat format,
                             int subsong) {
    // The module is converted on a copy of the project; if refused, nothing changes.
    auto data = std::make_shared<const std::string>(bytes);
    // Quartet played on an ST (Indus, 05/12/2026 15:45): its samples mixed in software and played by the YM,
    // as the Player plays a module on an ST, through the table of Settings > ST table.
    const bool stMix = format == plugin::ModuleFormat::Quartet && iv(plugin::Global::Computer) == 0;
    const ymengine::YmTable table = stTable();
    auto convert = [this, data, format, subsong, stMix, table](ymengine::VoiceMode mode) {
        auto xp = std::make_shared<plugin::NonParamState>(extras_);
        if (stMix && !ymengine::studioMode(mode)) {
            xp->global.ymTable = table;
            xp->global.ymMix = ymengine::kYmReplays[size_t(table)].volume;
            xp->global.ymMixHz = ymengine::kYmReplays[size_t(table)].hz;
        }
        const std::span<const uint8_t> d(reinterpret_cast<const uint8_t*>(data->data()), data->size());
        plugin::XmImportResult r = plugin::importModule(format, d, mode, *xp, subsong);
        return std::pair{xp, std::move(r)};
    };
    auto first = convert(plugin::voiceMode(values_));
    const std::shared_ptr<plugin::NonParamState> xp = first.first;
    const plugin::XmImportResult& r = first.second;
    if (!r.import) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{std::string(plugin::moduleFormatName(format)) + " not imported"}, {""}, {fileName}, {r.error}};
        gemui::Alert::open(desk_, std::move(spec));
        return;
    }
    if (!plugin::xmWantsStudio(*r.import)) {
        confirmXmImport(xp, std::make_shared<const plugin::XmImport>(*r.import), fileName);
        return;
    }
    // More channels than the DMA track of a 3-channel mode, or than the 16 tracks
    // of 16 ch: the studio mode that plays them all, 16 or 32 ch, or the current mode. The studio mode by
    // default, the one that plays the whole module.
    const ymengine::VoiceMode now = plugin::voiceMode(values_), wide = plugin::xmStudioMode(*r.import);
    const bool sixteen = now == ymengine::VoiceMode::Studio16;
    const bool to32 = wide == ymengine::VoiceMode::Studio32;
    const int chips = ymengine::chipsOf(now);  // 1 to 16 in the Authentic modes
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"The module plays " + std::to_string(r.import->played) + " channels."},
                  {to32 ? "32 ch plays up to 32 of them on DMA tracks;" : "16 ch plays up to 16 of them on DMA tracks;"},
                  {sixteen ? std::string("16 ch plays 16 and leaves the others out.")
                           : plugin::voiceModeName(now) + " plays " + std::to_string(plugin::dmaTrackCount(now)) +
                                 " and leaves the others out."}};
    spec.buttons = {"Cancel", sixteen ? "16 ch" : chips > 1 ? plugin::voiceModeName(now) : std::string("3ch"),
                    to32 ? "32 ch" : "16 ch"};
    spec.defaultButton = spec.focusButton = 2;
    spec.escapeButton = 0;
    auto kept = std::make_shared<const plugin::XmImport>(*r.import);
    gemui::Alert::open(desk_, std::move(spec), [this, convert, xp, kept, fileName, wide](int b, const std::string&) {
        if (b == 1) {
            confirmXmImport(xp, kept, fileName);
        } else if (b == 2) {
            auto studio = convert(wide);
            if (studio.second.import)
                confirmXmImport(studio.first, std::make_shared<const plugin::XmImport>(*studio.second.import),
                                fileName);
        }
    });
}

namespace {
// The samples of the project that an imported tune does not give are unloaded (Indus, 02/12/2026 04:10):
// every Digidrum slot when the tune has no digidrums, the DMA slots from `dmaFrom` (those past the tune's).
void unloadOtherSamples(plugin::NonParamState& s, bool digidrums, int dmaFrom) {
    if (!digidrums) {
        s.digidrums.fill({});
        s.digiSlots.fill({});
    }
    for (int k = std::max(0, dmaFrom); k < ymengine::kDmaSlotsMax; ++k) {
        s.dma.slots[size_t(k)] = {};
        s.dmaSamples[size_t(k)] = {};
        s.dmaNames[size_t(k)].clear();
    }
}
}  // namespace

// Its samples, on the STE it sets, may go past the memory of the Atari: asked first. None in 16 or 32 ch.
void MainWindow::confirmXmImport(std::shared_ptr<plugin::NonParamState> xp, std::shared_ptr<const plugin::XmImport> mp,
                                 const std::string& fileName) {
    plugin::ParamValues after{};
    for (int i = 0; i < plugin::kParamCount; ++i) after[size_t(i)] = host_.param(i);
    plugin::xmImportValues(*mp, after);
    // On the heap: over 250 KB (review 22/11/2026, R17).
    const auto next = std::make_unique<plugin::NonParamState>(extras_);
    for (int k = 0; k < mp->instruments; ++k) next->dmaSamples[size_t(k)] = xp->dmaSamples[size_t(k)];
    unloadOtherSamples(*next, false, mp->instruments);
    confirmMemory(*next, plugin::voiceMode(after), plugin::steMachine(after),
                  [this, xp, mp, fileName] { applyXmImport(*xp, *mp, fileName); });
}

void MainWindow::applyXmImport(const plugin::NonParamState& x, const plugin::XmImport& m, const std::string& fileName) {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Import;
    e.index = m.patterns;
    e.xm = true;
    e.slots = std::max(m.instruments, usedInstruments(extras_));  // those of the former import emptied too
    e.digis = true;  // the Digidrums it unloads
    host_.session().undo.push(undoEntryLike(e));
    // STE machine (DMA sound), tracks switched on or off, DMA type of the tracks in 32-channel mode (in
    // 3-channel mode, the DMA tracks are DMA anyway), VBL rate (Ticks) or free tempo (BPM): xmImportValues.
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
    plugin::xmImportValues(m, v);
    // Mixed for the YM: the machine stays as it was (an ST), its samples on the YM through Sample Mix.
    if (m.mix) {
        for (const plugin::MachineField f : {plugin::MachineField::Computer, plugin::MachineField::Clock}) {
            const int i = plugin::paramIndex(plugin::machineParam(0, f));
            v[size_t(i)] = host_.param(i);
        }
        v[size_t(plugin::paramIndex(plugin::Global::SampleMix))] = float(int(plugin::SampleMix::Ym));
    }
    // 16 or 32 ch chosen for a module of many channels.
    const bool newMode = iv(plugin::Global::VoiceMode) != int(m.mode);
    for (int i = 0; i < plugin::kParamCount; ++i) {
        if (host_.param(i) == v[size_t(i)]) continue;
        host_.beginGesture(i);
        host_.setParam(i, v[size_t(i)]);
        host_.endGesture(i);
        values_[size_t(i)] = host_.param(i);
    }
    if (newMode) panic();  // as a change of Voices
    // Patterns, Song, instruments, DMA samples and rate; the first pattern becomes current (while playing, at the end
    // of the loop, like a pattern choice).
    const bool play = seq_.playing();
    bool changed = false;
    host_.editExtras([&](plugin::NonParamState& s) {
        for (int k = 0; k < m.patterns; ++k) s.seq.patterns[size_t(k)] = x.seq.patterns[size_t(k)];
        s.seq.used |= x.seq.used;
        s.seq.song = x.seq.song;
        importTrackColors(s.trackColors, x.seq.patterns, 0, m.patterns, fileName, true);
        // The instruments replaced, not added to (Indus, 06/12/2026 03:32): those past the module's emptied.
        for (int k = m.instruments, n = usedInstruments(s); k < n; ++k) s.instruments[size_t(k)] = plugin::Instrument{};
        for (int k = 0; k < m.instruments; ++k) {
            s.instruments[size_t(k)] = x.instruments[size_t(k)];
            s.dma.slots[size_t(k)] = x.dma.slots[size_t(k)];
            s.dmaSamples[size_t(k)] = x.dmaSamples[size_t(k)];
            s.dmaNames[size_t(k)] = x.dmaNames[size_t(k)];
        }
        // A module has no Digidrums: those of the project unloaded, and the DMA slots past its samples.
        unloadOtherSamples(s, false, m.instruments);
        s.global.timing = x.global.timing;
        s.global.speed = x.global.speed;
        // A module plays every frame, its notes in equal temperament: the cadence and the table of notes
        // of a tune imported before go.
        s.global.framesPlayed = x.global.framesPlayed;
        s.global.volSubtract = x.global.volSubtract;
        s.global.digiNoteFirst = x.global.digiNoteFirst;  // the import's: Digidrum
        for (int t = 0; t < ymseq::kTracks; ++t) {  // the import's: the project's step volume
            s.seq.tracks[size_t(t)].stepVol = x.seq.tracks[size_t(t)].stepVol;
            s.tracks[size_t(t)].seq.stepVol = x.tracks[size_t(t)].seq.stepVol;
        }
        s.global.framesOf = x.global.framesOf;
        s.global.framesPhase = x.global.framesPhase;
        s.global.noteTable = x.global.noteTable;
        if (m.mix) {  // its table and level for the YM's software mix
            s.global.ymTable = x.global.ymTable;
            s.global.ymMix = x.global.ymMix;
            s.global.ymMixHz = x.global.ymMixHz;
        }
        s.seq.pitchBank = x.seq.pitchBank;  // the bank of pitch tables: the tune's, or none
        s.seq.viewBank = 0;
        changed = s.seq.select(0, play);
    });
    if (changed) host_.seqCommand(Host::SeqCommand::Select, 0);
    pullExtras();
    restartImportedSong(play);
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    for (std::string& l : plugin::xmImportMessage(m, fileName)) spec.lines.push_back({std::move(l)});
    gemui::Alert::open(desk_, std::move(spec));
}

// File > Import > SNDH / SC68 / YM file (one entry, Indus, 29/10/2026 21:40; SC68 earlier): the
// tune becomes patterns (RegisterImport.h), its format read from its content as the YM Player does.
void MainWindow::importRegisters() {
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    Host::FileDialog d;
    d.title = "Import an SNDH, SC68, YM, PT3 or VGM file";
    d.patterns = "*.sndh;*.snd;*.sc68;*.ym;*.ym2;*.ym3;*.ym5;*.ym6;*.pt3;*.vgm;*.vgz";
    d.path = host_.session().sndhFile;
    host_.chooseFileToOpen(d, [this](const std::string& path) {
        host_.session().sndhFile = path;
        const std::optional<std::string> bytes = host_.readFile(path, kMaxYmBytes);
        if (!bytes) {
            showMessage("The file could not be read.");
            return;
        }
        loadRegisterBytes(*bytes, baseName(path));
    });
}

namespace {

// The kind of a tune imported, for the titles of the alerts: 'Y' a YM dump, 'S' an SNDH, 'C' an SC68.
char tuneKind(const plugin::YmTune& t) noexcept {
    return !t.sndh ? 'Y' : t.sndh->format == ymio::SndhFile::Format::Sc68 ? 'C' : 'S';
}

void registerRefusal(gemui::Desktop& desk, char kind, const std::string& fileName, const std::string& why) {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{kind == 'C' ? "SC68 not imported" : kind == 'S' ? "SNDH not imported" : "YM not imported"},
                  {""},
                  {fileName},
                  {why}};
    if (why == "Unsupported file")  // the YM Player's alert (loadYmBytes)
        spec.lines.push_back({"Expected a YM register dump (YM2 / YM3 / YM5 / YM6), an SNDH, an SC68, a PT3 or a VGM file."});
    gemui::Alert::open(desk, std::move(spec));
}

// Options of the grid dialogue: common values, and the guess when it is none of them.
std::vector<int> withGuess(std::vector<int> values, int guess) {
    if (std::find(values.begin(), values.end(), guess) == values.end()) {
        values.push_back(guess);
        std::sort(values.begin(), values.end());
    }
    return values;
}

// The tune with its SC68 tracks played `hz` times a second: their lengths in frames follow.
std::shared_ptr<const plugin::YmTune> withReplayRate(const plugin::YmTune& tune, int hz) {
    if (!tune.sndh || tune.sndh->format != ymio::SndhFile::Format::Sc68) return std::make_shared<plugin::YmTune>(tune);
    auto f = std::make_shared<ymio::SndhFile>(*tune.sndh);
    for (size_t i = 0; i < f->starts.size(); ++i) {
        ymio::SndhStart& st = f->starts[i];
        if (i < f->info.frames.size() && st.tickRate > 0)
            f->info.frames[i] = uint32_t(uint64_t(f->info.frames[i]) * uint64_t(hz) / uint64_t(st.tickRate));
        st.tickRate = hz;
        st.vbl = hz == 50;
    }
    f->info.tickRate = hz;
    f->info.timer = hz == 50 ? 'V' : 'C';
    auto t = std::make_shared<plugin::YmTune>(tune);
    t->sndh = std::move(f);
    return t;
}

}  // namespace

void MainWindow::loadRegisterBytes(std::string_view bytes, const std::string& fileName, int subsong, bool known) {
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    plugin::YmTuneLoad l = plugin::loadYmTune(data, fileName);
    if (!l.tune) {
        registerRefusal(desk_, ymio::looksLikeSc68(data) ? 'C' : ymio::looksLikeSndh(data) ? 'S' : 'Y', fileName,
                        l.error);
        return;
    }
    // An SC68 played at another rate than 50 Hz: that rate, or 50 Hz (Indus, 13/11/2026 22:35, Quadralien's
    // SC68 says 60 Hz, its SNDH 50 Hz).
    const std::shared_ptr<const plugin::YmTune> tune = l.tune;
    const int declared = tune->sndh && tune->sndh->format == ymio::SndhFile::Format::Sc68
                             ? tune->frameRate(tune->defaultSubsong())
                             : 50;
    if (declared == 50) {
        askSubsong(tune, std::string(bytes), fileName, subsong, known);
        return;
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"SC68 replay rate"},
                  {fileName},
                  {"The file plays its tune " + std::to_string(declared) + " times a second."},
                  {"Pick 50 Hz if it plays too fast.", 12}};
    spec.choices = {{"Replay rate", {std::to_string(declared) + " Hz (file)", "50 Hz"}, 0}};
    spec.buttons = {"Cancel", "OK"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    gemui::Alert::open(desk_, std::move(spec),
                       [this, tune, data = std::string(bytes), fileName, subsong, known](int button,
                                                                                  const std::vector<int>& picks) {
                           if (button != 1) return;
                           const bool fifty = !picks.empty() && picks[0] == 1;
                           askSubsong(fifty ? withReplayRate(*tune, 50) : tune, data, fileName, subsong, known);
                       });
}

// The subsong to import (value: the slider's, 0 for the file's default); the Several... box comes back here on Cancel
// (Indus, 13/11/2026 21:41).
void MainWindow::askSubsong(std::shared_ptr<const plugin::YmTune> tune, const std::string& bytes,
                            const std::string& fileName, int value, bool known) {
    const int subsongs = tune->subsongs();
    // An SNDH saved by maxYMiser: the song of the subsong, read from the file rather than heard.
    std::vector<ymio::MaxYmSong> found;
    if (tune->sndh) found = ymio::maxYmSongsIn(tune->sndh->image);
    if (found.size() != size_t(std::max(subsongs, 1))) found.clear();
    auto songs = std::make_shared<const std::vector<ymio::MaxYmSong>>(std::move(found));
    auto read = [this, tune, songs, bytes](int subsong) {
        // A Quartet song converted to an SNDH: its score and samples read from the file, as a module, rather
        // than its samples refused by the register import.
        const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
        if (songs->empty() && tune->sndh && plugin::hasQuartet(data, subsong)) {
            loadXmBytes(bytes, tune->fileName, plugin::ModuleFormat::Quartet, subsong);
            return;
        }
        if (songs->empty()) {
            readRegisterTune(tune, subsong);
            return;
        }
        auto song = std::make_shared<const ymio::MaxYmSong>((*songs)[size_t(subsong - 1)]);
        convertMaxYm(song, tune->fileName, [this, tune, subsong] { readRegisterTune(tune, subsong); });
    };
    if (subsongs <= 1) {
        read(1);
        return;
    }
    if (known) {  // To Studio: the subsong played
        read(std::clamp(value, 1, subsongs));
        return;
    }
    // Several subsongs: which one, on a slider (the file's default first); Listen plays it in the YM Player while the
    // box stays open, and follows the slider (Indus, 04/11/2026 02:39 and 02:42). Closing the box stops it and
    // forgets the tune (it took the place of the YM Player's).
    constexpr int kListen = 0, kSeveral = 2, kOk = 3;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Subsong to import"}};
    // Several...: a box that picks some of them, or all, each imported as a Song of its own.
    spec.buttons = {"Listen", "Cancel", "Several...", "OK"};
    spec.defaultButton = kOk;
    spec.escapeButton = 1;
    spec.markDefault = true;
    spec.sliderLabel = "Subsong";
    spec.sliderMin = 1;
    spec.sliderMax = subsongs;
    spec.sliderValue = std::clamp(value > 0 ? value : tune->defaultSubsong(), 1, subsongs);
    spec.sliderText = [subsongs](int k) { return std::to_string(k) + "/" + std::to_string(subsongs); };
    auto heard = std::make_shared<bool>(false);  // the tune loaded in the YM Player by Listen
    auto play = [this, heard, data = bytes, fileName](int k) {
        if (!*heard || !host_.ymPlayer().loaded) {
            if (!host_.loadYm(data, fileName).empty()) return false;
            *heard = true;
            host_.session().listening = true;
            host_.ymApart(true);
        }
        host_.ymSubsong(k);
        host_.ymPlay(true);
        return true;
    };
    spec.actionButton = kListen;
    spec.action = [this, heard, play](const std::string& text) {
        if (*heard && host_.ymPlayer().playing) {
            host_.ymPlay(false);
            return false;
        }
        return play(std::atoi(text.c_str()));
    };
    spec.onSlide = [this, heard, play](int k) {
        if (*heard && host_.ymPlayer().playing) play(k);
    };
    // The tune heard to its end: Listen goes up again (Indus, 27/11/2026 04:05).
    spec.actionLit = [this, heard] { return *heard && host_.ymPlayer().playing; };
    gemui::Alert::open(desk_, std::move(spec), [this, read, subsongs, heard, tune, bytes, fileName](int button,
                                                                                                const std::string& text) {
        if (*heard) {
            if (host_.ymPlayer().loaded) host_.ymClose();
            host_.session().listening = false;
            host_.ymApart(false);
        }
        if (button == kOk) read(std::clamp(std::atoi(text.c_str()), 1, subsongs));
        if (button == kSeveral) {
            const int at = std::clamp(std::atoi(text.c_str()), 1, subsongs);
            chooseSubsongs(tune, [this, tune, bytes, fileName, at] { askSubsong(tune, bytes, fileName, at); });
        }
    });
}

namespace {

// "1-3, 5": the subsongs named, 1 to n, in order and once each.
std::vector<int> parseSubsongs(const std::string& text, int n) {
    std::vector<bool> on(size_t(n) + 1, false);
    size_t i = 0;
    auto number = [&](int& v) {
        while (i < text.size() && text[i] == ' ') ++i;
        if (i >= text.size() || !std::isdigit(static_cast<unsigned char>(text[i]))) return false;
        v = 0;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) v = std::min(v * 10 + (text[i++] - '0'), 100000);
        while (i < text.size() && text[i] == ' ') ++i;
        return true;
    };
    while (i < text.size()) {
        int a = 0, b = 0;
        if (!number(a)) {
            ++i;
            continue;
        }
        b = a;
        if (i < text.size() && text[i] == '-') {
            ++i;
            if (!number(b)) b = n;
        }
        if (a > b) std::swap(a, b);
        for (int k = std::max(a, 1); k <= std::min(b, n); ++k) on[size_t(k)] = true;
        if (i < text.size() && (text[i] == ',' || text[i] == ';')) ++i;
    }
    std::vector<int> out;
    for (int k = 1; k <= n; ++k)
        if (on[size_t(k)]) out.push_back(k);
    return out;
}

// The subsongs as ranges: {1, 2, 3, 5} gives "1-3, 5".
std::string subsongRanges(const std::vector<int>& on) {
    std::string out;
    for (size_t i = 0; i < on.size();) {
        size_t j = i;
        while (j + 1 < on.size() && on[j + 1] == on[j] + 1) ++j;
        if (!out.empty()) out += ", ";
        out += std::to_string(on[i]);
        if (j > i) out += "-" + std::to_string(on[j]);
        i = j + 1;
    }
    return out;
}

}  // namespace

// Several subsongs (Indus, 13/11/2026 10:14): up to 16 a check row each, and under them a field of the subsongs
// ("1-3, 5"), all of them at first, the two kept in step (Indus, 11:38: « un mix des deux »): a box checked rewrites
// the field, a field typed checks the boxes; beyond 16, the field alone. Each one picked becomes a Song of its own
// (the Song window shows them), their patterns one after the other.
void MainWindow::chooseSubsongs(std::shared_ptr<const plugin::YmTune> tune, std::function<void()> back) {
    const int n = tune->subsongs();
    constexpr int kChecks = 16;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Subsongs to import"}, {"Each one becomes a Song of its own.", 12}, {"For example: 1-3, 5", 12}};
    if (n <= kChecks)
        for (int k = 1; k <= n; ++k) spec.checks.push_back({"Subsong " + std::to_string(k), true, true});
    spec.fields.push_back({"Subsongs", "1-" + std::to_string(n), 20, 200});
    spec.buttons = {"Cancel", "Import"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    auto box = std::make_shared<gemui::Alert*>(nullptr);
    spec.onCheck = [box, n](size_t, bool) {
        gemui::Alert* a = *box;
        if (!a || !a->field(0)) return;
        std::vector<int> on;
        for (int k = 1; k <= n; ++k)
            if (a->checked(size_t(k - 1))) on.push_back(k);
        a->field(0)->setText(subsongRanges(on));
    };
    gemui::Alert& a = gemui::Alert::open(desk_, std::move(spec), [this, tune, n, back](const gemui::Alert::Result& r) {
        if (r.button != 1) {  // Cancel: back to the Subsong to import box
            if (back) back();
            return;
        }
        if (r.fields.empty()) return;
        std::vector<int> subs = parseSubsongs(r.fields[0], n);
        if (subs.empty()) return;
        readRegisterTunes(tune, std::move(subs));
    });
    *box = &a;
    if (gemui::TextField* f = a.field(0); f && n <= kChecks)
        f->onChange = [box, n] {
            gemui::Alert* al = *box;
            if (!al || !al->field(0)) return;
            const std::vector<int> on = parseSubsongs(al->field(0)->text(), n);
            for (int k = 1; k <= n; ++k)
                al->setCheck(size_t(k - 1), std::find(on.begin(), on.end(), k) != on.end(), true);
        };
}

void MainWindow::readRegisterTune(std::shared_ptr<const plugin::YmTune> tune, int subsong) {
    readRegisterTunes(std::move(tune), {subsong});
}

void MainWindow::readRegisterTunes(std::shared_ptr<const plugin::YmTune> tune, std::vector<int> subsongs) {
    struct Read {
        std::vector<std::shared_ptr<const plugin::RegisterTune>> frames;
        std::vector<int> subsongs;  // those read, when several
        std::vector<int> dropped;   // those that could not be read, when several (review of 13/11/2026)
        std::vector<std::string> droppedWhy;  // and why
        std::vector<plugin::RegisterGrid> grids;  // the grid guessed for each
        // Frames played: each one whose routine plays only n of m VBL frames, read at its ticks (null: it
        // plays every frame), and the grid guessed on them.
        std::vector<std::shared_ptr<const plugin::RegisterTune>> ticks;
        std::vector<plugin::RegisterGrid> tickGrids;
        std::string error;
    };
    auto out = std::make_shared<Read>();
    const char kind = tuneKind(*tune);
    const bool several = subsongs.size() > 1;
    startJob(
        [tune, subsongs, several, out](const std::atomic<bool>& cancel) {
            // Each subsong played and its grid guessed on a thread of its own, several at once (Indus, 25/11/2026
            // 22:15); gathered in their order, the first reason in that order kept.
            struct One {
                std::optional<plugin::RegisterTune> t, ticks;
                plugin::RegisterGrid g, tickGrid;
                std::string error;
            };
            std::vector<One> each(subsongs.size());
            plugin::parallelFor(subsongs.size(), plugin::parallelWorkers(subsongs.size()), [&](size_t k) {
                if (cancel) return;
                const int subsong = subsongs[k];
                One& o = each[k];
                std::optional<plugin::RegisterTune>& t = o.t;
                if (tune->ym) {
                    t = plugin::registerTune(*tune->ym);
                } else {
                    t = plugin::registerTune(*tune->sndh, subsong, plugin::sndhImportFrames(*tune->sndh, subsong),
                                             &cancel);
                    if (!t) {
                        o.error = "The replay routine stopped before its first frame.";
                        return;
                    }
                }
                // The grid of a tune: the guess of its notes, then the tempo guess on the first seconds
                // played: the beat cut into steps, the resolution and the time signature, where it is sure enough;
                // otherwise the grid of the notes.
                std::optional<plugin::TempoAudio> audio;
                const auto gridOf = [&](const plugin::RegisterTune& x) {
                    plugin::RegisterGrid g = plugin::guessRegisterGrid(x);
                    if (g.notes > 0 && !cancel) {
                        if (!audio)
                            audio = plugin::renderTempoAudio(tune, tune->ym ? 1 : subsong, plugin::kTempoAudioSeconds);
                        const plugin::TempoGuess tg = plugin::guessTempo(x, g, audio->samples.empty() ? nullptr : &*audio);
                        g = tg.use() ? tg.grid : [&] {
                            plugin::RegisterGrid kept = g;
                            kept.tempoConfidence = tg.confidence;
                            kept.tempoBpm = tg.best.bpm;
                            return kept;
                        }();
                    }
                    return g;
                };
                plugin::RegisterGrid g = gridOf(*t);
                if (g.notes == 0) {
                    // The reason, as the conversion gives it (on a state of its own: nothing is kept).
                    const auto scratch = std::make_unique<plugin::NonParamState>();
                    o.error = plugin::importRegisters(*t, g, *scratch).error;
                    t.reset();
                    return;
                }
                o.g = g;
                // Frames played: a routine that plays only n of every m VBL frames, read at its ticks.
                if (const plugin::RegisterCadence c = plugin::registerCadence(*t); c.on() && !cancel) {
                    o.ticks = plugin::registerTicks(*t, c);
                    o.tickGrid = gridOf(*o.ticks);
                    if (o.tickGrid.notes == 0) o.ticks.reset();
                }
            });
            if (cancel) return;
            for (size_t k = 0; k < subsongs.size(); ++k) {
                One& o = each[k];
                if (!o.t) {
                    if (out->error.empty()) out->error = o.error;
                    if (several) {
                        out->dropped.push_back(subsongs[k]);
                        out->droppedWhy.push_back(o.error);
                    }
                    continue;
                }
                out->grids.push_back(o.g);
                out->frames.push_back(std::make_shared<const plugin::RegisterTune>(std::move(*o.t)));
                out->tickGrids.push_back(o.tickGrid);
                out->ticks.push_back(o.ticks ? std::make_shared<const plugin::RegisterTune>(std::move(*o.ticks)) : nullptr);
                if (several) out->subsongs.push_back(subsongs[k]);
            }
        },
        [this, out, tune, kind] {
            if (out->frames.empty()) {
                if (!out->error.empty()) registerRefusal(desk_, kind, tune->fileName, out->error);
                return;
            }
            registerGridDialog(out->frames, out->subsongs, out->grids, tune->fileName, kind, out->dropped, out->ticks,
                               out->tickGrids, out->droppedWhy);
        });
}

// Grid dialogue: the guess picked, the user may choose another step or pattern length; the conversion runs on the
// worker thread on a copy of the project.
void MainWindow::registerGridDialog(std::vector<std::shared_ptr<const plugin::RegisterTune>> tunes,
                                    std::vector<int> subsongs, std::vector<plugin::RegisterGrid> allGuesses,
                                    const std::string& fileName, char kind, std::vector<int> dropped,
                                    std::vector<std::shared_ptr<const plugin::RegisterTune>> ticks,
                                    std::vector<plugin::RegisterGrid> tickGuesses,
                                    std::vector<std::string> droppedWhy) {
    const std::shared_ptr<const plugin::RegisterTune> tune = tunes.front();
    const bool several = tunes.size() > 1;
    allGuesses.resize(tunes.size(), allGuesses.empty() ? plugin::RegisterGrid{} : allGuesses.front());
    // Frames played: the subsongs whose routine plays only n of m VBL frames are shown at their ticks, on
    // the grid guessed on them; the cadences found, after All frames, in a choice row of their own.
    ticks.resize(tunes.size());
    tickGuesses.resize(tunes.size());
    const auto cadenceOf = [](const plugin::RegisterTune& x) {
        return plugin::RegisterCadence{x.framesPlayed, x.framesOf, x.framesStart};
    };
    std::vector<plugin::RegisterCadence> cadences;
    std::vector<int> cadencePick(tunes.size(), 0);  // of each subsong: 0 All frames, k: cadences[k - 1]
    std::vector<plugin::RegisterGrid> guesses = allGuesses;
    for (size_t k = 0; k < tunes.size(); ++k) {
        if (!ticks[k]) continue;
        const plugin::RegisterCadence c = cadenceOf(*ticks[k]);
        const auto at = std::find_if(cadences.begin(), cadences.end(), [&](const plugin::RegisterCadence& x) {
            return x.played == c.played && x.of == c.of;
        });
        cadencePick[k] = int(at - cadences.begin()) + 1;
        if (at == cadences.end()) cadences.push_back(c);
        guesses[k] = tickGuesses[k];
    }
    const bool cadenced = !cadences.empty();
    const size_t rows = cadenced ? 4 : 3;  // the choice rows
    const plugin::RegisterGrid& guess = guesses.front();
    // The usual values and the guess of each subsong.
    // A fractional step as 1000 n + F: F frames for n steps, shown "F/n".
    auto key = [](const plugin::RegisterGrid& g) {
        return g.fractional() ? 1000 * g.grooveSteps + g.grooveFrames : g.framesPerStep;
    };
    std::vector<int> frames{2, 3, 4, 6, 8, 12, 16, 24}, steps{16, 32, 48, 64, 96, 128, 192, 256};
    for (const std::vector<plugin::RegisterGrid>* list : {&guesses, &allGuesses})
        for (const plugin::RegisterGrid& g : *list) {
            frames = withGuess(std::move(frames), key(g));
            steps = withGuess(std::move(steps), g.stepsPerPattern);
        }
    auto names = [](const std::vector<int>& v) {
        std::vector<std::string> out;
        for (int x : v) out.push_back(x >= 1000 ? std::to_string(x % 1000) + "/" + std::to_string(x / 1000) : std::to_string(x));
        return out;
    };
    auto index = [](const std::vector<int>& v, int x) {
        return int(std::find(v.begin(), v.end(), x) - v.begin());
    };
    auto guessed = [](const plugin::RegisterGrid& g) {
        return "Grid guessed from " + std::to_string(g.notes) + " notes: " + std::to_string(g.aligned) +
               " % of them start on a step.";
    };
    // The tempo guess: what it found and how sure it is, or that the grid of the notes is kept.
    auto tempoLine = [](const plugin::RegisterGrid& g) -> std::string {
        if (g.tempoConfidence < 0) return {};
        const std::string sure = std::to_string(g.tempoConfidence);
        if (g.resolution < 0 || g.sigNum <= 0)
            return "Tempo uncertain (" + sure + " % sure): the grid of the notes is kept.";
        char bpm[16];
        std::snprintf(bpm, sizeof bpm, "%.0f", g.tempoBpm);
        const std::string reso(ymseq::kResolutions[size_t(std::clamp(g.resolution, 0, ymseq::kResolutionCount - 1))].label);
        return "Tempo: " + std::string(bpm) + " BPM in " + std::to_string(g.sigNum) + "/" + std::to_string(g.sigDen) +
               ", steps of " + reso + " (" + sure + " % sure).";
    };
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{kind == 'C'   ? "Import the SC68 file as patterns"
                   : kind == 'S' ? "Import the SNDH file as patterns"
                                 : "Import the YM file as patterns"},
                  {fileName}};
    if (!several) {
        spec.lines.push_back({guessed(guess)});
        if (const std::string l = tempoLine(guess); !l.empty()) spec.lines.push_back({l});
    }
    spec.lines.push_back({"A frame is a replay tick of the tune (" + std::to_string(tune->rate) + " Hz).", 12});
    if (cadenced)
        spec.lines.push_back({"Frames played: the tune's replay routine waits during the other VBL frames; the steps "
                              "count the frames played.", 12});
    if (several) {
        // A Song each, each subsong on its own grid, in its own tab (Indus, 13/11/2026).
        spec.lines.push_back({std::to_string(tunes.size()) + " subsongs: a Song each, on the grid of its tab.", 12});
        for (size_t k = 0; k < tunes.size(); ++k) {
            gemui::Alert::Spec::Tab t;
            t.label = std::to_string(subsongs[k]);
            t.lines = {{"Subsong " + std::to_string(subsongs[k])}, {guessed(guesses[k])}};
            if (const std::string l = tempoLine(guesses[k]); !l.empty()) t.lines.push_back({l});
            t.picks = {index(frames, key(guesses[k])), index(steps, guesses[k].stepsPerPattern), 0};
            if (cadenced) t.picks.push_back(cadencePick[k]);
            spec.tabs.push_back(std::move(t));
        }
    }
    // Most instruments for the notes (Indus, 15/11/2026): All keeps the tune exact; fewer merge the least
    // played sounds into the closest (on the sample of the SNDH corpus, 64: 60 % fewer instruments, 92.5 % of the
    // frames exact against 97.3 %; 32: 76 % fewer, 87.2 %).
    static const std::vector<int> kMaxInstruments{0, 128, 64, 32};
    spec.choices = {{"Frames per step", names(frames), index(frames, key(guess))},
                    {"Steps per pattern", names(steps), index(steps, guess.stepsPerPattern)},
                    {"Instruments", {"All", "128", "64", "32"}, 0}};
    if (cadenced) {
        std::vector<std::string> list{"All frames"};
        for (const plugin::RegisterCadence& c : cadences)
            list.push_back(std::to_string(c.played) + " of " + std::to_string(c.of) + " frames");
        spec.choices.push_back({"Frames played", std::move(list), cadencePick.front()});
    }
    // Pop-up buttons rather than rows of buttons, a lighter box (Indus, 06/12/2026 04:52).
    for (gemui::Alert::Choice& c : spec.choices) c.popup = true;
    spec.buttons = {"Cancel", "Import"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    spec.enterOnFocus = true;
    spec.maxWidth = 640;
    gemui::Alert::open(
        desk_, std::move(spec),
        [this, tunes, subsongs, frames, steps, fileName, kind, dropped, droppedWhy, guesses, allGuesses, key, ticks, cadences,
         cadencePick, rows, index](const gemui::Alert::Result& res) {
            if (res.button != 1 || res.picks.size() != rows) return;
            // The grid of each subsong and its most instruments: those of its tab, or those picked for all.
            std::vector<std::pair<int, int>> grids;
            std::vector<int> caps;
            // Frames played: the tune of each subsong as its choice reads it (every frame, its ticks as
            // found, or the ticks of another cadence of the list, read in the job), and the guess that goes with it:
            // taken whole while Frames per step is left as shown.
            std::vector<int> cadence(tunes.size(), 0);
            std::vector<bool> stepLeft(tunes.size(), false), lengthLeft(tunes.size(), false);
            for (size_t k = 0; k < tunes.size(); ++k) {
                const std::vector<int>& p = k < res.tabPicks.size() && res.tabPicks[k].size() == rows ? res.tabPicks[k]
                                                                                                       : res.picks;
                grids.push_back({frames[size_t(std::clamp(p[0], 0, int(frames.size()) - 1))],
                                 steps[size_t(std::clamp(p[1], 0, int(steps.size()) - 1))]});
                caps.push_back(kMaxInstruments[size_t(std::clamp(p[2], 0, int(kMaxInstruments.size()) - 1))]);
                if (rows > 3) cadence[k] = std::clamp(p[3], 0, int(cadences.size()));
                stepLeft[k] = p[0] == index(frames, key(guesses[k]));
                lengthLeft[k] = p[1] == index(steps, guesses[k].stepsPerPattern);
            }
            if (exporting()) {
                showMessage("An export is already running.");
                return;
            }
            auto x = std::make_shared<plugin::NonParamState>(host_.extras());
            auto out = std::make_shared<plugin::RegisterImportResult>();
            auto left = std::make_shared<std::vector<int>>(dropped);  // subsongs not imported
            // What each subsong imported gave, a tab each in the closing box.
            auto pages = std::make_shared<std::vector<std::pair<int, std::vector<std::string>>>>();
            // Why each subsong left out was (Indus, 06/12/2026 04:02): a tab of its own in the closing box.
            auto why = std::make_shared<std::vector<std::pair<int, std::string>>>();
            for (size_t k = 0; k < dropped.size(); ++k)
                why->emplace_back(dropped[k], k < droppedWhy.size() ? droppedWhy[k] : std::string());
            startJob(
                [all = tunes, subsongs, grids, caps, guesses, allGuesses, key, x, out, left, pages, why, fileName, kind, ticks,
                 cadences, cadencePick, cadence, stepLeft, lengthLeft](const std::atomic<bool>& cancel) {
                    // Frames played: each subsong as its choice reads it, and the guess made on that
                    // reading (none for the ticks of a cadence that was not found in it).
                    std::vector<std::shared_ptr<const plugin::RegisterTune>> read = all;
                    std::vector<std::optional<plugin::RegisterGrid>> made(all.size());
                    for (size_t k = 0; k < all.size(); ++k) {
                        if (cadence[k] == 0) {
                            made[k] = allGuesses[k];
                        } else if (ticks[k] && cadence[k] == cadencePick[k]) {
                            read[k] = ticks[k];
                            made[k] = guesses[k];
                        } else {
                            read[k] = std::make_shared<const plugin::RegisterTune>(
                                plugin::registerTicks(*all[k], cadences[size_t(cadence[k] - 1)]));
                        }
                    }
                    auto grid = [&](size_t k) {
                        const int f = grids[k].first;
                        plugin::RegisterGrid g;
                        if (made[k] && (stepLeft[k] || key(*made[k]) == f)) {
                            g = *made[k];  // the guess, a fractional step included
                        } else if (stepLeft[k]) {
                            g = plugin::guessRegisterGrid(*read[k]);
                        } else if (f >= 1000) {
                            g.grooveSteps = f / 1000;
                            g.grooveFrames = f % 1000;
                            g.framesPerStep = g.grooveFrames / g.grooveSteps;
                        } else {
                            g = plugin::guessRegisterGrid(*read[k], f);
                        }
                        // (the pattern length of the guess too, while it is left as shown with the step)
                        if (!(stepLeft[k] && lengthLeft[k])) g.stepsPerPattern = grids[k].second;
                        g.maxInstruments = caps[k];
                        return g;
                    };
                    if (subsongs.empty()) {
                        // One tune: the project's Songs replaced by the current one, which the import fills (Indus,
                        // 07/12/2026 03:19, the Song 2 of an earlier import of two subsongs was left behind).
                        x->seq.setSongs({x->seq.song}, 0);
                        *out = plugin::importRegisters(*read.front(), grid(0), *x);
                        return;
                    }
                    // Several subsongs: the project's Songs replaced by one Song per subsong, each imported
                    // on the project as it was, then appended.
                    x->seq.setSongs({ymseq::Song{}}, 0);
                    const auto baseHeap = std::make_unique<const plugin::NonParamState>(*x);  // on the heap: about 251 KB each (review 22/11/2026, R17)
                    const plugin::NonParamState& base = *baseHeap;
                    auto name = [&](size_t k) { return "Subsong " + std::to_string(subsongs[k]); };
                    // Each subsong imported on its own copy of the project as it was, several at once (Indus,
                    // 25/11/2026 22:15), then put together in their order: the first one imported becomes
                    // the project, the others are appended to it, as when they were imported one after the other.
                    // As many at once as there are workers, put together before the next ones: one copy of the
                    // project per worker in memory, not one per subsong (B-5 of the review of 25/11/2026).
                    std::optional<plugin::RegisterGrid> firstGrid;  // the grid of the first subsong imported
                    int firstSub = 0;
                    const int workers = plugin::parallelWorkers(read.size());
                    const size_t chunk = size_t(workers);
                    std::vector<std::unique_ptr<plugin::NonParamState>> parts(chunk);
                    std::vector<plugin::RegisterImportResult> results(chunk);
                    for (size_t from = 0; from < read.size(); from += chunk) {
                        const size_t count = std::min(chunk, read.size() - from);
                        plugin::parallelFor(count, workers, [&](size_t i) {
                            if (cancel) return;
                            parts[i] = std::make_unique<plugin::NonParamState>(base);
                            results[i] = plugin::importRegisters(*read[from + i], grid(from + i), *parts[i]);
                        });
                        if (cancel) return;
                        for (size_t i = 0; i < count; ++i) {
                            const size_t k = from + i;
                            plugin::RegisterImportResult r = std::move(results[i]);
                            const std::unique_ptr<plugin::NonParamState> part = std::move(parts[i]);
                            if (!out->import) {
                                if (!r.import) {
                                    if (out->error.empty()) out->error = r.error;
                                    left->push_back(subsongs[k]);
                                    why->emplace_back(subsongs[k], r.error);
                                    continue;
                                }
                                *x = std::move(*part);
                                x->seq.song.name = name(k);
                                firstGrid = grid(k);
                                firstSub = subsongs[k];
                                pages->push_back({subsongs[k], plugin::registerImportMessage(*r.import, fileName,
                                                                                              kind != 'Y')});
                                *out = std::move(r);
                                continue;
                            }
                            bool regrid = false;
                            std::string refused = r.import ? std::string() : r.error;
                            bool added = r.import && plugin::appendRegisterImport(*x, *out->import, *part, *r.import,
                                                                                  name(k), base, &refused);
                            // Another grid than the first subsong's (Indus, 02/12/2026 03:29, Xenon's
                            // subsongs 2 and 3, another groove and speed 5): the project has one speed and one groove
                            // for all its Songs, so the subsong is imported again on the first one's grid.
                            if (!added && r.import && firstGrid) {
                                plugin::NonParamState again = base;
                                plugin::RegisterGrid g = *firstGrid;
                                g.stepsPerPattern = grids[k].second;
                                g.maxInstruments = caps[k];
                                plugin::RegisterImportResult r2 = plugin::importRegisters(*read[k], g, again);
                                if (r2.import && plugin::appendRegisterImport(*x, *out->import, again, *r2.import,
                                                                              name(k), base, &refused)) {
                                    added = regrid = true;
                                    r = std::move(r2);
                                }
                            }
                            if (!added) {
                                left->push_back(subsongs[k]);
                                why->emplace_back(subsongs[k], refused);
                            } else {
                                std::vector<std::string> lines =
                                    plugin::registerImportMessage(*r.import, fileName, kind != 'Y');
                                if (regrid)
                                    lines.push_back("On the grid of subsong " + std::to_string(firstSub) +
                                                    ": one speed for all the Songs of a project.");
                                pages->push_back({subsongs[k], std::move(lines)});
                            }
                        }
                    }
                },
                [this, x, out, fileName, kind, left, pages, why, several = !subsongs.empty()] {
                    if (!out->import) {
                        registerRefusal(desk_, kind, fileName, out->error);
                        return;
                    }
                    std::vector<std::string> message =
                        plugin::registerImportMessage(*out->import, fileName, kind != 'Y');
                    if (kind == 'C' && !message.empty()) message[0] = "SC68 imported";
                    // Several picked: the Songs made and every subsong left out, read or converted (review of
                    // 13/11/2026), even when a single one is left.
                    if (several && !message.empty()) {
                        size_t at = 1;
                        if (out->import->songs > 1)
                            message.insert(message.begin() + at++,
                                           std::to_string(out->import->songs) + " subsongs: a Song each.");
                        if (!left->empty()) {
                            std::sort(left->begin(), left->end());
                            std::string l = "Not imported:";  // "Not imported: {1}"
                            for (const int k : *left) l += " " + std::to_string(k);
                            message.insert(message.begin() + at, l);
                        }
                    }
                    // A tab per subsong imported (Indus, 13/11/2026 22:00): its own tracks, patterns, ticks and
                    // remarks; the lines above the tabs keep the file, the Songs made and those left out.
                    std::vector<gemui::Alert::Spec::Tab> tabs;
                    if (several && pages->size() + why->size() > 1) {
                        // The first lines of the message: up to the file's tracks line, the rest goes to the tabs.
                        const size_t head = std::min(message.size(), size_t(3) + (left->empty() ? 1 : 2));
                        message.resize(head);
                        for (const auto& [sub, lines] : *pages) {
                            gemui::Alert::Spec::Tab t;
                            t.label = std::to_string(sub);
                            t.lines.push_back({"Subsong " + std::to_string(sub)});
                            for (size_t i = 3; i < lines.size(); ++i) t.lines.push_back({lines[i]});
                            tabs.push_back(std::move(t));
                        }
                        // Those left out too, with their reason, in the order of the subsongs.
                        for (const auto& [sub, text] : *why) {
                            gemui::Alert::Spec::Tab t;
                            t.label = std::to_string(sub);
                            t.lines.push_back({"Subsong " + std::to_string(sub)});
                            t.lines.push_back({text.empty() ? std::string("Not imported.")
                                                            : "Not imported: " + appendRefusal(text)});
                            tabs.push_back(std::move(t));
                        }
                        std::stable_sort(tabs.begin(), tabs.end(), [](const auto& a, const auto& b) {
                            return std::stoi(a.label) < std::stoi(b.label);
                        });
                    }
                    applyRegisterImport(*x, *out->import, message, std::move(tabs));
                });
        });
}

std::vector<int> MainWindow::registerImportParams() {
    std::vector<int> v = {plugin::paramIndex(plugin::Global::VoiceMode), plugin::paramIndex(plugin::Global::Mpe),
                          plugin::paramIndex(plugin::Global::VblRate), plugin::paramIndex(plugin::Global::A4Hz),
                          plugin::paramIndex(plugin::Global::VblHz)};
    for (int t = 0; t < plugin::kTracks; ++t) v.push_back(plugin::paramIndex(t, Track::Level));
    // The STE machine of an SNDH's DMA sound.
    v.push_back(plugin::paramIndex(plugin::Global::Computer));
    v.push_back(plugin::paramIndex(plugin::Global::ChipClock));  // its clock, the machine's
    v.push_back(plugin::paramIndex(plugin::Global::GateAll));  // the gates of a Replay BIN
    for (int t = 0; t < plugin::kTracks; ++t) v.push_back(plugin::paramIndex(t, Track::Gate));
    // Each PSG a machine of its own.
    for (int g = int(plugin::Global::MachineFirst); g <= int(plugin::Global::MachineLast); ++g)
        v.push_back(plugin::paramIndex(plugin::Global(g)));
    return v;
}

void MainWindow::applyRegisterImport(const plugin::NonParamState& x, const plugin::RegisterImport& m,
                                     std::vector<std::string> message, std::vector<gemui::Alert::Spec::Tab> tabs) {
    // The digidrums of the song, in Authentic 3ch, may go past the memory of the Atari: asked first.
    plugin::ParamValues after{};
    for (int i = 0; i < plugin::kParamCount; ++i) after[size_t(i)] = host_.param(i);
    plugin::registerImportValues(m, after);
    // On the heap: over 250 KB (review 22/11/2026, R17).
    const auto heap = std::make_unique<plugin::NonParamState>(extras_);
    plugin::NonParamState& next = *heap;
    if (m.digidrums) next.digidrums = x.digidrums;
    if (m.dmaSlots) {  // the DMA samples of an SNDH
        next.dma = x.dma;
        for (int k = 0; k < m.dmaSlots; ++k) next.dmaSamples[size_t(k)] = x.dmaSamples[size_t(k)];
    }
    unloadOtherSamples(next, m.digidrums, m.dmaSlots);
    confirmMemory(next, plugin::voiceMode(after), plugin::steMachine(after),
                  [this, xp = std::make_shared<const plugin::NonParamState>(x),
                   mp = std::make_shared<const plugin::RegisterImport>(m), message = std::move(message),
                   tabs = std::move(tabs)] {
                      commitRegisterImport(*xp, *mp, message, tabs);
                  });
}

void MainWindow::commitRegisterImport(const plugin::NonParamState& x, const plugin::RegisterImport& m,
                                      std::vector<std::string> message, std::vector<gemui::Alert::Spec::Tab> tabs) {
    UndoEntry e;
    e.kind = UndoEntry::Kind::Import;
    e.index = m.patterns;
    e.registers = true;
    e.slots = std::max(m.instruments, usedInstruments(extras_));  // those of the former import emptied too
    // Every sample slot kept for the undo: those the tune does not give are unloaded.
    e.digis = true;
    e.dmaSlots = ymengine::kDmaSlotsMax;
    host_.session().undo.push(undoEntryLike(e));
    auto gesture = [this](int idx, float v) {
        if (host_.param(idx) == v) return;
        host_.beginGesture(idx);
        host_.setParam(idx, v);
        host_.endGesture(idx);
        values_[size_t(idx)] = host_.param(idx);
    };
    // Voice mode, tracks, VBL rate, Tuning A4 and tempo of the tune (registerImportValues; the digidrums of a
    // maxYMiser or YM-Tracker song on track 4, on several tracks in 2x3ch or 16 ch); MPE Off and
    // every note cut first when the voice mode changes, as the Voices menu does.
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
    plugin::registerImportValues(m, v);
    if (iv(plugin::Global::VoiceMode) != int(m.mode)) {
        for (plugin::Global g : {plugin::Global::VoiceMode, plugin::Global::Mpe})
            gesture(plugin::paramIndex(g), v[size_t(plugin::paramIndex(g))]);
        panic();
    }
    for (int i = 0; i < plugin::kParamCount; ++i) gesture(i, v[size_t(i)]);
    // Patterns, Song, instruments, timing and the tracks' own lengths; the first pattern becomes current (while
    // playing, at the end of the loop, like a pattern choice).
    const bool play = seq_.playing();
    bool changed = false;
    host_.editExtras([&](plugin::NonParamState& s) {
        for (int k = 0; k < m.patterns; ++k) s.seq.patterns[size_t(k)] = x.seq.patterns[size_t(k)];
        s.seq.used |= x.seq.used;
        if (m.songs > 1) s.seq.setSongs(x.seq.allSongs(), x.seq.songIndex);  // a Song per subsong
        else s.seq.song = x.seq.song;
        importTrackColors(s.trackColors, x.seq.patterns, 0, m.patterns, m.title, true);
        // The instruments replaced, not added to those of the import before (Indus, 06/12/2026 03:32): those
        // past the tune's emptied.
        for (int k = 0, n = std::max(m.instruments, usedInstruments(s)); k < n; ++k)
            s.instruments[size_t(k)] = k < m.instruments ? x.instruments[size_t(k)] : plugin::Instrument{};
        for (const int t : plugin::registerImportVoiceTracks(m)) s.seq.tracks[size_t(t)].length = x.seq.tracks[size_t(t)].length;
        s.global.timing = x.global.timing;
        s.global.speed = x.global.speed;
        // The frames the tune's routine plays, n of m, and its table of notes: those of the tune,
        // or none.
        s.global.framesPlayed = x.global.framesPlayed;
        s.global.volSubtract = x.global.volSubtract;
        s.global.digiNoteFirst = x.global.digiNoteFirst;  // the import's: Digidrum
        for (int t = 0; t < ymseq::kTracks; ++t) {  // the import's: the project's step volume
            s.seq.tracks[size_t(t)].stepVol = x.seq.tracks[size_t(t)].stepVol;
            s.tracks[size_t(t)].seq.stepVol = x.tracks[size_t(t)].seq.stepVol;
        }
        s.global.framesOf = x.global.framesOf;
        s.global.framesPhase = x.global.framesPhase;
        s.global.noteTable = x.global.noteTable;
        s.seq.pitchBank = x.seq.pitchBank;  // the bank of pitch tables: the tune's, or none
        s.global.grooveLength = x.global.grooveLength;
        s.global.groove = x.global.groove;
        s.global.resolution = x.global.resolution;  // a Replay BIN's steps per beat
        // The signature of the tempo guess, the arpeggio clock of a Replay BIN and the tracks' own
        // divisions; x is a copy of the project, so what the import leaves stays (review 22/11/2026, R5, R6).
        s.global.sigNum = x.global.sigNum;
        s.global.sigDen = x.global.sigDen;
        s.global.arpClock = x.global.arpClock;
        s.global.arpDivision = x.global.arpDivision;
        for (int t = 0; t < ymseq::kTracks; ++t) {
            s.seq.tracks[size_t(t)].division = x.seq.tracks[size_t(t)].division;
            s.tracks[size_t(t)].seq.division = x.tracks[size_t(t)].seq.division;
        }
        if (m.digidrums) {
            // The Digidrum tracks, their octave and channels and the slots (those without a sample of the song stay
            // as they were).
            for (const int t : plugin::registerImportDrumTracks(m)) {
                s.seq.tracks[size_t(t)].length = x.seq.tracks[size_t(t)].length;
                s.seq.tracks[size_t(t)].octave = x.seq.tracks[size_t(t)].octave;
                // The Digidrum pads of each track kept (their samples).
                s.tracks[size_t(t)].patch.digiPads = x.tracks[size_t(t)].patch.digiPads;
            }
            s.global.digidrumChannel = x.global.digidrumChannel;
            s.digiSlots = x.digiSlots;
            s.digidrums = x.digidrums;
        }
        if (m.dmaSlots) {
            // The DMA track and the slots of the sound of an SNDH, the DMA tracks of a tracker's samples,
            // the other slots as they were.
            if (m.dmaSlots > m.pcmSlots)
                s.seq.tracks[size_t(m.dmaTrack)].length = x.seq.tracks[size_t(m.dmaTrack)].length;
            for (const int t : m.sampleTracks) s.seq.tracks[size_t(t)].length = x.seq.tracks[size_t(t)].length;
            for (int k = 0; k < m.dmaSlots; ++k) {
                s.dma.slots[size_t(k)] = x.dma.slots[size_t(k)];
                s.dmaSamples[size_t(k)] = x.dmaSamples[size_t(k)];
                s.dmaNames[size_t(k)] = x.dmaNames[size_t(k)];
            }
        }
        unloadOtherSamples(s, m.digidrums, m.dmaSlots);
        s.seq.viewBank = 0;
        changed = s.seq.select(0, play);
    });
    if (changed) host_.seqCommand(Host::SeqCommand::Select, 0);
    pullExtras();
    restartImportedSong(play);
    if (cur_ >= voices()) focusTrack(0);
    // The project takes the headers of the file (SNDH TITL, COMM, YEAR..., SC68, YM...; Indus, 20/11/2026 03:34),
    // its title its name.
    if (!(m.tags == plugin::TuneTags{})) {
        host_.editExtras([&m](plugin::NonParamState& s) {
            const uint8_t sub = s.tags.defaultSubsong;
            s.tags = m.tags;
            s.tags.defaultSubsong = sub;
        });
        pullExtras();
        layoutProjectIcons();
    }
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    for (std::string& l : message) spec.lines.push_back({std::move(l)});
    spec.tabs = std::move(tabs);  // a tab per subsong
    if (!spec.tabs.empty()) spec.maxWidth = 640;
    gemui::Alert::open(desk_, std::move(spec));
}

namespace {

void maxYmRefusal(gemui::Desktop& desk, const std::string& fileName, const std::string& why) {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"maxYMiser song not imported"}, {""}, {fileName}, {why}};
    gemui::Alert::open(desk, std::move(spec));
}

}  // namespace

void MainWindow::loadMaxYmBytes(std::string_view songBytes, std::string_view voiceBytes, const std::string& fileName) {
    auto span = [](std::string_view b) {
        return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(b.data()), b.size());
    };
    ymio::MaxYmResult<ymio::MysSong> song = ymio::parseMys(span(songBytes));
    if (!song.value) {
        maxYmRefusal(desk_, fileName, song.error);
        return;
    }
    ymio::MaxYmResult<ymio::MyvVoiceset> voices = ymio::parseMyv(span(voiceBytes));
    if (!voices.value) {
        maxYmRefusal(desk_, fileName, voices.error);
        return;
    }
    convertMaxYm(std::make_shared<const ymio::MaxYmSong>(
                     ymio::MaxYmSong{std::move(*song.value), std::move(*voices.value)}),
                 fileName);
}

void MainWindow::convertMaxYm(std::shared_ptr<const ymio::MaxYmSong> song, const std::string& fileName,
                              std::function<void()> orElse) {
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    // The song played and converted on the worker thread, on a copy of the project.
    auto x = std::make_shared<plugin::NonParamState>(host_.extras());
    auto out = std::make_shared<plugin::RegisterImportResult>();
    startJob([song, x, out](const std::atomic<bool>&) { *out = plugin::importMaxYm(song->song, song->voices, *x); },
             [this, x, out, fileName, orElse = std::move(orElse)] {
                 if (out->import)
                     applyRegisterImport(*x, *out->import, plugin::maxYmImportMessage(*out->import, fileName));
                 else if (orElse) orElse();
                 else maxYmRefusal(desk_, fileName, out->error);
             });
}

namespace {

void ymtRefusal(gemui::Desktop& desk, const std::string& fileName, const std::string& why) {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"YM-Tracker song not imported"}, {""}, {fileName}, {why}};
    gemui::Alert::open(desk, std::move(spec));
}

}  // namespace

// A YM-Tracker song of File > Import > Tracker song: unpacked here, its rows converted on the worker thread.
void MainWindow::loadYmtBytes(std::span<const uint8_t> data, const std::string& fileName) {
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    ymio::YmtParseResult parsed = ymio::parseYmt(data);
    if (!parsed.song) {
        ymtRefusal(desk_, fileName, parsed.error);
        return;
    }
    auto song = std::make_shared<const ymio::YmtSong>(std::move(*parsed.song));
    auto x = std::make_shared<plugin::NonParamState>(host_.extras());
    auto out = std::make_shared<plugin::RegisterImportResult>();
    startJob([song, x, out](const std::atomic<bool>&) { *out = plugin::importYmt(*song, *x); },
             [this, x, out, fileName] {
                 if (out->import)
                     applyRegisterImport(*x, *out->import, plugin::ymtImportMessage(*out->import, fileName));
                 else
                     ymtRefusal(desk_, fileName, out->error);
             });
}

namespace {

void ttrakRefusal(gemui::Desktop& desk, const std::string& fileName, const std::string& why) {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"TTrak module not imported"}, {""}, {fileName}, {why}};
    gemui::Alert::open(desk, std::move(spec));
}

}  // namespace

// A TTrak module of File > Import > Tracker song: read here, played and converted on the worker thread.
void MainWindow::loadTtrakBytes(std::span<const uint8_t> data, const std::string& fileName) {
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    ymio::TtrakResult<ymio::TtrakModule> parsed = ymio::parseTtrakModule(data);
    if (!parsed.value) {
        ttrakRefusal(desk_, fileName, parsed.error);
        return;
    }
    auto module = std::make_shared<const ymio::TtrakModule>(std::move(*parsed.value));
    auto x = std::make_shared<plugin::NonParamState>(host_.extras());
    auto out = std::make_shared<plugin::RegisterImportResult>();
    startJob([module, x, out](const std::atomic<bool>&) { *out = plugin::importTtrak(*module, *x); },
             [this, x, out, fileName] {
                 if (out->import)
                     applyRegisterImport(*x, *out->import, plugin::ttrakImportMessage(*out->import, fileName));
                 else
                     ttrakRefusal(desk_, fileName, out->error);
             });
}

namespace {

void arkosRefusal(gemui::Desktop& desk, const std::string& fileName, const std::string& why) {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"Arkos Tracker song not imported"}, {""}, {fileName}, {why}};
    gemui::Alert::open(desk, std::move(spec));
}

}  // namespace

// An Arkos Tracker song of File > Import > Tracker song: read here; a song of several subsongs asks which one
// (the first by default); played and converted on the worker thread.
void MainWindow::loadArkosBytes(std::span<const uint8_t> data, const std::string& fileName) {
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    ymio::ArkosParseResult parsed = ymio::parseArkos(data);
    if (!parsed.song) {
        arkosRefusal(desk_, fileName, parsed.error);
        return;
    }
    auto song = std::make_shared<const ymio::ArkosSong>(std::move(*parsed.song));
    auto bytes = std::make_shared<const std::string>(reinterpret_cast<const char*>(data.data()), data.size());
    const int subsongs = int(song->subsongs.size());
    if (subsongs <= 1) {
        importArkosSubsong(song, bytes, 0, fileName);
        return;
    }
    constexpr int kOk = 1;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Subsong to import"}};
    spec.buttons = {"Cancel", "OK"};
    spec.defaultButton = kOk;
    spec.escapeButton = 0;
    spec.markDefault = true;
    spec.sliderLabel = "Subsong";
    spec.sliderMin = 1;
    spec.sliderMax = subsongs;
    spec.sliderValue = 1;
    spec.sliderText = [song, subsongs](int k) {
        const std::string& title = song->subsongs[size_t(std::clamp(k, 1, subsongs) - 1)].title;
        return std::to_string(k) + "/" + std::to_string(subsongs) + (title.empty() ? "" : "  " + title.substr(0, 20));
    };
    gemui::Alert::open(desk_, std::move(spec),
                       [this, song, bytes, subsongs, fileName](int button, const std::string& text) {
                           if (button == kOk)
                               importArkosSubsong(song, bytes, std::clamp(std::atoi(text.c_str()), 1, subsongs) - 1,
                                                  fileName);
                       });
}

void MainWindow::importArkosSubsong(std::shared_ptr<const ymio::ArkosSong> song,
                                    std::shared_ptr<const std::string> bytes, int subsong, const std::string& fileName) {
    // A subsong of samples: imported as a module, as File > Import > Tracker song imports a MOD.
    if (plugin::arkosModule(*song, subsong)) {
        loadXmBytes(*bytes, fileName, plugin::ModuleFormat::Arkos, subsong);
        return;
    }
    auto x = std::make_shared<plugin::NonParamState>(host_.extras());
    auto out = std::make_shared<plugin::RegisterImportResult>();
    startJob([song, subsong, x, out](const std::atomic<bool>&) { *out = plugin::importArkos(*song, *x, subsong); },
             [this, x, out, fileName] {
                 if (out->import)
                     applyRegisterImport(*x, *out->import, plugin::arkosImportMessage(*out->import, fileName));
                 else
                     arkosRefusal(desk_, fileName, out->error);
             });
}

// File from a newer version of STYM2149 (key "stym"): read for what is known of it.
void MainWindow::newerFileAlert() {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Note;
    spec.lines = {{"This file comes from a newer STYM2149."}, {"Settings this version does not know are not used."}};
    gemui::Alert::open(desk_, std::move(spec));
}

// One export at a time: the bee pointer stays until tick() sees the job finished (BackgroundJob::poll).
bool MainWindow::startJob(BackgroundJob::Work work, std::function<void()> done) {
    if (!job_.start(std::move(work), std::move(done))) {
        showMessage("An export is already running.");
        return false;
    }
    desk_.setBusy(true);
    return true;
}

// File > Export > Pattern > MIDI (exportMidi) and Export > Song > MIDI (exportSongMidi); MIDI track (Indus, 08/11/2026
// 04:13): the focused track alone, rendered with the others as it plays, on the channel it has in the whole file.
void MainWindow::exportMidi(bool song, bool track) {
    if (song && extras_.seq.song.entries.empty()) {  // requireSong
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    const int only = track ? std::clamp(cur_, 0, plugin::kTracks - 1) : -1;
    Host::FileDialog d;
    if (track) {
        d.title = song ? "Export the song track as MIDI" : "Export the pattern track as MIDI";
        d.name = titledName(std::string(song ? "stym2149-song-ch" : "stym2149-pattern-ch") + std::to_string(only + 1) + ".mid",
                            std::string(song ? "" : "-pattern") + "-ch" + std::to_string(only + 1));
    } else {
        d.title = song ? "Export the song as MIDI" : "Export the pattern as MIDI";
        d.name = titledName(song ? "stym2149-song.mid" : "stym2149-pattern.mid",  // prism-ym2149-*.mid of the prototype
                            song ? "" : "-pattern");
    }
    d.patterns = "*.mid;*.midi";
    host_.chooseFileToSave(d, [this, song, only](const std::string& chosen) {
        const std::string path = plugin::ensureExtension(chosen, {".mid", ".midi"});
        if (path.empty()) return;
        // The worker thread gets a copy of the settings and the state: the editor stays free in the meantime.
        plugin::ParamValues v{};
        for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
        auto x = std::make_shared<const plugin::NonParamState>(host_.extras());
        auto out = std::make_shared<std::optional<plugin::MidiExport>>();
        const auto source = song ? plugin::OfflineRender::Source::Song : plugin::OfflineRender::Source::Pattern;
        startJob([v, x, out, source, only](const std::atomic<bool>& cancel) {
                     *out = plugin::exportMidi(source, v, *x, &cancel, only);
                 },
                 [this, path, out, only] {
                     if (!*out) return;
                     const plugin::MidiExport& m = **out;
                     const std::string_view bytes(reinterpret_cast<const char*>(m.bytes.data()), m.bytes.size());
                     gemui::Alert::Spec spec;
                     spec.icon = gemui::AlertIcon::Stop;
                     if (only >= 0 && m.tracks == 0) {  // a muted or empty track: no file
                         spec.lines = {{"The track played no note: no file written."}};
                     } else if (!host_.writeFile(path, bytes)) {
                         spec.lines = {{"The file could not be written:"}, {path}};
                     } else {
                         spec.icon = gemui::AlertIcon::Note;
                         spec.lines = {{"MIDI exported"}, {""}, {baseName(path)},
                                       {std::to_string(m.tracks) + (m.tracks == 1 ? " track, " : " tracks, ") +
                                        duration(m.seconds) + "."}};
                         if (m.truncated) spec.lines.push_back({"The song was longer than one hour and has been cut."});
                     }
                     gemui::Alert::open(desk_, std::move(spec));
                 });
    });
}

// File > Export > Pattern > WAV and Stems (ZIP), Export > Song > WAV and Stems (ZIP) (exportWav, exportStems,
// exportSongWav, exportSongStems of the prototype): GEM dialogue for the format, dialogue of the host, then the
// render written as it goes by the worker thread, alert at the end.
void MainWindow::exportAudio(bool stems, bool song, std::pair<int, int> range) {
    if (song && extras_.seq.song.entries.empty()) {  // requireSong
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    int format = 0;
    const std::string f = host_.preference("wavFormat", kWavFormatKeys[0]);
    for (size_t i = 0; i < kWavFormatKeys.size(); ++i)
        if (f == kWavFormatKeys[i]) format = int(i);
    const int rate = wavRateIndex(host_.preference("wavRate", "host"));
    const int dither = host_.prefOn("wavDither", false) ? 1 : 0;  // the 16-bit dither
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    const bool part = song && range.first >= 0;  // a range of Song entries
    spec.lines = {{stems ? (song ? "Export the song stems" : "Export the pattern stems")
                         : part ? "Export the selected entries as WAV"
                                : (song ? "Export the song as WAV" : "Export the pattern as WAV")}};
    spec.choices = {{"Format", {kWavFormatNames.begin(), kWavFormatNames.end()}, format},
                    {"Rate (kHz)", {kWavRateNames.begin(), kWavRateNames.end()}, rate},
                    {"Dither (16-bit)", {"Off", "On"}, dither}};
    // The Song as one file: Length, Loop from and Fade out too; not the stems nor the pattern.
    const bool length = song && !stems;
    if (length) addSongLength(spec, host_);
    spec.buttons = {"Cancel", "Export"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    spec.enterOnFocus = true;  // not a destructive action: Enter activates the button that has the focus (Tab)
    spec.maxWidth = 640;
    gemui::Alert::open(desk_, std::move(spec), [this, stems, song, range, length](const gemui::Alert::Result& res) {
        const std::vector<int>& picks = res.picks;
        if (res.button != 1 || picks.size() != (length ? 5u : 3u) || res.fields.size() != 0u || res.sliders.size() != (length ? 3u : 0u)) return;
        // Choice kept in the preferences: the next dialogue offers it.
        const size_t fi = size_t(std::clamp(picks[0], 0, int(kWavFormatKeys.size()) - 1));
        const size_t ri = size_t(std::clamp(picks[1], 0, int(plugin::kWavRates.size())));
        host_.setPreference("wavFormat", kWavFormatKeys[fi]);
        host_.setPreference("wavRate", wavRateKey(ri));
        host_.setPreference("wavDither", picks[2] == 1 ? "1" : "0");
        plugin::WavSettings ws;
        ws.format = ymio::WavFormat(fi);  // same order as kWavFormatNames
        ws.dither = picks[2] == 1;  // noise shaped for a 16-bit file, nothing in 24 bits or float
        ws.rate = wavRateOf(ri, host_.hostSampleRate());
        if (!length) {
            saveAudio(stems, song, ws, range);
            return;
        }
        // The Song as the MP3 and FLAC exports render it (exportProject), in a WAV.
        plugin::PlayerExportSettings s;
        s.format = plugin::PlayerFormat::Wav;
        s.wav = ws.format;
        s.dither = ws.dither;
        s.rate = ws.rate;
        s.tags = false;
        readSongLength(res, 3, host_, s);
        saveSongCompressed(s, plugin::PlayerFileTags{}, range);
    });
}

void MainWindow::saveAudio(bool stems, bool song, const plugin::WavSettings& ws, std::pair<int, int> range) {
    const bool part = song && range.first >= 0;  // a range of Song entries
    Host::FileDialog d;
    d.title = stems ? (song ? "Export the song stems" : "Export the pattern stems")
                    : part ? "Export the selected entries as WAV"
                           : (song ? "Export the song as WAV" : "Export the pattern as WAV");
    d.patterns = stems ? "*.zip" : "*.wav";
    // prism-ym2149-pattern.wav, prism-ym2149-song-stems.zip... of the prototype.
    d.name = titledName(std::string("stym2149-") + (part ? "song-part" : song ? "song" : "pattern") + (stems ? "-stems.zip" : ".wav"),
                        std::string(part ? "-part" : song ? "" : "-pattern") + (stems ? "-stems" : ""));
    host_.chooseFileToSave(d, [this, stems, song, ws, range](const std::string& chosen) {
        const std::string path = plugin::ensureExtension(chosen, {stems ? ".zip" : ".wav"});
        if (path.empty()) return;
        const auto source = song ? plugin::OfflineRender::Source::Song : plugin::OfflineRender::Source::Pattern;
        AudioFile f;
        f.path = path;
        f.range = song ? range : std::pair<int, int>{-1, -1};
        f.stems = stems;
        f.title = stems ? "Stems exported" : "WAV exported";
        f.render = [source, ws, stems](const plugin::ParamValues& v, const plugin::NonParamState& x, ymio::ByteSink& sink,
                                       const std::atomic<bool>& cancel) {
            return stems ? plugin::exportStems(source, v, x, ws, sink, &cancel)
                         : plugin::exportWav(source, v, x, ws, sink, &cancel);
        };
        f.what = [ws, stems](const plugin::AudioExport& a) {
            std::string what =
                std::string(kWavFormatNames[size_t(ws.format)]) + ", " + kHz(ws.rate) + ", " + duration(a.seconds) + ".";
            if (stems) what = std::to_string(a.files) + (a.files == 1 ? " track, " : " tracks, ") + what;
            return what;
        };
        f.limit = "The file reached its 4 GB limit and has been cut.";
        writeAudioFile(std::move(f));
    });
}

// The end of the audio exports (S-1): the file created (an alert when it cannot be), the parameters and the
// project copied (a range of Song entries kept), the render on the worker thread into a provisional copy that replaces
// the file only at commit(), in `done` (a cancelled or failed export leaves the file as it was), the alert at the end.
void MainWindow::writeAudioFile(AudioFile f) {
    std::shared_ptr<ymio::ByteSink> sink = host_.createFile(f.path);
    if (!sink) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"The file could not be written:"}, {f.path}};
        gemui::Alert::open(desk_, std::move(spec));
        return;
    }
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
    auto own = std::make_shared<plugin::NonParamState>(host_.extras());
    if (f.range.first >= 0 && !plugin::keepSongRange(*own, f.range.first, f.range.second)) {
        // The entries chosen are gone (the Song edited meanwhile): said (review 22/11/2026, R68).
        showMessage("The selected entries are no longer in the Song.", gemui::AlertIcon::Stop);
        return;
    }
    std::shared_ptr<const plugin::NonParamState> x = own;
    auto out = std::make_shared<std::optional<plugin::AudioExport>>();
    auto file = std::make_shared<AudioFile>(std::move(f));
    startJob([v, x, out, sink, file](const std::atomic<bool>& cancel) { *out = file->render(v, *x, *sink, cancel); },
             [this, out, sink, file] {
                 if (!*out) return;  // cancelled: the temporary copy is dropped
                 const plugin::AudioExport& a = **out;
                 if (file->stems && a.files == 0 && !a.failed) {
                     showMessage("No tracks with notes.");  // no stem written: the prototype's exportStems alert
                     return;
                 }
                 gemui::Alert::Spec spec;
                 spec.icon = gemui::AlertIcon::Stop;
                 if (a.failed || !sink->commit()) {
                     spec.lines = {{"The file could not be written:"}, {file->path}};
                     gemui::Alert::open(desk_, std::move(spec));
                     return;
                 }
                 spec.icon = gemui::AlertIcon::Note;
                 spec.lines = {{file->title}, {""}, {baseName(file->path)}, {file->what(a)}};
                 // Cut at one hour of music (kOfflineMaxSeconds, within a second), otherwise by the file size limit.
                 if (a.truncated)
                     spec.lines.push_back({a.seconds >= plugin::kOfflineMaxSeconds - 1
                                               ? "The song was longer than one hour and has been cut."
                                               : file->limit});
                 gemui::Alert::open(desk_, std::move(spec));
             });
}

// File > Export > Song > MP3 and FLAC (Indus, 25/11/2026 22:51), and the Song window's Export as MP3 / FLAC of
// the selected entries: the Player's encoders (plugin::exportProject, one pass of the Song as the WAV export renders
// it), after a GEM dialogue: MP3 bitrate and rate (32, 44.1 or 48 kHz), FLAC bits and rate (as the WAV dialogue's,
// Host included), the choices kept in the preferences; the title and the author written in the tags, kept in the
// project's tags (shared with the SNDH and YM6 headers; an empty title: the Song's name; nothing: no tag).
void MainWindow::exportSongCompressed(plugin::PlayerFormat format, std::pair<int, int> range) {
    if (extras_.seq.song.entries.empty()) {
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    const bool mp3 = format == plugin::PlayerFormat::Mp3;
    const bool part = range.first >= 0;
    static constexpr std::array<uint32_t, 3> kMp3Rates = {32000, 44100, 48000};
    // First choice: the MP3's bitrate (ymio::Mp3Writer::kBitrates) or the FLAC's bits.
    std::vector<std::string> firsts;
    int first = 0;
    if (mp3) {
        const std::string k = host_.preference("songMp3Kbps", "320");
        for (size_t i = 0; i < ymio::Mp3Writer::kBitrates.size(); ++i) {
            firsts.push_back(std::to_string(ymio::Mp3Writer::kBitrates[i]));
            if (k == firsts.back()) first = int(i);
        }
    } else {
        firsts = {"16", "24"};
        first = host_.preference("songFlacBits", "16") == "24" ? 1 : 0;
    }
    std::vector<std::string> rates;
    int rate = 0;
    const std::string r = host_.preference(mp3 ? "songMp3Rate" : "songFlacRate", mp3 ? "44100" : "host");
    if (mp3) {
        rates = {"32", "44.1", "48"};
        rate = 1;
        for (size_t i = 0; i < kMp3Rates.size(); ++i)
            if (r == std::to_string(kMp3Rates[i])) rate = int(i);
    } else {
        rates.assign(kWavRateNames.begin(), kWavRateNames.end());
        rate = wavRateIndex(r);
    }
    const plugin::TuneTags& g = host_.extras().tags;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{part ? (mp3 ? "Export the selected entries as MP3" : "Export the selected entries as FLAC")
                        : (mp3 ? "Export the song as MP3" : "Export the song as FLAC")},
                  {"Title and author: the file's tags, kept in the project (SNDH and YM6 headers).", 12}};
    spec.choices = {{mp3 ? "Bitrate (kbit/s)" : "Bits", firsts, first}, {"Rate (kHz)", rates, rate}};
    spec.fields = {{"Title", g.title.empty() ? extras_.seq.song.name : g.title, 32, 64},
                   {"Author", g.composer, 32, 64}};
    addSongLength(spec, host_);
    spec.buttons = {"Cancel", "Export"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
        spec.maxWidth = 640;
    gemui::Alert::open(desk_, std::move(spec), [this, format, mp3, range](const gemui::Alert::Result& res) {
        if (res.button != 1 || res.picks.size() != 4 || res.fields.size() != 2 || res.sliders.size() != 3) return;
        plugin::PlayerExportSettings s;
        s.format = format;
        readSongLength(res, 2, host_, s);
        if (mp3) {
            const size_t bi = size_t(std::clamp(res.picks[0], 0, int(ymio::Mp3Writer::kBitrates.size()) - 1));
            const size_t ri = size_t(std::clamp(res.picks[1], 0, int(kMp3Rates.size()) - 1));
            s.mp3Kbps = ymio::Mp3Writer::kBitrates[bi];
            s.rate = kMp3Rates[ri];
            host_.setPreference("songMp3Kbps", std::to_string(s.mp3Kbps));
            host_.setPreference("songMp3Rate", std::to_string(s.rate));
        } else {
            s.flacBits = res.picks[0] == 1 ? 24 : 16;
            s.dither = host_.prefOn("wavDither", false);  // the WAV box's Dither, for 16 bits (B-6)
            const size_t ri = size_t(std::clamp(res.picks[1], 0, int(plugin::kWavRates.size())));
            s.rate = wavRateOf(ri, host_.hostSampleRate());
            host_.setPreference("songFlacBits", s.flacBits == 24 ? "24" : "16");
            host_.setPreference("songFlacRate", wavRateKey(ri));
        }
        // The title typed equal to the Song's name is not kept as a tag of the project: the name follows the Song.
        const std::string title = res.fields[0], author = res.fields[1];
        const std::string songName = extras_.seq.song.name;
        host_.editExtras([title, author, songName](plugin::NonParamState& st) {
            st.tags.title = title == songName ? std::string() : title;
            st.tags.composer = author;
        });
        s.tags = !title.empty() || !author.empty();
        saveSongCompressed(s, plugin::PlayerFileTags{title, author, false}, range);
    });
}

std::string MainWindow::titledName(const std::string& fallback, const std::string& suffix) const {
    const std::string& title = extras_.tags.title.empty() ? extras_.seq.song.name : extras_.tags.title;
    std::string name;
    for (const char c : title) {
        if (c == ' ') name += '_';
        else if (static_cast<unsigned char>(c) >= 32 && !std::strchr("/\\:*?\"<>|", c)) name += c;  // not in a file name
    }
    while (!name.empty() && (name.back() == '.' || name.back() == '_')) name.pop_back();  // Windows drops a final dot
    while (!name.empty() && name.front() == '_') name.erase(name.begin());
    if (name.empty()) return fallback;
    const size_t dot = fallback.rfind('.');
    return name + suffix + (dot == std::string::npos ? std::string() : fallback.substr(dot));
}

void MainWindow::saveSongCompressed(const plugin::PlayerExportSettings& s, const plugin::PlayerFileTags& tags,
                                    std::pair<int, int> range) {
    // MP3, FLAC, or the WAV of the Song's export with its Length.
    const bool mp3 = s.format == plugin::PlayerFormat::Mp3, wav = s.format == plugin::PlayerFormat::Wav,
               part = range.first >= 0;
    const std::string ext = mp3 ? ".mp3" : wav ? ".wav" : ".flac";
    Host::FileDialog d;
    d.title = part ? (mp3 ? "Export the selected entries as MP3" : wav ? "Export the selected entries as WAV"
                                                                : "Export the selected entries as FLAC")
                   : (mp3 ? "Export the song as MP3" : wav ? "Export the song as WAV" : "Export the song as FLAC");
    d.patterns = "*" + ext;
    d.name = titledName(std::string("stym2149-") + (part ? "song-part" : "song") + ext, part ? "-part" : "");
    host_.chooseFileToSave(d, [this, s, tags, range, mp3, wav, ext](const std::string& chosen) {
        const std::string path = plugin::ensureExtension(chosen, {ext});
        if (path.empty()) return;
        AudioFile f;
        f.path = path;
        f.range = range;
        f.title = mp3 ? "MP3 exported" : wav ? "WAV exported" : "FLAC exported";
        f.render = [s, tags](const plugin::ParamValues& v, const plugin::NonParamState& x, ymio::ByteSink& sink,
                             const std::atomic<bool>& cancel) {
            return plugin::exportProject(plugin::OfflineRender::Source::Song, v, x, s, tags, sink, &cancel);
        };
        f.what = [s, mp3, wav](const plugin::AudioExport& a) {
            return (mp3   ? std::to_string(s.mp3Kbps) + " kbit/s, "
                    : wav ? std::string(kWavFormatNames[size_t(s.wav)]) + ", "
                          : std::to_string(s.flacBits) + "-bit, ") +
                   kHz(plugin::playerExportRate(s)) + ", " + duration(a.seconds) + ".";
        };
        f.limit = "The file reached its size limit and has been cut.";
        writeAudioFile(std::move(f));
    });
}

namespace {

// Formats of the register exports: name in the titles and the alerts, patterns of the host's dialogue.
const char* formatName(plugin::RegisterFormat f) {
    switch (f) {
    case plugin::RegisterFormat::Vbl: return "VBL dump";
    case plugin::RegisterFormat::Ym3: return "YM3";
    case plugin::RegisterFormat::Ym6: return "YM6";
    case plugin::RegisterFormat::Sndh: return "SNDH";
    case plugin::RegisterFormat::Sc68: return "SC68";
    }
    return "";
}

std::string exportTitle(plugin::RegisterFormat f, bool take) {
    return std::string(take ? "Export the take as " : "Export the song as ") +
           (f == plugin::RegisterFormat::Vbl ? "a VBL dump" : formatName(f));
}

// Patterns of the host's dialogue; the first extension is added to the chosen name if it has none.
const char* filePatterns(plugin::RegisterFormat f) {
    switch (f) {
    case plugin::RegisterFormat::Vbl: return "*.s;*.asm";
    case plugin::RegisterFormat::Ym3:
    case plugin::RegisterFormat::Ym6: return "*.ym";
    case plugin::RegisterFormat::Sndh: return "*.sndh;*.snd";
    case plugin::RegisterFormat::Sc68: return "*.sc68";
    }
    return "*";
}

std::string withExtension(const std::string& chosen, plugin::RegisterFormat f) {
    switch (f) {
    case plugin::RegisterFormat::Vbl: return plugin::ensureExtension(chosen, {".s", ".asm"});
    case plugin::RegisterFormat::Ym3:
    case plugin::RegisterFormat::Ym6: return plugin::ensureExtension(chosen, {".ym"});
    case plugin::RegisterFormat::Sndh: return plugin::ensureExtension(chosen, {".sndh", ".snd"});
    case plugin::RegisterFormat::Sc68: return plugin::ensureExtension(chosen, {".sc68"});
    }
    return chosen;
}

// Date of the LHA archive of a YM6: the local time of the export, in the MS-DOS format of the LHA header
// (ymio::lzhDosTime), through the reentrant localtime of each platform (localtime_s on Windows, localtime_r elsewhere).
uint32_t dosNow() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    return ymio::lzhDosTime(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
}

}  // namespace

// File > Export > Song > VBL dump, YM3, YM6, SNDH (exportSongVbl, exportSongYm3, exportSongSndh of the prototype; YM6 of
// STYM2149) and export of the recorder take: dialogue of the host, capture and writing by the worker
// thread, alert at the end with what the file does not render.
void MainWindow::exportRegisters(plugin::RegisterFormat format) {
    if (extras_.seq.song.entries.empty()) {  // requireSong
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    // SNDH, SC68 (its SNDH's, review of 13/11/2026) and YM6: the headers first, kept in the project, then
    // the file.
    if (format == plugin::RegisterFormat::Sndh || format == plugin::RegisterFormat::Sc68 ||
        format == plugin::RegisterFormat::Ym6) {
        tuneTagsBox(format, [this, format] { chooseRegisterFile(format); });
        return;
    }
    chooseRegisterFile(format);
}

// The Songs an SNDH holds, in their order: those with entries when the project has several, else the current.
static std::vector<int> sndhSongs(const ymseq::Project& p) {
    std::vector<int> order;
    if (p.songCount() > 1)
        for (int k = 0; k < p.songCount(); ++k)
            if (!(k == p.songIndex ? p.song : p.songBank[size_t(k)]).empty()) order.push_back(k);
    if (order.empty()) order.push_back(p.songIndex);
    return order;
}

// The box of the headers (Indus, 12/11/2026 01:53): SNDH: TITL, COMM, RIPP, YEAR, CONV, #! (the default
// subsong) and the name of each subsong (#!SN, the Song's name; the SNDH 2.2 forms); YM6: its song name and
// author. Kept in the project; Export goes on to the file, Cancel keeps nothing. Above the fields, for the SNDH, what
// the file will say without being typed (Indus, 26/12/2026 07:48): its replay timer (TC), its flags (FLAG,
// those the project shows; the timers of the effects are known at the export, whose alert gives every letter) and the
// lengths (FRMS: 0 for a Song with a restart point).
void MainWindow::tuneTagsBox(plugin::RegisterFormat format, std::function<void()> then) {
    const bool sndh = format == plugin::RegisterFormat::Sndh || format == plugin::RegisterFormat::Sc68;
    // The SC68: its chunks' names (Indus, 26/12/2026 08:28); the SNDH it holds takes the same headers.
    const bool sc68 = format == plugin::RegisterFormat::Sc68;
    const plugin::TuneTags g = host_.extras().tags;
    const std::vector<int> order = sndh ? sndhSongs(extras_.seq) : std::vector<int>{};
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{format == plugin::RegisterFormat::Sc68 ? "SC68 headers" : sndh ? "SNDH headers" : "YM6 headers"},
                  {sndh ? "Kept in the project. Empty: the default (STYM2149 song, converter STYM2149)."
                        : "Kept in the project, shared with the SNDH export.",
                   12}};
    spec.fields = {{sc68 ? "Title (SCFN)" : sndh ? "Title (TITL)" : "Song name", g.title, 32, 64},
                   {sc68 ? "Composer (SCCN)" : sndh ? "Composer (COMM)" : "Author", g.composer, 32, 64}};
    // The SC68's author, SCAN: another than the composer, or empty for the composer (SCCN's default).
    if (sc68) spec.fields.push_back({"Author (SCAN)", g.author, 32, 64});
    if (sndh) {
        // (The SC68's SCTG of sc68 3, and the SNDH it holds.)
        spec.fields.push_back({sc68 ? "Ripper (SCTG)" : "Ripper (RIPP)", g.ripper, 32, 64});
        spec.fields.push_back({sc68 ? "Year (SCTG)" : "Year (YEAR)", g.year, 32, 16});
        spec.fields.push_back({sc68 ? "Converter (SCTG)" : "Converter (CONV)",
                               g.converter.empty() ? std::string("STYM2149") : g.converter, 32, 64});
        spec.fields.push_back({sc68 ? "Default subsong (SCDF)" : "Default subsong (#!)",
                               std::to_string(std::clamp<int>(g.defaultSubsong, 1, int(order.size()))), 32, 2});
        std::string lengths, loopCounts, frames;
        for (size_t i = 0; i < order.size(); ++i) {
            const int k = order[i];
            const ymseq::Song& song = k == extras_.seq.songIndex ? extras_.seq.song : extras_.seq.songBank[size_t(k)];
            spec.fields.push_back({"Subsong " + std::to_string(i + 1) + (sc68 ? " (SCMN)" : " (#!SN)"), song.name, 32, 64});
            const bool loops = std::any_of(song.entries.begin(), song.entries.end(),
                                           [](const ymseq::SongEntry& e) { return e.restart; });
            lengths += (i ? ", " : "") + std::to_string(i + 1) + ": " + (loops ? "0 (it loops)" : "its length");
            loopCounts += (i ? ", " : "") + std::to_string(i + 1) + ": " + (loops ? "-1 (endless)" : "1");
            frames += (i ? ", " : "") + std::to_string(i + 1);
        }
        plugin::ParamValues v{};
        for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
        const uint32_t hz = std::max<uint32_t>(1, (plugin::vblMilliHz(v) + 500) / 1000);
        // The flags the project shows (SndhWriter's order): e the STE, g Digidrums, l the Microwire, y, the DMA rates
        // and S a stereo sample of the slots that hold one.
        const plugin::ReplayModule m = plugin::replayModule(v, extras_, true);
        const bool ste = plugin::steMachine(v) != 0;
        ymio::SndhFlags flags;  // (the timers only known at the export)
        flags.ste = ste;
        flags.digi = m.needs.drums;
        flags.microwire = ste && m.needs.microwire;
        if (ste && m.needs.dma)
            for (size_t k = 0; k < extras_.dma.slots.size() && k < extras_.dmaSamples.size(); ++k)
                if (!extras_.dmaSamples[k].empty()) {
                    flags.rate[extras_.dma.slots[k].rate & 3] = true;
                    flags.stereo = flags.stereo || extras_.dma.slots[k].stereo;
                }
        const std::string fl = ymio::sndhFlagLetters(flags);
        std::string what;
        const auto said = [&what](const std::string& w) { what += (what.empty() ? "" : ", ") + w; };
        if (flags.ste) said("STE");
        if (flags.digi) said("Digidrums");
        if (flags.microwire) said("Microwire");
        said("YM2149");
        static const char* const kKhz[4] = {"6.25", "12.5", "25", "50"};
        for (int r = 0; r < 4; ++r)
            if (flags.rate[r]) said("DMA " + std::string(kKhz[r]) + " kHz");
        if (flags.stereo) said("stereo");
        if (m.needs.timer) said("the timers of the effects at the export");
        // SCCN (the composer, as SCAN), SCFQ, SCFR and SCTI (each subsong's, at the export), SCLP, SCTY (bit 0 the YM,
        // 1 the STE's DMA, 4 the LMC1992), and the FLAG of the SNDH inside.
        if (sc68)
            spec.pairs = {{"Replay (SCFQ)", std::to_string(hz) + " Hz"},
                          {"Frames (SCFR)", "subsongs " + frames + ": their frames, at the export"},
                          {"Time (SCTI)", "their seconds, from SCFR"},
                          {"Loops (SCLP)", loopCounts},
                          {"Hardware (SCTY)", ste ? "YM2149, STE DMA, LMC1992" : "YM2149"},
                          {"Flags (FLAG)", fl + ": " + what}};
        else
            spec.pairs = {{"Replay (TC)", std::string("Timer C, ") + std::to_string(hz) + " Hz"},
                          {"Flags (FLAG)", fl + ": " + what},
                          {"Length (FRMS)", lengths}};
    }
    spec.buttons = {"Cancel", "Export"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    spec.maxWidth = 760;
    gemui::Alert::open(desk_, std::move(spec), [this, sndh, sc68, order, then](const gemui::Alert::Result& r) {
        if (r.button != 1 || r.fields.size() < 2) return;
        std::vector<std::string> f = r.fields;
        if (sc68 && f.size() > 2) f.erase(f.begin() + 2);  // Author (SCAN), after the composer
        const std::string author = sc68 && r.fields.size() > 2 ? r.fields[2] : std::string();
        host_.editExtras([sndh, sc68, order, f, author](plugin::NonParamState& s) {
            plugin::TuneTags& t = s.tags;
            t.title = f[0];
            t.composer = f[1];
            if (sc68) t.author = author;
            if (!sndh || f.size() < 6) return;
            t.ripper = f[2];
            t.year = f[3];
            t.converter = f[4] == "STYM2149" ? std::string() : f[4];
            int n = 1;
            try {
                n = std::stoi(f[5]);
            } catch (...) {
            }
            t.defaultSubsong = uint8_t(std::clamp(n, 1, std::max(1, int(order.size()))));
            for (size_t i = 0; i < order.size() && 6 + i < f.size(); ++i) {
                const int k = order[i];
                (k == s.seq.songIndex ? s.seq.song : s.seq.songBank[size_t(k)]).name = f[6 + i];
            }
        });
        then();
    });
}

void MainWindow::chooseRegisterFile(plugin::RegisterFormat format) {
    Host::FileDialog d;
    d.title = exportTitle(format, false);
    d.patterns = filePatterns(format);
    d.name = titledName(plugin::registerFileName(format, false));  // prism-ym2149-song.* of the prototype
    host_.chooseFileToSave(d, [this, format](const std::string& chosen) {
        const std::string path = withExtension(chosen, format);
        if (path.empty()) return;
        plugin::ParamValues v{};
        for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
        auto x = std::make_shared<const plugin::NonParamState>(host_.extras());
        auto out = std::make_shared<std::optional<plugin::RegisterFile>>();
        plugin::RegisterFileOptions o;
        o.name = baseName(path);
        o.dosTime = dosNow();
        o.cpuLoad = true;  // SNDH and SC68: the 68000 load in the alert
        startJob([v, x, out, format, o](const std::atomic<bool>& cancel) {
                     *out = plugin::exportSongRegisters(format, v, *x, o, &cancel);
                 },
                 [this, path, out, format] {
                     if (*out) finishRegisters(format, path, **out);
                 });
    });
}

// File > Export > Song > Replay BIN (Indus, 12/11/2026 01:29-01:53): a box of GEM check boxes, as the EQUs of
// STYMREPL.S choose the routine's parts, then the host's dialogue and the file. The parts the Songs need are crossed and
// greyed; Microwire, unchecked, leaves the LMC1992 to the STE's CPX (the Songs' bxx to mxx left out), greyed when the
// Songs send nothing to it. The size line follows the boxes.
void MainWindow::exportReplayBin() {
    if (extras_.seq.song.entries.empty()) {  // requireSong
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
    auto x = std::make_shared<const plugin::NonParamState>(host_.extras());
    // Multi-PSG by MIDI: the 'SYM' file of every PSG.
    const int chips = ymengine::chipsOf(plugin::voiceMode(v));
    const plugin::ReplayModule m = chips > 1 ? plugin::replaySym(v, *x, true) : plugin::replayModule(v, *x, true);
    if (m.bytes.empty()) {
        gemui::Alert::Spec spec;
        spec.icon = gemui::AlertIcon::Stop;
        spec.lines = {{"The song could not be exported:"}, {m.error}};
        gemui::Alert::open(desk_, std::move(spec));
        return;
    }
    const std::span<const uint8_t> first = ymio::symModule(m.bytes, chips > 1 ? int(m.bytes[6]) : -1);
    const int songs = ymio::syrU16(first, 8), hz = ymio::syrU16(first, 6);
    const size_t module = m.bytes.size();
    // The module without the Microwire's commands, when the Songs send some (the row Microwire unchecked).
    auto modules = std::make_shared<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>>();
    modules->first = m.bytes;
    modules->second = !m.needs.microwire ? m.bytes
                      : chips > 1        ? plugin::replaySym(v, *x, false).bytes
                                         : plugin::replayModule(v, *x, false).bytes;
    const size_t lmcLess = modules->second.size();
    // The rows, in this order (kept in the preferences); One file per PSG in Multi-PSG only.
    enum Row : size_t { Drums, Dma, Mix, Micro, Poly, Smc, Tailor, TimerA, TimerB, TimerD, PerPsg, Rows };
    const size_t rows = chips > 1 ? Rows : PerPsg;
    auto pref = [this](const char* key, bool def) {
        return host_.preference(key, def ? "1" : "0") == "1";
    };
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.checks.resize(rows);
    auto& c = spec.checks;
    // A part the Songs need is checked and greyed, a part they do not use unchecked and greyed (Indus, 26/12/2026
    // 07:58-08:01; it could be added before).
    c[Drums] = {"Digidrums", m.needs.drums, false};
    c[Dma] = {"DMA sound (STE)", m.needs.dma, false};
    c[Mix] = {"Sample Mix YM", m.needs.ymMix, false};
    c[Micro] = {"Microwire (LMC1992)", m.needs.microwire && pref("replayBinMicrowire", true), m.needs.microwire};
    // POLY (Indus, 16/11/2026 08:16-08:18): the tracks with a length or a division of their own, left
    // out when none has one.
    c[Poly] = {"Polymetry (tracks' own lengths, steps)", m.needs.poly, false};
    c[Smc] = {"Self-modifying code (68000 only)", pref("replayBinSmc", false), true};
    // The routine assembled for the Songs, with only the parts they use.
    // (Greyed without the assembler: STYM2149 alone carries it.)
    const bool canTailor = ymio::stymreplTailor() != nullptr;
    c[Tailor] = {"Routine made to measure (the parts the Songs use)", canTailor && pref("replayBinTailor", true),
                 canTailor};
    // The timers: the user's choice while the Songs move one, none and greyed otherwise.
    const bool timed = m.needs.timer;
    c[TimerA] = {"MFP timer A", timed && pref("replayBinTimerA", true), timed};
    c[TimerB] = {"MFP timer B", timed && pref("replayBinTimerB", true), timed};
    c[TimerD] = {"MFP timer D", timed && pref("replayBinTimerD", true), timed};
    // What plays it (Indus, 26/12/2026 07:53): the program, timer C or the VBL; a Multi-PSG Song the program
    // alone (its slaves wait for the MIDI clock).
    const int runPref = chips > 1 ? 0 : std::clamp(std::atoi(host_.preference("replayBinRun", "0").c_str()), 0, 2);
    if (chips == 1)
        spec.choices = {{"Played by", {"Your program (play at +8)", "Timer C", "VBL"}, runPref, true}};
    auto run = std::make_shared<int>(runPref);
    // Multi-PSG: one Atari per PSG, kept in step by MIDI; the whole Song in one file that each Atari loads,
    // or one file per PSG, each with that PSG alone, for an Atari with little memory.
    if (chips > 1) c[PerPsg] = {"One file per PSG (Ataris with little memory)", pref("replayBinPerPsg", false), true};
    const bool fx = m.needs.fx;  // the routine with the effects of the notes, when the Songs have some
    auto options = [fx, run](const std::vector<bool>& on) {
        plugin::ReplayBinOptions o;
        o.fx = fx;
        o.run = ymio::ReplayRun(*run);
        o.drums = on[Drums];
        o.dma = on[Dma];
        o.ymMix = on[Mix];
        o.microwire = on[Micro];
        o.smc = on[Smc];
        o.tailored = on[Tailor];
        o.poly = on[Poly];
        o.timers = uint8_t((on[TimerA] ? 1 : 0) | (on[TimerB] ? 2 : 0) | (on[TimerD] ? 4 : 0));
        o.psg = on.size() > PerPsg && on[PerPsg] ? 0 : -1;  // (the first PSG; the export writes each)
        return o;
    };
    const plugin::ReplayNeeds needs = m.needs;
    auto lines = [=](const std::vector<bool>& on) {
        const plugin::ReplayBinOptions o = options(on);
        const size_t mod = o.microwire ? module : lmcLess;
        const size_t routine = plugin::replayRoutineSize(o, o.microwire ? modules->first : modules->second);
        std::vector<gemui::Alert::Line> l = {
            {"Export the song as a Replay BIN"},
            {std::to_string(songs) + (songs > 1 ? " subsongs at " : " subsong at ") + std::to_string(hz) + " Hz, " +
             std::to_string(ymio::kReplayBinHeader + ymio::replayBinStubSize(o.run) + routine + mod) + " bytes"},
            {std::string("Routine ") + ymio::stymreplName(plugin::replayMode(o), o.smc, o.poly, o.fx) +
                 " " + std::to_string(routine) + " bytes + module " +
                 std::to_string(mod) + " bytes",
             12},
            {"Greyed: needed by the Songs, or absent from them.", 12}};
        if (chips > 1) {
            l.push_back({std::to_string(chips) + " PSGs, one Atari each, kept in step by MIDI (PSG 1 the master)", 12});
            l.push_back({o.psg >= 0 ? "One file per PSG: each with its PSG alone"
                                    : "One file for every Atari: the PSG played is its byte at +4 of the module",
                         12});
        }
        // What plays it.
        if (o.run == ymio::ReplayRun::TimerC)
            l.push_back({hz > ymio::kReplayTimerCHz ? "Timer C plays 200 Hz at most: lower the replay rate."
                         : ymio::kReplayTimerCHz % hz ? "Timer C: init hooks the 200 Hz timer C; the ticks are uneven."
                                                      : "Timer C: init hooks the 200 Hz timer C, stop unhooks it.",
                         12});
        else if (o.run == ymio::ReplayRun::Vbl)
            l.push_back({hz == 50 ? "VBL: init takes a slot of the VBL queue, stop gives it back."
                                  : "VBL: the ticks follow the screen's rate unevenly (50, 60 or 71 Hz).",
                         12});
        // The timers (Indus, 16/11/2026 08:57): Export greyed while the Songs need one that is not checked.
        if (const std::string why = plugin::replayTimersWhy(needs, o.timers); !why.empty()) l.push_back({why, 12});
        else if (!(o.timers & 7)) l.push_back({"No MFP timer: the Songs move none.", 12});
        // The routine is the same code whatever the timers (init takes those it is given): they change the init only.
        l.push_back({"The MFP timers change the init only, not the routine's size.", 12});
        return l;
    };
    std::vector<bool> start;
    for (const auto& k : c) start.push_back(k.on);
    spec.lines = lines(start);
    spec.buttons = {"Cancel", "Export"};
    spec.defaultButton = 1;
    spec.escapeButton = 0;
    spec.maxWidth = 640;
    // The box outlives this function: onCheck reads it through a pointer kept beside the callback.
    auto boxPtr = std::make_shared<gemui::Alert*>(nullptr);
    // Export greyed while the timers checked cannot play the Songs, or timer C cannot reach the replay rate.
    auto refresh = [boxPtr, lines, options, needs, rows, hz] {
        gemui::Alert* b = *boxPtr;
        if (!b) return;
        std::vector<bool> on;
        for (size_t i = 0; i < rows; ++i) on.push_back(b->checked(i));
        b->setLines(lines(on));
        const plugin::ReplayBinOptions o = options(on);
        b->setButtonEnabled(1, plugin::replayTimersWhy(needs, o.timers).empty() &&
                                   !(o.run == ymio::ReplayRun::TimerC && hz > ymio::kReplayTimerCHz));
    };
    spec.onCheck = [refresh](size_t, bool) { refresh(); };
    spec.onPick = [refresh, run](size_t, int index) {
        *run = index;
        refresh();
    };
    *boxPtr = &gemui::Alert::open(desk_, std::move(spec), [this, v, x, options, boxPtr, rows, chips, timed, micro = m.needs.microwire](const gemui::Alert::Result& r) {
        *boxPtr = nullptr;
        if (r.button != 1 || r.checks.size() != rows) return;
        const char* keys[Rows] = {"replayBinDrums",  "replayBinDma",    "replayBinMix",    "replayBinMicrowire", "replayBinPoly",
                                  "replayBinSmc",    "replayBinTailor", "replayBinTimerA", "replayBinTimerB",
                                  "replayBinTimerD", "replayBinPerPsg"};
        // (Rows greyed by the Songs keep the choice made last.)
        for (size_t i = 0; i < rows; ++i)
            if (i == Smc || i == Tailor || i == PerPsg || (i == Micro && micro) ||
                ((i == TimerA || i == TimerB || i == TimerD) && timed))
                host_.setPreference(keys[i], r.checks[i] ? "1" : "0");
        if (!r.picks.empty()) host_.setPreference("replayBinRun", std::to_string(r.picks[0]));
        const plugin::ReplayBinOptions o = options(r.checks);
        Host::FileDialog d;
        d.title = "Export the song as a Replay BIN";
        d.patterns = "*.bin;*.BIN";
        d.name = titledName("STYMREPL.BIN");
        host_.chooseFileToSave(d, [this, v, x, o, chips](const std::string& chosen) {
            const std::string path = plugin::ensureExtension(chosen, {".bin"});
            if (path.empty()) return;
            // One file per PSG: PSG n in the file of the chosen name with n after it (8.3 kept for TOS).
            std::vector<std::string> paths;
            if (o.psg < 0) {
                paths.push_back(path);
            } else {
                const size_t dot = path.find_last_of('.'), slash = path.find_last_of("/\\");
                const size_t from = slash == std::string::npos ? 0 : slash + 1;
                const std::string stem = path.substr(from, dot - from), ext = path.substr(dot);
                for (int k = 0; k < chips; ++k) {
                    const std::string n = std::to_string(k + 1);
                    const std::string base = stem.size() <= 8 ? stem.substr(0, std::min(stem.size(), 8 - n.size())) + n
                                                              : stem + "-" + n;
                    paths.push_back(path.substr(0, from) + base + ext);
                }
            }
            auto out = std::make_shared<std::vector<plugin::ReplayBinFile>>();
            startJob([v, x, o, out, n = paths.size()](const std::atomic<bool>&) {
                         for (size_t k = 0; k < n; ++k) {
                             plugin::ReplayBinOptions ok = o;
                             if (o.psg >= 0) ok.psg = int(k);
                             ok.cpuLoad = k == 0;  // the 68000 load of the first file
                             out->push_back(plugin::exportReplayBin(v, *x, ok));
                         }
                     },
                     [this, paths, out] {
                         gemui::Alert::Spec s;
                         s.icon = gemui::AlertIcon::Stop;
                         size_t bytes = 0;
                         for (size_t k = 0; k < out->size() && k < paths.size(); ++k) {
                             const plugin::ReplayBinFile& f = (*out)[k];
                             if (f.bytes.empty()) {
                                 s.lines = {{"The song could not be exported:"}, {f.error}};
                                 gemui::Alert::open(desk_, std::move(s));
                                 return;
                             }
                             if (!host_.writeFile(paths[k], {reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size()})) {
                                 s.lines = {{"The file could not be written:"}, {paths[k]}};
                                 gemui::Alert::open(desk_, std::move(s));
                                 return;
                             }
                             bytes += f.bytes.size();
                         }
                         if (out->empty()) return;
                         const plugin::ReplayBinFile& f = out->front();
                         s.icon = gemui::AlertIcon::Note;
                         s.lines = {{"Replay BIN written: " + baseName(paths.front()) +
                                     (paths.size() > 1 ? " to " + baseName(paths.back()) : std::string())},
                                    {std::to_string(bytes) + " bytes, " + std::to_string(f.songs) +
                                     (f.songs > 1 ? " subsongs at " : " subsong at ") + std::to_string(f.hz) + " Hz"}};
                         // The 68000 load estimate.
                         for (const std::string& n : f.load) s.lines.push_back({n, 12});
                         for (const plugin::ReplayBinFile& g : *out)
                             for (const std::string& n : g.notes) s.lines.push_back({n, 12});
                         gemui::Alert::open(desk_, std::move(s));
                     });
        });
    });
    refresh();
}

// File > Export > Song > maxYMiser: the Song as maxYMiser's routine plays it, in a song and a voiceset of the
// same name (a name that TOS reads, 8.3, by default); the files are written once the conversion is done, then the
// alert gives what the song holds and what the routine does not play as heard.
void MainWindow::exportMaxYm() {
    if (extras_.seq.song.entries.empty()) {  // requireSong
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    Host::FileDialog d;
    d.title = "Export the song for maxYMiser";
    d.patterns = "*.mys;*.MYS";
    d.name = titledName("STYM2149.MYS");
    host_.chooseFileToSave(d, [this](const std::string& chosen) {
        const std::string path = plugin::ensureExtension(chosen, {".mys"});
        if (path.empty()) return;
        // The voiceset beside the song, its extension in the same case.
        const std::string voices = path.substr(0, path.size() - 4) + (path.back() == 'S' ? ".MYV" : ".myv");
        plugin::ParamValues v{};
        for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
        auto x = std::make_shared<const plugin::NonParamState>(host_.extras());
        auto out = std::make_shared<std::optional<plugin::MaxYmExportResult>>();
        startJob([v, x, out](const std::atomic<bool>& cancel) { *out = plugin::exportMaxYm(v, *x, &cancel); },
                 [this, path, voices, out] {
                     if (!*out) return;
                     gemui::Alert::Spec spec;
                     spec.icon = gemui::AlertIcon::Stop;
                     const plugin::MaxYmExportResult& r = **out;
                     auto write = [this](const std::string& file, const std::vector<uint8_t>& bytes) {
                         return host_.writeFile(file, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
                     };
                     if (!r.value) {
                         spec.lines = {{"The song could not be exported:"}, {r.error}};
                     } else if (!write(path, ymio::writeMys(r.value->song))) {
                         spec.lines = {{"The file could not be written:"}, {path}};
                     } else if (!write(voices, ymio::writeMyv(r.value->voices))) {
                         spec.lines = {{"The file could not be written:"}, {voices}};
                     } else {
                         spec.icon = gemui::AlertIcon::Note;
                         for (const std::string& l : plugin::maxYmExportMessage(*r.value, baseName(path), baseName(voices)))
                             spec.lines.push_back({l});
                     }
                     gemui::Alert::open(desk_, std::move(spec));
                 });
    });
}

// File > Export > Song > YM-Tracker: the song named after its file.
void MainWindow::exportYmt() {
    if (extras_.seq.song.entries.empty()) {  // requireSong
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    Host::FileDialog d;
    d.title = "Export the song for YM-Tracker";
    d.patterns = "*.ymt;*.YMT";
    d.name = titledName("STYM2149.ymt");
    host_.chooseFileToSave(d, [this](const std::string& chosen) {
        const std::string path = plugin::ensureExtension(chosen, {".ymt"});
        if (path.empty()) return;
        std::string title = baseName(path);
        title = title.substr(0, title.size() - 4);
        plugin::ParamValues v{};
        for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
        auto x = std::make_shared<const plugin::NonParamState>(host_.extras());
        auto out = std::make_shared<plugin::YmtExportResult>();
        startJob([v, x, out, title](const std::atomic<bool>&) { *out = plugin::exportYmt(v, *x, title); },
                 [this, path, out] {
                     gemui::Alert::Spec spec;
                     spec.icon = gemui::AlertIcon::Stop;
                     if (!out->value) {
                         spec.lines = {{"The song could not be exported:"}, {out->error}};
                     } else {
                         const std::vector<uint8_t> bytes = ymio::writeYmt(out->value->song);
                         if (!host_.writeFile(path, {reinterpret_cast<const char*>(bytes.data()), bytes.size()})) {
                             spec.lines = {{"The file could not be written:"}, {path}};
                         } else {
                             spec.icon = gemui::AlertIcon::Note;
                             for (const std::string& l : plugin::ymtExportMessage(*out->value, baseName(path)))
                                 spec.lines.push_back({l});
                         }
                     }
                     gemui::Alert::open(desk_, std::move(spec));
                 });
    });
}

// File > Export > Song > TTrak: the module titled after its file (16 characters kept).
void MainWindow::exportTtrak() {
    if (extras_.seq.song.entries.empty()) {  // requireSong
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    Host::FileDialog d;
    d.title = "Export the song for TTrak";
    d.patterns = "*.tpm;*.TPM";
    d.name = titledName("STYM2149.TPM");
    host_.chooseFileToSave(d, [this](const std::string& chosen) {
        const std::string path = plugin::ensureExtension(chosen, {".tpm"});
        if (path.empty()) return;
        std::string title = baseName(path);
        title = title.substr(0, title.size() - 4);
        plugin::ParamValues v{};
        for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
        auto x = std::make_shared<const plugin::NonParamState>(host_.extras());
        auto out = std::make_shared<std::optional<plugin::TtrakExportResult>>();
        startJob(
            [v, x, out, title](const std::atomic<bool>& cancel) { *out = plugin::exportTtrak(v, *x, title, &cancel); },
            [this, path, out] {
                if (!*out) return;
                const plugin::TtrakExportResult& r = **out;
                gemui::Alert::Spec spec;
                spec.icon = gemui::AlertIcon::Stop;
                if (!r.value) {
                    spec.lines = {{"The song could not be exported:"}, {r.error}};
                } else {
                    const std::vector<uint8_t> bytes = ymio::writeTtrakModule(r.value->module);
                    if (!host_.writeFile(path, {reinterpret_cast<const char*>(bytes.data()), bytes.size()})) {
                        spec.lines = {{"The file could not be written:"}, {path}};
                    } else {
                        spec.icon = gemui::AlertIcon::Note;
                        for (const std::string& l : plugin::ttrakExportMessage(*r.value, baseName(path)))
                            spec.lines.push_back({l});
                    }
                }
                gemui::Alert::open(desk_, std::move(spec));
            });
    });
}

// File > Export > Song > Arkos Tracker: the Arkos Tracker 3 song titled after its file, the file's name its
// single entry in the archive; one PSG per chip, or per group of four tracks in 16 to 64 ch.
void MainWindow::exportArkos() {
    if (extras_.seq.song.entries.empty()) {  // requireSong
        showMessage("Song is empty. Add entries first.");
        return;
    }
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    Host::FileDialog d;
    d.title = "Export the song for Arkos Tracker";
    d.patterns = "*.aks;*.AKS";
    d.name = titledName("STYM2149.aks");
    host_.chooseFileToSave(d, [this](const std::string& chosen) {
        const std::string path = plugin::ensureExtension(chosen, {".aks"});
        if (path.empty()) return;
        std::string title = baseName(path);
        title = title.substr(0, title.size() - 4);
        plugin::ParamValues v{};
        for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
        auto x = std::make_shared<const plugin::NonParamState>(host_.extras());
        auto out = std::make_shared<std::optional<plugin::ArkosExportResult>>();
        startJob(
            [v, x, out, title](const std::atomic<bool>& cancel) { *out = plugin::exportArkos(v, *x, title, &cancel); },
            [this, path, out] {
                if (!*out) return;
                const plugin::ArkosExportResult& r = **out;
                gemui::Alert::Spec spec;
                spec.icon = gemui::AlertIcon::Stop;
                if (!r.value) {
                    spec.lines = {{"The song could not be exported:"}, {r.error}};
                } else {
                    const std::vector<uint8_t> bytes = ymio::writeArkos(r.value->song, baseName(path));
                    if (!host_.writeFile(path, {reinterpret_cast<const char*>(bytes.data()), bytes.size()})) {
                        spec.lines = {{"The file could not be written:"}, {path}};
                    } else {
                        spec.icon = gemui::AlertIcon::Note;
                        for (const std::string& l : plugin::arkosExportMessage(*r.value, baseName(path)))
                            spec.lines.push_back({l});
                    }
                }
                gemui::Alert::open(desk_, std::move(spec));
            });
    });
}

// Export of the recorder's take (Recorder window): the frames are already captured, so the job only builds the
// file, and it cannot be cancelled.
void MainWindow::exportTakeFile(plugin::RegisterFormat format) {
    if (exporting()) {
        showMessage("An export is already running.");
        return;
    }
    auto take = std::make_shared<const plugin::RegisterTake>(host_.recordedTake());
    if (take->empty()) return;
    Host::FileDialog d;
    d.title = exportTitle(format, true);
    d.patterns = filePatterns(format);
    d.name = titledName(plugin::registerFileName(format, true), "-take");
    host_.chooseFileToSave(d, [this, format, take](const std::string& chosen) {
        const std::string path = withExtension(chosen, format);
        if (path.empty()) return;
        plugin::ParamValues v{};
        for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
        auto x = std::make_shared<const plugin::NonParamState>(host_.extras());
        auto out = std::make_shared<std::optional<plugin::RegisterFile>>();
        plugin::RegisterFileOptions o;
        o.name = baseName(path);
        o.dosTime = dosNow();
        o.cpuLoad = true;  // the 68000 load estimated and shown
        startJob([v, x, out, format, o, take](const std::atomic<bool>&) {
                     *out = plugin::exportTake(format, *take, v, *x, o);
                 },
                 [this, path, out, format] {
                     if (*out) finishRegisters(format, path, **out);
                 });
    });
}

// End of a register export, on the message thread: the file is written whole, then the alert gives its frames and
// duration, and lists under "Not as heard" what the format does not render.
void MainWindow::finishRegisters(plugin::RegisterFormat format, const std::string& path, const plugin::RegisterFile& f) {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    if (!f.error.empty()) {
        spec.lines = {{"The file could not be exported:"}, {f.error}};
    } else if (!host_.writeFile(path, {reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size()})) {
        spec.lines = {{"The file could not be written:"}, {path}};
    } else {
        spec.icon = gemui::AlertIcon::Note;
        spec.lines = {{std::string(formatName(format)) + " exported"}, {""}, {baseName(path)},
                      {std::to_string(f.frames) + (f.frames == 1 ? " frame at " : " frames at ") +
                       std::to_string(f.frameHz) + " Hz, " + duration(f.seconds()) + "."}};
        if (f.truncated) spec.lines.push_back({"The song was longer than one hour and has been cut."});
        if (!f.flags.empty())  // the FLAG letters written
            spec.lines.push_back({"Flags (FLAG): " + f.flags, 12});
        if (!f.seconds68.empty()) {  // the SCTI of each track, from its SCFR
            std::string t;
            for (size_t i = 0; i < f.seconds68.size(); ++i)
                t += (i ? ", " : "") + std::to_string(i + 1) + ": " + std::to_string(f.seconds68[i]) + " s";
            spec.lines.push_back({"Time (SCTI): " + t, 12});
        }
        if (!f.load.empty()) {  // the 68000 load of the SNDH or SC68
            spec.lines.push_back({""});
            for (const std::string& n : f.load) spec.lines.push_back({n});
        }
        if (!f.notes.empty()) {
            spec.lines.push_back({""});
            spec.lines.push_back({"Not as heard:"});
            for (const std::string& n : f.notes) spec.lines.push_back({"• " + n});
        }
    }
    gemui::Alert::open(desk_, std::move(spec));
}

// Patch library written (Export of the Patches window, JSON): always the dialogue, on the library file last exported,
// ".json" added if it is missing.
void MainWindow::savePatchLibrary(std::string text) {
    Host::FileDialog d;
    d.title = "Export the patch library";
    d.patterns = "*.json";
    d.path = host_.session().patchFile;
    d.name = std::string(plugin::kPatchLibraryFileName);
    host_.chooseFileToSave(d, [this, text = std::move(text)](const std::string& path) {
        const std::string file = plugin::ensureJson(path);  // ".json" added when missing (the prototype's ensureJson)
        if (!file.empty() && writeFile(file, text)) host_.session().patchFile = file;
    });
}

bool MainWindow::writeFile(const std::string& path, std::string_view bytes) {
    if (host_.writeFile(path, bytes)) return true;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Stop;
    spec.lines = {{"The file could not be written:"}, {path}};
    gemui::Alert::open(desk_, std::move(spec));
    return false;
}

// File > Load: the binary file of that kind (.stym, .stympat, .stymsng, .stymkit). No JSON file is read: STYM2149
// has not been released, so none was written by it (Indus, 29/10/2026 14:20).
void MainWindow::loadFile(FileKind kind) {
    Host::FileDialog d;
    d.title = "Load " + std::string(kindName(kind));
    d.patterns = "*" + std::string(plugin::nativeExtension(kind));
    d.path = host_.session().files[size_t(kind)];
    host_.chooseFileToOpen(d, [this, kind](const std::string& path) { loadPath(path, kind); });
}

// A binary file read and put in place (File > Load, or a file opened by the system); `kind`: the kind
// expected, any kind when it is empty.
void MainWindow::loadPath(const std::string& path, std::optional<FileKind> want, bool inTab) {
    const FileKind kind = want.value_or(FileKind::Project);
    {
        const std::optional<std::string> bytes = host_.readFile(path, kMaxFileBytes);
        if (!bytes) {
            showMessage(readError(kind));
            return;
        }
        // On the heap: a NativeRead holds a whole project, over 200 KB.
        const std::unique_ptr<plugin::NativeRead> heap = plugin::readNativeFileOnHeap(*bytes);
        const plugin::NativeRead& r = *heap;
        if (!r.ok) {
            if (r.newer) {
                gemui::Alert::Spec spec;
                spec.icon = gemui::AlertIcon::Stop;
                spec.lines = {{"This file comes from a newer STYM2149."}, {"It cannot be read by this version."}};
                gemui::Alert::open(desk_, std::move(spec));
            } else {
                showMessage(readError(kind));
            }
            return;
        }
        if (want && r.kind != kind) {  // a file of another kind: said, nothing changed
            gemui::Alert::Spec spec;
            spec.icon = gemui::AlertIcon::Stop;
            spec.lines = {{std::string(readError(kind))}, {kHolds[size_t(r.kind)]}};
            gemui::Alert::open(desk_, std::move(spec));
            return;
        }
        if (inTab && r.kind == FileKind::Project) newTab();  // once read (R15): no empty tab for a bad file
        putFile(r);
        // File > Save then writes the file loaded, not the one saved before it (bug review 26/11/2026, 45).
        host_.session().files[size_t(r.kind)] = path;
        // Its length kept (review, O2): saved again unchanged, the file gets it at once, nothing measured.
        if (r.length && (r.kind == FileKind::Project || r.kind == FileKind::Song)) {
            plugin::ParamValues v{};
            for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
            if (plugin::lengthFits(*r.length, v)) {
                auto done = std::make_unique<LengthSave>();
                done->kind = r.kind;
                done->path = path;
                done->plain = bytesToSave(r.kind, v);
                done->length = r.length;
                lengthDone_ = std::move(done);
            }
        }
        if (r.kind == FileKind::Project) {  // the tab of the project takes the file's name
            projectTitle_ = path;
            layoutProjectIcons();
        }
    }
}

// Files given to the application by the system: its command line, a double click on a file associated with
// it, a file opened from the Finder. A file of STYM2149 (.stym, .stympat, .stymsng, .stymkit) is loaded as by File >
// Load; the others are dropped on the window (tunes to the Player view's playlist, a MIDI file imported).
bool MainWindow::openArguments(const std::vector<std::string>& paths) {
    std::vector<std::string> rest;
    bool any = false;
    for (const std::string& p : paths) {
        if (p.empty()) continue;
        const size_t dot = p.find_last_of('.');
        std::string ext = dot == std::string::npos ? std::string() : p.substr(dot);
        for (char& c : ext) c = char(std::tolower(uint8_t(c)));
        bool native = false;
        for (const FileKind k : {FileKind::Project, FileKind::Preset, FileKind::Pattern, FileKind::Song, FileKind::Kit})
            native = native || ext == plugin::nativeExtension(k);
        if (native && !any && !player()) {
            any = true;
            argumentsOpened_ = true;  // the recovery, answered later, then opens in a tab
            // A project given while the shown one has work in it (a second start, a double click on a .stym): in a
            // new tab, as a demo song; with no tab left (or in a plugin), asked first, as New (review 22/11/2026,
            // R15).
            bool tab = false;
            if (ext == plugin::nativeExtension(FileKind::Project) && projectEdited()) {
                if (host_.standalone() && projectCount() < kMaxProjects) {
                    tab = true;
                } else {
                    gemui::Alert::Spec spec;
                    spec.icon = gemui::AlertIcon::Stop;
                    spec.lines = {{"Load the project?"}, {p}, {"Unsaved work will be lost."}};
                    spec.confirmButtons();  // the safest choice
                    gemui::Alert::open(desk_, std::move(spec), [this, p](int button, const std::string&) {
                        if (button == gemui::Alert::kConfirmOk) loadPath(p, std::nullopt);
                    });
                    continue;
                }
            }
            loadPath(p, std::nullopt, tab);
        } else {
            rest.push_back(p);
        }
    }
    if (!rest.empty()) any = dropFiles(rest) || any;
    return any;
}

// Save (ask false) rewrites the file remembered in the session for this kind without a dialogue; Save as, or a first
// Save, asks where. The file is made now, before the dialogue, so it is what was on screen when the entry was picked
// (binary format; its extension added if it is missing).
void MainWindow::saveFile(FileKind kind, bool ask, std::function<void()> saved) {
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
    plugin::PresetExtras preset;
    if (kind == FileKind::Preset) {  // the preferences of Settings and the three libraries
        for (const std::string& key : SettingsWindow::presetKeys()) {
            std::string value = host_.preference(key, "");
            if (!value.empty()) preset.prefs.emplace_back(key, std::move(value));
        }
        preset.patches = host_.patchLibrary();
        preset.digidrums = host_.digidrumLibrary();
        preset.dma = host_.dmaLibrary();
    }
    std::unique_ptr<plugin::NonParamState> withSetup = savedExtras(kind);
    const plugin::NonParamState& x = withSetup ? *withSetup : host_.extras();
    std::vector<uint8_t> plain;
    const std::vector<uint8_t> bytes = savedBytes(kind, v, x, preset, &plain);
    std::string data(bytes.begin(), bytes.end());
    // Written without its length (a project or a Song not measured yet): measured afterwards.
    std::shared_ptr<LengthSave> later;
    if (!plain.empty()) {
        later = std::make_shared<LengthSave>();
        later->kind = kind;
        later->plain = std::move(plain);
        later->values = v;
        later->extras = std::make_unique<plugin::NonParamState>(x);
    }
    const auto measure = [this, later](const std::string& file) {
        if (!later) return;
        auto s = std::make_unique<LengthSave>(std::move(*later));
        s->path = file;
        measureSaved(std::move(s));
    };
    const std::string known = host_.session().files[size_t(kind)];
    if (!ask && !known.empty()) {
        if (writeFile(known, data)) {
            measure(known);
            if (saved) saved();
        }
        return;
    }
    Host::FileDialog d;
    d.title = "Save " + std::string(kindName(kind)) + " as";
    d.patterns = "*" + std::string(plugin::nativeExtension(kind));
    d.path = known;
    // A project or a Song under the song's title; the other kinds as before.
    d.name = kind == plugin::FileKind::Project || kind == plugin::FileKind::Song ? titledName(plugin::nativeFileName(kind))
                                                                                 : plugin::nativeFileName(kind);
    host_.chooseFileToSave(d, [this, kind, data = std::move(data), saved, measure](const std::string& path) {
        const std::string file = plugin::ensureExtension(path, {plugin::nativeExtension(kind)});
        if (!file.empty() && writeFile(file, data)) {
            host_.session().files[size_t(kind)] = file;
            measure(file);
            if (kind == FileKind::Project) {
                projectTitle_ = file;
                layoutProjectIcons();
            }
            if (saved) saved();
        }
    });
}

// A project with its controllers' ports and roles; null: the other kinds, the state as it is.
std::unique_ptr<plugin::NonParamState> MainWindow::savedExtras(FileKind kind) const {
    if (kind != FileKind::Project) return nullptr;
    auto x = std::make_unique<plugin::NonParamState>(host_.extras());
    x->controllers = controllerSetup();
    return x;
}

// The file a Save of a project or a Song would write now, without its length (review, O2).
std::vector<uint8_t> MainWindow::bytesToSave(FileKind kind, const plugin::ParamValues& v) const {
    const std::unique_ptr<plugin::NonParamState> x = savedExtras(kind);
    return plugin::encodeNativeFile(kind, v, x ? *x : host_.extras());
}

// The bytes of a saved file: a project or a Song with the length of its pass when the last one measured held
// the same; otherwise without, `plain` given those bytes for measureSaved (empty: nothing to measure).
std::vector<uint8_t> MainWindow::savedBytes(FileKind kind, const plugin::ParamValues& v, const plugin::NonParamState& x,
                                            const plugin::PresetExtras& preset, std::vector<uint8_t>* plain) {
    std::vector<uint8_t> bytes = plugin::encodeNativeFile(kind, v, x, preset);
    if (kind != FileKind::Project && kind != FileKind::Song) return bytes;
    if (lengthDone_ && lengthDone_->kind == kind && lengthDone_->plain == bytes) {
        if (!lengthDone_->length) return bytes;  // too long to measure (kOfflineMaxSeconds): saved without
        return plugin::encodeNativeFile(kind, v, x, preset, &*lengthDone_->length);
    }
    if (plain) *plain = bytes;
    return bytes;
}

// A project or a Song just saved without its length: measured on a worker as the Players play it (its Song,
// or its pattern without one), then the file written again with it if it still holds what was saved. One at a time,
// the others queued; a later Save of the same file cancels the measure of that file and takes its place.
void MainWindow::measureSaved(std::unique_ptr<LengthSave> s) {
    if (s) {
        std::erase_if(lengthQueue_, [&](const std::unique_ptr<LengthSave>& q) { return q->path == s->path; });
        if (lengthNow_ && lengthNow_->path == s->path) lengthJob_.cancel();
        lengthQueue_.push_back(std::move(s));
    }
    if (lengthJob_.running() || lengthQueue_.empty()) return;
    lengthNow_ = std::shared_ptr<LengthSave>(std::move(lengthQueue_.front()));
    lengthQueue_.pop_front();
    std::shared_ptr<LengthSave> job = lengthNow_;
    lengthJob_.start(
        [job](const std::atomic<bool>& cancel) {
            // As TunePlayback::playProject gives it to the Player: its first bank of patterns in view.
            const auto x = std::make_unique<plugin::NonParamState>(*job->extras);
            x->seq.viewBank = 0;
            job->length = plugin::measureProject(job->values, *x, !x->seq.song.entries.empty(), cancel);
            job->cancelled = cancel.load(std::memory_order_relaxed);
        },
        [this, job] {
            lengthNow_.reset();
            if (!job->cancelled) {  // too long to measure: kept as such, saved without at the next Save
                const std::optional<std::string> now = host_.readFile(job->path, job->plain.size() + 1);
                if (job->length && now && now->size() == job->plain.size() &&
                    std::memcmp(now->data(), job->plain.data(), now->size()) == 0) {
                    const std::vector<uint8_t> bytes =
                        plugin::encodeNativeFile(job->kind, job->values, *job->extras, {}, &*job->length);
                    host_.writeFile(job->path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                }
                job->extras.reset();
                lengthDone_ = std::make_unique<LengthSave>(std::move(*job));
            }
            measureSaved(nullptr);  // the next one queued
        });
}

// The application quits or the plugin closes (Indus, 27/12/2026 12:02, « dans la mesure du possible, attendre
// la fin de la mesure »): the measures of the files just saved run to their end, and the files get their length, all
// within kLengthWaitMs (a pass measured about a hundred times faster than it plays: ten minutes of music in about 6 s);
// past it, the worker is cancelled and the files left stay without (the Players measure them).
void MainWindow::finishLengths() {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kLengthWaitMs);
    while (lengthJob_.running()) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now());
        if (left.count() <= 0) break;
        lengthJob_.finish(int(left.count()));  // its `done` writes the file, then starts the next one queued
    }
    lengthQueue_.clear();
}

// Automatic saves (Indus, 18/11/2026 14:09): every few minutes (Settings > Autosave: Off, 1, 2, 5 by default
// or 10 minutes), the project written to the standalone application's Autosave folder, one file per copy of the
// application, when it changed since the last one. A session that did not close normally (a crash, the power
// cut) leaves its mark: at the next start, an alert offers to load the project saved last.
// Then (review 22/11/2026, R66, the owner's choice): one file per project tab, "Autosave.stym" for the first, then
// "Autosave tab 2.stym"..., their number kept in the preference autosaveTabs; the recovery offers each of them, in a
// tab each. The Player view neither marks the session nor offers the recovery: the mark is left as it was, and the
// recovery is offered once the view is left, or at the next start.
std::string MainWindow::autosavePath(int tab) const {
    const std::string dir = host_.autosaveFolder();
    if (dir.empty()) return {};
    const int copy = host_.copyNumber();
    return dir + "/Autosave" + (copy > 1 ? " " + std::to_string(copy) : std::string()) +
           (tab > 0 ? " tab " + std::to_string(tab + 1) : std::string()) +
           std::string(plugin::nativeExtension(FileKind::Project));
}

std::string MainWindow::autosaveCleanKey() const {
    const int copy = host_.copyNumber();
    return copy > 1 ? "autosaveClean" + std::to_string(copy) : std::string("autosaveClean");
}

std::string MainWindow::autosaveTabsKey() const {
    const int copy = host_.copyNumber();
    return copy > 1 ? "autosaveTabs" + std::to_string(copy) : std::string("autosaveTabs");
}

void MainWindow::tickAutosave(double nowMs) {
    const std::string path = autosavePath();
    if (path.empty()) return;
    if (!autosaveStarted_ && !player()) {
        autosaveStarted_ = true;
        const bool crashed = host_.preference(autosaveCleanKey(), "1") == "0";
        host_.setPreference(autosaveCleanKey(), "0");  // this session: "1" again when it closes normally
        // The files of the tabs last saved (one when the preference is missing: written before R66).
        std::vector<std::string> files;
        // 0: the session that crashed wrote none, the files there are an older session's (bug review 26/11/2026, 75).
        const int tabs = std::clamp(std::atoi(host_.preference(autosaveTabsKey(), "1").c_str()), 0, kMaxProjects);
        if (crashed)
            for (int k = 0; k < tabs; ++k)
                if (host_.fileExists(autosavePath(k))) files.push_back(autosavePath(k));
        host_.setPreference(autosaveTabsKey(), "0");  // none of this session yet: its first autosave sets it
        if (!files.empty()) {
            gemui::Alert::Spec spec;
            spec.icon = gemui::AlertIcon::Question;
            spec.lines = {{"STYM2149 did not close normally."},
                          {files.size() > 1 ? "Load the projects saved automatically?"
                                            : "Load the project saved automatically?"}};
            spec.confirmButtons("Load");
            // (review items 8 and 18): no automatic save while the question waits (the first one, its bytes
            // never written yet, would put the new project in the file offered); a project opened meanwhile (a file
            // given on the command line: openArguments runs after this first tick) stays, the recovered one opening in
            // a new tab.
            recoveryPending_ = true;
            gemui::Alert::open(desk_, std::move(spec), [this, files](int button, const std::string&) {
                recoveryPending_ = false;
                if (button != gemui::Alert::kConfirmOk) return;
                for (size_t k = 0; k < files.size(); ++k) {
                    // The first in the project shown (unless a file was opened meanwhile), the others in tabs.
                    if (k > 0 || argumentsOpened_) {
                        if (!host_.standalone() || projectCount() >= kMaxProjects) {
                            if (k > 0) break;
                        } else {
                            newTab();
                        }
                    }
                    loadPath(files[k], FileKind::Project);
                    projectTitle_.clear();  // a copy: Save asks where to write it
                    host_.session().files[size_t(FileKind::Project)].clear();
                }
                layoutProjectIcons();
            });
        }
    }
    if (recoveryPending_) return;  // the files offered are kept until the answer
    const int minutes = std::atoi(host_.preference("autosave", "5").c_str());
    if (minutes <= 0 || player() || !autosaveStarted_) {
        autosaveNext_ = -1;
        return;
    }
    if (autosaveNext_ < 0 || autosaveNext_ > nowMs + minutes * 60000.0) autosaveNext_ = nowMs + minutes * 60000.0;
    if (nowMs < autosaveNext_) return;
    autosaveNext_ = nowMs + minutes * 60000.0;
    plugin::ParamValues v{};
    for (int i = 0; i < plugin::kParamCount; ++i) v[size_t(i)] = host_.param(i);
    const uint64_t version = host_.extrasVersion();
    const int count = projectCount();
    // Nothing changed since: the tabs waiting do not change, only the shown one, and the version moves at a
    // tab switch.
    if (version == autosaveVersion_ && v == autosaveValues_ && count == int(autosaveHashes_.size())) return;
    autosaveHashes_.resize(size_t(count), 0);
    for (int k = 0; k < count; ++k) {
        const bool shown = projects_.empty() || k == projectIndex_;
        const std::vector<uint8_t> bytes =
            shown ? plugin::encodeNativeFile(FileKind::Project, v, host_.extras())
                  : plugin::encodeNativeFile(FileKind::Project, projects_[size_t(k)].values, projects_[size_t(k)].extras);
        const std::string data(bytes.begin(), bytes.end());
        const size_t h = std::hash<std::string>{}(data);
        if (h == autosaveHashes_[size_t(k)]) continue;
        if (!host_.writeFile(autosavePath(k), data)) {
            autosaveHashes_.clear();  // all checked again at the next one
            return;
        }
        autosaveHashes_[size_t(k)] = h;
    }
    host_.setPreference(autosaveTabsKey(), std::to_string(count));
    autosaveValues_ = v;
    autosaveVersion_ = version;
}

// File > Configuration > Load: a configuration file (.stymcfg), or a project file, which holds the same state
// without the recorder's take; the whole state replaced as at the start of the application (no undo step, like a
// project loaded), then kept as this copy's configuration, reopened at its next start.
void MainWindow::loadConfiguration() {
    Host::FileDialog d;
    d.title = "Load configuration";
    d.patterns = std::string("*") + kConfigExtension + ";*" + std::string(plugin::nativeExtension(FileKind::Project));
    d.path = host_.configurationFile();
    host_.chooseFileToOpen(d, [this](const std::string& path) {
        const std::optional<std::string> bytes = host_.readFile(path, kMaxFileBytes);
        // On the heap: a NativeRead holds a whole project, over 200 KB.
        const std::unique_ptr<plugin::NativeRead> heap =
            bytes ? plugin::readNativeFileOnHeap(*bytes) : std::make_unique<plugin::NativeRead>();
        const plugin::NativeRead& r = *heap;
        if (!r.ok || r.kind != FileKind::Project) {
            gemui::Alert::Spec spec;
            spec.icon = gemui::AlertIcon::Stop;
            if (r.newer)
                spec.lines = {{"This file comes from a newer STYM2149."}, {"It cannot be read by this version."}};
            else if (r.ok)  // a pattern, a Song or a kit
                spec.lines = {{"Configuration read error."}, {kHolds[size_t(r.kind)]}};
            else
                spec.lines = {{"Configuration read error."}};
            gemui::Alert::open(desk_, std::move(spec));
            return;
        }
        panic();
        if (const std::string error = host_.loadConfiguration(*bytes); !error.empty()) {
            showMessage("Configuration read error.");
            return;
        }
        for (int i = 0; i < plugin::kParamCount; ++i) values_[size_t(i)] = host_.param(i);
        pullExtras();
        host_.session().undo.clear();  // the old project's steps would write into this one (review 26/11, 47)
        projectReplaced();
        host_.keepConfiguration(path, *bytes);
    });
}

// File > Configuration > Save and Save as: the state as the application keeps it, written now, before the
// dialogue; Save rewrites this copy's configuration file without a dialogue once there is one. The file written
// becomes the configuration reopened at the next start.
void MainWindow::saveConfiguration(bool ask) {
    std::string data = host_.configuration();
    if (data.empty()) return;
    const std::string known = host_.configurationFile();
    if (!ask && !known.empty()) {
        if (writeFile(known, data)) host_.keepConfiguration(known, data);
        return;
    }
    Host::FileDialog d;
    d.title = "Save configuration as";
    d.patterns = std::string("*") + kConfigExtension;
    d.path = known;
    d.name = std::string("stym2149") + kConfigExtension;
    host_.chooseFileToSave(d, [this, data = std::move(data)](const std::string& path) {
        const std::string file = plugin::ensureExtension(path, {kConfigExtension});
        if (!file.empty() && writeFile(file, data)) host_.keepConfiguration(file, data);
    });
}

// A binary file read, put in place: a project replaces the whole project (no undo step, like loadPresetObj of
// the prototype); a pattern replaces the current pattern; a Song file replaces the Song, the Song mode and the patterns
// it carries (applySongFile); a kit file replaces the Chipdrum kit. Each of the last three takes an undo step.
void MainWindow::putFile(const plugin::NativeRead& r) {
    switch (r.kind) {
    case FileKind::Project:
        panic();
        host_.loadProject(r.values, r.extras);
        // The undo history goes with the old project, as with New and a demo song: its steps would write the old
        // project's patterns, tracks and slots into this one (review 22/11/2026, R15). projectReplaced forgets the
        // snapshots of the windows with OK and Cancel.
        host_.session().undo.clear();
        for (int i = 0; i < plugin::kParamCount; ++i) values_[size_t(i)] = host_.param(i);
        pullExtras();
        projectReplaced();  // File > Load, a file given by the system, the recovery's Load
        return;
    case FileKind::Pattern:
        seq_.pushUndo();
        seq_.edit([&r](plugin::NonParamState& s) {
            s.seq.cur() = r.pattern;
            ymseq::StepFxSource src{&r.stepFx, &r.stepMaster, &r.pitchBank};  // its cells' effects and tables, added
            ymseq::adoptStepFx(s.seq, s.seq.cur(), src);
        });
        return;
    case FileKind::Song: {
        // Its patterns and every Song replace the project's (choice D): undone together.
        UndoEntry probe;
        probe.kind = UndoEntry::Kind::Grid;
        host_.session().undo.push(undoEntryLike(probe));
        seq_.edit([&r](plugin::NonParamState& s) {
            bool on = s.global.songMode;
            plugin::applySongFile(r.song, s.seq, on);
            s.global.songMode = on;
            if (r.song.hasTags) s.tags = r.song.tags;  // its title, composer...
        });
        return;
    }
    case FileKind::Kit: {
        UndoEntry e;  // pushKitUndo (the prototype took none)
        e.kind = UndoEntry::Kind::Kit;
        host_.session().undo.push(undoEntryLike(e));
        host_.editExtras([&r](plugin::NonParamState& s) { s.kit = r.kit; });
        pullExtras();
        return;
    }
    case FileKind::Patches: return;  // Patches window
    case FileKind::Preset: {
        // A Preset (Indus, 26/11/2026 10:07): the sounds, the banks and Settings put in place, the music of
        // the project kept (its patterns, Song, curves, Session and tags), and the voice mode too: a preset changes the
        // sound, not the layout of the tracks (PROPOSED). No undo step, as for a project. The free tempo is the
        // music's too: the project's kept (review of 26/11/2026).
        panic();
        const auto heap = std::make_unique<plugin::NonParamState>(r.extras);  // not on the stack (46)
        plugin::NonParamState& x = *heap;
        plugin::applyPreset(host_.extras(), x);
        plugin::ParamValues v = r.values;
        for (const plugin::Global g : {plugin::Global::VoiceMode, plugin::Global::FreeTempo}) {
            const size_t i = size_t(plugin::paramIndex(g));
            v[i] = host_.param(int(i));
        }
        host_.loadProject(v, x);
        const std::string stTable = host_.preference("playerStTable", kStTableIds[0]);
        // Only the settings a Preset carries (a file could hold any key, review of 26/11/2026); those it does
        // not hold were at their default when it was saved: back to it.
        for (const std::string& key : SettingsWindow::presetKeys()) {
            const auto it = std::find_if(r.preset.prefs.begin(), r.preset.prefs.end(),
                                         [&key](const auto& kv) { return kv.first == key; });
            if (it != r.preset.prefs.end()) host_.setPreference(key, it->second);
            else host_.removePreference(key);
        }
        // Another ST table: a module the player holds plays again with it, as Settings does it (R3).
        if (host_.preference("playerStTable", kStTableIds[0]) != stTable) replayModule();
        if (!r.preset.patches.empty()) host_.setPatchLibrary(r.preset.patches);
        if (!r.preset.digidrums.empty()) host_.setDigidrumLibrary(r.preset.digidrums);
        if (!r.preset.dma.empty()) host_.setDmaLibrary(r.preset.dma);
        host_.session().undo.clear();
        for (int i = 0; i < plugin::kParamCount; ++i) values_[size_t(i)] = host_.param(i);
        pullExtras();
        projectReplaced();
        refresh();
        return;
    }
    }
}

// ------------------------------------------------------------------------------------------ To Studio
// The Player view's To Studio (Indus, 27/11/2026 18:37): the title played comes from session().playFile when the
// player's name line starts with that file's name (a tune: the name itself; a project or a module: "name  -  XM"...);
// a demo song or the Information box's music has no file. Every format the Player plays has its import.

bool MainWindow::playedImportable(const Host::YmPlayer& y) const {
    if (exporting()) return false;
    const std::string& path = host_.session().playFile;
    if (!y.loaded || path.empty()) return false;
    const std::string name = baseName(path);
    return y.file.compare(0, name.size(), name) == 0;
}

void MainWindow::importPlayed() {
    const Host::YmPlayer y = host_.ymPlayer();
    if (!playedImportable(y)) return;
    const std::string path = host_.session().playFile;
    const int subsong = std::max(1, y.subsong);
    // fresh: into a new project tab, made once the file is read. The title played goes on playing and the
    // Player view stays (Indus, 19/12/2026 08:22): the import is done in the Studio's project behind it, its
    // boxes over the Player view; a project tab or a STYM2149 file brings its own view, the Player's put back.
    auto run = [this, path, subsong](bool fresh) {
        const std::optional<std::string> bytes = host_.readFile(path, kMaxFileBytes);
        if (!bytes) {
            showMessage("The file could not be read.");
            return;
        }
        if (fresh) newTab();
        if (!player()) chooseView(plugin::kViewPlayer);
        if (plugin::isNativeFile(*bytes)) {
            loadPath(path, std::nullopt);
            if (!player()) chooseView(plugin::kViewPlayer);
            return;
        }
        // A YM dump, an SNDH, an SC68, a PT3 or a VGM: File > Import > SNDH / SC68 / YM file, at the subsong played
        // (its box not asked: its Listen would take the YM Player); the rest is a tracker's.
        const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size());
        if (plugin::loadYmTune(data, baseName(path)).tune) loadRegisterBytes(*bytes, baseName(path), subsong, true);
        else loadTrackerBytes(*bytes, path);
    };
    if (!projectEdited(true)) return run(false);
    // The project of the Studio has changes: New project (the default: the import in a new tab, the project kept,
    // Indus 18/12/2026 15:56), Save (then the import), Don't save, or Cancel (Escape). New project is greyed
    // in a plugin (a single project) and with 16 projects open.
    constexpr int kCancel = 0, kDontSave = 1, kSave = 2, kNew = 3;
    const char* why = !host_.standalone()            ? "The plugin holds a single project"
                      : projectCount() >= kMaxProjects ? "16 projects open at most"
                                                       : nullptr;
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Import \"" + baseName(path) + "\" into the Studio?"},
                  {"The project of the Studio has changes."},
                  {"Save it first, or import into a new project?"}};
    spec.buttons = {"Cancel", "Don't save", "Save", "New project"};
    spec.defaultButton = kCancel;  // Indus, 23/12/2026 17:17: Cancel the default, Enter imports nothing
    spec.escapeButton = kCancel;
    gemui::Alert& box = gemui::Alert::open(desk_, std::move(spec), [this, run](int button, const std::vector<int>&) {
        if (button == kSave) saveFile(FileKind::Project, false, [run] { run(false); });
        else if (button == kDontSave) run(false);
        else if (button == kNew) run(true);
    });
    if (why) {
        box.setButtonEnabled(kNew, false);
        box.setButtonTip(kNew, why);
    }
}

}  // namespace stym::pluginui
