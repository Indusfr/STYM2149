// STYM2149 — plugincore: controllers described by files
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of Controllers.h: controller.json read, port matching, the factory list and the user's merged in.
#include "plugincore/Controllers.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "plugincore/Json.h"

namespace stym::plugin {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// A whole number of the text in lo..hi, `fallback` when missing; false (and the reason) when it is not one.
bool readInt(const json::Value& o, const char* name, int lo, int hi, int& out, std::string& error,
             const std::string& where) {
    const json::Value* v = o.find(name);
    if (!v) return true;
    const double x = v->number(std::nan(""));
    if (!v->isNumber() || !std::isfinite(x) || x != std::floor(x) || x < lo || x > hi) {
        error = where + "\"" + name + "\" must be a whole number from " + std::to_string(lo) + " to " +
                std::to_string(hi);
        return false;
    }
    out = int(x);
    return true;
}

bool readStrings(const json::Value* v, std::vector<std::string>& out, std::string& error, const std::string& what) {
    if (!v) return true;
    if (v->isString()) {
        out.push_back(v->string());
        return true;
    }
    if (!v->isArray()) {
        error = what + " must be a list of texts";
        return false;
    }
    for (const json::Value& s : v->items()) {
        if (!s.isString()) {
            error = what + " must be a list of texts";
            return false;
        }
        out.push_back(s.string());
    }
    return true;
}

bool readMessages(const json::Value* v, std::vector<std::vector<uint8_t>>& out, std::string& error,
                  const char* what) {
    std::vector<std::string> texts;
    if (!readStrings(v, texts, error, std::string("\"") + what + "\"")) return false;
    for (const std::string& t : texts) {
        auto bytes = parseMidiHex(t);
        if (!bytes) {
            error = std::string("\"") + what + "\": \"" + t + "\" is not a MIDI message in hexadecimal";
            return false;
        }
        out.push_back(std::move(*bytes));
    }
    return true;
}

bool readBinding(const json::Value& t, size_t index, MidiBinding& b, std::string& error) {
    const std::string where = "map[" + std::to_string(index + 1) + "]: ";
    if (!t.isObject()) {
        error = where + "must be an object";
        return false;
    }
    const json::Value* key = t.find("key");
    const json::Value* id = t.find("id");
    int n = 0;
    if (!key || !key->isString() || midiKeyKind(key->string(), n) < 0) {
        error = where + "\"key\" must be a MIDI key such as \"CC74\", \"Note36\", \"PB\", \"AT\", \"PC\"";
        return false;
    }
    if (!id || !id->isString() || id->string().empty()) {
        error = where + "\"id\" must name a control, a \"menu:\" entry or a \"cmd:\" command";
        return false;
    }
    b.key = key->string();
    b.id = id->string();
    auto flag = [&](const char* name, bool fallback) {
        const json::Value* f = t.find(name);
        return f ? f->truthy(fallback) : fallback;
    };
    b.range = flag("range", false);
    b.invert = flag("invert", false);
    b.momentary = flag("momentary", false);
    b.feedback = flag("feedback", true);
    if (!readInt(t, "channel", 0, 16, b.channel, error, where)) return false;
    for (const char* name : {"lo", "hi"}) {
        if (const json::Value* f = t.find(name)) {
            const double x = f->number(std::nan(""));
            if (!f->isNumber() || !(x >= 0 && x <= 1)) {
                error = where + "\"" + name + "\" must be a number from 0 to 1";
                return false;
            }
            (name[0] == 'l' ? b.lo : b.hi) = x;
        }
    }
    if (const json::Value* f = t.find("takeover")) {
        const std::string s = lower(f->string());
        if (s == "jump") b.takeover = MidiTakeover::Jump;
        else if (s == "pickup") b.takeover = MidiTakeover::Pickup;
        else if (s == "scale") b.takeover = MidiTakeover::Scale;
        else {
            error = where + "\"takeover\" must be \"jump\", \"pickup\" or \"scale\"";
            return false;
        }
    }
    if (const json::Value* f = t.find("encoder")) {
        const std::string s = lower(f->string());
        if (s == "absolute") b.encoder = MidiEncoder::Absolute;
        else if (s == "offset") b.encoder = MidiEncoder::Offset;
        else if (s == "twos") b.encoder = MidiEncoder::Twos;
        else if (s == "sign") b.encoder = MidiEncoder::Sign;
        else {
            error = where + "\"encoder\" must be \"absolute\", \"offset\", \"twos\" or \"sign\"";
            return false;
        }
    }
    // A fader or knob of a bank's or a frame's strips ("@") changes track with them: without a
    // "takeover" of its own it picks the new track's value up instead of making it jump (Indus, 12/12/2026, lot 1).
    const int kind = midiKeyKind(b.key, n);  // a continuous control: CC, pitch bend, 14-bit CC, NRPN
    if (!t.find("takeover") && b.encoder == MidiEncoder::Absolute && b.id.find('@') != std::string::npos &&
        (kind == 0 || kind == 2 || kind == 6 || kind == 7))
        b.takeover = MidiTakeover::Pickup;
    return true;
}

bool readGrid(const json::Value& g, ControllerDef& d, std::string& error) {
    if (!g.isObject()) {
        error = "\"grid\" must be an object";
        return false;
    }
    GridLayout l;
    const std::string where = "grid: ";
    if (!readInt(g, "rows", 1, kGridMaxSize, l.rows, error, where) ||
        !readInt(g, "cols", 1, kGridMaxSize, l.cols, error, where) ||
        !readInt(g, "channel", 1, 16, l.channel, error, where) ||
        !readInt(g, "pulseChannel", 0, 16, l.pulseChannel, error, where))
        return false;
    if (const json::Value* n = g.find("notes")) {
        if (n->isObject()) {
            int first = 36, step = l.cols;
            if (!readInt(*n, "first", 0, 127, first, error, "grid.notes: ") ||
                !readInt(*n, "rowStep", 1, 127, step, error, "grid.notes: "))
                return false;
            if (step == l.cols && first + l.pads() <= 128) l.firstNote = first;
            else {
                // Row by row from the top: the bottom row from `first`, each row above `rowStep` higher.
                for (int r = 0; r < l.rows; ++r)
                    for (int c = 0; c < l.cols; ++c) l.notes.push_back(first + (l.rows - 1 - r) * step + c);
                if (std::any_of(l.notes.begin(), l.notes.end(), [](int x) { return x > 127; })) {
                    error = "grid.notes: the top right pad's note is above 127";
                    return false;
                }
            }
        } else if (n->isArray()) {
            // One list per row, from the top.
            if (n->size() != size_t(l.rows)) {
                error = "grid.notes: one list of notes per row (" + std::to_string(l.rows) + ")";
                return false;
            }
            for (const json::Value& row : n->items()) {
                if (!row.isArray() || row.size() != size_t(l.cols)) {
                    error = "grid.notes: each row lists " + std::to_string(l.cols) + " notes";
                    return false;
                }
                for (const json::Value& x : row.items()) {
                    const double v = x.number(-1);
                    if (!x.isNumber() || v < 0 || v > 127 || v != std::floor(v)) {
                        error = "grid.notes: a note is a whole number from 0 to 127";
                        return false;
                    }
                    l.notes.push_back(int(v));
                }
            }
        } else {
            error = "grid.notes must be { \"first\", \"rowStep\" } or a list of rows";
            return false;
        }
    }
    if (const json::Value* c = g.find("colors")) {
        if (!c->isObject()) {
            error = "grid.colors must be an object";
            return false;
        }
        // Recording and waiting to record: as stopping unless given.
        const char* names[] = {"off", "clip", "playing", "queued", "stopping", "recording", "recQueued", "held"};
        for (size_t i = 0; i < 8; ++i)
            if (!readInt(*c, names[i], 0, 127, l.colors[i], error, "grid.colors: ")) return false;
    }
    // The RGB colours of the states: "#RRGGBB" each, the defaults kGridRgbDefaults.
    if (const json::Value* c = g.find("rgbColors")) {
        if (!c->isObject()) {
            error = "grid.rgbColors must be an object";
            return false;
        }
        const char* names[] = {"clip", "playing", "queued", "stopping", "recording", "button"};
        for (size_t i = 0; i < 6; ++i) {
            const json::Value* v = c->find(names[i]);
            if (!v) continue;
            const std::string t = v->isString() ? v->string() : std::string();
            if (t.size() != 7 || t[0] != '#' ||
                !std::all_of(t.begin() + 1, t.end(), [](char ch) { return std::isxdigit(uint8_t(ch)) != 0; })) {
                error = std::string("grid.rgbColors: \"") + names[i] + "\" must be a colour \"#RRGGBB\"";
                return false;
            }
            l.rgbColors[i] = uint32_t(std::stoul(t.substr(1), nullptr, 16));
        }
    }
    if (const json::Value* t = g.find("trackColors")) {
        if (!t->isArray() || t->size() != 16) {
            error = "grid.trackColors must list 16 velocities (or -1), one per track colour";
            return false;
        }
        size_t i = 0;
        for (const json::Value& x : t->items()) {
            const double v = x.number(-2);
            if (!x.isNumber() || v < -1 || v > 127 || v != std::floor(v)) {
                error = "grid.trackColors: a velocity is a whole number from 0 to 127, or -1";
                return false;
            }
            l.trackColors[i++] = int(v);
        }
    }
    if (const json::Value* r = g.find("rgb")) {
        const json::Value* m = r->isObject() ? r->find("message") : nullptr;
        if (!m || !m->isString()) {
            error = "grid.rgb must be { \"message\": \"F0 ... {index} {r} {g} {b} F7\", \"max\": 127 }";
            return false;
        }
        if (!readInt(*r, "max", 1, 255, l.rgbMax, error, "grid.rgb: ")) return false;
        if (!readInt(*r, "batch", 0, 32, l.rgbBatch, error, "grid.rgb: ")) return false;
        if (!readInt(*r, "batchLength", -1, 30, l.rgbBatchLength, error, "grid.rgb: ")) return false;
        std::string word;
        const std::string text = m->string() + " ";
        for (const char ch : text) {
            if (ch != ' ' && ch != ',' && ch != '\t') {
                word += ch;
                continue;
            }
            if (word.empty()) continue;
            const std::string w = lower(word);
            if (w == "{note}") l.rgb.push_back(GridLayout::kRgbNote);
            else if (w == "{index}") l.rgb.push_back(GridLayout::kRgbIndex);
            else if (w == "{r}") l.rgb.push_back(GridLayout::kRgbRed);
            else if (w == "{g}") l.rgb.push_back(GridLayout::kRgbGreen);
            else if (w == "{b}") l.rgb.push_back(GridLayout::kRgbBlue);
            else if (auto b = w.size() == 2 ? parseMidiHex("80 " + w) : std::nullopt)
                l.rgb.push_back((*b)[1]);
            else {
                error = "grid.rgb.message: \"" + word + "\" is neither a byte in hexadecimal nor {note}, {index}, {r}, "
                        "{g}, {b}";
                return false;
            }
            word.clear();
        }
        if (l.rgb.empty() || l.rgb[0] < 0x80) {
            error = "grid.rgb.message must start with a status byte (F0 for a SysEx)";
            return false;
        }
    }
    // The buttons around the grid: "scenes" and "tracks" lists of keys, and one key for each named button.
    if (const json::Value* b = g.find("buttons")) {
        if (!b->isObject()) {
            error = "grid.buttons must be an object";
            return false;
        }
        const auto key = [&](const json::Value& v, const std::string& what, GridKey& out) {
            int n = 0;
            const int kind = v.isString() ? midiKeyKind(v.string(), n) : -1;
            if (kind != 0 && kind != 1) {
                error = "grid.buttons." + what + ": a button is a key such as \"CC89\" or \"Note82\"";
                return false;
            }
            out = {uint8_t(kind == 1 ? 1 : 2), uint8_t(n)};
            return true;
        };
        for (const char* list : {"scenes", "tracks"})
            if (const json::Value* v = b->find(list)) {
                if (!v->isArray() || v->size() > size_t(kGridMaxSize)) {
                    error = std::string("grid.buttons.") + list + " must list at most 16 keys";
                    return false;
                }
                auto& to = list[0] == 's' ? l.buttons.scenes : l.buttons.tracks;
                for (const json::Value& x : v->items()) {
                    GridKey k;
                    if (!key(x, list, k)) return false;
                    to.push_back(k);
                }
            }
        if (!readInt(*b, "dim", 0, 127, l.buttons.dim, error, "grid.buttons: ")) return false;
        if (!readInt(*b, "on", 0, 127, l.buttons.on, error, "grid.buttons: ")) return false;
        if (const json::Value* v = b->find("light")) {
            if (!v->isString() || (v->string() != "cc" && v->string() != "message")) {
                error = "grid.buttons.light must be \"cc\" or \"message\"";
                return false;
            }
            l.buttons.cc = v->string() == "cc";
        }
        if (const json::Value* v = b->find("heldOnly")) l.buttons.heldOnly = v->truthy();
        for (size_t i = size_t(GridButton::Stop); i < size_t(GridButton::Count); ++i)
            if (const char* name = gridButtonName(GridButton(i)))
                if (const json::Value* v = b->find(name))
                    if (!key(*v, name, l.buttons.keys[i])) return false;
    }
    if (const json::Value* f = g.find("scenes")) d.scenes = f->truthy();
    if (const json::Value* f = g.find("navigation")) d.navigation = f->truthy();
    if (const json::Value* f = g.find("patterns")) d.patterns = f->truthy();
    if (const json::Value* f = g.find("lines")) {
        if (!f->isString() || (f->string() != "track" && f->string() != "tracks")) {
            error = "grid.lines must be \"track\" or \"tracks\"";
            return false;
        }
        l.linesTrack = f->string() == "track";
    }
    d.grid = l.clamped();
    return true;
}

}  // namespace

std::optional<std::vector<uint8_t>> parseMidiHex(std::string_view text) {
    std::vector<uint8_t> out;
    int hi = -1;
    for (const char ch : text) {
        if (ch == ' ' || ch == ',' || ch == '\t') {
            if (hi >= 0) return std::nullopt;  // a lone digit
            continue;
        }
        int v = -1;
        if (ch >= '0' && ch <= '9') v = ch - '0';
        else if (ch >= 'a' && ch <= 'f') v = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') v = ch - 'A' + 10;
        if (v < 0) return std::nullopt;
        if (hi < 0) hi = v;
        else {
            out.push_back(uint8_t(hi * 16 + v));
            hi = -1;
        }
    }
    if (hi >= 0 || out.empty() || out[0] < 0x80) return std::nullopt;
    if (out[0] == 0xF0 && out.back() != 0xF7) return std::nullopt;
    return out;
}

std::string midiHex(const std::vector<uint8_t>& bytes) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    for (const uint8_t b : bytes) {
        if (!s.empty()) s += ' ';
        s += digits[b >> 4];
        s += digits[b & 15];
    }
    return s;
}

std::optional<ControllerDef> parseController(std::string_view text, std::string& error) {
    std::string why;
    const auto v = json::parse(text, &why);
    if (!v) {
        error = "controller.json is not JSON: " + why;
        return std::nullopt;
    }
    if (!v->isObject()) {
        error = "controller.json must hold an object";
        return std::nullopt;
    }
    ControllerDef d;
    d.json = std::string(text);
    int format = 1;
    if (!readInt(*v, "format", 1, 1000, format, error, "")) return std::nullopt;
    if (format != 1) {
        error = "format " + std::to_string(format) + " is newer than this version reads (1)";
        return std::nullopt;
    }
    const auto text_ = [&](const char* name, std::string& out, bool required) {
        const json::Value* f = v->find(name);
        if (!f && !required) return true;
        if (!f || !f->isString() || (required && f->string().empty())) {
            error = std::string("\"") + name + "\" must be a text";
            return false;
        }
        out = f->string();
        return true;
    };
    if (!text_("id", d.id, true) || !text_("name", d.name, true) || !text_("vendor", d.vendor, false) ||
        !text_("script", d.scriptName, false))
        return std::nullopt;
    if (const json::Value* st = v->find("status")) {
        using L = ControllerDef::Status::Level;
        std::string level;
        const auto field = [&](const char* name, std::string& out) {
            if (const json::Value* f = st->find(name); f && f->isString()) out = f->string();
        };
        if (st->isString()) level = st->string();
        else if (st->isObject()) {
            field("level", level);
            field("date", d.status.date);
            field("by", d.status.by);
            field("firmware", d.status.firmware);
            field("note", d.status.note);
        }
        if (level == "tested") d.status.level = L::Tested;
        else if (level == "partly") d.status.level = L::Partly;
        else if (level == "pending") d.status.level = L::Pending;
        else if (level == "documentation") d.status.level = L::Documentation;
        else {
            error = "\"status\" must be \"tested\", \"partly\", \"pending\" or \"documentation\" (or { \"level\": ... })";
            return std::nullopt;
        }
    }
    if (d.scriptName.find_first_of("/\\:") != std::string::npos || d.scriptName.rfind("..", 0) == 0) {
        error = "\"script\" must be a file of the controller's folder";
        return std::nullopt;
    }
    if (const json::Value* p = v->find("ports")) {
        if (!p->isObject() || !readStrings(p->find("in"), d.inPorts, error, "ports.in") ||
            !readStrings(p->find("out"), d.outPorts, error, "ports.out")) {
            if (error.empty()) error = "\"ports\" must be { \"in\": [...], \"out\": [...] }";
            return std::nullopt;
        }
    }
    if (!readMessages(v->find("init"), d.init, error, "init") || !readMessages(v->find("exit"), d.exit, error, "exit"))
        return std::nullopt;
    if (const json::Value* m = v->find("map")) {
        if (!m->isArray()) {
            error = "\"map\" must be a list";
            return std::nullopt;
        }
        size_t i = 0;
        for (const json::Value& t : m->items()) {
            MidiBinding b;
            if (!readBinding(t, i++, b, error)) return std::nullopt;
            d.map.push_back(std::move(b));
        }
    }
    if (const json::Value* g = v->find("grid"))
        if (!readGrid(*g, d, error)) return std::nullopt;
    if (const json::Value* f = v->find("screen")) d.screen = f->truthy();
    if (const json::Value* s = v->find("display")) {
        if (!s->isObject()) {
            error = "\"display\" must be { \"name\": \"F0 ... {text} F7\", \"value\": \"...\", \"width\": 16 }";
            return std::nullopt;
        }
        ControllerDef::Display disp;
        if (!readInt(*s, "width", 1, 64, disp.width, error, "display: ")) return std::nullopt;
        if (const json::Value* sc = s->find("screen")) {
            if (!sc->isString() || sc->string() != "fire") {
                error = "display.screen must be \"fire\" (the Akai Fire's OLED)";
                return std::nullopt;
            }
            disp.screen = sc->string();
        }
        for (const char* line : {"name", "value"}) {
            const json::Value* m = s->find(line);
            if (!m) continue;
            std::vector<int>& out = std::string_view(line) == "name" ? disp.name : disp.value;
            if (!m->isString()) {
                error = std::string("display.") + line + " must be a message (\"F0 ... {text} F7\")";
                return std::nullopt;
            }
            std::string word;
            for (const char ch : m->string() + " ") {
                if (ch != ' ' && ch != ',' && ch != '\t') {
                    word += ch;
                    continue;
                }
                if (word.empty()) continue;
                const std::string w = lower(word);
                if (w == "{text}") out.push_back(ControllerDef::Display::kText);
                else if (auto by = w.size() == 2 ? parseMidiHex("80 " + w) : std::nullopt) out.push_back((*by)[1]);
                else {
                    error = std::string("display.") + line + ": \"" + word + "\" is neither a byte in hexadecimal nor {text}";
                    return std::nullopt;
                }
                word.clear();
            }
            if (out.empty() || out[0] < 0x80) {
                error = std::string("display.") + line + " must start with a status byte (F0 for a SysEx)";
                return std::nullopt;
            }
        }
        d.display = std::move(disp);
    }
    return d;
}

std::vector<uint8_t> displayMessage(const std::vector<int>& message, std::string_view text, int width) {
    std::vector<uint8_t> out;
    for (const int b : message) {
        if (b != ControllerDef::Display::kText) {
            out.push_back(uint8_t(b));
            continue;
        }
        // A character of the text a byte: one of UTF-8 beyond ASCII a single '?' (its continuation bytes skipped).
        int n = 0;
        for (const char ch : text) {
            const auto c = static_cast<unsigned char>(ch);
            if ((c & 0xC0) == 0x80) continue;
            if (n == width) break;
            out.push_back(c >= 0x20 && c < 0x7F ? c : '?');
            ++n;
        }
        for (; n < width; ++n) out.push_back(' ');
    }
    return out;
}

size_t controllerMatch(const std::vector<std::string>& patterns, std::string_view port) noexcept {
    size_t best = 0;
    const std::string p = lower(port);
    for (const std::string& s : patterns)
        if (!s.empty() && s.size() > best && p.find(lower(s)) != std::string::npos) best = s.size();
    return best;
}

const ControllerDef* controllerForPort(const std::vector<ControllerDef>& list, std::string_view port) noexcept {
    const ControllerDef* best = nullptr;
    size_t len = 0;
    for (const ControllerDef& d : list)
        if (const size_t m = controllerMatch(d.inPorts, port); m > len) {
            len = m;
            best = &d;
        }
    return best;
}

const ControllerDef* controllerById(const std::vector<ControllerDef>& list, std::string_view id) noexcept {
    for (const ControllerDef& d : list)
        if (d.id == id) return &d;
    return nullptr;
}

const std::vector<ControllerDef>& factoryControllers() {
    static const std::vector<ControllerDef> list = [] {
        std::vector<ControllerDef> v;
        for (const FactoryControllerFile& f : factoryControllerFiles()) {
            std::string error;
            auto d = parseController(f.json, error);
            if (!d) continue;  // never in a correct build (test_controllers)
            if (!d->scriptName.empty()) d->script = f.lua;
            v.push_back(std::move(*d));
        }
        std::stable_sort(v.begin(), v.end(), [](const ControllerDef& a, const ControllerDef& b) {
            return lower(a.vendor + " " + a.name) < lower(b.vendor + " " + b.name);
        });
        return v;
    }();
    return list;
}

std::optional<ControllerDef> readController(const std::string& folder, std::string_view json,
                                            const std::optional<std::string>& script, std::string& error) {
    auto d = parseController(json, error);
    if (!d) return std::nullopt;
    d->folder = folder;
    if (!d->scriptName.empty()) {
        if (!script) {
            error = d->scriptName + " cannot be read";
            return std::nullopt;
        }
        d->script = *script;
    }
    return d;
}

std::vector<ControllerDef> mergeControllers(std::vector<ControllerDef> user) {
    std::vector<ControllerDef> out = factoryControllers();
    std::stable_sort(user.begin(), user.end(), [](const ControllerDef& a, const ControllerDef& b) {
        return lower(a.vendor + " " + a.name) < lower(b.vendor + " " + b.name);
    });
    for (ControllerDef& u : user) {
        auto it = std::find_if(out.begin(), out.end(), [&](const ControllerDef& f) { return f.id == u.id; });
        if (it != out.end()) *it = std::move(u);
        else out.push_back(std::move(u));
    }
    return out;
}


const char* ControllerDef::statusWord(Status::Level l) noexcept {
    switch (l) {
        case Status::Level::Tested: return "Tested";
        case Status::Level::Partly: return "Partly tested";
        case Status::Level::Pending: return "To test";
        case Status::Level::Documentation: break;
    }
    return "From the documentation";
}

std::string ControllerDef::statusDetails() const {
    std::string t;
    if (status.level == Status::Level::Pending) {
        if (!status.by.empty()) t = "To test by " + status.by;
    } else if (status.level != Status::Level::Documentation) {
        t = statusWord(status.level);
        if (!status.date.empty()) t += " on " + status.date;
        if (!status.by.empty()) t += " by " + status.by;
        if (!status.firmware.empty()) t += ", firmware " + status.firmware;
    }
    if (!status.note.empty()) t += (t.empty() ? "" : ": ") + status.note;
    return t;
}

namespace {
// The controller.json of a pack: its id, name and author set, the rest as it was.
std::string withIdentity(std::string_view text, const std::string& id, const std::string& name, const std::string& author) {
    auto v = json::parse(text);
    if (!v || !v->isObject()) return std::string(text);
    v->set("id", json::Value(id));
    v->set("name", json::Value(name));
    if (!author.empty()) v->set("author", json::Value(author));
    return json::dump(*v, 2) + "\n";
}
}  // namespace

std::string packController(const ControllerDef& d, const std::string& name, const std::string& author) {
    json::Value files = json::Value::object();
    files.set("controller.json", json::Value(withIdentity(d.json, d.id, name.empty() ? d.name : name, author)));
    if (!d.script.empty()) files.set(d.scriptName.empty() ? "controller.lua" : d.scriptName, json::Value(d.script));
    json::Value v = json::Value::object();
    v.set("stymctl", json::Value(1));
    v.set("id", json::Value(d.id));
    v.set("name", json::Value(name.empty() ? d.name : name));
    v.set("author", json::Value(author));
    v.set("files", std::move(files));
    return json::dump(v, 2) + "\n";
}

std::optional<ControllerPack> unpackController(std::string_view text, std::string& error) {
    std::string why;
    const auto v = json::parse(text, &why);
    const json::Value* files = v && v->isObject() ? v->find("files") : nullptr;
    if (!v || !v->isObject() || !v->find("stymctl") || !files || !files->isObject()) {
        error = "This is not a controller file (.stymctl)";
        return std::nullopt;
    }
    ControllerPack p;
    const auto text_ = [&](const json::Value& o, const char* key) {
        const json::Value* f = o.find(key);
        return f && f->isString() ? f->string() : std::string();
    };
    p.author = text_(*v, "author");
    p.json = text_(*files, "controller.json");
    std::string e;
    const auto d = parseController(p.json, e);
    if (!d) {
        error = "Its controller.json does not read: " + e;
        return std::nullopt;
    }
    p.id = d->id;
    p.name = d->name;
    if (p.id.empty() || p.id.find_first_of("/\\:.") != std::string::npos) {
        error = "Its id is not a file name: " + p.id;
        return std::nullopt;
    }
    if (!d->scriptName.empty()) {
        p.scriptName = d->scriptName;  // a plain file name: the reading of controller.json checked it
        p.lua = text_(*files, d->scriptName.c_str());
        if (p.lua.empty()) {
            error = "Its script " + d->scriptName + " is missing";
            return std::nullopt;
        }
    }
    return p;
}

void renameControllerPack(ControllerPack& p, const std::vector<ControllerDef>& list) {
    for (int n = 2;; ++n) {
        const std::string id = p.id + "-" + std::to_string(n);
        if (controllerById(list, id)) continue;
        p.id = id;
        p.name += " (" + std::to_string(n) + ")";
        p.json = withIdentity(p.json, p.id, p.name, p.author);
        return;
    }
}

}  // namespace stym::plugin
