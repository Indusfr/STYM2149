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
//               "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 21, "stopping": 5 },
//               "trackColors": [5, 9, 13, ...], "pulseChannel": 3, "scenes": false, "navigation": false,
//               "patterns": false },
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
    std::string scriptName;  // "controller.lua"; empty without a script
    std::string script;      // its text
    std::string json;        // the text of controller.json, as read
    bool factory() const noexcept { return folder.empty(); }
};

// controller.json read; nullopt and the reason (with its line when the text is not JSON) otherwise. The script's text
// is not read here.
std::optional<ControllerDef> parseController(std::string_view text, std::string& error);
// "F0 00 20 29 F7", "90 3C 7F" (spaces optional): the bytes; nullopt if it is not hexadecimal bytes, a status byte
// first.
std::optional<std::vector<uint8_t>> parseMidiHex(std::string_view text);
std::string midiHex(const std::vector<uint8_t>& bytes);
// How well a port's name matches the patterns: the length of the longest one it contains (any case), 0 for none.
size_t controllerMatch(const std::vector<std::string>& patterns, std::string_view port) noexcept;
// The controller for a port (nullptr: none): the best match of ports.in.
const ControllerDef* controllerForPort(const std::vector<ControllerDef>& list, std::string_view port) noexcept;
const ControllerDef* controllerById(const std::vector<ControllerDef>& list, std::string_view id) noexcept;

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
