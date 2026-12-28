// STYM2149 — plugincore: MIDI learn
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Behaviours taken from the prototype: midiMap, saveMidiMap, midiBind and the sorting of the messages of onMIDI and
// onCC (midiMap is the prototype's map object, saveMidiMap wrote it to the browser's localStorage, midiBind learned a
// key for the armed control, and onMIDI / onCC sorted the incoming messages between the interface and the engine).
// The rest is: channels, ranges, takeover, encoders, 14-bit CCs, NRPNs, pitch bend, pressure, Program Change.
#include "plugincore/MidiLearn.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

#include "plugincore/Json.h"
#include "plugincore/Parameters.h"

namespace stym::plugin {

namespace {

// A decimal number from 0 to `max` without a leading zero, the whole of `s`; -1 otherwise.
int number(std::string_view s, int max) noexcept {
    if (s.empty() || s.size() > 5 || (s.size() > 1 && s[0] == '0')) return -1;
    int n = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (ec != std::errc() || end != s.data() + s.size() || n < 0 || n > max) return -1;
    return n;
}

bool starts(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

constexpr const char* kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

}  // namespace

int midiKeyKind(std::string_view key, int& n) noexcept {
    n = 0;
    if (key == "PB") return 2;
    if (key == "AT") return 3;
    if (key == "PC") return 4;
    if (starts(key, "CC14_")) return (n = number(key.substr(5), 31)) < 0 ? -1 : 6;
    if (starts(key, "NRPN")) return (n = number(key.substr(4), 16383)) < 0 ? -1 : 7;
    if (starts(key, "PC")) return (n = number(key.substr(2), 127)) < 0 ? -1 : 5;
    if (starts(key, "CC")) {
        n = number(key.substr(2), 127);
        return n < 0 || n >= 120 ? -1 : 0;  // channel mode: never learned
    }
    if (starts(key, "Note")) return (n = number(key.substr(4), 127)) < 0 ? -1 : 1;
    return -1;
}

std::string midiKeyText(std::string_view key) {
    int n = 0;
    switch (midiKeyKind(key, n)) {
    case 0: return "CC " + std::to_string(n);
    case 1: return std::string("Note ") + kNoteNames[n % 12] + std::to_string(n / 12 - 1);
    case 2: return "Pitch bend";
    case 3: return "Pressure";
    case 4: return "Program";
    case 5: return "Program " + std::to_string(n + 1);
    case 6: return "CC " + std::to_string(n) + "+" + std::to_string(n + 32);
    case 7: return "NRPN " + std::to_string(n);
    default: return std::string(key);
    }
}

// Message thread: the key a message would be learned under.
std::optional<std::string> midiKey(const std::array<uint8_t, 3>& m, bool range) {
    const int st = m[0] & 0xF0, n = m[1] & 0x7F;
    if (st == 0xB0) {
        if (n >= 120) return std::nullopt;
        return "CC" + std::to_string(n);
    }
    if (st == 0x90 || st == 0x80) return "Note" + std::to_string(n);
    if (st == 0xE0) return std::string("PB");
    if (st == 0xD0) return std::string("AT");
    if (st == 0xC0) return range ? std::string("PC") : "PC" + std::to_string(n);
    return std::nullopt;
}

// ------------------------------------------------------------------------------------------- map and JSON

MidiMap parseMidiMap(std::string_view text) {
    MidiMap map;
    const auto v = json::parse(text);
    if (!v) return map;
    // One binding from its fields; false when it is not valid.
    auto read = [](std::string_view key, const json::Value& t, MidiBinding& b) {
        int n = 0;
        if (midiKeyKind(key, n) < 0 || !t.isObject()) return false;
        const json::Value* id = t.find("id");
        const json::Value* kind = t.find("kind");
        if (!id || !id->isString() || id->string().empty() || !kind || !kind->isString()) return false;
        if (kind->string() != "range" && kind->string() != "btn") return false;
        b.key = std::string(key);
        b.id = id->string();
        b.range = kind->string() == "range";
        auto raw = [&](const char* name, double fallback) {
            const json::Value* f = t.find(name);
            return f && f->isNumber() ? f->number(fallback) : fallback;
        };
        // A finite number only: an infinity or a NaN of the text takes the default.
        auto num = [&](const char* name, double fallback) {
            const double x = raw(name, fallback);
            return std::isfinite(x) ? x : fallback;
        };
        // An integer clamped to lo..hi before the cast, which is undefined out of the int's range.
        auto integer = [&](const char* name, int fallback, int lo, int hi) {
            return int(std::clamp(num(name, fallback), double(lo), double(hi)));
        };
        auto flag = [&](const char* name, bool fallback) {
            const json::Value* f = t.find(name);
            return f ? f->truthy(fallback) : fallback;
        };
        b.channel = integer("ch", 0, 0, 16);
        const json::Value* port = t.find("port");
        b.port = port && port->isString() ? port->string() : std::string();
        b.lo = std::clamp(num("lo", 0), 0.0, 1.0);
        b.hi = std::clamp(num("hi", 1), 0.0, 1.0);
        b.invert = flag("inv", false);
        b.takeover = MidiTakeover(integer("take", 0, 0, kMidiTakeovers - 1));
        b.encoder = MidiEncoder(integer("enc", 0, 0, kMidiEncoders - 1));
        b.momentary = flag("hold", false);
        b.feedback = flag("fb", true);
        b.param = integer("param", -1, -1, std::numeric_limits<int>::max());
        // The parameter by its stable id first (bug review 26/11/2026): an index shifts when a later version
        // adds parameters before it.
        if (const json::Value* pid = t.find("pid"); pid && pid->isString()) b.param = findParam(pid->string());
        // A range that is not one (an infinity, smax <= smin, or wider than a double): no host parameter known, the
        // editor finds it again when the slider is next moved by the key; the processor would otherwise write the
        // parameter a NaN.
        b.smin = raw("smin", 0);
        b.smax = raw("smax", 1);
        if (!(b.smax > b.smin) || !std::isfinite(b.smax - b.smin)) {
            b.param = -1;
            b.smin = 0;
            b.smax = 1;
        }
        return true;
    };
    MidiBinding b;
    if (v->isArray()) {
        for (const json::Value& t : v->items()) {
            const json::Value* key = t.isObject() ? t.find("key") : nullptr;
            if (!key || !key->isString() || !read(key->string(), t, b)) continue;
            // The same key, channel and control twice: the last one wins, in the first one's place.
            auto same = std::find_if(map.begin(), map.end(), [&](const MidiBinding& o) {
                return o.key == b.key && o.channel == b.channel && o.port == b.port && o.id == b.id;
            });
            if (same != map.end()) *same = b;
            else map.push_back(b);
        }
    } else if (v->isObject()) {
        // The prototype's object: a key repeated in the text keeps its first place and takes its last value, as with
        // JSON.parse.
        for (const auto& [key, target] : v->members())
            if (read(key, target, b)) bindMidi(map, b.key, b.id, b.range);
    }
    return map;
}

std::string dumpMidiMap(const MidiMap& map) {
    json::Value a = json::Value::array();
    const MidiBinding def;
    for (const MidiBinding& b : map) {
        json::Value t = json::Value::object();
        t.set("key", b.key);
        t.set("id", b.id);
        t.set("kind", b.range ? "range" : "btn");
        // Only what differs from a plain binding.
        if (b.channel != 0) t.set("ch", b.channel);
        if (!b.port.empty()) t.set("port", b.port);
        if (b.lo != def.lo) t.set("lo", b.lo);
        if (b.hi != def.hi) t.set("hi", b.hi);
        if (b.invert) t.set("inv", true);
        if (b.takeover != def.takeover) t.set("take", int(b.takeover));
        if (b.encoder != def.encoder) t.set("enc", int(b.encoder));
        if (b.momentary) t.set("hold", true);
        if (!b.feedback) t.set("fb", false);
        if (b.param >= 0 && b.param < kParamCount) {
            t.set("param", b.param);
            t.set("pid", paramSpec(b.param).id);
            t.set("smin", b.smin);
            t.set("smax", b.smax);
        }
        a.push(std::move(t));
    }
    return json::dump(a);
}

void bindMidi(MidiMap& map, std::string_view key, std::string id, bool range, int channel, bool stack,
              std::string_view port) {
    MidiBinding b;
    b.key = std::string(key);
    b.id = std::move(id);
    b.range = range;
    b.channel = std::clamp(channel, 0, 16);
    b.port = std::string(port);
    bool placed = false;
    for (size_t i = 0; i < map.size();) {
        const MidiBinding& o = map[i];
        if (o.key != key || o.channel != b.channel || o.port != b.port || (stack && o.id != b.id)) {
            ++i;
            continue;
        }
        if (placed) {
            map.erase(map.begin() + std::ptrdiff_t(i));
            continue;
        }
        // The new binding in the first one's place; the same control taken again keeps its settings.
        if (o.id == b.id && o.range == b.range) b = o;
        map[i++] = b;
        placed = true;
    }
    if (!placed) map.push_back(std::move(b));
}

bool midiHeard(const MidiBinding& b, std::string_view key, int channel, std::string_view port) noexcept {
    return b.key == key && (channel == 0 || b.channel == 0 || b.channel == channel) && (b.port.empty() || b.port == port);
}

const MidiBinding* findMidi(const MidiMap& map, std::string_view key, int channel, std::string_view port) noexcept {
    for (const MidiBinding& b : map)
        if (midiHeard(b, key, channel, port)) return &b;
    return nullptr;
}

std::vector<int> findAllMidi(const MidiMap& map, std::string_view key, int channel, std::string_view port) noexcept {
    std::vector<int> out;
    for (size_t i = 0; i < map.size(); ++i)
        if (midiHeard(map[i], key, channel, port)) out.push_back(int(i));
    return out;
}

MidiMap mergeMidiMaps(const MidiMap& first, const MidiMap& second) {
    MidiMap out = first;
    for (const MidiBinding& b : second)
        if (std::none_of(first.begin(), first.end(),
                         [&](const MidiBinding& f) { return f.key == b.key && f.channel == b.channel && f.port == b.port; }))
            out.push_back(b);
    return out;
}

double midiToTravel(const MidiBinding& b, double v) noexcept {
    v = std::clamp(v, 0.0, 1.0);
    if (b.invert) v = 1 - v;
    return b.lo + v * (b.hi - b.lo);
}

double travelToMidi(const MidiBinding& b, double t) noexcept {
    const double span = b.hi - b.lo;
    double v = std::abs(span) < 1e-9 ? 0 : (t - b.lo) / span;
    v = std::clamp(v, 0.0, 1.0);
    return b.invert ? 1 - v : v;
}

int midiEncoderStep(MidiEncoder e, int v) noexcept {
    v &= 0x7F;
    switch (e) {
    case MidiEncoder::Offset: return v - 64;
    case MidiEncoder::Twos: return v < 64 ? v : v - 128;
    case MidiEncoder::Sign: return (v & 0x40) ? -(v & 0x3F) : (v & 0x3F);
    default: return 0;
    }
}

// ------------------------------------------------------------------------------------------- takeover

std::optional<double> midiAbsolute(const MidiBinding& b, MidiFollow& f, double cur, double v) noexcept {
    constexpr double kNear = 1.5 / 127;
    // Moved elsewhere since this binding last set it (the mouse, a preset, automation).
    const bool moved = f.set < 0 || std::abs(cur - (f.landed >= 0 ? f.landed : f.set)) > 1e-6;
    double p = v;
    switch (b.takeover) {
    case MidiTakeover::Jump: break;
    case MidiTakeover::Pickup: {
        if (moved) f.picked = false;
        if (!f.picked) {
            const double c = travelToMidi(b, cur);
            // Reached: near the control's value, or crossed it since the last message.
            if (std::abs(v - c) <= kNear || (f.last >= 0 && (f.last - c) * (v - c) <= 0)) f.picked = true;
        }
        if (!f.picked) {
            f.last = v;
            return std::nullopt;
        }
        break;
    }
    case MidiTakeover::Scale: {
        if (moved && f.last >= 0) f.scaling = true;
        if (f.scaling) {
            // The rest of the way in proportion: up to the top as the knob goes up to its top, down to the bottom
            // likewise; caught up when both meet.
            const double c = travelToMidi(b, cur);
            if (v > f.last) p = f.last >= 1 ? 1 : c + (v - f.last) * (1 - c) / (1 - f.last);
            else if (v < f.last) p = f.last <= 0 ? 0 : c - (f.last - v) * c / f.last;
            else p = c;
            if (std::abs(p - v) <= kNear) {
                f.scaling = false;
                p = v;
            }
        }
        break;
    }
    }
    f.last = v;
    const double t = midiToTravel(b, p);
    f.set = t;
    return t;
}

double midiRelative(const MidiBinding& b, MidiFollow& f, double cur, int step) noexcept {
    const double a = std::min(b.lo, b.hi), z = std::max(b.lo, b.hi);
    // From the travel asked last while the control stayed where it landed: small steps add up across its snapping.
    const double base = f.set >= 0 && f.landed >= 0 && std::abs(cur - f.landed) <= 1e-6 ? f.set : cur;
    const double t = std::clamp(base + step * (b.hi - b.lo) / 127.0 * (b.invert ? -1 : 1), a, z);
    f.set = t;
    return t;
}

bool midiButton(const MidiBinding& b, MidiFollow& f, const LearnEvent& e) noexcept {
    int n = 0;
    const int kind = midiKeyKind(b.key, n);
    if (kind == 5 || e.step != 0) return kind == 5 || e.step > 0;
    if (kind == 0 && b.encoder != MidiEncoder::Absolute && e.raw >= 0) return midiEncoderStep(b.encoder, e.raw) > 0;
    const bool on = !e.off && (kind == 1 || e.value >= 0.5);  // a note played presses, whatever its velocity
    const bool rising = on && !f.on, falling = !on && f.on;
    f.on = on;
    return rising || (falling && b.momentary);
}

// ------------------------------------------------------------------------------------------- decoder

std::vector<LearnEvent> MidiDecoder::decode(const std::array<uint8_t, 3>& m) {
    std::vector<LearnEvent> out;
    const int st = m[0] & 0xF0, c = m[0] & 0x0F, d1 = m[1] & 0x7F, d2 = m[2] & 0x7F;
    Channel& s = ch_[size_t(c)];
    LearnEvent e;
    e.channel = c + 1;
    switch (st) {
    case 0x80:
    case 0x90:
        e.key = "Note" + std::to_string(d1);
        e.off = st == 0x80 || d2 == 0;
        e.value = e.off ? 0 : d2 / 127.0;
        out.push_back(e);
        break;
    case 0xE0:
        e.key = "PB";
        e.value = ((d2 << 7) | d1) / 16383.0;
        out.push_back(e);
        break;
    case 0xD0:
        e.key = "AT";
        e.value = d1 / 127.0;
        out.push_back(e);
        break;
    case 0xC0:
        e.key = "PC";
        e.value = d1 / 127.0;
        out.push_back(e);
        e.key = "PC" + std::to_string(d1);
        e.value = 1;
        out.push_back(e);
        break;
    case 0xB0: {
        if (d1 >= 120) break;
        e.key = "CC" + std::to_string(d1);
        e.value = d2 / 127.0;
        e.raw = d2;
        out.push_back(e);
        LearnEvent x;
        x.channel = c + 1;
        auto nrpnEvent = [&] {
            x.key = "NRPN" + std::to_string(s.nrpn);
            out.push_back(x);
        };
        if (d1 == 99 || d1 == 98) {
            (d1 == 99 ? s.paramMsb : s.paramLsb) = d2;
            s.nrpn = s.paramMsb >= 0 && s.paramLsb >= 0 ? (s.paramMsb << 7) | s.paramLsb : -1;
            s.dataSeen = false;
            if (s.paramMsb == 127 && s.paramLsb == 127) s.nrpn = -1;  // null
        } else if (d1 == 101 || d1 == 100) {
            s.nrpn = -1;  // an RPN: its data are not an NRPN's
            s.paramMsb = s.paramLsb = -1;
        } else if (s.nrpn >= 0 && (d1 == 6 || d1 == 38)) {
            if (d1 == 6) s.dataMsb = d2;
            // A Data Entry MSB alone reaches the top at 127 (d2 / 127: 99.2 % before, bug review 26/11/2026);
            // its LSB then makes the value finer.
            x.value = d1 == 6 ? d2 / 127.0 : ((s.dataMsb << 7) | d2) / 16383.0;
            s.dataSeen = true;
            nrpnEvent();
        } else if (s.nrpn >= 0 && (d1 == 96 || d1 == 97)) {
            x.step = d1 == 96 ? 1 : -1;
            s.dataSeen = true;
            nrpnEvent();
        } else if (d1 < 32) {
            s.msb[size_t(d1)] = int8_t(d2);
        } else if (d1 < 64) {
            x.key = "CC14_" + std::to_string(d1 - 32);
            x.value = ((s.msb[size_t(d1 - 32)] << 7) | d2) / 16383.0;
            out.push_back(x);
        }
        break;
    }
    default: break;
    }
    return out;
}

bool MidiDecoder::nrpnPending(int channel) const noexcept {
    if (channel < 1 || channel > 16) return false;
    const Channel& s = ch_[size_t(channel - 1)];
    return (s.paramMsb >= 0 || s.paramLsb >= 0) && !s.dataSeen && !(s.paramMsb == 127 && s.paramLsb == 127);
}

void MidiDecoder::reset() { ch_ = {}; }

// ------------------------------------------------------------------------------------------- keys

bool MidiKeys::anyCc(int n) const noexcept {
    return std::any_of(cc.begin(), cc.end(), [n](const std::bitset<128>& b) { return b.test(size_t(n)); });
}
bool MidiKeys::anyNote(int n) const noexcept {
    return std::any_of(notes.begin(), notes.end(), [n](const std::bitset<128>& b) { return b.test(size_t(n)); });
}

bool MidiKeys::hears(const std::array<uint8_t, 3>& m) const noexcept {
    const int st = m[0] & 0xF0;
    const size_t ch = size_t(m[0] & 0x0F), n = size_t(m[1] & 0x7F);
    switch (st) {
    case 0x80:
    case 0x90: return notes[ch].test(n);
    case 0xB0: return cc[ch].test(n);
    case 0xC0: return program.test(ch);
    case 0xD0: return pressure.test(ch);
    case 0xE0: return bend.test(ch);
    default: return false;
    }
}

MidiKeys midiKeys(const MidiMap& map, std::string_view port) {
    MidiKeys k;
    for (const MidiBinding& b : map) {
        // A binding of a controller's own port: heard on it alone, never in the host's stream.
        if (!b.port.empty() && b.port != port) continue;
        int n = 0;
        const int kind = midiKeyKind(b.key, n);
        for (int c = 0; c < 16; ++c) {
            if (b.channel != 0 && b.channel != c + 1) continue;
            const auto ch = size_t(c);
            switch (kind) {
            case 0: k.cc[ch].set(size_t(n)); break;
            case 1: k.notes[ch].set(size_t(n)); break;
            case 2: k.bend.set(ch); break;
            case 3: k.pressure.set(ch); break;
            case 4:
            case 5: k.program.set(ch); break;
            case 6:
                k.cc[ch].set(size_t(n));
                k.cc[ch].set(size_t(n + 32));
                break;
            case 7:
                for (int x : {6, 38, 96, 97, 98, 99}) k.cc[ch].set(size_t(x));
                break;
            default: break;
            }
        }
    }
    return k;
}

// ------------------------------------------------------------------------------------------- audio thread

// Message thread: the learned keys copied bit by bit into the atomic words (each word relaxed; armed_ released last, so
// a claim that sees it armed also sees the keys).
void MidiCapture::set(const MidiKeys& keys, bool armed) noexcept {
    for (size_t c = 0; c < 16; ++c)
        for (size_t w = 0; w < 2; ++w) {
            uint64_t a = 0, n = 0;
            for (size_t b = 0; b < 64; ++b) {
                if (keys.cc[c].test(w * 64 + b)) a |= uint64_t(1) << b;
                if (keys.notes[c].test(w * 64 + b)) n |= uint64_t(1) << b;
            }
            cc_[2 * c + w].store(a, std::memory_order_relaxed);
            notes_[2 * c + w].store(n, std::memory_order_relaxed);
        }
    other_.store(keys.bend.to_ullong() | (keys.pressure.to_ullong() << 16) | (keys.program.to_ullong() << 32),
                 std::memory_order_relaxed);
    armed_.store(armed, std::memory_order_release);
}

bool MidiCapture::test(const std::array<std::atomic<uint64_t>, 32>& bits, int ch, int n) noexcept {
    return (bits[size_t(2 * ch + (n >> 6))].load(std::memory_order_relaxed) >> (n & 63)) & 1;
}

// Audio thread (StymProcessor::processBlock), for each short host message: lock-free and allocation-free.
bool MidiCapture::claim(const uint8_t* data, int size) noexcept {
    if (size < 2 || size > 3) return false;
    const int st = data[0] & 0xF0, c = data[0] & 0x0F, n = data[1] & 0x7F;
    const bool armed = armed_.load(std::memory_order_acquire);
    const uint64_t other = other_.load(std::memory_order_relaxed);
    // Two-byte messages: Program Change and channel pressure.
    if (st == 0xC0) return armed || ((other >> (32 + c)) & 1);
    if (st == 0xD0) return armed || ((other >> (16 + c)) & 1);
    if (size != 3) return false;
    if (st == 0xE0) return armed || ((other >> c) & 1);
    if (st == 0xB0) {
        if (n >= 120) return false;
        return armed || test(cc_, c, n);
    }
    // onMIDI: while armed, the note played is learned (a release passes, not to stop a note that sounds); when learned,
    // it goes to the interface. A note on at velocity 0 is a note off.
    if (st == 0x90 && data[2] > 0) return armed || test(notes_, c, n);
    if (st == 0x80 || st == 0x90) return test(notes_, c, n);  // release of a learned pad: re-arms the rising edge
    return false;
}

}  // namespace stym::plugin
