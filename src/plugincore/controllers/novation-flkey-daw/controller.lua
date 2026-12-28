-- FLkey 37 / 49 / 61 (the first generation) in DAW mode, working as with FL Studio (Indus, 13/12/2026 13:57;
-- redone after the facts of FL Studio's own FLkey script, read only, this generation does not speak as the
-- Launchkey MK4, whose messages the first file took).
--   Pads            the layout chosen on the FLkey (channel 16 CC 3): Channel Rack (a pad a track, chosen and heard,
--                   16 at a time), Sequencer (the Tracker in front, the 16 pads the lines of the current track),
--                   Patterns (a pad a pattern of the bank; Preset up/down the bank), Instrument (the pads play notes).
--   Pots            the layout chosen on the FLkey (channel 16 CC 9): Mixer volume (the bank's volumes), Plugin (the
--                   knobs' page), Mixer pan (the bank's pans), Channel volume / pan (the Channel Rack's 8 first
--                   tracks); channel 16 CC 21-28, absolute, by pickup.
--   Faders (49/61)  channel 16 CC 53-61 by the fader layout (CC 10): the bank's volumes and the Master, the knobs' page,
--                   the Channel Rack's volumes.
--   Channel Rack    (channel 1 CC 104 / 105) the current track; Shift: the Mixer and the Instruments windows.
--   Mixer < >       (CC 52 / 51) the Mixer's bank; Shift: the current track.
--   Preset up/down  (CC 106 / 107) the current track's instrument; Patterns: the bank; Shift + up: a new (empty)
--                   pattern, Shift + down: the current pattern cloned (FL's Clone).
--   Page < >        (CC 103 / 102) Sequencer: the lines shown; Instrument: the octave; Plugin: the knobs' page.
--   Solo/Mute       (CC 45) the buttons under the faders (CC 37-44) solo or mute the bank's tracks.
--   Scale           the FLkey's scale and root followed by the keyboard of STYM2149 (channel 16 CC 14-16).
--   The tempo       sent to the FLkey (its arpeggiator), SysEx 0A.
--   Lights          by SysEx 02 11 01 (FL's way): the pads' palette colours, the buttons'.
--   The screen      (49/61) the knob turned and its value, SysEx 09.
-- To check on the FLkey: everything (its messages are FL Studio's, not tried here).
local SKU = 0x11
local shift = false
local padMode = 2           -- 2 Channel Rack, 9 Instrument, 11 Sequencer, 12 Patterns; the others the FLkey's own
local potMode = 2           -- 1 Mixer volume, 2 Plugin, 3 Mixer pan, 4 Channel volume, 5 Channel pan
local faderMode = 1         -- 1 Mixer volume, 2 Plugin, 4 Channel volume
local rackFirst = 0         -- the first track of the Channel Rack's pads, by 16
local patBank = 0           -- the Patterns layout's bank of 16
local octave = 0            -- the Instrument layout's octave, -3 to +3
local soloMode = false      -- the buttons under the faders: false mute, true solo
local held = {}             -- the pads held: the note they play
local lit = {}              -- the colours sent, by target and index
local shownTempo = -1

local POT_NAMES = {[1] = "Mixer volume", [2] = "Plugin", [3] = "Mixer pan", [4] = "Channel volume", [5] = "Channel pan"}
-- The FLkey's scales (FL's list) to those of Settings > Controllers (Chromatic 0, Major 1, Minor 2, Dorian 3,
-- Phrygian 4, Mixolydian 6, Harmonic minor 8, Major pentatonic 10, Minor pentatonic 11).
local SCALES = {[0] = 2, [1] = 1, [2] = 3, [3] = 6, [4] = 4, [5] = 8, [6] = 11, [7] = 10}
local scaleOn, scaleType, scaleRoot = false, 0, 0

-- The pads' notes in each layout, top row first: the 16 pads by index 0-15.
local NOTES = {
  [2] = {96, 97, 98, 99, 100, 101, 102, 103, 112, 113, 114, 115, 116, 117, 118, 119},
  [9] = {64, 65, 66, 67, 68, 69, 70, 71, 80, 81, 82, 83, 84, 85, 86, 87},
  [11] = {32, 33, 34, 35, 36, 37, 38, 39, 48, 49, 50, 51, 52, 53, 54, 55},
  [12] = {0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23},
}

local function padOf(note)
  local list = NOTES[padMode]
  if not list then return nil end
  for i, n in ipairs(list) do
    if n == note then return i - 1 end
  end
  return nil
end

-- The lights (FL's LED SysEx): target 0x40 a note, 0x50 a CC; type 0 a palette colour, 2 pulsing.
local pending = {}
local function light(target, index, colour)
  local key = target * 256 + index
  if lit[key] ~= colour then
    lit[key] = colour
    pending[#pending + 1] = {target, index, colour}
  end
end
local function flush()
  if #pending == 0 then return end
  local m = {0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x01}
  for _, p in ipairs(pending) do
    m[#m + 1], m[#m + 2], m[#m + 3] = p[1], p[2], p[3]
  end
  m[#m + 1] = 0xF7
  stym.send_sysex(m)
  pending = {}
end

local function text(row, s)  -- the screen's temporary rows (49/61)
  local m = {0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x09, row}
  for i = 1, math.min(#s, 16) do
    local b = s:byte(i)
    m[#m + 1] = (b >= 32 and b <= 126) and b or 32
  end
  m[#m + 1] = 0xF7
  stym.send_sysex(m)
end
local function flash(a, b)
  text(0, a)
  text(1, b)
end

local function followRack()
  local t = stym.song.track()
  rackFirst = t - t % 16
end

local function potId(i)
  if potMode == 1 then return "mixFad@" .. i end
  if potMode == 2 then return "knob@" .. i end
  if potMode == 3 then return "mixPan@" .. i end
  return nil
end

-- The pots and faders are absolute, so a value moved elsewhere (the mouse, another page) would jump.
-- Pickup: a control acts once it reaches the value (within a step) or crosses it; it stays caught while what it set
-- is still the value, as the MIDI map's Pickup.
local caught, lastIn = {}, {}
local function pickup(key, id, x, get, set)
  get = get or stym.get
  set = set or stym.set
  local cur = get(id)
  if not cur then return end
  local was = lastIn[key]
  lastIn[key] = x
  local c = caught[key]
  if c and c.id == id and math.abs(cur - c.v) < 0.5 / 127 then
    set(id, x) c.v = get(id) or x return
  end
  caught[key] = nil
  if math.abs(cur - x) <= 1 / 127 or (was and (was - cur) * (x - cur) <= 0) then
    set(id, x) caught[key] = {id = id, v = get(id) or x}
  end
end

local function applyScale()
  if scaleOn and SCALES[scaleType] then stym.song.set_scale(SCALES[scaleType], scaleRoot % 12)
  elseif not scaleOn then
    local _, root = stym.song.scale()
    stym.song.set_scale(0, root)
  end
end

local function padPress(i, velocity)
  if padMode == 2 then  -- Channel Rack: the track chosen and heard
    local t = rackFirst + i
    if t < stym.song.tracks() then
      if t ~= stym.song.track() then stym.song.set_track(t) end
      held[i] = 60
      stym.keyboard({0x90, 60, velocity})
    end
  elseif padMode == 11 then  -- Sequencer: the grid's lines
    stym.grid.press(i % 8, i // 8, velocity)
  elseif padMode == 12 then  -- Patterns
    stym.song.set_pattern(patBank * 16 + i)
  elseif padMode == 9 then  -- Instrument: a note from C3, by the octave
    local note = 48 + octave * 12 + (i < 8 and 8 + i or i - 8)
    held[i] = note
    stym.keyboard({0x90, note, velocity})
  end
end

local function padRelease(i)
  if padMode == 11 then stym.grid.release(i % 8, i // 8) end
  if held[i] then
    stym.keyboard({0x80, held[i], 0})
    held[i] = nil
  end
end

function on_midi(m)
  if m.kind == "note_on" or m.kind == "note_off" then
    local i = padOf(m.number)
    if not i then return false end
    if m.kind == "note_on" and m.value > 0 then padPress(i, m.value) else padRelease(i) end
    return true
  end
  if m.kind ~= "cc" then return false end
  local n, v = m.number, m.value
  if m.channel == 1 then
    if n == 108 then shift = v > 0 return true end
    if n == 104 or n == 105 then  -- Channel Rack up / down
      if v > 0 then
        if shift then stym.press(n == 104 and "cmd:mixerWindow" or "cmd:instruments")
        else
          stym.press(n == 104 and "cmd:prevTrack" or "cmd:nextTrack")
          followRack()
        end
        lit = {}
      end
      return true
    end
    return false
  end
  if m.channel ~= 16 then return false end
  if n == 3 then  -- the pads' layout
    if v ~= padMode then
      for i in pairs(held) do padRelease(i) end
      padMode = v
      lit = {}
      if v == 11 then stym.press("cmd:modeTracker") end
    end
    return true
  end
  if n == 9 then  -- the pots' layout
    potMode = v
    if POT_NAMES[v] then flash("Pots", POT_NAMES[v]) end
    return true
  end
  if n == 10 then faderMode = v return true end
  if n == 14 then scaleOn = v > 0 applyScale() return true end
  if n == 15 then scaleType = v applyScale() return true end
  if n == 16 then scaleRoot = v applyScale() return true end
  if n >= 21 and n <= 28 then  -- the pots, absolute
    local i = n - 21
    local id = potId(i)
    if id then pickup("p" .. i, id, v / 127)
    elseif potMode == 4 then pickup("p" .. i, rackFirst + i, v / 127, stym.mixer.volume, stym.mixer.set_volume) end
    return true
  end
  if n >= 53 and n <= 61 then  -- the faders (49/61)
    local i = n - 53
    if faderMode == 1 then pickup("f" .. i, i == 8 and "mixMaster" or ("mixFad@" .. i), v / 127)
    elseif faderMode == 2 and i < 8 then pickup("f" .. i, "knob@" .. i, v / 127)
    elseif faderMode == 4 and i < 8 then
      pickup("f" .. i, rackFirst + i, v / 127, stym.mixer.volume, stym.mixer.set_volume)
    end
    return true
  end
  if n == 51 or n == 52 then  -- Mixer > <; Shift: the current track
    if v > 0 then
      if shift then stym.press(n == 52 and "cmd:prevTrack" or "cmd:nextTrack")
      else stym.press(n == 52 and "cmd:mixBankLeft" or "cmd:mixBankRight") end
    end
    return true
  end
  if n == 106 or n == 107 then  -- Preset up / down
    if v > 0 then
      if shift then stym.press(n == 106 and "cmd:emptyPattern" or "cmd:clonePattern")
      elseif padMode == 12 then
        patBank = math.max(0, math.min(15, patBank + (n == 106 and -1 or 1)))
        lit = {}
      else stym.press(n == 106 and "cmd:prevInstrument" or "cmd:nextInstrument") end
    end
    return true
  end
  if n == 103 or n == 102 then  -- Page < >
    if v > 0 then
      local by = n == 103 and -1 or 1
      if padMode == 11 then stym.frame.move(by, 0)
      elseif padMode == 9 then octave = math.max(-3, math.min(3, octave + by)) flash("Octave", tostring(octave))
      else stym.press(by < 0 and "cmd:knobPagePrev" or "cmd:knobPage") end
    end
    return true
  end
  if n == 45 then  -- Solo / Mute
    if v > 0 then soloMode = not soloMode end
    return true
  end
  if n >= 37 and n <= 44 then  -- the buttons under the faders
    local t = stym.mixer.bank() + n - 37
    if v > 0 and t < stym.song.tracks() then
      if soloMode then stym.mixer.set_solo(t, not stym.mixer.solo(t))
      else stym.mixer.set_mute(t, not stym.mixer.mute(t)) end
    end
    return true
  end
  return false  -- Play, Stop, Record, Score Log, Quantise, Metronome, Undo, Redo, Tap: controller.json's map
end

-- The pads by the layout: the rack's tracks (current white, the others their colour or blue), the Sequencer's lines
-- (the grid's lights), the patterns (current white, used yellow), the Instrument's pads (dim, the C's brighter).
function on_lights(l)
  local list = NOTES[padMode]
  if not list then return end
  local cur = stym.song.track()
  for i = 0, 15 do
    local c = 0
    if padMode == 2 then
      local t = rackFirst + i
      if t == cur then c = 3 elseif stym.song.track_used(t) then c = 45 end
    elseif padMode == 11 then
      local p = l[i + 1]
      c = p and p.velocity or 0
    elseif padMode == 12 then
      local p = patBank * 16 + i
      if p == stym.song.pattern() then c = 3 elseif stym.song.pattern_used(p) then c = 13 else c = 0 end
    elseif padMode == 9 then
      c = (i == 8 or i == 0) and 45 or 1
    end
    light(0x40, list[i + 1], c)
  end
  flush()
end

function on_tick()
  if padMode == 2 then
    local t = stym.song.track()
    if t < rackFirst or t >= rackFirst + 16 then
      followRack()
      lit = {}
    end
  end
  if padMode == 2 or padMode == 12 or padMode == 9 then on_lights({}) end
  -- The buttons' lights: Solo/Mute, those under the faders (heard green, soloed blue), Channel Rack and Preset arrows.
  light(0x50, 45, soloMode and 45 or 21)
  for i = 0, 7 do
    local t = stym.mixer.bank() + i
    local c = 0
    if stym.song.track_used(t) then
      if soloMode then c = stym.mixer.solo(t) and 45 or 1 else c = stym.mixer.mute(t) and 0 or 21 end
    end
    light(0x50, 37 + i, c)
  end
  light(0x50, 104, stym.song.track() > 0 and 3 or 1)
  light(0x50, 105, stym.song.track() < stym.song.tracks() - 1 and 3 or 1)
  flush()
  local bpm = math.floor(stym.transport.tempo() + 0.5)
  if bpm ~= shownTempo then  -- the tempo to the FLkey's arpeggiator
    shownTempo = bpm
    stym.send_sysex({0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x0A, (bpm >> 7) & 0x7F, bpm & 0x7F, 0xF7})
  end
end

function on_param(name, value)
  flash(name, value)
end

function init()
  lit, held, pending, shownTempo = {}, {}, {}, -1
  padMode, potMode, faderMode, patBank, octave, soloMode, shift = 2, 2, 1, 0, 0, false, false
  followRack()
  -- The scale asked (channel 16 CC 46-48); the FLkey answers on CC 14-16.
  stym.send(0xBF, 46, 0)
  stym.send(0xBF, 47, 0)
  stym.send(0xBF, 48, 0)
end
