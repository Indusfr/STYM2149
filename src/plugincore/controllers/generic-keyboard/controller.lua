-- A MIDI keyboard STYM2149 has no file for (Indus, 13/12/2026 14:18, « On pourrait mettre un pilote clavier
-- générique »): its notes, wheels, sustain and pressure played as a keyboard's; its knobs on the knobs' page (CC 70-77,
-- Akai and Arturia; CC 21-28, Novation), CC 7 the current track's volume, CC 115-118 Play, Stop, Record, Loop
-- (controller.json); and the MIDI Machine Control most keyboards' transport buttons send (here).
--   F0 7F <device> 06 <command> F7: 01 Stop, 02 Play, 03 Deferred play, 04 Fast forward, 05 Rewind, 06 Record,
--   07 Record exit, 09 Pause.
-- Learn a keyboard... (Settings > Controllers) writes a file of its own for a keyboard that sends other numbers.
function on_midi(m)
  if m.kind ~= "sysex" then return false end
  local b = m.bytes
  if #b < 6 or b[2] ~= 0x7F or b[4] ~= 0x06 then return false end
  local cmd = b[5]
  if cmd == 0x01 then stym.press("cmd:stop")
  elseif cmd == 0x02 or cmd == 0x03 then
    if not stym.transport.playing() then stym.press("cmd:playStop") end
  elseif cmd == 0x09 then
    if stym.transport.playing() then stym.press("cmd:playStop") end
  elseif cmd == 0x06 or cmd == 0x07 then
    if (cmd == 0x06) ~= stym.transport.recording() then stym.press("cmd:record") end
  elseif cmd == 0x04 then stym.press("cmd:nextPattern")
  elseif cmd == 0x05 then stym.press("cmd:prevPattern")
  else return false end
  return true
end
