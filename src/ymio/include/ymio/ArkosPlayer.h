// STYM2149 — ymio: Arkos Tracker songs played tick by tick
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Port of Arkos Tracker 3's song player (SongPlayer, ChannelPlayer, PsgPeriod, FpFloat; Copyright (c) 2016-2024 Julien
// Nevo, MIT licence, see THIRD_PARTY.md), without JUCE, threads or the editor's effect context.
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Each tick, as the tracker's offline exports play a subsong from its first position (all sounds stopped first):
// - at the first tick of a line: the speed track's cell sets the speed, each channel reads its cell (the note with the
//   position's transposition, the instrument, the effects; a glide note slides to it instead), the event track's cell
//   plays the sample instrument of that number on the digidrum channel;
// - each channel plays its arpeggio, then (while the line lasts) its glide, pitch slide and volume slide, then its
//   pitch table, then a step of its instrument: software period from the note and the instrument's arpeggio and pitch,
//   or forced; envelope period from the note, from the software period by the ratio, or forced; volume less the
//   track's attenuation, or 16 for the envelope; SID periods (Arkos Tracker 3.3);
// - the PSG registers are filled channel by channel (the noise of the last channel that plays one), R0-R13 kept from
//   one tick to the next; the envelope restarts where an instrument retrigs it;
// - the line moves on after `speed` ticks, the position after its height, and after the end position the song loops.
#pragma once
#include <array>
#include <cstdint>
#include <vector>

#include "ymio/Arkos.h"

namespace stym::ymio {

// Period of a note at a PSG clock and a reference frequency (A4 = note 57), PsgPeriod::getPeriod of Arkos Tracker.
int arkosPeriod(int psgHz, double referenceHz, int note) noexcept;
// Rate (samples per second) at which a sample plays a note (TemperedScaleUtil and PsgStreamGenerator).
double arkosSampleRate(int samplePlayerHz, double referenceHz, int note, int pitchOffset = 0) noexcept;

// A sample that a channel plays at a tick (SamplePlayInfo).
struct ArkosSamplePlay {
    int instrument = -1;   // -1: none at this tick
    bool start = false;    // played from its start
    bool priority = false; // a digidrum of the event track: plays to its end whatever the channel does
    bool loop = false;  // the sample instrument loops
    double rate = 0;       // samples per second
    int volume = 15;       // 0-15
};

// What one tick did on one channel (for the import and the meters).
struct ArkosChannelTick {
    int note = -1;           // note given by the line at this tick, transposition included; -1: none
    bool instrument = false; // the line gave an instrument with its note (which restarts it)
    bool glide = false;      // the note is the goal of a glide
    bool cell = false;       // the line had a cell for this channel
    int playing = -1;        // instrument played (-1: none, the channel is silent)
    // SID (Arkos Tracker 3.3): the volume alternates between the channel's (high shelf) and lowVolume.
    bool sid = false;
    int sidHigh = 0, sidLow = 0;  // half periods of the high and low shelves, in PSG periods
    int sidLowVolume = 0;
    ArkosSamplePlay sample;
};

// The registers of one PSG after a tick.
struct ArkosPsgTick {
    std::array<uint8_t, 14> reg{};  // R0-R13 after the tick
    bool retrig = false;            // R13 written to restart the envelope
};

// Everything one tick produced: one ArkosPsgTick per PSG, one ArkosChannelTick per channel (3 per PSG).
struct ArkosTick {
    bool rowStart = false;  // first tick of a line
    int position = 0, line = 0, speed = 6;
    int event = 0;          // event track value read at this tick (0: none)
    std::vector<ArkosPsgTick> psgs;
    std::vector<ArkosChannelTick> ch;
};

// Plays one subsong of an ArkosSong, one tick() per replay tick (ArkosSubsong::replayHz per second). Keeps references
// to the song, which must outlive the player. Pure computation, no shared state; it allocates (vectors of the tick),
// so it is run ahead of the audio thread (YM Player) or offline (import).
class ArkosPlayer {
public:
    ArkosPlayer(const ArkosSong& song, int subsong = 0);
    ~ArkosPlayer();
    ArkosPlayer(const ArkosPlayer&) = delete;
    ArkosPlayer& operator=(const ArkosPlayer&) = delete;
    // One replay tick: reads the line when one starts, plays every channel, fills the registers, then moves on.
    ArkosTick tick();
    int loops() const noexcept { return loops_; }  // times the end position was passed
    int position() const noexcept { return position_; }  // position being played
    int line() const noexcept { return line_; }  // line of that position

    // The 8.8 fixed-point number of the CPC players (FpFloat): 16-bit integer part that wraps, 8-bit fraction.
    struct Fp {
        uint16_t i = 0;  // integer part (wraps at 16 bits)
        int d = 0;  // fraction, 0-255 (1/256)
        void set(uint16_t integer, int decimal = 0) noexcept {
            i = integer;
            d = decimal & 0xFF;
        }
        // An effect value $xxyy as xx.yy (integer xx, fraction yy/256).
        void fromDigits(int digits) noexcept { set(uint16_t((unsigned(digits) >> 8) & 0xFF), int(unsigned(digits) & 0xFF)); }
        void reset() noexcept { set(0, 0); }
        bool negative() const noexcept { return (i & 0x8000) != 0; }
        void add(const Fp& o) noexcept {
            uint16_t ni = uint16_t(unsigned(i) + o.i);
            int nd = d + o.d;
            const uint16_t off = uint16_t(unsigned(nd) / 0x100u);
            nd = int(unsigned(nd) & 0xFFu);
            i = uint16_t(ni + off);
            d = nd;
        }
        void sub(const Fp& o) noexcept {
            uint16_t ni = uint16_t(unsigned(i) - o.i);
            int nd = d - o.d;
            const uint16_t off = uint16_t(unsigned(nd) / 0x100u);
            nd = int(unsigned(nd) & 0xFFu);
            i = uint16_t(ni + off);
            d = nd;
        }
        void negate() noexcept {
            Fp z;
            z.sub(*this);
            *this = z;
        }
        void clampTo(unsigned max) noexcept {
            if (negative()) set(0);
            else if (i > max) set(uint16_t(max));
        }
    };

private:
    struct Channel;  // a channel's playing state (ArkosPlayer.cpp)
    void readLine();  // reads the cells of the line that starts
    void advance();  // moves to the next line or position, looping after the end

    const ArkosSong& song_;
    const ArkosSubsong& sub_;
    int position_ = 0, line_ = 0, tick_ = 0, speed_ = 6, loops_ = 0;
    std::vector<Channel> channels_;
    std::vector<ArkosPsgTick> out_;  // registers kept from one tick to the next
    std::vector<ArkosChannelTick> chTick_;  // the channels' part of the tick being built
    int event_ = 0;  // event value of the current tick
};

}  // namespace stym::ymio
