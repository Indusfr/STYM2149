-- FLkey 2 (37 / 49 / 61) in DAW mode, working as with FL Studio, after the facts of FL Studio's own FLkey 2
-- script (read only): close to the Launchkey MK4 (Shift channel 7 CC 63, the buttons on channel 1, the encoders
-- relative on channel 16 CC 85-92, the faders channel 16 CC 5-13), its own buttons and layouts.
--   Pads            the layout chosen on the FLkey (channel 7 CC 29): Channel Rack (a pad a track, chosen and heard),
--                   Sequencer (the Tracker in front, the pads the lines of the current track), Patterns (a pad a
--                   pattern of the bank), Drum (its pads play the current track, lit in its colour).
--   Encoders        the layout (channel 7 CC 30): Plugin (the knobs' page), Mixer (the bank's volumes), Mixer
--                   inserts (the Track FX page), Channel mixer (the Channel Rack's volumes), Transport (tempo,
--                   pattern, knobs' page).
--   Faders          the layout (channel 7 CC 31): Mixer volume (the bank and the Master), Plugin, Channel volume.
--   Mixer < >       (CC 103 / 102) the Mixer's bank; Shift (CC 109 / 108): the current track.
--   Channel Rack    (CC 104 / 105) the current track; Shift: the previous / next instrument (FL's presets).
--   Page up/down    (CC 106 / 107) Sequencer: the lines; Patterns: the bank; Channel Rack: its 16 tracks;
--                   Shift + down: the pattern cloned.
--   Encoders page   (CC 51 / 52) the knobs' page; in Mixer, the bank.
--   Solo/Mute       (CC 37) the buttons under the faders (CC 38-45) solo or mute the bank's tracks.
--   Capture MIDI    (CC 74) the notes played; Shift: Quantise. Metronome (CC 75). Undo (CC 77); Shift: Redo.
--   Pattern/Song    (CC 76) the Song mode. Play, Stop, Record, Loop: controller.json's map.
--   The screen      the knob turned and its value; the track and the pattern.
-- To check on an FLkey 2 (none here).
local SKU = 0x17
local shift = false
local padMode = 18          -- 18 Channel Rack, 15 Drum, 11 Sequencer, 12 Patterns
local encMode = 2           -- 2 Plugin, 1 Mixer, 32 Mixer inserts, 33 Channel mixer, 5 Transport
local faderMode = 25        -- 25 Mixer volume, 2 Plugin, 26 Channel volume
local rackFirst = 0
local patBank = 0
local soloMode = false
local held = {}
local lit = {}
local pending = {}
local shown = ""

local ENC_NAMES = {[1] = "Mixer", [2] = "Plugin", [32] = "Mixer inserts", [33] = "Channel mixer", [5] = "Transport"}
local RACK = {96, 97, 98, 99, 100, 101, 102, 103, 112, 113, 114, 115, 116, 117, 118, 119}
local DRUM = {40, 41, 42, 43, 48, 49, 50, 51, 36, 37, 38, 39, 44, 45, 46, 47}

local function padOf(note)
  local list = padMode == 15 and DRUM or RACK
  for i, n in ipairs(list) do
    if n == note then return i - 1 end
  end
  return nil
end

local function screen(target, field, s)
  local m = {0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x06, target, field}
  for i = 1, math.min(#s, 16) do
    local b = s:byte(i)
    m[#m + 1] = (b >= 32 and b <= 126) and b or 32
  end
  m[#m + 1] = 0xF7
  stym.send_sysex(m)
end
local function configure(target, config)
  stym.send_sysex({0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x04, target, config, 0xF7})
end
local function flash(name, value)
  screen(0x21, 0, name)
  screen(0x21, 1, value)
  configure(0x21, 0x7F)
end

local function light(target, index, a, b, c)  -- a palette colour, or r, g, b (type 3)
  local key = target * 256 + index
  local v = b and (a * 65536 + b * 256 + c) or a
  if lit[key] ~= v then
    lit[key] = v
    if b then pending[#pending + 1] = {target | 3, index, a, b, c}
    else pending[#pending + 1] = {target, index, a} end
  end
end
local function flush()
  if #pending == 0 then return end
  local m = {0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x01}
  for _, p in ipairs(pending) do
    for _, x in ipairs(p) do m[#m + 1] = x end
  end
  m[#m + 1] = 0xF7
  stym.send_sysex(m)
  pending = {}
end

local function followRack()
  local t = stym.song.track()
  rackFirst = t - t % 16
end

local function encoderId(i)
  if encMode == 2 then return "knob@" .. i end
  if encMode == 1 then return "mixFad@" .. i end
  return nil
end

local function padPress(i, velocity)
  if padMode == 18 then
    local t = rackFirst + i
    if t < stym.song.tracks() then
      if t ~= stym.song.track() then stym.song.set_track(t) end
      held[i] = 60
      stym.keyboard({0x90, 60, velocity})
    end
  elseif padMode == 11 then stym.grid.press(i % 8, i // 8, velocity)
  elseif padMode == 12 then stym.song.set_pattern(patBank * 16 + i)
  elseif padMode == 15 then
    held[i] = DRUM[i + 1]
    stym.keyboard({0x90, DRUM[i + 1], velocity})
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
  if m.channel == 7 then
    if n == 63 then shift = v > 0
    elseif n == 29 then
      if v ~= padMode then
        for i in pairs(held) do padRelease(i) end
        if (padMode == 15) ~= (v == 15) then stym.send(0xB6, 0x54, v == 15 and 0x7F or 0x00) end
        padMode = v
        lit = {}
        if v == 11 then stym.press("cmd:modeTracker") end
      end
    elseif n == 30 then
      encMode = v
      if v == 32 then stym.knobs.set_page(4) encMode = 2 end  -- the inserts: the Track FX page
      if ENC_NAMES[v] then flash("Encoders", ENC_NAMES[v]) end
    elseif n == 31 then faderMode = v end
    return true
  end
  if m.channel == 16 then
    if n >= 85 and n <= 92 then  -- the encoders, relative (64 still)
      local i, d = n - 85, v - 64
      if d == 0 then return true end
      local id = encoderId(i)
      if id then
        local cur = stym.get(id)
        if cur then stym.set(id, math.max(0, math.min(1, cur + d / 127))) end
      elseif encMode == 33 then
        local t = rackFirst + i
        if t < stym.song.tracks() then
          stym.mixer.set_volume(t, math.max(0, math.min(1, stym.mixer.volume(t) + d / 127)))
        end
      elseif encMode == 5 then
        if i == 0 then stym.press(d > 0 and "cmd:tempoUp" or "cmd:tempoDown")
        elseif i == 1 then stym.press(d > 0 and "cmd:nextPattern" or "cmd:prevPattern")
        elseif i == 2 then stym.press(d > 0 and "cmd:knobPage" or "cmd:knobPagePrev") end
      end
      return true
    end
    if n >= 5 and n <= 13 then  -- the faders
      local i = n - 5
      if faderMode == 25 then stym.set(i == 8 and "mixMaster" or ("mixFad@" .. i), v / 127)
      elseif faderMode == 2 and i < 8 then stym.set("knob@" .. i, v / 127)
      elseif faderMode == 26 and i < 8 and rackFirst + i < stym.song.tracks() then
        stym.mixer.set_volume(rackFirst + i, v / 127)
      end
      return true
    end
    return false
  end
  if m.channel ~= 1 then return false end
  if v == 0 and n ~= 77 and n ~= 74 then
    if (n >= 37 and n <= 45) or (n >= 102 and n <= 109) or n == 51 or n == 52 then return true end
  end
  if n == 103 or n == 102 then stym.press(n == 103 and "cmd:mixBankLeft" or "cmd:mixBankRight") return true end
  if n == 109 or n == 108 then stym.press(n == 109 and "cmd:prevTrack" or "cmd:nextTrack") return true end
  if n == 104 or n == 105 then
    if shift then stym.press(n == 104 and "cmd:prevInstrument" or "cmd:nextInstrument")
    else
      stym.press(n == 104 and "cmd:prevTrack" or "cmd:nextTrack")
      followRack()
      lit = {}
    end
    return true
  end
  if n == 106 or n == 107 then
    local by = n == 106 and -1 or 1
    if shift and n == 107 then stym.press("cmd:clonePattern")
    elseif padMode == 11 then stym.frame.move(by, 0)
    elseif padMode == 12 then
      patBank = math.max(0, math.min(15, patBank + by))
      lit = {}
    else
      local last = stym.song.tracks() - 1
      rackFirst = math.max(0, math.min(last - last % 16, rackFirst + by * 16))
      lit = {}
    end
    return true
  end
  if n == 51 or n == 52 then
    if encMode == 1 then stym.press(n == 51 and "cmd:mixBankLeft" or "cmd:mixBankRight")
    else stym.press(n == 51 and "cmd:knobPagePrev" or "cmd:knobPage") end
    return true
  end
  if n == 37 then soloMode = not soloMode return true end
  if n >= 38 and n <= 45 then
    local t = stym.mixer.bank() + n - 38
    if t < stym.song.tracks() then
      if soloMode then stym.mixer.set_solo(t, not stym.mixer.solo(t))
      else stym.mixer.set_mute(t, not stym.mixer.mute(t)) end
    end
    return true
  end
  if n == 74 then
    if v > 0 then stym.press(shift and "cmd:quantize" or "cmd:capture") end
    return true
  end
  if n == 77 then
    if v > 0 then stym.press(shift and "cmd:redo" or "cmd:undo") end
    return true
  end
  return false
end

function on_lights(l)
  local cur = stym.song.track()
  for i = 0, 15 do
    if padMode == 18 then
      local t = rackFirst + i
      light(0x40, RACK[i + 1], t == cur and 3 or (stym.song.track_used(t) and 45 or 0))
    elseif padMode == 11 then
      local p = l[i + 1]
      light(0x40, RACK[i + 1], p and p.velocity or 0)
    elseif padMode == 12 then
      light(0x40, RACK[i + 1], patBank * 16 + i == stym.song.pattern() and 3 or 0)
    elseif padMode == 15 then  -- the drum pads: the track's colour, the note it plays white
      local c = stym.song.track_color(cur)
      local r, g, b = 40, 40, 40
      if c > 0 then r, g, b = stym.track_rgb(c) end
      if stym.song.note_playing() == DRUM[i + 1] then light(0x60, i, 127, 127, 127)
      else light(0x60, i, r // 8, g // 8, b // 8) end
    end
  end
  flush()
end

function on_tick()
  if padMode == 18 then
    local t = stym.song.track()
    if t < rackFirst or t >= rackFirst + 16 then followRack() lit = {} end
  end
  if padMode ~= 11 then on_lights({}) end
  light(0x50, 37, soloMode and 45 or 21)
  for i = 0, 7 do
    local t = stym.mixer.bank() + i
    local c = 0
    if stym.song.track_used(t) then
      if soloMode then c = stym.mixer.solo(t) and 45 or 1 else c = stym.mixer.mute(t) and 0 or 21 end
    end
    light(0x50, 38 + i, c)
  end
  flush()
  local now = (stym.song.track() + 1) .. "|" .. stym.song.pattern()
  if now ~= shown then
    shown = now
    screen(0x20, 0, "STYM2149")
    screen(0x20, 1, (stym.song.track() + 1) .. " " .. stym.song.track_name(stym.song.track()))
    screen(0x20, 2, "Pattern " .. stym.song.pattern_name(stym.song.pattern()))
    configure(0x20, 0x7F)
  end
end

function on_param(name, value)
  flash(name, value)
end

function init()
  lit, held, pending, shown = {}, {}, {}, ""
  padMode, encMode, faderMode, patBank, soloMode, shift = 18, 2, 25, 0, false, false
  followRack()
  configure(0x20, 0x02)
  configure(0x21, 0x01)
end
