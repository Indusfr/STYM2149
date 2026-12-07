-- Yamaha RS7000: its keyboard on the patterns, after its Owner's Manual: its 16 white keys (the tracks' keys,
-- [KEYBOARD] lit, no octave shift) send E3 to F4, the key 6 middle C (60), its black keys the notes between. The JSON
-- puts the white keys on 16 patterns from the first of the bank shown; here the first two black keys (F#3 54, G#3 56)
-- step the bank down and up. The keys' lights cannot be set over MIDI: no light is sent (a note would play the RS7000's
-- own sounds); should this script fail, the JSON's lights are all velocity 0, notes off.

local BANK_DOWN, BANK_UP = 54, 56

function on_midi(m)
  if (m.kind ~= "note_on" and m.kind ~= "note_off") or (m.number ~= BANK_DOWN and m.number ~= BANK_UP) then
    return false
  end
  if m.kind == "note_on" and m.value > 0 then
    local b = stym.session.bank()
    if m.number == BANK_DOWN then
      if b > 0 then stym.session.set_bank(b - 1) end
    else
      stym.session.set_bank(b + 1)
    end
  end
  return true
end

function on_lights(l)
end
