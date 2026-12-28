// STYM2149 — ymio: FLAC files of the YM Player's export
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymio/Flac.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace stym::ymio {

namespace {

constexpr uint32_t kMaxPartitionOrder = 8;
constexpr int kMaxOrder = 4;      // fixed predictors
constexpr int kMaxRice4 = 14;     // 4-bit Rice parameters (15: escape)
constexpr int kMaxRice5 = 30;     // 5-bit Rice parameters (31: escape)
constexpr uint32_t kMaxRate = 655350;

// MSB-first bit writer appending to a byte vector.
class Bits {
public:
    explicit Bits(std::vector<uint8_t>& out) : out_(out) {}
    // The n low bits of v (n ≤ 32), most significant first.
    void put(uint32_t v, int n) {
        if (n <= 0) return;
        acc_ = (acc_ << n) | (uint64_t(v) & ((uint64_t(1) << n) - 1));
        bits_ += n;
        while (bits_ >= 8) {
            bits_ -= 8;
            out_.push_back(uint8_t(acc_ >> bits_));
        }
        acc_ &= (uint64_t(1) << bits_) - 1;
    }
    void zeros(uint64_t n) {
        for (; n >= 32; n -= 32) put(0, 32);
        put(0, int(n));
    }
    // Rice code of a folded residual: quotient in unary (zeros then a one), then the k low bits.
    void rice(uint32_t u, int k) {
        zeros(u >> k);
        put(1, 1);
        put(u, k);
    }
    void align() {
        if (bits_ > 0) put(0, 8 - bits_);
    }

private:
    std::vector<uint8_t>& out_;
    uint64_t acc_ = 0;
    int bits_ = 0;
};

// CRC-8 of the frame header (polynomial x^8 + x^2 + x + 1, $07, initial 0) and CRC-16 of the whole frame (polynomial
// $8005, initial 0), both MSB first (RFC 9639, 9.1.8 and 9.3).
constexpr std::array<uint8_t, 256> makeCrc8() {
    std::array<uint8_t, 256> t{};
    for (int i = 0; i < 256; ++i) {
        auto c = uint8_t(i);
        for (int b = 0; b < 8; ++b) c = (c & 0x80) ? uint8_t((c << 1) ^ 0x07) : uint8_t(c << 1);
        t[size_t(i)] = c;
    }
    return t;
}

constexpr std::array<uint16_t, 256> makeCrc16() {
    std::array<uint16_t, 256> t{};
    for (int i = 0; i < 256; ++i) {
        auto c = uint16_t(i << 8);
        for (int b = 0; b < 8; ++b) c = (c & 0x8000) ? uint16_t((c << 1) ^ 0x8005) : uint16_t(c << 1);
        t[size_t(i)] = c;
    }
    return t;
}

constexpr std::array<uint8_t, 256> kCrc8 = makeCrc8();
constexpr std::array<uint16_t, 256> kCrc16 = makeCrc16();

uint8_t crc8(std::span<const uint8_t> bytes) {
    uint8_t c = 0;
    for (const uint8_t b : bytes) c = kCrc8[size_t(c ^ b)];
    return c;
}

uint16_t crc16(std::span<const uint8_t> bytes) {
    uint16_t c = 0;
    for (const uint8_t b : bytes) c = uint16_t((c << 8) ^ kCrc16[size_t((c >> 8) ^ b)]);
    return c;
}

// The WAV exports' conversion (Wav.cpp): NaN as 0, clipping at ±1, truncation towards zero.
int32_t pcm(float x, double scale) noexcept {
    if (std::isnan(x)) return 0;
    return int32_t(std::clamp(double(x), -1.0, 1.0) * scale);
}

// Zigzag folding of a residual: 0, -1, 1, -2... → 0, 1, 2, 3...
uint32_t fold(int32_t r) noexcept { return r >= 0 ? uint32_t(r) << 1 : (uint32_t(-(r + 1)) << 1) | 1u; }

// Residual of the fixed predictor of `order` at sample i (i ≥ order).
int32_t residual(std::span<const int32_t> x, int order, size_t i) noexcept {
    const int64_t a = x[i];
    switch (order) {
    case 0: return int32_t(a);
    case 1: return int32_t(a - x[i - 1]);
    case 2: return int32_t(a - 2 * int64_t(x[i - 1]) + x[i - 2]);
    case 3: return int32_t(a - 3 * int64_t(x[i - 1]) + 3 * int64_t(x[i - 2]) - x[i - 3]);
    default: return int32_t(a - 4 * int64_t(x[i - 1]) + 6 * int64_t(x[i - 2]) - 4 * int64_t(x[i - 3]) + x[i - 4]);
    }
}

// Best Rice parameter for `count` folded residuals summing to `sum`, and its estimated cost in bits (unary part
// estimated as sum >> k): the cost is convex in k, so the search stops at its first rise.
int riceParam(uint64_t sum, uint64_t count, uint64_t& bits) noexcept {
    int k = 0;
    bits = count + sum;
    while (k < kMaxRice5) {
        const uint64_t next = count * uint64_t(k + 2) + (sum >> (k + 1));
        if (next >= bits) break;
        bits = next;
        ++k;
    }
    return k;
}

// Largest partition order for a block of n samples and a predictor order: n divisible by 2^order, each partition
// longer than the warm-up.
uint32_t maxPartitionOrder(size_t n, int order) noexcept {
    uint32_t po = 0;
    while (po < kMaxPartitionOrder && n % (size_t(2) << po) == 0 && (n >> (po + 1)) > size_t(order)) ++po;
    return po;
}

// The way one channel of a block is coded.
struct Plan {
    enum Kind : uint8_t { Constant, Verbatim, Fixed } kind = Verbatim;
    int order = 0;
    uint32_t partitionOrder = 0;
    uint64_t bits = 0;  // estimated size of the subframe
};

// Folded residual sums of each partition at partition order `po` (sums has 2^po entries).
void partitionSums(std::span<const int32_t> x, int order, uint32_t po, std::vector<uint64_t>& sums) {
    const size_t parts = size_t(1) << po, len = x.size() >> po;
    sums.assign(parts, 0);
    for (size_t p = 0; p < parts; ++p) {
        uint64_t s = 0;
        for (size_t i = std::max(p * len, size_t(order)); i < (p + 1) * len; ++i) s += fold(residual(x, order, i));
        sums[p] = s;
    }
}

// Residual part of a fixed subframe at partition order po (coding method, order, parameters, codes), estimated.
uint64_t residualBits(const std::vector<uint64_t>& sums, size_t n, int order, uint32_t po) {
    const size_t len = n >> po;
    uint64_t bits = 2 + 4;
    int maxK = 0;
    for (size_t p = 0; p < sums.size(); ++p) {
        uint64_t b = 0;
        maxK = std::max(maxK, riceParam(sums[p], len - (p == 0 ? size_t(order) : 0), b));
        bits += b + 4;
    }
    if (maxK > kMaxRice4) bits += sums.size();  // 5-bit parameters
    return bits;
}

// The cheapest subframe for one channel of a block, by its exact size in bits: constant, verbatim, or a fixed
// predictor of order 0 to kMaxOrder with the best Rice partition order (each order tried from the finest partition
// down).
Plan plan(std::span<const int32_t> x, int bps, std::vector<uint64_t>& sums) {
    const size_t n = x.size();
    Plan best;
    best.kind = Plan::Verbatim;
    best.bits = 8 + uint64_t(n) * uint64_t(bps);
    if (std::all_of(x.begin(), x.end(), [&](int32_t v) { return v == x[0]; })) {
        best.kind = Plan::Constant;
        best.bits = 8 + uint64_t(bps);
        return best;
    }
    for (int order = 0; order <= kMaxOrder && size_t(order) < n; ++order) {
        const uint32_t top = maxPartitionOrder(n, order);
        partitionSums(x, order, top, sums);
        for (uint32_t po = top;; --po) {
            const uint64_t bits = 8 + uint64_t(order) * uint64_t(bps) + residualBits(sums, n, order, po);
            if (bits < best.bits) {
                best.kind = Plan::Fixed;
                best.order = order;
                best.partitionOrder = po;
                best.bits = bits;
            }
            if (po == 0) break;
            // Partition order po - 1: neighbours merged.
            for (size_t p = 0; p < sums.size() / 2; ++p) sums[p] = sums[2 * p] + sums[2 * p + 1];
            sums.resize(sums.size() / 2);
        }
    }
    return best;
}

// Subframe header (RFC 9639, 9.2): a zero bit, the 6-bit type (0 constant, 1 verbatim, 8 + order fixed), the wasted
// bits flag; then the samples, or the warm-up samples and the Rice-coded residual by partitions.
void writeSubframe(Bits& b, std::span<const int32_t> x, int bps, const Plan& p, std::vector<uint64_t>& sums) {
    b.put(0, 1);  // zero bit padding
    switch (p.kind) {
    case Plan::Constant:
        b.put(0, 6);
        b.put(0, 1);  // no wasted bits
        b.put(uint32_t(x[0]), bps);
        return;
    case Plan::Verbatim:
        b.put(1, 6);
        b.put(0, 1);
        for (const int32_t v : x) b.put(uint32_t(v), bps);
        return;
    case Plan::Fixed: break;
    }
    b.put(uint32_t(8 | p.order), 6);
    b.put(0, 1);
    for (int i = 0; i < p.order; ++i) b.put(uint32_t(x[size_t(i)]), bps);
    partitionSums(x, p.order, p.partitionOrder, sums);
    const size_t len = x.size() >> p.partitionOrder;
    std::array<int, size_t(1) << kMaxPartitionOrder> ks{};
    int maxK = 0;
    for (size_t q = 0; q < sums.size(); ++q) {
        uint64_t unused = 0;
        ks[q] = riceParam(sums[q], len - (q == 0 ? size_t(p.order) : 0), unused);
        maxK = std::max(maxK, ks[q]);
    }
    const bool five = maxK > kMaxRice4;
    b.put(five ? 1 : 0, 2);  // coding method: 4-bit or 5-bit Rice parameters
    b.put(p.partitionOrder, 4);
    for (size_t q = 0; q < sums.size(); ++q) {
        b.put(uint32_t(ks[q]), five ? 5 : 4);
        for (size_t i = std::max(q * len, size_t(p.order)); i < (q + 1) * len; ++i)
            b.rice(fold(residual(x, p.order, i)), ks[q]);
    }
}

// Frame header codes (RFC 9639, 9.1).
uint32_t blockSizeCode(size_t n) noexcept {
    if (n == 4096) return 12;
    return n <= 256 ? 6 : 7;  // 8-bit or 16-bit (n - 1) at the end of the header
}

// The 4-bit rate code of the frame header: a common rate, or 12/13/14 with the rate at the end of the header in kHz
// (8 bits), Hz (16 bits) or tens of Hz (16 bits); 0 when only STREAMINFO can carry it.
uint32_t sampleRateCode(uint32_t rate, uint32_t& extra, int& extraBits) noexcept {
    extraBits = 0;
    switch (rate) {
    case 88200: return 1;
    case 176400: return 2;
    case 192000: return 3;
    case 8000: return 4;
    case 16000: return 5;
    case 22050: return 6;
    case 24000: return 7;
    case 32000: return 8;
    case 44100: return 9;
    case 48000: return 10;
    case 96000: return 11;
    default: break;
    }
    if (rate % 1000 == 0 && rate / 1000 <= 255) {
        extra = rate / 1000;
        extraBits = 8;
        return 12;
    }
    if (rate <= 65535) {
        extra = rate;
        extraBits = 16;
        return 13;
    }
    if (rate % 10 == 0 && rate / 10 <= 65535) {
        extra = rate / 10;
        extraBits = 16;
        return 14;
    }
    return 0;  // from STREAMINFO
}

// Frame number in the "UTF-8" coding of the format (up to 31 bits, 6 bytes).
void codedNumber(Bits& b, uint32_t v) {
    if (v < 0x80) {
        b.put(v, 8);
        return;
    }
    const int n = v < 0x800 ? 2 : v < 0x10000 ? 3 : v < 0x200000 ? 4 : v < 0x4000000 ? 5 : 6;
    b.put((1u << n) - 1, n);  // n ones...
    b.put(0, 1);              // ...then a zero
    b.put(v >> (6 * (n - 1)), 8 - n - 1);
    for (int i = n - 2; i >= 0; --i) b.put(0x80u | ((v >> (6 * i)) & 0x3Fu), 8);
}

// Metadata block headers are big-endian; the VORBIS_COMMENT lengths are little-endian (Vorbis' own convention).
void be(std::vector<uint8_t>& o, uint32_t v, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) o.push_back(uint8_t(v >> (8 * i)));
}

void le32(std::vector<uint8_t>& o, uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(uint8_t(v >> (8 * i)));
}

// STREAMINFO's 34 bytes: min and max block size (16 bits each), min and max frame size (24), rate (20), channels − 1
// (3), bits per sample − 1 (5), total samples (36), MD5 (128, left at 0).
void streamInfo(std::vector<uint8_t>& o, uint32_t block, uint32_t minFrame, uint32_t maxFrame, uint32_t rate, int bits,
                uint64_t samples) {
    Bits b(o);
    b.put(block, 16);
    b.put(block, 16);
    b.put(minFrame, 24);
    b.put(maxFrame, 24);
    b.put(rate, 20);
    b.put(1, 3);  // channels - 1
    b.put(uint32_t(bits - 1), 5);
    b.put(uint32_t(samples >> 32) & 0xFu, 4);
    b.put(uint32_t(samples), 32);
    o.insert(o.end(), 16, 0);  // MD5: unknown
}

}  // namespace

std::string tagText(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const auto c = uint8_t(s[i]);
        if (c >= 0x20 && c < 0x7F) {
            out += char(c);
            continue;
        }
        if (c < 0x20 || c == 0x7F) continue;  // control characters left out
        out += '?';
        // A UTF-8 lead byte: its continuation bytes are part of the same character.
        if ((c & 0xE0) == 0xC0 || (c & 0xF0) == 0xE0 || (c & 0xF8) == 0xF0)
            while (i + 1 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80) ++i;
    }
    return out;
}

std::string replayGainText(double db) {
    char b[16];
    const double v = std::isfinite(db) ? std::clamp(db, -99.99, 99.99) : 0.0;
    std::snprintf(b, sizeof b, "%+06.2f dB", v);
    return b;
}

std::string replayPeakText(double peak) {
    char b[16];
    const double v = std::isfinite(peak) ? std::clamp(peak, 0.0, 9.999999) : 1.0;
    std::snprintf(b, sizeof b, "%.6f", v);
    return b;
}

std::vector<std::pair<std::string, std::string>> replayGainFields(const AudioTags& tags) {
    std::vector<std::pair<std::string, std::string>> f;
    if (tags.trackGain) {
        f.emplace_back(kTrackGainKey, replayGainText(0));
        f.emplace_back(kTrackPeakKey, replayPeakText(1));
    }
    if (tags.albumGain) {
        f.emplace_back(kAlbumGainKey, replayGainText(0));
        f.emplace_back(kAlbumPeakKey, replayPeakText(1));
    }
    return f;
}

std::vector<std::pair<size_t, std::string>> replayGainPatches(std::span<const uint8_t> bytes, bool album, double db,
                                                              double peak) {
    const std::span<const uint8_t> head = bytes.first(std::min<size_t>(bytes.size(), 65536));
    std::vector<std::pair<size_t, std::string>> out;
    auto place = [&](std::string_view key, std::string value) {
        const auto it = std::search(head.begin(), head.end(), key.begin(), key.end());
        const size_t at = size_t(it - head.begin()) + key.size();
        if (it == head.end() || at + 1 + value.size() > head.size() || (head[at] != '=' && head[at] != 0)) return false;
        out.emplace_back(at + 1, std::move(value));
        return true;
    };
    if (!place(album ? kAlbumGainKey : kTrackGainKey, replayGainText(db)) ||
        !place(album ? kAlbumPeakKey : kTrackPeakKey, replayPeakText(peak)))
        return {};
    return out;
}

bool patchReplayGain(std::span<uint8_t> bytes, bool album, double db, double peak) {
    const auto patches = replayGainPatches(bytes, album, db, peak);
    for (const auto& [at, text] : patches) std::copy(text.begin(), text.end(), bytes.begin() + ptrdiff_t(at));
    return !patches.empty();
}

bool ReplayGainSlots::write(ByteSink& sink, double db, double top) const {
    // Both places known, or nothing written (never over the start of the file).
    if (gain == 0 || peak == 0) return sink.ok();
    const std::string g = replayGainText(db), p = replayPeakText(top);
    const uint64_t end = sink.position();
    return sink.seek(gain) && sink.write({reinterpret_cast<const uint8_t*>(g.data()), g.size()}) &&
           sink.seek(peak) && sink.write({reinterpret_cast<const uint8_t*>(p.data()), p.size()}) && sink.seek(end);
}

// "fLaC", then the metadata blocks (1-byte header: last-block flag and type, 24-bit size): STREAMINFO (type 0) and,
// with tags, VORBIS_COMMENT (type 4).
FlacWriter::FlacWriter(ByteSink& sink, int bits, uint32_t rate, const AudioTags& tags)
    : sink_(sink), bits_(bits == 24 ? 24 : 16), rate_(std::clamp<uint32_t>(rate, 1, kMaxRate)) {
    const std::string title = tagText(tags.title), artist = tagText(tags.artist), genre = tagText(tags.genre);
    const auto gains = replayGainFields(tags);
    const bool comments = !title.empty() || !artist.empty() || !genre.empty() || !gains.empty();
    const uint64_t base = sink_.position();
    std::vector<uint8_t> h = {'f', 'L', 'a', 'C'};
    h.push_back(comments ? 0x00 : 0x80);  // STREAMINFO, last block when there are no tags
    be(h, 34, 3);
    streamInfo_ = sink_.position() + h.size();
    streamInfo(h, kBlock, 0, 0, rate_, bits_, 0);
    if (comments) {
        std::vector<uint8_t> c;
        const std::string vendor = "STYM2149";
        le32(c, uint32_t(vendor.size()));
        c.insert(c.end(), vendor.begin(), vendor.end());
        std::vector<std::string> fields;
        if (!title.empty()) fields.push_back("TITLE=" + title);
        if (!artist.empty()) fields.push_back("ARTIST=" + artist);
        if (!genre.empty()) fields.push_back("GENRE=" + genre);
        for (const auto& [key, value] : gains) fields.push_back(key + "=" + value);
        le32(c, uint32_t(fields.size()));
        std::vector<size_t> at;  // where each field's text starts in c
        for (const std::string& f : fields) {
            le32(c, uint32_t(f.size()));
            at.push_back(c.size());
            c.insert(c.end(), f.begin(), f.end());
        }
        h.push_back(0x80 | 4);  // VORBIS_COMMENT, last block
        be(h, uint32_t(c.size()), 3);
        const size_t start = h.size();
        h.insert(h.end(), c.begin(), c.end());
        // The track's values, after "KEY=".
        for (size_t k = 0; k < fields.size(); ++k) {
            const size_t eq = fields[k].find('=') + 1;
            if (fields[k].rfind(kTrackGainKey, 0) == 0) slots_.gain = base + start + at[k] + eq;
            if (fields[k].rfind(kTrackPeakKey, 0) == 0) slots_.peak = base + start + at[k] + eq;
        }
    }
    sink_.write(h);
    left_.reserve(kBlock);
    right_.reserve(kBlock);
}

bool FlacWriter::write(std::span<const float> left, std::span<const float> right) {
    const size_t n = std::min(left.size(), right.size());
    const double scale = bits_ == 24 ? 8388607.0 : 32767.0;
    const bool dith = dither_.on && bits_ == 16;
    auto sample = [&](float x) { return dith ? ditherPcm16(x, dither_) : pcm(x, scale); };
    for (size_t i = 0; i < n; ++i) {
        left_.push_back(sample(left[i]));
        right_.push_back(sample(right[i]));
        if (left_.size() == kBlock && !encodeBlock()) return false;
    }
    frames_ += n;
    return sink_.ok();
}

// One FLAC frame (RFC 9639, 9.1): the channel assignment of the smallest size, the frame header and its CRC-8, the
// two subframes, padding to a byte, the CRC-16.
bool FlacWriter::encodeBlock() {
    const size_t n = left_.size();
    if (n == 0) return true;
    // Stereo decorrelation: side = left - right (one more bit), mid = (left + right) >> 1.
    std::vector<int32_t> side(n), mid(n);
    for (size_t i = 0; i < n; ++i) {
        side[i] = left_[i] - right_[i];
        mid[i] = (left_[i] + right_[i]) >> 1;
    }
    std::vector<uint64_t> sums;
    const Plan pl = plan(left_, bits_, sums), pr = plan(right_, bits_, sums);
    const Plan ps = plan(side, bits_ + 1, sums), pm = plan(mid, bits_, sums);
    // Channel assignment (RFC 9639, 9.1.3): 1 independent, 8 left/side, 9 side/right, 10 mid/side.
    const std::array<uint64_t, 4> cost = {pl.bits + pr.bits, pl.bits + ps.bits, ps.bits + pr.bits, pm.bits + ps.bits};
    const auto pick = size_t(std::min_element(cost.begin(), cost.end()) - cost.begin());
    static constexpr std::array<uint32_t, 4> kAssign = {1, 8, 9, 10};

    out_.clear();
    Bits b(out_);
    b.put(0x3FFE, 14);  // sync code
    b.put(0, 1);        // reserved
    b.put(0, 1);        // fixed block size
    const uint32_t bs = blockSizeCode(n);
    uint32_t rateExtra = 0;
    int rateBits = 0;
    b.put(bs, 4);
    b.put(sampleRateCode(rate_, rateExtra, rateBits), 4);
    b.put(kAssign[pick], 4);
    b.put(bits_ == 24 ? 6 : 4, 3);  // sample size
    b.put(0, 1);
    codedNumber(b, frameNumber_);
    if (bs == 6) b.put(uint32_t(n - 1), 8);
    if (bs == 7) b.put(uint32_t(n - 1), 16);
    b.put(rateExtra, rateBits);
    b.put(crc8(out_), 8);
    switch (pick) {
    case 0:
        writeSubframe(b, left_, bits_, pl, sums);
        writeSubframe(b, right_, bits_, pr, sums);
        break;
    case 1:
        writeSubframe(b, left_, bits_, pl, sums);
        writeSubframe(b, side, bits_ + 1, ps, sums);
        break;
    case 2:
        writeSubframe(b, side, bits_ + 1, ps, sums);
        writeSubframe(b, right_, bits_, pr, sums);
        break;
    default:
        writeSubframe(b, mid, bits_, pm, sums);
        writeSubframe(b, side, bits_ + 1, ps, sums);
        break;
    }
    b.align();
    b.put(crc16(out_), 16);
    const auto size = uint32_t(out_.size());
    minFrame_ = frameNumber_ == 0 ? size : std::min(minFrame_, size);
    maxFrame_ = std::max(maxFrame_, size);
    ++frameNumber_;
    left_.clear();
    right_.clear();
    return sink_.write(out_);
}

bool FlacWriter::finish() {
    if (finished_) return sink_.ok();
    finished_ = true;
    if (!encodeBlock()) return false;
    const uint64_t end = sink_.position();
    // Block size: kBlock, or the only block's when the stream is shorter; 16 at least, the format's minimum (the last
    // block, shorter, is outside it): a stream of fewer samples was refused by decoders.
    const auto block = std::max<uint32_t>(16, uint32_t(frames_ > 0 && frames_ < kBlock ? frames_ : kBlock));
    std::vector<uint8_t> info;
    streamInfo(info, block, minFrame_, maxFrame_, rate_, bits_, frames_);
    return sink_.seek(streamInfo_) && sink_.write(info) && sink_.seek(end);
}

}  // namespace stym::ymio
