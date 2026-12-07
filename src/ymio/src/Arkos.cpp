// STYM2149 — ymio: reading Arkos Tracker songs (.AKS of Arkos Tracker 2 and 3)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The reading of the song follows Arkos Tracker 3's importers (Copyright (c) 2016-2024 Julien Nevo, MIT licence; see
// THIRD_PARTY.md): the same tags, defaults and corrections. The XML and the ZIP archive are read by our own code.
#include "ymio/Arkos.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <locale>
#include <memory>
#include <sstream>
#include <string_view>

#include "ymio/Gzip.h"

namespace stym::ymio {

namespace {

constexpr size_t kMaxXmlBytes = 256u << 20;  // a song with samples is a few megabytes

// ---------------------------------------------------------------------------------------------------------------
// A small XML reader: elements, text, the five entities and character references; declarations, comments,
// processing instructions and DOCTYPE skipped; CDATA kept as text. Names compared without their namespace prefix.

struct Node {
    std::string name;  // without its prefix
    std::string text;  // text directly inside
    std::vector<std::unique_ptr<Node>> children;

    const Node* child(std::string_view n) const noexcept {
        for (const auto& c : children)
            if (c->name == n) return c.get();
        return nullptr;
    }
    std::vector<const Node*> all(std::string_view n) const {
        std::vector<const Node*> out;
        for (const auto& c : children)
            if (c->name == n) out.push_back(c.get());
        return out;
    }
};

class XmlReader {
public:
    explicit XmlReader(std::string_view s) : s_(s) {}

    std::unique_ptr<Node> parse(std::string& error) {
        skipMisc();
        if (!at("<")) {
            error = "Not an XML document.";
            return nullptr;
        }
        std::unique_ptr<Node> root = element();
        if (!root) error = error_.empty() ? "Corrupt XML document." : error_;
        return root;
    }

private:
    bool at(std::string_view t) const noexcept { return s_.substr(i_, t.size()) == t; }
    void skipSpace() noexcept {
        while (i_ < s_.size() && std::isspace(uint8_t(s_[i_]))) ++i_;
    }
    bool skipPast(std::string_view t) noexcept {
        const size_t p = s_.find(t, i_);
        if (p == std::string_view::npos) {
            i_ = s_.size();
            return false;
        }
        i_ = p + t.size();
        return true;
    }
    // Declarations, comments, processing instructions and DOCTYPE before or between elements.
    void skipMisc() noexcept {
        for (;;) {
            skipSpace();
            if (at("<?")) {
                skipPast("?>");
            } else if (at("<!--")) {
                skipPast("-->");
            } else if (at("<!DOCTYPE") || at("<!doctype")) {
                skipPast(">");
            } else {
                return;
            }
        }
    }
    static std::string localName(std::string_view n) {
        const size_t c = n.find(':');
        return std::string(c == std::string_view::npos ? n : n.substr(c + 1));
    }
    static void appendUtf8(std::string& out, uint32_t cp) {
        // Not a character (0, a surrogate, past U+10FFFF): the replacement character, never invalid UTF-8.
        if (cp == 0 || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) cp = 0xFFFD;
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }
    static void appendText(std::string& out, std::string_view raw) {
        for (size_t k = 0; k < raw.size(); ++k) {
            if (raw[k] != '&') {
                out += raw[k];
                continue;
            }
            const size_t semi = raw.find(';', k);
            if (semi == std::string_view::npos || semi - k > 10) {
                out += raw[k];
                continue;
            }
            const std::string_view e = raw.substr(k + 1, semi - k - 1);
            if (e == "amp") out += '&';
            else if (e == "lt") out += '<';
            else if (e == "gt") out += '>';
            else if (e == "quot") out += '"';
            else if (e == "apos") out += '\'';
            else if (!e.empty() && e[0] == '#') {
                const bool hex = e.size() > 1 && (e[1] == 'x' || e[1] == 'X');
                const std::string digits(e.substr(hex ? 2 : 1));
                const unsigned long cp = std::strtoul(digits.c_str(), nullptr, hex ? 16 : 10);
                appendUtf8(out, cp > 0x10FFFF ? 0xFFFDu : uint32_t(cp));
            } else {
                out.append(raw.substr(k, semi - k + 1));
            }
            k = semi;
        }
    }
    std::unique_ptr<Node> element() {
        if (++depth_ > 64) return fail("XML nested too deeply.");
        ++i_;  // '<'
        const size_t n0 = i_;
        while (i_ < s_.size() && !std::isspace(uint8_t(s_[i_])) && s_[i_] != '>' && s_[i_] != '/') ++i_;
        auto node = std::make_unique<Node>();
        node->name = localName(s_.substr(n0, i_ - n0));
        // Attributes: skipped (quoted values may hold '>').
        for (;;) {
            if (i_ >= s_.size()) return fail("Corrupt XML document.");
            const char c = s_[i_];
            if (c == '"' || c == '\'') {
                const size_t q = s_.find(c, i_ + 1);
                if (q == std::string_view::npos) return fail("Corrupt XML document.");
                i_ = q + 1;
            } else if (c == '/' && at("/>")) {
                i_ += 2;
                --depth_;
                return node;
            } else if (c == '>') {
                ++i_;
                break;
            } else {
                ++i_;
            }
        }
        for (;;) {
            const size_t lt = s_.find('<', i_);
            if (lt == std::string_view::npos) return fail("Corrupt XML document.");
            appendText(node->text, s_.substr(i_, lt - i_));
            i_ = lt;
            if (at("</")) {
                skipPast(">");
                --depth_;
                return node;
            }
            if (at("<!--")) {
                skipPast("-->");
            } else if (at("<![CDATA[")) {
                const size_t start = i_ + 9;
                if (!skipPast("]]>")) return fail("Corrupt XML document.");
                node->text.append(s_.substr(start, i_ - 3 - start));
            } else if (at("<?")) {
                skipPast("?>");
            } else {
                std::unique_ptr<Node> c = element();
                if (!c) return nullptr;
                node->children.push_back(std::move(c));
            }
        }
    }
    std::unique_ptr<Node> fail(const char* why) {
        if (error_.empty()) error_ = why;
        return nullptr;
    }

    std::string_view s_;
    size_t i_ = 0;
    int depth_ = 0;
    std::string error_;
};

std::string trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(uint8_t(s[a]))) ++a;
    while (b > a && std::isspace(uint8_t(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// Typed reads of a child element's text (trimmed); a missing or unreadable child gives the fallback, as the
// importers' defaults do.
std::string readString(const Node* n, std::string_view tag) {
    const Node* c = n ? n->child(tag) : nullptr;
    return c ? trimmed(c->text) : std::string();
}

int readInt(const Node* n, std::string_view tag, int fallback = 0) {
    const Node* c = n ? n->child(tag) : nullptr;
    if (!c) return fallback;
    const std::string t = trimmed(c->text);
    if (t.empty()) return fallback;
    char* end = nullptr;
    const long long v = std::strtoll(t.c_str(), &end, 10);
    if (end == t.c_str()) return fallback;
    return int(std::clamp<long long>(v, INT32_MIN, INT32_MAX));
}

double readDouble(const Node* n, std::string_view tag, double fallback = 0) {
    const Node* c = n ? n->child(tag) : nullptr;
    if (!c) return fallback;
    // Read in the C locale, whatever the host's (strtod read « 48.8 » as 48 in a French one).
    std::istringstream in(trimmed(c->text));
    in.imbue(std::locale::classic());
    double v = 0;
    in >> v;
    return in.fail() ? fallback : v;
}

bool readBool(const Node* n, std::string_view tag, bool fallback = false) {
    const Node* c = n ? n->child(tag) : nullptr;
    if (!c) return fallback;
    const std::string t = trimmed(c->text);
    return t == "true" || t == "1";
}

int intOfText(const Node* n) {
    const std::string t = trimmed(n->text);
    return int(std::strtol(t.c_str(), nullptr, 10));
}

// Base64 decoding of the samples (standard and URL alphabets both accepted; padding and white space skipped).
std::vector<uint8_t> base64(const std::string& s) {
    std::vector<uint8_t> out;
    out.reserve(s.size() * 3 / 4);
    uint32_t acc = 0;
    int bits = 0;
    for (const char ch : s) {
        int v;
        if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
        else if (ch == '+' || ch == '-') v = 62;
        else if (ch == '/' || ch == '_') v = 63;
        else continue;  // padding, spaces
        acc = (acc << 6) | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(uint8_t(acc >> bits));
        }
    }
    return out;
}

// CheckLoopStartEnd of Arkos Tracker: the end within the cells, the start within 0 to the end.
ArkosLoop checkLoop(ArkosLoop l, int length) {
    l.end = std::clamp(l.end, 0, std::max(0, length - 1));
    l.start = std::clamp(l.start, 0, l.end);
    return l;
}

// The XML names of the enumerations (Arkos Tracker 3's long names, Arkos Tracker 2's short ones); none: unknown.
std::optional<ArkosLink> linkOf(const std::string& s) {
    if (s == "softwareOnly" || s == "softOnly") return ArkosLink::SoftOnly;
    if (s == "hardwareOnly" || s == "hardOnly") return ArkosLink::HardOnly;
    if (s == "hardwareToSoftware" || s == "hardToSoft") return ArkosLink::HardToSoft;
    if (s == "softwareToHardware" || s == "softToHard") return ArkosLink::SoftToHard;
    if (s == "softwareAndHardware" || s == "softAndHard") return ArkosLink::SoftAndHard;
    if (s == "noSoftwareNoHardware" || s == "noSoftNoHard") return ArkosLink::NoSoftNoHard;
    return std::nullopt;
}

// The "primary" fields of a cell describe the tone (software) for these links, the envelope (hardware) otherwise.
bool primarySoftware(ArkosLink l) noexcept {
    return l == ArkosLink::NoSoftNoHard || l == ArkosLink::SoftOnly || l == ArkosLink::SoftToHard ||
           l == ArkosLink::SoftAndHard;
}

std::optional<ArkosSection> sectionOf(const std::string& s) {
    static const std::pair<const char*, ArkosSection> kNames[] = {
        {"soundType", ArkosSection::SoundType},
        {"envelope", ArkosSection::Envelope},
        {"noise", ArkosSection::Noise},
        {"primaryPeriod", ArkosSection::PrimaryPeriod},
        {"primaryArpeggioNoteInOctave", ArkosSection::PrimaryArpeggioNoteInOctave},
        {"primaryArpeggioOctave", ArkosSection::PrimaryArpeggioOctave},
        {"primaryPitch", ArkosSection::PrimaryPitch},
        {"secondaryPeriod", ArkosSection::SecondaryPeriod},
        {"secondaryArpeggioNoteInOctave", ArkosSection::SecondaryArpeggioNoteInOctave},
        {"secondaryArpeggioOctave", ArkosSection::SecondaryArpeggioOctave},
        {"secondaryPitch", ArkosSection::SecondaryPitch},
        {"sidBalancePercent", ArkosSection::SidBalancePercent},
        {"sidLowShelfVolume", ArkosSection::SidLowShelfVolume},
        {"sidIsActivated", ArkosSection::SidIsActivated},
        {"sidArpeggio", ArkosSection::SidArpeggio},
        {"sidPitch", ArkosSection::SidPitch},
    };
    for (const auto& [n, sec] : kNames)
        if (s == n) return sec;
    return std::nullopt;
}

std::optional<ArkosFx> effectOf(const std::string& s) {
    static const std::pair<const char*, ArkosFx> kNames[] = {
        {"volume", ArkosFx::Volume},
        {"volumeIn", ArkosFx::VolumeIn},
        {"volumeOut", ArkosFx::VolumeOut},
        {"pitchUp", ArkosFx::PitchUp},
        {"pitchDown", ArkosFx::PitchDown},
        {"fastPitchUp", ArkosFx::FastPitchUp},
        {"fastPitchDown", ArkosFx::FastPitchDown},
        {"pitchGlide", ArkosFx::PitchGlide},
        {"pitchTable", ArkosFx::PitchTable},
        {"arpeggioTable", ArkosFx::ArpeggioTable},
        {"arpeggio3Notes", ArkosFx::Arpeggio3Notes},
        {"arpeggio4Notes", ArkosFx::Arpeggio4Notes},
        {"reset", ArkosFx::Reset},
        {"forceInstrumentSpeed", ArkosFx::ForceInstrumentSpeed},
        {"forceArpeggioSpeed", ArkosFx::ForceArpeggioSpeed},
        {"forcePitchTableSpeed", ArkosFx::ForcePitchTableSpeed},
    };
    for (const auto& [n, fx] : kNames)
        if (s == n) return fx;
    return std::nullopt;
}

// Hexadecimal digits of an effect's value (EffectUtil::getDigitCount).
int digitsOf(ArkosFx fx) noexcept {
    switch (fx) {
    case ArkosFx::None: return 0;
    case ArkosFx::Volume:
    case ArkosFx::Reset: return 1;
    case ArkosFx::PitchTable:
    case ArkosFx::ArpeggioTable:
    case ArkosFx::Arpeggio3Notes:
    case ArkosFx::ForceArpeggioSpeed:
    case ArkosFx::ForcePitchTableSpeed:
    case ArkosFx::ForceInstrumentSpeed:
    case ArkosFx::Legato: return 2;
    default: return 3;
    }
}

// Logical value of a raw (3-digit, left-aligned) value, as Arkos Tracker 2 stores it (CellEffect).
int logicalOfRaw(ArkosFx fx, int raw) noexcept {
    switch (digitsOf(fx)) {
    case 1: return (raw >> 8) & 0xF;
    case 2: return (raw >> 4) & 0xFF;
    default: return raw & 0xFFF;
    }
}
// Logical value as Arkos Tracker 3 keeps it (masked to its digits).
int logicalMasked(ArkosFx fx, int v) noexcept {
    switch (digitsOf(fx)) {
    case 0: return 0;
    case 1: return v & 0xF;
    case 2: return v & 0xFF;
    default: return v & 0xFFF;
    }
}

// Stores a cell or a speed/event value at a line (0 to kArkosTrackLines - 1), growing the list; other lines ignored.
void setCell(ArkosTrack& t, int line, const ArkosCell& c) {
    if (line < 0 || line >= kArkosTrackLines) return;
    if (t.cells.size() <= size_t(line)) t.cells.resize(size_t(line) + 1);
    t.cells[size_t(line)] = c;
}

void setSpecial(ArkosSpecialTrack& t, int line, int v) {
    if (line < 0 || line >= kArkosTrackLines) return;
    if (t.values.size() <= size_t(line)) t.values.resize(size_t(line) + 1);
    t.values[size_t(line)] = uint8_t(std::clamp(v, 0, 255));
}

template <typename T>
// The element at an index given by the file, the list grown to hold it (index >= 0, checked by the caller).
T& slot(std::vector<T>& v, int index) {
    if (v.size() <= size_t(index)) v.resize(size_t(index) + 1);
    return v[size_t(index)];
}

// The empty instrument of Arkos Tracker (Instrument::buildEmptyPsgInstrument): one silent cell, looping, slowest.
ArkosInstrument emptyInstrument() {
    ArkosInstrument i;
    i.name = "Empty";
    i.speed = 255;
    i.loop = {0, 0, true};
    i.cells.push_back(ArkosPsgCell{});  // no sound, volume 0
    return i;
}

// CorrectInstrument and CorrectExpression of Arkos Tracker.
void correct(ArkosInstrument& ins) {
    if (ins.sample) {
        const int length = int(ins.data.size());
        ins.amplification = std::clamp(ins.amplification, 0.0f, 4.0f);
        ArkosLoop l = ins.sampleLoop;
        l.end = std::max(0, std::clamp(l.end, 0, std::max(0, length - 1)));
        l.start = std::clamp(l.start, 0, l.end);
        ins.sampleLoop = l;
        ins.frequencyHz = std::clamp(ins.frequencyHz, 100, 100000);
        ins.digiNote = std::clamp(ins.digiNote, 0, kArkosMaxNote);
        return;
    }
    if (ins.cells.empty()) ins.cells.push_back(ArkosPsgCell{});
    ins.speed = std::clamp(ins.speed, 0, 255);
    const int length = int(ins.cells.size());
    ins.loop = checkLoop(ins.loop, length);
    for (ArkosLoop& l : ins.spread) l = checkLoop(l, length);
    for (ArkosPsgCell& c : ins.cells) {
        const bool soft = primarySoftware(c.link);
        c.noise = std::clamp(c.noise, 0, 31);
        c.volume = std::clamp(c.volume, 0, 15);
        c.primaryPeriod = std::clamp(c.primaryPeriod, 0, soft ? 0xFFF : 0xFFFF);
        c.primaryArpeggioNoteInOctave = std::clamp(c.primaryArpeggioNoteInOctave, 0, 11);
        c.primaryArpeggioOctave = std::clamp(c.primaryArpeggioOctave, -10, 10);
        c.primaryPitch = std::clamp(c.primaryPitch, -0xFFF, 0xFFF);
        c.ratio = std::clamp(c.ratio, 0, 7);
        c.hardwareEnvelope = std::clamp(c.hardwareEnvelope, 8, 15);
        c.secondaryPeriod = std::clamp(c.secondaryPeriod, 0, soft ? 0xFFFF : 0xFFF);
        c.secondaryArpeggioNoteInOctave = std::clamp(c.secondaryArpeggioNoteInOctave, 0, 11);
        c.secondaryArpeggioOctave = std::clamp(c.secondaryArpeggioOctave, -10, 10);
        c.secondaryPitch = std::clamp(c.secondaryPitch, -0xFFF, 0xFFF);
        c.sidBalancePercent = std::clamp(c.sidBalancePercent, 0, 100);
        c.sidLowShelfVolume = std::clamp(c.sidLowShelfVolume, 0, 15);
        c.sidRatio = std::clamp(c.sidRatio, 0, 4);
        c.sidArpeggio = std::clamp(c.sidArpeggio, -48, 48);
        c.sidPitch = std::clamp(c.sidPitch, -0xFFF, 0xFFF);
    }
}

void correct(ArkosExpression& e, bool arpeggio) {
    if (e.values.empty()) e.values.push_back(0);
    const int length = int(e.values.size());
    if (e.end < 0 || e.end >= length) e.end = length - 1;
    if (e.loopStart < 0 || e.loopStart > e.end) e.loopStart = 0;
    e.speed = std::clamp(e.speed, 0, 255);
    e.shift = std::clamp(e.shift, 0, 0xFFFF);  // end + shift and loopStart + shift stay in an int
    for (int& v : e.values) v = arpeggio ? std::clamp(v, -127, 127) : std::clamp(v, -0xFFFF, 0xFFFF);
}

// Arkos Tracker splits an arpeggio of semitones into a note in the octave and an octave (NoteUtil).
void splitArpeggio(int arp, int& noteInOctave, int& octave) {
    octave = arp >= 0 ? arp / 12 : -((-arp + 11) / 12);
    noteInOctave = arp - octave * 12;
}

// ---------------------------------------------------------------------------------------------------------------
// Arkos Tracker 3.

// One cell of a PSG instrument (AT3 tags); an unknown link sets `error`.
ArkosPsgCell readAt3Cell(const Node* c, bool& error) {
    ArkosPsgCell cell;
    const std::optional<ArkosLink> link = linkOf(readString(c, "link"));
    if (!link) {
        error = true;
        return cell;
    }
    cell.link = *link;
    cell.volume = readInt(c, "volume");
    cell.noise = readInt(c, "noise");
    cell.primaryPeriod = readInt(c, "primaryPeriod");
    cell.primaryArpeggioNoteInOctave = readInt(c, "primaryArpeggioNoteInOctave");
    cell.primaryArpeggioOctave = readInt(c, "primaryArpeggioOctave");
    cell.primaryPitch = readInt(c, "primaryPitch");
    cell.ratio = readInt(c, "ratio", 4);
    cell.hardwareEnvelope = readInt(c, "hardwareEnvelope", 8);
    cell.secondaryPeriod = readInt(c, "secondaryPeriod");
    cell.secondaryArpeggioNoteInOctave = readInt(c, "secondaryArpeggioNoteInOctave");
    cell.secondaryArpeggioOctave = readInt(c, "secondaryArpeggioOctave");
    cell.secondaryPitch = readInt(c, "secondaryPitch");
    cell.retrig = readBool(c, "isRetrig");
    cell.sid = readBool(c, "sidIsActivated");
    cell.sidBalancePercent = readInt(c, "sidCycleBalancePercent", 50);
    cell.sidLowShelfVolume = readInt(c, "sidLowShelfVolume", 0);
    cell.sidRatio = readInt(c, "sidRatio", 2);
    cell.sidArpeggio = readInt(c, "sidArpeggio", 0);
    cell.sidPitch = readInt(c, "sidPitch", 0);
    return cell;
}

// One instrument of an AT3 song: a PSG instrument (cells, loop, auto-spread loops) or a sample instrument (base-64
// unsigned 8-bit data, loop, rate, amplification); corrected as Arkos Tracker does.
std::optional<ArkosInstrument> readAt3Instrument(const Node* n) {
    ArkosInstrument ins;
    ins.name = readString(n, "name");
    const std::string type = readString(n, "type");
    if (type == "psg") {
        ins.speed = readInt(n, "speed");
        ins.retrig = readBool(n, "isRetrig");
        ins.loop = {readInt(n, "loopStartIndex"), readInt(n, "endIndex"), readBool(n, "isLooping")};
        for (const Node* s : n->all("autoSpread")) {
            const std::optional<ArkosSection> sec = sectionOf(readString(s, "psgSection"));
            if (!sec) continue;
            ins.spread[size_t(*sec)] = {readInt(s, "loopStartIndex"), readInt(s, "endIndex"), readBool(s, "isLooping")};
        }
        const Node* cells = n->child("cells");
        if (!cells) return std::nullopt;
        bool error = false;
        for (const Node* c : cells->all("cell")) {
            ins.cells.push_back(readAt3Cell(c, error));
            if (error) return std::nullopt;
        }
    } else if (type == "sample") {
        ins.sample = true;
        ins.amplification = float(readDouble(n, "amplificationRatio", 1.0));
        ins.frequencyHz = readInt(n, "frequencyHz", 11025);
        ins.sampleLoop = {readInt(n, "loopStartIndex", -1), readInt(n, "endIndex", -1), readBool(n, "isLooping")};
        ins.digiNote = readInt(n, "digiNote", 72);
        if (ins.sampleLoop.start < 0 || ins.sampleLoop.end < 0 || ins.sampleLoop.start > ins.sampleLoop.end)
            return std::nullopt;
        ins.data = base64(readString(n, "sampleUnsigned8BitsBase64"));
    } else {
        return std::nullopt;
    }
    correct(ins);
    return ins;
}

// The arpeggio or pitch tables of an AT3 song, in file order, each corrected (an expression without values ends the
// list).
std::vector<ArkosExpression> readAt3Expressions(const Node* root, bool arpeggio) {
    std::vector<ArkosExpression> out;
    if (!root) return out;
    for (const Node* n : root->all("expression")) {
        ArkosExpression e;
        e.speed = readInt(n, "speed");
        e.shift = readInt(n, "shift");
        e.loopStart = readInt(n, "loopStartIndex");
        e.end = readInt(n, "endIndex");
        e.values.clear();
        const Node* values = n->child("values");
        if (!values) break;
        for (const Node* v : values->all("value")) e.values.push_back(intOfText(v));
        correct(e, arpeggio);
        out.push_back(std::move(e));
    }
    return out;
}

// One cell of a track (AT3): note, instrument, up to four effects by name with their logical values.
ArkosCell readAt3Cell(const Node* c) {
    ArkosCell cell;
    cell.note = std::min(readInt(c, "note", -1), kArkosMaxNote);
    cell.instrument = readInt(c, "instrument", -1);
    for (const Node* e : c->all("effect")) {
        const int index = std::max(0, readInt(e, "index", -1));
        const std::optional<ArkosFx> fx = effectOf(readString(e, "name"));
        if (!fx || index >= kArkosEffects) continue;
        cell.effects[size_t(index)] = {*fx, logicalMasked(*fx, readInt(e, "logicalValue"))};
    }
    return cell;
}

// One PSG of a subsong: type, clock, reference frequency, sample player rate.
ArkosPsg readPsg(const Node* p, bool at2) {
    ArkosPsg psg;
    psg.type = readString(p, "type") == "ym" ? ArkosPsgType::Ym : ArkosPsgType::Ay;
    int hz = readInt(p, at2 ? "psgFrequency" : "frequencyHz", -1);
    if (hz < 100'000 || hz > 10'000'000) hz = 1'000'000;
    psg.frequencyHz = hz;
    double ref = readDouble(p, at2 ? "referenceFrequency" : "referenceFrequencyHz", -1);
    if (ref < 20 || ref > 20000) ref = 440;
    psg.referenceHz = float(ref);
    int sp = readInt(p, at2 ? "samplePlayerFrequency" : "samplePlayerFrequencyHz", -1);
    if (sp < 100 || sp > 100'000) sp = 8000;
    psg.samplePlayerHz = sp;
    return psg;
}

// One AT3 subsong: its settings and PSGs, the tracks (and linked tracks), the speed and event tracks, the positions
// and the patterns; out-of-range indexes are refused with `error`.
bool readAt3Subsong(const Node* n, ArkosSubsong& s, std::string& error) {
    s.title = readString(n, "title");
    s.initialSpeed = readInt(n, "initialSpeed", 6);
    s.digiChannel = readInt(n, "digiChannel", 1);
    s.loopStart = readInt(n, "loopStartPosition");
    s.end = readInt(n, "endPosition");
    s.replayHz = readDouble(n, "replayFrequencyHz", 50);
    const Node* psgs = n->child("psgs");
    if (!psgs) {
        error = "Arkos Tracker song without PSG.";
        return false;
    }
    for (const Node* p : psgs->all("psg")) s.psgs.push_back(readPsg(p, false));
    if (const Node* sid = n->child("sidPlayerCapability")) {
        const std::string profile = readString(sid, "profile");
        if (profile == "amstradPlus") {
            s.sid = {false, 312 * 50, 2, 0xFFF};
        } else if (profile == "atariSt") {
            s.sid = {true, -1, 1, 0xFFF};
        } else if (profile == "custom") {
            s.sid.atariSt = false;
            s.sid.frequencyHz = std::clamp(readInt(sid, "frequencyHz", 312 * 50), 50, 100'000);
            s.sid.minimumPeriod = std::clamp(readInt(sid, "minimumPeriod", 1), 1, 0xFFFF);
            s.sid.maximumPeriod = std::clamp(readInt(sid, "maximumPeriod", 0xFFFF), s.sid.minimumPeriod, 0xFFFF);
        }
    }
    if (const Node* tracks = n->child("tracks")) {
        for (const Node* t : tracks->all("track")) {
            const int index = readInt(t, "index", -1);
            if (index < 0 || index > 0xFFFF) continue;
            ArkosTrack& track = slot(s.tracks, index);
            for (const Node* c : t->all("cell")) setCell(track, readInt(c, "index", -1), readAt3Cell(c));
        }
    }
    for (int speed = 1; speed >= 0; --speed) {
        const Node* root = n->child(speed ? "speedTracks" : "eventTracks");
        if (!root) continue;
        for (const Node* t : root->all(speed ? "speedTrack" : "eventTrack")) {
            const int index = readInt(t, "index", -1);
            if (index < 0 || index > 0xFFFF) continue;
            ArkosSpecialTrack& track = slot(speed ? s.speedTracks : s.eventTracks, index);
            for (const Node* c : t->all("cell")) setSpecial(track, readInt(c, "index", -1), readInt(c, "value"));
        }
    }
    if (const Node* positions = n->child("positions")) {
        for (const Node* p : positions->all("position")) {
            ArkosPosition pos;
            pos.pattern = readInt(p, "patternIndex", -1);
            pos.height = readInt(p, "height", -1);
            if (pos.pattern < 0 || pos.height < 0) break;
            if (const Node* tr = p->child("transpositions")) {
                for (const Node* t : tr->all("transposition")) {
                    const int ch = readInt(t, "channel", -1);
                    if (ch < 0 || ch > 255) continue;
                    slot(pos.transpositions, ch) = readInt(t, "value");
                }
            }
            s.positions.push_back(std::move(pos));
        }
    }
    if (const Node* patterns = n->child("patterns")) {
        for (const Node* p : patterns->all("pattern")) {
            ArkosPattern pat;
            auto used = [](const Node* x) {
                if (!x) return -1;
                const int linked = readInt(x, "linkedTrackIndex", -1);
                return linked >= 0 ? linked : readInt(x, "trackIndex", -1);
            };
            for (const Node* t : p->all("trackIndexes")) pat.tracks.push_back(used(t));
            pat.speedTrack = used(p->child("speedTrackIndex"));
            pat.eventTrack = used(p->child("eventTrackIndex"));
            s.patterns.push_back(std::move(pat));
        }
    }
    return true;
}

// An Arkos Tracker 3 song (formatVersion 3.0): metadata, instruments, arpeggios, pitches, subsongs.
ArkosParseResult readAt3(const Node& song) {
    ArkosParseResult r;
    ArkosSong out;
    out.formatVersion = 3;
    out.title = readString(&song, "title");
    out.author = readString(&song, "author");
    out.composer = readString(&song, "composer");
    out.comment = readString(&song, "comment");
    if (const Node* ins = song.child("instruments")) {
        for (const Node* i : ins->all("instrument")) {
            std::optional<ArkosInstrument> x = readAt3Instrument(i);
            if (!x) break;  // as Arkos Tracker: the instruments up to the first one that cannot be read
            out.instruments.push_back(std::move(*x));
        }
    }
    if (out.instruments.empty()) out.instruments.push_back(emptyInstrument());
    out.arpeggios = readAt3Expressions(song.child("arpeggios"), true);
    out.pitches = readAt3Expressions(song.child("pitches"), false);
    if (out.arpeggios.empty()) out.arpeggios.emplace_back();
    if (out.pitches.empty()) out.pitches.emplace_back();
    if (const Node* subs = song.child("subsongs")) {
        for (const Node* n : subs->all("subsong")) {
            ArkosSubsong s;
            if (!readAt3Subsong(n, s, r.error)) return r;
            out.subsongs.push_back(std::move(s));
        }
    }
    r.song = std::move(out);
    return r;
}

// ---------------------------------------------------------------------------------------------------------------
// Arkos Tracker 2.

// An Arkos Tracker 2 song (formatVersion 1.0, "aks:" tags) converted to the AT3 model as At2SongImporter does: its
// patterns are positions, its effects raw 3-digit values (logicalOfRaw).
ArkosParseResult readAt2(const Node& song) {
    ArkosParseResult r;
    ArkosSong out;
    out.formatVersion = 2;
    out.title = readString(&song, "title");
    out.author = readString(&song, "author");
    out.composer = readString(&song, "composer");
    out.comment = readString(&song, "comment");
    std::vector<bool> present;
    auto place = [&](int index) -> ArkosInstrument& {
        if (present.size() <= size_t(index)) present.resize(size_t(index) + 1);
        present[size_t(index)] = true;
        return slot(out.instruments, index);
    };
    out.instruments.push_back(emptyInstrument());
    present.push_back(true);
    if (const Node* ins = song.child("fmInstruments")) {
        for (const Node* n : ins->all("fmInstrument")) {
            const int index = readInt(n, "number", -1);
            if (index < 1 || index > 255) break;
            ArkosInstrument& x = place(index);
            x = ArkosInstrument{};
            x.name = readString(n, "title");
            x.speed = readInt(n, "speed");
            x.loop = {readInt(n, "loopStartIndex"), readInt(n, "endIndex"), readBool(n, "isLooping")};
            x.retrig = readBool(n, "isRetrig");
            for (const Node* c : n->all("fmInstrumentCell")) {
                ArkosPsgCell cell;
                cell.link = linkOf(readString(c, "link")).value_or(ArkosLink::SoftOnly);
                cell.volume = readInt(c, "volume");
                cell.noise = readInt(c, "noise");
                const int sp = readInt(c, "softwarePeriod"), sa = readInt(c, "softwareArpeggio"),
                          spi = readInt(c, "softwarePitch");
                const int hp = readInt(c, "hardwarePeriod"), ha = readInt(c, "hardwareArpeggio"),
                          hpi = readInt(c, "hardwarePitch");
                cell.ratio = readInt(c, "ratio");
                cell.hardwareEnvelope = readInt(c, "hardwareCurve");
                cell.retrig = readBool(c, "isRetrig");
                const bool soft = primarySoftware(cell.link);
                cell.primaryPeriod = soft ? sp : hp;
                cell.primaryPitch = soft ? spi : hpi;
                cell.secondaryPeriod = soft ? hp : sp;
                cell.secondaryPitch = soft ? hpi : spi;
                splitArpeggio(soft ? sa : ha, cell.primaryArpeggioNoteInOctave, cell.primaryArpeggioOctave);
                splitArpeggio(soft ? ha : sa, cell.secondaryArpeggioNoteInOctave, cell.secondaryArpeggioOctave);
                x.cells.push_back(cell);
            }
        }
    }
    if (const Node* ins = song.child("sampleInstruments")) {
        for (const Node* n : ins->all("sampleInstrument")) {
            const int index = readInt(n, "number", -1);
            if (index < 1 || index > 255) break;
            ArkosInstrument& x = place(index);
            x = ArkosInstrument{};
            x.sample = true;
            x.name = readString(n, "title");
            x.frequencyHz = readInt(n, "frequencyHz", 11025);
            x.sampleLoop = {readInt(n, "loopStartIndex"), readInt(n, "endIndex"), readBool(n, "isLooping")};
            x.amplification = float(readDouble(n, "volumeRatio", 1.0));
            x.data = base64(readString(n, "sampleData8bitsUnsignedBase64"));
        }
    }
    for (size_t i = 0; i < out.instruments.size(); ++i) {
        if (i >= present.size() || !present[i]) out.instruments[i] = emptyInstrument();
        correct(out.instruments[i]);
    }
    for (int arp = 1; arp >= 0; --arp) {
        std::vector<ArkosExpression>& list = arp ? out.arpeggios : out.pitches;
        list.emplace_back();  // 0: empty
        const Node* root = song.child(arp ? "arpeggios" : "pitchs");
        if (root) {
            for (const Node* n : root->all(arp ? "arpeggio" : "pitch")) {
                const int index = readInt(n, "index", -1);
                if (index < 1 || index > 255) break;
                ArkosExpression& e = slot(list, index);
                e = ArkosExpression{};
                e.speed = readInt(n, "speed");
                e.loopStart = readInt(n, "loopStartIndex");
                e.end = readInt(n, "endIndex");
                e.values.clear();
                if (arp) {
                    for (const Node* c : n->all("arpeggioCell"))
                        e.values.push_back(readInt(c, "octave") * 12 + readInt(c, "note"));
                } else {
                    for (const Node* v : n->all("value")) e.values.push_back(intOfText(v));
                }
            }
        }
        for (ArkosExpression& e : list) correct(e, arp != 0);
    }
    if (const Node* subs = song.child("subsongs")) {
        for (const Node* n : subs->all("subsong")) {
            ArkosSubsong s;
            s.title = readString(n, "title");
            s.initialSpeed = readInt(n, "initialSpeed", 6);
            s.end = readInt(n, "endIndex");
            s.loopStart = readInt(n, "loopStartIndex");
            s.replayHz = readDouble(n, "replayFrequency", 50);
            s.digiChannel = readInt(n, "digiChannel");
            for (const Node* p : n->all("psgMetadata")) s.psgs.push_back(readPsg(p, true));
            if (s.psgs.empty()) {
                r.error = "Arkos Tracker song without PSG.";
                return r;
            }
            if (const Node* tracks = n->child("tracks")) {
                for (const Node* t : tracks->all("track")) {
                    const int index = readInt(t, "number", -1);
                    if (index < 0 || index > 0xFFFF) break;
                    ArkosTrack& track = slot(s.tracks, index);
                    for (const Node* c : t->all("cell")) {
                        ArkosCell cell;
                        cell.note = std::min(readInt(c, "note", -1), kArkosMaxNote);
                        cell.instrument = readInt(c, "instrument", -1);
                        for (const Node* e : c->all("effectAndValue")) {
                            const int index2 = readInt(e, "index");
                            const std::optional<ArkosFx> fx = effectOf(readString(e, "effect"));
                            const std::string hex = readString(e, "hexValue");
                            if (!fx || hex.empty() || hex[0] != '#' || index2 < 0 || index2 >= kArkosEffects) continue;
                            const int raw = int(std::strtol(hex.c_str() + 1, nullptr, 16));
                            // A glide with a note and an instrument loses its instrument (At2 SubsongReader).
                            if (*fx == ArkosFx::PitchGlide && cell.note >= 0 && cell.instrument >= 0)
                                cell.instrument = -1;
                            cell.effects[size_t(index2)] = {*fx, logicalOfRaw(*fx, raw)};
                        }
                        setCell(track, readInt(c, "index"), cell);
                    }
                }
            }
            for (int speed = 1; speed >= 0; --speed) {
                const Node* root = n->child(speed ? "speedTracks" : "eventTracks");
                if (!root) continue;
                for (const Node* t : root->all(speed ? "speedTrack" : "eventTrack")) {
                    const int index = readInt(t, "number", -1);
                    if (index < 0 || index > 0xFFFF) break;
                    ArkosSpecialTrack& track = slot(speed ? s.speedTracks : s.eventTracks, index);
                    for (const Node* c : t->all(speed ? "speedCell" : "eventCell"))
                        setSpecial(track, readInt(c, "index"), readInt(c, "value"));
                }
            }
            // Each position of Arkos Tracker 2 gives its pattern (tracks, speed and event tracks) and its height.
            if (const Node* patterns = n->child("patterns")) {
                for (const Node* p : patterns->all("pattern")) {
                    ArkosPattern pat;
                    ArkosPosition pos;
                    pos.height = readInt(p, "height", 64);
                    pat.speedTrack = readInt(p, "speedTrackNumber");
                    pat.eventTrack = readInt(p, "eventTrackNumber");
                    for (const Node* c : p->all("patternCell")) {
                        pat.tracks.push_back(readInt(c, "trackNumber"));
                        pos.transpositions.push_back(readInt(c, "transposition"));
                    }
                    pos.pattern = int(s.patterns.size());
                    s.patterns.push_back(std::move(pat));
                    s.positions.push_back(std::move(pos));
                }
            }
            out.subsongs.push_back(std::move(s));
        }
    }
    r.song = std::move(out);
    return r;
}

// ---------------------------------------------------------------------------------------------------------------
// ZIP archive (deflate or stored), its first entry.

// ZIP fields are little-endian; the callers check the bounds.
uint32_t le32(std::span<const uint8_t> b, size_t at) noexcept {
    return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}
uint16_t le16(std::span<const uint8_t> b, size_t at) noexcept { return uint16_t(b[at] | b[at + 1] << 8); }

struct ZipEntry {
    std::string name;
    uint16_t method = 0;
    uint32_t compressed = 0, size = 0;
    size_t data = 0;  // offset of the data
};

// The entries of the central directory.
std::vector<ZipEntry> zipEntries(std::span<const uint8_t> f) {
    std::vector<ZipEntry> out;
    if (f.size() < 22) return out;
    size_t eocd = std::string_view::npos;
    const size_t lowest = f.size() > 22 + 0xFFFF ? f.size() - 22 - 0xFFFF : 0;
    for (size_t at = f.size() - 22 + 1; at-- > lowest;) {
        if (le32(f, at) == 0x06054B50) {
            eocd = at;
            break;
        }
    }
    if (eocd == std::string_view::npos) return out;
    const uint16_t count = le16(f, eocd + 10);
    size_t at = le32(f, eocd + 16);
    for (int k = 0; k < count; ++k) {
        if (at + 46 > f.size() || le32(f, at) != 0x02014B50) break;
        ZipEntry e;
        e.method = le16(f, at + 10);
        e.compressed = le32(f, at + 20);
        e.size = le32(f, at + 24);
        const uint16_t nameLen = le16(f, at + 28), extra = le16(f, at + 30), comment = le16(f, at + 32);
        const size_t local = le32(f, at + 42);
        if (at + 46 + nameLen > f.size()) break;
        e.name.assign(reinterpret_cast<const char*>(f.data() + at + 46), nameLen);
        if (local + 30 > f.size() || le32(f, local) != 0x04034B50) break;
        e.data = local + 30 + le16(f, local + 26) + le16(f, local + 28);
        if (e.data > f.size() || e.compressed > f.size() - e.data) break;
        out.push_back(std::move(e));
        at += 46 + size_t(nameLen) + extra + comment;
    }
    return out;
}

bool endsWithNoCase(const std::string& s, std::string_view suffix) {
    if (s.size() < suffix.size()) return false;
    for (size_t k = 0; k < suffix.size(); ++k)
        if (std::tolower(uint8_t(s[s.size() - suffix.size() + k])) != suffix[k]) return false;
    return true;
}

// The archive's song: the first entry named *.aks or *.xml, otherwise the only entry.
const ZipEntry* songEntry(const std::vector<ZipEntry>& entries) {
    for (const ZipEntry& e : entries)
        if (!e.name.empty() && e.name.back() != '/' && (endsWithNoCase(e.name, ".aks") || endsWithNoCase(e.name, ".xml")))
            return &e;
    return entries.size() == 1 ? &entries.front() : nullptr;
}

// An uncompressed AT2 or AT3 XML document, by its first bytes.
bool looksLikeXmlSong(std::string_view head) {
    size_t at = 0;
    if (head.substr(0, 3) == "\xEF\xBB\xBF") at = 3;
    while (at < head.size() && std::isspace(uint8_t(head[at]))) ++at;
    if (head.substr(at, 1) != "<") return false;
    return head.find("<song") != std::string_view::npos || head.find("<aks:song") != std::string_view::npos ||
           head.find(">ArkosTrackerSong 1") != std::string_view::npos;  // Arkos Tracker 1 (refused with its reason)
}

bool isGzip(std::span<const uint8_t> file) noexcept { return file.size() >= 18 && file[0] == 0x1F && file[1] == 0x8B; }

}  // namespace

bool isArkosSong(std::span<const uint8_t> file) noexcept {
    try {
        if (file.size() >= 4 && le32(file, 0) == 0x04034B50) return songEntry(zipEntries(file)) != nullptr;
        if (isGzip(file)) {
            const GunzipResult g = gunzip(file, kMaxXmlBytes);
            if (!g.data) return false;
            const std::string_view head(reinterpret_cast<const char*>(g.data->data()),
                                        std::min<size_t>(g.data->size(), 1024));
            return looksLikeXmlSong(head);
        }
        const std::string_view head(reinterpret_cast<const char*>(file.data()), std::min<size_t>(file.size(), 1024));
        return looksLikeXmlSong(head);
    } catch (...) {
        return false;
    }
}

// ZIP (stored or deflated entry), or bare XML; an AT1 song (gzipped XML) is refused with its reason. Then the XML is
// parsed and read by formatVersion.
ArkosParseResult parseArkos(std::span<const uint8_t> file) {
    ArkosParseResult r;
    std::vector<uint8_t> unpacked;
    std::span<const uint8_t> xml = file;
    if (file.size() >= 4 && le32(file, 0) == 0x04034B50) {
        const std::vector<ZipEntry> entries = zipEntries(file);
        const ZipEntry* e = songEntry(entries);
        if (!e) {
            r.error = "No Arkos Tracker song in this archive.";
            return r;
        }
        const std::span<const uint8_t> data = file.subspan(e->data, e->compressed);
        if (e->method == 0) {
            unpacked.assign(data.begin(), data.end());
        } else if (e->method == 8) {
            std::optional<std::vector<uint8_t>> out = inflate(data, kMaxXmlBytes);
            if (!out) {
                r.error = "Corrupt Arkos Tracker archive.";
                return r;
            }
            unpacked = std::move(*out);
        } else {
            r.error = "Unsupported compression in the Arkos Tracker archive.";
            return r;
        }
        xml = unpacked;
    } else if (isGzip(file)) {
        // Arkos Tracker 1 saved its songs as gzipped XML.
        GunzipResult g = gunzip(file, kMaxXmlBytes);
        if (!g.data) {
            r.error = g.error;
            return r;
        }
        unpacked = std::move(*g.data);
        xml = unpacked;
    }
    const std::string_view text(reinterpret_cast<const char*>(xml.data()), xml.size());
    if (text.substr(0, 4) == "AT10" || text.substr(0, 4) == "AT11" ||
        text.substr(0, 1024).find(">ArkosTrackerSong 1") != std::string_view::npos) {
        r.error = "Arkos Tracker 1 song: save it with Arkos Tracker 3 first.";
        return r;
    }
    XmlReader reader(text);
    std::string error;
    const std::unique_ptr<Node> root = reader.parse(error);
    if (!root) {
        r.error = error;
        return r;
    }
    if (root->name != "song") {
        r.error = "Not an Arkos Tracker song.";
        return r;
    }
    const std::string version = readString(root.get(), "formatVersion");
    if (version == "3.0") {
        r = readAt3(*root);
    } else if (version == "1.0") {
        r = readAt2(*root);
    } else {
        r.error = "Arkos Tracker song of an unknown version (" + version + ").";
        return r;
    }
    if (r.song && r.song->subsongs.empty()) {
        r.song.reset();
        r.error = "Arkos Tracker song without subsong.";
    }
    if (r.song) {
        for (const ArkosSubsong& s : r.song->subsongs) {
            if (s.positions.empty() || s.patterns.empty() || s.psgs.empty()) {
                r.song.reset();
                r.error = "Arkos Tracker song without positions.";
                break;
            }
        }
    }
    return r;
}

}  // namespace stym::ymio
