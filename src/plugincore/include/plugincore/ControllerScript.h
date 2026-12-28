// STYM2149 — plugincore: the Lua script of a controller
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// controller.lua (plugincore/Controllers.h), run by Lua 5.4.7 (third_party/lua) on the message thread, never on the
// audio thread. Only the base, coroutine, string, table, math and utf8 libraries are opened (no io, os, package,
// debug, nor load, loadfile, dofile, require): a script reaches nothing but the functions of `stym` below. Each call
// has a budget of instructions and the state a ceiling of memory: past them, the call stops with an error, the
// script is put aside (failed(), error()) and the controller's JSON goes on alone.
//
// The script's functions, all optional: init() when the port opens, exit() before it closes, on_midi(m) for each
// message read (true: handled, the map and the grid do not see it; m.kind "note_on", "note_off", "cc", "pb", "at",
// "poly_at", "pc", "sysex" or "other", m.channel 1-16, m.number, m.value, m.bytes), on_tick() about 30 times a second,
// on_state() when the transport, the pattern, the track or the Session's cells change, on_lights(l) instead of the
// JSON's lights (l.rows, l.cols, l.blink, l.pulse 0-7, l[i] = {state = "off"/"clip"/"playing"/"queued"/"stopping"/
// "recording"/"recqueued", color = 0-16, and the JSON's colour of it: velocity, channel, rgb = 0xRRGGBB} row by
// row from the top, from 1).
// `stym`: send(b1, b2, b3...), send_sysex("F0 ... F7" or a table), get(id), set(id, v), press(id), log(text),
// time(), store(key, text), load(key), track_rgb(color) (r, g, b 0-255); stym.transport play(), stop(), record(),
// playing(), recording(), position() (bar, step); stym.song pattern(), set_pattern(n), track(), set_track(n),
// tracks(); stym.session launch(t, r), stop(t), scene(r), state(t, r), bank(), set_bank(n), rows(), cols(); stym.grid
// rows(), cols(), note(c, r), press(c, r), release(c, r), rgb(c, r, red, green, blue), light(state, color, blink,
// pulse, button) (velocity, channel, rgb from the JSON's table of colours); stym.mixer volume(t),
// set_volume(t, v), mute(t), set_mute(t, on), solo(t), set_solo(t, on), bank(), set_bank(first) (the bank of 8 the
// Mackie surface and the strips "@n" follow). stym.window() ("session", "tracker", "sequencer", "pianoroll",
// "synth" or "none": the window in front the grid follows); stym.frame col(), row(), cols(), rows() (the frame of the
// grid on that window: its first column and row, its size), can_move(dx, dy), move(dx, dy) (by half the pads, as the
// arrows); stym.knobs page(), set_page(n), pages(), name(n) (the page of the knobs "knob@n"). on_param(name,
// value) when a knob of a page or a strip of the bank moves, or a page is chosen (its name and value as text, for
// the controller's screen). stym.param(id): the name and the value of a control as text, both "" when it has
// none. The states of a cell: "empty", "clip", "playing", "queued", "stopping",
// "recording", "recqueued". Tracks, patterns, rows and columns count from 0, values 0 to 1.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "plugincore/GridController.h"

struct lua_State;

namespace stym::plugin {

// What a script acts on, given by the editor (pluginui::ControllerLink); by default, nothing.
class ControllerApi {
public:
    virtual ~ControllerApi() = default;
    virtual void send(const std::vector<uint8_t>& /*message*/) {}
    // A message played as a keyboard's: its notes, pitch bend and pressure to the track played from the
    // keyboard, its other controls to the MIDI map; a controller's own keyboard mode (the Exquis's Notes).
    virtual void keyboard(const std::vector<uint8_t>& /*message*/) {}
    virtual std::optional<double> get(const std::string& /*id*/) { return std::nullopt; }
    virtual bool set(const std::string& /*id*/, double /*value*/) { return false; }
    virtual bool press(const std::string& /*id*/) { return false; }
    virtual void log(const std::string& /*text*/) {}
    virtual double timeMs() { return 0; }
    virtual std::string load(const std::string& /*key*/) { return {}; }
    virtual void store(const std::string& /*key*/, const std::string& /*value*/) {}
    // Transport
    virtual void play() {}
    virtual void stop() {}
    virtual void record() {}
    virtual bool playing() { return false; }
    virtual bool recording() { return false; }
    virtual bool metronome() { return false; }  // the metronome heard
    virtual std::pair<int, int> position() { return {0, 0}; }  // bar, step from 0
    // Patterns and tracks
    virtual int pattern() { return 0; }
    virtual void setPattern(int /*n*/) {}
    virtual int track() { return 0; }
    virtual void setTrack(int /*t*/) {}
    virtual int tracks() { return 0; }
    virtual std::string patternName(int /*pattern*/) { return {}; }  // as STYM2149 shows it, "A1"
    virtual bool patternUsed(int /*pattern*/) { return false; }  // a note, a command or a BPM in it
    virtual std::string trackName(int /*track*/) { return {}; }
    // A track that plays something: in the project, On, a note in one of its patterns (the lights of the
    // tracks that play nothing off).
    virtual bool trackUsed(int track) { return track >= 0 && track < tracks(); }
    // Session
    virtual void launch(int /*track*/, int /*row*/) {}
    virtual void stopTrack(int /*track*/) {}
    virtual int playingClip(int /*track*/) { return -1; }  // the row a track plays, -1 none
    virtual void scene(int /*row*/) {}
    virtual std::string cellState(int /*track*/, int /*row*/) { return "empty"; }
    virtual int bank() { return 0; }
    virtual void setBank(int /*bank*/) {}
    virtual int sessionRows() { return 0; }
    virtual int sessionCols() { return 0; }
    // Grid of the controller
    virtual GridLayout gridLayout() { return {}; }
    virtual void padPress(int /*col*/, int /*row*/, int /*velocity*/) {}  // 1-127 (stym.grid.press's 3rd)
    virtual void padRelease(int /*col*/, int /*row*/) {}
    // Sends every pad's light again (after the controller lost them, e.g. leaving its own settings page).
    virtual void refreshLights() {}
    // Mixer
    virtual double volume(int /*track*/) { return 0; }
    virtual void setVolume(int /*track*/, double /*v*/) {}
    virtual bool mute(int /*track*/) { return false; }
    virtual void setMute(int /*track*/, bool /*on*/) {}
    virtual bool solo(int /*track*/) { return false; }
    virtual void setSolo(int /*track*/, bool /*on*/) {}
    // the frame of the grid on the window in front (its first column and row there, its columns and rows),
    // whether it can move by (dx, dy) and moving it; the window in front ("session", "tracker", "sequencer",
    // "pianoroll", "synth" or "none"); the first track of the Mixer's bank of 8; the knobs' page.
    virtual std::array<int, 4> frame() { return {0, 0, 0, 0}; }
    virtual bool frameCanMove(int /*dx*/, int /*dy*/) { return false; }
    virtual void moveFrame(int /*dx*/, int /*dy*/) {}
    virtual void placeFrame(int /*col*/, int /*row*/) {}               // its first cell there
    virtual bool hold(const std::string& /*button*/, bool /*on*/) { return false; }  // a grid button held
    virtual bool canUndo() { return false; }
    virtual bool canRedo() { return false; }
    virtual int trackColor(int /*track*/) { return 0; }   // 0 none, 1-16 the palette's
    virtual int notePlaying() { return -1; }              // the MIDI note the current track plays, -1 none
    virtual double tempo() { return 120; }                // BPM
    virtual void setTempo(double /*bpm*/) {}
    virtual std::pair<int, int> keyScale() { return {0, 0}; }  // the keyboard's scale (index of Settings > Controllers) and root
    virtual void setKeyScale(int /*scale*/, int /*root*/) {}
    virtual std::string window() { return "none"; }
    // "controller", or "screen" for a port opened only for its screen beside a keyboard.
    virtual std::string role() { return "controller"; }
    virtual int mixerBank() { return 0; }
    virtual int mixerWidth() { return 8; }  // the bank's tracks on this controller, its Master fader(s) aside
    virtual void setMixerBank(int /*first*/) {}
    virtual int knobPage() { return 0; }
    virtual void setKnobPage(int /*page*/) {}
    virtual int knobPages() { return 0; }
    virtual std::string knobPageName(int /*page*/) { return {}; }
    // A control's name and value as STYM2149's bubble shows them ("Volume 3", "12"), for a script's screen when it
    // moves the control itself (on_param is not called from inside the script's own calls).
    virtual std::pair<std::string, std::string> param(const std::string& /*id*/) { return {}; }
};

class ControllerScript {
public:
    static constexpr long kBudget = 5'000'000;           // instructions a call may run
    static constexpr size_t kMemory = 32u << 20;         // bytes the state may hold

    explicit ControllerScript(ControllerApi& api);
    ~ControllerScript();
    ControllerScript(const ControllerScript&) = delete;
    ControllerScript& operator=(const ControllerScript&) = delete;

    // Runs the script's text (its definitions); false and error() when it does not compile or fails.
    bool load(std::string_view source, const std::string& name = "controller.lua");
    bool has(const char* function) const;
    // The calls; nothing once failed. onMidi: true when the script handled the message; onLights: true when the
    // script has on_lights (it lit the pads itself).
    void init();
    void exit();
    bool onMidi(const std::vector<uint8_t>& message);
    void onTick();
    void onState();
    bool onLights(const GridLights& lights, const GridTints& tints, int rows, int cols, bool blinkOn, int pulse = 0);
    // A knob turned or a page chosen: on_param(name, value), for the controller's screen.
    void onParam(const std::string& name, const std::string& value);

    bool failed() const noexcept { return failed_; }
    const std::string& error() const noexcept { return error_; }
    ControllerApi& api() noexcept { return api_; }

    // Called by the allocator and the hook (internal).
    size_t used_ = 0;
    long steps_ = 0;

private:
    // Calls the global function `name` with the `args` values pushed on the stack; its first result as a boolean.
    bool call(const char* name, int args, bool* result = nullptr);
    void fail(std::string why);

    ControllerApi& api_;
    lua_State* L_ = nullptr;
    bool failed_ = false;
    std::string error_;
};

}  // namespace stym::plugin
