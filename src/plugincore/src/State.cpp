// STYM2149 — plugincore: non-automatable state and binary format of the plugin state
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// encodeState and decodeState, the chunk writers and readers they call, and sanitize. The layout of each chunk is
// summed up at the top of State.h; here each writer has a reader of the same chunk, reading fields in the same order.
// Compatibility rules kept everywhere: a new field goes at the end of a chunk (or in a new chunk) and is read only when
// the chunk still has bytes for it (Reader::has), its default standing otherwise; a chunk that equals its default is
// not written. Pure functions on plain data: any thread, no shared state; they allocate.
#include "plugincore/State.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "plugincore/Instruments.h"
#include "plugincore/Patches.h"
#include "stymassets/Deflate.h"
#include "stymassets/Inflate.h"
#include "ymengine/Engine.h"
#include "ymseq/Tables.h"
#include "ymseq/Tracker.h"

namespace stym::plugin {
namespace {

using namespace ymengine;

// Chunk tag: the four characters as a little-endian u32, so that they appear in this order in the file.
constexpr uint32_t fourcc(const char (&s)[5]) {
    return uint32_t(uint8_t(s[0])) | uint32_t(uint8_t(s[1])) << 8 | uint32_t(uint8_t(s[2])) << 16 |
           uint32_t(uint8_t(s[3])) << 24;
}
constexpr uint32_t kParm = fourcc("PARM"), kTrkx = fourcc("TRKX"), kGlbx = fourcc("GLBX"), kKit = fourcc("KIT "),
                   kDigi = fourcc("DIGI"), kName = fourcc("NAME"), kSeqs = fourcc("SEQS"), kPatn = fourcc("PATN"),
                   kSong = fourcc("SONG"), kInst = fourcc("INST"), kTseq = fourcc("TSEQ"),
                   kTimg = fourcc("TIMG"), kDmas = fourcc("DMAS"), kDigs = fourcc("DIGS"), kNtab = fourcc("NTAB"),
                   kRecd = fourcc("RECD"), kSngx = fourcc("SNGX"), kSngs = fourcc("SNGS"), kRsyn = fourcc("RSYN"), kAuto = fourcc("AUTO"),
                   kTins = fourcc("TINS"), kStem = fourcc("STEM"), kRfmw = fourcc("RFMW"),
                   kRfms = fourcc("RFMS"), kProg = fourcc("PROG"),
                   kView = fourcc("VIEW"), kStfx = fourcc("STFX"), kSlot = fourcc("SLOT"),
                   kDgch = fourcc("DGCH"), kDglp = fourcc("DGLP"), kTgtf = fourcc("TGTF"),
                   kInfo = fourcc("INFO"), kPrst = fourcc("PRST"), kTcol = fourcc("TCOL"), kPtnm = fourcc("PTNM"),
                   kSess = fourcc("SESS"), kTarp = fourcc("TARP"), kMidm = fourcc("MIDM"), kCtlp = fourcc("CTLP"), kPbnk = fourcc("PBNK"),
                   kYstr = fourcc("YSTR"), kLeng = fourcc("LENG");

// Ranges of the kit settings (KITSPEC of the prototype), in the order of the fields a, b, dec, noise, vol of
// DrumParams. The families without a noise setting (snare, clap, hats) keep it at 0-100, with no effect on the sound.
struct Range {
    double lo, hi;
};
constexpr std::array<std::array<Range, 5>, kDrumSlots> kKitRanges = {{
    {{{25, 90}, {20, 300}, {4, 20}, {0, 100}, {0, 100}}},    // kick: pitch, sweep, dec, noise, vol
    {{{80, 400}, {0, 70}, {6, 30}, {0, 100}, {0, 100}}},     // snare: body, tone, dec
    {{{6, 20}, {15, 80}, {10, 60}, {0, 100}, {0, 100}}},     // clap: space, color, tail
    {{{0, 100}, {60, 160}, {15, 120}, {0, 100}, {0, 100}}},  // hat: metal, tune, dec
    {{{0, 100}, {60, 160}, {3, 30}, {0, 100}, {0, 100}}},    // ohat
    {{{0, 100}, {60, 160}, {30, 250}, {0, 100}, {0, 100}}},  // chat
    {{{60, 200}, {20, 150}, {4, 20}, {0, 100}, {0, 100}}},   // tom: pitch, sweep, dec, noise
    {{{80, 260}, {20, 150}, {4, 20}, {0, 100}, {0, 100}}},   // tom2
}};

// Arpeggio table: 0 to 15 in the grid of the prototype, up to 21 through its chords (CHORDS); clamped to two octaves
// up and one down (ymengine::kArpOffsetMin and kArpOffsetMax).

double clampFinite(double v, double lo, double hi, double def) {
    if (!std::isfinite(v)) return def;
    return std::clamp(v, lo, hi);
}

// Little-endian writer of the state. end() also completes a nested u32 length (one track, one pattern) when given
// the position just after that length.
class Writer {
public:
    void u8(uint8_t v) { out_.push_back(v); }
    void i8(int8_t v) { u8(uint8_t(v)); }
    void i16(int16_t v) { u16(uint16_t(v)); }
    void u16(uint16_t v) {
        u8(uint8_t(v));
        u8(uint8_t(v >> 8));
    }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) u8(uint8_t(v >> (8 * i)));
    }
    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) u8(uint8_t(v >> (8 * i)));
    }
    void f32(float v) { u32(std::bit_cast<uint32_t>(v)); }
    void f64(double v) { u64(std::bit_cast<uint64_t>(v)); }
    void bytes(std::string_view s) { out_.insert(out_.end(), s.begin(), s.end()); }
    size_t size() const { return out_.size(); }
    // Chunk: fourcc, length reserved then filled in by end().
    size_t begin(uint32_t tag) {
        u32(tag);
        u32(0);
        return out_.size();
    }
    void end(size_t start) {
        const uint32_t len = uint32_t(out_.size() - start);
        for (int i = 0; i < 4; ++i) out_[start - 4 + size_t(i)] = uint8_t(len >> (8 * i));
    }
    std::vector<uint8_t> take() { return std::move(out_); }

private:
    std::vector<uint8_t> out_;
};

// Bounded reader: any read past the end fails (ok() becomes false) and returns 0.
class Reader {
public:
    explicit Reader(std::span<const uint8_t> d) : d_(d) {}
    bool ok() const { return ok_; }
    size_t left() const { return d_.size() - pos_; }
    bool has(size_t n) const { return ok_ && left() >= n; }
    uint8_t u8() {
        if (!has(1)) return fail();
        return d_[pos_++];
    }
    int8_t i8() { return int8_t(u8()); }
    int16_t i16() { return int16_t(u16()); }
    uint16_t u16() {
        if (!has(2)) return fail();
        const uint16_t v = uint16_t(d_[pos_] | d_[pos_ + 1] << 8);
        pos_ += 2;
        return v;
    }
    uint32_t u32() {
        if (!has(4)) return fail();
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= uint32_t(d_[pos_ + size_t(i)]) << (8 * i);
        pos_ += 4;
        return v;
    }
    uint64_t u64() {
        if (!has(8)) return fail();
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= uint64_t(d_[pos_ + size_t(i)]) << (8 * i);
        pos_ += 8;
        return v;
    }
    float f32() { return std::bit_cast<float>(u32()); }
    double f64() { return std::bit_cast<double>(u64()); }
    std::span<const uint8_t> take(size_t n) {
        if (!has(n)) {
            fail();
            return {};
        }
        const auto s = d_.subspan(pos_, n);
        pos_ += n;
        return s;
    }

private:
    uint8_t fail() {
        ok_ = false;
        pos_ = d_.size();
        return 0;
    }
    std::span<const uint8_t> d_;
    size_t pos_ = 0;
    bool ok_ = true;
};

// Slots a chunk of samples writes (DIGI, DMAS, DIGS): eight, as in earlier versions, or up to the last that `used` finds.
template <class Slots, class Used>
int slotsWritten(const Slots& slots, Used used) {
    int n = 8;
    for (int k = 0; k < int(slots.size()); ++k)
        if (used(slots[size_t(k)])) n = std::max(n, k + 1);
    return n;
}

// TRKX body of one track. The order of the fields is the format: a new field only goes at the end.
// The project's header: the entries written by encodeState; an unknown key is skipped.
void readInfo(Reader& b, TuneTags& g) {
    g = TuneTags{};
    while (b.has(6)) {
        const auto k = b.take(4);
        const auto v = b.take(b.u16());
        if (!b.ok()) break;
        const std::string key(reinterpret_cast<const char*>(k.data()), 4);
        const std::string text(reinterpret_cast<const char*>(v.data()), v.size());
        if (key == "VERS") g.writer = text;
        else if (key == "TITL") g.title = text;
        else if (key == "AUTH") g.composer = text;
        else if (key == "ARTI") g.author = text;  // 
        else if (key == "YEAR") g.year = text;
        else if (key == "GRUP") g.group = text;
        else if (key == "COMM") g.comment = text;
        else if (key == "RIPP") g.ripper = text;
        else if (key == "CONV") g.converter = text;
        else if (key == "SUBS") g.defaultSubsong = uint8_t(std::clamp(std::atoi(text.c_str()), 1, 255));
    }
}

void writeTrack(Writer& w, const TrackParams& t) {
    const TrackPatch& p = t.patch;
    w.u8(p.digidrumSlot);
    w.u8(p.ornamentOn ? 1 : 0);
    w.u8(p.ornamentLength);
    w.u8(p.ornamentLoop ? 1 : 0);
    w.u8(p.ornamentRate);
    for (int8_t v : p.ornamentPitch) w.i8(v);
    for (uint8_t v : p.ornamentNoise) w.u8(v);
    for (uint8_t v : p.ornamentVolume) w.u8(v);
    w.u8(t.arp.track ? 1 : 0);
    w.u8(t.arp.land ? 1 : 0);
    w.u8(uint8_t(t.arp.mode));
    w.u8(t.arp.octaves);
    for (int8_t v : t.arp.table) w.i8(v);
    w.u8(t.arp.length);
    // DMA sample of the track, written only when not default (-1: depending on its position). the
    // samples past 127 and the Digidrum of each drum row follow it when one of them is not the default; the i8 then
    // holds -1 for a sample past 127, which an older reader plays as the one of the position.
    const bool wide = p.dmaSlot > INT8_MAX || p.digiPads != TrackPatch{}.digiPads;
    if (p.dmaSlot != -1 || wide) w.i8(int8_t(p.dmaSlot > INT8_MAX ? -1 : p.dmaSlot));
    if (wide) {
        w.i16(p.dmaSlot);
        for (uint8_t v : p.digiPads) w.u8(v);
    }
}

// Reads the fields present; those missing at the end of the chunk keep their value (default).
void readTrack(Reader r, TrackParams& t) {
    TrackPatch& p = t.patch;
    auto rd = [&](auto& field, auto conv) {
        if (r.has(1)) field = conv(r.u8());
    };
    rd(p.digidrumSlot, [](uint8_t v) { return v; });
    rd(p.ornamentOn, [](uint8_t v) { return v != 0; });
    rd(p.ornamentLength, [](uint8_t v) { return v; });
    rd(p.ornamentLoop, [](uint8_t v) { return v != 0; });
    rd(p.ornamentRate, [](uint8_t v) { return v; });
    if (r.has(kOrnamentSteps))
        for (auto& v : p.ornamentPitch) v = r.i8();
    if (r.has(kOrnamentSteps))
        for (auto& v : p.ornamentNoise) v = r.u8();
    if (r.has(kOrnamentSteps))
        for (auto& v : p.ornamentVolume) v = r.u8();
    rd(t.arp.track, [](uint8_t v) { return v != 0; });
    rd(t.arp.land, [](uint8_t v) { return v != 0; });
    rd(t.arp.mode, [](uint8_t v) { return ArpMode(std::min<int>(v, kArpModeCount - 1)); });
    rd(t.arp.octaves, [](uint8_t v) { return v; });
    if (r.has(kArpSteps))
        for (auto& v : t.arp.table) v = r.i8();
    rd(t.arp.length, [](uint8_t v) { return v; });
    if (r.has(1)) p.dmaSlot = r.i8();
    if (r.has(2)) p.dmaSlot = r.i16();
    if (r.has(kDigidrumPads))
        for (auto& v : p.digiPads) v = r.u8();
}

// Instrument sequences and pitch settings of a track (TSEQ chunk).
bool defaultSequences(const TrackPatch& p) {
    const TrackPatch d;
    return p.rows == d.rows && p.fixedNote == d.fixedNote && p.detuneCents == d.detuneCents &&
           p.analogCents == d.analogCents && p.hardSync == d.hardSync && p.link == d.link && p.pitchMatrix == d.pitchMatrix &&
           p.sidWave == d.sidWave && p.sidWaveLen == d.sidWaveLen && p.sidForm == d.sidForm &&
           p.sidWavePhase == d.sidWavePhase && p.sidWavePeriod == d.sidWavePeriod && p.sidWidth == d.sidWidth &&
           p.buzzShapes == d.buzzShapes && p.buzzLen == d.buzzLen &&
           p.envTuned == d.envTuned && p.envRatioN == d.envRatioN && p.envRatioD == d.envRatioD &&
           p.envFineCents == d.envFineCents && p.ymPad == d.ymPad && p.lfo == d.lfo && p.echo == d.echo &&
           p.fmWave == d.fmWave && p.fmWaveLen == d.fmWaveLen && p.fmScale == d.fmScale && p.fmSemi == d.fmSemi &&
           p.glideMs == d.glideMs && p.sweepSemis == d.sweepSemis && p.sweepMs == d.sweepMs &&
           p.attackNoise == d.attackNoise && p.vibDelayMs == d.vibDelayMs && p.lfo2 == d.lfo2 && p.fx == d.fx &&
           p.subOct == d.subOct && p.subVolume == d.subVolume && p.ornamentRange == d.ornamentRange &&
           p.timerHz == d.timerHz && p.buzzSemis == d.buzzSemis && p.syncSquare == d.syncSquare &&
           p.buzzB == d.buzzB && p.buzzBShape == d.buzzBShape && p.buzzBCents == d.buzzBCents &&
           p.ornamentLoopStart == d.ornamentLoopStart && p.ornamentRelease == d.ornamentRelease &&
           p.ornamentNoiseLen == d.ornamentNoiseLen && p.ornamentNoiseRate == d.ornamentNoiseRate &&
           p.ornamentVolLen == d.ornamentVolLen && p.ornamentVolRate == d.ornamentVolRate &&
           p.chipVib == d.chipVib;
}

// An LFO: on, shape, target, sync, f64 rate, division, f64 depth, retrig.
constexpr size_t kLfoBytes = 4 + 8 + 1 + 8 + 1;
void writeLfo(Writer& w, const TrackLfo& l) {
    w.u8(l.on ? 1 : 0);
    w.u8(uint8_t(l.shape));
    w.u8(uint8_t(l.target));
    w.u8(l.sync ? 1 : 0);
    w.f64(l.hz);
    w.u8(l.division);
    w.f64(l.depth);
    w.u8(l.retrig ? 1 : 0);
}
void readLfo(Reader& r, TrackLfo& l) {
    l.on = r.u8() != 0;
    l.shape = LfoShape(std::min<int>(r.u8(), kLfoShapes - 1));
    l.target = LfoTarget(std::min<int>(r.u8(), kLfoTargets - 1));
    l.sync = r.u8() != 0;
    l.hz = r.f64();
    l.division = r.u8();
    l.depth = r.f64();
    l.retrig = r.u8() != 0;
}
// The effects of a track: each block in its order, on/off (the filter: its type) then its settings,
// then the filter's envelope and key tracking.
constexpr size_t kTrackFxBytes = (1 + 2 * 8) + 2 * (1 + 4 * 8) + (1 + 2 * 8) + (2 + 3 * 8) + (1 + 3 * 8) +
                                 (1 + 5 * 8) + 6 * 8;
void writeTrackFx(Writer& w, const TrackFx& t) {
    const FxParams& f = t.fx;
    w.u8(uint8_t(f.filter));
    for (double v : {f.cutoffHz, f.resonance}) w.f64(v);
    w.u8(f.phaser ? 1 : 0);
    for (double v : {f.phaserRate, f.phaserDepth, f.phaserFeedback, f.phaserMix}) w.f64(v);
    w.u8(f.flanger ? 1 : 0);
    for (double v : {f.flangerRate, f.flangerDepth, f.flangerFeedback, f.flangerMix}) w.f64(v);
    w.u8(f.tape ? 1 : 0);
    for (double v : {f.drive, f.wow}) w.f64(v);
    w.u8(f.chorus ? 1 : 0);
    w.u8(uint8_t(f.chorusMode));
    for (double v : {f.chorusRate, f.chorusDepth, f.chorusMix}) w.f64(v);
    w.u8(f.reverb ? 1 : 0);
    for (double v : {f.reverbSize, f.reverbDamp, f.reverbMix}) w.f64(v);
    w.u8(f.comp ? 1 : 0);
    for (double v : {f.thresholdDb, f.ratio, f.attackMs, f.releaseMs, f.makeupDb}) w.f64(v);
    for (double v : {t.envOct, t.envAttackMs, t.envDecayMs, t.envSustain, t.envReleaseMs, t.keyTrack}) w.f64(v);
}
void readTrackFx(Reader& r, TrackFx& t) {
    FxParams& f = t.fx;
    f.filter = FilterType(std::min<int>(r.u8(), kFilterTypes - 1));
    for (double* v : {&f.cutoffHz, &f.resonance}) *v = r.f64();
    f.phaser = r.u8() != 0;
    for (double* v : {&f.phaserRate, &f.phaserDepth, &f.phaserFeedback, &f.phaserMix}) *v = r.f64();
    f.flanger = r.u8() != 0;
    for (double* v : {&f.flangerRate, &f.flangerDepth, &f.flangerFeedback, &f.flangerMix}) *v = r.f64();
    f.tape = r.u8() != 0;
    for (double* v : {&f.drive, &f.wow}) *v = r.f64();
    f.chorus = r.u8() != 0;
    f.chorusMode = ChorusMode(std::min<int>(r.u8(), kChorusModes - 1));
    for (double* v : {&f.chorusRate, &f.chorusDepth, &f.chorusMix}) *v = r.f64();
    f.reverb = r.u8() != 0;
    for (double* v : {&f.reverbSize, &f.reverbDamp, &f.reverbMix}) *v = r.f64();
    f.comp = r.u8() != 0;
    for (double* v : {&f.thresholdDb, &f.ratio, &f.attackMs, &f.releaseMs, &f.makeupDb}) *v = r.f64();
    for (double* v : {&t.envOct, &t.envAttackMs, &t.envDecayMs, &t.envSustain, &t.envReleaseMs, &t.keyTrack})
        *v = r.f64();
}
// Sync of the Phaser, the Flanger and the Chorus, after the other fields: on/off and division of each.
constexpr size_t kFxSyncBytes = 6;
void writeFxSync(Writer& w, const FxParams& f) {
    for (const auto& [on, div] : {std::pair{f.phaserSync, f.phaserDiv}, std::pair{f.flangerSync, f.flangerDiv},
                                  std::pair{f.chorusSync, f.chorusDiv}}) {
        w.u8(on ? 1 : 0);
        w.u8(div);
    }
}
void readFxSync(Reader& r, FxParams& f) {
    for (const auto& [on, div] : {std::pair{&f.phaserSync, &f.phaserDiv}, std::pair{&f.flangerSync, &f.flangerDiv},
                                  std::pair{&f.chorusSync, &f.chorusDiv}}) {
        *on = r.u8() != 0;
        *div = uint8_t(std::min<int>(r.u8(), kLfoDivisions - 1));
    }
}
// Drive, after the Sync: its type, then Drive, Tone and Mix.
constexpr size_t kFxDriveBytes = 1 + 3 * 8;
void writeFxDrive(Writer& w, const FxParams& f) {
    w.u8(uint8_t(f.driveType));
    for (double v : {f.driveAmount, f.driveTone, f.driveMix}) w.f64(v);
}
void readFxDrive(Reader& r, FxParams& f) {
    f.driveType = DriveType(std::min<int>(r.u8(), kDriveTypes - 1));
    for (double* v : {&f.driveAmount, &f.driveTone, &f.driveMix}) *v = r.f64();
}
// The chain, after the Drive: the blocks in their order, the Bypass, the Mix of the Compressor.
// The first eight places of the order here, as earlier (the files of the demo songs read as they were); the
// others with the effects (writeFxMore).
constexpr size_t kFxChainPlaces = 8;
constexpr size_t kFxChainBytes = kFxChainPlaces + 1 + 8;
void writeFxChain(Writer& w, const FxParams& f) {
    for (size_t k = 0; k < kFxChainPlaces; ++k) w.u8(f.order[k]);
    w.u8(f.bypass ? 1 : 0);
    w.f64(f.compMix);
}
void readFxChain(Reader& r, FxParams& f) {
    FxOrder o;
    o.fill(uint8_t(kFxBlocks));
    for (size_t k = 0; k < kFxChainPlaces; ++k) o[k] = r.u8();
    f.order = fxOrder(o);
    f.bypass = r.u8() != 0;
    f.compMix = r.f64();
}
// The effects (the places of the order after the eighth, Gate, EQ, Crusher, Delay, Width, the Mix of the Filter and the Tape, the bypass of each
// block, the key of the Compressor), after the chain; the Solo is never written.
constexpr size_t kFxMoreBytes = (kFxBlocks - kFxChainPlaces) + 5 + 4 * 8 + 7 * 8 + 3 * 8 + 3 * 8 + 3 + 2 * 8 + 2 * 8 + 2 + 1;
void writeFxMore(Writer& w, const FxParams& f) {
    for (size_t k = kFxChainPlaces; k < size_t(kFxBlocks); ++k) w.u8(f.order[k]);  // the rest of the order
    for (bool b : {f.gate, f.eq, f.crusher, f.delay, f.width}) w.u8(b ? 1 : 0);
    for (double v : {f.gateThresholdDb, f.gateRangeDb, f.gateAttackMs, f.gateReleaseMs}) w.f64(v);
    for (double v : {f.eqLowHz, f.eqLowDb, f.eqMidHz, f.eqMidDb, f.eqMidQ, f.eqHighHz, f.eqHighDb}) w.f64(v);
    for (double v : {f.crushBits, f.crushDown, f.crushMix}) w.f64(v);
    for (double v : {f.delayMs, f.delayFeedback, f.delayMix}) w.f64(v);
    w.u8(f.delaySync ? 1 : 0);
    w.u8(f.delayPing ? 1 : 0);
    w.u8(f.delayDiv);
    for (double v : {f.widthAmount, f.haasMs, f.filterMix, f.tapeMix}) w.f64(v);
    w.u16(f.bypassMask);
    w.i8(f.sideChain);
}
void readFxMore(Reader& r, FxParams& f) {
    for (size_t k = kFxChainPlaces; k < size_t(kFxBlocks); ++k) f.order[k] = r.u8();
    f.order = fxOrder(f.order);
    for (bool* b : {&f.gate, &f.eq, &f.crusher, &f.delay, &f.width}) *b = r.u8() != 0;
    for (double* v : {&f.gateThresholdDb, &f.gateRangeDb, &f.gateAttackMs, &f.gateReleaseMs}) *v = r.f64();
    for (double* v : {&f.eqLowHz, &f.eqLowDb, &f.eqMidHz, &f.eqMidDb, &f.eqMidQ, &f.eqHighHz, &f.eqHighDb}) *v = r.f64();
    for (double* v : {&f.crushBits, &f.crushDown, &f.crushMix}) *v = r.f64();
    for (double* v : {&f.delayMs, &f.delayFeedback, &f.delayMix}) *v = r.f64();
    f.delaySync = r.u8() != 0;
    f.delayPing = r.u8() != 0;
    f.delayDiv = r.u8();
    for (double* v : {&f.widthAmount, &f.haasMs, &f.filterMix, &f.tapeMix}) *v = r.f64();
    f.bypassMask = r.u16();
    f.sideChain = r.i8();
}
// Effects of the FX and SND cells, with the patterns: the number of TRACK FX slots then each, the number of
// MASTER FX slots then each (as the effects of a track). Written only when there is one.
void writeStepFx(Writer& w, const ymseq::Project& p) {
    if (p.stepFx.empty() && p.stepMaster.empty()) return;
    const size_t c = w.begin(kStfx);
    const size_t nf = std::min(p.stepFx.size(), size_t(kStepFxSlots));
    const size_t nm = std::min(p.stepMaster.size(), size_t(kStepFxSlots));
    w.u8(uint8_t(nf));
    for (size_t k = 0; k < nf; ++k) writeTrackFx(w, p.stepFx[k]);
    w.u8(uint8_t(nm));
    for (size_t k = 0; k < nm; ++k) {
        TrackFx t;
        t.fx = p.stepMaster[k];
        writeTrackFx(w, t);
    }
    // Then the Sync of each slot, in the same order.
    for (size_t k = 0; k < nf; ++k) writeFxSync(w, p.stepFx[k].fx);
    for (size_t k = 0; k < nm; ++k) writeFxSync(w, p.stepMaster[k]);
    // Then their Drive.
    for (size_t k = 0; k < nf; ++k) writeFxDrive(w, p.stepFx[k].fx);
    for (size_t k = 0; k < nm; ++k) writeFxDrive(w, p.stepMaster[k]);
    // Then their chain.
    for (size_t k = 0; k < nf; ++k) writeFxChain(w, p.stepFx[k].fx);
    for (size_t k = 0; k < nm; ++k) writeFxChain(w, p.stepMaster[k]);
    // Then the effects, TRACK FX slots only.
    for (size_t k = 0; k < nf; ++k) writeFxMore(w, p.stepFx[k].fx);
    w.end(c);
}
// The STFX chunk read back, in the order of writeStepFx.
void readStepFx(Reader r, ymseq::Project& p) {
    p.stepFx.clear();
    p.stepMaster.clear();
    for (const bool master : {false, true}) {
        const int n = r.has(1) ? r.u8() : 0;
        for (int k = 0; k < n && r.has(kTrackFxBytes); ++k) {
            TrackFx t;
            readTrackFx(r, t);
            if (master) p.stepMaster.push_back(t.fx);
            else p.stepFx.push_back(t);
        }
    }
    // Without it, no Sync.
    for (TrackFx& t : p.stepFx)
        if (r.has(kFxSyncBytes)) readFxSync(r, t.fx);
    for (FxParams& f : p.stepMaster)
        if (r.has(kFxSyncBytes)) readFxSync(r, f);
    // Without it, no Drive.
    for (TrackFx& t : p.stepFx)
        if (r.has(kFxDriveBytes)) readFxDrive(r, t.fx);
    for (FxParams& f : p.stepMaster)
        if (r.has(kFxDriveBytes)) readFxDrive(r, f);
    // Without it, the default order.
    for (TrackFx& t : p.stepFx)
        if (r.has(kFxChainBytes)) readFxChain(r, t.fx);
    for (FxParams& f : p.stepMaster)
        if (r.has(kFxChainBytes)) readFxChain(r, f);
    for (TrackFx& t : p.stepFx)
        if (r.has(kFxMoreBytes)) readFxMore(r, t.fx);
}

// The bank of pitch tables, with the patterns: the number of slots, then for each its name (length, bytes),
// its length in steps (0: a free slot, nothing more) and, for a table, its flags (bit 0 Loop), its loop point, its
// cadence, then its ARP, PER and FIX rows, one byte a step. Written only when there is a table or a name.
void writePitchBank(Writer& w, const ymseq::Project& p) {
    size_t n = std::min(p.pitchBank.size(), size_t(ymengine::kPitchTables));
    while (n > 0 && !p.pitchBank[n - 1].table.length && p.pitchBank[n - 1].name.empty()) --n;
    if (!n) return;
    const size_t c = w.begin(kPbnk);
    w.u8(uint8_t(n));
    for (size_t k = 0; k < n; ++k) {
        const ymseq::PitchSlot& s = p.pitchBank[k];
        const ymengine::PitchTable& t = s.table;
        const size_t len = std::min<size_t>(t.length, size_t(ymengine::kOrnamentSteps));
        w.u8(uint8_t(std::min<size_t>(s.name.size(), size_t(ymseq::kPitchNameMax))));
        w.bytes(std::string_view(s.name).substr(0, size_t(ymseq::kPitchNameMax)));
        w.u8(uint8_t(len));
        if (!len) continue;
        w.u8(t.loop ? 1 : 0);
        w.u8(t.loopStart);
        w.u8(t.rate);
        for (size_t i = 0; i < len; ++i) w.i8(t.pitch[i]);
        for (size_t i = 0; i < len; ++i) w.i8(t.period[i]);
        for (size_t i = 0; i < len; ++i) w.u8(t.fix[i]);
    }
    w.end(c);
}
// The PBNK chunk read back; a table cut short is left out with those after it.
void readPitchBank(Reader r, ymseq::Project& p) {
    p.pitchBank.clear();
    const int n = r.has(1) ? r.u8() : 0;
    for (int k = 0; k < n && r.has(1); ++k) {
        ymseq::PitchSlot s;
        const size_t nameLen = r.u8();
        if (!r.has(nameLen + 1)) break;
        for (size_t i = 0; i < nameLen; ++i) s.name += char(r.u8());
        const size_t len = r.u8();
        if (len) {
            if (!r.has(3 + 3 * len)) break;
            ymengine::PitchTable& t = s.table;
            // A length beyond kOrnamentSteps (not written by STYM2149): the steps kept, the others read and left.
            const size_t keep = std::min(len, size_t(ymengine::kOrnamentSteps));
            t.length = uint8_t(keep);
            t.loop = (r.u8() & 1) != 0;
            t.loopStart = uint8_t(std::min<size_t>(r.u8(), keep - 1));
            t.rate = uint8_t(std::clamp<int>(r.u8(), 1, ymengine::kPitchTableRateMax));
            for (size_t i = 0; i < len; ++i) {
                const int8_t v = r.i8();
                if (i < keep) t.pitch[i] = v;
            }
            for (size_t i = 0; i < len; ++i) {
                const int8_t v = r.i8();
                if (i < keep) t.period[i] = v;
            }
            for (size_t i = 0; i < len; ++i) {
                const uint8_t v = r.u8();
                if (i < keep) t.fix[i] = v ? 1 : 0;
            }
        }
        p.pitchBank.push_back(std::move(s));
    }
}

// TSEQ body of one track, in the order of State.h; a new field only goes at the end.
void writeSequences(Writer& w, const TrackPatch& p) {
    for (int8_t v : p.rows.period) w.i8(v);
    for (const auto* row : {&p.rows.noise, &p.rows.mix, &p.rows.gen, &p.rows.fix})
        for (uint8_t v : *row) w.u8(v);
    for (int8_t v : p.rows.env) w.i8(v);     // ENV row
    for (int8_t v : p.rows.envPer) w.i8(v);  // EPR row (no project before it to read)
    w.u8(p.fixedNote);
    w.f64(p.detuneCents);
    w.f64(p.analogCents);
    w.u8(p.hardSync ? 1 : 0);
    w.u16(p.link);
    w.u16(p.pitchMatrix);
    w.u8(p.sidWaveLen);  // timer waves
    for (uint8_t v : p.sidWave) w.u8(v);
    w.u8(p.buzzLen);
    for (uint8_t v : p.buzzShapes) w.u8(v);
    w.u8(p.envTuned ? 1 : 0);  // buzzer
    w.u8(p.envRatioN);
    w.u8(p.envRatioD);
    w.f64(p.envFineCents);
    w.u8(p.ymPad ? 1 : 0);
    w.u8(p.lfo.on ? 1 : 0);  // LFO
    w.u8(uint8_t(p.lfo.shape));
    w.u8(uint8_t(p.lfo.target));
    w.u8(p.lfo.sync ? 1 : 0);
    w.f64(p.lfo.hz);
    w.u8(p.lfo.division);
    w.f64(p.lfo.depth);
    w.u8(p.lfo.retrig ? 1 : 0);
    w.u8(p.echo.on ? 1 : 0);     // echo of the notes
    w.u8(p.echo.division);
    w.u8(p.echo.repeats);
    w.u8(p.echo.drop);
    w.i8(p.echo.target);
    w.u8(ymengine::sineForm(p.sidForm) ? 1 : 0);  // Sine lit (a Bounce for an older version)
    w.u8(p.sidWavePhase);                         // its phase
    w.u8(p.sidWavePeriod);                        // its period
    w.u8(p.sidWidth);                             // width of the square wave
    w.u8(uint8_t(p.sidForm));                     // form of the SID wave
    w.u8(p.fmWaveLen);                            // FM wave: its steps, then the multiple of each
    for (uint8_t v : p.fmWave) w.u8(v);
    w.u8(uint8_t(p.fmScale));                     // its scale, then the semitones of each step
    for (uint8_t v : p.fmSemi) w.u8(v);
    w.u16(p.glideMs);  // articulation: glide, sweep, noise of the attack, delay of the vibrato
    w.i8(p.sweepSemis);
    w.u16(p.sweepMs);
    w.u8(p.attackNoise);
    w.u16(p.vibDelayMs);
    writeLfo(w, p.lfo2);  // LFO 2
    writeTrackFx(w, p.fx);  // effects of the track
    w.u8(p.subOct);       // sub-oscillator
    w.u8(p.subVolume);
    w.f64(p.lfo.phase);   // start phases of the two LFOs
    w.f64(p.lfo2.phase);
    w.f64(p.fx.mix);      // Insert of the Mixer
    writeFxSync(w, p.fx.fx);  // Sync of the Phaser, the Flanger and the Chorus
    writeFxDrive(w, p.fx.fx);  // Drive
    writeFxChain(w, p.fx.fx);  // the chain
    w.u8(p.ornamentRange);     // amplitude of the Modulation grid
    w.u8(p.fx.echoPlace);      // the Echo's place in the chain
    w.f64(p.timerHz);          // own rate of the timer, then the TMR row
    for (int16_t v : p.rows.timer) w.i16(v);
    for (int8_t v : p.rows.sidDepth) w.i8(v);  // SDP row
    for (uint8_t v : p.buzzSemis) w.u8(v);     // buzzer FM
    w.u8(p.syncSquare ? 1 : 0);                // sync square
    for (int8_t v : p.rows.buzzFm) w.i8(v);    // BFM row
    w.u8(p.buzzB ? 1 : 0);                     // Timer B of the Sync Buzzer: on, shape, f32 cents
    w.u8(p.buzzBShape);
    w.f32(p.buzzBCents);
    w.u8(p.lfo.fxParam);  // the Track FX setting of each LFO
    w.u8(p.lfo2.fxParam);
    writeFxMore(w, p.fx.fx);
    // The table's loop point and release part, the NSE and VOL rows' own length and speed.
    w.u8(p.ornamentLoopStart);
    w.u8(p.ornamentRelease);
    w.u8(p.ornamentNoiseLen);
    w.u8(p.ornamentNoiseRate);
    w.u8(p.ornamentVolLen);
    w.u8(p.ornamentVolRate);
    // Chip vibrato: on, its flags (bit 0: the unit doubled by octave; bit 1: Free run), steps of the
    // cycle, then the period units of each step.
    w.u8(p.chipVib.on ? 1 : 0);
    w.u8(uint8_t((p.chipVib.octave ? 1 : 0) | (p.chipVib.free ? 2 : 0)));
    w.u8(p.chipVib.length);
    for (int8_t v : p.chipVib.delta) w.i8(v);
}

// Reads the fields present, like readTrack.
void readSequences(Reader r, TrackPatch& p) {
    if (r.has(kOrnamentSteps))
        for (auto& v : p.rows.period) v = r.i8();
    for (auto* row : {&p.rows.noise, &p.rows.mix, &p.rows.gen, &p.rows.fix})
        if (r.has(kOrnamentSteps))
            for (auto& v : *row) v = r.u8();
    if (r.has(kOrnamentSteps))
        for (auto& v : p.rows.env) v = r.i8();
    if (r.has(kOrnamentSteps))
        for (auto& v : p.rows.envPer) v = r.i8();  // EPR row
    if (r.has(1)) p.fixedNote = r.u8();
    if (r.has(8)) p.detuneCents = r.f64();
    if (r.has(8)) p.analogCents = r.f64();
    if (r.has(1)) p.hardSync = r.u8() != 0;
    if (r.has(2)) p.link = r.u16();
    if (r.has(2)) p.pitchMatrix = r.u16();
    p.sidWaveLen = 0;  // a chunk without the waves: the square of the prototype (form of the SID wave, below)
    if (r.has(1 + kSidWaveSteps)) {
        p.sidWaveLen = r.u8();
        for (auto& v : p.sidWave) v = r.u8();
    }
    if (r.has(1 + kBuzzSteps)) {
        p.buzzLen = r.u8();
        for (auto& v : p.buzzShapes) v = r.u8();
    }
    if (r.has(3)) {
        p.envTuned = r.u8() != 0;
        p.envRatioN = r.u8();
        p.envRatioD = r.u8();
    }
    if (r.has(8)) p.envFineCents = r.f64();
    if (r.has(1)) p.ymPad = r.u8() != 0;
    if (r.has(4 + 8 + 1 + 8)) {  // LFO: on, shape, target, sync, f64 rate, division, f64 depth
        p.lfo.on = r.u8() != 0;
        p.lfo.shape = LfoShape(std::min<int>(r.u8(), kLfoShapes - 1));
        p.lfo.target = LfoTarget(std::min<int>(r.u8(), kLfoTargets - 1));
        p.lfo.sync = r.u8() != 0;
        p.lfo.hz = r.f64();
        p.lfo.division = r.u8();
        p.lfo.depth = r.f64();
    }
    if (r.has(1)) p.lfo.retrig = r.u8() != 0;
    if (r.has(5)) {  // echo of the notes
        p.echo.on = r.u8() != 0;
        p.echo.division = r.u8();
        p.echo.repeats = r.u8();
        p.echo.drop = r.u8();
        p.echo.target = r.i8();
    }
    bool sine = false;
    if (r.has(1)) sine = r.u8() != 0;  // Sine lit
    if (r.has(1)) p.sidWavePhase = uint8_t(r.u8() % ymengine::kSidWaveSteps);  // its phase
    // Its period. A chunk without it was written while a lit Sine was one cycle over the 16 bars: its bars keep
    // that period; with the Sine out, the period by default waits for the next Sine.
    if (r.has(1))
        p.sidWavePeriod = uint8_t(std::clamp<int>(r.u8(), ymengine::kSidWavePeriodMin, ymengine::kSidWaveSteps));
    else if (sine) p.sidWavePeriod = uint8_t(ymengine::kSidWaveSteps);
    const bool width = r.has(1);
    if (width) p.sidWidth = uint8_t(std::clamp<int>(r.u8(), 1, ymengine::kSidWidthMax));  // square width
    // Form of the SID wave. A chunk without it: Steps 2 or more played the bars, Sine lit or not, a lit Sine
    // being drawn on the chip's levels, the Bounce now; less, the plain square, whose width counted sixteenths
    // of its period, 8 being half and half: another width becomes the Square of 16 Steps, the same sound, half and half
    // Base, with the width by default for the next Square.
    if (r.has(1)) p.sidForm = ymengine::sidFormOf(r.u8());
    else {
        if (p.sidWaveLen >= 2) p.sidForm = sine ? ymengine::SidForm::Bounce : ymengine::SidForm::Custom;
        else if (width && p.sidWidth != 2 * ymengine::kSidWidth) {
            p.sidForm = ymengine::SidForm::Square;
            p.sidWaveLen = uint8_t(ymengine::kSidWaveSteps);
        } else p.sidForm = ymengine::SidForm::Base;
        if (p.sidForm != ymengine::SidForm::Square) p.sidWidth = uint8_t(ymengine::kSidWidth);
    }
    // Steps 2 to 16; 0 or 1, the plain square of a chunk without the form, takes those by default.
    p.sidWaveLen = uint8_t(p.sidWaveLen < 2 ? ymengine::kSidSquareSteps
                                            : std::min<int>(p.sidWaveLen, ymengine::kSidWaveSteps));
    if (r.has(1 + ymengine::kSidWaveSteps)) {  // FM wave; a chunk without it keeps the note and its octave
        p.fmWaveLen = r.u8();
        for (auto& v : p.fmWave) v = r.u8();
    }
    if (r.has(1 + ymengine::kSidWaveSteps)) {  // its scale and its wave in semitones; without them, Ratios
        p.fmScale = ymengine::fmScaleOf(r.u8());
        for (auto& v : p.fmSemi) v = r.u8();
    }
    if (r.has(2 + 1 + 2 + 1 + 2)) {  // articulation; without it, the 45 ms glide and nothing else
        p.glideMs = r.u16();
        p.sweepSemis = r.i8();
        p.sweepMs = r.u16();
        p.attackNoise = r.u8();
        p.vibDelayMs = r.u16();
    }
    if (r.has(kLfoBytes)) readLfo(r, p.lfo2);  // without it, LFO 2 off
    if (r.has(kTrackFxBytes)) readTrackFx(r, p.fx);  // without them, no effects
    if (r.has(2)) {  // without it, no sub-oscillator
        p.subOct = r.u8();
        p.subVolume = r.u8();
    }
    if (r.has(16)) {  // without them, both LFOs start at phase 0
        p.lfo.phase = r.f64();
        p.lfo2.phase = r.f64();
    }
    if (r.has(8)) p.fx.mix = r.f64();  // without it, all through the effects
    if (r.has(kFxSyncBytes)) readFxSync(r, p.fx.fx);  // without it, no Sync
    if (r.has(kFxDriveBytes)) readFxDrive(r, p.fx.fx);  // without it, no Drive
    if (r.has(kFxChainBytes)) readFxChain(r, p.fx.fx);  // without it, the default order
    // Without it, ±12; sanitize widens it to the table's steps, the smallest amplitude that holds them.
    if (r.has(1)) p.ornamentRange = r.u8();
    if (r.has(1)) p.fx.echoPlace = r.u8();  // without it, the last place
    if (r.has(8)) p.timerHz = r.f64();      // without it, the timer follows the note
    if (r.has(2 * kOrnamentSteps))
        for (auto& v : p.rows.timer) v = r.i16();
    if (r.has(kOrnamentSteps))
        for (auto& v : p.rows.sidDepth) v = r.i8();  // without it, the wave as it is
    if (r.has(kBuzzSteps))
        for (auto& v : p.buzzSemis) v = r.u8();  // buzzer FM
    if (r.has(1)) p.syncSquare = r.u8() != 0;  // sync square
    if (r.has(kOrnamentSteps))
        for (auto& v : p.rows.buzzFm) v = r.i8();  // BFM row
    if (r.has(6)) {  // Timer B of the Sync Buzzer
        p.buzzB = r.u8() != 0;
        p.buzzBShape = r.u8();
        p.buzzBCents = r.f32();
    }
    if (r.has(2)) {  // without it, the first setting
        p.lfo.fxParam = r.u8();
        p.lfo2.fxParam = r.u8();
    }
    if (r.has(kFxMoreBytes)) readFxMore(r, p.fx.fx);  // without it, none of the effects
    if (r.has(6)) {  // without them, the table loops from its first step, no release part, rows as the table
        p.ornamentLoopStart = r.u8();
        p.ornamentRelease = r.u8();
        p.ornamentNoiseLen = r.u8();
        p.ornamentNoiseRate = r.u8();
        p.ornamentVolLen = r.u8();
        p.ornamentVolRate = r.u8();
    }
    if (r.has(3 + ymengine::kChipVibSteps)) {  // without it, no chip vibrato
        p.chipVib.on = r.u8() != 0;
        const uint8_t flags = r.u8();
        p.chipVib.octave = (flags & 1) != 0;
        p.chipVib.free = (flags & 2) != 0;
        p.chipVib.length = r.u8();
        for (auto& v : p.chipVib.delta) v = r.i8();
    }
}

// GLBX: channel taken by the Digidrum track of each chip (0 = A to 2 = C; 16 chips), scale of the scale-locked
// slides (u16 12-bit mask, u8 tonic 0-11), then the points of the Custom slide curve as f32.
void writeGlobal(Writer& w, const GlobalParams& g) {
    for (const uint8_t c : g.digidrumChannel) w.u8(c);
    w.u16(g.scaleMask);
    w.u8(g.scaleRoot);
    for (float v : g.slideTable) w.f32(v);
    w.u16(g.fx.bypassMask);  // MASTER FX's effects bypassed one by one; its solo is never written
    for (const uint8_t k : g.strip.order) w.u8(k);  // the order of the mastering stages
}

// The GLBX chunk read back, in the order of writeGlobal; each field read only when present (older states stop early).
void readGlobal(Reader r, GlobalParams& g) {
    if (r.has(g.digidrumChannel.size()))
        for (uint8_t& c : g.digidrumChannel) c = r.u8();
    if (r.has(2)) g.scaleMask = r.u16();
    if (r.has(1)) g.scaleRoot = r.u8();
    if (r.has(4 * kSlideTablePoints))
        for (auto& v : g.slideTable) v = r.f32();
    if (r.has(2)) g.fx.bypassMask = uint16_t(r.u16() & ((1u << ymengine::kFxBlocks) - 1));
    if (r.has(3)) {
        std::array<uint8_t, 3> o{};
        for (uint8_t& k : o) k = r.u8();
        g.strip.order = ymengine::masterStageOrder(o);
    }
}

// ---- Sequencer ----

// Rows of a pattern track in the state: the 16 rows of the prototype (ymseq::Row up to TON), then for each chord
// voice its note, its octave and its duration (16 to 36, voices 2 to 8), then the later rows in the order
// of ymseq::Row (37: INS, 38 to 43: the CMD rows Xyz, Sxx, Rxx, Zxx, Txx, Vxx; 44 to 52: Axy, Pxy, Dxx, Cxx,
// Bxy, Nxy, Exx, Oxx, Fxx; 53 to 55: Lxx, Mxx, Jxx, twelfth DAW test; 56 to 58: Gxx, Kxx, Qxx; 59
// and 60: Ixx and Wxx, the FX and SND rows; 61 and 62: Yxx and Uxx, the effects of their cells; in earlier versions
// the first CMD row held every kind of command: a command read there goes to the row of its kind). Xyz and Pxy are retired:
// their rows are no longer written and a value read for them is dropped. An older state may lack the last
// ones; an older version ignores their ids. The ARP flags (row 3) and the Txx of a state written before the twelfth DAW test become
// Jxx and the BPM row of the pattern.
constexpr int kChordRow0 = ymseq::kProtoRows;
constexpr int kChordRowEnd = kChordRow0 + 3 * ymseq::kExtraVoices;
constexpr int kStateRows = kLaneRows;
static_assert(kLaneRows == kChordRowEnd + ymseq::kRowCount - ymseq::kProtoRows);
// The ymseq::Row of a state row after the chord voices' (INS, then the CMD rows).
constexpr ymseq::Row laterRow(int id) noexcept { return ymseq::Row(ymseq::kProtoRows + id - kChordRowEnd); }

// Range and empty value of a state row (PATN id), used by setLaneCell to clamp a cell (or empty it, `drop`).
struct RowRange {
    int lo, hi, empty;
    bool drop = false;  // value out of range: empty cell rather than clamped (unknown command)
};
RowRange rowRange(int id) noexcept {
    using ymseq::Row;
    if (id >= kChordRowEnd) {
        switch (laterRow(id)) {
        case Row::Ins: return {0, ymseq::kInstrumentMax, 0};
        default:
            if (ymseq::isCmdRow(laterRow(id))) return {0, ymengine::kSeqCmdMax, 0, true};  // letter × 256 + xx
            return {0, 0, 0};
        }
    }
    if (id >= kChordRow0) {
        switch ((id - kChordRow0) % 3) {
        case 0: return {-1, 12, -1};            // note (relative, or percussion row)
        case 1: return {-3, 9, 0};              // octave code (OCT of the percussion: -3 to +3)
        default: return {0, ymseq::kSteps, 0};  // duration in steps (0: one step)
        }
    }
    switch (Row(id)) {
    case Row::Pat: return {-1, 12, -1};
    case Row::Vol: return {0, ymengine::kSeqVolFull, 15};  // (an F set on a held step)
    case Row::Mix: return {0, ymengine::kSeqMixMax, 0};  // Env entries
    case Row::Slt: return {0, 8, 0};
    case Row::Fx: return {0, ymengine::kSeqFxMax, 0};  // FM Voice, 5
    case Row::Oct: return {-3, 9, 0};
    case Row::Gat: return {0, 100, 0};
    case Row::Pnr: return {0, 201, 0};  // 0, or v·10 + 101 for v from -10 to +10
    case Row::Rtg: return {0, 3, 0};
    case Row::Cnd: return {0, 7, 0};
    case Row::Slc: return {0, 12, 0};
    case Row::Ton: return {-12, 12, 0};
    default: return {0, 1, 0};  // HLD, SLD, ARP, CUT
    }
}

// Cell of state row `id` at step s: rows of ymseq::Row through Lane::get and set; the chord rows 16 to 30 go
// directly to the arrays of voices 2 to 8 (three rows per voice: note, octave, duration).
int cellOf(const ymseq::Lane& l, int id, int s) noexcept {
    if (id < kChordRow0) return l.get(ymseq::Row(id), s);
    if (id >= kChordRowEnd) return l.get(laterRow(id), s);
    const size_t v = size_t((id - kChordRow0) / 3), i = size_t(s);
    switch ((id - kChordRow0) % 3) {
    case 0: return l.vpat[v][i];
    case 1: return l.voct[v][i];
    default: return l.vdur[v][i];
    }
}

// Writes `value` at step s of state row `id`: a row of the lane, or the note, octave or duration of a chord voice.
void putCell(ymseq::Lane& l, int id, int s, int value) noexcept {
    if (id < kChordRow0) return l.set(ymseq::Row(id), s, value);
    if (id >= kChordRowEnd) return l.set(laterRow(id), s, value);
    const size_t v = size_t((id - kChordRow0) / 3), i = size_t(s);
    switch ((id - kChordRow0) % 3) {
    case 0: l.vpat[v][i] = int16_t(value); break;
    case 1: l.voct[v][i] = int8_t(value); break;
    default: l.vdur[v][i] = uint16_t(value); break;
    }
}

// A pattern track: the count of non-empty rows comes first, hence a first pass that counts the cells of each row
// (kept for the second, which writes them: optimisation review 22/11/2026, O9).
void writeLane(Writer& w, const ymseq::Lane& l) {
    std::array<uint16_t, kStateRows> count{};
    uint8_t rows = 0;
    for (int id = 0; id < kStateRows; ++id) {
        const int empty = rowRange(id).empty;
        uint16_t cells = 0;
        for (int s = 0; s < ymseq::kSteps; ++s) cells = uint16_t(cells + (cellOf(l, id, s) != empty));
        count[size_t(id)] = cells;
        rows = uint8_t(rows + (cells != 0));
    }
    w.u8(rows);
    for (int id = 0; id < kStateRows; ++id) {
        const uint16_t cells = count[size_t(id)];
        if (cells == 0) continue;
        const int empty = rowRange(id).empty;
        w.u8(uint8_t(id));
        w.u16(cells);
        for (int s = 0; s < ymseq::kSteps; ++s) {
            const int v = cellOf(l, id, s);
            if (v == empty) continue;
            w.u8(uint8_t(s));
            w.i16(int16_t(v));
        }
    }
}

// Known rows read and clamped; unknown ids ignored.
void readLane(Reader& r, ymseq::Lane& l) {
    const int rows = r.u8();
    for (int k = 0; k < rows && r.ok(); ++k) {
        const int id = r.u8();
        const int cells = r.u16();
        for (int c = 0; c < cells && r.ok(); ++c) {
            const int s = r.u8();
            const int v = r.i16();
            if (!r.ok() || id >= kStateRows) continue;
            setLaneCell(l, id, s, v);
        }
    }
}

// The content of the SEQS chunk (layout in State.h), and its reader below.
void writeSeqSettings(Writer& w, const GlobalParams& g, const ymseq::Project& p) {
    w.u8(uint8_t(g.seqClock));
    w.u8(g.resolution);
    // Fade of CUT: Loop from: Digidrum priority Note.
    w.u8(uint8_t((g.loop ? 1 : 0) | (g.songMode ? 2 : 0) | (g.metronome ? 4 : 0) | (g.quantizeVbl ? 8 : 0) |
                 (g.cutFade ? 16 : 0) | (g.songFromStart ? 32 : 0) | (g.digiNoteFirst ? 64 : 0)));
    w.u8(g.sigNum);
    w.u8(g.sigDen);
    w.u8(uint8_t(p.current));
    w.u8(uint8_t(p.viewBank));
    for (int b : p.bankLast) w.u8(uint8_t(b));
    for (int k = 0; k < ymseq::kPatterns; k += 32) {  // 256 patterns
        uint32_t bits = 0;
        for (int b = 0; b < 32; ++b) bits |= uint32_t(p.used.test(size_t(k + b))) << b;
        w.u32(bits);
    }
    w.u8(uint8_t(ymseq::kTracks));
    for (const ymseq::TrackSeq& t : p.tracks) {
        w.u8(uint8_t(t.octave));
        w.u16(uint16_t(t.length));
    }
    w.u8(g.metronomeLevel);
    w.u8(g.cutFadeMs);
    w.u8(g.arpDivision);
    for (const ymseq::TrackSeq& t : p.tracks) w.u8(uint8_t(t.fxColumns));  // Tracker
    for (const ymseq::TrackSeq& t : p.tracks) w.u8(uint8_t(t.voiceColumns));  // Tracker
    for (const ymseq::TrackSeq& t : p.tracks) w.u16(uint16_t(t.rowColumns));  // Tracker
    for (const ymseq::TrackSeq& t : p.tracks) w.u8(t.collapsed ? 1 : 0);  // Tracker
    for (const ymseq::TrackSeq& t : p.tracks) w.u8(uint8_t(t.division + 1));  // polymetry 2
    for (const ymseq::TrackSeq& t : p.tracks) w.u8(t.autoHidden ? 1 : 0);  // Sequencer window
    for (const ymseq::TrackSeq& t : p.tracks) {  // polymetry
        w.u8(uint8_t(t.phase));
        w.u8(uint8_t(t.restart));
    }
    w.u8(p.trackerMergeDigi ? 1 : 0);  // Tracker: Merge Digi
    for (const ymseq::TrackSeq& t : p.tracks) w.u8(uint8_t(t.stepVol));
}

void readSeqSettings(Reader r, GlobalParams& g, ymseq::Project& p) {
    if (r.has(5)) {
        g.seqClock = SeqClock(std::min<int>(r.u8(), int(SeqClock::Host)));
        g.resolution = r.u8();
        const uint8_t f = r.u8();
        g.loop = (f & 1) != 0;
        g.songMode = (f & 2) != 0;
        g.metronome = (f & 4) != 0;
        g.quantizeVbl = (f & 8) != 0;
        g.cutFade = (f & 16) != 0;
        g.songFromStart = (f & 32) != 0;
        g.digiNoteFirst = (f & 64) != 0;
        g.sigNum = r.u8();
        g.sigDen = r.u8();
    }
    if (r.has(2)) {
        p.current = r.u8();
        p.viewBank = r.u8();
    }
    if (r.has(ymseq::kBanks))
        for (int& b : p.bankLast) b = r.u8();
    if (r.has(ymseq::kPatterns / 8)) {
        p.used.reset();
        for (int k = 0; k < ymseq::kPatterns; k += 32) {
            const uint32_t bits = r.u32();
            for (int b = 0; b < 32; ++b) p.used.set(size_t(k + b), (bits >> b & 1) != 0);
        }
    }
    const int count = r.has(1) ? r.u8() : 0;
    for (int t = 0; t < count && r.has(3); ++t) {
        const int octave = r.u8();
        const int length = r.u16();
        if (t >= ymseq::kTracks) continue;
        p.tracks[size_t(t)].octave = octave;
        p.tracks[size_t(t)].length = length;
    }
    g.metronomeLevel = r.has(1) ? uint8_t(std::min<int>(r.u8(), 100)) : 100;  // full level before
    // 5 ms before
    g.cutFadeMs = uint8_t(r.has(1) ? std::clamp<int>(r.u8(), 1, ymengine::kCutFadeMsMax) : ymengine::kCutFadeMsDefault);
    // the division of the arpeggio, in half pulses; 1/16 before, or for a value outside kArpDivisionTicks.
    g.arpDivision = kArpDivisionTicks[size_t(arpDivisionIndex(r.has(1) ? r.u8() : 12))];
    // Effect columns of the Tracker: 2 by default.
    for (ymseq::TrackSeq& t : p.tracks) t.fxColumns = r.has(1) ? std::clamp<int>(r.u8(), 1, ymseq::kTrackerFxMax) : 2;
    // Chord voice columns of the Tracker: none by default.
    for (ymseq::TrackSeq& t : p.tracks) t.voiceColumns = r.has(1) ? std::clamp<int>(r.u8(), 0, ymseq::kExtraVoices) : 0;
    // Piano Roll rows unfolded in the Tracker: none by default.
    for (ymseq::TrackSeq& t : p.tracks) t.rowColumns = r.has(2) ? r.u16() & ((1 << ymseq::kTrackerRows) - 1) : 0;
    // Tracks reduced to their note column in the Tracker: none by default.
    for (ymseq::TrackSeq& t : p.tracks) t.collapsed = r.has(1) && r.u8() != 0;
    // The division of the tracks' steps: the Song's by default.
    for (ymseq::TrackSeq& t : p.tracks) t.division = r.has(1) ? int(r.u8()) - 1 : -1;
    // Automation lanes hidden in the Sequencer window: none by default.
    for (ymseq::TrackSeq& t : p.tracks) t.autoHidden = r.has(1) && r.u8() != 0;
    for (ymseq::TrackSeq& t : p.tracks) {
        t.phase = r.has(1) ? r.u8() : 0;
        t.restart = r.has(1) ? r.u8() : 0;
    }
    p.trackerMergeDigi = r.has(1) && r.u8() != 0;  // Tracker: Merge Digi, off by default
    // The tracks' own Step volume: the project's by default.
    for (ymseq::TrackSeq& t : p.tracks) t.stepVol = r.has(1) ? r.u8() : 0;
}

}  // namespace

static_assert(int(ymseq::SongKind::Rest) == int(SeqSongKind::Rest) && int(ymseq::SongKind::NoteOff) ==
                  int(SeqSongKind::NoteOff) && int(ymseq::SongKind::Loop) == int(SeqSongKind::Loop));

// The lanes are shared pointers: the engine's patterns point to the rows of the model without copying them. The
// Song entries are clamped to what the engine accepts.
void fillSequence(const ymseq::Project& p, SeqData& out) {
    for (int i = 0; i < ymseq::kPatterns; ++i) {
        const ymseq::Pattern& src = p.patterns[size_t(i)];
        SeqPattern& dst = out.patterns[size_t(i)];
        dst.steps = src.steps;
        for (int t = 0; t < ymseq::kTracks; ++t) dst.lanes[size_t(t)] = src.lanes[size_t(t)];
        dst.bpm = src.bpm;
        dst.followAfter = src.followAfter;
        dst.followAction = uint8_t(std::min<int>(src.followAction, kSeqFollows - 1));
    }
    out.sessionQuant = SeqLaunchQuant(std::clamp(p.session.quant, 0, kSeqLaunchQuants - 1));
    out.sessionLegato = p.session.legato;
    out.sessionProgram = p.session.program;
    out.song.clear();
    out.song.reserve(p.song.entries.size());
    for (const ymseq::SongEntry& e : p.song.entries)
        out.song.push_back({uint8_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1)),
                            uint16_t(std::clamp(e.rep, 1, ymseq::kSongRepeatMax)),
                            uint16_t(std::clamp(e.bpm, 0, ymseq::kSongBpmMax)), SeqSongKind(e.kind),
                            uint16_t(std::clamp(e.arg, 0, 65535)),
                            int8_t(std::clamp(e.transpose, -ymseq::kSongTransposeMax, ymseq::kSongTransposeMax)),
                            [&e] {
                                std::vector<std::pair<uint8_t, int16_t>> v;
                                if (e.kind == ymseq::SongKind::Pattern)
                                    for (const auto& [t, pat] : e.tracks)
                                        if (t >= 0 && t < ymseq::kTracks)
                                            v.emplace_back(uint8_t(t), int16_t(std::clamp(pat, -1, ymseq::kPatterns - 1)));
                                return v;
                            }(),
                            [&e] {
                                std::vector<std::pair<uint8_t, uint8_t>> v;
                                if (e.kind == ymseq::SongKind::Pattern)
                                    for (const auto& [t, pct] : e.volume)
                                        if (t >= 0 && t < ymseq::kTracks)
                                            v.emplace_back(uint8_t(t), uint8_t(std::clamp(pct, 0, 100)));
                                return v;
                            }(),
                            uint8_t(e.kind == ymseq::SongKind::Loop ? 0 : std::clamp(e.speed, 0, ymseq::kSongSpeedMax))});
    out.songRestart = uint16_t(std::clamp(p.song.restartIndex(), 0, 65535));
    std::tie(out.cycleFrom, out.cycleTo) = p.song.cycleRange();
    out.stepFx = p.stepFx;  // effects of the FX and SND cells
    out.stepMaster = p.stepMaster;
    out.pitchTables.clear();  // the bank of pitch tables
    for (const ymseq::PitchSlot& s : p.pitchBank) out.pitchTables.push_back(s.table);
}

std::string cleanTrackName(std::string_view name) {
    std::string out;
    for (char c : name)
        if (c >= 0x20 && c <= 0x7e) out += c;
    const size_t a = out.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    out = out.substr(a, out.find_last_not_of(' ') - a + 1);
    if (out.size() > kTrackNameMax) {
        out.resize(kTrackNameMax);
        out.erase(out.find_last_not_of(' ') + 1);  // a cut that ends on a space does not keep it
    }
    return out;
}

// The effects of a track, each setting in its range, non-finite ones at their default.
void sanitizeFx(TrackFx& t) {
    const TrackFx d;
    FxParams& f = t.fx;
    const FxParams& e = d.fx;
    f.filter = FilterType(std::min<int>(int(f.filter), kFilterTypes - 1));
    f.cutoffHz = clampFinite(f.cutoffHz, kFxCutoffMin, kFxCutoffMax, e.cutoffHz);
    f.resonance = clampFinite(f.resonance, 0, 1, e.resonance);
    f.phaserRate = clampFinite(f.phaserRate, kFxSweepRateMin, kFxSweepRateMax, e.phaserRate);
    f.phaserDepth = clampFinite(f.phaserDepth, 0, 1, e.phaserDepth);
    f.phaserFeedback = clampFinite(f.phaserFeedback, -1, 1, e.phaserFeedback);
    f.phaserMix = clampFinite(f.phaserMix, 0, 1, e.phaserMix);
    f.flangerRate = clampFinite(f.flangerRate, kFxSweepRateMin, kFxSweepRateMax, e.flangerRate);
    f.flangerDepth = clampFinite(f.flangerDepth, 0, 1, e.flangerDepth);
    f.flangerFeedback = clampFinite(f.flangerFeedback, -1, 1, e.flangerFeedback);
    f.flangerMix = clampFinite(f.flangerMix, 0, 1, e.flangerMix);
    f.drive = clampFinite(f.drive, 0, 1, e.drive);
    f.wow = clampFinite(f.wow, 0, 1, e.wow);
    f.chorusMode = ChorusMode(std::min<int>(int(f.chorusMode), kChorusModes - 1));
    f.chorusRate = clampFinite(f.chorusRate, kFxChorusRateMin, kFxChorusRateMax, e.chorusRate);
    f.chorusDepth = clampFinite(f.chorusDepth, 0, 1, e.chorusDepth);
    f.chorusMix = clampFinite(f.chorusMix, 0, 1, e.chorusMix);
    f.reverbSize = clampFinite(f.reverbSize, 0, 1, e.reverbSize);
    f.reverbDamp = clampFinite(f.reverbDamp, 0, 1, e.reverbDamp);
    f.reverbMix = clampFinite(f.reverbMix, 0, 1, e.reverbMix);
    f.thresholdDb = clampFinite(f.thresholdDb, kFxThresholdMin, kFxThresholdMax, e.thresholdDb);
    f.ratio = clampFinite(f.ratio, kFxRatioMin, kFxRatioMax, e.ratio);
    f.attackMs = clampFinite(f.attackMs, kFxAttackMin, kFxAttackMax, e.attackMs);
    f.releaseMs = clampFinite(f.releaseMs, kFxReleaseMin, kFxReleaseMax, e.releaseMs);
    f.makeupDb = clampFinite(f.makeupDb, 0, kFxMakeupMax, e.makeupDb);
    for (uint8_t* div : {&f.phaserDiv, &f.flangerDiv, &f.chorusDiv})
        *div = uint8_t(std::min<int>(*div, kLfoDivisions - 1));
    f.driveType = DriveType(std::min<int>(int(f.driveType), kDriveTypes - 1));
    f.driveAmount = clampFinite(f.driveAmount, 0, 1, e.driveAmount);
    f.driveTone = clampFinite(f.driveTone, 0, 1, e.driveTone);
    f.driveMix = clampFinite(f.driveMix, 0, 1, e.driveMix);
    f.order = fxOrder(f.order);
    f.compMix = clampFinite(f.compMix, 0, 1, e.compMix);
    f.gateThresholdDb = clampFinite(f.gateThresholdDb, kFxGateThresholdMin, 0, e.gateThresholdDb);
    f.gateRangeDb = clampFinite(f.gateRangeDb, 0, kFxGateRangeMax, e.gateRangeDb);
    f.gateAttackMs = clampFinite(f.gateAttackMs, 0.1, 500, e.gateAttackMs);
    f.gateReleaseMs = clampFinite(f.gateReleaseMs, 1, 5000, e.gateReleaseMs);
    f.eqLowHz = clampFinite(f.eqLowHz, kFxEqLowMin, kFxEqLowMax, e.eqLowHz);
    f.eqMidHz = clampFinite(f.eqMidHz, kFxEqMidMin, kFxEqMidMax, e.eqMidHz);
    f.eqHighHz = clampFinite(f.eqHighHz, kFxEqHighMin, kFxEqHighMax, e.eqHighHz);
    for (double* g : {&f.eqLowDb, &f.eqMidDb, &f.eqHighDb}) *g = clampFinite(*g, -kFxEqDbMax, kFxEqDbMax, 0);
    f.eqMidQ = clampFinite(f.eqMidQ, kFxEqQMin, kFxEqQMax, e.eqMidQ);
    f.crushBits = clampFinite(f.crushBits, kFxCrushBitsMin, kFxCrushBitsMax, e.crushBits);
    f.crushDown = clampFinite(f.crushDown, 1, kFxCrushDownMax, e.crushDown);
    f.crushMix = clampFinite(f.crushMix, 0, 1, e.crushMix);
    f.delayMs = clampFinite(f.delayMs, kFxDelayMinMs, kFxDelayMaxMs, e.delayMs);
    f.delayFeedback = clampFinite(f.delayFeedback, 0, kFxDelayFeedbackMax, e.delayFeedback);
    f.delayMix = clampFinite(f.delayMix, 0, 1, e.delayMix);
    f.delayDiv = uint8_t(std::min<int>(f.delayDiv, kDelayDivisions - 1));
    f.widthAmount = clampFinite(f.widthAmount, 0, kFxWidthMax, e.widthAmount);
    f.haasMs = clampFinite(f.haasMs, 0, kFxHaasMaxMs, e.haasMs);
    f.filterMix = clampFinite(f.filterMix, 0, 1, e.filterMix);
    f.tapeMix = clampFinite(f.tapeMix, 0, 1, e.tapeMix);
    f.bypassMask = uint16_t(f.bypassMask & ((1u << kFxBlocks) - 1));
    if (f.solo >= kFxBlocks) f.solo = kFxNoSolo;  // kept: a setting of the editor's moment, never written
    f.sideChain = int8_t(std::clamp<int>(f.sideChain, -1, kTracks - 1));
    t.envOct = clampFinite(t.envOct, -kFxEnvOctMax, kFxEnvOctMax, d.envOct);
    t.envAttackMs = clampFinite(t.envAttackMs, 1, kFxEnvMsMax, d.envAttackMs);
    t.envDecayMs = clampFinite(t.envDecayMs, 1, kFxEnvMsMax, d.envDecayMs);
    t.envSustain = clampFinite(t.envSustain, 0, 1, d.envSustain);
    t.envReleaseMs = clampFinite(t.envReleaseMs, 1, kFxEnvMsMax, d.envReleaseMs);
    t.keyTrack = clampFinite(t.keyTrack, 0, 1, d.keyTrack);
    t.mix = clampFinite(t.mix, 0, 1, d.mix);
    t.echoPlace = std::min<uint8_t>(t.echoPlace, kFxBlocks);
}

void sanitize(TrackParams& t) {
    TrackPatch& p = t.patch;
    p.digidrumSlot = uint8_t(std::min<int>(p.digidrumSlot, kDigidrumPads - 1));
    for (auto& v : p.digiPads) v = uint8_t(std::min<int>(v, kDigidrumSlotsMax - 1));
    p.dmaSlot = int16_t(std::clamp<int>(p.dmaSlot, -1, kDmaSlotsMax - 1));
    p.ornamentLength = uint8_t(std::clamp<int>(p.ornamentLength, 1, kOrnamentSteps));
    p.ornamentRate = uint8_t(std::clamp<int>(p.ornamentRate, 1, 4));
    // the release part inside the table, the loop point before it; the rows' own length and speed in range.
    if (p.ornamentRelease >= p.ornamentLength) p.ornamentRelease = 0;
    p.ornamentLoopStart = uint8_t(std::min<int>(p.ornamentLoopStart,
                                                (p.ornamentRelease ? p.ornamentRelease : p.ornamentLength) - 1));
    p.ornamentNoiseLen = uint8_t(std::min<int>(p.ornamentNoiseLen, kOrnamentSteps));
    p.ornamentVolLen = uint8_t(std::min<int>(p.ornamentVolLen, kOrnamentSteps));
    p.ornamentNoiseRate = uint8_t(std::min<int>(p.ornamentNoiseRate, 4));
    p.ornamentVolRate = uint8_t(std::min<int>(p.ornamentVolRate, 4));
    for (auto& v : p.ornamentPitch) v = int8_t(std::clamp<int>(v, -kOrnamentSemis, kOrnamentSemis));
    // One of the menu's, wide enough for the steps: an edit, an import or a loaded sound that goes past it
    // widens it, and it stays so when those steps go.
    p.ornamentRange = uint8_t(ornamentRangeOf(p));
    for (auto& v : p.ornamentNoise) v = v ? 1 : 0;
    for (auto& v : p.ornamentVolume) v = uint8_t(std::min<int>(v, 15));
    for (auto& v : p.rows.period) v = int8_t(std::clamp<int>(v, -kPeriodDeltaMax, kPeriodDeltaMax));
    for (auto& v : p.rows.noise) v = uint8_t(std::min<int>(v, 31));
    for (auto& v : p.rows.mix) v = uint8_t(std::min<int>(v, kChannelModes));
    for (auto& v : p.rows.gen) v = uint8_t(std::min<int>(v, kSeqGens - 1));
    for (auto& v : p.rows.fix) v = v ? 1 : 0;
    for (auto& v : p.rows.env) v = int8_t(std::clamp<int>(v, -kEnvRowSemis, kEnvRowSemis));
    for (auto& v : p.rows.envPer) v = int8_t(std::clamp<int>(v, -kPeriodDeltaMax, kPeriodDeltaMax));
    for (auto& v : p.rows.timer) v = int16_t(std::clamp<int>(v, -kTimerRowCents, kTimerRowCents));
    for (auto& v : p.rows.sidDepth) v = int8_t(std::clamp<int>(v, -kSidDepthMax, kSidDepthMax));
    for (auto& v : p.rows.buzzFm) v = int8_t(std::clamp<int>(v, -kBuzzFmMax, kBuzzFmMax));
    // Chip vibrato: the steps past the cycle hold nothing, so that two same cycles compare equal.
    p.chipVib.length = uint8_t(std::min<int>(p.chipVib.length, ymengine::kChipVibSteps));
    for (size_t i = 0; i < p.chipVib.delta.size(); ++i)
        p.chipVib.delta[i] = i < p.chipVib.length
                                 ? int8_t(std::clamp<int>(p.chipVib.delta[i], -kPeriodDeltaMax, kPeriodDeltaMax))
                                 : int8_t(0);
    p.timerHz = std::isfinite(p.timerHz) ? ownTimerHz(p.timerHz) : 0.0;
    p.fixedNote = uint8_t(std::min<int>(p.fixedNote, 127));
    p.detuneCents = clampFinite(p.detuneCents, -kDetuneMaxCents, kDetuneMaxCents, 0.0);
    p.analogCents = clampFinite(p.analogCents, 0.0, kAnalogMaxCents, 0.0);
    p.link = uint16_t(std::min<int>(p.link, kInstruments));
    p.pitchMatrix &= kPitchMatrixAll;
    for (auto& v : p.sidWave) v = uint8_t(std::min<int>(v, 15));
    p.sidWaveLen = uint8_t(p.sidWaveLen < 2 ? kSidSquareSteps : std::min<int>(p.sidWaveLen, kSidWaveSteps));
    p.sidForm = sidFormOf(int(p.sidForm));
    p.sidWidth = uint8_t(std::clamp<int>(p.sidWidth, 1, kSidWidthMax));
    for (auto& v : p.fmWave) v = uint8_t(std::min<int>(v, kFmMultipleCount - 1));
    p.fmWaveLen = uint8_t(std::clamp<int>(p.fmWaveLen, 1, kSidWaveSteps));
    p.fmScale = fmScaleOf(int(p.fmScale));
    for (auto& v : p.fmSemi) v = uint8_t(std::min<int>(v, kFmSemitoneMax));
    for (auto& v : p.buzzShapes) v = uint8_t(std::min<int>(v, ymengine::kBuzzHold));
    for (auto& v : p.buzzSemis) v = uint8_t(std::min<int>(v, kFmSemitoneMax));
    p.buzzBShape = uint8_t(p.buzzBShape & 15);
    p.buzzBCents = std::isfinite(p.buzzBCents)
                       ? float(std::clamp(double(p.buzzBCents), -kBuzzBCentsMax, kBuzzBCentsMax))
                       : 0.0f;
    p.buzzLen = uint8_t(std::min<int>(p.buzzLen, kBuzzSteps));
    p.envRatioN = uint8_t(std::clamp<int>(p.envRatioN, 1, kEnvRatioMax));
    p.envRatioD = uint8_t(std::clamp<int>(p.envRatioD, 1, kEnvRatioMax));
    p.envFineCents = clampFinite(p.envFineCents, -kEnvFineMax, kEnvFineMax, 0.0);
    for (TrackLfo* l : {&p.lfo, &p.lfo2}) {  // the two LFOs
        l->shape = LfoShape(std::min<int>(int(l->shape), kLfoShapes - 1));
        l->target = LfoTarget(std::min<int>(int(l->target), kLfoTargets - 1));
        if (l == &p.lfo && lfoTargetLfo(l->target)) l->target = LfoTarget::Volume;  // LFO 2's only
        l->hz = clampFinite(l->hz, kLfoMinHz, kLfoMaxHz, TrackLfo{}.hz);
        l->division = uint8_t(std::min<int>(l->division, kLfoDivisions - 1));
        l->depth = clampFinite(l->depth, 0.0, double(kLfoDepthMax[size_t(l->target)]), 0.0);
        l->phase = std::isfinite(l->phase) ? l->phase - std::floor(l->phase) : 0.0;
        if (l->phase >= 1.0) l->phase = 0.0;  // a tiny negative one rounds to 1.0: in [0, 1)
        l->fxParam = uint8_t(std::min<int>(l->fxParam, kFxModCount - 1));
    }
    sanitizeFx(p.fx);  // effects of the track
    p.subOct = uint8_t(std::min<int>(p.subOct, kSubOctMax));  // sub-oscillator
    p.subVolume = uint8_t(std::min<int>(p.subVolume, 15));
    p.echo.division = uint8_t(std::min<int>(p.echo.division, kDelayDivisions - 1));
    p.echo.repeats = uint8_t(std::clamp<int>(p.echo.repeats, 1, kEchoRepeatsMax));
    p.echo.drop = uint8_t(std::min<int>(p.echo.drop, kEchoDropMax));
    p.echo.target = int8_t(std::clamp<int>(p.echo.target, -1, kTracks - 1));
    p.glideMs = uint16_t(std::min<int>(p.glideMs, kGlideMsMax));  // articulation
    p.sweepSemis = int8_t(std::clamp<int>(p.sweepSemis, -kSweepSemisMax, kSweepSemisMax));
    p.sweepMs = uint16_t(std::clamp<int>(p.sweepMs, 1, kSweepMsMax));
    p.attackNoise = uint8_t(std::min<int>(p.attackNoise, kAttackNoiseMax));
    p.vibDelayMs = uint16_t(std::min<int>(p.vibDelayMs, kVibDelayMsMax));
    t.arp.mode = ArpMode(std::min<int>(int(t.arp.mode), kArpModeCount - 1));
    t.arp.octaves = uint8_t(std::clamp<int>(t.arp.octaves, 1, kArpOctavesMax));
    for (auto& v : t.arp.table) v = int8_t(std::clamp<int>(v, kArpOffsetMin, kArpOffsetMax));
    t.arp.length = uint8_t(std::clamp<int>(t.arp.length, 1, kArpSteps));
    t.arp.octDir = ArpOctDir(std::min<int>(int(t.arp.octDir), int(ArpOctDir::Both)));
    t.arp.swing = uint8_t(std::min<int>(t.arp.swing, kArpSwingMax));
    for (auto& v : t.arp.vol) v = uint8_t(std::min<int>(v, 15));
    for (auto& v : t.arp.gate) v = uint8_t(std::clamp<int>(v, kArpGateMin, 100));
    for (auto& v : t.arp.ratchet) v = uint8_t(std::clamp<int>(v, 1, kArpRatchetMax));
}

// ------------------------------------------------------------------------------------------- slots

int slotMax(SlotKind kind) noexcept {
    return kind == SlotKind::Instruments ? kInstruments : kind == SlotKind::Digidrums ? kDigidrumSlotsMax : kDmaSlotsMax;
}

int lastUsedSlot(const NonParamState& s, SlotKind kind) noexcept {
    for (int k = slotMax(kind) - 1; k >= 0; --k) {
        const size_t i = size_t(k);
        const bool used = kind == SlotKind::Instruments ? s.instruments[i].used
                          : kind == SlotKind::Digidrums
                              ? !s.digidrums[i].empty() || !s.digiSlots[i].name.empty() || !s.digiSlots[i].source.empty()
                              : !s.dmaSamples[i].empty() || !s.dmaNames[i].empty();
        if (used) return k;
    }
    return -1;
}

int slotCount(const NonParamState& s, SlotKind kind) noexcept {
    const int set = s.slotCounts[size_t(kind)];
    return std::clamp(std::max(set, lastUsedSlot(s, kind) + 1), 1, slotMax(kind));
}

// Whatever comes from a state or a file goes through here: every field brought into the range the engine and the
// editor expect, non-finite numbers replaced by their default.
// A Song's curves: known parameters (automatable) or the tempo, one curve each, kAutoLanesMax at most; the
// points sorted, one per step, kAutoPointsMax at most, their values in the parameter's range, shapes known.
void sanitizeAutomation(ymseq::Song& sg) {
    auto& lanes = sg.automation;
    std::vector<int> seen;
    std::erase_if(lanes, [&seen](const ymseq::AutoLane& l) {
        const bool known = l.param == ymseq::kAutoTempo || l.param == ymseq::kAutoTicks ||
                           (l.param >= 0 && l.param < kParamCount && paramSpec(l.param).automatable);
        if (!known || std::find(seen.begin(), seen.end(), l.param) != seen.end()) return true;
        seen.push_back(l.param);
        return false;
    });
    if (lanes.size() > size_t(ymseq::kAutoLanesMax)) lanes.resize(size_t(ymseq::kAutoLanesMax));
    for (ymseq::AutoLane& l : lanes) {
        auto& pts = l.points;
        std::stable_sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a.step < b.step; });
        pts.erase(std::unique(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a.step == b.step; }),
                  pts.end());
        if (pts.size() > size_t(ymseq::kAutoPointsMax)) pts.resize(size_t(ymseq::kAutoPointsMax));
        for (ymseq::AutoPoint& p : pts) {
            p.step = std::max(0, p.step);
            if (!std::isfinite(p.value)) p.value = 0;
            p.value = l.param == ymseq::kAutoTempo ? std::clamp(p.value, float(ymseq::kSongBpmMin), float(ymseq::kSongBpmMax))
                      : l.param == ymseq::kAutoTicks  // whole ticks
                          ? std::round(std::clamp(p.value, 1.0f, float(ymseq::kSongSpeedMax)))
                          : clampToSpec(paramSpec(l.param), p.value);
            if (int(p.shape) >= ymseq::kAutoShapes) p.shape = ymseq::AutoShape::Linear;
            p.tension = p.shape == ymseq::AutoShape::Curve ? std::clamp(p.tension, -ymseq::kAutoTensionMax, ymseq::kAutoTensionMax) : 0;
        }
    }
    std::erase_if(lanes, [](const ymseq::AutoLane& l) { return l.points.empty(); });
}

void sanitize(NonParamState& s) {
    for (TrackParams& t : s.tracks) sanitize(t);
    s.seq.unshareLanes();  // the switches of a pattern change never hang on lanes shared by two patterns
    // Effects of the FX and SND cells: at most kStepFxSlots, each setting in its range.
    auto& sf = s.seq.stepFx;
    auto& sm = s.seq.stepMaster;
    if (sf.size() > size_t(kStepFxSlots)) sf.resize(size_t(kStepFxSlots));
    if (sm.size() > size_t(kStepFxSlots)) sm.resize(size_t(kStepFxSlots));
    for (TrackFx& t : sf) sanitizeFx(t);
    // The bank of pitch tables: at most kPitchTables, each row in its range, nothing beyond a table's length
    // (two tables with the same steps are equal), no free slot without a name at the end.
    auto& pb = s.seq.pitchBank;
    if (pb.size() > size_t(ymengine::kPitchTables)) pb.resize(size_t(ymengine::kPitchTables));
    for (ymseq::PitchSlot& x : pb) {
        x.name = cleanInstrumentName(x.name);
        ymengine::PitchTable& t = x.table;
        t.length = uint8_t(std::min<int>(t.length, ymengine::kOrnamentSteps));
        if (!t.length) {
            t = {};
            continue;
        }
        t.rate = uint8_t(std::clamp<int>(t.rate, 1, ymengine::kPitchTableRateMax));
        t.loopStart = uint8_t(t.loop ? std::min<int>(t.loopStart, t.length - 1) : 0);
        for (size_t i = 0; i < size_t(ymengine::kOrnamentSteps); ++i) {
            const bool in = i < t.length;
            t.pitch[i] = in ? int8_t(std::clamp<int>(t.pitch[i], -ymengine::kOrnamentSemis, ymengine::kOrnamentSemis)) : 0;
            t.period[i] = in ? int8_t(std::max<int>(t.period[i], -ymengine::kPeriodDeltaMax)) : 0;
            t.fix[i] = in && t.fix[i] ? 1 : 0;
        }
    }
    while (!pb.empty() && !pb.back().table.length && pb.back().name.empty()) pb.pop_back();
    for (FxParams& f : sm) {
        TrackFx t;
        t.fx = f;
        sanitizeFx(t);
        f = t.fx;
    }
    if (s.view > kViewPlayer) s.view = kViewAuto;
    GlobalParams& g = s.global;
    for (auto& c : g.digidrumChannel) c = uint8_t(std::min<int>(c, 2));
    g.scaleMask &= 0x0fff;
    g.scaleRoot = uint8_t(std::min<int>(g.scaleRoot, 11));
    const GlobalParams gdef{};
    for (size_t i = 0; i < g.slideTable.size(); ++i)
        g.slideTable[i] = float(clampFinite(double(g.slideTable[i]), 0.0, 1.0, double(gdef.slideTable[i])));
    const KitParams kdef = kKitBanks[0].kit;
    for (int k = 0; k < kDrumSlots; ++k) {
        DrumParams& d = s.kit.inst[size_t(k)];
        const DrumParams& dd = kdef.inst[size_t(k)];
        const auto& rg = kKitRanges[size_t(k)];
        d.a = clampFinite(d.a, rg[0].lo, rg[0].hi, dd.a);
        d.b = clampFinite(d.b, rg[1].lo, rg[1].hi, dd.b);
        d.dec = clampFinite(d.dec, rg[2].lo, rg[2].hi, dd.dec);
        d.noise = clampFinite(d.noise, rg[3].lo, rg[3].hi, dd.noise);
        d.vol = clampFinite(d.vol, rg[4].lo, rg[4].hi, dd.vol);
        d.rel = clampFinite(d.rel, 0, ymengine::kDrumRelMsMax, 0);
    }
    for (auto& smp : s.digidrums)
        if (std::any_of(smp.begin(), smp.end(), [](uint8_t v) { return v > 15; })) {
            std::vector<uint8_t> v = smp.vec();
            for (auto& x : v) x = uint8_t(std::min<int>(x, 15));
            smp = std::move(v);
        }
    for (auto& n : s.trackNames) n = cleanTrackName(n);
    for (auto& n : s.trackInstruments)
        if (n > kInstruments) n = 0;
    // DMA bank.
    for (DmaSlot& sl : s.dma.slots) {
        sl.rate = uint8_t(std::min<int>(sl.rate, kDmaRates - 1));
        sl.root = uint8_t(std::min<int>(sl.root, 127));
        sl.cents = std::isfinite(sl.cents) ? std::clamp(sl.cents, -kDmaCentsMax, kDmaCentsMax) : 0.0;
        if (sl.end > 0) sl.start = std::min(sl.start, sl.end);  // frames; End 0: to the end of the sample
    }
    for (auto& n : s.dmaNames) n = cleanDigidrumName(n);
    s.steRam = uint8_t(std::min<size_t>(s.steRam, kSteRamKb.size() - 1));
    if (s.target >= 5) s.target = 0;  // None, maxYMiser, TTrak, YM-Tracker, Arkos Tracker
    for (uint16_t& n : s.slotCounts)
        if (n == 0) n = kSlotCountDefault;  // 1 to 255 (instruments 1 to 4096)
    // Digidrum editor.
    for (DigidrumSlotState& ds : s.digiSlots) {
        ds.name = cleanDigidrumName(ds.name);
        DigidrumSlot& p = ds.play;
        p.rateHz = std::isfinite(p.rateHz) ? std::clamp(p.rateHz, kDigidrumRateMin, kDigidrumRateMax) : kDigidrumRate;
        p.root = uint8_t(std::min<int>(p.root, 127));
        p.cents = std::isfinite(p.cents) ? std::clamp(p.cents, -kDigidrumCentsMax, kDigidrumCentsMax) : 0.0;
        if (p.end > 0) p.start = std::min(p.start, p.end);  // End 0: to the end of the sample
        ds.convert = DigiConvert(std::min<int>(int(ds.convert), int(DigiConvert::YmLevels)));
    }
    for (Instrument& ins : s.instruments) {
        if (!ins.used) {
            ins = Instrument{};
            continue;
        }
        ins.name = cleanInstrumentName(ins.name);
        TrackParams t;
        t.patch = ins.patch;
        t.arp = ins.arp;
        sanitize(t);
        ins.patch = t.patch;
        ins.arp = t.arp;
    }

    // Sequencer: global settings, current pattern, banks, Song, tracks.
    g.seqClock = SeqClock(std::min<int>(int(g.seqClock), int(SeqClock::Host)));
    g.resolution = uint8_t(std::min<int>(g.resolution, kSeqResolutions - 1));
    g.timing = SeqTiming(std::min<int>(int(g.timing), int(SeqTiming::Ticks)));
    g.speed = uint8_t(std::clamp<int>(g.speed, 1, kSpeedMax));
    g.grooveLength = uint8_t(std::clamp<int>(g.grooveLength, 1, kGrooveSteps));
    for (uint8_t& v : g.groove) v = uint8_t(std::min<int>(v, kGrooveMax));
    // Frames played: n of m with n under m and m up to kFramesOfMax, the first frame played; or every frame.
    if (!g.framesOn() || g.framesOf > ymengine::kFramesOfMax) g.framesPlayed = g.framesOf = g.framesPhase = 0;
    else g.framesPhase = g.framesStart();
    // The tune's table of note periods: a clock a chip can have and periods that are not 0, or none.
    if (!(g.noteTable.clockHz >= 100'000.0 && g.noteTable.clockHz <= 16'000'000.0)) g.noteTable = {};
    if (g.noteTable.has())
        for (uint16_t& v : g.noteTable.period) v = std::max<uint16_t>(v, 1);
    const bool sigKnown = std::any_of(ymseq::kSignatures.begin(), ymseq::kSignatures.end(), [&](const auto& sig) {
        return sig.numerator == g.sigNum && sig.denominator == g.sigDen;
    });
    if (!sigKnown) {
        g.sigNum = ymseq::kSignatures[ymseq::kDefaultSignature].numerator;
        g.sigDen = ymseq::kSignatures[ymseq::kDefaultSignature].denominator;
    }
    ymseq::Project& p = s.seq;
    p.current = std::clamp(p.current, 0, ymseq::kPatterns - 1);
    p.pending = p.pending >= 0 && p.pending < ymseq::kPatterns && p.pending != p.current ? p.pending : -1;
    p.used.set(size_t(p.current));
    p.viewBank = std::clamp(p.viewBank, 0, ymseq::kBanks - 1);
    for (int b = 0; b < ymseq::kBanks; ++b)
        p.bankLast[size_t(b)] = std::clamp(p.bankLast[size_t(b)], b * ymseq::kBankSize, (b + 1) * ymseq::kBankSize - 1);
    for (ymseq::Pattern& pat : p.patterns) {
        pat.steps = std::clamp(pat.steps, 1, ymseq::kSteps);
        if (pat.name.size() > size_t(ymseq::kPatternNameMax)) pat.name.resize(size_t(ymseq::kPatternNameMax));
        if (pat.color > kTrackColors) pat.color = 0;
    }
    for (ymseq::Song* sg : [&p] {
             std::vector<ymseq::Song*> v{&p.song};
             for (ymseq::Song& o : p.songBank) v.push_back(&o);
             return v;
         }()) {
    if (sg->name.size() > size_t(ymseq::kSongNameMax)) sg->name.resize(size_t(ymseq::kSongNameMax));
    sanitizeAutomation(*sg);
    bool restart = false;
    for (ymseq::SongEntry& e : sg->entries) {
        e.pat = std::clamp(e.pat, 0, ymseq::kPatterns - 1);
        e.rep = std::clamp(e.rep, 1, ymseq::kSongRepeatMax);
        e.bpm = e.bpm <= 0 ? 0 : std::clamp(e.bpm, ymseq::kSongBpmMin, ymseq::kSongBpmMax);
        // Extended Song: length of the Rest and Note-off entries, entries replayed by a jump; one restart.
        switch (e.kind) {
            case ymseq::SongKind::Pattern: e.arg = 0; break;
            case ymseq::SongKind::Rest:
            case ymseq::SongKind::NoteOff: e.arg = std::clamp(e.arg, 1, ymseq::kSteps); break;
            case ymseq::SongKind::Loop: e.arg = std::clamp(e.arg, 1, ymseq::kSongLoopMax); break;
        }
        if (e.special()) e.pat = 0;
        e.transpose = e.special() ? 0 : std::clamp(e.transpose, -ymseq::kSongTransposeMax, ymseq::kSongTransposeMax);
        if (e.special()) e.tracks.clear(), e.volume.clear();
        std::erase_if(e.volume, [](const auto& kv) {
            return kv.first < 0 || kv.first >= ymseq::kTracks || kv.second < 0 || kv.second >= 100;
        });
        std::erase_if(e.tracks, [&e](const auto& kv) {
            return kv.first < 0 || kv.first >= ymseq::kTracks || kv.second < ymseq::kSongTrackMute ||
                   kv.second >= ymseq::kPatterns || kv.second == e.pat;
        });
        if (e.kind == ymseq::SongKind::Loop) e.bpm = 0;
        e.speed = e.kind == ymseq::SongKind::Loop ? 0 : std::clamp(e.speed, 0, ymseq::kSongSpeedMax);
        e.restart = e.restart && !restart;
        restart = restart || e.restart;
    }
    }
    if (p.songBank.size() > size_t(ymseq::kSongsMax)) {
        // The first 32 Songs kept, in their order: a current Song past them gives its place to the 32nd, which the
        // clamp below emptied.
        if (p.songIndex >= ymseq::kSongsMax) {
            p.song = std::move(p.songBank[size_t(ymseq::kSongsMax - 1)]);
            p.songIndex = ymseq::kSongsMax - 1;
        }
        p.songBank.resize(size_t(ymseq::kSongsMax));
    }
    if (p.songBank.size() == 1) p.songBank.clear();
    p.songIndex = p.songBank.empty() ? 0 : std::clamp(p.songIndex, 0, int(p.songBank.size()) - 1);
    if (!p.songBank.empty()) p.songBank[size_t(p.songIndex)] = ymseq::Song{};
    for (int t = 0; t < kTracks; ++t) {
        ymseq::TrackSeq& ts = p.tracks[size_t(t)];
        ts.octave = std::clamp(ts.octave, 0, 9);
        ts.length = std::clamp(ts.length, 0, ymseq::kSteps);  // a pattern of up to 256 steps (Indus, 13/11/2026 22:02)
        s.tracks[size_t(t)].seq.octave = ts.octave;
        s.tracks[size_t(t)].seq.length = ts.length;
        ts.division = ts.division >= 0 && ts.division < int(ymengine::kSeqResolutions) ? ts.division : -1;
        s.tracks[size_t(t)].seq.division = ts.division;
        // Polymetry: the phase within the track's steps, the restart one of ymengine::SeqRestart.
        ts.phase = std::clamp(ts.phase, 0, ymseq::kSteps - 1);
        ts.restart = ts.restart >= 0 && ts.restart < ymengine::kSeqRestarts ? ts.restart : 0;  // unknown: from the Play
        s.tracks[size_t(t)].seq.phase = ts.phase;
        s.tracks[size_t(t)].seq.restart = ts.restart;
        ts.stepVol = ts.stepVol >= 0 && ts.stepVol < ymengine::kStepVols ? ts.stepVol : 0;
        s.tracks[size_t(t)].seq.stepVol = ts.stepVol;
    }
}

// An instrument's entry without the settings a new track has: read back onto a new track, they are there.
json::Value compactInstrument(json::Value e) {
    static const json::Value kFresh = [] {
        const auto fresh = std::make_unique<NonParamState>();
        const PatchEntry d = snapPatch("", defaultValues(), fresh->tracks[0], 0);
        const json::Value* p = d.find("patch");
        return p ? *p : json::Value::object();
    }();
    const json::Value* patch = e.find("patch");
    if (!patch || !patch->isObject() || !kFresh.isObject()) return e;
    json::Value kept = json::Value::object();
    for (const auto& [key, v] : patch->members())
        if (const json::Value* d = kFresh.find(key); !d || !(*d == v)) kept.set(key, v);
    e.set("patch", std::move(kept));
    return e;
}

// Chunks in the order of State.h. The optional ones are written only when they differ from the default, so that a
// project that does not use a feature gives the same bytes as the version before it.
// KIT, PATN (created patterns), SONG and SNGX (extended Song, written only if an entry is special or marks the
// restart): shared by the state and the binary files.
void writeKit(Writer& w, const ymengine::KitParams& kit) {
    const size_t c = w.begin(kKit);
    for (const DrumParams& d : kit.inst) {
        w.f64(d.a);
        w.f64(d.b);
        w.f64(d.dec);
        w.f64(d.noise);
        w.f64(d.vol);
    }
    // The releases and the choke, after the eight instruments, only when one is set: a kit without them
    // keeps the bytes of the version before.
    const bool rel = kit.choke || std::any_of(kit.inst.begin(), kit.inst.end(), [](const DrumParams& d) { return d.rel != 0; });
    if (rel) {
        for (const DrumParams& d : kit.inst) w.f64(d.rel);
        w.u8(kit.choke ? 1 : 0);
    }
    w.end(c);
}

// The PATN chunk (each created pattern, its non-empty cells only), then PTNM (names, colours) and SESS (Session).
void writePatterns(Writer& w, const ymseq::Project& p) {
    size_t c = w.begin(kPatn);
    w.u16(uint16_t(p.used.count()));  // up to 256
    for (int i = 0; i < ymseq::kPatterns; ++i) {
        if (!p.used.test(size_t(i))) continue;
        const ymseq::Pattern& pat = p.patterns[size_t(i)];
        w.u8(uint8_t(i));
        const size_t pc = w.size() + 4;
        w.u32(0);
        w.u16(uint16_t(pat.steps));
        uint8_t lanes = 0;
        for (int t = 0; t < ymseq::kTracks; ++t) lanes = uint8_t(lanes + (pat.lanes[size_t(t)] && !pat.lane(t).empty()));
        w.u8(lanes);
        for (int t = 0; t < ymseq::kTracks; ++t) {
            if (!pat.lanes[size_t(t)] || pat.lane(t).empty()) continue;
            w.u8(uint8_t(t));
            writeLane(w, pat.lane(t));
        }
        // BPM row of the pattern (twelfth DAW test, item 150), after the tracks and only when it holds a tempo: earlier
        // versions stop before it.
        const auto bpmCells = uint16_t(std::count_if(pat.bpm.begin(), pat.bpm.end(), [](uint8_t b) { return b; }));
        if (bpmCells) w.u16(bpmCells);
        for (int st = 0; st < ymseq::kSteps; ++st)
            if (pat.bpm[size_t(st)]) {
                w.u8(uint8_t(st));
                w.u8(pat.bpm[size_t(st)]);
            }
        w.end(pc);
    }
    w.end(c);
    // Names and colours of the patterns: chunk written only if a created pattern has one.
    std::vector<int> named;
    for (int i = 0; i < ymseq::kPatterns; ++i)
        if (p.used.test(size_t(i)) && (!p.patterns[size_t(i)].name.empty() || p.patterns[size_t(i)].color))
            named.push_back(i);
    if (named.empty()) return;
    c = w.begin(kPtnm);
    w.u16(uint16_t(named.size()));
    for (const int i : named) {
        const ymseq::Pattern& pat = p.patterns[size_t(i)];
        w.u8(uint8_t(i));
        w.u8(pat.color <= kTrackColors ? pat.color : 0);
        const size_t len = std::min<size_t>(pat.name.size(), size_t(ymseq::kPatternNameMax));
        w.u8(uint8_t(len));
        for (size_t k = 0; k < len; ++k) w.u8(uint8_t(pat.name[k]));
    }
    w.end(c);
}

// Session view, chunk written only when it differs from a new project's: quantization, flags (1 legato,
// 2 the session plays, 4 Program Change launches the scenes, 8 Curves), the clips of the tracks (count, then each one's pattern,
// -1 stopped), then the follow actions of the patterns (count, then pattern, loops, action).
void writeSession(Writer& w, const ymseq::Project& p) {
    std::vector<int> follow;
    for (int i = 0; i < ymseq::kPatterns; ++i)
        if (p.patterns[size_t(i)].followAfter) follow.push_back(i);
    if (p.session == ymseq::Project::SessionState{} && follow.empty()) return;
    const uint32_t c = w.begin(kSess);
    w.u8(uint8_t(std::clamp(p.session.quant, 0, kSeqLaunchQuants - 1)));
    w.u8(uint8_t((p.session.legato ? 1 : 0) | (p.session.on ? 2 : 0) | (p.session.program ? 4 : 0) |
                 (p.session.curves ? 8 : 0)));
    w.u8(uint8_t(kTracks));
    for (const int16_t clip : p.session.clips) w.i16(clip);
    w.u16(uint16_t(follow.size()));
    for (const int i : follow) {
        w.u8(uint8_t(i));
        w.u8(p.patterns[size_t(i)].followAfter);
        w.u8(p.patterns[size_t(i)].followAction);
    }
    // the notes of the cells (pattern, track, text); Rec's mode; the snapshots.
    // The limits count characters, so the text is cut on a character boundary (A-7).
    const auto text = [&w](const std::string& t, int max) {
        const std::string cut = ymseq::Project::cutChars(t, max);
        w.u8(uint8_t(cut.size()));
        for (const char c : cut) w.u8(uint8_t(c));
    };
    // The key of a note holds its pattern and its track in one byte each, so a key out of range would come back on
    // another cell: only the keys that can be read back are written (A-6).
    std::vector<std::pair<int, const std::string*>> notes;
    for (const auto& [key, note] : p.session.notes)
        if (key >= 0 && key < ymseq::kPatterns * ymseq::kTracks && !note.empty()) notes.emplace_back(key, &note);
    w.u16(uint16_t(notes.size()));
    for (const auto& [key, note] : notes) {
        w.u8(uint8_t(key / ymseq::kTracks));
        w.u8(uint8_t(key % ymseq::kTracks));
        text(*note, ymseq::Project::kNoteMax);
    }
    w.u8(p.session.recReplace ? 1 : 0);
    const size_t snaps = std::min(p.session.snapshots.size(), size_t(ymseq::Project::kSnapshotsMax));
    w.u8(uint8_t(snaps));
    for (size_t k = 0; k < snaps; ++k) {
        const auto& sn = p.session.snapshots[k];
        text(sn.name, ymseq::Project::kSnapshotNameMax);
        w.u8(uint8_t(kTracks));
        for (const int16_t clip : sn.clips) w.i16(clip);
    }
    // the triggers that do not play their curves (pattern, track).
    std::vector<int> off;
    for (const int key : p.session.noCurves)
        if (key >= 0 && key < ymseq::kPatterns * ymseq::kTracks) off.push_back(key);
    w.u16(uint16_t(off.size()));
    for (const int key : off) {
        w.u8(uint8_t(key / ymseq::kTracks));
        w.u8(uint8_t(key % ymseq::kTracks));
    }
    // the names of the clips (pattern, track, text), as the notes.
    std::vector<std::pair<int, const std::string*>> names;
    for (const auto& [key, name] : p.session.names)
        if (key >= 0 && key < ymseq::kPatterns * ymseq::kTracks && !name.empty()) names.emplace_back(key, &name);
    w.u16(uint16_t(names.size()));
    for (const auto& [key, name] : names) {
        w.u8(uint8_t(key / ymseq::kTracks));
        w.u8(uint8_t(key % ymseq::kTracks));
        text(*name, ymseq::Project::kClipNameMax);
    }
    w.end(c);
}

// Flags of an entry in SNGX and SNGS: 1 restart, 2 and 4 the loop region, 8 a marker follows, 16
// a transposition follows, 32 the tracks that vary follow: their count, then each track and its pattern
// (0xFFFF: silent), 64 the tracks' volumes follow: their count, then each track and its %, 128 its
// TK follows.
void writeEntryFlags(Writer& w, const ymseq::SongEntry& e) {
    w.u8(uint8_t((e.restart ? 1 : 0) | (e.cycleIn ? 2 : 0) | (e.cycleOut ? 4 : 0) | (e.marker.empty() ? 0 : 8) |
                 (e.transpose ? 16 : 0) | (e.tracks.empty() ? 0 : 32) | (e.volume.empty() ? 0 : 64) |
                 (e.speed ? 128 : 0)));
    if (!e.marker.empty()) {
        const size_t len = std::min<size_t>(e.marker.size(), size_t(ymseq::kSongMarkerMax));
        w.u8(uint8_t(len));
        for (size_t i = 0; i < len; ++i) w.u8(uint8_t(e.marker[i]));
    }
    if (e.transpose) w.u8(uint8_t(int8_t(std::clamp(e.transpose, -ymseq::kSongTransposeMax, ymseq::kSongTransposeMax))));
    if (!e.tracks.empty()) {
        w.u8(uint8_t(std::min<size_t>(e.tracks.size(), ymseq::kTracks)));
        size_t n = 0;
        for (const auto& [t, pat] : e.tracks) {
            if (n++ >= size_t(ymseq::kTracks)) break;
            w.u8(uint8_t(t));
            w.u16(pat < 0 ? uint16_t(0xFFFF) : uint16_t(pat));
        }
    }
    if (!e.volume.empty()) {  // the tracks' volumes: count, then each track and its % (0-100)
        w.u8(uint8_t(std::min<size_t>(e.volume.size(), ymseq::kTracks)));
        size_t n = 0;
        for (const auto& [t, pct] : e.volume) {
            if (n++ >= size_t(ymseq::kTracks)) break;
            w.u8(uint8_t(t));
            w.u8(uint8_t(std::clamp(pct, 0, 100)));
        }
    }
    if (e.speed) w.u8(uint8_t(std::clamp(e.speed, 1, ymseq::kSongSpeedMax)));
}

void readEntryFlags(Reader& b, ymseq::SongEntry& e) {
    const uint8_t f = b.u8();
    e.restart = (f & 1) != 0;
    e.cycleIn = (f & 2) != 0;
    e.cycleOut = (f & 4) != 0;
    if (f & 8) {
        const int len = std::min<int>(b.u8(), ymseq::kSongMarkerMax);
        for (int i = 0; i < len && b.ok(); ++i) e.marker.push_back(char(b.u8()));
    }
    if (f & 16) e.transpose = std::clamp<int>(int8_t(b.u8()), -ymseq::kSongTransposeMax, ymseq::kSongTransposeMax);
    if (f & 32) {
        const int n = b.u8();
        for (int i = 0; i < n && b.ok(); ++i) {
            const int t = b.u8();
            const int pat = b.u16();
            if (t < ymseq::kTracks) e.tracks[t] = pat == 0xFFFF ? ymseq::kSongTrackMute : std::min(pat, ymseq::kPatterns - 1);
        }
    }
    if (f & 64) {
        const int n = b.u8();
        for (int i = 0; i < n && b.ok(); ++i) {
            const int t = b.u8();
            const int pct = std::min<int>(b.u8(), 100);
            if (t < ymseq::kTracks) e.volume[t] = pct;
        }
    }
    if (f & 128) e.speed = std::clamp<int>(b.u8(), 0, ymseq::kSongSpeedMax);
}

// The SONG chunk of the current Song, then SNGX when an entry needs more than SONG holds.
void writeSong(Writer& w, const ymseq::Project& p) {
    size_t c = w.begin(kSong);
    w.u16(uint16_t(std::min<size_t>(p.song.entries.size(), 65535)));
    for (size_t i = 0; i < p.song.entries.size() && i < 65535; ++i) {
        const ymseq::SongEntry& e = p.song.entries[i];
        w.u8(uint8_t(std::clamp(e.pat, 0, ymseq::kPatterns - 1)));
        w.u16(uint16_t(std::clamp(e.rep, 1, ymseq::kSongRepeatMax)));
        w.u16(uint16_t(std::clamp(e.bpm, 0, 65535)));
    }
    w.end(c);
    // Extended Song: chunk written only if an entry is special or marks the restart.
    const auto& song = p.song.entries;
    if (std::any_of(song.begin(), song.end(), [](const ymseq::SongEntry& e) {
            return e.special() || e.restart || e.cycleIn || e.cycleOut || !e.marker.empty() || e.transpose ||
                   !e.tracks.empty() || !e.volume.empty() || e.speed;
        })) {
        c = w.begin(kSngx);
        const size_t n = std::min<size_t>(song.size(), 65535);
        w.u16(uint16_t(n));
        for (size_t i = 0; i < n; ++i) {
            w.u8(uint8_t(song[i].kind));
            w.u16(uint16_t(std::clamp(song[i].arg, 0, 65535)));
            writeEntryFlags(w, song[i]);
        }
        w.end(c);
    }
}

// The Songs of the project, written only with several Songs or a named one: count, current, then for each its
// name and, but for the current one (in SONG and SNGX), its entries.
void writeSongs(Writer& w, const ymseq::Project& p) {
    if (p.songCount() <= 1 && p.song.name.empty()) return;
    const std::vector<ymseq::Song> all = p.allSongs();
    const size_t c = w.begin(kSngs);
    w.u8(uint8_t(all.size()));
    w.u8(uint8_t(p.songIndex));
    for (size_t k = 0; k < all.size(); ++k) {
        const std::string& name = all[k].name;
        const size_t len = std::min<size_t>(name.size(), size_t(ymseq::kSongNameMax));
        w.u8(uint8_t(len));
        for (size_t i = 0; i < len; ++i) w.u8(uint8_t(name[i]));
        const auto& e = int(k) == p.songIndex ? std::vector<ymseq::SongEntry>{} : all[k].entries;
        const size_t n = std::min<size_t>(e.size(), 65535);
        w.u16(uint16_t(n));
        for (size_t i = 0; i < n; ++i) {
            w.u8(uint8_t(std::clamp(e[i].pat, 0, ymseq::kPatterns - 1)));
            w.u16(uint16_t(std::clamp(e[i].rep, 1, ymseq::kSongRepeatMax)));
            w.u16(uint16_t(std::clamp(e[i].bpm, 0, 65535)));
            w.u8(uint8_t(e[i].kind));
            w.u16(uint16_t(std::clamp(e[i].arg, 0, 65535)));
            writeEntryFlags(w, e[i]);
        }
    }
    w.end(c);
}

// The Songs' automation curves, written only if one has a curve: the count of Songs with curves, then for
// each its index, its curve count, and each curve: the parameter's id ("tempo" for the tempo), its point count and
// each point: u32 step, f32 value, u8 shape, i8 tension.
void writeAutomation(Writer& w, const ymseq::Project& p) {
    const std::vector<ymseq::Song> all = p.allSongs();
    int with = 0;
    for (const ymseq::Song& sg : all) with += sg.automation.empty() ? 0 : 1;
    if (with == 0) return;
    const size_t c = w.begin(kAuto);
    w.u8(uint8_t(with));
    for (size_t k = 0; k < all.size(); ++k) {
        const auto& lanes = all[k].automation;
        if (lanes.empty()) continue;
        w.u8(uint8_t(k));
        w.u8(uint8_t(std::min<size_t>(lanes.size(), ymseq::kAutoLanesMax)));
        for (size_t l = 0; l < lanes.size() && l < size_t(ymseq::kAutoLanesMax); ++l) {
            const ymseq::AutoLane& lane = lanes[l];
            const std::string id = lane.param == ymseq::kAutoTempo   ? "tempo"
                                   : lane.param == ymseq::kAutoTicks ? "ticks"
                                                                     : paramSpec(lane.param).id;
            w.u8(uint8_t(id.size()));
            for (char ch : id) w.u8(uint8_t(ch));
            const size_t n = std::min<size_t>(lane.points.size(), ymseq::kAutoPointsMax);
            w.u16(uint16_t(n));
            for (size_t i = 0; i < n; ++i) {
                const ymseq::AutoPoint& pt = lane.points[i];
                w.u32(uint32_t(std::max(0, pt.step)));
                w.f32(pt.value);
                w.u8(uint8_t(pt.shape));
                w.u8(uint8_t(int8_t(std::clamp(pt.tension, -ymseq::kAutoTensionMax, ymseq::kAutoTensionMax))));
            }
        }
    }
    w.end(c);
}

#ifndef STYM_VERSION
#define STYM_VERSION "0.0.0"
#endif
constexpr const char* kStymVersion = STYM_VERSION;

// The header of a project or a Song file: entries of a four-letter key, a 16-bit length and UTF-8
// text; VERS the version of STYM2149 writing it, then the tags.
void writeInfo(Writer& w, const TuneTags& g) {
    const size_t c = w.begin(kInfo);
    const auto entry = [&w](const char* key, const std::string& v) {
        if (v.empty()) return;
        w.bytes(std::string_view(key, 4));
        const std::string t = v.substr(0, 4096);
        w.u16(uint16_t(t.size()));
        w.bytes(t);
    };
    entry("VERS", kStymVersion);
    entry("TITL", g.title);
    entry("AUTH", g.composer);
    entry("ARTI", g.author);
    entry("YEAR", g.year);
    entry("GRUP", g.group);
    entry("COMM", g.comment);
    entry("RIPP", g.ripper);
    entry("CONV", g.converter);
    if (g.defaultSubsong != 1) entry("SUBS", std::to_string(g.defaultSubsong));
    w.end(c);
}

namespace {
std::vector<uint8_t> encodeChunks(const PluginState& state, StateKind kind, bool take);
}

// The chunks after the 8-byte header packed with deflate (Indus, 14/12/2026 22:15, « Les fichiers sont
// beaucoup trop gros pour un ST et les faire tenir sur des disquettes 3,5" »): bit 4 of the flags set, then the
// unpacked size (u32) and the deflate stream, which a 68000 inflater reads too.
std::vector<uint8_t> encodeState(const PluginState& state, StateKind kind, bool take) {
    std::vector<uint8_t> raw = encodeChunks(state, kind, take);
    if (raw.size() <= kStateHeader) return raw;
    const std::vector<uint8_t> packed =
        assets::deflate(std::span<const uint8_t>(raw.data() + kStateHeader, raw.size() - kStateHeader));
    std::vector<uint8_t> out(raw.begin(), raw.begin() + kStateHeader);
    out[6] = uint8_t(out[6] | kStateDeflated);
    const uint32_t n = uint32_t(raw.size() - kStateHeader);
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(n >> (8 * i)));
    out.insert(out.end(), packed.begin(), packed.end());
    return out;
}

namespace {
// LENG: the length of one pass measured when a project or a Song file was saved, after INFO, so that a Player
// finds it without measuring: frames of 50 Hz, loop frame, the start of each playable entry, a mark a second.
void writeLength(Writer& w, const std::optional<ProjectLength>& l) {
    if (!l) return;
    const size_t c = w.begin(kLeng);
    w.u32(l->frames);
    w.u32(l->loopFrame);
    w.u32(uint32_t(l->starts.size()));
    for (const uint32_t s : l->starts) w.u32(s);
    w.u32(uint32_t(l->marks.size()));
    for (const ProjectLength::Mark& m : l->marks) {
        w.u32(uint32_t(m.entry));
        w.u32(uint32_t(m.step));
        w.u32(uint32_t(m.pass));
    }
    w.u32(uint32_t(l->vblRate));
    w.u32(uint32_t(l->vblHz));
    w.end(c);
}

std::vector<uint8_t> encodeChunks(const PluginState& state, StateKind kind, bool take) {
    Writer w;
    w.bytes("STYM");
    w.u16(kStateVersion);
    w.u16(uint16_t(kind));
    size_t c = 0;
    // A Preset: the project's chunks (its music left empty by encodeNativeFile), then PRST.
    const bool all = kind == StateKind::State || kind == StateKind::Preset;
    const ymseq::Project& p = state.extras.seq;
    // A pattern, a Song or a kit file: only its chunks.
    if (!all) {
        if (kind == StateKind::Kit) writeKit(w, state.extras.kit);
        if (kind == StateKind::Song) {
            // A Song file keeps its tags, its name and its curves (Indus, 26/11/2026 07:54): the header
            // first, as a project's.
            writeInfo(w, state.extras.tags);
            writeLength(w, state.length);
            c = w.begin(kSeqs);
            writeSeqSettings(w, state.extras.global, p);
            w.end(c);
        }
        if (kind == StateKind::Pattern || kind == StateKind::Song) {
            writePatterns(w, p);
            writeStepFx(w, p);
            writePitchBank(w, p);
        }
        if (kind == StateKind::Song) {
            writeSong(w, p);
            writeSongs(w, p);
            writeAutomation(w, p);
        }
        return w.take();
    }

    // The project's header first, so that a reader finds it without going through the rest.
    writeInfo(w, state.extras.tags);
    writeLength(w, state.length);

    // Only the parameters that differ from their default (Indus, 14/12/2026 22:15, « Les fichiers sont
    // beaucoup trop gros pour un ST »): a new project writes none.
    c = w.begin(kParm);
    {
        const auto& specs = paramSpecs();
        static const ParamValues kDefaults = defaultValues();
        uint32_t count = 0;
        for (int i = 0; i < kParamCount; ++i) count += state.values[size_t(i)] != kDefaults[size_t(i)];
        w.u32(count);
        for (int i = 0; i < kParamCount; ++i) {
            if (state.values[size_t(i)] == kDefaults[size_t(i)]) continue;
            const std::string& id = specs[size_t(i)].id;
            w.u16(uint16_t(id.size()));
            w.bytes(id);
            w.f32(state.values[size_t(i)]);
        }
    }
    w.end(c);

    // Only the tracks whose settings differ from a new project's, each with its number.
    c = w.begin(kTrkx);
    {
        static const std::vector<std::vector<uint8_t>> kFresh = [] {
            const auto fresh = std::make_unique<NonParamState>();
            std::vector<std::vector<uint8_t>> v;
            for (const TrackParams& t : fresh->tracks) {
                Writer tw;
                writeTrack(tw, t);
                v.push_back(tw.take());
            }
            return v;
        }();
        std::vector<std::pair<int, std::vector<uint8_t>>> kept;
        for (int t = 0; t < kTracks; ++t) {
            Writer tw;
            writeTrack(tw, state.extras.tracks[size_t(t)]);
            std::vector<uint8_t> bytes = tw.take();
            if (bytes != kFresh[size_t(t)]) kept.emplace_back(t, std::move(bytes));
        }
        w.u8(uint8_t(kept.size()));
        for (const auto& [t, bytes] : kept) {
            w.u8(uint8_t(t));
            w.u32(uint32_t(bytes.size()));
            w.bytes(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        }
    }
    w.end(c);

    c = w.begin(kGlbx);
    writeGlobal(w, state.extras.global);
    w.end(c);

    writeKit(w, state.extras.kit);

    c = w.begin(kDigi);
    const int digiCount = slotsWritten(state.extras.digidrums, [](const auto& smp) { return !smp.empty(); });
    w.u8(uint8_t(digiCount));
    for (int k = 0; k < digiCount; ++k) {
        const auto& smp = state.extras.digidrums[size_t(k)];
        const size_t n = std::min<size_t>(smp.size(), UINT32_MAX);
        w.u32(uint32_t(n));
        // Two 4-bit values per byte, the first in the low nibble; an odd count leaves the last high nibble at 0.
        for (size_t i = 0; i < n; i += 2) {
            const uint8_t lo = uint8_t(std::min<int>(smp[i], 15));
            const uint8_t hi = i + 1 < n ? uint8_t(std::min<int>(smp[i + 1], 15)) : 0;
            w.u8(uint8_t(lo | hi << 4));
        }
    }
    w.end(c);

    // Track names: chunk written only if a track is named (a state without names keeps the older layout).
    const auto& names = state.extras.trackNames;
    if (std::any_of(names.begin(), names.end(), [](const std::string& n) { return !n.empty(); })) {
        c = w.begin(kName);
        w.u8(uint8_t(kTracks));
        for (const std::string& n : names) {
            const std::string clean = cleanTrackName(n);
            w.u8(uint8_t(clean.size()));
            w.bytes(clean);
        }
        w.end(c);
    }

    // Track colours: chunk written only if a track has one.
    const auto& cols = state.extras.trackColors;
    if (std::any_of(cols.begin(), cols.end(), [](uint8_t n) { return n != 0; })) {
        c = w.begin(kTcol);
        w.u8(uint8_t(kTracks));
        for (const uint8_t n : cols) w.u8(n <= kTrackColors ? n : 0);
        w.end(c);
    }

    // The project's MIDI map: its JSON text and which map comes first; only when it has one or comes first.
    if (!state.extras.midiMap.empty() || state.extras.midiFirst != 0) {
        c = w.begin(kMidm);
        w.u8(state.extras.midiFirst ? 1 : 0);
        w.u32(uint32_t(state.extras.midiMap.size()));
        w.bytes(state.extras.midiMap);
        w.end(c);
    }

    // The controllers' ports and roles: only when the project has them.
    if (!state.extras.controllers.empty()) {
        c = w.begin(kCtlp);
        w.u32(uint32_t(state.extras.controllers.size()));
        w.bytes(state.extras.controllers);
        w.end(c);
    }

    // Instruments of the tracks: chunk written only if a track has one.
    const auto& tins = state.extras.trackInstruments;
    if (std::any_of(tins.begin(), tins.end(), [](uint16_t n) { return n != 0; })) {
        c = w.begin(kTins);
        w.u8(uint8_t(kTracks));
        for (const uint16_t n : tins) w.u16(n <= kInstruments ? n : 0);
        w.end(c);
    }

    // Sequencer.
    c = w.begin(kSeqs);
    writeSeqSettings(w, state.extras.global, p);
    w.end(c);

    writePatterns(w, p);
    writeStepFx(w, p);
    writePitchBank(w, p);
    writeSong(w, p);
    writeSongs(w, p);
    writeAutomation(w, p);
    writeSession(w, p);

    // Instruments: chunk written only if an instrument exists (a state without instruments keeps the older layout).
    const auto& inst = state.extras.instruments;
    const int used = int(std::count_if(inst.begin(), inst.end(), [](const Instrument& i) { return i.used; }));
    if (used > 0) {
        c = w.begin(kInst);
        w.u16(uint16_t(used));
        for (int k = 0; k < kInstruments; ++k) {
            if (!inst[size_t(k)].used) continue;
            const std::string text = json::dump(compactInstrument(instrumentEntry(inst[size_t(k)])));
            w.u16(uint16_t(k));
            w.u32(uint32_t(text.size()));
            w.bytes(text);
        }
        w.end(c);
    }
    // Instrument sequences of the tracks: chunk written only if a track has some.
    const auto& tracks = state.extras.tracks;
    const int seqTracks = int(std::count_if(tracks.begin(), tracks.end(),
                                            [](const TrackParams& t) { return !defaultSequences(t.patch); }));
    if (seqTracks > 0) {
        c = w.begin(kTseq);
        w.u8(uint8_t(seqTracks));
        for (int t = 0; t < kTracks; ++t) {
            if (defaultSequences(tracks[size_t(t)].patch)) continue;
            w.u8(uint8_t(t));
            const size_t tc = w.size() + 4;
            w.u32(0);
            writeSequences(w, tracks[size_t(t)].patch);
            w.end(tc);
        }
        w.end(c);
    }
    // Arpeggio settings (octave direction, Latch, Key sync, Swing, the volume, gate and ratchet of each
    // step): chunk written only if a track's are not the defaults.
    auto arpPlain = [](const TrackArp& a) {
        const TrackArp d{};
        return a.octDir == d.octDir && a.latch == d.latch && a.keySync == d.keySync && a.swing == d.swing &&
               a.vol == d.vol && a.gate == d.gate && a.ratchet == d.ratchet;
    };
    const int arpTracks = int(std::count_if(tracks.begin(), tracks.end(),
                                            [&](const TrackParams& t) { return !arpPlain(t.arp); }));
    if (arpTracks > 0) {
        c = w.begin(kTarp);
        w.u8(uint8_t(arpTracks));
        for (int t = 0; t < kTracks; ++t) {
            const TrackArp& a = tracks[size_t(t)].arp;
            if (arpPlain(a)) continue;
            w.u8(uint8_t(t));
            w.u8(uint8_t(a.octDir));
            w.u8(uint8_t((a.latch ? 1 : 0) | (a.keySync ? 2 : 0)));
            w.u8(a.swing);
            for (uint8_t v : a.vol) w.u8(v);
            for (uint8_t v : a.gate) w.u8(v);
            for (uint8_t v : a.ratchet) w.u8(v);
        }
        w.end(c);
    }
    // Ticks timing of the sequencer: chunk written only when the settings are not the defaults.
    const GlobalParams& g = state.extras.global;
    const GlobalParams gdef{};
    if (g.timing != gdef.timing || g.speed != gdef.speed || g.grooveLength != gdef.grooveLength || g.groove != gdef.groove ||
        g.framesOn() || g.volSubtract != gdef.volSubtract) {
        c = w.begin(kTimg);
        w.u8(uint8_t(g.timing));
        w.u8(g.speed);
        w.u8(g.grooveLength);
        for (uint8_t v : g.groove) w.u8(v);
        // Frames played: n of m VBL frames and where the count starts; 0 of 0: every frame.
        w.u8(g.framesOn() ? g.framesPlayed : 0);
        w.u8(g.framesOn() ? g.framesOf : 0);
        w.u8(g.framesOn() ? g.framesStart() : 0);
        // Step volume: 1 when VOL scales the sound's volume, 0 when its steps are taken off (Subtracted).
        w.u8(g.volSubtract ? 0 : 1);
        w.end(c);
    }
    // The tune's table of note periods: its clock, then the period of each MIDI note, then whether the notes
    // play equal temperament all the same (Note table on Equal); no chunk without a table.
    if (g.noteTable.has()) {
        c = w.begin(kNtab);
        w.f64(g.noteTable.clockHz);
        for (uint16_t v : g.noteTable.period) w.u16(v);
        w.u8(g.noteTable.equal ? 1 : 0);
        w.end(c);
    }
    // The YM voices in stereo, per PSG: the count, then ABC or ACB and the width of each; no chunk while
    // every PSG is mono at the default width.
    if (g.ymStereo != gdef.ymStereo || g.ymWidth != gdef.ymWidth) {
        c = w.begin(kYstr);
        w.u8(uint8_t(ymengine::kMaxChips));
        for (int k = 0; k < ymengine::kMaxChips; ++k) {
            w.u8(g.ymStereo[size_t(k)]);
            w.u8(g.ymWidth[size_t(k)]);
        }
        w.end(c);
    }
    // STE DMA bank: chunk written only when not default.
    const NonParamState& x = state.extras;
    if (!(x.dma == DmaParams{}) ||
        std::any_of(x.dmaSamples.begin(), x.dmaSamples.end(), [](const auto& v) { return !v.empty(); }) ||
        std::any_of(x.dmaNames.begin(), x.dmaNames.end(), [](const auto& n) { return !n.empty(); })) {
        c = w.begin(kDmas);
        const int count = std::max({slotsWritten(x.dmaSamples, [](const auto& v) { return !v.empty(); }),
                                    slotsWritten(x.dmaNames, [](const auto& n) { return !n.empty(); }),
                                    slotsWritten(x.dma.slots, [](const DmaSlot& sl) { return !(sl == DmaSlot{}); })});
        w.u8(uint8_t(count));
        for (int k = 0; k < count; ++k) {
            const DmaSlot& sl = x.dma.slots[size_t(k)];
            w.u8(sl.rate);
            w.u8(sl.stereo ? 1 : 0);
            w.u8(sl.root);
            w.u8(sl.loop ? 1 : 0);
            const auto& smp = x.dmaSamples[size_t(k)];
            const size_t n = std::min<size_t>(smp.size(), UINT32_MAX);
            w.u32(uint32_t(n));
            w.bytes(std::string_view(reinterpret_cast<const char*>(smp.data()), n));
        }
        // After the slots (older readers stop there): Start and End of each slot, in frames.
        for (int k = 0; k < count; ++k) {
            w.u32(x.dma.slots[size_t(k)].start);
            w.u32(x.dma.slots[size_t(k)].end);
        }
        // Then the names of the slots, and their fine tune.
        for (int k = 0; k < count; ++k) {
            const std::string name = cleanDigidrumName(x.dmaNames[size_t(k)]);
            w.u8(uint8_t(name.size()));
            w.bytes(name);
        }
        for (int k = 0; k < count; ++k) w.f64(x.dma.slots[size_t(k)].cents);
        // Then Loop start and Loop end of each slot.
        for (int k = 0; k < count; ++k) {
            w.u32(x.dma.slots[size_t(k)].loopStart);
            w.u32(x.dma.slots[size_t(k)].loopEnd);
        }
        w.end(c);
    }
    // Digidrum editor: chunk written only when not default.
    if (std::any_of(x.digiSlots.begin(), x.digiSlots.end(),
                    [](const DigidrumSlotState& slot) { return !(slot == DigidrumSlotState{}); })) {
        c = w.begin(kDigs);
        const int count =
            slotsWritten(x.digiSlots, [](const DigidrumSlotState& ds) { return !(ds == DigidrumSlotState{}); });
        w.u8(uint8_t(count));
        for (int k = 0; k < count; ++k) {
            const DigidrumSlotState& ds = x.digiSlots[size_t(k)];
            const std::string name = cleanDigidrumName(ds.name);
            w.u8(uint8_t(name.size()));
            w.bytes(name);
            w.f64(ds.play.rateHz);
            w.u8(ds.play.root);
            w.f64(ds.play.cents);
            w.u8(ds.play.loop ? 1 : 0);
            w.u32(ds.play.start);
            w.u32(ds.play.end);
            w.u8(uint8_t(ds.convert));
            const size_t n = std::min<size_t>(ds.source.size(), UINT32_MAX);
            w.u32(uint32_t(n));
            w.bytes(std::string_view(reinterpret_cast<const char*>(ds.source.data()), n));
        }
        w.end(c);
    }
    // ST channel of each Digidrum: chunk written only when one has its own, after DIGS.
    if (std::any_of(x.digiSlots.begin(), x.digiSlots.end(), [](const DigidrumSlotState& slot) {
            return slot.play.channel != ymengine::kDigidrumChannelTrack;
        })) {
        c = w.begin(kDgch);
        const int count = slotsWritten(x.digiSlots, [](const DigidrumSlotState& ds) {
            return ds.play.channel != ymengine::kDigidrumChannelTrack;
        });
        w.u8(uint8_t(count));
        for (int k = 0; k < count; ++k) w.u8(x.digiSlots[size_t(k)].play.channel);
        w.end(c);
    }
    // Loop start and Loop end of each Digidrum: chunk written only when one has its own, after DIGS.
    {
        const auto ownLoop = [](const DigidrumSlotState& ds) { return ds.play.loopStart || ds.play.loopEnd; };
        if (std::any_of(x.digiSlots.begin(), x.digiSlots.end(), ownLoop)) {
            c = w.begin(kDglp);
            const int count = slotsWritten(x.digiSlots, ownLoop);
            w.u8(uint8_t(count));
            for (int k = 0; k < count; ++k) {
                w.u32(x.digiSlots[size_t(k)].play.loopStart);
                w.u32(x.digiSlots[size_t(k)].play.loopEnd);
            }
            w.end(c);
        }
    }
    // Memory of the Atari: chunk written only when not default.
    if (x.steRam != kSteRamDefault) {
        c = w.begin(kStem);
        w.u8(x.steRam);
        w.end(c);
    }
    // Target format: chunk written only when one is set.
    if (x.target != 0) {
        c = w.begin(kTgtf);
        w.u8(x.target);
        w.end(c);
    }
    // Slots shown: chunk written only when not default.
    if (std::any_of(x.slotCounts.begin(), x.slotCounts.end(), [](uint16_t n) { return n != kSlotCountDefault; })) {
        c = w.begin(kSlot);
        for (const uint16_t n : x.slotCounts) w.u16(n);
        w.end(c);
    }
    // Program of the host: chunk written only when one was chosen.
    if (x.program != 0) {
        c = w.begin(kProg);
        w.u16(x.program);
        w.end(c);
    }
    // View of the editor: a state without it opens in the Studio view, as a state from before the views was
    // made, so the chunk is written for the others only (0, not chosen, keeps the default of where it opens).
    if (x.view != kViewStudio) {
        c = w.begin(kView);
        w.u8(x.view);
        w.end(c);
    }
    // Register recorder take: chunk written only if there is one.
    if (const RegisterTake& t = state.take; take && !t.empty()) {
        c = w.begin(kRecd);
        w.u8(t.chip);
        w.u32(t.frameHz);
        w.u64(t.clockNum);
        w.u32(t.clockDen);
        const size_t n = std::min<size_t>(t.frames.size(), kRecorderMaxFrames);
        w.u32(uint32_t(n));
        for (size_t i = 0; i < n; ++i) {
            const RegisterFrame& f = t.frames[i];
            for (uint8_t v : f.reg) w.u8(v);
            // Bit 0: R13 written; bits 1 to 3: start of the effect of each channel.
            uint8_t flags = f.r13 ? 1 : 0;
            for (size_t k = 0; k < f.fx.size(); ++k) flags = uint8_t(flags | (f.fx[k].restart ? 2u << k : 0u));
            w.u8(flags);
            for (const RegisterFrame::Effect& e : f.fx) {
                w.u8(e.on ? uint8_t(e.gen) : 0xff);
                w.u8(e.value);
                w.u8(e.timer.prescaler);
                w.u16(e.timer.data);
            }
        }
        w.end(c);
        // Zxx of the take, separately: RECD keeps its frame size, earlier versions ignore it.
        std::vector<std::pair<uint32_t, uint8_t>> syncs;
        for (size_t i = 0; i < n; ++i)
            if (t.frames[i].sync >= 0) syncs.emplace_back(uint32_t(i), uint8_t(t.frames[i].sync));
        if (!syncs.empty()) {
            c = w.begin(kRsyn);
            w.u32(uint32_t(syncs.size()));
            for (const auto& [frame, value] : syncs) {
                w.u32(frame);
                w.u8(value);
            }
            w.end(c);
        }
        // Steps of the FM Voice effects, separately for the same reason: frame, channel, 4 bits per step; the
        // effects in semitones in RFMS, a byte per step.
        std::vector<std::tuple<uint32_t, uint8_t, uint64_t>> fm;
        std::vector<std::tuple<uint32_t, uint8_t, std::array<uint8_t, 16>>> semis;
        for (size_t i = 0; i < n; ++i)
            for (size_t k = 0; k < t.frames[i].fx.size(); ++k)
                if (const RegisterFrame::Effect& e = t.frames[i].fx[k]; e.on && e.gen == Generator::Fm) {
                    if (e.semis) {
                        semis.emplace_back(uint32_t(i), uint8_t(k), e.wave);
                        continue;
                    }
                    uint64_t packed = 0;
                    for (size_t s = 0; s < e.wave.size(); ++s) packed |= uint64_t(e.wave[s] & 15) << (4 * s);
                    fm.emplace_back(uint32_t(i), uint8_t(k), packed);
                }
        if (!semis.empty()) {
            c = w.begin(kRfms);
            w.u32(uint32_t(semis.size()));
            for (const auto& [frame, channel, wave] : semis) {
                w.u32(frame);
                w.u8(channel);
                for (uint8_t v : wave) w.u8(v);
            }
            w.end(c);
        }
        if (!fm.empty()) {
            c = w.begin(kRfmw);
            w.u32(uint32_t(fm.size()));
            for (const auto& [frame, channel, wave] : fm) {
                w.u32(frame);
                w.u8(channel);
                w.u64(wave);
            }
            w.end(c);
        }
    }
    // PRST: the settings (a count, then each key and value, 16-bit lengths) and the three libraries
    // (32-bit lengths).
    if (kind == StateKind::Preset) {
        c = w.begin(kPrst);
        const PresetExtras& x = state.preset;
        w.u32(uint32_t(x.prefs.size()));
        for (const auto& [k, v] : x.prefs) {
            const std::string kk = k.substr(0, 255), vv = v.substr(0, 65535);
            w.u16(uint16_t(kk.size()));
            w.bytes(kk);
            w.u16(uint16_t(vv.size()));
            w.bytes(vv);
        }
        for (const std::string* lib : {&x.patches, &x.digidrums, &x.dma}) {
            w.u32(uint32_t(lib->size()));
            w.bytes(*lib);
        }
        w.end(c);
    }
    return w.take();
}
}  // namespace

std::vector<uint8_t> unpackState(std::span<const uint8_t> data) {
    if (data.size() < kStateHeader) return {};
    std::vector<uint8_t> out(data.begin(), data.begin() + kStateHeader);
    if (!(out[6] & kStateDeflated)) return {data.begin(), data.end()};
    if (data.size() < kStateHeader + 4) return {};
    uint32_t n = 0;
    for (int i = 0; i < 4; ++i) n |= uint32_t(data[kStateHeader + size_t(i)]) << (8 * i);
    if (n > kStateUnpackedMax) return {};
    const std::optional<std::vector<uint8_t>> u = assets::inflate(data.subspan(kStateHeader + 4), n);
    if (!u || u->size() != n) return {};
    out[6] = uint8_t(out[6] & ~kStateDeflated);
    out.insert(out.end(), u->begin(), u->end());
    return out;
}

// Filled in place: a DecodeResult weighs over 200 KB, too much for the stack of a host thread.
static void decodeInto(DecodeResult& res, std::span<const uint8_t> data) {
    Reader r(data);
    const auto magic = r.take(4);
    if (!r.ok() || std::memcmp(magic.data(), "STYM", 4) != 0) {
        res.error = "not a STYM2149 state";
        return;
    }
    res.version = r.u16();
    const int head = r.u16();  // flags: bits 0-3, kind of the blob; the others are reserved
    if (!r.ok()) {
        res.error = "truncated header";
        return;
    }
    if ((head & 0x0F) >= kStateKinds) {
        res.error = "unknown kind of STYM2149 file (" + std::to_string(head & 0x0F) + ")";
        return;
    }
    res.kind = StateKind(head & 0x0F);
    if (res.version == 0 || res.version > kStateVersion) {
        res.error = "state version " + std::to_string(res.version) + " not supported (version " +
                    std::to_string(kStateVersion) + " at most)";
        return;
    }
    // Packed: the chunks unpacked first, then read as they are.
    std::vector<uint8_t> unpacked;
    if (head & kStateDeflated) {
        const uint32_t n = r.u32();
        if (!r.ok() || n > kStateUnpackedMax) {
            res.error = "truncated header";
            return;
        }
        const auto rest = r.take(r.left());
        std::optional<std::vector<uint8_t>> u = assets::inflate(rest, n);
        if (!u || u->size() != n) {
            res.error = "damaged packed state";
            return;
        }
        unpacked = std::move(*u);
        r = Reader(unpacked);
    }

    // Chunks in any order. Each body has its own bounded Reader, so a chunk shorter or longer than expected never
    // shifts the next one; only a chunk cut by the end of the blob, or a truncated PARM, refuses the state.
    PluginState& st = res.state;
    st.extras.view = kViewStudio;  // no VIEW chunk: a state from before the views
    std::vector<ymseq::SongEntry> songx;  // SNGX: kinds of the entries, set on those of SONG at the end
    std::vector<ymseq::Song> songs;       // SNGS: the Songs, the current one's entries from SONG at the end
    std::vector<std::pair<int, std::vector<ymseq::AutoLane>>> autos;  // AUTO: each Song's curves
    int songCur = 0;
    std::vector<std::pair<uint32_t, uint8_t>> takeSync;  // RSYN: Zxx of the take, set on its frames at the end
    std::vector<std::tuple<uint32_t, uint8_t, uint64_t>> takeFm;  // RFMW: FM waves of the take, likewise
    std::vector<std::tuple<uint32_t, uint8_t, std::array<uint8_t, 16>>> takeSemis;  // RFMS: those in semitones
    while (r.left() > 0) {
        const uint32_t tag = r.u32();
        const uint32_t len = r.u32();
        const auto body = r.take(len);
        if (!r.ok()) {
            res.error = "truncated chunk";
            return;
        }
        Reader b(body);
        if (tag == kParm) {
            const uint32_t count = b.u32();
            for (uint32_t i = 0; i < count && b.ok(); ++i) {
                const uint16_t n = b.u16();
                const auto id = b.take(n);
                const float v = b.f32();
                if (!b.ok()) break;
                const int index = findParam(std::string_view(reinterpret_cast<const char*>(id.data()), id.size()));
                if (index < 0) {
                    ++res.unknownParams;
                    continue;
                }
                st.values[size_t(index)] = clampToSpec(paramSpec(index), v);
            }
            if (!b.ok()) {
                res.error = "truncated PARM chunk";
                return;
            }
        } else if (tag == kTrkx) {  // the tracks that differ from a new project's, each after its number
            const int count = b.u8();
            for (int k = 0; k < count && b.ok(); ++k) {
                const int t = b.u8();
                const uint32_t n = b.u32();
                const auto tb = b.take(n);
                if (!b.ok()) break;
                if (t < kTracks) readTrack(Reader(tb), st.extras.tracks[size_t(t)]);
            }
        } else if (tag == kGlbx) {
            readGlobal(b, st.extras.global);
        } else if (tag == kKit) {
            for (DrumParams& d : st.extras.kit.inst) {
                if (!b.has(40)) break;
                d.a = b.f64();
                d.b = b.f64();
                d.dec = b.f64();
                d.noise = b.f64();
                d.vol = b.f64();
            }
            if (b.has(8 * kDrumSlots + 1)) {  // releases and choke
                for (DrumParams& d : st.extras.kit.inst) d.rel = b.f64();
                st.extras.kit.choke = b.u8() != 0;
            }
        } else if (tag == kDigi) {
            const int count = b.u8();
            for (int s = 0; s < count && b.ok(); ++s) {
                const uint32_t n = b.u32();
                const auto packed = b.take((size_t(n) + 1) / 2);
                if (!b.ok()) break;
                if (s >= kDigidrumSlotsMax) continue;
                std::vector<uint8_t> smp(n);
                for (size_t i = 0; i < n; ++i) smp[i] = uint8_t((packed[i / 2] >> ((i & 1) * 4)) & 15);
                st.extras.digidrums[size_t(s)] = std::move(smp);
            }
        } else if (tag == kSeqs) {
            readSeqSettings(b, st.extras.global, st.extras.seq);
            res.hasSequencer = true;
        } else if (tag == kPatn) {
            // The created patterns are those this chunk holds (they replace the mask of SEQS).
            ymseq::Project& p = st.extras.seq;
            p.used.reset();
            const int count = b.u16();
            for (int k = 0; k < count && b.ok(); ++k) {
                const int idx = b.u8();
                const uint32_t n = b.u32();
                const auto patBody = b.take(n);
                if (!b.ok()) break;
                if (idx >= ymseq::kPatterns) continue;
                Reader pr(patBody);
                ymseq::Pattern pat;
                pat.steps = pr.has(2) ? pr.u16() : ymseq::kDefaultSteps;
                const int lanes = pr.has(1) ? pr.u8() : 0;
                for (int l = 0; l < lanes && pr.has(2); ++l) {
                    const int t = pr.u8();
                    ymseq::Lane lane;
                    readLane(pr, lane);
                    ymseq::migrateArpFlags(lane);
                    if (t < ymseq::kTracks && !lane.empty()) pat.lanes[size_t(t)] = std::make_shared<const ymseq::Lane>(lane);
                }
                const int bpmCells = pr.has(2) ? pr.u16() : 0;
                for (int cell = 0; cell < bpmCells && pr.has(2); ++cell) {
                    const int step = pr.u8();
                    const int bpm = pr.u8();
                    if (bpm >= ymengine::kTempoCmdMin) pat.bpm[size_t(step)] = uint8_t(bpm);
                }
                pat.migrateTempo();
                p.patterns[size_t(idx)] = std::move(pat);
                p.used.set(size_t(idx));
            }
        } else if (tag == kStfx) {
            readStepFx(b, st.extras.seq);
        } else if (tag == kPbnk) {
            readPitchBank(b, st.extras.seq);
        } else if (tag == kSong) {
            res.hasSong = true;
            auto& entries = st.extras.seq.song.entries;
            entries.clear();
            const int count = b.u16();
            for (int k = 0; k < count && b.has(5); ++k) {
                ymseq::SongEntry e;
                e.pat = b.u8();
                e.rep = b.u16();
                e.bpm = b.u16();
                entries.push_back(e);
            }
        } else if (tag == kInst) {
            const int count = b.u16();
            for (int k = 0; k < count && b.ok(); ++k) {
                const int slot = b.u16();
                const uint32_t n = b.u32();
                const auto text = b.take(n);
                if (!b.ok()) break;
                if (slot >= kInstruments) continue;
                const auto v = json::parse(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()));
                const json::Value* patch = v && v->isObject() ? v->find("patch") : nullptr;
                if (!patch || !patch->isObject()) continue;  // not an instrument: slot left empty
                st.extras.instruments[size_t(slot)] = instrumentFromEntry(*v);
            }
        } else if (tag == kTimg) {
            GlobalParams& g = st.extras.global;
            if (b.has(1)) g.timing = SeqTiming(std::min<int>(b.u8(), int(SeqTiming::Ticks)));
            if (b.has(1)) g.speed = b.u8();
            if (b.has(1)) g.grooveLength = b.u8();
            for (uint8_t& v : g.groove)
                if (b.has(1)) v = b.u8();
            if (b.has(3)) {
                g.framesPlayed = b.u8();
                g.framesOf = b.u8();
                g.framesPhase = b.u8();
            }
            if (b.has(1)) g.volSubtract = b.u8() == 0;
        } else if (tag == kYstr) {
            GlobalParams& g = st.extras.global;
            const int count = b.has(1) ? b.u8() : 0;
            for (int k = 0; k < count && b.has(2); ++k) {
                const uint8_t st = uint8_t(std::min<int>(b.u8(), 2)), wd = uint8_t(std::min<int>(b.u8(), 100));
                if (k >= ymengine::kMaxChips) continue;
                g.ymStereo[size_t(k)] = st;
                g.ymWidth[size_t(k)] = wd;
            }
        } else if (tag == kNtab) {
            NoteTable t;
            if (b.has(8 + 2 * t.period.size())) {
                t.clockHz = b.f64();
                for (uint16_t& v : t.period) v = b.u16();
                if (b.has(1)) t.equal = b.u8() != 0;
                st.extras.global.noteTable = t;
            }
        } else if (tag == kDmas) {
            DmaParams& d = st.extras.dma;
            const int count = b.has(1) ? b.u8() : 0;
            for (int k = 0; k < count && b.has(8); ++k) {
                DmaSlot sl;
                sl.rate = b.u8();
                sl.stereo = b.u8() != 0;
                sl.root = b.u8();
                sl.loop = b.u8() != 0;
                const uint32_t n = b.u32();
                const auto bytes = b.take(n);
                if (!b.ok()) break;
                if (k >= kDmaSlotsMax) continue;
                d.slots[size_t(k)] = sl;
                st.extras.dmaSamples[size_t(k)] =
                    std::vector<int8_t>(reinterpret_cast<const int8_t*>(bytes.data()),
                                        reinterpret_cast<const int8_t*>(bytes.data()) + bytes.size());
            }
            // Start and End, absent from older states: the whole sample.
            for (int k = 0; k < count && b.has(8); ++k) {
                const uint32_t start = b.u32(), end = b.u32();
                if (k >= kDmaSlotsMax) continue;
                d.slots[size_t(k)].start = start;
                d.slots[size_t(k)].end = end;
            }
            // Names, absent from older states: none.
            for (int k = 0; k < count && b.has(1); ++k) {
                const uint8_t n = b.u8();
                const auto text = b.take(n);
                if (!b.ok()) break;
                if (k >= kDmaSlotsMax) continue;
                st.extras.dmaNames[size_t(k)] =
                    cleanDigidrumName(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()));
            }
            // Fine tune, absent from older states: 0.
            for (int k = 0; k < count && b.has(8); ++k) {
                const double cents = b.f64();
                if (k < kDmaSlotsMax) d.slots[size_t(k)].cents = cents;
            }
            // Loop start and Loop end, absent from older states: 0, the part.
            for (int k = 0; k < count && b.has(8); ++k) {
                const uint32_t ls = b.u32(), le = b.u32();
                if (k >= kDmaSlotsMax) continue;
                d.slots[size_t(k)].loopStart = ls;
                d.slots[size_t(k)].loopEnd = le;
            }
        } else if (tag == kTseq) {
            const int count = b.u8();
            for (int k = 0; k < count && b.ok(); ++k) {
                const int t = b.u8();
                const uint32_t n = b.u32();
                const auto sb = b.take(n);
                if (!b.ok()) break;
                if (t < kTracks) readSequences(Reader(sb), st.extras.tracks[size_t(t)].patch);
            }
        } else if (tag == kTarp) {
            const int count = b.has(1) ? b.u8() : 0;
            for (int k = 0; k < count && b.has(4 + 3 * kArpSteps); ++k) {
                const int t = b.u8();
                TrackArp x = t < kTracks ? st.extras.tracks[size_t(t)].arp : TrackArp{};
                x.octDir = ArpOctDir(std::min<int>(b.u8(), int(ArpOctDir::Both)));
                const uint8_t f = b.u8();
                x.latch = f & 1;
                x.keySync = (f & 2) != 0;
                x.swing = b.u8();
                for (auto& v : x.vol) v = b.u8();
                for (auto& v : x.gate) v = b.u8();
                for (auto& v : x.ratchet) v = b.u8();
                if (t < kTracks) st.extras.tracks[size_t(t)].arp = x;
            }
        } else if (tag == kStem) {
            if (b.has(1)) st.extras.steRam = b.u8();
        } else if (tag == kTgtf) {
            if (b.has(1)) st.extras.target = b.u8();
        } else if (tag == kInfo) {
            readInfo(b, st.extras.tags);
        } else if (tag == kLeng) {  // kept only whole
            ProjectLength l;
            l.frames = b.has(4) ? b.u32() : 0;
            l.loopFrame = b.has(4) ? b.u32() : 0;
            const uint32_t ns = b.has(4) ? b.u32() : 0;
            if (b.has(size_t(ns) * 4)) {
                l.starts.resize(ns);
                for (uint32_t& s : l.starts) s = b.u32();
                const uint32_t nm = b.has(4) ? b.u32() : 0;
                if (b.has(size_t(nm) * 12)) {
                    l.marks.resize(nm);
                    for (ProjectLength::Mark& m : l.marks) {
                        m.entry = int32_t(b.u32());
                        m.step = int32_t(b.u32());
                        m.pass = int32_t(b.u32());
                    }
                    if (b.has(8)) {  // the cadence
                        l.vblRate = int32_t(b.u32());
                        l.vblHz = int32_t(b.u32());
                    }
                    if (l.frames > 0 && b.ok()) st.length = std::move(l);
                }
            }
        } else if (tag == kPrst) {  // a Preset
            PresetExtras& x = res.state.preset;
            const uint32_t n = b.has(4) ? b.u32() : 0;
            for (uint32_t i = 0; i < n && b.has(2); ++i) {
                const auto k = b.take(b.u16());
                const auto v = b.take(b.has(2) ? b.u16() : 0);
                if (!b.ok()) break;
                x.prefs.emplace_back(std::string(reinterpret_cast<const char*>(k.data()), k.size()),
                                     std::string(reinterpret_cast<const char*>(v.data()), v.size()));
            }
            for (std::string* lib : {&x.patches, &x.digidrums, &x.dma}) {
                if (!b.has(4)) break;
                const auto t = b.take(b.u32());
                if (!b.ok()) break;
                *lib = std::string(reinterpret_cast<const char*>(t.data()), t.size());
            }
        } else if (tag == kSlot) {
            for (uint16_t& n : st.extras.slotCounts)
                if (b.has(2)) n = b.u16();
        } else if (tag == kProg) {
            if (b.has(2)) st.extras.program = b.u16();
        } else if (tag == kView) {
            if (b.has(1)) st.extras.view = b.u8();
        } else if (tag == kDgch) {
            const int count = b.has(1) ? b.u8() : 0;
            for (int k = 0; k < count && k < kDigidrumSlotsMax && b.has(1); ++k)
                st.extras.digiSlots[size_t(k)].play.channel = uint8_t(std::min<int>(b.u8(), ymengine::kDigidrumChannelTrack));
        } else if (tag == kDglp) {
            const int count = b.has(1) ? b.u8() : 0;
            for (int k = 0; k < count && k < kDigidrumSlotsMax && b.has(8); ++k) {
                st.extras.digiSlots[size_t(k)].play.loopStart = b.u32();
                st.extras.digiSlots[size_t(k)].play.loopEnd = b.u32();
            }
        } else if (tag == kDigs) {
            const int count = b.has(1) ? b.u8() : 0;
            for (int k = 0; k < count && b.has(1); ++k) {
                DigidrumSlotState g;
                const auto name = b.take(b.u8());
                if (!b.has(8 + 1 + 8 + 1 + 4 + 4 + 1 + 4)) break;
                g.name.assign(reinterpret_cast<const char*>(name.data()), name.size());
                g.play.rateHz = b.f64();
                g.play.root = b.u8();
                g.play.cents = b.f64();
                g.play.loop = b.u8() != 0;
                g.play.start = b.u32();
                g.play.end = b.u32();
                g.convert = DigiConvert(std::min<int>(b.u8(), int(DigiConvert::YmLevels)));
                const uint32_t n = b.u32();
                const auto src = b.take(n);
                if (!b.ok()) break;
                if (k >= kDigidrumSlotsMax) continue;
                g.source = std::vector<int8_t>(reinterpret_cast<const int8_t*>(src.data()),
                                               reinterpret_cast<const int8_t*>(src.data()) + src.size());
                st.extras.digiSlots[size_t(k)] = std::move(g);
            }
        } else if (tag == kSngs) {
            const int count = b.u8();
            songCur = b.u8();
            songs.clear();
            for (int k = 0; k < count && b.ok(); ++k) {
                ymseq::Song sg;
                const auto n = b.take(b.u8());
                if (!b.ok()) break;
                sg.name.assign(reinterpret_cast<const char*>(n.data()), n.size());
                const int entries = b.u16();
                if (!b.has(size_t(entries) * 9)) break;  // truncated: the Songs read so far
                for (int i = 0; i < entries; ++i) {
                    ymseq::SongEntry e;
                    e.pat = b.u8();
                    e.rep = b.u16();
                    e.bpm = b.u16();
                    e.kind = ymseq::SongKind(std::min<int>(b.u8(), int(ymseq::SongKind::Loop)));
                    e.arg = b.u16();
                    readEntryFlags(b, e);
                    sg.entries.push_back(e);
                }
                songs.push_back(std::move(sg));
            }
        } else if (tag == kAuto) {
            autos.clear();
            const int with = b.u8();
            for (int k = 0; k < with && b.ok(); ++k) {
                const int song = b.u8();
                const int count = b.u8();
                std::vector<ymseq::AutoLane> lanes;
                for (int l = 0; l < count && b.ok(); ++l) {
                    const auto idb = b.take(b.u8());
                    if (!b.ok()) break;
                    const std::string id(reinterpret_cast<const char*>(idb.data()), idb.size());
                    ymseq::AutoLane lane;
                    lane.param = id == "tempo" ? ymseq::kAutoTempo : id == "ticks" ? ymseq::kAutoTicks : findParam(id);
                    const int n = b.u16();
                    if (!b.has(size_t(n) * 10)) break;
                    for (int i = 0; i < n; ++i) {
                        ymseq::AutoPoint pt;
                        pt.step = int(std::min<uint32_t>(b.u32(), 1u << 30));
                        pt.value = b.f32();
                        pt.shape = ymseq::AutoShape(std::min<int>(b.u8(), ymseq::kAutoShapes - 1));
                        pt.tension = b.i8();
                        lane.points.push_back(pt);
                    }
                    if (lane.param == ymseq::kAutoTempo || lane.param == ymseq::kAutoTicks || lane.param >= 0)
                        lanes.push_back(std::move(lane));  // unknown id: dropped
                }
                autos.emplace_back(song, std::move(lanes));
            }
        } else if (tag == kSngx) {
            const int count = b.u16();
            songx.clear();
            if (!b.has(size_t(count) * 4)) continue;  // truncated chunk: ignored
            for (int k = 0; k < count; ++k) {
                ymseq::SongEntry e;
                e.kind = ymseq::SongKind(std::min<int>(b.u8(), int(ymseq::SongKind::Loop)));
                e.arg = b.u16();
                readEntryFlags(b, e);
                songx.push_back(e);
            }
        } else if (tag == kRsyn) {
            const uint32_t count = b.u32();
            takeSync.clear();
            if (!b.ok() || count > kRecorderMaxFrames || !b.has(size_t(count) * 5)) continue;  // truncated: ignored
            for (uint32_t k = 0; k < count; ++k) {
                const uint32_t frame = b.u32();
                takeSync.emplace_back(frame, b.u8());
            }
        } else if (tag == kRfmw) {
            const uint32_t count = b.u32();
            takeFm.clear();
            constexpr size_t kEntryBytes = 4 + 1 + 8;
            if (!b.ok() || count > kRecorderMaxFrames * 3 || !b.has(size_t(count) * kEntryBytes)) continue;
            for (uint32_t k = 0; k < count; ++k) {
                const uint32_t frame = b.u32();
                const uint8_t channel = b.u8();
                takeFm.emplace_back(frame, channel, b.u64());
            }
        } else if (tag == kRfms) {
            const uint32_t count = b.u32();
            takeSemis.clear();
            constexpr size_t kEntryBytes = 4 + 1 + 16;
            if (!b.ok() || count > kRecorderMaxFrames * 3 || !b.has(size_t(count) * kEntryBytes)) continue;
            for (uint32_t k = 0; k < count; ++k) {
                const uint32_t frame = b.u32();
                const uint8_t channel = b.u8();
                std::array<uint8_t, 16> wave{};
                for (auto& v : wave) v = b.u8();
                takeSemis.emplace_back(frame, channel, wave);
            }
        } else if (tag == kRecd) {
            RegisterTake t;
            t.chip = uint8_t(std::min<int>(b.u8(), ymengine::kMaxChips - 1));
            t.frameHz = std::clamp<uint32_t>(b.u32(), 1, 1000);
            t.clockNum = b.u64();
            t.clockDen = b.u32();
            const uint32_t n = b.u32();
            // 14 registers, the flags, then per channel generator, value, prescaler and u16 data.
            constexpr size_t kFrameBytes = 14 + 1 + 3 * 5;
            if (!b.ok() || t.clockNum == 0 || t.clockDen == 0 || n > kRecorderMaxFrames || !b.has(size_t(n) * kFrameBytes))
                continue;  // unreadable take: ignored
            t.frames.resize(n);
            for (RegisterFrame& f : t.frames) {
                for (uint8_t& v : f.reg) v = b.u8();
                const uint8_t flags = b.u8();
                f.r13 = (flags & 1) != 0;
                for (size_t k = 0; k < f.fx.size(); ++k) {
                    RegisterFrame::Effect& e = f.fx[k];
                    const uint8_t gen = b.u8();
                    e.on = gen < uint8_t(kGenerators);
                    e.restart = e.on && (flags & (2u << k)) != 0;
                    e.gen = e.on ? Generator(gen) : Generator::Chip;
                    e.value = b.u8();
                    // Ranges of ymengine::MfpSetting: prescaler index 0 to 7, data 1 to 256 (0: stopped).
                    e.timer.prescaler = uint8_t(std::min<int>(b.u8(), 7));
                    e.timer.data = std::min<uint16_t>(b.u16(), 256);
                }
            }
            st.take = std::move(t);
        } else if (tag == kTins) {
            const int count = b.u8();
            for (int t = 0; t < count && b.ok(); ++t) {
                const uint16_t n = b.u16();
                if (b.ok() && t < kTracks) st.extras.trackInstruments[size_t(t)] = n;
            }
        } else if (tag == kSess) {
            ymseq::Project::SessionState& ss = st.extras.seq.session;
            ss.quant = std::min<int>(b.u8(), kSeqLaunchQuants - 1);
            const uint8_t flags = b.u8();
            ss.legato = flags & 1;
            ss.on = flags & 2;
            ss.program = flags & 4;
            ss.curves = flags & 8;
            const int count = b.u8();
            for (int t = 0; t < count && b.ok(); ++t) {
                const int16_t clip = b.i16();
                if (b.ok() && t < kTracks) ss.clips[size_t(t)] = int16_t(std::clamp<int>(clip, -1, ymseq::kPatterns - 1));
            }
            const int follows = b.u16();
            for (int k = 0; k < follows && b.ok(); ++k) {
                const int idx = b.u8();
                const uint8_t after = b.u8(), action = b.u8();
                if (!b.ok() || idx >= ymseq::kPatterns) break;
                st.extras.seq.patterns[size_t(idx)].followAfter = after;
                st.extras.seq.patterns[size_t(idx)].followAction = uint8_t(std::min<int>(action, kSeqFollows - 1));
            }
            // the notes of the cells, Rec's mode, the snapshots. The limits count characters, and
            // the whole length is always read before the text is cut (A-7).
            const auto text = [&b](int max) {
                std::string t;
                const int len = b.u8();
                for (int i = 0; i < len && b.ok(); ++i) t.push_back(char(b.u8()));
                return ymseq::Project::cutChars(t, max);
            };
            if (b.has(2)) {
                const int notes = b.u16();
                for (int k = 0; k < notes && b.ok(); ++k) {
                    const int pat = b.u8(), trk = b.u8();
                    std::string note = text(ymseq::Project::kNoteMax);
                    if (b.ok() && pat < ymseq::kPatterns && trk < kTracks && !note.empty())
                        ss.notes[ymseq::Project::SessionState::cellKey(trk, pat)] = std::move(note);
                }
            }
            if (b.has(1)) ss.recReplace = b.u8() & 1;
            if (b.has(1)) {
                const int snaps = std::min<int>(b.u8(), ymseq::Project::kSnapshotsMax);
                for (int k = 0; k < snaps && b.ok(); ++k) {
                    ymseq::Project::SessionState::Snapshot sn;
                    sn.name = text(ymseq::Project::kSnapshotNameMax);
                    sn.clips.fill(-1);
                    const int count = b.u8();
                    for (int t = 0; t < count && b.ok(); ++t) {
                        const int16_t clip = b.i16();
                        if (b.ok() && t < kTracks)
                            sn.clips[size_t(t)] = int16_t(std::clamp<int>(clip, -1, ymseq::kPatterns - 1));
                    }
                    if (b.ok()) ss.snapshots.push_back(std::move(sn));
                }
            }
            if (b.has(2)) {
                const int off = b.u16();
                for (int k = 0; k < off && b.ok(); ++k) {
                    const int pat = b.u8(), trk = b.u8();
                    if (b.ok() && pat < ymseq::kPatterns && trk < kTracks)
                        ss.noCurves.insert(ymseq::Project::SessionState::cellKey(trk, pat));
                }
            }
            if (b.has(2)) {
                const int names = b.u16();
                for (int k = 0; k < names && b.ok(); ++k) {
                    const int pat = b.u8(), trk = b.u8();
                    std::string name = text(ymseq::Project::kClipNameMax);
                    if (b.ok() && pat < ymseq::kPatterns && trk < kTracks && !name.empty())
                        ss.names[ymseq::Project::SessionState::cellKey(trk, pat)] = std::move(name);
                }
            }
        } else if (tag == kPtnm) {
            const int count = b.u16();
            for (int k = 0; k < count && b.ok(); ++k) {
                const int idx = b.u8();
                const uint8_t col = b.u8();
                std::string name;
                const int len = std::min<int>(b.u8(), ymseq::kPatternNameMax);
                for (int i = 0; i < len && b.ok(); ++i) name.push_back(char(b.u8()));
                if (!b.ok() || idx >= ymseq::kPatterns) break;
                ymseq::Pattern& pat = st.extras.seq.patterns[size_t(idx)];
                pat.color = col <= kTrackColors ? col : 0;
                pat.name = std::move(name);
            }
        } else if (tag == kCtlp) {
            const auto n = b.take(b.u32());
            if (b.ok()) st.extras.controllers.assign(reinterpret_cast<const char*>(n.data()), n.size());
        } else if (tag == kMidm) {
            st.extras.midiFirst = b.u8() != 0 ? 1 : 0;
            const auto n = b.take(b.u32());
            if (b.ok()) st.extras.midiMap.assign(reinterpret_cast<const char*>(n.data()), n.size());
        } else if (tag == kTcol) {
            const int count = b.u8();
            for (int t = 0; t < count && b.ok(); ++t) {
                const uint8_t n = b.u8();
                if (b.ok() && t < kTracks) st.extras.trackColors[size_t(t)] = n <= kTrackColors ? n : 0;
            }
        } else if (tag == kName) {
            const int count = b.u8();
            for (int t = 0; t < count && b.ok(); ++t) {
                const auto n = b.take(b.u8());
                if (!b.ok()) break;
                if (t < kTracks)
                    st.extras.trackNames[size_t(t)].assign(reinterpret_cast<const char*>(n.data()), n.size());
            }
        } else {
            ++res.unknownChunks;
        }
    }
    // SNGX of another Song (different entry count): ignored, the entries stay patterns.
    if (auto& entries = st.extras.seq.song.entries; !songx.empty() && songx.size() == entries.size())
        for (size_t i = 0; i < entries.size(); ++i) {
            entries[i].kind = songx[i].kind;
            entries[i].arg = songx[i].arg;
            entries[i].restart = songx[i].restart;
            entries[i].cycleIn = songx[i].cycleIn;
            entries[i].cycleOut = songx[i].cycleOut;
            entries[i].marker = songx[i].marker;
            entries[i].transpose = songx[i].transpose;
            entries[i].tracks = songx[i].tracks;
            entries[i].volume = songx[i].volume;
            entries[i].speed = songx[i].speed;
        }
    // The Songs: the current one is that of SONG, with its name.
    if (!songs.empty()) {
        ymseq::Project& sp = st.extras.seq;
        songCur = std::clamp(songCur, 0, int(songs.size()) - 1);
        songs[size_t(songCur)].entries = std::move(sp.song.entries);
        sp.setSongs(std::move(songs), songCur);
    }
    if (!autos.empty()) {  // the curves, on their Songs
        ymseq::Project& sp = st.extras.seq;
        std::vector<ymseq::Song> all = sp.allSongs();
        for (auto& [k, lanes] : autos)
            if (k >= 0 && k < int(all.size())) all[size_t(k)].automation = std::move(lanes);
        sp.setSongs(std::move(all), sp.songIndex);
    }
    for (const auto& [frame, value] : takeSync)  // frames outside the take: ignored
        if (frame < st.take.frames.size()) st.take.frames[frame].sync = value;
    for (const auto& [frame, channel, wave] : takeFm)  // likewise, and channels without an FM effect
        if (frame < st.take.frames.size() && channel < 3)
            if (RegisterFrame::Effect& e = st.take.frames[frame].fx[channel]; e.on && e.gen == Generator::Fm) {
                // Steps beyond the effect's count read as 0, multiples beyond the table as its last one.
                e.wave = {};
                e.semis = false;
                for (int i = 0; i < std::min<int>(e.value, kSidWaveSteps); ++i)
                    e.wave[size_t(i)] = uint8_t(std::min<int>(int(wave >> (4 * i) & 15), kFmMultipleCount - 1));
            }
    for (const auto& [frame, channel, wave] : takeSemis)  // likewise, semitones up to kFmSemitoneMax
        if (frame < st.take.frames.size() && channel < 3)
            if (RegisterFrame::Effect& e = st.take.frames[frame].fx[channel]; e.on && e.gen == Generator::Fm) {
                e.wave = {};
                e.semis = true;
                for (int i = 0; i < std::min<int>(e.value, kSidWaveSteps); ++i)
                    e.wave[size_t(i)] = uint8_t(std::min<int>(wave[size_t(i)], ymengine::kFmSemitoneMax));
            }
    sanitize(st.extras);
    res.ok = true;
    return;
}

DecodeResult decodeState(std::span<const uint8_t> data) {
    DecodeResult res;
    decodeInto(res, data);
    return res;
}

std::unique_ptr<DecodeResult> decodeStateOnHeap(std::span<const uint8_t> data) {
    auto res = std::make_unique<DecodeResult>();
    decodeInto(*res, data);
    return res;
}

// ---- Rows of a pattern track (PATN chunk) ----

void setLaneCell(ymseq::Lane& l, int row, int step, int value) noexcept {
    if (row < 0 || row >= kLaneRows || step < 0 || step >= ymseq::kSteps) return;
    const RowRange rg = rowRange(row);
    // (a level out of range is an F, not the mark of an F set on a held step)
    if (row == int(ymseq::Row::Vol) && value > ymengine::kSeqVolFull) value = 15;
    putCell(l, row, step, rg.drop && (value < rg.lo || value > rg.hi) ? rg.empty : std::clamp(value, rg.lo, rg.hi));
}

}  // namespace stym::plugin
