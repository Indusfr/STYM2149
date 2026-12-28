// STYM2149 — plugincore: the Mackie Control protocol, for the Mixer on a control surface
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Implementation of MackieControl.h.
#include "plugincore/MackieControl.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace stym::plugin::mcu {

std::optional<Event> decode(const uint8_t* data, size_t size) {
    if (!data || size < 3) return std::nullopt;
    const int status = data[0] & 0xF0, channel = data[0] & 0x0F, a = data[1] & 0x7F, b = data[2] & 0x7F;
    if (data[0] >= 0xF0) return std::nullopt;
    Event e;
    if (status == 0xE0 && channel <= kMaster) {
        e.kind = Event::Kind::Fader;
        e.index = channel;
        e.value = a | (b << 7);
        return e;
    }
    if ((status == 0x90 || status == 0x80) && channel == 0) {
        const bool down = status == 0x90 && b > 0;
        if (a >= kTouch && a <= kTouch + kMaster) {
            e.kind = Event::Kind::Touch;
            e.index = a - kTouch;
        } else {
            e.kind = Event::Kind::Button;
            e.index = a;
        }
        e.value = down ? 1 : 0;
        return e;
    }
    if (status == 0xB0 && channel == 0 && ((a >= 16 && a < 16 + kStrips) || a == 60)) {
        e.kind = a == 60 ? Event::Kind::Jog : Event::Kind::VPot;
        e.index = a == 60 ? 0 : a - 16;
        e.value = (b & 0x40) ? -(b & 0x3F) : (b & 0x3F);
        return e;
    }
    return std::nullopt;
}

std::vector<uint8_t> fader(int index, int value) {
    const int v = std::clamp(value, 0, kFaderMax);
    return {uint8_t(0xE0 | std::clamp(index, 0, kMaster)), uint8_t(v & 0x7F), uint8_t(v >> 7)};
}

std::vector<uint8_t> led(int button, bool on) {
    return {0x90, uint8_t(std::clamp(button, 0, 127)), uint8_t(on ? 0x7F : 0x00)};
}

std::vector<uint8_t> ring(int index, double position, bool bar) {
    const double p = std::isfinite(position) ? std::clamp(position, 0.0, 1.0) : 0.0;
    const int led = 1 + int(std::lround(p * 10));  // 1-11
    const int mode = bar ? 2 : 0;                    // 2: filled from the left, 0: one dot
    return {0xB0, uint8_t(48 + std::clamp(index, 0, kStrips - 1)), uint8_t((mode << 4) | led)};
}

std::vector<uint8_t> meter(int index, double peak) {
    int level = 0;
    if (std::isfinite(peak) && peak > 0) {
        const double db = 20 * std::log10(peak);
        level = db >= 0 ? 12 : std::clamp(int(std::floor((db + 60) / 5)) + 1, 0, 12);
        if (db < -60) level = 0;
    }
    return {0xD0, uint8_t((std::clamp(index, 0, kStrips - 1) << 4) | level)};
}

std::vector<uint8_t> display(int offset, const std::string& text, uint8_t device) {
    std::vector<uint8_t> m{0xF0, 0x00, 0x00, 0x66, uint8_t(device & 0x7F), 0x12, uint8_t(std::clamp(offset, 0, 2 * kDisplayWidth - 1))};
    const size_t room = size_t(2 * kDisplayWidth - m.back());
    for (size_t i = 0; i < text.size() && i < room; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        m.push_back(c >= 0x20 && c < 0x7F ? c : '?');
    }
    m.push_back(0xF7);
    return m;
}

namespace {
// A character of the 7-segment displays: the digits as ASCII, the letters 1-26 (A = 1), others a space; + 0x40 its dot.
int sevenSeg(char c, bool dot) {
    int v = 0x20;
    if (c >= '0' && c <= '9') v = c;
    else if (c >= 'A' && c <= 'Z') v = c - 0x40;
    else if (c >= 'a' && c <= 'z') v = c - 0x60;
    else if (c == '-') v = '-';
    return v + (dot ? 0x40 : 0);
}

// The characters of `text` with the dots that follow them, `n` from the left (padded with spaces).
std::vector<int> segChars(const std::string& text, size_t n) {
    std::vector<int> out;
    for (size_t i = 0; i < text.size() && out.size() < n; ++i) {
        if (text[i] == '.') continue;
        const bool dot = i + 1 < text.size() && text[i + 1] == '.';
        out.push_back(sevenSeg(text[i], dot));
    }
    while (out.size() < n) out.push_back(0x20);
    return out;
}
}  // namespace

std::vector<std::vector<uint8_t>> timeDisplay(const std::string& text, std::array<int, 10>& previous) {
    std::vector<std::vector<uint8_t>> out;
    const std::vector<int> c = segChars(text, 10);
    for (size_t i = 0; i < 10; ++i) {  // CC 64 the rightmost
        if (previous[i] == c[i]) continue;
        previous[i] = c[i];
        out.push_back({0xB0, uint8_t(64 + 9 - i), uint8_t(c[i] & 0x7F)});
    }
    return out;
}

std::vector<std::vector<uint8_t>> assignDisplay(const std::string& text, std::array<int, 2>& previous) {
    std::vector<std::vector<uint8_t>> out;
    const std::vector<int> c = segChars(text, 2);
    for (size_t i = 0; i < 2; ++i) {
        if (previous[i] == c[i]) continue;
        previous[i] = c[i];
        out.push_back({0xB0, uint8_t(75 - i), uint8_t(c[i] & 0x7F)});
    }
    return out;
}

std::vector<uint8_t> backlight(int minutes, uint8_t device) {
    return {0xF0, 0x00, 0x00, 0x66, uint8_t(device & 0x7F), 0x0B, uint8_t(std::clamp(minutes, 0, 127)), 0xF7};
}

std::string cell(const std::string& text) {
    std::string s;
    // UTF-8: one '?' for each character outside ASCII, its continuation bytes skipped.
    for (size_t i = 0; i < text.size() && s.size() < size_t(kCellWidth - 1); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if ((c & 0xC0) == 0x80) continue;
        s.push_back(c >= 0x20 && c < 0x7F ? char(c) : '?');
    }
    s.resize(size_t(kCellWidth), ' ');
    return s;
}

bool looksLikeExtender(const std::string& port) {
    std::string n = " ";
    for (const char c : port) n.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    n.push_back(' ');
    for (const char* k : {"daw2", "loop", "virtual"})
        if (n.find(k) != std::string::npos) return false;
    for (const char* k : {"extender", " xt ", " xt-", "-xt ", " xt2", "platform x"})
        if (n.find(k) != std::string::npos) return true;
    return false;
}

bool looksLikeSurface(const std::string& port) {
    std::string n;
    for (const char c : port) n.push_back(char(std::tolower(static_cast<unsigned char>(c))));
    // A virtual port that carries Mackie messages between programs (Indus's "Daw2Mackie") is no surface.
    for (const char* k : {"daw2", "loop", "virtual"})
        if (n.find(k) != std::string::npos) return false;
    for (const char* k : {"mackie", "mcu", "x-touch", "xtouch", "icon platform", "platform m", "platform x",
                          "qcon", "faderport", "v1-m", "p1-m"})
        if (n.find(k) != std::string::npos) return true;
    // Yamaha's synthesizers in their remote mode, Mackie Control on one USB port of theirs, the last number of
    // its name: the Motif ES ("Cubase" or "SONAR" mode) on port 4, "YAMAHA USB IN 0-4" by Yamaha's driver ("1-4" a
    // second instrument), "MOTIF ES... 4" without it (its port 3, "General", is no Mackie Control); the Motif XS and XF,
    // the MOX and the MOXF (DAW Remote) on port 2, "MOTIF XF7 Port 2", "MOX6-2" (Indus, 19/11/2026 19:50: not the
    // Motif ES alone).
    while (!n.empty() && n.back() == ' ') n.pop_back();
    size_t digits = n.size();
    while (digits > 0 && std::isdigit(static_cast<unsigned char>(n[digits - 1]))) --digits;
    const int number = digits < n.size() && digits > 0 && digits + 3 >= n.size() ? std::stoi(n.substr(digits)) : -1;
    const auto has = [&n](const char* k) { return n.find(k) != std::string::npos; };
    if (number == 4 && (has("motif es") || has("yamaha usb in"))) return true;
    if (number == 2 && (has("motif xs") || has("motif xf") || has("mox"))) return true;
    return false;
}

}  // namespace stym::plugin::mcu
