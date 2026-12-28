-- Exquis by Intuitive Instruments in its Developer Mode, after dualo's "Developer Mode MIDI specification"
-- (2025-03-10), working as with Ableton Live 12 (Indus, 13/12/2026 11:40, « que le fonctionnement du
-- contrôleur ressemble à son fonctionnement dans Ableton Live »):
--   Loop (click)    Notes: the Exquis plays its own keyboard (its scale, its octave, MPE), to the current track; its
--                   4 encoders turn the knobs' page, a push the next page.
--   Loop (held)     Tracks: the pads above the bottom row choose the current track (the one armed); the encoders turn
--                   its volume, pan and send; up: the metronome, down: tap tempo.
--   Session         4 tracks x 7 rows of clips (controller.json), the right pad of each row its scene; below them, the
--                   rows Stop (Stop all at its right), Mute, Solo and Select of the frame's 4 tracks; Duplicate. The
--                   slider moves the frame by 4 tracks, up and down by rows; the encoders turn the 4 tracks' volume,
--                   pan or send, a push chooses which. Session held: up the metronome, down tap tempo.
--   Play, Rec, left and right (undo, redo, dimmed when there is nothing to take back or do again) in every mode.
-- Review of 16/12/2026 (Indus 08:35): in Notes, up and down transpose the Exquis by an octave (E-C1); the
-- slider puts the frame on its 4 tracks (E-C2); the 4th encoder push gives Send B (E-C3); the Select row's ends and the
-- Mute row's, as in Live: Stop all, new scene, Clear (held + a clip), Quantise (held + a clip) (E-C4); Tracks: the
-- 4th encoder the tempo (E-A2). In Session the 4 x 7 pads follow the window in front (the Piano Roll's steps, the
-- Tracker's lines, the Sequencer's entries), the rows below kept.
-- Its palette (written by controller.json): 0 black, 1-16 the track colours, 17 yellow, 18 green, 19 red, 20 dim
-- white.
-- Review of 27/12/2026 (Indus 19:46 « Go »), after the facts of Intuitive Instruments' own Ableton Live script
-- (v1.0.7, read only): its Settings and Sound menus left to the Exquis (masks 04h, 05h); in Notes the CCs of an MPE
-- note on channel 16 played; Tracks after Loop held 300 ms; the Session's edge pads where Live has them; the tempo
-- (05), the root (06) and the scale (08) exchanged; the clips pulsing by the Exquis's own effects (AFh); the
-- encoders' CCs read from the Exquis (0Ah); the encoders darker the lower what they turn.
local lit = {}
local mode = "notes"        -- "notes", "tracks" or "session"
local tempoHeld = false     -- Session held
local encMode = 0           -- Session: 0 volume, 1 pan, 2 send
local ENC_IDS = {"mixFad", "mixPan", "mixSend", "mixSendB"}
local octave = 0            -- Notes: the Exquis transposed by octaves (E-C1)
local held = {}             -- Notes: each key held, the note it plays (a transposition changes while it is held)
local noteOf = {}           -- the grid's notes by pad, read once (E-O1)
local noteShape = ""        -- the grid they were read for: turned a quarter, read again
-- The edge pads of the Session, where Live's script has them: Select's left Quantise and right Clear held with
-- a clip; Mute's left Stop all and right a new scene, held half a second.
local EDGE = {[0] = "quantize", [5] = "delete", [11] = "stopAll", [16] = "newScene"}
local LONG_MS = 500
local longAt = {}           -- an edge pad held for its long press: the time it was pressed
local menu = nil            -- the Exquis's own menu open: "settings" or "sound" (B1)
local loopAt = nil          -- Loop pressed: the time, Tracks after 300 ms held (B4)
local sentTempo = -1        -- the tempo the Exquis was given
local sentScale = ""        -- the root and scale it was given
local encCC = {41, 42, 43, 44}  -- Notes: the encoders' CCs on channel 1, as the Exquis says (0Ah)
local pushCC = {21, 22, 23, 24}
-- The scales of Settings > Controllers (SessionWindow's), as the Exquis's custom scale: 12 steps on or off.
local SCALES = {
  {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, {0, 2, 4, 5, 7, 9, 11}, {0, 2, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 9, 10},
  {0, 1, 3, 5, 7, 8, 10}, {0, 2, 4, 6, 7, 9, 11}, {0, 2, 4, 5, 7, 9, 10}, {0, 1, 3, 5, 6, 8, 10},
  {0, 2, 3, 5, 7, 8, 11}, {0, 2, 3, 5, 7, 9, 11}, {0, 2, 4, 7, 9}, {0, 3, 5, 7, 10}, {0, 3, 5, 6, 7, 10},
}

-- The pads of the Tracks mode, from the top left (every row but the bottom one): a track each.
local TRACK_PADS = {55, 56, 57, 58, 59, 60, 50, 51, 52, 53, 54, 44, 45, 46, 47, 48, 49, 39, 40, 41, 42, 43,
                    33, 34, 35, 36, 37, 38, 28, 29, 30, 31, 32, 22, 23, 24, 25, 26, 27, 17, 18, 19, 20, 21,
                    11, 12, 13, 14, 15, 16, 6, 7, 8, 9, 10}

-- An LED from the palette: a CC (buttons, encoders) or a note (pads) on channel 16; its effect (polyphonic
-- aftertouch on the same number): 0 none, 1-3Dh darker, 3Fh pulsing, 7Eh pulsing green, 3Eh pulsing red.
local function led(kind, id, index, fx)
  if menu then return end
  local key = kind .. id
  if lit[key] ~= index then
    lit[key] = index
    stym.send(kind == "cc" and 0xBF or 0x9F, id, index)
  end
  fx = fx or 0
  if lit["fx" .. id] ~= fx then
    lit["fx" .. id] = fx
    stym.send(0xAF, id, fx)
  end
end

-- What the Developer Mode takes: everything but Settings and Sound, or only the buttons (Notes: the keyboard is the
-- Exquis's own); then its LEDs again.
local function devmode()
  local mask = mode == "notes" and 0x20 or 0x2F
  if menu then mask = menu == "settings" and 0x04 or 0x05 end  -- what the menu needs, the rest the Exquis's (B1)
  stym.send_sysex(0xF0, 0x00, 0x21, 0x7E, 0x7F, 0x00, mask, 0xF7)
  stym.send_sysex(0xF0, 0x00, 0x21, 0x7E, 0x7F, 0x03, 0xF7)
  lit = {}
end

local function setMode(m)
  if m == mode then return end
  mode = m
  devmode()
  stym.grid.refresh()
  on_state()
end

-- The track of column i (0-3) of the frame in the Session.
local function frameTrack(i)
  local t = stym.frame.col() + i
  if t < stym.song.tracks() then return t end
  return nil
end

local function turn(id, delta)
  local v = stym.get(id)
  if v then stym.set(id, math.max(0, math.min(1, v + delta))) end
end

-- The tempo, the root and the scale to the Exquis when they change. Chromatic leaves the Exquis its own scale.
local function syncSettings()
  local bpm = math.floor(stym.transport.tempo() + 0.5)
  if bpm ~= sentTempo then
    sentTempo = bpm
    stym.send_sysex(0xF0, 0x00, 0x21, 0x7E, 0x7F, 0x05, (bpm >> 7) & 0x7F, bpm & 0x7F, 0xF7)
  end
  local scale, root = stym.song.scale()
  local key = scale .. ":" .. root
  if key ~= sentScale then
    sentScale = key
    local steps = SCALES[scale + 1]
    if scale > 0 and steps then
      local m = {0xF0, 0x00, 0x21, 0x7E, 0x7F, 0x08}
      local on = {}
      for _, x in ipairs(steps) do on[x] = true end
      for x = 0, 11 do m[#m + 1] = on[x] and 1 or 0 end
      m[#m + 1] = 0xF7
      stym.send_sysex(0xF0, 0x00, 0x21, 0x7E, 0x7F, 0x06, root % 12, 0xF7)
      stym.send_sysex(m)
    end
  end
end

-- A setting changed on the Exquis (its Settings menu): the tempo, the root, a scale of Settings > Controllers.
local function settingFromExquis(b)
  local cmd = b[6]
  if cmd == 0x05 and #b >= 9 then
    local bpm = (b[7] << 7) | b[8]
    if bpm > 0 then
      sentTempo = bpm
      stym.transport.set_tempo(bpm)
    end
  elseif cmd == 0x06 and #b >= 8 then
    local scale = stym.song.scale()
    stym.song.set_scale(scale, b[7] % 12)
    sentScale = scale .. ":" .. (b[7] % 12)
  elseif cmd == 0x08 and #b >= 19 then
    local _, root = stym.song.scale()
    for k, steps in ipairs(SCALES) do
      local same = true
      local on = {}
      for _, x in ipairs(steps) do on[x] = true end
      for x = 0, 11 do
        if (b[7 + x] ~= 0) ~= (on[x] == true) then same = false break end
      end
      if same then
        stym.song.set_scale(k - 1, root)
        sentScale = (k - 1) .. ":" .. root
        break
      end
    end
  elseif cmd == 0x0A and #b >= 15 then  -- the encoders' CCs and their pushes'
    for i = 1, 4 do encCC[i], pushCC[i] = b[6 + i], b[10 + i] end
  end
end

function on_midi(m)
  -- Refresh (F0 00 21 7E 7F 03 ...): the Exquis lit its own LEDs (settings menu); everything again.
  if m.kind == "sysex" then
    local b = m.bytes
    if #b < 7 or b[2] ~= 0x00 or b[3] ~= 0x21 or b[4] ~= 0x7E or b[5] ~= 0x7F then return false end
    if b[6] == 0x03 then
      -- Refresh: 00 its Settings menu opened, 01 its Sound menu, 7Fh back to the keyboard; the menu its own (B1).
      local st = #b >= 8 and b[7] or 0x7F
      menu = (st == 0x00 and "settings") or (st == 0x01 and "sound") or nil
      lit = {}
      devmode()
      if not menu then
        stym.grid.refresh()
        on_state()
      end
      return true
    end
    settingFromExquis(b)
    return true
  end
  if menu then  -- in its menu: its tempo push (Settings, CC 118) tap tempo; the rest the menu's
    if m.channel == 16 and m.kind == "cc" and m.number == 118 and m.value > 0 then stym.press("cmd:tapTempo") end
    return true
  end
  local ch16 = m.channel == 16
  if ch16 and m.kind == "cc" then
    local n, v = m.number, m.value
    if n == 103 then  -- Loop: Notes; Tracks while held, after 300 ms (B4: no flash on a click)
      if v > 0 then loopAt = stym.time()
      else
        loopAt = nil
        setMode("notes")
      end
      return true
    end
    if n == 104 then  -- Session; held: the tempo on up and down
      tempoHeld = v > 0
      if v > 0 then setMode("session") end
      return true
    end
    if (n == 106 or n == 107) and (tempoHeld or mode == "tracks") then
      if v > 0 then stym.press(n == 107 and "cmd:metronome" or "cmd:tapTempo") end
      return true
    end
    if n >= 80 and n <= 85 and mode == "session" then  -- the slider: the frame on 4 tracks, placed (E-C2)
      if v > 0 then stym.frame.place((n - 80) * 4, stym.frame.row()) end
      return true
    end
    if (n == 106 or n == 107) and mode == "notes" then  -- Notes: down / up an octave (E-C1)
      if v > 0 then
        octave = math.max(-4, math.min(4, octave + (n == 107 and 1 or -1)))
        on_state()
      end
      return true
    end
    if n >= 110 and n <= 113 then  -- the encoders (relative, 64 = still)
      local i, delta = n - 110, (v - 64) / 100
      if mode == "session" then
        local t = frameTrack(i)
        if t then turn(ENC_IDS[encMode + 1] .. t, delta) end
      elseif mode == "tracks" and i < 3 then
        turn(ENC_IDS[i + 1] .. stym.song.track(), delta)
      elseif mode == "tracks" and v ~= 64 then  -- the 4th: the tempo (E-A2)
        stym.press(v > 64 and "cmd:tempoUp" or "cmd:tempoDown")
      end
      return true
    end
    if n >= 114 and n <= 117 then  -- their pushes: Session, what they turn
      if v > 0 and mode == "session" then  -- the 4th: Send B (E-C3)
        encMode = n - 114
        on_state()
      end
      return true
    end
    -- Notes: a CC of an MPE note on channel 16 (its Slide, CC 74), not a button: played (B2).
    if mode == "notes" and (n < 100 or n > 118) then
      stym.keyboard(m.bytes)
      return true
    end
    return false  -- Play, Rec, up, down, left, right: controller.json's map
  end
  if mode == "notes" then
    -- The Exquis's own keyboard: its notes, bends and pressures (MPE) played as a keyboard's; its encoders (CC 41-44
    -- on channel 1) and their pushes to controller.json's map.
    if m.kind == "cc" and m.channel == 1 then
      for i = 1, 4 do
        if m.number == encCC[i] then
          if encCC[i] == 40 + i then return false end  -- the default: controller.json's map (its takeover)
          stym.set("knob@" .. (i - 1), m.value / 127)
          return true
        end
        if m.number == pushCC[i] then
          if pushCC[i] == 20 + i then return false end
          if m.value > 0 then stym.press("cmd:knobPage") end
          return true
        end
      end
    end
    -- Transposed by the octave chosen, a key's release with the note it started (E-C1).
    local b = {}
    for i, x in ipairs(m.bytes) do b[i] = x end
    local st = b[1] & 0xF0
    if (st == 0x80 or st == 0x90 or st == 0xA0) and b[2] then
      local key = (b[1] & 0x0F) * 128 + b[2]
      if st == 0x90 and (b[3] or 0) > 0 then
        held[key] = math.max(0, math.min(127, b[2] + 12 * octave))
        b[2] = held[key]
      else
        b[2] = held[key] or math.max(0, math.min(127, b[2] + 12 * octave))
        if st ~= 0xA0 then held[key] = nil end
      end
    end
    stym.keyboard(b)
    return true
  end
  -- Session: the ends of the Select and Mute rows (E-C4); Clear and Quantise held as the grid's buttons.
  if mode == "session" and ch16 and (m.kind == "note_on" or m.kind == "note_off") and EDGE[m.number] then
    local down, what = m.kind == "note_on", EDGE[m.number]
    if what == "delete" or what == "quantize" then stym.grid.hold(what, down)
    else longAt[m.number] = down and stym.time() or nil end  -- Stop all, new scene: held half a second
    return true
  end
  if mode == "tracks" and ch16 and (m.kind == "note_on" or m.kind == "note_off") then
    if m.kind == "note_on" then
      for k, note in ipairs(TRACK_PADS) do
        if note == m.number and k - 1 < stym.song.tracks() then stym.song.set_track(k - 1) end
      end
      on_lights(nil)
    end
    return true
  end
  return false
end

-- The pads: the Session's lights in Session mode, the tracks in Tracks mode, none in Notes (the Exquis's own).
function on_lights(l)
  if mode == "session" and l then
    local shape = l.rows .. "x" .. l.cols .. ":" .. tostring(stym.grid.note(0, 0))
    if shape ~= noteShape then noteOf, noteShape = {}, shape end
    for i, p in ipairs(l) do
      local c, r = (i - 1) % l.cols, (i - 1) // l.cols
      local k = c * 100 + r
      local note = noteOf[k]
      if note == nil then
        note = stym.grid.note(c, r) or false
        noteOf[k] = note
      end
      if note then
        -- In the Session, a clip playing, waiting or stopping pulses by the Exquis's own effect, in its colour.
        local win = stym.window()
        local fx = nil
        if win == "session" or win == "none" then
          fx = (p.state == "playing" and 0x3F) or (p.state == "queued" and 0x7E) or (p.state == "stopping" and 0x3E)
        end
        if fx then led("n", note, p.color > 0 and p.color or 18, fx)
        else led("n", note, p.velocity, 0) end
      end
    end
  elseif mode == "tracks" then
    local cur, n = stym.song.track(), stym.song.tracks()
    for k, note in ipairs(TRACK_PADS) do
      led("n", note, k - 1 == cur and 18 or (k - 1 < n and 20 or 0))
    end
    for _, note in ipairs({0, 1, 2, 3, 4, 5}) do led("n", note, 0) end
  end
end

-- What encoder i (0-3) turns, 0 to 1, and whether it goes both ways (a pan), for its light.
local function encoderValue(i)
  local id
  if mode == "session" then
    local t = frameTrack(i)
    if t then id = ENC_IDS[encMode + 1] .. t end
  elseif mode == "tracks" then
    if i < 3 then id = ENC_IDS[i + 1] .. stym.song.track() end
  else
    id = "knob@" .. i
  end
  if not id then return nil end
  local v = stym.get(id)
  if v and id:sub(1, 6) == "mixPan" then v = math.abs(v * 2 - 1) end
  return v
end

function on_tick()
  local now = stym.time()
  if loopAt and now - loopAt >= 300 then
    loopAt = nil
    setMode("tracks")
  end
  for note, t in pairs(longAt) do
    if now - t >= LONG_MS then
      longAt[note] = nil
      if EDGE[note] == "stopAll" then stym.session.stop(-1) else stym.press("cmd:newScene") end
    end
  end
  syncSettings()
  if menu then return end
  -- The encoders darker the lower what they turn, as Live's script.
  for i = 0, 3 do
    local v = encoderValue(i)
    local fx = v and math.floor((1 - math.max(0, math.min(1, v))) * 0.99 * 0x3D) or 0
    if lit["fx" .. (110 + i)] ~= fx then
      lit["fx" .. (110 + i)] = fx
      stym.send(0xAF, 110 + i, fx)
    end
  end
  led("cc", 108, stym.can_undo() and 20 or 0)  -- Undo and Redo dimmed with nothing to do (E-A3)
  led("cc", 109, stym.can_redo() and 20 or 0)
  if mode ~= "session" then return end
  -- The rows Mute, Solo and Select of the frame's tracks, as Live lights them.
  local cur = stym.song.track()
  for i = 0, 3 do
    local t = frameTrack(i)
    if t and stym.song.track_used(t) then
      led("n", 12 + i, stym.mixer.mute(t) and 20 or 17)
      led("n", 6 + i, stym.mixer.solo(t) and 10 or 20)
      led("n", 1 + i, t == cur and 19 or 20)
    else
      led("n", 12 + i, 0)
      led("n", 6 + i, 0)
      led("n", 1 + i, 0)
    end
  end
  for note in pairs(EDGE) do led("n", note, 20) end  -- Stop all, new scene, Clear, Quantise (E-C4)
  led("n", 10, 20)                                               -- Duplicate
end

function on_state()
  led("cc", 105, stym.transport.playing() and 18 or 20)    -- Play/Stop
  led("cc", 102, stym.transport.recording() and 19 or 20)  -- Record
  led("cc", 103, mode ~= "session" and 18 or 20)            -- Loop: Notes, Tracks
  led("cc", 104, mode == "session" and 18 or 20)            -- Session
  -- Down and up (Notes: lit the way the octave goes), Undo and Redo dimmed with nothing to do (E-A3).
  led("cc", 106, (mode == "notes" and octave < 0) and 18 or 20)
  led("cc", 107, (mode == "notes" and octave > 0) and 18 or 20)
  -- The encoders in the colours of what they turn: Session, the one chosen bright.
  for i = 0, 3 do
    led("cc", 110 + i, mode == "session" and (i == encMode and 18 or 20) or 4 + 2 * i, lit["fx" .. (110 + i)])
  end
  on_tick()
end

function init()
  lit, held, noteOf, longAt = {}, {}, {}, {}
  octave = 0
  mode = "notes"
  menu, loopAt = nil, nil
  sentTempo, sentScale = -1, ""
  encCC, pushCC = {41, 42, 43, 44}, {21, 22, 23, 24}
  devmode()
  stym.send_sysex(0xF0, 0x00, 0x21, 0x7E, 0x7F, 0x0A, 0xF7)  -- the encoders' CCs, please
  on_state()
end
