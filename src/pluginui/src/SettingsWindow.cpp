// STYM2149 — pluginui: Settings window (sound engine, MIDI and interface settings)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "pluginui/SettingsWindow.h"
#include "pluginui/Shortcuts.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <numeric>
#include <tuple>

#include "gemui/Alert.h"
#include "plugincore/Mapping.h"
#include "plugincore/Parameters.h"
#include "plugincore/SteMemory.h"
#include "pluginui/DeskSize.h"
#include "pluginui/Widgets.h"
#include "ymengine/Pitch.h"
#include "ymseq/Tables.h"

namespace stym::pluginui {

using gemui::Button;
using gemui::MenuItem;
using gemui::Rect;
using plugin::Global;

namespace {

constexpr double kPad = 8;        // padding of the content (px)
constexpr double kGap = 8;        // between a label and its button
constexpr double kRowGap = 6;     // between two rows
constexpr double kFrameInset = 6; // from a frame's sides to its rows
constexpr double kTop = 26;       // from a frame's top to its first row (the legend's line, then the rule)
constexpr double kBottom = 10;    // from the last row to the frame's bottom rule
constexpr double kColGap = 12;    // between the two columns
constexpr double kFrameGap = 8;   // between two frames of a column
constexpr double kButtonsTop = 12;  // from the frames' bottom to Cancel and OK
constexpr double kButtonsGap = 14;  // between Cancel and OK, as in the alert boxes

constexpr std::array<const char*, 4> kLayoutNames = {"Auto (detect)", "QWERTY", "AZERTY", "QWERTZ"};
constexpr std::array<const char*, 4> kLayoutIds = {"auto", "qwerty", "azerty", "qwertz"};
constexpr std::array<const char*, 2> kNoteLangs = {"English (C D E)", "Latin (Do Re Mi)"};

// A row: its id (tests, rectOf), its label (English, translated when drawn) and its tooltip.
struct RowSpec {
    std::string_view id, label;
    const char* tip;
};
// One per row of SettingsWindow::Row, in its order.
// The tooltip of the rows of the Keys tab.
constexpr const char* kKeyTip =
    "The letter of its Ctrl shortcut. The letter of another shortcut swaps the two; those kept for copy, paste, undo, "
    "quit and the Tracker are greyed";
// The tooltip of the rows of the PORTS frame.
constexpr const char* kWinTip =
    "The controller dedicated to this window: it works on it whichever window is in front, and a pad or a button of "
    "it brings the window in front\nAny controller: every controller not dedicated to a window follows the window in front\n"
    "None: no controller on this window";
constexpr const char* kPortTip =
    "What this MIDI port does: Keyboard plays the instrument and the MIDI map, Controller opens it with its file "
    "(several at once, each with its map, lights and script), Mackie surface takes it for the Mixer, Off leaves it "
    "unread";
constexpr std::array<RowSpec, 131> kSpecs = {{
    {"setComputer", "Computer", nullptr},  // the tooltip of the Computer button of the SYSTEM frame
    {"setRam", "RAM",
     "RAM of the Atari: the Digidrum and DMA samples share it in 3 ch, once per chip in Multi-PSG (an Atari each)\n"
     "Those past it are silent and crossed out. 16 to 64 ch have no limit"},
    {"setClock", "Chip clock",
     "Chip clock: the frequency that drives the YM, and so its pitch. Custom, typed in MHz, plays in 16 to 64 ch only"},
    {"setA4", "Tuning A4",
     "Tuning: the frequency of A4, from which every note is tuned (350 to 480 Hz, 440 by default)\n"
     "The chip plays the nearest period it can: at 2 MHz, an A4 at 440 Hz plays 440.14 Hz"},
    {"setChain", "Output chain",
     "Output chain: Raw, the chip alone, no filter; ST, the filter of the Atari ST board; STE, the STE board, its 16 kHz "
     "low-pass, bass and treble\nIn Authentic 3ch and Multi-PSG, that of each PSG's machine; in 16 to 64 ch and the "
     "Player, Raw or the machine's"},
    {"setResampling", "Resampling",
     "Resampling: how the chip's rate is brought to the host's. Box and Retro fall back to Sinc above clk/8"},
    {"setBass", "STE bass", "STE bass: -12 to +12 dB, with the STE output chain"},
    {"setTreble", "STE treble", "STE treble: -12 to +12 dB, with the STE output chain"},
    {"setGlide", "STE glide", "STE glide: a change of the STE bass or treble while the sound plays moves over this time; Off: at once, as on the STE"},
    {"setSoftClip", "Soft clip", "Soft clip: at the very end of the output, linear up to -1 dBFS, rounds off only what goes beyond instead of a hard clip"},
    // Hatari's model of the mix (Indus, 15/11/2026 20:57), a preference of the user.
    {"setYmMixing", "YM mixing",
     "YM mixing: how the three voices of the YM add up into its output\n"
     "Measured: the table measured by Paulo Simoes on an Atari ST, by default\n"
     "Model: the circuit model of David Savinkoff, as in Hatari, three resistances into the 1 kilohm of the board\n"
     "Every project, the Player and the WAV exports; not the registers written"},
    {"setTimer", "Timer", "Timer: the timer effects on the steps of the Atari MFP 68901, or Free, continuous"},
    {"setVbl", "VBL frequency",
     "VBL frequency: the replay tick, which paces the Chip ADSR, the Modulation tables, the Ticks timing and the "
     "register exports. Custom: a rate typed, from 1 to 1000 Hz"},
    {"setQuantize", "Quantize to VBL",
     "Quantize to VBL: notes and steps start on the replay frames, as an Atari replay routine plays them"},
    // Slots of the project (Indus, 04/11/2026 02:04-02:06).
    {"setInsSlots", "Instruments",
     "Instruments: the slots of the project's Instruments window, 127 by default, up to 255; never fewer than the last "
     "one used, and an import that brings more adds them\nA MIDI Program Change reaches instruments 1 to 127 only "
     "(Program Change 0 gives the track its own sound back); those above 127 are chosen in the Instruments window or "
     "the INS row"},
    {"setDigiSlots", "Digidrums",
     "Digidrums: the sample slots of the Digidrums window, 127 by default, up to 255; never fewer than the last one "
     "used, and an import that brings more adds them"},
    {"setDmaSlots", "DMA samples",
     "DMA samples: the sample slots of the DMA window, 127 by default, up to 255; never fewer than the last one used, "
     "and an import that brings more adds them"},
    // The Clock of the SYSTEM frame (Indus, 29/10/2026 19:46), its tooltip with it.
    {"setMidiClock", "Clock", "Clock source: internal tempo, or follow an incoming MIDI clock"},
    {"setRouting", "MIDI routing",
     "MIDI routing: Omni, the focused track; Layer, every enabled track; Per channel, channel n plays track n"},
    {"setVelocity", "Velocity", "Velocity: Accent (a gain in 16 to 64 ch, the 4-bit volume in 3 ch), Vol 4-bit or Off"},
    {"setVelocityCurve", "Velocity curve",
     "Velocity curve: how the force of a key becomes its velocity. Linear, as played; Soft, the light touches louder\n"
     "Hard, more force for the loud notes; S-curve, the middle steeper and both ends flatter"},
    {"setBendTarget", "Bend",
     "Pitch bend: what it drives. Pitch, the note; Volume, the 4-bit volume (up towards 15, down towards 0)\n"
     "Envelope, the envelope frequency by the bend's semitones, the note unchanged (Sync Buzzer, Env sources)"},
    {"setBend", "Bend range", "Pitch bend range, in semitones"},
    {"setWheelTarget", "Wheel",
     "Modulation wheel: what it drives, from nothing at the bottom to all of it at the top. Vibrato; Volume, up to 15\n"
     "Envelope, up to an octave higher (Sync Buzzer, Env sources); LFO, the depth of the track's LFO; or Off"},
    {"setWheel", "Wheel depth", "Vibrato of the wheel, the aftertouch and the MPE slide at their top, in cents"},
    {"setAftertouch", "Aftertouch",
     "Aftertouch: what the pressure of the keys drives (of the channel or of each note), with the wheel's choices"},
    {"setAftertouchCurve", "Aftertouch curve",
     "Aftertouch curve: how key pressure becomes its amount. Linear, as pressed; Soft, light pressure counts more\n"
     "Hard, more pressure for the top; S-curve, the middle steeper and both ends flatter"},
    {"setMpe", "MPE",
     "MPE: channel 1 plays as usual, channels 2 to 16 one note each, with its own bend, pressure and slide\n"
     "The notes go to the focused track (or Layer); 16 to 64 ch only"},
    {"setMpeBend", "MPE bend range", "MPE: pitch bend range of each note, in semitones (48 is the MPE default)"},
    {"setMpeSlide", "MPE slide (CC74)",
     "MPE slide (CC74) of each note: Volume, from 0 at the bottom to 15 at the top (64 leaves it)\n"
     "Envelope, an octave either way (Sync Buzzer, Env sources); Vibrato, from the middle up to the Wheel depth\n"
     "Pitch, the Bend range either way, in semitones"},
    {"setDrumPads", "Drum pads",
     "Drum pads: the MIDI channel of the pads (10 by default, as pads send in drum mode). Notes 36 to 43 play the\n"
     "Chipdrum sounds 1 to 8, notes 44 to 51 the Digidrum samples 1 to 8; Off: the channel plays as the others"},
    {"setPixels", "Pixels",
     "Pixels: Sharp puts each pixel on whole screen pixels; Smooth draws the letters and icons with anti-aliasing"},
    {"setRenderer", "Renderer", "Renderer: how the window reaches the screen, Software, Direct2D (Windows) or OpenGL"},
    {"setNoteNames", "Note names", "Note names: English (C D E) or Latin (Do Re Mi)"},
    {"setTrackerLines", "Lines", "Line numbers of the Tracker: decimal or hexadecimal"},
    {"setTrackerFont", "Font", "Font of the Tracker's lines: Normal (8x16) or 8x8, twice as many lines"},
    {"setTrackerVu", "Tracker", "A small VU meter under each track's button of the Tracker"},
    {"setSessionVu", "Session", "A VU meter under each track's volume slider in the Session"},
    {"setSeqVu", "Sequencer", "A VU meter at the right of each track's name in the Sequencer window"},
    // Indus, 23/11/2026.
    {"setMixerVu", "Mixer output",
     "Mixer output: under the strips, Out L and Out R as bars or as needle VU meters, or none (the Master's meters alone)"},
    // Indus, 24/11/2026.
    {"setMixerStrips", "Mixer strips",
     "Mixer strips: the width of the Mixer's strips and of their faders and meters (Narrow: the original ones)"},
    {"setTrackerLevel", "Tracker", "A volume slider (the Mixer's fader) under each track's button of the Tracker"},
    {"setSessionLevel", "Session", "A volume slider (the Mixer's fader) in each track's Level row of the Session"},
    {"setSeqLevel", "Sequencer", "A volume slider (the Mixer's fader) under each track's name in the Sequencer window"},
    {"setTrackerOrder", "Order list", "The Song's entries at the left of the Tracker's lines, the one played lit; a click jumps to it"},
    {"setTrackerAuto", "AUTO columns", "After each track's columns in the Tracker, the values of its automation curves in the Song entry shown"},
    // The Piano Roll's order column (Indus, 04/12/2026 04:31-04:33).
    {"setSeqOrder", "Order list",
     "The Song's entries or the Session's scenes at the left of the Piano Roll's notes (its title picks which)"},
    {"setTrackerSamples", "Sample columns", "Always shows the Tracker's Digidrum and DMA columns: without it, they are hidden while no sample of their kind is loaded"},
    {"setLayout", "Keyboard layout", "Layout of the computer keyboard; Auto follows the system's"},
    {"setMidiLines", "MIDI monitor",
     "MIDI monitor: how many of the last messages received it keeps, to scroll back\n"
     "Custom: a number of lines typed, from 1 to 100000"},
    // The marks of the controls learned by MIDI (Indus, 18/11/2026 13:23 and 13:36).
    {"setMidiMarks", "MIDI marks",
     "MIDI marks: a thin green frame (dotted in monochrome) around each control learned by MIDI, outside MIDI learn too"},
    // The count-in before a recording (Indus, 18/11/2026 14:09).
    {"setCountIn", "Count-in",
     "Count-in: Rec armed while stopped plays 1 or 2 bars of metronome beats before the playback and the recording "
     "start (internal clock)"},
    // The automatic saves of the standalone application (Indus, 18/11/2026 14:09).
    {"setAutosave", "Autosave",
     "Autosave: the project saved every few minutes while it changes (standalone application); after a crash, the "
     "next start offers to load it"},
    {"setInfoDemo", "Information demo",
     "Information demo: the animation of the Fuji > Information box; Off shows its icon instead"},
    // The meter of the Compressor in MASTER FX and TRACK FX (Indus, 04/11/2026 02:19).
    {"setReduction", "Reduction meter",
     "Reduction meter: how the Compressor of MASTER FX and TRACK FX shows its gain reduction, a bar or the needle of a "
     "VU meter\nA click on the meter switches it too"},
    {"setLook", "Color mode",
     "Color mode: Monochrome, the black and white GEM of the ST on the black and white desktop of its high resolution\n"
     "Color: the grey GEM of the Falcon's TOS 4 on its cyan desktop"},
    {"setDeskColumns", "Desktop columns",
     "Width of the desktop in columns of icons, 160 px each (in brackets); the window widens with it"},
    {"setDeskRows", "Desktop rows",
     "Height of the desktop in rows of icons, 96 px each (in brackets, the menu bar included); the window grows "
     "taller with it"},
    {"setUiLanguage", "Interface language", "Language of the menus, buttons, labels and window titles"},
    {"setTips", "Tooltips", "Tooltips: show these help boxes, or not"},
    {"setLanguage", "Tooltip language", "Language of the tooltips"},
    // The line played in monochrome (Indus, 02/12/2026 11:30), in the TRACKER frame.
    {"setTrackerPlayLine", "Position line",
     "Position line: how the Tracker shows the line played in monochrome, white between two black rules (Framed) or "
     "white on black (Inverse); green in Color"},
    {"setDuration", "Duration", "Duration: the lengths of the playlist, as minutes and seconds (m:ss) or seconds (ss)"},
    {"setDefaultLength", "Default length",
     "Default length: how long the playlist plays a title whose length is not known (an SNDH without TIME) before the "
     "next one, without Loop; Off: until it is stopped"},
    // Normalize's target (Indus, 18/12/2026 16:34): named, in dB of loudness.
    // Named by their use (Indus, 23/12/2026 10:55).
    {"setLoudness", "Loudness target",
     "Loudness target: the level to which Normalize > Loudness brings each title, and the export's Audio (in dB of "
     "loudness, LUFS)\nBroadcast -23 dB: as radio and television\nPodcast -16 dB: the default\nStreaming -14 dB: as "
     "Spotify and YouTube\nLoud -11 dB: a loud master"},
    // Normalize > Peak's target (Indus, 23/12/2026 10:57-11:00): a peak level, as a studio mixer's headroom, or
    // above full scale as a mixer driven into the red.
    {"setPeakTarget", "Peak target",
     "Peak target: the level to which Normalize > Peak brings each title's loudest sample, at most +12 dB\n0 dB: full "
     "scale\n-1 dB: the default\n-3 dB, -6 dB: headroom, as on a studio mixer's channel\n+3 dB, +6 dB: into the red, "
     "the peaks above 0 dB clipped unless the Volume is lowered; the playback only, never an export"},
    {"setStTable", "ST table",
     "ST table: the volumes through which the YM plays a module (MOD, XM, S3M, OKT) on the ST, its channels mixed in "
     "software\n"
     "Computed: STYM2149's own, 256 levels evenly spaced in the chip's measured mix\n"
     "WizzCat: the Replay ST of Delta Force (1991), 1024 levels\n"
     "Terence: the soundtrack routine of PRISM (1991), the 256 levels of DST 2, 15754 times a second, the channels "
     "added\n"
     "DNT Crew: the table of STREPLAY, 256 levels\n"
     "Hextracker: its ST Replay mode (Paulo Simoes, 2013), 1024 finer levels\n"
     "Except Terence's, 16384 times a second at the main volume of WizzCat's replay. A new table plays the module "
     "again from its start"},
    {"setSpeaker", "Speaker",
     "Speaker: what the Player plays heard as through an Atari monitor's speaker, never in its exports\n"
     "Direct: the sound as it comes out of the computer\n"
     "12\" monitor: SC1224, SM124, SM125, a small speaker, few basses, the amplifier saturating early\n"
     "14\" monitor: SC1425, SC1435, SM144, SM146, SM147, a larger speaker, more basses and treble\n"
     "In mono, as the monitor has one speaker; the louder the volume, the more it saturates. Estimated, not "
     "measured"},
    {"setVblReplay", "VBL frequency",
     "VBL frequency: the VBL of the ST at which the Player plays what an Atari plays at the VBL, a YM dump at 50, 60 "
     "or 70 Hz, an SNDH called at the VBL, a project at 50, 59.96 or 71.2 Hz; faster or slower, as its routine would on "
     "that machine, never in its exports\n"
     "50 Hz (PAL), 59.96 Hz (NTSC), 71.2 Hz (Monochrome)\n"
     "A tune on a timer (an SNDH on timer A to D, a project at 100 or 200 Hz or Custom) keeps its rate"},
    // Always on top (Indus, 25/12/2026 10:27), as Options > Always on top; a check box (On/Off), in Mini only.
    {"setOnTop", "Always on top",
     "Always on top: in the Mini view, the window kept over the other windows (standalone application), as "
     "Options > Always on top in Mini"},
    // History's size (Indus, 25/12/2026 16:22-16:58), with Custom as the MIDI monitor's.
    {"setHistory", "History size",
     "History size: how many of the last titles played File > Playlist > History keeps\n"
     "Custom: a number of titles typed, from 1 to 2000"},
    // One machine per chip of Multi-PSG (Indus, 08/11/2026 14:23-14:25).
    // Named Multi-PSG, always shown, greyed at Off outside Multi-PSG (Indus, 09/11/2026 03:22).
    {"setMachine", "Multi-PSG",
     "Multi-PSG: the PSG whose Computer, Chip clock, Output chain and STE bass and treble the rows below set\n"
     "Each PSG of Multi-PSG is an Atari of its own; the focused track's PSG by default"},
    // The tune's table of notes, under Tuning A4 (Indus, 03/12/2026).
    {"setNoteTable", "Note table",
     "Note table: Imported plays the table of note periods of the imported tune's replay routine; Equal plays equal "
     "temperament from Tuning A4, the table kept with the project\n"
     "With Imported, Tuning A4 tunes only the pitches between two semitones"},
    // The cadence of the replay, under VBL frequency (Indus, 03/12/2026).
    {"setFramesPlayed", "Frames played",
     "Frames played: All frames, or n of m: the replay plays n of every m VBL frames and waits during the others, as "
     "some Atari replay routines do (13 of 16: three frames of every 16 wait)\n"
     "The rows, the Chip ADSR and the Modulation tables wait; the chip, the timers and the samples sound on. The "
     "tempo of the Ticks timing follows"},
    // The VOL row of the 4-bit voices (Indus, 03/12/2026 21:22-21:23).
    {"setStepVolume", "Step volume",
     "Step volume: what the VOL row does to the 4-bit volume of the YM voices\n"
     "Subtracted: VOL 15 leaves the sound as it is, each step below takes a step off every frame, down to 0, as the "
     "Atari replay routines do; a quiet note ends sooner\n"
     "Scaled: VOL lowers the whole sound in decibels, its tail kept\n"
     "Authentic 3ch and Multi-PSG; not the drum tracks nor the DMA\n"
     "A track can have its own: right click on VOL in the Piano Roll, or on the track's name in the Tracker"},
    // A hit and a note on the same channel and line (Indus, 09/12/2026 04:12).
    {"setDigiPriority", "Digidrum priority",
     "Digidrum priority: what plays when a hit of the Digidrum track and a note of the track of its channel fall on "
     "the same line\nDigidrum: the hit takes the channel\nNote: the hit is left out, the note plays\n"
     "Authentic 3ch and Multi-PSG; the Replay BIN and the SNDH play it alike"},
    // Heard on the move (Indus, 06/12/2026 19:32-19:34), also the Audition button of the Tracker.
    // The Controllers tab (Indus, 12/12/2026 20:46-21:01): from the Session's menu and Options.
    // Several controllers, each set on its own (Indus, 26/12/2026 13:38).
    {"setCtrlPort", "Settings of",
     "The controller whose settings the rows below show and change, among the ports given the role Controller in "
     "PORTS"},
    // The file in two parts, its brand then its model (Indus, 17/12/2026 21:47).
    {"setCtrlBrand", "Brand",
     "The controller's brand: Automatic, the file whose ports match; None, no file"},
    {"setCtrlFile", "Model", "The controller's model among the files of its brand; your files are marked *"},
    // How far the file was tried on the device (Indus, 13/12/2026 14:29); its menu the details.
    {"setCtrlStatus", "Status",
     "How far the controller's file was tried on the device: Tested, Partly tested, To test, or From the "
     "documentation (written from the maker's guide, not tried)\nNothing is guaranteed: STYM2149 is free software "
     "without any warranty"},
    {"setCtrlScript", "Script", "The state of the file's script; its menu shows its log and the files that do not read"},
    {"setCtrlRows", "Rows", "Rows of a grid whose file does not give them"},
    {"setCtrlCols", "Columns", "Columns of a grid whose file does not give them"},
    {"setCtrlNote", "First note", "Note of the bottom left pad of a grid whose file does not give it"},
    {"setCtrlScenes", "Last column: scenes", "The last column of pads launches the scenes"},
    {"setCtrlNav", "Top row: navigation", "Its first 6 pads: bank -, bank +, tracks -, tracks +, stop all, arrangement"},
    {"setCtrlTest", "Check",
     "Every pad and button lit for 2 seconds, a track colour a column; the grid checked pad by pad (a report to send); "
     "a new grid learnt (a file written)"},
    // Indus, 12/12/2026 22:36 (lot 2): the controllers on in a host while the plugin's window is closed.
    {"setCtrlClosed", "Window closed: on",
     "In a host, the controllers keep running while the plugin's window is closed: their pads, maps, lights and "
     "scripts, the Mackie surface\nThe application keeps them while it runs"},
    // Indus, 13/12/2026 00:25 (lot 4): the grid's keyboard in a scale, note repeat, two identical
    // grids as one.
    {"setCtrlScale", "Scale",
     "The scale of the grid's keyboard: Chromatic, a semitone a pad; a scale, only its notes, a degree a pad and three "
     "a row up; the root lit\nIts menu also chooses the root"},
    {"setCtrlRepeat", "Note repeat",
     "The pads of the keyboard and the drums held play again at this rate, on the tempo\nNote repeat in the MIDI map "
     "switches it on and off"},
    {"setCtrlJoin", "Two grids: one",
     "Two controllers of the same file as one wide grid: the second's frame right of the first's, moving with it"},
    // The pads turned a quarter, per controller (Indus, 20/12/2026 17:05-17:16).
    {"setCtrlSession", "Session",
     "The Session on the pads: As the window, turned with the window's Layout; Vertical, a column a track and a row a "
     "pattern; Horizontal, a row a track and a column a pattern, the arrows and the scene buttons turned with them"},
    {"setCtrlTracker", "Tracker",
     "The Tracker's lines on the pads: Vertical, a column a track and the lines going down, as in the window; "
     "Horizontal, a row a track and the lines going right"},
    // What only the writers and the testers of controller files need, hidden until asked for (Indus, 26/12/2026
    // 13:38-13:50).
    {"setCtrlDev", "Developer options",
     "Shows the rows for those who write or test controller files: the file's status, its script and log, the files, "
     "the checks pad by pad"},
    {"setCtrlFiles", "Files",
     "Reload the controller files, open their folder, copy the factory file in use to your folder, export or import a "
     "controller"},
    // A setting of the users, in PORTS rather than the developers' Files (review, N1).
    {"setCtrlProject", "From the project",
     "The ports' roles and the file of each port saved with the project, given back to them at its opening"},
    {"setCtrlSurface", "Mackie surface", "The Mixer on a Mackie Control surface: Automatic finds it by its port's name"},
    {"setCtrlSurfaceXt", "Mackie extender",
     "A Mackie Control extender (XT): its 8 strips the tracks after the surface's; Automatic finds it by its port's "
     "name"},
    {"setCtrlFeedback", "LED feedback",
     "The MIDI output the values of the MIDI map go back to (LEDs, rings, motorised faders): its Back boxes"},
    {"setLaunchKeys", "Launch keys", "The keys of a keyboard that launch the patterns and pick the banks"},
    {"setLaunchFrom", "From", "The C the white keys start from"},
    // Indus, 12/12/2026 23:06 (lot 3, P10): what the knobs "knob@n" of the controllers' maps turn.
    {"setKnobPage", "Knobs",
     "What the 8 knobs of the controllers turn: the sound, its envelope, the volumes or pans of the Mixer's bank, the "
     "Track FX, the modulation\nKnobs: next page and previous page in the MIDI map step it"},
    // The PORTS frame: a row per MIDI port, its name as label.
    {"setPort1", "Port 1", kPortTip},
    {"setPort2", "Port 2", kPortTip},
    {"setPort3", "Port 3", kPortTip},
    {"setPort4", "Port 4", kPortTip},
    {"setPort5", "Port 5", kPortTip},
    {"setPort6", "Port 6", kPortTip},
    {"setPort7", "Port 7", kPortTip},
    {"setPort8", "Port 8", kPortTip},
    // The WINDOWS frame (Indus, 16/12/2026 11:11): a controller of its own for each window.
    {"setWinMain", "Main window", kWinTip},
    {"setWinSession", "Session", kWinTip},
    {"setWinTracker", "Tracker", kWinTip},
    {"setWinSequencer", "Sequencer", kWinTip},
    {"setWinPianoRoll", "Piano Roll", kWinTip},
    {"setWinMixer", "Mixer", kWinTip},
    // The letters of the Ctrl shortcuts (Indus, 18/11/2026, point 4), in the order of Shortcut.
    {"setKeyPianoRoll", "Piano Roll", kKeyTip},
    {"setKeyTracker", "Tracker", kKeyTip},
    {"setKeySequencer", "Sequencer", kKeyTip},
    {"setKeySession", "Session", kKeyTip},
    {"setKeySong", "Song", kKeyTip},
    {"setKeyArpeggiator", "Arpeggiator", kKeyTip},
    {"setKeyMixer", "Mixer", kKeyTip},
    {"setKeyModulation", "Modulation", kKeyTip},
    {"setKeyPatches", "Patches", kKeyTip},
    {"setKeyDrumKit", "Drum kit", kKeyTip},
    {"setKeyInstruments", "Instruments", kKeyTip},
    {"setKeyMasterFx", "Master FX", kKeyTip},
    {"setKeyTrackFx", "Track FX", kKeyTip},
    {"setKeySampleEditor", "Sample editor", kKeyTip},
    {"setKeyNew", "New", kKeyTip},
}};

constexpr const char* kSteWhy = "STE only: set Computer to STE";
constexpr const char* kOnTopWhy = "The host's window: its own settings keep it on top or not";
constexpr const char* kSteTuneWhy = "The tune loaded plays the STE DMA sound";
// the board filters follow the Output chain, locked on the machine in the Authentic modes and the Player.
constexpr const char* kSteChainWhy = "STE output chain only: set Output chain to STE";
constexpr const char* kChainLockedWhy =
    "Output chain: in Authentic 3ch and Multi-PSG, that of each PSG's machine, ST or STE (set Computer)";
constexpr const char* kChainPlayerSteWhy = "ST only: set Computer to ST";
// the Soft clip in 16 to 64 ch only.
constexpr const char* kSoftClipWhy =
    "Soft clip: 16 to 64 ch only. Authentic 3ch and Multi-PSG play as a real ST or STE, without one";
constexpr const char* kMachineWhy = "Multi-PSG: Multi-PSG modes only (Voices), each PSG an Atari of its own";
constexpr const char* kNoteTableWhy =
    "Note table: this project has no table of notes; an imported SNDH or SC68 brings its replay routine's";
constexpr const char* kFramesPlayedWhy =
    "Frames played: Ticks timing only (the resolution menu of the Piano Roll)";
constexpr const char* kStepVolumeWhy = "Step volume: Authentic 3ch and Multi-PSG only (VOL is a gain in 16 to 64 ch)";
constexpr const char* kDigiPriorityWhy = "Digidrum priority: Authentic 3ch and Multi-PSG only (a hit has its own voice in 16 to 64 ch)";
constexpr const char* kStWhy = "ST only: on the STE, the DMA plays a module (set Computer to ST)";
constexpr const char* kRamWhy = "RAM: Authentic 3ch and Multi-PSG only (no limit in 16 to 64 ch)";
constexpr const char* kRendererWhy = "Renderer: Windows only";
constexpr const char* kCompactWhy = "The compact Player view has no desktop: switch Compact off";
constexpr const char* kCompactSynthWhy = "The compact view has no desktop: switch Options > Compact view off";
constexpr const char* kMpeModeWhy = "MPE: 16 to 64 ch only";
constexpr const char* kMpeOffWhy = "MPE: set MPE to On";
constexpr const char* kDrumPadsWhy = "Drum pads: off with MPE, whose notes use every channel";
constexpr const char* kTrackerSamplesWhy =
    "Authentic 3ch and Multi-PSG only: in 16 to 64 channels a track's sampler is its generator, its column always shown";
constexpr const char* kVelocityOffWhy = "Velocity curve: set Velocity to Accent or Vol 4-bit";
constexpr const char* kAftertouchOffWhy = "Aftertouch curve: set Aftertouch to one of its targets";
// Bend ranges of the MPE notes offered: small ones, then the octaves up to the 96 semitones of the
// parameter; 48 is the MPE default.
constexpr std::array kMpeBends = {1, 2, 3, 4, 5, 7, 12, 24, 36, 48, 60, 72, 84, 96};
constexpr const char* kFolderTip = "Open the folder of the language files, to add a translation or change one";
constexpr const char* kCancelTip = "Cancel: put back the settings changed since the window opened, then close it";
constexpr const char* kOkTip = "OK: keep the settings and close the window";

// A menu entry with only a label; the caller sets pick, disabled and why.
MenuItem entry(std::string label) {
    MenuItem m;
    m.label = std::move(label);
    return m;
}

}  // namespace

// ------------------------------------------------------------------------------------------- construction

SettingsWindow::SettingsWindow(SettingsOwner& main) : m_(main) {
    static_assert(kSpecs.size() == size_t(kRows));
    build();
    wire();
    place({double(kX), double(kY), 400, 300});  // provisional size: layout() sets the real one at the first refresh
}

// Every row's label and button are made once and stay; the tab plan only shows or hides them (layout).
void SettingsWindow::build() {
    setTitle("SETTINGS");
    for (gemui::GroupBox& f : tabFs_) {
        f.setVisible(false);
        add(f);
    }
    for (size_t i = 0; i < tabBtns_.size(); ++i) {
        tabBtns_[i].setVisible(false);
        tabBtns_[i].setRadioLook(true);  // TOS 4's radio buttons, in the 8x16 font of the labels
        tabBtns_[i].setPx(16);
        tabBtns_[i].onClick = [this, i] { showTab(int(i)); };
        add(tabBtns_[i]);
    }
    for (int r = 0; r < kRows; ++r) {
        labs_[size_t(r)].setText(std::string(kSpecs[size_t(r)].label));
        add(labs_[size_t(r)]);
        if (r == kA4) continue;
        if (kSpecs[size_t(r)].tip) btns_[size_t(r)].setTip(kSpecs[size_t(r)].tip);
        add(btns_[size_t(r)]);
    }
    // Tuning A4 in Hz with two decimals ("440.00 Hz"), its input mask one 9 per digit, its unit shown while it is
    // typed too (Indus, 25/10/2026 21:50).
    a4v_.setMinChars(9);
    a4v_.setMask("999.99 Hz");
    a4v_.setTip(kSpecs[kA4].tip);
    add(a4v_);
    add(clockState_);
    folder_.setTip(kFolderTip);
    add(folder_);
    cancel_.setTip(kCancelTip);
    ok_.setTip(kOkTip);
    ok_.setExit(true);  // closes the box: GEM's EXIT border
    add(cancel_);
    add(ok_);
}

void SettingsWindow::wire() {
    // Closed by Cancel, the close box or Escape: the settings changed in the window put back.
    onClose = [this] {
        if (!keep_) putBack();
        keep_ = false;
        saved_ = {};
        m_.settingsClosed();
        m_.syncWindowButtons();
    };
    for (int r = 0; r < kRows; ++r) {
        if (r == kA4) continue;
        btns_[size_t(r)].setPopup(true);  // a GEM pop-up button, with its shadow
        btns_[size_t(r)].onClick = [this, r] {
            // The languages of the files read again at each opening, as the Options menu did.
            if (r == kLanguage || r == kUiLanguage) {
                m_.scanTipLanguages();
                m_.applyTipLanguage();
            }
            int checked = -1;
            std::vector<MenuItem> list = notedItems(r, checked);
            // An On/Off row is a check box (Indus, 18/11/2026 04:42): a click picks the other state.
            if (onOffRow(list)) {
                const bool on = checked >= 0 && list[size_t(checked)].label == "On";
                const size_t other = (list[0].label == "On") == on ? 1 : 0;
                if (list[other].pick && !list[other].disabled) list[other].pick();
                refresh();
                return;
            }
            m_.popup(btns_[size_t(r)], std::move(list), checked);
        };
    }
    a4v_.onCommit = [this](const std::string& t) {
        const auto v = parseA4(t);
        if (v) {
            remember(kA4);
            m_.set(Global::A4Hz, float(*v));
        }
        return v.has_value();
    };
    folder_.onClick = [this] { m_.openLanguagesFolder(); };
    cancel_.onClick = [this] { cancel(); };
    ok_.onClick = [this] { ok(); };
}

// ------------------------------------------------------------------------------------------- Cancel and OK

void SettingsWindow::ok() {
    keep_ = true;
    close();
}

void SettingsWindow::cancel() {
    if (!changed()) {
        close();
        return;
    }
    // Changes to lose: asked first, as File > New and Quit do (Indus, 26/10/2026 03:51); Cancel, the default
    // button of the box, keeps the window open with the changes.
    gemui::Alert::Spec spec;
    spec.icon = gemui::AlertIcon::Question;
    spec.lines = {{"Discard the changes?"}, {"The settings changed in this window will be lost."}};
    spec.confirmButtons();
    gemui::Alert::open(m_.playerDesk(), std::move(spec), [this](int button, const std::string&) {
        if (button == gemui::Alert::kConfirmOk) close();
    });
}

// Only the rows noted (remember) can differ: those the window never changed keep the value they had.
bool SettingsWindow::changed() const {
    for (int r = 0; r < kRows; ++r)
        if (differs(r)) return true;
    return false;
}

// Compares a noted row with its value now: its host parameters, then the state or preference it lives in.
bool SettingsWindow::differs(int row) const {
    if (!saved_[size_t(row)]) return false;
    const Saved& s = *saved_[size_t(row)];
    for (const auto& [index, value] : s.params)
        if (m_.values()[size_t(index)] != value) return true;
    if (keyRow(row)) return m_.host_.preference(keyPref(row), keyDefault(row)) != s.text;
    if (ctrlRow(row)) return m_.controllerSaved(kSpecs[size_t(row)].id) != s.text;
    switch (row) {
    case kComputer: return m_.playerComputer() >= 0 && std::to_string(m_.playerComputer()) != s.text;
    case kQuantize: return m_.extras().global.quantizeVbl != s.flag;
    case kNoteTable: return m_.extras().global.noteTable.equal != s.flag;
    case kFramesPlayed: return SettingsOwner::framesText(m_.extras().global) != s.text;
    case kStepVolume: return m_.extras().global.volSubtract != s.flag;
    case kDigiPriority: return m_.extras().global.digiNoteFirst != s.flag;
    case kRam: return std::to_string(m_.extras().steRam) != s.text;
    case kInsSlots:
    case kDigiSlots:
    case kDmaSlots: return std::to_string(m_.extras().slotCounts[size_t(row - kInsSlots)]) != s.text;
    case kPixels: return m_.host_.preference("pixels", "smooth") != s.text;
    case kRenderer: return m_.host_.preference("renderer", "software") != s.text;
    case kNoteNames: return m_.host_.preference("noteNames", "0") != s.text;
    case kTrackerLines: return m_.host_.preference("trackerLines", "dec") != s.text;
    case kTrackerFont: return m_.host_.preference("trackerFont", "normal") != s.text;
    case kTrackerPlayLine: return m_.host_.preference("trackerPlayLine", "framed") != s.text;
    case kTrackerVu: return m_.host_.preference("trackerVu", "0") != s.text;
    case kSessionVu: return m_.host_.preference("sessionVu", "1") != s.text;
    case kSeqVu: return m_.host_.preference("seqVu", "1") != s.text;
    case kMixerVu: return m_.host_.preference("mixerOutput", "bar") != s.text;
    case kMixerStrips: return m_.host_.preference("mixerStrips", "medium") != s.text;
    case kTrackerLevel: return m_.host_.preference("trackerLevel", "0") != s.text;
    case kSessionLevel: return m_.host_.preference("sessionLevel", "1") != s.text;
    case kSeqLevel: return m_.host_.preference("seqLevel", "1") != s.text;
    case kTrackerOrder: return m_.host_.preference("trackerOrder", "1") != s.text;
    case kSeqOrder: return m_.host_.preference("seqOrder", "1") != s.text;
    case kTrackerSamples: return m_.host_.preference("trackerSamples", "0") != s.text;
    case kTrackerAuto: return m_.host_.preference("trackerAuto", "1") != s.text;
    case kLayout: return m_.host_.preference("kbdLayout", "auto") != s.text;
    case kMidiLines: return std::to_string(m_.midiLines()) != s.text;
    case kMidiMarks: return m_.host_.preference("midiMarks", "0") != s.text;
    case kCountIn: return m_.host_.preference("countIn", "0") != s.text;
    case kAutosave: return m_.host_.preference("autosave", "5") != s.text;
    case kInfoDemo: return m_.host_.preference("infoDemo", "1") != s.text;
    case kReduction: return m_.host_.preference("reductionMeter", "bar") != s.text;
    case kLook: return m_.host_.preference("look", kColorModeDefault) != s.text;
    case kDeskColumns: return std::to_string(DeskSize::preferredColumns(m_.host_)) != s.text;
    case kDeskRows: return std::to_string(DeskSize::preferredRows(m_.host_)) != s.text;
    case kTips: return m_.playerDesk().tooltips() != s.flag;
    case kUiLanguage: return m_.uiLanguage() != s.text;
    case kLanguage: return m_.tipLanguage() != s.text;
    case kDuration: return m_.host_.preference("playerDuration", "m:ss") != s.text;
    case kDefaultLength: return m_.host_.preference("playerDefaultLength", "0") != s.text;
    case kLoudness: return m_.host_.preference("playerLoudness", "-16") != s.text;
    case kPeakTarget: return m_.host_.preference("playerPeakTarget", "-1") != s.text;
    case kStTable: return m_.host_.preference("playerStTable", kStTableIds[0]) != s.text;
    case kYmMixing: return m_.host_.preference("ymMixing", "measured") != s.text;
    case kSpeaker: return m_.host_.preference("playerSpeaker", "direct") != s.text;
    case kVblReplay: return m_.host_.preference("playerVblReplay", "0") != s.text;
    case kOnTop: return m_.host_.preference("playerOnTop", "0") != s.text;
    case kHistory: return m_.host_.preference("playerHistorySize", "50") != s.text;
    default: return false;
    }
}

// Enter is Cancel, the default button, only for the frontmost window, while A4 is not typed and no menu is open.
bool SettingsWindow::dialogKey(const gemui::KeyEvent& e) {
    if (e.key != gemui::Key::Enter || !isOpen() || a4v_.editing() || m_.playerDesk().hasPopups()) return false;
    if (!parent() || gemui::FloatWindow::topmost(*parent()) != this) return false;
    cancel();
    return true;
}

// Outside Multi-PSG, ste(); in Multi-PSG, whether the machine the window sets (machine()) is an STE.
bool SettingsOwner::machineSte() const noexcept {
    if (machines() <= 1) return ste();
    return ymengine::chipIsSte(plugin::voiceMode(values()), plugin::steMachine(values()), machine());
}

// 0 Raw, 1 ST, 2 STE: the Player's own chain in the Player view, otherwise that of the machine set.
int SettingsOwner::chainPlayed() const noexcept {
    if (player()) return plugin::playerOutputChain(values());
    return plugin::outputChainOf(values(), machines() > 1 ? machine() : 0);
}

// Each pick first notes the row's value (once per opening), so that Cancel can put it back.
// A row whose menu is just On and Off: shown as a check box.
bool SettingsWindow::onOffRow(const std::vector<MenuItem>& list) noexcept {
    if (list.size() != 2) return false;
    const std::string& a = list[0].label;
    const std::string& b = list[1].label;
    return (a == "On" && b == "Off") || (a == "Off" && b == "On");
}

std::vector<MenuItem> SettingsWindow::notedItems(int row, int& checked) {
    std::vector<MenuItem> list = rowItems(row, checked);
    for (MenuItem& e : list)
        if (e.pick)
            e.pick = [this, row, pick = std::move(e.pick)] {
                // A port's role moves the grid or the surface too: every row of the controllers noted.
                if (ctrlRow(row))
                    for (int r = kCtrlPort; r <= kWinLast; ++r) remember(r);
                remember(row);
                pick();
            };
    return list;
}

// The value a row has before its first change in the window: kept until the window closes.
void SettingsWindow::remember(int row) {
    if (row < 0 || row >= kRows || saved_[size_t(row)]) return;
    Saved s;
    auto param = [this, &s](Global g) {
        const int i = plugin::paramIndex(g);
        s.params.emplace_back(i, m_.values()[size_t(i)]);
    };
    // A setting of the machines: that of every machine, whichever the window sets meanwhile.
    auto machines = [&](plugin::MachineField f) {
        for (int k = 0; k < ymengine::kMaxChips; ++k) param(plugin::machineParam(k, f));
    };
    if (keyRow(row)) {  // the letter of a shortcut
        s.text = m_.host_.preference(keyPref(row), keyDefault(row));
        saved_[size_t(row)] = std::move(s);
        return;
    }
    if (ctrlRow(row)) {  // a controller's port, file, size...
        s.text = m_.controllerSaved(kSpecs[size_t(row)].id);
        saved_[size_t(row)] = std::move(s);
        return;
    }
    switch (row) {
    case kComputer:  // the Player view's own, else the machines'
        if (m_.playerComputer() >= 0) s.text = std::to_string(m_.playerComputer());
        else machines(plugin::MachineField::Computer);
        break;
    case kRam: s.text = std::to_string(m_.extras().steRam); break;
    case kInsSlots:
    case kDigiSlots:
    case kDmaSlots: s.text = std::to_string(m_.extras().slotCounts[size_t(row - kInsSlots)]); break;
    case kClock:  // the frequency of the Custom clock first, so that putting it back plays it at once
        param(Global::ChipClockHz);
        machines(plugin::MachineField::Clock);
        break;
    case kA4: param(Global::A4Hz); break;
    case kChain: machines(plugin::MachineField::Chain); break;
    case kResampling: param(Global::Resampling); break;
    case kBass: machines(plugin::MachineField::Bass); break;
    case kTreble: machines(plugin::MachineField::Treble); break;
    case kGlide: param(Global::SteGlide); break;
    case kSoftClip: param(Global::SoftClip); break;
    case kTimer: param(Global::Timer); break;
    case kVbl:  // the rate of the Custom VBL first, as for the clock
        param(Global::VblHz);
        param(Global::VblRate);
        break;
    case kQuantize: s.flag = m_.extras().global.quantizeVbl; break;
    case kNoteTable: s.flag = m_.extras().global.noteTable.equal; break;
    case kFramesPlayed: s.text = SettingsOwner::framesText(m_.extras().global); break;
    case kStepVolume: s.flag = m_.extras().global.volSubtract; break;
    case kDigiPriority: s.flag = m_.extras().global.digiNoteFirst; break;
    case kMidiClock: param(Global::ArpClock); break;
    case kRouting: param(Global::MidiRouting); break;
    case kVelocity: param(Global::Velocity); break;
    case kVelocityCurve: param(Global::VelocityCurve); break;
    case kBendTarget: param(Global::BendTarget); break;
    case kBend: param(Global::BendRange); break;
    case kWheelTarget: param(Global::WheelTarget); break;
    case kWheel: param(Global::WheelDepth); break;
    case kAftertouch: param(Global::Aftertouch); break;
    case kAftertouchCurve: param(Global::AftertouchCurve); break;
    case kMpe: param(Global::Mpe); break;
    case kMpeBend: param(Global::MpeBendRange); break;
    case kMpeSlide: param(Global::MpeSlide); break;
    case kDrumPads: param(Global::DrumPads); break;
    case kPixels: s.text = m_.host_.preference("pixels", "smooth"); break;
    case kRenderer: s.text = m_.host_.preference("renderer", "software"); break;
    case kNoteNames: s.text = m_.host_.preference("noteNames", "0"); break;
    case kTrackerLines: s.text = m_.host_.preference("trackerLines", "dec"); break;
    case kTrackerFont: s.text = m_.host_.preference("trackerFont", "normal"); break;
    case kTrackerPlayLine: s.text = m_.host_.preference("trackerPlayLine", "framed"); break;
    case kTrackerVu: s.text = m_.host_.preference("trackerVu", "0"); break;
    case kSessionVu: s.text = m_.host_.preference("sessionVu", "1"); break;
    case kSeqVu: s.text = m_.host_.preference("seqVu", "1"); break;
    case kMixerVu: s.text = m_.host_.preference("mixerOutput", "bar"); break;
    case kMixerStrips: s.text = m_.host_.preference("mixerStrips", "medium"); break;
    case kTrackerLevel: s.text = m_.host_.preference("trackerLevel", "0"); break;
    case kSessionLevel: s.text = m_.host_.preference("sessionLevel", "1"); break;
    case kSeqLevel: s.text = m_.host_.preference("seqLevel", "1"); break;
    case kTrackerOrder: s.text = m_.host_.preference("trackerOrder", "1"); break;
    case kSeqOrder: s.text = m_.host_.preference("seqOrder", "1"); break;
    case kTrackerSamples: s.text = m_.host_.preference("trackerSamples", "0"); break;
    case kTrackerAuto: s.text = m_.host_.preference("trackerAuto", "1"); break;
    case kLayout: s.text = m_.host_.preference("kbdLayout", "auto"); break;
    case kMidiLines: s.text = std::to_string(m_.midiLines()); break;
    case kMidiMarks: s.text = m_.host_.preference("midiMarks", "0"); break;
    case kCountIn: s.text = m_.host_.preference("countIn", "0"); break;
    case kAutosave: s.text = m_.host_.preference("autosave", "5"); break;
    case kInfoDemo: s.text = m_.host_.preference("infoDemo", "1"); break;
    case kReduction: s.text = m_.host_.preference("reductionMeter", "bar"); break;
    case kLook: s.text = m_.host_.preference("look", kColorModeDefault); break;
    case kDeskColumns: s.text = std::to_string(DeskSize::preferredColumns(m_.host_)); break;
    case kDeskRows: s.text = std::to_string(DeskSize::preferredRows(m_.host_)); break;
    case kTips: s.flag = m_.playerDesk().tooltips(); break;
    case kUiLanguage: s.text = m_.uiLanguage(); break;
    case kLanguage: s.text = m_.tipLanguage(); break;
    case kDuration: s.text = m_.host_.preference("playerDuration", "m:ss"); break;
    case kDefaultLength: s.text = m_.host_.preference("playerDefaultLength", "0"); break;
    case kLoudness: s.text = m_.host_.preference("playerLoudness", "-16"); break;
    case kPeakTarget: s.text = m_.host_.preference("playerPeakTarget", "-1"); break;
    case kStTable: s.text = m_.host_.preference("playerStTable", kStTableIds[0]); break;
    case kYmMixing: s.text = m_.host_.preference("ymMixing", "measured"); break;
    case kSpeaker: s.text = m_.host_.preference("playerSpeaker", "direct"); break;
    case kVblReplay: s.text = m_.host_.preference("playerVblReplay", "0"); break;
    case kOnTop: s.text = m_.host_.preference("playerOnTop", "0"); break;
    case kHistory: s.text = m_.host_.preference("playerHistorySize", "50"); break;
    default: return;
    }
    saved_[size_t(row)] = std::move(s);
}

// The rows kept as preferences, and their keys (Cancel puts them back; a Preset carries them).
const std::array<std::pair<int, const char*>, 37>& SettingsWindow::prefRows() {
    static constexpr std::array<std::pair<int, const char*>, 37> kPrefs = {{{kPixels, "pixels"},
                                                                          {kRenderer, "renderer"},
                                                                          {kNoteNames, "noteNames"},
                                                                          {kTrackerLines, "trackerLines"},
                                                                          {kTrackerFont, "trackerFont"},
                                                                          {kTrackerPlayLine, "trackerPlayLine"},
                                                                          {kTrackerVu, "trackerVu"},
                                                                          {kSessionVu, "sessionVu"},
                                                                          {kSeqVu, "seqVu"},
                                                                          {kMixerVu, "mixerOutput"},
                                                                          {kMixerStrips, "mixerStrips"},
                                                                          {kTrackerLevel, "trackerLevel"},
                                                                          {kSessionLevel, "sessionLevel"},
                                                                          {kSeqLevel, "seqLevel"},
                                                                          {kTrackerOrder, "trackerOrder"},
                                                                          {kSeqOrder, "seqOrder"},
                                                                          {kTrackerSamples, "trackerSamples"},
                                                                          {kTrackerAuto, "trackerAuto"},
                                                                          {kLayout, "kbdLayout"},
                                                                          {kMidiLines, "midiLines"},
                                                                          {kMidiMarks, "midiMarks"},
                                                                          {kCountIn, "countIn"},
                                                                          {kAutosave, "autosave"},
                                                                          {kInfoDemo, "infoDemo"},
                                                                          {kReduction, "reductionMeter"},
                                                                          {kLook, "look"},
                                                                          {kDeskColumns, "desktopColumns"},
                                                                          {kDeskRows, "desktopRows"},
                                                                          {kDuration, "playerDuration"},
                                                                          {kDefaultLength, "playerDefaultLength"},
                                                                          {kLoudness, "playerLoudness"},
                                                                          {kPeakTarget, "playerPeakTarget"},
                                                                          {kSpeaker, "playerSpeaker"},
                                                                          {kVblReplay, "playerVblReplay"},
                                                                          {kOnTop, "playerOnTop"},
                                                                          {kHistory, "playerHistorySize"},
                                                                          {kYmMixing, "ymMixing"}}};
    static_assert([] {  // every entry written: a size larger than the list leaves a null key (review 23/11/2026, B12)
        for (const auto& [row, key] : kPrefs)
            if (!key) return false;
        return true;
    }());
    return kPrefs;
}

// The preferences a Preset file carries (Indus, 26/11/2026 10:07): the rows of Settings kept as preferences,
// the ST table of the Player view and the keyboard shortcuts. Not the languages nor the tooltips: they belong to the
// person, not to the sound (PROPOSED).
std::vector<std::string> SettingsWindow::presetKeys() {
    std::vector<std::string> out;
    for (const auto& [row, key] : prefRows()) out.emplace_back(key);
    out.emplace_back("playerStTable");
    for (const ShortcutSpec& sp : shortcutSpecs()) out.push_back("key." + std::string(sp.id));
    return out;
}

// Cancel: every row noted gets its value at the opening back, each the way its menu would set it (host parameters,
// the non-parameter state, the preferences, the tooltips and the languages).
void SettingsWindow::putBack() {
    const auto& kPrefs = prefRows();
    for (int r = 0; r < kRows; ++r) {
        if (!saved_[size_t(r)]) continue;
        const Saved& s = *saved_[size_t(r)];
        if (r == kComputer && m_.playerComputer() >= 0) {  // the Player view's own
            m_.setPlayerComputer(std::atoi(s.text.c_str()));
            continue;
        }
        if (r == kComputer) {  // as its menu does it: the notes cut, the focus brought back to a track left
            for (int k = 0; k < int(s.params.size()); ++k)
                if (m_.values()[size_t(s.params[size_t(k)].first)] != s.params[size_t(k)].second)
                    m_.setMachineComputer(k, int(std::lround(s.params[size_t(k)].second)));
            continue;
        }
        if (ctrlRow(r)) {  // the port opened again, the file, the layout... as their menus set them
            if (m_.controllerRowOfOne(kSpecs[size_t(r)].id)) continue;  // after the ports' roles, below
            if (m_.controllerSaved(kSpecs[size_t(r)].id) != s.text) m_.controllerRestore(kSpecs[size_t(r)].id, s.text);
            continue;
        }
        if (r == kStTable) {  // as its menu does it: the module played again
            if (m_.host_.preference("playerStTable", kStTableIds[0]) == s.text) continue;
            m_.host_.setPreference("playerStTable", s.text);
            m_.replayModule();
            continue;
        }
        for (const auto& [index, value] : s.params)
            if (m_.values()[size_t(index)] != value) m_.set(index, value);
        if (r == kQuantize && m_.extras().global.quantizeVbl != s.flag) {
            m_.host_.editExtras([on = s.flag](plugin::NonParamState& st) { st.global.quantizeVbl = on; });
            m_.pullExtras();
        }
        if (r == kNoteTable && m_.extras().global.noteTable.equal != s.flag) {
            m_.host_.editExtras([on = s.flag](plugin::NonParamState& st) { st.global.noteTable.equal = on; });
            m_.pullExtras();
        }
        if (r == kStepVolume && m_.extras().global.volSubtract != s.flag) {
            m_.host_.editExtras([on = s.flag](plugin::NonParamState& st) { st.global.volSubtract = on; });
            m_.pullExtras();
        }
        if (r == kDigiPriority && m_.extras().global.digiNoteFirst != s.flag) {
            m_.host_.editExtras([on = s.flag](plugin::NonParamState& st) { st.global.digiNoteFirst = on; });
            m_.pullExtras();
        }
        if (r == kFramesPlayed && SettingsOwner::framesText(m_.extras().global) != s.text) {
            m_.host_.editExtras([t = s.text](plugin::NonParamState& st) { SettingsOwner::framesFromText(t, st.global); });
            m_.pullExtras();
        }
        if (r >= kInsSlots && r <= kDmaSlots &&
            std::to_string(m_.extras().slotCounts[size_t(r - kInsSlots)]) != s.text) {
            m_.host_.editExtras([k = size_t(r - kInsSlots), n = uint16_t(std::stoi(s.text))](plugin::NonParamState& st) {
                st.slotCounts[k] = n;
            });
            m_.pullExtras();
        }
        if (r == kRam && std::to_string(m_.extras().steRam) != s.text) {
            m_.host_.editExtras([ram = uint8_t(std::stoi(s.text))](plugin::NonParamState& st) { st.steRam = ram; });
            m_.pullExtras();
        }
        for (const auto& [row, key] : kPrefs)
            if (r == row) m_.host_.setPreference(key, s.text);
        if (keyRow(r)) m_.host_.setPreference(keyPref(r), s.text);
        if (r == kTips) {
            m_.playerDesk().setTooltips(s.flag);
            m_.host_.setPreference("tooltips", s.flag ? "1" : "0");
        }
        if (r == kLanguage && m_.tipLanguage() != s.text) m_.setTipLanguage(s.text);
        if (r == kUiLanguage && m_.uiLanguage() != s.text) m_.setUiLanguage(s.text);
    }
    // Each controller's own rows, once the ports have their roles back (review).
    for (int r = 0; r < kRows; ++r)
        if (saved_[size_t(r)] && ctrlRow(r) && m_.controllerRowOfOne(kSpecs[size_t(r)].id) &&
            m_.controllerSaved(kSpecs[size_t(r)].id) != saved_[size_t(r)]->text)
            m_.controllerRestore(kSpecs[size_t(r)].id, saved_[size_t(r)]->text);
    m_.refresh();  // the note names, the keyboard layout
}

// ------------------------------------------------------------------------------------------- settings

std::string SettingsWindow::keyPref(int row) {
    return "key." + std::string(shortcutSpecs()[size_t(row - kKey0)].id);
}

// History size > Custom..., as the MIDI monitor's lines: nothing typed changes nothing, out of range
// is clamped.
void SettingsWindow::customHistory() {
    gemui::Alert::Spec spec;
    spec.lines = {{"Titles History keeps"},
                  {"(" + std::to_string(kHistoryMin) + " to " + std::to_string(kHistoryMax) + "):"}};
    spec.promptButtons();
    spec.inputText = std::to_string(historySize(m_.host_));
    spec.inputChars = 10;
    spec.inputMax = 6;
    gemui::Alert::open(m_.playerDesk(), std::move(spec), [this](int button, const std::string& text) {
        if (button != gemui::Alert::kPromptOk) return;
        std::string digits;
        for (const char c : text)
            if (c >= '0' && c <= '9') digits += c;
            else if (c != ' ') return;
        if (digits.empty()) return;
        const long long n = digits.size() > 6 ? kHistoryMax : std::stoll(digits);
        m_.host_.setPreference("playerHistorySize", std::to_string(std::clamp<long long>(n, kHistoryMin, kHistoryMax)));
        refresh();
    });
}

std::string SettingsWindow::keyDefault(int row) { return std::string(1, shortcutSpecs()[size_t(row - kKey0)].key); }

std::vector<std::string_view> SettingsWindow::menuIds() {
    std::vector<std::string_view> out;
    for (int r = 0; r < kRows; ++r)
        if (r != kA4 && r != kDuration && r != kDefaultLength && r != kLoudness && r != kPeakTarget && r != kStTable && r != kSpeaker && r != kVblReplay && r != kOnTop && r != kHistory &&
            r != kMachine && r != kCtrlProject && (r < kPort0 || r > kWinLast))  // the ports' and windows' rows come and go with the ports, From the project with them
            out.push_back(kSpecs[size_t(r)].id);
    return out;
}

// The rows of the old SOUND ENGINE frame for the view (shownIds); the tabs place them.
std::vector<int> SettingsWindow::engineRows() const {
    if (m_.player())
        return {kComputer, kChain, kYmMixing, kResampling, kBass, kTreble, kGlide, kSoftClip};
    std::vector<int> rows = {kComputer, kRam,     kClock,     kA4,       kNoteTable, kChain,     kResampling, kBass,    kTreble, kGlide,
                             kSoftClip, kYmMixing, kTimer, kVbl,     kFramesPlayed, kStepVolume, kDigiPriority, kQuantize, kInsSlots,  kDigiSlots,  kDmaSlots};
    rows.insert(rows.begin(), kMachine);  // always, greyed at Off outside Multi-PSG
    return rows;
}

std::vector<int> SettingsWindow::uiRows() const {
    // Note names back in the Player view, for the notes of VOICES (Indus, 05/11/2026 13:37,);
    // Desktop columns and rows, greyed in the compact view (Indus, 05/11/2026 16:42).
    if (m_.player())
        return {kPixels, kRenderer, kNoteNames, kInfoDemo, kLook, kDeskColumns, kDeskRows, kUiLanguage, kTips,
                kLanguage};
    return {kPixels, kRenderer, kNoteNames, kTrackerLines, kTrackerFont, kTrackerVu, kSessionVu, kSeqVu, kMixerVu, kMixerStrips, kTrackerOrder,
            kTrackerAuto, kSeqOrder, kTrackerSamples, kTrackerPlayLine, kLayout, kTrackerLevel, kSessionLevel, kSeqLevel, kMidiLines, kCountIn, kAutosave, kInfoDemo,
            kReduction, kLook, kDeskColumns, kDeskRows, kUiLanguage, kTips, kLanguage};
}

// The instrument's ids (menuIds), or the Player view's: its engine rows, the PLAYER rows, then its interface rows.
std::vector<std::string_view> SettingsWindow::shownIds() const {
    if (!m_.player()) return menuIds();
    std::vector<std::string_view> out;
    for (int r : engineRows()) out.push_back(kSpecs[size_t(r)].id);
    out.push_back(kSpecs[kDuration].id);
    out.push_back(kSpecs[kDefaultLength].id);
    out.push_back(kSpecs[kLoudness].id);
    out.push_back(kSpecs[kPeakTarget].id);
    out.push_back(kSpecs[kStTable].id);
    out.push_back(kSpecs[kSpeaker].id);
    out.push_back(kSpecs[kVblReplay].id);
    out.push_back(kSpecs[kOnTop].id);
    out.push_back(kSpecs[kHistory].id);
    for (int r : uiRows()) out.push_back(kSpecs[size_t(r)].id);
    return out;
}

int SettingsWindow::rowOf(std::string_view id) noexcept {
    for (int r = 0; r < kRows; ++r)
        if (kSpecs[size_t(r)].id == id) return r;
    return -1;
}

std::string_view SettingsWindow::labelOf(std::string_view id) noexcept {
    const int r = rowOf(id);
    return r < 0 ? std::string_view() : kSpecs[size_t(r)].label;
}

// The menu a button's click opens (tests): the noted entries of its row; none for "setA4" or an unknown id.
std::vector<MenuItem> SettingsWindow::items(std::string_view id, int& checked) {
    checked = -1;
    const int r = rowOf(id);
    if (r < 0 || r == kA4) return {};
    return notedItems(r, checked);
}

// readDecimal takes a comma as a point; the bounds are the engine's (ymengine::kA4MinHz, kA4MaxHz).
std::optional<double> SettingsWindow::parseA4(const std::string& text) {
    size_t used = 0;
    const double raw = gemui::readDecimal(text, &used);
    if (used == 0 || !std::isfinite(raw)) return std::nullopt;
    return std::clamp(std::round(raw * 100) / 100, ymengine::kA4MinHz, ymengine::kA4MaxHz);
}

// The entries of each row's menu. Authentic 3ch: the entries an Atari ST or STE cannot play are greyed out,
// the ones the CHIP list names; STE hardware with Computer ST: the STE output chain greyed out (its bass and
// treble buttons are). A value chosen before is kept and still plays, checked, until another entry is picked.
std::vector<MenuItem> SettingsWindow::rowItems(int row, int& checked) {
    checked = -1;
    SettingsOwner& m = m_;
    if (ctrlRow(row)) {  // the window shows the new value at once
        std::vector<MenuItem> list = m.controllerItems(kSpecs[size_t(row)].id, checked);
        for (MenuItem& e : list)
            if (e.pick) e.pick = [this, pick = std::move(e.pick)] {
                    pick();
                    refresh();
                };
        return list;
    }
    const bool authentic = plugin::voiceMode(m.values()) == ymengine::VoiceMode::Authentic3;
    auto notOnAtari = [authentic](MenuItem& e, const char* why) {
        if (!authentic) return;
        e.disabled = true;
        e.why = why;
    };
    // What the project's target format cannot export, greyed out with its reason.
    const plugin::TargetFormat target = m.target();
    auto notInTarget = [](MenuItem& e, std::string why) {
        if (why.empty() || e.disabled) return;
        e.disabled = true;
        e.why = std::move(why);
    };
    // A preference: its entries, the one equal to the stored value checked; picking one stores it.
    auto preference = [this, &checked](const char* key, const char* fallback,
                                       std::initializer_list<std::pair<const char*, const char*>> values) {
        std::vector<MenuItem> out;
        const std::string now = m_.host_.preference(key, fallback);
        for (const auto& [label, value] : values) {
            if (now == value) checked = int(out.size());
            MenuItem e = entry(label);
            e.pick = [this, key, v = std::string(value)] {
                m_.host_.setPreference(key, v);
                preferenceSet();
            };
            out.push_back(std::move(e));
        }
        return out;
    };
    if (keyRow(row)) {  // the letters A to Z, those kept greyed; another shortcut's swapped with it
        ShortcutKeys keys;
        keys.load(m_.host_);
        const Shortcut me = Shortcut(row - kKey0);
        std::vector<MenuItem> out;
        for (char c = 'A'; c <= 'Z'; ++c) {
            if (c == keys.key(me)) checked = int(out.size());
            MenuItem e = entry(std::string("^") + c);
            if (shortcutReserved(c)) {
                e.disabled = true;
                e.why = "Kept for copy, paste, undo, quit or the Tracker";
            }
            const std::optional<Shortcut> other = keys.takenBy(c, me);
            e.pick = [this, row, c, other, mine = keys.key(me)] {
                if (other) {  // the other shortcut takes this one's letter (both put back by Cancel)
                    const int r = kKey0 + int(*other);
                    remember(r);
                    m_.host_.setPreference(keyPref(r), std::string(1, mine));
                }
                m_.host_.setPreference(keyPref(row), std::string(1, c));
                preferenceSet();
            };
            out.push_back(std::move(e));
        }
        return out;
    }
    switch (row) {
    case kMachine: {
        std::vector<MenuItem> out;
        if (m.machines() < 2) {  // not Multi-PSG: Off
            out.push_back(entry("Off"));
            checked = 0;
            return out;
        }
        for (int k = 0; k < m.machines(); ++k) {
            MenuItem e = entry("PSG " + std::to_string(k + 1));
            e.pick = [this, k] {
                m_.setMachine(k);
                refresh();
            };
            out.push_back(std::move(e));
        }
        checked = m.machine();
        return out;
    }
    case kComputer: {
        std::vector<MenuItem> out = m.paramItems(m.machineParam(plugin::MachineField::Computer), 1, checked);
        // The Player view's own Computer: the project's left as it is.
        if (m.playerComputer() >= 0) {
            checked = m.playerComputer();
            for (int i = 0; i < int(out.size()); ++i) {
                out[size_t(i)].marked = i == checked;
                out[size_t(i)].pick = [this, i] { m_.setPlayerComputer(i); };
            }
            if (!out.empty() && m.steTune()) {
                out[0].disabled = true;
                out[0].why = kSteTuneWhy;
            }
            return out;
        }
        for (int i = 0; i < int(out.size()); ++i) out[size_t(i)].pick = [this, i] { m_.setComputer(i); };
        // An STE more than the 64 tracks hold: twelve at most, none at 16 chips.
        const ymengine::VoiceMode mode = plugin::voiceMode(m.values());
        if (out.size() > 1 && !m.machineSte() &&
            plugin::steCount(m.values()) >= ymengine::maxSteCount(mode, plugin::steMachine(m.values()))) {
            out[1].disabled = true;
            out[1].why = "No room for another STE: its DMA track would go past track 64";
        }
        if (out.size() > 1) notInTarget(out[1], plugin::targetWhySte(target));
        // A tune of the STE's DMA sound in the Player (view): ST greyed out while it is loaded.
        if (!out.empty() && m.steTune()) {
            out[0].disabled = true;
            out[0].why = kSteTuneWhy;
        }
        return out;
    }
    // The memory of the Atari for the samples, from the Digidrums and DMA windows (Indus, 30/10/2026 02:49):
    // kept in the project (STEM chunk), one value for 3ch and 2x3ch (which counts two Ataris, twice it).
    // Changing it cannot be undone, like loading a sample; a GEM box asks first when it would silence samples.
    case kRam: {
        std::vector<MenuItem> out;
        for (size_t k = 0; k < plugin::kSteRamKb.size(); ++k) {
            const uint32_t ram = plugin::kSteRamKb[k];
            MenuItem e = entry(ram < 1024 ? std::to_string(ram) + " KB" : std::to_string(ram / 1024) + " MB");
            e.pick = [this, idx = uint8_t(k)] {
                m_.confirmMemory([idx](plugin::NonParamState& st) { st.steRam = idx; }, [this, idx] {
                    m_.host_.editExtras([idx](plugin::NonParamState& st) { st.steRam = idx; });
                    m_.pullExtras();
                });
            };
            out.push_back(std::move(e));
        }
        checked = std::min<int>(m.extras().steRam, int(plugin::kSteRamKb.size()) - 1);
        return out;
    }
    case kInsSlots:
    case kDigiSlots:
    case kDmaSlots: {
        // from 32 to 255 (instruments to 4096), those under the last slot used greyed out; the count shown, when an import took it
        // beyond the one set, among them.
        const auto kind = plugin::SlotKind(row - kInsSlots);
        const int now = plugin::slotCount(m.extras(), kind), last = plugin::lastUsedSlot(m.extras(), kind);
        std::vector<int> counts = {32, 64, 96, 127, 160, 192, 224, 255};
        if (kind == plugin::SlotKind::Instruments) counts.insert(counts.end(), {512, 1024, 2048, 4096});
        if (std::find(counts.begin(), counts.end(), now) == counts.end())
            counts.insert(std::upper_bound(counts.begin(), counts.end(), now), now);
        std::vector<MenuItem> out;
        for (const int n : counts) {
            MenuItem e = entry(std::to_string(n));
            if (n <= last) {
                e.disabled = true;
                e.why = "Slot " + std::to_string(last + 1) + " is used: clear it first";
            }
            e.pick = [this, kind, n] {
                m_.host_.editExtras([kind, n](plugin::NonParamState& st) { st.slotCounts[size_t(kind)] = uint16_t(n); });
                m_.pullExtras();
                m_.refresh();
            };
            if (n == now) checked = int(out.size());
            out.push_back(std::move(e));
        }
        return out;
    }
    case kClock: {
        std::vector<MenuItem> out = m.paramItems(m.machineParam(plugin::MachineField::Clock), 1, checked);
        // Custom clock (fourth DAW test): its frequency, typed in a prompt box, in 16 to 64 ch only.
        MenuItem& custom = out[0];
        custom.label = "Custom " + SettingsOwner::clockMHz(plugin::customClockHz(m.values())) + " MHz...";
        custom.pick = [this] { m_.customClock(); };
        // The Authentic modes (Indus, 11/11/2026 11:45): the machine plays the clock of its Computer, Atari
        // ST (PAL) or Atari STE; the others, impossible on that Atari, greyed out, the clock played checked.
        if (m.mode3()) {
            const int played = plugin::clockPlayed(m.values(), m.machines() > 1 ? m.machine() : 0);
            checked = played;
            for (int i = 0; i < int(out.size()); ++i) {
                if (i == played) continue;
                out[size_t(i)].disabled = true;
                out[size_t(i)].why = i == plugin::kClockAtariSt    ? kChainPlayerSteWhy
                                     : i == plugin::kClockAtariSte ? kSteWhy
                                     : i == plugin::kClockCustom   ? "Custom clock: 16 to 64 ch only"
                                                                   : "Authentic modes: an Atari ST or STE clock only";
            }
        }
        for (size_t i = 0; i < out.size(); ++i) notInTarget(out[i], plugin::targetWhyClock(target, int(i)));
        return out;
    }
    case kChain: {  // Raw, ST, STE: free in 16 to 64 ch, the machine's elsewhere
        std::vector<MenuItem> out = m.paramItems(m.machineParam(plugin::MachineField::Chain), 1, checked);
        if (!m.chainLocked()) {  // the Player and 16 to 64 ch: Raw, or the machine's chain (Indus, 11/11/2026 11:53)
            checked = m.chainPlayed();
            MenuItem& other = out[m.ste() ? 1 : 2];
            other.disabled = true;
            other.why = m.ste() ? kChainPlayerSteWhy : kSteWhy;
        } else {  // the Authentic modes: the machine's
            checked = m.chainPlayed();
        }
        return out;
    }
    case kResampling: return m.paramItems(Global::Resampling, 1, checked);
    case kBass:
    case kTreble: {
        std::vector<MenuItem> out = m.paramItems(
            m.machineParam(row == kBass ? plugin::MachineField::Bass : plugin::MachineField::Treble), 1, checked);
        // Flat (0 dB, the middle entry) is the only value a target without STE bass and treble keeps.
        for (size_t i = 0; i < out.size(); ++i)
            if (2 * i + 1 != out.size()) notInTarget(out[i], plugin::targetWhySteTone(target));
        return out;
    }
    case kGlide: {  // a few times, and the one a host set if it is another
        std::vector<int> times = {0, 2, 5, 10, 20, 30, 50, 75, 100};
        const int now = m.iv(Global::SteGlide);
        if (std::find(times.begin(), times.end(), now) == times.end())
            times.insert(std::upper_bound(times.begin(), times.end(), now), now);
        std::vector<MenuItem> out;
        checked = -1;
        for (const int t : times) {
            MenuItem e;
            e.label = t == 0 ? "Off" : std::to_string(t) + " ms";
            e.pick = [this, t] { m_.set(Global::SteGlide, float(t)); };
            if (t == now) checked = int(out.size());
            out.push_back(std::move(e));
        }
        return out;
    }
    case kSoftClip: return m.paramItems(Global::SoftClip, 1, checked);
    case kTimer: {
        std::vector<MenuItem> out = m.paramItems(Global::Timer, 1, checked);
        notOnAtari(out[SettingsOwner::kTimerFree], "Authentic 3ch: an Atari ST or STE times its effects with the MFP");
        notInTarget(out[SettingsOwner::kTimerFree], plugin::targetWhyTimerFree(target));
        return out;
    }
    // The replay tick, from the Options menu (Indus, 26/10/2026 04:03).
    case kVbl: {
        // Custom after the presets (Indus, 04/11/2026 03:19): any rate from 1 to 1000 Hz, typed in a prompt box.
        std::vector<MenuItem> out = m.paramItems(Global::VblRate, 1, checked);
        out[size_t(plugin::kVblCustom)].label =
            "Custom " + plugin::vblHzText(m.pv(Global::VblHz)) + " Hz...";
        out[size_t(plugin::kVblCustom)].pick = [this] { m_.customVbl(); };
        for (int i = 0; i < plugin::kVblCustom; ++i)
            notInTarget(out[size_t(i)], plugin::targetWhyVbl(target, double(plugin::kVblMilliRates[size_t(i)]) / 1000));
        return out;
    }
    case kFramesPlayed: {  // the cadence of the replay, a setting of the state
        const ymengine::GlobalParams& g = m.extras().global;
        std::vector<MenuItem> out;
        MenuItem all = entry("All frames");
        all.pick = [this] {
            m_.host_.editExtras([](plugin::NonParamState& s) { SettingsOwner::framesFromText("0", s.global); });
            m_.pullExtras();
            refresh();
        };
        out.push_back(std::move(all));
        // n of m, typed in a prompt box.
        MenuItem custom = entry(g.framesOn() ? std::to_string(g.framesPlayed) + " of " + std::to_string(g.framesOf) + " frames..."
                                             : std::string("Custom..."));
        custom.pick = [this] { m_.customFrames(); };
        out.push_back(std::move(custom));
        checked = g.framesOn() ? 1 : 0;
        return out;
    }
    case kStepVolume: {  // Subtracted or Scaled, a setting of the state
        std::vector<MenuItem> out;
        for (int i = 0; i < 2; ++i) {
            MenuItem e = entry(i ? "Scaled" : "Subtracted");
            e.pick = [this, i] {
                m_.host_.editExtras([i](plugin::NonParamState& s) { s.global.volSubtract = i == 0; });
                m_.pullExtras();
                refresh();
            };
            out.push_back(std::move(e));
        }
        checked = m.extras().global.volSubtract ? 0 : 1;
        return out;
    }
    case kDigiPriority: {  // Digidrum or Note, a setting of the project
        std::vector<MenuItem> out;
        for (int i = 0; i < 2; ++i) {
            MenuItem e = entry(i ? "Note" : "Digidrum");
            e.pick = [this, i] {
                m_.host_.editExtras([i](plugin::NonParamState& s) { s.global.digiNoteFirst = i == 1; });
                m_.pullExtras();
                refresh();
            };
            out.push_back(std::move(e));
        }
        checked = m.extras().global.digiNoteFirst ? 1 : 0;
        return out;
    }
    case kQuantize: {  // a setting of the state, without a host parameter (spec §11)
        std::vector<MenuItem> out;
        for (int i = 0; i < 2; ++i) {
            MenuItem e = entry(i ? "On" : "Off");
            e.pick = [this, i] {
                m_.host_.editExtras([i](plugin::NonParamState& s) { s.global.quantizeVbl = i != 0; });
                m_.pullExtras();
                refresh();
            };
            out.push_back(std::move(e));
        }
        checked = m.extras().global.quantizeVbl ? 1 : 0;
        return out;
    }
    case kNoteTable: {  // the tune's table of notes played, or kept and not played; a setting of the state
        std::vector<MenuItem> out;
        for (int i = 0; i < 2; ++i) {
            // ("Tune" is the TUN row's name, another word in every language)
            MenuItem e = entry(i ? "Equal" : "Imported");
            e.pick = [this, i] {
                m_.host_.editExtras([i](plugin::NonParamState& s) { s.global.noteTable.equal = i != 0; });
                m_.pullExtras();
                refresh();
            };
            out.push_back(std::move(e));
        }
        checked = m.extras().global.noteTable.on() ? 0 : 1;
        return out;
    }
    // Internal or MIDI ext, from the SYSTEM frame.
    case kMidiClock: return m.paramItems(Global::ArpClock, 1, checked);
    case kRouting: return m.paramItems(Global::MidiRouting, 1, checked);
    case kVelocity: return m.paramItems(Global::Velocity, 1, checked);
    case kVelocityCurve: return m.paramItems(Global::VelocityCurve, 1, checked);
    case kBendTarget: return m.paramItems(Global::BendTarget, 1, checked);
    case kBend: return m.paramItems(Global::BendRange, 1, checked);
    case kWheelTarget: return m.paramItems(Global::WheelTarget, 1, checked);
    case kWheel: return m.paramItems(Global::WheelDepth, 25, checked);
    case kAftertouch: return m.paramItems(Global::Aftertouch, 1, checked);
    case kAftertouchCurve: return m.paramItems(Global::AftertouchCurve, 1, checked);
    case kMpe: return m.paramItems(Global::Mpe, 1, checked);
    case kMpeBend: {  // the bend ranges of kMpeBends, and the one chosen if it is not among them
        std::vector<int> vals(kMpeBends.begin(), kMpeBends.end());
        const int now = int(std::lround(m.pv(Global::MpeBendRange)));
        if (std::find(vals.begin(), vals.end(), now) == vals.end())
            vals.insert(std::upper_bound(vals.begin(), vals.end(), now), now);
        std::vector<MenuItem> out;
        for (int v : vals) {
            if (v == now) checked = int(out.size());
            MenuItem e = entry(std::to_string(v) + " st");
            e.pick = [this, v] { m_.set(Global::MpeBendRange, float(v)); };
            out.push_back(std::move(e));
        }
        return out;
    }
    case kMpeSlide: return m.paramItems(Global::MpeSlide, 1, checked);
    case kDrumPads: return m.paramItems(Global::DrumPads, 1, checked);
    // Pixels of the plugin's window at a size that is not a whole multiple of the desktop (tenth DAW test, item 123):
    // Sharp puts each pixel on whole screen pixels, Smooth (default again, eleventh DAW test, item 130)
    // draws the letters and icons with anti-aliasing, as a browser shows the prototype.
    case kPixels: return preference("pixels", "smooth", {{"Sharp", "sharp"}, {"Smooth", "smooth"}});
    // How the window reaches the screen: JUCE's software renderer by default, Direct2D on Windows, OpenGL
    // where the build has it. The desktop is drawn into an image by the CPU either way; the software renderer
    // and OpenGL send only what changes. Greyed out without a choice (its button).
    case kRenderer: {
        const bool d2d = m_.host_.rendererOffers("direct2d"), gl = m_.host_.rendererOffers("opengl");
        if (d2d && gl)
            return preference("renderer", "software",
                              {{"Software", "software"}, {"Direct2D", "direct2d"}, {"OpenGL", "opengl"}});
        if (d2d) return preference("renderer", "software", {{"Software", "software"}, {"Direct2D", "direct2d"}});
        if (gl) return preference("renderer", "software", {{"Software", "software"}, {"OpenGL", "opengl"}});
        return preference("renderer", "software", {{"Software", "software"}});
    }
    case kNoteNames: return preference("noteNames", "0", {{kNoteLangs[0], "0"}, {kNoteLangs[1], "1"}});
    // Line numbers of the Tracker, from the Options menu into this window like the other preferences.
    case kTrackerLines: return preference("trackerLines", "dec", {{"Decimal", "dec"}, {"Hexadecimal", "hex"}});
    // The font of the Tracker's lines (Indus, 12/11/2026 04:23).
    case kTrackerFont: return preference("trackerFont", "normal", {{"Normal", "normal"}, {"Small", "8x8"}});
    // The line played in monochrome: Framed by default.
    case kTrackerPlayLine: return preference("trackerPlayLine", "framed", {{"Framed", "framed"}, {"Inverse", "inverse"}});
    // The Tracker's VU meters (Indus, 15/11/2026 18:18): an option, off by default.
    case kTrackerVu: return preference("trackerVu", "0", {{"Off", "0"}, {"On", "1"}});
    // The Session's and the Sequencer window's VU meters (Indus, 22/11/2026 05:49): options, on by default.
    case kSessionVu: return preference("sessionVu", "1", {{"Off", "0"}, {"On", "1"}});
    case kSeqVu: return preference("seqVu", "1", {{"Off", "0"}, {"On", "1"}});
    case kMixerVu: return preference("mixerOutput", "bar", {{"Bar", "bar"}, {"Needle", "needle"}, {"None", "none"}});
    // The Mixer's strips (Indus, 24/11/2026 03:25): the original widths, A or B.
    case kMixerStrips:
        return preference("mixerStrips", "medium", {{"Narrow", "narrow"}, {"Medium", "medium"}, {"Wide", "wide"}});
    // Their volume sliders (Indus, 22/11/2026 08:21): the Tracker's off by default as its meters, the
    // others on.
    case kTrackerLevel: return preference("trackerLevel", "0", {{"Off", "0"}, {"On", "1"}});
    case kSessionLevel: return preference("sessionLevel", "1", {{"Off", "0"}, {"On", "1"}});
    case kSeqLevel: return preference("seqLevel", "1", {{"Off", "0"}, {"On", "1"}});
    case kTrackerOrder: return preference("trackerOrder", "1", {{"Off", "0"}, {"On", "1"}});
    case kSeqOrder: return preference("seqOrder", "1", {{"Off", "0"}, {"On", "1"}});
    case kTrackerSamples: return preference("trackerSamples", "0", {{"Off", "0"}, {"On", "1"}});
    // The marks of the controls learned by MIDI: off by default, as the Marks box of the MIDI map.
    case kMidiMarks: return preference("midiMarks", "0", {{"Off", "0"}, {"On", "1"}});
    // The count-in before a recording: none by default.
    case kCountIn: return preference("countIn", "0", {{"Off", "0"}, {"1 bar", "1"}, {"2 bars", "2"}});
    // The automatic saves: every 5 minutes by default.
    case kAutosave:
        return preference("autosave", "5",
                          {{"Off", "0"}, {"1 minute", "1"}, {"2 minutes", "2"}, {"5 minutes", "5"}, {"10 minutes", "10"}});
    // The AUTO columns of the Tracker: On by default.
    case kTrackerAuto: return preference("trackerAuto", "1", {{"Off", "0"}, {"On", "1"}});
    // The demo of the Information box, from the Options menu into this window, On by default (Indus,
    // 29/10/2026 10:54).
    case kInfoDemo: return preference("infoDemo", "1", {{"On", "1"}, {"Off", "0"}});
    case kReduction: return preference("reductionMeter", "bar", {{"Bar", "bar"}, {"Needle", "needle"}});
    // The mix of the three voices (Indus, 15/11/2026 20:57): the engines prepared again (StymEditor).
    case kYmMixing: return preference("ymMixing", "measured", {{"Measured", "measured"}, {"Model", "model"}});
    // The lengths of the Player view's playlist (Indus, 05/11/2026 02:32), read again at its next tick.
    case kDuration: return preference("playerDuration", "m:ss", {{"m:ss", "m:ss"}, {"ss", "ss"}});
    // The length given to a title whose length is not known (Indus, 16/11/2026 22:59), read at the Player's
    // next tick.
    case kDefaultLength:
        return preference("playerDefaultLength", "0",
                          {{"Off", "0"}, {"1:00", "60"}, {"2:00", "120"}, {"3:00", "180"}, {"4:00", "240"},
                           {"5:00", "300"}, {"10:00", "600"}});
    // Normalize's target, read at the Player's next tick.
    case kLoudness:
        return preference("playerLoudness", "-16",
                          {{"Broadcast -23 dB", "-23"}, {"Podcast -16 dB", "-16"}, {"Streaming -14 dB", "-14"},
                           {"Loud -11 dB", "-11"}});  // named by their use
    // Normalize > Peak's target, read at the Player's next tick.
    case kPeakTarget:
        return preference("playerPeakTarget", "-1",
                          {{"+6 dB", "6"}, {"+3 dB", "3"}, {"0 dB", "0"}, {"-1 dB", "-1"}, {"-3 dB", "-3"}, {"-6 dB", "-6"}});
    // The speaker of an Atari monitor (Indus, 06/11/2026 03:13-03:33), read again at the Player's next tick.
    case kSpeaker:
        return preference("playerSpeaker", "direct",
                          {{"Direct", "direct"}, {"12\" monitor", "12"}, {"14\" monitor", "14"}});
    // The VBL of the ST for what plays at the VBL (Indus, 06/11/2026 03:47-03:55), read at the Player's next
    // tick.
    case kVblReplay:
        return preference("playerVblReplay", "0",
                          {{"50 Hz (PAL)", "0"}, {"59.96 Hz (NTSC)", "1"}, {"71.2 Hz (Monochrome)", "2"}});
    // Always on top, taken at the Player's next tick.
    case kOnTop: return preference("playerOnTop", "0", {{"Off", "0"}, {"On", "1"}});
    // History's size: taken at the Player's next tick, the oldest titles dropped; Custom typed as the MIDI
    // monitor's, from 1 to 2000.
    case kHistory: {
        std::vector<MenuItem> out = preference("playerHistorySize", "50",
                                               {{"10 titles", "10"}, {"50 titles", "50"}, {"100 titles", "100"},
                                                {"500 titles", "500"}, {"1000 titles", "1000"}});
        const int n = historySize(m_.host_);
        static constexpr std::array kChoices{10, 50, 100, 500, 1000};
        const auto it = std::find(kChoices.begin(), kChoices.end(), n);
        const bool custom = it == kChoices.end();
        if (custom) checked = int(out.size());
        MenuItem e = entry(custom ? "Custom " + std::to_string(n) + " titles..." : std::string("Custom..."));
        e.pick = [this] { customHistory(); };
        out.push_back(std::move(e));
        return out;
    }
    // The volume table of a module on the ST (Indus, 05/11/2026 12:51-12:56): picked, the module the player
    // holds plays again through it.
    case kStTable: {
        std::vector<MenuItem> out;
        const ymengine::YmTable now = m.stTable();
        for (size_t i = 0; i < kStTableIds.size(); ++i) {
            if (size_t(now) == i) checked = int(out.size());
            MenuItem e = entry(kStTableNames[i]);
            e.pick = [this, i] {
                if (m_.stTable() == ymengine::YmTable(i)) return;
                m_.host_.setPreference("playerStTable", kStTableIds[i]);
                preferenceSet();
                m_.replayModule();
            };
            out.push_back(std::move(e));
        }
        return out;
    }
    // Color mode (Indus, 18/11/2026 04:14; was Look, and Desktop): Monochrome, the ST's GEM on
    // the black and white desktop; Color, the Falcon's colour GEM on the cyan desktop of TOS 4.
    case kLook: return preference("look", kColorModeDefault.data(), {{"Monochrome (ST)", "st"}, {"Color (Falcon)", "falcon"}});
    // The desktop's size in cells of the icons (Indus, 03/11/2026 19:16-19:19): 8 to 16 columns, 10 to 16
    // rows, each entry with its size in pixels.
    case kDeskColumns:
    case kDeskRows: {
        const bool columns = row == kDeskColumns;
        const int now = columns ? DeskSize::preferredColumns(m.host_) : DeskSize::preferredRows(m.host_);
        const int lo = columns ? DeskSize::kMinColumns : DeskSize::kMinRows;
        const int hi = columns ? DeskSize::kMaxColumns : DeskSize::kMaxRows;
        const char* key = columns ? "desktopColumns" : "desktopRows";
        std::vector<MenuItem> out;
        for (int n = lo; n <= hi; ++n) {
            if (n == now) checked = int(out.size());
            const int px = columns ? DeskSize::widthFor(n) : DeskSize::heightFor(n);
            MenuItem e = entry(std::to_string(n) + " (" + std::to_string(px) + ")");
            e.pick = [this, key, n] {
                m_.host_.setPreference(key, std::to_string(n));
                preferenceSet();
            };
            out.push_back(std::move(e));
        }
        return out;
    }
    case kLayout:
        return preference("kbdLayout", "auto",
                          {{kLayoutNames[0], kLayoutIds[0]}, {kLayoutNames[1], kLayoutIds[1]},
                           {kLayoutNames[2], kLayoutIds[2]}, {kLayoutNames[3], kLayoutIds[3]}});
    // Lines the MIDI monitor keeps, to scroll back through (Indus, 28/10/2026 08:19).
    // Custom after them (Indus, 28/10/2026 10:02): any number from 1 to 100 000, typed in a prompt box; the
    // entry shows it while it is the one kept.
    case kMidiLines: {
        static_assert(MidiLog::kKeptChoices == std::array{100, 500, 1000, 5000} && MidiLog::kKeptDefault == 500);
        std::vector<MenuItem> out = preference(
            "midiLines", "500",
            {{"100 lines", "100"}, {"500 lines", "500"}, {"1000 lines", "1000"}, {"5000 lines", "5000"}});
        const int n = m.midiLines();
        const auto it = std::find(MidiLog::kKeptChoices.begin(), MidiLog::kKeptChoices.end(), n);
        const bool custom = it == MidiLog::kKeptChoices.end();
        checked = custom ? int(out.size()) : int(it - MidiLog::kKeptChoices.begin());
        MenuItem e = entry(custom ? "Custom " + std::to_string(n) + " lines..." : std::string("Custom..."));
        e.pick = [this] { m_.customMidiLines(); };
        out.push_back(std::move(e));
        return out;
    }
    case kTips: {
        std::vector<MenuItem> out;
        for (int i = 0; i < 2; ++i) {
            MenuItem e = entry(i ? "Off" : "On");
            e.pick = [this, i] {
                m_.playerDesk().setTooltips(i == 0);
                m_.host_.setPreference("tooltips", i ? "0" : "1");
                refresh();
            };
            out.push_back(std::move(e));
        }
        checked = m.playerDesk().tooltips() ? 0 : 1;
        return out;
    }
    // Interface language and tooltip language: English, built in, then the languages of the files,
    // installed or the user's, each named in its own language.
    case kUiLanguage:
    case kLanguage: {
        const bool ui = row == kUiLanguage;
        std::vector<MenuItem> out;
        const std::vector<Languages::Choice>& choices = m.languages().choices();
        for (size_t i = 0; i < choices.size(); ++i) {
            const Languages::Choice& c = choices[i];
            if (c.id == (ui ? m.uiLanguage() : m.tipLanguage())) checked = int(i);
            MenuItem e = entry(c.name);
            e.raw = true;
            e.pick = [this, ui, id = c.id] {
                if (ui) m_.setUiLanguage(id);
                else m_.setTipLanguage(id);
                refresh();
            };
            out.push_back(std::move(e));
        }
        return out;
    }
    default: return {};
    }
}

// A preference changes what other windows draw: the owner refreshes them, then this window shows its values again.
void SettingsWindow::preferenceSet() {
    m_.refresh();  // the note names, the keyboard layout
    refresh();
}

// The value a row's button shows: the checked entry of its menu ("Custom 2.0000 MHz" without its "..."); English for
// a language whose files are gone.
std::string SettingsWindow::valueText(int row) {
    if (ctrlRow(row))
        if (std::string v = m_.controllerValue(kSpecs[size_t(row)].id); !v.empty()) return v;
    int checked = -1;
    std::vector<MenuItem> list = rowItems(row, checked);
    if (checked < 0 || checked >= int(list.size())) return row == kLanguage || row == kUiLanguage ? "English" : "";
    std::string t = list[size_t(checked)].label;
    if (t.size() > 3 && t.compare(t.size() - 3, 3, "...") == 0) t.resize(t.size() - 3);
    return t;
}

// The widest entry of the row's menu, as a button would draw it (without the "..." of an entry that opens a box).
double SettingsWindow::buttonWidth(int row) {
    int checked = -1;
    double w = 0;
    for (const MenuItem& e : rowItems(row, checked)) {
        std::string t = e.label;
        if (t.size() > 3 && t.compare(t.size() - 3, 3, "...") == 0) t.resize(t.size() - 3);
        Button b(t);
        b.setRaw(e.raw);  // a language named in its own language
        w = std::max(w, b.naturalWidth());
    }
    return w;
}

// A new opening forgets the notes of the last one and opens on the tab last shown in this view; showing an open
// window again only brings it to the front.
void SettingsWindow::show() {
    if (!isOpen()) {  // a new opening: nothing changed yet
        saved_ = {};
        keep_ = false;
        // The tab last shown in this view.
        const std::string t = m_.host_.preference(m_.player() ? "settingsTabPlayer" : "settingsTab", "0");
        // A damaged or too long number reads as the first tab, never an exception (bug review 26/11/2026).
        int n = 0;
        if (std::from_chars(t.data(), t.data() + t.size(), n).ec != std::errc{}) n = 0;
        tab_ = std::clamp(n, 0, std::max(0, tabCount() - 1));
    }
    open();
    refresh();
    m_.syncWindowButtons();
}

// The value of every button, then the greying of the rows that do not apply now (each with its reason as tooltip),
// the A4 field and its label, the MIDI clock's state; then the layout.
void SettingsWindow::refresh() {
    m_.controllerReadAll(true);  // the controller shown read once (review, O1)
    struct ReadDone {
        SettingsOwner& m;
        ~ReadDone() { m.controllerReadAll(false); }
    } readDone{m_};
    if (!isOpen()) return;
    for (int r = 0; r < kRows; ++r) {
        if (r == kA4) continue;
        btns_[size_t(r)].setText(valueText(r));
        btns_[size_t(r)].setElide(ctrlRow(r));  // a long name cut with "..."
        // On/Off rows: a check box, crossed while On.
        int checked = -1;
        const std::vector<MenuItem> list = rowItems(r, checked);
        const bool box = onOffRow(list);
        btns_[size_t(r)].setCheckLook(box);
        btns_[size_t(r)].setPopup(!box);
        if (box) btns_[size_t(r)].setOn(checked >= 0 && list[size_t(checked)].label == "On");
    }
    btns_[kLanguage].setRaw(true);  // the language's own name, as in its menu
    // The Controllers tab: a port's or a file's name as the system gives it; greyed where it does not apply.
    for (int r = kCtrlPort; r <= kWinLast; ++r) {
        const std::string_view id = kSpecs[size_t(r)].id;
        if (r >= kPort0 && r <= kPortLast) {  // a port's name as its label
            labs_[size_t(r)].setText(m_.controllerLabel(id));
            labs_[size_t(r)].setRaw(true);
        }
        const std::string& t = btns_[size_t(r)].text();
        const bool named = r == kCtrlPort || r == kCtrlBrand || r == kCtrlFile || r == kCtrlSurface || r == kCtrlSurfaceXt || r == kCtrlFeedback ||
                           r >= kWin0;  // a window's controller: its port's name
        // Listening for a pad or a fader: words, translated.
        const bool listening = t.rfind("Press a pad", 0) == 0 || t.rfind("Move a fader", 0) == 0;
        btns_[size_t(r)].setRaw((named && !listening && t != "None" && t != "Any controller" && t != "Choose a model" && t != "Other" &&
                                 t.rfind("Automatic", 0) != 0) ||
                                r == kCtrlRows || r == kCtrlCols || r == kCtrlNote);
        const bool on = m_.controllerEnabled(id);
        btns_[size_t(r)].setEnabled(on);
        labs_[size_t(r)].setDim(!on);
    }
    btns_[kUiLanguage].setRaw(true);
    // STE bass, treble and glide with the STE output chain only: greyed out
    // otherwise, the values chosen before kept and shown. The chain: locked on the machine in the Authentic modes and
    // the Player view, its value shown.
    const bool ste = m_.ste();
    const bool steChain = m_.chainPlayed() == 2;
    for (int r : {kBass, kTreble, kGlide}) {
        btns_[size_t(r)].setEnabled(steChain);
        btns_[size_t(r)].setTip(steChain ? kSpecs[size_t(r)].tip : kSteChainWhy);
        labs_[size_t(r)].setDim(!steChain);
    }
    // Soft clip: 16 to 64 ch only, the Authentic modes playing as the machines; the value kept. In the Player
    // view, for the projects of 16 to 64 ch it plays (Indus, 18/12/2026 04:03).
    const bool clip = m_.player() || !m_.mode3();
    btns_[kSoftClip].setEnabled(clip);
    btns_[kSoftClip].setTip(clip ? kSpecs[kSoftClip].tip : kSoftClipWhy);
    labs_[kSoftClip].setDim(!clip);
    const bool chainFree = !m_.chainLocked();  // 16 to 64 ch and the Player: Raw or the machine's
    btns_[kChain].setEnabled(chainFree);
    btns_[kChain].setTip(chainFree ? kSpecs[kChain].tip : kChainLockedWhy);
    labs_[kChain].setDim(!chainFree);
    // Multi-PSG: greyed at Off outside the Multi-PSG modes.
    const bool multi = m_.machines() > 1;
    btns_[kMachine].setEnabled(multi);
    btns_[kMachine].setTip(multi ? kSpecs[kMachine].tip : kMachineWhy);
    labs_[kMachine].setDim(!multi);
    // Note table: greyed at Equal in a project without a table of notes.
    const bool tabled = m_.extras().global.noteTable.has();
    btns_[kNoteTable].setEnabled(tabled);
    btns_[kNoteTable].setTip(tabled ? kSpecs[kNoteTable].tip : kNoteTableWhy);
    labs_[kNoteTable].setDim(!tabled);
    // Frames played: with the Ticks timing only, the cadence chosen kept and shown.
    const bool ticks = m_.extras().global.timing == ymengine::SeqTiming::Ticks;
    btns_[kFramesPlayed].setEnabled(ticks);
    btns_[kFramesPlayed].setTip(ticks ? kSpecs[kFramesPlayed].tip : kFramesPlayedWhy);
    labs_[kFramesPlayed].setDim(!ticks);
    btns_[kStTable].setEnabled(!ste);  // the table chosen kept
    btns_[kStTable].setTip(ste ? kStWhy : kSpecs[kStTable].tip);
    labs_[kStTable].setDim(ste);
    // MPE: 16 to 64 ch only; its bend range and slide with MPE on. The change to a 3-voice mode turns it Off.
    // The RAM, the other way round: 3ch and 2x3ch only, the value chosen kept.
    const bool studio = !m_.mode3();
    btns_[kRam].setEnabled(!studio);
    btns_[kRam].setTip(studio ? kRamWhy : kSpecs[kRam].tip);
    labs_[kRam].setDim(studio);
    btns_[kStepVolume].setEnabled(!studio);  // the choice kept
    btns_[kStepVolume].setTip(studio ? kStepVolumeWhy : kSpecs[kStepVolume].tip);
    labs_[kStepVolume].setDim(studio);
    btns_[kDigiPriority].setEnabled(!studio);  // the choice kept
    btns_[kDigiPriority].setTip(studio ? kDigiPriorityWhy : kSpecs[kDigiPriority].tip);
    labs_[kDigiPriority].setDim(studio);
    // Always on top: greyed where the host's window keeps it on top or not, the choice kept.
    const bool onTop = m_.host_.canStayOnTop();
    btns_[kOnTop].setEnabled(onTop);
    btns_[kOnTop].setTip(onTop ? kSpecs[kOnTop].tip : kOnTopWhy);
    labs_[kOnTop].setDim(!onTop);
    const bool mpe = studio && m_.pv(Global::Mpe) >= 0.5f;
    btns_[kMpe].setEnabled(studio);
    btns_[kMpe].setTip(studio ? kSpecs[kMpe].tip : kMpeModeWhy);
    labs_[kMpe].setDim(!studio);
    for (int r : {kMpeBend, kMpeSlide}) {
        btns_[size_t(r)].setEnabled(mpe);
        btns_[size_t(r)].setTip(mpe ? kSpecs[size_t(r)].tip : studio ? kMpeOffWhy : kMpeModeWhy);
        labs_[size_t(r)].setDim(!mpe);
    }
    // Drum pads: off with MPE on, the value chosen kept.
    btns_[kDrumPads].setEnabled(!mpe);
    // Merge Digi: the 3-channel modes only; its label dimmed and its reason shown as every other greyed
    // row of the window does it (B-13).
    const bool mode3 = m_.mode3();  // asked once (O-B11)
    btns_[kTrackerSamples].setEnabled(mode3);  // the Digidrum and DMA tracks of the 3-channel modes
    btns_[kTrackerSamples].setTip(mode3 ? kSpecs[kTrackerSamples].tip : kTrackerSamplesWhy);
    labs_[kTrackerSamples].setDim(!mode3);
    btns_[kDrumPads].setTip(mpe ? kDrumPadsWhy : kSpecs[kDrumPads].tip);
    labs_[kDrumPads].setDim(mpe);
    // The curves greyed out while their setting is Off (Indus, 01/11/2026 12:56), the curve chosen kept.
    const bool velocity = m_.iv(Global::Velocity) != 2;    // Accent, Vol 4-bit, Off
    const bool aftertouch = m_.iv(Global::Aftertouch) != 0;  // Off, then the targets
    for (const auto& [r, on, why] : {std::tuple{int(kVelocityCurve), velocity, kVelocityOffWhy},
                                     std::tuple{int(kAftertouchCurve), aftertouch, kAftertouchOffWhy}}) {
        btns_[size_t(r)].setEnabled(on);
        btns_[size_t(r)].setTip(on ? kSpecs[size_t(r)].tip : why);
        labs_[size_t(r)].setDim(!on);
    }
    // The desktop's size, greyed in the compact Player view, which has none; the values chosen kept.
    const bool desk = !m_.compactPlayer();
    for (int r : {kDeskColumns, kDeskRows}) {
        btns_[size_t(r)].setEnabled(desk);
        // The compact Synth view: its own way back.
        btns_[size_t(r)].setTip(desk ? kSpecs[size_t(r)].tip : m_.player() ? kCompactWhy : kCompactSynthWhy);
        labs_[size_t(r)].setDim(!desk);
    }
    const bool renderer = m_.host_.rendererChoice();
    btns_[kRenderer].setEnabled(renderer);
    btns_[kRenderer].setTip(renderer ? kSpecs[kRenderer].tip : kRendererWhy);
    labs_[kRenderer].setDim(!renderer);
    if (!a4v_.editing()) a4v_.setText(gemui::formatDecimal("%.2f", double(m_.pv(Global::A4Hz))) + " Hz");
    // The note of Tuning A4 in the Note names chosen (Indus, 27/10/2026 21:09): Tuning La4 in Latin.
    const bool latin = m_.host_.prefOn("noteNames", false);
    labs_[kA4].setText("Tuning " + ymseq::absNoteName(69, latin ? ymseq::NoteNames::Latin : ymseq::NoteNames::English));
    const std::string clock = m_.clockState();
    clockState_.setText(clock);
    clockState_.setVisible(!clock.empty());
    layout();
}

// Lays out again only when the clock's text changed: it adds or removes a line under Clock.
void SettingsWindow::refreshClock() {
    if (!isOpen()) return;
    const std::string clock = m_.clockState();
    if (clock == clockState_.text()) return;  // shown or not by the tab
    clockState_.setText(clock);
    clockState_.setVisible(!clock.empty());
    layout();
}

// ------------------------------------------------------------------------------------------- tabs

std::vector<SettingsWindow::TabSpec> SettingsWindow::tabs() const {
    // Indus, 13/11/2026 23:45 (« Il faudrait réorganiser la fenêtre Settings car là elle commence à être vraiment très
    // chargée »), then option B of the mock-ups, 14/11/2026 00:01: four tabs of two frames.
    if (m_.player())  // the Player view: what the player uses
        return {{"Atari", {{{"MACHINE", {kComputer}}}, {{"OUTPUT", {kChain, kYmMixing, kBass, kTreble, kGlide, kSoftClip, kResampling}}}}},
                {"Player", {{{"PLAYER", {kDuration, kDefaultLength, kLoudness, kPeakTarget, kStTable, kSpeaker, kVblReplay, kOnTop, kHistory}}}}},
                {"Interface",
                 {{{"DISPLAY", {kPixels, kRenderer, kLook, kDeskColumns, kDeskRows, kInfoDemo}}},
                  {{"LANGUAGES AND EDITING", {kUiLanguage, kTips, kLanguage, kNoteNames}, true}}}}};
    // PORTS and WINDOWS above MIXER: a row per MIDI port, none without ports.
    const auto portsColumn = [this] {
        std::vector<TabFrame> col;
        const int n = std::clamp(m_.controllerPorts(), 0, kPortLast - kPort0 + 1);
        if (n > 0) {
            std::vector<int> rows;
            for (int i = 0; i < n; ++i) rows.push_back(kPort0 + i);
            rows.push_back(kCtrlProject);  // its check box under the ports
            col.push_back({"PORTS", rows});
            // Each window and its own controller.
            col.push_back({"WINDOWS", {kWin0, kWin0 + 1, kWin0 + 2, kWin0 + 3, kWin0 + 4, kWin0 + 5}});
        }
        col.push_back({"MIXER", {kCtrlSurface, kCtrlSurfaceXt, kCtrlFeedback}});
        // The developer's rows, under a check box off by default.
        if (m_.host_.preference("ctrlDev", "0") == "1")
            col.push_back({"DEVELOPER", {kCtrlDev, kCtrlStatus, kCtrlScript, kCtrlFiles, kCtrlTest}});
        else
            col.push_back({"DEVELOPER", {kCtrlDev}});
        return col;
    };
    return {{"Atari",
             {{{"MACHINE", {kMachine, kComputer, kRam, kClock, kA4, kNoteTable}}},
              {{"OUTPUT", {kChain, kYmMixing, kBass, kTreble, kGlide, kSoftClip, kResampling}}}}},
            {"Engine", {{{"REPLAY", {kTimer, kVbl, kFramesPlayed, kStepVolume, kDigiPriority, kQuantize}}}, {{"PROJECT", {kInsSlots, kDigiSlots, kDmaSlots}}}}},
            {"MIDI",
             {{{"INPUT", {kMidiClock, kRouting, kVelocity, kVelocityCurve, kDrumPads}}},
              {{"EXPRESSION",
                {kBendTarget, kBend, kWheelTarget, kWheel, kAftertouch, kAftertouchCurve, kMpe, kMpeBend, kMpeSlide,
                 kMidiMarks}}}}},
            // Every choice about a controller (Indus, 12/12/2026 20:46-21:01): from the Session's menu, the
            // Options menu and the MIDI map window.
            {"Controllers",
             {{{"GRID", {kCtrlPort, kCtrlBrand, kCtrlFile, kCtrlRows, kCtrlCols, kCtrlNote, kCtrlScenes, kCtrlNav,
                         kCtrlSession, kCtrlTracker, kCtrlClosed, kCtrlScale, kCtrlRepeat, kCtrlJoin}},
               // Under GRID, beside PORTS, WINDOWS and MIXER (Indus, 16/12/2026 15:22).
               {"KEYBOARD", {kLaunchKeys, kLaunchFrom, kKnobPage}}},
              portsColumn()}},
            {"Interface",
             {{{"DISPLAY", {kPixels, kRenderer, kLook, kDeskColumns, kDeskRows, kReduction, kMixerVu, kMixerStrips, kInfoDemo}},
               // The VU meters of the Tracker, the Session and the Sequencer window together.
               {"VU METERS", {kTrackerVu, kSessionVu, kSeqVu}},
               {"VOLUME SLIDERS", {kTrackerLevel, kSessionLevel, kSeqLevel}}},
              {{"LANGUAGES AND EDITING",
                {kUiLanguage, kTips, kLanguage, kNoteNames, kLayout, kMidiLines, kCountIn, kAutosave},
                true},
               // The Tracker's options in a frame of their own, without « Tracker » before their names (Indus,
               // 02/12/2026 11:21).
               {"TRACKER", {kTrackerLines, kTrackerFont, kTrackerPlayLine, kTrackerOrder, kTrackerAuto, kTrackerSamples}},
               // The Piano Roll's options.
               {"PIANO ROLL", {kSeqOrder}}}}},
            // The letters of the Ctrl shortcuts (Indus, 18/11/2026, point 4).
            {"Keys",
             {{{"EDITING", {kKey0 + int(Shortcut::PianoRoll), kKey0 + int(Shortcut::Tracker),
                            kKey0 + int(Shortcut::Sequencer), kKey0 + int(Shortcut::Session),
                            kKey0 + int(Shortcut::Song), kKey0 + int(Shortcut::Arpeggiator),
                            kKey0 + int(Shortcut::Modulation)}}},
              {{"SOUND", {kKey0 + int(Shortcut::Mixer), kKey0 + int(Shortcut::Patches),
                          kKey0 + int(Shortcut::DrumKit), kKey0 + int(Shortcut::Instruments),
                          kKey0 + int(Shortcut::MasterFx), kKey0 + int(Shortcut::TrackFx),
                          kKey0 + int(Shortcut::SampleEditor)}},
               {"PROJECT", {kKey0 + int(Shortcut::New)}}}}}};
}

int SettingsWindow::tabCount() const { return int(tabs().size()); }

void SettingsWindow::showTab(int tab) {
    tab_ = std::clamp(tab, 0, std::max(0, tabCount() - 1));
    // The tab last shown, by view, opened again with the window.
    m_.host_.setPreference(m_.player() ? "settingsTabPlayer" : "settingsTab", std::to_string(tab_));
    for (size_t i = 0; i < tabBtns_.size(); ++i) tabBtns_[i].setOn(int(i) == tab_);
    layout();
}

// Searches the tab plan of the view for the row of `id`.
int SettingsWindow::tabOf(std::string_view id) const {
    const int r = rowOf(id);
    if (r < 0) return -1;
    const std::vector<TabSpec> plan = tabs();
    for (size_t t = 0; t < plan.size(); ++t)
        for (const auto& col : plan[t].columns)
            for (const TabFrame& f : col)
                if (std::find(f.rows.begin(), f.rows.end(), r) != f.rows.end()) return int(t);
    return -1;
}

// ------------------------------------------------------------------------------------------- layout

void SettingsWindow::layout() {
    const double ox = box().x, oy = box().y;
    const double x0 = ox + 14, y0 = oy + 32 + kPad;  // below the frame (6) and the title bar (26)
    const double rowH = btns_[kComputer].naturalHeight();

    // A column of frames: in each, the labels at the width of the column's widest, then the buttons at the width of
    // its widest, so that they line up from one frame to the next.
    struct Frame {
        gemui::GroupBox* box;
        std::vector<int> rows;
        bool folder = false;  // the Languages folder button under the last row
    };
    bool clockOn = false;  // the MIDI clock's state shown under Clock in the tab being laid out
    // The buttons of a column at most `cap` wide, their text cut with "..."; their widest noted in colBtn.
    std::vector<double> colBtn;
    auto column = [&](double x, double y, const std::vector<Frame>& frames, double cap) {
        double labW = 0, btnW = 0;
        for (const Frame& f : frames)
            for (int r : f.rows) {
                labW = std::max(labW, labs_[size_t(r)].naturalWidth());
                btnW = std::max(btnW, r == kA4 ? a4v_.naturalWidth() : buttonWidth(r));
                // The widest state of the MIDI clock under its button, so that the column keeps its width.
                if (r == kMidiClock)
                    for (const char* t : SettingsOwner::kClockStates) btnW = std::max(btnW, gemui::Label(t).naturalWidth());
            }
        btnW = std::max(btnW, folder_.naturalWidth());
        colBtn.push_back(btnW);
        btnW = std::min(btnW, cap);
        double w = 0;
        for (const Frame& f : frames) w = std::max(w, f.box->legendWidth() + 2 * kFrameInset);
        w = std::max(w, kFrameInset + labW + kGap + btnW + kFrameInset);
        std::vector<double> bottoms;
        for (const Frame& f : frames) {
            const double top = y;
            double ry = top + kTop;
            for (int r : f.rows) {
                labs_[size_t(r)].setBox({x + kFrameInset, ry + (rowH - 16) / 2, labW, 16});
                const double bx = x + kFrameInset + labW + kGap;
                if (r == kA4) a4v_.setBox({bx, ry + (rowH - 16) / 2, a4v_.naturalWidth(), 16});
                else btns_[size_t(r)].setBox({bx, ry, btnW, rowH});
                ry += rowH + kRowGap;
                // The state of the MIDI clock under its button, on a line of its own while shown.
                if (r == kMidiClock && clockOn) {
                    clockState_.setBox({bx, ry + (rowH - 16) / 2, clockState_.naturalWidth(), 16});
                    ry += rowH + kRowGap;
                }
            }
            if (f.folder) {
                folder_.setBox({x + kFrameInset + labW + kGap, ry, btnW, double(folder_.naturalHeight())});
                ry += folder_.naturalHeight() + kRowGap;
            }
            const double h = ry - kRowGap + kBottom - top;
            f.box->setBox({x, top, w, h});
            y = top + h + kFrameGap;
        }
        return std::pair<double, double>{w, y - kFrameGap};
    };
    // Tabs: the tab buttons on a row, the frames of the tab shown under them, each column of frames beside the
    // last; the window as large as the largest tab, so that it keeps its size from one tab to the next.
    {
        const std::vector<TabSpec> plan = tabs();
        const bool clockShown = !clockState_.text().empty() && !m_.player();
        double tx = x0;
        const double tabH = tabBtns_[0].naturalHeight();
        for (size_t i = 0; i < tabBtns_.size(); ++i) {
            const bool shown = i < plan.size();
            tabBtns_[i].setVisible(shown);
            if (!shown) continue;
            tabBtns_[i].setText(plan[i].label);
            tabBtns_[i].setOn(int(i) == tab_);
            const double w = std::ceil(tabBtns_[i].naturalWidth()) + 12;
            tabBtns_[i].setBox({tx, y0, w, tabH});
            tx += w + 4;
        }
        const double fy = y0 + tabH + 10;
        // Every tab laid out, the one shown last: the largest sets the window's size. What each tab shows is noted, and
        // set once the tab shown is laid out (Indus, 02/12/2026): hiding a control, even for an instant,
        // drops the pointer's hover and the press on it, and this layout runs again at every refresh, as often as each
        // step while a song plays.
        double contentW = tx - 4 - x0, bottom = fy;
        std::vector<char> labOn(kRows, 0), rowOn(kRows, 0), frameOn(tabFs_.size(), 0);
        bool folderOn = false;
        auto lay = [&](const TabSpec& t, double cap) {
            colBtn.clear();
            std::fill(labOn.begin(), labOn.end(), 0);
            std::fill(rowOn.begin(), rowOn.end(), 0);
            std::fill(frameOn.begin(), frameOn.end(), 0);
            folderOn = clockOn = false;
            size_t fi = 0;
            double cx = x0, b = fy;
            std::vector<gemui::GroupBox*> last;
            for (const std::vector<TabFrame>& col : t.columns) {
                std::vector<Frame> frames;
                for (const TabFrame& tf : col) {
                    const size_t gi = std::min(fi++, tabFs_.size() - 1);
                    gemui::GroupBox& g = tabFs_[gi];
                    g.setLegend(tf.legend);
                    frameOn[gi] = 1;
                    for (int r : tf.rows) {
                        if (r == kMidiClock) clockOn = clockShown;  // under Clock
                        labOn[size_t(r)] = rowOn[size_t(r)] = 1;
                    }
                    if (tf.folder) folderOn = true;
                    frames.push_back({&g, tf.rows, tf.folder});
                }
                const auto [w, cb] = column(cx, fy, frames, cap);
                last.push_back(frames.back().box);
                cx += w + kColGap;
                b = std::max(b, cb);
            }
            for (gemui::GroupBox* g : last) {
                const gemui::Box bb = g->box();
                g->setBox({bb.x, bb.y, bb.w, b - bb.y});
            }
            return std::pair<double, double>{cx - kColGap - x0, b};
        };
        // A tab of ports and controllers' names (Indus, 14/12/2026 02:33) no wider than the other tabs or, if
        // wider, than the main window: its buttons narrowed alike, their names cut with "..." (their menus whole).
        constexpr double kNoCap = 1e9;
        auto named = [&](const TabSpec& t) {
            for (const std::vector<TabFrame>& col : t.columns)
                for (const TabFrame& tf : col)
                    for (int r : tf.rows)
                        if (ctrlRow(r)) return true;
            return false;
        };
        double fixedW = contentW;
        // The buttons of a tab of names no wider than the widest of the other tabs' (Indus, 22/12/2026 04:43):
        // a long port's or controller's name no longer widens its column.
        double otherBtn = 0;
        std::vector<std::optional<std::pair<double, double>>> sizes(plan.size());  // the other tabs laid out once
        for (size_t i = 0; i < plan.size(); ++i)
            if (!named(plan[i])) {
                sizes[i] = lay(plan[i], kNoCap);
                fixedW = std::max(fixedW, sizes[i]->first);
                for (double bw : colBtn) otherBtn = std::max(otherBtn, bw);
            }
        const double nameCap = otherBtn > 0 ? std::ceil(otherBtn) : kNoCap;
        const double mainW = m_.mainWindowWidth();
        const double limit = std::max(fixedW, mainW > 0 ? mainW - 2 * kPad - 12 : kNoCap);
        auto fit = [&](const TabSpec& t) {
            std::pair<double, double> r = lay(t, named(t) ? nameCap : kNoCap);
            if (!named(t) || r.first <= limit + 0.5 || colBtn.empty()) return r;
            // The widest buttons narrowed first, down to a floor: the lowest cap that takes off the excess.
            const std::vector<double> widths = colBtn;
            const double excess = r.first - limit, floor = 120;
            double lo = floor, hi = std::min(*std::max_element(widths.begin(), widths.end()), nameCap);
            for (int k = 0; k < 24; ++k) {
                const double mid = (lo + hi) / 2;
                double cut = 0;
                for (double bw : widths) cut += std::max(0.0, bw - mid);
                (cut >= excess ? lo : hi) = mid;
            }
            return lay(t, std::floor(lo));
        };
        for (size_t i = 0; i < plan.size(); ++i) {
            if (int(i) == tab_) continue;
            const auto [w, b] = sizes[i] ? *sizes[i] : fit(plan[i]);
            contentW = std::max(contentW, w);
            bottom = std::max(bottom, b);
        }
        tab_ = std::clamp(tab_, 0, int(plan.size()) - 1);
        const auto [w, b] = fit(plan[size_t(tab_)]);
        contentW = std::max(contentW, w);
        bottom = std::max(bottom, b);
        for (int r = 0; r < kRows; ++r) {
            labs_[size_t(r)].setVisible(labOn[size_t(r)] != 0);
            if (r == kA4) a4v_.setVisible(rowOn[size_t(r)] != 0);
            else btns_[size_t(r)].setVisible(rowOn[size_t(r)] != 0);
        }
        folder_.setVisible(folderOn);
        clockState_.setVisible(clockOn);
        for (size_t i = 0; i < tabFs_.size(); ++i) tabFs_[i].setVisible(frameOn[i] != 0);
        // The frames of the tab shown down to the bottom of the largest, those of its last column to its right.
        double lastX = 0;
        for (const gemui::GroupBox& g : tabFs_)
            if (g.visible()) lastX = std::max(lastX, g.box().x);
        for (gemui::GroupBox& g : tabFs_) {
            if (!g.visible()) continue;
            gemui::Box gb = g.box();
            if (gb.y + gb.h >= b - 0.5) gb.h = bottom - gb.y;
            if (gb.x >= lastX - 0.5) gb.w = x0 + contentW - gb.x;
            g.setBox(gb);
        }
        // The row of tabs centred on the window (Indus, 02/12/2026).
        {
            const double dx = std::round((contentW - (tx - 4 - x0)) / 2);
            for (size_t i = 0; i < tabBtns_.size() && i < plan.size(); ++i) {
                gemui::Box tb = tabBtns_[i].box();
                tb.x += dx;
                tabBtns_[i].setBox(tb);
            }
        }
        const double cw = std::ceil(cancel_.naturalWidth()), okw = std::ceil(ok_.naturalWidth());
        const double by = bottom + kButtonsTop, bh = cancel_.naturalHeight();
        const double bx = x0 + (contentW - cw - kButtonsGap - okw) / 2;
        cancel_.setBox({std::round(bx), by, cw, bh});
        ok_.setBox({std::round(bx) + cw + kButtonsGap, by, okw, bh});
        const double ww = contentW + 2 * kPad + 12;
        const double hh = by + bh + kPad + 6 - oy;
        if (std::abs(hh - box().h) > 0.01 || std::abs(ww - box().w) > 0.01) place({ox, oy, ww, hh});
        repaint();
        return;
    }
}

std::optional<Rect> SettingsWindow::rectOf(std::string_view id) const {
    if (!isOpen()) return std::nullopt;
    if (id == "settingsWin") return bounds();
    if (id == "setA4") return a4v_.visible() ? std::optional<Rect>(a4v_.bounds()) : std::nullopt;
    if (id == "setFolder") return folder_.bounds();
    if (id == "setClockState") return clockState_.visible() ? std::optional<Rect>(clockState_.bounds()) : std::nullopt;
    // The tab buttons "setTab0" to "setTab3" and the frames of the tab shown "setFrame0", "setFrame1".
    if (id.size() == 7 && id.substr(0, 6) == "setTab" && id[6] >= '0' && id[6] < '0' + kTabs) {
        const gemui::Button& b = tabBtns_[size_t(id[6] - '0')];
        return b.visible() ? std::optional<Rect>(b.bounds()) : std::nullopt;
    }
    if (id.size() == 9 && id.substr(0, 8) == "setFrame" && id[8] >= '0' && id[8] < '0' + kTabFrames) {
        const gemui::GroupBox& g = tabFs_[size_t(id[8] - '0')];
        return g.visible() ? std::optional<Rect>(g.bounds()) : std::nullopt;
    }
    if (id == "setCancel") return cancel_.bounds();
    if (id == "setOk") return ok_.bounds();
    const int r = rowOf(id);
    if (r < 0 || !labs_[size_t(r)].visible()) return std::nullopt;
    return btns_[size_t(r)].bounds();
}

const Button* SettingsWindow::button(std::string_view id) const noexcept {
    if (id == "setFolder") return &folder_;
    if (id == "setCancel") return &cancel_;
    if (id == "setOk") return &ok_;
    const int r = rowOf(id);
    return r < 0 || r == kA4 ? nullptr : &btns_[size_t(r)];
}

const std::string& SettingsWindow::shownLabel(std::string_view id) const noexcept {
    static const std::string none;
    const int r = rowOf(id);
    return r < 0 ? none : labs_[size_t(r)].text();
}

std::string SettingsOwner::framesText(const ymengine::GlobalParams& g) {
    if (!g.framesOn()) return "0";
    std::string t = std::to_string(g.framesPlayed) + "/" + std::to_string(g.framesOf);
    if (g.framesStart() != g.framesOf - 1) t += "/" + std::to_string(g.framesStart());
    return t;
}

bool SettingsOwner::framesFromText(std::string_view text, ymengine::GlobalParams& g) {
    std::vector<int> n;
    bool digit = false;
    for (const char c : text) {
        if (c >= '0' && c <= '9') {
            if (!digit) n.push_back(0);
            n.back() = std::min(n.back() * 10 + (c - '0'), 1000);
        }
        digit = c >= '0' && c <= '9';
    }
    if (n.empty() || n.size() > 3) return false;
    if (n[0] == 0 || (n.size() >= 2 && n[1] >= 1 && n[0] >= n[1])) {
        g.framesPlayed = g.framesOf = g.framesPhase = 0;
        return true;
    }
    if (n.size() < 2 || n[1] < 2 || n[1] > ymengine::kFramesOfMax) return false;
    int played = n[0], of = n[1];
    if (n.size() < 3) {
        const int d = std::gcd(played, of);
        played /= d;
        of /= d;
    }
    g.framesPlayed = uint8_t(played);
    g.framesOf = uint8_t(of);
    g.framesPhase = uint8_t(n.size() == 3 ? std::clamp(n[2], of - played, of - 1) : of - 1);
    return true;
}

// Rounded to 100 Hz, printed with integer arithmetic so that "2.0000" never shows a float's error.
std::string SettingsOwner::clockMHz(uint32_t hz) {
    const uint32_t units = (hz + 50) / 100;  // 100 Hz steps
    // 10 000 steps of 100 Hz per MHz: whole MHz, then the four decimals.
    char buf[24];
    std::snprintf(buf, sizeof buf, "%u.%04u", unsigned(units / 10000), unsigned(units % 10000));
    return buf;
}

std::vector<MenuItem> SettingsOwner::paramItems(Global g, int stride, int& checked) {
    const plugin::ParamSpec& s = plugin::paramSpec(paramIndex(g));
    const int now = iv(g);
    std::vector<int> vals;
    if (s.kind == plugin::ParamKind::Choice) {
        for (int i = 0; i < int(s.choices.size()); ++i) vals.push_back(i);
    } else {
        const int step = std::max(1, int(s.step)) * stride;
        for (int v = int(s.min); v <= int(s.max); v += step) vals.push_back(v);
    }
    std::vector<MenuItem> out;
    checked = -1;
    for (size_t i = 0; i < vals.size(); ++i) {
        const int v = vals[i];
        MenuItem e;
        if (s.kind == plugin::ParamKind::Choice) e.label = std::string(s.choices[size_t(v)]);
        else if (s.kind == plugin::ParamKind::Bool) e.label = v ? "On" : "Off";
        else e.label = (v > 0 && s.min < 0 ? "+" : "") + std::to_string(v) +
                       (s.unit.empty() ? "" : " " + std::string(s.unit));
        e.pick = [this, g, v] { set(g, float(v)); };
        if (v == now) checked = int(i);
        out.push_back(std::move(e));
    }
    return out;
}

}  // namespace stym::pluginui
