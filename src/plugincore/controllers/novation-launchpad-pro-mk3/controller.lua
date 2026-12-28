-- Launchpad Pro MK3 in Programmer mode: the file lights and reads the grid and its buttons; this script only adds what
-- the file cannot say (Indus, 27/12/2026 21:41-21:45):
--   SETUP (bottom left)   the metronome on or off. It sends no button message but the layout report of the
--                         Programmer's Reference Manual (F0 00 20 29 02 0E 00 <layout> <page> 00 F7); the Launchpad is
--                         put back in Programmer mode after it.
--   The logo (CC 99)      green while playing, red while recording, white while the metronome is heard, dim otherwise.
local PROGRAMMER = {0xF0, 0x00, 0x20, 0x29, 0x02, 0x0E, 0x0E, 0x01, 0xF7}
local quietUntil = 0   -- the layout reports of our own switches to Programmer mode left alone until then (ms)
local logo = -1

local function programmer()
  stym.send_sysex(PROGRAMMER)
  quietUntil = stym.time() + 500
end

function on_midi(m)
  if m.kind ~= "sysex" then return false end
  local b = m.bytes
  if #b < 8 or b[2] ~= 0x00 or b[3] ~= 0x20 or b[4] ~= 0x29 or b[5] ~= 0x02 or b[6] ~= 0x0E or b[7] ~= 0x00 then
    return false
  end
  if stym.time() >= quietUntil then
    stym.press("cmd:metronome")
    programmer()
  end
  return true
end

function on_tick()
  local c = 1
  if stym.transport.recording() then c = 5
  elseif stym.transport.playing() then c = 21
  elseif stym.transport.metronome() then c = 3 end
  if c ~= logo then
    logo = c
    stym.send(0xB0, 99, c)
  end
end

function init()
  logo = -1
  quietUntil = stym.time() + 1000  -- the report of the switch to Programmer mode at the opening (the file's init)
  on_tick()
end
