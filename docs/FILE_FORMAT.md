# STYM2149 file format

This document describes the binary format that STYM2149 writes for the host's saved state and for the files of
**File > Load / Save / Save as**: projects (`.stym`), presets (`.stympre`), patterns (`.stympat`), Songs (`.stymsng`) and Chipdrum kits
(`.stymkit`), and for the configurations of the standalone application (`.stymcfg`, File > Configuration). STYM2149 writes and reads no other project file: the JSON files of the prototype are gone;
only the Patches library stays in JSON (its entries: `name`, `patch`, `arp`, and `category`, `fav` and `date`).

The reference implementation is `src/plugincore/src/State.cpp` (`encodeState`, `decodeState`) and
`src/plugincore/src/ProjectFiles.cpp` (`encodeNativeFile`, `readNativeFile`).

## Conventions

- Every number is little-endian.
- `u8`, `u16`, `u32`, `u64`: unsigned integers of 8, 16, 32 and 64 bits. `i8`, `i16`: signed (two's complement).
- `f32`, `f64`: IEEE 754 single and double precision.
- `N × t`: N values of type `t` in a row.
- Text is ASCII, or UTF-8 where it says so, with no terminating zero; its length comes before it.
- `[...]` marks a field that may be missing at the end of its chunk: older versions did not write it, and a reader
  takes its default value when it is missing.

## Header

| Offset | Type      | Field                                                                    |
|-------:|-----------|--------------------------------------------------------------------------|
|      0 | 4 × u8    | Magic `"STYM"` (`53 54 59 4D`)                                           |
|      4 | u16       | Format version: 1                                                        |
|      6 | u16       | Flags. Bits 0 to 3: kind of the content (below). Bit 4: packed. Bits 5 to 15: reserved, 0 |
|      8 | chunks    | Chunks until the end of the file; when packed, see below                 |

**Packed** (bit 4 set, written by every save, Indus, 14/12/2026: « Les fichiers sont beaucoup trop gros
pour un ST et les faire tenir sur des disquettes 3,5" »): at offset 8, a u32 gives the size of the chunks unpacked,
then a raw deflate stream (RFC 1951, no zlib or gzip header) holds them. A reader unpacks the stream, checks that it
gives exactly that size, then reads the chunks as below. The stream uses only the standard deflate blocks, so a
68000 inflater reads it. A reader also accepts the chunks unpacked (bit 4 clear).

Saved compact as well: `PARM` holds only the parameters that differ from their default, `TRKX` only the
tracks whose settings differ from a new project's, and each `INST` entry only the patch settings that differ from a
new track's. The demo songs fell from 99-280 KB to 4-93 KB (Red Quartz: 119 547 to 12 397 bytes), a new project to
under 1 KB.

Kind of the content (bits 0 to 3 of the flags):

| Value | Kind                          | Extension  | Chunks written                                   |
|------:|-------------------------------|------------|--------------------------------------------------|
|     0 | Host state, or a project file | `.stym`    | all of them (below); a project file has no `RECD` or `RSYN` |
|     0 | Configuration (standalone)    | `.stymcfg` | the host state, `RECD` and `RSYN` included        |
|     1 | Pattern                       | `.stympat` | `PATN`, with the pattern alone as pattern 0       |
|     2 | Song                          | `.stymsng` | `INFO` (the tags), `LENG`, `SEQS`, `PATN` (the created patterns), `SONG`, `SNGX`, `SNGS` (every Song with its name), `AUTO` (their curves) |
|     3 | Chipdrum kit                  | `.stymkit` | `KIT `                                           |
|     4 | Preset | `.stympre` | those of a project file with the patterns, Songs, curves and tags of a new project, then `PRST` |

The host's state and a project file are the same blob: a project file is the state without the register recorder
take. A configuration of the standalone application is the host's state itself, written as it is; its load
accepts a project file too. Versions of STYM2149 that came before the kinds wrote 0 in the flags, so their states read as kind 0.

## Chunks

Each chunk is:

| Type       | Field                                        |
|------------|----------------------------------------------|
| 4 × u8     | Identifier (fourcc), such as `PARM`          |
| u32        | Length of the content, in bytes              |
| length × u8| Content                                      |

Chunks are written in the order of the list below. Optional chunks are written only when their content differs from
the default, so a project that does not use a feature gives the same bytes as the version before that feature.

### LENG: the length of one pass (project and Song files only, optional)

Written after `INFO` in a project or a Song file saved by STYM2149, once the length is measured (in the background, a
moment after the Save; the file is written again with it when it still holds what was saved; quitting waits for it, 10 s at most). It is the length the
Players give it: its Song from its first entry, Loop jumps unrolled, or its current pattern once without a Song. Never
in the host's state, a pattern, a kit or a preset. A reader without it measures the project, as before.

| Type      | Field                                                 |
|-----------|-------------------------------------------------------|
| u32       | Length of one pass, in frames of 50 Hz (more than 0)  |
| u32       | Frame where its loop point is first reached           |
| u32       | Count of the playable Song entries, then per entry:   |
| u32       | the frame where it is first reached                   |
| u32       | Count of the marks (one a second), then per mark:     |
| 3 × i32   | its Song entry, its step over the entry's repeats, the pass of the jump around it |
| 2 × u32   | The replay tick it was measured at: the parameters VBL rate and VBL Hz |

A chunk cut short is ignored whole (one without the replay tick reads as measured at 50 Hz). A Song file is played over
the current project's parameters: its length is taken only when that project has the same replay tick, else measured.

### PARM: parameter values

| Type      | Field                                                 |
|-----------|-------------------------------------------------------|
| u32       | Count of the parameters written: only those that differ from their default |
| per parameter: | |
| u16       | Length of the identifier                              |
| N × u8    | Identifier, UTF-8 (such as `master`, `t01_level`)     |
| f32       | Plain value (not normalised)                          |

The identifiers and ranges are those of `src/plugincore/src/Parameters.cpp`. A reader ignores unknown identifiers,
gives missing parameters their default and clamps every value to its range.

### TRKX: track settings outside the parameters

| Type      | Field                                  |
|-----------|----------------------------------------|
| u8        | Count of the tracks written: only those whose fields differ from a new project's |
| per track: | |
| u8        | Track number (0 to 63)                 |
| u32       | Length of the track's fields           |
| fields    | Below                                  |

Fields of a track, in this order:

| Type      | Field                                                                   |
|-----------|-------------------------------------------------------------------------|
| u8        | Pad the keyboard plays on a Digidrum track (0 to 7)                     |
| u8        | Modulation table (ornament) on: 0 or 1                                  |
| u8        | Ornament length                                                         |
| u8        | Ornament loop: 0 or 1                                                   |
| u8        | Ornament rate                                                           |
| 128 × i8  | Ornament pitch, per step                                                |
| 128 × u8  | Ornament noise, per step                                                |
| 128 × u8  | Ornament volume, per step                                               |
| u8        | Arpeggiator Track: 0 or 1                                               |
| u8        | Arpeggiator Land: 0 or 1                                                |
| u8        | Arpeggio mode: 0 Up, 1 Down, 2 Up/Down, 3 Order, 4 Random, 5 Table, 6 Converge, 7 Diverge, 8 Up/Down with the ends repeated, 9 Random walk (6 to 9) |
| u8        | Arpeggio octaves, 1 to 4 (3 earlier)                              |
| 16 × i8   | Arpeggio table, in semitones (−12 to +24, 0 to 24 before)  |
| u8        | Arpeggio table length                                                   |
| [i8]      | DMA sample of the track; written only when it is not -1 ("by position") |
| [i16]     | DMA sample of the track (-1 to 254)                                     |
| [8 × u8]  | Digidrum each pad (drum row) plays, 0 to 254                            |

The last two fields are written only when the DMA sample is past 127 or a pad does not play the Digidrum of its
number; the `i8` is then always written, -1 for a sample past 127, which a reader from before them plays
as the sample of the track's position.

### GLBX: global settings outside the parameters

| Type      | Field                                                        |
|-----------|--------------------------------------------------------------|
| 16 × u8   | Channel taken by the Digidrum track of chips 1 to 16: 0 A, 1 B, 2 C |
| u16       | Scale of the scale-locked slides: 12-bit mask, bit 0 = tonic |
| u8        | Tonic of the scale, 0 to 11                                  |
| 32 × f32  | Points of the Custom slide curve                             |

### KIT: Chipdrum kit

8 instruments × 5 `f64`, in the order Kick, Snare, Clap, Hat, Open hat, Closed hat, Tom 1, Tom 2. The five values of
an instrument depend on its family: kick and toms (pitch, sweep, decay, noise, volume), snare (body, tone, decay,
volume), clap (space, colour, tail, volume), hats (metal, tune, decay, volume). Units and ranges are those of the
Drum Kit window. Then, only when one of them is set: 8 × `f64` releases in ms (0 to 999, same order) and a
`u8` choke (1: a Closed Hat hit lets the Open Hat go). The fourcc ends with a space: `KIT `.

### DIGI: Digidrum samples as played

| Type      | Field                                                               |
|-----------|---------------------------------------------------------------------|
| u8        | Slot count: 8, or up to the last sample loaded (255 at most) |
| per slot: | |
| u32       | Sample count                                                        |
| ⌈count / 2⌉ × u8 | 4-bit values, two per byte, the first in the low nibble; an odd count leaves the last high nibble at 0 |

### NAME: track names (optional)

Written only when a track is named.

| Type      | Field                                               |
|-----------|-----------------------------------------------------|
| u8        | Track count (64; 32, and 16 before that, in earlier versions)                   |
| per track: u8 length, then the name in printable ASCII (8 characters at most; empty: the track number) | |

### TINS: instrument of each track (optional)

Written only when a track has an instrument.

| Type      | Field                                                        |
|-----------|--------------------------------------------------------------|
| u8        | Track count (64; 32, and 16 before that, in earlier versions)                            |
| count × u16 | Instrument slot + 1 (1 to 4096; u8 1 to 255 earlier), 0 when the track has none |

### SEQS: sequencer settings

| Type      | Field                                                                                 |
|-----------|---------------------------------------------------------------------------------------|
| u8        | Clock: 0 Free run, 1 MIDI, 2 Host sync                                                |
| u8        | Resolution: 0 1/4, 1 1/8, 2 1/16, 3 1/32, 4 1/4T, 5 1/8T, 6 1/16T, 7 1/64, 8 1/32T    |
| u8        | Flags: 1 Loop, 2 Song, 4 metronome, 8 Quantize to VBL, 16 Fade of the CUT             |
| u8        | Time signature numerator                                                              |
| u8        | Time signature denominator                                                            |
| u8        | Current pattern (0 to 31)                                                             |
| u8        | Displayed bank (0 to 3)                                                               |
| 4 × u8    | Last pattern of each bank                                                             |
| u32       | Created patterns: bit n set when pattern n exists                                     |
| u8        | Track count (64; 32, and 16 before that, in earlier versions)                                                     |
| per track: u8 octave of the grid rows (0 to 9), u16 own length in steps (0: the pattern's, 1 to 64) | |
| [u8]      | Metronome level, 0 to 100 % (100 when missing)                                        |
| [u8]      | Length of the fade of a CUT, 1 to 100 ms (5 when missing)                             |
| [u8]      | Arpeggio division, in half pulses of the MIDI clock: 48, 24, 16, 12, 8, 6, 4, 3 or 2 (1/4 to 1/64, Tick); 12 (1/16) when missing or another value (the host parameter `arpDivision` before) |
| [64 × u8] | Effect columns of each track in the Tracker, 1 to 4 (2 when missing)          |
| [64 × u8] | Chord voice columns of each track in the Tracker, 0 to 7 (0 when missing)    |

In a Song file, only the Song flag and the created patterns are read from this chunk.

### PATN: patterns

| Type      | Field                                                    |
|-----------|----------------------------------------------------------|
| u8        | Count of the patterns that follow                        |
| per pattern: | |
| u8        | Pattern number (0 to 31)                                 |
| u32       | Length of the pattern's content                          |
| u16       | Steps (length of the pattern, up to 256)                 |
| u8        | Count of the tracks that follow (tracks with a cell set) |
| per track: u8 track number (0 to 31), then the track's rows (below) | |
| [u16]     | Count of the steps that carry a pattern tempo (BPM row)  |
| [per step: u8 step, u8 tempo in BPM] | |

The BPM row is written only when a step carries a tempo; older versions stop before it.

Rows of a track:

| Type      | Field                                                   |
|-----------|---------------------------------------------------------|
| u8        | Count of the rows that follow (rows with a cell set)    |
| per row: | |
| u8        | Row identifier (table below)                            |
| u16       | Count of the cells that follow                          |
| per cell: u8 step (0 to 255), i16 value | |

Only cells whose value differs from the row's empty value are written. A reader ignores unknown row identifiers and
clamps each value to the row's range.

| Id      | Row                                   | Range        | Empty |
|--------:|---------------------------------------|--------------|------:|
|       0 | PAT: note in the octave (or percussion row) | -1 to 12 | -1 |
|       1 | Tie (held note)                       | 0 to 1       |     0 |
|       2 | Slide                                 | 0 to 1       |     0 |
|       3 | ARP flags of the prototype; read only, turned into Jxx | 0 to 1 | 0 |
|       4 | VOL                                   | 0 to 15      |    15 |
|       5 | Source (mixer, Env entries included)  | 0 to 7       |     0 |
|       6 | Digidrum slot                         | 0 to 8       |     0 |
|       7 | CUT                                   | 0 to 1       |     0 |
|       8 | FX                                    | 0 to 4       |     0 |
|       9 | Octave code                           | -3 to 9      |     0 |
|      10 | Gate, %                               | 0 to 100     |     0 |
|      11 | Pan: 0 none, or v × 10 + 101 for v from -10 to +10 | 0 to 201 | 0 |
|      12 | Retrigger                             | 0 to 3       |     0 |
|      13 | Condition                             | 0 to 7       |     0 |
|      14 | Slide curve                           | 0 to 12      |     0 |
|      15 | Transpose, semitones                  | -12 to 12    |     0 |
| 16 to 36| Chord voices 2 to 8 (2 to 6 earlier), three rows each: note (-1 to 12, empty -1), octave code (-3 to 9), duration in steps (0 to 256; 0 is one step) | | |
|      37 | INS: instrument slot + 1              | 0 to 4096 |     0 |
| 38 to 69| Commands, one row per kind (below)    | kind × 256 + parameter | 0 |

Command rows, in order from 38: X (retired, dropped when read), S, R, Z, T, V, A, P (retired, dropped when read), D,
C, B, N, E, O, F, L, M, J, G, K, Q, I, W, Y, U, H, b, t, g, l, r, m. The value of a command cell is its kind × 256 + its parameter (0 to 255), the
kind being 1 for X, 2 for S and so on in the same order. A command read in a row of another kind goes to the row of
its own kind; an unknown kind leaves the cell empty.

### STFX: effects of the FX and SND cells (optional)

Written only when the project has one. A `Yxx` command plays TRACK FX slot xx, a `Uxx` MASTER FX slot xx.

| Type      | Field                                                                  |
|-----------|------------------------------------------------------------------------|
| u8        | Count of the TRACK FX slots (0 to 255)                                 |
| per slot: 240 bytes, the effects as in the sound of a track, without its Insert (below) | |
| u8        | Count of the MASTER FX slots (0 to 255)                                |
| per slot: the same 240 bytes; the filter envelope and key tracking are ignored | |
| per TRACK FX slot, then per MASTER FX slot: 6 bytes, the Sync of the Phaser, the Flanger and the Chorus: u8 on, u8 division (0 to 11: 4/1, 2/1, 1/1, 1/2, 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T, 1/64) for each; missing, no Sync | |
| per TRACK FX slot, then per MASTER FX slot: 25 bytes, the Drive: u8 type (0 Off, 1 Saturation, 2 Overdrive, 3 Distortion, 4 Fuzz), f64 drive, tone, mix (0 to 1); missing, no Drive | |
| per TRACK FX slot, then per MASTER FX slot: 17 bytes, the chain: 8 × u8 the first eight places of the order, u8 Bypass, f64 Mix of the Compressor | |
| per TRACK FX slot: 184 bytes, the Track FX (below); missing, those effects off | |

The 240 bytes of a slot: u8 filter type, f64 cutoff (Hz), f64 resonance; u8 phaser on, f64 rate, depth, feedback,
mix; u8 flanger on, the same four f64; u8 tape on, f64 drive, wow; u8 chorus on, u8 chorus mode, f64 rate, depth,
mix; u8 reverb on, f64 size, damping, mix; u8 compressor on, f64 threshold (dB), ratio, attack (ms), release (ms),
make-up (dB); f64 filter envelope amount (octaves), attack, decay (ms), sustain (0 to 1), release (ms), key tracking
(0 to 1).

The Track FX (184 bytes, after the other effects of a track's sound in TSEQ and after the chains of the
TRACK FX slots in STFX): 5 × u8 the places 9 to 13 of the chain's order (the blocks: 0 Filter, 1 Phaser, 2 Flanger,
3 Tape, 4 Chorus, 5 Reverb, 6 Compressor, 7 Drive, 8 Gate, 9 EQ, 10 Bitcrusher, 11 Delay, 12 Width; an order that
misses some is completed in the default order); 5 × u8 Gate, EQ, Bitcrusher, Delay and Width on; f64 Gate threshold
(dB), range (dB), attack and release (ms); f64 EQ low frequency (Hz), low gain (dB), middle frequency, middle gain,
middle Q, high frequency, high gain; f64 Bitcrusher bits (1 to 16), down (1 to 64), mix; f64 Delay time (ms, 1 to
1000), feedback (0 to 0.95), mix; u8 Delay sync, u8 ping-pong, u8 division (as the Delay of MASTER FX); f64 Width
(0 to 2), Haas (ms, 0 to 30), Mix of the Filter, Mix of the Tape (0 to 1); u16 the blocks bypassed one by one (bit =
block number); i8 the Compressor's key, the track whose sound it listens to (-1: its own). The solo of a block is never
written. The first eight places of the order stay in the chain's bytes, as earlier.

### PBNK: the bank of pitch tables (optional)

Written only when the project has a pitch table in its bank. An `Mxx` command of a track's row, `M02` to `MFF`,
names table xx - 1: the note takes it at its attack in the place of the ARP, PER and FIX rows of its sound, and the
table runs on its own length, loop and speed. `M00` holds the tables, `M01` plays the sound's own rows.

| Type       | Field                                                                                   |
|------------|-----------------------------------------------------------------------------------------|
| u8         | Count of the tables (1 to 254); table n is entry n - 1                                  |
| per table: | |
| u8         | Length of the name (0 to 16)                                                            |
| n × u8     | Name, printable ASCII                                                                   |
| u8         | Length of the table in steps (0 to 128); 0: an empty slot, nothing follows for it       |
| u8         | 1: Loop; 0: Hold on the last step                                                       |
| u8         | Loop point, the step the loop goes back to (0-based, under the length)                  |
| u8         | Speed, VBL frames per step (1 to 4)                                                     |
| length × i8| Pitch of each step, in semitones                                                        |
| length × i8| PER of each step, in period units                                                       |
| length × u8| FIX of each step: 1, the pitch is a fixed note                                          |

An empty slot keeps the numbers of the tables after it; the empty slots at the end are not written. An `Mxx` that
names an empty or absent table plays as `M01`. A table cut short is left out with those after it.

### SONG: Song

| Type      | Field                                         |
|-----------|-----------------------------------------------|
| u16       | Entry count                                   |
| per entry: u8 pattern (0 to 31), u16 repeats (1 to 65 535), u16 tempo in BPM (0: the tune's) | |

### SNGX: extended Song entries (optional)

Written only when an entry is not a plain pattern or marks the restart point.

| Type      | Field                                                                 |
|-----------|-----------------------------------------------------------------------|
| u16       | Entry count; must equal that of `SONG`, otherwise the chunk is ignored |
| per entry: | |
| u8        | Kind: 0 Pattern, 1 Rest, 2 Note-off, 3 Loop                           |
| u16       | Argument: length in steps (Rest, Note-off), or entries replayed (Loop) |
| u8        | Flags: 1 restart point                                                |

### SNGS: the Songs of the project (optional)

Written only when the project has several Songs or its Song has a name. `SONG` and `SNGX` hold the current Song's
entries.

| Type      | Field                                                                    |
|-----------|--------------------------------------------------------------------------|
| u8        | Song count (1 to 32)                                                     |
| u8        | Current Song (0-based)                                                   |
| per Song: | |
| u8 + bytes | Name (0 to 32 bytes; empty: "Song n")                                   |
| u16       | Entry count (0 for the current Song)                                     |
| per entry: u8 pattern, u16 repeats, u16 tempo, u8 kind, u16 argument, u8 flags (as `SONG` and `SNGX`) | |

### INST: project instruments (optional)

Written only when an instrument exists.

| Type      | Field                                                                  |
|-----------|------------------------------------------------------------------------|
| u16       | Count of the instruments that follow (u8 earlier)                 |
| per instrument: | |
| u16       | Slot (0 to 1023; u8 0 to 254 earlier, 127 earlier, 32 before) |
| u32       | Length of the text                                                     |
| N × u8    | The instrument as compact JSON, in the format of a Patches library entry (name included); its `patch` holds only the settings that differ from a new track's |

### TSEQ: instrument sequences and sound settings of the tracks (optional)

Written for the tracks whose sequences, timer waves, buzzer, LFO or echo differ from the default.

| Type      | Field                         |
|-----------|-------------------------------|
| u8        | Count of the tracks that follow |
| per track: u8 track number, u32 length, then the fields below | |

| Type      | Field                                                                       |
|-----------|-----------------------------------------------------------------------------|
| 128 × i8  | PER row                                                                     |
| 128 × u8  | NP row                                                                      |
| 128 × u8  | MIX row                                                                     |
| 128 × u8  | GEN row                                                                     |
| 128 × u8  | FIX row                                                                     |
| 128 × i8  | ENV row: envelope period offset in semitones, -48 to +48 |
| 128 × i8  | EPR row: envelope period offset after ENV, -127 to +127 |
| u8        | Fixed note                                                                  |
| f64       | Detune, cents                                                               |
| f64       | Analog randomness, cents                                                    |
| u8        | Hard sync: 0 or 1                                                           |
| u16       | Chained instrument, 0 to 4096 (u8 earlier)                             |
| u16       | Pitch matrix                                                                |
| u8        | Steps of the SID wave                                                       |
| 16 × u8   | Volumes of the SID wave bars                                                |
| u8        | Steps of the Sync Buzzer                                                    |
| 16 × u8   | R13 shapes of the Sync Buzzer steps (8 before); 16: Hold |
| u8        | Tuned envelope: 0 or 1                                                      |
| u8        | N of the tuned envelope ratio                                               |
| u8        | D of the tuned envelope ratio                                               |
| f64       | Fine tune of the envelope, cents                                            |
| u8        | YM Pad: 0 or 1                                                              |
| u8        | LFO on: 0 or 1                                                              |
| u8        | LFO shape: 0 Triangle, 1 Sine, 2 Square, 3 Saw up, 4 Saw down, 5 Random     |
| u8        | LFO target: 0 Volume, 1 Noise period, 2 Envelope period, 3 SID ratio, 4 Pitch, 5 Pan |
| u8        | LFO synced to the tempo: 0 or 1                                             |
| f64       | LFO rate, Hz                                                                |
| u8        | LFO division (when synced)                                                  |
| f64       | LFO depth                                                                   |
| u8        | LFO retrigger at each note: 0 or 1                                          |
| u8        | Echo of the notes on: 0 or 1                                                |
| u8        | Echo division                                                               |
| u8        | Echo repeats                                                                |
| u8        | Echo drop                                                                   |
| i8        | Echo target track (-1: its own)                                             |
| u8        | Sine of the SID wave lit: 0 or 1                                            |
| u8        | Phase of the sine, 0 to 15                                                  |
| u8        | Period of the sine, 2 to 16 bars                                            |
| u8        | Width of the square wave, 1 to 15 sixteenths                                |
| u8        | Form of the SID wave: 0 Base, 1 Square, 2 Sine, 3 Custom, 4 Bounce           |
| u8        | Steps of the FM wave, 1 to 16 |
| 16 × u8   | Multiples of the FM wave steps, 0 to 7: x0.5, x1, x1.5, x2, x3, x4, x5, x6   |
| u8        | Scale of the FM wave: 0 Ratios, 1 Semitones |
| 16 × u8   | Semitones of the FM wave steps, 0 to 127, played in Semitones               |
| …         | Articulation, LFO 2, effects of the track, sub-oscillator, LFO phases, Insert, Sync, Drive, chain, grid amplitude, Echo place |
| f64       | Own rate of the timer, Hz, 20 to 50 000; 0: the timer follows the note |
| 128 × i16 | TMR row: the own rate moved by the step, in cents, -4800 to +4800 |
| 128 × i8  | SDP row: the SID's levels below 15 moved by the step, -15 to +15 |
| 16 × u8   | Buzzer FM: each Sync Buzzer step's envelope period, 0 to 127 semitones above the track's |
| u8        | Sync square of the Chip Voice: 0 Off, 1 On |
| 128 × i8  | BFM row: the buzzer FM's semitones moved by the step, -24 to +24 |
| u8        | Timer B of the Sync Buzzer: 0 Off, 1 On |
| u8        | Timer B: the R13 shape its interrupts write, 0 to 15                         |
| f32       | Timer B: its rate off the first timer's, in cents, -1200 to +1200            |
| 2 × u8    | Track FX setting LFO 1 and LFO 2 move, the number in the list (24 settings, 39) |
| 184 bytes | Track FX (below)                                                   |
| 6 × u8    | The table's loop point and release part, the length and speed of the NSE row, those of the VOL row |
| u8        | Chip vibrato: 0 Off, 1 On |
| u8        | Chip vibrato flags: bit 0, its units double at each octave below C5; bit 1, Free run |
| u8        | Chip vibrato: steps of its cycle, 0 to 32                                    |
| 32 × i8   | Chip vibrato: period units of each step, -127 to +127 (0 beyond the cycle)   |

Fields missing at the end of the chunk keep their default; the reader rebuilds the form of the SID wave from the
older fields when it is missing, and a missing FM wave is the note then its octave (x1, x2); a missing scale is
Ratios, with the semitones 0 then 12.

### MIDM: the project's MIDI map (optional)

Written when the project has a MIDI map of its own, or when its map comes first.

| Type      | Field                         |
|-----------|-------------------------------|
| u8        | The map that comes first: 0 the user's, 1 the project's |
| u32       | Length of the text |
| bytes     | The map, a JSON array of bindings (plugincore `dumpMidiMap`) |

### TARP: arpeggio settings of the tracks (optional)

Written for the tracks whose arpeggio settings differ from the default (the mode, the octaves, the table and its length stay in TRKX; the table holds −12 to +24).

| Type      | Field                         |
|-----------|-------------------------------|
| u8        | Count of the tracks that follow |
| per track: | |
| u8        | Track number |
| u8        | Direction of the octaves: 0 Up, 1 Down, 2 Both |
| u8        | Bit 0: Latch; bit 1: Key sync |
| u8        | Swing, 0 to 75 % |
| 16 × u8   | Volume of each step, 0 to 15 |
| 16 × u8   | Gate of each step, 10 to 100 % |
| 16 × u8   | Ratchet of each step, 1 to 4 |

### TIMG: Ticks timing (optional)

Written only when the settings are not the defaults.

| Type      | Field                                     |
|-----------|-------------------------------------------|
| u8        | Timing: 0 BPM, 1 Ticks                    |
| u8        | Speed: ticks per line                     |
| u8        | Groove length (1 to 16)                   |
| 16 × u8   | Ticks added to the successive lines       |
| u8        | Frames played, N of every M VBL frames; 0: every frame |
| u8        | M, 2 to 64; 0: every frame                |
| u8        | Start of the count, M − N to M − 1        |
| u8        | Step volume: 0 Subtracted, 1 Scaled |

The last four bytes are optional (a file written earlier has none: every frame; one written earlier has
no step volume byte: Subtracted). The count takes N at each VBL
frame; the frame is played when it reaches M, which it then loses.

### NTAB: the tune's table of notes (optional)

Written only when the project has a table of notes of its own (an imported SNDH or SC68 whose replay routine has one).
Without the chunk, every note is tuned from Tuning A4 in equal temperament.

| Type       | Field                                                                                   |
|------------|-----------------------------------------------------------------------------------------|
| f64        | Chip clock the periods are for, in Hz (0.1 to 16 MHz; anything else: no table)          |
| 128 × u16  | Tone period of each MIDI note, 0 to 127 (1 or more; beyond 4095 the chip plays 4095)    |
| u8         | 1: Note table on Equal, the table kept and not played; 0 or absent: played     |

A whole semitone plays its period; a pitch between two semitones plays the period of the semitone below times
2^(-f/3072), f the 256ths of a semitone above it. At another chip clock the periods are scaled to it.

### DMAS: STE DMA bank (optional)

Written only when a slot is not empty or not at its defaults.

| Type      | Field                                                               |
|-----------|---------------------------------------------------------------------|
| u8        | Slot count: 8, or up to the last slot used (255 at most)     |
| per slot: | |
| u8        | Rate: 0 6 258 Hz, 1 12 517 Hz, 2 25 033 Hz, 3 50 066 Hz            |
| u8        | Stereo: 0 or 1 (bytes interleaved left, right)                      |
| u8        | Root note (MIDI)                                                    |
| u8        | Loop: 0 or 1                                                        |
| u32       | Byte count                                                          |
| N × i8    | Signed 8-bit samples                                                |
| [count × (u32, u32)] | Start and End of each slot, in frames (End 0: to the end) |
| [per slot: u8 length, name] | Names of the slots                                |
| [count × f64] | Fine tune of each slot, cents (-100 to 100)                     |

### DIGS: Digidrum editor (optional)

Written only when a slot is not at its defaults. The played 4-bit values stay in `DIGI`.

| Type      | Field                                                   |
|-----------|---------------------------------------------------------|
| u8        | Slot count: 8, or up to the last slot used (255 at most) |
| per slot: | |
| u8        | Length of the name, then the name                       |
| f64       | Rate, Hz                                                |
| u8        | Root note (MIDI)                                        |
| f64       | Fine tune, cents                                        |
| u8        | Loop: 0 or 1                                            |
| u32       | Start, in samples                                       |
| u32       | End, in samples                                         |
| u8        | Conversion to 4 bits: 0 Linear, 1 YM levels             |
| u32       | Byte count of the source                                |
| N × i8    | Signed 8-bit source                                     |

### STEM: memory of the Atari (optional)

Written only when it is not 4 MB. The samples share this memory in the Authentic modes (once per chip with several).

| Type      | Field                                                   |
|-----------|---------------------------------------------------------|
| u8        | Memory: 0 512 KB, 1 1 MB, 2 2 MB, 3 4 MB                |

### TGTF: target format (optional)

Written only when a target is chosen, Options > Target format. A value out of range reads as None.

| Type      | Field                                                                     |
|-----------|---------------------------------------------------------------------------|
| u8        | Target: 0 None, 1 maxYMiser, 2 TTrak, 3 YM-Tracker, 4 Arkos Tracker      |

### TAGS: headers of the exported tune (optional)

Written only when one is set, in the headers box of the SNDH and YM6 exports. Each text is a u8 length then its bytes (ASCII, 255 at most). Empty: the export's default.

| Type      | Field                                                                     |
|-----------|---------------------------------------------------------------------------|
| u8 + text | Title (SNDH TITL, YM6 song name)                                          |
| u8 + text | Composer (SNDH COMM, YM6 author)                                          |
| u8 + text | Ripper (SNDH RIPP)                                                        |
| u8 + text | Year (SNDH YEAR)                                                          |
| u8 + text | Converter (SNDH CONV; empty: STYM2149)                                    |
| u8        | Default subsong (SNDH #!), 1-based                                |

### SLOT: count of the slots shown (optional)

Written only when a count is not 127. The windows show that many slots of each kind, never fewer than the
last one used; a value of 0 reads as 127.

| Type      | Field                                                   |
|-----------|---------------------------------------------------------|
| u16       | Instruments, 1 to 4096 (u8 1 to 255 before)      |
| u16       | Digidrums, 1 to 255                                     |
| u16       | DMA samples, 1 to 255                                   |

### PRST: preferences and libraries of a preset (preset only)

| Type | Field |
|---|---|
| u32 | count of the preferences |
| per preference: u16 + bytes, u16 + bytes | its key (a Settings row kept as a preference, `playerStTable`, `key.<id>` for a keyboard shortcut) and its value, UTF-8 |
| u32 + bytes | the Patches library (JSON), empty if none |
| u32 + bytes | the Digidrums library, empty if none |
| u32 + bytes | the DMA library, empty if none |

Loading a preset puts its parameters (the voice mode excepted), its state and these preferences in place; the
patterns, Songs, curves, Session, tags and global timing of the project are kept.

### RECD: register recorder take (host state only)

Written only when a take exists, and never in a project file.

| Type      | Field                                                       |
|-----------|-------------------------------------------------------------|
| u8        | Chip recorded                                               |
| u32       | Replay tick, Hz                                             |
| u64       | Chip clock numerator                                        |
| u32       | Chip clock denominator                                      |
| u32       | Frame count                                                 |
| per frame: | |
| 14 × u8   | Registers R0 to R13                                         |
| u8        | Flags: 1 R13 written; 2, 4, 8 start of the timer effect of channel A, B, C |
| per channel A, B, C: u8 generator of the timer effect (1 SID Voice, 2 Digidrum, 3 Sync Buzzer, 6 FM Voice; 255 none), u8 value (FM Voice: its steps), u8 MFP prescaler, u16 MFP data | |

### RSYN: Zxx of the take (host state only, optional)

Written only when a frame of the take carries a Zxx command; kept apart so that `RECD` keeps its frame size.

| Type      | Field                                 |
|-----------|---------------------------------------|
| u32       | Entry count                           |
| per entry: u32 frame, u8 value of the Zxx | |

### RFMW: FM Voice steps of the take (host state only, optional)

Written only when a frame of the take plays an FM Voice; kept apart so that `RECD` keeps its frame size.

| Type      | Field                                 |
|-----------|---------------------------------------|
| u32       | Entry count                           |
| per entry: u32 frame, u8 channel (0 to 2), u64 multiples of the steps, 4 bits each from the first step up | |

### RFMS: FM Voice steps in semitones of the take (host state only, optional)

Written only when a frame of the take plays an FM Voice in Semitones; those frames are not in `RFMW`.

| Type      | Field                                 |
|-----------|---------------------------------------|
| u32       | Entry count                           |
| per entry: u32 frame, u8 channel (0 to 2), 16 × u8 semitones of the steps, 0 to 127 | |

## Reading rules

- A file that does not start with `STYM` is not a STYM2149 file.
- A version above 1 comes from a newer STYM2149: the file is refused and nothing changes.
- A kind above 3 is refused.
- Unknown chunks are skipped; unknown parameters and rows are ignored.
- Missing parameters, chunks and trailing fields take their default values.
- Every value is clamped to its range.
- **File > Load** checks the kind: a pattern file loaded with Load > Song, for example, is refused with an alert that
  says what the file holds.
- **File > Play...** reads the kind and plays the file apart from the project: a project as it is; a pattern or a
  Song over a copy of the current project.
