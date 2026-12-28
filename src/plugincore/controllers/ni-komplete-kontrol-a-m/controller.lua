-- Komplete Kontrol S49 / S61 / S88 MK2 in MIDI mode with the Controller Editor template "STYM2149", the Maschine's
-- principle (Indus, 13/12/2026 15:25). The template (the Controllers manual, 4.8): the keys on channel 1,
-- knobs 1-8 CC 14-21 on channel 1; every button a momentary CC (127 / 0) on channel 16, its LED "for MIDI in":
--   Play 40  Rec 41  Stop 42  Loop 43  Metro 44  Tempo 45  Undo 46  Quantize 47  Shift 48
--   Mixer 62  Plug-in 63  Browse 64  Page < > 70 71
--   the 4-D encoder: turn 72 (relative, 64 still), push 73, left 74, right 75, up 76, down 77
--   Shift + Undo: Redo; Shift + encoder: the pattern; left / right the track; up / down the knobs' page.
local shift = false
local lit = {}

local function led(cc, v)
  if lit[cc] ~= v then
    lit[cc] = v
    stym.send(0xBF, cc, v)
  end
end

local function knobPage(name)
  for p = 0, stym.knobs.pages() - 1 do
    if stym.knobs.name(p) == name then stym.knobs.set_page(p) return end
  end
end

local PRESS = {
  [40] = "cmd:playStop", [41] = "cmd:record", [42] = "cmd:stop", [43] = "cmd:loop", [44] = "cmd:metronome",
  [45] = "cmd:tapTempo", [47] = "cmd:quantize", [64] = "cmd:instruments", [70] = "cmd:knobPagePrev",
  [71] = "cmd:knobPage", [74] = "cmd:prevTrack", [75] = "cmd:nextTrack", [76] = "cmd:knobPagePrev",
  [77] = "cmd:knobPage",
}

function on_midi(m)
  if m.kind ~= "cc" or m.channel ~= 16 then return false end
  local n, v = m.number, m.value
  if n == 48 then shift = v > 0 return true end
  if n == 72 then
    local d = v - 64
    if d ~= 0 then
      if shift then stym.press(d > 0 and "cmd:nextPattern" or "cmd:prevPattern")
      else stym.press(d > 0 and "cmd:tempoUp" or "cmd:tempoDown") end
    end
    return true
  end
  if v == 0 then return true end
  if n == 46 then stym.press(shift and "cmd:redo" or "cmd:undo") return true end
  if n == 62 then knobPage("Mixer") return true end
  if n == 63 then knobPage("Sound") return true end
  if PRESS[n] then stym.press(PRESS[n]) return true end
  return true
end

function on_tick()
  led(40, stym.transport.playing() and 127 or 16)
  led(41, stym.transport.recording() and 127 or 16)
  led(48, shift and 127 or 16)
end

function init()
  shift, lit = false, {}
  on_tick()
end
