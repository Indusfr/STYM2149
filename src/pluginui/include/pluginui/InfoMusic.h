// STYM2149 — pluginui: the music of the Information box, the demo songs one after another
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 14/11/2026: while the Information box shows its demo (Options > Information demo On) and nothing else plays,
// the five demo songs (plugincore/DemoSongs.h) play in turn, in STYM2149 and in the STYM2149 Player; 01:20: « c'est
// uniquement quand il y a la démo qu'il y a la musique et à condition qu'il n'y ait pas quelque chose d'autre qui
// joue ». They play in the YM Player (Host::playProject), which keeps aside what it held (Host::ymBorrow) and gets it
// back, stopped where it was, when the box closes. Something playing when the box opens (the sequencer, the host's
// transport, the YM Player): no music. Something starting while it plays (the host's transport): the music stops.
// Indus, 14/11/2026 09:16: the five songs in a random order, drawn each time the box opens, then in turn in that order.
// The same day, a Mute button, « tout en bas à droite » of the box: it pauses the music and plays it on again, the
// box staying open; remembered (preference "infoMusic", "0": muted), a box opened muted plays nothing until unmuted.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>

#include "gemui/Alert.h"
#include "plugincore/DemoSongs.h"
#include "pluginui/Host.h"

namespace stym::pluginui {

// The music of one opening of the Information box. Made by attach and shared with the box's callbacks, which hold it
// weakly: it lives as long as the caller keeps the returned pointer (the box), and its destructor gives the YM Player
// back. Message thread only; the songs themselves render on the audio thread through the YM Player.
class InfoMusic {
public:
    // `apart`: the music kept out of the oscilloscope and the meters (Host::ymApart, the main window); `seed`: the
    // draw of the order of the songs; `muted`: nothing played until setMuted(false); `seqPlays`: whether the sequencer
    // (or the host's transport) plays, as the window that owns the box last read it: the engine's status is taken
    // from the host's queue by that window, never here (74).
    InfoMusic(Host& host, bool apart, uint32_t seed, bool muted = false, std::function<bool()> seqPlays = {});
    ~InfoMusic() { stop(); }
    InfoMusic(const InfoMusic&) = delete;
    InfoMusic& operator=(const InfoMusic&) = delete;

    // Something else plays: the sequencer (or the host's transport) or the YM Player.
    bool othersPlay() const;
    // The box with its demo: the music drawn and started (muted as remembered), the Mute button at the bottom right of
    // `spec` (after its buttons), the music ticked by spec.animate before `animate`. Returns the music.
    static std::shared_ptr<InfoMusic> attach(gemui::Alert::Spec& spec, Host& host, bool apart, uint32_t seed,
                                             std::function<bool(double)> animate, std::function<bool()> seqPlays = {});
    // Each frame of the box: the next song at the end of one; stopped for good once something else plays.
    void tick();
    // The YM Player given back (also when the box goes).
    void stop();
    // Mute: the song paused where it is; unmuted, it plays on (or starts, if nothing else plays).
    void setMuted(bool muted);
    bool muted() const noexcept { return muted_; }
    bool playing() const noexcept { return on_; }
    // The song played (plugin::DemoSong), and the order drawn at the opening.
    int song() const noexcept { return order_[size_t(pos_)]; }
    const std::array<int, plugin::kDemoSongCount>& order() const noexcept { return order_; }

private:
    void start();        // borrows the YM Player and plays the first song, unless something else plays
    void play(int pos);  // loads and plays the song at `pos` of order_ (wrapping), or stops on a failure

    Host& host_;
    std::function<bool()> seqPlays_;
    bool apart_ = false;
    bool on_ = false;  // the YM Player is borrowed and holds one of the songs
    bool stopped_ = false;  // stopped after playing: Mute taken off does not start it again
    bool muted_ = false;
    std::array<int, plugin::kDemoSongCount> order_{};  // the songs (plugin::DemoSong) in the order drawn
    int pos_ = 0;                                      // position in order_ of the song played
};

}  // namespace stym::pluginui
