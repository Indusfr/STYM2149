# STYM2149 controllers: controller.json and the Lua API

*Version 0.9.0. French version: [CONTROLLERS.fr.md](CONTROLLERS.fr.md).*

STYM2149 drives MIDI controllers from files: a folder per controller, holding a `controller.json` (required) and a
`controller.lua` (optional). The JSON describes what is fixed: the ports the controller is recognised by, the messages
sent when it opens and closes, its MIDI map, its grid of pads for the Session view and their colours. The script
handles what a table cannot: modes, pages, displays, buttons with lights of their own.

A controller with only its JSON works. Most of the factory controllers have no script.

## 1. Where the files are

- **Factory controllers** are built into STYM2149 (application and plugins), read only.
- **Your controllers** go in the `Controllers` folder beside STYM2149's settings:
  - Windows: `%APPDATA%\STYM2149\Controllers\`
  - macOS: `~/Library/Application Support/STYM2149/Controllers/`
  - Linux: `~/.config/STYM2149/Controllers/`

  (`STYM2149 Synth` and `STYM2149 Player` for the other applications.)
- One folder per controller, any name: `Controllers/my-pad/controller.json`.
- A folder of yours with the `id` of a factory controller replaces it.
- STYM2149 reads the folder again on its own when a file changes (every 2 seconds), or at once with **Reload
  controller files**.

All of this is in the Session window, under the controller button (the port's menu):

| Entry | What it does |
|---|---|
| Controller file | The file used for the open port: *Automatic* (the file whose ports match), *None*, or any file. Your own files end with `*`. |
| Reload controller files | Reads the folder again now. |
| Open the controllers folder | Shows the folder in the system's file manager. |
| Copy this file to my folder | Copies the factory file in use (and its script) to `Controllers/<id>/`, to start from it. |
| Script: ... | The script's state; opens its last messages (`print`, `stym.log`) and its error, and the files that do not read. |

The MIDI map window's **Presets** menu lists the maps of all the controllers, factory and yours.

## 2. controller.json

```json
{
  "format": 1,
  "id": "launchpad-x",
  "name": "Launchpad X",
  "vendor": "Novation",
  "ports": { "in": ["LPX MIDI", "Launchpad X"], "out": ["LPX MIDI"] },
  "init": ["F0 00 20 29 02 0C 0E 01 F7"],
  "exit": ["F0 00 20 29 02 0C 0E 00 F7"],
  "map": [
    { "key": "CC16", "id": "mixFad0", "range": true, "encoder": "twos" },
    { "key": "Note51", "id": "cmd:playStop" }
  ],
  "grid": {
    "rows": 8, "cols": 8, "channel": 1,
    "notes": { "first": 11, "rowStep": 10 },
    "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 21, "stopping": 5 },
    "trackColors": [5, 9, 8, 13, 17, 21, 29, 33, 37, 41, 45, 49, 53, 57, 11, 2],
    "pulseChannel": 3,
    "rgb": { "message": "F0 00 20 29 02 0C 03 03 {note} {r} {g} {b} F7", "max": 127 },
    "scenes": false,
    "navigation": false
  },
  "script": "controller.lua"
}
```

### Top level

| Field | Required | Meaning |
|---|---|---|
| `format` | no (1) | Version of the format. This version reads 1. |
| `id` | yes | Unique name, for example `vendor-model`. A folder of yours with a factory `id` replaces that controller. |
| `name` | yes | Name shown in the menus and above the pads. |
| `vendor` | no | Shown before the name in the menus. |
| `ports` | no | `in` and `out`: parts of port names, any letter case. The file whose `in` contains the port's name (the longest match) is chosen automatically. A text or a list of texts. |
| `init` | no | Messages sent when the port opens: a SysEx or short messages, in hexadecimal (`"F0 ... F7"`, `"B0 00 7F"`). |
| `exit` | no | Messages sent before the port closes. |
| `map` | no | The controller's MIDI map (below). |
| `grid` | no | The pads of the Session view (below). Without it the controller draws no pads. |
| `script` | no | Name of the Lua script, in the same folder. |

### map

Each entry binds one MIDI key to one control, with the fields of the MIDI map window:

| Field | Meaning |
|---|---|
| `key` | `CC74`, `Note36`, `PB` (pitch bend), `AT` (channel pressure), `PC` (program change, its value), `PC5` (that program), `CC14_1` (14-bit CC: CC 1 and 33), `NRPN1234`. |
| `id` | The control: a control's id (`vol`, `ef`, `mixFad0`, `mixPan3`, `mixMute2`...), a menu entry `menu:<title>/<entry>`, or a command: `cmd:playStop`, `cmd:stop`, `cmd:record`, `cmd:nextPattern`, `cmd:prevPattern`, `cmd:nextTrack`, `cmd:prevTrack`, `cmd:undo`, `cmd:redo`, `cmd:panic`. The MIDI map window shows each control's id. |
| `range` | `true` for a slider (the value moves it), otherwise a button (pressed). |
| `channel` | 1 to 16, 0 for any (default). |
| `lo`, `hi` | The part of the slider's travel the controller covers, 0 to 1. |
| `invert` | Reverses the direction. |
| `takeover` | `jump` (default), `pickup`, `scale`. |
| `encoder` | `absolute` (default), `offset` (64 +/-), `twos` (two's complement: 1 up, 127 down), `sign`. |
| `momentary` | A button acts on the press and again on the release. |
| `feedback` | Sends the value back when a feedback port is chosen (default `true`). |

The map of the controller's file acts on the messages of the controller's port (the Session's port). Your own MIDI
map (MIDI learn) goes on acting on the main MIDI input.

### grid

| Field | Meaning |
|---|---|
| `rows`, `cols` | Size of the grid in pads, 1 to 16 each. |
| `channel` | Channel the lights are sent on (1-16). Pads are read on any channel. |
| `notes` | `{ "first": n, "rowStep": s }`: the bottom left pad is `first`, each row above is `s` higher (default `cols`). Or the full list, one list per row **from the top**: `[[54, 55, ...], [70, ...]]`. |
| `colors` | Velocity sent for each light: `off`, `clip` (a clip), `playing`, `queued` (blinks while waiting to start), `stopping` (blinks while waiting to stop). |
| `trackColors` | 16 velocities, one per track colour (Red, Orange, Amber, Yellow, Lime, Green, Teal, Cyan, Sky, Blue, Indigo, Violet, Magenta, Pink, Brown, Grey), `-1` for none. A clip is then lit in its track's colour. |
| `pulseChannel` | Channel a playing clip is sent on in its colour (0: none, `colors.playing` instead). The Launchpads pulse on channel 3, the Push 2/3 and APC mk2 on channels 7 to 11. |
| `rgb` | RGB lights by a message of the controller's: `message` with `{note}`, `{index}` (pad from the top left, row by row, from 0), `{r}`, `{g}`, `{b}`; `max` the highest value of a colour (127 by default). With it, a clip shows its track's colour dimmed, a playing clip at full, waiting clips blink. |
| `scenes` | The last column launches the scenes (the rows). |
| `navigation` | The top row's first six pads: bank -, bank +, tracks -, tracks +, stop all, arrangement. |
| `patterns` | The pads on whole patterns (**Pads: patterns**, below) until the user chooses. |

A pad stands for a cell of the Session: its column a track, its row a pattern of the bank shown.

## 3. controller.lua

The script is Lua 5.4. It defines functions that STYM2149 calls; all are optional.

| Function | Called |
|---|---|
| `init()` | When the port opens, after the `init` messages. |
| `exit()` | Before the port closes, before the `exit` messages. |
| `on_midi(m)` | For each message read on the port. Return `true` when the script handled it: the JSON map and the pads then do not see it. |
| `on_tick()` | About 30 times a second. |
| `on_state()` | When the transport, the pattern, the focused track or the Session's cells change. |
| `on_lights(l)` | Instead of the JSON's lights: the script lights the pads itself. |

`m` (on_midi): `m.kind` (`"note_on"`, `"note_off"`, `"cc"`, `"pb"`, `"at"`, `"poly_at"`, `"pc"`, `"sysex"`,
`"other"`), `m.channel` (1-16), `m.number` (note or CC), `m.value` (velocity, CC value, 0-16383 for pitch bend),
`m.bytes` (the bytes, from 1).

`l` (on_lights): `l.rows`, `l.cols`, `l.blink` (phase of the blinking), and `l[i]` for each pad, row by row from the
top left, from 1: `l[i].state` (`"off"`, `"clip"`, `"playing"`, `"queued"`, `"stopping"`) and `l[i].color` (track
colour 1-16, 0 for none).

### The `stym` API

Tracks, patterns, rows and columns count from 0; values go from 0 to 1.

| Function | What it does |
|---|---|
| `stym.send(b1, b2, ...)` | Sends a message on the controller's port. Also `stym.send("90 3C 7F")` or a table of bytes. |
| `stym.send_sysex(...)` | Same, for a SysEx (`"F0 ... F7"`). |
| `stym.get(id)` | A control's value (0-1; a button 0 or 1), `nil` if there is none. |
| `stym.set(id, v)` | Moves a slider to `v`. |
| `stym.press(id)` | Presses a button, a `menu:` entry or a `cmd:` command. |
| `stym.log(...)`, `print(...)` | Writes to the script's messages (menu *Script*). |
| `stym.time()` | Time in milliseconds. |
| `stym.store(key, text)`, `stym.load(key)` | Keeps a text in STYM2149's settings, for this controller. |
| `stym.track_rgb(c)` | The RGB (0-255 each) of track colour `c` (1-16). |
| `stym.transport.play()`, `.stop()`, `.record()` | The transport. |
| `stym.transport.playing()`, `.recording()` | Its state. |
| `stym.transport.position()` | Bar and step. |
| `stym.song.pattern()`, `.set_pattern(n)` | The pattern edited (0-255). |
| `stym.song.track()`, `.set_track(t)`, `.tracks()` | The focused track, the number of tracks. |
| `stym.session.launch(t, p)` | Launches pattern `p` on track `t` (stops it when the cell is empty). |
| `stym.session.stop(t)`, `.scene(p)` | Stops a track; launches a scene. |
| `stym.session.state(t, p)` | `"empty"`, `"clip"`, `"playing"`, `"queued"`, `"stopping"`. |
| `stym.session.bank()`, `.set_bank(b)` | The bank shown. |
| `stym.session.rows()`, `.cols()` | Patterns and tracks shown in the window. |
| `stym.grid.rows()`, `.cols()` | The controller's grid. |
| `stym.grid.note(c, r)` | The note of a pad. |
| `stym.grid.press(c, r)`, `.release(c, r)` | Acts as that pad (a cell, a scene, the navigation). |
| `stym.grid.rgb(c, r, red, green, blue)` | Lights a pad in RGB (0-255) by the JSON's `grid.rgb` message. |
| `stym.grid.refresh()` | Sends every pad's light again after the messages being read (the controller lost them, e.g. leaving its own settings page). |
| `stym.mixer.volume(t)`, `.set_volume(t, v)` | A track's fader. |
| `stym.mixer.mute(t)`, `.set_mute(t, on)`, `.solo(t)`, `.set_solo(t, on)` | Mute and solo. |

### Limits

- Only Lua's `string`, `table`, `math`, `utf8` and `coroutine` libraries and the base functions are there. There is no
  `io`, `os`, `package`, `debug`, `require`, `load`, `loadfile`, `dofile`, `pcall` or `xpcall`: a script cannot read or
  write files nor start a program, nor catch the error that stops it. `setmetatable` refuses a metatable with `__gc`.
- Each call may run 5 million instructions, and the script may hold 32 MB. Beyond that, or on any error, the script
  stops: its error shows on the desktop and in *Script: error...*, and the JSON (map, pads, lights) goes on alone.
  Fix the file: it is read again on its own.
- The script runs with the interface, never with the audio: a slow script slows the interface, not the sound.

## 4. Examples

### A grid of notes, JSON only

```json
{
  "id": "my-grid", "name": "My grid",
  "ports": { "in": ["My Grid"] },
  "grid": { "rows": 4, "cols": 4, "notes": { "first": 36 },
            "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 21, "stopping": 5 } }
}
```

### Pads in RGB by SysEx (Akai Fire)

```json
"grid": {
  "rows": 4, "cols": 16,
  "notes": [[54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69],
            [70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85],
            [86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101],
            [102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117]],
  "rgb": { "message": "F0 47 7F 43 65 00 04 {index} {r} {g} {b} F7", "max": 127 }
}
```

### A script: a button for the next bank, lights that follow the transport

```lua
local lit = {}

local function light(cc, value)
  if lit[cc] ~= value then      -- send only what changes
    lit[cc] = value
    stym.send(0xB0, cc, value)
  end
end

function on_midi(m)
  if m.kind == "cc" and m.number == 118 and m.value > 0 then
    stym.session.set_bank(stym.session.bank() + 1)
    return true                 -- handled
  end
  return false                  -- the JSON's map and the pads take it
end

function on_state()
  light(51, stym.transport.playing() and 3 or 1)
  light(53, stym.transport.recording() and 4 or 1)
end

function exit()
  for _, cc in ipairs({51, 53}) do stym.send(0xB0, cc, 0) end
end
```

## 5. Testing a file

1. Copy a factory file with *Copy this file to my folder*, or create `Controllers/<name>/controller.json`.
2. Open the Session window, choose the controller's port, then *Controller file*: yours ends with `*`.
3. Save the file: STYM2149 reads it again within 2 seconds and opens the port again with it.
4. A file that does not read is listed in *Script: ...* with the reason (the field and the expected value). A
   script's error gives its line: `controller.lua:12: attempt to index a nil value`.
5. `print(...)` in the script writes to the same list: use it to see the messages the controller sends.

A grid can also launch whole patterns instead of clips: **Pads: patterns** in the controller's menu of the Session puts each pad on a pattern, row by row from the first of the bank shown. **Pads: drums** puts 16 pads from the bottom left on the 8 Chipdrums and the 8 Digidrums, as the Drum pads channel. The grid works with the Session window closed too.

## 6. Factory controllers

| File | Map | Pads | Colours |
|---|---|---|---|
| Ableton Push 1 (User mode) | encoders, transport | 8 x 8 | palette |
| Ableton Push 2 / 3 (User mode) | encoders, transport | 8 x 8 | the 16 track colours set in its palette at the opening, pulsing |
| Akai APC mini | faders | 8 x 8 | green, red, yellow |
| Akai APC mini mk2 | faders | 8 x 8 | palette, pulsing |
| Akai APC40 mkII | faders, transport | 5 x 8 | palette, pulsing |
| Akai Fire | knobs, mutes, transport | 4 x 16 | RGB by SysEx; script for the transport lights |
| Arturia BeatStep (relative) | 8 encoders on the sound | - | - |
| Intuitive Instruments Exquis (Developer Mode) | 4 encoders on the sound, transport, undo/redo | 11 x 6 hexagonal pads (6 tracks) | the 16 track colours set in its palette at the opening; script for the buttons and after its settings |
| KORG nanoKONTROL2 | faders, knobs, transport | - | - |
| Native Instruments Maschine MK3 / + (MIDI mode) | 8 knobs on the sound | 4 x 4 | velocity |
| Native Instruments Maschine Studio (MIDI mode) | 8 knobs on the sound | 4 x 4 | velocity |
| Native Instruments Komplete Kontrol S49 / S61 / S88 MK2 (MIDI mode) | 8 knobs on the sound (CC 14-21) | - | - |
| Novation Launch Control XL | faders, pans | - | - |
| Novation FLkey 37 / 49 / 61 | 8 knobs on the sound (CC 21-28) | - | - |
| Novation Launchkey Mini MK4, Launchkey MK4 (25 to 88) | 8 knobs on the sound (CC 21-28) | - | - |
| Novation Launchpad, Launchpad S, Launchpad Mini (MK1, MK2; X-Y layout) | arrows: bank and track - / + | 8 x 8 | red, amber, green |
| Novation Launchpad MK2 (Session layout) | arrows: bank and track - / + | 8 x 8 | palette, pulsing |
| Novation Launchpad Pro (Programmer mode) | arrows, Record | 8 x 8 | palette |
| Novation Launchpad Mini MK3, X | arrows: bank and track - / +; X: Capture MIDI on Record | 8 x 8 | palette, pulsing, RGB by script |
| Novation Launchpad Pro MK3 | arrows, Play, Record, Stop Clip; track buttons 1-8 on the mutes | 8 x 8 | palette, pulsing, RGB by script |
| Yamaha RS7000 (keyboard on patterns) | CC 7 and 10 of channels 1-16: the tracks' faders and pans | its 16 white keys (E3 to F4) on 16 patterns; F#3 and G#3 the bank; script | none (a light would play its sounds) |

The palettes' velocities and the Maschine's pads (which depend on the template of NI's Controller Editor) are to check
on each device: a correction is a copy of the file in your folder.
