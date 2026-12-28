// STYM2149 — ymio: reading SNDH files by emulating the Atari
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Tags and render loop taken from SndhRenderer.cpp of AtariAudio 1.26 (Arnaud Carré, MIT licence), with bounds on
// every read of the header.
#include "ymio/Sndh.h"

#include <AtariMachine.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <string_view>
#include <mutex>
#include <new>

#include "ymengine/Dma.h"
#include "ymio/Ice.h"

namespace stym::ymio {

namespace {

// AtariAudio's kAtariSTECpuClock and ComputeHostSamplePerTick: VBL of 313 lines of 512 cycles at 8 021 247 Hz.
constexpr uint64_t kAtariCpuClock = 8021247;
// Samples between two play calls at `rate`: one PAL VBL (50.05 Hz) scaled by 50 / tickRate, at least 1.
uint32_t hostSamplesPerTick(uint32_t rate, int tickRate) noexcept {
    const uint64_t n = uint64_t(rate) * 313 * 512 * 50 / (uint64_t(tickRate) * kAtariCpuClock);
    return uint32_t(std::max<uint64_t>(1, n));
}

// Bounded reads at an offset of the unpacked file: nothing is read past its end (a number there reads as 0, a string
// stops at the end).
class Header {
public:
    explicit Header(std::span<const uint8_t> d) noexcept : d_(d) {}
    bool has(size_t at, const char* tag) const noexcept {
        const size_t n = std::strlen(tag);
        return at + n <= d_.size() && std::memcmp(d_.data() + at, tag, n) == 0;
    }
    uint32_t be16(size_t at) const noexcept {
        return at + 2 <= d_.size() ? uint32_t(d_[at]) << 8 | d_[at + 1] : 0;
    }
    uint32_t be32(size_t at) const noexcept { return be16(at) << 16 | be16(at + 2); }
    // Zero-terminated string (or terminated by the end of the data, or after `max` characters).
    std::string text(size_t at, size_t max = SIZE_MAX) const {
        std::string s;
        for (; at < d_.size() && d_[at] != 0 && s.size() < max; ++at) s += char(d_[at]);
        return s;
    }
    size_t skip(size_t at) const noexcept {  // SkipNTString
        while (at < d_.size() && d_[at] != 0) ++at;
        return at + 1;
    }
    // atoi: blanks, sign, digits (bounded to 7 digits).
    int number(size_t at, size_t maxChars = SIZE_MAX) const noexcept {
        const size_t end = std::min(d_.size(), at > SIZE_MAX - maxChars ? SIZE_MAX : at + maxChars);
        while (at < end && (d_[at] == ' ' || (d_[at] >= 9 && d_[at] <= 13))) ++at;
        bool neg = false;
        if (at < end && (d_[at] == '-' || d_[at] == '+')) neg = d_[at++] == '-';
        int v = 0;
        for (int digits = 0; at < end && d_[at] >= '0' && d_[at] <= '9' && digits < 7; ++at, ++digits)
            v = v * 10 + (d_[at] - '0');
        return neg ? -v : v;
    }

private:
    std::span<const uint8_t> d_;
};

// Unpacked SNDH: a BRA instruction ($60xx) at the start and the "SNDH" mark at byte 12.
bool rawSndh(std::span<const uint8_t> d) noexcept {
    return d.size() > 16 && d[0] == 0x60 && std::memcmp(d.data() + 12, "SNDH", 4) == 0;
}

}  // namespace

bool looksLikeSndh(std::span<const uint8_t> data) noexcept {
    if (isIce(data)) return true;  // most SNDH files are packed
    return rawSndh(data);
}

// Unpacks Ice, checks the mark and the size (the image must fit above the load address), reads the header tags
// (AtariAudio's rules, with bounds), then the subsong names and the play-entry patch.
std::vector<uint8_t> sndhSubsongTags(int defaultSubsong, int subsongs, const std::vector<std::string>& names) {
    std::vector<uint8_t> o;
    const auto text = [&o](std::string_view s) { o.insert(o.end(), s.begin(), s.end()); };
    if (defaultSubsong > 1 && defaultSubsong <= subsongs) {
        const std::string nn = (defaultSubsong < 10 ? "0" : "") + std::to_string(defaultSubsong);
        text("!#"), text(nn), o.push_back(0);
        text("#!"), text(nn);
    }
    if (o.size() & 1) o.push_back(0);
    const size_t n = size_t(std::max(subsongs, 0));
    if (std::none_of(names.begin(), names.end(), [](const std::string& s) { return !s.empty(); })) return o;
    const size_t table = 4 + 2 * n;  // a tag and its words
    std::vector<size_t> at(n);  // each name's offset from the first table
    size_t off = 2 * table;
    for (size_t k = 0; k < n; ++k) {
        at[k] = off;
        off += (k < names.size() ? names[k].size() : 0) + 1;
    }
    for (const size_t t : {size_t(0), table}) {
        text(t ? "#!SN" : "!#SN");
        for (size_t k = 0; k < n; ++k) {
            const size_t d = at[k] - t;
            o.push_back(uint8_t(d >> 8)), o.push_back(uint8_t(d));
        }
    }
    for (size_t k = 0; k < n; ++k) {
        if (k < names.size()) text(names[k]);
        o.push_back(0);
    }
    return o;
}

std::string sndhFlagLetters(const SndhFlags& f) {
    std::string s;
    if (f.timer[0]) s += 'a';
    if (f.timer[1]) s += 'b';
    if (f.timer[2]) s += 'd';
    if (f.ste) s += 'e';
    if (f.digi) s += 'g';
    if (f.microwire) s += 'l';
    s += 'y';
    for (int r = 0; r < 4; ++r)
        if (f.rate[r]) s += char('0' + r);
    if (f.stereo) s += 'S';
    return s;
}

SndhParseResult parseSndh(std::span<const uint8_t> data) {
    SndhParseResult r;
    SndhFile f;
    if (isIce(data)) {
        auto out = iceDepack(data, kSndhMaxSize - kSndhLoadAddress);
        if (!out) {
            r.error = "The packed data (Ice) is damaged.";
            return r;
        }
        f.image = std::move(*out);
        f.packed = true;
    } else {
        f.image.assign(data.begin(), data.end());
    }
    const std::span<const uint8_t> d(f.image);
    if (!rawSndh(d)) {
        r.error = "Not an SNDH file.";
        return r;
    }
    if (d.size() > kSndhMaxSize - kSndhLoadAddress) {
        r.error = "The SNDH file is too large for the Atari memory.";
        return r;
    }
    const Header h(d);
    // bra.w (or bra.s) to the init: the header stops there.
    size_t headerSize = h.be16(2) + 2;
    if (d[1]) headerSize = size_t(d[1]) + 2;
    const size_t end = std::min(headerSize, d.size());
    SndhInfo& si = f.info;
    bool frms = false;
    int tags = 0;
    std::vector<uint32_t> len(kSndhMaxSubsongs, 0), seconds(kSndhMaxSubsongs, 0);
    bool timed = false;
    size_t namesAt = 0;  // the !#SN tag, read once the tags are
    int namesCount = 0;
    // Tags from byte 16 to the target of the first BRA, in AtariAudio's order of tests; an unknown byte is skipped
    // one at a time, so padding and unknown tags are passed over.
    for (size_t at = 16; at + 4 <= end;) {
        // The table of the subsong names, read below: "!#SN" (AtariAudio) or "#!SN" (the SNDH 2.2 specification).
        if (h.has(at, "!#SN") || h.has(at, "#!SN")) {
            namesAt = at;
            namesCount = si.subsongs;
            // The names after the table are text, not tags: a name such as "TITLE THEME" or "Track ##2" changed the
            // title or the number of subsongs (our own SNDH write them there). Skipped to the end of the last one.
            const size_t table = 4 + size_t(si.subsongs) * 2;
            size_t past = at + table;
            for (int i = 0; i < si.subsongs; ++i)
                if (const size_t off = h.be16(at + 4 + size_t(i) * 2); off >= table && at + off < end)
                    past = std::max(past, h.skip(at + off));
            at = past;
            ++tags;
        }
        if (h.has(at, "!#")) {
            si.defaultSubsong = h.number(at + 2);
            at = h.skip(at + 2);
            ++tags;
        } else if (h.has(at, "#!") && at + 4 <= end && d[at + 2] >= '0' && d[at + 2] <= '9' && d[at + 3] >= '0' && d[at + 3] <= '9') {
            // "#!nn" of the specification: two digits, no zero byte.
            si.defaultSubsong = h.number(at + 2, 2);
            at += 4;
            ++tags;
        } else if (h.has(at, "TITL")) {
            si.title = h.text(at + 4);
            at = h.skip(at + 4);
            ++tags;
        } else if (h.has(at, "COMM")) {
            si.composer = h.text(at + 4);
            at = h.skip(at + 4);
            ++tags;
        } else if (h.has(at, "RIPP")) {
            si.ripper = h.text(at + 4);
            at = h.skip(at + 4);
            ++tags;
        } else if (h.has(at, "CONV")) {
            si.converter = h.text(at + 4);
            at = h.skip(at + 4);
            ++tags;
        } else if (h.has(at, "YEAR")) {
            si.year = h.text(at + 4);
            at = h.skip(at + 4);
            ++tags;
        } else if (h.has(at, "##")) {
            si.subsongs = h.number(at + 2, 2);
            if (si.subsongs <= 0 || si.subsongs > kSndhMaxSubsongs) si.subsongs = 1;  // broken tag
            at += 4;
            ++tags;
        } else if (h.has(at, "TIME")) {
            at += 4;
            if (at & 1) ++at;  // aligned word (even address in the file)
            // Seconds, turned into ticks once the rate is known and bounded (a TC tag may come after).
            for (int i = 0; i < si.subsongs; ++i, at += 2) seconds[size_t(i)] = h.be16(at);
            timed = true;
            ++tags;
        } else if (h.has(at, "FRMS")) {
            at += 4;
            for (int i = 0; i < si.subsongs; ++i, at += 4) len[size_t(i)] = h.be32(at);
            frms = true;
            ++tags;
        } else if (h.has(at, "HDNS")) {
            break;
        } else if (h.has(at, "TA") || h.has(at, "TB") || h.has(at, "TC") || h.has(at, "TD") || h.has(at, "!V")) {
            si.timer = char(d[at + 1]);
            si.timerTag = true;
            si.tickRate = h.number(at + 2);
            at = h.skip(at + 2);
            ++tags;
        } else {
            ++at;
        }
    }
    // AtariAudio also looks up lengths in its timedb base without FRMS: not here (licence to check)
    if (tags < 1) {
        r.error = "The SNDH header has no tag.";
        return r;
    }
    if (si.defaultSubsong < 1 || si.defaultSubsong > si.subsongs) si.defaultSubsong = 1;
    // Zero or negative rate (broken tag): AtariAudio would divide by zero; 50 Hz as without a tag.
    if (si.tickRate <= 0) si.tickRate = 50;
    si.tickRate = std::min(si.tickRate, 1000);
    if (timed)  // FRMS, exact, wins over TIME where it gives a length
        for (int i = 0; i < si.subsongs; ++i)
            if (!frms || !len[size_t(i)]) len[size_t(i)] = seconds[size_t(i)] * uint32_t(si.tickRate);
    si.frames.assign(len.begin(), len.begin() + si.subsongs);
    // The names of the subsongs: a word per subsong after the tag, the offset of its zero-terminated name from
    // the tag. An offset into the table itself names none.
    bool named = false;
    for (int i = 0; i < namesCount && i < si.subsongs; ++i) {
        const size_t off = h.be16(namesAt + 4 + size_t(i) * 2);
        std::string name = off >= 4 + size_t(namesCount) * 2 ? h.text(namesAt + off, kSndhMaxName) : std::string();
        named = named || !name.empty();
        si.names.push_back(std::move(name));
    }
    if (named) si.names.resize(size_t(si.subsongs));
    else si.names.clear();
    // A play entry whose bra.w goes back before the file (Kelly_Dave/Last_Ninja_2: bra.w $8000, the routine at
    // +32 768): the 68000 takes the displacement as signed and runs into empty memory, on an ST too. Read unsigned, it
    // lands in the file: the entry becomes a jmp to it (over the 2 bytes after it, the start of the SNDH tag, read
    // above). Indus, 09/11/2026 07:59.
    if (f.image.size() >= 16 && f.image[8] == 0x60 && f.image[9] == 0x00) {
        const int disp = int16_t(uint16_t(f.image[10] << 8 | f.image[11]));
        const uint32_t forward = 10 + uint32_t(uint16_t(disp));
        if (disp < 0 && int(10) + disp < 0 && forward + 2 <= f.image.size()) {
            const uint32_t to = kSndhLoadAddress + forward;
            const uint8_t jmp[6] = {0x4e, 0xf9, uint8_t(to >> 24), uint8_t(to >> 16), uint8_t(to >> 8), uint8_t(to)};
            std::copy(std::begin(jmp), std::end(jmp), f.image.begin() + 8);
            f.playPatched = true;
        }
    }
    r.file = std::move(f);
    return r;
}

// ------------------------------------------------------------------------------------------------- capture

// The machine is built in zeroed raw memory by newAtariMachine() below, so it is destroyed the same way.
void AtariMachineDelete::operator()(AtariMachine* m) const noexcept {
    m->~AtariMachine();
    ::operator delete(static_cast<void*>(m));
}

// AtariAudio leaves members of its machine without an initial value (Ym2149c, SteDac): the memory is zeroed before
// construction, for an identical capture at each playback.
AtariMachinePtr newAtariMachine() {
    void* mem = ::operator new(sizeof(AtariMachine));
    std::memset(mem, 0, sizeof(AtariMachine));
    return AtariMachinePtr(new (mem) AtariMachine());
}

void startMachine(AtariMachine& m, uint32_t rate) {
    static std::mutex startup;
    const std::lock_guard<std::mutex> lock(startup);
    m.Startup(rate);
}

// Builds the machine, loads the file (or the SC68 track's image), installs the observers, then runs the init; its
// writes wait in pending_ for the first run().
SndhCapture::SndhCapture(const SndhFile& file, int subsong, uint32_t rate)
    : machine_(newAtariMachine()), rate_(std::max<uint32_t>(rate, 1000)) {
    spt_ = spt100_ = sptFile_ = hostSamplesPerTick(rate_, file.tickRate(subsong));
    vblPlay_ = file.vbl(subsong);
    AtariMachine& m = *machine_;
    // Ym2149c::Reset draws the state of the tone edges from a global generator: only one machine starts at a time
    // (startMachine). No effect on the capture (chip channels muted).
    startMachine(m, rate_);
    m.MuteVoices(7);  // chip channels muted: the machine's output is that of the STE DAC
    // Muted, the chip's synthesis gives 0 at every sample (its mix table's level 0, through its DC filter): left out,
    // the output and what the 68000 reads are the same (optimisation review 22/11/2026, O10: imports and YM Player).
    m.SetSynth(false);
    if (subsong < 1 || subsong > file.info.subsongs) return;
    // An SC68: its replay and data at the load address of the subsong, the init called with the registers it
    // asks for.
    const SndhStart* start = file.start(subsong);
    if (file.format == SndhFile::Format::Sc68 && (!start || !start->image)) return;
    if (start) {
        if (!m.Upload(start->image->data(), start->load, uint32_t(start->image->size()))) return;
        for (int r = 0; r < 8; ++r) m.SetCpuRegister(M68K_REG_D0 + r, start->d[size_t(r)]);
        for (int r = 0; r < 7; ++r) m.SetCpuRegister(M68K_REG_A0 + r, start->a[size_t(r)]);
        play_ = start->load + 8;
        // An init or a play that jumps into a timer handler and returns with its RTE (Exolon, Dark Fusion: the
        // stack frame libsc68 leaves lets RTE return too).
        // Not over a routine loaded across the word of $2700 that this return writes (an SC68 at AT $1000 to $2700):
        // the plain RTS return there (review of 13/11/2026).
        const uint64_t end = uint64_t(start->load) + start->image->size();
        constexpr uint32_t kRteWord = 0x2700;  // AtariMachine::RTE_SAFE_RESET_ADDR
        m.SetRteSafeReturn(end <= kRteWord || start->load >= kRteWord + 2);
    } else if (!m.Upload(file.image.data(), kSndhLoadAddress, uint32_t(file.image.size()))) {
        return;
    }
    m.SetYmPortObserver(&SndhCapture::observe, this);
    m.SetMicrowireObserver(&SndhCapture::observeMicrowire, this);
    std::vector<SndhEvent> init;
    out_ = &init;
    budget_ = kMaxEventsPerRun;
    ok_ = start ? m.Jsr(start->load, start->d[0]) : m.Jsr(kSndhLoadAddress, uint32_t(subsong));
    // An init that writes over its own play entry (Zerkman/Ah_Que_Coucou: move.b #$0f to the bra.w of the play, an
    // illegal instruction then): the entry of the file is put back, as long as the init left no branch or jump there.
    if (ok_ && !start && file.image.size() >= 12) {
        const auto isEntry = [](uint8_t op) { return op == 0x60 || op == 0x4e; };  // bra, jmp
        const uint8_t now = uint8_t(m.memRead8(kSndhLoadAddress + 8));
        // A patched entry is a 6-byte jmp: all of it, bytes 12 and 13 with it.
        const uint32_t entryEnd = file.playPatched ? 14 : 12;
        if (isEntry(file.image[8]) && !isEntry(now) && file.image.size() >= entryEnd)
            for (uint32_t k = 8; k < entryEnd; ++k) m.memWrite8(kSndhLoadAddress + k, file.image[k]);
    }
    out_ = nullptr;
    pending_ = std::move(init);
}

SndhCapture::~SndhCapture() = default;

uint8_t SndhCapture::peek(uint32_t address) { return uint8_t(machine_->memRead8(address)); }

// After each sample: a frame starts where the DMA comes on, or where its address jumps (the end of a frame
// reached, the next one fetched from the start and end registers, SteDac::FetchSamplePtr).
// STE DMA sound registers (bytes at odd addresses): $FF8901 control (bit 0 on, bit 1 loop), $FF8903/05/07 frame
// start, $FF8909/0B/0D current address, $FF890F/11/13 frame end, $FF8921 mode (bits 0-1 rate, bit 7 mono).
void SndhCapture::pollDma() {
    const uint8_t ctrl = peek(0xff8901);
    if (!(ctrl & 1)) {
        if (dmaOn_) dmaFrames_.push_back({sample_, 0, 0, peek(0xff8921), ctrl, -1});
        dmaOn_ = false;
        return;
    }
    const auto reg24 = [this](uint32_t a) {
        return uint32_t(peek(a)) << 16 | uint32_t(peek(a + 2)) << 8 | uint32_t(peek(a + 4));
    };
    const uint32_t ptr = reg24(0xff8909);
    const bool jump = !dmaOn_ || ptr < dmaPtr_ || ptr > dmaPtr_ + 8;
    dmaOn_ = true;
    dmaPtr_ = ptr;
    if (!jump) return;
    SndhDmaFrame f;
    f.sample = sample_;
    f.start = reg24(0xff8903) & ~1u;
    f.end = reg24(0xff890f) & ~1u;
    if (ptr < f.start || ptr > f.start + 8) {  // the registers already hold the next frame: this one from its address
        f.start = ptr & ~1u;
        f.end = std::max(f.end, f.start);
    }
    f.mode = peek(0xff8921);
    f.ctrl = ctrl;
    // An end below the start (registers half written) is an empty frame, not 4 GB cut to 1 MB.
    const size_t n = f.end > f.start ? std::min<size_t>(f.end - f.start, kDmaBytesMax) : 0;
    std::vector<int8_t> bytes(n);
    bool flat = true;
    for (size_t i = 0; i < n; ++i) {
        bytes[i] = int8_t(peek(uint32_t(f.start + i)));
        flat = flat && bytes[i] == bytes[0];
    }
    if (n == 0 || flat) {
        f.id = -1;
    } else {
        const auto it = std::find(dmaBytes_.begin(), dmaBytes_.end(), bytes);
        if (it != dmaBytes_.end()) {
            f.id = int(it - dmaBytes_.begin());
        } else if (dmaBytes_.size() < kDmaSamplesMax) {
            f.id = int(dmaBytes_.size());
            dmaBytes_.push_back(std::move(bytes));
        } else {
            f.id = -2;
        }
    }
    // A frame played again in loop: the same sound going on.
    if (!dmaFrames_.empty() && (f.ctrl & 2) && dmaFrames_.back().id == f.id && dmaFrames_.back().start == f.start &&
        dmaFrames_.back().end == f.end)
        return;
    dmaFrames_.push_back(f);
}

uint64_t SndhCapture::cycleOf(uint64_t s) const noexcept {
    constexpr uint64_t clk8 = kClock / 8;
    return 8 * ((s * clk8 + rate_ - 1) / rate_);
}

// Write events are timed at stamp_; the edge resets of an interrupt follow its writes.
void SndhCapture::observe(void* user, uint8_t port, uint8_t value) {
    auto& c = *static_cast<SndhCapture*>(user);
    if (port == AtariMachine::YM_OBSERVER_TIMER_IRQ_END) {
        // Ym2149c::InsideTimerIrq(false): edges reset, in voice order.
        for (uint8_t v = 0; v < 3; ++v)
            if (c.edgeReset_ & (1u << v)) c.push(uint8_t(ymcore::Ym2149::kToneEdgeReset), v);
        c.edgeReset_ = 0;
        return;
    }
    if (!(port & 2)) {
        c.selected_ = value;  // Ym2149c::WritePort: register selected as is
        return;
    }
    const uint8_t reg = c.selected_;
    if (reg >= 14) return;  // I/O ports (R14, R15): no effect on the sound
    if (reg < 6) {
        // Ym2149c::WriteReg: period 0 or 1 written in a timer interrupt → edge to reset on exit.
        c.tone_[reg] = (reg & 1) ? (value & 0x0f) : value;
        const unsigned v = reg >> 1u;
        if (c.inTimers_ && (unsigned(c.tone_[v * 2]) | unsigned(c.tone_[v * 2 + 1]) << 8) <= 1) c.edgeReset_ |= uint8_t(1u << v);
    }
    c.push(reg, value);
}

// LMC1992 command (National Semiconductor LMC1992 datasheet, "MicroWire Interface"; Hatari, dmaSnd.c): a word of
// any length of at least 11 bits under the mask, the address being the first two bits sent (%10) and the command the
// last nine: the command (3 bits) and its data (6 bits) (Indus, 11/11/2026 11:52). Command 1 is the bass, 2
// the treble, their data 0 (−12 dB) to 12 (+12 dB), 6 flat; 3 the master volume, 4 the right and 5 the left volume,
// 0 the mix, given the kind kMicrowireMixKind (0 means none).
std::pair<uint8_t, uint8_t> SndhCapture::microwireTone(uint16_t data, uint16_t mask) noexcept {
    unsigned value = 0, count = 0;
    for (unsigned i = 0; i < 16; ++i)
        if (mask >> i & 1u) value |= unsigned(data >> i & 1u) << count++;
    if (count < 11 || (value >> (count - 2) & 3u) != 2) return {0, 0};
    const unsigned cmd = value >> 6 & 7u, d = value & 0x3fu;
    switch (cmd) {
    case SndhEvent::kMicrowireBass:
    case SndhEvent::kMicrowireTreble: return {uint8_t(cmd), uint8_t(std::min(d & 0x0fu, 12u))};
    // the master volume (0 to 40, above it 0 dB), the right and left volumes (0 to 20) and the mix (2 bits).
    case SndhEvent::kMicrowireMaster: return {uint8_t(cmd), uint8_t(std::min(d, 40u))};
    case SndhEvent::kMicrowireRight:
    case SndhEvent::kMicrowireLeft: return {uint8_t(cmd), uint8_t(std::min(d & 0x1fu, 20u))};
    case SndhEvent::kMicrowireMix: return {uint8_t(SndhEvent::kMicrowireMixKind), uint8_t(d & 3u)};
    default: return {0, 0};
    }
}

void SndhCapture::observeMicrowire(void* user, uint16_t data, uint16_t mask) {
    auto& c = *static_cast<SndhCapture*>(user);
    if (const auto [kind, value] = microwireTone(data, mask); kind != 0) c.push(kind, value, SndhEvent::Kind::Tone);
}

// Appends an event to the current output (out_), timed at stamp_; only during the init and run().
void SndhCapture::push(uint8_t reg, uint8_t value, SndhEvent::Kind kind) {
    if (!out_) return;
    if (budget_ == 0) {
        ++dropped_;
        return;
    }
    --budget_;
    SndhEvent e;
    e.cycle = cycleOf(stamp_);
    e.kind = kind;
    e.reg = reg;
    e.value = value;
    out_->push_back(e);
}

void SndhCapture::countCycles(bool on) noexcept {
    machine_->SetCycleCount(on, true);  // (the synthesis is off from the construction, O10)
}
uint64_t SndhCapture::countedCycles() const noexcept { return machine_->CountedCycles(); }

// Per sample: a Tick event and the play when its countdown is due, then the machine computes the sample (serving the
// MFP timers), a Dac event when the DAC level changed, and the DMA watch.
bool SndhCapture::run(uint64_t until, std::vector<SndhEvent>& out) {
    // Writes of the init: at the first sample.
    if (!pending_.empty()) {
        out.insert(out.end(), pending_.begin(), pending_.end());
        pending_.clear();
        pending_.shrink_to_fit();
    }
    if (!ok_) return false;
    AtariMachine& m = *machine_;
    out_ = &out;
    budget_ = kMaxEventsPerRun;
    // SndhRenderer::AudioRender, one sample at a time: the play every spt_ samples, then the machine computes the
    // sample and serves the MFP timers after it.
    for (; sample_ < until; ++sample_) {
        if (inner_ == 0) {
            stamp_ = sample_;
            SndhEvent tick;
            tick.cycle = cycleOf(sample_);
            tick.kind = SndhEvent::Kind::Tick;
            tick.speed = speed_;
            out.push_back(tick);
            if (!m.PlayerTick(play_)) {  // crashed routine: SndhRenderer stops too
                ok_ = false;
                break;
            }
            ++ticks_;
            inner_ = spt_;
        }
        stamp_ = sample_ + 1;  // writes of the timers: after the computation of this sample
        const size_t mark = out.size();
        inTimers_ = true;
        const int16_t dac = m.ComputeNextSample();
        inTimers_ = false;
        const int16_t left = m.SteDacLeft(), right = m.SteDacRight();
        if (dac != dac_ || left != dacL_ || right != dacR_) {
            // Level of this sample, placed before the writes of the timers (timed at the next one): the stream stays
            // in time order.
            SndhEvent e;
            e.cycle = cycleOf(sample_);
            e.kind = SndhEvent::Kind::Dac;
            e.dac = dac;
            e.left = left;
            e.right = right;
            e.value = uint8_t(peek(0xff8921) & 3);
            out.insert(out.begin() + std::ptrdiff_t(mark), e);
            dac_ = dac;
            dacL_ = left;
            dacR_ = right;
            dacUsed_ = true;
        }
        if (watchDma_) pollDma();
        --inner_;
    }
    out_ = nullptr;
    return ok_;
}

void SndhCapture::setVbl(uint32_t milliHz) noexcept {
    vbl_ = milliHz;
    if (!vblPlay_) return;
    // 50 Hz: the PAL frame of the machine, 313 lines of 512 cycles (as a file at 50 Hz); otherwise the rate asked for.
    spt100_ = milliHz == 0      ? sptFile_
              : milliHz == 50000 ? hostSamplesPerTick(rate_, 50)
                                 : std::max<uint32_t>(1, uint32_t((uint64_t(rate_) * 1000 + milliHz / 2) / milliHz));
    setSpeed(speed_);
}

void SndhCapture::setSpeed(uint32_t centi) noexcept {
    speed_ = std::clamp<uint32_t>(centi, 1000, 100000);
    // The samples left before the next call keep their time; the calls after it come at the new rate.
    spt_ = std::max<uint32_t>(1, uint32_t((uint64_t(spt100_) * 10000 + speed_ / 2) / speed_));
}

// -------------------------------------------------------------------------------------------------- stream

SndhStream::SndhStream(std::shared_ptr<const SndhFile> file, int subsong)
    : SndhStream(std::move(file), subsong, Options{}) {}

// Allocates the ring, then starts the worker thread (the capture itself is built there).
SndhStream::SndhStream(std::shared_ptr<const SndhFile> file, int subsong, const Options& options)
    : file_(std::move(file)), subsong_(subsong), options_(options), speed_(options.speed), vbl_(options.vblMilliHz) {
    // Ring of at least 1 024 events, rounded up to a power of two for the mask.
    uint32_t cap = 1024;
    while (cap < options_.capacity) cap <<= 1;
    ring_.resize(cap);
    mask_ = cap - 1;
    thread_ = std::thread([this] { work(); });
}

SndhStream::~SndhStream() {
    stop_.store(true, std::memory_order_release);
    if (thread_.joinable()) thread_.join();
}

// Spins (yield) until readyCycle() reaches `end` (a crashed routine counts as reached) or the time runs out; offline
// renders and tests only, never on the audio thread.
bool SndhStream::waitFor(uint64_t end, int timeoutMs) const noexcept {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (ready_.load(std::memory_order_acquire) < end) {
        if (std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::yield();
    }
    return true;
}

// Producer side of the ring. Events are copied into the ring before ready_ is published (release), so a reader that
// sees ready_ >= end also sees every event before end. A full ring makes the worker wait for the reader; a crashed
// routine sets ready_ to UINT64_MAX, so the reader no longer waits for it.
void SndhStream::work() {
    using namespace std::chrono_literals;
    auto capture = std::make_unique<SndhCapture>(*file_, subsong_, options_.rate);
    capture->setSpeed(speed_.load(std::memory_order_relaxed));
    capture->setVbl(vbl_.load(std::memory_order_relaxed));
    // The cycle where the capture running started: its events are timed from there, a capture started again
    // from the init after the last one's pass.
    uint64_t base = 0;
    const auto readyAt = [&] { return base + capture->cycleOf(capture->sample()); };
    const uint64_t ahead = uint64_t(options_.lookahead * double(SndhCapture::kClock));
    const uint64_t chunk = std::max<uint64_t>(1, options_.rate / 100);  // 10 ms of capture at a time
    std::vector<SndhEvent> events;
    events.reserve(4096);
    size_t sent = 0;
    bool alive = true;
    while (!stop_.load(std::memory_order_acquire)) {
        // Events waiting for room in the ring.
        if (sent < events.size()) {
            const uint64_t tail = tail_.load(std::memory_order_relaxed);
            const uint64_t head = head_.load(std::memory_order_acquire);
            uint64_t t = tail;
            for (; sent < events.size() && t - head < ring_.size(); ++sent, ++t) ring_[size_t(t & mask_)] = events[sent];
            tail_.store(t, std::memory_order_release);
            if (sent < events.size()) {
                std::this_thread::sleep_for(2ms);
                continue;
            }
            ready_.store(alive ? readyAt() : UINT64_MAX, std::memory_order_release);
            if (!alive) {
                failed_.store(true, std::memory_order_release);
                return;
            }
        }
        if (!alive) {
            ready_.store(UINT64_MAX, std::memory_order_release);
            failed_.store(true, std::memory_order_release);
            return;
        }
        // Far enough ahead of the reader: wait.
        if (ready_.load(std::memory_order_relaxed) >= reading_.load(std::memory_order_relaxed) + ahead) {
            std::this_thread::sleep_for(2ms);
            continue;
        }
        events.clear();
        sent = 0;
        if (const uint32_t speed = speed_.load(std::memory_order_relaxed); speed != capture->speed())
            capture->setSpeed(speed);
        if (const uint32_t vbl = vbl_.load(std::memory_order_relaxed); vbl != capture->vbl()) capture->setVbl(vbl);
        // The end of the pass of a routine that falls silent there: the capture stops at the sample of the
        // play call after it, then starts again from the init, timed on from there.
        uint64_t until = capture->sample() + chunk;
        if (const uint64_t at = restart_.load(std::memory_order_relaxed); at > 0) {
            if (capture->ticks() >= at) {
                base = readyAt();
                capture = std::make_unique<SndhCapture>(*file_, subsong_, options_.rate);
                capture->setSpeed(speed_.load(std::memory_order_relaxed));
                capture->setVbl(vbl_.load(std::memory_order_relaxed));
            } else {
                // The play calls before the end: the next at samplesToTick(), then one per tick; up to the one after.
                const uint64_t calls = at - capture->ticks();
                until = std::min(until, capture->sample() + capture->samplesToTick() + calls * capture->samplesPerTick());
            }
        }
        const size_t from = events.size();
        alive = capture->run(until, events);
        if (base > 0)
            for (size_t i = from; i < events.size(); ++i) events[i].cycle += base;
        if (events.empty()) ready_.store(alive ? readyAt() : UINT64_MAX, std::memory_order_release);
    }
}

// ------------------------------------------------------------------------------------------------ playback

// Per chunk: takes the stream's events up to the end of the chunk (writes into the renderer's queue, DAC changes into
// dacQueue_), renders the chip, then adds the DAC level sample by sample.
// Stereo (`right`): the chip's output copied to the right channel, the DAC's left and right levels each
// averaged over the cycles of the output sample (a box: no DMA sample skipped, at 50 kHz too), then through the STE's
// filters, one chain per channel.
void SndhPlayer::renderImpl(ymcore::ChipRenderer& renderer, float* out, float* right, uint32_t n, bool offline,
                            uint16_t* levels) noexcept {
    const uint32_t host = renderer.config().hostRate;
    const uint32_t chunkMax = std::clamp<uint32_t>(host / 250, 1, kMaxChunk);  // 4 ms
    // Renderer cycle of a stream event (never before the start of the render).
    const auto toRenderer = [this](uint64_t c) noexcept {
        const int64_t at = int64_t(c) - offset_;
        return at > 0 ? uint64_t(at) : uint64_t(0);
    };
    if (skip_) {
        // Seek: the events up to skip_ read without playing them, silence until the capture reaches it.
        const auto drain = [&] {
            return stream_->consume(skip_, [&](const SndhEvent& e) {
                switch (e.kind) {
                case SndhEvent::Kind::Write:
                    if (e.reg < held_.size()) {
                        held_[e.reg] = e.value;
                        heldMask_ = uint16_t(heldMask_ | 1u << e.reg);
                    }
                    break;
                case SndhEvent::Kind::Tick:
                    ++frames_;
                    speed_ = e.speed;
                    break;
                case SndhEvent::Kind::Dac: takeDac({0, e.dac, e.left, e.right, e.value}); break;
                case SndhEvent::Kind::Tone: takeMicrowire(e); break;
                }
            });
        };
        bool ready = drain();
        // Offline, the capture is waited for, the ring emptied as it fills (a long skip holds more events than it).
        for (int i = 0; offline && !ready && !stream_->failed() && i < 20000; ++i) {
            stream_->waitFor(skip_, 5);
            ready = drain();
        }
        if (!ready && !stream_->failed()) {
            std::fill(out, out + n, 0.0f);
            if (right) std::fill(right, right + n, 0.0f);
            return;
        }
        // Reached: the registers written at the chip's current cycle, the stream mapped from there.
        const uint64_t now = renderer.cycleAtSample(renderer.samplesRendered());
        for (unsigned r = 0; r < held_.size(); ++r)
            if (heldMask_ >> r & 1) renderer.write(now, uint8_t(r), held_[r]);
        applyTone(renderer, false);
        offset_ = int64_t(skip_) - int64_t(now);
        dacAt_ = now;
        read_ = skip_;
        skip_ = 0;
        heldMask_ = 0;
    }
    while (n > 0) {
        const uint32_t k = std::min(n, chunkMax);
        const uint64_t first = renderer.samplesRendered();
        const int64_t endStream = int64_t(renderer.cycleAtSample(first + k)) + offset_;
        const uint64_t streamEnd = endStream > 0 ? uint64_t(endStream) : 0;
        read_ = std::max(read_, streamEnd);
        if (offline) stream_->waitFor(streamEnd, 2000);
        dacCount_ = 0;
        const bool ready = stream_->consume(streamEnd, [&](const SndhEvent& e) {
            switch (e.kind) {
            case SndhEvent::Kind::Write: renderer.write(toRenderer(e.cycle), e.reg, e.value); break;
            case SndhEvent::Kind::Tick:
                ++frames_;
                speed_ = e.speed;
                break;
            case SndhEvent::Kind::Dac:
                if (dacCount_ == dacQueue_.size()) {  // chunk too dense: the oldest is applied at once
                    takeDac(dacQueue_[0]);
                    std::copy(dacQueue_.begin() + 1, dacQueue_.end(), dacQueue_.begin());
                    --dacCount_;
                }
                dacQueue_[dacCount_++] = {toRenderer(e.cycle), e.dac, e.left, e.right, e.value};
                break;
            case SndhEvent::Kind::Tone: takeMicrowire(e); break;
            }
        });
        applyTone(renderer, true);  // from the start of the chunk (4 ms at most before the command)
        if (!ready) {
            // Late capture: the stream time stops at what it has reached.
            const uint64_t reached = std::min(stream_->readyCycle(), streamEnd);
            lost_ += streamEnd - reached;
            offset_ -= int64_t(streamEnd - reached);
        }
        renderer.render(out, k, levels);
        if (levels) levels += k;
        // Stereo: the LMC1992's master and side volumes and its mix on the YM, from the start of the chunk.
        float dmaL = 1.0f, dmaR = 1.0f;
        if (right) {
            const double m = ymengine::lmcGain(ymengine::lmcMasterDb(lmcMaster_));
            dmaL = float(m * ymengine::lmcGain(ymengine::lmcSideDb(lmcLeft_)));
            dmaR = float(m * ymengine::lmcGain(ymengine::lmcSideDb(lmcRight_)));
            const float ym = lmcMix_ == ymengine::kLmcMixYm ? 1.0f : 0.0f;
            for (uint32_t i = 0; i < k; ++i) {
                right[i] = out[i] * dmaR * ym;
                out[i] *= dmaL * ym;
            }
        }
        constexpr float kScale = 1.0f / 32768.0f;
        // Output chain STE: the DAC through the low-pass filters of the STE, at the rate it plays, then the
        // filters it shares with the YM.
        const ymcore::BoardConfig& board = renderer.config().board;
        const double fs = renderer.config().hostRate;
        const bool lp = board.chain == ymcore::BoardChain::STE;
        if (!lp) dmaLpHz_ = 0;
        if (lp && dmaLpHz_ != fs) {
            dmaLpHz_ = fs;
            dmaLp_.prepare(fs);
            dmaLpR_.prepare(fs);
            dacMix_ = dacMixR_ = ymcore::FirstOrder::lowPass(board.mixPoleHz, fs);
            dacHighPass_ = dacHighPassR_ = ymcore::FirstOrder::highPass(board.highPassHz, fs);
            dacBassDb_ = board.bassDb;
            dacTrebleDb_ = board.trebleDb;
            dacBass_ = dacBassR_ = ymcore::FirstOrder::lowShelf(ymcore::lmc1992Step(dacBassDb_), board.bassHz, fs);
            dacTreble_ = dacTrebleR_ =
                ymcore::FirstOrder::highShelf(ymcore::lmc1992Step(dacTrebleDb_), board.trebleHz, fs);
        } else if (lp && (board.bassDb != dacBassDb_ || board.trebleDb != dacTrebleDb_)) {
            // A Microwire command or a new setting: as the chip renderer did (its glide).
            const uint32_t g = uint32_t(renderer.toneGlideMs() * 0.001 * fs + 0.5);
            dacBassDb_ = board.bassDb;
            dacTrebleDb_ = board.trebleDb;
            const auto bass = ymcore::FirstOrder::lowShelf(ymcore::lmc1992Step(dacBassDb_), board.bassHz, fs);
            const auto treble = ymcore::FirstOrder::highShelf(ymcore::lmc1992Step(dacTrebleDb_), board.trebleHz, fs);
            dacBass_.glide(bass, g);
            dacTreble_.glide(treble, g);
            dacBassR_.glide(bass, g);
            dacTrebleR_.glide(treble, g);
        }
        size_t d = 0;
        if (!right) {
            for (uint32_t i = 0; i < k; ++i) {
                const uint64_t c = renderer.cycleAtSample(first + i);
                for (; d < dacCount_ && dacQueue_[d].cycle <= c; ++d) takeDac(dacQueue_[d]);
                dacLow_ = std::min(dacLow_, dac_);
                dacTop_ = std::max(dacTop_, dac_);
                float v = float(dac_) * kScale;
                if (lp) {
                    dmaLp_.setRate(ymengine::kDmaRateHz[dacRate_ & 3]);
                    const double f = dacHighPass_.process(dacMix_.process(dmaLp_.process(dac_ * kScale)));
                    v = float(dacTreble_.process(dacBass_.process(f)));
                }
                out[i] += v * dacGain_;
                if (tap_) tap_->push(v, v);
            }
        } else {
            for (uint32_t i = 0; i < k; ++i) {
                // The levels held over the cycles of this sample, (dacAt_, c], weighted by their time.
                const uint64_t c = renderer.cycleAtSample(first + i + 1);
                const uint64_t from = std::min(dacAt_, c);
                double sumL = 0, sumR = 0;
                uint64_t at = from;
                for (; d < dacCount_ && dacQueue_[d].cycle <= c; ++d) {
                    const uint64_t to = std::max(at, dacQueue_[d].cycle);
                    sumL += double(dacL_) * double(to - at);
                    sumR += double(dacR_) * double(to - at);
                    at = to;
                    takeDac(dacQueue_[d]);
                }
                sumL += double(dacL_) * double(c - at);
                sumR += double(dacR_) * double(c - at);
                const double span = double(c - from);
                const double l = (span > 0 ? sumL / span : dacL_) * dmaL, r = (span > 0 ? sumR / span : dacR_) * dmaR;
                dacAt_ = c;
                dacLow_ = std::min({dacLow_, dacL_, dacR_});
                dacTop_ = std::max({dacTop_, dacL_, dacR_});
                if (lp) {
                    const double rate = ymengine::kDmaRateHz[dacRate_ & 3];
                    dmaLp_.setRate(rate);
                    dmaLpR_.setRate(rate);
                    const double vl = dacHighPass_.process(dacMix_.process(dmaLp_.process(l * kScale)));
                    const double vr = dacHighPassR_.process(dacMixR_.process(dmaLpR_.process(r * kScale)));
                    const float a = float(dacTreble_.process(dacBass_.process(vl)));
                    const float b = float(dacTrebleR_.process(dacBassR_.process(vr)));
                    out[i] += a * dacGain_;
                    right[i] += b * dacGain_;
                    if (tap_) tap_->push(a, b);
                } else {
                    out[i] += float(l * kScale) * dacGain_;
                    right[i] += float(r * kScale) * dacGain_;
                    if (tap_) tap_->push(float(l * kScale), float(r * kScale));
                }
            }
            right += k;
        }
        for (; d < dacCount_; ++d) takeDac(dacQueue_[d]);
        out += k;
        n -= k;
    }
}

// A command of the LMC1992 from the stream: the bass and treble for applyTone, the volumes and the mix for the
// stereo render.
void SndhPlayer::takeMicrowire(const SndhEvent& e) noexcept {
    switch (e.reg) {
    case SndhEvent::kMicrowireBass: toneBass_ = e.value; break;
    case SndhEvent::kMicrowireTreble: toneTreble_ = e.value; break;
    case SndhEvent::kMicrowireMaster: lmcMaster_ = e.value; break;
    case SndhEvent::kMicrowireLeft: lmcLeft_ = e.value; break;
    case SndhEvent::kMicrowireRight: lmcRight_ = e.value; break;
    case SndhEvent::kMicrowireMixKind: lmcMix_ = e.value; break;
    default: break;
    }
}

// Microwire bass and treble read since the last call: on the renderer's STE chain, gliding during playback.
void SndhPlayer::applyTone(ymcore::ChipRenderer& renderer, bool glide) noexcept {
    if (toneBass_ < 0 && toneTreble_ < 0) return;
    const ymcore::BoardConfig& b = renderer.config().board;
    const int bass = toneBass_ >= 0 ? 2 * toneBass_ - 12 : b.bassDb;
    const int treble = toneTreble_ >= 0 ? 2 * toneTreble_ - 12 : b.trebleDb;
    if (bass != b.bassDb || treble != b.trebleDb) renderer.setBoardTone(bass, treble, glide);
    toneBass_ = toneTreble_ = -1;
}

// Only notes the target; renderImpl reads the stream up to it without playing, then writes the registers held.
void SndhPlayer::skipTo(uint64_t cycle) noexcept {
    if (cycle > read_) skip_ = cycle;
}

void SndhPlayer::moveTo(ymcore::ChipRenderer& from, ymcore::ChipRenderer& to) noexcept {
    // Writes already read but due at the next step of the old chip: applied before the copy.
    from.flushDue();
    // The new renderer resumes, at its current cycle, where the stream is in the old one.
    offset_ += int64_t(from.cycleAtSample(from.samplesRendered())) - int64_t(to.cycleAtSample(to.samplesRendered()));
    const uint64_t at = to.cycleAtSample(to.samplesRendered());
    for (unsigned r = 0; r < 14; ++r) to.write(at, uint8_t(r), from.chip().readRegister(r));
}

}  // namespace stym::ymio
