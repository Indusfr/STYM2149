// STYM2149 — ymio: reading SC68 files
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// See Sc68.h. The chunk layout and the registers of the init come from file68.c and api68.c of sc68 (Benjamin Gerard,
// GPL): read for the format only, no code taken.
#include "ymio/Sc68.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include <optional>
#include <vector>

#include "ymio/Gzip.h"
#include "ymio/Ice.h"

namespace stym::ymio {

namespace {

constexpr char kIdV1[] = "SC68 Music-file / (c) (BeN)jamin Gerard / SasHipA-Dev  ";  // 55 characters and a zero
constexpr size_t kIdV1Size = sizeof(kIdV1);
constexpr char kIdV2[] = "SC68 M2";  // 7 characters and a zero
constexpr size_t kIdV2Size = 8;
constexpr size_t kMaxUnpacked = kSndhMaxSize;  // an unpacked file larger than the machine's memory is refused

// A gzip member with the deflate method: 1F 8B 08.
bool gzipMagic(std::span<const uint8_t> d) noexcept { return d.size() >= 3 && d[0] == 0x1f && d[1] == 0x8b && d[2] == 8; }

// Size of the signature at the start of `d`, 0 if none.
size_t signature(std::span<const uint8_t> d) noexcept {
    if (d.size() >= kIdV1Size && std::memcmp(d.data(), kIdV1, kIdV1Size) == 0) return kIdV1Size;
    if (d.size() >= kIdV2Size && std::memcmp(d.data(), kIdV2, kIdV2Size) == 0) return kIdV2Size;
    return 0;
}

// The data unpacked (gzip, Ice), or as is; nullopt if packed and damaged.
std::optional<std::vector<uint8_t>> unpacked(std::span<const uint8_t> data, bool& packed) {
    packed = false;
    if (gzipMagic(data)) {
        packed = true;
        GunzipResult g = gunzip(data, kMaxUnpacked);
        return std::move(g.data);
    }
    if (isIce(data)) {
        packed = true;
        return iceDepack(data, kMaxUnpacked);
    }
    return std::vector<uint8_t>(data.begin(), data.end());
}

// SC68 chunk sizes and values are little-endian (unlike the 68000 code they carry).
uint32_t le32(const uint8_t* p) noexcept {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

// A zero-terminated string of a chunk (or ended by the chunk's end).
std::string text(const uint8_t* p, size_t n) {
    size_t k = 0;
    while (k < n && p[k] != 0) ++k;
    return std::string(reinterpret_cast<const char*>(p), k);
}

// What the chunks of one MU track say (sc68's defaults applied later): names, external replay, D0, load address (AT),
// rate (FQ), length (FR or TI), hardware (TY), and its music data (DA, pointing into the file).
struct Track {
    std::string title, artist, composer, replay;
    uint32_t d0 = 0, at = 0, frq = 0, frames = 0, seconds = 0, hw = 0;
    bool hasD0 = false;  // a D0 chunk, 0 included
    const uint8_t* data = nullptr;
    size_t size = 0;
};

// sc68's log2hz: the rate class passed in d6.
uint32_t rateClass(uint32_t hz) noexcept { return hz < 75 ? 0 : hz < 150 ? 1 : 2; }

}  // namespace

std::optional<std::vector<uint8_t>> unpackedTune(std::span<const uint8_t> data) {
    if (!gzipMagic(data) && !isIce(data)) return std::nullopt;
    try {
        bool packed = false;
        return unpacked(data, packed);
    } catch (const std::bad_alloc&) {
        return std::nullopt;
    }
}

bool looksLikeSc68(std::span<const uint8_t> data) noexcept {
    if (signature(data)) return true;
    if (!gzipMagic(data) && !isIce(data)) return false;
    try {
        bool packed = false;
        const std::optional<std::vector<uint8_t>> d = unpacked(data, packed);
        return d && signature(*d) != 0;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

// Unpacks, reads the chunk list (disk chunks before the first MU, track chunks after each MU, until EF), then builds
// one SndhStart per track: its image (external replay, then data), its registers and its rate.
SndhParseResult parseSc68(std::span<const uint8_t> data) {
    SndhParseResult r;
    SndhFile f;
    f.format = SndhFile::Format::Sc68;
    std::optional<std::vector<uint8_t>> raw = unpacked(data, f.packed);
    if (!raw) {
        r.error = "The packed SC68 file is damaged.";
        return r;
    }
    const std::vector<uint8_t>& d = *raw;
    const size_t sig = signature(d);
    if (!sig) {
        r.error = "Not an SC68 file.";
        return r;
    }
    // Chunks from the signature on; the base chunk "SC68" (size: the rest of the file) comes first.
    size_t at = sig;
    if (at + 8 > d.size() || std::memcmp(d.data() + at, "SC68", 4) != 0) {
        r.error = "The SC68 file is damaged.";
        return r;
    }
    std::string album, diskArtist, diskComposer, year, ripper, converter;
    int defaultTrack = 0;
    std::vector<Track> tracks;
    bool ended = false;
    while (at + 8 <= d.size()) {
        const uint8_t* c = d.data() + at;
        if (c[0] != 'S' || c[1] != 'C') break;
        const char id[3] = {char(c[2]), char(c[3]), 0};
        const uint32_t declared = le32(c + 4);
        const uint8_t* b = c + 8;
        // The base chunk's size covers the whole file: its content is the chunks that follow.
        const bool base = std::strcmp(id, "68") == 0;
        const size_t size = base ? 0 : declared;
        if (size > d.size() - at - 8) break;
        Track* t = tracks.empty() ? nullptr : &tracks.back();
        const auto u32 = [&]() { return size >= 4 ? le32(b) : 0u; };
        const std::string s = text(b, size);
        if (std::strcmp(id, "EF") == 0) {
            ended = true;
            break;
        } else if (std::strcmp(id, "MU") == 0) {
            if (int(tracks.size()) == kSc68MaxTracks) {  // the first ones kept, the rest not read (review of 13/11/2026)
                ended = true;
                break;
            }
            tracks.emplace_back();
        } else if (std::strcmp(id, "FN") == 0 || std::strcmp(id, "MN") == 0) {
            (t ? t->title : album) = s;
        } else if (std::strcmp(id, "AN") == 0) {
            (t ? t->artist : diskArtist) = s;
        } else if (std::strcmp(id, "CN") == 0) {
            (t ? t->composer : diskComposer) = s;
        } else if (std::strcmp(id, "DF") == 0) {
            defaultTrack = int(u32());
        } else if (std::strcmp(id, "TG") == 0) {
            // A key and its value, two strings.
            const std::string value = s.size() + 1 < size ? text(b + s.size() + 1, size - s.size() - 1) : std::string();
            if (s == "year" && (year.empty() || t)) year = value;
            else if (s == "ripper" && ripper.empty()) ripper = value;
            else if (s == "converter" && converter.empty()) converter = value;
        } else if (t) {
            if (std::strcmp(id, "RE") == 0) t->replay = s;
            else if (std::strcmp(id, "D0") == 0) t->d0 = u32(), t->hasD0 = true;
            else if (std::strcmp(id, "AT") == 0) t->at = u32();
            else if (std::strcmp(id, "FQ") == 0) t->frq = u32();
            else if (std::strcmp(id, "FR") == 0) t->frames = u32() >= 0x1000000u ? 0 : u32();  // as file68: a bad one
            else if (std::strcmp(id, "TI") == 0) t->seconds = u32() > 86400 ? 0 : u32();
            else if (std::strcmp(id, "TY") == 0) t->hw = u32();
            else if (std::strcmp(id, "DA") == 0) {
                t->data = b;
                t->size = size;
            }
        }
        at += 8 + size;
    }
    if (!ended && at < d.size()) {
        r.error = "The SC68 file is damaged.";
        return r;
    }
    if (tracks.empty()) {
        r.error = "The SC68 file holds no track.";
        return r;
    }
    SndhInfo& si = f.info;
    // "n/a" (STYM2149 earlier) and "???" (the specification's default): no title, no author.
    const auto unset = [](const std::string& s) { return s == "n/a" || s == "???"; };
    si.title = unset(album) ? std::string() : album;
    si.year = year;
    si.ripper = ripper;
    si.converter = converter;
    si.subsongs = int(tracks.size());
    si.defaultSubsong = defaultTrack >= 0 && defaultTrack < si.subsongs ? defaultTrack + 1 : 1;
    std::string artist = diskArtist, title = si.title;
    const uint8_t* lastData = nullptr;
    size_t lastSize = 0;
    bool named = false;
    std::string missing;  // the alert of a track whose replay is not embedded
    const uint8_t* prevData = nullptr;  // what the image of the previous track was made of
    size_t prevSize = 0;
    const uint8_t* prevReplay = nullptr;
    bool prevSndh = false;
    for (size_t i = 0; i < tracks.size(); ++i) {
        Track& t = tracks[i];
        if (t.hw & kSc68Amiga) {
            r.error = "Amiga SC68 tracks (Paula sound) are not supported.";
            return r;
        }
        if (!t.data) {  // the previous track's data
            t.data = lastData;
            t.size = lastSize;
        }
        if (!t.data || t.size == 0) {
            r.error = "Track " + std::to_string(i + 1) + " of the SC68 file has no data.";
            return r;
        }
        lastData = t.data;
        lastSize = t.size;
        // Titles and artists: the disk's, then each track's for the tracks after it (file68's valid()).
        if (!t.artist.empty()) artist = t.artist;
        if (!t.title.empty() && !unset(t.title)) title = t.title;
        const std::string name = title == si.title ? std::string() : title;
        named = named || !name.empty();
        si.names.push_back(name.substr(0, kSndhMaxName));
        if (i == 0 && si.composer.empty()) {
            // SCCN, the composer (SCAN by default); SCAN kept apart when it names someone else.
            const std::string composer = !t.composer.empty() ? t.composer : diskComposer;
            const std::string a = unset(artist) ? std::string() : artist;
            si.composer = !composer.empty() && !unset(composer) ? composer : a;
            if (si.composer != a) si.artist = a;
        }
        // The year, ripper and converter, which the format has no chunk for (sc68 3's TG aside): those of the SNDH
        // the first track holds (STYM2149's SC68).
        if (i == 0 && looksLikeSndh({t.data, t.size}) && (si.year.empty() || si.ripper.empty() || si.converter.empty()))
            if (const SndhParseResult in = parseSndh({t.data, t.size}); in.file) {
                if (si.year.empty()) si.year = in.file->info.year;
                if (si.ripper.empty()) si.ripper = in.file->info.ripper;
                if (si.converter.empty()) si.converter = in.file->info.converter;
            }
        // The external replay, then the data. The replay "sndh_ice" only unpacks an SNDH (Ice) and calls it: the SNDH
        // is unpacked here and loaded in its place, its init at the load address, its play 8 bytes after.
        std::span<const uint8_t> replay;
        std::optional<std::vector<uint8_t>> sndh;
        const uint8_t* const source = t.data;  // the data in the file (the image is shared by the same source)
        const size_t sourceSize = t.size;
        const uint8_t* bytes = t.data;  // the data loaded (an SNDH unpacked)
        size_t size = t.size;
        std::string lower = t.replay;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](char ch) { return ch >= 'A' && ch <= 'Z' ? char(ch - 'A' + 'a') : ch; });
        if (lower == "sndh_ice") {
            const std::span<const uint8_t> in(t.data, t.size);
            sndh = isIce(in) ? iceDepack(in, kMaxUnpacked) : std::vector<uint8_t>(in.begin(), in.end());
            if (!sndh || sndh->empty()) {
                r.error = "The packed SC68 file is damaged.";
                return r;
            }
            bytes = sndh->data();
            size = sndh->size();
        } else if (!lower.empty()) {
            replay = sc68Replay(lower);
            if (replay.empty()) {
                // A track whose replay sc68 does not have either (Sanxion (HPN version), track 2: « _hpn-jam »): kept
                // without an image, it does not play; the file is refused only if no track can play.
                missing = "The replay \"" + t.replay + "\" of this SC68 file is not available.";
                SndhStart none;
                none.tickRate = int(t.frq ? std::min<uint32_t>(t.frq, 1000) : 50);
                none.vbl = none.tickRate == 50;
                si.frames.push_back(0);
                f.starts.push_back(std::move(none));
                prevData = nullptr;
                continue;
            }
        }
        SndhStart st;
        st.load = t.at ? t.at : kSc68LoadAddress;
        const size_t replaySize = (replay.size() + 1) & ~size_t(1);
        const size_t total = replaySize + size;
        // In 64 bits: an AT near 4 GB does not wrap around past the test (review of 13/11/2026).
        if (st.load < 0x1000 || st.load & 1 ||
            uint64_t(st.load) + total > uint64_t(kSndhMaxSize - (size_t(1) << 20))) {
            r.error = "The SC68 file does not fit in the Atari memory.";
            return r;
        }
        // The same replay and data as the previous track: the same image (a disk's tracks often share them).
        const SndhStart* prev = f.starts.empty() ? nullptr : &f.starts.back();
        if (prev && prev->image && prevData == source && prevSize == sourceSize && prevReplay == replay.data() &&
            prevSndh == bool(sndh) && prev->image->size() == total) {
            st.image = prev->image;
        } else {
            auto image = std::make_shared<std::vector<uint8_t>>(total, uint8_t(0));
            std::copy(replay.begin(), replay.end(), image->begin());
            std::copy(bytes, bytes + size, image->begin() + std::ptrdiff_t(replaySize));
            st.image = std::move(image);
        }
        prevData = source;
        prevSize = sourceSize;
        prevReplay = replay.data();
        prevSndh = bool(sndh);
        const uint32_t frq = t.frq ? std::min<uint32_t>(t.frq, 1000) : 50;
        st.tickRate = int(frq);
        st.vbl = frq == 50;
        st.d[0] = t.hasD0 ? t.d0 : uint32_t(i + 1);  // an explicit D0 = 0 is kept
        st.d[1] = (t.hw & (kSc68Dma | kSc68Lmc)) ? 0 : 1;
        st.d[2] = uint32_t(size);
        st.d[3] = 0x534e4450;  // 'SNDP', as libsc68 sets it
        st.d[6] = rateClass(frq);
        st.a[0] = st.load + uint32_t(replaySize);
        st.a[6] = st.load;
        si.frames.push_back(t.frames ? t.frames : uint32_t(uint64_t(t.seconds) * frq));
        f.starts.push_back(std::move(st));
    }
    if (std::none_of(f.starts.begin(), f.starts.end(), [](const SndhStart& st) { return bool(st.image); })) {
        r.error = missing;
        return r;
    }
    if (!named) si.names.clear();
    si.tickRate = f.starts[size_t(si.defaultSubsong - 1)].tickRate;
    si.timer = f.starts[size_t(si.defaultSubsong - 1)].vbl ? 'V' : 'C';
    si.timerTag = true;
    r.file = std::move(f);
    return r;
}

}  // namespace stym::ymio
