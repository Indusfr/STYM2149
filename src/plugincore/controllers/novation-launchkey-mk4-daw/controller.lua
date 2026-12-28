-- Launchkey MK4 in DAW mode, working as with Ableton Live (Indus, 13/12/2026 13:57), after Novation's
-- "Launchkey MK4 Programmer's Reference Guide" v2:
--   Pads (DAW)      the Session's 2 x 8 clips under the red frame; > launches the row's scene (controller.json)....
--   (CC 105)    the bottom row Stop, Solo, Mute of the frame's 8 tracks, then the clips again.
--   Encoders        Plugin: the knobs' page (the page buttons its previous and next page); Mixer: the bank's volumes
--                   (the page buttons volume or pan); Sends: the bank's sends; Transport: tempo, pattern, knob page.
--   Track < >       the current track; the frame follows it.
--   Shift + Undo    Redo.
--   Shift + Track   the current track by one, the frame staying (the keyboard sends CC 109 / 108).
--   Arm/Select      the buttons under the faders mute (green) or select (white) the bank's tracks.
--   Drum            its 16 pads lit by STYM2149: the current track's colour, the note it plays white.
-- After the facts of FL Studio's own script (read only): Shift on channel 7 CC 63, the buttons on channel 1,
-- the encoders relative on channel 16 CC 85-92 (B6 45 7F at the opening); Drum (report 1, 15 also taken) taken by
-- B6 54 01, its pads lit by RGB SysEx 43h, one per pad (the guide).
--   The screen      the knob turned, its value; the track and the pattern.
-- The faders (49/61) are the bank's volumes and the Master (controller.json); the buttons under them as Arm/Select.
local SKU = 0x14            -- 0x13 on the Mini
local shift = false
local ssm = 0               -- the bottom row: 0 the clips, 1 Stop, 2 Solo, 3 Mute
local SSM_LED = {0, 5, 45, 13}
local encMode = 2           -- the Launchkey's report (channel 7, CC 30): 1 Mixer, 2 Plugin, 4 Sends, 5 Transport
local pan = false           -- Mixer: the encoders on the pans
local padMode = 2           -- the Launchkey's report (channel 7, CC 29): 2 DAW (the grid); the others its own
local lit = {}
local drumLit = {}          -- the drum pads' colours sent
local btnLit = {}           -- the lights of the buttons under the faders
local armSel = false        -- the buttons under the faders: false mute, true select (Arm/Select)
local shownTrack, shownPattern = -1, -1  -- what the stationary screen shows
-- The role Screen: the DAW port opened only for the screen, beside the keys port in the role Keyboard; the
-- pads on the standalone Drum layout and the encoders (faders) on Custom Mode 1, all of them sending on the keys port.
local screenOnly = false

local sceneLit = -1         -- the light of >, the scene of the frame's top row
local MODE_NAMES = {[1] = "Mixer", [2] = "Knobs", [4] = "Sends", [5] = "Transport"}
-- The pads' Drum layout: 1 in the guide (channel 7, CC 29); 15 also taken, as FL Studio's script reads it.
local function isDrum(v) return v == 1 or v == 15 end

-- Shift and Func (Indus, 23/12/2026 13:05, « OK pour 1, 2 et 3 »):
--   Func held + a pad   16 commands, their names on the screen, the pads lit in their colours while Func is held;
--                       Func pressed alone: the bottom row's Stop / Solo / Mute as before.
--   Shift + Play        Pause, and on from there; Shift + Record: Capture; Shift + up / down: the previous / next bank.
--   Func held + encoders the next knobs' page while Func is held (Plugin mode); Shift + encoders: fine, an eighth.
local FUNC_PADS = {
  [96] = {"Undo", "cmd:undo", 5},          [97] = {"Redo", "cmd:redo", 9},
  [98] = {"Duplicate", "cmd:duplicate", 13}, [99] = {"Quantize", "cmd:quantize", 21},
  [100] = {"Capture", "cmd:capture", 37},  [101] = {"Metronome", "cmd:metronome", 45},
  [102] = {"Tap tempo", "cmd:tapTempo", 53}, [103] = {"Loop", "cmd:loop", 49},
  [112] = {"Tempo -", "cmd:tempoDown", 41}, [113] = {"Tempo +", "cmd:tempoUp", 41},
  [114] = {"Save", "cmd:save", 21},        [115] = {"Next window", "cmd:nextWindow", 3},
  [116] = {"Step", "cmd:stepRecord", 5},   [117] = {"Song / Pattern", "cmd:songMode", 13},
  [118] = {"Stop all", "sessionStop", 5},  [119] = {"Pause", "cmd:pause", 9},
}
local funcHeld = false
local funcUsed = false      -- a pad or an encoder used while Func was held: no Stop / Solo / Mute at its release
local funcPaged = false     -- the knobs' page moved on while Func is held


-- The letters with accents of the translated names (UTF-8) as the screen's ASCII; others "?".
local FOLD = {[0x152] = "OE", [0x153] = "oe", [0xC6] = "AE", [0xE6] = "ae", [0xDF] = "ss"}
do
  local to, i = "AAAAAACEEEEIIIINOOOOOUUUUYaaaaaaceeeeiiiinooooouuuuyy", 1
  for _, c in utf8.codes("ÀÁÂÃÄÅÇÈÉÊËÌÍÎÏÑÒÓÔÕÖÙÚÛÜÝàáâãäåçèéêëìíîïñòóôõöùúûüýÿ") do
    FOLD[c] = to:sub(i, i)
    i = i + 1
  end
end

-- UTF-8 read by hand (the scripts have no pcall): a broken sequence is "?" too.
local function ascii(s)
  local t, i, n = {}, 1, #s
  while i <= n do
    local b = s:byte(i)
    local len, c = 1, b
    if b >= 0xF0 then len, c = 4, b & 0x07
    elseif b >= 0xE0 then len, c = 3, b & 0x0F
    elseif b >= 0xC0 then len, c = 2, b & 0x1F
    elseif b >= 0x80 then c = -1 end
    for k = 1, len - 1 do
      local x = s:byte(i + k)
      if not x or x < 0x80 or x > 0xBF then c, len = -1, k break end
      c = c << 6 | (x & 0x3F)
    end
    t[#t + 1] = (c >= 32 and c <= 126) and string.char(c) or FOLD[c] or "?"
    i = i + len
  end
  return table.concat(t)
end

-- A text field of the screen (Programmer's Reference Guide, "Setting text"): ASCII 32-126, 16 characters.
local function screen(target, field, s)
  local m = {0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x06, target, field}
  s = ascii(s)
  for i = 1, math.min(#s, 16) do m[#m + 1] = s:byte(i) end
  m[#m + 1] = 0xF7
  stym.send_sysex(m)
end

local function configure(target, config)
  stym.send_sysex({0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x04, target, config, 0xF7})
end

-- A name and its value on the temporary screen.
local function show(name, value)
  screen(0x21, 0, name)
  screen(0x21, 1, value)
  configure(0x21, 0x7F)
end

-- What the script moved itself, as STYM2149 names it (on_param only comes from the other controls).
local function showControl(id)
  local name, value = stym.param(id)
  if name ~= "" then show(name, value) end
end

local function showTempo()
  local t = string.format("%.2f", stym.transport.tempo()):gsub("0+$", ""):gsub("%.$", "")
  show("Tempo", t .. " BPM")
end

local function showKnobs() show("Knobs", stym.knobs.name()) end

-- The id an encoder turns in the mode chosen.
local function encoderId(i)
  if encMode == 2 then return "knob@" .. i end
  if encMode == 1 then return (pan and "mixPan@" or "mixFad@") .. i end
  if encMode == 4 then return "mixSend@" .. i end
  return nil
end

-- One state per pad, whatever its channel: the channel is how it lights (1 still, 2 flashing, 3 pulsing),
-- so a pad that stops pulsing gets its still colour again even when that colour was the last one sent on channel 1.
local function led(note, channel, velocity)
  local state = channel * 128 + velocity
  if lit[note] ~= state then
    lit[note] = state
    stym.send(0x90 + channel - 1, note, velocity)
  end
end

local function funcLights()
  for note, p in pairs(FUNC_PADS) do led(note, 1, p[3]) end
end

local function bottomOn()
  return ssm > 0 and padMode == 2 and stym.window() == "session"
end

local function follow()
  local t, c0, n = stym.song.track(), stym.frame.col(), stym.frame.cols()
  if t < c0 and stym.frame.can_move(-1, 0) then stym.frame.move(-1, 0)
  elseif t >= c0 + n and stym.frame.can_move(1, 0) then stym.frame.move(1, 0) end
end

function on_midi(m)
  if m.kind ~= "cc" then
    -- Func held: the pads' commands.
    if funcHeld and m.channel == 1 and FUNC_PADS[m.number] then
      if m.kind == "note_on" and m.value > 0 then
        local p = FUNC_PADS[m.number]
        funcUsed = true
        stym.press(p[2])
        screen(0x21, 0, "Func")
        screen(0x21, 1, p[1])
        configure(0x21, 0x7F)
      end
      return true
    end
    -- The bottom row in Stop, Solo or Mute: the frame's tracks.
    if bottomOn() and m.channel == 1 and m.number >= 112 and m.number <= 119 then
      if m.kind == "note_on" and m.value > 0 then
        local t = stym.frame.col() + m.number - 112
        if t < stym.song.tracks() then
          if ssm == 1 then stym.session.stop(t)
          elseif ssm == 2 then stym.mixer.set_solo(t, not stym.mixer.solo(t))
          else stym.mixer.set_mute(t, not stym.mixer.mute(t)) end
        end
        stym.grid.refresh()
      end
      return true
    end
    return false
  end
  local n, v = m.number, m.value
  -- Shift: channel 7 CC 63 (CC 72 on older firmwares), after FL Studio's script (L-B1).
  if m.channel == 7 and (n == 63 or n == 72) then shift = v > 0 return true end
  if m.channel == 7 then  -- the Launchkey's mode reports
    if n == 29 then
      if not screenOnly and isDrum(padMode) ~= isDrum(v) then  -- Drum: its pads lit by STYM2149
        stym.send(0xB6, 0x54, isDrum(v) and 0x01 or 0x00)
        drumLit = {}
      end
      padMode = v
      lit = {}
      stym.grid.refresh()
    elseif n == 30 then
      encMode = v
      if MODE_NAMES[v] then
        screen(0x21, 0, "Encoders")
        screen(0x21, 1, MODE_NAMES[v] .. ((v == 1 and pan) and " pan" or ""))
        configure(0x21, 0x7F)
      end
    end
    return true
  end
  -- The buttons come on channel 1 (FL Studio's script), the encoders and faders on channel 16; both read (L-B2).
  if m.channel ~= 1 and m.channel ~= 16 then return false end
  if n == 63 and m.channel == 16 then shift = v > 0 return true end
  if n == 77 and shift then
    if v > 0 then stym.press("cmd:redo") end
    return true
  end
  -- Shift + Play, Record, up, down.
  if shift and (n == 115 or n == 117 or n == 106 or n == 107) then
    if v > 0 then
      stym.press(n == 115 and "cmd:pause" or n == 117 and "cmd:capture" or n == 106 and "cmd:bankPrev" or "cmd:bankNext")
    end
    return true
  end
  if n == 105 then  -- Func: held, the pads' commands; pressed alone, Stop / Solo / Mute
    if v > 0 then
      funcHeld, funcUsed = true, false
      if padMode == 2 and not screenOnly then funcLights() end
      screen(0x21, 0, "Func")
      screen(0x21, 1, "Pad: a command")
      configure(0x21, 0x7F)
    else
      funcHeld = false
      if funcPaged then stym.press("cmd:knobPagePrev") end
      funcPaged = false
      if not funcUsed then
        ssm = (ssm + 1) % 4
        stym.send(0xB0, 105, SSM_LED[ssm + 1])
      end
      lit = {}
      stym.grid.refresh()
    end
    return true
  end
  if n == 103 or n == 102 then  -- Track < > (with Shift held, the keyboard sends 109 / 108)
    if v > 0 then
      stym.press(n == 103 and "cmd:prevTrack" or "cmd:nextTrack")
      follow()
    end
    return true
  end
  if n == 109 or n == 108 then  -- Shift + Track < >: the current track by one (L-C1)
    if v > 0 then
      stym.song.set_track(math.max(0, math.min(stym.song.tracks() - 1, stym.song.track() + (n == 109 and -1 or 1))))
    end
    return true
  end
  if n == 45 then  -- Arm/Select: the buttons under the faders mute or select (L-A1)
    if v > 0 then
      armSel = not armSel
      stym.send(0xB0, 45, armSel and 3 or 5)
      btnLit = {}
    end
    return true
  end
  if n >= 37 and n <= 44 then  -- the buttons under the faders: mute or select the bank's track
    local t = stym.mixer.bank() + n - 37
    if v > 0 and t < stym.song.tracks() then
      if armSel then stym.song.set_track(t) else stym.mixer.set_mute(t, not stym.mixer.mute(t)) end
    end
    return true
  end
  if n == 51 or n == 52 then  -- the encoders' page
    if v > 0 then
      if encMode == 2 then
        stym.press(n == 51 and "cmd:knobPagePrev" or "cmd:knobPage")
        showKnobs()
      elseif encMode == 1 then
        pan = n == 52
        screen(0x21, 0, "Encoders")
        screen(0x21, 1, pan and "Mixer pan" or "Mixer")
        configure(0x21, 0x7F)
      end
    end
    return true
  end
  if m.channel == 16 and n >= 85 and n <= 92 then  -- the encoders, relative (64 still; L-B3)
    local i, d = n - 85, v - 64
    if d == 0 then return true end
    if funcHeld and encMode == 2 and not funcPaged then  -- Func held: the next knobs' page
      funcPaged, funcUsed = true, true
      stym.press("cmd:knobPage")
      showKnobs()
    end
    local id = encoderId(i)
    if id then
      local cur = stym.get(id)
      local step = shift and d / (127 * 8) or d / 127  -- Shift: fine
      if cur and stym.set(id, math.max(0, math.min(1, cur + step))) then showControl(id) end
    elseif encMode == 5 then  -- Transport
      if i == 0 then
        stym.press(d > 0 and "cmd:tempoUp" or "cmd:tempoDown")
        showTempo()
      elseif i == 1 then
        stym.press(d > 0 and "cmd:nextPattern" or "cmd:prevPattern")
        show("Pattern", stym.song.pattern_name())
      elseif i == 2 then
        stym.press(d > 0 and "cmd:knobPage" or "cmd:knobPagePrev")
        showKnobs()
      end
    end
    return true
  end
  return false  -- Play, Stop, Rec, Loop, Capture, Quantise, Click, Undo, up, down, >: controller.json's map
end

-- The pads: the JSON's lights (their channel makes them pulse), the bottom row Stop, Solo or Mute when chosen.
function on_lights(l)
  if padMode ~= 2 or screenOnly or funcHeld then return end
  local bottom = bottomOn()
  for i, p in ipairs(l) do
    local c, r = (i - 1) % l.cols, (i - 1) // l.cols
    local note = stym.grid.note(c, r)
    if note then
      if bottom and r == l.rows - 1 then
        local t = stym.frame.col() + c
        local vel = 0
        if stym.song.track_used(t) then
          if ssm == 1 then vel = 5
          elseif ssm == 2 then vel = stym.mixer.solo(t) and 45 or 47
          else vel = stym.mixer.mute(t) and 0 or 13 end
        end
        led(note, 1, vel)
      else
        led(note, p.channel, p.velocity)
      end
    end
  end
  -- >: green while a clip of the frame's top row plays, dim with clips there, off without.
  local scene = 0
  local win = stym.window()
  if win == "session" or win == "none" then  -- the Session's clips, its window open or not
    local r, c0 = stym.frame.row(), stym.frame.col()
    for c = 0, l.cols - 1 do
      local st = stym.session.state(c0 + c, r)
      if st == "playing" then scene = 21 break end
      if st and st ~= "empty" then scene = 1 end
    end
  end
  if scene ~= sceneLit then
    sceneLit = scene
    stym.send(0xB0, 104, scene)
  end
end

-- The drum pads (Drum mode): the current track's colour, dim; the note it plays, white. Pad i plays
-- note 36 + i, its LED index (to check on the Launchkey); one RGB SysEx 43h a pad changed, as in the guide.
local function drumLights()
  local c = stym.song.track_color(stym.song.track())
  local r, g, b = 40, 40, 40
  if c > 0 then r, g, b = stym.track_rgb(c) end
  local playing = stym.song.note_playing()
  for i = 0, 15 do
    local on = playing == 36 + i
    local rr, gg, bb = on and 127 or r // 8, on and 127 or g // 8, on and 127 or b // 8
    local key = rr * 65536 + gg * 256 + bb
    if drumLit[i] ~= key then
      drumLit[i] = key
      stym.send_sysex({0xF0, 0x00, 0x20, 0x29, 0x02, SKU, 0x01, 0x43, 36 + i, rr, gg, bb, 0xF7})
    end
  end
end

-- The screen's track and pattern (the encoders are relative: nothing to send back); the drum pads.
function on_tick()
  if isDrum(padMode) and not screenOnly then drumLights() end
  for i = 0, 7 do  -- the buttons under the faders: heard green, muted off; the current track white
    local t = stym.mixer.bank() + i
    local vel = 0
    if stym.song.track_used(t) then
      if armSel then vel = t == stym.song.track() and 3 or 1
      else vel = stym.mixer.mute(t) and 0 or 21 end
    end
    if btnLit[i] ~= vel then
      btnLit[i] = vel
      stym.send(0xB0, 37 + i, vel)
    end
  end
  -- Its text made again only when the track or the pattern changes.
  local t, p = stym.song.track(), stym.song.pattern()
  if t ~= shownTrack or p ~= shownPattern then
    shownTrack, shownPattern = t, p
    screen(0x20, 0, "STYM2149")
    screen(0x20, 1, "Track " .. (t + 1))
    screen(0x20, 2, "Pattern " .. stym.song.pattern_name())  -- "B1", as STYM2149 shows it
    configure(0x20, 0x7F)
  end
end

-- The knob turned (from any controller or the mouse): its name and value on the temporary screen.
function on_param(name, value) show(name, value) end

function init()
  lit, drumLit, btnLit, sceneLit = {}, {}, {}, -1
  shownTrack, shownPattern = -1, -1
  funcHeld, funcUsed, funcPaged = false, false, false
  ssm, pan, padMode, encMode, armSel = 0, false, 2, 2, false
  screenOnly = stym.role() == "screen"
  -- No screen of the Launchkey's own when a fader (05h-0Dh) or an encoder (15h-1Ch) moves or is touched: its raw
  -- value; STYM2149's name and value instead (Indus, 27/12/2026).
  for t = 0x05, 0x0D do configure(t, 0x01) end
  for t = 0x15, 0x1C do configure(t, 0x01) end
  if screenOnly then  -- the guide's mode select (channel 7, CC 29 pads, CC 30 encoders, CC 31 faders)
    stym.send(0xB6, 0x54, 0x00)    -- Drum left to the standalone mode, on the keys port
    stym.send(0xB6, 0x1D, 0x01)    -- pads: Drum layout
    stym.send(0xB6, 0x1E, 0x06)    -- encoders: Custom Mode 1
    stym.send(0xB6, 0x1F, 0x06)    -- faders: Custom Mode 1
    configure(0x20, 0x02)
    configure(0x21, 0x01)
    on_tick()
    return
  end
  stym.send(0xB6, 0x45, 0x7F)      -- the encoders relative (FL Studio's script)
  stym.send(0xB0, 45, 5)
  stym.send(0xB6, 30, 2)           -- encoders: Plugin
  screen(0x25, 0, "Knobs")         -- the Plugin mode's name on the Launchkey: STYM2149's knobs' page
  configure(0x20, 0x02)            -- stationary: title, name, value
  configure(0x21, 0x01)            -- temporary: name, value
  stym.send(0xB0, 105, 0)
  on_tick()
end
