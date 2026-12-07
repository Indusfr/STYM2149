-- Exquis by Intuitive Instruments in its Developer Mode, after dualo's "Developer Mode MIDI specification"
-- (2025-03-10). controller.json takes over the pads, the encoders and the buttons (except Settings and Sound), writes
-- the palette (0 black, 1-16 the track colours, 17 yellow, 18 green, 19 red, 20 dim white) and lights the 61 pads as the
-- Session's grid: 11 rows of 6 and 5 pads, 6 tracks. This script lights the buttons and the encoders, and lights
-- everything again when the Exquis asks for it (leaving its settings menu).
local lit = {}

-- An LED from the palette: CC on channel 16 to its identifier.
local function led(id, index)
  if lit[id] ~= index then
    lit[id] = index
    stym.send(0xBF, id, index)
  end
end

function on_state()
  led(105, stym.transport.playing() and 18 or 20)    -- Play/Stop
  led(102, stym.transport.recording() and 19 or 20)  -- Record
  for _, id in ipairs({106, 107, 108, 109}) do led(id, 20) end  -- Down, Up, Undo, Redo
  -- The encoders in the colours of what they move: volume, filter, noise, vibrato.
  led(110, 4)
  led(111, 8)
  led(112, 10)
  led(113, 12)
end

function on_midi(m)
  -- Refresh (F0 00 21 7E 7F 03 ...): the Exquis lit its own LEDs (settings menu); everything again.
  if m.kind == "sysex" and #m.bytes >= 7 and m.bytes[5] == 0x7F and m.bytes[6] == 0x03 then
    lit = {}
    stym.grid.refresh()
    on_state()
    return true
  end
  return false
end

function init()
  lit = {}
  on_state()
end
