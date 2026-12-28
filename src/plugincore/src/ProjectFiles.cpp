// STYM2149 — plugincore: binary files of the File menu (preset, pattern, Song, kit) and the naming rules of the
// Patches library
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "plugincore/ProjectFiles.h"

#include <cctype>
#include <memory>
#include <vector>

#include "plugincore/Json.h"
#include "plugincore/Mapping.h"

namespace stym::plugin {

using json::Value;

std::string ensureExtension(std::string_view name, std::initializer_list<std::string_view> extensions) {
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.remove_prefix(1);
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.remove_suffix(1);
    if (name.empty()) return {};
    std::string n(name);
    for (std::string_view e : extensions) {
        if (n.size() < e.size()) continue;
        std::string tail = n.substr(n.size() - e.size());
        for (char& c : tail) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (tail == e) return n;
    }
    return extensions.size() ? n + std::string(*extensions.begin()) : n;
}

std::string ensureJson(std::string_view name) { return ensureExtension(name, {".json"}); }

void markStymFile(Value& doc) {
    Value stym = Value::object();
    stym.set("v", Value(kStymFileVersion));
    doc.set("stym", std::move(stym));
}

bool newerStymFile(const Value& doc) noexcept {
    const Value* stym = doc.isObject() ? doc.find("stym") : nullptr;
    if (!stym || !stym->isObject()) return false;
    const Value* v = stym->find("v");
    return v && !v->isNull() && v->number(0) > kStymFileVersion;
}

void applySongFile(const SongFile& f, ymseq::Project& p, bool& songOn) {
    p.setSongs(f.songs, f.current);
    songOn = f.songOn;
    if (!f.hasPatterns) return;
    const int steps = p.steps();
    // The effects of the FX and SND cells and the pitch tables of the Mxx, added.
    ymseq::StepFxSource src{&f.stepFx, &f.stepMaster, &f.pitchBank};
    for (int i = 0; i < ymseq::kPatterns; ++i) {
        const std::optional<ymseq::Pattern>& pat = f.patterns[size_t(i)];
        p.patterns[size_t(i)] = pat ? *pat : ymseq::Pattern{};
        p.used.set(size_t(i), pat.has_value());
        if (pat) ymseq::adoptStepFx(p, p.patterns[size_t(i)], src);
    }
    // loadPattern(PATS[curPat] || emptyPattern()): a missing pattern becomes empty, of the current length.
    if (!f.patterns[size_t(p.current)]) p.cur().steps = steps;
    p.used.set(size_t(p.current));
    // A pending switch to a pattern that no longer exists is dropped.
    if (p.pending >= 0 && !p.used[size_t(p.pending)]) p.pending = -1;
}

namespace {

// Kind written in the header flags of a native file (State.h), so that a pattern file is never read as a project.
StateKind stateKind(FileKind k) noexcept {
    switch (k) {
    case FileKind::Preset: return StateKind::Preset;
    case FileKind::Pattern: return StateKind::Pattern;
    case FileKind::Song: return StateKind::Song;
    case FileKind::Kit: return StateKind::Kit;
    case FileKind::Project:
    case FileKind::Patches: break;
    }
    return StateKind::State;
}

}  // namespace

std::string_view nativeExtension(FileKind k) noexcept {
    switch (k) {
    case FileKind::Preset: return ".stympre";
    case FileKind::Pattern: return ".stympat";
    case FileKind::Song: return ".stymsng";
    case FileKind::Kit: return ".stymkit";
    case FileKind::Project:
    case FileKind::Patches: break;
    }
    return ".stym";
}

std::string nativeFileName(FileKind k) { return "stym2149" + std::string(nativeExtension(k)); }

std::vector<uint8_t> encodeNativeFile(FileKind k, const ParamValues& values, const NonParamState& extras,
                                      const PresetExtras& preset, const ProjectLength* length) {
    PluginState st;
    if (length && (k == FileKind::Project || k == FileKind::Song)) st.length = *length;
    switch (k) {
    case FileKind::Preset:  // the sounds and the banks, without the music; the settings and libraries
        st.values = values;
        st.extras = extras;
        st.extras.seq = ymseq::Project{};
        st.extras.tags = TuneTags{};
        st.preset = preset;
        break;
    case FileKind::Project:
    case FileKind::Patches:
        st.values = values;
        st.extras = extras;
        break;
    case FileKind::Pattern:  // the current pattern alone, as pattern 0, with the effects of its cells
        st.extras.seq.patterns[0] = extras.seq.cur();
        st.extras.seq.stepFx = extras.seq.stepFx;
        st.extras.seq.stepMaster = extras.seq.stepMaster;
        st.extras.seq.pitchBank = extras.seq.pitchBank;  // and the pitch tables of its Mxx
        st.extras.seq.used.reset();
        st.extras.seq.used.set(0);
        break;
    case FileKind::Song:  // every Song with its name and its curves (choice D), and the project's tags
        st.extras.global = extras.global;
        st.extras.seq = extras.seq;
        st.extras.tags = extras.tags;
        break;
    case FileKind::Kit: st.extras.kit = extras.kit; break;
    }
    return encodeState(st, stateKind(k), false);
}

bool isNativeFile(std::string_view bytes) noexcept { return bytes.substr(0, 4) == "STYM"; }

namespace {

// Filled in place: a NativeRead holds a whole project (over 200 KB), so readNativeFileOnHeap never puts it on the
// stack (kept only the decoded state off it).
void readInto(NativeRead& r, std::string_view bytes) {
    // On the heap: a decoded state is over 200 KB, too much for the stack of a host's thread with its callers'
    // frames, filled in place.
    const std::unique_ptr<DecodeResult> decoded =
        decodeStateOnHeap({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
    DecodeResult& d = *decoded;
    if (!d.ok) {
        r.newer = d.version > kStateVersion;
        return;
    }
    r.ok = true;
    if (d.kind == StateKind::State || d.kind == StateKind::Song) r.length = std::move(d.state.length);
    NonParamState& x = d.state.extras;
    switch (d.kind) {
    case StateKind::State:
        r.kind = FileKind::Project;
        r.values = d.state.values;
        r.extras = std::move(x);
        break;
    case StateKind::Pattern:
        r.kind = FileKind::Pattern;
        r.pattern = x.seq.patterns[0];
        r.stepFx = std::move(x.seq.stepFx);  // effects of the FX and SND cells
        r.stepMaster = std::move(x.seq.stepMaster);
        r.pitchBank = std::move(x.seq.pitchBank);
        break;
    case StateKind::Song:
        r.kind = FileKind::Song;
        r.song.songs = x.seq.allSongs();
        r.song.current = x.seq.songIndex;
        r.song.songOn = x.global.songMode;
        r.song.tags = x.tags;
        r.song.hasTags = !(x.tags == TuneTags{});
        r.song.hasPatterns = true;
        for (int i = 0; i < ymseq::kPatterns; ++i)
            if (x.seq.used[size_t(i)]) r.song.patterns[size_t(i)] = x.seq.patterns[size_t(i)];
        r.song.stepFx = std::move(x.seq.stepFx);  // effects of the FX and SND cells
        r.song.stepMaster = std::move(x.seq.stepMaster);
        r.song.pitchBank = std::move(x.seq.pitchBank);
        break;
    case StateKind::Kit:
        r.kind = FileKind::Kit;
        r.kit = x.kit;
        break;
    case StateKind::Preset:
        r.kind = FileKind::Preset;
        r.values = d.state.values;
        r.extras = std::move(x);
        r.preset = std::move(d.state.preset);
        break;
    }
    return;
}

}  // namespace

void applyPreset(const NonParamState& now, NonParamState& file) {
    file.seq = now.seq;
    file.tags = now.tags;
    file.view = now.view;
    file.target = now.target;
    ymengine::GlobalParams& g = file.global;
    const ymengine::GlobalParams& n = now.global;
    g.tempo = n.tempo;
    g.swing = n.swing;
    g.timing = n.timing;
    g.framesPlayed = n.framesPlayed;  // the cadence of the replay goes with its timing
    g.framesOf = n.framesOf;
    g.framesPhase = n.framesPhase;
    g.loop = n.loop;
    g.songMode = n.songMode;
    g.sequencer = n.sequencer;
    g.seqClock = n.seqClock;
    g.focusTrack = n.focusTrack;
    g.noteTable = n.noteTable;  // the tune's table of notes stays the tune's
    g.ymStereo = n.ymStereo;  // the Mixer's YM stereo, per PSG
    g.ymWidth = n.ymWidth;
}

bool lengthFits(const ProjectLength& l, const ParamValues& values) noexcept {
    return l.vblRate == intValue(values, Global::VblRate) && l.vblHz == intValue(values, Global::VblHz);
}

NativeRead readNativeFile(std::string_view bytes) {
    NativeRead r;
    readInto(r, bytes);
    return r;
}

std::unique_ptr<NativeRead> readNativeFileOnHeap(std::string_view bytes) {
    auto r = std::make_unique<NativeRead>();
    readInto(*r, bytes);
    return r;
}

}  // namespace stym::plugin
