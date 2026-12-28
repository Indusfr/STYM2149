-- Akai Fire: the pads come from controller.json (their RGB message); this script lights the transport
-- buttons as STYM2149 plays and records. The buttons' lights are CC 51 (Play), 52 (Stop) and 53 (Rec) on channel 1;
-- 0 is off, 1 to 4 their dim and bright colours (to check on the Fire itself). The Rec light: 1 dim red, 2 dim
-- orange, 3 red, 4 orange; dim orange at rest, red while recording (Indus, 12/12/2026 16:37, « rouge quand
-- il n'enregistre pas et orange quand il enregistre. Il faut inverser les couleurs »).
local lit = {}

local function light(cc, value)
  if lit[cc] ~= value then
    lit[cc] = value
    stym.send(0xB0, cc, value)
  end
end

-- The knob mode button's four LEDs (CC 27: bit 0 Channel, 1 Mixer, 2 User 1, 3 User 2, with bit 4 set) show the
-- knobs' page (Indus, 16/12/2026 08:35, F-C2): Channel the sound's pages (Sound, Envelope, Modulation), Mixer
-- the mix's (Mixer, Pan, Track FX), User 1 or User 2 which of them. Shift + the button: Sound or Mixer; ALT + the
-- button: the next page of its group.
local PAGE_BITS = {[0] = 1, 1 | 4, 2, 2 | 4, 2 | 8, 1 | 8}  -- Sound, Envelope, Mixer, Pan, Track FX, Modulation
local GROUPS = {{0, 1, 5}, {2, 3, 4}}
local shift, alt = false, false

local function group(page)
  for g, pages in ipairs(GROUPS) do
    for i, p in ipairs(pages) do
      if p == page then return g, i end
    end
  end
  return 1, 1
end

function on_midi(m)
  if m.kind ~= "note_on" and m.kind ~= "note_off" then return false end
  local down = m.kind == "note_on" and m.value > 0
  if m.number == 48 then shift = down end   -- SHIFT and ALT: the grid buttons too (controller.json)
  if m.number == 49 then alt = down end
  if m.number == 26 and (shift or alt) then  -- the knob mode button with SHIFT or ALT
    if down then
      local g, i = group(stym.knobs.page())
      if shift then stym.knobs.set_page(g == 1 and 2 or 0)
      else stym.knobs.set_page(GROUPS[g][i % #GROUPS[g] + 1]) end
    end
    return true
  end
  return false
end

-- The rectangle LEDs right of the Mute/Solo buttons (CC 40-43, F-C3): in the Session (PERFORM) the row whose clip plays
-- (green) or is about to (red); in the Tracker and the Sequencer the current track's row.
local function rowLeds()
  local col, row, cols = stym.frame.col(), stym.frame.row(), stym.frame.cols()
  local win, cur = stym.window(), stym.song.track()
  for i = 0, 3 do
    local v = 0
    if win == "session" then
      for t = col, col + cols - 1 do
        local s = stym.session.state(t, row + i)
        if s == "playing" then v = 2 break end
        if s == "queued" then v = 1 end
      end
    elseif (win == "tracker" or win == "sequencer") and row + i == cur then
      v = 2  -- the current track's row, its rows being tracks (E4)
    end
    light(40 + i, v)
  end
end

function on_tick()
  light(27, (PAGE_BITS[stym.knobs.page()] or 0) | 0x10)
  -- SHIFT and ALT: off at rest, orange while held, lit by STYM2149 ("heldOnly" in controller.json).
  rowLeds()
end

function on_state()
  local playing = stym.transport.playing()
  light(51, playing and 3 or 1)
  light(52, playing and 1 or 3)
  light(53, stym.transport.recording() and 3 or 2)
end

function init()
  lit = {}
  shift, alt = false, false
  on_state()
  on_tick()
end

function exit()
  for _, cc in ipairs({51, 52, 53, 33, 40, 41, 42, 43, 48, 49}) do stym.send(0xB0, cc, 0) end
  stym.send(0xB0, 27, 0x10)
end
