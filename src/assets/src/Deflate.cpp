// STYM2149 — assets: raw deflate streams written (RFC 1951)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "stymassets/Deflate.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <queue>
#include <utility>

namespace stym::assets {

namespace {

constexpr int kWindow = 32768, kMinMatch = 3, kMaxMatch = 258, kMaxChain = 256, kGoodEnough = 128;
constexpr int kHashBits = 15, kHashSize = 1 << kHashBits;
constexpr size_t kBlockSymbols = 1 << 15;  // symbols per block: each block has its own codes

// RFC 1951 3.2.5: the base of each length code (257-285) and distance code (0-29), and their extra bits.
constexpr std::array<uint16_t, 29> kLenBase = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                               31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<uint8_t, 29> kLenExtra = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                               2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<uint16_t, 30> kDistBase = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                                33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                                1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<uint8_t, 30> kDistExtra = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                                6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
// The order the code length code lengths are sent in (3.2.7).
constexpr std::array<uint8_t, 19> kClOrder = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

int lenCode(int len) {
    int i = 28;
    while (kLenBase[size_t(i)] > len) --i;
    return i;
}
int distCode(int dist) {
    int i = 29;
    while (kDistBase[size_t(i)] > dist) --i;
    return i;
}

// A literal (len 0) or a match.
struct Sym {
    uint16_t len = 0;   // 0: literal
    uint16_t value = 0;  // the literal, or the distance
};

class Bits {
public:
    void put(uint32_t v, int n) {
        buf_ |= uint64_t(v) << count_;
        count_ += n;
        while (count_ >= 8) {
            out.push_back(uint8_t(buf_));
            buf_ >>= 8;
            count_ -= 8;
        }
    }
    void code(uint32_t c, int n) {  // a Huffman code, most significant bit first
        uint32_t r = 0;
        for (int i = 0; i < n; ++i) r |= ((c >> i) & 1u) << (n - 1 - i);
        put(r, n);
    }
    void flush() {
        if (count_ > 0) out.push_back(uint8_t(buf_));
        buf_ = 0;
        count_ = 0;
    }
    std::vector<uint8_t> out;

private:
    uint64_t buf_ = 0;
    int count_ = 0;
};

// Code lengths of a Huffman code for the frequencies, none above `limit`; at least two codes, so that every inflater
// takes the tree. Frequencies halved and the code made again while too deep.
std::vector<uint8_t> lengths(std::vector<uint32_t> freq, int limit) {
    const size_t n = freq.size();
    std::vector<uint8_t> len(n, 0);
    int used = int(std::count_if(freq.begin(), freq.end(), [](uint32_t f) { return f > 0; }));
    for (size_t i = 0; used < 2 && i < n; ++i)
        if (freq[i] == 0) {
            freq[i] = 1;
            ++used;
        }
    for (;;) {
        // Nodes: the leaves first, then the merged ones; a parent per node.
        std::vector<int> parent(2 * n, -1);
        using Item = std::pair<uint64_t, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
        for (size_t i = 0; i < n; ++i)
            if (freq[i] > 0) q.push({freq[i], int(i)});
        int next = int(n);
        while (q.size() > 1) {
            const Item a = q.top();
            q.pop();
            const Item b = q.top();
            q.pop();
            parent[size_t(a.second)] = parent[size_t(b.second)] = next;
            q.push({a.first + b.first, next++});
        }
        int deepest = 0;
        for (size_t i = 0; i < n; ++i) {
            if (freq[i] == 0) {
                len[i] = 0;
                continue;
            }
            int d = 0;
            for (int p = parent[i]; p >= 0; p = parent[size_t(p)]) ++d;
            len[i] = uint8_t(std::max(d, 1));
            deepest = std::max(deepest, int(len[i]));
        }
        if (deepest <= limit) return len;
        for (uint32_t& f : freq)
            if (f > 0) f = (f + 1) / 2;
    }
}

// The canonical codes of the lengths (3.2.2).
std::vector<uint32_t> codes(const std::vector<uint8_t>& len) {
    std::array<int, 16> count{};
    for (uint8_t l : len) ++count[l];
    count[0] = 0;
    std::array<uint32_t, 16> next{};
    uint32_t c = 0;
    for (int b = 1; b < 16; ++b) {
        c = (c + uint32_t(count[size_t(b - 1)])) << 1;
        next[size_t(b)] = c;
    }
    std::vector<uint32_t> out(len.size(), 0);
    for (size_t i = 0; i < len.size(); ++i)
        if (len[i]) out[i] = next[len[i]]++;
    return out;
}

// One block with its dynamic codes.
void block(Bits& w, std::span<const Sym> syms, bool last) {
    std::vector<uint32_t> lf(286, 0), df(30, 0);
    for (const Sym& s : syms) {
        if (s.len == 0) ++lf[s.value];
        else {
            ++lf[size_t(257 + lenCode(s.len))];
            ++df[size_t(distCode(s.value))];
        }
    }
    lf[256] = 1;
    const std::vector<uint8_t> ll = lengths(lf, 15), dl = lengths(df, 15);
    int hlit = 286, hdist = 30;
    while (hlit > 257 && ll[size_t(hlit - 1)] == 0) --hlit;
    while (hdist > 1 && dl[size_t(hdist - 1)] == 0) --hdist;
    // Both length lists in one run, compressed with 16 (repeat previous 3-6), 17 (zeros 3-10), 18 (zeros 11-138).
    std::vector<uint8_t> all(ll.begin(), ll.begin() + hlit);
    all.insert(all.end(), dl.begin(), dl.begin() + hdist);
    std::vector<std::pair<uint8_t, uint8_t>> rle;  // symbol, extra value
    for (size_t i = 0; i < all.size();) {
        size_t run = 1;
        while (i + run < all.size() && all[i + run] == all[i]) ++run;
        if (all[i] == 0 && run >= 3) {
            const size_t r = std::min<size_t>(run, 138);
            rle.push_back(r >= 11 ? std::pair<uint8_t, uint8_t>{18, uint8_t(r - 11)} : std::pair<uint8_t, uint8_t>{17, uint8_t(r - 3)});
            i += r;
        } else if (all[i] != 0 && run >= 4) {
            rle.push_back({all[i], 0});
            const size_t r = std::min<size_t>(run - 1, 6);
            rle.push_back({16, uint8_t(r - 3)});
            i += 1 + r;
        } else {
            rle.push_back({all[i], 0});
            ++i;
        }
    }
    std::vector<uint32_t> cf(19, 0);
    for (const auto& [sym, x] : rle) ++cf[sym];
    const std::vector<uint8_t> cl = lengths(cf, 7);
    int hclen = 19;
    while (hclen > 4 && cl[kClOrder[size_t(hclen - 1)]] == 0) --hclen;
    const std::vector<uint32_t> lc = codes(ll), dc = codes(dl), cc = codes(cl);

    w.put(last ? 1 : 0, 1);
    w.put(2, 2);  // dynamic codes
    w.put(uint32_t(hlit - 257), 5);
    w.put(uint32_t(hdist - 1), 5);
    w.put(uint32_t(hclen - 4), 4);
    for (int i = 0; i < hclen; ++i) w.put(cl[kClOrder[size_t(i)]], 3);
    for (const auto& [sym, x] : rle) {
        w.code(cc[sym], cl[sym]);
        if (sym == 16) w.put(x, 2);
        else if (sym == 17) w.put(x, 3);
        else if (sym == 18) w.put(x, 7);
    }
    for (const Sym& s : syms) {
        if (s.len == 0) {
            w.code(lc[s.value], ll[s.value]);
            continue;
        }
        const int li = lenCode(s.len), di = distCode(s.value);
        w.code(lc[size_t(257 + li)], ll[size_t(257 + li)]);
        w.put(uint32_t(s.len - kLenBase[size_t(li)]), kLenExtra[size_t(li)]);
        w.code(dc[size_t(di)], dl[size_t(di)]);
        w.put(uint32_t(s.value - kDistBase[size_t(di)]), kDistExtra[size_t(di)]);
    }
    w.code(lc[256], ll[256]);
}

}  // namespace

std::vector<uint8_t> deflate(std::span<const uint8_t> in) {
    const size_t n = in.size();
    std::vector<int32_t> head(kHashSize, -1), prev(n, -1);
    const auto hash = [&](size_t i) {
        return (uint32_t(in[i]) << 10 ^ uint32_t(in[i + 1]) << 5 ^ uint32_t(in[i + 2])) & (kHashSize - 1);
    };
    const auto insert = [&](size_t i) {
        if (i + kMinMatch > n) return;
        const uint32_t h = hash(i);
        prev[i] = head[h];
        head[h] = int32_t(i);
    };
    // The longest match at i among the earlier positions of its hash chain.
    const auto longest = [&](size_t i, int& dist) {
        int best = 0;
        if (i + kMinMatch > n) return 0;
        const int max = int(std::min<size_t>(kMaxMatch, n - i));
        int chain = kMaxChain;
        for (int32_t j = head[hash(i)]; j >= 0 && chain-- > 0; j = prev[size_t(j)]) {
            const size_t d = i - size_t(j);
            if (d > size_t(kWindow)) break;
            if (in[size_t(j) + size_t(best)] != in[i + size_t(best)]) continue;
            int l = 0;
            while (l < max && in[size_t(j) + size_t(l)] == in[i + size_t(l)]) ++l;
            if (l > best) {
                best = l;
                dist = int(d);
                if (l >= max || l >= kGoodEnough) break;
            }
        }
        return best >= kMinMatch ? best : 0;
    };

    std::vector<Sym> syms;
    syms.reserve(n / 2 + 16);
    size_t i = 0;
    while (i < n) {
        int dist = 0;
        int len = longest(i, dist);
        if (len > 0 && len < kMaxMatch && i + 1 < n) {
            // Lazy matching: a longer match one byte on wins, this byte going out as a literal.
            insert(i);
            int dist2 = 0;
            const int len2 = longest(i + 1, dist2);
            if (len2 > len) {
                syms.push_back({0, in[i]});
                ++i;
                len = len2;
                dist = dist2;
            } else {
                syms.push_back({uint16_t(len), uint16_t(dist)});
                for (size_t k = 1; k < size_t(len); ++k) insert(i + k);
                i += size_t(len);
                continue;
            }
        }
        if (len > 0) {
            syms.push_back({uint16_t(len), uint16_t(dist)});
            for (size_t k = 0; k < size_t(len); ++k) insert(i + k);
            i += size_t(len);
        } else {
            syms.push_back({0, in[i]});
            insert(i);
            ++i;
        }
    }
    Bits w;
    if (syms.empty()) {
        block(w, {}, true);
    } else {
        for (size_t s = 0; s < syms.size(); s += kBlockSymbols) {
            const size_t e = std::min(syms.size(), s + kBlockSymbols);
            block(w, std::span<const Sym>(syms.data() + s, e - s), e == syms.size());
        }
    }
    w.flush();
    return std::move(w.out);
}

}  // namespace stym::assets
