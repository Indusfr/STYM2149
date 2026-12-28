-- Komplete Kontrol keyboards in their DAW mode: the S-Series MK2 and MK3, the A- and M-Series, through
-- Native Instruments' Host Integration (its service must run on the computer: installed with Komplete Kontrol,
-- Windows and macOS). Its port: « Komplete Kontrol DAW - 1 » (S MK2), « KONTROL S49 MK3 DAW », « Komplete Kontrol A
-- DAW »... The messages after the facts of the MIT-licensed flmidi-nihia layer (Pablo Peral, Native Instruments)
-- shipped with FL Studio's script (protocol 3): BF 01 03 wakes the keyboard up, BF 02 01 lets it go.
--   Transport       Play, Rec, Count-in, Stop, Loop, Metro, Tempo (tap), Undo, Redo, Quantize: controller.json's
--                   map. Restart: Stop then Play. Clear held: Delete held (with a pad of a grid, or the Session's
--                   cell). Auto: the clips' Rec.
--   Mute, Solo      the current track's.
--   4D encoder      left / right the current track; up / down the pattern; turned: as a grid's wheel (the frame,
--                   the instruments when their window is open); pushed: its push (controller.json); Shift + push:
--                   the Instruments window.
--   Bank buttons    the Mixer's bank of 8.
--   The 8 knobs     the bank's volumes; with Shift the pans; touched, the screens show them.
--   The screens     the bank's tracks: names, volume and pan, mute, solo, the current track.
-- To check on Indus's Kontrol S49 MK2.
local cache = {}
local lights = {}
local HEADER = {0xF0, 0x00, 0x21, 0x09, 0x00, 0x00, 0x44, 0x43, 0x01, 0x00}

local function signed(v)  -- 7 bits, two's complement
  return v >= 64 and v - 128 or v
end

local function info(kind, value, track, text)
  local key = kind * 16 + track
  local v = tostring(value) .. "|" .. (text or "")
  if cache[key] == v then return end
  cache[key] = v
  local m = {}
  for _, b in ipairs(HEADER) do m[#m + 1] = b end
  m[#m + 1], m[#m + 2], m[#m + 3] = kind, value, track
  if text then
    for i = 1, #text do
      local b = text:byte(i)
      m[#m + 1] = (b >= 32 and b <= 126) and b or 32
    end
  end
  m[#m + 1] = 0xF7
  stym.send_sysex(m)
end

local function light(cc, v)
  if lights[cc] ~= v then
    lights[cc] = v
    stym.send(0xBF, cc, v)
  end
end

local function nudge(id, d)
  local cur = stym.get(id)
  if cur then stym.set(id, math.max(0, math.min(1, cur + d))) end
end

function on_midi(m)
  if m.kind ~= "cc" or m.channel ~= 16 then return false end
  local n, v = m.number, m.value
  if n == 1 then return true end  -- the keyboard's answer to the hello
  if n == 17 then  -- Restart
    if v > 0 then
      stym.transport.stop()
      stym.transport.play()
    end
    return true
  end
  if n == 21 then stym.grid.hold("delete", v > 0) return true end  -- Clear
  if n == 35 then  -- Auto
    if v > 0 then stym.press("cmd:recordClips") end
    return true
  end
  if n == 67 or n == 68 then  -- Mute, Solo: the current track
    if v > 0 then
      local t = stym.song.track()
      if n == 67 then stym.mixer.set_mute(t, not stym.mixer.mute(t))
      else stym.mixer.set_solo(t, not stym.mixer.solo(t)) end
    end
    return true
  end
  if n == 48 then  -- 4D left / right: the current track
    local t = math.max(0, math.min(stym.song.tracks() - 1, stym.song.track() + signed(v)))
    stym.song.set_track(t)
    return true
  end
  if n == 50 then  -- 4D up / down: the pattern
    stym.press(signed(v) > 0 and "cmd:nextPattern" or "cmd:prevPattern")
    return true
  end
  if n == 49 then  -- the banks
    stym.press(signed(v) > 0 and "cmd:mixBankRight" or "cmd:mixBankLeft")
    return true
  end
  if n == 52 then  -- 4D turned: as a wheel
    local d = signed(v)
    for _ = 1, math.min(8, math.abs(d)) do stym.press(d > 0 and "cmd:frameRight" or "cmd:frameLeft") end
    return true
  end
  if n == 100 or n == 101 then  -- 4D turned with the current track's volume or pan shown
    local t = stym.song.track() - stym.mixer.bank()
    if t >= 0 and t < 8 then nudge((n == 100 and "mixFad@" or "mixPan@") .. t, signed(v) / 200) end
    return true
  end
  if n >= 80 and n <= 87 then nudge("mixFad@" .. (n - 80), signed(v) / 200) return true end
  if n >= 88 and n <= 95 then nudge("mixPan@" .. (n - 88), signed(v) / 200) return true end
  return false
end

local function panText(p)
  if not p then return "" end
  local c = math.floor((p - 0.5) * 200 + 0.5)
  if c == 0 then return "C" end
  return (c < 0 and "L" or "R") .. math.abs(c)
end

function on_tick()
  local bank, tracks, cur = stym.mixer.bank(), stym.song.tracks(), stym.song.track()
  for i = 0, 7 do
    local t = bank + i
    if t < tracks then
      info(64, 1, i)  -- a track there
      info(72, 0, i, (t + 1) .. " " .. stym.song.track_name(t))
      local vol = stym.get("mixFad@" .. i)
      local pan = stym.get("mixPan@" .. i)
      info(70, 0, i, vol and (math.floor(vol * 100 + 0.5) .. "%") or "")
      info(71, 0, i, panText(pan))
      info(67, stym.mixer.mute(t) and 1 or 0, i)
      info(68, stym.mixer.solo(t) and 1 or 0, i)
      info(66, t == cur and 1 or 0, i)
      if vol then light(80 + i, math.floor(vol * 127)) end
      if pan then light(88 + i, math.floor(pan * 127)) end
    else
      info(64, 0, i)
    end
  end
  light(16, stym.transport.playing() and 1 or 0)
  light(18, stym.transport.recording() and 1 or 0)
  light(20, 1)
  light(32, stym.can_undo() and 1 or 0)
  light(33, stym.can_redo() and 1 or 0)
  light(102, stym.mixer.mute(cur) and 1 or 0)
  light(103, stym.mixer.solo(cur) and 1 or 0)
  -- The 4D encoder's and the bank buttons' arrows: bit 0 one way, bit 1 the other.
  light(48, (cur > 0 and 1 or 0) | (cur < tracks - 1 and 2 or 0))
  light(49, (bank > 0 and 1 or 0) | (bank + 8 < tracks and 2 or 0))
  light(50, 3)
end

function init()
  cache, lights = {}, {}
end
