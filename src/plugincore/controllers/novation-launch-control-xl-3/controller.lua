-- Launch Control XL 3 in DAW mode, working as with Ableton Live (Indus, 13/12/2026 13:54: « mon LCXL est le LCXL 3 »),
-- after Novation's "Launch Control XL 3 Programmer's Reference Guide" v1.0 (DAW port, the second interface):
--   Faders (CC 5-12, ch. 16)   the bank's volumes (controller.json).
--   Mixer mode (chosen at the start; the Mode button goes from one to the other, the Launch Control would
--   go on to its Custom Modes and keep its own "Mode Select" text, Indus 27/12/2026 20:57)
--     row 1 (CC 13-20)         the bank's pans;
--     row 2 (CC 21-28)         the bank's sends (Shift: Send B);
--     row 3 (CC 29-36)         the bank's Inserts, as the Mixer's rows (Indus, 27/12/2026 21:05).
--   Control mode
--     row 1                    the knobs' page; row 2 relative: tempo, pattern, knobs' page, current track;
--     row 3                    the bank's pans.
--   Buttons row 1 (CC 37-44)   Solo or Stop of the bank's tracks (the Solo/Arm button, CC 65, chooses); Stop: the
--                              track's clip in the Session, lit red while one plays (Indus, 16/12/2026 08:35,
--                              L-C1: Arm did what Select does); Shift + Solo: that track alone (L-A2).
--   Buttons row 2 (CC 45-52)   Mute or Select (the Mute/Select button, CC 66, chooses); Shift + Mute: every track
--                              heard again (L-A2).
--   Shift + row 2 (Mixer)      the bank's Send B (L-A1).
--   Faders                     the bank's tracks, the rightmost the Master (the two rightmost its L and R where it is
--                              stereo).
--   Page up / down             the Mixer's red frame by one track; Track < > by its width; Shift + Track
--                              < >: the current track.
--   Play, Record               Play / Stop and Record (controller.json); Shift + Play: Stop; Shift + Record: the
--                              clips' Rec (L-A3).
--   The screen                 the knob turned, its value; the track's name, the pattern as STYM2149 names it (A1,
--                              L-C3) and the knobs' page when nothing moves; a new page or track shown a moment (L-A4);
--                              what an encoder or a fader sets as soon as it is touched.
--   The button with the Novation logo (CC 104, between Solo/Arm and row 1): the metronome, lit while heard; Shift +
--                              it: tap tempo (Indus, 27/12/2026 20:24).
--   The encoders' LEDs         brighter as their value grows (pans: away from the centre).
local shift = false
local mode = 1             -- 1 DAW Mixer, 2 DAW Control, other values the Custom Modes (not ours)
local arm = false          -- row 1: false Solo, true Stop (the Solo/Arm button)
local selMode = false      -- row 2: false Mute, true Select
local lit = {}
local sent = {}            -- the encoders' positions sent back (absolute rows pick them up)
local shown = ""
local turned = {}          -- when each encoder last moved: no position sent back meanwhile (L-C2)
local page, track = -1, -1 -- the knobs' page and the track last shown (L-A4)
local dirty = true         -- something to send again (L-O1)
local lastScan = nil
local again = nil          -- {name, value, time}: the temporary screen written once more over the Launch Control's own

local STATIONARY, OVERLAY = 0x35, 0x36

local function sysex(t)
  local m = {0xF0, 0x00, 0x20, 0x29, 0x02, 0x15}
  for _, b in ipairs(t) do m[#m + 1] = b end
  m[#m + 1] = 0xF7
  stym.send_sysex(m)
end

-- The letters with accents of the translated names (UTF-8) as the screen's ASCII; others "?".
local FOLD = {[0x152] = "OE", [0x153] = "oe", [0xC6] = "AE", [0xE6] = "ae", [0xDF] = "ss"}
do
  local to, i = "AAAAAACEEEEIIIINOOOOOUUUUYaaaaaaceeeeiiiinooooouuuuyy", 1
  for _, c in utf8.codes("ÀÁÂÃÄÅÇÈÉÊËÌÍÎÏÑÒÓÔÕÖÙÚÛÜÝàáâãäåçèéêëìíîïñòóôõöùúûüýÿ") do
    FOLD[c] = to:sub(i, i)
    i = i + 1
  end
end

-- UTF-8 read by hand (the scripts have no pcall): a broken sequence is "?" too.
local function ascii(s)
  local t, i, n = {}, 1, #s
  while i <= n do
    local b = s:byte(i)
    local len, c = 1, b
    if b >= 0xF0 then len, c = 4, b & 0x07
    elseif b >= 0xE0 then len, c = 3, b & 0x0F
    elseif b >= 0xC0 then len, c = 2, b & 0x1F
    elseif b >= 0x80 then c = -1 end
    for k = 1, len - 1 do
      local x = s:byte(i + k)
      if not x or x < 0x80 or x > 0xBF then c, len = -1, k break end
      c = c << 6 | (x & 0x3F)
    end
    t[#t + 1] = (c >= 32 and c <= 126) and string.char(c) or FOLD[c] or "?"
    i = i + len
  end
  return table.concat(t)
end

-- A text field of the screen ("Setting text"): ASCII 32-126, 16 characters.
local function screen(target, field, s)
  local t = {0x06, target, field}
  s = ascii(s)
  for i = 1, math.min(#s, 16) do t[#t + 1] = s:byte(i) end
  sysex(t)
end

local function configure(target, config) sysex({0x04, target, config}) end

local function overlay(name, value)
  screen(OVERLAY, 0, name)
  screen(OVERLAY, 1, value)
  configure(OVERLAY, 0x7F)
end

-- What the script moved itself, as STYM2149 names it (on_param only comes from the other controls).
local function showControl(id)
  local name, value = stym.param(id)
  if name ~= "" then overlay(name, value) end
end

local function showTempo()
  local t = string.format("%.2f", stym.transport.tempo()):gsub("0+$", ""):gsub("%.$", "")
  overlay("Tempo", t .. " BPM")
end

local function showTrack()
  local cur = stym.song.track()
  local name = stym.song.track_name(cur)
  overlay("Track " .. (cur + 1), name ~= "" and name or ("Track " .. (cur + 1)))
end

-- Control's row 2 (relative): what each of its first four encoders does.
local function showRow2(i)
  if i == 0 then showTempo()
  elseif i == 1 then overlay("Pattern", stym.song.pattern_name())
  elseif i == 2 then overlay("Knobs", stym.knobs.name())
  elseif i == 3 then showTrack() end
end

-- An LED (button or encoder) in the palette's colour: B0 <control> <colour>.
local function led(cc, colour)
  if lit[cc] ~= colour then
    lit[cc] = colour
    stym.send(0xB0, cc, colour)
  end
end

-- An encoder's LED in its colour, as bright as `level` 0-1 ("RGB Colour", 01h 53h).
local function ledRgb(cc, r, g, b, level)
  local k = 0.12 + 0.88 * level
  r, g, b = math.floor(r * k + 0.5), math.floor(g * k + 0.5), math.floor(b * k + 0.5)
  local key = r .. "," .. g .. "," .. b
  if lit[cc] ~= key then
    lit[cc] = key
    sysex({0x01, 0x53, cc, r, g, b})
  end
end

-- The id an encoder turns (nil: none or relative).
local function encoderId(cc)
  if cc >= 13 and cc <= 20 then return (mode == 1 and "mixPan@" or "knob@") .. (cc - 13) end
  if cc >= 21 and cc <= 28 then
    return mode == 1 and ((shift and "mixSendB@" or "mixSend@") .. (cc - 21)) or nil
  end
  if cc >= 29 and cc <= 36 then return (mode == 1 and "mixIns@" or "mixPan@") .. (cc - 29) end
  return nil
end

local function setMode(v)
  mode = v
  sent, lit = {}, {}
  if mode == 1 or mode == 2 then
    stym.send(0xB6, 0x48, mode == 2 and 0x7F or 0x00)  -- row 2 relative in Control
    overlay("Encoders", mode == 1 and "Mixer" or "Control")
    again = {"Encoders", mode == 1 and "Mixer" or "Control", stym.time()}
  end
end

-- The Mode button: Mixer and Control in turn, never the Custom Modes. The Launch Control reports the mode it
-- went to; a report of the mode already ours is the echo of the one sent.
local function modeReport(v)
  if v == mode then return end
  local want = (mode == 1) and 2 or 1
  if v ~= want then stym.send(0xB6, 0x1E, want) end
  setMode(want)
end

function on_midi(m)
  if m.kind ~= "cc" then return false end
  local n, v = m.number, m.value
  if m.channel == 7 then  -- Shift and the Launch Control's mode reports
    if n == 63 then
      shift = v > 0
      dirty = true  -- row 2's positions: Send A or Send B
    elseif n == 30 then modeReport(v) end
    return true
  end
  if m.channel == 15 then  -- touch on (127) or off (0): what the control sets, shown
    if v > 0 and (mode == 1 or mode == 2) then
      if n >= 5 and n <= 12 then showControl("mixFad@" .. (n - 5))
      elseif n >= 21 and n <= 24 and mode == 2 then showRow2(n - 21)
      else
        local id = encoderId(n)
        if id then showControl(id) end
      end
    end
    return true
  end
  if mode ~= 1 and mode ~= 2 then return false end
  if m.channel == 16 then
    -- Row 2 in Control: relative (85-92, 64 still), or absolute (21-28) where the Launch Control did not take the
    -- relative mode (Indus 27/12/2026 21:04: the tempo did not move): the step from its last value.
    local i, d = nil, 0
    if n >= 85 and n <= 92 then i, d = n - 85, v - 64
    elseif mode == 2 and n >= 21 and n <= 28 then
      i = n - 21
      local was = sent[n]
      d = was and (v - was) or 0
      if v == 0 and (was or 1) == 0 then d = -1 elseif v == 127 and (was or 0) == 127 then d = 1 end
      sent[n] = v
    end
    if i then
      if d ~= 0 then
        if i == 0 then stym.press(d > 0 and "cmd:tempoUp" or "cmd:tempoDown")
        elseif i == 1 then stym.press(d > 0 and "cmd:nextPattern" or "cmd:prevPattern")
        elseif i == 2 then stym.press(d > 0 and "cmd:knobPage" or "cmd:knobPagePrev")
        elseif i == 3 then stym.press(d > 0 and "cmd:nextTrack" or "cmd:prevTrack") end
        if i <= 3 then
          showRow2(i)
          if i >= 2 then page, track = stym.knobs.page(), stym.song.track() end  -- not shown again by on_tick
        end
      end
      return true
    end
    local id = encoderId(n)
    if id then
      stym.set(id, v / 127)
      sent[n] = v
      turned[n] = stym.time()
      showControl(id)
      dirty = true  -- its LED
      return true
    end
    return false  -- the faders: controller.json's map
  end
  if m.channel ~= 1 then return false end
  local down = v > 0
  if n == 65 or n == 66 then  -- Solo/Arm, Mute/Select
    if down then
      if n == 65 then arm = not arm else selMode = not selMode end
      overlay(n == 65 and "Row 1" or "Row 2",
              n == 65 and (arm and "Stop" or "Solo") or (selMode and "Select" or "Mute"))
      dirty = true
    end
    return true
  end
  if n >= 37 and n <= 52 then
    if down then
      local i = (n - 37) % 8
      local t = stym.mixer.bank() + i
      if i < stym.mixer.width() and t < stym.song.tracks() then  -- not under the Master's fader(s)
        if n <= 44 then
          if arm then stym.session.stop(t)
          elseif shift then  -- that track alone (L-A2)
            local alone = stym.mixer.solo(t)
            for k = 0, stym.song.tracks() - 1 do
              if k ~= t and stym.mixer.solo(k) then alone = false end
            end
            for k = 0, stym.song.tracks() - 1 do stym.mixer.set_solo(k, k == t and not alone) end
          else stym.mixer.set_solo(t, not stym.mixer.solo(t)) end
        else
          if selMode then stym.press("mixSel@" .. i)
          elseif shift then  -- every track heard again (L-A2)
            for k = 0, stym.song.tracks() - 1 do stym.mixer.set_mute(k, false) end
          else stym.mixer.set_mute(t, not stym.mixer.mute(t)) end
        end
        dirty = true
      end
    end
    return true
  end
  if n == 106 or n == 107 then  -- Page up / down: the Mixer's red frame by one track; Shift: the knobs' page
    if down then
      if shift then stym.press(n == 107 and "cmd:knobPage" or "cmd:knobPagePrev")
      else stym.press(n == 107 and "cmd:mixTrackRight" or "cmd:mixTrackLeft") end
    end
    return true
  end
  if n == 103 or n == 102 then  -- Track < >: the bank, or with Shift the current track
    if down then
      if shift then stym.press(n == 103 and "cmd:prevTrack" or "cmd:nextTrack")
      else stym.press(n == 103 and "cmd:mixBankLeft" or "cmd:mixBankRight") end
    end
    return true
  end
  if n == 104 then  -- the button with the Novation logo: the metronome; Shift: tap tempo
    if down then
      if shift then stym.press("cmd:tapTempo") showTempo()
      else stym.press("cmd:metronome") end
    end
    return true
  end
  if n == 116 and shift then
    if down then stym.press("cmd:stop") end
    return true
  end
  if n == 118 and shift then  -- Shift + Record: the clips' Rec (L-A3)
    if down then stym.press("cmd:recordClips") end
    return true
  end
  return false  -- Play, Record: controller.json's map
end

-- The LEDs (palette: 0 off, 1 dim white, 3 white, 5 red, 7 dim red, 13 yellow, 21 green, 45 blue, 47 dim blue,
-- 9 orange), the encoders' positions, the screen's track and pattern.
function on_tick()
  if mode ~= 1 and mode ~= 2 then return end
  local first, tracks, cur, width = stym.mixer.bank(), stym.song.tracks(), stym.song.track(), stym.mixer.width()
  local used = {}  -- the columns whose track plays something: the others dark, encoders too
  for i = 0, 7 do
    local t = first + i
    used[i] = i < width and t < tracks and stym.song.track_used(t)
    local top, bottom = 0, 0
    if used[i] then
      if arm then top = (stym.session.clip(t) >= 0) and 5 or 7
      else top = stym.mixer.solo(t) and 45 or 47 end
      if selMode then bottom = (t == cur) and 3 or 1
      else bottom = stym.mixer.mute(t) and 0 or 13 end
    end
    led(37 + i, top)
    led(45 + i, bottom)
  end
  led(65, arm and 5 or 45)
  led(66, selMode and 3 or 13)
  led(116, stym.transport.playing() and 21 or 1)
  led(118, stym.transport.recording() and 5 or 7)
  led(104, stym.transport.metronome() and 3 or 1)
  local now = stym.time()
  -- The Launch Control writes its own text when its Mode button is pressed: ours once more, a moment after.
  if again and now - again[3] >= 250 then
    overlay(again[1], again[2])
    stym.send(0xB6, 0x48, mode == 2 and 0x7F or 0x00)  -- row 2's mode once more, after the Launch Control's switch
    again = nil
  end
  -- The encoders' positions and LEDs: 24 controls read only when something may have changed, at most 10 times a
  -- second otherwise (L-O1); not while an encoder turns, its rounded value would make it jump (L-C2).
  if not dirty and now - (lastScan or -1e9) < 100 then return end
  lastScan, dirty = now, false
  for cc = 13, 36 do
    local id = encoderId(cc)
    local v = id and stym.get(id)
    if v and now - (turned[cc] or -1e9) >= 300 then
      local x = math.floor(v * 127 + 0.5)
      if sent[cc] ~= x then
        sent[cc] = x
        stym.send(0xBF, cc, x)
      end
    end
    -- The encoders' LEDs: sends orange, Inserts purple, the knobs' page green, pans blue, brighter as the value grows (pans: away
    -- from the centre); Control's row 2 white; nothing for a track that plays nothing.
    local col = id and id:sub(1, 3) == "mix" and tonumber(id:match("@(%d+)$"))
    if id and col and not used[col] then led(cc, 0)
    elseif id and v then
      if id:sub(1, 4) == "knob" then ledRgb(cc, 0, 127, 0, v)
      elseif id:sub(1, 7) == "mixSend" then ledRgb(cc, 127, 40, 0, v)
      elseif id:sub(1, 6) == "mixIns" then ledRgb(cc, 90, 0, 127, v)
      else ledRgb(cc, 0, 50, 127, math.abs(2 * v - 1)) end
    elseif id then
      led(cc, id:sub(1, 4) == "knob" and 21 or (id:sub(1, 7) == "mixSend" and 9 or 45))
    else led(cc, (cc >= 21 and cc <= 24) and 3 or 0) end
  end
  local p, pg = stym.song.pattern_name(), stym.knobs.page()
  local name = stym.song.track_name(cur)
  if name == "" then name = "Track " .. (cur + 1) end
  local text = name .. "|" .. p .. "|" .. pg
  if text ~= shown then
    shown = text
    screen(STATIONARY, 0, (cur + 1) .. " " .. name)
    screen(STATIONARY, 1, "Pattern " .. p)
    screen(STATIONARY, 2, "Knobs " .. stym.knobs.name())
    configure(STATIONARY, 0x7F)
    -- A new page or track, shown a moment (L-A4).
    if page >= 0 and pg ~= page then overlay("Knobs", stym.knobs.name())
    elseif track >= 0 and cur ~= track then overlay("Track " .. (cur + 1), name) end
    page, track = pg, cur
  end
end

-- The knob turned (from any controller or the mouse): its name and value on the temporary screen.
function on_param(name, value)
  overlay(name, value)
end

function init()
  lit, sent, shown, turned = {}, {}, "", {}
  page, track, dirty, lastScan, again = -1, -1, true, nil, nil
  shift, arm, selMode = false, false, false
  configure(STATIONARY, 0x02)  -- title, name, value
  configure(OVERLAY, 0x01)     -- name, value
  for target = 5, 36 do configure(target, 0x01) end  -- no raw value of its own: on_param shows ours
  stym.send(0xB6, 0x47, 0x7F)  -- touch events on channel 15
  setMode(1)
  on_tick()
end
