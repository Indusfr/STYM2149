-- Maschine (Studio, MK3, Maschine+) in MIDI mode with the Controller Editor template "STYM2149" (Indus, 13/12/2026
-- 14:25: « la MIDI maintenant »; the native driver after the 0.9.0). The template (the Controllers manual, 4.8):
-- pads notes 36-51 on channel 1 with poly aftertouch, knobs 1-8 CC 14-21 on channel 1; every button a momentary CC
-- (127 / 0) on channel 16 with its LED "for MIDI in":
--   Group A-H 20-27   Play 40  Rec 41  Stop 42  Restart 43  Erase 44  Tap 45  Follow 46  Shift 47
--   Pad Mode 48  Keyboard 49  Chords 50  Step 51  Fixed Vel 52  Note Repeat 53
--   Scene 54  Pattern 55  Events 56  Variation 57  Duplicate 58  Select 59  Solo 60  Mute 61
--   Mixer 62  Plug-in 63  Browser 64  Arranger 65  Volume 66  Swing 67  Tempo 68  Auto 69
--   Page < > 70 71   the 4-D encoder: turn 72 (relative, 64 still), push 73, left 74, right 75, up 76, down 77
-- As in Maschine:
--   Group A-H        the track of the Mixer's bank (Shift: the bank A = tracks 1-8, B = 9-16...); held Mute or
--                    Solo + Group: its mute or solo.
--   Pad Mode         the drum pads; Keyboard the keyboard; Arranger the clips (Session); Pattern the Piano Roll;
--                    Scene the Sequencer; Step the step recording.
--   Fixed Vel        the pads at 127; Note Repeat the note repeat.
--   Shift + pad 1, 2, 5   Undo, Redo, Quantize (as Maschine's).
--   Duplicate        duplicate; Play, Stop, Rec, Restart, Tap (Shift + Tap: the metronome).
--   Plug-in, Mixer, Volume, Browser   the knobs' page Sound, Mixer, Mixer, the Instruments window; Page < >
--                    the knobs' page.
--   4-D encoder      the tempo (Shift: the pattern); left / right the track, up / down the Session's rows.
local shift, fixed, muteHeld, soloHeld = false, false, false, false
local taken = {}  -- the pads whose press the script took, by note: "shift" or "fixed"
local lit = {}

local function led(cc, v)
  if lit[cc] ~= v then
    lit[cc] = v
    stym.send(0xBF, cc, v)
  end
end

-- The pad (column, row) of a note, nil when none.
local function padOf(note)
  for r = 0, stym.grid.rows() - 1 do
    for c = 0, stym.grid.cols() - 1 do
      if stym.grid.note(c, r) == note then return c, r end
    end
  end
  return nil
end

-- The pad's number 1-16 as printed (bottom left 1), from its note.
local function padNumber(note) return note - 35 end

local function knobPage(name)
  for p = 0, stym.knobs.pages() - 1 do
    if stym.knobs.name(p) == name then stym.knobs.set_page(p) return end
  end
end

local PRESS = {
  [40] = "cmd:playStop", [41] = "cmd:record", [42] = "cmd:stop", [48] = "cmd:modeDrums", [49] = "cmd:modeKeys",
  [51] = "cmd:stepRecord", [53] = "cmd:noteRepeat", [54] = "cmd:modeSequencer", [55] = "cmd:modePianoRoll",
  [58] = "cmd:duplicate", [64] = "cmd:instruments", [65] = "cmd:modeSession", [70] = "cmd:knobPagePrev",
  [71] = "cmd:knobPage", [74] = "cmd:prevTrack", [75] = "cmd:nextTrack", [76] = "cmd:sessionUp",
  [77] = "cmd:sessionDown",
}

function on_midi(m)
  -- The pads: Shift + pad 1, 2, 5; Fixed Vel at 127.
  if m.channel == 1 and (m.kind == "note_on" or m.kind == "note_off") and m.number >= 36 and m.number <= 51 then
    local on = m.kind == "note_on" and m.value > 0
    -- A pad's release goes where its press went, whatever Shift or Fixed Vel became since (review of #79, B2).
    if not on then
      local how = taken[m.number]
      taken[m.number] = nil
      if how == "fixed" then
        local c, r = padOf(m.number)
        stym.grid.release(c, r)
      end
      return how ~= nil
    end
    if shift then
      local n = padNumber(m.number)
      if n == 1 then stym.press("cmd:undo")
      elseif n == 2 then stym.press("cmd:redo")
      elseif n == 5 then stym.press("cmd:quantize") end
      taken[m.number] = "shift"
      return true
    end
    if fixed then
      local c, r = padOf(m.number)
      if c then
        stym.grid.press(c, r, 127)
        taken[m.number] = "fixed"
        return true
      end
    end
    return false
  end
  if m.kind ~= "cc" or m.channel ~= 16 then return false end
  local n, v = m.number, m.value
  local down = v > 0
  if n == 47 then shift = down return true end
  if n == 60 then soloHeld = down return true end
  if n == 61 then muteHeld = down return true end
  if n == 72 then  -- the 4-D encoder, relative
    local d = v - 64
    if d ~= 0 then
      if shift then stym.press(d > 0 and "cmd:nextPattern" or "cmd:prevPattern")
      else stym.press(d > 0 and "cmd:tempoUp" or "cmd:tempoDown") end
    end
    return true
  end
  if not down then return true end
  if n >= 20 and n <= 27 then  -- Group A-H
    local i = n - 20
    if shift then
      stym.mixer.set_bank(i * 8)
    else
      local t = stym.mixer.bank() + i
      if t < stym.song.tracks() then
        if muteHeld then stym.mixer.set_mute(t, not stym.mixer.mute(t))
        elseif soloHeld then stym.mixer.set_solo(t, not stym.mixer.solo(t))
        else stym.song.set_track(t) end
      end
    end
    return true
  end
  if n == 52 then fixed = not fixed return true end
  if n == 43 then stym.transport.stop() stym.transport.play() return true end
  if n == 45 then stym.press(shift and "cmd:metronome" or "cmd:tapTempo") return true end
  if n == 63 then knobPage("Sound") return true end
  if n == 62 or n == 66 then knobPage("Mixer") return true end
  if PRESS[n] then stym.press(PRESS[n]) return true end
  return true  -- the template's other buttons: nothing yet
end

-- The LEDs: the groups (the current track bright, the bank's others dim; Mute or Solo held, their state), the
-- transport, Shift, Fixed Vel, the window in front.
function on_tick()
  local first, tracks, cur = stym.mixer.bank(), stym.song.tracks(), stym.song.track()
  for i = 0, 7 do
    local t, v = first + i, 0
    if t < tracks and stym.song.track_used(t) then
      if muteHeld then v = stym.mixer.mute(t) and 0 or 127
      elseif soloHeld then v = stym.mixer.solo(t) and 127 or 0
      else v = (t == cur) and 127 or 16 end
    end
    led(20 + i, v)
  end
  led(40, stym.transport.playing() and 127 or 16)
  led(41, stym.transport.recording() and 127 or 16)
  led(47, shift and 127 or 16)
  led(52, fixed and 127 or 16)
  local w = stym.window()
  led(65, w == "session" and 127 or 16)
  led(55, w == "pianoroll" and 127 or 16)
  led(54, w == "sequencer" and 127 or 16)
end

function init()
  shift, fixed, muteHeld, soloHeld = false, false, false, false
  taken = {}
  lit = {}
  on_tick()
end
