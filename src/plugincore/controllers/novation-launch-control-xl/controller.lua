-- Launch Control XL (factory template 1, channel 9), as with Ableton Live (Indus, 13/12/2026 13:56:
-- « On laisse sur la façon Live »): Device turns the top row of knobs (Send A) into the knobs' page, the knob turned
-- shown as by the other controllers; Device again, Send A. Device also chooses the Select mode of the track buttons,
-- as before (controller.json).
local device = false

local function deviceLed()
  -- Device's LED (note 105, channel 9): green when the knobs' page is on, off otherwise.
  stym.send(0x98, 105, device and 0x3C or 0x0C)
end

function on_midi(m)
  if m.channel ~= 9 then return false end
  if m.kind == "note_on" and m.number == 105 then
    device = not device
    stym.press("cmd:mixModeSelect")
    deviceLed()
    return true
  end
  if m.kind == "note_off" and m.number == 105 then return true end
  if device and m.kind == "cc" and m.number >= 13 and m.number <= 20 then
    stym.set("knob@" .. (m.number - 13), m.value / 127)
    return true
  end
  return false
end

function init()
  device = false
  deviceLed()
end
