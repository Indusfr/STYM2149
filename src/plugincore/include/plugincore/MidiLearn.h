// STYM2149 — plugincore: MIDI learn, map of the learned controls and capture of the messages on the audio thread
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The prototype ids are the short names that the editor gives its controls (pluginui MainWindow maps them to its
// widgets: "ef" a slider, "seqPlay" a button); they are kept so that a map learned in the prototype still works.
// localStorage and JSON.stringify are the browser's storage and JSON writer that the prototype used.
// midiMap of the prototype: a key "CC<n>" or "Note<n>" (channel ignored) leads to an interface control, slider
// ("range") or button ("btn"), designated by its prototype id. The map is a preference of the user (like the
// localStorage of the prototype); the prototype's format, an object of keys, is still read.
//
// The fifteen additions of Indus (18/11/2026, « Tu fais tout »): the MIDI map window (pluginui); the channel
// of each binding (0: any); a range and a direction; the takeover of an absolute knob (jump, pickup, scaled); the
// relative encoders (offset 64, two's complement, sign and magnitude); 14-bit CCs (MSB n with LSB n + 32) and NRPNs;
// buttons toggled or held; pitch bend, channel pressure and Program Change as keys; several controls on one key; a
// map of the project beside the user's, either of them first; presets of controllers; the host parameters moved with
// the editor closed (the binding remembers the parameter its slider writes); marks on the learned controls; values sent
// back to the controller; menus and commands learned like buttons. Written as a JSON array of bindings.
//
// Audio thread: MidiCapture tells which messages go to the interface rather than to the engine: those of a learned
// key on its channel (a learned note does not play, a learned CC comes before the controllers of the prototype)
// and, while a control is armed, every CC, note, pitch bend, pressure and Program Change, until the interface has
// learned what it needed (an NRPN takes four messages, a 14-bit CC two). Channel mode messages (CC 120 to 127) are
// never learned: they keep their meaning (all off, reset).
#pragma once
#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace stym::plugin {

// How an absolute knob takes over a control whose value moved elsewhere: at once (Jump), once the knob has reached
// the value (Pickup), or by moving the rest of the way in proportion (Scale).
enum class MidiTakeover : uint8_t { Jump, Pickup, Scale };
inline constexpr int kMidiTakeovers = 3;
// The value of a CC: absolute (0-127), or a step of a relative encoder: 65 = +1 and 63 = -1 (Offset), 1 = +1 and
// 127 = -1 (Twos), 1 = +1 and 65 = -1 (Sign).
enum class MidiEncoder : uint8_t { Absolute, Offset, Twos, Sign };
inline constexpr int kMidiEncoders = 4;

// One learned control: the key of the message, its channel, and the control it leads to with how it moves it.
struct MidiBinding {
    // "CC74", "Note36", "PB" (pitch bend), "AT" (channel pressure), "PC" (Program Change, the program as the value),
    // "PC5" (that program, a press), "CC14_1" (14-bit: CC 1 the MSB, CC 33 the LSB), "NRPN1234" (0-16383).
    std::string key;
    std::string id;      // control: prototype id ("ef", "seqPlay"...), "menu:..." or "cmd:..."
    bool range = false;  // slider (otherwise button, menu entry or command)
    int channel = 0;     // 1-16; 0: any
    // The port it was learned on: a controller's own port, read by the editor (Settings > Controllers), or
    // "" for any port, the host's stream included. A binding of a port is heard only on that port.
    std::string port = {};
    double lo = 0, hi = 1;  // the part of the slider's travel the controller covers (0-1)
    bool invert = false;
    MidiTakeover takeover = MidiTakeover::Jump;
    MidiEncoder encoder = MidiEncoder::Absolute;
    bool momentary = false;  // button: clicked on the press and again on the release (held), otherwise on the press
    bool feedback = true;    // the value sent back to the controller (when a port is chosen)
    // Host parameter the slider wrote when it was last moved by this key (-1: none known, or not one to one), and the
    // slider's range then: the processor moves it alone while the editor is closed.
    int param = -1;
    double smin = 0, smax = 1;
    bool operator==(const MidiBinding&) const = default;
};
using MidiMap = std::vector<MidiBinding>;  // in learning order

// Key of a message as it is learned (3 bytes, PC and AT use the first two): CC (except 120-127), note on or off, pitch
// bend, channel pressure, Program Change ("PC<n>" for a button, "PC" for a slider); nullopt for the others. Message
// thread (allocates the string).
std::optional<std::string> midiKey(const std::array<uint8_t, 3>& message, bool range = false);
// Kind of a key: 0 CC, 1 Note, 2 PB, 3 AT, 4 PC (any program), 5 PC<n>, 6 CC14_<n>, 7 NRPN<n>; -1 not a key. n gets
// the number.
int midiKeyKind(std::string_view key, int& n) noexcept;
// Text of a key and channel for the window and the tips ("CC 74", "Note C2", "Pitch bend", "NRPN 1234", "CC 1+33").
std::string midiKeyText(std::string_view key);

// Tolerant reading (invalid entry ignored, unreadable text: empty map); the prototype's object of keys is read too.
MidiMap parseMidiMap(std::string_view json);
std::string dumpMidiMap(const MidiMap& map);
// Learns `key` on `channel` for a control. Not stacked: every binding of that key and channel goes, the new one takes
// the place of the first (midiMap[key] = ...). Stacked (several controls on one key): a binding of the same control
// is replaced, another control is added.
// A binding is identified by its key, channel and port.
void bindMidi(MidiMap& map, std::string_view key, std::string id, bool range, int channel = 0, bool stack = false,
              std::string_view port = {});
// Whether binding b hears `key` on `channel` (1-16; 0 matches any binding) from `port` ("" the host's stream, which
// only the bindings of any port hear).
bool midiHeard(const MidiBinding& b, std::string_view key, int channel, std::string_view port = {}) noexcept;
// First binding of `key` heard on `channel` from `port`, nullptr if none.
const MidiBinding* findMidi(const MidiMap& map, std::string_view key, int channel = 0, std::string_view port = {}) noexcept;
// Every binding of `key` heard on `channel` from `port`, by index.
std::vector<int> findAllMidi(const MidiMap& map, std::string_view key, int channel, std::string_view port = {}) noexcept;
// The map in use: those of `first` and those of `second` whose key, channel and port `first` does not have.
MidiMap mergeMidiMaps(const MidiMap& first, const MidiMap& second);

// A controller value of a binding as a fraction of the slider's travel: from the controller's fraction (0-1) through
// the range and the direction.
double midiToTravel(const MidiBinding& b, double v) noexcept;
// And back, for the feedback: the slider's fraction as the controller's (clamped to 0-1).
double travelToMidi(const MidiBinding& b, double t) noexcept;
// Step of a relative encoder from a 7-bit value (0 for Absolute).
int midiEncoderStep(MidiEncoder e, int v) noexcept;

// What a binding remembers between two messages: the controller's last value, the travel it last gave the control
// (to tell a move made elsewhere), whether a pickup caught up, whether a scaled takeover is still catching up, whether
// a button is held, and the last value sent back to the controller.
struct MidiFollow {
    // set: the travel asked; landed: where the control ended up (snapped to its step), to tell a move made elsewhere
    // while the steps of an encoder still add up on `set`.
    double last = -1, set = -1, landed = -1;
    bool picked = false, scaling = false, on = false;
    int sent = -1;
};
// New travel (0-1) of a slider now at `cur` from the controller's value v (0-1), by the takeover; nullopt while a
// pickup waits for the knob to reach the control.
std::optional<double> midiAbsolute(const MidiBinding& b, MidiFollow& f, double cur, double v) noexcept;
// New travel from a relative step (an encoder's or an NRPN increment): 1/127 of the range per step.
double midiRelative(const MidiBinding& b, MidiFollow& f, double cur, int step) noexcept;

// One event decoded from the messages: a key, its channel (1-16), its value (0-1), and for a relative message (NRPN
// increment, decrement) a step instead; raw: the 7-bit value of a CC (for the relative encoders), -1 otherwise.
struct LearnEvent {
    std::string key;
    int channel = 1;
    double value = 0;
    int step = 0;   // NRPN increment (+1) or decrement (-1); the value is unused then
    int raw = -1;
    bool off = false;  // note off
    std::string port = {};  // the controller's port it came from ("" the host's stream)
};

// Message thread: keeps what the MIDI messages of each channel spread over several of them (the NRPN chosen, the data
// MSB, the MSB of each 14-bit CC) and turns each message into its events: the plain key, and the NRPN or the 14-bit
// CC it completes.
class MidiDecoder {
public:
    std::vector<LearnEvent> decode(const std::array<uint8_t, 3>& message);
    // An NRPN is being chosen on this channel (CC 99/98 seen, no data yet): learning waits for its data.
    bool nrpnPending(int channel) const noexcept;
    void reset();

private:
    struct Channel {
        int nrpn = -1;     // NRPN chosen (-1: none, or an RPN)
        int paramMsb = -1, paramLsb = -1;
        int dataMsb = 0;
        bool dataSeen = false;  // data sent since the NRPN was chosen
        std::array<int8_t, 32> msb{};  // last MSB of each CC 0-31
    };
    std::array<Channel, 16> ch_{};
};

// Whether a button acts on this event: on the press (rising edge: a note played, a value from 64), and on the release too when it is held
// (momentary); a Program Change of its program, an NRPN increment or a step of an encoder always press it.
bool midiButton(const MidiBinding& b, MidiFollow& f, const LearnEvent& e) noexcept;

// The learned keys for MidiCapture, per channel: CCs and notes, and whether pitch bend, pressure and Program Change are
// learned (invalid keys are left out; a binding on any channel sets all 16).
struct MidiKeys {
    std::array<std::bitset<128>, 16> cc, notes;
    std::bitset<16> bend, pressure, program;
    bool operator==(const MidiKeys&) const = default;
    // Any channel (tests): CC n and note n on every channel.
    bool anyCc(int n) const noexcept;
    bool anyNote(int n) const noexcept;
    // Whether a channel message is one of these keys (a CC of a 14-bit CC or of an NRPN included), review.
    bool hears(const std::array<uint8_t, 3>& message) const noexcept;
};
// Message thread: computed after each change of the map, then handed to MidiCapture::set. A 14-bit CC takes its MSB and
// its LSB, an NRPN the CCs 6, 38, 96 to 99 of its channel.
// `port`: the keys heard from that controller's port, its own bindings and those of any port (review,
// B1); "" the host's stream, which hears only those of any port.
MidiKeys midiKeys(const MidiMap& map, std::string_view port = {});

// Written on the message thread, read on the audio thread: each set of 128 keys of a channel lives in two atomic
// 64-bit words, so that both threads reach it without a lock.
class MidiCapture {
public:
    // Message thread: learned keys, armed control (every learnable message goes to the interface until it disarms).
    void set(const MidiKeys& keys, bool armed) noexcept;
    void disarm() noexcept { armed_.store(false, std::memory_order_release); }
    bool armed() const noexcept { return armed_.load(std::memory_order_acquire); }

    // Audio thread, without lock or allocation: true if the message goes to the interface.
    bool claim(const uint8_t* data, int size) noexcept;

private:
    static bool test(const std::array<std::atomic<uint64_t>, 32>& bits, int ch, int n) noexcept;

    std::array<std::atomic<uint64_t>, 32> cc_{}, notes_{};  // channel c, key n: bit n % 64 of word 2c + n / 64
    std::atomic<uint64_t> other_{0};  // bits 0-15 pitch bend, 16-31 pressure, 32-47 Program Change, per channel
    std::atomic<bool> armed_{false};  // a control waits for its message
};

}  // namespace stym::plugin
