// STYM2149 — pluginui: the window of the STYM2149 Player application (PlayerWindow.h)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Construction (build, buildMenus), the per-tick update from the host (tick), the layout of the main window on the
// compact or full desktop (layout, fitDesk), the desktop icons, the Information box with its demo, the keys. The
// Player view, the playback of files and the Settings window do the rest (PlayerView.cpp, TunePlayback.cpp).
#include "pluginui/PlayerWindow.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <memory>
#include <random>
#include <utility>

#include "gemui/Look.h"
#include "gemui/Alert.h"
#include "gemui/Color.h"
#include "gemui/Language.h"
#include "pluginui/AppIcon.h"
#include "pluginui/DeskIcons.h"
#include "pluginui/IconData.h"
#include "pluginui/InfoDemo.h"
#include "pluginui/InfoMusic.h"
#include "pluginui/Widgets.h"

namespace stym::pluginui {

using gemui::MenuItem;
using plugin::Global;

namespace {

// The scroller of the Information box's demo, the player's own: Indus's file STYM2149-Player-demo.txt of
// 05/11/2026 14:39 verbatim, blanks included (20 between the parts, 40 at the end: 14:47); his new version of
// 06/11/2026 09:16 and 12:40, verbatim too (the speeds, the VBL of the ST, the monitor's speaker, the greetings).
// Brought up to date 07/11/2026: the installers and the Linux packages.
// Brought up to date 11/11/2026 (Indus 17:48): STE SNDH, the clocks of the ST and STE, the greetings
// (notes/demo-scroll-v2/); then Indus's version 3 of 12/11/2026
// (notes/demo-scroll-v3/STYM2149-Player-demo-v3.txt): STYM2149 tunes, fade out/in, loop point, the STE;
// version 4, put in by Indus on 13/11/2026 14:46 (notes/demo-scroll-v5/STYM2149-Player-demo-v4.txt): SC68;
// version 5, Indus's go of 15/11/2026 20:13 (notes/demo-scroll-v6/STYM2149-Player-demo-v5.txt): portable,
// built into STYM2149, the GEM desktop's sentence.
// Version 6, Indus's go of 17/11/2026 08:27 (notes/demo-scroll-v7/STYM2149-Player-demo-v6.txt): the
// twelve additions and the command line.
// Version 7, Indus's go of 18/11/2026 17:20 (notes/demo-scroll-v8/STYM2149-Player-demo-v7.txt): PT3 and VGM.
// Version 8, Indus's go of 20/11/2026 21:27 (notes/demo-scroll-v9/STYM2149-Player-demo-v8-court.txt):
// shortened, the credits and greetings kept as they were.
// Version 9, Indus's OK of 03/12/2026 01:43 (notes/demo-scroll-v11/STYM2149-Player-demo-v9.txt): VOICES in
// Multi-PSG and 16 to 64 channels, To Studio, the desktop's icons.
constexpr std::string_view kDemoText =
    "YO! INDUS [A.K.A. MEGADETH] OF PRISM PROUDLY PRESENTS...                    STYM2149 PLAYER !!!               "
    "     THE YM2149 SOUNDCHIP REBORN AS A JUKEBOX FOR WINDOWS, MACOSX AND LINUX, ALONE OR BUILT INTO STYM2149...  "
    "                  PLAYS YM, SNDH, SC68, MAXYMISER, TTRAK, YM-TRACKER, ARKOS TRACKER AND STYM2149 TUNES, PRO TR"
    "ACKER 3 AND VGM FROM THE SPECTRUM AND THE CPC, AND XM, MOD, S3M AND OKT TOO!                    ALL CYCLE EXAC"
    "T LIKE A REAL PAL ST OR STE, WITH THE MICROWIRE AND THE DMA IN STEREO.                    PLAYLISTS WITH SEARC"
    "H AND FAVOURITES, SUBSONGS, CROSS-FADES AND A-B LOOPS.                    MUTE OR SOLO ANY VOICE, ABC OR ACB S"
    "TEREO, SPEED FROM 25 TO 400 PERCENT OR THE VBL OF A PAL, NTSC OR MONOCHROME ST.                    REGISTERS, "
    "VOICES, SCOPE AND SPECTRUM IN GREEN PHOSPHOR, AND THE SPEAKER OF AN ATARI MONITOR.                    VOICES O"
    "F EVERY YM OF A MULTI-PSG SONG, OR OF ITS 16 TO 64 CHANNELS, AND TO STUDIO TO OPEN THE TUNE PLAYED IN STYM2149"
    ".                    TUNES AND PLAYLISTS DROPPED ON THE DESKTOP STAY THERE AS ICONS.                    EXPORT"
    " TO WAV, FLAC AND MP3, FROM THE COMMAND LINE TOO.                    GEM DESKTOP IN SIX LANGUAGES, IN THE BLAC"
    "K AND WHITE OF THE ST OR THE GREY OF THE FALCON, AND FULL SCREEN WITH F11.                    CODED BY PASCAL "
    "'INDUS' NOWAK WITH THE HELP OF CLAUDE.                    RESPECT TO LEONARD OF OXYGENE, GWEM, SLIPPYEX AND TH"
    "E EMUTOS TEAM.                    GREETINGS TO ALL ATARI ST MUSICIANS AND SCENERS AROUND THE WORLD AND ESPECIA"
    "LLY MY FRIENDS FROM OVERLANDERS, NOEXTRA, THE REPLICANTS, HEMOROIDS, SECTOR ONE, UNLIMITED MATRICKS [ULM], MJJ"
    " PROD, YES CREW, MPS, DUNE, ELITE ...                    AND ALL MY RETIRED SCENERS FRIENDS FROM PRISM, THE PE"
    "NDRAGONS, MYSTERY AND DESTINY [MAD], X-FACTOR, OVERLANDERS, LEGACY, ST CONNEXION, EQUINOX, THE FIREHAWKS, THE "
    "BLACK CATS, THE BUSHWAKERS, PARADIZE, DNT CREW AND EVERYBODY I FORGOT ...                    KEEP THE ATARI ST"
    " AND THE 8 MHZ SPIRIT ALIVE!!!                                        ";

// The main window's frame: its content as the instrument's main window lays it out (MainWindow::layoutPlayerView),
// 18 px inside the frame, the Player view 44 px below its top.
constexpr double kInner = 18, kContentTop = 44;

// A menu entry with its label (translated when shown) and its shortcut text ("^Q").
MenuItem item(std::string label, std::string key = {}) {
    MenuItem m;
    m.label = std::move(label);
    m.key = std::move(key);
    return m;
}

}  // namespace

std::string_view PlayerWindow::demoText() noexcept { return kDemoText; }

// The look and the languages are set before build() so that the widgets measure their texts in the right font and
// language; the first tick reads the whole state.
PlayerWindow::PlayerWindow(Host& host) : SettingsOwner(host) {
    desk_.setRoot(this);
    applyLookPreference(host_);  // Settings > Look
    // The languages of the files, then the interface language, before the widgets measure their texts.
    langs_.scan(host_);
    langs_.chooseUi(host_);
    build();
    buildMenus();
    desk_.setTooltips(host_.prefOn("tooltips", true));
    langs_.chooseTip(host_);
    desk_.translateTip = [this](const std::string& tip) { return langs_.translate(tip); };
    tick(0);
}

PlayerWindow::~PlayerWindow() {
    if (music_) music_->stop();  // the YM Player given back
}

// The widget tree: the menu bar, the desktop icons, the main window's frame (title bar, Player view, oscilloscope,
// register monitor) and the floating windows, hidden until opened.
void PlayerWindow::build() {
    add(menu_);
    menu_.addTitle("", &icons::kFuji.bitmap());
    menu_.addTitle("File");
    menu_.addTitle("Edit");
    menu_.addTitle("Options");  // before Windows, as in STYM2149's bar (Indus, 15/11/2026 12:34)
    menu_.addTitle("Windows");
    menu_.layout();
    buildDeskIcons();
    // The shortcuts of the desktop (Indus, 27/11/2026): a cell free of the other icons and of the main window.
    shortcuts_.build(*this);
    shortcuts_.ownerCellFree = [this](gemui::Point at, bool window) {
        for (const gemui::DeskIcon& d : deskIcons_)
            if (d.bounds().x == at.x && d.bounds().y == at.y) return false;
        const gemui::Rect cell{at.x, at.y, gemui::DeskIcon::kW, gemui::DeskIcon::kH};
        return !window || frame_.bounds().intersect(cell).empty();
    };
    shortcuts_.ownerIconAt = [this](gemui::Point pt) {
        for (size_t k = 0; k < deskIcons_.size(); ++k)
            if (deskIcons_[k].showing() && deskIcons_[k].hit(pt)) return int(k);
        return -1;
    };
    shortcuts_.markOwnerIcon = [this](int k) {
        for (size_t j = 0; j < deskIcons_.size(); ++j) deskIcons_[j].setSelected(int(j) == k);
    };
    shortcuts_.overPlaylist = [this](gemui::Point pt) {
        const std::optional<gemui::Rect> r = view_.rectOf("pvList");
        return r && r->contains(pt);
    };
    shortcuts_.addToPlaylist = [this](const std::string& path) { dropFiles({path}); };  // as dropped on the window
    shortcuts_.playTune = [this](const std::string& path) { tunes_.playPath(path, true); };
    shortcuts_.loadPlaylist = [this](const std::string& path) { view_.loadPlaylist(path); };
    add(frame_);
    frame_.add(title_);
    const int copy = host_.copyNumber();
    title_.setTitle(copy > 1 ? "STYM2149 Player (" + std::to_string(copy) + ")" : std::string("STYM2149 Player"));
    title_.setBoxes(host_.standalone(), true);
    title_.onClose = [this] {
        if (host_.standalone()) confirmQuit();
    };
    title_.setCloseTip("Quit STYM2149 Player");
    // The full box at the right of the title bar switches the compact view on and off, as Compact does (Indus,
    // 11/11/2026 04:03).
    // Mini: back to the view it came from.
    title_.onFull = [this] {
        if (PlayerPanel::viewOf(host_) == 2) view_.miniBack();
        else view_.toggleCompact();
    };
    title_.setFullTip("Switch the compact view on or off; from Mini, back to the view before (Options > View)");
    // Moved by its title bar on the full desktop, as the instrument's main window; the compact desktop is
    // only as large as the window.
    title_.setMovable(true);
    // By whole screen pixels while dragged, under the pointer at the release (Desktop::moveStep).
    title_.onGrab = [this](gemui::Point p) {
        grab_ = {p.x - frame_.bounds().x, p.y - frame_.bounds().y};
        from_ = want_ = {frame_.bounds().x, frame_.bounds().y};
    };
    title_.onDrag = [this](gemui::Point p) {
        if (compactPlayer()) return;
        want_ = {p.x - grab_.x, p.y - grab_.y};
        const gemui::Point at = desk_.stepFrom(from_, want_);
        moveMainTo(at.x, at.y);
    };
    title_.onDrop = [this] {
        if (!compactPlayer()) moveMainTo(want_.x, want_.y);
        desk_.dropped(frame_);  // copied to the nearest screen pixel while dragged: drawn exactly
    };
    view_.addTo(frame_);
    frame_.add(scope_);
    frame_.add(regs_);
    view_.setActive(true);
    for (gemui::FloatWindow* f : floatWindows()) {
        add(*f);
        f->setVisible(false);
    }
    layout();
}

// The menus are built at each opening (onTitle), so that their entries show the state of the moment (Undo greyed,
// windows open, checked views).
void PlayerWindow::buildMenus() {
    menu_.onTitle = [this](int title) -> std::vector<MenuItem> {
        std::vector<MenuItem> items;
        switch (title) {
        case 0: {  // Fuji
            MenuItem info = item("Information");
            info.pick = [this] { showInfo(); };
            items.push_back(std::move(info));
            // A line between Information and Shortcuts: Indus, 08/11/2026 09:32.
            items.push_back(MenuItem::separatorItem());
            MenuItem keys = item("Shortcuts", "^?");
            keys.pick = [this] { help_.show(); };
            items.push_back(std::move(keys));
            break;
        }
        case 1: {  // File: Play..., the playlist and Quit
            MenuItem play = item("Play...");
            play.pick = [this] { playFile(); };
            items.push_back(std::move(play));
            items.push_back(MenuItem::separatorItem());
            items.push_back(view_.playlistMenu());
            items.push_back(MenuItem::separatorItem());
            MenuItem quit = item("Quit", "^Q");
            if (host_.standalone()) {
                quit.pick = [this] { confirmQuit(); };
            } else {
                quit.disabled = true;
                quit.why = "The host closes the plugin";
            }
            items.push_back(std::move(quit));
            break;
        }
        case 2: {  // Edit: the playlist's Undo, Redo and Select all
            MenuItem undo = item("Undo", "^Z"), redo = item("Redo", "^Y");
            undo.pick = [this] { view_.undo(); };
            redo.pick = [this] { view_.redo(); };
            undo.disabled = !view_.canUndo();
            redo.disabled = !view_.canRedo();
            undo.why = "No change of the playlist to undo";
            redo.why = "No change of the playlist to redo";
            items.push_back(std::move(undo));
            items.push_back(std::move(redo));
            items.push_back(MenuItem::separatorItem());
            MenuItem all = item("Select all", "^A");
            all.pick = [this] { view_.selectAll(); };
            all.disabled = view_.playlist().empty();
            all.why = "The playlist is empty";
            items.push_back(std::move(all));
            break;
        }
        case 4: {  // Windows: the main window, then the open ones
            const gemui::Widget* front = nullptr;
            for (const gemui::Widget* w : children())
                if (w->visible() && (w == &frame_ || dynamic_cast<const gemui::FloatWindow*>(w))) front = w;
            MenuItem main = item(title_.title());
            main.raw = true;
            main.pick = [this] { frame_.toFront(); };
            main.marked = front == &frame_;
            items.push_back(std::move(main));
            bool first = true;
            std::vector<gemui::FloatWindow*> shown = floatWindows();
            sortWindowsMenu(shown, shown.size());  // alphabetical, as in STYM2149
            for (gemui::FloatWindow* f : shown) {
                if (!f->isOpen()) continue;
                if (std::exchange(first, false)) items.push_back(MenuItem::separatorItem());
                MenuItem w = item(f->titleBar().title());
                w.pick = [f] { f->open(); };
                w.marked = front == f;
                items.push_back(std::move(w));
            }
            break;
        }
        case 3: {  // Options
            MenuItem devices = item("Audio settings");  // no MIDI input
            if (host_.hasAudioSettings()) {
                devices.pick = [this] { audio_.show(); };  // drawn in GEM, JUCE's rows
            } else {
                devices.disabled = true;
                devices.why = "The host chooses the audio output";
            }
            items.push_back(std::move(devices));
            // Mini (Indus, 24/12/2026 09:51, mock-up E): Audio settings, View and Settings only.
            const bool mini = PlayerPanel::viewOf(host_) == 2;
            // Always on top under it, between two lines (Indus, 25/12/2026 10:46); in Mini only (15:54).
            if (mini) {
                items.push_back(MenuItem::separatorItem());
                items.push_back(view_.onTopItem());
                items.push_back(MenuItem::separatorItem());
            }
            // Shown or hidden by a pick, checked when shown; the preferences of the instrument's Player view.
            auto shownEntry = [this](const char* label, bool shown, const char* key) {
                MenuItem m = item(label);
                m.checkable = true;
                m.marked = shown;
                m.pick = [this, key, shown] {
                    host_.setPreference(key, shown ? "0" : "1");
                    layout();
                };
                return m;
            };
            if (!mini) {
                items.push_back(shownEntry("Oscilloscope", scopeShown(), "mainScope"));
                items.push_back(shownEntry("Spectrum analyser", PlayerView::spectrumShown(host_), "playerSpectrum"));
                items.push_back(shownEntry("Register monitor", regsShown(), "mainRegs"));
                items.push_back(MenuItem::separatorItem());
            }
            // View: Normal, Compact or Mini, in place of Compact view.
            items.push_back(view_.viewMenu("View", true));
            MenuItem settings = item("Settings...");
            settings.pick = [this] { settings_.show(); };
            items.push_back(std::move(settings));
            break;
        }
        default: break;
        }
        return items;
    };
}

void PlayerWindow::openMenu(int title) { menu_.openTitle(title); }

// Called by the host at its frame rate on the message thread: the parameters compared with their copies, the
// non-automatable state by its version number, the engine status, the register monitor every 120 ms, the player, a
// finished job, the desktop's timers.
void PlayerWindow::tick(double nowMs) {
    nowMs_ = nowMs;
    // Mini: a window or a box opened or closed on the strip (review of 24/12/2026, B2 and B3).
    if (!first_ && PlayerPanel::viewOf(host_) == 2)
        if (const gemui::Point d = wantedDesk(); d.x != deskW_ || d.y != deskH_) fitDesk();
    if (langs_.followUi(host_)) relayoutLanguage();
    bool changed = first_;
    for (int i = 0; i < plugin::kParamCount; ++i) {
        const float v = host_.param(i);
        if (v != values_[size_t(i)]) {
            values_[size_t(i)] = v;
            changed = true;
        }
    }
    if (host_.extrasVersion() != extrasVersion_) {
        extrasVersion_ = host_.extrasVersion();
        // Copied through the heap, as in pullExtras.
        extras_ = std::move(*std::unique_ptr<plugin::NonParamState>(new plugin::NonParamState(host_.extras())));  // heap
        changed = true;
    }
    if (changed) {
        first_ = false;
        refresh();
    }
    if (const plugin::EngineStatus* t = host_.engineStatus()) {
        seqPlaying_ = t->seq.playing;  // for the music of the Information box (74)
        refreshScope(*t);
    }
    if (nowMs - lastRegs_ >= 120) {
        lastRegs_ = nowMs;
        refreshRegisters();
    }
    view_.poll();
    audio_.poll();  // the devices plugged or unplugged
    if (job_.poll()) desk_.setBusy(job_.running());  // a job finished: its alert is open, or the next job runs
    desk_.tick(nowMs);
}

void PlayerWindow::refresh() {
    applyLookPreference(host_);  // Settings > Look: repainted below
    settings_.refresh();
    view_.readNoteNames();  // Settings > Note names, for the notes of VOICES
    layout();
    repaint();  // Settings > Desktop: Green or Mono
}

bool PlayerWindow::compactPlayer() const { return PlayerPanel::compactOn(host_); }

void PlayerWindow::pullExtras() {
    extrasVersion_ = host_.extrasVersion();
    // Copied through the heap: the state is over 200 KB, and two copies on the stack overflowed Windows' 1 MB main
    // thread stack.
    extras_ = std::move(*std::unique_ptr<plugin::NonParamState>(new plugin::NonParamState(host_.extras())));  // heap
    refresh();
}

// A parameter changed as one host gesture, then read back (the host clamps it) and everything refreshed.
void PlayerWindow::set(int index, float plain) {
    host_.beginGesture(index);
    host_.setParam(index, plain);
    host_.endGesture(index);
    values_[size_t(index)] = host_.param(index);
    refresh();
}

void PlayerWindow::setComputer(int machine) {
    // ST or STE: the oscilloscope mono or stereo, a module the player holds plays again on that machine.
    if (machine == iv(Global::Computer)) return;
    set(Global::Computer, float(machine));
    // The Chip clock follows: Atari ST or Atari STE.
    plugin::ParamValues next = values_;
    plugin::clockFollowsComputer(next, 0);
    const int clock = plugin::paramIndex(Global::ChipClock);
    if (next[size_t(clock)] != values_[size_t(clock)]) set(clock, next[size_t(clock)]);
    replayModule();
}

void PlayerWindow::confirmMemory(const std::function<void(plugin::NonParamState&)>& change,
                                 std::function<void()> apply) {
    // The player's own state holds no samples: nothing to ask.
    host_.editExtras(change);
    if (apply) apply();
}

void PlayerWindow::setUiLanguage(std::string_view id) {
    langs_.setUi(host_, id);
    relayoutLanguage();
}

// After a change of language every text may change width: popups closed, menus and windows laid out again.
void PlayerWindow::relayoutLanguage() {
    desk_.closePopups();
    menu_.layout();
    help_.relayout();
    refresh();
    desk_.invalidateAll();
}

void PlayerWindow::openLanguagesFolder() {
    if (!Languages::openFolder(host_)) showMessage("The Languages folder cannot be opened");
}

bool PlayerWindow::scopeShown() const { return host_.prefOn("mainScope", true); }
bool PlayerWindow::regsShown() const { return host_.prefOn("mainRegs", true); }

// The oscilloscope over the whole width: the player's output, mono on the ST, left and right on the STE.
void PlayerWindow::refreshScope(const plugin::EngineStatus& t) {
    scope_.setMerge(false);
    scope_.setStereo(ste());
    view_.feedScope(scope_, t);  // the main output, or the DMA sound alone
}

// The registers of the tune, of the channel chosen in VOICES; the computer at the right.
void PlayerWindow::refreshRegisters() {
    regs_.setComputer(ste() ? "STE" : "ST");
    const int c = view_.regChannel();
    regs_.setChannel(c);
    regs_.setInfo(std::string("CH ") + char('A' + c) + " / YM/MOD PLAYER");
    const Host::YmPlayer y = host_.ymPlayer();
    if (!y.loaded) {
        regs_.setValues({});
        return;
    }
    const size_t k = size_t(c);
    regs_.setValues({y.regs[2 * k], y.regs[2 * k + 1], y.regs[6], y.regs[7], y.regs[8 + k], y.regs[11], y.regs[12],
                     y.regs[13]});
}

// The main window under the menu bar, a margin around it, centred; the compact desktop as tall as they are, the full
// one of Settings > Desktop columns and rows otherwise (at least as large as the window).
void PlayerWindow::layout() {
    const bool mini = PlayerPanel::viewOf(host_) == 2;  // narrower
    const int w = mini              ? PlayerPanel::kMiniDeskW
                  : compactPlayer() ? kDeskW
                                    : std::max(kDeskW, DeskSize::widthFor(DeskSize::preferredColumns(host_)));
    const bool compact = compactPlayer();
    const int winW = mini ? PlayerPanel::kMiniWinW : kWinW;
    const double contentW = winW - 2 * kInner;
    const double x0 = (w - winW) / 2, y0 = gemui::MenuBar::height() + (compact ? 0 : kPad);
    // Moved: laid out at its home place, then carried by the offset; the areas to repaint are where the window
    // really is.
    const gemui::Point off = off_;
    const bool moved = off.x != 0 || off.y != 0;
    if (moved) {
        frame_.translate(-off.x, -off.y);
        desk_.setInvalidateShift(off);
    }
    menu_.setBounds({0, 0, deskW_, gemui::MenuBar::height()});
    desk_.setWorkTop(gemui::MenuBar::height());
    title_.setBounds({int(x0) + 6, int(y0) + 6, winW - 12, gemui::TitleBar::kHeight});
    double y = view_.layout(x0 + kInner, y0 + kContentTop, contentW);
    const bool scope = scopeShown(), regs = regsShown() && !view_.mini();  // Mini: neither
    y = view_.placeScope(scope_, scope, x0 + kInner, y, contentW);  // the spectrum analyser at its right
    regs_.setVisible(regs);
    if (regs) {
        y += 10;
        regs_.setBox({x0 + kInner, y, contentW, 40});
        y += 40;
    }
    y = view_.layoutVolume(x0 + kInner, y + 12, contentW);
    frame_.setBox({x0, y0, double(winW), y + 18 - y0});
    if (compact) {
        // No band of desktop around it (Indus, 11/11/2026 04:07): the frame stretched from the left edge to
        // the right one and from the menu bar to the bottom (the desktop's height rounded to 8 px), the title bar
        // as wide as the frame; the content keeps its places.
        const int top = gemui::MenuBar::height(), h = (top + frame_.bounds().h + 7) / 8 * 8 - top;
        frame_.setBounds({0, top, w, h});
        title_.setBounds({gemui::WindowFrame::kInset, int(y0) + 6, w - 2 * gemui::WindowFrame::kInset,
                          gemui::TitleBar::kHeight});
    }
    // Moved on the full desktop: carried back where it was, kept on the desktop; centred again when compact.
    if (moved) desk_.setInvalidateShift({});
    if (compactPlayer()) {
        off_ = {};
        if (moved) repaint();
    } else if (moved) {
        const gemui::Rect f = frame_.bounds();
        const int w2 = std::max(w, deskW_);
        off_.x = std::clamp(off_.x, -f.x, std::max(-f.x, w2 - f.w - f.x));
        off_.y = std::clamp(off_.y, gemui::MenuBar::height() - f.y, std::max(gemui::MenuBar::height() - f.y,
                                                                              deskH_ - f.h - f.y));
        frame_.translate(off_.x, off_.y);
        if (off_.x != off.x || off_.y != off.y) repaint();
    }
    fitDesk();
}

void PlayerWindow::moveMainTo(int x, int y) {
    // Like the instrument's: left edge never negative, top edge below the menu bar, right and bottom edges never past
    // the desktop's.
    const gemui::Rect f = frame_.bounds();
    x = std::max(0, std::min(x, deskW_ - f.w));
    y = std::max(gemui::MenuBar::height(), std::min(y, deskH_ - f.h));
    const int dx = x - f.x, dy = y - f.y;
    if (dx == 0 && dy == 0) return;
    frame_.moveBy(dx, dy);
    off_ = {off_.x + dx, off_.y + dy};
}

// The desktop resized to what the view wants: compact, the main window's height rounded up to 8 px (as the ST's
// desktop) under the menu bar; full, at least Settings > Desktop columns and rows.
gemui::Point PlayerWindow::wantedDesk() const {
    const bool mini = PlayerPanel::viewOf(host_) == 2;
    int w = mini ? PlayerPanel::kMiniDeskW : kDeskW;  // Mini narrower
    int h = (gemui::MenuBar::height() + frame_.bounds().h + 7) / 8 * 8;  // compact: no margin
    if (!compactPlayer()) {
        w = std::max(w, DeskSize::widthFor(DeskSize::preferredColumns(host_)));
        h = std::max(h, DeskSize::heightFor(DeskSize::preferredRows(host_)));
    } else if (mini) {
        // Settings, Audio settings or a box open on the strip (review of 24/12/2026, B2 and B3): the room it needs
        // while it is open (Indus, 25/12/2026 18:25), the screen's height at most.
        bool open = false;
        const int strip = h;
        PlayerPanel::miniRoom(*this, desk_, w, h, open);
        h = (h + 7) / 8 * 8;
        if (const int screen = host_.screenDeskHeight() / 8 * 8; screen > 0) h = std::min(h, std::max(screen, strip));
    }
    return {w, h};
}

void PlayerWindow::fitDesk() {
    settings_.refresh();  // Desktop columns and rows greyed in the compact view
    const auto [w, h] = wantedDesk();
    if (h == deskH_ && w == deskW_) return;
    const bool wider = w != deskW_;
    deskW_ = w;
    deskH_ = h;
    desk_.resize(deskW_, deskH_);
    setBounds({0, 0, deskW_, deskH_});
    menu_.setBounds({0, 0, deskW_, gemui::MenuBar::height()});
    menu_.layout();
    for (gemui::FloatWindow* f : floatWindows())
        if (f->visible()) f->keepOnDesktop();
    if (PlayerPanel::viewOf(host_) == 2 && compactPlayer()) PlayerPanel::centreOnMini(*this, deskW_, deskH_);
    help_.relayout();
    placeDeskIcons();
    if (wider) layout();  // the main window centred again
    repaint();
}

// Drawn after the children: the outline of a desktop icon being dragged stays visible over the windows.
void PlayerWindow::paintOver(gemui::Painter& p) {
    for (const gemui::DeskIcon& i : deskIcons_) i.paintDrag(p);
    shortcuts_.paintDrag(p);
}

// A and B side by side in the first cells under the menu bar, the trash in the last cell at the bottom right, as on
// the instrument's desktop.
std::array<gemui::Point, 3> PlayerWindow::deskHomes() const {
    constexpr int kCellW = gemui::DeskIcon::kCellW, kCellH = gemui::DeskIcon::kCellH;
    const int top = gemui::MenuBar::height();
    const int lastRow = std::max(0, (deskH_ - top - gemui::DeskIcon::kH) / kCellH);
    const int lastCol = std::max(0, (deskW_ - gemui::DeskIcon::kW) / kCellW);
    return {{{0, top}, {kCellW, top}, {lastCol * kCellW, top + lastRow * kCellH}}};
}

// Floppy A, floppy B and the trash: dragged on their grid, their places saved in "deskIconPlaces" at each move.
void PlayerWindow::buildDeskIcons() {
    for (size_t k = 0; k < deskIcons_.size(); ++k) {
        gemui::DeskIcon& i = deskIcons_[k];
        add(i);
        i.setVisible(false);
        // A cell that another icon holds refuses the drop.
        i.canLand = [this, k](gemui::Point to) {
            for (size_t j = 0; j < deskIcons_.size(); ++j)
                if (j != k && deskIcons_[j].bounds().x == to.x && deskIcons_[j].bounds().y == to.y) return false;
            return !shortcuts_.holds(to);  // nor a shortcut's
        };
        if (k < 2) {
            i.setPicture(&icons::kFloppy.bitmap(), &icons::kFloppyMask.bitmap());
            i.setLetter(char('A' + k), icons::kFloppyLetterX, icons::kFloppyLetterY);
        } else {
            i.setPicture(&icons::kTrash.bitmap(), &icons::kTrashMask.bitmap());
        }
        i.setName(k < 2 ? "FLOPPY DISK" : "TRASH");
        i.onMoved = [this](gemui::Point) {
            std::string v;
            for (const gemui::DeskIcon& d : deskIcons_)
                v += (v.empty() ? "" : ",") + std::to_string(d.bounds().x) + "," + std::to_string(d.bounds().y);
            host_.setPreference("deskIconPlaces", v);
        };
    }
}

// The icons on the full desktop, where they were dragged ("xA,yA,xB,yB,xT,yT", brought to their nearest cell inside
// the desktop), otherwise at their home places; hidden on the compact one.
void PlayerWindow::placeDeskIcons() {
    const bool shown = !compactPlayer();
    for (gemui::DeskIcon& i : deskIcons_) i.setVisible(shown);
    if (!shown) return shortcuts_.layout(false, {});
    const int top = gemui::MenuBar::height();
    const gemui::Rect area{0, top, deskW_, deskH_ - top};
    std::array<gemui::Point, 3> at = deskHomes();
    std::array<int, 6> xy{};
    const std::string pref = host_.preference("deskIconPlaces", "");
    const char* p = pref.data();
    const char* const end = p + pref.size();
    bool ok = !pref.empty();
    for (size_t k = 0; ok && k < xy.size(); ++k) {
        if (k > 0) ok = p < end && *p++ == ',';
        while (ok && p < end && *p == ' ') ++p;
        const auto [next, ec] = std::from_chars(p, end, xy[k]);
        ok = ok && ec == std::errc();
        p = next;
    }
    for (size_t k = 0; k < deskIcons_.size(); ++k) {
        gemui::DeskIcon& i = deskIcons_[k];
        i.setLimits(area);
        i.setGrid({0, top});
        if (ok) at[k] = i.snapped({xy[2 * k], xy[2 * k + 1]});
    }
    if (at[0] == at[1] || at[0] == at[2] || at[1] == at[2]) at = deskHomes();
    for (size_t k = 0; k < deskIcons_.size(); ++k)
        deskIcons_[k].setBounds({at[k].x, at[k].y, gemui::DeskIcon::kW, gemui::DeskIcon::kH});
    shortcuts_.layout(true, area);  // around them
}

// Settings > Color mode: the black and white desktop of the ST in Monochrome, the prototype's green in Color.
void PlayerWindow::paint(gemui::Painter& p) {
    const bool mono = !colorMode(host_);
    p.tile(bounds(), mono ? gemui::tiles::desktopMono() : gemui::tiles::desktop(), {0, 0});
}

void PlayerWindow::popup(gemui::Widget& anchor, std::vector<MenuItem> items, int checked, bool columns) {
    const auto* button = dynamic_cast<const gemui::Button*>(&anchor);
    gemui::MenuList::open(desk_, std::move(items), checked, anchor.box(), false, columns, button && button->popup());
}

void PlayerWindow::showMessage(std::string_view text, gemui::AlertIcon icon) {
    gemui::Alert::Spec spec;
    spec.lines = {{std::string(text)}};
    spec.icon = icon;
    gemui::Alert::open(desk_, std::move(spec));
}

// One job at a time on job_'s worker thread; the busy pointer until tick sees it finished.
bool PlayerWindow::startJob(BackgroundJob::Work work, std::function<void()> done) {
    if (!job_.start(std::move(work), std::move(done))) {
        showMessage("An export is already running.");
        return false;
    }
    desk_.setBusy(true);
    return true;
}

bool PlayerWindow::onFreeDesk(gemui::Point at) const {
    if (at.y < gemui::MenuBar::height()) return false;
    if (const gemui::Widget* t = desk_.widgetAt(at); t && !shortcuts_.owns(t)) return false;
    if (frame_.bounds().contains(at)) return false;
    const gemui::FloatWindow* const floats[] = {&settings_, &audio_, &help_};
    for (const gemui::FloatWindow* f : floats)
        if (f->visible() && f->bounds().contains(at)) return false;
    return true;
}

bool PlayerWindow::dropFiles(const std::vector<std::string>& paths, std::optional<gemui::Point> at) {
    // On the free desktop (Indus, 27/11/2026): the tunes and playlist files become shortcuts there; the
    // others (folders) and those that find no free cell go on as dropped on the window.
    if (at && shortcuts_.shown() && onFreeDesk(*at)) {
        const std::vector<std::string> rest = shortcuts_.drop(paths, *at);
        repaint();
        if (rest.empty()) return true;
        if (rest.size() < paths.size()) {
            dropFiles(rest);
            return true;
        }
    }
    PlayerView::Removed removed;  // the subsongs a playlist file removes
    bool capped = false;          // a folder's subfolders down to kFolderMaxFiles files
    PlayerView::Loops loops;      // its Loops
    const std::vector<std::string> tunes = view_.expand(paths, &removed, &capped, &loops);
    if (tunes.empty()) return false;
    // Playlist files alone: added without playing; tunes: the first plays when none plays.
    view_.addFiles(tunes, !PlayerView::onlyPlaylists(paths), &removed, &loops);
    if (capped) showMessage(PlayerView::kFolderCapped, gemui::AlertIcon::Note);
    return true;
}

void PlayerWindow::requestQuit() {
    if (host_.standalone() && !quitAsked_) confirmQuit();
}

// "Quit STYM2149 Player?": OK stops the playback and quits through the host; quitAsked_ keeps a second box away.
void PlayerWindow::confirmQuit() {
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Quit STYM2149 Player?"}};
    spec.confirmButtons();
    quitAsked_ = true;
    gemui::Alert::open(desk_, std::move(spec), [this](int button, const std::string&) {
        quitAsked_ = false;
        if (button != gemui::Alert::kConfirmOk) return;
        host_.ymPlay(false);
        host_.quit();
    });
}

// The Information box: credits and licences, and above them the demo with its scroller and music (or the application
// icon when Settings > Information demo is off).
void PlayerWindow::showInfo() {
    gemui::Alert::Spec spec;
    spec.buttons = {"Close"};  // as STYM2149's
    spec.title = "Information";  // as STYM2149's
    spec.lines = {{"STYM2149 Player"},
                  {""},
                  {"Programming: Pascal 'Indus' Nowak (with Claude's help)"},
                  {"YM2149F player - GEM edition"},
                  {"Version: " + host_.version()},
                  {"Copyright (c) 2026 Indus / PRISM"},
                  {""},
                  // Notes in the 8×8 font: lines of 55 characters at most, the width of the alert.
                  {"Free software under the GNU Affero General Public", 12, gemui::colors::kHint},
                  {"License v3: you may share and modify it under its", 12, gemui::colors::kHint},
                  {"terms (see LICENSE).", 12, gemui::colors::kHint},
                  {""},
                  // Credits required by THIRD_PARTY.md.
                  {"Emulation after AtariAudio by Leonard/Oxygene", 12, gemui::colors::kHint},
                  {"(Arnaud Carré) and ym2149-rs by slippyex (MIT).", 12, gemui::colors::kHint},
                  {"SNDH played by AtariAudio's machine and the Musashi", 12, gemui::colors::kHint},
                  {"68000 emulator by Karl Stenerud (MIT); ICE unpacking", 12, gemui::colors::kHint},
                  {"after Hans Wessels (public domain).", 12, gemui::colors::kHint},
                  // The external replays of sc68 embedded for SC68 files.
                  {"SC68 replays from sc68 by Benjamin Gerard (GPL).", 12, gemui::colors::kHint},
                  {"LHA decompression after pylzh by Hirofumi Ukawa", 12, gemui::colors::kHint},
                  {"(Apache-2.0). Fonts and icons from EmuTOS (GPL).", 12, gemui::colors::kHint},
                  {"MP3 encoding by LAME (LGPL), www.mp3dev.org.", 12, gemui::colors::kHint},
                  {"Built with JUCE (AGPLv3). Licences: see the", 12, gemui::colors::kHint},
                  {"licenses folder and THIRD_PARTY.md.", 12, gemui::colors::kHint}};
    // Above the text, the demo after ST BLIX, with the player's own scroller; Settings > Information demo Off shows
    // the application icon instead.
    if (host_.prefOn("infoDemo", true)) {
        auto demo = std::make_shared<InfoDemo>(uint32_t(std::llround(nowMs_)), kDemoText);
        demo_ = demo;
        demo->setMono(!gemui::falconLook() && !gemui::prototypeLook());
        spec.picture = demo->pixels();
        spec.pictureW = InfoDemo::kW;
        spec.pictureH = InfoDemo::kH;
        // The demo songs in turn while nothing else plays.
        // Their order drawn at each opening; Mute at the bottom right.
        music_ = InfoMusic::attach(spec, host_, false, std::random_device{}(), [demo, start = desk_.now()](double now) {
            // One VBL of the demo per frame, catching up when frames come late, so that it stays smooth.
            // Mono follows the look chosen while the box is open: no colour left from the Color look.
            const bool mono = !gemui::falconLook() && !gemui::prototypeLook(), look = mono != demo->mono();
            if (look) demo->setMono(mono);
            return demo->follow(now - start) || look;
        }, [this] { return seqPlaying_; });
    } else {
        spec.picture = icons::playerApp().px;
        spec.pictureW = icons::playerApp().w;
        spec.pictureH = icons::playerApp().h;
    }
    spec.pictureScale = 2;
    spec.maxWidth = 0;
    gemui::Alert::open(desk_, std::move(spec), [music = std::weak_ptr<InfoMusic>(music_)](int, const std::string&) {
        if (const auto m = music.lock()) m->stop();  // the YM Player given back
    });
}

// The keys of the playlist and the player first (PlayerView::key), then Ctrl shortcuts, Tab and Escape.
bool PlayerWindow::keyDown(const gemui::KeyEvent& e) {
    const int c = e.code ? e.code : (e.ch < 128 ? std::toupper(int(e.ch)) : 0);
    if (e.repeat) {
        const bool repeatable = e.key == gemui::Key::Left || e.key == gemui::Key::Right || e.key == gemui::Key::Up ||
                                e.key == gemui::Key::Down || e.key == gemui::Key::Delete ||
                                e.key == gemui::Key::Backspace;
        if (!repeatable)
            return e.key == gemui::Key::Character || e.key == gemui::Key::Escape || e.key == gemui::Key::Enter;
    }
    if (settings_.dialogKey(e)) return true;  // Enter: Cancel, the default button of Settings in front
    if (audio_.dialogKey(e)) return true;  // Enter: OK of Audio/MIDI settings in front
    if (view_.key(e)) {
        desk_.closePopups();
        return true;
    }
    if (e.mods.ctrl) {
        switch (c) {
        case 'Z':
            if (e.mods.shift) view_.redo();
            else view_.undo();
            return true;
        case 'Y': view_.redo(); return true;
        case 'A':
            desk_.closePopups();
            view_.selectAll();
            return true;
        case '/':
        case '?':
            desk_.closePopups();
            help_.show();
            return true;
        case 'Q':
            desk_.closePopups();
            if (host_.standalone()) confirmQuit();
            return host_.standalone();
        case '1':
        case '2':
        case '3':  // Options > View
            desk_.closePopups();
            view_.setViewOf(c - '1');
            return true;
        default: return true;  // the other Ctrl keys do nothing here
        }
    }
    if (e.key == gemui::Key::Escape) {
        if (desk_.hasPopups()) desk_.closePopups();
        else if (gemui::FloatWindow* w = gemui::FloatWindow::topmost(*this, true)) w->requestClose();
        return true;
    }
    return false;
}

std::optional<gemui::Rect> PlayerWindow::rectOf(std::string_view id) const {
    if (id == "playerWin") return frame_.bounds();
    if (id == "playerTitle") return title_.bounds();
    if (id == "menuBar") return menu_.bounds();
    if (id == "scope" && scope_.visible()) return scope_.bounds();
    if (id == "regs" && regs_.visible()) return regs_.bounds();
    if (auto r = audio_.rectOf(id)) return r;  // the Audio settings window's ids
    for (size_t k = 0; k < deskIcons_.size(); ++k)
        if (id == "deskIcon" + std::to_string(k) && deskIcons_[k].visible()) return deskIcons_[k].bounds();
    if (auto r = shortcuts_.rectOf(id)) return r;
    return view_.rectOf(id);
}

}  // namespace stym::pluginui
