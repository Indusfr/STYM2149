-- Push 2 / 3 in User mode, working as with Ableton Live (Indus, 13/12/2026 15:34: « Oui »). The facts from
-- Ableton's "Push 2 MIDI and Display Interface Manual" and the notes of danielknng/push3-protocol-docs (facts only:
-- that repository has no licence). The grid, the scene and track buttons, Stop, Mute, Solo, Shift, Session, Delete,
-- Duplicate, Quantize, Record, Play, the arrows: controller.json's.
--   Encoders 1-8 (CC 71-78, relative two's complement)  Mix: the frame's volumes, then pans, then sends (Mix again,
--                          or Push 3's Volume and Pan/Send); Device: the knobs' page; touching one shows its value.
--   Master encoder (CC 79)  the Master's volume.    Tempo encoder (CC 14)  the tempo (Shift: the pattern).
--   Swing encoder (Push 2) / position knob (Push 3) (CC 15)  the knobs' page.
--   Page < > (CC 62, 63)    the knobs' page.        Upper row (CC 102-109)  the frame's track becomes the current.
--   Tap Tempo, Metronome, Repeat (note repeat), Accent (the pads at 127), Note (the keyboard), Layout (the drums),
--   Clip (the Piano Roll), Browse (the Instruments window), Shift + Undo (Redo), Octave - / + (the Session's rows).
--   Touch strip             the pitch bend of the instrument.
local shift, accent = false, false
local accented = {}  -- the pads pressed at 127 by Accent, by note
local enc = "volume"       -- "volume", "pan", "send", "device"
local lit = {}

local PREFIX = {volume = "mixFad@f", pan = "mixPan@f", send = "mixSend@f"}

local function led(cc, v)
  if lit[cc] ~= v then
    lit[cc] = v
    stym.send(0xB0, cc, v)
  end
end

local function step(v)  -- two's complement: 1-63 right, 64-127 left
  return v < 64 and v or v - 128
end

local function encoderId(i)
  if enc == "device" then return "knob@" .. i end
  return PREFIX[enc] .. i
end

local function turn(id, v)
  local now = stym.get(id)
  if now then stym.set(id, math.max(0, math.min(1, now + step(v) / 200))) end
end

local function padOf(note)
  for r = 0, stym.grid.rows() - 1 do
    for c = 0, stym.grid.cols() - 1 do
      if stym.grid.note(c, r) == note then return c, r end
    end
  end
  return nil
end

local PRESS = {
  [3] = "cmd:tapTempo", [9] = "cmd:metronome", [56] = "cmd:noteRepeat", [50] = "cmd:modeKeys",
  [31] = "cmd:modeDrums", [113] = "cmd:modePianoRoll", [111] = "cmd:instruments", [62] = "cmd:knobPagePrev",
  [63] = "cmd:knobPage", [54] = "cmd:sessionDown", [55] = "cmd:sessionUp",
}

function on_midi(m)
  if m.kind == "pb" and m.channel == 1 then  -- the touch strip
    stym.keyboard(m.bytes)
    return true
  end
  if m.channel ~= 1 then return false end
  if m.kind == "note_on" or m.kind == "note_off" then
    local n = m.number
    if n <= 12 then  -- the encoders', the jog wheel's and the strip's touches
      if m.kind == "note_on" and m.value > 0 and n <= 7 then
        local id = encoderId(n)
        local v = stym.get(id)
        if v then on_param(id, tostring(math.floor(v * 100 + 0.5)) .. " %") end
      end
      return true
    end
    -- Accent: the pads at 127; a pad's release goes where its press went, Accent changed since or not (review of
    -- #79, B3).
    if n >= 36 and n <= 99 then
      local c, r = padOf(n)
      if not c then return false end
      if m.kind == "note_on" and m.value > 0 then
        if not accent then return false end
        stym.grid.press(c, r, 127)
        accented[n] = true
        return true
      end
      if not accented[n] then return false end
      accented[n] = nil
      stym.grid.release(c, r)
      return true
    end
    return false
  end
  if m.kind ~= "cc" then return false end
  local n, v = m.number, m.value
  if n >= 71 and n <= 78 then turn(encoderId(n - 71), v) return true end
  if n == 79 then turn("mixMaster", v) return true end
  if n == 14 then
    if shift then stym.press(step(v) > 0 and "cmd:nextPattern" or "cmd:prevPattern")
    else stym.press(step(v) > 0 and "cmd:tempoUp" or "cmd:tempoDown") end
    return true
  end
  if n == 15 then  -- Push 2: the swing encoder; Push 3: the position knob (0 / 127: the tempo knob's press)
    if v ~= 0 and v ~= 127 then stym.press(step(v) > 0 and "cmd:knobPage" or "cmd:knobPagePrev") end
    return true
  end
  if n == 49 then shift = v > 0 return false end  -- Shift: the grid's too
  if v == 0 then
    return n == 112 or n == 110 or n == 114 or n == 115 or n == 57 or (n >= 102 and n <= 109) or PRESS[n] ~= nil
  end
  if n == 119 and shift then stym.press("cmd:redo") return true end
  if n == 112 then  -- Mix: volumes, pans, sends in turn
    enc = (enc == "volume") and "pan" or (enc == "pan") and "send" or "volume"
    on_param("Encoders", enc)
    return true
  end
  if n == 114 then enc = "volume" on_param("Encoders", enc) return true end
  if n == 115 then enc = (enc == "pan") and "send" or "pan" on_param("Encoders", enc) return true end
  if n == 110 then enc = "device" on_param("Encoders", "device") return true end
  if n == 57 then accent = not accent return true end
  if n >= 102 and n <= 109 then
    local t = stym.frame.col() + n - 102
    if t < stym.song.tracks() then stym.song.set_track(t) end
    return true
  end
  if PRESS[n] then stym.press(PRESS[n]) return true end
  return false
end

-- No screen written (after the 0.9.0): the value goes to the log.
function on_param(name, value)
  print(name .. ": " .. value)
end

-- The buttons' LEDs (white buttons: 0 off, 6 dim, 127 lit).
function on_tick()
  led(112, (enc ~= "device") and 127 or 6)
  led(114, enc == "volume" and 127 or 6)
  led(115, (enc == "pan" or enc == "send") and 127 or 6)
  led(110, enc == "device" and 127 or 6)
  led(57, accent and 127 or 6)
  led(3, 6)
  led(9, 6)
  local w = stym.window()
  led(113, w == "pianoroll" and 127 or 6)
  local first, tracks, cur = stym.frame.col(), stym.song.tracks(), stym.song.track()
  for i = 0, 7 do
    local t = first + i
    led(102 + i, t < tracks and stym.song.track_used(t) and ((t == cur) and 127 or 6) or 0)
  end
end

function init()
  shift, accent, enc, lit, accented = false, false, "volume", {}, {}
  on_tick()
end
