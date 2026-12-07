-- Akai Fire: the pads come from controller.json (their RGB message); this script lights the transport
-- buttons as STYM2149 plays and records. The buttons' lights are CC 51 (Play), 52 (Stop) and 53 (Rec) on channel 1;
-- 0 is off, 1 to 4 their dim and bright colours (to check on the Fire itself).
local lit = {}

local function light(cc, value)
  if lit[cc] ~= value then
    lit[cc] = value
    stym.send(0xB0, cc, value)
  end
end

function on_state()
  local playing = stym.transport.playing()
  light(51, playing and 3 or 1)
  light(52, playing and 1 or 3)
  light(53, stym.transport.recording() and 4 or 1)
end

function init()
  lit = {}
  on_state()
end

function exit()
  for _, cc in ipairs({51, 52, 53}) do stym.send(0xB0, cc, 0) end
end
