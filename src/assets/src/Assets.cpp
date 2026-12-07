// STYM2149 — assets: the files read at run time
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "stymassets/Assets.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <system_error>

#include "stymassets/Inflate.h"

namespace stym::assets {

namespace {

namespace fs = std::filesystem;

// The folder and the files read from it, under one lock; each file read once, then kept (its bytes never move).
struct Store {
    std::mutex lock;
    fs::path dir;
    std::map<std::string, std::unique_ptr<std::vector<uint8_t>>, std::less<>> files;
};
Store& store() {
    static Store s;
    return s;
}

// UTF-8 text to a path and back (C++20's u8string is std::basic_string<char8_t>).
fs::path fromUtf8(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string toUtf8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

fs::path fromEnvironment() {
    const char* v = std::getenv("STYM2149_ASSETS");
    if (!v || !*v) return {};
    std::error_code ec;
    const fs::path p = fromUtf8(v);
    return fs::is_directory(p, ec) ? p : fs::path();
}

fs::path pathOf(const fs::path& dir, std::string_view relative) {
    return dir / fromUtf8(relative);
}

}  // namespace

fs::path folder() {
    if (fs::path env = fromEnvironment(); !env.empty()) return env;
    Store& s = store();
    std::lock_guard<std::mutex> g(s.lock);
    return s.dir;
}

void setFolder(const fs::path& dir, bool replace) {
    if (dir.empty()) return;
    Store& s = store();
    std::lock_guard<std::mutex> g(s.lock);
    if (!s.dir.empty() && !replace) return;
    // The files read stay: their spans live for the program's life (Assets.h), and each key holds its folder, so
    // nothing read from the old folder is handed out again (review 22/11/2026, R48).
    s.dir = dir;
}

bool present() {
    const fs::path dir = folder();
    std::error_code ec;
    return !dir.empty() && fs::is_regular_file(pathOf(dir, "fonts/gem-8x16.bdf"), ec);
}

std::span<const uint8_t> file(std::string_view relative) noexcept try {
    const fs::path dir = folder();
    Store& s = store();
    std::lock_guard<std::mutex> g(s.lock);
    const std::string key = toUtf8(dir) + '|' + std::string(relative);
    auto it = s.files.find(key);
    if (it == s.files.end()) {
        auto bytes = std::make_unique<std::vector<uint8_t>>();
        if (!dir.empty()) {
            std::ifstream in(pathOf(dir, relative), std::ios::binary);
            if (in) bytes->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        it = s.files.emplace(key, std::move(bytes)).first;
    }
    return *it->second;
} catch (...) {
    return {};
}

std::string text(std::string_view relative) {
    const std::span<const uint8_t> b = file(relative);
    std::string t;
    t.reserve(b.size());
    for (size_t i = 0; i < b.size(); ++i)
        if (!(b[i] == '\r' && i + 1 < b.size() && b[i + 1] == '\n')) t.push_back(char(b[i]));
    return t;
}

std::vector<std::string> list(std::string_view relative, bool dirs) {
    std::vector<std::string> names;
    const fs::path dir = folder();
    if (dir.empty()) return names;
    std::error_code ec;
    for (fs::directory_iterator it(pathOf(dir, relative), ec), end; !ec && it != end; it.increment(ec))
        if (dirs ? it->is_directory(ec) : it->is_regular_file(ec)) names.push_back(toUtf8(it->path().filename()));
    std::sort(names.begin(), names.end());
    return names;
}

// --------------------------------------------------------------------------------------------------------- PNG

namespace {

uint32_t be32(std::span<const uint8_t> b, size_t at) {
    return uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | b[at + 3];
}

}  // namespace

// Chunks IHDR, PLTE, tRNS and IDAT (the others skipped); the IDAT data a zlib stream: a 2-byte header, the deflate
// stream, an Adler-32 (not checked). Each row: a filter byte (0 None, 1 Sub, 2 Up, 3 Average, 4 Paeth) then its bytes.
Picture decodePng(std::span<const uint8_t> b) {
    static constexpr uint8_t kSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (b.size() < 8 || !std::equal(kSig, kSig + 8, b.begin())) return {};
    uint32_t w = 0, h = 0;
    int depth = 0, ctype = -1, inter = 0;
    std::vector<uint8_t> idat, plte, trns;
    for (size_t pos = 8; pos + 12 <= b.size();) {
        const uint32_t n = be32(b, pos);
        if (pos + 12 + size_t(n) > b.size()) return {};
        const std::span<const uint8_t> body = b.subspan(pos + 8, n);
        const std::string_view kind(reinterpret_cast<const char*>(&b[pos + 4]), 4);
        if (kind == "IHDR" && n >= 13) {
            w = be32(body, 0);
            h = be32(body, 4);
            depth = body[8];
            ctype = body[9];
            inter = body[12];
        } else if (kind == "PLTE") {
            plte.assign(body.begin(), body.end());
        } else if (kind == "tRNS") {
            trns.assign(body.begin(), body.end());
        } else if (kind == "IDAT") {
            idat.insert(idat.end(), body.begin(), body.end());
        } else if (kind == "IEND") {
            break;
        }
        pos += 12 + size_t(n);
    }
    const int channels = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    const bool depthOk = ctype == 3 ? (depth == 1 || depth == 2 || depth == 4 || depth == 8) : depth == 8;
    if (!channels || !depthOk || inter || w == 0 || h == 0 || w > 16384 || h > 16384 || idat.size() < 2) return {};
    const size_t bits = size_t(depth) * size_t(channels);
    const size_t stride = (size_t(w) * bits + 7) / 8, bpp = std::max<size_t>(1, bits / 8);
    const size_t need = (stride + 1) * h;
    std::optional<std::vector<uint8_t>> raw = inflate(std::span<const uint8_t>(idat).subspan(2), need);
    if (!raw || raw->size() < need) return {};
    Picture p;
    p.w = int(w);
    p.h = int(h);
    p.rgba.resize(size_t(w) * h * 4);
    if (ctype == 3) p.index.resize(size_t(w) * h);
    std::vector<uint8_t> prev(stride, 0), line(stride);
    for (size_t y = 0; y < h; ++y) {
        const uint8_t filt = (*raw)[y * (stride + 1)];
        std::copy_n(raw->begin() + std::ptrdiff_t(y * (stride + 1) + 1), stride, line.begin());
        for (size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? line[i - bpp] : 0, up = prev[i], c = i >= bpp ? prev[i - bpp] : 0;
            int add = 0;
            if (filt == 1) {
                add = a;
            } else if (filt == 2) {
                add = up;
            } else if (filt == 3) {
                add = (a + up) / 2;
            } else if (filt == 4) {
                const int q = a + up - c, pa = std::abs(q - a), pb = std::abs(q - up), pc = std::abs(q - c);
                add = pa <= pb && pa <= pc ? a : pb <= pc ? up : c;
            } else if (filt != 0) {
                return {};
            }
            line[i] = uint8_t(line[i] + add);
        }
        prev = line;
        for (size_t x = 0; x < w; ++x) {
            uint8_t* o = &p.rgba[(y * w + x) * 4];
            if (ctype == 3) {
                const size_t bit = x * size_t(depth);
                const int v = (line[bit / 8] >> (8 - depth - int(bit % 8))) & ((1 << depth) - 1);
                if (size_t(v) * 3 + 2 >= plte.size()) return {};
                p.index[y * w + x] = uint8_t(v);
                o[0] = plte[size_t(v) * 3];
                o[1] = plte[size_t(v) * 3 + 1];
                o[2] = plte[size_t(v) * 3 + 2];
                o[3] = size_t(v) < trns.size() ? trns[size_t(v)] : 255;
            } else if (ctype == 0) {
                o[0] = o[1] = o[2] = line[x];
                o[3] = 255;
            } else if (ctype == 4) {
                o[0] = o[1] = o[2] = line[2 * x];
                o[3] = line[2 * x + 1];
            } else if (ctype == 2) {
                o[0] = line[3 * x];
                o[1] = line[3 * x + 1];
                o[2] = line[3 * x + 2];
                o[3] = 255;
            } else {
                std::copy_n(&line[4 * x], 4, o);
            }
        }
    }
    return p;
}

Picture png(std::string_view relative) { return decodePng(file(relative)); }

}  // namespace stym::assets
