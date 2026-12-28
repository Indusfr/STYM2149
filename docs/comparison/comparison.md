# ymVST, YM520, Plogue chipsounds, AYUNA and STYM2149 (Synth, Player): full comparison

Indus / PRISM · as of 28 December 2026 (the other products change: check their current versions)

ymVST, YM520, Plogue chipsounds, AYUNA, VST, Launchpad, Push, APC, Akai Fire, Maschine, Komplete Kontrol, Launchkey, FLkey, Launch Control, nanoKONTROL, Exquis, Motif, Mackie Control and the other names cited are trademarks of their respective owners.

## Verdict

STYM2149 is ahead of the other four on Atari fidelity, composition and files. **Plogue chipsounds** is the most serious of the four: sold and maintained since 2009, native on Apple Silicon, it gathers fifteen chips in one plugin. But its YM2149 is only one voice among many: 2 MHz only, six sources, no STE, no sequencer, no Atari files.

Plogue does, however, list chipsounds as “legacy”. **ymVST** (gwEm, 2003) remains the pioneer, abandoned since v1.0. **YM520** keeps its lightness (a 336 KB DLL) and three shortcuts: timbre in one knob, chords in one click, the Patch Bank grid.

**AYUNA** (NEZUDEX, released on 12 November 2026) is the newest and, at $8.99, the cheapest of the paid ones: a Windows VST3 that plays the chip’s three channels through a step table (volume, pitch, noise, envelope), with no effects, no files and no Atari mode.

STYM2149 opens three areas no competitor goes into: song automation (free curves in every mode, values per Song entry in Authentic, automation lanes under their track), the Session view and 47 factory controller files, with grids driven as in Ableton Live or FL Studio that follow the window in front (Launchpad, Push 1 to 3, APC, Akai Fire, Maschine, Exquis), and Multi-PSG played back by several Atari machines or emulators linked over MIDI. It also brings a mastering page, 13 effect blocks per track, polymetry right down to the 68000 routine, which now also plays the arpeggio, the YM Pad and the Period slide curve, a built-in 68000 assembler that tailors this routine to each Replay BIN, playback and import of PT3, VGM and Quartet files, an import that writes few instruments, freezing a track into a DMA sample, full MIDI learn, controllers described by JSON and Lua files and exchanged as a single file, the Mixer on a Mackie Control surface, autosave, compressed projects that fit on a floppy disk, SNDH and SC68 exports true to their specifications, volume normalisation and a Mini view in the player, editable shortcuts, 50 to 200% zoom, a Color mode in the style of the Falcon’s TOS 4, and installers for the Synth and the Suite, on Windows as on macOS.

**Method.** chipsounds is described from its plogue.com page, its KVR entry (v1.981) and its 2015 guide v1.877, without running the plugin; YM520 v1.3 was analysed from its binary, then run on 7 December 2026, which confirmed this comparison; ymVST v1.0 was analysed without running its binary; AYUNA is described from its nezudex.com page and its screenshot as of 3 December 2026, without buying or running it; STYM2149 is described from its source code as of 28 December 2026 (version 0.9.0). **Advantage** compares the STYM2149 family with the best of the other four; a “Tie” names those that are level.

## The STYM2149 family

Four packages come from the same sources: three programs, each with the STYM2149 engine and GEM interface, and a Windows installer that bundles them.

| Product | What it is | Formats | Packages | Instances |
| --- | --- | --- | --- | --- |
| STYM2149 | Synth, sequencer (Piano Roll, Tracker, Song, Sequencer window with automation lanes, Session view, polymetry), mixer and player, in Synth, Studio and Player views | VST3, VST2, CLAP, LV2 (Linux), AU (macOS), standalone application; AAX built by CI but neither signed nor shipped | Windows x64 + x86 installer; Linux tar.gz, DEB, RPM; macOS .pkg installer and universal zip | Several at once; in the application, several projects per instance, with the Projects menu and one icon per project on the desktop |
| STYM2149 Synth | The Synth view alone, compact by default: same sounds, 1024 factory sounds, Instruments, Patches, Arpeggiator, Modulation, Track FX, Master FX; no sequencer, Song, Tracker, Mixer or player; controller files for Novation Launchkey, FLkey and NI Komplete Kontrol keyboards | VST3, VST2, CLAP, LV2 on Linux, AU on macOS, standalone application; no AAX | Windows x64 installer; Linux tar.gz, DEB and RPM stym2149-synth; macOS .pkg installer and universal zip | Several at once |
| STYM2149 Player | The Player view alone: YM, SNDH, SC68, PT3, VGM, modules and projects, playlist, audio export | Standalone application; stym2149-player-cli on the command line | Windows x64 installer and zip; Linux tar.gz, DEB, RPM; macOS .pkg installer and universal zip; file associations | Single instance; a double click opens the file in the running one |
| STYM2149 Suite | One Windows installer for all three: a page to choose the programs, then one page per program with plugins, as a tree (32- and 64-bit plugins > VST2, VST3, CLAP; application), and one desktop icon per application; it first uninstalls their separate installations; on macOS, a .pkg that installs all three, one check box per part | Those of the three programs | STYM2149-Suite-version-windows-setup.exe; STYM2149-Suite-version-macos.pkg | Not applicable |

Projects move from one product to another: a STYM2149 Synth project opens in STYM2149 in the Synth view, and a STYM2149 project opens in STYM2149 Synth with its patterns kept but muted. Each project carries its title, authors, year and group at the head of its file, filled in when an SNDH or SC68 file is imported. The three programs share the colour mode, Monochrome (ST) or Color (Falcon), the YM mixing (Measured or Hatari model), an Assets folder read at startup (fonts, icons, demos, factory sounds, controllers) and the FR and EN manual, shipped as a PDF with every installer and package. On Windows, each program has its own installer, and the Suite’s bundles them; on Linux, each program has its own packages.

## Platform

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Advantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Plugin formats | VST2 only | VST3 only (the screen claims VST2 and AU, missing from the zip) | VST3, CLAP, AU, AAX, standalone application, NKS; 32- and 64-bit VST2 in the 2015 guide | VST3 only (instrument) | VST2, VST3, CLAP, LV2 (Linux), AU (macOS), standalone application; AAX built by CI but neither signed nor shipped | Synth: VST2, VST3, CLAP, LV2, AU, application · Player: application, and stym2149-player-cli on the command line | Tie: STYM and chipsounds (AAX and NKS shipped by chipsounds; VST2 and LV2 by STYM) |
| Systems | Windows 32-bit only | Windows 32 and 64-bit | Windows 10 x64, macOS 10.13 and later (Intel, native Apple Silicon), Linux | Windows; architecture not stated | Windows 64 and 32-bit, Linux 64-bit, macOS 11 and later (universal: Apple Silicon and Intel) | Synth: Windows x64 and x86, Linux, macOS · Player: Windows x64, Linux, macOS | Tie: STYM and chipsounds |
| Installation | 670 KB DLL to copy | DLL to copy | Installer; licence as a PNG image to load | Not stated; bought through Polar | Windows x64 + x86 installer with a choice of VST2/VST3 folders; Linux tar.gz, DEB, RPM; Suite installer for all three, choosing the programs, then the plugins in a tree, with one desktop icon per application; macOS: one .pkg installer per program and one for the Suite (applications in Applications, AU, VST3, VST2 and CLAP plugins for every user, manuals and man pages), or a zip of universal bundles to copy; signed ad hoc, with no Developer ID nor notarisation | Synth: Windows installer (no zip), tar.gz, DEB, RPM, macOS .pkg · Player: installer, zip, tar.gz, DEB, RPM, macOS .pkg, file associations | STYM |
| Technology | SynthEdit, v1.0, no further update planned | MinGW, Win32 GDI, VST3 SDK 3.8.1, 336 KB DLL | Plogue’s ARIA engine (synthesis and samples), XML skins | Not stated | C++20, JUCE 8, JUCE-free core, audio thread with no allocation or lock; lightened plugin: the Linux application went from 42.1 to 28.9 MB, 11.8 MB of empty instruments removed; fonts, icons, demos, factory sounds, 68000 routines and controllers read from an Assets folder instead of being compiled in, another 1 MB less; display at 60 frames per second, windows moved by pixel copy, measurable frame times | Same sources, separate CMake targets | STYM (YM520 lighter) |
| Validation | None; did not work in Studio One or Sk@le according to users | None known | None published; sold since 2009 | None published; released on 12 November 2026 | pluginval level 10, clap-validator, Steinberg’s VST3 validator, VST2 test host, ASan and UBSan, TSan, RealtimeSanitizer, visual tests; continuous integration green on Windows and Linux on 28 December, macOS build included; on macOS, auval, pluginval level 10 and clap-validator on GitHub's hosted Macs, for STYM2149 and the Synth (last run on 28 December); bug, optimisation and non-regression reviews | Synth: the same validators in CI | STYM |
| Licence | Free, closed; may not be modified or sold | Free, closed source | Paid ($75 according to KVR), closed source, non-transferable licence | Paid ($8.99, $14.99 struck through), all rights reserved | AGPLv3; STYMREPL 68000 routine and .SYR format under MIT, its binaries free of their notice inside exported music; demo songs under CC BY-NC-SA 4.0 | The same | STYM |
| Documentation | An online FAQ | None shipped | 62-page PDF guide in English (v1.877, 2015) | None online | FR and EN manual in Markdown and PDF; FR and EN MIDI controllers manual, in PDF in the Fuji menu, with the status of each file; man pages on Linux; tooltips in 6 languages; shortcuts listed in Fuji > Shortcuts | Chapters 1.4 (Player) and 1.5 (Synth) of the manual; man stym2149-player-cli | STYM |
| CPU | Not measured | Not measured | Not measured | Not measured (“Low CPU usage” according to the publisher) | 0.69% of one core in 3 ch, 1.58% in 16 ch, 1.81% in 64 ch (ymbench 48 kHz HQ, Xeon 2.1 GHz, 12 November); display cost measured on 20 November: 0.3 ms per frame in normal use, 8.6 to 23.7 ms to redraw the whole desktop depending on its size | Same engine | Unknown (only STYM measured) |

## Engine and voices

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Advantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Emulation | “Pretty close” according to the author; audible aliasing on the square, noise 85% accurate, hardware shapes quantised linearly | Fixed 2 MHz clock, “Chip-Accurate Pitch” checkbox | 2009 model, chips recorded and analysed by Plogue; logarithmic 4-bit DAC | “Accurate” according to the publisher; no details published | Cycle-accurate and measured: 17-bit LFSR, 32-level envelope, measured DAC, MFP timers, alias-free sinc; cross-checked against MiSTer and Hatari; YM mixing Measured or Hatari model, as you choose | Same engine in both | STYM |
| Clocks | Not specified | 2 MHz | AY at several clocks, YM2149 at 2 MHz only | Not stated | Atari ST 2.0053 MHz, Atari STE 2,002,653 Hz (from the STE schematic), ST 2 MHz, ZX, CPC, Custom; default per machine | Synth: the same · Player: the file’s | STYM |
| Other chips | None | None | 14 others in the same plugin: 2A03, SID, POKEY, SN76489, TIA, VIC, TED and more | None | None: the YM2149 and the AY only | The same | chipsounds |
| Polyphony | One voice per instance; the author advises 3 instances at most | A single sound; MONO, CHIP-3, POLY-8 | 8 slots per instance (chips or instruments), polyphony set per slot, 1 by default; the guide advises 4 or 5 voices at once | The 3 channels played over MIDI, one tab per channel; polyphony not stated | Authentic 3ch; Multi-PSG with 2 to 16 YMs, each ST or STE, stereo Master with each PSG left, right or centre; 16 to 64 tracks; 8 notes per step | Synth: Voices Authentic YM (a real YM, one note at a time) or Extended YM (up to 6 voices on the keyboard) | STYM |
| Fidelity to the real ST | Manual envelope or hardware shape, not both | Not stated | No Atari mode; the guide notes that a single hardware envelope serves all three channels | No Atari mode shown | Strict Authentic modes: one DMA per STE, output chain locked to the machine, modern effects greyed out | Synth: the same in Authentic | STYM |
| STE sound | None | None | None | None | STE DMA, full LMC1992 (volumes, mix, bass and treble via Microwire), STE filters on the STE only | Synth: yes · Player: switches to STE by itself for a tune with DMA | STYM |
| VBL tick | Envelope grid speed, no VBL tick | 50, 60, 71, 100, 200, 400 Hz | None; wave sequencer from 10 to 500 BPM or at host tempo | Not stated; Speed setting of the step table | 50, 59.96, 60, 70, 71.2, 100, 200 Hz and Custom from 1 to 1000 Hz to the hundredth | Synth: the same · Player: ST VBL speeds to the hundredth | STYM |

## Sound source

STYM2149 Synth keeps all of STYM2149’s sound source; the Player plays it without editing it.

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 and Synth | Advantage |
| --- | --- | --- | --- | --- | --- | --- |
| Generators | Square, noise, sawtooth and triangle hardware shapes | 8 waveforms: Square, Noise, Square+Noise, Buzzer, Buzz+Square, SID-Voice, Sync-Buzzer, Digi-Wave | 6 sources picked with keyswitches: Square, Long Noise, Hard Wave 1 to 3 (envelope loops), Sync Buzzer | Square, noise and hardware envelope, switched per step (Tone, Noise, Env); Drum Mode | Chip Voice, SID Voice, Sync Buzzer, Buzzer, FM Voice, Chipdrum (Release per drum, hi-hat Choke), Digidrum, DMA STE; Generators menu | STYM |
| Sync Buzzer | “Angel” sync-buzzer, “the least well emulated” according to the author | A Sync-Buzzer waveform | A Sync Buzzer source; CC71 sets the retrigger point | None shown | 16 steps, Hold steps, buzzer FM in semitones, Timer B retriggering the envelope with its own shape; per-step Timer B detune, dxx command | STYM |
| SID Voice | SID button (square + software square) | SID-Voice waveform | None | None shown | Timer-driven SID, waveform lowered by the volume as on the Atari, per-step SID depth and sxx command | STYM |
| Synced square | None | None | None | None | Chip Voice sync square, retriggered by a timer | STYM |
| Timbre | No control | A modulatable Timbre knob (width, shape, formant) | None on the AY (50% square only) | No control | R13 shapes, EP, Hz, Tuning, Timer Wave, SID wave, FM ratios or semitones | STYM (YM520 more direct) |
| Noise | One frequency at a time, noise Bend | Noise Period, Noise Length | Long Noise; mixing square, noise and envelope is announced as “in progress” in the guide | Noise Freq per step; Fixed Noise mode | Period and Attack (noise at the start of the note) in SOURCE | Tie: STYM and YM520 |
| Sub-oscillator | None | -1 or -2 octaves | None; layering possible with several slots | None | -1 or -2 octaves in GENERATOR, in 16 to 64 tracks | Tie: STYM and YM520 |
| Samples | None | Internal Digi-Wave | SFZ instruments imported into a slot; 4-bit sampler through the volume | None | Digidrums and STE DMA loaded from files, 255 + 255; one ST channel per Digidrum, Hxx command; Sample Editor for the Digidrums and the DMA (also imports MP3) with handles, zoom, zero crossings, clean loop, Trim, filters, preview with the Microwire sound, Delete unused, Compact, Fit memory; a track frozen into a 25,033 Hz DMA sample from the Mixer, played back by a DMA track | STYM (SFZ with chipsounds) |
| Project instruments | One sound | One sound | 8 slots per instance | One setting per channel, 3 channels | Up to 4096; Instruments window with Alt + click preview, Remove unused, copy, swap and drag, undo, bank file, search, tags | STYM |

## Pitch, envelope and modulation

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 and Synth | Advantage |
| --- | --- | --- | --- | --- | --- | --- |
| Volume envelope | Tracker-style fader grid, 16 levels, adjustable speed; velocity-sensitive | 16-level ADSR at the VBL tick, velocity in % | Amplitude EG over 16 volume steps | Volume from 0 to 15 on each step of the table | ADSR Chip (ticks) or Smooth (ms), velocity curves | STYM |
| Hardware envelope | Hard and soft buzzers | R13 shape, Buzz Octave/Fine, HW Decay in ms | Three envelope loops as sources (rising, falling, up-down); no adjustable R13 shape | Env Shape and Env Freq on each step | R13 shape, EP, Hz, ramp duration in ms | Tie: STYM and YM520 |
| Pitch | Portamento, Bend | Coarse, Fine, Glide, Pitch Sweep | Pitch EG, portamento, Pitch Bend over ±2 octaves, Scala tunings | Pitch on each step | PITCH frame: Glide, Sweep, Time; Tuning A4; Pitch and Mod wheels on the on-screen keyboards, all moving with the one played | STYM (Scala with chipsounds) |
| Vibrato | Through the LFO | Depth, rate, delay | Through the LFOs of the Modulation tab | No control shown | Vibrato with Delay; chip vibrato of its own cycle (1 to 32 steps, in tone period units), Free run or restarted with each note, Vxx from a given step | STYM |
| LFO | One host-synced LFO | Timbre modulation only | LFOs of the Modulation tab | None shown | Two LFOs per sound, LFO 2 on LFO 1, Cutoff target, phase, Sync, Retrig; Track FX target, one of the 24 settings of the track’s effects; LFO also played by the 68000 routine | STYM |
| Modulation table | None | None | Wave sequencer: spreadsheet-style grid, 12 sequences per instance, 10 to 500 BPM or host tempo | Step table per channel: Tone, Noise, Env, Pan, Volume, Pitch, Noise Freq, Env Shape, Env Freq; adjustable Length and Speed | 128 steps, ±96 semitones, VOL, ENV, EPR, SDP, BFM, TMR rows; a project bank of pitch tables picked by Mxx; SLD with a Period curve; loop point, part played on release, NSE and VOL with their own length and speed, preview, row tools, library | STYM (chipsounds close) |
| Arpeggio | 3 or 4 host-synced notes, first step too short (known bug) | 30 chord modes in one click, speed in ticks | Arpeggiator (loop, once, last held note, 1 to 3 octaves, Sync), wave-sequencer arpeggios, MIDI Delay | None shown | 39-chord arpeggiator, Table mode, tempo down to 1/64; Factory “Arp” sounds on the arpeggiator; Latch, gate, swing, Key sync, Converge, Diverge and Walk modes, 1 to 4 octaves up, down or both, per-step volume, gate and ratchet, library; the track arpeggio also played by the 68000 routine and the Replay BIN, random modes played upwards, without gate, ratchet or swing | STYM (YM520 more direct) |

## Effects

STYM2149 Synth has the Track FX and Master FX windows; the per-step effect rows stay in STYM2149, the only one with a sequencer. The chipsounds column follows the 2015 guide: a recent version may have more.

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 and Synth | Advantage |
| --- | --- | --- | --- | --- | --- | --- |
| Effect order | No effects | Fixed | A single send effect | No effects announced | CHAIN frame: 13 blocks per track, including Gate, 3-band EQ, Bitcrusher, Delay and Width; Chorus, Reverb and Delay on the Master; Bypass, Compressor Mix, per-block bypass and solo, presets, copy and paste, In/Out meters in colour; two effects swapped by dragging; B and S on each slot of the Master chain | STYM |
| Routing | None | One chain for the sound | Send per slot; multiple outputs in VST and AU | Pan on each step; multiple outputs | TRACK FX and MASTER FX, Insert and Send per track, send bus; per-step effects (FX and SND rows) in STYM2149; Master FX greyed out in Authentic and Multi-PSG; Mastering page on the Master (EQ, multiband, Width and mono bass, true-peak limiter) in a chosen order, second send bus (Reverb B), spectrum analyser with the EQ curve and the multiband bands editable on it, goniometer, level-matched A/B | STYM |
| Drive | None | Filter drive | None | None | DRIVE: Saturation, Overdrive, Distortion, Fuzz | STYM |
| Filter | None | LP12, BP12, HP12, LP24, resonance, envelope, key tracking | None on the AY (only on the M5232 chip) | None | Off, LP12, LP24, BP12, HP12, Notch, Comb; per-track envelope and key tracking | STYM |
| Phaser, Flanger | None | Absent | None | None | Phaser and Flanger, tempo Sync | STYM |
| Tape saturation | None | Tape | None | None | Tape: Drive, Wow | Tie: STYM and YM520 |
| Chorus | None | Juno I, II, I+II, Ensemble | None | None | Free, Slow, Fast, Slow+Fast, Ensemble, tempo Sync | Tie: STYM and YM520 (YM520’s colours better known) |
| Echo and Delay | None | Synced delay, ping-pong, tone | MIDI Delay: echoes by replayed notes, Sync | None | Track Echo, also active in Authentic; ping-pong Delay in the send bus; Echo also played by the 68000 routine | STYM |
| Reverb | None | Plate: Mix, Size, Damping | Ambience | None | Stereo Reverb in the send bus; a second one, Reverb B | Tie: STYM, YM520 and chipsounds |
| Compressor | None | Punch, gain-reduction meter | None | None | Threshold, Ratio, Attack, Release, Makeup; gain reduction as a bar or a needle; external key taken from another track, levels in colour | STYM |

## Sounds, presets and demo songs

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Advantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Factory sounds | None; a 30-sound FXP bank published separately by a magazine | 128 (Init + 127) by family | Factory snapshots (multi-slot settings) and wave-sequencer presets; number not published | Preset system; number not published | 1024 original sounds, palette of the 4 melodic generators, submenu per generator; a * marks those Authentic does not play in full; read from the Assets folder | Synth: all 1024 | STYM |
| Host programs | None | “Factory Sounds” list | .aria snapshots; Native Instruments NKS format | Not stated | Program list in VST2, VST3, CLAP, LV2 | Synth: the same | Tie: STYM, YM520 and chipsounds (NKS as well with chipsounds) |
| Browsing | None | Patch Bank grid, Previous, Next | Snapshot list visible in every tab | Previous and next preset, Save, Load, Copy, Paste | Patches window, Factory button; Edit > Sound: Previous, Next; preview without loading, Compare, categories, favourites, type-ahead search, sorting, Duplicate and undo; a User entry in the sound menu: the library’s sounds, favourites first, by category | Synth: the same | STYM (YM520’s grid faster) |
| Init and random | None | Init, Random | Not documented | None shown | Init, bounded and undoable Randomize | Synth: the same | Tie: STYM and YM520 |
| Demo songs | None | None | None | Three audio demos on its page, outside the plugin | Six tunes, File > Demo songs: Jade Lancer, Frost Moon (pure ST), Red Quartz (STE) and Binary Star (Multi-PSG, ST and STE) in Authentic YM, Neon Tide and Pulse Engine in Extended YM (16 ch); also played by the information box, in random order; named and coloured tracks, and automation: Master filter opening and closing, choirs fading in, vibrato opening up, panning swinging from side to side | Synth: no, it has no sequencer; scrolling texts of their own for the Synth and the Player | STYM |

## Composition

Composition is the area where the four competitors have nothing, apart from chipsounds' wave sequencer. It stays in STYM2149 alone, with song automation, the Session view and polymetry.

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Advantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Piano Roll | None | None | None | None | 256 patterns in 32 banks, Song; Repeat, Mutate, Random in scale, ramps with Alt + drag, zoom 64 to 256 steps; pattern preview, GEN submenu; keyboard column that sounds and picks the pitch, copy with Ctrl + drag, Legato, fixed length, retrograde, inversion, stretch ×2 and ÷2, transposition by scale degree, humanise, Fold to the scale or to the notes used, chord names and degrees I to VII, chord written out as an arpeggio, selection loop, ghost note that opens its track; grid and overview across the full width, neighbouring patterns visible in Centered; a note held past the end of a pattern goes on into the next; the cursor frames the whole held note | Synth: no · Player: plays projects | STYM |
| Euclidean generator | None | None | None | None | Floating Euclid window with 4 layers and 64 steps, preview circle, probability and accent curve, one colour per layer, preview at the pattern’s tempo, OK and Cancel | Synth: no | STYM |
| Polymetry | None | None | None | None | Each track with its own length (up to 256 steps) and division; Polymetry window with length in steps, beats or bars, phase, restart point, presets, favourites, realignment, preview and progress of each loop; shown on the Sequencer window’s blocks and overview and in every Tracker mode; also played by the 68000 routine | Synth: no | STYM |
| Step commands | None | None | None | None | bxx, txx, gxx, lxx, rxx, mxx for the STE sound; sxx SID depth, dxx Timer B detune, uxx Strum, vxx Step volume (Subtracted or Scaled), Mxx pitch table, Vxx chip vibrato step; Commands box with GEM check boxes; FX menu “abbreviation - code - explanation”, Jxx for the arpeggio | Synth: no | STYM |
| Tracker | None (screen borrowed from Music Mon 2) | None | None | None | 8 notes per step, up to 8 effect columns, tracker shortcuts, live recording, blocks, 3-digit INS; find and replace, block fades and VOL in %, reverse, paste flood, Alt + wheel on values, go to row and bookmarks, Song order list, command help, clone a pattern, render a block to a DMA sample; meters, Octave and Step, column tooltips, < > buttons; collapse a track to its note column; fixed cursor in Centered, with the Song’s neighbouring patterns on either side; Song entry settings in the track header and AUTO columns for the curves; columns in the tracks' colours; Song/Session order column; Digidrum and DMA columns hidden while no sample is loaded; Audition Off, Track or Row and Merge Digi in the toolbar; CH column of the Digidrum track, the YM channel of each hit, editable; the host’s notes shown live and Capture host in a plugin; Merge Digi: the Digidrum hits in their voice’s column, with their INS, VOL and commands editable; Digidrum or Note priority, the element not played greyed and struck through | Synth: no | STYM |
| Arrangement | None | None | None | None | Sequencer window (Ctrl+H): the Song on a timeline; multi-selection and lasso, keyboard editing, loop range, markers, zoom, meters and track colours, track and block menus; Play resumes where it stopped; automation lanes under their track or all at the bottom, a button to show or hide them, Value... on a point, a click in Bars jumps during playback; overview of the whole Song; Loop from Loop point or Start, saved in the project; BPM and TK sliders in the row headers; Song window: durations and positions, multi-selection, per-entry transposition (A1+3), pattern names and colours, sections and selection loop, usages and replacement, drag from the list, WAV render of a range, scrolling and zoom, GEM scroll bar beyond six rows of blocks; Song entries dragged from one window to another; New pattern in the entries’ menus and the toolbars; per-track pattern variations | Synth: no | STYM |
| Song automation | Host only | Host only | Host, first slot only | Not stated | Curves over the Song’s time for any setting and the tempo, with Linear, Smooth (monotone spline), Hold or Curve segments. In Authentic 3ch and Multi-PSG: values per Song entry (tempo, volume, GAT, SRC, vibrato, envelope, STE sound…) and curves limited to the settings the 68000 routine plays, one value per step, written into the pattern rows on export. The step command wins over the curve, which is then shown dotted; automation lanes in the Sequencer window | Synth: host automation only | STYM |
| Session view | None | None | None | None | Session window (Ctrl+W): one column per track, one row per scene, each clip a pattern, which can be named; scene launch, Stop all, Quantize, Record, Follow Song, Song button; cells in four sizes, as many tracks and patterns as the window holds, a clip filling up as it plays in its track’s colour; scene menu (launch, stop, copy, cut, paste, clear, duplicate, open in the Piano Roll or the Tracker, add to the Song); fixed length for recorded clips; vertical or horizontal layout, with the Song as a column on the left with its own scroll bar; Merge Digi as in the Tracker. Grid controllers as in Ableton Live: scene and track buttons, Stop, Mute, Solo and Arm modes, Volume, Pan and Sends faders, Shift, Delete, Duplicate, Quantize, Record; Launchpad (including the Pro MK3), Push 1 to 3, APC mini, APC mini mk2 and APC40 mkII, Akai Fire as in FL Studio with its screen, Maschine, Exquis; pads in the tracks' colours, clips pulsing at the tempo, on patterns even with Session closed, or on the Chipdrums and Digidrums; the grid follows the window in front (Session clips, Piano Roll steps, Tracker rows, Sequencer arrangement) or becomes a keyboard in scales, with note repeat, 4 x 4 drums and pad aftertouch; two identical grids joined into one; BPM and TK sliders in its bar, played from the computer keyboard, track colours in the Order | Synth: no | STYM |
| Input | Grid faders | MIDI keyboard | On-screen keyboard, MIDI, keyswitches to change source | On-screen keyboard (C2 to C6), MIDI | Keyboard or pads under the Piano Roll and the Tracker, Pitch and Mod wheels, Oct - / Oct +, Latch, Layer, computer keyboard, MIDI chords; metronome; 1- or 2-bar count-in before recording; white keys on patterns and black keys on banks, on any MIDI keyboard; Capture: notes played without recording written into the pattern | Synth: keyboard and pads of the main window | STYM |
| Several songs | None | None | None | None | Several Songs per project; import of several subsongs, one Song each; several projects in the application; Projects menu and one icon per project on the desktop, dragged onto a floppy disk to save it or onto the trash to close it | Synth: no | STYM |
| Target format | Not applicable | Not applicable | Not applicable | Not applicable | Project limited to what maxYMiser, TTrak, YM-Tracker or Arkos Tracker can export | Synth: no | STYM |

## Files

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Advantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Import | None | None | SFZ instruments, Scala tunings; no music files | None announced | YM, SNDH, SC68, MIDI, maxYMiser, YM-Tracker, TTrak, Arkos Tracker, XM, MOD, S3M, OKT, Quartet (.4v score and .set samples, and SNDH converted from Quartet), as editable patterns; a MIDI import box that picks each channel’s track and names the tracks after the channels; a MIDI file dropped on the Tracker or the Piano Roll writes its notes there; PT3 modules (Pro Tracker 3, Vortex Tracker II) and VGM files of an AY or a YM2149; reading back a Replay BIN or a .SYR module written by STYM2149, DMA and Digidrum tracks included; maxYMiser’s U command in full, with Master volume and balance; title, author, year, ripper and converter carried into the project header, which takes the tune’s name; no VTX or AY | Synth: Preset and Drum kit only · Player: opens these files to play them | STYM |
| Import fidelity | Not applicable | Not applicable | Not applicable | Not applicable | SNDH: 99.994% of frames exact over 11,758 subsongs; SC68 at its own rate or 50 Hz; groove for fractional steps; tempo, resolution and time signature estimated on import, right for 100 of the 118 tunes judged by ear (85%) and 91% above the confidence threshold; number of instruments capped as chosen, All, 128, 64 or 32, and fewer instruments written: vibrato, slides and pitch figures handed to the chip vibrato, the bank of pitch tables with Mxx, N frames out of M and the volume held on tied steps, all played by the 68000 routine; legato on fractional grids only where playback stays identical; loops found by capture over up to 10 minutes, across a vibrato at another phase, the loop point on a step; PT3 and VGM checked on synthetic files only | Not applicable | STYM |
| Song export | None | None | Audio render of a MIDI file in the application | None announced | YM, YM3, YM6, SNDH written as the SNDH 2.2 specification says (headers kept in the project), SC68 as its format specification says, MIDI, maxYMiser, YM-Tracker, TTrak, Arkos Tracker 3; WAV, stems, registers; Song in WAV, FLAC or MP3 with Length in Time or Loops, Loop from and Fade out; WAV render of a Song range; automation written per step into the pattern rows for Authentic exports; 68000 load estimated in TIK and in % of a VBL of an 8 MHz ST for SNDH, SC68 and Replay BIN; SNDH, SC68 and YM6 headers taken from Projects > Project info; files named after the tune’s title | Synth: Recorder · Player: WAV, FLAC, MP3, also on the command line | STYM |
| Replay on a real ST | None | None | None | None | STYMREPL 68000 routine (.SYR module, MIT), 4 variants with or without Digidrums and DMA, embedded in the SNDH export; Replay BIN export in one block, played by the calling program, timer C or the VBL, the parts of the routine chosen with GEM check boxes, greyed out when the tune does not use them; the routine also plays Echo, LFO, SLD with its Period curve, RTG, on the DMA tracks too, the YM Pad, the track arpeggio, the chip vibrato, the pitch-table bank, the Step volume, automation per Song entry, Digidrum or Note priority and the note held under a Digidrum hit, each part under its own EQU; a Routine made to measure box, ticked by default: a built-in 68000 assembler, byte for byte the same as GNU as, assembles the routine without the parts the tune does not use (Frost Moon’s Replay BIN goes from 21 to 14 KB); Multi-PSG on several STs or STEs, or emulators (Hatari, Steem, Aranym, MiST, MiSTer FPGA, ...), linked over MIDI: PSG 0 sends one sync byte per frame, the others play their frame when it arrives; full export (pointer table, PSG chosen on each Atari) or specific (a single PSG, for a 520 ST); polymetry under the POLY EQU; Export greyed out without the MFP timer the tune needs | Synth: no | STYM |

## Player

STYM2149’s Player view and the STYM2149 Player application share the same code: each row applies to both, except the last. STYM2149 Synth has no player. chipsounds only reads MIDI files. STYM2149 also reads VGM files of an AY or a YM2149.

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | Player view and STYM2149 Player | Advantage |
| --- | --- | --- | --- | --- | --- | --- |
| Files read | None | None | Standard MIDI files, in the application only | None | YM, SNDH, SC68 (AtariAudio machine and built-in sc68 replays, 1,174 Atari files out of 1,182 in the modland corpus), MOD, XM, S3M, OKT modules, Quartet songs (played as on the ST, mixed for the YM), STYM2149 projects (title and composer of their header, the length of a pass saved in them), STYM2149 Replay BINs and .SYR modules, M3U lists; PT3 modules and VGM files of an AY or a YM2149, checked on synthetic files only; the length of an SNDH without a length tag measured on loading | STYM |
| Playback | None | None | Play, Stop, progress bar | None | Transport, position, Speed (ST VBL speeds to the hundredth, Custom from 25 to 400%), Pitch, Volume and Mute (on the sound only, after the oscilloscope and the spectrum), Peak (target from +6 to -6 dB) or Loudness (Broadcast, Podcast, Streaming, Loud) normalisation; Sleep timer, in minutes of your choice or after N titles; voices A, B, C and DMA, and VOICES for Multi-PSG (PSG chosen) and 16 to 64 channels with T/N/E/D marks; Digidrum meter; oscilloscope; register monitor; Atari monitor speaker; switches to STE by itself for a tune with DMA; YM mixing Measured or Hatari; twelve listening tools, including M and S per voice A, B, C and DMA; Loop from and A-B loop while listening, in the window as in the view; stereo spectrum analyser with L and R on the STE; To Studio imports the tune played into a new project, without stopping playback; tunes and playlists dropped on the desktop become shortcuts; in Color, raised LEDs and green-phosphor oscilloscopes | STYM |
| Playlist | None | None | None | None | Recursive folders, subsongs, Random per subsong, sorting, Move up/down of a single subsong, cross-fade, Fade out/in, also on Previous, Next and Begin, number of passes with Loop (Pass 2 / 3), for all or title by title in the Loops column, loop point, a title’s Information, History of the subsongs played, M3U | STYM |
| Audio export | None | None | Audio recorder and offline render of a MIDI file | None | Tagged WAV, FLAC, MP3 (title, author, genre), Length in Time or whole Loops, then the fade; Raw: the chip’s output flat, or by default the sound as the Player plays it; Record all for the whole list, title by title, as one mix or from a folder; normalisation by ReplayGain tags or in the sound | STYM |
| STYM2149 Player application | Not applicable | Not applicable | Not applicable | Not applicable | Normal, Compact (default) and Mini views (three lines, next title, Always on top) in Options > View, icon with a Play badge, separate settings; single instance, a double click opens the file in the running one; file associations on Windows and Linux; stym2149-player-cli plays, lists or exports without a window, with subsong, loops, speed, machine, volume table and fade, shuffled lists (--shuffle), a start at title N and a written list, numbered, with its total length; full screen keeps the Player view | STYM |

## MIDI, mixing and interface

| Area | ymVST v1.0 (2003) | YM520 v1.3 | Plogue chipsounds 1.981 | AYUNA (2026) | STYM2149 | Synth · Player | Advantage |
| --- | --- | --- | --- | --- | --- | --- | --- |
| MIDI | Controllers on every setting, “never tested” according to the author | Pitch Bend, Mod Wheel, Sustain | One MIDI channel per slot, keyswitches, CCs on the settings | The 3 channels played over MIDI; nothing else stated | MPE (a controller’s keyboard keeps its channel, slide on the pitch), aftertouch, pedal, Program Change, MIDI monitor; full MIDI learn, with a MIDI map window by window or by controller and the port of each binding, channel, range and direction, soft takeover, relative encoders, 14-bit CCs and NRPNs, toggle buttons, feedback to the controller, learned menus and commands; 47 factory controller files (Novation, Akai, Ableton, Native Instruments, KORG, Arturia, Behringer, Yamaha, Exquis), including the Launchkey, FLkey, Komplete Kontrol and Launch Control XL 3 in their DAW mode, and a generic keyboard; controllers described by a controller.json file and a Lua script, reloaded as soon as they change, exchanged as a single .stymctl file; Settings > Controllers tab: several controllers at once, each on its own port and, if wanted, dedicated to one or more windows, ports and roles kept with the project, active with the plugin window closed, knob pages with a bubble, the controller’s screen naming what its encoders move, pad-by-pad check, learning an unknown grid or keyboard, and developer options (file status, script, lights) hidden by default; MIDI monitor that copies and exports as text, whole SysEx included | Synth: the same, with files for Launchkey, FLkey and Komplete Kontrol keyboards | STYM |
| Automation | SynthEdit parameters | About 56 parameters | Through MIDI CCs; the host automates only the first slot (2015 guide) | Not stated | 2,285 host parameters with stable IDs, effects included; in addition, the Song’s own automation and its lanes in the Sequencer window, which a controller’s knobs, faders and V-Pots write while recording (see Composition) | Synth: the same | STYM |
| Mixing | None | Volume, L/R meters in dB | Mixer tab: 8 slots, volume, send; multiple outputs | Pan and volume on each step; multiple outputs | Stereo mixer per track, one strip per PSG in Multi-PSG, Mono, FX button; a linear Master, true to the ST’s level at 100%, and the application’s Output apart; stereo Master and L, R or L+R output per PSG; strips tinted with the track’s colour, exclusive solo and M/S in one gesture, peaks in dB, rename, narrow strips, pre-fader Send, LUFS; levels in colour; YM voices in Mono, ABC or ACB on the Master, per PSG in Multi-PSG; track scopes and stereo scope, Width slider; Master Scope window; per-track spectrum; Mixer driven by a full Mackie Control surface, with XT extender and V-Pot modes (X-Touch, iCON, QCon, FaderPort…), by banks of 8 tracks from the Launch Control XL, nanoKONTROL, Launchkey, FLkey and Motif ES, or by the Remote mode of the Motif ES, XS, XF, MOX and MOXF; freeze a track into a DMA sample | Synth: no Mixer · Player: Volume and Mute | STYM |
| Style | Music Mon 2 screen (Atari), no rotary knobs | GEM pastiche, Floppy and Trash | Plogue’s ARIA player, XML skins | One screen of blue panels, Channel 1 to 3 tabs, waveform preview | GEM desktop after the TOS, EmuTOS font, TOS 1.04 icons, GEM alerts, audio and MIDI settings in GEM, GEM scroll bars; Color mode, Monochrome (ST) by default or Color (Falcon), the raised grey of TOS 4 on the Falcon’s cyan desktop; keyboards, wheels, LEDs, segment analysers and green-phosphor oscilloscopes in Color; Fuji, File, Projects, Generators, Edit, Options, Windows menu bar; windows iconified on the desktop and project icons on the desktop; GEM check boxes for every yes/no choice | The same, Color mode included | STYM |
| Size and views | Fixed screen | Fixed 1080 × 700 screen | Five tabs (Mixer, Controls, Modulation, Effects, Settings), optional small skin | A single screen; resizing not stated | Resizable desktop, Synth, Studio and Player views, compact view; tabbed Settings, resizable Tracker and Piano Roll; full screen with F11; Options > Zoom from 50 to 200%, remembered separately in a window and in full screen; tabbed Shortcuts and editable Ctrl shortcuts; OK and Cancel in the editing windows; animations at 60 frames per second; a window taller than the screen scrolls, and so does a menu too long; zooms too large for the screen greyed out; keys and wheels drawn from pictures of the Assets folder; mouse wheel on every slider and fader; the project’s title in the editing windows’ titles | Synth: compact view by default · Player: Compact view by default, Normal or Mini | STYM |
| Saving | Host only | Host only | Snapshots; autosave not documented | By the host; Save and Load presets | The application saves the project every 1 to 10 minutes (5 by default) and offers it at the next start after a crash; in a plugin, the host takes care of it; compact .stym files packed with deflate, holding the length of a pass: the Authentic 3ch demos take 4 to 16 KB, on a floppy disk | Synth: the same in the application | STYM |
| Languages | English | English | English | English | Tooltips in EN, FR, DE, ES, PT, IT | The same | STYM |
| Preview in the host | None | VST3 Snapshot image | NKS | Not stated | VST3 Snapshot image | Synth: not checked | Tie: STYM and YM520 (VST3 Snapshot image) |

## Strengths of ymVST

- The Atari tracker spirit: screen borrowed from Music Mon 2, envelope as a 16-level fader grid, no rotary knobs.
- Typical ST effects: SID, hard and soft buzzers, sync-buzzer, host-synced arpeggio.
- Free, unprotected, very light: a 670 KB DLL, no installer.
- Considered faithful for its time: a KVR user calls it “probably one of the most accurate”.

## Weaknesses of ymVST

- Abandoned since 2003: v1.0, and the author says there will “probably not” be a new version.
- Windows 32-bit and VST2 only; no longer works in some hosts (Studio One, Sk@le).
- One voice per instance, one noise frequency at a time.
- Approximate emulation by the author’s own admission: noise 85% accurate, audible aliasing, linear hardware shapes.
- No effects, no factory sounds, no files.
- Known bugs: first arpeggio step too short, MIDI controllers never tested.

## Strengths of YM520

- Immediate to use: a single sound, every setting on one screen, no notion of track, mode or window. STYM2149 Synth aims at the same use.
- Timbre in one knob: a single control whose label changes with the waveform (width, shape, formant), with its own modulation.
- Chord arpeggios in one click: 30 named modes (OCT, MAJ, MIN…), without going through an arpeggiator.
- Well-known chorus colours: Juno I, II, I+II.
- Patch Bank grid: 128 sounds visible at once, one click to load.
- Lightness and availability: a 336 KB DLL, downloadable today.

## Weaknesses of YM520

- Windows and VST3 only, although the screen claims VST2 and AU.
- Fidelity not demonstrated: fixed 2 MHz clock, exact tuning as a mere checkbox.
- Mono-timbral: one sound per instance, one chip, no STE sound.
- No composition and no files: no sequencer, import, export, player or replay on a real ST.
- No real samples: Digi-Wave is internal.
- Effects in a fixed chain: no Phaser, Flanger, Drive types, send bus or per-track effects.
- Poor modulation: a vibrato and the Timbre modulation.
- Basic MIDI: no MPE, aftertouch, Program Change or MIDI learn.
- Fixed 1080 × 700 interface, English only; closed source, no documentation.

## Strengths of Plogue chipsounds

- Fifteen chips in a single plugin, with their variants: a YM2149 can be mixed with a NES, a SID or a POKEY in the same instance.
- Chips recorded and analysed on the hardware by Plogue; logarithmic 4-bit DAC.
- Sync Buzzer and three Hard Waves ready to play from the keyboard, with the Sync Buzzer retrigger set by CC71.
- Wave sequencer (12 sequences in a spreadsheet-style grid), arpeggiator and MIDI Delay for the classic chip-music tricks.
- Commercial product sold and maintained since 2009: Windows, native macOS on Apple Silicon, Linux; VST3, CLAP, AU, AAX, NKS.

## Weaknesses of Plogue chipsounds

- Listed as “legacy” by Plogue.
- YM2149 at 2 MHz only; no Atari mode, no STE or DMA sound.
- Six sources for the AY; the square, noise and envelope mix that AY musicians use has been announced as “in progress” since 2009.
- No SID Voice, Digidrums, timers or YM-specific modulation table.
- No composition and no Atari files: no sequencer, no YM or SNDH import or export, no replay on an ST; a simple MIDI file player.
- A reverb as the only effect on the AY (2015 guide).
- Paid, closed source, non-transferable licence; the host automates only the first slot (2015 guide).

## Strengths of AYUNA

- The cheapest of the paid ones: $8.99 ($14.99 struck through), against $75 for chipsounds.
- A step table per channel, tracker-style: each step sets tone, noise, envelope, pan, volume, pitch, noise frequency, and envelope shape and frequency; adjustable length and speed.
- The chip’s three channels, each in its own tab and played over MIDI; multiple outputs.
- Drum Mode and Fixed Noise for drums; presets with Save, Load, Copy and Paste; an on-screen keyboard.
- Brand new: released on 12 November 2026, with three demos online, including a Tetris (MSX).

## Weaknesses of AYUNA

- Windows and VST3 only; no standalone application, macOS or Linux announced.
- Undocumented fidelity: no clocks, volume table or machine announced; no Atari mode, no STE sound.
- Basic sources: square, noise and envelope; no Sync Buzzer, SID Voice, samples or timbre.
- No effects, LFO or arpeggiator announced.
- No composition and no files: no sequencer, import, export, player or replay on an ST.
- No manual, licence or version number published; all rights reserved.

## Strengths of the STYM2149 family

- Three programs on one codebase: the full STYM2149, STYM2149 Synth for those who want a simple instrument, STYM2149 Player to listen and export; projects move from one to another, and the Suite installs them in one go on Windows, program by program and plugin by plugin.
- Measured and cross-checked fidelity: cycle-accurate emulation checked against AtariAudio, ym2149-rs, MiSTer and Hatari; ST and STE clocks from the schematics; strict Authentic modes; Hatari mixing as an option.
- From 1 to 16 chips: Authentic 3ch, mixed ST/STE Multi-PSG with a stereo Master, up to 64 tracks in the studio, for 1.81% of one core in 64 ch; and Multi-PSG played back by real Ataris or emulators linked over MIDI.
- Full STE sound: DMA, LMC1992 with volumes, mix, bass and treble, STE filters; a track can even be frozen into a DMA sample.
- Advanced generators: 16-step Sync Buzzer with FM and Timer B, SID with per-step depth, Sync square, FM Voice, Digidrums and DMA with their editors.
- A modern synth in the studio: 7-type filter, sub-oscillator, Drive, two LFOs that also modulate the track effects, reorderable 13-block effect chain (Gate, EQ, Bitcrusher and Width included), two send buses, a mastering page with an analyser on which the EQ is edited, per-step effects.
- 1024 factory sounds visible in the host, and six demo songs, with named tracks, colours and automation, showing Authentic YM (ST, STE, Multi-PSG) and Extended YM.
- Complete composition: Piano Roll with its musical tools (degrees, Fold, chords as arpeggios, humanise), Tracker and its tools (find and replace, fades, bookmarks, render to DMA), per-track polymetry with its window, 4-layer Euclidean generator, Song and Sequencer window with loop, markers, sections, per-track variations and automation lanes.
- The only one of the five to automate the song itself: curves in every mode, faithful to the 68000 routine in Authentic; and a Session view driven by grid controllers as in Ableton Live or FL Studio, with pads in the tracks' colours, the grid following the window in front.
- The widest control: full MIDI learn (NRPN, 14-bit CCs, relative encoders, feedback to the controller), 47 factory controller files and a generic keyboard, several controllers at once, each dedicated to a window if wanted, note repeat, scales and 4 x 4 drums on the grids, controllers described by JSON and Lua files anyone can write and exchange, Mixer on a full Mackie Control surface, and a MIDI controllers manual.
- Atari ecosystem: import and export of YM, SNDH, SC68, maxYMiser, YM-Tracker, TTrak, Arkos Tracker; PT3, VGM and Quartet import; SNDH 99.994% exact, imported with few instruments; tempo and loops found on import; a 68000 routine that also plays Echo, LFO, SLD, RTG, the YM Pad, the arpeggio, the chip vibrato, pitch tables, automation and polymetry, assembled to measure for each Replay BIN by a built-in 68000 assembler; Replay BIN read back as a project and played by the Player; SNDH and SC68 exports true to their specifications; compressed projects that fit on a floppy disk; 68000 load quantified on export; project header (title, authors, year) carried into exports.
- A complete player, built in and standalone, that also reads SC68, PT3, VGM and Quartet, shows the voices of every chip in Multi-PSG and 16 to 64 channels, with twelve listening tools, A-B loop, passes per title, ReplayGain normalisation, Mini view, Sleep timer, To Studio without stopping playback, tagged audio export, file associations and a command line.
- Wide availability: five plugin formats (VST2, VST3, CLAP, LV2 on Linux, AU on macOS) and a standalone application, Windows 64 and 32-bit, Linux DEB and RPM, and macOS universal (Apple Silicon and Intel) for all three programs; lightened plugin, resources in a separate Assets folder.
- Open and validated: code under AGPLv3, the Replay BIN’s 68000 routines (STYMREPL) and the .SYR format under MIT, free inside exported music, demo songs under CC BY-NC-SA 4.0; FR and EN manuals in PDF, the MIDI controllers manual included, and man pages, tooltips in six languages, pluginval level 10, sanitizers, continuous integration on Windows and Linux.
- Comfortable to work with: autosave and recovery after a crash, editable shortcuts, 50 to 200% zoom, several projects as icons on the desktop.
- Two colour modes: the ST’s monochrome GEM, or the raised grey of the Falcon’s TOS 4 on its cyan desktop.

## Weaknesses of the STYM2149 family

- A single chip type, the YM2149 and the AY: no SID, NES or POKEY, which chipsounds gathers in one plugin.
- An even steeper learning curve with automation, the Session view, polymetry, full MIDI learn, the controllers’ settings and richer editing windows: modes, Multi-PSG, generators, command rows, windows. STYM2149 Synth reduces the screen, but keeps every setting of the Synth view.
- No one-knob timbre; chords go through the arpeggiator (39 chords) or the Piano Roll’s chord written out as an arpeggio, not through a single button as on YM520.
- Modern effects absent in Authentic and Multi-PSG, by choice of fidelity; there, automation curves are limited to the settings the routine plays, one value per step.
- Even lightened, much heavier than the 336 KB (YM520) and 670 KB (ymVST) DLLs: the application still weighs nearly 30 MB.
- Incomplete imports: 0.006% of SNDH frames wrong, 8 SC68 files out of 1,182 that do not play, 4 of which sc68 plays; PT3 and VGM checked on synthetic files only; no VTX or AY.
- Controllers barely tried on the hardware yet: the Akai Fire and the Launchpad Pro MK3 are tested, 14 other files are still to be tried and the remaining 31 are written from their makers’ guides; none is guaranteed.

## Sources

- ymVST: [original page and FAQ (preromanbritain.com)](http://preromanbritain.com/ymvst/), [MyAtari, December 2003](https://ftp.pigwa.net/upload/Russ's%20Shared%20Atari%20Files/ST/Online%20Magazines/dec2003/atarivst.htm), [KVR Audio](https://kvraudio.com/product/ymvst_by_gwem), [plugins4free](https://plugins4free.com/plugin/260/)
- Plogue chipsounds: [product page (plogue.com)](https://www.plogue.com/products/chipsounds.html), [KVR Audio entry](https://www.kvraudio.com/product/chipsounds-by-plogue), [guide v1.877 (PDF)](https://s3.amazonaws.com/chipsounds/chipsounds_guide.pdf)
- AYUNA: [product page (nezudex.com)](https://www.nezudex.com/ayuna), [NEZUDEX news](https://www.nezudex.com/news), read on 3 December 2026
- YM520: the v1.3 zip, analysed, then run on 7 December 2026 (comparison confirmed)
- STYM2149: its source code as of 28 December 2026 (version 0.9.0)
