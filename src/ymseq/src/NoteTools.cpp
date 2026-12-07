// STYM2149 — ymseq: Piano Roll tools on a set of notes
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymseq/NoteTools.h"

#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <set>

#include "ymseq/Tables.h"

namespace stym::ymseq {

namespace {
// The span the notes take: first start, last step held.
std::pair<int, int> span(const std::vector<RectNote>& n) {
    int a = kSteps, b = -1;
    for (const RectNote& x : n) {
        a = std::min(a, x.s);
        b = std::max(b, x.s + std::max(1, x.len) - 1);
    }
    return {a, b};
}

// The distinct starts, in order.
std::vector<int> starts(const std::vector<RectNote>& n) {
    std::set<int> s;
    for (const RectNote& x : n) s.insert(x.s);
    return {s.begin(), s.end()};
}
}  // namespace

void numberVoices(std::vector<RectNote>& notes) {
    std::stable_sort(notes.begin(), notes.end(), [](const RectNote& a, const RectNote& b) {
        return a.s != b.s ? a.s < b.s : a.row < b.row;
    });
    for (size_t i = 0; i < notes.size();) {
        size_t j = i;
        while (j < notes.size() && notes[j].s == notes[i].s) ++j;
        // The root it had stays the root; otherwise the lowest note.
        size_t root = i;
        for (size_t k = i; k < j; ++k)
            if (notes[k].v == 1) {
                root = k;
                break;
            }
        int v = 2;
        for (size_t k = i; k < j; ++k) notes[k].v = k == root ? 1 : v++;
        if (root != i) std::rotate(notes.begin() + long(i), notes.begin() + long(root), notes.begin() + long(root) + 1);
        i = j;
    }
}

std::vector<RectNote> legato(std::vector<RectNote> notes) {
    const std::vector<int> st = starts(notes);
    for (RectNote& n : notes) {
        const auto next = std::upper_bound(st.begin(), st.end(), n.s);
        if (next != st.end()) n.len = *next - n.s;
    }
    return notes;
}

std::vector<RectNote> fixedLength(std::vector<RectNote> notes, int len) {
    for (RectNote& n : notes) n.len = std::max(1, len);
    return notes;
}

std::vector<RectNote> retrograde(std::vector<RectNote> notes) {
    // A chord keeps its voices together: each note takes the place its chord's end had, counted from the other side.
    const auto [a, b] = span(notes);
    std::map<int, int> chordEnd;
    for (const RectNote& n : notes) chordEnd[n.s] = std::max(chordEnd[n.s], n.s + std::max(1, n.len) - 1);
    for (RectNote& n : notes) n.s = a + b - chordEnd[n.s];
    numberVoices(notes);
    return notes;
}

std::vector<RectNote> invert(std::vector<RectNote> notes) {
    int lo = 1 << 20, hi = -(1 << 20);
    for (const RectNote& n : notes) {
        lo = std::min(lo, n.row);
        hi = std::max(hi, n.row);
    }
    for (RectNote& n : notes) n.row = lo + hi - n.row;
    numberVoices(notes);
    return notes;
}

std::vector<RectNote> stretch(std::vector<RectNote> notes, int num, int den) {
    if (num <= 0 || den <= 0) return notes;
    const int a = span(notes).first;
    for (RectNote& n : notes) {
        n.s = a + (n.s - a) * num / den;
        n.len = std::max(1, std::max(1, n.len) * num / den);
    }
    numberVoices(notes);
    return notes;
}

std::vector<RectNote> duplicateAfter(const std::vector<RectNote>& notes) {
    const auto [a, b] = span(notes);
    std::vector<RectNote> out = notes;
    for (RectNote& n : out) n.s += b - a + 1;
    return out;
}

std::vector<RectNote> repeatToEnd(const std::vector<RectNote>& clip, int at, int length) {
    std::vector<RectNote> out;
    if (clip.empty()) return out;
    const auto [a, b] = span(clip);
    const int w = b - a + 1;
    for (int off = at; off + w <= length; off += w)
        for (RectNote n : clip) {
            n.s = off + n.s - a;
            out.push_back(n);
        }
    return out;
}

std::vector<RectNote> arpeggiate(std::vector<RectNote> notes) {
    std::map<int, std::vector<RectNote>> chords;
    for (const RectNote& n : notes) chords[n.s].push_back(n);
    std::vector<RectNote> out;
    for (auto& [s, ch] : chords) {
        if (ch.size() < 2) {
            out.push_back(ch.front());
            continue;
        }
        std::sort(ch.begin(), ch.end(), [](const RectNote& x, const RectNote& y) { return x.row < y.row; });
        int len = 1;
        for (const RectNote& n : ch) len = std::max(len, n.len);
        const int k = int(ch.size());
        const int each = std::max(1, len / k);
        // The root's VOL, SLD and CRV go to every note of the arpeggio.
        const RectNote* root = &ch.front();
        for (const RectNote& n : ch)
            if (n.v == 1) root = &n;
        for (int i = 0; i < k; ++i) {
            RectNote n = ch[size_t(i)];
            n.s = s + i * each;
            n.len = i + 1 < k ? each : std::max(1, len - i * each);
            n.vol = root->vol;
            n.slide = root->slide;
            n.slc = root->slc;
            n.v = 1;
            out.push_back(n);
        }
    }
    numberVoices(out);
    return out;
}

int degreeRow(int row, int dir, int scale, int root, int octBase) noexcept {
    const int d = dir >= 0 ? 1 : -1;
    if (scale <= 0 || scale >= kScaleCount || kScales[size_t(scale)].count == 0) return row + d;
    for (int k = 1; k <= 12; ++k)
        if (inScale(octBase + row + d * k, scale, root)) return row + d * k;
    return row + d;
}

std::string chordName(const std::vector<int>& absNotes, int scale, int root) {
    static constexpr std::array<const char*, 12> kNames = {"C",  "C#", "D",  "D#", "E",  "F",
                                                          "F#", "G",  "G#", "A",  "A#", "B"};
    struct Shape {
        uint16_t mask;  // pitch classes from the root
        const char* suffix;
        bool major;  // degree in capitals
    };
    auto m = [](std::initializer_list<int> iv) {
        uint16_t r = 0;
        for (int i : iv) r = uint16_t(r | (1u << (i % 12)));
        return r;
    };
    const std::array<Shape, 20> shapes = {{
        {m({0, 4, 7}), "", true},          {m({0, 3, 7}), "m", false},        {m({0, 4, 7, 11}), "maj7", true},
        {m({0, 3, 7, 10}), "m7", false},   {m({0, 4, 7, 10}), "7", true},     {m({0, 3, 6}), "dim", false},
        {m({0, 4, 8}), "aug", true},       {m({0, 2, 7}), "sus2", true},      {m({0, 5, 7}), "sus4", true},
        {m({0, 3, 7, 11}), "mM7", false},  {m({0, 3, 6, 10}), "m7b5", false}, {m({0, 3, 6, 9}), "dim7", false},
        {m({0, 4, 7, 9}), "6", true},      {m({0, 3, 7, 9}), "m6", false},    {m({0, 2, 4, 7}), "add9", true},
        {m({0, 2, 3, 7}), "madd9", false}, {m({0, 2, 4, 7, 11}), "maj9", true}, {m({0, 2, 3, 7, 10}), "m9", false},
        {m({0, 2, 4, 7, 10}), "9", true},  {m({0, 7}), "5", true},
    }};
    if (absNotes.empty()) return {};
    uint16_t pcs = 0;
    int bass = absNotes.front();
    for (int n : absNotes) {
        pcs = uint16_t(pcs | (1u << ((n % 12 + 12) % 12)));
        bass = std::min(bass, n);
    }
    if (std::popcount(unsigned(pcs)) < 2) return {};
    const int bassPc = (bass % 12 + 12) % 12;
    // The bass as the root first, then the other pitch classes (an inversion: "/bass").
    for (int pass = 0; pass < 2; ++pass)
        for (int r = 0; r < 12; ++r) {
            if ((pass == 0) != (r == bassPc) || !(pcs & (1u << r))) continue;
            const uint16_t rel = uint16_t(((pcs >> r) | (pcs << (12 - r))) & 0xFFF);
            for (const Shape& sh : shapes) {
                if (sh.mask != rel) continue;
                std::string out = std::string(kNames[size_t(r)]) + sh.suffix;
                if (r != bassPc) out += std::string("/") + kNames[size_t(bassPc)];
                if (scale > 0 && scale < kScaleCount && kScales[size_t(scale)].count && inScale(r + 60, scale, root)) {
                    // Degree of the root in the scale, I to VII.
                    static constexpr std::array<const char*, 12> kUp = {"I",   "II",   "III", "IV", "V",   "VI",
                                                                       "VII", "VIII", "IX",  "X",  "XI",  "XII"};
                    static constexpr std::array<const char*, 12> kLow = {"i",   "ii",   "iii", "iv", "v",  "vi",
                                                                        "vii", "viii", "ix",  "x",  "xi", "xii"};
                    const Scale& sc = kScales[size_t(scale)];
                    const int rel0 = ((r - root) % 12 + 12) % 12;
                    for (int k = 0; k < sc.count; ++k)
                        if (sc.degrees[size_t(k)] == rel0) {
                            out += std::string(" ") + (sh.major ? kUp : kLow)[size_t(k)];
                            break;
                        }
                }
                return out;
            }
        }
    return {};
}

}  // namespace stym::ymseq
