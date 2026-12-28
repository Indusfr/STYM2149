// STYM2149 — plugincore: the Mackie Control protocol, for the Mixer on a control surface
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The original request quoted below, in English: "The mixer could be driven by default by controllers compatible
// with the Mackie Control protocol".
// Indus, 19/11/2026 16:29 (Paris): « Le mixer pourrait être piloté par défaut par les contrôleurs compatibles avec le
// protocole Mackie Control ». The surface's messages, decoded, and the ones that move its faders, light its buttons,
// set its V-Pot rings and meters and write its display. Without JUCE: MainWindow's SurfaceLink applies them to the
// Mixer. The protocol, as the surfaces that copy it (Behringer X-Touch, iCON, Icon Platform, Presonus FaderPort 8/16
// in MCU mode, keyboards in their Mackie mode, Yamaha's Motif ES on USB port 4 and Motif XS / XF, MOX / MOXF on port 2
// in their remote mode):
//   faders: pitch bend on channels 1-8, the master on channel 9, 14 bits; touched: notes 104-112;
//   V-Pots: CC 16-23, relative (bit 6 the sign, bits 0-5 the steps); their rings: CC 48-55; jog wheel: CC 60;
//   buttons: notes 0-101 (velocity 127 pressed, 0 released), their LEDs the same notes (127 on, 1 blinking, 0 off);
//   meters: channel pressure, strip × 16 + level 0-12 (14 clip);
//   display: SysEx F0 00 00 66 14 12 offset text F7, 2 lines of 56 characters (offset 0 and 56).
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace stym::plugin::mcu {

// The buttons used (notes).
enum Button : int {
    kRec = 0,       // + strip 0-7
    kSolo = 8,      // + strip
    kMute = 16,     // + strip
    kSelect = 24,   // + strip
    kVPot = 32,     // + strip: the V-Pot pressed
    // The V-Pots' Assign buttons: Track, Send, Pan/Surround, Plug-In, EQ, Instrument.
    kAssignTrack = 40,
    kAssignSend = 41,
    kAssignPan = 42,
    kAssignPlugin = 43,
    kAssignEq = 44,
    kAssignInstrument = 45,
    kBankLeft = 46,
    kBankRight = 47,
    kChannelLeft = 48,
    kChannelRight = 49,
    kFlip = 50,
    kGlobalView = 51,
    kNameValue = 52,
    kSmpteBeats = 53,
    kF1 = 54,       // F1-F8: 54-61
    kView = 62,     // the Global View's buttons: MIDI Tracks, Inputs, Audio Tracks, Audio Inst., Aux, Busses, Outputs, User
    kShift = 70,
    kOption = 71,
    kControl = 72,
    kAlt = 73,
    kRead = 74,     // the automation: Read/Off, Write, Trim, Touch, Latch
    kWrite = 75,
    kTrim = 76,
    kTouchMode = 77,
    kLatch = 78,
    kGroup = 79,
    kSave = 80,
    kUndo = 81,
    kCancel = 82,
    kEnter = 83,
    kMarker = 84,
    kNudge = 85,
    kCycle = 86,
    kDrop = 87,
    kReplace = 88,
    kClick = 89,
    kSoloAny = 90,
    kRewind = 91,
    kForward = 92,
    kStop = 93,
    kPlay = 94,
    kRecord = 95,
    kUp = 96,
    kDown = 97,
    kLeft = 98,
    kRight = 99,
    kZoom = 100,
    kScrub = 101,
    kTouch = 104,  // + fader 0-8 (8 the master)
    kSmpteLed = 113,
    kBeatsLed = 114,
    kRudeSolo = 115,
};

constexpr int kStrips = 8;
constexpr int kMaster = 8;          // the master fader's index (channel 9)
constexpr int kFaderMax = 16383;    // 14 bits
constexpr int kDisplayWidth = 56;   // characters a line
constexpr int kCellWidth = 7;       // characters a strip

struct Event {
    enum class Kind { Fader, Touch, VPot, Jog, Button };
    Kind kind = Kind::Button;
    int index = 0;  // the fader (0-8), the V-Pot (0-7), the button's note
    int value = 0;  // the fader 0-16383, the steps of a V-Pot or of the jog wheel (signed), 1 pressed / 0 released
};

// A message from the surface; nothing for any other (a SysEx, a message of another kind).
std::optional<Event> decode(const uint8_t* data, size_t size);

// Messages to the surface.
std::vector<uint8_t> fader(int index, int value);   // a fader to 0-16383 (motorised faders follow)
std::vector<uint8_t> led(int button, bool on);      // a button's LED
// A V-Pot's ring: the dot at `position` 0-1 (0.5 the middle) of 11 LEDs, or a bar from the left with `bar`.
std::vector<uint8_t> ring(int index, double position, bool bar);
std::vector<uint8_t> meter(int index, double peak);  // a strip's meter, peak 1 = full scale (0 dB), 12 LEDs over 60 dB
// The time display: `text` from its left, 10 characters at most (digits, letters, spaces; a '.' after a
// character lights its dot), as CC 64-73 (64 the rightmost digit); `previous` the characters sent before (10, -1 none),
// only those that changed sent.
std::vector<std::vector<uint8_t>> timeDisplay(const std::string& text, std::array<int, 10>& previous);
// The 2 characters of the Assignment display (CC 75 the left, 74 the right).
std::vector<std::vector<uint8_t>> assignDisplay(const std::string& text, std::array<int, 2>& previous);
// The backlight's timeout of the surface, in minutes (SysEx 0B).
std::vector<uint8_t> backlight(int minutes, uint8_t device);
// The SysEx device of the surface and of its extender.
constexpr uint8_t kSurfaceId = 0x14, kExtenderId = 0x15;
// Writes `text` from `offset` (0-111) on the display of `device`, its non-ASCII characters as '?'.
std::vector<uint8_t> display(int offset, const std::string& text, uint8_t device = kSurfaceId);
// One display cell: `text` cut or padded to 6 characters, then a space (the cells of the X-Touch are 7 wide).
std::string cell(const std::string& text);

// Whether a MIDI port's name looks like a Mackie Control surface, for the automatic choice.
bool looksLikeSurface(const std::string& port);
// Whether it looks like an extender of one (an XT: "X-Touch Extender", "MCU XT", "Platform X+").
bool looksLikeExtender(const std::string& port);

}  // namespace stym::plugin::mcu
