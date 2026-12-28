// STYM2149 — plugincore: controllers described by files
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Indus, 19/11/2026 14:15-15:04 (Paris): controllers driven by the files of a folder, JSON and Lua, both in the 0.9.0.
// A controller is a folder holding controller.json (required) and controller.lua (optional): the JSON says what is
// fixed (the ports it is recognised by, the messages sent when it opens and closes, its MIDI map in the fields of the
// MIDI Map window, its grid of pads for the Session view and their colours), the script what a table cannot
// (plugincore/ControllerScript.h). The factory controllers are embedded (src/plugincore/controllers, cmake/
// Controllers.cmake); the user's folder (Host::controllersFolder) adds its own, one with the id of a factory one
// replacing it. Without JUCE and without files: the text is read here, the host lists and reads the folders.
//
// controller.json (format 1):
//   { "format": 1, "id": "launchpad-x", "name": "Launchpad X", "vendor": "Novation",
//     "ports": { "in": ["Launchpad X"], "out": ["Launchpad X"] },        // parts of port names, any case
//     "init": ["F0 00 20 29 02 0C 0E 01 F7"], "exit": [...],              // messages in hexadecimal
//     "map": [ { "key": "CC16", "id": "mixFad0", "range": true, "encoder": "twos" }, ... ],
//     "grid": { "rows": 8, "cols": 8, "channel": 1, "notes": { "first": 11, "rowStep": 10 },   // or [[top row], ...]
//               "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 5, "stopping": 5 },
//               "trackColors": [5, 9, 13, ...], "pulseChannel": 3, "scenes": false, "navigation": false,
//               "patterns": false,
//               "buttons": { "scenes": ["CC89", ...], "tracks": ["CC101", ...], "stop": "CC8", "mute": "CC2",
//                            "solo": "CC3", "arm": "CC1", "volume": "CC4", "pan": "CC5", "sends": "CC6",
//                            "shift": "CC90", "session": "CC93", "delete": "CC60", "duplicate": "CC50",
//                            "quantize": "CC40", "record": "CC10", "stopAll": "CC19", "dim": 1 } },  //
//     "script": "controller.lua" }
// map: "key" as MidiBinding::key, "id" the control, "range", "channel" (0 any), "lo", "hi", "invert", "takeover"
// (jump, pickup, scale), "encoder" (absolute, offset, twos, sign), "momentary", "feedback".
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/GridController.h"
#include "plugincore/MidiLearn.h"

namespace stym::plugin {

struct ControllerDef {
    std::string id, name, vendor;
    std::string folder;   // its folder in the user's (full path); empty for a factory controller
    std::vector<std::string> inPorts, outPorts;
    std::vector<std::vector<uint8_t>> init, exit;
    MidiMap map;
    std::optional<GridLayout> grid;
    bool scenes = false, navigation = false;  // the grid's options (SessionWindow)
    bool patterns = false;                    // the pads on whole patterns, "patterns": true
    // The controller's screen: "display" { "name": "F0 ... {text} F7", "value": "...", "width": 16 }, the
    // message of each line, {text} standing for its characters (7-bit, the others as '?', cut or padded with spaces to
    // `width`); sent with the name and the value of a knob turned or of a page chosen. Empty: no screen.
    struct Display {
        std::vector<int> name, value;  // the bytes, kText for {text}
        int width = 16;
        // A graphic screen drawn by STYM2149: "fire", the Akai Fire's 128 x 64 OLED, 8 lines of 16
        // characters in the GEM 8 x 8 font (the mode, the track, the pattern, the knob turned, the tempo).
        std::string screen;
        static constexpr int kText = -1;
        bool operator==(const Display&) const = default;
    };
    std::optional<Display> display;
    // "screen": true: the port of a keyboard's screen (the Launchkey's DAW port), opened by itself with the
    // role Screen when no other role is given to it: its grid left out, its script told stym.role() == "screen".
    bool screen = false;
    std::string scriptName;  // "controller.lua"; empty without a script
    // How far the file was tried on the device (Indus, 13/12/2026 14:29-14:31): "status": "documentation", or
    // { "level": "tested" | "partly" | "pending" | "documentation", "date": "2026-12-20", "by": "Indus",
    // "firmware": "1.2", "note": "..." }. Pending: to test, by "by". Shown in Settings > Controllers and in the
    // manual's table (tools/docs/controller_table.py).
    struct Status {
        enum class Level { Documentation, Pending, Partly, Tested } level = Level::Documentation;
        std::string date, by, firmware, note;
        bool operator==(const Status&) const = default;
    };
    Status status;
    std::string script;      // its text
    std::string json;        // the text of controller.json, as read
    bool factory() const noexcept { return folder.empty(); }
    // "Tested", "Partly tested", "To test", "From the documentation" (the words of the Settings, translated there).
    static const char* statusWord(Status::Level l) noexcept;
    // Its details in English: "Tested on 2026-12-20 by Indus, firmware 1.2"; empty for the documentation's.
    std::string statusDetails() const;
};

// controller.json read; nullopt and the reason (with its line when the text is not JSON) otherwise. The script's text
// is not read here.
std::optional<ControllerDef> parseController(std::string_view text, std::string& error);
// "F0 00 20 29 F7", "90 3C 7F" (spaces optional): the bytes; nullopt if it is not hexadecimal bytes, a status byte
// first.
std::optional<std::vector<uint8_t>> parseMidiHex(std::string_view text);
std::string midiHex(const std::vector<uint8_t>& bytes);
// A line of a controller's screen: the message with {text} replaced by `text`; empty when it has none.
std::vector<uint8_t> displayMessage(const std::vector<int>& message, std::string_view text, int width);
// How well a port's name matches the patterns: the length of the longest one it contains (any case), 0 for none.
size_t controllerMatch(const std::vector<std::string>& patterns, std::string_view port) noexcept;
// The controller for a port (nullptr: none): the best match of ports.in.
const ControllerDef* controllerForPort(const std::vector<ControllerDef>& list, std::string_view port) noexcept;
const ControllerDef* controllerById(const std::vector<ControllerDef>& list, std::string_view id) noexcept;

// A controller in one file to exchange (Indus, 13/12/2026 14:20), ".stymctl": a JSON object
// { "stymctl": 1, "id", "name", "author", "files": { "controller.json": "...", "controller.lua": "..." } }. Its
// controller.json gets the name and the author given; the ports are its patterns, never the user's ports or roles.
struct ControllerPack {
    std::string id, name, author;
    std::string json, lua;  // the files' texts (lua empty without a script)
    std::string scriptName;  // the script's file name, as controller.json names it (review of #79)
};
std::string packController(const ControllerDef& d, const std::string& name, const std::string& author);
// Read back: nullopt and the reason if it is not a .stymctl, or its controller.json does not read, or its script
// is missing or extra; the id a plain file name.
std::optional<ControllerPack> unpackController(std::string_view text, std::string& error);
// The pack kept beside one of the same id ("Keep both"): the first free id <id>-2, -3... and " (2)" after its name.
void renameControllerPack(ControllerPack& p, const std::vector<ControllerDef>& list);

// The embedded files, by folder (cmake/Controllers.cmake).
struct FactoryControllerFile {
    std::string folder, json, lua;
};
std::vector<FactoryControllerFile> factoryControllerFiles();
// The factory controllers read (each parses: the tests check it).
const std::vector<ControllerDef>& factoryControllers();

// A folder's controller (its controller.json and the script it names, as read by the host; `folder` its path): the
// controller, or nullopt and the reason.
std::optional<ControllerDef> readController(const std::string& folder, std::string_view json,
                                            const std::optional<std::string>& script, std::string& error);
// The list shown: the factory ones, each replaced by the user's of the same id, then the user's others, by name.
std::vector<ControllerDef> mergeControllers(std::vector<ControllerDef> user);

}  // namespace stym::plugin
