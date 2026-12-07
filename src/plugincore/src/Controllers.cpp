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
        const char* names[] = {"off", "clip", "playing", "queued", "stopping"};
        for (size_t i = 0; i < 5; ++i)
            if (!readInt(*c, names[i], 0, 127, l.colors[i], error, "grid.colors: ")) return false;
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
    if (const json::Value* f = g.find("scenes")) d.scenes = f->truthy();
    if (const json::Value* f = g.find("navigation")) d.navigation = f->truthy();
    if (const json::Value* f = g.find("patterns")) d.patterns = f->truthy();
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
    return d;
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

}  // namespace stym::plugin
