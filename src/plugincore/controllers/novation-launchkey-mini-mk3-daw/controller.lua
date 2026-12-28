-- Launchkey MK3 and Launchkey Mini MK3 in DAW mode, working as with Ableton Live, after Novation's
-- "Launchkey [MK3] Programmer's Reference Guide" v1 (the Mini's buttons are a subset):
--   Pads (Session)     the Session's 2 x 8 clips under the red frame; > (CC 104, ch. 1) launches the row's scene.
--   Stop/Solo/Mute (CC 105, ch. 1)   the bottom row Stop, Solo, Mute of the frame's 8 tracks, then the clips again.
--   Pots (CC 21-28, ch. 16)   by the mode chosen on the Launchkey (reported on CC 9): Volume, Device (the knobs'
--                      page), Pan, Send-A (the sends); Send-B and the Custom Modes not ours.
--   Faders (CC 53-60, ch. 16; 61 the Master)  Volume, Device or Send-A (reported on CC 10); their buttons
--                      CC 37-44 select the bank's track (controller.json).
--   Track - / +        the current track, the frame following it; Scene up / down (CC 106, 107): the Session's rows.
--   Shift (CC 108, ch. 1) + Undo: Redo. Play, Stop, Record, Loop, Capture, Quantise, Click, Undo: controller.json's map.
local shift = false
local ssm = 0               -- the bottom row: 0 the clips, 1 Stop, 2 Solo, 3 Mute
local SSM_LED = {0, 5, 45, 13}
local potMode, faderMode, padMode = 3, 1, 2
local lit = {}

local function potId(i)
  if potMode == 1 then return "mixFad@" .. i end
  if potMode == 2 then return "knob@" .. i end
  if potMode == 3 then return "mixPan@" .. i end
  if potMode == 4 then return "mixSend@" .. i end
  return nil
end

local function faderId(i)
  if i == 8 then return faderMode == 1 and "mixMaster" or nil end
  if faderMode == 1 then return "mixFad@" .. i end
  if faderMode == 2 then return "knob@" .. i end
  if faderMode == 4 then return "mixSend@" .. i end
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
  if m.channel == 1 then
    if n == 108 then shift = v > 0 return true end
    if n == 105 then
      if v > 0 then
        ssm = (ssm + 1) % 4
        stym.send(0xB0, 105, SSM_LED[ssm + 1])
        stym.grid.refresh()
      end
      return true
    end
    return false  -- CC 104: the grid's scene button
  end
  if m.channel ~= 16 then return false end
  if n == 3 then padMode = v lit = {} stym.grid.refresh() return true end
  if n == 9 then potMode = v return true end
  if n == 10 then faderMode = v return true end
  if n == 104 or n == 105 then return true end  -- Scene up / down's copies for the Mini's scripts
  if n == 77 and shift then
    if v > 0 then stym.press("cmd:redo") end
    return true
  end
  if n == 102 or n == 103 then  -- Track - / +
    if v > 0 then
      stym.press(n == 102 and "cmd:prevTrack" or "cmd:nextTrack")
      follow()
    end
    return true
  end
  if n >= 21 and n <= 28 then
    local id = potId(n - 21)
    if id then stym.set(id, v / 127) end
    return true
  end
  if n >= 53 and n <= 61 then
    local id = faderId(n - 53)
    if id then stym.set(id, v / 127) end
    return true
  end
  return false  -- the transport and the fader buttons: controller.json's map
end

function on_lights(l)
  if padMode ~= 2 then return end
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
end

function init()
  lit, shift, ssm = {}, false, 0
  potMode, faderMode, padMode = 3, 1, 2
  stym.send(0xB0, 105, 0)
end
