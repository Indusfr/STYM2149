// STYM2149 — pluginui: the controls of the YM Player, in its window and in the Player view
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The panel is built once (build: texts and icons, wire: callbacks), then driven by poll() at each tick: the host's
// YmPlayer state is compared with last_ and the widgets refreshed only when it changed. The export's options live in
// ex_ and in the user's preferences ("player..." keys below); the transport acts on the host at once (Host::ym*).
#include "pluginui/PlayerPanel.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "gemui/Alert.h"
#include "gemui/Font.h"
#include "gemui/Language.h"
#include "gemui/Menu.h"
#include "plugincore/AudioExport.h"
#include "pluginui/IconData.h"
#include "pluginui/Layout.h"
#include "pluginui/PlayerHost.h"
#include "pluginui/TuneInfo.h"
#include "ymio/Mp3.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::Rect;

namespace {

// The To Studio button's tooltip (the Player view stays, the title goes on playing).
constexpr const char* kToStudioTip =
    "Import the title played into the Studio's project, as File > Import does (the subsong played), without stopping "
    "it nor leaving the Player view; a project with changes can be saved first or kept in its tab";

constexpr double kGap = 8;      // gap between the items of a row (px)
constexpr double kIconGap = 2;         // between the icons of the transport

// The tooltip of the position: a register dump (the prototype's note) or the 68000 routine of an SNDH (STYM2149's).
constexpr const char* kHintYm = "Register stream played at the VBL rate. The register strip and scope follow.";
constexpr const char* kHintSndh = "68000 replay routine played at its timer rate. The register strip and scope follow.";

// Icon button of the transport at the size of the Piano Roll's big transport buttons (the prototype's .tbar.big .btn):
// 7 px of padding above and below, 14 px on the sides, 46 px wide at least.
void iconButton(Button& b, const gemui::Bitmap& icon, const char* tip) {
    b.setIcon(&icon);
    b.setPadding(7, 14);
    b.setMinWidth(46);
    b.setTip(tip);
}

constexpr const char* kLoopPref = "ymLoop";  // Loop of the YM PLAYER window, kept in the settings

// A text as a web page shows it (the prototype's textContent with white-space normal): each run of spaces collapses
// to a single one.
std::string collapsed(std::string_view s) {
    std::string out;
    for (char c : s)
        if (c != ' ' || out.empty() || out.back() != ' ') out += c;
    return out;
}

// Export: the options' keys in the settings, and what the buttons show.
constexpr const char* kFormatPref = "playerFormat";      // wav, flac, mp3
constexpr const char* kWavPref = "playerWav";            // 16, 24, 32f (as the WAV dialogue's wavFormat)
constexpr const char* kFlacPref = "playerFlac";          // 16, 24
constexpr const char* kMp3Pref = "playerMp3";            // kbit/s
constexpr const char* kRatePref = "playerRate";          // Hz
constexpr const char* kSecondsPref = "playerSeconds";    // length with Loop
constexpr const char* kLoopFromPref = "playerLoopFrom";  // loop, start
constexpr const char* kLoopsPref = "playerExportLoops";  // Length: 0 Time, 1 to 8 loops (apart from the
                                                          // titles' Loops of the view)
constexpr const char* kLoopCountPref = "playerLoopCount";  // the loops of the slider while Length shows Time
constexpr const char* kLoopsListPref = "playerLoopsList";  // Length > Playlist: 1, 0
constexpr const char* kPerTitlePref = "playerPerTitle";  // Per title: 0 (∞) or the passes of each title
// Normalize: the playback's, and the export's.
constexpr const char* kNormalizePref = "playerNormalize";        // off, peak, loudness
constexpr const char* kExportNormalizePref = "playerExportNormalize";  // off, tags, audio
constexpr std::array<const char*, 3> kNormalizeKeys = {"off", "peak", "loudness"};
constexpr std::array<const char*, 3> kNormalizeNames = {"Off", "Peak", "Loudness"};
constexpr std::array<const char*, 3> kExportNormalizeKeys = {"off", "tags", "audio"};
constexpr std::array<const char*, 3> kExportNormalizeNames = {"Off", "Tags", "Audio"};
constexpr const char* kNormalizeTip =
    "Normalize the titles played: Off, as they are; Peak, each title's loudest sample to the peak target of Settings (-1 dB by default); Loudness, each title "
    "to the loudness target of Settings (at most +12 dB, its loudest sample at -1 dB at most). A title is measured "
    "once, the first time it plays; until then it plays as it is";
std::string perTitleName(int n) { return n <= 0 ? std::string("\u221e") : std::to_string(n); }

// Length's pop-up: "Time", or the passes played.
constexpr const char* kLoopsTip =
    "With Loop: Time exports the seconds of the slider; Loops exports the tune as many times through as the slider (1 "
    "to 8), whole, then the fade out; Playlist exports it as many times as the playlist plays it (its Loops in the "
    "list, else Per title; greyed when the title is not in the playlist or loops there without end) (a tune whose "
    "length cannot be measured: Time)";
constexpr const char* kFadePref = "playerFade";          // seconds, 0: none
constexpr const char* kVolumePref = "playerVolume";      // the Player view's volume, 0 to 100 %
constexpr const char* kCompactPref = "playerCompact";     // the compact Player view, on by default
constexpr const char* kPitchPref = "playerPitch";         // Pitch: fixed, follows
constexpr const char* kSpeedVblPref = "playerSpeedVbl";   // Speed shows a VBL speed: 1, 0
constexpr const char* kTagsPref = "playerTags";           // tags of a FLAC or MP3: 1, 0
constexpr const char* kGenrePref = "playerGenre";         // auto, chip, module
constexpr const char* kChipGenrePref = "playerChipGenre";      // text, empty: no genre
constexpr const char* kModuleGenrePref = "playerModuleGenre";  // text, empty: no genre
constexpr std::array<const char*, 3> kGenreKeys = {"auto", "chip", "module"};
constexpr std::array<const char*, 3> kGenreNames = {"Auto", "Chip", "Module"};
constexpr size_t kGenreMax = 30;  // characters of a genre typed
constexpr std::array<const char*, 3> kFormatKeys = {"wav", "flac", "mp3"};
constexpr std::array<const char*, 3> kFormatNames = {"WAV", "FLAC", "MP3"};
constexpr std::array<const char*, 3> kFormatTips = {"WAV: uncompressed", "FLAC: lossless, about half the size of a WAV",
                                                    "MP3: encoded by LAME at a constant bitrate"};
constexpr std::array<const char*, 3> kWavKeys = {"16", "24", "32f"};
constexpr std::array<const char*, 3> kBitNames = {"16-bit", "24-bit", "32-bit float"};
constexpr std::array<uint32_t, 2> kMp3Rates = {44100, 48000};

// Rates offered for a format: those of the WAV dialogue, 44.1 and 48 kHz for an MP3.
std::vector<uint32_t> ratesFor(plugin::PlayerFormat f) {
    if (f == plugin::PlayerFormat::Mp3) return {kMp3Rates.begin(), kMp3Rates.end()};
    return {plugin::kWavRates.begin(), plugin::kWavRates.end()};
}

// "48 kHz", "44.1 kHz" (the same as filetext::kHz).
std::string kHzText(uint32_t rate) {
    if (rate % 1000 == 0) return std::to_string(rate / 1000) + " kHz";
    return gemui::formatDecimal("%.1f kHz", rate / 1000.0);
}

// "m:ss".
std::string minutes(double seconds) {
    const auto s = int(std::lround(std::max(0.0, seconds)));
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
    return buf;
}

// A genre as the field keeps it: printable ASCII (what the field types), kGenreMax characters at most.
std::string cleanGenre(std::string_view s) {
    std::string out;
    for (const char c : s)
        if (c >= 0x20 && c < 0x7F && out.size() < kGenreMax) out += c;
    return out;
}

// A value typed in a slider's field (Indus, 05/11/2026 16:32), given to the slider (Slider::input: kept in its
// range, on its step, then its onChange); false when the text holds no number.
bool typedInto(gemui::Slider& s, const std::string& text) {
    const std::optional<double> v = gemui::typedNumber(text);
    if (!v || !std::isfinite(*v)) return false;
    s.input(*v);
    return true;
}

// A length typed as "m:ss" (as shown) or in seconds.
bool typedSeconds(gemui::Slider& s, const std::string& text) {
    const size_t colon = text.find(':');
    if (colon == std::string::npos) return typedInto(s, text);
    const std::optional<double> m = gemui::typedNumber(text.substr(0, colon));
    const std::optional<double> sec = colon + 1 < text.size() ? gemui::typedNumber(text.substr(colon + 1)) : 0.0;
    if (!m || !sec || !std::isfinite(*m) || !std::isfinite(*sec)) return false;
    s.input(*m * 60 + *sec);
    return true;
}

// A preference read as a whole number (rounded), `fallback` when unset or not a number.
int prefInt(const Host& h, const char* key, int fallback) {
    const std::string v = h.preference(key, "");
    if (v.empty()) return fallback;
    const std::optional<double> d = gemui::typedNumber(v);
    return d ? int(std::lround(*d)) : fallback;
}

// The text cut to `w` px, "..." at its end, in the label's font.
std::string fitted(std::string t, double w, int px, gemui::Face face) {
    if (gemui::Font::width(t, px, 0, face) <= w) return t;
    while (!t.empty() && gemui::Font::width(t + "...", px, 0, face) > w) {
        t.pop_back();
        while (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0x80) t.pop_back();  // a whole UTF-8 character
    }
    return t + "...";
}

}  // namespace

float PlayerPanel::volumeGain(int percent) noexcept {
    const float f = float(std::clamp(percent, 0, 100)) / 100.0f;
    return f * f;
}

// Built once from Begin's 20 × 20 icon, mirrored left to right: 1 bit per pixel, 3 bytes per row, most significant
// bit first.
const gemui::Bitmap& PlayerPanel::nextFileIcon() {
    static const std::array<uint8_t, 60> bits = [] {
        std::array<uint8_t, 60> b{};
        const gemui::Bitmap& from = icons::kBigStart;
        for (int y = 0; y < from.h; ++y)
            for (int x = 0; x < from.w; ++x)
                if (from.at(from.w - 1 - x, y)) b[size_t(y * 3 + x / 8)] |= uint8_t(0x80 >> (x % 8));
        return b;
    }();
    static const gemui::Bitmap icon{20, 20, bits.data()};
    return icon;
}

// Built once from Rewind's 20 × 20 icon, one column to the right, Begin's bar at its left.
const gemui::Bitmap& PlayerPanel::prevFileIcon() {
    static const std::array<uint8_t, 60> bits = [] {
        std::array<uint8_t, 60> b{};
        const gemui::Bitmap& from = icons::kBigPrev;
        const auto set = [&b](int x, int y) { b[size_t(y * 3 + x / 8)] |= uint8_t(0x80 >> (x % 8)); };
        for (int y = 0; y < from.h; ++y) {
            for (int x = 0; x + 1 < from.w; ++x)
                if (from.at(x, y)) set(x + 1, y);
            if (y >= 3 && y <= 16) {
                set(0, y);
                set(1, y);
            }
        }
        return b;
    }();
    static const gemui::Bitmap icon{20, 20, bits.data()};
    return icon;
}

bool PlayerPanel::compactOn(const Host& host) { return host.preference(kCompactPref, "1") == "1"; }

int PlayerPanel::viewOf(const Host& host) {
    if (host.preference("playerMini", "0") == "1") return 2;
    return compactOn(host) ? 1 : 0;
}

void PlayerPanel::setViewOf(int view) {
    const int now = viewOf(m_.host_);
    if (view == now) return;
    if (view == 2) {
        m_.host_.setPreference("playerMiniFrom", std::to_string(now));
        if (m_.host_.fullScreen()) m_.host_.setFullScreen(false);  // a small window, as Compact
        m_.host_.setPreference("playerMini", "1");
        m_.host_.setPreference(kCompactPref, "1");
    } else {
        m_.host_.setPreference("playerMini", "0");
        if (view == 1 && m_.host_.fullScreen()) m_.host_.setFullScreen(false);
        m_.host_.setPreference(kCompactPref, view == 1 ? "1" : "0");
    }
    if (onLayout) onLayout();  // Mini's parts, or all of them again, before the desktop takes its size
    m_.fitDesk();
}

// The full box of the title bar in Mini: back to the view it came from.
void PlayerPanel::miniBack() {
    const int from = std::clamp(std::atoi(m_.host_.preference("playerMiniFrom", "1").c_str()), 0, 1);
    setViewOf(from);
}

void PlayerPanel::setMini(bool on) {
    if (on == mini_) return;
    mini_ = on;
    layoutKey_.clear();
    pos_.setAlign(on ? gemui::Label::Align::Left : gemui::Label::Align::Center);
    // Called from the window's layout: refreshed without laying it out again from inside.
    std::function<void()> relayout = std::exchange(onLayout, nullptr);
    if (!on && active_) {
        for (gemui::Widget* w : widgets()) w->setVisible(true);
        setActive(true);  // each part's own visibility again
    }
    refresh();
    onLayout = std::move(relayout);
}

void PlayerPanel::hideForMini() {
    const std::initializer_list<const gemui::Widget*> shown = {
        &title_, &pause_, &prevFile_, &begin_, &nextFile_, &loop_, &pos_,  &seek_,
        &labSub_, &subPrev_, &subv_,   &subNext_, &labVol_, &vol_,  &volv_};
    for (gemui::Widget* w : widgets())
        w->setVisible(std::find(shown.begin(), shown.end(), w) != shown.end() ||
                      (w == &author_ && !author_.text().empty()) || (w == &nextLine_ && !nextLine_.text().empty()) ||
                      (w == &listPos_ && !listPos_.text().empty()));
}

void PlayerPanel::setListPos(const std::string& text) {
    if (text == listPos_.text()) return;
    listPos_.setText(text);
    refresh();  // the position made narrower or wider
}

void PlayerPanel::setNextLine(const std::string& text) {
    // Compared whole, not as fitted (review of 25/12/2026, B2: a long title cut was laid out again at each tick).
    if (text == nextRaw_) return;
    nextRaw_ = text;
    nextFitW_ = contentW_;
    nextLine_.setText(fitted(text, contentW_, nextLine_.px(), gemui::Face::kSystem));
    refresh();  // laid out again when the line comes or goes
}

// Mini (three lines): the title (and the author under it when they do not fit on one line), the
// next title under it, centred; then the buttons at the left, the position over its slider at their right; then the
// subsong row and Random at the left, Volume at the right.
double PlayerPanel::layoutMini(double x, double y, double contentW) {
    hideForMini();
    const double line = title_.px() + 2;
    title_.setBox({x, y, contentW, double(title_.px())});
    y += line;
    if (author_.visible()) {
        author_.setBox({x, y, contentW, double(author_.px())});
        y += line;
    }
    // Its room kept when empty: the window keeps its height as the line comes and goes.
    if (contentW != nextFitW_ && !nextRaw_.empty()) {  // fitted again to a width changed
        nextFitW_ = contentW;
        nextLine_.setText(fitted(nextRaw_, contentW, nextLine_.px(), gemui::Face::kSystem));
    }
    if (nextLine_.visible()) nextLine_.setBox({x, y + 1, contentW, double(nextLine_.px())});
    y += nextLine_.px() + 2;
    y += 8;
    double bx = x;
    const double bh = pause_.naturalHeight();
    for (Button* b : {&pause_, &prevFile_, &begin_, &nextFile_, &loop_}) {
        const double bw = b->naturalWidth();
        b->setBox({bx, y, bw, bh});
        bx += bw + kIconGap;
    }
    const double px = bx + 12 - kIconGap, pw = x + contentW - px;
    const double top = y + std::max(0.0, std::floor((bh - (16 + 6 + 16)) / 2));
    // The place in the playlist at the right, the position in what is left.
    const double lw = listPos_.visible() ? listPos_.naturalWidth() : 0;
    if (lw > 0) listPos_.setBox({px + pw - lw, top, lw, 16});
    pos_.setBox({px, top, lw > 0 ? pw - lw - 8 : pw, 16});
    seek_.setBox({px, top + 16 + 6, pw, 16});
    y = std::max(y + bh, top + 16 + 6 + 16) + 8;
    // Subsong < 1/3 >, then Random (the view's); Volume, its slider and its value at the right.
    const double rh = subPrev_.naturalHeight(), cy = y + std::floor((rh - 16) / 2);
    double sx = x;
    const auto put = [&](gemui::Widget& w, double ww, double wy, double wh) {
        w.setBox({sx, wy, ww, wh});
        sx += ww + kGap;
    };
    put(labSub_, labSub_.naturalWidth(), cy, 16);
    put(subPrev_, subPrev_.naturalWidth(), y, rh);
    put(subv_, subv_.naturalWidth(), cy, 16);  // laid out again when its text changes (layoutKey)
    put(subNext_, subNext_.naturalWidth(), y, rh);
    miniRandom_ = {int(sx + 8), int(y), kMiniRandomW, int(rh)};
    const double vw = gemui::Label("100 %").naturalWidth(), right = x + contentW;
    const double vl = std::floor(x + contentW / 2) + 40;
    labVol_.setBox({vl, cy, labVol_.naturalWidth(), 16});
    volv_.setBox({right - vw, cy, vw, 16});
    const double sl = vl + labVol_.naturalWidth() + 8;
    vol_.setBox({sl, cy, right - vw - 8 - sl, 16});
    return y + rh;
}

void PlayerPanel::miniRoom(const gemui::Widget& root, const gemui::Desktop& desk, int& w, int& h, bool& open) {
    const int bar = gemui::MenuBar::height(), m = kMiniMargin;
    const auto hold = [&](const gemui::Rect& r, int below) {
        open = true;
        w = std::max(w, (r.w + 2 * m + 7) / 8 * 8);
        h = std::max(h, bar + r.h + m + below);
    };
    for (const gemui::Widget* c : root.children())
        if (const auto* f = dynamic_cast<const gemui::FloatWindow*>(c); f && f->visible()) hold(f->bounds(), m);
    // A box: a menu bar's height under it too, so that it keeps its margins (an alert taller than the desktop less
    // two bars tightens them), the Information box whole (Indus, 25/12/2026 18:38).
    if (const gemui::Widget* box = desk.topModal()) hold(box->bounds(), bar + m);
}

void PlayerPanel::centreOnMini(gemui::Widget& root, int deskW, int deskH) {
    const int bar = gemui::MenuBar::height();
    for (gemui::Widget* c : root.children())
        if (auto* f = dynamic_cast<gemui::FloatWindow*>(c); f && f->visible()) {
            const gemui::Rect r = f->bounds();
            const int x = std::max(0, (deskW - r.w) / 2), y = std::max(bar, bar + (deskH - bar - r.h) / 2);
            if (x != r.x || y != r.y) f->moveBy(x - r.x, y - r.y);
        }
}

// Compact on or off (Mini off too, review of 24/12/2026, B1 and S1): Options > View's Compact or Normal. The compact
// view is a small window: full screen left first, else the window stayed maximised around it (Indus, 16/11/2026
// 22:48); the Settings window's Desktop columns and rows greyed or not too.
void PlayerPanel::toggleCompact() { setViewOf(compactOn(m_.host_) ? 0 : 1); }

int PlayerPanel::speakerOf(const Host& host) {
    const std::string s = host.preference("playerSpeaker", "direct");
    return s == "12" ? 1 : s == "14" ? 2 : 0;
}

int PlayerPanel::vblReplayOf(const Host& host) {
    return std::clamp(std::atoi(host.preference("playerVblReplay", "0").c_str()), 0, 2);
}

// The VBL frequencies of the Speed menu (Indus, 06/11/2026 08:43): the menu names the machine, the button not.
// Speeds as the % (Indus, 10:18): a routine at the VBL played at that VBL instead of 50 Hz, 100 %, 119.92 % and
// 142.4 %, in hundredths of a percent.
namespace {
constexpr std::array<const char*, 3> kVblMenu = {"50 Hz (PAL)", "59.96 Hz (NTSC)", "71.2 Hz (Monochrome)"};
constexpr std::array<const char*, 3> kVblButton = {"50 Hz", "59.96 Hz", "71.2 Hz"};
constexpr std::array<int, 3> kVblCenti = {10000, 11992, 14240};
}  // namespace

int PlayerPanel::speedVbl() const {
    if (!view_ || m_.host_.preference(kSpeedVblPref, "0") != "1") return -1;
    for (size_t i = 0; i < kVblCenti.size(); ++i)
        if (last_.speedCenti == kVblCenti[i]) return int(i);
    return -1;
}

// A tune: 5 seconds back or forward, playing or not; a project played as a Song: the previous or next entry,
// played. Fast Forward, and the Left and Right keys of the Player view.
void PlayerPanel::skip(int d) {
    m_.host_.ymSkip(d);
    if (tune()) {
        const int64_t to = int64_t(last_.position) + int64_t(d) * 5 * std::max(last_.rate, 1);
        const int64_t end = last_.frames > 0 ? int64_t(last_.frames) - 1 : INT64_MAX;
        last_.position = uint32_t(std::clamp<int64_t>(to, 0, end));
    } else {
        last_.playing = true;
        last_.position = 0;
        last_.entry = std::clamp(last_.entry + d, 0, std::max(0, last_.entries - 1));
    }
    refresh();
}

void PlayerPanel::applyVolume() {
    m_.host_.ymVolume(view_ && active_ ? (mute_.on() ? 0.0f : volumeGain(int(std::lround(vol_.value())))) : 1.0f);
    speakerSent_ = view_ && active_ ? speakerOf(m_.host_) : 0;  // the instrument's sound never through it
    m_.host_.ymMonitor(speakerSent_);
    vblSent_ = view_ && active_ ? vblReplayOf(m_.host_) : -1;  // the YM/MOD PLAYER window: the tune's own rate
    m_.host_.ymVbl(vblSent_);
}

std::string PlayerPanel::positionText(uint32_t position, uint32_t frames, int rate) {
    // As the prototype's ymSetPos wrote it: (pos + 1)/frames (frames / rate, one decimal), without spaces around the
    // slash (Indus, 24/12/2026 03:22); unknown duration of an SNDH: "?".
    std::string s = std::to_string(position + 1) + "/";
    if (frames == 0) return s + "? (? s)";
    const double secs = double(frames) / double(std::max(rate, 1));
    return s + std::to_string(frames) + " (" + gemui::formatDecimal("%.1f", secs) + " s)";
}

std::string PlayerPanel::positionText(uint32_t position, uint32_t frames, int rate, bool minutes, int64_t total) {
    const auto time = [minutes](double seconds) {
        const long s = long(std::floor(std::max(0.0, seconds)));
        char t[32];
        if (minutes) std::snprintf(t, sizeof t, "%ld:%02ld", s / 60, s % 60);
        else std::snprintf(t, sizeof t, "%ld", s);
        return std::string(t);
    };
    const double r = double(std::max(rate, 1));
    std::string s = std::to_string(position + 1) + "/" + (frames ? std::to_string(frames) : std::string("?")) + " (" +
                    time(double(position) / r) + "/" + (frames ? time(double(frames) / r) : std::string("?"));
    if (total < 0) s += "/...";  // being measured, as Length shows it
    else if (total > 0) s += "/" + time(double(total) / r);
    return s + (minutes ? ")" : " s)");
}

std::string PlayerPanel::shownPosition(uint32_t position) const {
    return view_ ? positionText(position, last_.frames, last_.rate, minutes_, total_)
                 : positionText(position, last_.frames, last_.rate);
}

// "   Pass 2/3" after the time (no spaces around the slash, Indus 24/12/2026), "Pass ?/3" while the length is measured; nothing without Per title.
// One space in Mini (Indus, 25/12/2026 16:14, spaces too many between the length and Pass), and the count
// alone there, " 2/3" (Indus, 26/12/2026 18:27, « pour économiser de la place »).
std::string PlayerPanel::passText() const {
    if (passOf_ <= 0) return {};
    const std::string n = (pass_ < 0 ? std::string("?") : std::to_string(pass_)) + "/" + std::to_string(passOf_);
    return mini_ ? " " + n : "   " + gemui::uiString("Pass") + " " + n;
}

void PlayerPanel::setPass(int pass, int of) {
    if (pass == pass_ && of == passOf_) return;
    pass_ = pass;
    passOf_ = of;
    // The pass counted: a click on the position picks another (Indus, 25/12/2026 18:15).
    if (pass_ > 0 && passOf_ >= 2 && onPassMenu)
        pos_.onClick = [this] { if (onPassMenu && pass_ > 0) onPassMenu(pos_.bounds(), pass_, passOf_); };
    else pos_.onClick = nullptr;
    refresh();
}

void PlayerPanel::setTotal(int64_t frames, int passes) {
    if (frames == total_ && passes == totalPasses_) return;
    total_ = frames;
    totalPasses_ = passes;
    refresh();
}

void PlayerPanel::setMinutes(bool on) {
    if (on == minutes_) return;
    minutes_ = on;
    refresh();
}

// Every widget starts hidden: setActive(true) shows them and reads the state.
PlayerPanel::PlayerPanel(PlayerHost& main, bool view) : m_(main), view_(view) {
    build();
    wire();
    for (gemui::Widget* w : widgets()) w->setVisible(false);
}

std::string PlayerPanel::nameText() const {
    return author_.visible() && !author_.text().empty() ? title_.text() + " " + author_.text() : title_.text();
}

void PlayerPanel::build() {
    // Play, Loop, Begin, Rewind, Fast Forward, the Piano Roll's icons and size; larger in the
    // Player view, with Next file at the right of Fast Forward.
    for (auto [b, icon, tip] : {std::tuple{&play_, &icons::kBigPlay.bitmap(), "Play"},
                                {&pause_, &icons::kBigPause.bitmap(), "Pause: the title held where it is; Pause or Play "
                                                                       "takes it up there"},
                                {&loop_, &icons::kBigLoop.bitmap(), "Loop"},
                                {&begin_, &icons::kBigStart.bitmap(), "Play from start"},
                                {&prev_, &icons::kBigPrev.bitmap(), "Rewind: back to the start of the tune"},
                                {&next_, &icons::kBigNext.bitmap(), "Forward 5 seconds"},
                                {&nextFile_, &nextFileIcon(), "Play the next file of the playlist"},
                                {&prevFile_, &prevFileIcon(), "Play the previous file of the playlist"}}) {
        iconButton(*b, *icon, tip);
        if (view_) {  // seven since Pause: narrower, the row as wide as the six were
            b->setPadding(10, 16);
            b->setMinWidth(56);
        }
    }
    for (gemui::Label* l : std::initializer_list<gemui::Label*>{&title_, &author_, &file_, &nextLine_}) {
        l->setAlign(gemui::Label::Align::Center);
        l->setRaw(true);  // the tune's tags and the file's name, never translated
    }
    if (view_) {
        // The title in the 8x16 font, the file's name in 8x8; the export's options in a frame of their own.
        title_.setPx(16);
        author_.setPx(16);
        extended_ = true;
        exportFs_.setLegend("EXPORT");
    } else {
        file_.setFace(gemui::Face::kSmall);
    }
    pos_.setAlign(gemui::Label::Align::Center);
    load_.setTip("Play another file (as File > Play...)");
    toStudio_.setTip(kToStudioTip);
    close_.setTip("Stop and close the player");
    subPrev_.setTip("Previous subsong (restarts the tune)");
    subNext_.setTip("Next subsong (restarts the tune)");
    // Speed and Pitch.
    speedSel_.setPopup(true);
    speedSel_.setTip("Speed of the playback: the tune faster or slower, or Custom from 25 to 400 % (100 % again with each tune loaded)");
    pitch_.setTip("Pitch with Speed: Fixed keeps the notes in tune, the tune's frames or rows coming faster or slower; "
                  "Follows changes the pitch with the speed, as a turntable");
    seek_.setRange(0, 1, 1);
    seek_.setTip("Position of the tune, in seconds: drag or click to move it");
    listPos_.setAlign(gemui::Label::Align::Right);
    listPos_.setTip("Position in the playlist");
    vol_.setRange(0, 100, 1);
    vol_.setTip("Volume of the playback heard (not of the export, nor of the oscilloscope and the spectrum)");
    mute_.setTip("Mute: the playback silent, its volume kept, the oscilloscope and the spectrum still shown (crossed: on; not the export)");
    mute_.setCheckLook(true);  // a check box after its label, as Compact (Indus, 19/11/2026 04:32)
    // The sliders' values typed: a click on the value, then the number and Enter.
    volv_.setUnit(" %");
    volv_.setMinChars(5);
    lengthv_.setWholeText(true);  // "3:00" typed again as it is
    lengthv_.setMinChars(5);
    fadev_.setUnit(" s");
    fadev_.setMinChars(4);
    // Export.
    export_.setTip("Export the tune as WAV, FLAC or MP3: shows the export options");
    // Format and Resolution as TOS 4's radio buttons (Indus, 24/12/2026 03:28, after the mock-ups): one choice
    // of each, as the Settings' tabs.
    for (size_t i = 0; i < fmt_.size(); ++i) {
        fmt_[i].setText(kFormatNames[i]);
        fmt_[i].setTip(kFormatTips[i]);
        fmt_[i].setRadioLook(true);
    }
    for (Button& b : res_) b.setRadioLook(true);
    // Rate and Loop from: GEM pop-up buttons (Indus, 04/11/2026 20:28-20:41).
    rateSel_.setPopup(true);
    rateSel_.setTip("Sample rate of the export");
    fromSel_.setPopup(true);
    fromSel_.setTip("With Loop, when listening and in the export: Start plays each pass again from the start of the "
                    "tune; Loop point lets the tune play its own loop (a YM's loop frame, an SNDH's routine going on, a "
                    "module's or a song's restart position)");
    normSel_.setPopup(true);
    normSel_.setTip(kNormalizeTip);
    exNormSel_.setPopup(true);
    exNormSel_.setTip("Normalize the files written: Off, as they play; Tags, a FLAC or an MP3 tagged with its ReplayGain "
                      "(the level players bring it to, -18 dB), the sound as it is, and Record all tags the album too; "
                      "Audio, the sound brought to the loudness target of Settings (the title rendered twice, measured "
                      "then written)");
    perTitleSel_.setPopup(true);
    perTitleSel_.setTip("With Loop, in the playlist: how many times each title plays through before the next one (its "
                        "first pass, then its loop); \u221e: the title loops until you go on. A title's own number in the "
                        "playlist's Loops column wins");
    // The A-B loop, in the window too.
    abSetA_.setTip("A-B loop: its start, at the position playing");
    abSetB_.setTip("A-B loop: its end, at the position playing; the tune goes back to A when it gets there");
    // On/Off of the A-B loop and of the tags as check boxes, Pitch a pop-up (Indus, 22/11/2026 18:08-18:11).
    abOff_.setTip("A-B loop: on while A is set; untick it to clear A and B");
    abOff_.setCheckLook(true);
    tags_.setCheckLook(true);
    heard_.setCheckLook(true);
    heard_.setTip("Raw: the export without Settings' Speaker nor the STE's Bass, Treble and Glide, the chip's output "
                  "flat (Off: as the Player plays it)");
    labHeard_.setTip(heard_.tip());
    pitch_.setPopup(true);
    abText_.setRaw(true);
    // Time or Loops (Indus, 06/12/2026 04:38-04:40): the seconds of the slider, or whole passes.
    loopsSel_.setPopup(true);
    // Two entries, the slider then the seconds or the loops (Indus, 07/12/2026 03:26).
    loopsSel_.setTip(kLoopsTip);
    length_.setRange(plugin::kPlayerMinSeconds, plugin::kOfflineMaxSeconds, plugin::kPlayerSecondsStep);
    length_.setTip("Length of the export with Loop on (or when the tune's length is unknown); without Loop, one pass "
                   "of the tune");
    fade_.setRange(0, plugin::kPlayerMaxFade, 1);
    fade_.setTip("Fade out over the last seconds of the export (0: none)");
    // Tags.
    tags_.setTip("Tags of a FLAC or an MP3: the title, the author and the genre (On: written)");
    genreSel_.setPopup(true);
    genreSel_.setTip("Genre written: Auto follows the file (Chip genre for a YM, an SNDH or a tracker song, Module "
                     "genre for a MOD, XM, S3M, OKT or an SNDH that plays samples); Chip or Module names it");
    for (gemui::TextField* f : {&chipGenre_, &moduleGenre_}) {
        f->setLeftAligned(true);
        f->setPx(12);  // the 8x8 font, as the instrument's name
    }
    chipGenre_.setTip("Genre of a chip tune (YM, SNDH, TTrak, maxYMiser, YM-Tracker, STYM2149): type it "
                      "(empty: none)");
    moduleGenre_.setTip("Genre of a module of samples (MOD, XM, S3M, OKT, an SNDH that plays samples): type it "
                        "(empty: none)");
    record_.setTip("Choose the file and export the tune");
}

// In the order they are painted: the export's frame before what it holds.
std::vector<gemui::Widget*> PlayerPanel::widgets() {
    std::vector<gemui::Widget*> all = {&title_,  &author_,    &file_,     &play_,      &pause_,     &loop_,     &begin_,   &prev_,
                                       &next_,   &labSub_,    &subPrev_,  &subv_,      &subNext_,  &pos_,     &seek_,
                                       &labSpeed_, &speedSel_, &labPitch_, &pitch_,
                                       &load_,   &close_,     &export_,   &exportFs_,  &labFormat_, &labRes_, &labRate_,
                                       &labLength_, &labFrom_, &labPerTitle_, &perTitleSel_, &labFade_, &kbps_,      &rateSel_,  &loopsSel_, &length_,  &lengthv_,
                                       &fromSel_, &fade_,     &fadev_,    &labTags_,   &tags_,     &labGenre_,
                                       &genreSel_, &labExNorm_, &exNormSel_, &labHeard_, &heard_, &labChip_, &chipGenre_, &labModule_, &moduleGenre_, &record_, &recordAll_,
                                       &nextFile_, &prevFile_, &nextLine_, &listPos_, &toStudio_, &labMute_, &mute_, &labNorm_, &normSel_, &labVol_, &vol_, &volv_,
                                       &abLab_, &abSetA_, &abSetB_, &abOff_, &abText_};
    for (gemui::Button& b : fmt_) all.push_back(&b);
    for (gemui::Button& b : res_) all.push_back(&b);
    return all;
}

void PlayerPanel::addTo(gemui::Widget& parent) {
    for (gemui::Widget* w : widgets()) parent.add(*w);
}

bool PlayerPanel::owns(const gemui::Widget* w) {
    const std::vector<gemui::Widget*> all = widgets();
    return std::find(all.begin(), all.end(), w) != all.end();
}

void PlayerPanel::stretchExport(double bottom) {
    const gemui::Box b = exportFs_.box();
    if (bottom > b.y + b.h) exportFs_.setBox({b.x, b.y, b.w, bottom - b.y});
}

bool PlayerPanel::listChoiceEnabled() const { return last_.loop && listPasses && listPasses() > 0; }

plugin::PlayerExportSettings PlayerPanel::exportSettings() const {
    plugin::PlayerExportSettings s = ex_;
    s.loop = last_.loop;
    // Playlist: the title's passes in the list; nothing to follow, Length's Loops.
    if (lengthFromList() && listPasses)
        if (const int n = listPasses(); n > 0) s.loops = std::min(n, plugin::kPlayerLoopsMax);
    // The Dither of the WAV exports (Export dialogue of the project), for a 16-bit WAV here too.
    s.dither = m_.host_.prefOn("wavDither", false);
    s.target = std::clamp(prefInt(m_.host_, "playerLoudness", plugin::kDefaultLoudnessTarget), -23, -11);
    // Settings > Speaker as heard: the Player view's playback only goes through it.
    s.speaker = s.asHeard && view_ ? speakerOf(m_.host_) : 0;
    if (s.normalize == plugin::PlayerNormalize::Tags && s.format == plugin::PlayerFormat::Wav)
        s.normalize = plugin::PlayerNormalize::Off;  // a WAV has no tags
    return s;
}

std::string PlayerPanel::exportName() const {
    // A project's file: its name line up to its format ("wings.xm  -  XM"); its tags, those its file told.
    const bool project = last_.project;
    const std::string file = project ? last_.file.substr(0, last_.file.find("  -  ")) : last_.file;
    return plugin::playerExportName(tagText(project ? last_.tags.title : last_.title),
                                    tagText(project ? last_.tags.author : last_.author), file, last_.subsong,
                                    last_.sndh ? last_.subsongs : 1);
}

// Any speed from 25 to 400 % (Indus, 05/11/2026 20:45), typed: nothing typed or anything but digits changes
// nothing, out of range is clamped.
void PlayerPanel::customSpeed() {
    gemui::Alert::Spec spec;
    spec.lines = {{"Speed of the playback in %"},
                  {"(" + std::to_string(plugin::kYmSpeedMin) + " to " + std::to_string(plugin::kYmSpeedMax) + "):"}};
    spec.promptButtons();
    spec.inputText = std::to_string(last_.speed);
    spec.inputChars = 10;
    spec.inputMax = 4;
    gemui::Alert::open(m_.playerDesk(), std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        std::string digits;
        for (const char ch : text)
            if (ch >= '0' && ch <= '9') digits += ch;
            else if (ch != ' ' && ch != '%') return;
        if (digits.empty()) return;
        const int s = digits.size() > 4 ? plugin::kYmSpeedMax
                                        : std::clamp(std::stoi(digits), plugin::kYmSpeedMin, plugin::kYmSpeedMax);
        m_.host_.setPreference(kSpeedVblPref, "0");
        m_.host_.ymSpeed(s, last_.follows);
        last_.speed = s;
        last_.speedCenti = s * 100;
        refresh();
    });
}

void PlayerPanel::setNormalize(int mode) {
    normalize_ = std::clamp(mode, 0, 2);
    m_.host_.setPreference(kNormalizePref, kNormalizeKeys[size_t(normalize_)]);
    normSel_.setText(kNormalizeNames[size_t(normalize_)]);
}

void PlayerPanel::setNormalizeTip(const std::string& now) {
    normSel_.setTip(now.empty() ? std::string(kNormalizeTip) : std::string(kNormalizeTip) + "\n" + now);
}

void PlayerPanel::setPerTitle(int passes) {
    perTitle_ = std::clamp(passes, 0, 8);
    m_.host_.setPreference(kPerTitlePref, std::to_string(perTitle_));
    perTitleSel_.setText(perTitleName(perTitle_));
}

void PlayerPanel::setRecordAll(bool enabled) {
    recordAll_.setEnabled(enabled);
    recordAll_.setTip(enabled ? "Record the playlist with these options: Playlist, a file for each subsong kept, into a "
                                "folder; Mix, the whole playlist in one file, as it plays; Folder, the files of a folder "
                                "and of its subfolders"
                              : "Add files to the playlist to export them all");
}

// ex_ from the preferences, each value checked against what the controls offer (an unknown one takes the default).
void PlayerPanel::loadExport() {
    const Host& h = m_.host_;
    plugin::PlayerExportSettings s;
    const std::string f = h.preference(kFormatPref, kFormatKeys[0]);
    for (size_t i = 0; i < kFormatKeys.size(); ++i)
        if (f == kFormatKeys[i]) s.format = plugin::PlayerFormat(i);
    const std::string w = h.preference(kWavPref, kWavKeys[0]);
    for (size_t i = 0; i < kWavKeys.size(); ++i)
        if (w == kWavKeys[i]) s.wav = ymio::WavFormat(i);
    s.flacBits = prefInt(h, kFlacPref, 16) == 24 ? 24 : 16;
    const int kbps = prefInt(h, kMp3Pref, 320);
    const auto& rates = ymio::Mp3Writer::kBitrates;
    s.mp3Kbps = std::find(rates.begin(), rates.end(), kbps) != rates.end() ? kbps : 320;
    const std::vector<uint32_t> offered = ratesFor(s.format);
    const auto rate = uint32_t(std::max(0, prefInt(h, kRatePref, 48000)));
    s.rate = std::find(offered.begin(), offered.end(), rate) != offered.end() ? rate : 48000;
    const int secs = prefInt(h, kSecondsPref, 180) / plugin::kPlayerSecondsStep * plugin::kPlayerSecondsStep;
    s.seconds = std::clamp(secs, plugin::kPlayerMinSeconds, int(plugin::kOfflineMaxSeconds));
    s.fromStart = h.preference(kLoopFromPref, "loop") == "start";
    fromList_ = h.prefOn(kLoopsListPref, false);
    s.loops = std::clamp(prefInt(h, kLoopsPref, 0), 0, plugin::kPlayerLoopsMax);
    loopCount_ = s.loops > 0 ? s.loops : std::clamp(prefInt(h, kLoopCountPref, 2), 1, plugin::kPlayerLoopsMax);
    s.fade = std::clamp(prefInt(h, kFadePref, 0), 0, plugin::kPlayerMaxFade);
    s.tags = h.prefOn(kTagsPref, true);
    s.asHeard = h.prefOn("playerAsHeard", true);
    const std::string g = h.preference(kGenrePref, kGenreKeys[0]);
    for (size_t i = 0; i < kGenreKeys.size(); ++i)
        if (g == kGenreKeys[i]) s.genre = plugin::PlayerGenre(i);
    s.chipGenre = cleanGenre(h.preference(kChipGenrePref, plugin::kChipGenre));
    s.moduleGenre = cleanGenre(h.preference(kModuleGenrePref, plugin::kModuleGenre));
    const std::string n = h.preference(kExportNormalizePref, kExportNormalizeKeys[0]);
    for (size_t i = 0; i < kExportNormalizeKeys.size(); ++i)
        if (n == kExportNormalizeKeys[i]) s.normalize = plugin::PlayerNormalize(i);
    ex_ = s;
}

void PlayerPanel::saveExport() {
    Host& h = m_.host_;
    h.setPreference(kFormatPref, kFormatKeys[size_t(ex_.format)]);
    h.setPreference(kWavPref, kWavKeys[size_t(ex_.wav)]);
    h.setPreference(kFlacPref, std::to_string(ex_.flacBits));
    h.setPreference(kMp3Pref, std::to_string(ex_.mp3Kbps));
    h.setPreference(kRatePref, std::to_string(ex_.rate));
    h.setPreference(kSecondsPref, std::to_string(int(std::lround(ex_.seconds))));
    h.setPreference(kLoopFromPref, ex_.fromStart ? "start" : "loop");
    h.setPreference(kLoopsPref, std::to_string(ex_.loops));
    h.setPreference(kLoopCountPref, std::to_string(loopCount_));
    h.setPreference(kLoopsListPref, fromList_ ? "1" : "0");
    h.setPreference(kFadePref, std::to_string(int(std::lround(ex_.fade))));
    h.setPreference(kTagsPref, ex_.tags ? "1" : "0");
    h.setPreference("playerAsHeard", ex_.asHeard ? "1" : "0");
    h.setPreference(kGenrePref, kGenreKeys[size_t(ex_.genre)]);
    h.setPreference(kChipGenrePref, ex_.chipGenre);
    h.setPreference(kModuleGenrePref, ex_.moduleGenre);
    h.setPreference(kExportNormalizePref, kExportNormalizeKeys[size_t(ex_.normalize)]);
}

void PlayerPanel::wire() {
    // The buttons change last_ at once, so that the panel answers before poll reads the host's state again.
    play_.onClick = [this] {
        const bool on = !last_.playing;
        if (onPlay) onPlay(on);
        m_.host_.ymPlay(on);
        // Stop, as the Song's: the title back to its start; Play after Pause takes it up where it was held.
        if (!on && !paused_) {
            m_.host_.ymSeek(0);
            last_.position = 0;
        }
        paused_ = false;
        last_.playing = on;
        refresh();
    };
    pause_.onClick = [this] {
        // Mini's Play/Pause (Indus, 25/12/2026 18:05): stopped, the title plays again from its start.
        if (mini_ && last_.loaded && !last_.playing && !paused_) return play_.onClick();
        pause();
    };
    mute_.onClick = [this] {
        mute_.setOn(!mute_.on());
        applyVolume();
    };
    vol_.onChange = [this](double v) {
        m_.host_.setPreference(kVolumePref, std::to_string(int(std::lround(v))));
        volv_.setText(std::to_string(int(std::lround(v))) + " %");
        applyVolume();
    };
    volv_.onCommit = [this](const std::string& t) { return typedInto(vol_, t); };
    loop_.onClick = [this] {
        const bool on = !last_.loop;
        m_.host_.setPreference(kLoopPref, on ? "1" : "0");
        m_.host_.ymLoop(on);
        last_.loop = on;
        refresh();
    };
    begin_.onClick = [this] {
        if (onBegin && onBegin()) return;  // with the playlist's fade
        m_.host_.ymRewind();
        last_.playing = true;
        last_.position = 0;
        refresh();
    };
    next_.onClick = [this] { skip(1); };  // 5 seconds or the next Song entry (skip)
    // Rewind (Indus, 06/11/2026 08:34): a click back to the start of the tune, as Begin; a double click, the previous
    // file of the playlist (the Player view).
    prev_.onClick = [this] {
        if (onBegin && onBegin()) return;  // with the playlist's fade
        m_.host_.ymRewind();
        last_.playing = true;
        last_.position = 0;
        refresh();
    };
    prev_.onDoubleClick = [this] {
        if (onPrevFile) onPrevFile();
    };
    // The slider: while held, the position shown is where it is; let go, the tune goes there.
    seek_.onGestureStart = [this] { held_ = true; };
    seek_.onChange = [this](double v) {
        pos_.setText(shownPosition(uint32_t(v * std::max(last_.rate, 1))));
    };
    seek_.onGestureEnd = [this] {
        held_ = false;
        const uint32_t frame = uint32_t(seek_.value() * std::max(last_.rate, 1));
        if (onSeek) onSeek(frame);
        m_.host_.ymSeek(frame);
        last_.position = frame;
        refresh();
    };
    // Load: the dialogue of File > Play...; the file chosen replaces the tune, the window staying open.
    load_.onClick = [this] { m_.playFile(); };
    toStudio_.onClick = [this] { m_.importPlayed(); };
    nextFile_.onClick = [this] {
        if (onNextFile) onNextFile();
    };
    prevFile_.onClick = [this] {
        if (onPrevFile) onPrevFile();
    };
    close_.onClick = [this] {
        if (onClose) onClose();
    };
    auto step = [this](int d) {
        const int s = std::clamp(last_.subsong + d, 1, std::max(1, last_.subsongs));
        if (s == last_.subsong) return;
        m_.host_.ymSubsong(s);
        last_.subsong = s;
        last_.position = 0;
        refresh();
    };
    subPrev_.onClick = [step] { step(-1); };
    subNext_.onClick = [step] { step(1); };
    // Speed: the speeds, the one playing checked; under a rule, Custom, checked with a speed of its
    // own. The Player view: above them and a rule, the VBL frequencies of the ST (Indus, 06/11/2026 08:43),
    // Settings > VBL frequency at 100 %, the one checked while the button shows it.
    speedSel_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        int checked = -1, plain = 0;  // the entry checked among the plain ones, the rules not counted
        auto add = [&](gemui::MenuItem m, bool on) {
            if (on) checked = plain;
            ++plain;
            items.push_back(std::move(m));
        };
        auto rule = [&] {
            gemui::MenuItem sep;
            sep.separator = true;
            items.push_back(std::move(sep));
        };
        const int now = speedVbl();
        const bool vbl = now >= 0;
        if (view_) {
            for (int i = 0; i < int(kVblMenu.size()); ++i) {
                gemui::MenuItem m;
                m.label = kVblMenu[size_t(i)];
                m.pick = [this, i] {
                    const int c = kVblCenti[size_t(i)];
                    m_.host_.setPreference(kSpeedVblPref, "1");
                    m_.host_.ymSpeedCenti(c, last_.follows);
                    last_.speed = (c + 50) / 100;
                    last_.speedCenti = c;
                    refresh();
                };
                add(std::move(m), i == now);
            }
            rule();
        }
        bool listed = false;
        for (const int s : plugin::kYmSpeeds) {
            gemui::MenuItem m;
            m.label = std::to_string(s) + " %";
            m.pick = [this, s] {
                m_.host_.setPreference(kSpeedVblPref, "0");
                m_.host_.ymSpeed(s, last_.follows);
                last_.speed = s;
                last_.speedCenti = s * 100;
                refresh();
            };
            const bool on = last_.speedCenti == s * 100;
            listed = listed || on;
            add(std::move(m), !vbl && on);
        }
        rule();
        const bool custom = !listed && !vbl;
        gemui::MenuItem c;
        c.label = custom ? "Custom " + std::to_string(last_.speed) + " %..." : std::string("Custom...");
        c.pick = [this] { customSpeed(); };
        add(std::move(c), custom);
        m_.popup(speedSel_, std::move(items), checked);
    };
    // Pitch: a GEM pop-up of its two choices (Indus, 22/11/2026 18:08).
    pitch_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        for (const bool follows : {false, true}) {
            gemui::MenuItem m;
            m.label = follows ? "Follows" : "Fixed";
            m.pick = [this, follows] {
                m_.host_.setPreference(kPitchPref, follows ? "follows" : "fixed");
                m_.host_.ymSpeedCenti(last_.speedCenti, follows);
                last_.follows = follows;
                refresh();
            };
            items.push_back(std::move(m));
        }
        m_.popup(pitch_, std::move(items), last_.follows ? 1 : 0);
    };

    // Export: the button shows or hides the options; each change is kept in the settings.
    export_.onClick = [this] {
        if (view_) return;  // always shown in the view
        extended_ = !extended_;
        refresh();
    };
    auto changed = [this] {
        saveExport();
        refresh();
    };
    for (size_t i = 0; i < fmt_.size(); ++i)
        fmt_[i].onClick = [this, i, changed] {
            ex_.format = plugin::PlayerFormat(i);
            // An MP3 at 44.1 or 48 kHz.
            if (ex_.format == plugin::PlayerFormat::Mp3) ex_.rate = ex_.rate <= 46050 ? 44100 : 48000;
            changed();
        };
    for (size_t i = 0; i < res_.size(); ++i)
        res_[i].onClick = [this, i, changed] {
            switch (ex_.format) {
            case plugin::PlayerFormat::Wav: ex_.wav = ymio::WavFormat(i); break;
            case plugin::PlayerFormat::Flac: ex_.flacBits = i == 1 ? 24 : 16; break;
            case plugin::PlayerFormat::Mp3: ex_.mp3Kbps = ymio::Mp3Writer::kBitrates[i]; break;
            }
            changed();
        };
    // The rates the format offers, the one chosen checked.
    rateSel_.onClick = [this, changed] {
        const std::vector<uint32_t> rates = ratesFor(ex_.format);
        std::vector<gemui::MenuItem> items;
        int checked = -1;
        for (const uint32_t r : rates) {
            gemui::MenuItem m;
            m.label = kHzText(r);
            m.pick = [this, r, changed] {
                ex_.rate = r;
                changed();
            };
            if (r == ex_.rate) checked = int(items.size());
            items.push_back(std::move(m));
        }
        m_.popup(rateSel_, std::move(items), checked);
    };
    length_.onChange = [this](double v) {
        if (lengthFromList()) return;  // Playlist: the slider shows the title's passes
        if (ex_.loops > 0 && loopsSel_.enabled()) {  // Loops: the slider counts them
            ex_.loops = loopCount_ = std::clamp(int(std::lround(v)), 1, plugin::kPlayerLoopsMax);
            lengthv_.setText(std::to_string(ex_.loops));
            return;
        }
        ex_.seconds = v;
        lengthv_.setText(minutes(v));
    };
    length_.onGestureEnd = changed;
    fade_.onChange = [this](double v) {
        ex_.fade = v;
        fadev_.setText(std::to_string(int(v)) + " s");  // 0 s: none (Indus, 05/11/2026 16:28)
    };
    fade_.onGestureEnd = changed;
    lengthv_.onCommit = [this, changed](const std::string& t) {
        if (!(ex_.loops > 0 && loopsSel_.enabled() ? typedInto(length_, t) : typedSeconds(length_, t))) return false;
        changed();
        return true;
    };
    fadev_.onCommit = [this, changed](const std::string& t) {
        if (!typedInto(fade_, t)) return false;
        changed();
        return true;
    };
    // Normalize.
    normSel_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        for (size_t i = 0; i < kNormalizeNames.size(); ++i) {
            gemui::MenuItem m;
            m.label = kNormalizeNames[i];
            m.pick = [this, i] { setNormalize(int(i)); };
            items.push_back(std::move(m));
        }
        m_.popup(normSel_, std::move(items), normalize_);
    };
    exNormSel_.onClick = [this, changed] {
        std::vector<gemui::MenuItem> items;
        for (size_t i = 0; i < kExportNormalizeNames.size(); ++i) {
            gemui::MenuItem m;
            m.label = kExportNormalizeNames[i];
            m.disabled = i == 1 && ex_.format == plugin::PlayerFormat::Wav;  // a WAV has no tags
            if (m.disabled) m.why = "A WAV has no tags: FLAC or MP3";
            m.pick = [this, i, changed] {
                ex_.normalize = plugin::PlayerNormalize(i);
                changed();
            };
            items.push_back(std::move(m));
        }
        m_.popup(exNormSel_, std::move(items), int(ex_.normalize));
    };
    perTitleSel_.onClick = [this] {
        std::vector<gemui::MenuItem> items;
        int at = 0;
        for (const int n : kPerTitleChoices) {
            if (n == perTitle_) at = int(items.size());
            gemui::MenuItem m;
            m.label = perTitleName(n);
            m.pick = [this, n] { setPerTitle(n); };
            items.push_back(std::move(m));
        }
        m_.popup(perTitleSel_, std::move(items), at);
    };
    fromSel_.onClick = [this, changed] {
        std::vector<gemui::MenuItem> items;
        for (const bool start : {true, false}) {
            gemui::MenuItem m;
            m.label = start ? "Start" : "Loop point";
            m.pick = [this, start, changed] {
                ex_.fromStart = start;
                changed();
            };
            items.push_back(std::move(m));
        }
        m_.popup(fromSel_, std::move(items), ex_.fromStart ? 0 : 1);
    };
    loopsSel_.onClick = [this, changed] {
        std::vector<gemui::MenuItem> items;
        for (int k = 0; k < 3; ++k) {
            gemui::MenuItem m;
            m.label = k == 0 ? "Time" : k == 1 ? "Loops" : "Playlist";
            m.disabled = k == 2 && !listChoiceEnabled();  // nothing to follow
            m.pick = [this, k, changed] {
                ex_.loops = k > 0 ? loopCount_ : 0;
                fromList_ = k == 2;
                changed();
            };
            items.push_back(std::move(m));
        }
        m_.popup(loopsSel_, std::move(items), lengthFromList() ? 2 : ex_.loops > 0 ? 1 : 0);
    };
    // Tags: On/Off, the genre, the genres typed (kept at each character).
    tags_.onClick = [this, changed] {
        ex_.tags = !ex_.tags;
        changed();
    };
    heard_.onClick = [this, changed] {
        ex_.asHeard = !ex_.asHeard;
        changed();
    };
    genreSel_.onClick = [this, changed] {
        std::vector<gemui::MenuItem> items;
        for (size_t i = 0; i < kGenreNames.size(); ++i) {
            gemui::MenuItem m;
            m.label = kGenreNames[i];
            m.pick = [this, i, changed] {
                ex_.genre = plugin::PlayerGenre(i);
                changed();
            };
            items.push_back(std::move(m));
        }
        m_.popup(genreSel_, std::move(items), int(ex_.genre));
    };
    for (auto [field, genre] : {std::pair{&chipGenre_, &ex_.chipGenre}, {&moduleGenre_, &ex_.moduleGenre}})
        field->onChange = [this, field, genre] {
            const std::string t = cleanGenre(field->text());
            if (t != field->text()) field->setText(t);
            *genre = t;
            saveExport();
        };
    record_.onClick = [this] { m_.exportPlayer(exportSettings(), exportName()); };
    abSetA_.onClick = [this] { setLoopA(); };
    abSetB_.onClick = [this] { setLoopB(); };
    abOff_.onClick = [this] { clearAb(); };
    recordAll_.onClick = [this] {
        if (onRecordAll) onRecordAll();
    };
}

void PlayerPanel::setActive(bool on) {
    layoutKey_.clear();  // placed again when shown
    if (!on) {
        if (!active_) return;
        active_ = false;
        for (gemui::Widget* w : widgets()) w->setVisible(false);
        if (view_) applyVolume();  // the player at full volume out of the view
        return;
    }
    if (!active_) {
        active_ = true;
        for (gemui::Widget* w : widgets()) w->setVisible(true);
    }
    // Loop and the export's options as the settings keep them, and the player's state (again after a load).
    m_.host_.ymLoop(m_.host_.prefOn(kLoopPref, false));
    loadExport();
    // Pitch as the settings keep it, the speed as it plays.
    {
        const Host::YmPlayer now = m_.host_.ymPlayer();
        const bool follows = m_.host_.preference(kPitchPref, "fixed") == "follows";
        if (follows != now.follows) m_.host_.ymSpeedCenti(now.speedCenti, follows);
    }
    last_ = m_.host_.ymPlayer();
    close_.setVisible(!view_);
    export_.setVisible(!view_);
    nextFile_.setVisible(view_);
    prevFile_.setVisible(false);  // Mini's
    nextLine_.setVisible(false);
    listPos_.setVisible(false);
    toStudio_.setVisible(view_ && m_.hasStudio());
    labPerTitle_.setVisible(view_);  // the playlist's
    perTitleSel_.setVisible(view_);
    perTitle_ = std::clamp(prefInt(m_.host_, kPerTitlePref, 0), 0, 8);
    {
        const std::string n = m_.host_.preference(kNormalizePref, kNormalizeKeys[0]);
        for (size_t i = 0; i < kNormalizeKeys.size(); ++i)
            if (n == kNormalizeKeys[i]) normalize_ = int(i);
        normSel_.setText(kNormalizeNames[size_t(normalize_)]);
    }
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labMute_, &mute_, &labNorm_, &normSel_, &labVol_,
                                                                  &vol_, &volv_})
        w->setVisible(view_);
    const int volume = std::clamp(std::atoi(m_.host_.preference(kVolumePref, "100").c_str()), 0, 100);
    vol_.setValue(volume);
    if (!volv_.editing()) volv_.setText(std::to_string(volume) + " %");
    applyVolume();
    refresh();
}

bool PlayerPanel::poll() {
    if (!active_) return false;
    // Settings > Speaker and VBL frequency; a VBL frequency changed there shown at once by Speed when
    // it shows one.
    bool shown = false;
    if (view_ && (speakerOf(m_.host_) != speakerSent_ || vblReplayOf(m_.host_) != vblSent_)) {
        applyVolume();
        refresh();
        shown = true;
    }
    Host::YmPlayer y = m_.host_.ymPlayer();
    loopTicks(y);
    if (abText_.text() != abText()) abText_.setText(abText());
    // Position compared to 8 frames, as the prototype sent it (its ymstate message): it advances in steps of 8, so the
    // panel is not refreshed at every frame. The registers change at every frame and are not shown here: left out of
    // the comparison.
    y.position &= ~7u;
    y.regs = {};
    if (y == last_) return shown;
    // Pause: forgotten once the title plays again, or when another plays or nothing is loaded.
    if (paused_ && (y.playing || !y.loaded || y.subsong != last_.subsong || y.name != last_.name)) paused_ = false;
    last_ = y;
    refresh();
    return true;
}

// The A-B loop and Loop from Start, at each tick on the position not rounded: B passed, back to A;
// with Loop and Start, the end of a pass of known length passed, back to the start. A loop of another file forgotten.
void PlayerPanel::loopTicks(const Host::YmPlayer& y) {
    // The file and its subsong: another subsong is another tune (80).
    const std::string played = m_.host_.session().playFile + "\t" + std::to_string(y.subsong);
    if (played != lastFile_) {
        lastFile_ = played;
        if (played != abFile_ && abA_ >= 0) clearAb();
    }
    if (abA_ >= 0 && abB_ > abA_ && y.playing && int64_t(y.position) >= abB_) {
        m_.host_.ymSeek(uint32_t(abA_));
        return;
    }
    if (wrapped_) {  // the seek sent: wait until the position shows it
        if (y.position < y.frames || !y.playing) wrapped_ = false;
        return;
    }
    if (ex_.fromStart && y.loop && y.playing && y.frames > 0 && y.position >= y.frames) {
        m_.host_.ymSeek(0);
        wrapped_ = true;
    }
}

void PlayerPanel::setLoopA() {
    const Host::YmPlayer y = m_.host_.ymPlayer();
    if (!y.loaded) return;
    abA_ = y.position;
    abFile_ = m_.host_.session().playFile + "\t" + std::to_string(y.subsong);
    if (abB_ >= 0 && abB_ <= abA_) abB_ = -1;
    showAb();
}

void PlayerPanel::setLoopB() {
    const Host::YmPlayer y = m_.host_.ymPlayer();
    if (!y.loaded) return;
    if (abA_ < 0) abA_ = 0;
    abFile_ = m_.host_.session().playFile + "\t" + std::to_string(y.subsong);
    abB_ = y.position;
    if (abB_ <= abA_) std::swap(abA_, abB_);
    if (abB_ == abA_) abB_ = -1;
    showAb();
}

void PlayerPanel::clearAb() {
    abA_ = abB_ = -1;
    showAb();
}

std::string PlayerPanel::abText() const {
    if (abA_ < 0) return "";
    const double rate = double(std::max(m_.host_.ymPlayer().rate, 1));
    std::string t = pluginui::lengthText(double(abA_) / rate, minutes_) + " -";
    if (abB_ >= 0) t += " " + pluginui::lengthText(double(abB_) / rate, minutes_);
    return t;
}

void PlayerPanel::showAb() {
    abText_.setText(abText());
    abSetB_.setOn(abB_ >= 0);
    abSetA_.setOn(abA_ >= 0);
    abOff_.setEnabled(abA_ >= 0);
    abOff_.setOn(abA_ >= 0);
}

void PlayerPanel::refresh() {
    if (!active_) return;
    const double contentW = contentW_;
    // The title and author (8x8, centred), on two lines when they do not fit on one; without tags, the file's name, and
    // under it, in 6x6, the file's name or else the name line (a project's).
    // A tune of several subsongs: "<Title> #<subsong> - <Author>" (Indus, 07/11/2026 11:24); the file's name
    // with the number when it has no title.
    const std::string number = tune() && last_.subsongs > 1 ? " #" + std::to_string(last_.subsong) : std::string();
    const std::string author = collapsed(last_.author);
    std::string title = collapsed(last_.title);
    const bool tags = !title.empty() || !author.empty();
    if (!title.empty()) title += number;
    std::string line = title.empty() ? author + number : author.empty() ? title : title + " - " + author;
    const bool two = tags && !title.empty() && !author.empty() &&
                     gemui::Font::width(line, title_.px(), 0, gemui::Face::kSystem) > contentW;
    if (!tags) line = (last_.file.empty() ? collapsed(last_.name) : last_.file) + number;
    title_.setText(fitted(two ? title : line, contentW, title_.px(), gemui::Face::kSystem));
    author_.setText(two ? fitted(author, contentW, author_.px(), gemui::Face::kSystem) : std::string());
    author_.setVisible(two);
    // Under a file's name, the rest of the name line (its format: "YM3!", "SNDH").
    std::string under = last_.file;
    if (!tags) {
        under = collapsed(last_.name);
        const std::string head = collapsed(last_.file + "  -  ");
        under = under.compare(0, head.size(), head) == 0 ? under.substr(head.size()) : std::string();
    }
    file_.setText(fitted(under == line ? std::string() : under, contentW, file_.px(),
                         view_ ? gemui::Face::kSystem : gemui::Face::kSmall));
    // Stop during playback, never pressed (Indus, 26/12/2026 11:39): the icon says it all.
    play_.setOn(false);
    play_.setIcon(last_.playing ? &icons::kBigStop.bitmap() : &icons::kBigPlay.bitmap());
    // The view: the tune alone, the playlist having its own Play.
    play_.setTip(last_.playing ? "Stop: the title back to its start"
                 : paused_    ? "Play: the title taken up where Pause held it"
                 : view_      ? "Play this tune alone (the Play of PLAYLIST plays the list)"
                              : "Play");
    // Mini (Indus, 25/12/2026 18:05): one Play/Pause button, Pause while the title plays, Play otherwise.
    if (mini_) {
        pause_.setOn(false);
        pause_.setIcon(last_.playing ? &icons::kBigPause.bitmap() : &icons::kBigPlay.bitmap());
        pause_.setTip(last_.playing ? "Pause: the title held where it is; Play takes it up there"
                      : paused_     ? "Play: the title taken up where Pause held it"
                                    : "Play: the title from its start");
    } else {
        pause_.setOn(paused_);
        pause_.setIcon(&icons::kBigPause.bitmap());
        pause_.setTip("Pause: the title held where it is; Pause or Play takes it up there");
    }
    loop_.setOn(last_.loop);
    // A tune: 5 seconds back or forward; a project: the entries of a Song, the last without a next one. Nothing
    // loaded (the Player view before a file): greyed but Loop.
    const bool t = tune(), loaded = last_.loaded;
    play_.setEnabled(loaded);
    pause_.setEnabled(loaded && (mini_ || last_.playing || paused_));
    if (toStudio_.visible()) toStudio_.setEnabled(m_.playedImportable(last_));  // no copy (OP2)
    begin_.setEnabled(loaded);
    prev_.setEnabled(loaded);
    next_.setEnabled(loaded && (t ? last_.frames == 0 || last_.position + 1 < last_.frames || last_.loop
                                  : last_.entries > 1 && last_.entry < last_.entries - 1));
    prev_.setTip(view_ ? "Rewind: back to the start of the tune; double click: the previous file of the playlist"
                       : "Rewind: back to the start of the tune");
    next_.setTip(t ? "Forward 5 seconds" : "Next song entry");
    if (!held_) pos_.setText(loaded ? shownPosition(last_.position) + passText() : std::string("-"));
    {
        // The length with the passes in the tooltip too.
        // English, translated by the catalogue's "{1} one pass, {2} with its {3} passes", line by line.
        std::string tip = last_.sndh ? kHintSndh : kHintYm;
        if (total_ > 0 && last_.frames > 0) {
            const double r = double(std::max(last_.rate, 1));
            tip += "\n" + pluginui::lengthText(double(last_.frames) / r, minutes_) + " one pass, " +
                   pluginui::lengthText(double(total_) / r, minutes_) + " with its " + std::to_string(totalPasses_) +
                   " passes";
        }
        if (pos_.onClick) tip += "\nClick: another pass of the title, at the same place";
        if (tip != pos_.tip()) pos_.setTip(tip);
    }
    // The slider in seconds of one pass; greyed when the length is unknown (an SNDH without one, a project not yet
    // measured). A project played as a Song moves by it too, to the second (Indus, 24/12/2026 09:01);
    // its current pattern alone does not.
    const int rate = std::max(last_.rate, 1);
    const bool known = last_.loaded && last_.frames > 0;
    seek_.setEnabled(known && (t || last_.entries > 0));
    seek_.setRange(0, known ? std::max(1.0, std::floor(double(last_.frames - 1) / rate)) : 1, 1);
    if (!held_) seek_.setValue(known ? std::floor(double(last_.position) / rate) : 0);
    const bool subs = last_.sndh && last_.subsongs > 1;
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{&labSub_, &subPrev_, &subv_, &subNext_})
        w->setVisible(subs);
    // Mini: the row always there, greyed for a title of one subsong.
    labSub_.setDim(!subs);
    subv_.setDim(!subs);
    subv_.setText(std::to_string(std::max(1, last_.subsong)) + "/" + std::to_string(std::max(1, last_.subsongs)));
    subPrev_.setEnabled(last_.subsong > 1);
    subNext_.setEnabled(last_.subsong < last_.subsongs);
    const int vblSpeed = speedVbl();
    speedSel_.setText(vblSpeed >= 0 ? std::string(kVblButton[size_t(vblSpeed)]) : std::to_string(last_.speed) + " %");
    speedSel_.setEnabled(loaded);
    pitch_.setText(last_.follows ? "Follows" : "Fixed");
    // Loop from the start or the loop point (under the transport): a tune or a project of
    // known length, with Loop.
    fromSel_.setEnabled(last_.loop && last_.frames > 0);
    fromSel_.setText(ex_.fromStart ? "Start" : "Loop point");
    labFrom_.setDim(!fromSel_.enabled());
    // Per title: greyed without Loop (Indus, 18/12/2026 13:58).
    perTitleSel_.setEnabled(last_.loop);
    perTitleSel_.setText(perTitleName(perTitle_));
    labPerTitle_.setDim(!last_.loop);
    showAb();
    refreshExport();
    if (mini_) hideForMini();
    // Placed again when what is shown changes its rows or their widths, not at each step of the position.
    std::string key = std::string(mini_ ? "m" : "") + (nextLine_.text().empty() ? "" : "n") + listPos_.text() + title_.text() + '\n' + author_.text() + '\n' + file_.text() + '\n' + subv_.text() + '\n' +
                      labRes_.text();
    for (const gemui::Widget* w : std::initializer_list<const gemui::Widget*>{&author_, &labSub_, &exportFs_, &kbps_})
        key += w->visible() ? '1' : '0';
    for (const gemui::Button& b : res_) key += b.visible() ? b.text() : std::string("-");
    if (key == layoutKey_) return;
    layoutKey_ = std::move(key);
    if (onLayout) onLayout();
}

void PlayerPanel::refreshExport() {
    export_.setOn(extended_);
    for (gemui::Widget* w : std::initializer_list<gemui::Widget*>{
             &exportFs_, &labFormat_, &labRes_, &labRate_, &labLength_, &labFade_, &rateSel_, &loopsSel_, &length_,
             &lengthv_, &fade_, &fadev_, &labTags_, &tags_, &labGenre_, &genreSel_, &labExNorm_, &exNormSel_,
             &labHeard_, &heard_, &labChip_, &chipGenre_,
             &labModule_, &moduleGenre_, &record_, &fmt_[0], &fmt_[1], &fmt_[2]})
        w->setVisible(extended_);
    recordAll_.setVisible(extended_ && view_);
    if (!extended_) {
        for (gemui::Button& b : res_) b.setVisible(false);
        kbps_.setVisible(false);
        return;
    }
    for (size_t i = 0; i < fmt_.size(); ++i) fmt_[i].setOn(size_t(ex_.format) == i);
    // Resolution of a WAV or a FLAC, bitrate of an MP3.
    const bool mp3 = ex_.format == plugin::PlayerFormat::Mp3;
    labRes_.setText(mp3 ? "Bitrate" : "Resolution");
    kbps_.setVisible(mp3);
    const size_t count = ex_.format == plugin::PlayerFormat::Wav ? 3 : ex_.format == plugin::PlayerFormat::Flac ? 2 : 4;
    for (size_t i = 0; i < res_.size(); ++i) {
        gemui::Button& b = res_[i];
        b.setVisible(i < count);
        if (i >= count) continue;
        b.setText(mp3 ? std::to_string(ymio::Mp3Writer::kBitrates[i]) : std::string(kBitNames[i]));
        b.setTip(mp3 ? "Constant bitrate of the MP3, in kbit/s" : "Resolution of the samples");
        const bool on = ex_.format == plugin::PlayerFormat::Wav    ? size_t(ex_.wav) == i
                        : ex_.format == plugin::PlayerFormat::Flac ? (ex_.flacBits == 24) == (i == 1)
                                                                   : ymio::Mp3Writer::kBitrates[i] == ex_.mp3Kbps;
        b.setOn(on);
    }
    rateSel_.setText(kHzText(ex_.rate));
    // The length chosen applies with Loop, or to a tune of unknown length; otherwise one pass (shown when known).
    const bool own = last_.loop || (tune() && last_.frames == 0);
    // Loops with Loop; a tune of unknown length plays the slider's seconds.
    const bool unknown = tune() && last_.frames == 0;
    loopsSel_.setEnabled(last_.loop && !unknown);
    loopsSel_.setText(ex_.loops > 0 && !unknown ? (fromList_ ? "Playlist" : "Loops") : "Time");
    const bool passes = last_.loop && !unknown && ex_.loops > 0;
    // Playlist: the passes of the title in the list, the slider showing them, greyed; nothing to follow: Loops.
    const int listed = passes && fromList_ && listPasses ? listPasses() : 0;
    const int shownLoops = listed > 0 ? listed : ex_.loops;
    // Loops: the slider counts the passes, 1 to 8; Time: the seconds.
    if (ex_.loops > 0 && !unknown) {
        length_.setRange(1, plugin::kPlayerLoopsMax, 1);
        length_.setValue(shownLoops);
    } else {
        length_.setRange(plugin::kPlayerMinSeconds, plugin::kOfflineMaxSeconds, plugin::kPlayerSecondsStep);
        length_.setValue(ex_.seconds);
    }
    const bool followed = passes && fromList_;  // Playlist: the list chooses
    length_.setEnabled(own && !followed);
    const int rate = std::max(last_.rate, 1);
    lengthv_.setEditable(own && !followed);  // the seconds, or the loops
    lengthv_.setDim(!own || followed);       // greyed with the slider and its label
    labLength_.setDim(!own);
    // A tune whose tags give no length is measured (Indus, 18/12/2026 13:27, « calculer la durée réelle du
    // morceau à l'export et l'afficher dans l'infobulle »): "..." meanwhile, then its length, in the tooltip too.
    const bool measuring = tune() && last_.measure == 1 && !last_.loop;
    if (!lengthv_.editing())
        lengthv_.setText(passes              ? std::to_string(shownLoops)
                         : measuring         ? std::string("...")
                         : own               ? minutes(ex_.seconds)
                         : last_.frames > 0 ? minutes(double(last_.frames) / rate)
                                            : std::string("-"));
    {
        // The tune's length as measured, added to the tooltips of Length and of Time / Loops.
        std::string note;
        if (tune() && last_.measure == 1) note = "The tune's length is being measured.";
        else if (tune() && last_.measure == 2 && last_.frames > 0)
            note = "The tune lasts " + minutes(double(last_.frames) / rate) + " (measured), its loop from " +
                   minutes(double(last_.loopFrame) / rate) + ".";
        else if (tune() && last_.measure == 3)
            note = "The tune has no loop in its first 10 minutes: its length is unknown, Time exports the slider's seconds.";
        if (note != lengthNote_) {  // set again only when it changes (review, O4)
            lengthNote_ = note;
            const std::string lengthTip = "Length of the export with Loop on (or when the tune's length is unknown); "
                                          "without Loop, one pass of the tune";
            const std::string loopsTip = kLoopsTip;
            length_.setTip(note.empty() ? lengthTip : lengthTip + "\n" + note);
            lengthv_.setTip(length_.tip());
            loopsSel_.setTip(note.empty() ? loopsTip : loopsTip + "\n" + note);
        }
    }
    fade_.setValue(ex_.fade);
    if (!fadev_.editing()) fadev_.setText(std::to_string(int(ex_.fade)) + " s");
    // Tags: a FLAC or an MP3; the genre and its fields with Tags on.
    const bool tagged = ex_.format != plugin::PlayerFormat::Wav;
    tags_.setEnabled(tagged);
    tags_.setOn(ex_.tags);
    tags_.setText(ex_.tags ? "On" : "Off");
    heard_.setOn(!ex_.asHeard);  // Raw
    heard_.setText(ex_.asHeard ? "Off" : "On");
    const bool genres = tagged && ex_.tags;
    genreSel_.setEnabled(genres);
    genreSel_.setText(kGenreNames[size_t(ex_.genre)]);
    for (auto [field, genre] : {std::pair{&chipGenre_, &ex_.chipGenre}, {&moduleGenre_, &ex_.moduleGenre}}) {
        if (field->text() != *genre) field->setText(*genre);
        field->setEnabled(genres);
    }
    labTags_.setDim(!tagged);
    for (gemui::Label* l : {&labGenre_, &labChip_, &labModule_}) l->setDim(!genres);
    // Normalize: Tags is Off for a WAV.
    const bool asTags = ex_.normalize == plugin::PlayerNormalize::Tags && !tagged;
    exNormSel_.setText(kExportNormalizeNames[size_t(asTags ? plugin::PlayerNormalize::Off : ex_.normalize)]);
    record_.setEnabled(last_.loaded);
}

// ------------------------------------------------------------------------------------------- layout

double PlayerPanel::layoutPlayer(double x, double y, double contentW) {
    auto btn = [](Button& b) { return FlexItem{&b, b.naturalWidth(), double(b.naturalHeight())}; };
    auto lab = [](gemui::Label& l) { return FlexItem{&l, l.naturalWidth(), 16}; };
    // A row of items centred in the content.
    auto centred = [&](std::vector<FlexItem> row, double ry, double gap) {
        double w = 0;
        for (const FlexItem& it : row) w += it.width + it.marginLeft;
        w += gap * double(row.size() - 1);
        return flexRow(x + std::floor((contentW - w) / 2), ry, w, row, gap, false);
    };

    // The title (8x8) and the file (6x6), one line each, centred in the content; 8x16 and 8x8 in the view.
    const double line = title_.px() + 2, fileLine = file_.px() + 2;
    title_.setBox({x, y, contentW, double(title_.px())});
    y += line;
    if (author_.visible()) {
        author_.setBox({x, y, contentW, double(author_.px())});
        y += line;
    }
    file_.setVisible(!file_.text().empty());
    if (file_.visible()) {
        file_.setBox({x, y, contentW, double(file_.px())});
        y += fileLine;
    }
    // In the view, the title the playlist plays next under the file, as in Mini (Indus, 25/12/2026 18:44);
    // its room kept when empty, the frame keeping its height as the line comes and goes.
    if (view_) {
        if (contentW != nextFitW_ && !nextRaw_.empty()) {  // fitted again to a width changed
            nextFitW_ = contentW;
            nextLine_.setText(fitted(nextRaw_, contentW, nextLine_.px(), gemui::Face::kSystem));
        }
        nextLine_.setVisible(!nextLine_.text().empty());
        if (nextLine_.visible()) nextLine_.setBox({x, y + 1, contentW, double(nextLine_.px())});
        y += nextLine_.px() + 2;
    }
    // The transport, centred, the icons close together as a toolbar.
    y += view_ ? 12 : 8;
    std::vector<FlexItem> tr = {btn(play_), btn(pause_), btn(loop_), btn(begin_), btn(prev_), btn(next_)};
    if (view_) tr.push_back(btn(nextFile_));
    for (size_t k = 1; k < tr.size(); ++k) tr[k].marginLeft = kIconGap - kGap;
    y += centred(tr, y, kGap);
    // Sub-tune of an SNDH (STYM2149), between the transport and the position.
    if (labSub_.visible()) {
        y += 8;
        y += centred({lab(labSub_), btn(subPrev_), lab(subv_), btn(subNext_)}, y, kGap);
    }
    // The position, centred, then the slider over the whole content.
    y += 8;
    pos_.setBox({x, y, contentW, 16});
    y += 16 + 6;
    seek_.setBox({x, y, contentW, 16});
    y += 16 + 10;
    // Speed and Pitch, their buttons as wide as their widest text so that nothing moves: the window, a row of
    // their own, centred; the view, on the row of Load, Speed at the left and Pitch at the right.
    double speedW = std::max(Button("100 %").naturalWidth(), Button("50 %").naturalWidth());
    if (view_)
        for (const char* t : kVblButton) speedW = std::max(speedW, Button(t).naturalWidth());
    const double pitchW = std::max(Button("Follows").naturalWidth(), Button("Fixed").naturalWidth());
    const double rowH = std::max(speedSel_.naturalHeight(), pitch_.naturalHeight());
    auto fixedBtn = [&](Button& b, double bw) { return FlexItem{&b, bw, double(rowH)}; };
    if (!view_) {
        y += centred({lab(labSpeed_), fixedBtn(speedSel_, speedW), lab(labPitch_), fixedBtn(pitch_, pitchW)}, y, kGap);
        y += 10;
    } else {
        const double ly = y + (rowH - 16) / 2;
        labSpeed_.setBox({x, ly, labSpeed_.naturalWidth(), 16});
        speedSel_.setBox({x + labSpeed_.naturalWidth() + kGap, y, speedW, rowH});
        pitch_.setBox({x + contentW - pitchW, y, pitchW, rowH});
        labPitch_.setBox({x + contentW - pitchW - kGap - labPitch_.naturalWidth(), ly, labPitch_.naturalWidth(), 16});
    }
    // Load at the left, Close in the middle, Export at the right; the view: Load alone, centred (Indus,
    // 05/11/2026 02:20).
    const double lx = view_ ? x + std::floor((contentW - load_.naturalWidth()) / 2) : x;
    load_.setBox({lx, y, load_.naturalWidth(), double(load_.naturalHeight())});
    close_.setBox({x + std::floor((contentW - close_.naturalWidth()) / 2), y, close_.naturalWidth(),
                   double(close_.naturalHeight())});
    export_.setBox({x + contentW - export_.naturalWidth(), y, export_.naturalWidth(), double(export_.naturalHeight())});
    y += std::max({load_.naturalHeight(), close_.naturalHeight(), export_.naturalHeight(), view_ ? int(rowH) : 0});
    // Loop from, then the A-B loop, from the left: the labels as wide as the wider, the buttons after them.
    const double labW = std::max(labFrom_.naturalWidth(), abLab_.naturalWidth()) + 8;
    const double fromW = std::max(Button("Start").naturalWidth(), Button("Loop point").naturalWidth());
    y += view_ ? 8 : 10;
    labFrom_.setBox({x, y + std::floor((rowH - 16) / 2), labW, 16});
    fromSel_.setBox({x + labW, y, fromW, rowH});
    // Per title at the right of the row, under Pitch.
    if (view_) {
        const double ptW = Button("Loop").naturalWidth();
        perTitleSel_.setBox({x + contentW - ptW, y, ptW, rowH});
        const double lw = labPerTitle_.naturalWidth();
        labPerTitle_.setBox({x + contentW - ptW - kGap - lw, y + std::floor((rowH - 16) / 2), lw, 16});
    }
    y += rowH + 6;
    // The view: To Studio at the right of the row of A-B loop (Indus, 27/11/2026 22:13; Loop from's before).
    const double tsW = toStudio_.naturalWidth();
    toStudio_.setBox({x + contentW - tsW, y, tsW, rowH});
    abLab_.setBox({x, y + std::floor((rowH - 16) / 2), labW, 16});
    double ax = x + labW;
    for (Button* b : {&abOff_, &abSetA_, &abSetB_}) {  // its check box first, the switch of the row
        b->setBox({ax, y, b->naturalWidth(), rowH});
        ax += b->naturalWidth() + 6;
    }
    const double textEnd = x + contentW - (view_ && m_.hasStudio() ? tsW + 6 : 0);  // the text stops before To Studio
    abText_.setBox({ax + 4, y + std::floor((rowH - 16) / 2), std::max(0.0, textEnd - ax - 4), 16});
    y += rowH;
    return y;
}

double PlayerPanel::layoutExport(double x, double y, double w) {
    // The view's frame holds its rows as the main window's frames do, 12 px from its edges.
    const double kFrameInset = view_ ? 12 : 6;
    constexpr double kTop = 26, kBottom = 10, kRowGap = 6, kLabelGap = 8, kButtonGap = 6;
    const double rowH = std::max(fmt_[0].naturalHeight(), rateSel_.naturalHeight());
    // The labels' column: as wide as the widest, "Resolution" and "Bitrate" both counted so that it never moves.
    double labW = 0;
    for (const char* t : {"Format", "Resolution", "Bitrate", "Rate", "Length", "Loop from", "Fade out", "Tags",
                          "Chip genre", "Module genre"})
        labW = std::max(labW, gemui::Label(t).naturalWidth());
    const double cx = x + kFrameInset + labW + kLabelGap, right = x + w - kFrameInset;
    double ry = y + kTop;
    auto label = [&](gemui::Label& l) { l.setBox({x + kFrameInset, ry + (rowH - 16) / 2, labW, 16}); };
    auto buttons = [&](std::initializer_list<Button*> row) {
        double bx = cx;
        for (Button* b : row) {
            if (!b->visible()) continue;
            b->setBox({bx, ry, b->naturalWidth(), rowH});
            bx += b->naturalWidth() + (b->radioLook() ? 16 : kButtonGap);  // 16 px between radio choices
        }
        return bx;
    };
    // A slider and its value, at the right of the row.
    auto slider = [&](gemui::Slider& s, gemui::ValueField& v) {
        const double vw = gemui::Label("60:00").naturalWidth();
        s.setBox({cx, ry + (rowH - 16) / 2, right - vw - kLabelGap - cx, 16});
        v.setBox({right - vw, ry + (rowH - 16) / 2, vw, 16});
    };
    label(labFormat_);
    buttons({&fmt_[0], &fmt_[1], &fmt_[2]});
    ry += rowH + kRowGap;
    label(labRes_);
    const double after = buttons({&res_[0], &res_[1], &res_[2], &res_[3]});
    kbps_.setBox({after + 2, ry + (rowH - 16) / 2, kbps_.naturalWidth(), 16});
    ry += rowH + kRowGap;
    // The pop-up buttons as wide as their widest choice, so that they do not move.
    const auto popupW = [](std::initializer_list<const char*> texts) {
        double pw = 0;
        for (const char* t : texts) {
            Button b{t};
            b.setPopup(true);
            pw = std::max(pw, b.naturalWidth());
        }
        return pw;
    };
    label(labRate_);
    rateSel_.setBox({cx, ry, popupW({"176.4 kHz", "192 kHz"}), rowH});
    {
        // Raw at the right of the row, its check box at the right edge as Normalize's pop-up below.
        const double hw = heard_.naturalWidth(), lw = labHeard_.naturalWidth();  // a check box
        heard_.setBox({right - hw, ry, hw, rowH});
        labHeard_.setBox({right - hw - kLabelGap - lw, ry + (rowH - 16) / 2, lw, 16});
    }
    ry += rowH + kRowGap;
    label(labLength_);
    {
        // Time or Loops before the slider.
        const double lw = popupW({"Time", "Loops", "Playlist"});
        loopsSel_.setBox({cx, ry, lw, rowH});
        const double vw = gemui::Label("60:00").naturalWidth(), sx = cx + lw + kLabelGap;
        length_.setBox({sx, ry + (rowH - 16) / 2, right - vw - kLabelGap - sx, 16});
        lengthv_.setBox({right - vw, ry + (rowH - 16) / 2, vw, 16});
    }
    ry += rowH + kRowGap;
    label(labFade_);
    slider(fade_, fadev_);
    ry += rowH + kRowGap;
    // Tags: its check box, then the genre; the two genres typed over the row.
    label(labTags_);
    const double tagsW = tags_.naturalWidth();  // a check box
    tags_.setBox({cx, ry, tagsW, rowH});
    const double gx = cx + tagsW + 2 * kLabelGap;
    labGenre_.setBox({gx, ry + (rowH - 16) / 2, labGenre_.naturalWidth(), 16});
    genreSel_.setBox({gx + labGenre_.naturalWidth() + kLabelGap, ry, popupW({"Auto", "Chip", "Module"}), rowH});
    {
        // Normalize at the right of the row; a row of its own where it would cover Genre's pop-up (the
        // Studio's YM/MOD PLAYER window, Indus, 23/12/2026 17:27).
        const double nw = popupW({"Off", "Tags", "Audio"}), lw = labExNorm_.naturalWidth();
        if (right - nw - kLabelGap - lw < genreSel_.bounds().right() + 2 * kLabelGap) {
            ry += rowH + kRowGap;
            label(labExNorm_);
            exNormSel_.setBox({cx, ry, nw, rowH});
        } else {
            exNormSel_.setBox({right - nw, ry, nw, rowH});
            labExNorm_.setBox({right - nw - kLabelGap - lw, ry + (rowH - 16) / 2, lw, 16});
        }
    }
    ry += rowH + kRowGap;
    const double fh = chipGenre_.naturalHeight();
    label(labChip_);
    chipGenre_.setBox({cx, ry + (rowH - fh) / 2, right - cx, fh});
    ry += rowH + kRowGap;
    label(labModule_);
    moduleGenre_.setBox({cx, ry + (rowH - fh) / 2, right - cx, fh});
    ry += rowH + kRowGap + 4;
    // Record, centred; in the view, with Record all at its right.
    const double recW = record_.naturalWidth(), allW = view_ ? recordAll_.naturalWidth() : 0;
    const double rowW = recW + (view_ ? kLabelGap + allW : 0);
    const double rx = x + std::floor((w - rowW) / 2);
    record_.setBox({rx, ry, recW, double(record_.naturalHeight())});
    if (view_) recordAll_.setBox({rx + recW + kLabelGap, ry, allW, double(recordAll_.naturalHeight())});
    ry += record_.naturalHeight();
    const double bottom = ry + kBottom;
    exportFs_.setBox({x, y, w, bottom - y});
    return bottom;
}

void PlayerPanel::stop() {
    if (!last_.loaded) return;
    m_.host_.ymPlay(false);
    m_.host_.ymSeek(0);
    paused_ = false;
    last_.playing = false;
    last_.position = 0;
    refresh();
}

bool PlayerPanel::pause() {
    if (!last_.loaded || (!last_.playing && !paused_)) return false;
    paused_ = last_.playing;  // held, or taken up
    m_.host_.ymPlay(!paused_);
    last_.playing = !paused_;
    refresh();
    return true;
}

bool PlayerPanel::press(std::string_view id) {
    gemui::Button* b = id == "Play" ? &play_ : id == "Pause" ? &pause_ : id == "Loop" ? &loop_ : id == "Begin" ? &begin_ : id == "Prev" ? &prev_
                     : id == "Next" ? &next_ : nullptr;
    if (!active_ || !b || !b->visible() || !b->enabled() || !b->onClick) return false;
    b->onClick();
    return true;
}

double PlayerPanel::layoutVolume(double x, double y, double w) {
    // Mute (its label, then its check box), Volume, its slider over the width left to the right edge, its
    // value; Compact is in Options > Compact view (Indus, 19/12/2026 18:10).
    const double bh = mute_.naturalHeight(), cw = -24.0;
    const double vw = gemui::Label("100 %").naturalWidth(), mw = mute_.naturalWidth(), lmw = labMute_.naturalWidth();
    const double cy = y + (bh - 16) / 2, right = x + w;
    labMute_.setBox({x, cy, lmw, 16});
    x += lmw + 6;
    mute_.setBox({x, y, mw, bh});
    x += mw + 24;  // a wider gap before Volume (Indus, 19/11/2026 04:41)
    if (view_) {
        // Normalize: its label, then its pop-up button as wide as Loudness, then the same gap.
        Button widest{"Loudness"};
        widest.setPopup(true);
        const double nl = labNorm_.naturalWidth(), nw = widest.naturalWidth(), nh = normSel_.naturalHeight();
        labNorm_.setBox({x, cy, nl, 16});
        normSel_.setBox({x + nl + 6, y + (bh - nh) / 2, nw, nh});
        x += nl + 6 + nw + 24;
    }
    const double lw = labVol_.naturalWidth();
    labVol_.setBox({x, cy, lw, 16});
    volv_.setBox({right - cw - 24 - vw, cy, vw, 16});
    vol_.setBox({x + lw + 8, cy, right - cw - 24 - vw - 8 - (x + lw + 8), 16});
    return y + bh;
}

std::optional<Rect> PlayerPanel::rectOf(std::string_view id) const {
    if (!active_) return std::nullopt;
    if (id == "Transport") return play_.bounds().unite((view_ ? nextFile_ : next_).bounds());  // the icons
    if (id == "Play") return play_.bounds();
    if (id == "Pause") return pause_.bounds();
    if (id == "Loop") return loop_.bounds();
    if (id == "Begin") return begin_.bounds();
    if (id == "Prev") return prev_.bounds();
    if (id == "Next") return next_.bounds();
    if (id == "NextFile" && view_) return nextFile_.bounds();
    if (id == "PrevFile" && mini_) return prevFile_.bounds();
    if (id == "NextLine" && view_) return nextLine_.visible() ? std::optional<Rect>(nextLine_.bounds()) : std::nullopt;
    if (id == "ListPos" && mini_) return listPos_.visible() ? std::optional<Rect>(listPos_.bounds()) : std::nullopt;
    if (id == "ToStudio" && toStudio_.visible()) return toStudio_.bounds();
    if (id == "Pos") return pos_.bounds();
    if (id == "Seek") return seek_.bounds();
    if (id == "Mute" && view_) return mute_.bounds();
    if (id == "Normalize" && view_) return normSel_.bounds();
    if (id == "Volume" && view_) return vol_.bounds();
    if (id == "VolumeValue" && view_) return volv_.bounds();  // typed
    if (id == "Load") return load_.bounds();
    if (id == "Speed") return speedSel_.bounds();
    if (id == "Pitch") return pitch_.bounds();
    if (id == "PerTitle" && view_) return perTitleSel_.bounds();
    if (id == "Close" && close_.visible()) return close_.bounds();
    if (id == "Export" && export_.visible()) return export_.bounds();
    if (extended_) {
        if (id == "ExportBox") return exportFs_.bounds();
        for (size_t i = 0; i < fmt_.size(); ++i)
            if (id == "Format" + std::to_string(i)) return fmt_[i].bounds();
        for (size_t i = 0; i < res_.size(); ++i)
            if (id == "Res" + std::to_string(i) && res_[i].visible()) return res_[i].bounds();
        if (id == "Rate") return rateSel_.bounds();
        if (id == "Length") return length_.bounds();
        if (id == "Loops") return loopsSel_.bounds();
        if (id == "LengthValue") return lengthv_.bounds();
        if (id == "FadeValue") return fadev_.bounds();
        if (id == "Fade") return fade_.bounds();
        if (id == "Tags") return tags_.bounds();
        if (id == "Raw") return heard_.bounds();
        if (id == "Genre") return genreSel_.bounds();
        if (id == "ExportNormalize") return exNormSel_.bounds();
        if (id == "ChipGenre") return chipGenre_.bounds();
        if (id == "ModuleGenre") return moduleGenre_.bounds();
        if (id == "Record") return record_.bounds();
        if (id == "RecordAll" && view_) return recordAll_.bounds();
    }
    if (id == "From") return fromSel_.bounds();  // under the transport
    if (id == "LoopA") return abSetA_.bounds();
    if (id == "LoopB") return abSetB_.bounds();
    if (id == "LoopOff") return abOff_.bounds();
    if (id == "AbText") return abText_.bounds();
    if (id == "Name") return title_.bounds();
    if (id == "File") return file_.visible() ? std::optional<Rect>(file_.bounds()) : std::nullopt;
    if (labSub_.visible()) {
        if (id == "SubPrev") return subPrev_.bounds();
        if (id == "SubNext") return subNext_.bounds();
    }
    return std::nullopt;
}

void PlayerPanel::setOnTitle(std::function<void()> click) {
    for (ClickLabel* l : {&title_, &author_}) {
        l->onClick = click;
        l->setTip(click ? "Information on this title" : "");
    }
}

}  // namespace stym::pluginui
