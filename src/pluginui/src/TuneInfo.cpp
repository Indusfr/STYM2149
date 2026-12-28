// STYM2149 — pluginui: subsongs, lengths and tags of the files of the Player view's playlist
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/TuneInfo.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <span>

#include "plugincore/ArkosImport.h"
#include "plugincore/Mapping.h"
#include "plugincore/Offline.h"
#include "plugincore/ProjectFiles.h"
#include "plugincore/RegisterImport.h"
#include "plugincore/TTrakImport.h"
#include "plugincore/XmImport.h"
#include "plugincore/YmTune.h"
#include "plugincore/YmtImport.h"
#include "ymio/Arkos.h"
#include "ymio/TTrak.h"
#include "ymio/YmTracker.h"

namespace stym::pluginui {

std::string tagText(std::string_view s) {
    std::string out;
    for (const char c : s) {
        const bool blank = c == ' ' || (static_cast<unsigned char>(c) < 0x20);
        if (!blank) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

namespace {

TuneInfo lengthInfo(double seconds, std::string_view title = {}, std::string_view author = {}) {
    TuneInfo i;
    i.seconds = {seconds};
    i.title = tagText(title);
    i.author = tagText(author);
    return i;
}

}  // namespace

std::optional<TuneInfo> readTuneInfo(std::string_view bytes, const std::string& fileName) {
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    const plugin::YmTuneLoad load = plugin::loadYmTune(data, fileName);
    if (!load.tune) return std::nullopt;
    const plugin::YmTune& t = *load.tune;
    TuneInfo info;
    info.subsongs = std::max(1, t.subsongs());
    info.defaultSubsong = std::clamp(t.defaultSubsong(), 1, info.subsongs);
    for (int s = 1; s <= info.subsongs; ++s) info.seconds.push_back(double(t.frames(s)) / std::max(1, t.frameRate(s)));
    // A YM dump's loop frame, as the player counts its passes (PlayerView::poll): from there to the end.
    if (t.ym && t.ym->frameCount > 0) {
        const uint32_t from = std::min<uint32_t>(t.ym->loopFrame, t.ym->frameCount - 1);
        // -1 without a loop: read, the whole pass played again, not read at each start (O1).
        info.again = {from > 0 ? double(t.ym->frameCount - from) / std::max(1, t.frameRate(1)) : -1.0};
    }
    info.title = tagText(t.title());
    info.author = tagText(t.author());
    if (t.sndh) {
        bool named = false;
        for (const std::string& n : t.sndh->info.names) {
            info.names.push_back(tagText(n));
            named = named || !info.names.back().empty();
        }
        if (named) info.names.resize(size_t(info.subsongs));
        else info.names.clear();
    }
    return info;
}

TuneSheet readTuneSheet(std::string_view bytes, const std::string& fileName) {
    TuneSheet s;
    const auto sizeText = [&] {
        return bytes.size() < 1024 ? std::to_string(bytes.size()) + " bytes"
                                   : std::to_string((bytes.size() + 512) / 1024) + " kB";
    };
    const auto hzText = [](double hz) {
        char b[16];
        std::snprintf(b, sizeof b, std::fabs(hz - std::round(hz)) < 0.005 ? "%.0f" : "%.2f", hz);
        return std::string(b);
    };
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    const plugin::YmTuneLoad load = plugin::loadYmTune(data, fileName);
    if (load.tune && load.tune->sndh) {
        const plugin::YmTune& t = *load.tune;
        const ymio::SndhInfo& i = t.sndh->info;
        const bool sc68 = t.sndh->format == ymio::SndhFile::Format::Sc68;
        s.format.push_back(sc68 ? "SC68" : "SNDH");
        if (t.sndh->packed) s.format.push_back(sc68 ? "packed" : "ICE packed");
        s.format.push_back(sizeText());
        const std::string rate = std::to_string(t.frameRate());
        s.replay = i.vbl() ? "VBL at " + rate + " Hz" : std::string("Timer ") + i.timer + " at " + rate + " Hz";
        s.machine = t.steDma ? "STE (YM2149 + DMA)" : "ST (YM2149)";
        s.year = tagText(i.year);
        s.ripper = tagText(i.ripper);
        s.converter = tagText(i.converter);
        for (int k = 1; k <= std::max(1, t.subsongs()); ++k)
            s.tagged.push_back(size_t(k - 1) < i.frames.size() && i.frames[size_t(k - 1)] > 0);
        return s;
    }
    if (load.tune && load.tune->ym) {
        const ymio::YmFile& y = *load.tune->ym;
        std::string mark = ymio::formatName(y.format);  // "YM6!" shown "YM6", "YM3b" as it is
        if (!mark.empty() && mark.back() == '!') mark.pop_back();
        s.format.push_back(y.source.empty() ? mark : y.source);
        if (bytes.size() > 7 && bytes.substr(2, 3) == "-lh") s.format.push_back("LHA packed");
        s.format.push_back(sizeText());
        s.replay = "VBL at " + hzText(y.playerRate) + " Hz";
        const double mhz = y.clock.hz() / 1e6;
        s.machine = std::fabs(mhz - 2.0) < 0.05     ? "ST (YM2149)"
                    : std::fabs(mhz - 1.7734) < 0.01 ? "ZX Spectrum (AY-3-8912)"
                    : std::fabs(mhz - 1.0) < 0.01    ? "Amstrad CPC (AY-3-8912)"
                                                     : "YM2149 at " + hzText(mhz) + " MHz";
        s.tagged = {true};
        return s;
    }
    // A project or a module: its kind, by its content or else the file's extension.
    if (plugin::isNativeFile(bytes)) {
        s.format.push_back("STYM2149 project");
    } else if (const size_t dot = fileName.rfind('.'); dot != std::string::npos && dot + 1 < fileName.size()) {
        std::string ext = fileName.substr(dot + 1);
        for (char& c : ext) c = char(std::toupper(uint8_t(c)));
        s.format.push_back(ext);
    }
    s.format.push_back(sizeText());
    s.tagged = {false};
    return s;
}

std::string tuneLine(const TuneInfo* i, const std::string& fileName) {
    if (!i || (i->title.empty() && i->author.empty())) return fileName;
    if (i->author.empty()) return i->title;
    return i->author + " - " + (i->title.empty() ? fileName : i->title);
}

namespace {

// A project played as File > Play plays it (TunePlayback::playProject): from the start of its Song when it has one.
// (`x` on the heap of the caller: a project is over 250 KB, too much for the stack of a worker thread on macOS,
// bug review 26/11/2026, 46.)
double measured(const plugin::ParamValues& values, plugin::NonParamState& x, bool song,
                const std::atomic<bool>& cancel) {
    x.seq.viewBank = 0;
    const std::optional<plugin::ProjectLength> l =
        plugin::measureProject(values, x, song && !x.seq.song.entries.empty(), cancel);
    return l ? double(l->frames) / 50.0 : 0.0;  // frames of 50 Hz (measureProject counts VBL frames); 0: not measured
}

// A tracker song converted over the project (TunePlayback::playConverted), then measured; 0 when it fails or is
// cancelled.
template <class Convert>
double convertedLength(const plugin::ParamValues& base, const plugin::NonParamState& from, Convert convert,
                       const std::atomic<bool>& cancel) {
    const auto heap = std::make_unique<plugin::NonParamState>(from);
    plugin::NonParamState& x = *heap;
    const plugin::RegisterImportResult r = convert(x);
    if (!r.import || cancel.load(std::memory_order_relaxed)) return 0;
    plugin::ParamValues v = base;
    plugin::registerImportValues(*r.import, v);
    x.seq.select(0, false);
    return measured(v, x, true, cancel);
}

// A maxYMiser song ("MYM0TRAK" at its start) or voiceset ("MYM1INST" at offset 32), as filetext::isMys / isMyv.
bool isMaxYm(std::string_view b) {
    return b.rfind("MYM0TRAK", 0) == 0 || (b.size() >= 40 && b.substr(32, 8) == "MYM1INST");
}

std::span<const uint8_t> spanOf(std::string_view b) {
    return {reinterpret_cast<const uint8_t*>(b.data()), b.size()};
}

}  // namespace

// The same tests in the same order as infoJob, without building anything. A MOD has no signature at its start: it
// counts only when the file is not a YM dump or an SNDH.
bool measurable(std::string_view b) {
    if (plugin::isNativeFile(b)) return true;
    if (isMaxYm(b)) return false;
    const std::optional<plugin::ModuleFormat> module = plugin::moduleFormat(spanOf(b));
    if (module && *module != plugin::ModuleFormat::Mod) return true;
    if (b.rfind("YMT1", 0) == 0 || ymio::isTtrakModule(spanOf(b)) || ymio::isArkosSong(spanOf(b))) return true;
    return module && !readTuneInfo(b, "");
}

// Each branch returns a lambda that captures `data` (shared, never copied again), `values` and `base` by value, so the
// job is self-contained on the worker thread.
InfoJob infoJob(std::string bytes, const plugin::ParamValues& values, const plugin::NonParamState& base) {
    auto data = std::make_shared<const std::string>(std::move(bytes));
    auto span = [](const std::string& b) {
        return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(b.data()), b.size());
    };
    // STYM2149 file (TunePlayback::playStym).
    if (plugin::isNativeFile(*data)) {
        return [data, values, base](const std::atomic<bool>& cancel) {
            // On the heap: a NativeRead holds a whole project, over 200 KB, too much for a stack.
            const std::unique_ptr<plugin::NativeRead> heap = plugin::readNativeFileOnHeap(*data);
            const plugin::NativeRead& r = *heap;
            if (!r.ok) return lengthInfo(0);
            // A project or a Song saved with its length: nothing to measure.
            // A Song over the current project: only at the same replay tick (review).
            if (r.length && (r.kind == plugin::FileKind::Project ||
                             (r.kind == plugin::FileKind::Song && plugin::lengthFits(*r.length, values))))
                return lengthInfo(double(r.length->frames) / 50.0);
            plugin::ParamValues v = values;
            const auto hx = std::make_unique<plugin::NonParamState>(base);
            plugin::NonParamState& x = *hx;
            bool song = true;
            switch (r.kind) {
            case plugin::FileKind::Project:
                v = r.values;
                x = r.extras;
                break;
            case plugin::FileKind::Pattern: {
                x.seq.cur() = r.pattern;
                ymseq::StepFxSource src{&r.stepFx, &r.stepMaster, &r.pitchBank};
                ymseq::adoptStepFx(x.seq, x.seq.cur(), src);
                song = false;
                break;
            }
            case plugin::FileKind::Song: {
                bool on = false;
                plugin::applySongFile(r.song, x.seq, on);
                break;
            }
            default: return lengthInfo(0);  // a kit or a patch library: nothing plays
            }
            return lengthInfo(measured(v, x, song, cancel));
        };
    }
    // maxYMiser: its voiceset is another file (TunePlayback::maxYmPair).
    if (isMaxYm(*data)) return {};
    const std::optional<plugin::ModuleFormat> module = plugin::moduleFormat(span(*data));
    auto moduleJob = [data, values, base, span](plugin::ModuleFormat format) -> InfoJob {
        return [data, values, base, span, format](const std::atomic<bool>& cancel) {
            const auto hx = std::make_unique<plugin::NonParamState>(base);
            plugin::NonParamState& x = *hx;
            auto convert = [&](ymengine::VoiceMode mode) {
                x = base;
                return plugin::importModule(format, span(*data), mode, x);
            };
            // As File > Play converts it: in the project's voice mode, again in a Studio mode if the module needs it.
            plugin::XmImportResult r = convert(plugin::voiceMode(values));
            if (r.import && plugin::xmWantsStudio(*r.import)) r = convert(plugin::xmStudioMode(*r.import));
            if (!r.import) return lengthInfo(0);
            const std::string title = r.import->title;  // the module's name
            if (cancel.load(std::memory_order_relaxed)) return lengthInfo(0, title);
            plugin::ParamValues v = values;
            plugin::xmImportValues(*r.import, v);
            x.seq.select(0, false);
            return lengthInfo(measured(v, x, true, cancel), title);
        };
    };
    if (module && *module != plugin::ModuleFormat::Mod) return moduleJob(*module);
    if (data->rfind("YMT1", 0) == 0) {
        return [data, values, base, span](const std::atomic<bool>& cancel) {
            ymio::YmtParseResult parsed = ymio::parseYmt(span(*data));
            if (!parsed.song) return lengthInfo(0);
            const ymio::YmtSong song = std::move(*parsed.song);
            return lengthInfo(convertedLength(values, base,
                                              [&](plugin::NonParamState& x) { return plugin::importYmt(song, x); },
                                              cancel),
                              song.title);
        };
    }
    if (ymio::isTtrakModule(span(*data))) {
        return [data, values, base, span](const std::atomic<bool>& cancel) {
            ymio::TtrakResult<ymio::TtrakModule> parsed = ymio::parseTtrakModule(span(*data));
            if (!parsed.value) return lengthInfo(0);
            const ymio::TtrakModule m = std::move(*parsed.value);
            return lengthInfo(convertedLength(values, base,
                                              [&](plugin::NonParamState& x) { return plugin::importTtrak(m, x); },
                                              cancel),
                              m.titleText(), m.authorText());
        };
    }
    if (ymio::isArkosSong(span(*data))) {
        return [data, values, base, span, samples = moduleJob(plugin::ModuleFormat::Arkos)](
                   const std::atomic<bool>& cancel) {
            ymio::ArkosParseResult parsed = ymio::parseArkos(span(*data));
            if (!parsed.song) return lengthInfo(0);
            const ymio::ArkosSong song = std::move(*parsed.song);
            if (plugin::arkosModule(song)) return samples(cancel);  // a song of samples, as a module
            return lengthInfo(convertedLength(values, base,
                                              [&](plugin::NonParamState& x) { return plugin::importArkos(song, x); },
                                              cancel),
                              song.title, song.author);
        };
    }
    // A YM dump or an SNDH file (readTuneInfo); a MOD module, which has no signature at its start, last.
    if (readTuneInfo(*data, "")) return {};
    if (module) return moduleJob(*module);
    return {};
}

std::string lengthText(double seconds, bool minutes) {
    if (!(seconds > 0)) return {};
    const long s = long(std::floor(seconds));
    char t[32];
    if (minutes) std::snprintf(t, sizeof t, "%ld:%02ld", s / 60, s % 60);
    else std::snprintf(t, sizeof t, "%ld", s);
    return t;
}

}  // namespace stym::pluginui
