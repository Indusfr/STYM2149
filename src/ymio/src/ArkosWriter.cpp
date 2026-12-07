// STYM2149 — ymio: writing Arkos Tracker 3 songs (.aks)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The nodes and their order are those of Arkos Tracker 3's SongExporter, InstrumentSerializer, ExpressionSerializer,
// CellSerializer, SpecialCellSerializer, PositionSerializer and PatternSerializer (Julien Nevo, MIT licence): what the
// tracker itself writes, so that it reads the song back as it reads its own.
#include <array>
#include <cstdio>
#include <string>
#include <vector>

#include "ymio/Arkos.h"
#include "ymio/ByteSink.h"
#include "ymio/Zip.h"

namespace stym::ymio {

namespace {

constexpr const char* kColor = "4290822336";        // the default colour of an instrument (0xFFC0C0C0)
constexpr const char* kPatternColor = "4286611584";  // that of a pattern (0xFF808080)

// Length of the valid UTF-8 sequence at s[i] (1 to 4), or 0.
size_t utf8Length(const std::string& s, size_t i) {
    const auto b = [&](size_t k) { return uint8_t(s[k]); };
    const uint8_t c = b(i);
    const size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (n == 0 || i + n > s.size()) return 0;
    for (size_t k = 1; k < n; ++k)
        if ((b(i + k) & 0xC0) != 0x80) return 0;
    if (n == 2 && c < 0xC2) return 0;                                    // overlong
    if (n == 3 && c == 0xE0 && b(i + 1) < 0xA0) return 0;                // overlong
    if (n == 3 && c == 0xED && b(i + 1) >= 0xA0) return 0;               // surrogate
    if (n == 4 && (c > 0xF4 || (c == 0xF0 && b(i + 1) < 0x90) || (c == 0xF4 && b(i + 1) >= 0x90))) return 0;
    return n;
}

// Text for the XML (UTF-8): the five entities; a byte that starts no valid UTF-8 sequence is a Latin-1 character
// (the names of the Atari trackers), written as its UTF-8 (it went out as it was, an invalid file).
std::string escaped(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (uint8_t(c) >= 0x80) {
            if (const size_t n = utf8Length(s, i)) {
                out.append(s, i, n);
                i += n - 1;
            } else {
                out += char(0xC0 | (uint8_t(c) >> 6));
                out += char(0x80 | (uint8_t(c) & 0x3F));
            }
            continue;
        }
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:
            // Control characters other than tab and line ends have no place in XML 1.0.
            if (uint8_t(c) >= 0x20 || c == '\t' || c == '\n' || c == '\r') out += c;
        }
    }
    return out;
}

// Standard base-64 with '=' padding, no line breaks: the samples' unsigned 8-bit data.
std::string base64(const std::vector<uint8_t>& d) {
    static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((d.size() + 2) / 3 * 4);
    for (size_t i = 0; i < d.size(); i += 3) {
        const uint32_t a = d[i], b = i + 1 < d.size() ? d[i + 1] : 0, c = i + 2 < d.size() ? d[i + 2] : 0;
        const uint32_t v = a << 16 | b << 8 | c;
        out += k[v >> 18 & 63];
        out += k[v >> 12 & 63];
        out += i + 1 < d.size() ? k[v >> 6 & 63] : '=';
        out += i + 2 < d.size() ? k[v & 63] : '=';
    }
    return out;
}

// A float as JUCE writes it (as short as it reads back): "1", "0.5".
std::string number(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.9g", v);
    // Whatever the locale of the host (« 48,8 » in a French one): a point.
    for (char* p = b; *p; ++p)
        if (*p == ',') *p = '.';
    return b;
}

// The XML names Arkos Tracker 3 writes for the enumerations (the long AT3 names, never AT2's short ones).
const char* linkName(ArkosLink l) {
    switch (l) {
    case ArkosLink::SoftOnly: return "softwareOnly";
    case ArkosLink::HardOnly: return "hardwareOnly";
    case ArkosLink::SoftToHard: return "softwareToHardware";
    case ArkosLink::HardToSoft: return "hardwareToSoftware";
    case ArkosLink::SoftAndHard: return "softwareAndHardware";
    case ArkosLink::NoSoftNoHard: break;
    }
    return "noSoftwareNoHardware";
}

const char* sectionName(ArkosSection s) {
    static constexpr std::array<const char*, kArkosSections> k = {
        "soundType", "envelope", "noise", "primaryPeriod", "primaryArpeggioNoteInOctave", "primaryArpeggioOctave",
        "primaryPitch", "secondaryPeriod", "secondaryArpeggioNoteInOctave", "secondaryArpeggioOctave", "secondaryPitch",
        "sidBalancePercent", "sidLowShelfVolume", "sidIsActivated", "sidArpeggio", "sidPitch"};
    return k[size_t(s)];
}

// nullptr for no effect: the slot is not written.
const char* effectName(ArkosFx f) {
    switch (f) {
    case ArkosFx::Volume: return "volume";
    case ArkosFx::VolumeIn: return "volumeIn";
    case ArkosFx::VolumeOut: return "volumeOut";
    case ArkosFx::PitchUp: return "pitchUp";
    case ArkosFx::PitchDown: return "pitchDown";
    case ArkosFx::FastPitchUp: return "fastPitchUp";
    case ArkosFx::FastPitchDown: return "fastPitchDown";
    case ArkosFx::PitchGlide: return "pitchGlide";
    case ArkosFx::PitchTable: return "pitchTable";
    case ArkosFx::ArpeggioTable: return "arpeggioTable";
    case ArkosFx::Arpeggio3Notes: return "arpeggio3Notes";
    case ArkosFx::Arpeggio4Notes: return "arpeggio4Notes";
    case ArkosFx::Reset: return "reset";
    case ArkosFx::ForceInstrumentSpeed: return "forceInstrumentSpeed";
    case ArkosFx::ForceArpeggioSpeed: return "forceArpeggioSpeed";
    case ArkosFx::ForcePitchTableSpeed: return "forcePitchTableSpeed";
    case ArkosFx::Legato: return "legato";
    case ArkosFx::None: break;
    }
    return nullptr;
}

class Xml {
public:
    void open(const char* tag) {
        indent();
        out_ += '<';
        out_ += tag;
        out_ += ">\n";
        ++depth_;
    }
    void close(const char* tag) {
        --depth_;
        indent();
        out_ += "</";
        out_ += tag;
        out_ += ">\n";
    }
    void empty(const char* tag) {
        indent();
        out_ += '<';
        out_ += tag;
        out_ += "/>\n";
    }
    void value(const char* tag, const std::string& text) {
        indent();
        out_ += '<';
        out_ += tag;
        out_ += '>';
        out_ += escaped(text);
        out_ += "</";
        out_ += tag;
        out_ += ">\n";
    }
    void value(const char* tag, int v) { value(tag, std::to_string(v)); }
    void value(const char* tag, bool v) { value(tag, std::string(v ? "true" : "false")); }
    void raw(const std::string& s) { out_ += s; }
    std::string take() { return std::move(out_); }

private:
    void indent() { out_.append(size_t(2 * depth_), ' '); }
    std::string out_;
    int depth_ = 0;
};

// The three nodes of a loop, shared by instruments, sample loops and auto-spread loops.
void loopNodes(Xml& x, const ArkosLoop& l) {
    x.value("loopStartIndex", l.start);
    x.value("endIndex", l.end);
    x.value("isLooping", l.looping);
}

// One cell of a PSG instrument, in InstrumentSerializer's order.
void psgCell(Xml& x, const ArkosPsgCell& c) {
    x.open("cell");
    x.value("volume", c.volume);
    x.value("noise", c.noise);
    x.value("primaryPeriod", c.primaryPeriod);
    x.value("primaryArpeggioNoteInOctave", c.primaryArpeggioNoteInOctave);
    x.value("primaryArpeggioOctave", c.primaryArpeggioOctave);
    x.value("primaryPitch", c.primaryPitch);
    x.value("link", std::string(linkName(c.link)));
    x.value("ratio", c.ratio);
    x.value("hardwareEnvelope", c.hardwareEnvelope);
    x.value("secondaryPeriod", c.secondaryPeriod);
    x.value("secondaryArpeggioNoteInOctave", c.secondaryArpeggioNoteInOctave);
    x.value("secondaryArpeggioOctave", c.secondaryArpeggioOctave);
    x.value("secondaryPitch", c.secondaryPitch);
    x.value("isRetrig", c.retrig);
    // The SID nodes only where they differ from the defaults, as the tracker writes them.
    if (c.sid) x.value("sidIsActivated", true);
    if (c.sidBalancePercent != 50) x.value("sidCycleBalancePercent", c.sidBalancePercent);
    if (c.sidLowShelfVolume != 0) x.value("sidLowShelfVolume", c.sidLowShelfVolume);
    if (c.sidRatio != 2) x.value("sidRatio", c.sidRatio);
    if (c.sidArpeggio != 0) x.value("sidArpeggio", c.sidArpeggio);
    if (c.sidPitch != 0) x.value("sidPitch", c.sidPitch);
    x.close("cell");
}

// One instrument: a sample (rate, amplification, digidrum note, loop, data in base 64) or a PSG instrument (speed,
// retrig, loop, its looping auto-spread sections only, then its cells).
void instrument(Xml& x, const ArkosInstrument& ins) {
    x.open("instrument");
    x.value("name", ins.name);
    x.value("colorArgb", std::string(kColor));
    if (ins.sample) {
        x.value("type", std::string("sample"));
        x.value("frequencyHz", ins.frequencyHz);
        x.value("amplificationRatio", number(ins.amplification));
        x.value("originalFilename", std::string());
        x.value("digiNote", ins.digiNote);
        loopNodes(x, ins.sampleLoop);
        x.value("sampleUnsigned8BitsBase64", base64(ins.data));
    } else {
        x.value("type", std::string("psg"));
        x.value("speed", ins.speed);
        x.value("isRetrig", ins.retrig);
        loopNodes(x, ins.loop);
        x.value("isSfxExported", true);
        for (size_t s = 0; s < kArkosSections; ++s) {
            const ArkosLoop& l = ins.spread[s];
            if (!l.looping) continue;
            x.open("autoSpread");
            x.value("psgSection", std::string(sectionName(ArkosSection(s))));
            loopNodes(x, l);
            x.close("autoSpread");
        }
        x.open("cells");
        for (const ArkosPsgCell& c : ins.cells) psgCell(x, c);
        x.close("cells");
    }
    x.close("instrument");
}

// The arpeggio or pitch tables; the first one, index 0, is the tracker's "Default" one, the others are named by their
// index.
void expressions(Xml& x, const char* root, const std::vector<ArkosExpression>& list, bool arpeggio) {
    x.open(root);
    for (size_t i = 0; i < list.size(); ++i) {
        const ArkosExpression& e = list[i];
        x.open("expression");
        x.value("name", i == 0 ? std::string("Default") : std::string(arpeggio ? "Arpeggio " : "Pitch ") +
                                                              std::to_string(i));
        x.value("isArpeggio", arpeggio);
        x.value("speed", e.speed);
        x.value("shift", e.shift);
        x.value("loopStartIndex", e.loopStart);
        x.value("endIndex", e.end);
        x.open("values");
        for (const int v : e.values) x.value("value", v);
        x.close("values");
        x.close("expression");
    }
    x.close(root);
}

// One subsong: header, PSGs, SID profile, then the tracks, speed and event tracks, positions and patterns. Like the
// tracker, it writes only the tracks, cells, special-track values and transpositions that are not empty or zero.
void subsong(Xml& x, const ArkosSubsong& s) {
    x.open("subsong");
    x.value("title", s.title);
    x.value("initialSpeed", s.initialSpeed);
    x.value("digiChannel", s.digiChannel);
    x.value("highlightSpacing", 4);
    x.value("secondaryHighlight", 4);
    x.value("loopStartPosition", s.loopStart);
    x.value("endPosition", s.end);
    x.value("replayFrequencyHz", number(s.replayHz));
    x.open("psgs");
    for (const ArkosPsg& p : s.psgs) {
        x.open("psg");
        x.value("type", std::string(p.type == ArkosPsgType::Ym ? "ym" : "ay"));
        x.value("frequencyHz", p.frequencyHz);
        x.value("referenceFrequencyHz", number(p.referenceHz));
        x.value("samplePlayerFrequencyHz", p.samplePlayerHz);
        x.value("mixingOutput", std::string("ABC"));
        x.close("psg");
    }
    x.close("psgs");
    // The SID profile, when it is not the default one (SidPlayerCapability::buildDefault).
    const ArkosSidCapability def{};
    if (s.sid.atariSt) {
        x.open("sidPlayerCapability");
        x.value("profile", std::string("atariSt"));
        x.close("sidPlayerCapability");
    } else if (s.sid.frequencyHz != def.frequencyHz || s.sid.minimumPeriod != def.minimumPeriod ||
               s.sid.maximumPeriod != def.maximumPeriod) {
        x.open("sidPlayerCapability");
        x.value("profile", std::string("custom"));
        x.value("frequencyHz", s.sid.frequencyHz);
        x.value("minimumPeriod", s.sid.minimumPeriod);
        x.value("maximumPeriod", s.sid.maximumPeriod);
        x.close("sidPlayerCapability");
    }
    // Tracks: those with cells, their empty cells left out.
    x.open("tracks");
    for (size_t t = 0; t < s.tracks.size(); ++t) {
        const ArkosTrack& track = s.tracks[t];
        bool any = false;
        for (const ArkosCell& c : track.cells) any = any || !c.empty();
        if (!any) continue;
        x.open("track");
        x.value("index", int(t));
        for (size_t i = 0; i < track.cells.size(); ++i) {
            const ArkosCell& c = track.cells[i];
            if (c.empty()) continue;
            x.open("cell");
            x.value("index", int(i));
            if (c.note >= 0) {
                x.value("note", c.note);
                if (c.instrument >= 0) x.value("instrument", c.instrument);  // only with a note
            }
            for (int k = 0; k < kArkosEffects; ++k) {
                const ArkosEffect& e = c.effects[size_t(k)];
                const char* name = effectName(e.fx);
                if (!name) continue;
                x.open("effect");
                x.value("index", k);
                x.value("name", std::string(name));
                x.value("logicalValue", e.value);
                x.close("effect");
            }
            x.close("cell");
        }
        x.close("track");
    }
    x.close("tracks");
    for (const bool speed : {true, false}) {
        const std::vector<ArkosSpecialTrack>& list = speed ? s.speedTracks : s.eventTracks;
        const char* root = speed ? "speedTracks" : "eventTracks";
        bool any = false;
        for (const ArkosSpecialTrack& t : list)
            for (const uint8_t v : t.values) any = any || v != 0;
        if (!any) {
            x.empty(root);
            continue;
        }
        x.open(root);
        for (size_t t = 0; t < list.size(); ++t) {
            bool has = false;
            for (const uint8_t v : list[t].values) has = has || v != 0;
            if (!has) continue;
            x.open(speed ? "speedTrack" : "eventTrack");
            x.value("index", int(t));
            for (size_t i = 0; i < list[t].values.size(); ++i) {
                if (!list[t].values[i]) continue;
                x.open("cell");
                x.value("index", int(i));
                x.value("value", int(list[t].values[i]));
                x.close("cell");
            }
            x.close(speed ? "speedTrack" : "eventTrack");
        }
        x.close(root);
    }
    x.open("positions");
    for (const ArkosPosition& p : s.positions) {
        x.open("position");
        x.value("patternIndex", p.pattern);
        x.value("height", p.height);
        bool any = false;
        for (const int t : p.transpositions) any = any || t != 0;
        if (!any) {
            x.empty("transpositions");
        } else {
            x.open("transpositions");
            for (size_t c = 0; c < p.transpositions.size(); ++c) {
                if (!p.transpositions[c]) continue;
                x.open("transposition");
                x.value("channel", int(c));
                x.value("value", p.transpositions[c]);
                x.close("transposition");
            }
            x.close("transpositions");
        }
        x.close("position");
    }
    x.close("positions");
    x.open("patterns");
    for (const ArkosPattern& p : s.patterns) {
        x.open("pattern");
        for (const int t : p.tracks) {
            x.open("trackIndexes");
            x.value("trackIndex", t);
            x.close("trackIndexes");
        }
        x.open("speedTrackIndex");
        x.value("trackIndex", p.speedTrack);
        x.close("speedTrackIndex");
        x.open("eventTrackIndex");
        x.value("trackIndex", p.eventTrack);
        x.close("eventTrackIndex");
        x.value("colorArgb", std::string(kPatternColor));
        x.close("pattern");
    }
    x.close("patterns");
    x.close("subsong");
}

}  // namespace

// The whole song as the XML document of an AT3 .aks (format version 3.0, dates left at 0). An empty list of arpeggios
// or pitches still gets its default expression, which the tracker expects.
std::string arkosXml(const ArkosSong& song) {
    Xml x;
    x.raw("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n"
          "<song xmlns:aks=\"https://www.julien-nevo.com/arkostracker/ArkosTrackerSong\"\n"
          "      xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
          "xsi:schemaLocation=\"https://www.julien-nevo.com/arkostracker/schema/at3\">\n");
    // The root is opened by hand (its attributes); what it holds is indented by one level below.
    std::string inner;
    {
        Xml b;
        b.value("formatVersion", std::string("3.0"));
        b.value("title", song.title);
        b.value("author", song.author);
        b.value("composer", song.composer);
        b.value("comment", song.comment);
        b.value("creationDateMs", 0);
        b.value("modificationDateMs", 0);
        b.open("instruments");
        for (const ArkosInstrument& i : song.instruments) instrument(b, i);
        b.close("instruments");
        expressions(b, "arpeggios", song.arpeggios.empty() ? std::vector<ArkosExpression>{ArkosExpression{}}
                                                             : song.arpeggios, true);
        expressions(b, "pitches", song.pitches.empty() ? std::vector<ArkosExpression>{ArkosExpression{}}
                                                         : song.pitches, false);
        b.open("subsongs");
        for (const ArkosSubsong& s : song.subsongs) subsong(b, s);
        b.close("subsongs");
        inner = b.take();
    }
    std::string out = x.take();
    size_t at = 0;
    while (at < inner.size()) {
        const size_t end = inner.find('\n', at);
        const size_t stop = end == std::string::npos ? inner.size() : end + 1;
        out += "  ";
        out.append(inner, at, stop - at);
        at = stop;
    }
    out += "</song>\n";
    return out;
}

// An .aks file is a ZIP archive holding the XML document as one entry, named entryName (".aks" added when missing;
// "song.aks" by default).
std::vector<uint8_t> writeArkos(const ArkosSong& song, const std::string& entryName) {
    std::string name = entryName.empty() ? std::string("song.aks") : entryName;
    if (name.size() < 4 || (name.compare(name.size() - 4, 4, ".aks") != 0 && name.compare(name.size() - 4, 4, ".AKS") != 0))
        name += ".aks";
    const std::string xml = arkosXml(song);
    MemorySink sink;
    ZipWriter zip(sink);
    zip.begin(name);
    zip.write(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(xml.data()), xml.size()));
    zip.end();
    zip.finish();
    return std::move(sink.bytes);
}

}  // namespace stym::ymio
