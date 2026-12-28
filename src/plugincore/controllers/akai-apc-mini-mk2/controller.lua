-- Akai APC mini mk2, as with Ableton Live (Indus, 13/12/2026 14:27, « Tu fais les APC façon Live »):
--   Track buttons      Clip Stop (default), Solo, Mute, Rec Arm or Select of the frame's 8 tracks, chosen by Shift +
--                      the scene buttons 1 to 5, as printed under them; lit by the state of their track.
--   Shift + scene 8    Stop All Clips.
--   Faders             Volume (default), Pan, Send or Device (the knobs' page), chosen by Shift + track buttons 5 to
--                      8; the 9th fader the Master.
--   Shift + track 1-4  up, down, left, right: the frame.
-- The pads and the scene buttons stay the Session's (controller.json); Shift + scene buttons 6 and 7 (Drum, Note)
-- stay the APC's own modes.
local TRACK = 100       -- the first track button's note, from the left
local SCENE = 112       -- the first scene button's note, from the top
local SHIFT = 122
local shift = false
local mode = 1              -- 1 Clip Stop, 2 Solo, 3 Mute, 4 Rec Arm, 5 Select
local faders = 1            -- 1 Volume, 2 Pan, 3 Send, 4 Device
local lit = {}
local FADER_IDS = {"mixFad@f", "mixPan@f", "mixSend@f"}
local MODE_NAMES = {"Clip Stop", "Solo", "Mute", "Rec Arm", "Select"}
local FADER_NAMES = {"Volume", "Pan", "Send", "Device"}

local function led(note, v)
  if lit[note] ~= v then
    lit[note] = v
    stym.send(0x90, note, v)
  end
end

local function track(i)
  local t = stym.frame.col() + i
  if t < stym.song.tracks() then return t end
  return nil
end

function on_midi(m)
  if m.kind ~= "note_on" and m.kind ~= "note_off" then
    if m.kind == "cc" and m.number >= 48 and m.number <= 55 and faders > 1 then
      local i = m.number - 48
      if faders == 4 then stym.set("knob@" .. i, m.value / 127)
      else stym.set(FADER_IDS[faders] .. i, m.value / 127) end
      return true
    end
    return false  -- the faders in Volume, the Master: controller.json's map
  end
  local n, on = m.number, m.kind == "note_on"
  if n == SHIFT then
    shift = on
    lit = {}
    return false  -- the Session's Shift too
  end
  if n >= TRACK and n < TRACK + 8 then
    local i = n - TRACK
    if on then
      if shift and i < 4 then
        stym.press(({"cmd:sessionUp", "cmd:sessionDown", "cmd:sessionLeft", "cmd:sessionRight"})[i + 1])
      elseif shift then
        faders = i - 3
        stym.log("Faders: " .. FADER_NAMES[faders])
      else
        local t = track(i)
        if t then
          if mode == 1 then stym.session.stop(t)
          elseif mode == 2 then stym.mixer.set_solo(t, not stym.mixer.solo(t))
          elseif mode == 3 then stym.mixer.set_mute(t, not stym.mixer.mute(t))
          else stym.song.set_track(t) end
        end
      end
    end
    on_tick()
    return true
  end
  if shift and n >= SCENE and n < SCENE + 8 then
    local i = n - SCENE
    if on then
      if i < 5 then mode = i + 1
      elseif i == 7 then for t = 0, stym.song.tracks() - 1 do stym.session.stop(t) end end
    end
    on_tick()
    return true
  end
  return false
end

-- The track buttons: Clip Stop lit on tracks that play, Solo on the soloed, Mute on those heard (as Live), Rec Arm
-- and Select on the current track; Shift held: the modes chosen.
function on_tick()
  local cur = stym.song.track()
  for i = 0, 7 do
    local v = 0
    if shift then
      v = ((i >= 4 and i - 3 == faders) and 1 or 0)
    else
      local t = track(i)
      if t and stym.song.track_used(t) then
        if mode == 1 then v = stym.session.clip(t) >= 0 and 1 or 0
        elseif mode == 2 then v = stym.mixer.solo(t) and 1 or 0
        elseif mode == 3 then v = stym.mixer.mute(t) and 0 or 1
        else v = t == cur and 1 or 0 end
      end
    end
    led(TRACK + i, v)
  end
  if shift then
    for i = 0, 7 do led(SCENE + i, (i < 5 and i + 1 == mode) and 1 or 0) end
  else
    for i = 0, 7 do lit[SCENE + i] = nil end  -- the scenes' lights the Session's again
  end
end

function init()
  lit, shift, mode, faders = {}, false, 1, 1
end
