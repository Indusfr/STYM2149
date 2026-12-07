// STYM2149 — pluginui: the music of the Information box, see InfoMusic.h
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/InfoMusic.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <numeric>
#include <random>

namespace stym::pluginui {

namespace {
// The Mute button (Indus, 16/11/2026 07:57-08:00, variant A): a speaker and its waves, barred while muted.
constexpr uint8_t kSoundBits[] = {0x00, 0x00, 0x02, 0x00, 0x06, 0x08, 0x0E, 0x24, 0x1E, 0x12, 0xFE, 0x4A, 0xFE, 0x29,
                                  0xFE, 0x29, 0xFE, 0x29, 0xFE, 0x4A, 0x1E, 0x12, 0x0E, 0x24, 0x06, 0x08, 0x02, 0x00,
                                  0x00, 0x00, 0x00, 0x00};
constexpr uint8_t kMutedBits[] = {0x00, 0x03, 0x02, 0x06, 0x06, 0x0C, 0x0E, 0x18, 0x1E, 0x32, 0xFE, 0x6A, 0xFE, 0xC9,
                                  0xFD, 0xA9, 0xFB, 0x29, 0xF6, 0x4A, 0x0C, 0x12, 0x1A, 0x24, 0x36, 0x08, 0x62, 0x00,
                                  0xC0, 0x00, 0x00, 0x00};
// 16 × 16 monochrome bitmaps, two bytes per row from the top, most significant bit leftmost (gemui::Bitmap).
const gemui::Bitmap kSound{16, 16, kSoundBits};
const gemui::Bitmap kMuted{16, 16, kMutedBits};
}  // namespace

// The sequencer's playing flag comes from the engine status, which also follows the host's transport.
bool InfoMusic::othersPlay() const { return (seqPlays_ && seqPlays_()) || host_.ymPlayer().playing; }

std::shared_ptr<InfoMusic> InfoMusic::attach(gemui::Alert::Spec& spec, Host& host, bool apart, uint32_t seed,
                                             std::function<bool(double)> animate, std::function<bool()> seqPlays) {
    auto music = std::make_shared<InfoMusic>(host, apart, seed, host.preference("infoMusic", "1") == "0",
                                             std::move(seqPlays));
    // The box's callbacks hold the music weakly: they may outlive it (the caller drops its pointer when the box goes).
    const std::weak_ptr<InfoMusic> weak = music;
    spec.animate = [weak, animate = std::move(animate)](double now) {
        if (const auto m = weak.lock()) m->tick();
        return animate(now);
    };
    // Mute: lit while muted, the box stays open; at the bottom right, out of the row of OK.
    spec.buttons.push_back("Mute");
    spec.actionButton = spec.cornerButton = int(spec.buttons.size()) - 1;
    spec.actionOn = music->muted();
    spec.actionIcon = &kSound;
    spec.actionIconOn = &kMuted;
    spec.actionTip = "Mute: the music of the box silent (lit: muted)";
    // The button's action toggles Mute and remembers it; its return value lights the button.
    spec.action = [weak, &host](const std::string&) {
        const auto m = weak.lock();
        if (!m) return false;
        m->setMuted(!m->muted());
        host.setPreference("infoMusic", m->muted() ? "0" : "1");
        return m->muted();
    };
    return music;
}

InfoMusic::InfoMusic(Host& host, bool apart, uint32_t seed, bool muted, std::function<bool()> seqPlays)
    : host_(host), seqPlays_(std::move(seqPlays)), apart_(apart), muted_(muted) {
    // A random order of the five songs at each opening.
    std::iota(order_.begin(), order_.end(), 0);
    std::mt19937 draw(seed);
    std::shuffle(order_.begin(), order_.end(), draw);
    if (!muted_) start();
}

// The YM Player is borrowed (its tune kept aside by the host) and, for the main window, kept out of its scope and
// meters (ymApart); then the first song of the order drawn.
void InfoMusic::start() {
    if (othersPlay()) return;
    host_.ymBorrow(true);
    if (apart_) host_.ymApart(true);
    on_ = true;
    play(0);
}

void InfoMusic::setMuted(bool muted) {
    if (muted == muted_) return;
    muted_ = muted;
    if (!on_) {
        // Muted from the opening: Mute taken off starts it. Stopped since (the transport started, the player taken):
        // it stays stopped.
        if (!muted_ && !stopped_) start();
        return;
    }
    host_.ymPlay(!muted_);
}

// A demo song is a whole project (parameters and non-parameter state) that the YM Player renders like a loaded
// project; a load error (non-empty message) stops the music.
void InfoMusic::play(int pos) {
    pos_ = pos % plugin::kDemoSongCount;
    const std::unique_ptr<plugin::DemoProject> demo = plugin::demoSong(plugin::DemoSong(song()));  // heap
    const plugin::DemoProject& d = *demo;
    if (!d.ok) {  // its file unreadable: silence rather than an empty project
        stop();
        return;
    }
    plugin::PlayerFileTags tags;
    tags.title = d.title;
    tags.author = "Pascal 'Indus' Nowak";
    host_.ymLoop(false);  // one pass, then the next song
    if (!host_.playProject(d.values, d.extras, true, d.title, tags).empty()) {
        stop();
        return;
    }
    host_.ymPlay(!muted_);
}

// Called each frame of the box's animation: stops for good once the sequencer or the host plays or the player was
// closed; at the end of a song, the next one (a muted song stays where it is).
void InfoMusic::tick() {
    if (!on_) return;
    if (seqPlays_ && seqPlays_()) {  // the transport started: it is heard instead
        stop();
        return;
    }
    const Host::YmPlayer y = host_.ymPlayer();
    if (!y.loaded) {  // closed by someone else
        stop();
        return;
    }
    if (y.ended && !muted_) play(pos_ + 1);
}

// Undoes start in reverse: playback stopped, the borrowed tune given back to the YM Player, ymApart released.
void InfoMusic::stop() {
    if (!on_) return;
    on_ = false;
    stopped_ = true;
    host_.ymPlay(false);
    host_.ymBorrow(false);
    if (apart_) host_.ymApart(false);
}

}  // namespace stym::pluginui
