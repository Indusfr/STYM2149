// STYM2149 — ymio: the .SYR module of the 68000 replay routine STYMREPL
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. The .SYR format and STYMREPL are under the MIT licence; the rest of
// STYM2149 under AGPLv3 (voir LICENSE).
//
// A .SYR module holds what the routine needs to play a project's Songs on an Atari ST or STE, as the engine plays them
// in Authentic 3ch: the order of the patterns, the steps of each track as a byte stream, the sounds, and the tables
// the 68000 reads instead of computing (tone periods, pitch factors, sine, volume attenuation, Chip ADSR levels).
// Everything is big-endian and position independent: the score is reached by 16-bit offsets from the start of the
// module (64 KiB at most), the Digidrum samples, after it, by 32-bit offsets.
//
// Header (kSyrHeaderSize bytes; "off" is a 16-bit offset from the start of the module, 0 for none):
//   +0  'S' 'Y' 'R' kSyrVersion
//   +4  u16 flags            bit 0: STE machine, bit 1: DMA tracks (the block at +52), bit 2: bass and treble of the
//                            STE (the settings at +54, the stream of the bxx and txx commands), bit 3: the tracks
//                            of the block mixed for the YM (Sample Mix YM, MFP timer A plays the mix on
//                            channels A, B and C through the table at +56; an ST or an STE), bit 4: the LMC1992's
//                            volumes and mix (gxx, lxx, rxx, mxx in the stream of bit 2, which it needs;
//                            0 dB and the YM with the DMA sound when the Song starts and at stop), bit 5: tracks with
//                            a length of their own (+58), bit 6: tracks at a division of their own (+64),
//                            bit 7: RTG, SLD, a sound LFO, a YM Pad or a chip vibrato on the channel tracks (the STYF routines;
//                            the table of +18 is
//                            followed by another, the levels of the hits after the first, at 0.92 of the note's;
//                            then the slides' block, 14 u16 offsets of the curves' tables (0: none or
//                            computed; the 14th, Period, a table of log2), 128 s8: the step from each note
//                            to the nearest degree of the scale, then the tables, 513 s16 each in 1/16384;
//                            at +156 of that block, 15 offsets (0: none)
//                            of the echo's volume tables, a repeat j steps down: [track][sound volume][VOL], 768 bytes),
//                            bit 8: a vxx on a channel track (with bit 7): the tables of +18 and of RTG are
//                            preceded by the same two for the other Step volume (6 × 256 bytes, ending at +18's
//                            table), and each echo table by its own for the other Step volume, 6 × 256 bytes below
//                            it (the 3 × 256 bytes between unused)
//   +6  u16 vblHz            replay ticks per second (the play routine is called that often)
//   +8  u16 songs            1 to kSyrMaxSongs
//   +10 off songTable        `songs` offsets of the song descriptors
//   +12 off instruments      u16 n, then n offsets of the sounds (module instrument 0 to n - 1)
//   +14 off periods          128 u16: tone period of each MIDI note at the machine's chip clock (STE 8 010 613/4 Hz, ST 8 021 247/4 Hz; the engine's rounding)
//                            (the tune's own table of notes when the project has one, and +16 its periods times 16)
//   +16 off bases            128 u16: the same in 12.4 fixed point, for fractional pitches
//   +18 off atten            3 × 256 bytes, one table per channel track: [volume of the sound × 16 + VOL] → 4-bit
//                            (Subtracted step volume, on a track whose VOL takes steps off, the high nibble
//                            holds 15 - VOL, the steps the routine takes off each frame after the table and the Chip
//                            ADSR, down to 0, and the low nibble the level with VOL at 15; the RTG and echo tables
//                            alike; only with bit 7 of the flags, for the VOLSUB part of the STYF routines)
//   +20 u16 spt              host samples (48 kHz) per tick, rounded: the release fades count in them
//   +22 u16 sample16         one host sample in 1/65536 tick, rounded
//   +24 u16 tracks           track streams per pattern (4: channels A, B, C, the Digidrum track; 12 with the eight
//                            DMA tracks of the STE after them; 13 with the stream of the bass and treble after those)
//   +26 u16 trackMask        bit t: track t is active (its tab on)
//   +28 off factors          u16 semi[12] (65536 × 2^(-r/12), r = 1 to 11; [0] unused), u16 frac[256]
//                            (65536 × 2^(-f/3072)), s16 sine[256] (16384 × sin(2πk/256))
//   +30 u16 trackGate[3]     gate of each track (TrackSeq::gate) in 1/32768 of the step, 32768 = whole step
//   +36 u16 trackIns[3]      the module instrument of each track's own sound (INS 0)
//   +42 off semitones        128 × (u16 factor, u16 shift), for a pitch of n - 60 semitones: the period times
//                            2^(-(n - 60)/12) is (period × factor + 2^(shift - 1)) >> shift (factor 32768 to 65535)
//   +44 off timers           the MFP setting of a timer pitch (0: no sound moves its timer): u16 first pitch (a
//                            multiple of 64), u16 n, n offsets from this table to the first entry of each span of
//                            64 pitches, then the entries (u16 pitch the entry ends before, u16 setting), the last
//                            one ending at $FFFF. A timer pitch is in 1/256 semitone above MIDI note 0, a setting is
//                            the prescaler (1 to 7: /4, /10, /16, /50, /64, /100, /200) × 256 + the data (0 for 256)
//   +46 u8 noteLo, u8 noteHi the notes of the module: the range of the sounds' timer tables
//   +48 off drums            the Digidrum hits (0: none): u16 n, then n records of kSyrDrumSize bytes
//   +50 u8 drumChannel       the channel of the Digidrum track (0 to 2 for A to C), until an Hxx changes it
//   +51 u8 flags            bit 0: Digidrum priority Note: a hit is left out when the track of its channel,
//                            active, holds a note in the fields of the row (STYMREPL assembled with NOTEFIRST)
//   +52 off dma              the DMA tracks (0: none), see "DMA tracks" below
//   +54 u8 bass, u8 treble   the STE's bass and treble when the Song starts: the data of the LMC1992 (0 to 12 for
//                            -12 to 12 dB, 6 flat)
//   +56 off ymTable          Sample Mix YM (flag bit 3): 256 × 16 bytes, for each byte b of the mix (the signed
//                            sample b - 256 from 128 on) the longs $0800aa00, $0900bb00, $0A00cc00 (volumes A, B, C:
//                            three MOVE.L to $FF8800 write them) and 0
//   +58 u16 ownLength[3]     the own length of the tracks of channels A, B and C (polymetry; 0: the
//                            pattern's), flag bit 5 when one is set: such a track's stream holds that many steps, and
//                            the routine plays step (steps since the Song started) mod the length of the stream of the
//                            pattern played, read from its start up to that step at a change of pattern (STYMREPL
//                            assembled with POLY)
//   +64 u8 divP, u8 divQ [3] the own division of the tracks of channels A, B and C (polymetry 2; 0: the
//                            Song's), flag bit 6 when one is set: a step of such a track lasts divP / divQ steps of the
//                            Song (both 1 to 32, reduced), its step k starting at k × divP / divQ steps since the Song
//                            started; its stream holds the steps of the pattern at that division (its own length when
//                            it has one, read as bit 5 says), the first one being that which starts first in the
//                            pattern (STYMREPL assembled with POLY)
//   +70 u8 framesPlayed, +71 u8 framesOf, +72 u8 framesStart, +73 u8 pitch tables (see below)
//                            Frames played (0 of 0: every frame): with the Ticks timing, the routine plays
//                            framesPlayed of every framesOf calls and returns at once from the others. A count starts
//                            at framesStart and takes framesPlayed at each call: the call is played when the count
//                            reaches framesOf, which it then loses (the first call is always played). Written for
//                            the STYF routines (flag bit 7; STYMREPL assembled with FRAMES), from the first Song
// The bank of pitch tables (the STYF routines, flag bit 7; STYMREPL assembled with PTAB): +73 is the
// number n of its tables (0: none), and the header is followed by n offsets, table 1 first (0: a table no Mxx of the
// module names). An Mxx of 02 and beyond in a stream names table xx - 1: the notes attacked from there play its
// steps in place of the pitch, the PER and the FIX of their sound's table, from its first step at each attack, the
// other rows staying the sound's. In such a module every sound has a table (one neutral step when it had none).
// Song (kSyrSongSize bytes, then the items):
//   +0  u8 timing (0 Ticks, 1 BPM), +1 u8 speed, +2 u8 grooveLength, +3 u8 0, +4 u8 groove[16]
//   +20 u32 tempoK           60 × vblHz × 65536 / steps per beat: a step lasts tempoK / bpm ticks (16.16)
//   +24 u32 tempoStep        a step at the song's tempo, ticks in 16.16
//   +28 u16 items            items of the order list
//   +30 u16 loopItem         item the order list goes back to at its end (the Song's restart point)
//   +32 items × kSyrItemSize: off pattern, u16 bpm (0: none), u16 flags (bit 0 NoteOff entry;
//     bit 1 reached by a jump back, the high byte then the tempo of the BPM rows before it, 0: none;
//     bits 3-7, in Ticks, reached by a jump back: the speed of the Sxx before it, 0: none)
//   The order list is the Song walked once (repeats and Loop entries unrolled), then from loopItem the pass that
//   follows the restart point; a Rest or NoteOff entry plays a pattern of its length without notes.
// Pattern: u16 steps, off bpmRow (`steps` bytes, 0 or 32 to 255), then `tracks` offsets of the track streams (0: an
//   empty track).
// Track stream, step after step: fields, then the end of the step.
//   $00-$7F note (MIDI)            $80 i   INS (module instrument)   $81 v   VOL      $82 m   SRC (1 to 8)
//   $83 xx  Sxx                    $84 xx  Vxx                        $85 xx  Mxx      $86 xx  Exx
//           (Mxx: 0 the tables off, 1 on; 2 and beyond: table xx - 1 of the bank)
//   $87 xx  Rxx                    $88 xx  Zxx                        $89 xy  Axy      $8A xy  Nxy
//   $8B xx  Cxx                    $8C hh ll GAT (1/32768 of the step, effective on a tied step only when it releases)
//   $8D hh ll Fxx (1/256 semitone) $8E     TIE                       $95 n   RTG (1 to 3: n + 1 hits in the step)
//   $97 j   Jxx: the track arpeggio on (1) or off (0) from this step, until the next one
//   $98 d   Dxx: the step starts at tick d of its row (1 to 255); also in the Digidrum and DMA streams.
//           Written only for the STYF routines, a step with a Dxx being enough to ask for them
//   $99 n   vxx: the attenuation table the track's levels take from this step, n (s8) its index from the
//           table at +18: the track's own (n = track, its Step volume's) or the other Step volume's (n = track - 6,
//           flag bit 8), until the next $99; written at the first step of each stream of a track that has a vxx
//           somewhere, so that each pass of a pattern starts with the track's own, as the engine plays it. The
//           echo of a note takes its drop's table at the same index. Only for the STYF routines
//   $96 c k n SLD: c the curve (bit 7: SLD on the step; without it, the CRV of a tied step), k the steps to
//           the target note n (255: none)
//   $C0+n   end of the step, then n empty steps (n 0 to 62)            $FF n   the same, n 0 to 255
//   (codes $80 to $8B take a byte, $8C and $8D a word: the routine keeps the field of code $80 + i in slot i)
// Stream of the Digidrum track (track 3), with the same codes read another way:
//   $00-$7F a hit: its record in the table at +48      $82 c   Hxx of the step, on any track: the channel of the
//   $83 xx  Sxx        $88 xx  Zxx                             track from here on (1 to 3 for A to C)
//   $8B 00  CUT alone: the hit that plays stops        $8C dd nn  the hit held nn steps (TIE; one step without it);
//   $8B 00 before $98 on a hit: C00 with a late hit         dd the Dxx of the delayed hit it is held to
// Digidrum hit (kSyrDrumSize bytes): a sample at the rate of one note, resolved by the writer.
//   +0  u32 offset of its first value from the start of the module (one byte per value, 0 to 15)
//   +4  u32 values (1 or more)
//   +8  u16 timer setting (as at +44)   +10 u16 tone period the engine leaves in the channel's registers
//   +12 u32 the time the values take, ticks in 16.16
//   +16 u8 channel (0 to 2: the sample's own; 3: the track's)   +17 u8 the sample's slot in the project
// DMA tracks (the block at +52; the STE plays one buffer per tick, which the routine mixes from the voices of the
// tracks, one voice per track, in mono: the one DMA track of the STE, or the eight sample tracks of Sample Mix):
//   +0  u16 mode             the STE's sound mode register ($FF8921): $80 (mono) + the rate of the mix (0 to 2:
//                            6258, 12517, 25033 Hz); with Sample Mix YM, timer A: u8 prescaler (TACR, 1 to 7), u8
//                            data (TADR), a sample of the mix at each of its interrupts
//   +2  u32 words            words (two samples) of the mix per tick, in 16.16: a tick's buffer is twice the whole
//                            part of their running sum
//   +6  u16 longest          the most samples a tick's buffer takes (kSyrDmaBuffer at most)
//   +8  u16 sounds           DMA sounds (256 at most)
//   +10 u16 trackSound[8]    the sound of each track's own settings
//   +26 u16 trackGate[8]     gate of each track, as at +30
//   +42 u8 volume[8][16]     the volume table (0 to 15) of each VOL of each track: its level and the track's;
//                            the low nibble; the high nibble: the table of its hits of RTG, level × 0.92
//   +170 u16 gain[16]        the gain of each volume table in 1/32768: a sample s (-128 to 127) plays as
//                            (s × gain + 16384) >> 15; the sum of the eight tracks is not clipped (the writer lowers
//                            the gains of a module whose mix would leave the 8 bits)
//   +202 the sounds, kSyrDmaSoundSize bytes each:
//     +0  u32 offset of the first sample played from the start of the module (8-bit signed; a stereo slot mixed
//         to mono). After the last one, enough samples for a tick at the highest note: silence, or for a loop the
//         samples that follow (the loop's start again), so that the mix of a tick never looks for the end
//     +4  u32 samples to the end (0: nothing to play, the note stops the voice of the track)
//     +8  u16 flags (bit 0: loop, back to the first sample played)
//     +10 off steps: the u32 at this offset + 4 × note is the step of that note, samples of the sound per sample
//         of the mix in 16.16 (a table of the notes the sound plays, its offset less 4 × the lowest)
//     +12 u8 slot of the sample in the project   +13 u8 0   +14 u16 0
//     +16 u32 the first sample played, in the slot (its Start, then the Oxx of the step: one sound per Oxx)
// Stream of a DMA track (tracks 4 to 11), with the same codes:
//   $00-$7F note      $80 i  INS (a DMA sound)     $81 v  VOL     $83 xx Sxx     $88 xx Zxx     $8B xx Cxx
//   $8C hh ll GAT     $8E TIE     $95 n  RTG (STYF only): the note struck again n times (1 to 3) in its
//   step, every step / (n + 1), at the volume table in the high nibble of its VOL's byte at +42
//   A looped sound stops at the release of its note (the gate, a step without note or TIE), any sound at a Cxx;
//   a sound without loop plays to its end.
// Stream of the bass and treble (stream 12, bit 12 of trackMask): the bxx and txx of every track, step by step,
// and the gxx, lxx, rxx and mxx (flag bit 4).
//   $8F b  bass       $90 t  treble     (the data of the LMC1992, 0 to 12)
//   $91 g  master volume (0 to 40)      $92 l  left volume (0 to 20)       $93 r  right volume (0 to 20)
//   $94 m  mix (1: the YM with the DMA sound; 0, 2, 3: the DMA sound alone, the routine sends 2)
// Sound (kSyrSoundSize bytes, two less without flag bit 7):
//   +0  u8 flags      bit 0 tone, 1 noise, 2 envelope volume, 3 table on, 4 table loops, 5 Chip ADSR,
//                     6 rows (PER, NP, MIX, FIX), 7 ADSR release (otherwise the release fades)
//   +1  u8 noisePeriod   +2 u8 volume   +3 u8 envShape   +4 u16 envPeriod
//   +6  u8 tableLength   +7 u8 tableRate (1 or more)   +8 s16 detune (1/256 semitone)
//   +10 u16 vibDepth (1/256 semitone)   +12 u16 vibInc (phase step per tick, 65536 a turn)
//   +14 u16 vibDelay (ticks)   +16 u8 attackNoise (ticks)   +17 u8 fixedNote
//   +18 off table (tableLength × kSyrTableStep bytes, see below)
//   +20 off adsr (u16 n, n × u16 level in 1/32768 per tick from the attack, then the last one held; then u16 jump,
//                     u16 rise: with no decay, the share of the last frame (1/65536) from which the level is the
//                     sustain's, and the attack's rise per frame before it (1/32768); 0, 0 otherwise)
//   +22 u32 release (ticks in 16.16)   +26 u16 2^31 / release (at most 65535)
//   +28 u16 fixedPeriod (the tone period of fixedNote with the detune)
//   What follows is for the routine alone (the model reads what is above):
//   +30 the voice at its attack, 16 bytes the routine copies (flags $FF or 0): tone, noise, envelope volume, the
//       three again (the sound's own, under the SRC and MIX rows), u8 noisePeriod twice, 0, flag YM Pad (a Sync
//       Buzzer: under the envelope, the tone on at period 0 unless a MIX row leaves it off), 0, flag attack
//       noise, u16 envPeriod, u8 envShape, flag "VBL frames" (Chip ADSR, vibrato or attack noise)
//   +46 the rest of the voice before its first VBL frame, 16 bytes: 0, 0, u8 attackNoise, u8 tableRate, u16 0,
//       u16 0, s16 0, s16 0, u16 $8000, u16 $8000; then off table
//   +64 the same after its first VBL frame, played as the model plays it (frame 0 of a voice does not depend on
//       its note but for the period and the volume below): 0, u8 NP row, u8 attack noise left, u8 frames left
//       on the table's step, u16 1, u16 vibrato phase, s16 ENV, s16 EPR, u16 ADSR level, u16 $8000; then off the
//       table's step of the next frame
//   +82 u8 bit 0: the routine may start the voice after its first frame (the sound has VBL frames, and no MIX
//       row on its first step), bit 1: and so with a table of the bank whose first step has no pitch, no PER and
//       no FIX (the sound's own first step has none either), bit 7: that frame changes the noise
//   +83 u8 0: no period of its own in that frame, 1: the period of the note's pitch moved by `factor` (s16, 1/256
//       semitone; 0: the note's own period), then the PER row (C1), 2: a period that does not depend on the
//       note (FIX), in `factor`
//   +84 flag table noise, +85 u8 noise period, both after that frame
//   +86 u16 factor   +88 u16 0   +90 s16 PER row
//   +92 u8[16]: the 4-bit volume of that frame for each volume of the voice (the sound's under the VOL row)
//   +108 u8 generator (0 Chip Voice; 1 SID: the volume switched by an MFP timer between the note's and 0;
//        3 Sync Buzzer: the envelope restarted by an MFP timer, the voice at envelope volume and first to own it;
//        6 FM Voice: the tone period switched by an MFP timer, see the FM steps)
//   +109 u8 twice the FM steps of the sound (0: not an FM Voice)
//   +110 off timer settings: the u16 at this offset + 2 × note is the timer of that note played plain (a table
//        of the notes noteLo to noteHi, its offset less 2 × noteLo)
//   +112 u16 own timer setting (0: the timer follows the note)
//   +114 s16 timer pitch of the sound above its note's (its detune, its timer ratio), for the table at +44
//   +116 off envelope periods of the notes, likewise (a tuned Sync Buzzer; 0: the sound's for every note)
//   +118 off FM steps (an FM Voice; see below)
//   +120 off the periods of the FM steps of each note played plain (n u16 per note, the notes noteLo to noteHi,
//        its offset less 2 × n × noteLo)
//   +122 u16 1 when the table has a TMR row that the sound's own timer follows
//   +124 off LFO (0: none): the offsets of LFO 1 and 2 frame by frame from the attack, as the engine's
//        lfoFrame() gives them (flag bit 7):
//          +0 u8 flags (bit 2: on the pitch, the frame's period moves as with a vibrato)   +1 u8 0   +2 u16 n frames
//          +4 n × (s8 volume steps, s8 noise period steps, s16 pitch in 1/256 semitone)
//          then u16 m: after frame n - 1 comes frame n - m (the LFO's cycle, a whole number of frames)
//          then for the import, LFO 1 and 2, 14 bytes each: u8 bit 0 on, 1 sync, 2 retrig; u8 shape, u8 target,
//          u8 division, u16 Hz × 1000, u32 depth × 1000, u16 start phase × 65536, u8 Track FX setting, u8 0
//   +126 u8 echo repeats (0: no echo)   +127 u8 drop (volume steps per repeat)
//   +128 u32 beatK: 60 × vblHz × 65536 × the beats of the division; a repeat comes beatK / bpm ticks (16.16) after
//        the one before, the tempo of now (BPM row, the entry's, the Song's)
//   +132 u8 the target channel of the repeats (255: the note's)   +133 u8 0
//   +134 off arpeggio (0: none, flag bit 7), the track arpeggio of the sound, played on the steps of a
//        track whose Jxx is on:
//          +0 u8 bit 0: synced to the tempo   +1 u8 p, the notes of a turn   +2 u8 q, the volumes of a turn   +3 u8 0
//          +4 u32 free: an arpeggio step every k ticks (16.16); synced: every k / bpm ticks, the tempo of now
//          +8 s8[p] the offset of each note of the turn from the step's note, in the order of the mode
//          then u8[q] the volume of each step of the arpeggio, 0 (silent) or 15
//   +136 off chip vibrato (0: none; in the modules of flag bit 7 only, the sounds of the others end at
//        +136): a cycle of period units added to the tone period of the
//        frames, one step per frame from the step the note starts on (the track's last Vxx: xx - 1 beyond 01, else
//        its first step), held while V00 holds the vibrato:
//          +0 u8 n, the steps of the cycle (1 to 32)   +1 u8 flags: bit 0, the units doubled at each octave below
//          note 72 (the semitone the frame plays, rounded: once from 60 to 71, twice from 48 to 59, five times at
//          most); bit 1, Free run: the cycle runs from the start of the play, the step of a note's first
//          frame being (tick of the frame - origin of the track) modulo n, the origin moved by a Vxx beyond 00 on
//          the step of a note (so that the note starts on step xx - 1), 0 at the start
//          +2 s8[n] the units of each step
// FM steps (generator 6: the tone period switched by an MFP timer from step to step, n interrupts per period of the
// note at Timer Ratio 1; the play leaves the tone registers to the interrupt and gives it the periods of the steps
// each time the period of the note changes):
//   +0  u8 n (1 to 16)   +1 u8 scale (0: multiples of the note's frequency, 1: semitones above the note)
//   +2  u8[16] the steps (indices in the engine's kFmMultiples, or semitones)
//   +18 for the routine, the periods of a note away from its plain pitch (Fxx, the table, the vibrato): u16 d - 1,
//       u16 flags (bit 0: multiples, bit 1: the n steps are all distinct), then the d distinct steps as (u16 shift,
//       u16 add, u16 factor): the step's period is (((period << shift) + add) × factor) >> 16, with multiples
//       between 1 and 4095; then, unless the steps are all distinct, u16 n - 1 and n bytes, twice the index of
//       each step among the distinct ones
// Table step (kSyrTableStep bytes, on an even address):
//   +0  s16 offset from this step to the next one played (0 on the last step of a table that does not loop)
//   +2  s16 pitch × 256   +4 s16 ENV   +6 s16 EPR   +8 u8 volume
//   +9  u8 bit 7 noise, bit 1 set, bit 0 FIX   +10 s16 PER   +12 u8 NP   +13 u8 MIX
//   +14 u16 TMR: the setting of the sound's own timer moved by the step (0: the sound's)
//   +16 u16 for the routine: the TMR of the step played before this one (a table with a TMR row that holds its
//       last step ends with a copy of that step, which follows it and holds)
// Pitch table step (kSyrPitchStep bytes, on an even address):
//   +0  s16 offset from this step to the next one played (0 on the last step of a table that does not loop)
//   +2  s16 pitch × 256   +4 s16 PER   +6 u8 bit 1 set, bit 0 FIX   +7 u8 the table's rate, VBL frames per step
#pragma once
#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "ymengine/Dma.h"
#include "ymengine/Params.h"
#include "ymengine/Sequence.h"

namespace stym::ymio {

// Sizes and offsets of the layout above (they must match STYMREPL.S).
inline constexpr uint8_t kSyrVersion = 1;
inline constexpr size_t kSyrHeaderSize = 74, kSyrSongSize = 32, kSyrItemSize = 6, kSyrSoundSize = 138;
inline constexpr size_t kSyrDrumSize = 18;
inline constexpr int kSyrFmSteps = 16;  // steps of an FM Voice at most
inline constexpr size_t kSyrTableStep = 18;
inline constexpr size_t kSyrPitchStep = 8;  // a step of a table of the bank
inline constexpr int kSyrMaxSongs = 99;
inline constexpr int kSyrTracks = 3;     // melodic tracks, one per channel
inline constexpr int kSyrDrumTrack = 3;  // the Digidrum track, the last stream of a pattern
inline constexpr int kSyrMaxDrums = 128;  // Digidrum hit records (codes $00-$7F)
inline constexpr int kSyrDmaTracks = 8, kSyrDmaTrack0 = 4;  // the DMA tracks of the STE, after the Digidrum track
inline constexpr int kSyrToneTrack = 12, kSyrStreams = 13;  // the stream of the STE's bass and treble, the last one
// KSyrDmaSounds: offset of the sounds in the DMA block.
inline constexpr size_t kSyrDmaSounds = 202, kSyrDmaSoundSize = 20;
inline constexpr int kSyrDmaMaxSounds = 256, kSyrDmaVolumes = 16;
inline constexpr int kSyrDmaBuffer = 504;  // samples of a tick's buffer, at most (25033 Hz at 50 ticks a second)
inline constexpr uint32_t kSyrHostRate = 48000;  // the engine's countdowns are in samples of the capture render
inline constexpr int kSyrRelFade = 32, kSyrHardFade = 8;  // release and cut fades, in host samples

// Stream codes.
enum SyrCode : uint8_t {
    kSyrIns = 0x80, kSyrVol, kSyrSrc, kSyrSpeed, kSyrVib, kSyrMod, kSyrShape, kSyrRetrig, kSyrSync, kSyrVolSlide,
    kSyrNoiseSlide, kSyrCut, kSyrGat, kSyrFine, kSyrTie, kSyrBass, kSyrTreble, kSyrLmcMaster, kSyrLmcLeft,
    kSyrLmcRight, kSyrLmcMix, kSyrRtg, kSyrSld, kSyrArp, kSyrDelay, kSyrVolMode,
    kSyrEnd = 0xC0, kSyrEndLong = 0xFF
};
inline constexpr int kSyrEndMax = 0xFE - kSyrEnd;  // empty steps a short end code ($C0+n) can carry

// Sound flags.
enum SyrSoundFlag : uint8_t {
    kSyrTone = 1, kSyrNoise = 2, kSyrEnv = 4, kSyrTable = 8, kSyrLoop = 16, kSyrAdsr = 32, kSyrRows = 64,
    kSyrRelease = 128
};

// Generators of a sound (the engine's Generator values).
enum SyrGen : uint8_t { kSyrGenChip = 0, kSyrGenSid = 1, kSyrGenDrum = 2, kSyrGenBuzz = 3, kSyrGenFm = 6 };

// One Song of the module: its sequence and the global settings it plays with (tempo, timing, speed, groove).
struct SyrSong {
    const ymengine::SeqData* data = nullptr;
    ymengine::GlobalParams global;
};

// What writeSyr reads: the project's Songs and the settings they play with. Nothing is owned: the pointers and spans
// must stay valid during the call.
struct SyrSource {
    std::vector<SyrSong> songs;
    std::span<const ymengine::TrackParams> tracks;  // kTracks
    const ymengine::InstrumentBank* instruments = nullptr;
    // The Digidrum samples by slot (4-bit values, as Engine::setUserSample takes them) and their playback (a slot
    // past the end: the defaults).
    std::vector<std::span<const uint8_t>> drums;
    std::vector<ymengine::DigidrumSlot> drumSlots;
    // The DMA samples by slot (8-bit signed, left and right interleaved in a stereo slot, as Engine::setDmaSample
    // takes them), their playback (none: the defaults) and the rate of the routine's mix (index in kDmaRateHz, 0 to
    // 2).
    std::vector<std::span<const int8_t>> dma;
    const ymengine::DmaParams* dmaParams = nullptr;
    int dmaMixRate = 1;
    // The STE's bass and treble of the Settings, in dB (-12 to 12).
    int bassDb = 0, trebleDb = 0;
};

// What the module does not play as the engine does (one line per kind, with how often), for the export's report.
struct SyrReport {
    std::vector<std::string> lines;
    // Adds `count` to the line `what` (created at its first use).
    void add(const std::string& what, int count = 1);
    std::vector<int> counts;  // how often, one per line
};

struct SyrWriteResult {
    std::vector<uint8_t> data;  // empty on error
    std::string error;  // why no module was written (empty on success)
    SyrReport report;
};

// The module of the Songs. Pure function.
SyrWriteResult writeSyr(const SyrSource& src);

// Big-endian readers of a module.
inline uint16_t syrU16(std::span<const uint8_t> m, size_t at) noexcept {
    return at + 1 < m.size() ? uint16_t(m[at] << 8 | m[at + 1]) : 0;
}
inline uint32_t syrU32(std::span<const uint8_t> m, size_t at) noexcept {
    return uint32_t(syrU16(m, at)) << 16 | syrU16(m, at + 2);
}

// The MFP setting of a timer pitch (the table at +44): the entry of its span, then the first one that ends
// after it. The model and the routine look it up this way.
inline uint16_t syrTimer(std::span<const uint8_t> m, int32_t pitch) noexcept {
    const size_t t = syrU16(m, 44);
    if (!t) return 0;
    const uint16_t k = uint16_t(std::clamp<int32_t>(pitch, 0, 0xfffe));
    const int32_t lo = syrU16(m, t), n = syrU16(m, t + 2);
    const int32_t i = std::clamp<int32_t>((int32_t(k) - lo) >> 6, 0, n - 1);
    size_t e = t + syrU16(m, t + 4 + 2 * size_t(i));
    // A table without its $FFFF end (a truncated .SYR) stops at the end of the module, not in an endless loop.
    while (e + 4 <= m.size() && syrU16(m, e) <= k) e += 4;
    return e + 4 <= m.size() ? syrU16(m, e + 2) : 0;
}

// The 'SYM' file of a Multi-PSG Song: one .SYR module per PSG, each played by STYMREPL on an Atari of its
// own, the Ataris kept in step by MIDI (PSG 1 sends a MIDI clock at each tick, the others play a tick at each one).
//   +0 'S' 'Y' 'M' kSymVersion   +4 u8 the PSG this Atari plays (0: PSG 1, the master; patch it on each Atari)
//   +5 u8 the PSGs of the Song   +6 u8 the PSG of the table's first entry   +7 u8 the table's entries (n)
//   +8 n u32: the offset of each module from the start of the file (even), the modules after them.
// The whole Song: first 0 and n the PSGs; one PSG alone (an Atari with little memory): n 1, first that PSG.
inline constexpr uint8_t kSymVersion = 1;
inline constexpr size_t kSymHeaderSize = 8;
inline bool isSym(std::span<const uint8_t> f) noexcept {
    return f.size() >= kSymHeaderSize && f[0] == 'S' && f[1] == 'Y' && f[2] == 'M' && f[3] == kSymVersion;
}
// The file of the modules of PSGs first to first + modules.size() - 1 of a Song of `psgs` PSGs, for the Atari of PSG
// `psg`.
std::vector<uint8_t> writeSym(std::span<const std::vector<uint8_t>> modules, int psgs, int first, int psg);
// A 'SYM' file's module for PSG `psg` (-1: the one the file says, its +4); a .SYR module itself; empty otherwise.
std::span<const uint8_t> symModule(std::span<const uint8_t> file, int psg = -1) noexcept;

}  // namespace stym::ymio
