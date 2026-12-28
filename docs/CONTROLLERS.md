# STYM2149 MIDI controllers manual

*Version 0.9.0. French version: [CONTROLLERS.fr.md](CONTROLLERS.fr.md). The main manual is [MANUAL.md](MANUAL.md).*

This manual is about the MIDI controllers in STYM2149: plugging them in, what they do in each window, MIDI learn, the
factory controllers one by one, and writing a file of your own for a controller STYM2149 does not know yet
(chapters 5 and 6). It is for the application STYM2149, STYM2149 Synth and the plugins.

STYM2149 knows controllers from files: a folder per controller, with a `controller.json` (required) and a
`controller.lua` (optional). The JSON describes what is fixed: the ports the controller is recognised by, the messages
sent when it opens and closes, its MIDI map, its grid of pads and their colours, the buttons around the grid. The
script handles what a table cannot: modes, pages, displays, buttons with lights of their own. Most of the factory
controllers have no script.

## 1. Getting started

### 1.1 Plugging a controller in

1. Plug the controller in, then, in the standalone application, open **Options > Audio/MIDI settings** and tick its
   MIDI input (and its output, for its lights). In a DAW, enable the controller's port for STYM2149's track as for any
   instrument; the ports a plugin opens itself (grid, surface, feedback) are listed by the operating system.
2. Give it a role, in **Settings > Controllers** (Options > Controllers..., or Controllers... under the
   Session's controller button). Its **PORTS** frame lists every MIDI input with its role: Keyboard,
   Controller, Mackie surface, Mackie extender, Screen (4.9) or Off. An input turned off in Options > Audio/MIDI settings is not listed;
   Off turns it off there. A controller can play three roles at once, each on its own port:

| Role | Where it is chosen | For |
|---|---|---|
| **Notes and the MIDI map** | the main MIDI input (Audio/MIDI settings, or the DAW's track) | keyboards, knobs learned with MIDI learn (chapter 3) |
| **Grid controller** | Settings > Controllers > PORTS, role Controller | pads: the clips of the Session, the steps of the Piano Roll, the Song of the Sequencer, a keyboard (chapter 2) |
| **Control surface** | Settings > Controllers > Mackie surface | a Mackie Control surface on the Mixer (section 2.6) |

3. STYM2149 finds the controller's file by the name of its port (`ports.in` of its `controller.json`). Until a
   grid port is chosen, the first port whose file has a grid opens by itself, at the start or as it is plugged in;
   choosing *None* stops it. **Controller
   file** (Brand and Model, under Settings of) shows the file in use and lets you choose another. For a controller without
   a grid, its map is also in **Options > MIDI map > Presets**.
4. **Several controllers at once**: give the role **Controller** to each of their ports in PORTS. The first
   one is the main controller; each other one opens beside it with everything of its own: its file, its map,
   its lights, its script and its frame on the Session (drawn blue, the first one's red). A Fire and a Launchpad, or a
   Launch Control XL and a nanoKONTROL2, then work together. A controller whose file has no grid (a Launch Control XL,
   a nanoKONTROL, a Launchkey) plays as a keyboard on its port: its map applied, its keys and its other messages (pitch
   bend, pressure, the controls it does not map) on the instrument, its LEDs lit on its own output from its map's
   values, without the Presets of the MIDI map nor the feedback port.
5. **In a DAW, with the plugin's window closed**: the controllers keep running (pads, maps, lights, scripts,
   Mackie surface) until the window opens again, while **Window closed: on** is ticked in Settings > Controllers (the
   default). The standalone application keeps them while it runs.
6. **With the project**: **File > Save** keeps the PORTS frame's roles and the file chosen for each port in
   the project (the ports not plugged in at the time keep what the project had); opened again, the project gives them
   back to the ports that are there. **From the project**, a check box under PORTS, turns
   that off (on by default): the ports then keep the roles of Settings whatever the project.

### 1.2 Lights and the feedback port

The grid's pads and its buttons are lit on the output of the grid's port, at once; those of each other controller on
its own port, its map's LEDs included. The other lights (a fader's LED,
a mute button, a motorised fader) come back by the **feedback port**: **LED feedback** in Settings > Controllers
(*None* until chosen) chooses it, usually the controller's own output. **Check > Test the lights** (DEVELOPER frame, 1.3) lights every
pad and button of the grid for 2 seconds, a track colour a column, to check its colours. Each binding's **Back** box sends its value back or not.

### 1.3 Settings of, and the DEVELOPER frame

Indus, 26/12/2026. **Settings of**, at the top of GRID, lists the ports given the role **Controller** in
PORTS: the rows under it (Brand, Model, Rows, Columns, First note, Session, Tracker, Scale...) show and change the
settings of the controller picked there, each controller keeping its own; with none, its menu says to give a port the
role Controller, and **Detect: press a pad...** gives that role to the port of the pad pressed. The PORTS frame shows
the role alone; the windows a controller works on are in the WINDOWS frame.

What only the writers and the testers of controller files need is in the **DEVELOPER** frame, its rows shown once
**Developer options** is ticked (off by default): **Status** (how far the file was tested; the table of 4.1 gives
it for every factory controller), **Script** (its state; its menu: **Script log...**, the lines the script writes
with `stym.log()` and `print()` and its errors, each controller its own; the notes and pads received show in the MIDI
monitor), **Files** (Reload controller files, Open the controllers folder, Copy this file to my folder, Export
controller..., Import controller..., 5.5) and **Check** (Test the lights, Check pad
by pad..., Learn a new grid..., Learn a keyboard..., 2.9).

**The clips' lights on the controllers without RGB or pulse channel that have track colours** (Exquis, Push 1, APC
mini, FLkey, FLkey 2; Indus, 26/12/2026): a clip playing is its track's colour then dark at the tempo, one
waiting to start its colour then green; the line or the step played in the Tracker, the Sequencer and the Piano Roll,
and a clip without a colour, green then dark. In the Session, the Exquis pulses them itself at the tempo: a clip
playing in its colour, one waiting in green, one stopping in red.

### 1.4 When nothing happens

- **Options > MIDI monitor** shows every message the main input receives, and those of the ports a grid, a controller
  or a Mackie surface holds: press a button and read its CC or note.
- A port whose name says nothing (a controller plugged into a MIDI interface): **Detect: press a pad...** in the menu
  of Settings of, or **Detect: move a fader...** in that of Mackie surface, then press a pad or move a fader
  within 10 seconds: its port takes the role.
- **Script** in the DEVELOPER frame of Settings > Controllers (its menu: **Script log...**, 1.3) shows the file's errors (the field and what was expected)
  and the script's messages.
- Many controllers have several modes or templates: a factory file expects the one written in its sheet (chapter 4),
  for instance the factory template 1 of the Launch Control XL or the LED mode *External* of the nanoKONTROL2.
- A port only one program can open (Windows): close the other program, or the DAW's use of that port.

## 2. Controllers in each window

### 2.1 Which window the grid follows

The grid controller follows the window in front: the frontmost of the **Session**, the **Tracker**, the
**Sequencer** and the **Piano Roll** chooses what the pads do; another window in front (the Mixer, Instruments...)
changes nothing. In the **Synth** view the grid is always a keyboard. In the Tracker, the Sequencer and the Piano Roll,
the **Session** button (or the navigation's 8th pad on a grid without buttons) switches the grid to a keyboard and
back; it is lit, green while the keyboard is on, and the choice is kept.

| Window in front | The pads | The arrows |
|---|---|---|
| Session | the clips: a column a track, a row a pattern; a pad launches or stops | the frame, by half the pads |
| Tracker (its Session column) | the clips of the tracks shown, the scenes of its order | tracks and scenes |
| Tracker (otherwise) | **Lines**, as FL Studio's Channel Rack: a row a track, a column a line | lines and tracks |
| Piano Roll | **Steps**: a column a step, a row a note; a pad writes only while its **Step** is lit | steps and notes |
| Sequencer | **Arrange**, as on the screen: a column a Song entry, a row a track | entries (left, right) and tracks (up, down) |
| Synth, or the keyboard switched on | **Keyboard** in fourths: nothing written without Step or Rec (Indus, 23/12/2026) | the octave |

With a grid controller, the Piano Roll and the Sequencer draw the controller's frame as the
Session does (always): around the steps and notes its pads cover, or around the Song entries and tracks; the window
scrolls to show it when the arrows move it. An arrow is lit where the frame can go, off at the edge, in
every window and on the keyboard (an octave further).

**A controller dedicated to a window** (Indus, 16/12/2026). With several controllers, each can keep to
one window: the **WINDOWS** frame of **Settings > Controllers** has a row per window, **Main window**, **Session**,
**Tracker**, **Sequencer**, **Piano Roll** and **Mixer**, and its controller:

- *Any controller* (the default): the controllers dedicated to no window follow the window in front, as above;
- *None*: no controller on this window; in front, the controllers that follow the window in front stay on the
  frontmost of the others;
- one of the ports with the **Controller** role: that controller works on this window, whichever window is in front,
  with its own frame. One controller a window, but a controller can have several windows: given to another
  window, it keeps the first one. It then works on the frontmost of its windows that is open (on the main window when
  none of the others is), and a pad brings that one in front, or the first of them when none is open. The WINDOWS
  frame shows them; PORTS shows the role alone.
- one of the ports with the **Keyboard** role (Indus, 23/12/2026): that keyboard plays and writes in this
  window whichever window is in front: in the Tracker, at its cursor with Edit on; in the Piano Roll, at its step with
  Step on; on the main window, the Session or the Sequencer it only plays. Its messages go through the MIDI map (3) in
  that window's place: a command learned on one of its knobs or buttons works on its window. Its role stays
  *Keyboard (Tracker)*; **Comes in front** is off by default for a keyboard. *Any controller* on its last window makes
  it a plain keyboard again. In the standalone application only: in a DAW the keyboard already plays on the
  track, its entry is greyed. Its keys on channel 1 play at once; on another channel (MPE, routing by channel) they
  keep their channel.

With **Comes in front on a pad or button** (in the row's menu, on by default), a pad or a button of the dedicated
controller opens its window and brings it in front; a knob or a fader never does (a button sending CCs is
known at its first release, which brings the window). While its window is closed it
follows the window in front until a pad opens it. *Main window*: its pads are the keyboard in fourths (as in the Synth
view) and its knobs turn the page Sound (2.7) unless the controller has a page of its own; the main window stays under
the other windows, so nothing comes in front. *Mixer*: its faders and knobs already follow the Mixer's bank (2.6); the
pads bring the Mixer in front. The choices are kept with the project's ports, the windows set to None too;
a port given another role than Controller loses its window. For example: the Launchkey on
the main window, the Launchpad Pro MK3 on the Session, the Launch Control XL 3 on the Mixer, the Fire on the Sequencer.

**Centered**: with the Piano Roll's **Centered** (its Follow button), while it plays the step (Piano Roll,
Tracker) or the Song column (Sequencer) played stays in the middle of the grid (on 8 columns the 4th), the rest moving under it,
as in the window; a pad pressed acts on the step it shows at that moment. Stopped, the arrows' pages come back.
With the Tracker in front, its own Follow button (Centered or Paged) is followed. Centered while a Song plays, the pads
before the pattern's first line and past its last show the pattern played before and the one played after, as the Tracker does.
**Paged**: while it
plays, the grid goes to the next page of pads when the step played leaves the pads, as the window turns its pages
(Piano Roll and Tracker).

### 2.2 Session

Its columns are the tracks shown, its rows the patterns of the bank. A pad launches its clip or stops its track; it
lights with the clip's state: a clip at full (its track's colour on an RGB controller), green pulsing at the tempo
while it plays (from 100 % at the beat to 25 %), blinking green while it waits to start (the clip it replaces keeps
pulsing), blinking red while it waits to stop. On the armed track while Rec records the clips, a clip recording
pulses between red and its colour, one waiting to start recording is red.

- **The frame.** The Session window draws the controller's pads as a red frame on its grid (always).
  The arrows move the frame over the grid by half the controller's pads (4 by 4 on an 8 x 8 grid, 8 by 2 on a 16 x 4);
  the grid scrolls under it only at its edges.
- **Buttons around the grid** (Launchpad Pro MK3, X, Mini MK3, MK2, Pro, S, Push, APC, Fire), as in Ableton Live:
  scene buttons launch the rows; the track buttons stop, mute, solo or arm their track by the mode chosen (Stop Clip,
  Mute, Solo, Record Arm); Volume, Pan and Sends turn the grid's columns into faders; Session held shows the overview
  (a pad a block of the frame's size); Shift + pad edits a clip, Delete + pad clears it, Duplicate + pad copies it
  below, Quantize + pad takes the delays off its notes; Record on, an empty pad of the armed track starts a clip.
  A new scene: **Duplicate + scene button** copies the scene's clips, **Shift + scene button** captures the
  clips playing (Live's Capture and Insert Scene; stopped, that scene's), into the first pattern below with no clip,
  selected. **Mixer** (Launchpad MK2, S): the scene buttons choose Volume, Pan, Sends, Sends, Stop, Mute, Solo
  and Arm, lit in their colours; for the last four, the bottom row of pads is the track buttons; Mixer again gives
  the scenes back. Every button is lit at 100 %: white when not active, in its colour when active.
- **Without buttons**: **Last column: scenes** and **Top row: navigation** (bank -, bank +, tracks -, tracks +, stop
  all, arrangement) in Settings > Controllers.
- **Pads: patterns** puts a whole pattern on each pad; **Pads: drums** puts 16 pads on the 8 Chipdrums and the 8
  Digidrums; **Pads: drums 4 x 4** puts them on a square of 4 x 4 at the bottom left, as on an MPC, the
  pads to its right choosing the rate of the note repeat (2.5).
- **Fixed length** (right click on the Session's Rec): Off, 1, 2, 4 or 8 bars. A clip recorded from an empty
  pad gets that length, and Rec goes off by itself at its end, the clip then playing in a loop.
- **Two grids as one**: two controllers of the same file (two Launchpads, two APC minis) open on two ports
  make one grid twice as wide: the second's frame is beside the first's and moves with it.
  **Settings > Controllers > Two grids: one** (on by default) turns it off.
- **Vertical or horizontal** (Indus, 20/12/2026): **Settings > Controllers > Session** turns the pads a
  quarter: **Horizontal**, a row a track and a column a pattern (the Fire's 4 rows then hold 4 tracks and its 16
  columns 16 patterns); its arrows, its PATTERN and GRID buttons and its scene buttons turn with them (the Fire's 4
  Mute/Solo buttons become the track buttons: the buttons right of the grid then stop the track of their row, the ones
  under it launch the pattern of their column). **As the window** by default (Indus, 22/12/2026): the pads turn
  with the Session window's own **Layout** (5.14 of the manual); **Vertical** or **Horizontal** keeps them so whatever
  the window shows. Not on a grid whose top row is the navigation, nor on the drums, the patterns, the
  scales or the projects' pages, nor while the pads are checked or learnt.

### 2.3 Piano Roll: steps

A column is a step of the current pattern's current track, a row a note: the bottom row the track's C, a semitone a
row up (a percussion track: the rows of its pads). A note is lit in the track's colour, the step played green. A pad
writes a note (at the length of the input figure) or takes off the note it shows, one undo step, and plays it. The
arrows move by half the pads: up and down a few semitones, left and right a few steps.

A note's first step is lit at full, the steps it holds after it dimmed (a quarter of the colour in RGB, dim yellow
by velocity; `colors.held` in a file): several notes struck in a row are told from one note held. The step
played is green, never in the track's colour. The scene buttons (the Fire's Mute/Solo) mute the current
track, with Shift solo it, lit while it is heard, blue when soloed.

### 2.4b Tracker: lines

When the Tracker is in front (and its Session column does not drive the grid), the grid is its pattern as FL Studio's
Channel Rack: a row a track, a column a line, a note's first line lit, the lines it holds dimmed, the line
played green. A pad puts a note on its line (the track's C, or its first drum, at the input figure's length) or takes
off the note starting there; its track becomes the current one. The arrows move by half the pads (lines left and
right, tracks up and down); the scene buttons mute and solo the row's track.

**Vertical** (Indus, 20/12/2026; **Settings > Controllers > Tracker**): the grid turned a quarter, as the
Tracker's window shows it: a column a track and the lines going down, the arrows and buttons turned with them (the
track buttons then mute and solo the column's track). Vertical by default on a grid of 8 rows or more (Launchpad,
Push, APC), horizontal on the Fire's 4 rows and the smaller grids. A track's lines (the FLkey) are not turned.

**The frame** (Indus, 21/12/2026): the Tracker frames in red the lines and the tracks the pads cover (dotted in
monochrome), the current track's lines alone on a FLkey; when the arrows move it out of sight, the window scrolls to
show it (its lines unless it is Centered, which follows the line played). The frame is closed after the last column, a
Digidrum track merged into its YM voice's column included; Centered while it plays, in the Tracker as in the Piano
Roll, it keeps all its lines or steps over the pattern or clip before or after (Indus, 23/12/2026).

**All the lines** (Indus, 22/12/2026): the pads show as many lines as they have columns (16 on the Fire), the
others reached by the arrows. While playing, the pads follow the line played page by page even with the Tracker's
Follow off; stopped, they go to the page of the Tracker's cursor when it leaves them.

### 2.4 Sequencer: the arrangement

As on the screen, a column is a Song entry, a row a track; left and right move along the entries, up and down
along the tracks. A cell is lit where the track plays notes in the entry, the entry played green. A pad plays the Song
from its entry; **Shift** + pad makes the track silent in that entry, or plays it again; a track button (under a
column) loops its entry.

A **Back** of the Song is unrolled: its column is left out, and the entries it replays follow it as many
times as they play, as if the Song were written out; a pad of a pass replayed plays from that pass. The scene buttons
mute their row's track, with Shift solo it.

### 2.5 The keyboard (Synth view, or switched on)

The pads play the current sound as a keyboard in fourths, as on a Push: a semitone a pad to the right, a fourth a row
up, from the C of the keyboard's octave at the bottom left. The Cs are lit, a note held is green; a percussion track
plays its 8 pads. Up and down change the octave. The notes are recorded as those of a MIDI keyboard when recording.
These pads, and the drum pads (**Pads: drums**), are played as soon as they are pressed, by the port itself:
their notes go to the engine with the time of the press, the interface only lighting and recording them; a script
that reads the messages (`on_midi`), the Latch, or a pad that a button or the file's map takes leaves them to the
interface, at its 30 frames a second.

- **Scale** (Settings > Controllers): Chromatic (the fourths above), or a scale (Major, Minor, Dorian,
  Phrygian, Lydian, Mixolydian, Locrian, Harmonic and Melodic minor, Major and Minor pentatonic, Blues) and its
  **Root**: then only its notes, a degree a pad to the right, the next row three degrees up; the roots are lit.
- **Note repeat**: a pad held is struck again at the rate chosen, on the tempo: 1/4, 1/4T, 1/8, 1/8T,
  1/16, 1/16T, 1/32, 1/32T. Settings > Controllers > **Note repeat**, the commands `cmd:noteRepeat` (on or off) and
  `cmd:noteRepeatRate` (next rate), or the pads beside the 4 x 4 drums. The port strikes them itself, to the
  millisecond, at the velocity of the last press or of its pressure.
- **Pressure**: the aftertouch of a pad held (polyphonic, or the channel's) goes to its note, as that of a
  MIDI keyboard: whatever the sound's modulation reads from aftertouch follows the finger.

### 2.6 Mixer

Three ways, which can work together:

- **Mackie Control** (Behringer X-Touch, iCON, Mackie MCU, Motif XS/XF/MOX/MOXF and Motif ES in their Remote mode...):
  **Settings > Controllers > Mackie surface**. 8 strips on 8 tracks from the first of the bank (Bank < > by 8, Channel < > by 1):
  fader, V-Pot, M, S, Select; the 9th fader the Master; transport; motorised faders, LEDs, rings, meters and
  display follow STYM2149.
  - **V-Pot modes**, by the Assign buttons, lit by mode: **Pan** the pans, **Send** the sends, **Plug-In**
    the focused track's Track FX, **Track** the current sound, **EQ** the envelope, **Instrument** the surface's own
    knobs' page (pressed again: the next page). Outside Pan, the display's first line shows the names of the 8
    parameters, the second their values; **Name/Value** swaps the lines.
  - **Extender**: a Mackie XT (or X-Touch Extender, iCON Platform X+) on **Settings > Controllers > Mackie
    extender** carries the 8 tracks after the surface's; Bank < > then moves by 16. *Automatic (Extender)* finds the
    port whose name says extender or XT.
- **Controllers by bank**: the Launch Control XL, the nanoKONTROLs, the Motif ES's sliders, the Launchkey MK4
  and FLkey faders. Their strips follow the **same bank** as the Mackie surface; Track < > moves it by 8 and the Mixer
  scrolls to show it. Their track buttons mute, solo, arm or select by the mode chosen.
- **Fixed bindings**: any control learned with MIDI learn (`mixFad3` is always track 4's fader).

The lights of a track that plays nothing stay off: a strip with no track of the project, a track switched
off (On) or without a note in any of its patterns. Its fader, knobs and buttons still act on it.

### 2.7 The sound and the transport

The keyboards' 8 knobs (Launchkey, FLkey, Komplete Kontrol, Maschine, BeatStep) turn the **knobs' page**:
`knob@0` to `knob@7` in their files. **Settings > Controllers > Knobs** chooses the page, and the commands
`cmd:knobPage` and `cmd:knobPagePrev` step it from a button. A controller's own button changes its own page only:
two keyboards can turn two pages; Settings sets them all back to one. **Follow the window** (last
entry of Knobs) chooses the page by the window in front: Mixer and Session the Mixer, Track FX its page, Modulation
its page, the others Sound.

| Page | The 8 knobs |
|---|---|
| Sound (default) | volume, envelope frequency, noise period, vibrato depth and rate, level, noise attack, glide |
| Envelope | attack, decay, sustain, release, sweep, sweep time, vibrato delay, sub volume |
| Mixer | the volumes of the Mixer's bank of 8 |
| Pan | the pans of the Mixer's bank of 8 |
| Track FX | the focused track's Send, Cutoff, Resonance, filter envelope, Drive, delay time, feedback and mix |
| Modulation | LFO 1 and LFO 2 rate and depth, the table's length, vibrato depth, rate and delay |

A knob of a page, or a strip of the bank (`@n`), shows what it moves and its value for a second in a bubble at the
bottom of the desktop ("Pan 3: -20"), and on the screen of the controllers that have one (`display`, 5.2). A knob
picks the new value up when the page changes (Pickup). Their transport buttons drive STYM2149's. The CC numbers of the
MIDI specification (modulation, CC 70 to 84...) are listed in the main manual, section 7.3.

**Recording the moves**: with **Rec** on and the Song playing, a knob, a fader or a V-Pot moved writes its
parameter's automation curve at the steps played, as a hand drawing it: the points it passes over are replaced, the
first move of a take is one undo step, and the curve shows under its track in the Sequencer. In Authentic 3ch and
Multi-PSG, only the parameters the 68000 replay routine plays are recorded.

### 2.8 Editing without the mouse

Indus, 12/12/2026 (lot 3): the commands below can be learned in the MIDI map (*Command*), or written in a
controller's `map`. The Launchkey's DAW mode has them on its own buttons.

| Command | What it does |
|---|---|
| `cmd:cursorUp`, `cmd:cursorDown`, `cmd:cursorLeft`, `cmd:cursorRight` | the cursor of the window in front, as its arrows (Tracker, Piano Roll, Sequencer, Session) |
| `cmd:cursorPageUp`, `cmd:cursorPageDown` | a page up or down, as Page Up and Page Down |
| `cmd:stepRecord` | Step of the Piano Roll and Edit of the Tracker: the notes played written at the cursor |
| `cmd:capture` | Capture MIDI: the notes played on the current track without Rec are written into the current pattern. Playing: those of its last loop, at the steps they were played. Stopped: a step each, the notes played together on one step |
| `cmd:nextWindow`, `cmd:prevWindow` | the next or previous window, as Tab and Shift+Tab |
| `cmd:metronome`, `cmd:loop` | the metronome, the loop |
| `cmd:tapTempo`, `cmd:tempoUp`, `cmd:tempoDown` | the tempo tapped, or 1 BPM up or down (shown in the bubble) |
| `cmd:pause`, `cmd:bankPrev`, `cmd:bankNext` | Pause, and on from there; the previous or next bank |
| `cmd:quantize` | the delays (`Dxx`) taken off the current clip's notes |
| `cmd:duplicate` | the Session in front: the current clip copied to the first empty cell below; another window: Ctrl+D there |

### 2.9 Checking a controller, learning an unknown grid

Indus, 12/12/2026 (lot 3). In **Settings > Controllers**, the menu of **Check** (DEVELOPER frame, 1.3):

- **Check pad by pad...** lights each pad of the grid port, then each button of its file, one after the other, in
  green. Press the one lit: STYM2149 notes what came (its message, its channel and its velocity) and lights the next.
  **Space**: the one lit is not there or does not light; **Esc** stops. The report is written beside your controllers
  (`check-<id>.txt`) and its total shown: send it to correct a factory file.
- **Learn a new grid...** makes the file of a grid STYM2149 does not know. Set **Rows** and **Columns** first, then
  press its pads one after the other from the top left, row by row (**Space**: no pad there). The file
  `learned-<port>/controller.json` is written in your controllers folder and read at once: its grid, its notes, its
  port. After the pads, it asks the buttons around the grid: the scene buttons, the track buttons, the named
  buttons (Shift, Session, Volume...), the four arrows and Play, a note or a CC each (**Space**: none; **Esc** writes
  the file with those already pressed). Its colours are then to add by hand (5.2).
- **Learn a keyboard...** makes the file of a keyboard whose knobs or buttons send other numbers than the
  generic keyboard's (4.15): turn its 8 knobs, move its 9 faders (the 9th the Master), then press Play, Stop, Record,
  Loop, previous track and next track, one after the other (**Space**: none; a control already learned is ignored;
  **Esc** writes the file with those already learned). The file `learned-<port>/controller.json` (a map, no grid) is
  written in your controllers folder and read at once.

## 3. MIDI learn and the MIDI map

Every slider and button of STYM2149 can be learned (main manual, section 7.6):

1. **Options > MIDI learn**, click a control (or pick a menu entry), move a knob or press a pad.
2. **Options > MIDI map** lists the bindings: message, channel, control, range, inversion, takeover (Jump, Pickup,
   Scale), encoder (absolute or relative), button (Toggle, Held), Back.
3. **Map**: yours (**Global**, every project) or the project's (**Project**); **First**: the one that wins.
4. **Presets**: the maps of all the controllers, factory and yours, loaded into the map shown; **Keep the map shown as
   a preset...** saves yours.
5. **Command**: learns a command instead of a control: Play/Stop, Stop, Record, Next/Previous pattern, Next/Previous
   track, Undo, Redo, Panic, Session frame left/right/up/down, Mixer bank left/right, Track buttons: mute/solo/arm/
   select.

Each control has an **id**: the MIDI map's Control column shows it, and the file of a controller uses it (appendix A).
A Mixer control followed by `@n` is strip n of the bank of 8 tracks (`mixFad@0` the bank's first fader); followed
by `@fn`, column n of the grid's red frame (`mixFad@f0` the frame's first track): the faders, knobs and
mutes of the grids (Push, APC40, APC mini, Fire, Launchpad Pro MK3) follow the frame, as in Live. A fader or knob
of such a strip picks the new track's value up when the bank or the frame moves (*Pickup*): it acts once it
reaches the value, instead of making it jump.

What you learn wins over a controller's own script and file: a knob that its script uses (the Launch
Control XL 3's pans, sends and knobs' page) drives the control you learned it on, and while a control is armed, every
message of the controllers goes to the learn.

**By window or by controller **: the MIDI map's **Map by** lists the controls of a window with the port of
each binding, or what a controller does with the window of each control. A binding keeps the port it was learned
on and is heard only there (Any: every port). The lines of a controller's file are grey and read only: a
double-click copies one into your map to change it, and it then replaces the file's line, shown under it in red
(framed in monochrome) with "Replaced by ..."; **Copy to Global** copies the whole file. A click on a control's text
frames it in green; **Show all** frames every control listed.

## 4. Factory controllers

The numbers of the factory files come from the makers' documents and factory settings. The palettes' velocities, the
Maschines' pads (which depend on NI's Controller Editor template) and the controllers marked *to check* are to check on
each device: a correction is a copy of the file in your folder (**Copy this file to my folder**), and a report to
Indus / PRISM helps everybody.

### 4.1 Summary

| File | Map | Pads | Colours |
|---|---|---|---|
| Ableton Push 1 (User mode) | encoders, transport | 8 x 8 | palette |
| Ableton Push 2 / 3 (User mode, as in Live) | encoders Mix (volume, pan, send) or Device, Master, tempo, Accent, Repeat, Note, Layout, Clip, Browse, upper row, touch strip | 8 x 8 | the 16 track colours set in its palette at the opening, pulsing |
| Akai APC mini | faders | 8 x 8 | green, red, yellow |
| Akai APC mini mk2 | faders | 8 x 8 | palette, pulsing |
| Akai APC40 mkII | faders, transport | 5 x 8 | palette, pulsing |
| Akai Fire | as in FL Studio: STEP, NOTE, DRUM, PERFORM, PATTERN/SONG, BROWSER, Shift functions, knobs on the knobs' page, OLED; the Select wheel moves the red frame a column a notch, with Shift a row; Mute/Solo 1-4 = scene buttons on the grid | 4 x 16 | RGB by SysEx; script for the transport lights |
| Arturia BeatStep (relative) | 8 encoders on the knobs' page | - | - |
| Intuitive Instruments Exquis (Developer Mode, as in Ableton Live) | Notes (its own keyboard), Tracks, Session; encoders on the knobs or the mixer; transport, undo/redo, tempo | 4 x 7 clips, scenes, Stop/Mute/Solo/Select rows | the 16 track colours set in its palette at the opening; script for the buttons and after its settings |
| KORG nanoKONTROL (scene 1) | faders, knobs, mutes and solos by bank, the 9th fader the Master, transport | - | - |
| KORG nanoKONTROL2 | faders, knobs, S/M/R by bank, lit (LED mode External), transport, Track ◀ ▶ the bank | - | - |
| KORG nanoKONTROL Studio | faders, knobs, Mute/Solo/Rec/Select by bank, lit (transport to read on the hardware) | - | - |
| Native Instruments Maschine MK3 / + (MIDI mode) | template STYM2149: groups = tracks, Pad Mode / Keyboard / Pattern / Scene / Arranger, Fixed Vel, Note Repeat, transport, knobs' pages, 4-D encoder | 4 x 4 | velocity |
| Native Instruments Maschine Studio (MIDI mode) | template STYM2149, as the MK3 | 4 x 4 | velocity |
| Native Instruments Komplete Kontrol S49 / S61 / S88 MK2 (MIDI mode) | template STYM2149: 8 knobs on the knobs' page, transport, Undo/Redo, Quantize, 4-D encoder | - | transport LEDs |
| Novation Launch Control XL, MK2 (factory template 1) | faders, pans, sends by bank; track buttons by mode (Mute, Solo, Record Arm, Device), lit; ◀ ▶ the bank | - | - |
| Novation Launch Control XL 3 (DAW port) | as in Live: faders, pans, sends, Inserts by bank, knobs' page; Solo/Arm and Mute/Select rows, lit; Page, Track, Play, Record; screen: the knob turned | - | palette |
| Novation FLkey 37 / 49 / 61 | 8 knobs on the knobs' page (CC 21-28); faders (DAW port: CC 5-13) on the Mixer's bank and the Master | - | - |
| Novation FLkey (DAW port) | knobs, faders, arrows, transport, Capture, Quantize, Click, Undo | 2 x 8 | palette, pulsing |
| Novation Launchkey Mini MK4, Launchkey MK4 (25 to 88) | 8 knobs on the knobs' page (CC 21-28); the MK4's faders (DAW port: CC 5-13) on the Mixer's bank and the Master | - | - |
| Novation Launchkey Mini MK4, Launchkey MK4 (DAW port) | knobs, faders (MK4), arrows, transport, Capture, Quantize, Click, Undo; screen: the knob turned | 2 x 8, scene button | palette, pulsing |
| Novation Launchpad, Launchpad S, Launchpad Mini (MK1, MK2; X-Y layout) | arrows: bank and track - / + | 8 x 8 | red, amber, green |
| Novation Launchpad MK2 (Session layout) | arrows: bank and track - / + | 8 x 8 | palette, pulsing |
| Novation Launchpad Pro (Programmer mode) | arrows, Record | 8 x 8 | palette |
| Other controllers of the list: Launchkey MK3 / Mini MK3, Launch Control, APC Key 25 mk2, MPD218 / 226, MiniLab 3, Maschine Mikro MK3, Komplete Kontrol S MK3 / A / M, X-Touch Mini, BCF2000, BCR2000, nanoPAD2 | see 4.17 | see 4.17 | see 4.17 |
| Novation Launchpad Mini MK3, X | arrows: bank and track - / +; X: Capture MIDI on Record | 8 x 8 | palette, pulsing, RGB by script |
| Novation Launchpad Pro MK3 | arrows, Play, Record, Stop Clip; track buttons 1-8 on the mutes (outside the Session's grid); SETUP the metronome (script) | 8 x 8 | palette, pulsing, RGB by script |
| Yamaha MOTIF ES (sliders on the Mixer) | CC 7 and 10 of channels 1-16 on the bank's faders and pans (outside its Remote mode) | - | - |
| Generic keyboard (a port with no file given the role Controller) | knobs CC 70-77 and 21-28 on the knobs' page, CC 7 the current track's volume, CC 115-118 and MMC the transport | - | - |
| Yamaha RS7000 (keyboard on patterns) | CC 7 and 10 of channels 1-16: the tracks' faders and pans | its 16 white keys (E3 to F4) on 16 patterns; F#3 and G#3 the bank; script | none (a light would play its sounds) |

The palettes' velocities and the Maschine's pads (which depend on the template of NI's Controller Editor) are to check
on each device: a correction is a copy of the file in your folder.

**Status of each file**. Nothing is guaranteed: STYM2149 is free software, provided as is, without any
warranty (sections 15 and 16 of the GNU AGPLv3), and that goes for the controllers too, even those marked *Tested*.
*From the documentation*: the file was written from the maker's programmer's guide and not tried on the device; *To
test*: a device is there to try it; *Partly tested*, *Tested*: tried, with the date, the tester and the firmware.
**Settings > Controllers > Status** shows the status of the controller in use. A test report (2.9) helps to move a
file up. The product names are trademarks of their owners; STYM2149 is not affiliated with them. This table is made
from the files (`tools/docs/controller_status.py`).

<!-- controller-status:begin -->
| Controller | File | Status | Details |
|---|---|---|---|
| Ableton Push 1 (User mode) | `ableton-push-1` | From the documentation | - |
| Ableton Push 2 / 3 (User mode) | `ableton-push-2-3` | From the documentation | - |
| Akai APC Key 25 mk2 | `akai-apc-key-25-mk2` | From the documentation | - |
| Akai APC mini | `akai-apc-mini` | From the documentation | - |
| Akai APC mini mk2 | `akai-apc-mini-mk2` | From the documentation | - |
| Akai APC40 mkII | `akai-apc40-mk2` | From the documentation | - |
| Akai Fire | `akai-fire` | Tested | on 2026-12-23, by Indus |
| Akai MPD218 (preset 1) | `akai-mpd218` | From the documentation | - |
| Akai MPD226 (preset 1, pads only) | `akai-mpd226` | From the documentation | - |
| Arturia BeatStep (relative) | `arturia-beatstep` | From the documentation | - |
| Arturia MiniLab 3 | `arturia-minilab-3` | From the documentation | - |
| Behringer BCF2000 (preset 1) | `behringer-bcf2000` | From the documentation | - |
| Behringer BCR2000 (preset 1) | `behringer-bcr2000` | From the documentation | - |
| Behringer X-Touch Mini (standard mode, layer A) | `behringer-x-touch-mini` | From the documentation | - |
| Generic keyboard | `generic-keyboard` | From the documentation | - |
| Intuitive Instruments Exquis | `intuitive-exquis` | To test | by Indus |
| KORG nanoKONTROL | `korg-nanokontrol` | From the documentation | - |
| KORG nanoKONTROL Studio | `korg-nanokontrol-studio` | From the documentation | - |
| KORG nanoKONTROL2 | `korg-nanokontrol2` | From the documentation | - |
| KORG nanoPAD2 (scene 1) | `korg-nanopad2` | From the documentation | - |
| Native Instruments Komplete Kontrol A and M (MIDI mode) | `ni-komplete-kontrol-a-m` | From the documentation | Controller Editor template STYM2149 |
| Native Instruments Komplete Kontrol S MK2 / MK3, A, M (DAW mode) | `ni-komplete-kontrol-daw` | To test | by Indus, Kontrol S49 MK2; NI's Host Integration must run |
| Native Instruments Komplete Kontrol S49 / S61 / S88 MK2 (MIDI mode) | `ni-komplete-kontrol-s-mk2` | To test | by Indus, Kontrol S49 MK2; Controller Editor template STYM2149 |
| Native Instruments Komplete Kontrol S49 / S61 / S88 MK3 (MIDI mode) | `ni-komplete-kontrol-s-mk3` | From the documentation | Controller Editor template STYM2149 |
| Native Instruments Maschine Mikro MK3 (MIDI mode) | `ni-maschine-mikro-mk3` | From the documentation | Controller Editor template STYM2149 |
| Native Instruments Maschine MK3 / + (MIDI mode) | `ni-maschine-mk3` | To test | by Indus, Maschine+ in controller mode; Controller Editor template STYM2149 |
| Native Instruments Maschine Studio (MIDI mode) | `ni-maschine-studio` | To test | by Indus, for sale: test first; Controller Editor template STYM2149 |
| Novation FLkey 37 / 49 / 61 | `novation-flkey` | To test | by Indus, FLkey 37, for sale: test first |
| Novation FLkey 2 (DAW mode) | `novation-flkey-2-daw` | From the documentation | after the facts of FL Studio's script |
| Novation FLkey 37 / 49 / 61 (DAW mode) | `novation-flkey-daw` | To test | by Indus, FLkey 37, for sale: test first |
| Novation Launch Control (factory template 1) | `novation-launch-control` | From the documentation | - |
| Novation Launch Control XL (MK1, MK2) | `novation-launch-control-xl` | From the documentation | - |
| Novation Launch Control XL 3 (DAW mode) | `novation-launch-control-xl-3` | To test | by Indus, Launch Control XL 3 |
| Novation Launchkey Mini MK3 (DAW mode) | `novation-launchkey-mini-mk3-daw` | From the documentation | - |
| Novation Launchkey Mini MK4 | `novation-launchkey-mini-mk4` | To test | by Indus, Launchkey Mini 25 MK4 |
| Novation Launchkey Mini MK4 (DAW mode) | `novation-launchkey-mini-mk4-daw` | To test | by Indus, Launchkey Mini 25 MK4 |
| Novation Launchkey MK3 (DAW mode) | `novation-launchkey-mk3-daw` | From the documentation | - |
| Novation Launchkey MK4 (25 to 88) | `novation-launchkey-mk4` | To test | by Indus, Launchkey 49 MK4 |
| Novation Launchkey MK4 (DAW mode) | `novation-launchkey-mk4-daw` | To test | by Indus, Launchkey 49 MK4 |
| Novation Launchpad Mini MK3 | `novation-launchpad-mini-mk3` | From the documentation | - |
| Novation Launchpad MK2 | `novation-launchpad-mk2` | From the documentation | - |
| Novation Launchpad Pro | `novation-launchpad-pro` | From the documentation | - |
| Novation Launchpad Pro MK3 | `novation-launchpad-pro-mk3` | Tested | on 2026-12-23, by Indus |
| Novation Launchpad, Launchpad S, Launchpad Mini | `novation-launchpad-s` | From the documentation | - |
| Novation Launchpad X | `novation-launchpad-x` | From the documentation | - |
| Yamaha MOTIF ES (sliders on the Mixer) | `yamaha-motif-es` | To test | by Indus, Motif ES6 |
| Yamaha RS7000 (keyboard on patterns) | `yamaha-rs7000` | To test | by Indus |
<!-- controller-status:end -->

### 4.2 Novation Launchpad Pro MK3

Grid 8 x 8, RGB (STYM2149 puts it in Programmer mode when the port opens), buttons all around:

| Button | In STYM2149 |
|---|---|
| the 8 **>** on the right | the scenes of the frame's rows |
| the 8 track buttons under the grid | stop, mute, solo or arm their track, by the mode chosen; off under a track that plays nothing |
| Stop Clip, Mute, Solo, Record Arm | the mode of the track buttons; Shift + Record Arm: Undo, Shift + Mute: Redo |
| Volume, Pan, Sends | the grid's columns as faders of the frame's tracks, the Mixer open or closed; a pad sets the track's parameter itself, the Mixer following when open. In every window: the Piano Roll's Volume a column a note, the pads its VOL (0 to 15); the Sequencer and the Tracker's Lines a row a track, the pads from the left; the keyboard, the chords and the drums the frame's tracks; another window in front brings the clips back. Shift + pad: half way to the pad below. Shift + Volume: the Master on the last column. Each pad one undo step, written in the Song's automation while Rec plays; both sides of an unlinked stereo track |
| Device | the grid's columns as faders of the 8 settings of the knobs' page (Settings > Controllers > Knobs: Sound, Envelope, Mixer, Pan, Track FX, Modulation) on the current track; Device again: the next page; Shift + Device (Tempo): tap tempo |
| Fixed Length | the fixed length of recorded clips on or off (the Session's Rec > Fixed length, the last length); Shift + Fixed Length: the next length, 1, 2, 4 or 8 bars; lit while on |
| arrows | the frame (Session), steps/notes (Piano Roll), entries (Sequencer), octave (keyboard) |
| Session | the Session in front and its clips on the grid, from the keyboard, the Piano Roll or the Sequencer; held there: the overview |
| Note | the Piano Roll in front, its steps on the grid; Note again: the keyboard (in the scale of Settings > Controllers) and back |
| Chord | the chords' keyboard: a column a degree of the scale of Settings > Controllers (the major scale when chromatic) from the root of the keyboard's octave; the lower half of the rows the triads, the upper half the seventh chords, each row of a half the next inversion; the arrows an octave; Chord again or Session: the window's grid |
| Custom | the Tracker in front, its lines on the grid (a row a track, a column a line), as the Fire's Tracker button |
| Sequencer | the Sequencer in front, its entries on the grid |
| Projects | the next project open (Projects menu); Shift + Projects (Save): saves the current project, as ^S; held: the open projects on the grid, a pad switches to one |
| Shift, Clear, Duplicate, Quantize | with a pad: edit, clear, duplicate, quantize a clip |
| Record, Play, Stop | the transport, lit (Play green while playing); Record arms the Rec of the window in front, Shift + Record the clips' Rec |
| Shift + Note | the scales' page: the top row the 12 roots, the next rows the scales of Settings > Controllers; the current ones lit |
| SETUP (bottom left) | the metronome on or off (it sends a layout report, the Launchpad is put back in Programmer mode after it) |
| the logo | green while playing, red while recording, white while the metronome is heard, dim otherwise |

Notes on the grid (Piano Roll steps, Tracker lines): a pad writes its note with the pad's velocity as VOL
(0 to 15; with the Fire's accent, 15 or 12); hold a pad and press another to its right on the same row to give the note
that length; a pad on a note erases it when released (unless it set a length). Delete + pad erases a note, Duplicate +
pad copies it just after itself, Quantize + pad clears its delay; in the Sequencer's arrangement, Delete + pad removes
the entry and Duplicate + pad duplicates it. A Tracker line takes the last note played on the keyboard (or the grid),
relative to the track's octave. The keyboard lights the notes the current track is playing. The faders of the knobs'
page that go below and above 0 (pan, detune) are drawn from the middle.

### 4.3 Other Launchpads

| Model | Mode to use | What changes |
|---|---|---|
| Launchpad X, Mini MK3 | Programmer (set by STYM2149) | top row of buttons: arrows, Session; the right column: scenes; X: Note = the keyboard (Live's Note mode), Capture MIDI = capture; Mini MK3: Drums = the drums 4 x 4, Keys = the keyboard |
| Launchpad MK2 | Session layout | arrows and Session at the top; scenes on the right; palette, pulsing; User 1 = the drums 4 x 4, User 2 = the keyboard, as in Live; Mixer = the mixer's modes on the scene buttons |
| Launchpad Pro (first) | Programmer | as the Pro MK3, without Play; palette; Note = the keyboard |
| Launchpad, S, Mini MK1/MK2 | X-Y layout | red, amber and green only; arrows bank and tracks; User 1 = the drums, User 2 = the keyboard; Mixer as on the MK2 |

### 4.4 Ableton Push 1, Push 2 / 3

Mode: **User** (press User). Grid 8 x 8; the encoders above it on the faders of tracks 1 to 8; scene buttons on
the right, the two rows of buttons under the screen as track buttons; Stop, Mute, Solo, Volume, Pan (Push 1), Shift,
Session, Delete, Duplicate, Quantize, Record as on the Launchpad Pro MK3; Play, Undo, the arrows. Push 2/3 get the 16
track colours in their palette when the port opens. The screen is not written.

**Push 2 / 3 as in Live.** The grid, scene and track buttons, Stop Clip, Mute, Solo, Shift, Session, Delete,
Duplicate, Quantize, Record, Play, Undo and the arrows as above; the pads in poly aftertouch (set at the opening, for
the modulation; the pads' sensitivity stays the Push's own). The encoders 1-8 turn the red frame's tracks:
**Mix** their volumes, then pans, then sends at each press (Push 3: **Volume** and **Pan/Send**), **Device** the knobs'
page (2.7); touching one writes its value to the log. Master encoder: the Master; tempo encoder: the tempo (Shift: the
pattern); the swing encoder (Push 2) or position knob (Push 3) and **Page ◀ ▶**: the knobs' page. The upper row of
buttons: the frame's track becomes the current one (lit); the lower row: the track buttons. **Tap Tempo**,
**Metronome**, **Repeat** (note repeat), **Accent** (the pads at 127), **Note** (the keyboard), **Layout** (the drums),
**Clip** (the Piano Roll), **Browse** (the Instruments window), **Octave - / +** (the Session's rows), Shift + Undo:
Redo; the touch strip bends the instrument's pitch. Mix no longer turns the pads into faders. The screens come after
the 0.9.0.

### 4.5 Akai APC mini, APC mini mk2, APC40 mkII

| Model | Grid | Around it |
|---|---|---|
| APC mini | 8 x 8, green / red / yellow | faders on the volumes of tracks 1 to 8, track buttons (stop their clip), scene buttons, Shift |
| APC mini mk2 | 8 x 8, RGB palette, pulsing | the same |
| APC40 mkII | 5 x 8, palette, pulsing | faders, scene launch, Stop All Clips, Shift, Play, Record |

**As with Ableton Live (Indus, 13/12/2026).**

APC mini and APC mini mk2 (the functions printed under their buttons):

| Control | In STYM2149 |
|---|---|
| the 8 track buttons | **Clip Stop** (default), **Solo**, **Mute**, **Rec Arm** or **Select** of the frame's 8 tracks; lit: the tracks that play, the soloed, the heard, the current |
| Shift + scene buttons 1 to 5 | the mode of the track buttons (lit while Shift is held) |
| Shift + scene button 8 | Stop All Clips |
| Shift + track buttons 1 to 4 | up, down, left, right: the frame |
| Shift + track buttons 5 to 8 | the faders on **Volume** (default), **Pan**, **Send** or **Device** (the knobs' page) |
| the 9th fader | the Master |

On the mk2, Shift + scene buttons 6 and 7 (Drum, Note) stay the APC's own modes.

APC40 mkII (its Ableton Live mode, set at the opening):

| Control | In STYM2149 |
|---|---|
| each strip's Clip Stop, Track Select, Activator, Solo, Record Arm | of the frame's 8 tracks: stop its clip, make it current, mute it (lit while heard), solo it, make it current (armed); lit by their state |
| the 8 track knobs | **Pan** (default), **Sends** or **User** (the knobs' page), chosen by PAN, SENDS, USER; their rings follow |
| the 8 device knobs | the knobs' page; Device ◀ ▶ and Bank ◀ ▶ its previous and next page |
| the Master fader | the Master |
| the Tempo knob, Tap Tempo, Metronome | the tempo, tap tempo, the metronome |
| the arrows | the frame (Shift: twice as far) |

The numbers come from Akai's APC40 mkII and APC mini protocols (to check on the hardware).

### 4.6 Akai Fire

Grid 4 x 16, RGB by SysEx; a script lights the transport. It works as in FL Studio: **STEP** brings the
Tracker in front (the grid its lines, 2.4b), **NOTE** the Piano Roll (again: the keyboard), **DRUM** the drums 4 x 4
(again: back), **PERFORM** the Session; their lights show the mode. **PATTERN/SONG** switches the Song mode,
**BROWSER** shows or hides the Instruments window. With **SHIFT** held, as printed under the keys: PERFORM (OVERVIEW)
the Sequencer, PATTERN/SONG (METRONOME) the metronome, DRUM (TAP) tap tempo, REC (LOOP REC) the loop. Its 4 knobs turn
the knobs' page (`knob@0` to `knob@3`), its knob mode button changes the page. Its **OLED** shows the mode, the track,
the pattern (and Song), the last knob turned with its value, the tempo and Play (8 lines of 16 characters in the GEM
8 x 8 font). On the grid Mute/Solo 1-4 launch the scenes of the four rows in the Session, and mute (Shift: solo) the
tracks elsewhere; Play, Stop, Record (dim orange at rest, red while recording); the arrows move the frame, off
at the edge. To check on the Fire itself: the velocities of the lights and the OLED's bit order.

, after the facts of FL Studio's own script: **PATTERN ▲ ▼** choose the previous and next pattern (in the
Session: the frame's rows), Alt + ▼ the next empty pattern; **ALT + GRID ◀ ▶** the next and previous window; the
**wheel** steps the scale's root when the scales' page is shown, the instruments (heard) when the Instruments window is
open, otherwise the frame; a **push** of the wheel loads the instrument chosen into the track, launches the frame's
scene in the Session (Shift: Stop all clips), shows the scales' page on the keyboard. The **knob mode** button: Shift
switches between the sound pages (Sound, Envelope, Modulation) and the mixer pages (Mixer, Pan, Track FX), Alt the next
page of the group; its four LEDs show the page. Touching a knob shows its value on the OLED. With **SHIFT**: STEP
(ACCENT) the accent (a pad at velocity 64 or more is written at 15, otherwise 12), NOTE (SNAP) the Piano Roll's snap,
PLAY (WAIT) Rec waits for the first note before playing, STOP (COUNTDOWN) a bar of count-in, BROWSER (UNDO) Undo. The
row LEDs on the left show the clips playing (Session) or the current track (Tracker, Sequencer). The OLED is sent at most every
50 ms.

, after Indus's tests on his Fire: the Fire turns its OLED off after about 10 s without a message, so STYM2149
sends it again every 5 s, and blanks it when the port closes. **ALT** held turns the four knobs into knobs 5 to 8 of
the page (`knob@4` to `knob@7`), their names on the OLED while it is held. The value of a knob turned is cleared 1 s
after its last change, unless a knob is still touched; the tempo shows its decimals as the Tempo bubble (`125.25 BPM`).
**SHIFT** and **ALT**
are off at rest, orange while held (`"heldOnly"`). The 64 pads' colours go in one SysEx (`"batch": 7, "batchLength":
5`). In **DRUM**, the 8 columns at the right (9 to 16) show the steps of the drum pad last touched, 4 rows of 8 from the
top (32 steps): a press writes or erases its hit (one undo step), the step played lit; **GRID ◀ ▶** page by 32 steps
(back to the last page there is when the pattern is shorter); the OLED names the pad's instrument (`DRUM  Kick`).
A Chipdrum pad's steps show on a Chipdrum track, a Digidrum pad's on a Digidrum track. The Fire is recognised by its
`"screen": "fire"`, whatever the port's name.

### 4.7 Intuitive Instruments Exquis

It works as with Ableton Live. Its Developer Mode is set by the script; its palette gets the 16 track
colours when it opens.

| Button | What it does |
|---|---|
| **Loop** (click) | **Notes**: the Exquis plays its own keyboard (its scale, its octave, MPE bends and pressures) on the current track; its 4 encoders turn the knobs' page, a push the next page. Notes is the mode at the opening. |
| **Loop** (held 0.3 s) | **Tracks**: each pad above the bottom row is a track; a pad chooses the current track. The first three encoders turn its volume, pan and send; up: the metronome, down: tap tempo. |
| **Session** | The Session as in Live: 4 tracks x 7 rows of clips, the right pad of each row its scene; below them the rows **Stop** (Stop all at their right), **Mute**, **Solo** and **Select** of the frame's 4 tracks, and **Duplicate**. The slider moves the frame by 4 tracks, up and down by rows. The encoders turn the 4 tracks' volume, pan or send; a push on the first three encoders chooses which. |
| **Session** (held) | Up: the metronome; down: tap tempo. |
| **Play**, **Rec** | Play/Stop, record. |
| **Left**, **right** | Undo, redo, lit when there is something to undo or redo. |
| **Up**, **down** (Notes) | The octave, -4 to +4; their lights show which way it is moved. |
| **Slider** (Session) | Places the frame at a quarter of the tracks per pad, as the Mixer's banks. |
| **Edge pads** (Session) | Where Live's script has them: Select's left Quantize and right Delete (held, with a clip); Mute's left Stop all and right a new scene (held half a second). |
| **Settings**, **Sound** | Its own menus, left to it while they are open; in Settings, its tempo push taps the tempo. |

In Notes and Session, the push of the fourth encoder chooses Send B; in Tracks, the fourth encoder turns the tempo.
In the Session the Exquis follows the window in front, as every grid.

The Exquis and STYM2149 share the tempo, both ways, and the root and the scale of Settings > Controllers (Chromatic
leaves the Exquis its own scale). Its encoders are darker the lower what they turn, and their CCs in Notes are read
from the Exquis, as set in its application.

The up and down arrows are now in the right direction (they were swapped).

### 4.8 Native Instruments Maschine, Komplete Kontrol

**MIDI mode with the template "STYM2149"** (Shift + Channel on the Maschine, the controller's MIDI mode on the
Kontrol). Make once, in NI's Controller Editor, a template named STYM2149 with these assignments (a native driver,
screens included, will come after the 0.9.0). A Maschine sends its MIDI mode on its **Virtual** port ("MASCHINE Plus
Virtual", "Maschine Studio Virtual"...), the one STYM2149 recognises: its other port is its MIDI DIN sockets.

| Control | Message |
|---|---|
| Pads 1-16 (bottom left 1) | notes 36-51, channel 1, poly aftertouch on |
| Knobs 1-8 | CC 14-21, channel 1, absolute |
| Every button | CC on channel 16, *Gate* (127 pressed, 0 released), LED *for MIDI in* |
| Maschine: Group A-H | CC 20-27 |
| Maschine: Play, Rec, Stop, Restart, Erase, Tap, Follow, Shift | CC 40-47 |
| Maschine: Pad Mode, Keyboard, Chords, Step, Fixed Vel, Note Repeat | CC 48-53 |
| Maschine: Scene, Pattern, Events, Variation, Duplicate, Select, Solo, Mute | CC 54-61 |
| Maschine: Mixer, Plug-in, Browser, Arranger, Volume, Swing, Tempo, Auto | CC 62-69 |
| Page ◀ ▶ | CC 70, 71 |
| 4-D encoder (Maschine Studio: the jog wheel) | turn CC 72 relative (64 still), push 73, left 74, right 75, up 76, down 77 |
| Kontrol: Play, Rec, Stop, Loop, Metro, Tempo, Undo, Quantize, Shift | CC 40-48 |
| Kontrol: Mixer, Plug-in, Browse | CC 62-64 |

**Maschine Studio, MK3, Maschine+** (as in Maschine): Group A-H the track of the Mixer's bank (Shift + Group: the bank,
A = tracks 1-8, B = 9-16...; held Mute or Solo + Group: its mute or solo), lit (the current track bright); Pad Mode the
drum pads, Keyboard the keyboard, Arranger the clips, Pattern the Piano Roll, Scene the Sequencer, Step the step
recording; Fixed Vel the pads at 127; Note Repeat; Shift + pad 1, 2, 5 Undo, Redo, Quantize; Duplicate; Play, Stop,
Rec, Restart, Tap (Shift + Tap: the metronome); Plug-in the knobs' page Sound, Mixer and Volume the page Mixer,
Browser the Instruments window, Page ◀ ▶ the knobs' page; the encoder the tempo (Shift: the pattern), left / right the
track, up / down the Session's rows. 4 x 4 pads lit by velocity.

**Komplete Kontrol S MK2 / S MK3, A, M in their DAW mode** (from NI's Host Integration as FL Studio uses it;
to test on the S49 MK2): give the port "Komplete Kontrol DAW - 1" (or "KONTROL S49 MK3 DAW"...) the **Controller**
role. NI's Host Integration (NIHIA, installed with Komplete Kontrol) must run. At the opening STYM2149 says hello
(`BF 01 03`), at the closing goodbye (`BF 02 01`). Play, Restart, Rec, Count-in, Stop, Clear (Delete held for the
pads), Loop, Metronome, Tempo (tap), Undo, Redo, Quantize, Auto (record the clips); Mute and Solo of the current
track; the 4-D encoder: left / right the track, up / down the pattern, turned the frame, the Bank buttons the bank,
pushed the knob's action (Shift: the Instruments window). The 8 knobs: the volumes of the Mixer's bank, Shift the
pans. The screen and the lights under the knobs: each track's name, volume, pan, mute, solo and the current one.

**Komplete Kontrol S49 / S61 / S88 MK2 (MIDI template)**: the keys play, 8 knobs on the knobs' page (2.7); Play, Rec, Stop, Loop,
Metro, Tempo (tap), Undo (Shift: Redo), Quantize; Mixer and Plug-in the knobs' pages Mixer and Sound, Browse the
Instruments window; the encoder the tempo (Shift: the pattern), left / right the track, up / down the knobs' page.

### 4.9 Novation Launchkey MK4, Launchkey Mini MK4, FLkey, FLkey 2

Keyboards: the keys play the current track on their MIDI port (the **Keyboard** role); the rest goes through their
second port, the **DAW port** ("Launchkey 49 MK4 DAW", "MIDIIN2 (Launchkey 49 MK4)" on Windows), which has a factory
file: give it the **Controller** role in Settings > Controllers (recognised, it opens by itself). At the opening the
keyboard goes into its DAW mode (`9F 0C 7F`); it leaves it at the closing. The Launchkey and the FLkey are the same
keyboard (Indus): the same messages, the functions printed on each.

**Launchkey MK4 and Mini MK4, as with Ableton Live** (from Novation's *Programmer's Reference Guide*
v2 and Live's script):

| Control | In STYM2149 |
|---|---|
| the 16 pads (DAW) | 2 rows x 8 tracks of clips in the track colours, pulsing while they play, under the red frame |
| the pads in **Drum** mode | the Chipdrums and Digidrums of the current track, lit in its colour, the note played white |
| **>** | the top row's scene; lit green while a clip of that row plays, dim with clips there |
| **...** / **Func** (CC 105), pressed alone | the bottom row in **Stop**, then **Solo**, then **Mute** of the frame's 8 tracks, then the clips again |
| **Func** held + a pad | top row: Undo, Redo, Duplicate, Quantize, Capture, Metronome, Tap tempo, Loop; bottom row: Tempo -, Tempo +, Save, Next window, Step, Song / Pattern, Stop all, Pause; the pads lit in their colours while Func is held, the command's name on the screen |
| **Func** held + an encoder (Plugin) | the next knobs' page while Func is held, back at its release |
| up / down | the frame, a bank up or down |
| Track ◀ ▶ | the current track; the frame follows it. Shift: the track without moving the frame |
| encoders (relative), **Plugin** | the knobs' page (2.7); the page buttons: the previous or next page |
| encoders, **Mixer** / **Sends** | the volumes or pans / the sends of the Mixer's bank |
| encoders, **Transport** | the tempo, the pattern, the knobs' page |
| faders (49, 61, 88) | the Mixer's bank and the Master (CC 5-13) |
| the buttons under the faders | Mute of the bank's 8 tracks (lit when heard), or Select after **Arm/Select** (the current track bright) |
| Play, Stop, Record, Loop, Capture MIDI, Quantise, Click, Undo | STYM2149's (2.8); Shift + Undo: Redo |
| Shift + Play / Record / up / down | Pause (and on from there), Capture, the previous / next bank; Shift + an encoder: fine, an eighth of the step. On the Mini, whose Stop is Shift + Play, Pause is on Func + the last pad |
| the screen | the track and the pattern; the knob turned and its value, the encoders' mode chosen (Plugin named Knobs); the tempo with its decimals; accents shown without them (é as e), the Launchkey's own screen of raw values off |

The encoders are relative: they never jump. Shift is read on its own channel (channel 7, CC 63). The keyboard's Arp,
Scale and Chord modes stay the keyboard's own. The screen names the pattern as STYM2149 does, *Pattern B1*.

**The role Screen** (Indus, 23/12/2026; in the standalone application). With the keys port in the **Keyboard** role and the DAW port given no
role, the Launchkey MK4's and the Mini MK4's DAW port opens by itself with the role **Screen**, its input turned on in
Audio/MIDI settings or not: the keyboard goes into its DAW mode for its screen alone (the track, the pattern, the knob
turned), its pads on the standalone Drum layout and its encoders (and the MK4's faders) on Custom Mode 1, so that
they keep sending their standard MIDI on the keys port; its transport and arrow buttons, which DAW mode sends on the
DAW port, work as above. **Off** on that line in the PORTS frame keeps it closed; **Controller** gives the whole of
the table above. A file says it with `"screen": true` (5.1), its script reading `stym.role()`.

**FLkey 37 / 49 / 61 (1st generation), as with FL Studio** (from FL Studio's script):

| Control | In STYM2149 |
|---|---|
| the 16 pads, **Channel Rack** | a pad a track: it becomes the current track and is heard; lit in the track colours |
| the pads, **Instrument** | the Chipdrums and Digidrums of the current track |
| the pads, **Sequencer** | the steps of the current track in the pattern (the Tracker's lines), the step played green |
| the pads, **Patterns** | the 16 patterns of the bank: a pad selects one; the current white, those holding notes yellow |
| Channel Rack ▲ ▼ | the current track |
| Preset ▲ ▼ | the previous / next instrument of the track; in Patterns, the bank (Shift: a new empty pattern / the pattern cloned) |
| Page ◀ ▶ | the pads' page (tracks, steps) |
| Mixer ◀ ▶ | the Mixer's bank (Shift: the track) |
| pots | Plugin: the knobs' page; Mixer volume / pan: the bank's volumes / pans; Channel volume / pan: the current track's; by pickup: a pot acts once it reaches the value |
| faders (49, 61) | the Mixer's bank and the Master; the buttons under them Solo or Mute (Solo/Mute button) |
| Play, Stop, Record, Score Log, Quantise, Metronome, Undo, Redo, Tap | STYM2149's |
| Scale (Scale, Root) | the grid's scale (2.5) follows the keyboard's |
| the screen | the track, the pattern, the knob turned; the tempo sent to the keyboard |

**FLkey 2 (37 / 49 / 61 / Mini)**, Launchkey-like, as with FL Studio: the same functions with the FLkey 2's
messages (encoders relative; pads Channel Rack, Drum, Sequencer, Patterns; encoder modes Plugin, Mixer, Inserts,
Channel mixer, Transport; Pattern/Song switches the Song mode). From the documentation only.

### 4.10 Novation Launch Control XL 3

**DAW mode** (as in Ableton Live): give its **DAW** port (macOS and Linux « LCXL3 1 DAW », Windows the second
interface « MIDIIN2 (LCXL3 1 MIDI) ») the role **Controller**; STYM2149 puts it in DAW mode at the opening and gives it
back to its own mode at the closing. It starts in DAW Mixer; its *Mode* button goes from DAW Mixer to DAW Control and
back, never to its Custom Modes, and the screen names the mode chosen.

```
 row 1    ( )( )( )( )( )( )( )( )   Mixer: the bank's pans            Control: the knobs' page
 row 2    ( )( )( )( )( )( )( )( )   Mixer: the sends (Shift: Send B)  Control: tempo, pattern, page, track
 row 3    ( )( )( )( )( )( )( )( )   Mixer: the Inserts                Control: the bank's pans
 Faders    |  |  |  |  |  |  |  |    the bank's volumes; the rightmost the Master (the two rightmost: L and R)
 [Solo/Arm] [1]...[8]                solo or arm of the bank's tracks (the button chooses, lit blue or red)
 [Mute/Sel] [1]...[8]                mute or select (lit yellow while heard, white on the current track)
 Page ▲ ▼   the frame by one track   Track ◀ ▶  the frame by its width (Shift: the current track)
 Shift + Page ▲ ▼   the knobs' page
 Play       Play / Stop (Shift: Stop)             Record  Record
 [Novation logo] (between Solo/Arm and row 1)   the metronome, lit while heard (Shift: tap tempo)
```

Without a Master fader of its own, its rightmost fader drives the Master, the two rightmost the Master's L and R
where it is stereo, the left one alone when they are linked (Link): its bank is then of 7 tracks (6), and the buttons under the Master do nothing. The Mixer
draws a red frame around the tracks it drives, and the Master's; Page ▲ ▼ moves it by one track.
The encoders' LEDs give the row's role (sends orange, Inserts purple, knobs green, pans blue), brighter as the value
grows (a pan away from the centre), dark under the columns without a track; their positions are sent back so that
they pick them up, except for 300 ms after an encoder is turned. The screen shows the control turned or only touched, its
name as STYM2149 gives it and its value (accents folded, é as e), the tempo turned in Control, then the track (number and name), the pattern and the knobs' page; it shows the new page or track for a moment
when they change. the row of Solo/Arm in Arm mode stops the track's clip (lit red while it plays); Shift + Solo
solos the track alone, Shift + Mute unmutes every track; Shift + an encoder of row 2 turns Send B; Shift + Record the
clips' Rec. Written after
Novation's *Launch Control XL 3 Programmer's Reference Guide* v1.0; to be tried on Indus's.

### 4.10b Novation Launch Control XL (MK1, MK2)

The MK2 has the same factory templates and the same messages; its port « Launch Control XL HUI » (a later firmware) is not this one: give the role to « Launch Control XL ».


**Factory template 1** (MIDI channel 9: hold *Factory* and press the first track focus button).

```
 Send A   ( )( )( )( )( )( )( )( )   -> the tracks' send               [ ▲ ][ ▼ ]  previous / next track
 Send B   ( )( )( )( )( )( )( )( )   (free)                            [ ◀ ][ ▶ ]  the bank, by 8
 Pan      ( )( )( )( )( )( )( )( )   -> pans
 Faders    |  |  |  |  |  |  |  |    -> volumes                        [Device]  mode: select; Send A row = knobs' page
 Focus    [1][2][3][4][5][6][7][8]   -> the current track (lit)        [ Mute ]  mode: mute
 Control  [1][2][3][4][5][6][7][8]   -> mute, solo or select by mode   [ Solo ]  mode: solo
                                                                      [RecArm]  mode: arm
```

The strips follow the Mixer's bank, shared with the Mackie surface. In Mute mode a Control button is lit while its
track is heard; in Solo mode while it is soloed; in Arm and Device modes on the current track. For the LEDs, choose
the Launch Control XL's output as the feedback port (1.2).

**Device** (as in Live): the row Send A turns the knobs' page (2.7), the knob turned shown as by the other
controllers, Device lit green; Device again, the sends.

### 4.11 KORG nanoKONTROL2, nanoKONTROL Studio, nanoKONTROL

**nanoKONTROL2**: CC mode, and in KORG KONTROL Editor the **LED mode External** (so that STYM2149 lights them).

```
 [Track ◀][Track ▶]   [Cycle]        ( )  ( )  ( )  ( )  ( )  ( )  ( )  ( )   knobs: pans
 [Set][Marker ◀][▶]               [S][M][S][M] ...                            S solo, M mute,
 [◀◀][▶▶][■][▶][●]                [R] |  [R] |  ...                           R current track
                                       fader ...                              faders: volumes
```

Track ◀ ▶: the bank; Marker ◀ ▶: previous / next track; ◀◀ ▶▶: previous / next pattern; ■ ▶ ●: Stop, Play/Stop,
Record.

**nanoKONTROL Studio**: per strip fader, knob, Mute, Solo, Rec (current track) and Select; its transport, jog wheel
and Scene / Marker keys are not in the file yet (to read on the device). **nanoKONTROL** (the first): scene 1;
faders, knobs, the top buttons solo and the bottom ones mute; its 9th strip is the Master; it has no LED to light.

### 4.12 Arturia BeatStep

Its 16 encoders in relative mode: the 8 first on the knob page (2.7).

### 4.13 Yamaha Motif ES, Motif XS / XF, MOX / MOXF, RS7000

- **Motif XS, XF, MOX, MOXF** in DAW Remote mode: Mackie Control surfaces on their USB port 2, found by **Settings >
  Controllers > Mackie surface > Automatic**.
- **Motif ES** in Remote mode *Cubase* or *SONAR*: a Mackie Control surface on its USB port 4: 4 sliders and 4 knobs
  on the strips ([SF5]: 1-4 or 5-8), [1]-[8] Mute, [9]-[16] Select, the transport. **Outside Remote mode** (Voice,
  Performance, Song, Pattern), the file *MOTIF ES (sliders on the Mixer)* puts CC 7 and CC 10 of channels 1 to 16
  on the faders and pans of the Mixer's bank (port name to check).
- **RS7000**: its 16 white keys ([KEYBOARD] lit, no octave shift) launch 16 patterns of the bank shown, F#3 and G#3
  step the bank; CC 7 and 10 on a track's channel move that track's fader and pan.

### 4.14 Mackie Control surfaces

Any surface that speaks Mackie Control (section 2.6): nothing to choose but its port in **Settings > Controllers >
Mackie surface**. *Automatic* finds the first port whose name looks like a surface (virtual ports such as Daw2Mackie
are left out); with none, it sends the Mackie Control query (`F0 00 00 66 14 00 F7`) on the other ports turned on
and opens the one that answers, whatever its name (a Yamaha 01X on a port of a MIDI interface). A surface
that does not answer: **Detect: move a fader...**, or its port set to *Mackie surface* in the PORTS frame. An
extender: **Mackie extender**, or its port set to *Mackie extender* in the PORTS frame (2.6).

**The whole MCU** (from the Mackie Control protocol): **Flip** swaps the faders and the V-Pots; the
**time display** shows the pattern, bar, beat and step (**SMPTE/Beats**: minutes, seconds, frames), the
**assignment display** the V-Pot mode (PN, SE, FX, SN, EN, KN; FL when flipped); **Shift**, **Option**, **Control**
and **Alt** are held: Option + Mute / Solo all off, Control + Solo exclusive, Shift + Undo Redo, Shift + Rewind / Fast
Fwd the first / last pattern used of the bank; Rewind and Fast Fwd held repeat. **Rec** of a strip arms its track
(focused). **F1-F8** and the **Global View** buttons open the windows and modes; **Cycle** the loop, **Click** the
metronome, **Save**, **Marker** a new scene, **Nudge** Quantize, **Read / Write / Touch / Latch** the automation
recording, **Enter** the jog's push, **Cancel** Stop. **Zoom** + arrows move the cursor; **Scrub** + the jog moves in
the Song. The LEDs follow (Flip, Zoom, Scrub, SMPTE/Beats, Cycle, Click, Rude Solo, the modifiers). The backlight
stays on 15 minutes.

### 4.15 Generic keyboard

Indus, 13/12/2026. A port that no file recognises, given the role *Controller* in the PORTS frame of
**Settings > Controllers** (and no grid size chosen for it), is opened as a generic keyboard; the grid port itself
stays a grid of **Rows** x **Columns** (the Akai MPK, the Nektar and M-Audio keyboards, any USB keyboard):

| Message | Action |
|---|---|
| Notes, pitch bend, modulation, sustain, aftertouch | played as a keyboard (2.5) |
| CC 70-77 (Akai, Arturia) and CC 21-28 (Novation) | the 8 knobs of the knobs' page |
| CC 7 | the volume of the current track |
| CC 115, 116, 117, 118 | Play / Stop, Stop, Record, Loop |
| MIDI Machine Control (`F0 7F <device> 06 <command> F7`) | Play, Pause, Stop, Record on/off, Rewind and Fast forward (previous and next pattern) |

A keyboard that sends other numbers: **Learn a keyboard...** (2.9) writes its own file, or **MIDI learn** (3).

### 4.16 Screens

Indus, 13/12/2026. The screens STYM2149 writes on: the Launchkey MK4 and Mini MK4 (the knob turned, its
value), the Launch Control XL 3 (the knob turned, the track and the pattern), the Akai Fire's OLED (mode, track, pattern, knob, tempo), the Mackie Control surfaces' LCD (tracks' names and
values) and any screen a controller file describes with `display` (5.2). Out of reach for now, because their screens
are not driven by MIDI: the **Ableton Push 2 and 3** (a picture sent over USB; Push 2 documented by Ableton), the
**Native Instruments Maschine MK3, Maschine+, Maschine Studio** and **Komplete Kontrol S MK2 / MK3** (NI's own
protocol over USB; in MIDI mode their screens show the names of the Controller Editor's template). A native driver
for them, drawing STYM2149's pages on their screens, is planned after version 0.9.0; it will need NI's background
services stopped while STYM2149 holds the device on Windows and macOS.

### 4.17 Other controllers of the list

Indus, 13/12/2026. Written after the makers' documents and factory settings, none tried on the hardware
(status *From the documentation*, 4.1): what does not answer as described is for **MIDI learn** (3) or **Learn a
keyboard...** (2.9).

| Controller | Port, mode | What it does |
|---|---|---|
| Novation Launchkey MK3 (25 to 88) | DAW port (« LKMK3 DAW », Windows the second interface), as in Live | the 2 x 8 pads on the clips, > the scene, Stop/Solo/Mute the bottom row (as the MK4, 4.9); pots by the mode chosen on the keyboard: Volume, Device (knobs' page), Pan, Send-A; faders (49 to 88) Volume, Device or Send-A, the 9th the Master, their buttons select; Track - / +, Scene up / down, Play, Stop, Record, Loop, Capture, Quantise, Click, Undo (Shift: Redo) |
| Novation Launchkey Mini MK3 | DAW port, as in Live | the same without faders nor Track buttons |
| Novation Launch Control | factory template 1 (channel 9) | top knobs the bank's sends, bottom knobs its pans, the 8 pads mute / solo / select by the bank's mode (lit), ▲ ▼ the track, ◀ ▶ the bank |
| Novation Launchpad Pro (2015, sometimes called MK2) | the Launchpad Pro file (4.3) | |
| Akai APC Key 25 mk2 | its first port | 5 x 8 clips, the 5 scene buttons, the 8 track buttons (Stop, Mute, Solo, Arm by the mode), Stop All Clips, Shift, Play, Record, the 8 knobs on the frame's volumes |
| Akai MPD218 | preset 1 | 4 x 4 pads (channel 10) on the drums or the clips, the 6 knobs of bank A on the knobs' page |
| Akai MPD226 | preset 1 | 4 x 4 pads; knobs, faders and switches by MIDI learn |
| Arturia MiniLab 3 | factory settings | 2 x 4 pads (channel 10), 8 knobs on the knobs' page, 4 faders on the bank's first volumes |
| Arturia KeyLab mk2, KeyLab Essential mk3 | DAW mode *Mackie Control* (MIDI Control Center), the keys on the MIDI port | the faders, knobs and transport as a Mackie Control surface (4.14), the keys as a keyboard (role *Keyboard*) |
| Native Instruments Maschine Mikro MK3 | MIDI mode, template STYM2149 (4.8) | as the Maschine MK3 |
| Native Instruments Komplete Kontrol S MK3, A25 / A49 / A61, M32 | MIDI mode, template STYM2149 (4.8) | as the S MK2 |
| Behringer X-Touch Mini | standard mode, layer A | knobs the bank's pans, top buttons mute / solo / select by the bank's mode, bottom buttons select, fader the Master; in MC mode: a Mackie Control surface (4.14) |
| Behringer X-Touch, X-Touch Extender, X-Touch Compact (MC mode), BCF2000 (MC mode), Motor 49 / 61 (Mackie mode) | Mackie Control | a Mackie Control surface and its extender (4.14) |
| Behringer BCF2000 | preset 1 | faders the bank's volumes, top encoders its pans, the two rows of buttons mute / solo by mode and select |
| Behringer BCR2000 | preset 1 | top encoders the knobs' page, the three rows of encoders the bank's sends, pans and volumes, the two rows of buttons mute / solo by mode and select |
| Behringer BCR32 | - | a drum sequencer (Zaquencer firmware): its tracks' MIDI controls by MIDI learn, nothing to drive |
| Behringer AQ64L | - | no protocol published by Behringer; announced as compatible with Launchpad software: try the Launchpad files (4.3), otherwise **Learn a keyboard...** |
| Behringer JAM, JAM Play | - | no documentation found: the generic keyboard (4.15) and MIDI learn |
| KORG nanoPAD2 | scene 1 | 2 x 8 pads on the drums or the clips (the X-Y pad by MIDI learn) |
| KORG microKEY, Nektar, M-Audio, other keyboards | - | the generic keyboard (4.15) |

### 4.18 Elgato Stream Deck

Indus, 28/12/2026. The Stream Deck is not a MIDI device: STYM2149 does not drive it yet (planned for the
1.0, a STYM2149 plugin for Elgato's application, ROADMAP). Until then its keys can send MIDI:

1. Install a virtual MIDI port: loopMIDI on Windows (make a port, for instance « Stream Deck »), the IAC driver on
   macOS (Audio MIDI Setup > MIDI Studio > IAC Driver > Device is online), `snd-virmidi` on Linux.
2. In Elgato's Stream Deck application, install a MIDI plugin from its Marketplace (search « MIDI ») and give each key
   a note or a CC on that port, a different one each.
3. In STYM2149, Settings > Controllers > PORTS: the port's role **Keyboard**. Then **MIDI learn** (3):
   click a control (Play, Stop, a pattern, a window's menu item, a command of the MIDI map's Commands), press the key.

What the keys do is the MIDI map's; they show nothing of STYM2149's state (Play stays as the plugin draws it).

## 5. Programming a controller

A controller with only its JSON works; a script adds what a table cannot do.

### 5.1 Where the files are

- **Factory controllers** are built into STYM2149 (application and plugins), read only.
- **Your controllers** go in the `Controllers` folder beside STYM2149's settings:
  - Windows: `%APPDATA%\STYM2149\Controllers\`
  - macOS: `~/Library/Application Support/STYM2149/Controllers/`
  - Linux: `~/.config/STYM2149/Controllers/`

  (`STYM2149 Synth` and `STYM2149 Player` for the other applications.)
- One folder per controller, any name: `Controllers/my-pad/controller.json`.
- A folder of yours with the `id` of a factory controller replaces it.
- STYM2149 reads the folder again on its own when a file changes (every 2 seconds), or at once with **Reload
  controller files**.

All of this is in **Settings > Controllers**, in the menus of Brand, Model and Script:

| Entry | What it does |
|---|---|
| Brand | The brand of the file used for the open port: *Automatic* (the file whose ports match), *None*, or a brand; a brand of one model takes it at once. Its menu also reads the files again, opens your folder, copies the factory file in use there, exports and imports a file. |
| Model | The file among the models of that brand. Your own files end with `*`. |
| Reload controller files | Reads the folder again now. |
| Open the controllers folder | Shows the folder in the system's file manager. |
| Copy this file to my folder | Copies the factory file in use (and its script) to `Controllers/<id>/`, to start from it. |
| Script > Script log... | The script's state; opens its last messages (`print`, `stym.log`) and its error, and the files that do not read. |

The MIDI map window's **Presets** menu lists the maps of all the controllers, factory and yours.

### 5.2 controller.json

```json
{
  "format": 1,
  "id": "launchpad-x",
  "name": "Launchpad X",
  "vendor": "Novation",
  "ports": { "in": ["LPX MIDI", "Launchpad X"], "out": ["LPX MIDI"] },
  "init": ["F0 00 20 29 02 0C 0E 01 F7"],
  "exit": ["F0 00 20 29 02 0C 0E 00 F7"],
  "map": [
    { "key": "CC16", "id": "mixFad0", "range": true, "encoder": "twos" },
    { "key": "Note51", "id": "cmd:playStop" }
  ],
  "grid": {
    "rows": 8, "cols": 8, "channel": 1,
    "notes": { "first": 11, "rowStep": 10 },
    "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 21, "stopping": 5 },
    "trackColors": [5, 9, 8, 13, 17, 21, 29, 33, 37, 41, 45, 49, 53, 57, 11, 2],
    "pulseChannel": 3,
    "rgb": { "message": "F0 00 20 29 02 0C 03 03 {note} {r} {g} {b} F7", "max": 127 },
    "scenes": false,
    "navigation": false
  },
  "script": "controller.lua"
}
```

#### Top level

| Field | Required | Meaning |
|---|---|---|
| `format` | no (1) | Version of the format. This version reads 1. |
| `id` | yes | Unique name, for example `vendor-model`. A folder of yours with a factory `id` replaces that controller. |
| `name` | yes | Name shown in the menus and above the pads. |
| `vendor` | no | Shown before the name in the menus. |
| `ports` | no | `in` and `out`: parts of port names, any letter case. The file whose `in` contains the port's name (the longest match) is chosen automatically. A text or a list of texts. |
| `init` | no | Messages sent when the port opens: a SysEx or short messages, in hexadecimal (`"F0 ... F7"`, `"B0 00 7F"`). |
| `exit` | no | Messages sent before the port closes. |
| `map` | no | The controller's MIDI map (below). |
| `grid` | no | The pads of the Session view (below). Without it the controller draws no pads. |
| `script` | no | Name of the Lua script, in the same folder. |
| `display` | no | The controller's screen: `name` and `value`, the message of each of its two lines with `{text}` for its characters (`"F0 00 20 29 02 14 06 20 00 {text} F7"`), `width` their number (16 by default; ASCII, the others as `?`, padded with spaces). Sent with the name and the value of a knob turned, or the page chosen (2.7). `"screen": "fire"`: the Akai Fire's OLED, drawn by STYM2149 (4.6). |
| `screen` | no | `true`: the port of a keyboard's screen, opened by itself with the role Screen when no other role is given to it (4.9): its grid left out, its script told `stym.role() == "screen"`. |

#### map

Each entry binds one MIDI key to one control, with the fields of the MIDI map window:

| Field | Meaning |
|---|---|
| `key` | `CC74`, `Note36`, `PB` (pitch bend), `AT` (channel pressure), `PC` (program change, its value), `PC5` (that program), `CC14_1` (14-bit CC: CC 1 and 33), `NRPN1234`. |
| `id` | The control: a control's id (`vol`, `ef`, `mixFad0`, `mixPan3`, `mixMute2`...), a menu entry `menu:<title>/<entry>`, or a command: `cmd:playStop`, `cmd:stop`, `cmd:record`, `cmd:nextPattern`, `cmd:prevPattern`, `cmd:nextTrack`, `cmd:prevTrack`, `cmd:undo`, `cmd:redo`, `cmd:panic`, `cmd:mixBankLeft`, `cmd:mixBankRight` (the Mixer's bank by 8, or by the controller's tracks), `cmd:mixTrackLeft`, `cmd:mixTrackRight` (by one track), `cmd:mixModeMute`, `cmd:mixModeSolo`, `cmd:mixModeArm`, `cmd:mixModeSelect` (the mode of the track buttons, lit while chosen), the edition commands of 2.8, `cmd:knobPage`, `cmd:knobPagePrev`, `cmd:frameWheel` (an encoder that moves the red frame: a column a notch, a row with Shift). `knob@0` to `knob@7`: the knobs of the knobs' page (2.7). A Mixer control followed by `@n` is strip n of the bank of 8 tracks shared with the Mackie Control surface (`mixFad@0`, `mixPan@3`, `mixSend@1`, `mixMute@2`, `mixSolo@5`); `mixTrk@n` mutes, solos or selects its track by the mode, `mixArm@n` and `mixSel@n` make it the current track; each lit by its state. `@fn` instead of `@n`: column n of the grid's frame. The MIDI map window shows each control's id. |
| `range` | `true` for a slider (the value moves it), otherwise a button (pressed). |
| `channel` | 1 to 16, 0 for any (default). |
| `lo`, `hi` | The part of the slider's travel the controller covers, 0 to 1. |
| `invert` | Reverses the direction. |
| `takeover` | `jump` (default), `pickup`, `scale`. A continuous control of a strip (`@n`, `@fn`) is `pickup` unless written. |
| `encoder` | `absolute` (default), `offset` (64 +/-), `twos` (two's complement: 1 up, 127 down), `sign`. |
| `momentary` | A button acts on the press and again on the release. |
| `feedback` | Sends the value back when a feedback port is chosen (default `true`). |

The map of the controller's file acts on the messages of the controller's port (the Session's port). Your own MIDI
map (MIDI learn) goes on acting on the main MIDI input.

#### grid

| Field | Meaning |
|---|---|
| `rows`, `cols` | Size of the grid in pads, 1 to 16 each. |
| `channel` | Channel the lights are sent on (1-16). Pads are read on any channel. |
| `notes` | `{ "first": n, "rowStep": s }`: the bottom left pad is `first`, each row above is `s` higher (default `cols`). Or the full list, one list per row **from the top**: `[[54, 55, ...], [70, ...]]`. |
| `colors` | Velocity sent for each light: `off`, `clip` (a clip), `playing`, `queued` (blinks while waiting to start), `stopping` (blinks while waiting to stop), `recording` and `recQueued` (a clip recording, waiting to record; as `stopping` unless given), `held` (a step a note holds in the Piano Roll and the Tracker; dim yellow 15 unless given, a quarter of the colour in RGB). |
| `rgbColors` | The RGB colours of the states, `"#RRGGBB"` each: `clip` and `playing` (a clip of a track without a colour), `queued`, `stopping`, `recording` (their blinks and pulse), `button` (a button not active, white by default). The pads, the buttons and the scripts all read this table. |
| `trackColors` | 16 velocities, one per track colour (Red, Orange, Amber, Yellow, Lime, Green, Teal, Cyan, Sky, Blue, Indigo, Violet, Magenta, Pink, Brown, Grey), `-1` for none. A clip is then lit in its track's colour. |
| `pulseChannel` | Channel a playing clip is sent on in its colour (0: none, `colors.playing` instead). The Launchpads pulse on channel 3, the Push 2/3 and APC mk2 on channels 7 to 11. |
| `rgb` | RGB lights by a message of the controller's: `message` with `{note}`, `{index}` (pad from the top left, row by row, from 0), `{r}`, `{g}`, `{b}`; `max` the highest value of a colour (127 by default); `batch` the number of bytes the messages share at their start, so that the colours that follow one another go in one message (7 for a Launchpad's `03h`; 0 by default, a message a pad); `batchLength` the place of a length in two 7-bit bytes among those `batch` bytes, written again for the colours merged (5 for the Fire; none by default). With it, a clip shows its track's colour at full, a playing clip pulses at the tempo, full at the beat, down by quarters to dark in the middle of the beat and up again, waiting clips blink. |
| `scenes` | The last column launches the scenes (the rows). |
| `navigation` | The top row's first six pads: bank -, bank +, tracks -, tracks +, stop all, arrangement. |
| `patterns` | The pads on whole patterns (**Pads: patterns**, below) until the user chooses. |
| `lines` | `"track"`: in the Tracker, every pad a line of the current track, row after row (the FLkey's step sequencer); `"tracks"` (default): a row a track. |
| `buttons` | The buttons around the grid, as in Ableton Live. `scenes`: the scene buttons from the top, `tracks`: the track buttons from the left, each a key `"CC89"` or `"Note82"`; one key each for `stop`, `mute`, `solo`, `arm` (the mode of the track buttons), `volume`, `pan`, `sends` (the grid's columns as faders), `shift`, `session` (held: the overview; with the Tracker, the Sequencer or the Piano Roll in front: the grid a keyboard or not), `delete`, `duplicate`, `quantize`, `record`, `stopAll`, `mixer` (the scene buttons the mixer's modes), `device` (the knobs' page as faders, Shift: tap tempo), `projects` (the next project; held: the projects on the grid; Shift: Save), `alt` (the Fire's Alt); `heldOnly` true: Shift and Alt off at rest, lit only while held (the Fire); `dim` the velocity of a button not active (default 3, white on a Launchpad: every button at 100 %; 0 for single colour LEDs), white in RGB; `on` the velocity of a button lit (default: its colour); `light`: `"cc"` lights the buttons by a CC of their number at those velocities, never by the `rgb` message (the Fire's Mute/Solo). With buttons, the whole grid holds clips: `scenes` and `navigation` are then left aside. A button is lit by the same kind of message it sends (or the `rgb` message, its number for `{note}`). The buttons are read before the `map` while the port is the Session's grid; the `map` keeps the same keys for the other uses of the controller. |

A pad stands for a cell of the Session: its column a track, its row a pattern of the bank shown.

### 5.3 controller.lua

The script is Lua 5.4. It defines functions that STYM2149 calls; all are optional.

| Function | Called |
|---|---|
| `init()` | When the port opens, after the `init` messages. |
| `exit()` | Before the port closes, before the `exit` messages. |
| `on_midi(m)` | For each message read on the port. Return `true` when the script handled it: the JSON map and the pads then do not see it. |
| `on_tick()` | About 30 times a second. |
| `on_state()` | When the transport, the pattern, the focused track or the Session's cells change. |
| `on_lights(l)` | Instead of the JSON's lights: the script lights the pads itself. |
| `on_param(name, value)` | A knob of the knobs' page or a strip of the bank turned, or a page chosen: its name and value as texts ("Pan 3", "-20"), for a screen the JSON's `display` does not drive. |

`m` (on_midi): `m.kind` (`"note_on"`, `"note_off"`, `"cc"`, `"pb"`, `"at"`, `"poly_at"`, `"pc"`, `"sysex"`,
`"other"`), `m.channel` (1-16), `m.number` (note or CC), `m.value` (velocity, CC value, 0-16383 for pitch bend),
`m.bytes` (the bytes, from 1).

`l` (on_lights): `l.rows`, `l.cols`, `l.blink` (phase of the blinking), `l.pulse` (0 to 7, how far into the beat),
and `l[i]` for each pad, row by row from the top left, from 1: `l[i].state` (`"off"`, `"clip"`, `"playing"`,
`"queued"`, `"stopping"`, `"recording"`, `"recqueued"`), `l[i].color` (track colour 1-16, 0 for none), and the
colour the JSON gives it: `l[i].velocity`, `l[i].channel`, `l[i].rgb` (`0xRRGGBB`).

#### The `stym` API

Tracks, patterns, rows and columns count from 0; values go from 0 to 1.

| Function | What it does |
|---|---|
| `stym.send(b1, b2, ...)` | Sends a message on the controller's port. Also `stym.send("90 3C 7F")` or a table of bytes. |
| `stym.send_sysex(...)` | Same, for a SysEx (`"F0 ... F7"`). |
| `stym.get(id)` | A control's value (0-1; a button 0 or 1), `nil` if there is none. |
| `stym.set(id, v)` | Moves a slider to `v`. |
| `stym.press(id)` | Presses a button, a `menu:` entry or a `cmd:` command. |
| `stym.log(...)`, `print(...)` | Writes to the script's messages (menu *Script*). |
| `stym.time()` | Time in milliseconds. |
| `stym.store(key, text)`, `stym.load(key)` | Keeps a text in STYM2149's settings, for this controller. |
| `stym.track_rgb(c)` | The RGB (0-255 each) of track colour `c` (1-16). |
| `stym.transport.play()`, `.stop()`, `.record()` | The transport. |
| `stym.transport.playing()`, `.recording()` | Its state. |
| `stym.transport.position()` | Bar and step. |
| `stym.song.pattern()`, `.set_pattern(n)` | The pattern edited (0-255). |
| `stym.song.track()`, `.set_track(t)`, `.tracks()` | The focused track, the number of tracks. |
| `stym.session.launch(t, p)` | Launches pattern `p` on track `t` (stops it when the cell is empty). |
| `stym.session.stop(t)`, `.scene(p)` | Stops a track; launches a scene. |
| `stym.session.clip(t)` | The pattern track `t` plays, -1 when it plays none. |
| `stym.session.state(t, p)` | `"empty"`, `"clip"`, `"playing"`, `"queued"`, `"stopping"`. (The lights of `on_lights` also have `"recording"` and `"recqueued"`.) |
| `stym.session.bank()`, `.set_bank(b)` | The bank shown. |
| `stym.session.rows()`, `.cols()` | Patterns and tracks shown in the window. |
| `stym.grid.rows()`, `.cols()` | The controller's grid. |
| `stym.grid.note(c, r)` | The note of a pad. |
| `stym.grid.press(c, r [, velocity])`, `.release(c, r)` | Acts as that pad (a cell, a scene, the navigation); the velocity 1-127, 100 when not given. |
| `stym.grid.rgb(c, r, red, green, blue)` | Lights a pad in RGB (0-255) by the JSON's `grid.rgb` message. |
| `stym.grid.light(state, color, blink, pulse, button)` | The velocity, channel and RGB (`0xRRGGBB`) of a light, from the JSON's colours: a script's lights as the JSON's. |
| `stym.grid.refresh()` | Sends every pad's light again after the messages being read (the controller lost them, e.g. leaving its own settings page). |
| `stym.mixer.volume(t)`, `.set_volume(t, v)` | A track's fader. |
| `stym.mixer.mute(t)`, `.set_mute(t, on)`, `.solo(t)`, `.set_solo(t, on)` | Mute and solo. |
| `stym.mixer.width()` | The tracks of the bank on this controller: 8, or fewer where its rightmost fader(s) drive the Master. |
| `stym.mixer.bank()`, `.set_bank(first)` | The first track of the Mixer's bank of 8, which the strips `@n` and the Mackie surface follow. |
| `stym.keyboard(bytes)` | Plays a MIDI message (a table of bytes, e.g. `m.bytes` in `on_midi`) as the keyboard's: notes, bends, pressures to the current track, as from a MIDI input, its channel kept: with MPE on, a member's notes get their own bend, pressure and slide (CC74, Settings > MPE slide). A controller without a grid plays the same way. |
| `stym.window()` | The window the grid follows: `"session"`, `"tracker"`, `"sequencer"`, `"pianoroll"`, `"synth"` or `"none"`. |
| `stym.role()` | `"controller"`, or `"screen"` for a port opened for its screen alone. |
| `stym.frame.col()`, `.row()`, `.cols()`, `.rows()` | The grid's frame on that window: its first column and row (a track and a pattern in the Session; a step and a note in the Piano Roll; an entry and a track in the Sequencer), its size. |
| `stym.frame.can_move(dx, dy)`, `.move(dx, dy)` | Whether the frame can move that way (an arrow to light), and moving it, by half the pads as the arrows. |
| `stym.knobs.page()`, `.set_page(n)`, `.pages()`, `.name(n)` | The knobs' page (0 Sound to 5 Modulation), its name (`name()`: the page in use). |
| `stym.param(id)` | A control's name and value as text, as STYM2149's bubble shows them (`"Volume 3"`, `"12"`), both `""` without one: for the screen of what the script moved itself, `on_param` not being called then. |
| `stym.song.pattern_name(p)`, `.track_name(t)` | A pattern's and a track's name. |
| `stym.song.pattern_used(p)` | Whether a pattern holds a note, a command or a BPM. |
| `stym.song.track_used(t)` | Whether a track plays something: one of the project's tracks, On, a note in one of its patterns. The scripts leave the lights of the others off. |
| `stym.frame.place(col, row)` | Places the frame at that column and row (the Exquis's slider). |
| `stym.grid.hold(button, on)` | Holds or releases a grid button (`"delete"`, `"duplicate"`, `"quantize"`, `"shift"`, `"alt"`…) as if it were pressed, for the pads pressed meanwhile. |
| `stym.can_undo()`, `stym.can_redo()` | Whether Undo and Redo have something to do. |
| `stym.song.track_color(t)` | Track `t`'s colour (1-16). |
| `stym.song.note_playing()` | The note the current track plays now, -1 when none. |
| `stym.song.scale()`, `.set_scale(scale, root)` | The grid's scale and its root (2.5), as the keyboard's Scale. |
| `stym.transport.tempo()`, `.set_tempo(bpm)` | The tempo. |
| `stym.transport.metronome()` | The metronome heard. |

#### Limits

- Only Lua's `string`, `table`, `math`, `utf8` and `coroutine` libraries and the base functions are there. There is no
  `io`, `os`, `package`, `debug`, `require`, `load`, `loadfile`, `dofile`, `pcall` or `xpcall`: a script cannot read or
  write files nor start a program, nor catch the error that stops it. `setmetatable` refuses a metatable with `__gc`.
- Each call may run 5 million instructions, and the script may hold 32 MB. Beyond that, or on any error, the script
  stops: its error shows on the desktop and in *Script* (*Error*; its menu: *Script log...*), and the JSON (map, pads, lights) goes on alone.
  Fix the file: it is read again on its own.
- The script runs with the interface, never with the audio: a slow script slows the interface, not the sound.

### 5.4 Testing a file

1. Copy a factory file with *Copy this file to my folder*, or create `Controllers/<name>/controller.json`.
2. In Settings > Controllers, give the controller's port the role Controller in PORTS, pick it under *Settings of*, then its *Brand* and *Model*:
   yours ends with `*`.
3. Save the file: STYM2149 reads it again within 2 seconds and opens the port again with it.
4. A file that does not read is listed in *Script > Script log...* with the reason (the field and the expected value). A
   script's error gives its line: `controller.lua:12: attempt to index a nil value`.
5. `print(...)` in the script writes to the same list: use it to see the messages the controller sends.

A grid can also launch whole patterns instead of clips: **Pads: patterns** in the controller's menu of the Session puts each pad on a pattern, row by row from the first of the bank shown. **Pads: drums** puts 16 pads from the bottom left on the 8 Chipdrums and the 8 Digidrums, as the Drum pads channel. The grid works with the Session window closed too.


### 5.5 Exchanging a controller

Indus, 13/12/2026. **Settings > Controllers > Files > Export controller...** (DEVELOPER frame, 1.3) writes the controller
in use into one file, `<id>.stymctl`, to send to someone: its `controller.json` (the map, the grid, the buttons, the
colours, a file made by **Learn a new grid...** or **Learn a keyboard...** included) and its script, under the name
and the author you give. It holds the patterns of the controller's port names, never your ports or their roles.
**Import controller...** in the same menu, or the file dropped on STYM2149's window, installs it in your controllers
folder and reads it at once; when a controller of the same id is there (a factory one too): **Replace** (yours then
goes before the factory one) or **Keep both** (the new one as `<id>-2`, its name followed by « (2) »).

## 6. Examples

Three complete files, to copy into `Controllers/<name>/` and change.

### 6.1 A keyboard with knobs and faders (JSON only)

```json
{
  "format": 1,
  "id": "my-keyboard",
  "name": "My keyboard",
  "vendor": "Me",
  "ports": { "in": ["My Keyboard"], "out": ["My Keyboard"] },
  "map": [
    { "key": "CC21", "id": "vol", "range": true },
    { "key": "CC22", "id": "ef", "range": true },
    { "key": "CC23", "id": "np", "range": true },
    { "key": "CC24", "id": "vibDepth", "range": true },
    { "key": "CC41", "id": "mixFad@0", "range": true },
    { "key": "CC42", "id": "mixFad@1", "range": true },
    { "key": "CC51", "id": "mixMute@0" },
    { "key": "CC52", "id": "mixMute@1" },
    { "key": "CC60", "id": "cmd:mixBankLeft" },
    { "key": "CC61", "id": "cmd:mixBankRight" },
    { "key": "CC115", "id": "cmd:playStop" },
    { "key": "CC117", "id": "cmd:record" }
  ]
}
```

The knobs move the current sound (volume, envelope frequency, noise period, vibrato depth), the two faders and mute
buttons the first two strips of the Mixer's bank, two buttons the bank, two the transport. The mute buttons are lit
by the feedback port.

### 6.2 A grid with scenes and track buttons (JSON only)

```json
{
  "format": 1,
  "id": "my-grid",
  "name": "My grid",
  "ports": { "in": ["My Grid"], "out": ["My Grid"] },
  "init": ["F0 00 11 22 01 F7"],
  "exit": ["F0 00 11 22 00 F7"],
  "grid": {
    "rows": 8, "cols": 8, "channel": 1,
    "notes": { "first": 11, "rowStep": 10 },
    "colors": { "off": 0, "clip": 13, "playing": 21, "queued": 21, "stopping": 5 },
    "trackColors": [5, 9, 8, 13, 17, 21, 29, 33, 37, 41, 45, 49, 53, 57, 11, 2],
    "pulseChannel": 3,
    "buttons": {
      "scenes": ["CC89", "CC79", "CC69", "CC59", "CC49", "CC39", "CC29", "CC19"],
      "tracks": ["CC101", "CC102", "CC103", "CC104", "CC105", "CC106", "CC107", "CC108"],
      "stop": "CC8", "mute": "CC5", "solo": "CC6", "arm": "CC1",
      "shift": "CC90", "session": "CC93", "record": "CC10"
    }
  },
  "map": [
    { "key": "CC91", "id": "cmd:sessionUp" },
    { "key": "CC92", "id": "cmd:sessionDown" },
    { "key": "CC93", "id": "cmd:sessionLeft" },
    { "key": "CC94", "id": "cmd:sessionRight" },
    { "key": "CC20", "id": "cmd:playStop" }
  ]
}
```

`init` puts the grid in its programmer mode (the bytes are the maker's), `exit` gives it back. The pads are notes 11 to
88, a row 10 higher; the velocities are the controller's palette. With `buttons`, the whole grid holds clips.

### 6.3 A surface with a display (JSON and Lua)

`controller.json`:

```json
{
  "format": 1,
  "id": "my-surface",
  "name": "My surface",
  "ports": { "in": ["My Surface"], "out": ["My Surface"] },
  "map": [
    { "key": "CC1", "id": "mixFad@0", "range": true },
    { "key": "CC2", "id": "mixFad@1", "range": true }
  ],
  "script": "controller.lua"
}
```

`controller.lua`:

```lua
-- A two-line display (a SysEx of 16 characters per line), a button that cycles pages of the knobs,
-- a LED that follows the transport.

local page = 0                      -- 0: the sound, 1: the Mixer
local shown = {}                    -- the lines last sent, to send only what changes

local function display(line, text)
  text = (text .. string.rep(" ", 16)):sub(1, 16)
  if shown[line] == text then return end
  shown[line] = text
  local bytes = {0xF0, 0x00, 0x11, 0x22, 0x10, line}
  for i = 1, #text do bytes[#bytes + 1] = text:byte(i) & 0x7F end
  bytes[#bytes + 1] = 0xF7
  stym.send_sysex(bytes)
end

local function refresh()
  if page == 0 then
    display(0, "Sound  track " .. (stym.song.track() + 1))
    display(1, string.format("Vol %3d%%", math.floor(stym.get("vol") * 100 + 0.5)))
  else
    display(0, "Mixer")
    display(1, string.format("Fader %3d%%", math.floor(stym.mixer.volume(stym.song.track()) * 100 + 0.5)))
  end
end

function init()
  refresh()
end

function on_midi(m)
  if m.kind == "cc" and m.number == 20 and m.value > 0 then   -- the page button
    page = 1 - page
    refresh()
    return true
  end
  if m.kind == "cc" and m.number == 21 then                   -- the knob: by page
    local v = m.value / 127
    if page == 0 then stym.set("vol", v)
    else stym.mixer.set_volume(stym.song.track(), v) end
    refresh()
    return true
  end
  return false                                                -- the JSON's map takes the rest
end

function on_state()
  stym.send(0xB0, 30, stym.transport.playing() and 127 or 0)  -- the Play LED
  refresh()
end

function exit()
  display(0, "")
  display(1, "")
  stym.send(0xB0, 30, 0)
end
```

The display and LED messages are those of an imaginary surface: take your controller's from its maker's MIDI
implementation.

## 7. Appendices

### A. Ids of controls and commands

Every control's id shows in the MIDI map's Control column once learned, and in its tooltip during MIDI learn. The
ones used most:

| Id | Control |
|---|---|
| `vol`, `ef`, `np`, `chLevel` | the current sound: volume, envelope frequency, noise period, level |
| `vibDepth`, `vibRate`, `glide`, `atkNoise` | vibrato depth and rate, glide, noise attack |
| `mixFad<t>`, `mixPan<t>`, `mixSend<t>` | track t's fader, pan, send (t from 0) |
| `mixMute<t>`, `mixSolo<t>`, `mixMono<t>` | its Mute, Solo, Mono buttons |
| `mixFadR<t>`, `mixMuteR<t>`, `mixSoloR<t>` | the right side of a stereo track |
| `mixMaster`, `mixMaster2`, `mixMasterPan` | the Masters |
| `mixFad@<n>` (and every `mix...@<n>`) | strip n of the Mixer's bank of 8 |
| `knob@<n>` | knob n (0-7) of the knobs' page |
| `lfoRate`, `lfoDepth`, `lfo2Rate`, `lfo2Depth` | the LFOs of the Modulation window |
| `mixTrk@<n>` | strip n's track button: mute, solo, arm or select by the mode |
| `mixArm@<n>`, `mixSel@<n>` | strip n's track made current, lit when it is |
| `menu:<title>/<entry>` | a menu entry, by its menu's number (0 Fuji, 1 File, 2 Edit...) and its label |

| Command | What it does |
|---|---|
| `cmd:playStop`, `cmd:stop`, `cmd:record` | the transport |
| `cmd:nextPattern`, `cmd:prevPattern` | the pattern edited, in its bank |
| `cmd:nextTrack`, `cmd:prevTrack` | the focused track |
| `cmd:undo`, `cmd:redo`, `cmd:panic` | undo, redo, all notes off |
| `cmd:save`, `cmd:nextProject`, `cmd:prevProject` | save the project (as ^S), the next or previous project open |
| `cmd:sessionLeft`, `cmd:sessionRight`, `cmd:sessionUp`, `cmd:sessionDown` | the grid's arrows (frame, steps, entries, octave) |
| `cmd:mixBankLeft`, `cmd:mixBankRight` | the Mixer's bank, by 8 |
| `cmd:mixModeMute`, `cmd:mixModeSolo`, `cmd:mixModeArm`, `cmd:mixModeSelect` | the mode of `mixTrk@n`, lit while chosen |
| `cmd:knobPage`, `cmd:knobPagePrev` | the knobs' page, next or previous; from a controller, its own page |
| `cmd:noteRepeat`, `cmd:noteRepeatRate` | the note repeat on or off, its next rate |
| `cmd:modeTracker`, `cmd:modePianoRoll`, `cmd:modeDrums`, `cmd:modeSession`, `cmd:modeSequencer` | the window in front and the grid with it, lit in its mode: the Fire's STEP, NOTE, DRUM, PERFORM |
| `cmd:songMode`, `cmd:instruments` | the Song mode, the Instruments window |
| `cmd:modeKeys`, `cmd:mixerWindow` | the keyboard on the grid whatever the window in front (Live's Note mode; again, or Session: the window's grid), the Mixer window |
| `cmd:emptyPattern`, `cmd:clonePattern` | a new empty pattern, the pattern cloned into the first empty one |
| `cmd:nextInstrument`, `cmd:prevInstrument` | the next or previous instrument of the bank loaded into the current track |
| `cmd:modeChords` | the chords' keyboard on the grid (Live's Chord mode; again, or Session: the window's grid) |
| `cmd:fixedLength`, `cmd:fixedLengthNext` | the fixed length of recorded clips on or off, the next length (with Shift, `cmd:fixedLength` sends the second) |
| `cmd:cursor...`, `cmd:stepRecord`, `cmd:capture`, `cmd:nextWindow`, `cmd:prevWindow`, `cmd:metronome`, `cmd:loop`, `cmd:tapTempo`, `cmd:tempoUp`, `cmd:tempoDown`, `cmd:quantize`, `cmd:duplicate` | the edition (2.8) |

### B. Grid colours

A grid without `rgb` is lit by velocities: those of `colors` (off, clip, playing, queued, stopping) and, with
`trackColors`, one per track colour, in this order: Red, Orange, Amber, Yellow, Lime, Green, Teal, Cyan, Sky, Blue,
Indigo, Violet, Magenta, Pink, Brown, Grey. The factory files use the makers' palettes:

| Controller | Clip | Playing | Waiting | Stopping | Off |
|---|---|---|---|---|---|
| Launchpad MK2, Pro, X, Mini MK3, Pro MK3; Push 1; APC mini mk2; APC40 mkII | 13 yellow | 21 green | 21 green, blinking | 5 red, blinking | 0 |
| Launchpad, S, Mini MK1/MK2 | 63 amber | 60 green | 60 green, blinking | 15 red, blinking | 12 |
| APC mini | 5 yellow | 1 green | 1 green, blinking | 3 red, blinking | 0 |
| Push 2 / 3 | 17 | 18 | 18, blinking | 19, blinking | 0 (palette set at the opening) |

On an RGB controller (`rgb`), a clip shows its track's colour at full, a playing clip pulses at the tempo: full at
the beat, 75, 50, 25, 0 % in the middle of the beat, then 25, 50, 75 %; a waiting clip blinks green, a
stopping one red; a clip recording pulses from red at the beat to its colour in the middle, one
waiting to record is red. Buttons: white at their `dim` velocity when not active,
their colour when active. A file changes these colours with `rgbColors`.
