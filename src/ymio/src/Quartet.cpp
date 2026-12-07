// STYM2149 — ymio: reading Quartet songs
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymio/Quartet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>

namespace stym::ymio {

namespace {

constexpr size_t kHeader = 16, kRecord = 12;
constexpr size_t kSetNames = 2, kSetOffsets = kSetNames + 7 * size_t(kQuartetSamples);  // 142
constexpr size_t kSetHead = kSetOffsets + 4 * size_t(kQuartetSamples);                  // 222
constexpr size_t kMaxRecords = 65536;      // per score, far beyond the corpus (about 3 000)
constexpr int kLoopForever = 99;           // an 'L' played this many times or more: for ever
constexpr int kRowsPerPattern = 64;
constexpr long kMaxFetch = 100000;         // records read for one note at most: a voice of loops without notes

// The routine's timer A data for each rate index (prescaler 4 at 2.4576 MHz).
constexpr std::array<uint8_t, 21> kTimerData{176, 176, 176, 176, 152, 122, 102, 88, 76, 68, 61,
                                             56,  51,  47,  44,  41,  38,  36,  34, 32, 30};
constexpr int kDefaultRate = 16;

uint16_t be16(std::span<const uint8_t> b, size_t i) noexcept { return uint16_t(b[i] << 8 | b[i + 1]); }
uint32_t be32(std::span<const uint8_t> b, size_t i) noexcept {
    return uint32_t(b[i]) << 24 | uint32_t(b[i + 1]) << 16 | uint32_t(b[i + 2]) << 8 | b[i + 3];
}

bool isCommand(uint16_t c) noexcept {
    return c == 'P' || c == 'R' || c == 'S' || c == 'V' || c == 'l' || c == 'L' || c == 'F';
}

struct Record {
    uint16_t cmd = 0, len = 0;
    int32_t x = 0, y = 0;
};

// The records of the four voices, or nothing when the header or a record is not Quartet's.
std::optional<std::array<std::vector<Record>, kQuartetVoices>> readScore(std::span<const uint8_t> b) {
    if (b.size() < kHeader + kRecord) return std::nullopt;
    const int rate = be16(b, 0), line = be16(b, 4);
    if (rate < 4 || rate > 20 || line < 1 || line > 255 || b[6] < 1 || b[6] > 16 || b[7] < 1 || b[7] > 16)
        return std::nullopt;
    for (size_t i = 8; i < kHeader; ++i)
        if (b[i]) return std::nullopt;
    std::array<std::vector<Record>, kQuartetVoices> v;
    size_t p = kHeader, n = 0;
    for (auto& voice : v) {
        for (;;) {
            if (p + kRecord > b.size() || ++n > kMaxRecords) return std::nullopt;
            Record r{be16(b, p), be16(b, p + 2), int32_t(be32(b, p + 4)), int32_t(be32(b, p + 8))};
            if (!isCommand(r.cmd)) return std::nullopt;
            p += kRecord;
            voice.push_back(r);
            if (r.cmd == 'F') break;
        }
    }
    return v;
}

struct Sample {
    std::string name;
    std::vector<uint8_t> data;
    int64_t loop = -1;
};

// The samples of a set (data empty: none, or a header outside the set), or nothing when it is not a set.
std::optional<std::array<Sample, kQuartetSamples>> readSet(std::span<const uint8_t> b) {
    if (b.size() < kSetHead) return std::nullopt;
    if (b[kSetNames + 6] != 0) return std::nullopt;
    for (size_t i = 0; i < 6; ++i)
        if (b[kSetNames + i] < 32 || b[kSetNames + i] > 126) return std::nullopt;
    std::array<Sample, kQuartetSamples> s;
    int good = 0, named = 0;
    for (size_t k = 0; k < size_t(kQuartetSamples); ++k) {
        const uint32_t o = be32(b, kSetOffsets + 4 * k);
        if (!o) continue;
        ++named;
        if (o < kSetHead || size_t(o) + 8 > b.size()) continue;
        const uint32_t loop = be32(b, o), len = be32(b, size_t(o) + 4) >> 16;
        // A few bytes beyond the end are tolerated: the last sample of a conversion may be cut.
        if (len == 0 || size_t(o) + 8 + len > b.size() + 16) continue;
        if (loop != 0xFFFFFFFFu && (loop >> 16) >= len) continue;
        Sample& x = s[k];
        for (size_t i = 0; i < 6; ++i) {
            const uint8_t c = b[kSetNames + 7 * k + i];
            if (c >= 32 && c < 127) x.name.push_back(char(c));
        }
        while (!x.name.empty() && x.name.back() == ' ') x.name.pop_back();
        while (!x.name.empty() && x.name.front() == ' ') x.name.erase(x.name.begin());
        const size_t end = std::min(b.size(), size_t(o) + 8 + len);
        x.data.assign(b.begin() + std::ptrdiff_t(o + 8), b.begin() + std::ptrdiff_t(end));
        if (loop != 0xFFFFFFFFu && (loop >> 16) < x.data.size()) x.loop = loop >> 16;
        ++good;
    }
    if (good == 0 || (good < 2 && named > 1)) return std::nullopt;
    return s;
}

// One voice played as the routine plays it: a record read each time the length of the last one runs out.
struct Voice {
    const std::vector<Record>* recs = nullptr;
    size_t at = 0;            // next record
    long left = 1;            // ticks before the next record
    int sample = 0;           // 'V'
    struct Loop {
        size_t at;
        int count;            // 0: not counted yet
    };
    std::vector<Loop> loops;
    bool dead = false;        // a voice without notes

    // The next note record ('P', 'R', 'S'), the others played on the way. forever: an 'L' played for ever met first,
    // or the 'F' (the end of the voice's own length).
    const Record* next(bool& ended) {
        for (long n = 0; n < kMaxFetch; ++n) {
            const Record& r = (*recs)[at];
            ++at;
            switch (r.cmd) {
            case 'P':
            case 'R':
            case 'S': return &r;
            case 'V': sample = (r.y >> 2) & 0x3FFF; break;
            case 'l': loops.push_back({at, 0}); break;
            case 'L': {
                if (loops.empty()) break;
                const int times = int(uint32_t(r.y) >> 16);
                Loop& top = loops.back();
                if (top.count == 0 && times >= kLoopForever) ended = true;
                int c = top.count ? top.count : times + 1;
                if (--c == 0) {
                    loops.pop_back();
                } else {
                    top.count = c;
                    at = top.at;
                }
                break;
            }
            default:  // 'F': the voice again from its start
                ended = true;
                at = 0;
                loops.clear();
                break;
            }
        }
        dead = true;
        return nullptr;
    }
};

// The note of a rate step: C-4 (49) at 1.0.
int noteOf(int32_t step) noexcept {
    return 49 + int(std::lround(12.0 * std::log2(double(step) / 65536.0)));
}

}  // namespace

double quartetRateHz(int index) noexcept {
    if (index < 0 || index >= int(kTimerData.size())) index = kDefaultRate;
    return 2457600.0 / 4.0 / kTimerData[size_t(index)];
}

bool looksLikeQuartetScore(std::span<const uint8_t> file) noexcept { return readScore(file).has_value(); }

bool looksLikeQuartetSet(std::span<const uint8_t> file) noexcept { return readSet(file).has_value(); }

XmParseResult parseQuartet(std::span<const uint8_t> score, std::span<const uint8_t> set) {
    XmParseResult out;
    const auto voices = readScore(score);
    if (!voices) {
        out.error = "Not a Quartet score.";
        return out;
    }
    const auto samples = readSet(set);
    if (!samples) {
        out.error = "Not a Quartet sample set.";
        return out;
    }
    const int rateIndex = be16(score, 0), line = be16(score, 4);
    XmModule m;
    m.tracker = "Quartet";
    m.channels = kQuartetVoices;
    m.c4Hz = quartetRateHz(rateIndex);
    // A line of `line` ticks at 200 Hz: speed s and tempo b with s × 2.5 / b = line / 200, b = 500 s / line; the first
    // whole tempo from speed 6 (exact), otherwise speed 6 and the nearest one.
    m.tempo = 6;
    m.bpm = std::clamp(int(std::lround(500.0 * 6 / line)), 32, 255);
    for (const int s : {6, 3, 4, 5, 2, 8, 12, 1, 7, 9, 10, 11, 13, 14, 15, 16, 18, 20, 24, 30, 31}) {
        if (500 * s % line || 500 * s / line < 32 || 500 * s / line > 255) continue;
        m.tempo = s;
        m.bpm = 500 * s / line;
        break;
    }

    // Length: that of the longest voice up to its end ('F' or a loop played for ever), 256 patterns at most.
    const long maxTicks = long(kRowsPerPattern) * kXmMaxPatterns * line;
    long ticks = 0;
    bool cut = false;
    for (int c = 0; c < kQuartetVoices; ++c) {
        Voice v;
        v.recs = &(*voices)[size_t(c)];
        long t = 0;
        bool ended = false;
        while (!ended && t <= maxTicks) {
            const Record* r = v.next(ended);
            if (!r) break;
            if (!ended) t += r->len;
        }
        if (t > maxTicks) cut = true;
        ticks = std::max(ticks, std::min(t, maxTicks));
    }
    const int rows = int(std::max<long>(1, (ticks + line - 1) / line));

    // The cells, line by line.
    std::vector<XmCell> cells(size_t(rows) * kQuartetVoices);
    std::map<int, int> used;  // sample of the set → its notes
    int offLine = 0, missing = 0, silent = 0;
    for (int c = 0; c < kQuartetVoices; ++c) {
        Voice v;
        v.recs = &(*voices)[size_t(c)];
        long t = 0;
        size_t still = 0;  // notes in a row of no length: a voice looping on them would never reach `ticks`
        while (t < ticks) {
            bool ended = false;
            const Record* r = v.next(ended);
            if (!r) break;
            still = r->len ? 0 : still + 1;
            if (still > kMaxRecords) break;
            if (t % line) ++offLine;
            const int row = int(t / line);
            t += r->len;
            if (row >= rows) break;
            XmCell& x = cells[size_t(row) * kQuartetVoices + size_t(c)];
            if (r->cmd == 'R' || r->x <= 0) {
                silent += r->cmd != 'R';
                x.note = kXmKeyOff;
                continue;
            }
            const bool have = v.sample < kQuartetSamples && !(*samples)[size_t(v.sample)].data.empty();
            if (!have) {
                ++missing;
                x.note = kXmKeyOff;
                continue;
            }
            x.note = uint8_t(std::clamp(noteOf(r->x), 1, 96));
            x.instrument = uint8_t(v.sample + 1);  // renumbered below
            ++used[v.sample];
            if (r->cmd == 'S') {  // slides to its note (SLD)
                x.effect = 0x3;
                x.param = 0xFF;
            }
        }
    }
    // Instruments: the samples played, in the order of the set.
    std::map<int, int> xmIns;
    for (const auto& [k, n] : used) {
        (void)n;
        const Sample& s = (*samples)[size_t(k)];
        XmInstrument in;
        in.name = s.name;
        XmSample x;
        x.name = s.name;
        x.data.reserve(s.data.size());
        for (const uint8_t b : s.data) x.data.push_back(int16_t((int(b) - 128) * 256));
        if (s.loop >= 0) {
            x.loopType = 1;
            x.loopStart = uint32_t(s.loop);
            x.loopLength = uint32_t(s.data.size() - size_t(s.loop));
        }
        in.samples.push_back(std::move(x));
        xmIns[k] = int(m.instruments.size()) + 1;
        m.instruments.push_back(std::move(in));
    }
    for (XmCell& x : cells)
        if (x.instrument) x.instrument = uint8_t(xmIns[x.instrument - 1]);
    // Patterns of 64 lines, the same ones shared.
    for (int r0 = 0; r0 < rows; r0 += kRowsPerPattern) {
        XmPattern p;
        p.rows = std::min(kRowsPerPattern, rows - r0);
        p.cells.assign(cells.begin() + std::ptrdiff_t(size_t(r0) * kQuartetVoices),
                       cells.begin() + std::ptrdiff_t(size_t(r0 + p.rows) * kQuartetVoices));
        int at = -1;
        for (size_t q = 0; q < m.patterns.size() && at < 0; ++q)
            if (m.patterns[q].rows == p.rows && m.patterns[q].cells == p.cells) at = int(q);
        if (at < 0) {
            at = int(m.patterns.size());
            m.patterns.push_back(std::move(p));
        }
        m.order.push_back(uint8_t(std::min(at, 255)));
    }
    if (offLine) m.notes.push_back("Notes between lines moved to their line: " + std::to_string(offLine) + ".");
    if (missing) m.notes.push_back("Notes of samples missing from the set left out: " + std::to_string(missing) + ".");
    if (silent) m.notes.push_back("Notes at a rate of 0 left out: " + std::to_string(silent) + ".");
    if (cut) m.notes.push_back("Song cut after 256 patterns.");
    out.module = std::move(m);
    return out;
}

std::optional<QuartetParts> quartetIn(std::span<const uint8_t> image) {
    QuartetParts parts;
    // The scores, in the order of the file; a score found is skipped whole.
    for (size_t p = 0; p + kHeader + kRecord <= image.size(); p += 2) {
        const auto v = readScore(image.subspan(p));
        if (!v) continue;
        parts.scores.push_back(image.subspan(p));
        size_t n = 0;
        for (const auto& voice : *v) n += voice.size();
        p += kHeader + n * kRecord - 2;
    }
    if (parts.scores.empty()) return std::nullopt;
    // The set: the place whose header gives the most samples.
    int best = 0;
    for (size_t p = 0; p + kSetHead <= image.size(); p += 2) {
        if (image[p + kSetNames + 6] != 0) continue;
        const auto s = readSet(image.subspan(p));
        if (!s) continue;
        const int n = int(std::count_if(s->begin(), s->end(), [](const Sample& x) { return !x.data.empty(); }));
        if (n > best) {
            best = n;
            parts.set = image.subspan(p);
        }
    }
    if (!best) return std::nullopt;
    return parts;
}

}  // namespace stym::ymio
