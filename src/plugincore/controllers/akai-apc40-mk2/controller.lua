-- Akai APC40 mkII in its Ableton Live mode (init 0x41), as with Ableton Live (Indus, 13/12/2026 14:27, « Tu
-- fais les APC façon Live »), after Akai's "APC40 mkII Communications Protocol":
--   Each track strip   (its channel 1-8) Clip Stop (note 52), Track Select (51), Activator = mute (50), Solo (49),
--                      Record Arm (48) of the frame's 8 tracks, lit by their state.
--   Track knobs        (CC 48-55) Pan (default), Sends or User (the knobs' page), chosen by PAN, SENDS, USER (notes
--                      87-89); their rings follow the values.
--   Device knobs       (CC 16-23) the knobs' page; Device ◀ ▶ (58, 59) and Bank ◀ ▶ (60, 61) its previous and next page.
--   Master fader       (CC 14) the Master.
--   Tempo knob         (CC 13, relative) the tempo; Tap Tempo (99), Metronome (90).
--   Arrows             (94-97) the frame; Shift + arrows: a whole bank.
-- The clips, the scenes, Stop All Clips, the faders, Play and Record stay controller.json's.
local knobs = 1             -- 1 Pan, 2 Sends, 3 User
local shift = false
local lit = {}
local sent = {}
local KNOB_IDS = {"mixPan@f", "mixSend@f"}

local function led(channel, note, v)
  local key = channel * 128 + note
  if lit[key] ~= v then
    lit[key] = v
    stym.send(0x90 + channel - 1, note, v)
  end
end

local function track(i)
  local t = stym.frame.col() + i
  if t < stym.song.tracks() then return t end
  return nil
end

local function knobId(i)
  if knobs == 3 then return "knob@" .. i end
  return KNOB_IDS[knobs] .. i
end

function on_midi(m)
  local n, ch = m.number, m.channel
  if m.kind == "cc" then
    if ch == 1 and n >= 48 and n <= 55 then
      stym.set(knobId(n - 48), m.value / 127)
      sent[n] = m.value
      return true
    end
    if ch == 1 and n >= 16 and n <= 23 then
      stym.set("knob@" .. (n - 16), m.value / 127)
      sent[n] = m.value
      return true
    end
    if ch == 1 and n == 13 then  -- tempo: 1-63 clockwise, 65-127 anticlockwise
      if m.value > 0 then stym.press(m.value < 64 and "cmd:tempoUp" or "cmd:tempoDown") end
      return true
    end
    return false
  end
  if m.kind ~= "note_on" and m.kind ~= "note_off" then return false end
  local on = m.kind == "note_on"
  if n == 98 then shift = on return false end  -- the Session's Shift too
  if n >= 48 and n <= 52 and ch <= 8 then
    if on then
      local t = track(ch - 1)
      if t then
        if n == 52 then stym.session.stop(t)
        elseif n == 50 then stym.mixer.set_mute(t, not stym.mixer.mute(t))
        elseif n == 49 then stym.mixer.set_solo(t, not stym.mixer.solo(t))
        else stym.song.set_track(t) end
      end
      on_tick()
    end
    return true
  end
  if n >= 87 and n <= 89 then
    if on then
      knobs = n - 86
      sent = {}
      on_tick()
    end
    return true
  end
  if n >= 58 and n <= 61 then
    if on then stym.press((n % 2 == 0) and "cmd:knobPagePrev" or "cmd:knobPage") end
    return true
  end
  if n >= 94 and n <= 97 then  -- up, down, right, left
    if on then
      local dx, dy = 0, 0
      if n == 94 then dy = -1 elseif n == 95 then dy = 1 elseif n == 96 then dx = 1 else dx = -1 end
      local times = shift and 2 or 1
      for _ = 1, times do
        if stym.frame.can_move(dx, dy) then stym.frame.move(dx, dy) end
      end
    end
    return true
  end
  if n == 99 or n == 90 then
    if on then stym.press(n == 99 and "cmd:tapTempo" or "cmd:metronome") end
    return true
  end
  return false
end

function on_tick()
  local cur = stym.song.track()
  for i = 0, 7 do
    local t, ch = track(i), i + 1
    if t and stym.song.track_used(t) then
      led(ch, 52, stym.session.clip(t) >= 0 and 1 or 0)
      led(ch, 51, t == cur and 1 or 0)
      led(ch, 50, stym.mixer.mute(t) and 0 or 1)
      led(ch, 49, stym.mixer.solo(t) and 1 or 0)
      led(ch, 48, t == cur and 1 or 0)
    else
      for _, note in ipairs({48, 49, 50, 51, 52}) do led(ch, note, 0) end
    end
  end
  for i = 1, 3 do led(1, 86 + i, i == knobs and 1 or 0) end
  -- The rings: the values of the knobs' targets.
  for i = 0, 7 do
    for _, pair in ipairs({{48 + i, knobId(i)}, {16 + i, "knob@" .. i}}) do
      local v = stym.get(pair[2])
      if v then
        local cc = math.floor(v * 127 + 0.5)
        if sent[pair[1]] ~= cc then
          sent[pair[1]] = cc
          stym.send(0xB0, pair[1], cc)
        end
      end
    end
  end
end

function init()
  lit, sent, knobs, shift = {}, {}, 1, false
  for i = 0, 7 do
    stym.send(0xB0, 56 + i, 1)  -- the track knobs' rings: single dot
    stym.send(0xB0, 24 + i, 1)  -- the device knobs' rings
  end
  on_tick()
end
