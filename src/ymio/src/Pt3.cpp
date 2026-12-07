// STYM2149 — ymio: Pro Tracker 3 / Vortex Tracker II modules (.pt3) played frame by frame
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymio/Pt3.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace stym::ymio {

namespace {

constexpr size_t kHeader = 0xCA;  // the header and one position at least
// First period (note 0) of each note table; the others equal-tempered from it.
constexpr std::array<double, 4> kFirstPeriod{0xC21, 0xEF8, 0xD10, 0xCDA};

std::string field(std::span<const uint8_t> d, size_t at, size_t n) {
    std::string s;
    for (size_t i = at; i < at + n && i < d.size(); ++i) s += d[i] >= 32 && d[i] < 127 ? char(d[i]) : ' ';
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}

int8_t s8(uint8_t b) noexcept { return int8_t(b); }

}  // namespace

bool looksLikePt3(std::span<const uint8_t> d) noexcept {
    auto starts = [&](const char* s) { return d.size() >= std::strlen(s) && !std::memcmp(d.data(), s, std::strlen(s)); };
    return starts("ProTracker 3.") || starts("Vortex Tracker II");
}

Pt3ParseResult parsePt3(std::span<const uint8_t> d) {
    Pt3ParseResult r;
    if (!looksLikePt3(d)) {
        r.error = "Not a PT3 module.";
        return r;
    }
    if (d.size() < kHeader) {
        r.error = "The PT3 module is damaged.";
        return r;
    }
    Pt3Module m;
    m.data.assign(d.begin(), d.end());
    m.version = d[13] >= '0' && d[13] <= '9' ? d[13] - '0' : 6;
    m.table = d[0x63] & 3;
    m.speed = std::max<int>(1, d[0x64]);
    m.length = d[0x65];
    m.loop = d[0x66];
    m.title = field(d, 0x1E, 32);
    if (field(d, 0x3E, 4) == "by") m.author = field(d, 0x42, 32);
    // The positions: as many as the header says, each below the $FF that ends them.
    int n = 0;
    while (0xC9 + size_t(n) < d.size() && d[0xC9 + size_t(n)] != 0xFF) ++n;
    if (m.length == 0 || m.length > n) m.length = n;
    const size_t patterns = size_t(d[0x67] | d[0x68] << 8);
    if (m.length == 0 || patterns >= d.size()) {
        r.error = "The PT3 module is damaged.";
        return r;
    }
    if (m.loop >= m.length) m.loop = 0;
    r.module = std::move(m);
    return r;
}

uint16_t pt3NotePeriod(int table, int, int note) noexcept {
    note = std::clamp(note, 0, kPt3Notes - 1);
    return uint16_t(std::lround(kFirstPeriod[size_t(table & 3)] * std::exp2(-note / 12.0)));
}

// As the routine builds its table: a step of $11 per volume (one more from volume 8 on) and rounding before 3.5; a
// step of $10, starting from $20, and truncation from 3.5 on.
uint8_t pt3Volume(int version, int v, int a) noexcept {
    v &= 15;
    a &= 15;
    if (v == 0) return 0;
    if (version >= 5) return uint8_t((a * (v + 1) * 16) >> 8);
    const int step = 0x11 * v + (v >= 8 ? 1 : 0);
    const int x = a * step;
    return uint8_t((x >> 8) + ((x >> 7) & 1));
}

Pt3Player::Pt3Player(const Pt3Module& m) : m_(m) {
    delay_ = m_.speed;
    delayCounter_ = 1;
    for (Channel& c : ch_) {
        c.sample = sampleAt(1);
        c.ornament = ornamentAt(0);
        c.skipCounter = 1;
    }
    pos_ = 0;
    startPosition();
}

void Pt3Player::startPosition() {
    const size_t patterns = word(0x67);
    const size_t p = size_t(at(0xC9 + size_t(pos_)) / 3);
    for (size_t c = 0; c < 3; ++c) ch_[c].addr = word(patterns + 6 * p + 2 * c);
    row_ = 0;
}

int Pt3Player::freq(int note) const noexcept { return pt3NotePeriod(m_.table, m_.version, note); }

void Pt3Player::readRow(Channel& c) {
    const int prevNote = c.note, prevSliding = c.toneSliding;
    int counter = 0, f1 = 0, f2 = 0, f3 = 0, f4 = 0, f5 = 0, f8 = 0, f9 = 0;
    auto resetNote = [&](bool on) {
        c.samplePos = 0;
        c.ampSliding = c.noiseSliding = c.envSliding = 0;
        c.ornamentPos = 0;
        c.slideCount = 0;
        c.toneSliding = 0;
        c.toneAcc = 0;
        c.onOff = 0;
        c.enabled = on;
    };
    auto envelope = [&](int shape) {
        shape_ = shape & 15;
        envBase_ = at(c.addr + 1) << 8 | at(c.addr + 2);
        c.addr += 2;
        envSlide_ = 0;
        envDelayCounter_ = 0;
    };
    for (int guard = 0; guard < 64; ++guard) {
        const uint8_t v = at(c.addr);
        bool quit = false;
        if (v >= 0xF0) {
            c.ornament = ornamentAt(v - 0xF0);
            c.sample = sampleAt(at(++c.addr) / 2);
            c.envelope = false;
            c.ornamentPos = 0;
        } else if (v >= 0xD1) {
            c.sample = sampleAt(v - 0xD0);
        } else if (v == 0xD0) {
            quit = true;
        } else if (v >= 0xC1) {
            c.volume = v - 0xC0;
        } else if (v == 0xC0) {
            resetNote(false);
            quit = true;
        } else if (v >= 0xB2) {
            c.envelope = true;
            envelope(v - 0xB1);
            c.ornamentPos = 0;
        } else if (v == 0xB1) {
            c.skip = std::max<int>(1, at(++c.addr));
        } else if (v == 0xB0) {
            c.envelope = false;
            c.ornamentPos = 0;
        } else if (v >= 0x50) {
            c.note = v - 0x50;
            resetNote(true);
            quit = true;
        } else if (v >= 0x40) {
            c.ornament = ornamentAt(v - 0x40);
            c.ornamentPos = 0;
        } else if (v >= 0x20) {
            noiseBase_ = v - 0x20;
        } else if (v >= 0x10) {
            if (v == 0x10) c.envelope = false;
            else {
                c.envelope = true;
                envelope(v - 0x10);
            }
            c.sample = sampleAt(at(++c.addr) / 2);
            c.ornamentPos = 0;
        } else if (v == 1) f1 = ++counter;
        else if (v == 2) f2 = ++counter;
        else if (v == 3) f3 = ++counter;
        else if (v == 4) f4 = ++counter;
        else if (v == 5) f5 = ++counter;
        else if (v == 8) f8 = ++counter;
        else if (v == 9) f9 = ++counter;
        ++c.addr;
        if (quit) break;
    }
    // The commands' parameters, after the row's bytes, the last command's first.
    for (; counter > 0; --counter) {
        if (counter == f1) {
            c.slideDelay = at(c.addr);
            c.slideCount = c.slideDelay;
            c.slideStep = int16_t(word(c.addr + 1));
            c.addr += 3;
            c.simpleGliss = true;
            c.onOff = 0;
            if (c.slideCount == 0 && m_.version >= 7) ++c.slideCount;
        } else if (counter == f2) {
            c.simpleGliss = false;
            c.onOff = 0;
            c.slideDelay = at(c.addr);
            c.slideCount = c.slideDelay;
            c.addr += 3;
            c.slideStep = std::abs(int(int16_t(word(c.addr))));
            c.addr += 2;
            c.toneDelta = freq(c.note) - freq(prevNote);
            c.slideToNote = c.note;
            c.note = prevNote;
            if (m_.version >= 6) c.toneSliding = prevSliding;
            if (c.toneDelta - c.toneSliding < 0) c.slideStep = -c.slideStep;
        } else if (counter == f3) {
            c.samplePos = at(c.addr++);
        } else if (counter == f4) {
            c.ornamentPos = at(c.addr++);
        } else if (counter == f5) {
            c.onOffDelay = at(c.addr);
            c.offOnDelay = at(c.addr + 1);
            c.onOff = c.onOffDelay;
            c.addr += 2;
            c.slideCount = 0;
            c.toneSliding = 0;
        } else if (counter == f8) {
            envDelay_ = at(c.addr);
            envDelayCounter_ = envDelay_;
            envSlideAdd_ = int16_t(word(c.addr + 1));
            c.addr += 3;
        } else if (counter == f9) {
            delay_ = std::max<int>(1, at(c.addr++));
        }
    }
    c.skipCounter = c.skip;
}

void Pt3Player::channelFrame(Channel& c, int& mixer) {
    if (c.enabled) {
        const int sLoop = at(c.sample), sLen = std::max<int>(1, at(c.sample + 1));
        const int oLoop = at(c.ornament), oLen = std::max<int>(1, at(c.ornament + 1));
        const size_t line = c.sample + 2 + 4 * size_t(c.samplePos);
        const uint8_t b0 = at(line), b1 = at(line + 1);
        c.tone = int16_t(word(line + 2)) + c.toneAcc;
        if (b1 & 0x40) c.toneAcc = c.tone;
        const int note = std::clamp(c.note + s8(at(c.ornament + 2 + size_t(c.ornamentPos))), 0, kPt3Notes - 1);
        c.tone = (c.tone + c.toneSliding + freq(note)) & 0xFFF;
        if (c.slideCount > 0 && --c.slideCount == 0) {
            c.toneSliding += c.slideStep;
            c.slideCount = c.slideDelay;
            if (!c.simpleGliss && ((c.slideStep < 0 && c.toneSliding <= c.toneDelta) ||
                                   (c.slideStep >= 0 && c.toneSliding >= c.toneDelta))) {
                c.note = c.slideToNote;
                c.slideCount = 0;
                c.toneSliding = 0;
            }
        }
        int amp = b1 & 15;
        if (b0 & 0x80) {
            if (b0 & 0x40) {
                if (c.ampSliding < 15) ++c.ampSliding;
            } else if (c.ampSliding > -15)
                --c.ampSliding;
        }
        amp = std::clamp(amp + c.ampSliding, 0, 15);
        c.amplitude = pt3Volume(m_.version, c.volume, amp);
        if (!(b0 & 1) && c.envelope) c.amplitude |= 16;
        if (b1 & 0x80) {  // noise off: the field is the envelope's offset
            const int j = ((b0 & 0x20) ? int(int8_t(uint8_t((b0 >> 1) | 0xF0))) : (b0 >> 1) & 15) + c.envSliding;
            if (b1 & 0x20) c.envSliding = j;
            addToEnv_ += j;
        } else {
            addToNoise_ = ((b0 >> 1) & 31) + c.noiseSliding;
            if (b1 & 0x20) c.noiseSliding = addToNoise_;
        }
        mixer |= (b1 >> 1) & 0x48;
        if (++c.samplePos >= sLen) c.samplePos = sLoop < sLen ? sLoop : 0;
        if (++c.ornamentPos >= oLen) c.ornamentPos = oLoop < oLen ? oLoop : 0;
    } else
        c.amplitude = 0;
    mixer >>= 1;
    if (c.onOff > 0 && --c.onOff == 0) {
        c.enabled = !c.enabled;
        c.onOff = c.enabled ? c.onOffDelay : c.offOnDelay;
    }
}

Pt3Frame Pt3Player::tick() {
    Pt3Frame f;
    shape_ = -1;
    if (--delayCounter_ <= 0) {
        f.rowStart = true;
        Channel& a = ch_[0];
        if (--a.skipCounter <= 0) {
            if (at(a.addr) == 0) {  // end of the pattern
                if (++pos_ >= m_.length) {
                    pos_ = m_.loop;
                    ++loops_;
                }
                startPosition();
                noiseBase_ = 0;
                for (Channel& c : ch_) c.skipCounter = 1;  // the three channels start the pattern together
            }
            readRow(a);
            ++row_;
        }
        for (size_t k = 1; k < 3; ++k)
            if (--ch_[k].skipCounter <= 0) readRow(ch_[k]);
        delayCounter_ = delay_;
    }
    addToEnv_ = 0;
    int mixer = 0;
    for (Channel& c : ch_) channelFrame(c, mixer);
    for (size_t k = 0; k < 3; ++k) {
        f.reg[2 * k] = uint8_t(ch_[k].tone);
        f.reg[2 * k + 1] = uint8_t(ch_[k].tone >> 8 & 15);
        f.reg[8 + k] = ch_[k].amplitude;
    }
    f.reg[6] = uint8_t((noiseBase_ + addToNoise_) & 31);
    f.reg[7] = uint8_t(mixer & 63);
    const int env = (envBase_ + addToEnv_ + envSlide_) & 0xFFFF;
    f.reg[11] = uint8_t(env);
    f.reg[12] = uint8_t(env >> 8);
    if (envDelayCounter_ > 0 && --envDelayCounter_ == 0) {
        envDelayCounter_ = envDelay_;
        envSlide_ += envSlideAdd_;
    }
    f.shapeWritten = shape_ >= 0;
    f.reg[13] = uint8_t(std::max(shape_, 0));
    f.position = pos_;
    f.row = std::max(0, row_ - 1);
    return f;
}

YmFile pt3ToYm(const Pt3Module& m, uint32_t maxFrames) {
    YmFile y;
    y.format = YmFormat::YM3;
    y.source = "PT3";
    y.clock = ymcore::MasterClock{kPt3Clock, 1};
    y.playerRate = 50;
    y.title = m.title;
    y.author = m.author;
    y.comment = "Pro Tracker 3." + std::to_string(m.version);
    Pt3Player p(m);
    int loopFrame = m.loop == 0 ? 0 : -1;
    uint32_t n = 0;
    for (; n < maxFrames; ++n) {
        const int before = p.loops();
        const int pos = p.position();
        const Pt3Frame f = p.tick();
        if (p.loops() > before) break;  // back to the loop position: one pass played
        if (loopFrame < 0 && f.position == m.loop && pos != m.loop) loopFrame = int(n);
        y.frames.resize(size_t(n + 1) * YmFile::kStride, 0);
        uint8_t* r = &y.frames[size_t(n) * YmFile::kStride];
        for (unsigned k = 0; k < 13; ++k) r[k] = f.reg[k];
        // R13 $FF: no write.
        r[13] = f.shapeWritten ? f.reg[13] : 0xFF;
    }
    // A module whose first pass plays no frame (its first pattern ends at once) gives an empty dump, frameCount 0:
    // the loader refuses it (loadYmTune).
    y.frameCount = n;
    y.loopFrame = loopFrame > 0 && uint32_t(loopFrame) < n ? uint32_t(loopFrame) : 0;
    return y;
}

}  // namespace stym::ymio
