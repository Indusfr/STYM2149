; STYMREPL - the 68000 replay routine of STYM2149 
; Programming: Pascal 'Indus' Nowak (with Claude's help).
; Copyright (c) 2026 Indus / PRISM.
;
; MIT licence: Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
; associated documentation files (the "Software"), to deal in the Software without restriction, including without
; limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the
; Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
; The above copyright notice and this permission notice shall be included in all copies or substantial portions of
; the Software.
; THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
; WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
; COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
; OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
; Exception: the binaries assembled from this source may be distributed inside or with a piece of music (a
; Replay BIN, a SNDH or SC68 file, a demo, a game) without the copyright notice and this permission notice; this
; source and its copies keep them. The music itself (its .SYR module, its notes and sounds) belongs to its author:
; only the routine that plays it is under this licence.
;
; Plays a .SYR module (see src/ymio/include/ymio/Syr.h) on the YM2149 of an Atari ST or STE: the Songs of a STYM2149
; project as its engine plays them in Authentic 3ch. Position independent; supervisor mode; every register kept.
;   +0  init     A0 = module, D0.W = song (1 to n), D1 = MFP timers it may use (bits 0, 1, 2: A, B, D, the timers
;                of channels A, B and C: a SID voice plays as a plain square on a channel without its timer,
;                a Digidrum hit is not played there); A0 may be the 'SYM' file of a Multi-PSG Song (MIDISYNC),
;                with D2.L = 'PSG' x 256 + n to play PSG n + 1 rather than the PSG the file names
;                returns D0.L = 0 (-1: not a module, or no such song) and A0 = the sync byte (the last Zxx value)
;   +4  stop     the chip silenced, the timers, their vectors and their MFP bits given back as init found them
;   +8  play     one replay tick (the module's rate: call it vblHz times a second)
;   +12 control  returns D0.L = 0, A0 = the buffer of samples the last tick mixed (0: none) and D1.W its length
;                (for a display of the mix; nothing to do for the replay)
;   +20 fplay    the same tick as play, but no register is kept (D0-D7/A0-A6 are lost): for a caller that saves
;                its own, 120 cycles less a tick 
;   +16 mplay    (MIDISYNC) the play of a 'SYM' file: the master sends a MIDI clock and plays its tick, a
;                slave waits for the master's clock and plays its tick (call it in a loop, not from an interrupt);
;                returns D0.L = 0 (a tick), 1 (no clock came: no tick) or 2 (the master stopped: the slave stopped
;                as by stop, its MIDI ACIA left to it); every other register kept. A module alone: the same as play
; Each routine follows a function of ReplayModel (src/ymio/src/ReplayModel.cpp) with the same integer arithmetic:
; the tests play both and compare the chip's registers at every tick.
;
; Assembler: Motorola syntax, for Devpac or vasm (vasmm68k_mot -devpac -m68000 -Fbin: the CI assembles each mode
; so, tools/replay/vasm_check.sh). STYM2149 builds its own binaries with  m68k-linux-gnu-as --mri -m68000  and
; objcopy -O binary  (cmake -P tools/replay/build.cmake), kept beside this file (cmake/Stymrepl.cmake embeds them).

YM              equ     $ffff8800
; MC68901: the enable, in-service and mask registers of its two halves, the control and data registers of its
; timers (timer D shares TCDCR with timer C, which stays the system's), their vectors.
IERA            equ     $fffffa07
IERB            equ     $fffffa09
ISRA            equ     $fffffa0f
ISRB            equ     $fffffa11
IMRA            equ     $fffffa13
IMRB            equ     $fffffa15
TACR            equ     $fffffa19
TBCR            equ     $fffffa1b
TCDCR           equ     $fffffa1d
VEC_A           equ     $134
VEC_B           equ     $120
VEC_D           equ     $110

; The modes of the routine: what is assembled in (1) or left out (0). Five of them: the whole routine (STE);
; without the Digidrum track and without the sample tracks (ST and STE); without the Digidrum track (STE); without
; the sample tracks (ST and STE); the sample tracks mixed for the YM alone (ST and STE). init refuses a module that
; asks for what the routine was assembled without.
DIGIDRUM        equ     1               ; the Digidrum track: 4-bit samples played by an MFP timer
DMA             equ     1               ; the DMA track of the STE, or its eight sample tracks mixed for its DMA
YMMIX           equ     1               ; the eight sample tracks mixed for the YM (Sample Mix YM): the
                                        ; mix played on channels A, B and C by MFP timer A through a volume table
MICROWIRE       equ     1               ; the bass and treble of the STE (LMC1992, bxx and txx): no use to a
                                        ; replay for the ST; needs DMA
MIXER           equ     DMA+YMMIX       ; the mix of the sample tracks, for the DMA or for the YM
POLY            equ     1               ; the tracks of channels A, B and C with a length of their own (polymetry):
                                        ; their own step counters; 0 saves the cycles of a module without
RTG             equ     1               ; RTG: a note struck again 2 to 4 times in its step; 0 saves its
                                        ; code, its variables and its cycles
SLD             equ     RTG             ; SLD: the slide to the next note, its 14 curves (Period), with RTG
LFO             equ     RTG             ; the LFOs of a sound, from their tables, with RTG
ECHO            equ     RTG             ; the echo of the notes, their repeats, with RTG
ARP             equ     RTG             ; the track arpeggio, Jxx, with RTG
PAD             equ     RTG             ; the YM Pad of a Sync Buzzer: the tone at period 0 under the
                                        ; envelope, with RTG
CHIPVIB         equ     RTG             ; the chip vibrato of a sound: a cycle of period units, from the
                                        ; step of the track's Vxx, with RTG (it needs SLD: the pitch of now)
DELAY           equ     RTG             ; Dxx: the step of a row played at tick xx of it, on the YM
                                        ; voices, the Digidrum track and the sample tracks, with RTG (0: the row
                                        ; plays at its start)
FRAMES          equ     RTG             ; Frames played: the routine plays n of every m calls (header
                                        ; +70 to +72) and returns at once from the others, with RTG (0: every
                                        ; call is played)
PTAB            equ     RTG             ; the bank of pitch tables: Mxx beyond 01 names a table of the
                                        ; module's bank, whose pitch, PER and FIX the notes play in place of
                                        ; their sound's, with RTG (0: such an Mxx plays as M01)
VOLSUB          equ     RTG             ; Subtracted step volume: VOL takes 15 - VOL steps off the volume
                                        ; of each frame, down to 0 (the high nibble of the attenuation tables),
                                        ; with RTG (0: the module's VOL must be Scaled)
NOTEFIRST       equ     DIGIDRUM        ; Digidrum priority Note (header +51 bit 0): a hit gives way to
                                        ; the note attacked in its row on its channel, with DIGIDRUM
DRUMHOLD        equ     DIGIDRUM        ; with Ticks, a note held (TIE) on a channel that a hit takes plays on at
                                        ; the hit's end, with DIGIDRUM
MIDISYNC        equ     1               ; Multi-PSG by MIDI: the 'SYM' file of a Multi-PSG Song, one module
                                        ; per PSG, each on an Atari of its own; PSG 1 (the master) sends a MIDI
                                        ; clock byte at each tick, the others play a tick at each one they receive
SMC             equ     0               ; 1: self-modifying code, for the 68000 alone (an ST or an STE: no cache;
                                        ; a 68020 or later would run what its cache keeps). The interrupt of
                                        ; Sample Mix YM keeps its pointer, its end and its table in its code

; Generators of a sound.
GEN_SID         equ     1
GEN_DRUM        equ     2
GEN_BUZ         equ     3
GEN_FM          equ     6

; States of a voice.
ST_OFF          equ     0
ST_ON           equ     1
ST_REL          equ     2
ST_FADE         equ     3

; Sound flags.
SF_TONE         equ     1
SF_NOISE        equ     2
SF_ENV          equ     4
SF_TABLE        equ     8
SF_LOOP         equ     16
SF_ADSR         equ     32
SF_ROWS         equ     64
SF_REL          equ     128

; Sound record.
S_FLAGS         equ     0
S_NP            equ     1
S_VOL           equ     2
S_SHAPE         equ     3
S_EP            equ     4
S_LEN           equ     6
S_RATE          equ     7
S_DET           equ     8
S_VDEPTH        equ     10
S_VINC          equ     12
S_VDELAY        equ     14
S_ATKN          equ     16
S_FIX           equ     17
S_TAB           equ     18
S_ADSR          equ     20
S_REL           equ     22
S_INV           equ     26
S_FIXTP         equ     28              ; the tone period of the fixed note
S_IMAGE         equ     30              ; the voice at its attack: O_TONEON to O_VBLON
S_IMGB          equ     46              ; O_MIXCUR to O_RELLV and the table, before the first VBL frame
S_IMGF          equ     64              ; the same after it
S_F0            equ     82              ; that frame: flags, period mode, table noise, noise period,
S_F0VOL         equ     92              ; factor, shift, PER row; the 16 volumes
S_GEN           equ     108             ; the generator: 0 Chip Voice, GEN_SID, GEN_BUZ
S_TIMERS        equ     110             ; the timer setting of each note: the word at this offset + 2 x note
S_OWN           equ     112             ; the sound's own timer setting (0: the timer follows the note)
S_TKEY          equ     114             ; the timer pitch of the sound above its note's
S_ENVT          equ     116             ; the envelope period of each note, likewise (0: the sound's for all)
S_FM            equ     118             ; the steps of an FM Voice
S_FMN           equ     109             ; twice their count
S_FMNOTES       equ     120             ; their periods for each note played plain
S_TMRF          equ     123             ; its table has a TMR row that its own timer follows
S_LFO           equ     124             ; its LFO table (0: none)
S_ECREP         equ     126             ; its echo: the repeats (0: none), the drop, beatK, the target
S_ECDROP        equ     127             ; channel (255: the note's)
S_ECBK          equ     128
S_ECDST         equ     132
S_ARP           equ     134             ; its track arpeggio (0: none)
S_CHIP          equ     136             ; its chip vibrato (0: none): the steps of the cycle, 1: the units
                                        ; doubled at each octave below note 72, then the units of each step

; Table step.
T_NEXT          equ     0
T_PITCH         equ     2
T_ENV           equ     4
T_VOL           equ     8
T_FLAGS         equ     9
T_PER           equ     10
T_NP            equ     12
T_MIX           equ     13
T_TMR           equ     14              ; the own timer of the sound as the step sets it (0: the sound's)
T_TMRP          equ     16              ; the same for the step played before this one

; Globals (from A6).
V_MOD           equ     0
V_SONG          equ     4
V_PAT           equ     8
V_FACT          equ     12
V_PER           equ     16
V_BASE          equ     20
V_ATTEN         equ     24
V_SNDT          equ     28
V_STEPACC       equ     32
V_STEPDUR       equ     36
V_STAMP         equ     40
V_ITEM          equ     44
V_ITEMS         equ     46
V_LOOPITEM      equ     48
V_STEPS         equ     50
V_STEP          equ     52
V_SPEED         equ     54
V_CMDBPM        equ     56
V_ENTRYBPM      equ     58
V_SPT           equ     60
V_SAMPLE16      equ     62
V_MASK          equ     64
V_STARTED       equ     66
V_SYNC          equ     67
V_ON            equ     68
V_EOK           equ     69              ; V_EOWN holds the envelope owner
C_TONE          equ     70
C_VOL           equ     76
C_R7            equ     79
C_R6            equ     80
C_NOWNER        equ     84
C_EOWNER        equ     86
C_EPER          equ     88
C_SHAPE         equ     90
LANES           equ     92

; Lane record.
L_START         equ     0
L_PTR           equ     2
L_EMPTY         equ     4
L_LAST          equ     6
L_VOLSP         equ     8
L_NOISESP       equ     10
L_FINE          equ     12
L_SHAPE         equ     14
L_VIBST         equ     17              ; the track's last Vxx (CHIPVIB): a chip vibrato starts the notes on step
                                        ; xx - 1 of its cycle beyond 01 (the byte before it: 0)
L_VIBOFF        equ     18
L_MODOFF        equ     19
L_EVON          equ     20              ; the three countdowns on, then a 0 byte: tested as one long
L_CUTON         equ     20
L_RETON         equ     21
L_GATEON        equ     22
L_GATEACC       equ     24
L_CUTACC        equ     28
L_RETACC        equ     32
L_TIED          equ     36
L_ATT           equ     38              ; the track's attenuation table
L_GDUR          equ     42              ; the track's gate in ticks (L_GTIME), for steps of the duration L_GDUR
L_GTIME         equ     46
L_SNDP          equ     50              ; the sound of the track's notes
L_OWN           equ     54              ; the track's own sound
L_NEXT          equ     58              ; the earliest of the three countdowns, or an earlier time
L_PKEY          equ     62              ; a pitch with a detune or a fine tune (1/256 semitone), read ahead by
L_PVAL          equ     66              ; prepare or the track's last one, and its tone period
; Polymetry 2: a step of the track lasts L_DIVP / L_DIVQ steps of the Song (L_DIVQ 0: the Song's). Its
; next step at L_SUBU / L_DIVQ of the Song's step that started at L_SUBBASE: L_OFF ticks after it (16.16, rounded
; down; L_REM the remainder in 1/L_DIVQ), due at L_SUBACC (L_SUBON, the fourth byte of L_EVON); L_SUBU at L_DIVQ or
; beyond: in the Song's next step. For the Song's step of L_CD ticks, a step of the track lasts L_CS (remainder L_CR):
; the steps of the track follow one another with no division while the Song's steps keep their duration. Its stream
; changes with the item at the Song's step that starts it (L_NSTART).
        ifne    POLY
L_SUBON         equ     23
L_DIVP          equ     68
L_DIVQ          equ     70
L_SUBU          equ     72
L_REM           equ     74
L_CR            equ     76
L_SUBACC        equ     80
L_SUBBASE       equ     84
L_OFF           equ     88
L_CD            equ     92
L_CS            equ     96
L_NSTART        equ     100             ; the stream of the item read ahead (L_NEW), taken at its first step: the
L_NEW           equ     102             ; steps of the item before may still be due
L_RTG0          equ     104
        endc
        ifeq    POLY
L_RTG0          equ     68
        endc
; RTG: the hits left (L_RTGON, the next one at L_RTGACC, every L_RTGPER), and what they strike again.
        ifne    RTG
L_RTGACC        equ     L_RTG0
L_RTGPER        equ     L_RTG0+4
L_RTGLEFT       equ     L_RTG0+8
L_RTGNOTE       equ     L_RTG0+10
L_RTGVOL        equ     L_RTG0+12
L_RTGSRC        equ     L_RTG0+14
L_RTGON         equ     L_RTG0+16
L_SLPEND        equ     L_RTG0+18       ; SLD: the note carries SLD, the next one is reached by the slide
; The track arpeggio: Jxx on, running (its steps due), a note played (its release follows it), the
; place in the turn's notes and volumes, the note it plays on (-1: none) and the last one, the step's VOL and SRC,
; the note held, the sound's table, the next step's time and the remainder of k / bpm. Under ARP: ARP 0
; saves them (ARP needs RTG: the arpeggios are in a module of flag bit 7).
        ifne    ARP
L_ARPSW         equ     L_RTG0+20
L_ARPRUN        equ     L_RTG0+21
L_ARPSET        equ     L_RTG0+22
L_ARPI          equ     L_RTG0+23
L_ARPJ          equ     L_RTG0+24
L_ARPNOTE       equ     L_RTG0+26
L_ARPROOT       equ     L_RTG0+28
L_ARPVOL        equ     L_RTG0+30
L_ARPSRC        equ     L_RTG0+32
L_ARPHELD       equ     L_RTG0+34
L_ARPTAB        equ     L_RTG0+36
L_ARPACC        equ     L_RTG0+40
L_ARPREM        equ     L_RTG0+44
L_SIZE0         equ     L_RTG0+48
        endc
        ifeq    ARP
L_SIZE0         equ     L_RTG0+20
        endc
        endc
        ifeq    RTG
L_SIZE0         equ     L_RTG0
        endc
; Free run of the chip vibrato: the tick the track's cycles on Free run were on their first step, a long
; of V_TICK (the Vxx of a note's step sets it; 0 at init: the cycles run from the first tick).
        ifne    CHIPVIB
L_VIBORG        equ     L_SIZE0
L_SIZE1         equ     L_SIZE0+4
        endc
        ifeq    CHIPVIB
L_SIZE1         equ     L_SIZE0
        endc
; The bank of pitch tables: the table the track's last Mxx names for its next notes (0: their sound's own).
; With it L_MODOFF is $FF for M00, 2 while the track names a table, 1 while it names none and its voice still plays
; one, 0 otherwise: the attack and the frame of a voice look at the bank only when it is not 0.
        ifne    PTAB
L_MODTAB        equ     L_SIZE1
L_SIZE          equ     L_SIZE1+2
        endc
        ifeq    PTAB
L_SIZE          equ     L_SIZE1
        endc

; (a fourth lane for the Digidrum track: its stream, L_GATEON and L_NEXT for the end of its hit's steps)
        ifne    DIGIDRUM
NLANES          equ     4
        endc
        ifeq    DIGIDRUM
NLANES          equ     3
        endc
VOICES          equ     LANES+NLANES*L_SIZE

; Voice record.
O_STATE         equ     0
O_FLAGS         equ     1
O_SND           equ     2               ; the sound; the hit's record for a Digidrum
O_NOTE          equ     6
O_FINE          equ     8
O_TP            equ     10
O_TPEFF         equ     12
O_VOLBASE       equ     14
O_VOL4          equ     15
O_TONEON        equ     16              ; from here to O_VBLON: the sound's S_IMAGE
O_NOISEON       equ     17
O_ENVVOL        equ     18
O_BTONE         equ     19
O_BNOISE        equ     20
O_BENV          equ     21
O_NP            equ     22
O_BNP           equ     23
O_MIXOV         equ     24
O_PAD           equ     25              ; YM Pad: the sound's flag ($FF), from its S_IMAGE (PAD)
O_ORNNOISE      equ     26
O_ATKNOISE      equ     27
O_ENVPER        equ     28
O_SHAPE         equ     30
O_VBLON         equ     31
O_MIXCUR        equ     32              ; from here to O_TABP: S_IMGB or S_IMGF. The MIX row in force ($FF: none
O_NPCUR         equ     33              ; known), the NP row in force
O_ATKCNT        equ     34              ; frames of attack noise left
O_ORNCNT        equ     35              ; frames left on the table's step
O_FRAME         equ     36
O_VIBPH         equ     38
O_ESEMI         equ     40
O_ED            equ     42
O_ADSR          equ     44
O_RELLV         equ     46
O_TABP          equ     48              ; the table's step of the next frame
O_SLVOL         equ     52
O_SLNOISE       equ     54
O_RESTART       equ     56              ; restart and envelope retrigger: tested and cleared as one word
O_ERETRIG       equ     57
O_FROZEN        equ     58
O_NRST          equ     59              ; restart, for the noise
O_LATE          equ     60
O_FADELEN       equ     62
O_RELAGE        equ     64
O_AGE           equ     68
O_PEND          equ     72              ; the tone and the volume to bring to the chip after the VBL frame
O_F0            equ     73              ; the first VBL frame is played already (bit 7: it changed the noise)
O_GEN           equ     74              ; the generator of the voice (0 on a channel without its timer)
O_TTYPE         equ     75              ; the channel's: the generator its timer runs for (0: stopped; $80:
                                        ; stopped, an FM Voice has the tone registers)
O_FXST          equ     76              ; the timer starts again at the end of the tick ($FF, or 1 with O_TMRF)
O_TMRF          equ     77              ; the table of the sound may have a TMR row for its own timer: tmrset at the
                                        ; end of the tick (with O_FXST: a word, negative for a plain start)
O_SET           equ     78              ; the timer setting the voice asks for: prescaler, data
O_TMS           equ     80              ; the pitch above the note's that O_SET is for
; The channel's own, which an attack leaves alone.
O_RTONE         equ     84              ; its fine tone register and its volume register, in the high byte
                                        ; (bit 7 of O_RTONE: the tone registers are an FM Voice's interrupt's)
O_RVOL          equ     86
O_TCUR          equ     88              ; the setting of the running timer
O_TVAL          equ     90              ; what its interrupt writes: the level of a SID (then its phase, 1: the
                                        ; level is out), the shape of a Sync Buzzer
O_TPHASE        equ     91
O_TALLOW        equ     92              ; the channel may use its timer
O_TCRA          equ     94              ; its timer: the addresses of its control and data registers and of its
O_TDRA          equ     96              ; vector, its SID and Sync Buzzer interrupts
O_TVECA         equ     98
; An FM Voice: the step its interrupt plays next (twice its index), twice its steps, the period of the note its
; table is for, the tone periods of its steps.
O_HSID          equ     100             ; its SID interrupt (the others: tp_start)
O_FMAT          equ     104
O_FMLEN         equ     105
O_FMTP          equ     106
O_FMTAB         equ     108
        ifne    DIGIDRUM
O_DPTR          equ     140             ; a Digidrum: the sample's next value and its end
O_DEND          equ     144
V_SIZE0         equ     148
        endc
        ifeq    DIGIDRUM
V_SIZE0         equ     140
        endc
; SLD: the steps of the slide left (0: none) out of O_GLN, the curve the step's CRV gives, the slide's
; curve, its position on the curve (t x 2^32) and its step, the pitches (1/256 semitone) at its start, its target
; and now, the next step's time (16.16 ticks), the share of a step begun that a slide stopped carries over.
        ifne    SLD
O_GLIDE         equ     V_SIZE0
O_SLCOV         equ     V_SIZE0+2
O_GLN           equ     V_SIZE0+4
O_CURVE         equ     V_SIZE0+6
O_GQ            equ     V_SIZE0+8
O_GDQ           equ     V_SIZE0+12
O_P0            equ     V_SIZE0+16
O_P1            equ     V_SIZE0+20
O_PCUR          equ     V_SIZE0+24
O_GLACC         equ     V_SIZE0+28
O_GLCAR         equ     V_SIZE0+32
V_SIZE1         equ     V_SIZE0+36
        endc
        ifeq    SLD
V_SIZE1         equ     V_SIZE0
        endc
; LFO: the entry of the sound's LFO table for the next frame (0: none) and the frames left before the
; table loops, the noise steps of the last frame, the frames' period follows the pitch.
        ifne    LFO
O_LFOP          equ     V_SIZE1
O_LFOC          equ     V_SIZE1+4
O_LFON          equ     V_SIZE1+6
O_LFOM          equ     V_SIZE1+8
V_SIZE2         equ     V_SIZE1+10
        endc
        ifeq    LFO
V_SIZE2         equ     V_SIZE1
        endc
; Echo: a repeat (the commands of its track's lane do not reach it), which one; the serial of the note's
; echo (0: none).
        ifne    ECHO
O_ECHO          equ     V_SIZE2
O_ECREP         equ     V_SIZE2+1
O_ECID          equ     V_SIZE2+2
V_SIZE3         equ     V_SIZE2+4
        endc
        ifeq    ECHO
V_SIZE3         equ     V_SIZE2
        endc
; Chip vibrato: the step of the sound's cycle the next frame plays.
        ifne    CHIPVIB
O_CHIPIX        equ     V_SIZE3
V_SIZE4         equ     V_SIZE3+2
        endc
        ifeq    CHIPVIB
V_SIZE4         equ     V_SIZE3
        endc
; The bank of pitch tables: the step of the voice's table for the next frame (0: none); a long that a new
; lane takes as its switches (three 0 bytes, then O_BANKF: 1 with a table); the table's number, for the repeats of
; the echo, and the frames left on its step.
        ifne    PTAB
O_BANKP         equ     V_SIZE4
O_BANKL         equ     V_SIZE4+4
O_BANKF         equ     V_SIZE4+7
O_BANKN         equ     V_SIZE4+8
O_BKCNT         equ     V_SIZE4+9
V_SIZE5         equ     V_SIZE4+10
        endc
        ifeq    PTAB
V_SIZE5         equ     V_SIZE4
        endc
; Subtracted step volume: the steps the VOL of the voice's step takes off its frames (0 to 15).
        ifne    VOLSUB
O_VSUB          equ     V_SIZE5
V_SIZE          equ     V_SIZE5+2
        endc
        ifeq    VOLSUB
V_SIZE          equ     V_SIZE5
        endc

FIELDS          equ     VOICES+3*V_SIZE

; Fields of a step: F_MASK has a bit for each field that the step holds, bit i for the stream code $80 + i, whose
; value is the word at F_VAL + 2 x i; bit 15 for a note.
F_MASK          equ     0
F_VAL           equ     2
F_INS           equ     2
F_VOL           equ     4
F_SRC           equ     6
F_SPEED         equ     8
F_VIB           equ     10
F_MOD           equ     12
F_SHAPE         equ     14
F_RETRIG        equ     16
F_SYNC          equ     18
F_VOLSL         equ     20
F_NOISESL       equ     22
F_CUT           equ     24
F_GAT           equ     26
F_FINE          equ     28
F_RTG           equ     30              ; RTG: the word of TIE, which has no value
F_NOTE          equ     32
        ifne    SLD
F_SLD           equ     34              ; SLD: the curve (bit 7: SLD on the step; 0: no SLD nor CRV), the
F_SLDK          equ     36              ; steps to the target note and that note (255: none)
F_SLDT          equ     38
F_ARP0          equ     40
        endc
        ifeq    SLD
F_ARP0          equ     34
        endc
; (under ARP, with or without SLD)
        ifne    ARP
F_ARP           equ     F_ARP0          ; Jxx: 0 none, 1 off, 2 on ($FFxx: a step held by SLD)
F_DLY           equ     F_ARP0          ; Dxx: the high byte of that word, cleared by who reads it (the
F_SIZE          equ     F_ARP0+2        ; step looks at both at once)
        endc
        ifeq    ARP
F_DLY           equ     F_RTG           ; (without ARP: the high byte of the word of RTG)
F_SIZE          equ     F_ARP0
        endc
FB_INS          equ     0
FB_VOL          equ     1
FB_SRC          equ     2
FB_SPEED        equ     3
FB_VIB          equ     4
FB_MOD          equ     5
FB_SHAPE        equ     6
FB_RETRIG       equ     7
FB_SYNC         equ     8
FB_VOLSL        equ     9
FB_NOISESL      equ     10
FB_CUT          equ     11
FB_GAT          equ     12
FB_FINE         equ     13
FB_TIE          equ     14
FB_NOTE         equ     15
FM_LINE         equ     $2670           ; VIB, MOD, SHAPE, VOLSL, NOISESL, FINE: the commands before the note
FM_AFTER        equ     $0980           ; RETRIG, SYNC, CUT: those after it

V_EOWN          equ     FIELDS+NLANES*F_SIZE
V_GPOS          equ     V_EOWN+2        ; the step in the groove
V_PRE           equ     V_GPOS+2        ; the next step is read already (prepare)
V_DID           equ     V_GPOS+3        ; a step played in this tick
V_NOFF          equ     V_GPOS+4        ; the item of the step is a NoteOff entry, its releases still to do
V_R7D           equ     V_GPOS+5        ; R7 to write at the end of the tick
V_NEXT          equ     V_GPOS+6        ; no countdown of a track is due before this time (16.16 ticks)
V_EPD           equ     V_GPOS+10       ; R11-R12 to bring to the envelope's owner at the end of the tick
V_SEMI          equ     V_GPOS+12       ; the semitones table
V_SINE          equ     V_GPOS+16       ; the sine table
V_TMT           equ     V_GPOS+20       ; the table of the timer pitches
V_TMR           equ     V_GPOS+24       ; a voice with a timer lives
V_BUZ           equ     V_GPOS+25       ; a Sync Buzzer lives: R13 is its interrupt's
V_R13D          equ     V_GPOS+26       ; R13 (C_SHAPE) to write at the end of the tick
V_DLYN          equ     V_GPOS+27       ; the steps that wait for their Dxx: their fields are not read over
; Digidrum: the channel of the track's hit while its voice lives (-1: none; the voice may be over already: who
; reads it looks at the voice), the channel of its last hit (-1: none yet), the track's channel (Hxx), the time
; left to the sample of the living hit (16.16 ticks), the table of the hits and their count, the tracks that play
; their steps (V_MASK less the track of the channel V_DCH).
        ifne    DIGIDRUM
V_DCH           equ     V_GPOS+28
V_DLAST         equ     V_GPOS+30
V_DTRK          equ     V_GPOS+32
V_DLIFE         equ     V_GPOS+34
V_DTAB          equ     V_GPOS+38
V_DN            equ     V_GPOS+42
V_LMASK         equ     V_GPOS+44
VARS_BASE       equ     V_GPOS+46
        endc
        ifeq    DIGIDRUM
VARS_BASE       equ     V_GPOS+28
        endc
; Polymetry: for the tracks of channels A, B and C, their own length (0: the pattern's) and the step they
; play in it.
        ifne    POLY
V_POLY          equ     VARS_BASE
V_SUBF          equ     VARS_BASE+12    ; the fields of a step of a track at a division of its own 
VARS_RTG        equ     VARS_BASE+12+F_SIZE
        endc
        ifeq    POLY
VARS_RTG        equ     VARS_BASE
        endc
        ifne    RTG
V_RTGF          equ     VARS_RTG        ; the fields of a hit of RTG 
V_FRACC         equ     VARS_RTG+F_SIZE ; Frames played: the count of the calls
V_GO            equ     V_FRACC+1       ; V_ON for the entry of play, 0 too for a module with frames played
V_FRD           equ     V_FRACC+2       ; the frames not played of V_FRM frames
V_FRM           equ     V_FRACC+3
VARS_SLD        equ     VARS_RTG+F_SIZE+4
        endc
        ifeq    RTG
VARS_SLD        equ     VARS_RTG
        endc
        ifne    SLD
V_SLDB          equ     VARS_SLD        ; the slides' block of the module 
VARS_ECHO       equ     VARS_SLD+4
        endc
        ifeq    SLD
VARS_ECHO       equ     VARS_SLD
        endc
; Echo: the notes whose repeats are to come (EchoNote), each the serial (0: a free slot), its track and
; the channel of its repeats, its sound, note, VOL and the volume of its sound, its start, the times of its next
; repeat and of the next release (16.16 ticks), the period, the repeats, the drop, the next repeat to start and to
; release, the note ended; the earliest event of them (slot, attack or release), the serial of the last note, the
; Song's tempo, the volume tables of the repeats, a lane and fields for the attack of a repeat.
        ifne    ECHO
E_ID            equ     0
E_SRC           equ     2
E_DST           equ     4
E_SND           equ     6
E_NOTE          equ     10
E_VOL           equ     12
E_SV            equ     14
E_START         equ     16
E_NXON          equ     20
E_NXOFF         equ     24
E_PER           equ     28
E_REPS          equ     32
E_DROP          equ     34
E_ON            equ     36
E_OFF           equ     38
E_ENDED         equ     40
E_KIND          equ     41              ; 1: no event to come
E_NXT           equ     42              ; the earliest of its attack and release to come
E_SIZE          equ     46
ESLOTS          equ     32
ETIE            equ     16              ; (16.16 ticks: a quarter of a sample)
V_ESLOTS        equ     VARS_ECHO
V_ENEXT         equ     VARS_ECHO+ESLOTS*E_SIZE
V_ESLOT         equ     V_ENEXT+4
V_EON           equ     V_ENEXT+8
V_ESTEAL        equ     V_ENEXT+9       ; (echoatk: a slot taken from a note)
V_ESER          equ     V_ENEXT+10
V_ETEMPO        equ     V_ENEXT+12
V_EDIR          equ     V_ENEXT+14
V_ECNT          equ     V_ENEXT+18      ; the slots taken
V_ELANE         equ     V_ENEXT+20
V_EF            equ     V_ELANE+L_SIZE
V_ECBK          equ     (V_EF+F_SIZE+1)&-2      ; (echoatk: the beatK and the tempo of the last period
V_ECPER         equ     V_ECBK+4                ; computed, and that period: two divisions saved)
V_ECBPM         equ     V_ECBK+8
VARS_MIDI       equ     V_ECBK+10
        endc
        ifeq    ECHO
        ifne    ARP
V_ETEMPO        equ     VARS_ECHO       ; the Song's tempo, for the synced arpeggio without the echo 
VARS_MIDI       equ     VARS_ECHO+2
        endc
        ifeq    ARP
VARS_MIDI       equ     VARS_ECHO
        endc
        endc
; Multi-PSG by MIDI: 0 a module alone, 1 the master (PSG 1), $FF a slave.
        ifne    MIDISYNC
V_MIDI          equ     VARS_MIDI
VARS_END        equ     VARS_MIDI+2
        endc
        ifeq    MIDISYNC
VARS_END        equ     VARS_MIDI
        endc
; The ticks played (16.16, the whole part counted): the countdowns of RTG, the arpeggio and the slides are kept as
; times of this clock, so that no tick has to count them down.
; The bank of pitch tables: where the table of a voice was before its attack, when the note takes the same
; one (O_BANKP, O_BANKN, O_BKCNT): the track arpeggio lets it go on.
        ifne    PTAB
V_BKOLD         equ     (VARS_END+1)&-2
VARS_END2       equ     V_BKOLD+6
        endc
        ifeq    PTAB
VARS_END2       equ     VARS_END
        endc
V_CLK           equ     (VARS_END2+1)&-2
; The ticks played since init, a long: the step of a chip vibrato on Free run is (V_TICK - L_VIBORG) modulo
; its cycle.
        ifne    CHIPVIB
V_TICK          equ     V_CLK+4
VARS_SIZE0      equ     V_CLK+8
        endc
        ifeq    CHIPVIB
VARS_SIZE0      equ     V_CLK+4
        endc
; The notes held over a hit: bit c of V_HMASK for channel c, its voice in V_HELD + c x H_STRIDE, laid out
; as a voice for the part an attack writes (O_STATE to O_TMS, and V_SIZE0 to V_SIZE): the frame plays it there.
        ifne    DRUMHOLD
V_HMASK         equ     VARS_SIZE0
V_HELD          equ     (VARS_SIZE0+2)&-2
        ifne    V_SIZE-V_SIZE0
H_STRIDE        equ     V_SIZE
        endc
        ifeq    V_SIZE-V_SIZE0
H_STRIDE        equ     O_RTONE
        endc
VARS_SIZE       equ     V_HELD+3*H_STRIDE
        endc
        ifeq    DRUMHOLD
VARS_SIZE       equ     VARS_SIZE0
        endc
; What init found, for stop to give back (not cleared by init): the timers taken (0: none), the vectors of timers
; A, B and D, then IERA, IERB, IMRA, IMRB, TACR, TBCR and TCDCR.
K_MASK          equ     0
K_VEC           equ     2
K_MFP           equ     14
K_SIZE          equ     22

; The sample tracks (the DMA track of the STE, or the eight tracks of Sample Mix): their own variables, counted
; apart from the others, at the end of the routine. One voice per track, mixed into the buffer of the tick; three
; buffers in turn (the one the STE or timer A plays, the one it plays next, the one being mixed).
        ifne    MIXER
SND             equ     $ffff8900       ; the STE's sound registers: +1 control, +3/5/7 frame start, +$f/$11/$13
                                        ; frame end, +$21 mode
DBUF            equ     504             ; a tick's buffer, at most (kSyrDmaBuffer)
; A DMA track: its stream, the fields of its step (DL_FMASK: bit 0 note, 1 INS, 3 TIE, 4 GAT, 5 Cxx, 6 Zxx), its
; countdowns, its voice.
DL_START        equ     0
DL_PTR          equ     2
DL_EMPTY        equ     4
DL_FMASK        equ     6
DL_FNOTE        equ     8
DL_FINS         equ     9
DL_FVOL         equ     10
DL_FCUT         equ     11
DL_FGAT         equ     12
DL_FSYNC        equ     14
DL_TIED         equ     15
DL_GATEON       equ     16
DL_CUTON        equ     17
DL_ON           equ     18              ; its voice sounds
DL_DLYON        equ     19              ; its step waits for its Dxx, in the high byte of DL_FMASK
DL_GATEACC      equ     20
DL_CUTACC       equ     24
DL_SND          equ     28              ; the sound of the voice
DL_POS          equ     32              ; its position: samples from the first one played, and 1/65536
DL_FRAC         equ     36
DL_STEP         equ     38              ; its step, 16.16
DL_VOL          equ     42              ; its volume table x 256
DL_OWN          equ     44              ; the track's own sound
DL_VMAP         equ     48              ; the volume table of each VOL of the track
DL_GATE         equ     52              ; the track's gate
; RTG: the step's RTG (0: none), the hits left (DL_RTGON, the next one at DL_RTGACC, every DL_RTGPER),
; the VOL of the step (the volume table of the hits: the high nibble of the track's table).
        ifne    RTG
DL_FRTG         equ     54
DL_RTGON        equ     55
DL_RTGLEFT      equ     56
DL_RTGVOL       equ     57
DL_RTGACC       equ     58
DL_RTGPER       equ     62
DL_SIZE         equ     66
        endc
        ifeq    RTG
DL_SIZE         equ     54
        endc
DV_HAS          equ     0               ; the module has DMA tracks
DV_PLAY         equ     1               ; the STE's DMA is started
DV_SPEED        equ     2               ; the last Sxx of the DMA tracks' step (0: none)
DV_BLK          equ     4               ; the module's DMA block
DV_SNDS         equ     8               ; its sounds
DV_WORDS        equ     12              ; words of the mix per tick (16.16) and their running sum
DV_ACC          equ     16
DV_PREV         equ     20              ; the buffer mixed by the tick before (0: none) and its length
DV_PLEN         equ     24
DV_BUFI         equ     26              ; the buffer of the tick: 0, DBUF or 2 x DBUF
DV_BLOCKS       equ     28              ; the tick's mix loop: blocks of 8 samples less 1, and where to enter
DV_JMPM         equ     30              ; the first block (the first voice, the others)
DV_JMPA         equ     32
DV_PRE          equ     34              ; the next step of the DMA tracks is read already
DV_TONE         equ     35              ; the module has the STE's bass and treble
DT_START        equ     36              ; their stream, as a track's
DT_PTR          equ     38
DT_EMPTY        equ     40
DT_FB           equ     42              ; the bxx, txx, gxx, lxx, rxx and mxx of the step ($FF: none), in the order
DT_FT           equ     43              ; of their codes ($8F to $94)
DT_FG           equ     44
DT_FL           equ     45
DT_FR           equ     46
DT_FM           equ     47
DV_YM           equ     48              ; Sample Mix YM: the mix goes to timer A and the YM, not to the DMA
DV_LMC          equ     49              ; the module has the LMC1992's volumes and mix (gxx, lxx, rxx, mxx)
DV_ARM          equ     50              ; a gate or a Cxx of a DMA track may be counting down 
DV_SIL          equ     51              ; the buffers cleared by the last silent ticks, in a row (3: all of them)
DV_LANES        equ     52
DV_VT           equ     DV_LANES+8*DL_SIZE
DV_BUFS         equ     DV_VT+16*256
        ifne    YMMIX
; Sample Mix YM: the buffer timer A plays and its end, the next one the play gives it (0: none yet) and its end,
; the module's volume table.
DV_YPTR         equ     DV_BUFS+3*DBUF
DV_YEND         equ     DV_YPTR+4
DV_YNEXT        equ     DV_YPTR+8
DV_YNEND        equ     DV_YPTR+12
DV_YTAB         equ     DV_YPTR+16
DVARS_SIZE      equ     DV_YTAB+4
        endc
        ifeq    YMMIX
DVARS_SIZE      equ     DV_BUFS+3*DBUF
        endc
        endc

; ------------------------------------------------------------------------------------------------------- Entry
start:
        bra.w   init
        bra.w   rp_stop
        bra.w   play
        bra.w   ctrl
        ifne    MIDISYNC
        bra.w   mplay
        endc
        ifeq    MIDISYNC
        bra.w   play
        endc
        bra.w   fplay

ctrl:
        moveq   #0,d0
        sub.l   a0,a0
        moveq   #0,d1
        ifne    MIXER
        lea     dvars(pc),a0            ; the buffer the last tick mixed, its length
        move.w  DV_PLEN(a0),d1
        move.l  DV_PREV(a0),a0
        endc
        rts

; ------------------------------------------------------------------------------------------------------- Init
init:
        movem.l d1-d7/a1-a6,-(sp)
        movem.l d0-d1/a0,-(sp)
        bsr     tmfree                  ; the timers of an init before this one given back
        movem.l (sp)+,d0-d1/a0
        lea     vars(pc),a6
        move.l  a6,a1
        move.w  #VARS_SIZE/2-1,d2
ini_clr:
        clr.w   (a1)+
        dbra    d2,ini_clr
        ifne    MIDISYNC
; The 'SYM' file of a Multi-PSG Song: +4 the PSG of this Atari (0: PSG 1, the master), +5 the PSGs of the
; Song, +6 the PSG of the first entry of the table, +7 its entries, +8 their offsets (longs, from the file's start).
; The caller's d2.l = 'PSG' x 256 + n plays PSG n + 1 instead of the file's +4. V_MIDI: 1 the master, $FF a slave,
; whose MIDI ACIA loses its receive interrupt (TOS would take the bytes) and what it holds.
        cmp.l   #$53594d01,(a0)
        bne.s   ini_one
        moveq   #0,d2
        move.b  4(a0),d2
        move.l  4(sp),d3                ; the caller's d2
        clr.b   d3
        cmp.l   #$50534700,d3
        bne.s   ini_pf
        move.b  7(sp),d2
ini_pf:
        tst.b   d2
        sne     d3
        bset    #0,d3
        move.b  d3,V_MIDI(a6)
        bpl.s   ini_ms
        lea     $fffffc04.w,a1
        move.b  #$15,(a1)
ini_fl:
        btst    #0,(a1)
        beq.s   ini_ms
        tst.b   2(a1)
        bra.s   ini_fl
ini_ms:
        sub.b   6(a0),d2
        bcs     ini_bad
        cmp.b   7(a0),d2
        bhs     ini_bad
        lsl.w   #2,d2
        add.l   8(a0,d2.w),a0
ini_one:
        endc
        move.l  a0,a5
        move.l  a0,V_MOD(a6)
        cmp.l   #$53595201,(a5)
        bne     ini_bad
        subq.w  #1,d0
        bmi     ini_bad
        cmp.w   8(a5),d0
        bhs     ini_bad
        moveq   #0,d2
        move.w  10(a5),d2
        add.w   d0,d2
        add.w   d0,d2
        moveq   #0,d3
        move.w  (a5,d2.l),d3
        lea     (a5,d3.l),a0
        move.l  a0,V_SONG(a6)
        move.w  28(a0),V_ITEMS(a6)
        move.w  30(a0),V_LOOPITEM(a6)
        moveq   #0,d2
        move.b  1(a0),d2
        move.w  d2,V_SPEED(a6)
        moveq   #0,d2
        move.w  28(a5),d2
        lea     (a5,d2.l),a0
        move.l  a0,V_FACT(a6)
        lea     24+512(a0),a0
        move.l  a0,V_SINE(a6)
        move.w  42(a5),d2
        lea     (a5,d2.l),a0
        move.l  a0,V_SEMI(a6)
        move.w  44(a5),d2
        lea     (a5,d2.l),a0
        move.l  a0,V_TMT(a6)
        move.w  14(a5),d2
        lea     (a5,d2.l),a0
        move.l  a0,V_PER(a6)
        move.w  16(a5),d2
        lea     (a5,d2.l),a0
        move.l  a0,V_BASE(a6)
        move.w  18(a5),d2
        lea     (a5,d2.l),a0
        move.l  a0,V_ATTEN(a6)
        ifne    SLD+ECHO                ; (the echo's tables come after them too, SLD or not)
        lea     2*3*256(a0),a0          ; after the tables of the notes and of the hits of RTG (flag bit 7)
        endc
        ifne    SLD
        move.l  a0,V_SLDB(a6)
        endc
        ifne    FRAMES
        move.b  72(a5),V_FRACC(a6)      ; Frames played: where the count of the calls starts
        move.b  71(a5),d2
        move.b  d2,V_FRM(a6)
        sub.b   70(a5),d2
        move.b  d2,V_FRD(a6)
        endc
        ifne    ECHO
        lea     156(a0),a0              ; the echo's volume tables 
        move.l  a0,V_EDIR(a6)
        move.l  #$7fffffff,V_ENEXT(a6)
        move.l  #$80000000,V_ELANE+L_PKEY(a6)
        endc
        ifne    ECHO+ARP                ; (the synced arpeggio's tempo too)
        movem.l d0-d3,-(sp)
        move.l  V_SONG(a6),a0           ; the Song's tempo: tempoK / tempoStep, rounded
        move.l  24(a0),d1
        move.l  20(a0),d0
        move.l  d1,d2
        lsr.l   #1,d2
        add.l   d2,d0
        bsr     ldiv
        move.w  d0,V_ETEMPO(a6)
        movem.l (sp)+,d0-d3
        endc
        ifeq    RTG
        btst    #7,5(a5)                ; a module with RTG or SLD: not for this routine 
        bne     ini_bad
        endc
        move.w  12(a5),d2
        lea     2(a5,d2.l),a0
        move.l  a0,V_SNDT(a6)
        move.w  20(a5),V_SPT(a6)
        move.w  22(a5),V_SAMPLE16(a6)
        move.w  26(a5),V_MASK(a6)
        ifne    POLY
        btst    #5,5(a5)                ; tracks with a length of their own
        beq.s   ini_np
        move.l  58(a5),V_POLY(a6)       ; (A, then B)
        move.w  62(a5),V_POLY+8(a6)     ; (C)
        move.w  V_POLY+2(a6),V_POLY+4(a6)
        clr.w   V_POLY+2(a6)            ; (the steps: 0)
ini_np:
        btst    #6,5(a5)                ; tracks at a division of their own 
        beq.s   ini_nv
        lea     64(a5),a0
        lea     LANES(a6),a1
        moveq   #2,d3
ini_dv:
        moveq   #0,d2
        move.b  (a0)+,d2                ; divP
        beq.s   ini_dv1
        move.w  d2,L_DIVP(a1)
        move.b  (a0),d2                 ; divQ
        move.w  d2,L_DIVQ(a1)
        move.w  d2,L_SUBU(a1)           ; (the first step of the Song: its own first step at once)
ini_dv1:
        addq.l  #1,a0
        lea     L_SIZE(a1),a1
        dbra    d3,ini_dv
ini_nv:
        endc
        ifeq    POLY
        move.b  5(a5),d2                ; a module with tracks of their own length or division: not for this
        and.b   #$60,d2                 ; routine
        bne     ini_bad
        endc
        ifeq    DIGIDRUM
        btst    #3,27(a5)               ; a module with a Digidrum track: not for this routine
        bne     ini_bad
        endc
        ifeq    NOTEFIRST
        btst    #0,51(a5)               ; or with the Digidrum priority Note 
        bne     ini_bad
        endc
        ifeq    DMA
        move.b  5(a5),d2                ; a module with DMA tracks: likewise (unless they are mixed for the YM)
        and.b   #$0a,d2
        cmp.b   #$02,d2
        beq     ini_bad
        endc
        ifeq    YMMIX
        btst    #3,5(a5)                ; a module whose sample tracks are mixed for the YM
        bne     ini_bad
        endc
        ifne    YMMIX
        btst    #3,5(a5)                ; (mixed for the YM: timer A plays the mix)
        beq.s   ini_ya
        btst    #0,d1
        beq     ini_bad
ini_ya:
        endc
        ifeq    MICROWIRE
        btst    #2,5(a5)                ; or with the STE's bass and treble
        bne     ini_bad
        endc
        ifne    MIXER
        move.l  d1,-(sp)                ; (the timers)
        bsr     dma_init
        move.l  (sp)+,d1
        endc
        ifne    DIGIDRUM
        move.w  26(a5),V_LMASK(a6)
        moveq   #-1,d2
        move.w  d2,V_DCH(a6)
        move.w  d2,V_DLAST(a6)
        moveq   #0,d2
        move.b  50(a5),d2
        move.w  d2,V_DTRK(a6)
        moveq   #0,d2
        move.w  48(a5),d2               ; the Digidrum hits
        beq.s   ini_nd
        lea     (a5,d2.l),a0
        move.w  (a0)+,V_DN(a6)
        move.l  a0,V_DTAB(a6)
ini_nd:
        endc
        lea     LANES(a6),a0
        move.l  V_ATTEN(a6),a1
        lea     36(a5),a2               ; the tracks' own sounds
        moveq   #2,d2
ini_lane:
        move.w  #-1,L_LAST(a0)
        ifne    ARP
        move.w  #-1,L_ARPNOTE(a0)       ; no note of an arpeggio, as the model's (L_ARPRUN 0 means -1)
        endc
        move.l  #$80000000,L_PKEY(a0)   ; no pitch
        move.l  a1,L_ATT(a0)
        lea     256(a1),a1
        moveq   #0,d3
        move.w  (a2)+,d3
        add.w   d3,d3
        move.l  V_SNDT(a6),a3
        move.w  (a3,d3.w),d3
        lea     (a5,d3.l),a3
        move.l  a3,L_OWN(a0)
        lea     L_SIZE(a0),a0
        dbra    d2,ini_lane
        ifne    DIGIDRUM
        move.l  #$7fffffff,L_NEXT(a0)   ; the Digidrum track: no hit
        endc
        lea     VOICES(a6),a0
        moveq   #0,d2
ini_ch:
        move.w  d2,d3
        add.w   d3,d3
        lsl.w   #8,d3
        move.w  d3,O_RTONE(a0)
        moveq   #8,d3
        add.w   d2,d3
        lsl.w   #8,d3
        move.w  d3,O_RVOL(a0)
        btst    d2,d1
        sne     O_TALLOW(a0)
        move.w  d2,d3
        add.w   d3,d3
        lea     tm_cr(pc),a1
        move.w  (a1,d3.w),O_TCRA(a0)
        move.w  tm_dr-tm_cr(a1,d3.w),O_TDRA(a0)
        move.w  tm_vec-tm_cr(a1,d3.w),O_TVECA(a0)
        move.w  tm_sid-tm_cr(a1,d3.w),a2
        adda.l  a1,a2
        move.l  a2,O_HSID(a0)
        ifne    SMC
        lea     SMC_SV(a2),a3           ; the addresses the self-modifying interrupts write to
        move.l  a3,SMC_SEA(a2)
        ifne    DIGIDRUM
        lea     SMC_DP(a2),a3
        move.l  a3,SMC_DIA(a2)
        lea     O_DEND(a0),a3
        move.l  a3,SMC_DCA(a2)
        endc
        endc
        lea     V_SIZE(a0),a0
        addq.w  #1,d2
        cmp.w   #3,d2
        bne.s   ini_ch
        bsr     tmtake
        move.b  #$3f,C_R7(a6)
        move.w  #-1,C_NOWNER(a6)
        move.w  #-1,C_EOWNER(a6)
        move.w  #$ff,C_SHAPE(a6)
        move.b  #-1,V_SYNC(a6)
        move.l  #$7fffffff,V_NEXT(a6)
        bsr     silence
        bsr     prepare                 ; the first step read
        st      V_ON(a6)
        ifne    MIXER
        bsr     dma_prep
        move.b  dvars(pc),d0            ; DV_HAS
        or.b    dvars+DV_TONE(pc),d0
        beq.s   ini_on
        move.b  #1,V_ON(a6)
ini_on:
        endc
        ifne    FRAMES
        move.b  V_ON(a6),d0
        move.l  V_MOD(a6),a0
        tst.b   70(a0)                  ; frames played: play goes by ply_fr, V_GO at 0
        beq.s   ini_go
        moveq   #0,d0
ini_go:
        move.b  d0,V_GO(a6)
        endc
        moveq   #0,d0
        bra.s   ini_x
ini_bad:
        moveq   #-1,d0
ini_x:
        lea     V_SYNC(a6),a0
        movem.l (sp)+,d1-d7/a1-a6
        rts

; The chip silenced: volumes at 0, the mixer off (R7's port bits kept).
silence:
        moveq   #8,d0
        moveq   #0,d1
        bsr     ymw
        moveq   #9,d0
        moveq   #0,d1
        bsr     ymw
        moveq   #10,d0
        moveq   #0,d1
        bsr     ymw
        moveq   #$3f,d1
        bra     wr7

rp_stop:
        movem.l d0-d7/a0-a6,-(sp)
        lea     vars(pc),a6
        ifne    MIDISYNC
        lea     $fffffc04.w,a0          ; the master sends a MIDI stop ($FC); a slave gives the MIDI ACIA its
        move.b  V_MIDI(a6),d1           ; receive interrupt back (TOS's $95)
        beq.s   st_m
        bmi.s   st_s
        moveq   #-4,d1
        bsr     ms_send
        bra.s   st_m
st_s:
        move.b  #$95,(a0)
st_m:
        endc
        bsr.s   haltplay
        movem.l (sp)+,d0-d7/a0-a6
        rts
; haltplay: the play stopped, its timers given back, the chip silenced, the STE's DMA stopped (stop, and a slave's MIDI
; stop: review 22/11/2026, R51). a6 = vars; clobbers d0-d3/a0-a1.
haltplay:
        sf      V_ON(a6)
        ifne    FRAMES
        sf      V_GO(a6)
        endc
        bsr     tmfree
        ifne    MIXER
        bsr     silence
        bra     dma_stop
        endc
        ifeq    MIXER
        bra     silence
        endc

        ifne    MIDISYNC
; ------------------------------------------------------------------------------------------- Multi-PSG by MIDI
; mplay, the play of a 'SYM' file: the master (V_MIDI 1) sends a MIDI clock ($F8) and plays its tick (none
; once its Song is over); a slave (V_MIDI $FF) waits for a clock, at most MS_WAIT turns (about 0.1 s on an 8 MHz
; 68000), then plays its tick. Returns d0.l = 0 (a tick played), 1 (no clock came: no tick) or 2 (the master stopped
; with a MIDI stop, $FC: the slave stopped by haltplay, its timers too). Other bytes are ignored; the count of the turns
; is d2, apart from the byte received (review 22/11/2026, R47). A module alone: play.
MS_WAIT         equ     22000
mplay:
        movem.l d1-d3/a0-a1/a6,-(sp)
        lea     vars(pc),a6
        lea     $fffffc04.w,a0
        moveq   #0,d0
        move.b  V_MIDI(a6),d1
        beq.s   mp_x
        bmi.s   mp_slave
        tst.b   V_ON(a6)
        beq.s   mp_x
        moveq   #-8,d1
        bsr.s   ms_send
        bra.s   mp_x
mp_slave:
        move.l  #MS_WAIT,d2
mp_rx:
        btst    #0,(a0)                 ; a byte received
        bne.s   mp_byte
        subq.l  #1,d2
        bne.s   mp_rx
        moveq   #1,d0
        bra.s   mp_x
mp_byte:
        move.b  2(a0),d1
        cmp.b   #$f8,d1
        beq.s   mp_x
        cmp.b   #$fc,d1
        bne.s   mp_rx
        bsr     haltplay
        moveq   #2,d0
mp_x:
        movem.l (sp)+,d1-d3/a0-a1/a6
        tst.l   d0
        beq     play
        rts
; d1.b sent by the MIDI ACIA (a0 = its status register), once its transmit register is empty.
ms_send:
        btst    #1,(a0)
        beq.s   ms_send
        move.b  d1,2(a0)
        rts
        endc

; ------------------------------------------------------------------------------------------------- Chip writes
; ymw: register d0.b := d1.b (MOVEP: select and data in one instruction). Clobbers d0/a0.
ymw:
        lsl.w   #8,d0
        move.b  d1,d0
        lea     YM.w,a0
        movep.w d0,0(a0)
        rts

; wr7: R7 := d1.b, its bits 6 and 7 (the ports) read from the chip, interrupts masked. Clobbers d0/a0.
wr7:
        move.w  sr,-(sp)
        or.w    #$0700,sr
        lea     YM.w,a0
        move.b  #7,(a0)
        move.b  (a0),d0
        and.b   #$c0,d0
        or.b    d1,d0
        move.b  d0,2(a0)
        move.w  (sp)+,sr
        rts

; ------------------------------------------------------------------------------------------------- MFP timers
; tmtake: d1 = the timers the routine may use (bits 0 to 2: A, B, D). Their vectors and the MFP registers kept for
; stop, the timers stopped, their interrupts enabled. Clobbers d0-d1/a0.
tmtake:
        and.w   #7,d1
        beq.s   tk_x
        lea     tmsave(pc),a0
        move.b  d1,(a0)
        move.l  VEC_A.w,K_VEC(a0)
        move.l  VEC_B.w,K_VEC+4(a0)
        move.l  VEC_D.w,K_VEC+8(a0)
        move.b  IERA.w,K_MFP(a0)
        move.b  IERB.w,K_MFP+1(a0)
        move.b  IMRA.w,K_MFP+2(a0)
        move.b  IMRB.w,K_MFP+3(a0)
        move.b  TACR.w,K_MFP+4(a0)
        move.b  TBCR.w,K_MFP+5(a0)
        move.b  TCDCR.w,K_MFP+6(a0)
        bsr     tmbits
        btst    #0,d1
        beq.s   tk_b
        clr.b   TACR.w                ; (MFP: the read of CLR is harmless)
tk_b:
        btst    #1,d1
        beq.s   tk_d
        clr.b   TBCR.w                ; (MFP: the read of CLR is harmless)
tk_d:
        btst    #2,d1
        beq.s   tk_e
        and.b   #$f0,TCDCR.w
tk_e:
        or.b    d0,IERA.w
        or.b    d0,IMRA.w
        swap    d0
        or.b    d0,IERB.w
        or.b    d0,IMRB.w
tk_x:
        rts

; tmbits: d1 = timers -> d0 = their bits in IERA and IMRA (A: 5, B: 0), and in the high word those in IERB and
; IMRB (D: 4).
tmbits:
        moveq   #0,d0
        btst    #2,d1
        beq.s   tb_1
        moveq   #$10,d0
tb_1:
        swap    d0
        btst    #0,d1
        beq.s   tb_2
        or.w    #$20,d0
tb_2:
        btst    #1,d1
        beq.s   tb_3
        or.w    #$01,d0
tb_3:
        rts

; tmfree: the timers that init took stopped, then their vectors, control registers and interrupt bits as init found
; them. Clobbers d0-d3/a0-a1.
tmfree:
        lea     tmsave(pc),a0
        moveq   #0,d1
        move.b  (a0),d1
        beq     tf_x
        clr.b   (a0)
        btst    #0,d1
        beq.s   tf_b
        clr.b   TACR.w                ; (MFP: the read of CLR is harmless)
        move.l  K_VEC(a0),VEC_A.w
tf_b:
        btst    #1,d1
        beq.s   tf_d
        clr.b   TBCR.w                ; (MFP: the read of CLR is harmless)
        move.l  K_VEC+4(a0),VEC_B.w
tf_d:
        btst    #2,d1
        beq.s   tf_e
        and.b   #$f0,TCDCR.w
        move.l  K_VEC+8(a0),VEC_D.w
tf_e:
        bsr     tmbits
        move.b  K_MFP(a0),d2
        lea     IERA.w,a1
        bsr.s   tf_bits
        move.b  K_MFP+2(a0),d2
        lea     IMRA.w,a1
        bsr.s   tf_bits
        swap    d0
        move.b  K_MFP+1(a0),d2
        lea     IERB.w,a1
        bsr.s   tf_bits
        move.b  K_MFP+3(a0),d2
        lea     IMRB.w,a1
        bsr.s   tf_bits
        btst    #0,d1
        beq.s   tf_f
        move.b  K_MFP+4(a0),TACR.w
tf_f:
        btst    #1,d1
        beq.s   tf_g
        move.b  K_MFP+5(a0),TBCR.w
tf_g:
        btst    #2,d1
        beq.s   tf_x
        moveq   #$0f,d0
        move.b  K_MFP+6(a0),d2
        lea     TCDCR.w,a1
        bsr.s   tf_bits
tf_x:
        rts
; The bits d0.b of the register (a1) as they are in d2.b.
tf_bits:
        and.b   d0,d2
        move.b  d0,d3
        not.b   d3
        and.b   d3,(a1)
        or.b    d2,(a1)
        rts

; The control and data registers of the timers of channels A, B and C, their vectors, their interrupts (from tm_cr).
tm_cr:
        dc.w    TACR&$ffff,TBCR&$ffff,TCDCR&$ffff
tm_dr:
        dc.w    $fa1f,$fa21,$fa25
tm_vec:
        dc.w    VEC_A,VEC_B,VEC_D
tm_sid:
        dc.w    sid_a-tm_cr,sid_b-tm_cr,sid_c-tm_cr

; timeroff: the timer of channel d7 (a4: its voice) stopped. Clobbers a0.
timeroff:
        move.w  O_TCRA(a4),a0
        cmp.w   #2,d7
        beq.s   to_d
        move.b  #0,(a0)
        rts
to_d:
        and.b   #$f0,(a0)               ; timer C keeps its prescaler
        rts

; An FM Voice: the periods of its steps when the period of its note has changed (an attack clears O_FMTP).
tp_fm:
        move.w  O_TPEFF(a4),d1
        bne.s   tp_fm1
        move.w  O_TP(a4),d1
tp_fm1:
        cmp.w   O_FMTP(a4),d1
        beq.s   tp_0
        bsr     fmbuild
        moveq   #GEN_FM,d0
        bra.s   tp_0

; timerplay: d7 = channel, a4 = its voice, which lives and has a timer: the timer as the tick leaves the voice
; (the effect of the model's frame). A start loads the timer; a SID then has the volume register, written at the
; voice's level, a Digidrum too, written with the first value of its sample, a Sync Buzzer R13, written with its
; shape. Afterwards the data, the prescaler and the level or the shape go to the timer when they change.
; Clobbers d0-d2/a0-a1.
timerplay:
        move.b  O_GEN(a4),d0
        move.b  O_VOL4(a4),d2           ; what the interrupt writes; a Digidrum's first value
        cmp.b   #GEN_BUZ,d0
        bhi.s   tp_fm
        bne.s   tp_sv
        st      V_BUZ(a6)
        move.b  O_SHAPE(a4),d2
        bra.s   tp_0
tp_sv:
        tst.b   O_ENVVOL(a4)            ; a SID on the envelope: its high steps play the envelope 
        beq.s   tp_0
        moveq   #$10,d2
tp_0:
        tst.w   O_FXST(a4)              ; and O_TMRF
        ifeq    SMC
        bmi.s   tp_start
        endc
        ifne    SMC
        bmi     tp_start
        endc
        bne.s   tp_01
tp_02:
        tst.b   O_TTYPE(a4)
        ifeq    SMC
        beq.s   tp_start
        endc
        ifne    SMC
        beq     tp_start
        endc
tp_00:
        ifne    SMC
        cmp.b   O_TVAL(a4),d2           ; the level as it was: its interrupt has it already (A6)
        beq.s   tp_0s
        endc
        move.b  d2,O_TVAL(a4)
        ifne    SMC
        cmp.b   #GEN_SID,O_TTYPE(a4)    ; a SID: its level into its interrupt, the value it writes next too
        bne.s   tp_0s                   ; unless that one is 0 (interrupts masked)
        move.l  O_HSID(a4),a0
        move.b  d2,d1
        bset    #7,d1                   ; (bit 7: the phase, which the chip ignores, kept with a level of 0)
        cmp.b   SMC_SE(a0),d1
        beq.s   tp_0s
        move.w  sr,-(sp)
        or.w    #$0700,sr
        move.b  d1,SMC_SE(a0)
        tst.b   SMC_SV(a0)
        beq.s   tp_0z
        move.b  d1,SMC_SV(a0)
tp_0z:
        move.w  (sp)+,sr
tp_0s:
        endc
        move.w  O_SET(a4),d1
        cmp.w   O_TCUR(a4),d1
        beq.s   tp_x
        cmp.b   O_TCUR+1(a4),d1
        beq.s   tp_c
        move.w  O_TDRA(a4),a0
        move.b  d1,(a0)                 ; the timer runs: its next reload value
tp_c:
        move.b  O_SET(a4),d2            ; the prescaler
        cmp.b   O_TCUR(a4),d2
        beq.s   tp_c2
        move.w  O_TCRA(a4),a0
        cmp.w   #2,d7
        beq.s   tp_cd
        move.b  d2,(a0)
tp_c2:
        move.w  d1,O_TCUR(a4)
tp_x:
        rts
tp_cd:
        move.b  (a0),d0                 ; timer C keeps its prescaler
        and.b   #$f0,d0
        or.b    d2,d0
        move.b  d0,(a0)
        bra.s   tp_c2
; The TMR row of the table first, then the timer to start.
tp_01:
        movem.w d0/d2,-(sp)
        bsr     tmrset
        movem.w (sp)+,d0/d2
        tst.b   O_FXST(a4)
        ifeq    SMC
        beq.s   tp_02
        endc
        ifne    SMC
        beq     tp_02
        endc
tp_start:
        sf      O_FXST(a4)
        move.b  d0,O_TTYPE(a4)
        move.w  O_TCRA(a4),a1
        cmp.w   #2,d7
        seq     d1                      ; timer D
        beq.s   tp_s0
        move.b  #0,(a1)                 ; stopped
tp_s1:
        tst.b   O_RTONE(a4)
        bmi.s   tp_sf
tp_s2:
        move.w  O_TVECA(a4),a0
        cmp.b   #GEN_SID,d0
        bne.s   tp_sb
        move.b  d2,O_TVAL(a4)
        move.l  O_HSID(a4),(a0)
        move.b  #1,O_TPHASE(a4)
        ifne    SMC
        move.l  a1,-(sp)                ; (the timer stopped) its interrupt writes 0 first, then the level
        move.l  O_HSID(a4),a1
        sf      SMC_SV(a1)
        move.b  d2,SMC_SE(a1)
        bset    #7,SMC_SE(a1)
        move.l  (sp)+,a1
        endc
        st      C_VOL(a6,d7.w)          ; the register is the interrupt's: its value unknown from here on
        move.w  O_RVOL(a4),d0
        bra.s   tp_sw
tp_s0:
        and.b   #$f0,(a1)               ; timer C keeps its prescaler
        bra.s   tp_s1
; The tone registers back from an FM Voice, unless an FM Voice starts.
tp_sf:
        cmp.b   #GEN_FM,d0
        beq.s   tp_s2
        bsr     tonefree
        move.b  O_TTYPE(a4),d0
        bra.s   tp_s2
tp_sb:
        ifne    DIGIDRUM
        cmp.b   #GEN_DRUM,d0
        beq.s   tp_sdr
        endc
        cmp.b   #GEN_FM,d0
        beq.s   tp_sfm
        move.b  d2,O_TVAL(a4)
        move.l  O_HSID(a4),d0
        add.l   #buz_a-sid_a,d0
        move.l  d0,(a0)
        sf      V_R13D(a6)
        move.w  #$0d00,d0
        ifne    DIGIDRUM
        bra.s   tp_sw
        endc
        ifne    DIGIDRUM
; A Digidrum: the play writes the sample's first value, the interrupt the others up to its end.
tp_sdr:
        move.l  O_HSID(a4),d0
        add.l   #drm_a-sid_a,d0
        move.l  d0,(a0)
        move.l  O_SND(a4),a0
        move.l  (a0)+,d0
        add.l   a5,d0
        addq.l  #1,d0
        ifeq    SMC
        move.l  d0,O_DPTR(a4)
        subq.l  #1,d0
        add.l   (a0),d0
        move.l  d0,O_DEND(a4)
        endc
        ifne    SMC
        move.l  (a0),d1                 ; (the timer stopped) the values after the first, the pointer into its
        subq.l  #1,d1                   ; interrupt
        move.l  d1,O_DEND(a4)
        move.l  O_HSID(a4),a0
        move.l  d0,SMC_DP(a0)
        endc
        st      C_VOL(a6,d7.w)
        move.w  O_RVOL(a4),d0
        endc
tp_sw:
        move.b  d2,d0
        lea     YM.w,a0
        movep.w d0,0(a0)
tp_sx:
        move.w  O_TDRA(a4),a0
        move.w  O_SET(a4),d0
        move.w  d0,O_TCUR(a4)
        move.b  d0,(a0)                 ; the timer is stopped: its counter is loaded too
        move.b  O_SET(a4),d0            ; the prescaler: started
        tst.b   d1
        bne.s   tp_sd
        move.b  d0,(a1)
        rts
tp_sd:
        or.b    d0,(a1)
        rts
tp_sfm:
        move.l  O_HSID(a4),d0           ; an FM Voice: its interrupt writes the tone registers, from its first step
        add.l   #fmi_a-sid_a,d0
        move.l  d0,(a0)
        sf      O_FMAT(a4)
        bra.s   tp_sx
; fmbuild: a4 = an FM Voice, d1.w = the period of its note: the periods of its steps, for its interrupt (each one a
; word, written at once: the interrupt never reads half of one). Those of the note played plain come from the
; module; otherwise the distinct steps are computed first, on the stack. Clobbers d0-d2/a0-a1.
fmbuild:
        move.w  d1,O_FMTP(a4)
        move.l  O_SND(a4),a0
        lea     O_FMTAB(a4),a1
        moveq   #0,d0
        tst.w   O_TPEFF(a4)
        bne.s   fb_0
        tst.w   O_FINE(a4)
        bne.s   fb_0
        move.b  S_FMN(a0),d0
        move.b  d0,O_FMLEN(a4)
        move.w  d0,d2
        mulu    O_NOTE(a4),d0
        add.w   S_FMNOTES(a0),d0
        lea     (a5,d0.l),a0
        neg.w   d2
        jmp     fb_c(pc,d2.w)           ; a MOVE of two bytes for each step
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
        move.w  (a0)+,(a1)+
fb_c:
        rts
fb_0:
        move.l  d3,-(sp)
        move.b  S_FMN(a0),O_FMLEN(a4)
        move.w  S_FM(a0),d0
        lea     18(a5,d0.l),a0
        move.w  (a0)+,d3
        move.w  (a0)+,d0
        btst    #1,d0
        beq.s   fb_5
        bsr.s   fb_calc                 ; each step has its own period: straight to the table
        move.l  (sp)+,d3
        rts
fb_5:
        lea     -32(sp),sp
        move.l  sp,a1
        bsr.s   fb_calc
        move.w  (a0)+,d3
        lea     O_FMTAB(a4),a1
        moveq   #0,d0
fb_4:
        move.b  (a0)+,d0
        move.w  (sp,d0.w),(a1)+
        dbra    d3,fb_4
        lea     32(sp),sp
        move.l  (sp)+,d3
        rts
; The periods of the d3.w + 1 steps at (a0), to (a1); bit 0 of d0: multiples, the period between 1 and 4095
; (semitones never bring it out of 0 to 4095).
fb_calc:
        btst    #0,d0
        beq.s   fb_s
fb_1:
        move.w  d1,d0
        move.w  (a0)+,d2
        lsl.w   d2,d0
        add.w   (a0)+,d0
        mulu    (a0)+,d0
        swap    d0
        tst.w   d0
        bne.s   fb_2
        moveq   #1,d0
fb_2:
        cmp.w   #4095,d0
        bls.s   fb_3
        move.w  #4095,d0
fb_3:
        move.w  d0,(a1)+
        dbra    d3,fb_1
        rts
fb_s:
        move.w  d1,d0
        move.w  (a0)+,d2
        lsl.w   d2,d0
        add.w   (a0)+,d0
        mulu    (a0)+,d0
        swap    d0
        move.w  d0,(a1)+
        dbra    d3,fb_s
        rts

; tmrset: d7 = channel, a4 = its voice, whose sound has its own timer and a TMR row: O_SET, the setting of the step
; that the frame of this tick played, the sound's own without one or when the table does not play. The step is the
; one the next frame plays when it has frames left (T_TMR), the one before it otherwise (T_TMRP).
; Clobbers d0-d1/a0-a1.
tmrset:
        ifne    DIGIDRUM
        cmp.b   #GEN_DRUM,O_GEN(a4)     ; (O_TMRF may be left from another voice of the channel)
        beq.s   tm_no
        endc
        move.l  O_SND(a4),a0
        tst.b   S_TMRF(a0)
        beq.s   tm_no
        move.w  S_OWN(a0),d1
        beq.s   tm_no
        btst    #3,O_FLAGS(a4)
        beq.s   tm_set
        tst.b   O_VBLON(a4)
        beq.s   tm_set
        move.w  d7,d0
        mulu    #L_SIZE,d0
        lea     LANES+L_MODOFF(a6),a1
        tst.b   (a1,d0.w)
        ifne    PTAB
        bmi.s   tm_set                  ; (M00; positive: a table of the bank)
        endc
        ifeq    PTAB
        bne.s   tm_set
        endc
        move.l  O_TABP(a4),a1
        move.b  O_ORNCNT(a4),d0
        cmp.b   S_RATE(a0),d0
        bne.s   tm_1
        addq.l  #T_TMRP-T_TMR,a1
tm_1:
        move.w  T_TMR(a1),d0
        beq.s   tm_set
        move.w  d0,d1
tm_set:
        move.w  d1,O_SET(a4)
        rts
tm_no:
        sf      O_TMRF(a4)
        rts

; tonefree: the tone registers of channel d7 (a4: its voice), left to the interrupt of an FM Voice, are the play's
; again, at the period the play has for them (the timer is stopped). Clobbers d0/a0.
tonefree:
        bclr    #7,O_RTONE(a4)
        beq.s   tfr_x
        move.l  a1,-(sp)
        lea     C_TONE(a6),a0
        adda.w  d7,a0
        adda.w  d7,a0
        lea     YM.w,a1
        move.w  O_RTONE(a4),d0
        move.b  1(a0),d0
        movep.w d0,0(a1)
        add.w   #$100,d0
        move.b  (a0),d0
        movep.w d0,0(a1)
        move.l  (sp)+,a1
tfr_x:
        rts

; timerset: a4 = a voice with a timer, d3.l = its pitch above its note's and its Fxx (the table, the vibrato), in
; 1/256 semitone: O_SET, the setting of its timer (timerOf()). Clobbers d0-d2/a0.
timerset:
        move.l  O_SND(a4),a0
        move.w  S_OWN(a0),d0
        bne.s   ts_own
        ifne    SLD
        move.l  O_PCUR(a4),d2           ; the slide in progress: its pitch above the note's 
        sub.l   O_P1(a4),d2
        add.l   d3,d2
        bne.s   ts_tab
        endc
        ifeq    SLD
        tst.l   d3
        bne.s   ts_tab
        endc
        tst.w   O_FINE(a4)
        bne.s   ts_tab
        moveq   #0,d0                   ; the note played plain: the sound's table
        move.w  O_NOTE(a4),d0
        add.w   d0,d0
        add.w   S_TIMERS(a0),d0
        move.w  (a5,d0.l),d0
ts_set:
        move.w  d0,O_SET(a4)
        rts
; The sound's own timer. With a TMR row, tmrset has the last word at the end of each tick, and before the timer
; starts (O_FXST 1 instead of $FF).
ts_own:
        move.w  d0,O_SET(a4)
        move.b  S_TMRF(a0),O_TMRF(a4)
        beq.s   ts_o1
        tst.b   O_FXST(a4)
        beq.s   ts_o1
        move.b  #1,O_FXST(a4)
ts_o1:
        rts
; The table of the timer pitches: the entries of the pitch's span, up to the one that ends after it.
ts_tab:
        moveq   #0,d0
        move.w  O_NOTE(a4),d0
        lsl.w   #8,d0
        ifne    SLD
        add.l   d2,d0
        endc
        ifeq    SLD
        add.l   d3,d0
        endc
        move.w  O_FINE(a4),d1
        ext.l   d1
        add.l   d1,d0
        move.w  S_TKEY(a0),d1
        ext.l   d1
        add.l   d1,d0
        bpl.s   ts_1
        moveq   #0,d0
ts_1:
        cmp.l   #$fffe,d0
        bls.s   ts_2
        move.l  #$fffe,d0
ts_2:
        move.l  V_TMT(a6),a0
        move.l  d0,d1
        moveq   #0,d2
        move.w  (a0),d2
        sub.l   d2,d1
        asr.l   #6,d1
        bpl.s   ts_3
        moveq   #0,d1
ts_3:
        cmp.w   2(a0),d1
        blo.s   ts_4
        move.w  2(a0),d1
        subq.w  #1,d1
ts_4:
        add.w   d1,d1
        move.w  4(a0,d1.w),d1
        lea     (a0,d1.w),a0
ts_5:
        cmp.w   (a0),d0
        blo.s   ts_6
        addq.l  #4,a0
        bra.s   ts_5
ts_6:
        move.w  2(a0),d0
        bra     ts_set

; The timer interrupts of channels A, B and C, channel after channel: SID, Sync Buzzer, Digidrum, FM Voice, the
; same instructions for each channel, so that each one lies as far from the SID interrupt of its channel (O_HSID)
; as on channel A. Each ends its interrupt in the in-service register (software end of interrupt, as TOS sets the
; MFP). Level 6: no other MFP interrupt comes between two writes to the chip.
; SID: the volume register switched between the voice's level and 0 (phase 1: the level is out).
; Sync Buzzer: R13 written again, the envelope restarts.
; Digidrum: the next value of the sample to the volume register; at its end, the timer stopped and the volume 0.
; FM Voice: the tone period of the next step to the tone registers of the channel, fine then coarse.
sid_a:
        ifeq    SMC
        move.l  a0,-(sp)
        lea     vars+VOICES+O_TVAL(pc),a0
        move.b  #8,YM.w
        bchg    #0,1(a0)
        beq.s   sa_hi
        move.b  #0,YM+2.w
        move.b  #$df,ISRA.w          ; (its end again, not a BRA.S: 10 cycles less at each low phase)
        move.l  (sp)+,a0
        rte
sa_hi:
        move.b  (a0),YM+2.w
        move.b  #$df,ISRA.w
        move.l  (sp)+,a0
        rte
        endc
        ifne    SMC
; (self-modifying: the value written is the immediate of sa_v, which the EOR switches between 0 and the level with
; bit 7 set, the phase, which the chip's 5-bit volume register ignores; the play sets both, the EOR's address at init)
        move.b  #8,YM.w
sa_v:
        move.b  #0,YM+2.w
sa_e:
        eor.b   #0,$12345678
        move.b  #$df,ISRA.w
        rte
        endc
buz_a:
        move.b  #13,YM.w
        move.b  vars+VOICES+O_TVAL(pc),YM+2.w
        move.b  #$df,ISRA.w
        rte
        ifne    DIGIDRUM
drm_a:
        ifeq    SMC
        movem.l a0-a1,-(sp)
        lea     vars+VOICES+O_DPTR(pc),a1
        move.l  (a1)+,a0
        cmp.l   (a1),a0
        bhs.s   da_end
        move.b  #8,YM.w
        move.b  (a0)+,YM+2.w
        move.l  a0,-(a1)
da_x:
        move.b  #$df,ISRA.w
        movem.l (sp)+,a0-a1
        rte
da_end:
        clr.b   TACR.w                ; (MFP: the read of CLR is harmless)
        move.b  #8,YM.w
        move.b  #0,YM+2.w
        bra.s   da_x
        endc
        ifne    SMC
; (self-modifying: the sample's pointer in the MOVE, the count of the values left in O_DEND)
da_c:
        subq.l  #1,$12345678
        bcs.s   da_end
        move.b  #8,YM.w
da_p:
        move.b  $12345678,YM+2.w
da_i:
        addq.l  #1,$12345678
da_x:
        move.b  #$df,ISRA.w
        rte
da_end:
        clr.b   TACR.w                ; (MFP: the read of CLR is harmless)
        move.b  #8,YM.w
        move.b  #0,YM+2.w
        bra.s   da_x
        endc
        endc
        ifne    SMC
; The operands of the self-modifying interrupts, from the SID interrupt of their channel (the same on each one):
; the value a SID writes, its level in the EOR and the EOR's address; a Digidrum's pointer, where its ADDQ keeps it,
; where its SUBQ counts.
SMC_SV          equ     sa_v-sid_a+3
SMC_SE          equ     sa_e-sid_a+3
SMC_SEA         equ     sa_e-sid_a+4
        ifne    DIGIDRUM
SMC_DP          equ     da_p-sid_a+2
SMC_DIA         equ     da_i-sid_a+2
SMC_DCA         equ     da_c-sid_a+2
        endc
        endc
fmi_a:
        movem.l d0/a0,-(sp)
        lea     vars+VOICES+O_FMAT(pc),a0
        moveq   #0,d0
        move.b  (a0),d0
        move.b  #0,YM.w
        move.b  O_FMTAB-O_FMAT+1(a0,d0.w),YM+2.w
        move.b  #1,YM.w
        move.b  O_FMTAB-O_FMAT(a0,d0.w),YM+2.w
        addq.b  #2,d0
        cmp.b   O_FMLEN-O_FMAT(a0),d0
        blo.s   fia_k
        moveq   #0,d0
fia_k:
        move.b  d0,(a0)
        move.b  #$df,ISRA.w
        movem.l (sp)+,d0/a0
        rte
sid_b:
        ifeq    SMC
        move.l  a0,-(sp)
        lea     vars+VOICES+V_SIZE+O_TVAL(pc),a0
        move.b  #9,YM.w
        bchg    #0,1(a0)
        beq.s   sb_hi
        move.b  #0,YM+2.w
        move.b  #$fe,ISRA.w          ; (its end again, not a BRA.S: 10 cycles less at each low phase)
        move.l  (sp)+,a0
        rte
sb_hi:
        move.b  (a0),YM+2.w
        move.b  #$fe,ISRA.w
        move.l  (sp)+,a0
        rte
        endc
        ifne    SMC
; (self-modifying: the value written is the immediate of sb_v, which the EOR switches between 0 and the level with
; bit 7 set, the phase, which the chip's 5-bit volume register ignores; the play sets both, the EOR's address at init)
        move.b  #9,YM.w
sb_v:
        move.b  #0,YM+2.w
sb_e:
        eor.b   #0,$12345678
        move.b  #$fe,ISRA.w
        rte
        endc
buz_b:
        move.b  #13,YM.w
        move.b  vars+VOICES+V_SIZE+O_TVAL(pc),YM+2.w
        move.b  #$fe,ISRA.w
        rte
        ifne    DIGIDRUM
drm_b:
        ifeq    SMC
        movem.l a0-a1,-(sp)
        lea     vars+VOICES+V_SIZE+O_DPTR(pc),a1
        move.l  (a1)+,a0
        cmp.l   (a1),a0
        bhs.s   db_end
        move.b  #9,YM.w
        move.b  (a0)+,YM+2.w
        move.l  a0,-(a1)
db_x:
        move.b  #$fe,ISRA.w
        movem.l (sp)+,a0-a1
        rte
db_end:
        clr.b   TBCR.w                ; (MFP: the read of CLR is harmless)
        move.b  #9,YM.w
        move.b  #0,YM+2.w
        bra.s   db_x
        endc
        ifne    SMC
; (self-modifying: the sample's pointer in the MOVE, the count of the values left in O_DEND)
db_c:
        subq.l  #1,$12345678
        bcs.s   db_end
        move.b  #9,YM.w
db_p:
        move.b  $12345678,YM+2.w
db_i:
        addq.l  #1,$12345678
db_x:
        move.b  #$fe,ISRA.w
        rte
db_end:
        clr.b   TBCR.w                ; (MFP: the read of CLR is harmless)
        move.b  #9,YM.w
        move.b  #0,YM+2.w
        bra.s   db_x
        endc
        endc
fmi_b:
        movem.l d0/a0,-(sp)
        lea     vars+VOICES+V_SIZE+O_FMAT(pc),a0
        moveq   #0,d0
        move.b  (a0),d0
        move.b  #2,YM.w
        move.b  O_FMTAB-O_FMAT+1(a0,d0.w),YM+2.w
        move.b  #3,YM.w
        move.b  O_FMTAB-O_FMAT(a0,d0.w),YM+2.w
        addq.b  #2,d0
        cmp.b   O_FMLEN-O_FMAT(a0),d0
        blo.s   fib_k
        moveq   #0,d0
fib_k:
        move.b  d0,(a0)
        move.b  #$fe,ISRA.w
        movem.l (sp)+,d0/a0
        rte
sid_c:
        ifeq    SMC
        move.l  a0,-(sp)
        lea     vars+VOICES+2*V_SIZE+O_TVAL(pc),a0
        move.b  #10,YM.w
        bchg    #0,1(a0)
        beq.s   sc_hi
        move.b  #0,YM+2.w
        move.b  #$ef,ISRB.w          ; (its end again, not a BRA.S: 10 cycles less at each low phase)
        move.l  (sp)+,a0
        rte
sc_hi:
        move.b  (a0),YM+2.w
        move.b  #$ef,ISRB.w
        move.l  (sp)+,a0
        rte
        endc
        ifne    SMC
; (self-modifying: the value written is the immediate of sc_v, which the EOR switches between 0 and the level with
; bit 7 set, the phase, which the chip's 5-bit volume register ignores; the play sets both, the EOR's address at init)
        move.b  #10,YM.w
sc_v:
        move.b  #0,YM+2.w
sc_e:
        eor.b   #0,$12345678
        move.b  #$ef,ISRB.w
        rte
        endc
buz_c:
        move.b  #13,YM.w
        move.b  vars+VOICES+2*V_SIZE+O_TVAL(pc),YM+2.w
        move.b  #$ef,ISRB.w
        rte
        ifne    DIGIDRUM
drm_c:
        ifeq    SMC
        movem.l a0-a1,-(sp)
        lea     vars+VOICES+2*V_SIZE+O_DPTR(pc),a1
        move.l  (a1)+,a0
        cmp.l   (a1),a0
        bhs.s   dcc_end
        move.b  #10,YM.w
        move.b  (a0)+,YM+2.w
        move.l  a0,-(a1)
dcc_x:
        move.b  #$ef,ISRB.w
        movem.l (sp)+,a0-a1
        rte
dcc_end:
        and.b   #$f0,TCDCR.w            ; timer C keeps its prescaler
        move.b  #10,YM.w
        move.b  #0,YM+2.w
        bra.s   dcc_x
        endc
        ifne    SMC
; (self-modifying: the sample's pointer in the MOVE, the count of the values left in O_DEND)
dcc_c:
        subq.l  #1,$12345678
        bcs.s   dcc_end
        move.b  #10,YM.w
dcc_p:
        move.b  $12345678,YM+2.w
dcc_i:
        addq.l  #1,$12345678
dcc_x:
        move.b  #$ef,ISRB.w
        rte
dcc_end:
        and.b   #$f0,TCDCR.w            ; timer C keeps its prescaler
        move.b  #10,YM.w
        move.b  #0,YM+2.w
        bra.s   dcc_x
        endc
        endc
fmi_c:
        movem.l d0/a0,-(sp)
        lea     vars+VOICES+2*V_SIZE+O_FMAT(pc),a0
        moveq   #0,d0
        move.b  (a0),d0
        move.b  #4,YM.w
        move.b  O_FMTAB-O_FMAT+1(a0,d0.w),YM+2.w
        move.b  #5,YM.w
        move.b  O_FMTAB-O_FMAT(a0,d0.w),YM+2.w
        addq.b  #2,d0
        cmp.b   O_FMLEN-O_FMAT(a0),d0
        blo.s   fic_k
        moveq   #0,d0
fic_k:
        move.b  d0,(a0)
        move.b  #$ef,ISRB.w
        movem.l (sp)+,d0/a0
        rte

; ------------------------------------------------------------------------------------------------------- Play
; fplay: the same tick, no register kept: 60 bytes left on the stack for the restore at the end, which brings back
; anything (120 cycles less than play).
fplay:
        lea     -60(sp),sp
        bra.s   ply_go
play:
        movem.l d0-d7/a0-a6,-(sp)
ply_go:
        lea     vars(pc),a6
; Frames played: the entry tests V_GO, V_ON for a module that plays every call and 0 for one that plays n of
; m calls, which goes by ply_fr: nothing more for the others.
        ifeq    MIXER
        ifne    FRAMES
        tst.b   V_GO(a6)
        beq     ply_fr
        endc
        ifeq    FRAMES
        tst.b   V_ON(a6)
        beq     ply_x
        endc
        endc
        ifne    MIXER
; A module with DMA tracks (V_ON = 1) plays its tick between dma_frame and dma_tick: the tick of the chip returns
; to ply_dma, through 60 bytes of the stack that its restore takes and that nothing needs (cheaper than a second
; save of the registers), and costs nothing more to a module without them.
        ifne    FRAMES
        move.b  V_GO(a6),d0
        bmi.s   ply_main
        beq     ply_fr
        endc
        ifeq    FRAMES
        move.b  V_ON(a6),d0
        bmi.s   ply_main
        beq     ply_x
        endc
        bsr     dma_frame               ; first of all: the STE plays next the buffer of the tick before
        pea     ply_dma(pc)
        lea     -60(sp),sp
        endc
ply_main:
        sf      V_DID(a6)
        move.l  V_MOD(a6),a5
; A step is due in this tick, read already: the gate of a track whose step starts a note has nothing left to do
; when its voice has an ADSR release (the released voice counts for the others as a held one until the attack
; replaces it) or fades without the envelope (the attack sets its volume again). The gate is given up.
        tst.l   V_STEPACC(a6)
        bgt     ply_ev                  ; (a word: ply_gd's test of the arpeggio)
        tst.b   V_PRE(a6)
        ifne    DELAY
        beq     ply_ev
        endc
        ifeq    DELAY
        beq.s   ply_ev
        endc
        tst.b   V_NOFF(a6)
        bne.s   ply_ev
        lea     LANES+L_GATEON(a6),a0   ; most often, no gate is left
        tst.b   (a0)
        bne.s   ply_g0
        tst.b   L_SIZE(a0)
        bne.s   ply_g0
        tst.b   2*L_SIZE(a0)
        beq.s   ply_ev
ply_g0:
        lea     LANES(a6),a3
        lea     VOICES(a6),a4
        lea     FIELDS(a6),a2
        moveq   #2,d7
ply_gl:
        tst.b   L_GATEON(a3)
        beq.s   ply_gn
        tst.w   (a2)                    ; F_MASK: a note
        bpl.s   ply_gn
        ifne    DELAY
        tst.b   F_DLY(a2)               ; (that waits for its Dxx: the gate has the time before it)
        bne.s   ply_gn
        endc
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   ply_gn
        btst    #7,O_FLAGS(a4)
        bne.s   ply_gd
        tst.b   O_ENVVOL(a4)
        bne.s   ply_gn
ply_gd:
        sf      L_GATEON(a3)
        tst.w   L_CUTON(a3)             ; and L_RETON
        bne.s   ply_gc
        ifne    RTG
        tst.b   L_RTGON(a3)
        bne.s   ply_gc
        endc
        ifne    ARP
        tst.b   L_ARPRUN(a3)            ; a step of the arpeggio still due in the tick 
        bne.s   ply_gc
        endc
        move.l  #$7fffffff,L_NEXT(a3)
        bra.s   ply_gn
ply_gc:
        bsr     lanedue
ply_gn:
        lea     L_SIZE(a3),a3
        lea     V_SIZE(a4),a4
        lea     F_SIZE(a2),a2
        dbra    d7,ply_gl
; The events due at this tick, earliest first: the step before the countdowns at the same time, the tracks in their
; order, Rxx, the gate, then Cxx (tick() of the model).
ply_ev:
        tst.l   V_NEXT(a6)
        ble.s   ply_pick
        tst.l   V_STEPACC(a6)           ; no countdown due: the step, if it is
        bgt     ply_ends
        ifne    SLD
        move.l  V_STEPACC(a6),d0        ; the steps of the slides due by then first 
        bsr     glides
        endc
        bsr     step
        bra.s   ply_ev
; The earliest of the step and of the tracks' countdowns (L_NEXT: the earliest of a track, or an earlier time).
ply_pick:
        moveq   #1,d5                   ; best time
        moveq   #-1,d4                  ; the track x 2 (-1: the step, or none)
        move.l  V_STEPACC(a6),d0
        bgt.s   ply_e1
        move.l  d0,d5
ply_e1:
        move.l  LANES+L_NEXT(a6),d0
        bgt.s   ply_e2
        cmp.l   d5,d0
        bge.s   ply_e2
        move.l  d0,d5
        moveq   #0,d4
ply_e2:
        move.l  LANES+L_SIZE+L_NEXT(a6),d0
        bgt.s   ply_e3
        cmp.l   d5,d0
        bge.s   ply_e3
        move.l  d0,d5
        moveq   #2,d4
ply_e3:
        move.l  LANES+2*L_SIZE+L_NEXT(a6),d0
        bgt.s   ply_e4
        cmp.l   d5,d0
        bge.s   ply_e4
        move.l  d0,d5
        moveq   #4,d4
ply_e4:
        ifne    ECHO
; The repeats of the echo, after the sequencer's events of the same time (the end of the Digidrum
; track's hit too).
; Their times, from periods rounded down, come a little early where the engine's fall on the step's: the
; sequencer's within ETIE after them go first.
        move.l  V_ENEXT(a6),d0
        bgt.s   ply_e4e
        moveq   #ETIE,d2
        add.l   d0,d2
        moveq   #1,d1
        cmp.l   d1,d5
        beq.s   ply_e4t                 ; (none of the sequencer)
        cmp.l   d5,d2
        bge.s   ply_e4e
ply_e4t:
        ifne    DIGIDRUM
        tst.w   d4
        bpl.s   ply_e4d
        move.l  LANES+3*L_SIZE+L_NEXT(a6),d1
        bgt.s   ply_e4d
        cmp.l   d2,d1
        bgt.s   ply_e4d
        cmp.l   d5,d1
        bge.s   ply_e4d
        move.l  d1,d0
        bra     ply_dh
ply_e4d:
        endc
        move.l  d0,d5
        bra     ply_echo
ply_e4e:
        endc
        tst.w   d4
        ifne    ECHO
        bpl     ply_cd
        else
        bpl.s   ply_cd
        endc
        ifne    DIGIDRUM
        move.l  LANES+3*L_SIZE+L_NEXT(a6),d0    ; no countdown of a track: the end of the steps of the Digidrum
        bgt.s   ply_e40                         ; track's hit, when it comes before the step
        cmp.l   d5,d0
        blt     ply_dh
        endc
ply_e40:
        ifne    DIGIDRUM
        ifne    DELAY
        tst.b   LANES+3*L_SIZE+L_RTGON(a6)      ; the Digidrum track's step waits for its Dxx 
        bne.s   ply_e4w
ply_e4n:
        endc
        endc
        tst.l   d5
        bgt.s   ply_e5
        ifne    SLD
        move.l  d5,d0
        bsr     glides
        endc
        bsr     step
        bra     ply_ev
        ifne    DIGIDRUM
        ifne    DELAY
; The step of the Digidrum track that waits for its Dxx, when it comes before the step: after the countdowns of the
; tracks and the end of the hit before it. Not yet: the step if it is due, and the track looked at again in the next
; tick.
ply_e4w:
        move.l  LANES+3*L_SIZE+L_RTGACC(a6),d0
        sub.l   V_CLK(a6),d0
        bgt.s   ply_e4x
        cmp.l   d5,d0
        blt     ply_dd
ply_e4x:
        tst.l   d5
        ble.s   ply_e4n
        moveq   #0,d0
        bra.s   ply_e9d
        endc
        endc
ply_e5:
        move.l  LANES+L_NEXT(a6),d0     ; none due: no search before the earliest of them
        cmp.l   LANES+L_SIZE+L_NEXT(a6),d0
        ble.s   ply_e6
        move.l  LANES+L_SIZE+L_NEXT(a6),d0
ply_e6:
        cmp.l   LANES+2*L_SIZE+L_NEXT(a6),d0
        ble.s   ply_e7
        move.l  LANES+2*L_SIZE+L_NEXT(a6),d0
ply_e7:
        ifne    DIGIDRUM
        cmp.l   LANES+3*L_SIZE+L_NEXT(a6),d0
        ble.s   ply_e8
        move.l  LANES+3*L_SIZE+L_NEXT(a6),d0
        endc
ply_e8:
        ifne    ECHO
        cmp.l   V_ENEXT(a6),d0
        ble.s   ply_e9
        move.l  V_ENEXT(a6),d0
ply_e9:
        endc
ply_e9d:
        move.l  d0,V_NEXT(a6)
        bra     ply_ends
        ifne    ECHO
; An event of the echo at d5: the attack of the slot's next repeat, or its next release; the slot free once all its
; repeats are released.
ply_echo:
        move.l  V_ESLOT(a6),a1
        move.l  a1,-(sp)
        tst.b   V_EON(a6)
        beq.s   pe_off
        move.w  E_ON(a1),d0
        addq.w  #1,E_ON(a1)
        move.l  E_PER(a1),d1
        add.l   d1,E_NXON(a1)
        bsr     echoplay
        bra.s   pe_1
pe_off:
        move.w  E_OFF(a1),d0
        addq.w  #1,E_OFF(a1)
        move.l  E_PER(a1),d1
        add.l   d1,E_NXOFF(a1)
        move.l  d5,d1
        bsr     echostop
pe_1:
        move.l  (sp)+,a1
        move.l  a1,a0
        bsr     eslot
        move.w  E_OFF(a1),d0
        cmp.w   E_REPS(a1),d0
        bls.s   pe_2
        clr.w   E_ID(a1)
        subq.w  #1,V_ECNT(a6)
pe_2:
        bsr     echonext
        bra     ply_pick
        endc
ply_lo:
        dc.w    LANES,LANES+L_SIZE,LANES+2*L_SIZE
ply_vo:
        dc.w    VOICES,VOICES+V_SIZE,VOICES+2*V_SIZE
; The countdown of the track at that time: Rxx, the gate, then Cxx.
ply_cd:
        move.w  ply_lo(pc,d4.w),d0
        lea     (a6,d0.w),a3
        move.w  ply_vo(pc,d4.w),d0
        lea     (a6,d0.w),a4
        move.w  d4,d7
        lsr.w   #1,d7
        ifne    RTG
        tst.b   L_RTGON(a3)             ; a hit of RTG first (laneCount())
        beq.s   ply_k
        ifne    DELAY
        bgt.s   ply_k0                  ; (a step that waits for its Dxx: after the countdowns of its time)
        endc
        move.l  L_RTGACC(a3),d0
        sub.l   V_CLK(a6),d0
        cmp.l   d0,d5
        beq     ply_rt
        bra.s   ply_k0
ply_k:
        endc
        tst.w   L_CUTON(a3)             ; and L_RETON: the gate alone, most often
        bne.s   ply_k0
        tst.b   L_GATEON(a3)
        ifne    ARP
        beq.s   ply_ka
        cmp.l   L_GATEACC(a3),d5
        bne.s   ply_ka
        endc
        ifeq    ARP
        beq.s   ply_k3
        cmp.l   L_GATEACC(a3),d5
        bne.s   ply_k3
        endc
        sf      L_GATEON(a3)
        ifeq    POLY
        ifne    ARP
        tst.b   L_ARPRUN(a3)            ; a step of the arpeggio to come 
        beq.s   ply_kn
        bsr     lanedue
        bra     ply_g
ply_kn:
        endc
        move.l  #$7fffffff,L_NEXT(a3)
        endc
        ifne    POLY
        bsr     lanedue                 ; (a step of its own division may be due)
        endc
        bra     ply_g
ply_k0:
        tst.b   L_RETON(a3)
        beq.s   ply_k1
        cmp.l   L_RETACC(a3),d5
        beq.s   ply_r
ply_k1:
        tst.b   L_GATEON(a3)
        beq.s   ply_k2
        cmp.l   L_GATEACC(a3),d5
        bne.s   ply_k2
        sf      L_GATEON(a3)
        bsr     lanedue
        bra     ply_g
ply_k2:
        ifne    ARP
        tst.b   L_ARPRUN(a3)            ; the gate first, then the arpeggio, then Cxx 
        beq.s   ply_k2c
        move.l  L_ARPACC(a3),d0
        sub.l   V_CLK(a6),d0
        cmp.l   d0,d5
        beq     ply_ap
ply_k2c:
        endc
        tst.b   L_CUTON(a3)
        beq.s   ply_k3
        cmp.l   L_CUTACC(a3),d5
        beq     ply_c
        ifne    ARP
        bra.s   ply_k3
ply_ka:
        tst.b   L_ARPRUN(a3)
        beq.s   ply_k3
        move.l  L_ARPACC(a3),d0
        sub.l   V_CLK(a6),d0
        cmp.l   d0,d5
        beq     ply_ap
        endc
ply_k3:
        ifne    POLY
        tst.b   L_SUBON(a3)             ; a step of a track at a division of its own 
        beq.s   ply_k3n
        cmp.l   L_SUBACC(a3),d5
        beq     ply_sub
ply_k3n:
        endc
        ifne    DELAY
        tst.b   L_RTGON(a3)             ; the step that waited for its Dxx 
        ble.s   ply_k3d
        move.l  L_RTGACC(a3),d0
        sub.l   V_CLK(a6),d0
        cmp.l   d0,d5
        beq     ply_dly
ply_k3d:
        endc
        bsr     lanedue                 ; a countdown given up since
        bra     ply_pick
ply_r:
        sf      L_RETON(a3)
        bsr     lanedue
        tst.b   O_STATE(a4)
        beq     ply_pick
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne   ply_pick
        endc
        st      O_ERETRIG(a4)
        bsr     rp_touch
        bra     ply_pick
ply_g:
        ifne    ARP
        move.w  #-1,L_ARPNOTE(a3)       ; 
        endc
        ifne    DRUMHOLD
        cmp.w   V_DCH(a6),d7            ; a hit on the channel: the note it keeps ends, the hit plays on 
        bne.s   ply_g1
        lea     LANES+3*L_SIZE(a6),a0   ; (not the end of the hit's own steps, ply_dh)
        cmp.l   a0,a3
        beq.s   ply_g1
        bclr    d7,V_HMASK(a6)
        bra     ply_pick
ply_g1:
        endc
        cmp.b   #ST_ON,O_STATE(a4)
        bne     ply_pick
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne   ply_pick
        endc
        move.l  d5,d0
        neg.l   d0
        moveq   #32,d1
        bsr     release
        cmp.b   #ST_REL,O_STATE(a4)     ; an ADSR release: nothing changes hands, and the voice has VBL frames
        bne.s   ply_g3
        tst.b   O_VBLON(a4)
        beq.s   ply_g3
        st      O_PEND(a4)
        bra     ply_pick
ply_g3:
        bsr     rp_touch
        bra     ply_pick
        ifne    RTG
; A hit of RTG: the note attacked again at its time, at the level of the RTG table (0.92 of the note's),
; with the step's SRC; the next hit, or none.
ply_rt:
        move.l  V_STEPACC(a6),-(sp)
        move.l  d5,V_STEPACC(a6)        ; (the attack's late)
        lea     V_RTGF(a6),a2
        move.w  L_RTGNOTE(a3),F_NOTE(a2)
        move.w  L_RTGVOL(a3),F_VOL(a2)
        move.w  L_RTGSRC(a3),F_SRC(a2)
        move.w  #1<<FB_SRC,d5
        move.l  L_RTGPER(a3),d6         ; another hit in this tick: its first frame not taken ahead
        move.l  L_ATT(a3),-(sp)
        add.l   #3*256,L_ATT(a3)
        ifne    ECHO
        bsr     attack1                 ; (no echo of the hits after the first)
        endc
        ifeq    ECHO
        bsr     attack
        endc
        move.l  (sp)+,L_ATT(a3)
        move.w  F_SRC(a2),d0
        bsr     applymix
        move.l  (sp)+,V_STEPACC(a6)
        subq.w  #1,L_RTGLEFT(a3)
        bne.s   ply_rt1
        sf      L_RTGON(a3)
        bra.s   ply_rt2
ply_rt1:
        move.l  L_RTGPER(a3),d0
        add.l   d0,L_RTGACC(a3)
ply_rt2:
        bsr     lanedue
        bra     ply_pick
        endc
        ifne    ARP
; A step of the track arpeggio, at its time; the next one, unless nothing is left to follow.
ply_ap:
        move.l  V_STEPACC(a6),-(sp)
        move.l  d5,V_STEPACC(a6)
        bsr     arptick
        move.l  (sp)+,V_STEPACC(a6)
        bsr     arpper
        add.l   d0,L_ARPACC(a3)
        tst.w   L_ARPNOTE(a3)
        bpl.s   ply_ap1
        cmp.b   #ST_REL,O_STATE(a4)
        beq.s   ply_ap1
        sf      L_ARPRUN(a3)
ply_ap1:
        bsr     lanedue
        bra     ply_pick
        endc
        ifne    DELAY
; ply_dly: the step of track d7 that waited for its Dxx (lateStep), due at d5 (a3 its lane, a4 its
; voice): its Fxx and its Exx, then the step, which lasts the rest of the row. A Digidrum on its channel: a note
; takes the channel back, any other step is given up.
ply_dly:
        sf      L_RTGON(a3)
        subq.b  #1,V_DLYN(a6)
        move.w  d7,d0
        mulu    #F_SIZE,d0
        lea     FIELDS(a6),a2
        adda.w  d0,a2
        move.l  V_STEPACC(a6),-(sp)
        move.l  d5,V_STEPACC(a6)
        move.l  V_STEPDUR(a6),d6
        move.l  d6,-(sp)
        sub.l   L_RTGPER(a3),d6
        move.l  d6,V_STEPDUR(a6)
        move.w  (a2),d5
        bpl.s   pdl_0
        move.l  L_OWN(a3),a0            ; a note: its sound, the track's own or the step's
        btst    #FB_INS,d5
        beq.s   pdl_s
        moveq   #0,d0
        move.w  F_INS(a2),d0
        add.w   d0,d0
        move.l  V_SNDT(a6),a0
        move.w  (a0,d0.w),d0
        lea     (a5,d0.l),a0
pdl_s:
        move.l  a0,L_SNDP(a3)
pdl_0:
        ifne    DIGIDRUM
        cmp.w   V_DCH(a6),d7
        bne.s   pdl_1
        sf      L_GATEON(a3)
        tst.w   d5
        bpl.s   pdl_3
        bsr     dchoff
        bra.s   pdl_2
pdl_1:
        endc
        bsr     sp_c2
pdl_2:
        bsr     lanestep
pdl_3:
        move.l  (sp)+,V_STEPDUR(a6)
        move.l  (sp)+,V_STEPACC(a6)
        bsr     lanedue
        bra     ply_pick
; dlyarm: Dxx of a step (a2 its fields, a3 its lane, d6 its duration): a tick within the row (0: none), and the
; step waits for it: L_RTGON 1, L_RTGACC its time (V_CLK's, as a hit of RTG), L_RTGPER the delay; NE then. Clobbers
; d0-d1.
dlyarm:
        moveq   #0,d0
        move.b  F_DLY(a2),d0
        sf      F_DLY(a2)               ; (the word of Jxx, or of RTG, as it was)
        swap    d0
        beq.s   dly_x
        cmp.l   d6,d0
        bge.s   da_0
        move.l  d0,L_RTGPER(a3)
        add.l   V_STEPACC(a6),d0
        add.l   V_CLK(a6),d0
        moveq   #0,d1
        move.w  V_SAMPLE16(a6),d1
        sub.l   d1,d0
        move.l  d0,L_RTGACC(a3)
        addq.b  #1,V_DLYN(a6)
        move.b  #1,L_RTGON(a3)
        rts
da_0:
        moveq   #0,d0
dly_x:
        rts
        endc
ply_c:
        sf      L_CUTON(a3)
        sf      L_GATEON(a3)
        sf      L_TIED(a3)
        ifne    RTG
        ifne    DELAY
        tst.b   L_RTGON(a3)             ; (not the step that waits for its Dxx)
        bgt.s   ply_cr
        endc
        sf      L_RTGON(a3)             ; cutLine(): the hits of RTG left too
ply_cr:
        endc
        ifne    ARP
        move.w  #-1,L_ARPNOTE(a3)
        endc
        ifne    SLD
        sf      L_SLPEND(a3)
        endc
        ifeq    POLY+DELAY
        move.l  #$7fffffff,d0           ; lanedue, Rxx alone left
        tst.b   L_RETON(a3)
        beq.s   ply_c0
        move.l  L_RETACC(a3),d0
ply_c0:
        move.l  d0,L_NEXT(a3)
        endc
        ifne    POLY+DELAY
        bsr     lanedue
        endc
        ifne    DIGIDRUM
        cmp.b   #GEN_DRUM,O_GEN(a4)     ; not the hit of the Digidrum track that took the channel 
        beq     ply_pick
        endc
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne   ply_pick
        endc
        move.b  O_STATE(a4),d0
        cmp.b   #ST_ON,d0
        beq.s   ply_c1
        cmp.b   #ST_REL,d0
        bne     ply_pick
ply_c1:
        move.l  d5,d0
        neg.l   d0
        bsr     cutvoice
        bsr     rp_touch
        bra     ply_pick
        ifne    DIGIDRUM
; The end of the steps of the Digidrum track's hit (laneCount()): the hit released; with BPM, the note that took
; its channel back as well.
ply_dh:
        move.l  d0,d5                   ; its time
        lea     LANES+3*L_SIZE(a6),a3
        move.l  #$7fffffff,L_NEXT(a3)
        sf      L_GATEON(a3)
        move.w  V_DLAST(a6),d7
        bmi     ply_pick
        bsr     chvoice
        cmp.b   #GEN_DRUM,O_GEN(a4)
        beq     ply_g
        move.l  V_SONG(a6),a0
        tst.b   (a0)
        beq     ply_pick
        bra     ply_g
        endc
        ifne    DIGIDRUM
        ifne    DELAY
; ply_dd: the step of the Digidrum track that waited for its Dxx, due at d0: its hit, or its CUT.
ply_dd:
        lea     LANES+3*L_SIZE(a6),a3
        sf      L_RTGON(a3)
        subq.b  #1,V_DLYN(a6)
        lea     FIELDS+3*F_SIZE(a6),a2
        move.l  V_STEPACC(a6),-(sp)
        move.l  d0,V_STEPACC(a6)
        move.l  V_STEPDUR(a6),d6        ; (the steps a hit is held over: whole rows)
        move.w  (a2),d5
        bsr     ds_2l
        move.l  (sp)+,V_STEPACC(a6)
        bra     ply_pick
        endc
        endc
        ifne    DIGIDRUM+ECHO
; chvoice: d7 = channel -> a4 = its voice. Clobbers d0.
chvoice:
        move.w  d7,d0
        add.w   d0,d0
        move.w  ch_vo(pc,d0.w),d0
        lea     (a6,d0.w),a4
        rts
ch_vo:
        dc.w    VOICES,VOICES+V_SIZE,VOICES+2*V_SIZE
        endc
        ifne    DIGIDRUM
; drumends: d7 = the channel of the Digidrum track's living hit, at the time of a step: its voice is over when its
; sample is, or the fade that cut it (drumEnds()). Clobbers d0-d3/a0-a1/a4.
drumends:
        bsr.s   chvoice
        tst.b   O_STATE(a4)
        beq.s   dchoff                  ; over since, with its fade
        move.l  V_STEPACC(a6),d1
        cmp.l   V_DLIFE(a6),d1
        bge.s   drumoff
        cmp.b   #ST_FADE,O_STATE(a4)
        bne.s   de_x
        move.l  O_RELAGE(a4),d0
        add.l   d1,d0
        ble.s   de_x
        bsr     fs_go
        cmp.w   O_FADELEN(a4),d0
        bhs.s   drumoff
de_x:
        rts
; drumoff: d7 = that channel, a4 = its voice: the voice over. Clobbers d0-d3/a0-a1.
drumoff:
        clr.b   O_STATE(a4)
        bsr.s   dchoff
        bra     applychip
; dchoff: d7 = V_DCH, a4 = its voice: no living hit of the Digidrum track: every track plays its steps. The note
; the hit kept plays on.
dchoff:
        move.w  #-1,V_DCH(a6)
        move.w  V_MASK(a6),V_LMASK(a6)
        ifne    DRUMHOLD
        bclr    d7,V_HMASK(a6)
        bne.s   heldback
        endc
        rts
        ifne    DRUMHOLD
; heldback: d7 = a channel, a4 = its voice: the note held over the hit given back, where its frames have got to,
; the channel's timer left as it is (O_TTYPE); to the chip now.
heldback:
        movem.l d0-d6/a0-a3,-(sp)
        move.b  O_TTYPE(a4),d3
        bsr.s   heldrec
        move.l  a0,a1
        move.l  a4,a0
        bsr.s   hcopy
        move.b  d3,O_TTYPE(a4)
        tst.b   O_GEN(a4)
        beq.s   hb_1
        st      O_FXST(a4)              ; its timer starts again
        st      V_TMR(a6)
hb_1:
        clr.w   O_PEND(a4)              ; and O_F0
        sf      V_EOK(a6)               ; the envelope owner to compute again
        bsr     applychip
        sf      O_PEND(a4)
        bsr     actone
        movem.l (sp)+,d0-d6/a0-a3
        rts
; heldrec: d7 = a channel -> a0 = the record of its held note. Clobbers d0.
heldrec:
        move.w  d7,d0
        mulu    #H_STRIDE,d0
        lea     V_HELD(a6),a0
        adda.w  d0,a0
        rts
; hcopy: a1 -> a0, the part of a voice an attack writes (by movem: 21 longs, and 16 with all the effects; with
; some of them alone, the bytes of V_SIZE0 to V_SIZE exactly: never past the record, nor past the voice).
; Clobbers d0/a0-a1.
hcopy:
        movem.l d1-d7/a2-a4,-(sp)
        movem.l (a1)+,d0-d7/a2-a4       ; O_STATE to O_TMS: 11 longs
        movem.l d0-d7/a2-a4,(a0)
        movem.l (a1)+,d0-d7/a2-a3       ; and 10
        movem.l d0-d7/a2-a3,44(a0)
        ifne    V_SIZE-V_SIZE0
        lea     V_SIZE0-O_RTONE(a1),a1  ; V_SIZE0 to V_SIZE
        ifeq    V_SIZE-V_SIZE0-64
        movem.l (a1)+,d0-d7/a2-a4       ; (11 longs)
        movem.l d0-d7/a2-a4,V_SIZE0(a0)
        movem.l (a1)+,d0-d4             ; (5)
        movem.l d0-d4,V_SIZE0+44(a0)
        endc
        ifne    V_SIZE-V_SIZE0-64
        lea     V_SIZE0(a0),a0
        rept    (V_SIZE-V_SIZE0)/4
        move.l  (a1)+,(a0)+
        endr
        ifne    (V_SIZE-V_SIZE0)&2
        move.w  (a1),(a0)
        endc
        endc
        endc
        movem.l (sp)+,d1-d7/a2-a4
        rts
; heldframes: the VBL frame of each note held over a hit, in its record. Clobbers d0-d7/a0-a4.
heldframes:
        moveq   #2,d7
        lea     LANES+2*L_SIZE(a6),a3
hf_l:
        btst    d7,V_HMASK(a6)
        beq.s   hf_n
        bsr.s   heldrec
        tst.b   O_VBLON(a0)
        beq.s   hf_n
        move.l  a0,a4
        tst.b   O_F0(a4)                ; (its first frame, played at the attack)
        beq.s   hf_1
        sf      O_F0(a4)
        bra.s   hf_n
hf_1:
        bsr     frame
hf_n:
        lea     -L_SIZE(a3),a3
        dbra    d7,hf_l
        rts
        endc
        endc
; lanedue: L_NEXT of the track a3, the earliest of its countdowns. Clobbers d0.
lanedue:
        move.l  #$7fffffff,d0
        ifne    RTG
        tst.b   L_RTGON(a3)
        beq.s   ld_0
        move.l  L_RTGACC(a3),d0
        sub.l   V_CLK(a6),d0
ld_0:
        tst.b   L_RETON(a3)
        beq.s   ld_1
        cmp.l   L_RETACC(a3),d0
        ble.s   ld_1
        move.l  L_RETACC(a3),d0
        endc
        ifeq    RTG
        tst.b   L_RETON(a3)
        beq.s   ld_1
        move.l  L_RETACC(a3),d0
        endc
ld_1:
        tst.b   L_GATEON(a3)
        beq.s   ld_2
        cmp.l   L_GATEACC(a3),d0
        ble.s   ld_2
        move.l  L_GATEACC(a3),d0
ld_2:
        tst.b   L_CUTON(a3)
        beq.s   ld_3
        cmp.l   L_CUTACC(a3),d0
        ble.s   ld_3
        move.l  L_CUTACC(a3),d0
ld_3:
        ifne    POLY
        tst.b   L_SUBON(a3)
        beq.s   ld_4
        cmp.l   L_SUBACC(a3),d0
        ble.s   ld_4
        move.l  L_SUBACC(a3),d0
ld_4:
        endc
        ifne    ARP
        tst.b   L_ARPRUN(a3)
        beq.s   ld_5
        move.l  d1,-(sp)
        move.l  L_ARPACC(a3),d1
        sub.l   V_CLK(a6),d1
        cmp.l   d1,d0
        ble.s   ld_51
        move.l  d1,d0
ld_51:
        move.l  (sp)+,d1
ld_5:
        endc
        move.l  d0,L_NEXT(a3)
        rts
; Releases and fades over.
ply_ends:
        ifne    SLD
        move.w  VOICES+O_GLIDE(a6),d1   ; the steps of the slides due in the tick, if one slides
        or.w    VOICES+V_SIZE+O_GLIDE(a6),d1    ; (glides' own test, without the call)
        or.w    VOICES+2*V_SIZE+O_GLIDE(a6),d1
        beq.s   ply_e00
        moveq   #0,d0
        bsr     gl_go
ply_e00:
        endc
; The voices released or fading, A to C (unrolled: most often none, three tests).
        moveq   #ST_REL,d1
        cmp.b   VOICES+O_STATE(a6),d1
        bls.s   ply_ne0
ply_nr0:
        cmp.b   VOICES+V_SIZE+O_STATE(a6),d1
        bls.s   ply_ne1
ply_nr1:
        cmp.b   VOICES+2*V_SIZE+O_STATE(a6),d1
        bhi.s   ply_nd
        moveq   #2,d7
        lea     VOICES+2*V_SIZE(a6),a4
        bsr.s   ply_nend
        bra.s   ply_nd
ply_ne0:
        moveq   #0,d7
        lea     VOICES(a6),a4
        bsr.s   ply_nend
        moveq   #ST_REL,d1
        bra.s   ply_nr0
ply_ne1:
        moveq   #1,d7
        lea     VOICES+V_SIZE(a6),a4
        bsr.s   ply_nend
        moveq   #ST_REL,d1
        bra.s   ply_nr1
; ply_nend: a4 = a voice released or fading, d7 = its channel: over when its release or its fade is.
ply_nend:
        cmp.b   O_STATE(a4),d1
        beq.s   ply_n1
        bsr     fadesteps
        cmp.w   O_FADELEN(a4),d0
        blo.s   ply_n2
        bra.s   ply_off
ply_n1:
        tst.w   O_RELLV(a4)             ; released at level 0: over at once, as in the plugin 
        beq.s   ply_off
        move.l  O_SND(a4),a0
        move.l  O_RELAGE(a4),d0
        cmp.l   S_REL(a0),d0
        blo.s   ply_n2
ply_off:
        clr.b   O_STATE(a4)
        cmp.w   V_EOWN(a6),d7           ; the envelope owner to compute again, if it was this voice
        bne.s   ply_o1
        sf      V_EOK(a6)
ply_o1:
        bra     applychip
ply_n2:
        rts
ply_nd:
; The VBL frames of the voices, A to C, then the time moves on by one tick for the track and its voice.
        subq.w  #1,V_STEPACC(a6)        ; 16.16: one tick less
        ifne    RTG
        addq.w  #1,V_CLK(a6)            ; (and one tick more on the clock of the countdowns)
        endc
        ifne    CHIPVIB
        addq.l  #1,V_TICK(a6)           ; (and on the count of the cycles on Free run)
        endc
        subq.w  #1,V_NEXT(a6)
        ifne    ECHO
        move.w  V_ECNT(a6),d0           ; the echo's notes, the slots taken
        beq.s   ply_ee
        cmp.l   #$7fffffff,V_ENEXT(a6)
        beq.s   ply_e0
        subq.w  #1,V_ENEXT(a6)
ply_e0:
        lea     V_ESLOTS(a6),a0
        bra.s   ply_en
ply_es:
        lea     E_SIZE(a0),a0
ply_el:
        tst.w   E_ID(a0)
        beq.s   ply_es
        cmp.w   #-16384,E_START(a0)     ; (a note held for ever: its start no earlier)
        ble.s   ply_e1s
        subq.w  #1,E_START(a0)
ply_e1s:
        subq.w  #1,E_NXON(a0)
        subq.w  #1,E_NXOFF(a0)
        tst.b   E_KIND(a0)
        bgt.s   ply_e2s
        subq.w  #1,E_NXT(a0)
ply_e2s:
        lea     E_SIZE(a0),a0
ply_en:
        dbra    d0,ply_el
ply_ee:
        endc
        moveq   #0,d7
        lea     LANES(a6),a3
        lea     VOICES(a6),a4
ply_fl:
        move.b  O_STATE(a4),d0
        beq.s   ply_f4
        tst.b   O_VBLON(a4)
        beq.s   ply_f1
        move.b  O_F0(a4),d0
        bne.s   ply_f0
        bsr     frame                   ; d0: what it changed
        beq.s   ply_fz
        cmp.w   #$100,d0
        blo.s   ply_fv                  ; the tone or the volume alone
        move.w  d0,d4
        bsr     acnoise
        cmp.w   #$1000,d4
        blo.s   ply_ft
        bsr     acenv
        bra.s   ply_ft
; The volume alone, nothing pending: the tone left as it is (B3).
ply_fv:
        btst    #0,d0
        bne.s   ply_ft
        tst.b   O_PEND(a4)
        bne.s   ply_ft
        bsr     ac_t2
        bra.s   ply_f3
ply_fz:
        tst.b   O_PEND(a4)
        bne.s   ply_ft
        cmp.b   #ST_FADE,O_STATE(a4)    ; a fade moves with the time alone
        bne.s   ply_f3
ply_ft:
        sf      O_PEND(a4)
        bsr     actone
        bra.s   ply_f3
ply_f0:
        sf      O_F0(a4)                ; the first frame, played at the attack
        bpl.s   ply_ft
        bsr     acnoise
        bra.s   ply_ft
; A held voice without VBL frames, or a silent voice whose channel is silent already: nothing to write (every
; change of a voice brings the chip to it; only a fade changes with the time alone).
ply_f1:
        cmp.b   #ST_ON,d0
        beq.s   ply_f3
        bra.s   ply_ft
ply_f4:
        clr.w   O_PEND(a4)              ; and O_F0
        lea     C_VOL(a6),a0
        tst.b   (a0,d7.w)
        bne.s   ply_f2
        move.b  C_R7(a6),d0
        btst    d7,d0
        beq.s   ply_f2
        moveq   #3,d1
        add.w   d7,d1
        btst    d1,d0
        bne.s   ply_f5
ply_f2:
        bsr     applychip
ply_f3:
        cmp.b   #ST_REL,O_STATE(a4)
        blo.s   ply_f5
        addq.w  #1,O_RELAGE(a4)         ; the age of the release, held at its largest
        bcc.s   ply_f5
        moveq   #-1,d0
        move.l  d0,O_RELAGE(a4)
ply_f5:
        subq.w  #1,L_NEXT(a3)
        tst.l   L_EVON(a3)              ; a countdown is set when it starts
        beq.s   ply_f6
        subq.w  #1,L_GATEACC(a3)
        subq.w  #1,L_CUTACC(a3)
        subq.w  #1,L_RETACC(a3)
        ifne    POLY
        subq.w  #1,L_SUBACC(a3)
        subq.w  #1,L_SUBBASE(a3)
        endc
ply_f6:
; (RTG, the arpeggio and the slides: times of V_CLK, nothing to count down)
        lea     L_SIZE(a3),a3
        lea     V_SIZE(a4),a4
        addq.w  #1,d7
        cmp.w   #3,d7
        bne.w   ply_fl
; The timers of the voices, as the tick leaves them.
        tst.b   V_TMR(a6)
        beq     ply_te
        clr.w   V_TMR(a6)               ; and V_BUZ
        ifne    DIGIDRUM
; The Digidrum track (a3: its lane): the time left to its hit's steps, its voice over with its sample, the time
; left to it.
        tst.b   L_GATEON(a3)
        beq.s   ply_d1
        subq.w  #1,L_NEXT(a3)
        st      V_TMR(a6)
ply_d1:
        ifne    DRUMHOLD
        tst.b   V_HMASK(a6)             ; the frames of the notes held over a hit go on 
        beq.s   ply_dh0
        bsr     heldframes
ply_dh0:
        endc
        move.w  V_DCH(a6),d7
        bmi.s   ply_d4
        bsr     chvoice
        tst.b   O_STATE(a4)
        bne.s   ply_d2
        bsr     dchoff                  ; over since, with its fade
        bra.s   ply_d4
ply_d2:
        tst.l   V_DLIFE(a6)
        bgt.s   ply_d3
        bsr     drumoff
        bra.s   ply_d4
ply_d3:
        subq.w  #1,V_DLIFE(a6)
        endc
ply_d4:
; Each voice (unrolled): nothing for a voice without a generator nor a timer (O_GEN and O_TTYPE as one word).
        tst.w   VOICES+O_GEN(a6)
        beq.s   ply_tv1
        moveq   #0,d7
        lea     VOICES(a6),a4
        bsr.s   ply_tv
ply_tv1:
        tst.w   VOICES+V_SIZE+O_GEN(a6)
        beq.s   ply_tv2
        moveq   #1,d7
        lea     VOICES+V_SIZE(a6),a4
        bsr.s   ply_tv
ply_tv2:
        tst.w   VOICES+2*V_SIZE+O_GEN(a6)
        beq.s   ply_te
        moveq   #2,d7
        lea     VOICES+2*V_SIZE(a6),a4
        pea     ply_te(pc)
; ply_tv: a4 = a voice, d7 = its channel: its timer as the tick leaves it.
ply_tv:
        tst.b   O_GEN(a4)
        beq.s   ply_t0
        tst.b   O_STATE(a4)
        beq.s   ply_t0
        st      V_TMR(a6)
        bra     timerplay
ply_t0:
        tst.b   O_TTYPE(a4)             ; (a timer stops when its channel's volume is written, see actone)
        beq.s   ply_t1
        sf      O_TTYPE(a4)
        bsr     timeroff
        bra     tonefree                ; the tone registers back from an FM Voice
ply_t1:
        rts
ply_te:
; R13, when a voice asked for it in this tick and no Sync Buzzer has it.
        tst.b   V_R13D(a6)
        beq.s   ply_td
        tst.b   V_BUZ(a6)               ; (it waits for the end of the Sync Buzzer)
        bne.s   ply_td
        sf      V_R13D(a6)
        move.w  C_SHAPE(a6),d0
        or.w    #$0d00,d0
        lea     YM.w,a0
        movep.w d0,0(a0)
ply_td:
; R11-R12 from the envelope's owner, as its last frame left it.
        tst.b   V_EPD(a6)
        beq.s   ply_r7
        bsr     epflush
ply_r7:
        tst.b   V_R7D(a6)
        beq.s   ply_p
        sf      V_R7D(a6)
        move.b  C_R7(a6),d1
        bsr     wr7
ply_p:
        tst.w   V_PRE(a6)               ; no step in this tick, and the next one not read yet: read now
        bne.s   ply_x
        ifne    DELAY
        tst.b   V_DLYN(a6)              ; (once the steps that wait for their Dxx are played: they need their fields)
        bne.s   ply_x
        endc
        bsr     prepare
ply_x:
        movem.l (sp)+,d0-d7/a0-a6
        rts
        ifne    FRAMES
; ply_fr, frames played: V_GO at 0, the play stopped (V_ON at 0) or a module that plays n of m calls. The
; count (V_FRACC) takes the frames played (+70) at each call; the call is played when it reaches the frames they are
; of (+71), which it then loses: it loses the frames not played when it holds them, and takes the frames played
; otherwise. A call not played leaves everything as it is: the chip sounds on, the timers and the samples too (the
; buffer of the DMA tracks is mixed all the same, no step of theirs played).
ply_fr:
        ifeq    MIXER
        tst.b   V_ON(a6)
        endc
        ifne    MIXER
        move.b  V_ON(a6),d1
        endc
        beq.s   ply_x
        move.b  V_FRD(a6),d0
        sub.b   d0,V_FRACC(a6)
        bcs.s   pfr_s
        ifne    MIXER
        tst.b   d1
        bmi     ply_main
        bsr     dma_frame
        pea     ply_dma(pc)
        lea     -60(sp),sp
        endc
        bra     ply_main
pfr_s:
        move.b  V_FRM(a6),d0
        add.b   d0,V_FRACC(a6)
        ifne    MIXER
        tst.b   d1
        bmi.s   ply_x
        bsr     dma_frame               ; the DMA tracks: the buffer of the call before played next, and the one
        lea     dvars(pc),a4            ; of this call mixed from the voices as they are (no gate counts down)
        move.l  V_MOD(a6),a5
        bsr     dt_la
        endc
        bra.s   ply_x
        endc
        ifne    MIXER
ply_dma:
        lea     vars(pc),a6
        move.l  V_MOD(a6),a5
        bsr     dma_tick
        movem.l (sp)+,d0-d7/a0-a6
        rts
        endc

; epflush: R11-R12 brought to the envelope's owner (C_EOWNER), which a change of this tick asked for (V_EPD): at the
; end of the tick, or when the envelope loses its owner before. Clobbers d0-d2/a0.
epflush:
        sf      V_EPD(a6)
        move.w  C_EOWNER(a6),d0
        bmi.s   ef_x
        move.l  a4,-(sp)
        add.w   d0,d0
        move.w  ply_vo3(pc,d0.w),d0
        lea     (a6,d0.w),a4
        moveq   #0,d0
        move.w  O_ENVPER(a4),d0
        tst.l   O_ESEMI(a4)             ; no ENV nor EPR row: the period as it is
        beq.s   ef_1
        bsr     envout
ef_1:
        move.l  (sp)+,a4
        cmp.w   C_EPER(a6),d0
        beq.s   ef_x
        move.w  d0,C_EPER(a6)
        lea     YM.w,a0
        move.w  #$0b00,d1
        move.b  d0,d1
        movep.w d1,0(a0)
        move.w  #$0c00,d1
        move.b  C_EPER(a6),d1
        movep.w d1,0(a0)
ef_x:
        rts
ply_vo3:
        dc.w    VOICES,VOICES+V_SIZE,VOICES+2*V_SIZE

; ------------------------------------------------------------------------------------------------------ Pitch
; period: d0.l = pitch (1/256 semitone) -> d0.l = tone period (1 to 4095). Clobbers d1/a0.
period:
        move.w  d0,d1
        asr.l   #8,d0                   ; n
        bmi.s   per_z
        cmp.w   #127,d0
        bhi.s   per_h
        add.w   d0,d0
        and.w   #255,d1                 ; f
        beq.s   per_w
        move.l  V_BASE(a6),a0
        move.w  (a0,d0.w),d0            ; 12.4 period x 2^(-f/3072), rounded
        add.w   d1,d1
        move.l  V_FACT(a6),a0
        mulu    24(a0,d1.w),d0
        add.l   #$80000,d0
        clr.w   d0
        swap    d0
        lsr.w   #4,d0                   ; >> 20
        bne.s   per_c
        moveq   #1,d0
per_c:
        cmp.w   #4095,d0
        bls.s   per_x
        move.w  #4095,d0
per_x:
        rts
per_z:
        moveq   #0,d0                   ; below the lowest note: its period
        bra.s   per_w
per_h:
        move.w  #254,d0                 ; above the highest: its period
per_w:
        move.l  V_PER(a6),a0
        move.w  (a0,d0.w),d0            ; a whole semitone: the note's exact period
        and.l   #$ffff,d0
        rts

; envout: a4 = voice -> d0.l = envelope period (envOut). Clobbers d1-d2/a0.
envout:
        moveq   #0,d0
        move.w  O_ENVPER(a4),d0
        move.w  O_ESEMI(a4),d1
        beq.s   eo_d
        add.w   #48,d1
        ext.l   d1
        divu    #12,d1
        move.l  d1,d2
        swap    d2                      ; r
        sub.w   #4,d1                   ; oct
        tst.w   d2
        beq.s   eo_r0
        add.w   d2,d2
        move.l  V_FACT(a6),a0
        mulu    (a0,d2.w),d0
        bra.s   eo_sh
eo_r0:
        swap    d0
eo_sh:
        tst.w   d1
        bmi.s   eo_neg
        lsr.l   d1,d0
        add.l   #$8000,d0
        clr.w   d0
        swap    d0
        bra.s   eo_c
eo_neg:
        neg.w   d1
        move.l  d0,d2
        clr.w   d2
        swap    d2
        lsl.l   d1,d2
        and.l   #$ffff,d0
        lsl.l   d1,d0
        add.l   #$8000,d0
        clr.w   d0
        swap    d0
        add.l   d2,d0
        cmp.l   #65535,d0
        bls.s   eo_c
        move.l  #65535,d0
eo_c:
        tst.w   O_ED(a4)
        bne.s   eo_d
        tst.l   d0
        bne.s   eo_x
        moveq   #1,d0
        rts
eo_d:
        move.w  O_ED(a4),d1
        beq.s   eo_x
        ext.l   d1
        add.l   d1,d0
        moveq   #1,d1
        cmp.l   d1,d0
        bge.s   eo_d1
        move.l  d1,d0
eo_d1:
        cmp.l   #65535,d0
        ble.s   eo_x
        move.l  #65535,d0
eo_x:
        rts

; fadesteps: a4 = voice -> d0.l = the fade's steps so far (host samples since the release, 255 at most).
; Clobbers d1.
fadesteps:
        move.l  O_RELAGE(a4),d0
        beq.s   fs_x                    ; at the release itself
fs_go:                                  ; (d0.l = another age than the voice's, more than 0)
        move.l  d0,d1
        swap    d1
        tst.w   d1
        bne.s   fs_hi
        mulu    V_SPT(a6),d0            ; within its first tick
        clr.w   d0
        swap    d0
        cmp.w   #255,d0
        bls.s   fs_x
fs_max:
        move.l  #255,d0
fs_x:
        rts
fs_hi:
        cmp.w   #255,V_SPT(a6)          ; a whole tick is the longest fade already
        bhs.s   fs_max
        cmp.w   #256,d1
        bhs.s   fs_max
        mulu    V_SPT(a6),d1
        mulu    V_SPT(a6),d0
        clr.w   d0
        swap    d0
        add.l   d1,d0
        cmp.l   #255,d0
        bls.s   fs_x
        bra.s   fs_max

; ------------------------------------------------------------------------------------------- Chip of the voices
; envowner -> d0.w = the channel that drives R11-R13 (envOwnerOf()): a Sync Buzzer first, otherwise the most recent
; voice at envelope volume; -1: none. Clobbers d1-d3/a0.
envowner:
        moveq   #-1,d0
        moveq   #0,d1
        lea     VOICES(a6),a0
        moveq   #0,d2
eow_l:
        move.b  O_STATE(a0),d3
        beq.s   eow_n
        cmp.b   #ST_FADE,d3
        beq.s   eow_n
        tst.b   O_ENVVOL(a0)
        beq.s   eow_n
        move.l  O_AGE(a0),d3
        cmp.b   #GEN_BUZ,O_GEN(a0)      ; a Sync Buzzer before the others
        bne.s   eow_k
        bset    #31,d3
eow_k:
        tst.w   d0
        bmi.s   eow_t
        cmp.l   d3,d1
        bhs.s   eow_n
eow_t:
        move.w  d2,d0
        move.l  d3,d1
eow_n:
        lea     V_SIZE(a0),a0
        addq.w  #1,d2
        cmp.w   #3,d2
        bne.s   eow_l
        move.w  d0,V_EOWN(a6)
        st      V_EOK(a6)
        rts

        ifne    PAD
; padon: a4 = voice: Z clear when its YM Pad is on (wanted()): a Sync Buzzer with the pad, at envelope volume, its
; tone not left off by a MIX row, and not cut. Keeps every register.
padon:
        tst.b   O_PAD(a4)
        beq.s   pd_x
        tst.b   O_ENVVOL(a4)
        beq.s   pd_x
        tst.b   O_TONEON(a4)
        bne.s   pd_f
        tst.b   O_MIXOV(a4)
        bne.s   pd_0                    ; a MIX row without the tone: no pad
pd_f:
        cmp.b   #ST_FADE,O_STATE(a4)
        bne.s   pd_1
        cmp.w   #8,O_FADELEN(a4)
        beq.s   pd_x                    ; cut: silent
pd_1:
        andi    #$fb,ccr                ; Z clear: on
pd_x:
        rts
pd_0:
        ori     #$04,ccr                ; Z set: off
        rts
; (its two callers, actone and acnoise, test O_PAD themselves and call it in line: the trampolines they jumped to
; cost more than the call, and a voice without the pad does not pay for the call at all., C-3)
        endc

; applychip: d7 = channel, a4 = its voice: the chip brought to what the voice wants after a change of the voice
; (applyChip(), with wanted() in it; also touch() and the end of voiceOff()). Clobbers d0-d3/a0-a1.
; The model writes every register of the channel at each change and again after each VBL frame. Here:
; - the noise and the mixer (acnoise) and the owner of the envelope with R13 (acenv) at once, in the model's order,
;   since the voices hand them over to one another; R7 itself goes to the chip once, at the end of the tick;
; - the tone and the volume (actone), which are the channel's own, after the VBL frame of the tick when the voice
;   has one (O_PEND), at once otherwise;
; - R11 and R12 from the owner of the envelope at the end of the tick (V_EPD), where the model leaves them.
; Every change of a voice is followed by the applychip of its channel before another voice changes: R6 and R13
; are those of their owners when it starts. So the noise is looked at only when the channel owns it or gives it
; up, the envelope only when the voice is at envelope volume or owned it.
applychip:
        bsr     acnoise
; rp_touch: applychip when neither the noise nor the mixer of the voice has changed.
rp_touch:
        bsr     acenv
        tst.b   O_STATE(a4)
        beq.s   actone
        tst.b   O_VBLON(a4)
        beq.s   actone
        st      O_PEND(a4)
        rts

; actone: the tone and the volume of the channel.
actone:
        tst.b   O_STATE(a4)
        beq.s   ac_t2                   ; silent: the tone left as it is
        move.w  O_TPEFF(a4),d2
        bne.s   ac_t1
        move.w  O_TP(a4),d2
ac_t1:
        ifne    PAD
        tst.b   O_PAD(a4)               ; the YM Pad: period 0
        beq.s   ac_t5
        bsr     padon
        beq.s   ac_t5
        moveq   #0,d2
ac_t5:
        endc
        move.w  d7,d0                   ; (indexed: A9)
        add.w   d0,d0
        lea     C_TONE(a6,d0.w),a0
        cmp.w   (a0),d2
        beq.s   ac_t2
        move.w  d2,(a0)
        lea     YM.w,a1
        move.w  O_RTONE(a4),d0
        bmi.s   ac_t2                   ; an FM Voice: the registers are its interrupt's
        move.b  d2,d0
        movep.w d0,0(a1)
        add.w   #$100,d0
        move.b  (a0),d0
        movep.w d0,0(a1)
ac_t2:
; Volume: the envelope, or the level, faded after a release; a voice cut (a fade of 8 steps) silent from the tick
; of its cut, its envelope too.
        moveq   #0,d1
        move.b  O_STATE(a4),d0
        beq.s   ac_v2
        moveq   #$10,d1
        tst.b   O_ENVVOL(a4)
        bne.s   ac_ve
        move.b  O_VOL4(a4),d1
        cmp.b   #ST_FADE,d0
        bne.s   ac_v2
        cmp.w   #8,O_FADELEN(a4)
        beq.s   ac_vz
        move.w  d1,d3
        bsr     fadesteps
        moveq   #64,d1
        sub.w   d0,d1
        mulu    d3,d1
        add.w   #32,d1
        lsr.w   #6,d1
        bra.s   ac_v2
ac_ve:
        cmp.b   #ST_FADE,d0
        bne.s   ac_v2
        cmp.w   #8,O_FADELEN(a4)
        bne.s   ac_v2
ac_vz:
        moveq   #0,d1
ac_v2:
        lea     C_VOL(a6,d7.w),a0
        cmp.b   (a0),d1
        beq.s   ac_ev
        tst.w   O_GEN(a4)               ; and O_TTYPE: a voice with a timer, or a timer running
        bne.s   ac_tm
ac_v3:
        move.b  d1,(a0)
        move.w  O_RVOL(a4),d0
        move.b  d1,d0
        lea     YM.w,a0
        movep.w d0,0(a0)
ac_ev:
        rts
; The volume of a SID or Digidrum voice is its interrupt's, written when the timer starts (timerplay). Another
; voice, or none: the SID or Digidrum timer of the channel stops before the play writes the volume.
ac_tm:
        move.b  O_GEN(a4),d0
        beq.s   ac_tm1
        cmp.b   #GEN_BUZ,d0
        bhi.s   ac_v3                   ; an FM Voice: the volume is the play's (its attack stopped any other timer)
        beq.s   ac_tm1                  ; a Sync Buzzer too
        tst.b   O_STATE(a4)
        bne.s   ac_ev
ac_tm1:
        move.b  O_TTYPE(a4),d0
        beq.s   ac_v3
        cmp.b   #GEN_BUZ,d0
        bhs.s   ac_v3
        sf      O_TTYPE(a4)
        move.l  a0,a1
        bsr     timeroff
        move.l  a1,a0
        bra.s   ac_v3

; acnoise: the noise and the mixer of the channel.
acnoise:
        moveq   #3,d3
        add.w   d7,d3                   ; the channel's noise bit of R7
        move.b  C_R7(a6),d1
        move.b  d1,d0                   ; d0: R7 as it is
        bset    d7,d1
        bset    d3,d1                   ; d1: R7 wanted, tone and noise off so far
        tst.b   O_STATE(a4)
        beq.s   ac_nz                   ; silent: nothing wanted
        tst.b   O_TONEON(a4)
        ifne    PAD
        bne.s   ac_t4                   ; the tone off, unless the YM Pad turns it on
        tst.b   O_PAD(a4)
        beq.s   ac_t3
        bsr     padon
        beq.s   ac_t3
ac_t4:
        endc
        ifeq    PAD
        beq.s   ac_t3
        endc
        bclr    d7,d1
ac_t3:
; Noise: R6 follows the voice that switched its noise on last.
        move.b  O_NOISEON(a4),d2
        or.b    O_ORNNOISE(a4),d2
        or.b    O_ATKNOISE(a4),d2
        beq.s   ac_nz
        bclr    d3,d1
        move.l  a4,a1
        btst    d3,d0
        bne.s   ac_own                  ; the noise starts
        tst.b   O_NRST(a4)
        bne.s   ac_own
        cmp.w   C_NOWNER(a6),d7
        beq.s   ac_r6
        bra.w   ac_mx
ac_own:
        move.w  d7,C_NOWNER(a6)
        bra.s   ac_r6
ac_nz:
        cmp.w   C_NOWNER(a6),d7
        bne.w   ac_mx
; The channel gives the noise up: to the most recent of the other voices with noise.
        movem.l d4-d5,-(sp)
        moveq   #-1,d4                  ; owner
        moveq   #0,d5                   ; its age
        moveq   #0,d2                   ; o
        lea     VOICES(a6),a0
ac_nl:
        cmp.w   d7,d2
        beq.s   ac_nn
        addq.w  #3,d2
        btst    d2,d0
        beq.s   ac_nc
        subq.w  #3,d2
        bra.s   ac_nn
ac_nc:
        subq.w  #3,d2
        tst.w   d4
        bmi.s   ac_nt2
        cmp.l   O_AGE(a0),d5
        bhs.s   ac_nn
ac_nt2:
        move.w  d2,d4
        move.l  O_AGE(a0),d5
        move.l  a0,a1
ac_nn:
        lea     V_SIZE(a0),a0
        addq.w  #1,d2
        cmp.w   #3,d2
        bne.s   ac_nl
        move.w  d4,C_NOWNER(a6)
        movem.l (sp)+,d4-d5
        bmi.s   ac_mx
ac_r6:
; R6 from the owner a1 (noiseOut()).
        moveq   #0,d2
        move.b  O_NP(a1),d2
        move.w  O_SLNOISE(a1),d3
        ifeq    LFO
        beq.s   ac_r1
        endc
        ifne    LFO
        beq.s   ac_rs
        endc
        addq.w  #2,d3
        asr.w   #2,d3                   ; the slide
ac_rs:
        ifne    LFO
        sub.w   O_LFON(a1),d3           ; and the LFO
        endc
        beq.s   ac_r1
        sub.w   d3,d2
        cmp.w   #1,d2
        bge.s   ac_r0
        moveq   #1,d2
ac_r0:
        cmp.w   #31,d2
        ble.s   ac_r1
        moveq   #31,d2
ac_r1:
        cmp.b   C_R6(a6),d2
        beq.s   ac_mx
        move.b  d2,C_R6(a6)
        or.w    #$0600,d2
        lea     YM.w,a0
        movep.w d2,0(a0)
ac_mx:
; Mixer: bit ch the tone off, bit 3 + ch the noise off. R7, read before it is written for its port bits, goes to the
; chip once, at the end of the tick.
        cmp.b   d0,d1
        beq.s   ac_m9
        move.b  d1,C_R7(a6)
        st      V_R7D(a6)
ac_m9:
        sf      O_NRST(a4)
        rts

; acenv: the envelope: its owner, and R13 when the owner restarts its note or changes to another shape. R13 goes to
; the chip at the end of the tick, unless a Sync Buzzer lives then (its interrupt writes R13).
acenv:
        tst.b   O_ENVVOL(a4)
        bne.s   ae_f
        cmp.w   C_EOWNER(a6),d7
        bne.s   ae_x
ae_f:
        tst.b   V_EOK(a6)
        bne.s   ae_0
        bsr     envowner
ae_0:
        move.w  V_EOWN(a6),d3
        bmi.s   ae_no
        move.l  a4,a1
        cmp.w   d7,d3
        beq.s   ae_1
        move.w  d3,d0
        add.w   d0,d0
        move.w  ac_vo2(pc,d0.w),d0
        lea     (a6,d0.w),a1            ; the owner's voice
ae_1:
        cmp.w   C_EOWNER(a6),d3
        beq.s   ae_same
        move.w  d3,C_EOWNER(a6)         ; the owner changed
        st      V_EPD(a6)
        cmp.w   d7,d3
        bne.s   ae_sh
        tst.w   O_RESTART(a4)
        bne.s   ae_w
ae_sh:
        moveq   #0,d0
        move.b  O_SHAPE(a1),d0
        cmp.w   C_SHAPE(a6),d0
        beq.s   ae_x
        bra.s   ae_w2
ae_same:
        cmp.w   d7,d3
        bne.s   ae_x
        tst.w   O_RESTART(a4)           ; restart or envelope retrigger
        beq.s   ae_x
ae_w:
        moveq   #0,d0
        move.b  O_SHAPE(a1),d0
ae_w2:
        move.w  d0,C_SHAPE(a6)
        st      V_R13D(a6)              ; to the chip at the end of the tick
ae_x:
        clr.w   O_RESTART(a4)
        rts
ae_no:
        tst.b   V_EPD(a6)               ; the owner of a moment keeps its period in R11-R12, as in the model
        beq.s   ae_n1
        tst.b   O_RESTART(a4)           ; (a note just attacked in the owner's place, not at envelope volume: its
        bne.s   ae_n1                   ; record is not the owner's)
        bsr     epflush
ae_n1:
        move.w  #-1,C_EOWNER(a6)
        bra.s   ae_x
ac_vo2:
        dc.w    VOICES,VOICES+V_SIZE,VOICES+2*V_SIZE


; ----------------------------------------------------------------------------------------- Release and cut
; release: a4 = voice, d0.l = age (16.16 ticks since the event), d1.w = fade length (relVoice()).
release:
        ifne    ECHO
        tst.w   O_ECID(a4)              ; the end of the note: its repeats' too 
        beq.s   rl_0
        neg.l   d0
        bsr     echorel
        neg.l   d0
rl_0:
        endc
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   rl_x
        move.l  d0,O_RELAGE(a4)
        btst    #7,O_FLAGS(a4)
        bne.s   rl_adsr
        move.b  #ST_FADE,O_STATE(a4)
        move.w  d1,O_FADELEN(a4)
        cmp.w   V_EOWN(a6),d7           ; the envelope owner to compute again, if it was this voice
        bne.s   rl_x
        sf      V_EOK(a6)
rl_x:
        rts
rl_adsr:
        move.b  #ST_REL,O_STATE(a4)     ; the envelope's owner as before: a released voice keeps it
        tst.b   O_F0(a4)
        bne.s   rl_f0
        bsr     adsrnow
        move.w  d2,O_RELLV(a4)
        rts
; Released in the tick of its attack, the first frame played already: from the level of the attack, which is the
; frame's too when the release is at the attack itself.
rl_f0:
        move.w  #$8000,O_RELLV(a4)
        moveq   #0,d1
        move.w  O_LATE(a4),d1
        cmp.l   d1,d0
        bhs.s   f0full
        rts

; f0full: a4 = a voice whose first frame is played already: that frame with the ADSR at the level of the attack
; (released or frozen before it). Clobbers d1-d2/a0.
f0full:
        move.w  #$8000,O_ADSR(a4)
        moveq   #15,d1
        btst    #3,O_FLAGS(a4)
        beq.s   ff_1
        move.l  O_SND(a4),a0
        moveq   #0,d2
        move.w  S_TAB(a0),d2
        move.b  T_VOL(a5,d2.l),d1       ; the first step's volume
ff_1:
        moveq   #0,d2
        move.b  O_VOLBASE(a4),d2
        mulu    d1,d2
        lsl.w   #4,d2
        add.w   #120,d2
        mulu    #2185,d2
        swap    d2
        lsr.w   #3,d2
        ifne    VOLSUB
        sub.b   O_VSUB(a4),d2           ; 
        bcc.s   ff_vs
        moveq   #0,d2
ff_vs:
        endc
        move.b  d2,O_VOL4(a4)
        rts

; adsrnow: a4 = a held voice, d0.l = age -> d2.w = the level of its ADSR at that time: between the voice's last
; frame and its next one, on a straight line; the next one's level from there on (adsrNow()). Clobbers d0-d1/a0.
adsrnow:
        move.w  O_ADSR(a4),d2
        move.w  O_FRAME(a4),d1
        beq.w   an_x
        neg.l   d0
        add.l   #65536,d0
        moveq   #0,d1
        move.w  O_LATE(a4),d1
        add.l   d1,d0                   ; phi
        ble.w   an_x
        move.l  O_SND(a4),a0
        moveq   #0,d1
        move.w  S_ADSR(a0),d1
        move.l  V_MOD(a6),a0
        add.l   d1,a0                   ; the ADSR table
        move.w  O_FRAME(a4),d1
        cmp.w   (a0)+,d1
        blo.s   an_1
        move.w  -2(a0),d1
        subq.w  #1,d1
an_1:
        add.w   d1,d1
        move.w  (a0,d1.w),d1            ; the next frame's level
        swap    d0
        tst.w   d0
        beq.s   an_2
        move.w  d1,d2                   ; at the next frame or after it
        rts
an_2:
        swap    d0                      ; phi
; With no decay, the attack's top falls between the last two frames: the attack's rise up to it, then the sustain
;.
        move.l  d3,-(sp)
        move.w  -2(a0),d3
        subq.w  #1,d3
        cmp.w   O_FRAME(a4),d3
        bne.s   an_3
        add.w   d3,d3
        lea     2(a0,d3.w),a0           ; past the levels
        move.w  (a0)+,d3                ; the share of the frame where the top is
        beq.s   an_3
        cmp.w   d3,d0
        bhs.s   an_5
        mulu    (a0),d0                 ; phi x the rise per frame
        swap    d0
        add.w   d0,d2
        bcs.s   an_6
        cmp.w   #$8000,d2
        bls.s   an_7
an_6:
        move.w  #$8000,d2
an_7:
        move.l  (sp)+,d3
        rts
an_5:
        move.w  d1,d2                   ; the sustain
        move.l  (sp)+,d3
        rts
an_3:
        move.l  (sp)+,d3
        lsr.w   #1,d0                   ; phi / 2
        sub.w   d2,d1                   ; the difference, within +/-32767
        cmp.w   #$8000,d1
        bne.s   an_4
        addq.w  #1,d1                   ; 0 to 32768 the other way
        tst.w   d2
        bne.s   an_4
        subq.w  #2,d1
an_4:
        muls    d0,d1
        add.l   d1,d1
        swap    d1                      ; >> 15
        add.w   d1,d2
an_x:
        rts

; volbtab: volBase x table volume / 15, rounded, at volBase x 16 + table volume.
volbtab:
        dc.b    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
        dc.b    0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1
        dc.b    0,0,0,0,1,1,1,1,1,1,1,1,2,2,2,2
        dc.b    0,0,0,1,1,1,1,1,2,2,2,2,2,3,3,3
        dc.b    0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4
        dc.b    0,0,1,1,1,2,2,2,3,3,3,4,4,4,5,5
        dc.b    0,0,1,1,2,2,2,3,3,4,4,4,5,5,6,6
        dc.b    0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7
        dc.b    0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8
        dc.b    0,1,1,2,2,3,4,4,5,5,6,7,7,8,8,9
        dc.b    0,1,1,2,3,3,4,5,5,6,7,7,8,9,9,10
        dc.b    0,1,1,2,3,4,4,5,6,7,7,8,9,10,10,11
        dc.b    0,1,2,2,3,4,5,6,6,7,8,9,10,10,11,12
        dc.b    0,1,2,3,3,4,5,6,7,8,9,10,10,11,12,13
        dc.b    0,1,2,3,4,5,6,7,7,8,9,10,11,12,13,14
        dc.b    0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
; volvtab: volBase x table volume x 4096 / 15, rounded, at (volBase x 16 + table volume) x 2.
volvtab:
        dc.w    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
        dc.w    0,273,546,819,1092,1365,1638,1911,2185,2458,2731,3004,3277,3550,3823,4096
        dc.w    0,546,1092,1638,2185,2731,3277,3823,4369,4915,5461,6007,6554,7100,7646,8192
        dc.w    0,819,1638,2458,3277,4096,4915,5734,6554,7373,8192,9011,9830,10650,11469,12288
        dc.w    0,1092,2185,3277,4369,5461,6554,7646,8738,9830,10923,12015,13107,14199,15292,16384
        dc.w    0,1365,2731,4096,5461,6827,8192,9557,10923,12288,13653,15019,16384,17749,19115,20480
        dc.w    0,1638,3277,4915,6554,8192,9830,11469,13107,14746,16384,18022,19661,21299,22938,24576
        dc.w    0,1911,3823,5734,7646,9557,11469,13380,15292,17203,19115,21026,22938,24849,26761,28672
        dc.w    0,2185,4369,6554,8738,10923,13107,15292,17476,19661,21845,24030,26214,28399,30583,32768
        dc.w    0,2458,4915,7373,9830,12288,14746,17203,19661,22118,24576,27034,29491,31949,34406,36864
        dc.w    0,2731,5461,8192,10923,13653,16384,19115,21845,24576,27307,30037,32768,35499,38229,40960
        dc.w    0,3004,6007,9011,12015,15019,18022,21026,24030,27034,30037,33041,36045,39049,42052,45056
        dc.w    0,3277,6554,9830,13107,16384,19661,22938,26214,29491,32768,36045,39322,42598,45875,49152
        dc.w    0,3550,7100,10650,14199,17749,21299,24849,28399,31949,35499,39049,42598,46148,49698,53248
        dc.w    0,3823,7646,11469,15292,19115,22938,26761,30583,34406,38229,42052,45875,49698,53521,57344
        dc.w    0,4096,8192,12288,16384,20480,24576,28672,32768,36864,40960,45056,49152,53248,57344,61440

; cutvoice: a4 = voice, d0.l = age: the ADSR frozen, a fade of 8 steps (hardFade()). Clobbers d1-d2.
cutvoice:
        ifne    ECHO
        tst.w   O_ECID(a4)
        beq.s   cv_e
        neg.l   d0
        bsr     echorel
        neg.l   d0
cv_e:
        endc
        btst    #5,O_FLAGS(a4)
        sne     O_FROZEN(a4)
        beq.s   cv_1
        tst.b   O_F0(a4)
        beq.s   cv_0
        bsr     f0full                  ; frozen before its first frame, played already
        bra.s   cv_1
cv_0:
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   cv_1
        move.b  #1,O_FROZEN(a4)         ; frozen at its level of that time, which its frame of this tick works
cv_1:                                   ; out if the volume is not the envelope's (a fade is over within a tick)
        move.l  d0,O_RELAGE(a4)
        move.b  #ST_FADE,O_STATE(a4)
        move.w  #8,O_FADELEN(a4)
        cmp.w   V_EOWN(a6),d7           ; the envelope owner to compute again, if it was this voice
        bne.s   cv_2
        sf      V_EOK(a6)
cv_2:
        rts

; ------------------------------------------------------------------------------------------------ Sequencer
; loaditem: the order list's item V_ITEM, d0.b = 0 for the first one (loadItem(), but for the releases of a NoteOff
; entry, left to step). Clobbers d0-d2/d6/a0-a1/a3.
loaditem:
        move.b  d0,d6
        move.l  V_SONG(a6),a0
        moveq   #0,d0
        move.w  V_ITEM(a6),d0
        mulu    #6,d0
        lea     32(a0,d0.l),a0
        moveq   #0,d0
        move.w  (a0),d0
        lea     (a5,d0.l),a1
        move.l  a1,V_PAT(a6)
        btst    #1,5(a0)                ; after a jump back: the tempo of the BPM rows before it 
        beq.s   li_0
        moveq   #0,d0
        move.b  4(a0),d0
        move.w  d0,V_CMDBPM(a6)
li_0:
        moveq   #0,d0
        move.b  5(a0),d0                ; bits 3-7, in Ticks: the speed of the Sxx before the jump back 
        lsr.w   #3,d0
        beq.s   li_s
        move.w  d0,V_SPEED(a6)
li_s:
        move.w  2(a0),d0
        beq.s   li_1
        clr.w   V_CMDBPM(a6)
li_1:
        move.w  d0,V_ENTRYBPM(a6)
        btst    #0,5(a0)                ; NoteOff entry: its releases when the step plays
        beq.s   li_lanes
        tst.b   d6
        sne     V_NOFF(a6)
li_lanes:
        move.l  V_PAT(a6),a1
        move.w  (a1),d0
        bne.s   li_2
        moveq   #1,d0
li_2:
        move.w  d0,V_STEPS(a6)
        addq.l  #4,a1
        lea     LANES(a6),a3
        moveq   #NLANES-1,d2            ; the three channels' tracks and the Digidrum track
li_ll:
        move.w  (a1)+,d0
        ifne    POLY
        tst.w   L_DIVQ(a3)              ; a track at a division of its own: its stream at the item's first step
        beq.s   li_l0
        move.w  d0,L_NSTART(a3)
        st      L_NEW(a3)
        bra.s   li_l1
li_l0:
        endc
        move.w  d0,(a3)                 ; L_START
        move.w  d0,L_PTR(a3)
        clr.w   L_EMPTY(a3)
li_l1:
        lea     L_SIZE(a3),a3
        dbra    d2,li_ll
        rts

; decode: d7 = track, a3 = its lane, a2 = its fields: the step's fields read from its stream (decode()), their
; mask in d5 too. Clobbers d0-d1/a0.
decode:
        moveq   #0,d5
        move.w  V_MASK(a6),d0
        btst    d7,d0
        beq.s   dc_x
        moveq   #0,d0
        move.w  (a3),d0                 ; L_START
        beq.s   dc_x
        tst.w   L_EMPTY(a3)
        beq.s   dc_rd
        subq.w  #1,L_EMPTY(a3)
dc_x:
        clr.w   (a2)                    ; F_MASK
        ifne    SLD
        clr.w   F_SLD(a2)
        endc
        ifne    ARP
        clr.w   F_ARP(a2)
        endc
        rts
        ifne    RTG
; vxx: the track's levels from the table n of +18 (s8: the track's own, or 6 below it, the other Step volume's,
; flag bit 8).
        ifne    VOLSUB
dc_vm:
        move.b  (a0)+,d1
        ext.w   d1
        asl.w   #8,d1
        ext.l   d1
        add.l   V_ATTEN(a6),d1
        move.l  d1,L_ATT(a3)
        bra.s   dc_l
        endc
        ifeq    VOLSUB
dc_vm:
        addq.l  #1,a0
        bra.s   dc_l
        endc
        endc
dc_rd:
        move.w  L_PTR(a3),d0
        lea     (a5,d0.l),a0
        move.w  #15,F_VOL(a2)
        ifne    RTG
        clr.w   F_RTG(a2)
        endc
        ifne    SLD
        clr.w   F_SLD(a2)
        endc
        ifne    ARP
        clr.w   F_ARP(a2)
        endc
        moveq   #0,d0                   ; (its high bytes stay 0)
dc_l:
        move.b  (a0)+,d0
        bpl.s   dc_note
        add.b   d0,d0                   ; 2 x the field, or an end code (bit 7)
        bmi.s   dc_end
        cmp.b   #2*FB_GAT,d0
        bhs.s   dc_wide
        move.b  (a0)+,F_VAL+1(a2,d0.w)  ; a byte: the high byte of its word is never written
        lsr.w   #1,d0
        bset    d0,d5
        bra.s   dc_l
dc_note:
        move.w  d0,F_NOTE(a2)
        or.w    #$8000,d5
        bra.s   dc_l
dc_wide:
        cmp.b   #2*FB_TIE,d0
        bhs.s   dc_tie
        move.b  (a0)+,F_VAL(a2,d0.w)
        move.b  (a0)+,F_VAL+1(a2,d0.w)
        lsr.w   #1,d0
        bset    d0,d5
        bra.s   dc_l
dc_tie:
        ifne    RTG
        bne.s   dc_rtg                  ; past TIE: RTG and its byte
        endc
        or.w    #$4000,d5
        bra.s   dc_l
        ifne    RTG
dc_rtg:
        cmp.b   #2*$19,d0               ; $99: vxx; skipped by VOLSUB 0 (first: dc_vm within reach)
        beq.s   dc_vm
        ifne    SLD
        cmp.b   #2*$16,d0               ; $96: SLD and its three bytes 
        beq.s   dc_sld
        endc
        cmp.b   #2*$17,d0               ; $97: Jxx, with or without SLD; skipped by ARP 0 
        beq.s   dc_arp
        cmp.b   #2*$18,d0               ; $98: Dxx; skipped by DELAY 0
        beq.s   dc_dly
        move.b  (a0)+,F_RTG+1(a2)
        bra.s   dc_l
        ifne    DELAY
dc_dly:
        move.b  (a0)+,F_DLY(a2)
        bra.s   dc_l
        endc
        ifeq    DELAY
dc_dly:
        addq.l  #1,a0
        bra.s   dc_l
        endc
        endc
        ifne    SLD
dc_sld:
        move.b  (a0)+,F_SLD+1(a2)
        move.b  (a0)+,F_SLDK+1(a2)
        move.b  (a0)+,F_SLDT+1(a2)
        bra     dc_l
        endc
        ifne    RTG
        ifeq    ARP
dc_arp:
        addq.l  #1,a0
        bra     dc_l
        endc
        endc
        ifne    ARP
dc_arp:
        move.b  (a0)+,d0
        addq.b  #1,d0
        move.b  d0,F_ARP+1(a2)
        moveq   #0,d0
        bra     dc_l
        endc
dc_end:
        cmp.b   #$fe,d0                 ; $FF n
        bne.s   dc_e1
        move.b  (a0)+,d0
        bra.s   dc_e2
dc_e1:
        sub.b   #$80,d0                 ; $C0 + n
        lsr.b   #1,d0
dc_e2:
        move.w  d0,L_EMPTY(a3)
        move.l  a0,d0
        sub.l   a5,d0
        move.w  d0,L_PTR(a3)
        move.w  d5,(a2)                 ; F_MASK
        rts
        ifne    POLY
; poly: the tracks of channels A, B and C with a length of their own (polymetry, polyStep): their step
; moved on modulo their length; their stream back to its start at step 0, or, d6.b set (a new item loaded), read up
; to their step. Clobbers d0-d1/d4-d5/d7/a0-a3.
poly:
        lea     LANES(a6),a3
        lea     V_POLY(a6),a1
        lea     FIELDS(a6),a2           ; (the fields read and left: the step reads them again)
        moveq   #0,d7
po_l:
        move.w  (a1),d1                 ; its own length (0: the pattern's)
        beq.s   po_n
        move.w  2(a1),d4
        tst.w   L_DIVQ(a3)              ; at a division of its own: its step moves on as it plays (divplay), the
        bne.s   po_n                    ; stream read up to it at the item's first step (sp_dv)
        addq.w  #1,d4
        cmp.w   d1,d4
        blo.s   po_1
        moveq   #0,d4
po_1:
        move.w  d4,2(a1)
        tst.b   d6
        bne.s   po_s1
        tst.w   d4
        bne.s   po_n
        move.w  (a3),L_PTR(a3)          ; L_START: its loop again from its first step
        clr.w   L_EMPTY(a3)
        bra.s   po_n
po_s0:
        bsr     decode
po_s1:
        dbra    d4,po_s0
po_n:
        addq.l  #4,a1
        lea     L_SIZE(a3),a3
        lea     F_SIZE(a2),a2
        addq.w  #1,d7
        cmp.w   #3,d7
        bne.s   po_l
        rts

; Polymetry 2. sp_dv: track d7 at a division of its own, at the Song's step (a3 its lane, a4 its voice, d6
; the step's duration): its steps that start within this one, at L_SUBU / L_DIVQ of it and every L_DIVP / L_DIVQ
; after; the first at once when it starts with it, the others counted down (L_SUBACC).
sp_dv:
        tst.b   L_NEW(a3)               ; the first step of an item: its stream, read up to its own step
        beq.s   sp_dv0
        sf      L_NEW(a3)
        move.w  L_NSTART(a3),d0
        move.w  d0,(a3)                 ; L_START
        move.w  d0,L_PTR(a3)
        clr.w   L_EMPTY(a3)
        lea     V_POLY(a6),a0
        move.w  d7,d0
        add.w   d0,d0
        add.w   d0,d0
        tst.w   (a0,d0.w)
        beq.s   sp_dv0
        move.w  2(a0,d0.w),d4
        move.l  a2,-(sp)
        lea     V_SUBF(a6),a2
        bra.s   sp_dvr1
sp_dvr0:
        bsr     decode
sp_dvr1:
        dbra    d4,sp_dvr0
        move.l  (sp)+,a2
sp_dv0:
        move.l  V_STEPACC(a6),L_SUBBASE(a3)
        sf      L_SUBON(a3)
        move.w  L_SUBU(a3),d0           ; where its next step starts in this one
        sub.w   L_DIVQ(a3),d0
        move.w  d0,L_SUBU(a3)
        cmp.l   L_CD(a3),d6
        bne.s   sp_dv1
        sub.l   d6,L_OFF(a3)            ; the same duration: its time from the step before's
        bra.s   sp_dv2
sp_dv1:
        move.l  d6,L_CD(a3)             ; another duration: its steps' and its own time computed
        move.l  d6,d0
        move.w  L_DIVP(a3),d1
        bsr     muldiv
        move.l  d0,L_CS(a3)
        move.w  d1,L_CR(a3)
        move.l  d6,d0
        move.w  L_SUBU(a3),d1
        bsr     muldiv
        move.l  d0,L_OFF(a3)
        move.w  d1,L_REM(a3)
sp_dv2:
        move.w  L_SUBU(a3),d0
        cmp.w   L_DIVQ(a3),d0
        bhs     sp_tm                   ; none of its steps starts in this one
        tst.w   d0
        bne.s   sp_dv3
        move.l  V_STEPACC(a6),d5
        bsr.s   divplay
        bsr     subnext
        bhs.s   sp_dv4
sp_dv3:
        st      L_SUBON(a3)
        bsr     subacc
sp_dv4:
        bsr     lanedue
        cmp.l   V_NEXT(a6),d0
        bge     sp_tm
        move.l  d0,V_NEXT(a6)
        bra     sp_tm

; ply_sub: the step of track d7 (a3 its lane, a4 its voice) at a division of its own, due at d5.
ply_sub:
        sf      L_SUBON(a3)
        bsr.s   divplay
        bsr     subnext
        bhs.s   ps_1
        st      L_SUBON(a3)
        bsr     subacc
ps_1:
        bsr     lanedue
        bra     ply_pick

; divplay: a step of track d7 at a division of its own (divStep()), at d5 (a3 its lane, a4 its voice): its stream
; read on (with its own length, k modulo it), the step played, lasting L_CS. Clobbers d0-d5/a0-a1.
divplay:
        movem.l d6/a2,-(sp)
        move.l  V_STEPACC(a6),-(sp)
        move.l  V_STEPDUR(a6),-(sp)
        move.l  d5,V_STEPACC(a6)
        lea     V_POLY(a6),a0
        move.w  d7,d0
        add.w   d0,d0
        add.w   d0,d0
        adda.w  d0,a0
        move.w  (a0),d1                 ; its own length
        beq.s   dp_1
        move.w  2(a0),d0
        bne.s   dp_0
        move.w  (a3),L_PTR(a3)          ; L_START: its loop again from its first step
        clr.w   L_EMPTY(a3)
dp_0:
        addq.w  #1,d0
        cmp.w   d1,d0
        blo.s   dp_00
        moveq   #0,d0
dp_00:
        move.w  d0,2(a0)
dp_1:
        lea     V_SUBF(a6),a2
        bsr     decode
        move.l  L_CS(a3),d6
        move.l  d6,V_STEPDUR(a6)
        bsr     sp_body
        move.l  (sp)+,V_STEPDUR(a6)
        move.l  (sp)+,V_STEPACC(a6)
        movem.l (sp)+,d6/a2
        rts

; subnext: the next step of lane a3: L_SUBU, L_OFF and L_REM moved on by a step of the track; flags: LO when it
; starts in the Song's step. Clobbers d0.
subnext:
        move.w  L_DIVP(a3),d0
        add.w   d0,L_SUBU(a3)
        move.l  L_CS(a3),d0
        add.l   d0,L_OFF(a3)
        move.w  L_REM(a3),d0
        add.w   L_CR(a3),d0
        cmp.w   L_DIVQ(a3),d0
        blo.s   sn_1
        sub.w   L_DIVQ(a3),d0
        addq.l  #1,L_OFF(a3)
sn_1:
        move.w  d0,L_REM(a3)
        move.w  L_SUBU(a3),d0
        cmp.w   L_DIVQ(a3),d0
        rts

; subacc: L_SUBACC of lane a3, its next step: L_SUBBASE + L_OFF less one host sample. Clobbers d0-d1.
subacc:
        move.l  L_SUBBASE(a3),d0
        add.l   L_OFF(a3),d0
        moveq   #0,d1
        move.w  V_SAMPLE16(a6),d1
        sub.l   d1,d0
        move.l  d0,L_SUBACC(a3)
        rts

; muldiv: d0.l x d1.w / L_DIVQ(a3) -> d0.l rounded down, d1.l the remainder: d0 / q by two DIVU, its quotient
; times d1, plus the remainder times d1 / q. Clobbers d2-d4.
muldiv:
        tst.w   d1
        bne.s   md_1
        moveq   #0,d0                   ; (x 0: 0, the step that starts with the Song's)
        moveq   #0,d1
        rts
md_1:
        move.w  L_DIVQ(a3),d3
        move.l  d0,d2
        clr.w   d2
        swap    d2
        divu    d3,d2                   ; high word / q: remainder, quotient
        move.l  d2,d4
        swap    d4                      ; (quotient high, remainder)
        move.w  d0,d2
        divu    d3,d2                   ; (remainder:low word) / q
        move.w  d2,d4                   ; the quotient
        clr.w   d2
        swap    d2                      ; the remainder
        mulu    d1,d2
        divu    d3,d2                   ; (remainder x d1) / q: remainder, quotient
        move.l  d4,d0
        swap    d0
        mulu    d1,d0                   ; quotient high x d1
        swap    d0
        clr.w   d0
        mulu    d1,d4                   ; quotient low x d1
        add.l   d4,d0
        moveq   #0,d1
        move.w  d2,d1
        add.l   d1,d0
        swap    d2
        move.w  d2,d1                   ; the remainder
        rts
        endc

; prepare: the next step read ahead, the order list moved on: what a step does before it plays anything. Called on
; the tick after a step, where the load is light, or by step itself. Clobbers d0-d7/a0-a3.
prepare:
        st      V_PRE(a6)
        tst.b   V_STARTED(a6)
        bne.s   sp_n
        st      V_STARTED(a6)
        clr.w   V_STEP(a6)
        clr.w   V_GPOS(a6)
        clr.w   V_ITEM(a6)
        moveq   #0,d0
        bsr     loaditem
        bra.s   sp_fields
sp_n:
        move.w  V_STEP(a6),d0
        addq.w  #1,d0
        cmp.w   V_STEPS(a6),d0
        bhs.s   sp_item
        move.w  d0,V_STEP(a6)
        move.l  V_SONG(a6),a0           ; the step in the groove: step % groove length
        moveq   #0,d1
        move.b  2(a0),d1
        move.w  V_GPOS(a6),d0
        addq.w  #1,d0
        cmp.w   d1,d0
        blo.s   sp_g0
        moveq   #0,d0
sp_g0:
        move.w  d0,V_GPOS(a6)
        ifne    POLY
        moveq   #0,d6
        bsr     poly
        endc
        bra.s   sp_fields
sp_item:
        clr.w   V_STEP(a6)
        clr.w   V_GPOS(a6)
        move.w  V_ITEM(a6),d0
        addq.w  #1,d0
        cmp.w   V_ITEMS(a6),d0
        blo.s   sp_i1
; The Song's loop: the slides, fine tunes and shapes of the last items gone, as at the first pass.
        lea     LANES(a6),a3
        moveq   #2,d2
        ifne    DIGIDRUM
        moveq   #3,d2                   ; and the Digidrum track's
        endc
sp_il:
        clr.l   L_VOLSP(a3)             ; and L_NOISESP
        clr.l   L_FINE(a3)              ; and L_SHAPE
        lea     L_SIZE(a3),a3
        dbra    d2,sp_il
        move.w  V_LOOPITEM(a6),d0
sp_i1:
        move.w  d0,V_ITEM(a6)
        moveq   #1,d0
        bsr     loaditem
        ifne    POLY
        moveq   #1,d6
        bsr     poly
        endc
sp_fields:
        moveq   #0,d7
        lea     LANES(a6),a3
        lea     FIELDS(a6),a2
sp_fl:
        ifne    POLY
        tst.w   L_DIVQ(a3)              ; a track at a division of its own reads its steps as it plays them
        beq.s   sp_fl0
        clr.w   (a2)                    ; F_MASK
        bra     sp_fn
sp_fl0:
        endc
        bsr     decode
; A note with a detune or a fine tune: its period computed here, where the load is light, for its attack (the
; sound and the fine tune as step will find them).
        tst.w   d5
        bpl.s   sp_fn
        move.l  L_OWN(a3),a0
        btst    #FB_INS,d5
        beq.s   sp_f1
        moveq   #0,d0
        move.w  F_INS(a2),d0
        add.w   d0,d0
        move.l  V_SNDT(a6),a0
        move.w  (a0,d0.w),d0
        lea     (a5,d0.l),a0
sp_f1:
        move.w  L_FINE(a3),d1
        btst    #FB_FINE,d5
        beq.s   sp_f2
        move.w  F_FINE(a2),d1
sp_f2:
        move.w  S_DET(a0),d2
        move.w  d2,d0
        or.w    d1,d0
        beq.s   sp_fn
        move.w  F_NOTE(a2),d0
        ext.l   d0
        lsl.l   #8,d0
        ext.l   d2
        add.l   d2,d0
        ext.l   d1
        add.l   d1,d0
        cmp.l   L_PKEY(a3),d0
        beq.s   sp_fn
        move.l  d0,L_PKEY(a3)
        bsr     period
        move.w  d0,L_PVAL(a3)
sp_fn:
        lea     L_SIZE(a3),a3
        lea     F_SIZE(a2),a2
        addq.w  #1,d7
        cmp.w   #3,d7
        bne.s   sp_fl
        ifne    DIGIDRUM
        bra     decode                  ; the Digidrum track
        endc
        ifeq    DIGIDRUM
        rts
        endc

; step: one step of all the tracks (seqTick()). Clobbers d0-d7/a0-a4.
step:
        tst.b   V_PRE(a6)
        bne.s   sp_go
        ifne    MIXER
        bsr     dma_late                ; (the DMA tracks' part of a step played earlier in this tick)
        endc
        bsr     prepare
        ifne    MIXER
        bsr     dma_prep
        endc
sp_go:
        st      V_DID(a6)
        sf      V_PRE(a6)
        tst.b   V_NOFF(a6)
        beq.s   sp_dur
; NoteOff entry: the notes released, the tracks at rest.
        sf      V_NOFF(a6)
        moveq   #0,d7
        lea     VOICES(a6),a4
sp_nl:
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   sp_n1
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   sp_n1
        endc
        move.l  V_STEPACC(a6),d0
        neg.l   d0
        moveq   #32,d1
        bsr     release
        bsr     rp_touch
sp_n1:
        lea     V_SIZE(a4),a4
        addq.w  #1,d7
        cmp.w   #3,d7
        bne.s   sp_nl
        lea     LANES(a6),a3
        moveq   #2,d2
sp_cl:
        clr.l   L_EVON(a3)
        ifne    RTG
        sf      L_RTGON(a3)
        endc
        sf      L_TIED(a3)
        ifne    CHIPVIB
        clr.l   L_VIBST-1(a3)           ; L_VIBST, L_VIBOFF and L_MODOFF
        endc
        ifeq    CHIPVIB
        clr.w   L_VIBOFF(a3)
        endc
        move.w  #-1,L_LAST(a3)
        ifne    ARP
        sf      L_ARPSW(a3)             ; clearLane 
        move.w  #-1,L_ARPNOTE(a3)
        endc
        clr.l   L_VOLSP(a3)
        clr.l   L_FINE(a3)
        lea     L_SIZE(a3),a3
        dbra    d2,sp_cl
        ifne    DIGIDRUM
        sf      L_GATEON(a3)            ; the Digidrum track: its hit left to its sample
        move.l  #$7fffffff,L_NEXT(a3)
        endc
        ifne    MIXER
        bsr     dma_noff
        endc
sp_dur:
; The step's duration.
        move.l  V_SONG(a6),a0
        tst.b   (a0)
        bne.s   sp_bpm
        move.w  FIELDS(a6),d4
        or.w    FIELDS+F_SIZE(a6),d4
        or.w    FIELDS+2*F_SIZE(a6),d4
        ifne    DIGIDRUM
        or.w    FIELDS+3*F_SIZE(a6),d4
        endc
        btst    #FB_SPEED,d4
        beq.s   sp_s2
        lea     FIELDS(a6),a2
        moveq   #NLANES-1,d2
sp_sl:
        btst    #FB_SPEED,F_MASK+1(a2)
        beq.s   sp_s1
        move.w  F_SPEED(a2),d0
        beq.s   sp_s1
        cmp.w   #31,d0
        bls.s   sp_s0
        moveq   #31,d0
sp_s0:
        move.w  d0,V_SPEED(a6)
sp_s1:
        lea     F_SIZE(a2),a2
        dbra    d2,sp_sl
sp_s2:
        move.w  V_GPOS(a6),d0
        moveq   #0,d1
        move.b  4(a0,d0.w),d1
        add.w   V_SPEED(a6),d1
        swap    d1
        clr.w   d1
        move.l  d1,d6                   ; duration
        bra.s   sp_tracks
sp_bpm:
        move.l  V_PAT(a6),a1
        moveq   #0,d0
        move.w  2(a1),d0
        beq.s   sp_b1
        lea     (a5,d0.l),a1
        move.w  V_STEP(a6),d0
        moveq   #0,d1
        move.b  (a1,d0.w),d1
        cmp.w   #32,d1
        blo.s   sp_b1
        move.w  d1,V_CMDBPM(a6)
sp_b1:
        move.w  V_CMDBPM(a6),d1
        bne.s   sp_b2
        move.w  V_ENTRYBPM(a6),d1
        bne.s   sp_b2
        move.l  24(a0),d6
        bra.s   sp_tracks
sp_b2:
        move.l  20(a0),d0               ; tempoK / bpm, a long division in two DIVU
        move.l  d0,d2
        clr.w   d2
        swap    d2
        divu    d1,d2                   ; high word
        move.w  d2,d3
        swap    d3                      ; quotient high << 16
        move.w  d0,d2                   ; remainder:low
        divu    d1,d2
        move.w  d2,d3
        move.l  d3,d6
sp_tracks:
        move.l  d6,V_STEPDUR(a6)
        moveq   #0,d7
        lea     LANES(a6),a3
        lea     VOICES(a6),a4
        lea     FIELDS(a6),a2
sp_tl:
        ifne    DIGIDRUM
        move.w  V_LMASK(a6),d0          ; the active tracks, but the one whose channel a Digidrum plays on
        btst    d7,d0
        beq     sp_tm0
        endc
        ifeq    DIGIDRUM
        move.w  V_MASK(a6),d0           ; the active tracks
        btst    d7,d0
        beq     sp_tm
        endc
sp_tl1:
        ifne    POLY
        tst.w   L_DIVQ(a3)
        bne     sp_dv
        bsr.s   sp_body
        bra     sp_tm
; sp_body: the step of track d7 (a2 its fields, a3 its lane, a4 its voice, d6 the step's duration).
sp_body:
        endc
        ifne    RTG
        sf      L_RTGON(a3)             ; a step ends the RTG of the one before
        endc
        move.w  (a2),d5                 ; the step's fields
; laneSwitches(): a new lane starts with the vibrato and the table of the track.
        move.w  (a3),d0                 ; L_START
        cmp.w   L_LAST(a3),d0
        beq.s   sp_w1
        ifne    PTAB
; (L_MODOFF at 1 while the voice plays a table of the bank, which the new lane leaves to its note)
        ifne    CHIPVIB
        move.l  O_BANKL(a4),L_VIBST-1(a3)       ; L_VIBST, L_VIBOFF and L_MODOFF
        endc
        ifeq    CHIPVIB
        move.w  O_BANKL+2(a4),L_VIBOFF(a3)      ; and L_MODOFF
        endc
        endc
        ifeq    PTAB
        ifne    CHIPVIB
        clr.l   L_VIBST-1(a3)           ; L_VIBST, L_VIBOFF and L_MODOFF
        endc
        ifeq    CHIPVIB
        clr.w   L_VIBOFF(a3)            ; and L_MODOFF
        endc
        endc
        move.w  d0,L_LAST(a3)
        ifne    ARP
        sf      L_ARPSW(a3)             ; no arpeggiator 
        endc
sp_w1:
        ifne    ARP
        move.w  F_ARP(a2),d0            ; Jxx; in its high byte, Dxx: neither, the usual case
        ifne    DELAY
        beq.s   sp_wd
        tst.b   d0
        beq.s   sp_wa                   ; (Dxx alone)
        subq.b  #2,d0
        endc
        ifeq    DELAY
        beq.s   sp_wa
        subq.w  #2,d0
        endc
        seq     L_ARPSW(a3)
sp_wa:
        endc
        ifne    DELAY
; Dxx: a tick within the row, and the step waits for it (dlyarm: L_RTGON 1). The commands before the
; note at the start of the row, its Fxx and its Exx kept for the step, as its sound; then those after the note.
        tst.b   F_DLY(a2)
        beq.s   sp_wd
        bsr     dlyarm
        beq.s   sp_wd
        bsr.s   sp_line
        bra     sp_c4d
sp_wd:
        endc
        tst.w   d5                      ; a note: its sound
        bpl.s   sp_w0
        move.l  L_OWN(a3),a0            ; the track's own
        btst    #FB_INS,d5
        beq.s   sp_w9
        moveq   #0,d0
        move.w  F_INS(a2),d0
        add.w   d0,d0
        move.l  V_SNDT(a6),a0
        move.w  (a0,d0.w),d0
        lea     (a5,d0.l),a0
sp_w9:
        move.l  a0,L_SNDP(a3)
sp_w0:
        move.w  d5,d0
        and.w   #FM_LINE,d0
        beq     sp_st
        ifne    DELAY
        bsr.s   sp_line
        bra     sp_st
; sp_line: the commands before the note (d5: the step's mask, some of FM_LINE in it); sp_c2: its Fxx and its Exx,
; which a step that waits for its Dxx keeps for its tick.
sp_line:
        endc
        btst    #FB_VIB,d5
        beq.s   sp_w2
        ifne    CHIPVIB
        bsr     sp_vib                  ; (the Vxx kept: the step a chip vibrato starts the notes on)
        endc
        ifeq    CHIPVIB
        tst.w   F_VIB(a2)
        endc
        seq     L_VIBOFF(a3)
sp_w2:
        btst    #FB_MOD,d5
        beq.s   sp_w3
        ifne    PTAB
        bsr     sp_mod
        endc
        ifeq    PTAB
        tst.w   F_MOD(a2)
        seq     L_MODOFF(a3)
        endc
sp_w3:
; laneLineCmds(): slides, fine tune, shape.
        btst    #FB_VOLSL,d5
        beq.s   sp_c1
        move.w  F_VOLSL(a2),d0
        bsr     slidespeed
        move.w  d0,L_VOLSP(a3)
sp_c1:
        btst    #FB_NOISESL,d5
        beq.s   sp_c2
        move.w  F_NOISESL(a2),d0
        bsr     slidespeed
        move.w  d0,L_NOISESP(a3)
sp_c2:
        btst    #FB_FINE,d5
        beq.s   sp_c3
        move.w  F_FINE(a2),d0
        move.w  d0,L_FINE(a3)
        ifne    DELAY
        tst.b   L_RTGON(a3)             ; (the step waits for its Dxx)
        bne.s   sp_c3
        endc
        tst.w   d5                      ; a note on the step: its attack replaces the voice
        bmi.s   sp_c3
        tst.b   O_STATE(a4)
        beq.s   sp_c3
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   sp_c3
        endc
        cmp.w   O_FINE(a4),d0
        beq.s   sp_c3
        move.w  d0,O_FINE(a4)           ; bendFine()
        bsr     notetp
        tst.b   O_GEN(a4)
        beq.s   sp_c20
        moveq   #0,d3                   ; the timer of the note at its new pitch
        move.l  d3,O_TMS(a4)
        bsr     timerset
sp_c20:
        bsr     rp_touch
sp_c3:
        btst    #FB_SHAPE,d5
        beq.s   sp_c4
        move.w  F_SHAPE(a2),d0
        cmp.w   #8,d0
        blt.s   sp_c4
        cmp.w   #15,d0
        bgt.s   sp_c4
        move.w  d0,L_SHAPE(a3)
        ifne    DELAY
        tst.b   L_RTGON(a3)             ; (the step waits for its Dxx)
        bne.s   sp_c4
        endc
        tst.b   O_STATE(a4)
        beq.s   sp_c4
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   sp_c4
        endc
; A note on the step: its attack replaces the voice. R13 changes hands as the model's only when the voice does
; not own the envelope, or when the note takes it at once (a sound at envelope volume).
        tst.w   d5
        bpl.s   sp_c5
        cmp.w   C_EOWNER(a6),d7
        bne.s   sp_c4
        move.l  L_SNDP(a3),a0
        tst.b   S_IMAGE+2(a0)
        bne.s   sp_c4
sp_c5:
        move.b  d0,O_SHAPE(a4)
        st      O_ERETRIG(a4)
        bsr     rp_touch
sp_c4:
        ifne    DELAY
        rts
        endc
sp_st:
        bsr     lanestep
sp_c4d:
; laneCmd(): Cxx, Zxx, Rxx.
        clr.w   L_CUTON(a3)             ; and L_RETON
        move.w  L_VOLSP(a3),d0
        or.w    L_NOISESP(a3),d0
        beq.s   sp_k1
        tst.b   O_STATE(a4)
        beq.s   sp_k1
        tst.b   O_VBLON(a4)
        bne.s   sp_k1
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   sp_k1
        endc
        st      O_VBLON(a4)             ; wakeVbl()
        clr.w   O_FRAME(a4)
sp_k1:
        move.w  d5,d0
        and.w   #FM_AFTER,d0
        beq     sp_tn
        btst    #FB_CUT,d5
        beq.s   sp_k3
        move.w  F_CUT(a2),d0
        bne.s   sp_k2
        ifne    DIGIDRUM
        cmp.b   #GEN_DRUM,O_GEN(a4)     ; not the hit of the Digidrum track that took the channel 
        beq.s   sp_k12
        endc
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   sp_k12
        endc
        move.b  O_STATE(a4),d1
        cmp.b   #ST_ON,d1
        beq.s   sp_k11
        cmp.b   #ST_REL,d1
        bne.s   sp_k12
sp_k11:
        move.l  V_STEPACC(a6),d0
        neg.l   d0
        bsr     cutvoice
        bsr     rp_touch
sp_k12:
        sf      L_GATEON(a3)
        sf      L_TIED(a3)
        ifne    RTG
        ifne    DELAY
        tst.b   L_RTGON(a3)             ; (not the step that waits for its Dxx)
        bgt.s   sp_k13
        endc
        sf      L_RTGON(a3)
sp_k13:
        endc
        ifne    ARP
        move.w  #-1,L_ARPNOTE(a3)
        endc
        ifne    SLD
        sf      L_SLPEND(a3)
        endc
        bra.s   sp_k3
sp_k2:
        swap    d0
        clr.w   d0
        cmp.l   d6,d0
        bge.s   sp_k3
        st      L_CUTON(a3)
        add.l   V_STEPACC(a6),d0
        moveq   #0,d1
        move.w  V_SAMPLE16(a6),d1
        sub.l   d1,d0
        move.l  d0,L_CUTACC(a3)
sp_k3:
        btst    #FB_SYNC,d5
        beq.s   sp_k4
        move.b  F_SYNC+1(a2),V_SYNC(a6)
sp_k4:
        btst    #FB_RETRIG,d5
        beq.s   sp_tn
        move.w  F_RETRIG(a2),d0
        bne.s   sp_k5
        tst.b   O_STATE(a4)
        beq.s   sp_tn
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   sp_tn
        endc
        st      O_ERETRIG(a4)
        bsr     rp_touch
        bra.s   sp_tn
sp_k5:
        swap    d0
        clr.w   d0
        cmp.l   d6,d0
        bge.s   sp_tn
        st      L_RETON(a3)
        add.l   V_STEPACC(a6),d0
        moveq   #0,d1
        move.w  V_SAMPLE16(a6),d1
        sub.l   d1,d0
        move.l  d0,L_RETACC(a3)
; The earliest countdown of the track (the gate alone, most often), and of all.
sp_tn:
        tst.w   L_CUTON(a3)             ; and L_RETON
        bne.s   sp_t2
        ifne    RTG
        tst.b   L_RTGON(a3)
        bne.s   sp_t2
        endc
        ifne    ARP
        tst.b   L_ARPRUN(a3)
        bne.s   sp_t2
        endc
        move.l  #$7fffffff,d0
        tst.b   L_GATEON(a3)
        beq.s   sp_t1
        move.l  L_GATEACC(a3),d0
sp_t1:
        move.l  d0,L_NEXT(a3)
        bra.s   sp_t3
sp_t2:
        bsr     lanedue
sp_t3:
        cmp.l   V_NEXT(a6),d0
        bge.s   sp_bx
        move.l  d0,V_NEXT(a6)
sp_bx:
        ifne    POLY
        rts
        endc
sp_tm:
        lea     L_SIZE(a3),a3
        lea     V_SIZE(a4),a4
        lea     F_SIZE(a2),a2
        addq.w  #1,d7
        cmp.w   #3,d7
        bne     sp_tl
        ifne    DIGIDRUM
        move.w  (a2),d5                 ; the Digidrum track
        beq.s   sp_tx
        bsr     drumstep
        endc
sp_tx:
        add.l   d6,V_STEPACC(a6)
        rts
        ifne    DIGIDRUM
; A track that does not play its step: off, or a Digidrum on its channel. A Digidrum over by the time of the step
; leaves the channel to the track. Otherwise the track gives up its step and its gate: the switches and the
; commands before the note for the track alone, then Cxx, Zxx and Rxx as ever, on the Digidrum's voice (a Cxx
; leaves the hit).
sp_tm0:
        cmp.w   V_DCH(a6),d7
        bne     sp_tm
        bsr     drumends
        move.w  V_MASK(a6),d0
        btst    d7,d0
        beq     sp_tm
        tst.w   V_DCH(a6)
        bmi     sp_tl1
        move.w  (a2),d5
        ifne    DRUMHOLD
        btst    d7,V_HMASK(a6)          ; the note the hit keeps: a tied step goes on with it, any other
        beq.s   sp_dh                   ; drops it
        tst.w   d5
        bmi.s   sp_dh0
        btst    #FB_TIE,d5
        bne.s   sp_dh
sp_dh0:
        bclr    d7,V_HMASK(a6)
sp_dh:
        endc
        move.w  (a3),d0                 ; L_START
        cmp.w   L_LAST(a3),d0
        beq.s   sp_d1
        ifne    PTAB
; (L_MODOFF at 1 while the voice plays a table of the bank, which the new lane leaves to its note)
        ifne    CHIPVIB
        move.l  O_BANKL(a4),L_VIBST-1(a3)       ; L_VIBST, L_VIBOFF and L_MODOFF
        endc
        ifeq    CHIPVIB
        move.w  O_BANKL+2(a4),L_VIBOFF(a3)      ; and L_MODOFF
        endc
        endc
        ifeq    PTAB
        ifne    CHIPVIB
        clr.l   L_VIBST-1(a3)           ; L_VIBST, L_VIBOFF and L_MODOFF
        endc
        ifeq    CHIPVIB
        clr.w   L_VIBOFF(a3)            ; and L_MODOFF
        endc
        endc
        move.w  d0,L_LAST(a3)
sp_d1:
        move.w  d5,d0
        and.w   #FM_LINE,d0
        beq.s   sp_d9
        btst    #FB_VIB,d5
        beq.s   sp_d2
        ifne    CHIPVIB
        bsr     sp_vib                  ; (the Vxx kept: the step a chip vibrato starts the notes on)
        endc
        ifeq    CHIPVIB
        tst.w   F_VIB(a2)
        endc
        seq     L_VIBOFF(a3)
sp_d2:
        btst    #FB_MOD,d5
        beq.s   sp_d3
        ifne    PTAB
        bsr     sp_mod
        endc
        ifeq    PTAB
        tst.w   F_MOD(a2)
        seq     L_MODOFF(a3)
        endc
sp_d3:
        btst    #FB_VOLSL,d5
        beq.s   sp_d4
        move.w  F_VOLSL(a2),d0
        bsr     slidespeed
        move.w  d0,L_VOLSP(a3)
sp_d4:
        btst    #FB_NOISESL,d5
        beq.s   sp_d5
        move.w  F_NOISESL(a2),d0
        bsr     slidespeed
        move.w  d0,L_NOISESP(a3)
sp_d5:
        btst    #FB_FINE,d5
        beq.s   sp_d6
        move.w  F_FINE(a2),L_FINE(a3)
sp_d6:
        btst    #FB_SHAPE,d5
        beq.s   sp_d9
        move.w  F_SHAPE(a2),d0
        cmp.w   #8,d0
        blt.s   sp_d9
        cmp.w   #15,d0
        bgt.s   sp_d9
        move.w  d0,L_SHAPE(a3)
sp_d9:
        ifne    DELAY
        bsr     dlyarm                  ; Dxx: given up at its tick, unless its note takes the channel back then
        bne.s   sp_d9l
        endc
        sf      L_GATEON(a3)
        ifne    RTG
        sf      L_RTGON(a3)
        endc
        ifne    DRUMHOLD
        btst    d7,V_HMASK(a6)          ; its GAT ends the note held 
        beq.s   sp_d9l
        btst    #FB_GAT,d5
        beq.s   sp_d9l
        moveq   #0,d0
        move.w  F_GAT(a2),d0
        bsr     gatetime
        add.l   V_STEPACC(a6),d0
        move.l  d0,L_GATEACC(a3)
        st      L_GATEON(a3)
        endc
sp_d9l:
        clr.w   L_CUTON(a3)             ; and L_RETON
        ifne    POLY
        bsr     sp_k1
        bra     sp_tm
        endc
        ifeq    POLY
        bra     sp_k1
        endc

; drumstep: a2 = the fields of the Digidrum track's step, d5 = their mask, a3 = its lane, d6 = the step's
; duration: Hxx, Zxx, a CUT alone, a hit (drumStep()). Clobbers d0-d3/d7/a0-a1/a4.
drumstep:
        btst    #FB_SRC,d5
        beq.s   ds_1
        move.w  F_SRC(a2),d0            ; Hxx: the channel + 1
        beq.s   ds_1
        subq.w  #1,d0
        cmp.w   #2,d0
        bls.s   ds_0
        moveq   #2,d0
ds_0:
        move.w  d0,V_DTRK(a6)
ds_1:
        btst    #FB_SYNC,d5
        beq.s   ds_2
        move.b  F_SYNC+1(a2),V_SYNC(a6)
ds_2:
        ifne    DELAY
; Dxx: the hit, or the CUT, at its tick (L_RTGPER: the delay, 0 for a hit at the start of its row). C00
; with a hit that waits: the hit that plays stops now.
        clr.l   L_RTGPER(a3)
        tst.b   F_DLY(a2)
        beq.s   ds_2l
        bsr     dlyarm
        beq.s   ds_2l
        clr.l   V_NEXT(a6)              ; (the pick looks at it)
        tst.w   d5
        bpl.s   ds_x
        btst    #FB_CUT,d5
        beq.s   ds_x
        move.w  V_DLAST(a6),d0
        bmi.s   ds_x
        bra     ds_cut
ds_2l:
        endc
        tst.w   d5
        bmi.s   ds_hit
        btst    #FB_CUT,d5              ; CUT alone: the hit that plays is released
        beq.s   ds_x
        move.w  V_DLAST(a6),d7
        bmi.s   ds_x
        bsr     chvoice
        cmp.b   #GEN_DRUM,O_GEN(a4)
        bne.s   ds_x
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   ds_x
        move.l  V_STEPACC(a6),d0
        neg.l   d0
        moveq   #32,d1
        bsr     release
        bra     rp_touch
ds_x:
        rts
ds_hit:
        move.w  F_NOTE(a2),d0
        cmp.w   V_DN(a6),d0
        bhs.s   ds_x
        mulu    #18,d0
        move.l  V_DTAB(a6),a1
        adda.l  d0,a1                   ; the hit's record
        moveq   #0,d7
        btst    #FB_SRC,d5              ; an Hxx on the hit's line: its channel, the sample's own given way 
        beq.s   ds_ho
        tst.w   F_SRC(a2)
        bne.s   ds_ht
ds_ho:
        move.b  16(a1),d7               ; the sample's own channel, or the track's
        cmp.w   #3,d7
        blo.s   ds_h1
ds_ht:
        move.w  V_DTRK(a6),d7
ds_h1:
        bsr     chvoice
        tst.b   O_TALLOW(a4)            ; no timer for the channel: no hit
        beq.s   ds_x
        ifne    NOTEFIRST
; Digidrum priority Note: the track of the channel, active, holds a note in the fields of the row (a
; track at a division of its own has none there), which plays.
        btst    #0,51(a5)
        beq.s   ds_hn
        move.w  V_MASK(a6),d0
        btst    d7,d0
        beq.s   ds_hn
        moveq   #F_SIZE,d0
        mulu    d7,d0
        lea     FIELDS(a6),a0
        tst.w   (a0,d0.w)               ; F_MASK: a note
        bmi     ds_x
ds_hn:
        endc
        move.w  V_DLAST(a6),d0          ; the hit that plays on another channel stops there
        bmi.s   ds_h3
        cmp.w   d7,d0
        beq.s   ds_h3
        ifne    DELAY
        bsr.s   ds_cut
        bra.s   ds_h3
; ds_cut: the hit of the Digidrum track that plays on channel d0 is cut. Clobbers d0-d2.
ds_cut:
        endc
        movem.l d7/a1/a4,-(sp)
        move.w  d0,d7
        bsr     chvoice
        cmp.b   #GEN_DRUM,O_GEN(a4)
        bne.s   ds_h2
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   ds_h2
        move.l  V_STEPACC(a6),d0
        neg.l   d0
        bsr     cutvoice
        ifne    DELAY
        sf      O_GEN(a4)               ; (cut at the start of its row: its timer stops in this tick, as in the model)
        endc
        bsr     rp_touch
ds_h2:
        movem.l (sp)+,d7/a1/a4
        ifne    DELAY
        rts
        endc
ds_h3:
        tst.b   V_EPD(a6)               ; the voice it replaces owned the envelope: R11-R12 as that one left them
        beq.s   ds_h30
        cmp.w   C_EOWNER(a6),d7
        bne.s   ds_h30
        move.l  a1,-(sp)
        bsr     epflush
        move.l  (sp)+,a1
ds_h30:
        ifne    ECHO
        move.l  V_STEPACC(a6),d0
        bsr     echorel
        endc
        ifne    DRUMHOLD
; A hit that takes the channel of a note held by a track keeps that note, given back at the hit's end; a hit after
; a hit keeps the note the first one took. With Ticks only.
        move.b  O_STATE(a4),d0
        cmp.b   #GEN_DRUM,O_GEN(a4)
        beq.s   ds_hd                   ; (a hit after a hit)
        move.l  V_SONG(a6),a0
        tst.b   (a0)
        bne.s   ds_hn0
        cmp.b   #ST_ON,d0
        bne.s   ds_hn0
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not a track's)
        bne.s   ds_hn0
        endc
        move.l  a1,d2
        bsr     heldrec
        move.l  a4,a1
        bsr     hcopy
        move.l  d2,a1
        bset    d7,V_HMASK(a6)
        bra.s   ds_hk
ds_hd:
        tst.b   d0
        bne.s   ds_hk
ds_hn0:
        bclr    d7,V_HMASK(a6)
ds_hk:
        endc
; The voice: silent in the mixer, the tone period the engine leaves there, the sample's first value as its volume
; (to the chip when the timer starts, at the end of the tick).
        move.l  a4,a0
        move.w  #ST_ON*256,(a0)+        ; state, flags
        move.l  a1,(a0)+                ; O_SND: the record
        move.w  F_NOTE(a2),(a0)+
        clr.w   (a0)+                   ; fine tune
        move.w  10(a1),(a0)+            ; tone period
        clr.w   (a0)+
        move.l  (a1),d0
        move.b  (a5,d0.l),d0
        move.b  d0,(a0)+
        move.b  d0,(a0)+                ; O_VOL4
        ifne    VOLSUB
        clr.b   O_VSUB(a4)              ; 
        endc
        moveq   #0,d0                   ; O_TONEON to O_RELAGE: nothing on, no frame, no slide
        rept    (O_AGE-O_TONEON)/4
        move.l  d0,(a0)+
        endr
        addq.l  #1,V_STAMP(a6)
        move.l  V_STAMP(a6),(a0)+       ; age
        clr.w   (a0)+                   ; O_PEND, O_F0
        move.b  #GEN_DRUM,(a0)          ; O_GEN
        st      O_FXST(a4)
        move.w  8(a1),O_SET(a4)
        st      V_TMR(a6)
        move.w  d7,d0                   ; the gate of the note it replaces has nothing left to release
        mulu    #L_SIZE,d0
        lea     LANES+L_GATEON(a6),a0
        sf      (a0,d0.w)
        ifne    SLD
        clr.w   O_GLIDE(a4)             ; (nor a slide)
        endc
        ifne    LFO
        clr.l   O_LFOP(a4)              ; (nor an LFO)
        clr.w   O_LFON(a4)
        endc
        ifne    ECHO
        clr.l   O_ECHO(a4)              ; (nor a repeat; and O_ECREP, O_ECID)
        endc
        cmp.w   V_EOWN(a6),d7           ; the envelope's owner replaced: another one to find
        bne.s   ds_h4
        sf      V_EOK(a6)
ds_h4:
        bsr     applychip
        move.w  d7,V_DLAST(a6)
        move.w  d7,V_DCH(a6)
        move.w  V_MASK(a6),d0
        bclr    d7,d0
        move.w  d0,V_LMASK(a6)
        move.l  O_SND(a4),a1
        move.l  12(a1),d0               ; the time its values take
        add.l   V_STEPACC(a6),d0
        move.l  d0,V_DLIFE(a6)
; The end of the hit's steps: hold x the step, a quarter of a tick less with Ticks, one host sample early.
        moveq   #1,d0
        btst    #FB_GAT,d5
        beq.s   ds_g1
        ifne    DELAY
        moveq   #0,d0
        move.b  F_GAT+1(a2),d0          ; (its high byte: the Dxx of the hit it is held to, below)
        endc
        ifeq    DELAY
        move.w  F_GAT(a2),d0
        endc
        bne.s   ds_g1
        moveq   #1,d0
ds_g1:
        move.l  d6,d1
        swap    d1
        mulu    d0,d1                   ; hold x the whole ticks
        cmp.l   #$3fff,d1
        bhi.s   ds_g3
        swap    d1
        clr.w   d1
        move.w  d6,d2
        mulu    d0,d2                   ; hold x the fraction
        add.l   d2,d1
        cmp.l   #$3fffffff,d1
        bls.s   ds_g4
ds_g3:
        move.l  #$3fffffff,d1
ds_g4:
        ifne    DELAY
; A hit at its Dxx: its first step from there. A held hit goes on to the hit that follows it when that one waits
; for its Dxx: those ticks more, when they fit in a row.
        sub.l   L_RTGPER(a3),d1
        btst    #FB_GAT,d5
        beq.s   ds_g4n
        moveq   #0,d0
        move.b  F_GAT(a2),d0
        swap    d0
        cmp.l   d6,d0
        bge.s   ds_g4n
        add.l   d0,d1
ds_g4n:
        endc
        move.l  V_SONG(a6),a0
        tst.b   (a0)
        bne.s   ds_g5
        sub.l   #$4000,d1
ds_g5:
        moveq   #0,d0
        move.w  V_SAMPLE16(a6),d0
        cmp.l   d0,d1
        bge.s   ds_g6
        move.l  d0,d1
ds_g6:
        sub.l   d0,d1
        add.l   V_STEPACC(a6),d1
        move.l  d1,L_NEXT(a3)
        st      L_GATEON(a3)
        cmp.l   V_NEXT(a6),d1
        bge.s   ds_g7
        move.l  d1,V_NEXT(a6)
ds_g7:
        rts

        endc
        ifne    CHIPVIB
; sp_vib: the Vxx of a step, a2 = its fields, d5 = their mask, a3 = the track's lane: kept in L_VIBST, the step a
; chip vibrato starts the notes on. On the step of a note whose sound has a cycle on Free run, the
; cycle is on step xx at this tick: L_VIBORG = V_TICK - (xx - 1). Z: V00. Uses d0 and a0.
sp_vib:
        move.w  F_VIB(a2),L_VIBST-1(a3)
        beq.s   sp_vb9
        tst.w   d5
        bpl.s   sp_vb8
        move.l  L_OWN(a3),a0            ; the note's sound: the step's, or the track's own
        btst    #FB_INS,d5
        beq.s   sp_vb1
        moveq   #0,d0
        move.w  F_INS(a2),d0
        add.w   d0,d0
        move.l  V_SNDT(a6),a0
        move.w  (a0,d0.w),d0
        lea     (a5,d0.l),a0
sp_vb1:
        moveq   #0,d0
        move.w  S_CHIP(a0),d0
        beq.s   sp_vb8
        btst    #1,1(a5,d0.l)
        beq.s   sp_vb8
        move.l  V_TICK(a6),d0
        addq.l  #1,d0
        move.l  d0,L_VIBORG(a3)
        moveq   #0,d0
        move.b  L_VIBST(a3),d0
        sub.l   d0,L_VIBORG(a3)
sp_vb8:
        tst.b   L_VIBST(a3)             ; (not V00)
sp_vb9:
        rts
        endc

; slidespeed: d0.w = xy -> d0.w = x - y.
slidespeed:
        move.w  d0,d1
        lsr.w   #4,d0
        and.w   #15,d1
        sub.w   d1,d0
        rts

; notetp: a4 = voice: its tone period from its note, its sound's detune and its fine tune. Clobbers d0-d1/a0.
notetp:
        move.w  O_NOTE(a4),d0
        ext.l   d0
        lsl.l   #8,d0
        move.l  O_SND(a4),a0
        move.w  S_DET(a0),d1
        ext.l   d1
        add.l   d1,d0
        move.w  O_FINE(a4),d1
        ext.l   d1
        add.l   d1,d0
        ifne    SLD
        move.l  d0,O_PCUR(a4)           ; (bendFine: a slide stops)
        move.l  d0,O_P1(a4)
        clr.w   O_GLIDE(a4)
        endc
        bsr     period
        move.w  d0,O_TP(a4)
        rts

; gatetime: d0.l = gate (1/32768 of the step) -> d0.l = gate x the step less one host sample (16.16 ticks).
gatetime:
        move.l  V_STEPDUR(a6),d1
        tst.w   d1
        bne.s   gt_f
        swap    d1                      ; a whole number of ticks: (ticks x g) << 1
        mulu    d0,d1
        add.l   d1,d1
        bra.s   gt_0
gt_f:
        move.l  d1,d2
        clr.w   d2
        swap    d2
        mulu    d0,d2
        add.l   d2,d2                   ; (hi x g) << 1
        and.l   #$ffff,d1
        mulu    d0,d1
        moveq   #15,d0
        lsr.l   d0,d1
        add.l   d2,d1
gt_0:
        moveq   #0,d0
        move.w  V_SAMPLE16(a6),d0
        cmp.l   d0,d1
        bge.s   gt_1
        move.l  d0,d1
gt_1:
        sub.l   d0,d1
        move.l  d1,d0
        rts

; lanestep: d7 = track, a2 = its fields, d5 = their mask, a3 = its lane, a4 = its voice (laneStep() of a melodic
; track). Clobbers d0-d4/a0-a1.
lanestep:
        tst.w   d5
        bpl.w   ls_rest
        ifne    ARP
        move.w  F_NOTE(a2),L_ARPHELD(a3)
        endc
        ifne    SLD
        tst.b   L_SLPEND(a3)            ; the note before carried SLD: the slide goes to this one 
        beq.s   ls_at
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   ls_at
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   ls_at
        endc
        bsr     sl_target
        bra.s   ls_i3
ls_at:
        endc
        ifne    ARP
        tst.w   L_ARPSW(a3)             ; and L_ARPRUN: neither, the usual case, L_ARPNOTE -1 already 
        beq.s   ls_nb
        tst.b   L_ARPSW(a3)             ; the step played by the track arpeggio 
        beq.s   ls_na
        move.l  L_SNDP(a3),a0
        tst.w   S_ARP(a0)
        beq.s   ls_na
        cmp.b   #ST_ON,O_STATE(a4)      ; the note before released first
        bne.s   ls_ar
        ifne    ECHO
        tst.b   O_ECHO(a4)
        bne.s   ls_ar
        endc
        move.l  V_STEPACC(a6),d0
        neg.l   d0
        moveq   #32,d1
        bsr     release
        bsr     rp_touch
ls_ar:
        move.w  F_NOTE(a2),d0
        bsr     arparm
        bra     ls_i3
ls_na:
        move.w  #-1,L_ARPNOTE(a3)
        tst.b   L_ARPRUN(a3)            ; (a note of the arpeggio runs; L_ARPSET is read only then)
        beq.s   ls_nb
        sf      L_ARPRUN(a3)
        sf      L_ARPSET(a3)
ls_nb:
        endc
        bsr     attack                  ; with the sound that step found (L_SNDP)
        btst    #FB_SRC,d5
        beq.s   ls_i2
        move.w  F_SRC(a2),d0
        bsr     applymix
ls_i2:
        ifne    SLD
        bsr     sl_note
        endc
        ifne    RTG
        tst.w   F_RTG(a2)
        beq.s   ls_i3
        move.w  F_NOTE(a2),d0
        bsr     rtgarm
        endc
ls_i3:
        ifne    SLD
        tst.b   F_SLD+1(a2)             ; SLD: held to the next note, as by TIE
        smi     L_SLPEND(a3)
        bpl.s   ls_i4
        st      L_TIED(a3)
        bra.s   ls_nogate
ls_i4:
        endc
        btst    #FB_TIE,d5
        sne     L_TIED(a3)
        bne.s   ls_nogate
        ifne    ARP
        tst.w   L_ARPNOTE(a3)           ; an arpeggio step fills the whole step 
        bmi.s   ls_gn
        move.l  #32768,d0
        bra.s   ls_g1
ls_gn:
        endc
        moveq   #0,d0
        btst    #FB_GAT,d5
        beq.s   ls_g0
        move.w  F_GAT(a2),d0
        bra.s   ls_g1
ls_g0:
        move.l  V_STEPDUR(a6),d0        ; the track's gate: computed when the duration of the steps changes
        cmp.l   L_GDUR(a3),d0
        bne.s   ls_g2
        move.l  L_GTIME(a3),d0
        bra.s   ls_g3
ls_g2:
        move.l  d0,L_GDUR(a3)
        moveq   #0,d0
        move.w  d7,d1
        add.w   d1,d1
        move.w  30(a5,d1.w),d0
        bsr     gatetime
        move.l  d0,L_GTIME(a3)
        bra.s   ls_g3
ls_g1:
        bsr     gatetime
ls_g3:
        add.l   V_STEPACC(a6),d0
        move.l  d0,L_GATEACC(a3)
        st      L_GATEON(a3)
        rts
ls_nogate:
        sf      L_GATEON(a3)
        rts
ls_rest:
        ifne    SLD
        tst.b   L_SLPEND(a3)            ; a slid note held by SLD or TIE 
        beq.s   ls_q0
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   ls_q0
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   ls_q0
        endc
        move.w  F_SLD(a2),d0
        bne.s   ls_q1
        btst    #FB_TIE,d5
        beq.w   ls_kill
ls_q1:
        and.w   #$7f,d0                 ; a CRV: the slide in progress takes its curve from the pitch of now
        beq.s   ls_q2
        tst.w   O_GLIDE(a4)
        beq.s   ls_q2
        cmp.w   O_CURVE(a4),d0
        beq.s   ls_q2
        bsr     sl_reshape
ls_q2:
        bsr     mixdef
        clr.w   F_RTG(a2)               ; (neither GAT nor RTG: VOL alone)
        ifne    ARP
        st      F_ARP(a2)               ; (nor the arpeggio)
        endc
        bra     ls_t3
ls_q0:
        endc
        btst    #FB_TIE,d5
        beq.w   ls_kill
        tst.b   L_TIED(a3)
        beq.w   ls_kill
        cmp.b   #ST_ON,O_STATE(a4)
        bne.w   ls_kill
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.w   ls_kill
        endc
; A tied step: applyMixDef(), then heldStep(): GAT on the last tied step, VOL.
        btst    #FB_SRC,d5
        beq.s   ls_t1
        move.w  F_SRC(a2),d0
        beq.s   ls_t1
        bsr     applymix
        bra.s   ls_t2
ls_t1:
        tst.b   O_MIXOV(a4)
        bne.s   ls_t2
        move.b  O_FLAGS(a4),d0
        btst    #0,d0
        sne     d2
        btst    #1,d0
        sne     d0
        move.b  O_BENV(a4),d1
        cmp.b   O_TONEON(a4),d2
        bne.s   ls_t0
        cmp.b   O_NOISEON(a4),d0
        bne.s   ls_t0
        cmp.b   O_ENVVOL(a4),d1
        beq.s   ls_t2                   ; the sound's mixer already: nothing changes
ls_t0:
        move.b  d2,O_TONEON(a4)
        move.b  d0,O_NOISEON(a4)
        bsr     am_3
ls_t2:
        btst    #FB_GAT,d5
        beq.s   ls_t3
        moveq   #0,d0
        move.w  F_GAT(a2),d0
        bsr     gatetime
        add.l   V_STEPACC(a6),d0
        move.l  d0,L_GATEACC(a3)
        st      L_GATEON(a3)
ls_t3:
        move.l  O_SND(a4),a0
        moveq   #0,d0
        move.b  S_VOL(a0),d0
        lsl.w   #4,d0
        add.w   F_VOL(a2),d0
        move.l  L_ATT(a3),a0
        move.b  (a0,d0.w),d0
        ifne    VOLSUB
        move.b  d0,d1                   ; the steps VOL takes off 
        lsr.b   #4,d1
        and.w   #15,d0
        cmp.b   O_VSUB(a4),d1
        beq.s   ls_vs
        move.b  d1,O_VSUB(a4)
        bra.s   ls_vn
ls_vs:
        endc
        cmp.b   O_VOLBASE(a4),d0
        beq.s   ls_t4
        ifne    VOLSUB
ls_vn:
        endc
        move.b  d0,O_VOLBASE(a4)
        tst.b   O_VBLON(a4)
        bne.s   ls_t4                   ; its frame of this tick has the volume
        ifne    VOLSUB
        sub.b   O_VSUB(a4),d0
        bcc.s   ls_v0
        moveq   #0,d0
ls_v0:
        endc
        move.b  d0,O_VOL4(a4)
        ifeq    RTG
        bra     actone
        endc
        ifne    RTG
        bsr     actone
        endc
ls_t4:
        ifne    ARP
; The track arpeggio on the held note: it starts there, or Jxx 0 stops it, the note at its pitch.
        tst.b   L_ARPSW(a3)             ; (neither Jxx nor a note of the arpeggio: nothing, the usual case)
        bne.s   ls_a1
        tst.w   L_ARPNOTE(a3)
        bmi.s   ls_ax
ls_a1:
        tst.b   F_ARP(a2)
        bmi.s   ls_ax                   ; (a step held by SLD)
        move.w  F_VOL(a2),L_ARPVOL(a3)
        tst.b   L_ARPSW(a3)
        beq.s   ls_ao
        move.l  L_SNDP(a3),a0
        tst.w   S_ARP(a0)
        beq.s   ls_ao
        tst.w   L_ARPNOTE(a3)
        bpl.s   ls_ax
        move.w  L_ARPHELD(a3),d0
        bsr     arparm
        bra.s   ls_ax
ls_ao:
        tst.w   L_ARPNOTE(a3)
        bmi.s   ls_ax
        cmp.w   #1,F_ARP(a2)
        bne.s   ls_ax
        move.w  #-1,L_ARPNOTE(a3)
        sf      L_ARPSET(a3)
        tst.b   O_STATE(a4)
        beq.s   ls_ax
        move.w  L_ARPHELD(a3),d0
        bsr     retune
ls_ax:
        endc
        ifne    RTG
        tst.w   F_RTG(a2)
        bne.s   ls_rtg
        endc
        rts                             ; (a change of the mixer has brought the chip to the voice already)
        ifne    RTG
; RTG on the held step (heldStep()): the held note struck again at once, then by the hits.
ls_rtg:
        move.w  O_NOTE(a4),F_NOTE(a2)
        bsr     attack
        btst    #FB_SRC,d5
        beq.s   ls_r1
        move.w  F_SRC(a2),d0
        bsr     applymix
ls_r1:
        move.w  F_NOTE(a2),d0
; rtgarm: d0 = the note, a2 = the step's fields, d5 = their mask, a3 = the lane: rtg + 1 hits in the step, the
; first one played, the others every step / (rtg + 1). Clobbers d0-d2.
rtgarm:
        move.w  d0,L_RTGNOTE(a3)
        move.w  F_VOL(a2),L_RTGVOL(a3)
        moveq   #0,d0
        btst    #FB_SRC,d5
        beq.s   ra_1
        move.w  F_SRC(a2),d0
ra_1:
        move.w  d0,L_RTGSRC(a3)
        move.w  F_RTG(a2),d1
        cmp.w   #3,d1
        bls.s   ra_2
        moveq   #3,d1
ra_2:
        move.w  d1,L_RTGLEFT(a3)
        addq.w  #1,d1                   ; the hits: the step's duration divided by them, exactly
        move.l  V_STEPDUR(a6),d0
        swap    d0
        moveq   #0,d2
        move.w  d0,d2
        divu    d1,d2
        move.w  d2,d0
        swap    d0
        move.w  d0,d2
        divu    d1,d2
        move.w  d2,d0
        tst.l   d0
        bne.s   ra_3
        moveq   #1,d0
ra_3:
        move.l  d0,L_RTGPER(a3)
        add.l   V_STEPACC(a6),d0
        moveq   #0,d1
        move.w  V_SAMPLE16(a6),d1
        sub.l   d1,d0
        add.l   V_CLK(a6),d0
        move.l  d0,L_RTGACC(a3)
        st      L_RTGON(a3)
        rts
        endc
ls_kill:
        sf      L_TIED(a3)
        sf      L_GATEON(a3)
        ifne    ARP
        move.w  #-1,L_ARPNOTE(a3)       ; (the arpeggio follows the release)
        endc
        ifne    SLD
        sf      L_SLPEND(a3)
        endc
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   ls_k1
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   ls_k1
        endc
        move.l  V_STEPACC(a6),d0
        neg.l   d0
        moveq   #32,d1
        bsr     release
        bra     rp_touch
ls_k1:
        rts

        ifne    ARP
; ------------------------------------------------------------------------------- Track arpeggio 
; arparm: d0.w = the note, a2 = the step's fields, d5 = their mask, a3 = the lane, a4 = the voice, d7 = the
; track: the arpeggio of the sound (L_SNDP) starts on the note, its first step at once, the next one a step of it
; later, a host sample sooner (arpArm()). Clobbers d0-d4/a0-a1.
arparm:
        movem.l d5-d6/a2,-(sp)
        move.w  d0,L_ARPNOTE(a3)
        move.w  F_VOL(a2),L_ARPVOL(a3)
        moveq   #0,d0
        btst    #FB_SRC,d5
        beq.s   aa_1
        move.w  F_SRC(a2),d0
aa_1:
        move.w  d0,L_ARPSRC(a3)
        move.l  L_SNDP(a3),a0
        moveq   #0,d0
        move.w  S_ARP(a0),d0
        add.l   a5,d0
        move.l  d0,L_ARPTAB(a3)
        sf      L_ARPI(a3)
        sf      L_ARPJ(a3)
        st      L_ARPRUN(a3)
        clr.l   L_ARPREM(a3)
        bsr.s   arptick
        bsr     arpper
        add.l   V_STEPACC(a6),d0
        moveq   #0,d1
        move.w  V_SAMPLE16(a6),d1
        sub.l   d1,d0
        add.l   V_CLK(a6),d0
        move.l  d0,L_ARPACC(a3)
        movem.l (sp)+,d5-d6/a2
        rts

; arptick: a3 = the lane, a4 = the voice, d7 = the track, at V_STEPACC: the next note of the turn on the note
; of the step, a fresh attack that goes on with the envelope and the frames of the note before; on the release of
; the last note, its pitch alone (laneArpTick(), laneArpNote()). Clobbers d0-d6/a0-a2.
arptick:
        move.w  L_ARPNOTE(a3),d0
        bpl.s   at_on0
        cmp.b   #ST_REL,O_STATE(a4)
        bne.s   at_x
        ifne    ECHO
        tst.b   O_ECHO(a4)
        bne.s   at_x
        endc
        tst.b   L_ARPSET(a3)
        beq.s   at_x
        move.w  L_ARPROOT(a3),d0
        bsr     arpnext
        bra     retune
at_x:
        rts
at_on0:
        bsr     arpnext
        tst.w   d1
        bne.s   at_on
        move.b  O_STATE(a4),d1          ; a silent step: the note before cut
        cmp.b   #ST_ON,d1
        beq.s   at_cut
        cmp.b   #ST_REL,d1
        bne.s   at_x
at_cut:
        ifne    ECHO
        tst.b   O_ECHO(a4)
        bne.s   at_x
        endc
        move.l  V_STEPACC(a6),d0
        neg.l   d0
        bsr     cutvoice
        bra     rp_touch
at_on:
        lea     -24(sp),sp              ; what the note before hands on
        sf      23(sp)
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   at_c0
        ifne    ECHO
        tst.b   O_ECHO(a4)
        bne.s   at_c0
        endc
        tst.b   O_VBLON(a4)
        beq.s   at_c0
        st      23(sp)
        move.l  O_SND(a4),(sp)
        move.l  O_TABP(a4),4(sp)
        ifne    LFO
        move.l  O_LFOP(a4),8(sp)
        move.w  O_LFOC(a4),20(sp)
        endc
        move.w  O_FRAME(a4),12(sp)
        move.w  O_VIBPH(a4),14(sp)
        move.w  O_ADSR(a4),16(sp)
        move.w  O_LATE(a4),18(sp)
        move.b  O_ORNCNT(a4),22(sp)
at_c0:
        lea     V_RTGF(a6),a2
        move.w  d0,F_NOTE(a2)
        move.w  L_ARPVOL(a3),F_VOL(a2)
        move.w  L_ARPSRC(a3),F_SRC(a2)
        move.w  #1<<FB_SRC,d5
        moveq   #0,d6                   ; (its first frame not taken ahead: the frames may go on)
        bsr     attack
        move.w  L_ARPSRC(a3),d0
        beq.s   at_m
        bsr     applymix
at_m:
        tst.b   23(sp)
        beq.s   at_y
        tst.b   O_VBLON(a4)
        ifne    PTAB
        bpl.s   at_yp                   ; (1: with the table of the bank of the note before)
        endc
        ifeq    PTAB
        beq.s   at_y
        endc
        move.l  (sp),d0
        cmp.l   O_SND(a4),d0
        bne.s   at_y
at_r:
        move.l  4(sp),O_TABP(a4)
        ifne    LFO
        move.l  8(sp),O_LFOP(a4)
        move.w  20(sp),O_LFOC(a4)
        endc
        move.w  12(sp),O_FRAME(a4)
        move.w  14(sp),O_VIBPH(a4)
        move.w  16(sp),O_ADSR(a4)
        move.w  18(sp),O_LATE(a4)
        move.b  22(sp),O_ORNCNT(a4)
at_y:
        lea     24(sp),sp
        rts
        ifne    PTAB
; The note has the table of the bank of the note before (banklatch left O_VBLON at 1): that table goes on
; too, from where it was.
at_yp:
        beq.s   at_y
        st      O_VBLON(a4)
        move.l  (sp),d0
        cmp.l   O_SND(a4),d0
        bne.s   at_y
        move.l  V_BKOLD(a6),O_BANKP(a4)
        move.b  V_BKOLD+5(a6),O_BKCNT(a4)
        bra.s   at_r
        endc

; arpnext: d0.w = the note the turn is on, a3 = the lane: d0.w = its next note (0 to 127), d1.w = the volume of the
; arpeggio's step (0 or 15); the turn's place moved on. Clobbers d2/a0-a1.
arpnext:
        move.w  d0,L_ARPROOT(a3)
        st      L_ARPSET(a3)
        move.l  L_ARPTAB(a3),a0
        moveq   #0,d1
        move.b  L_ARPI(a3),d1
        move.b  8(a0,d1.w),d2
        ext.w   d2
        add.w   d2,d0
        bpl.s   anx_0
        moveq   #0,d0
anx_0:
        cmp.w   #127,d0
        bls.s   anx_1
        moveq   #127,d0
anx_1:
        addq.b  #1,d1
        cmp.b   1(a0),d1
        blo.s   anx_2
        moveq   #0,d1
anx_2:
        move.b  d1,L_ARPI(a3)
        moveq   #0,d2
        move.b  1(a0),d2
        lea     8(a0,d2.w),a1           ; the volumes (a0 kept on the table)
        move.b  L_ARPJ(a3),d2
        moveq   #0,d1
        move.b  (a1,d2.w),d1
        addq.b  #1,d2
        cmp.b   2(a0),d2
        blo.s   anx_3
        moveq   #0,d2
anx_3:
        move.b  d2,L_ARPJ(a3)
        rts

; arpper: a3 = the lane: d0.l = the time to the arpeggio's next step (16.16 ticks): free, its k; synced, k / the
; tempo of now, the remainder carried in L_ARPREM. Clobbers d1-d3/a0.
arpper:
        move.l  L_ARPTAB(a3),a0
        move.l  4(a0),d0
        btst    #0,(a0)
        bne.s   ap_s
        tst.l   d0
        bne.s   ap_x
        moveq   #1,d0
ap_x:
        rts
ap_s:
        move.w  V_CMDBPM(a6),d1
        bne.s   ap_1
        move.w  V_ENTRYBPM(a6),d1
        bne.s   ap_1
        move.w  V_ETEMPO(a6),d1
        bne.s   ap_1
        moveq   #1,d1
ap_1:
        add.l   L_ARPREM(a3),d0         ; (k + the remainder) / bpm, a long division in two DIVU
        move.l  d0,d2
        clr.w   d2
        swap    d2
        divu    d1,d2
        move.w  d2,d3
        swap    d3
        move.w  d0,d2
        divu    d1,d2
        move.w  d2,d3
        clr.w   d2
        swap    d2
        move.l  d2,L_ARPREM(a3)
        move.l  d3,d0
        bne.s   ap_x
        moveq   #1,d0
        rts

; retune: d0.w = a note, a4 = the voice, d7 = its channel: the voice at that note, its envelope going on.
; Clobbers d0-d3/a0-a1.
retune:
        move.w  d0,O_NOTE(a4)
        bsr     notetp
        tst.b   O_GEN(a4)
        beq.s   rt_1
        moveq   #0,d3
        move.l  d3,O_TMS(a4)
        bsr     timerset
rt_1:
        bra     rp_touch
        endc

        ifne    SLD
; ---------------------------------------------------------------------------------------------- Slides 
; mixdef: d5 = the step's mask, a2 = its fields, a4 = the voice (applyMixDef()): the step's SRC, or the sound's
; mixer back. Clobbers d0-d2/a0-a1.
mixdef:
        btst    #FB_SRC,d5
        beq.s   mx_1
        move.w  F_SRC(a2),d0
        beq.s   mx_1
        bra     applymix
mx_1:
        tst.b   O_MIXOV(a4)
        bne.s   mx_x
        move.b  O_FLAGS(a4),d0
        btst    #0,d0
        sne     d2
        btst    #1,d0
        sne     d0
        move.b  O_BENV(a4),d1
        cmp.b   O_TONEON(a4),d2
        bne.s   mx_0
        cmp.b   O_NOISEON(a4),d0
        bne.s   mx_0
        cmp.b   O_ENVVOL(a4),d1
        beq.s   mx_t
mx_0:
        move.b  d2,O_TONEON(a4)
        move.b  d0,O_NOISEON(a4)
        bra     am_3
mx_t:
        bra     rp_touch
mx_x:
        rts

; sl_target: the note of a step that the slide of the note before goes to (laneStep(), slidePend): reached
; already, the slide stops on it; another note, a short catch-up over 0.85 x the shorter of the gate and the step.
; Then its own SLD, and applyMixDef(). Clobbers d0-d4/a0-a1.
sl_target:
        move.w  O_NOTE(a4),d0
        cmp.w   F_NOTE(a2),d0
        bne.s   st_c
        tst.w   O_FINE(a4)
        bne.s   st_c
        bsr     sl_hold
        bra.s   st_n
st_c:
        moveq   #0,d0
        btst    #FB_GAT,d5
        beq.s   st_g0
        move.w  F_GAT(a2),d0
        bra.s   st_g1
st_g0:
        move.w  d7,d1
        add.w   d1,d1
        move.w  30(a5,d1.w),d0
st_g1:
        bsr     gatetime
        cmp.l   V_STEPDUR(a6),d0
        bls.s   st_g2
        move.l  V_STEPDUR(a6),d0
st_g2:
        move.l  d0,d1                   ; (x / 16) x 17 = (x and -16) + x / 16
        lsr.l   #4,d1
        and.w   #-16,d0
        add.l   d1,d0
        moveq   #20,d1
        bsr     sl_div                  ; / 20
        add.l   #2048,d0
        moveq   #12,d1
        lsr.l   d1,d0
        bne.s   st_g3
        moveq   #1,d0
st_g3:
        move.w  d0,d1
        move.w  F_NOTE(a2),d0
        bsr     sl_to
st_n:
        bsr.s   sl_note
        bra     mixdef

; sl_note: the curve of the step's CRV for the slides to come; SLD on the step: the slide to the next note, over
; its steps at the length of this one, unless that note is the voice's already (armSlide()). Clobbers d0-d4/a0.
sl_note:
        move.w  F_SLD(a2),d0
        move.w  d0,d1
        and.w   #$7f,d1
        move.w  d1,O_SLCOV(a4)
        tst.b   d0
        bpl     so_x
        move.w  F_SLDT(a2),d0
        cmp.w   #127,d0
        bhi     so_x                    ; no note to go to
        cmp.w   O_NOTE(a4),d0
        bne     so_1
        tst.w   O_FINE(a4)
        beq     so_x
so_1:
        move.w  F_SLDK(a2),d2           ; (d x k + 32768) >> 16, d the step (16.16)
        bne.s   so_2
        moveq   #1,d2
so_2:
        move.l  V_STEPDUR(a6),d1
        move.l  d1,d3
        swap    d3
        mulu    d2,d3
        mulu    d2,d1
        add.l   #$8000,d1
        clr.w   d1
        swap    d1
        add.l   d3,d1
        bne.s   sl_to
        moveq   #1,d1
; sl_to: d0.w = the note, d1.w = the steps: the slide from the pitch of now to the note, a step a tick, the first
; one a tick after the step or after the last step of a slide stopped (slideTo()). Clobbers d0-d4/a0.
sl_to:
        bsr     sl_stop
        move.w  d0,O_NOTE(a4)
        clr.w   O_FINE(a4)
        move.l  O_PCUR(a4),O_P0(a4)
        move.w  d0,d2
        ext.l   d2
        lsl.l   #8,d2
        move.l  O_SND(a4),a0
        move.w  S_DET(a0),d3
        ext.l   d3
        add.l   d3,d2
        move.l  d2,O_P1(a4)
        move.w  d1,O_GLIDE(a4)
        move.w  d1,O_GLN(a4)
        clr.l   O_GQ(a4)
        bsr     sl_gdq
        move.l  d2,O_GDQ(a4)
        move.w  O_SLCOV(a4),d2
        cmp.w   #13,d2
        bls.s   slt_1
        moveq   #13,d2
slt_1:
        move.w  d2,O_CURVE(a4)
        cmp.b   #GEN_BUZ,O_GEN(a4)      ; a tuned Sync Buzzer: the envelope period of the note
        bne.s   slt_2
        moveq   #0,d2
        move.w  S_ENVT(a0),d2
        beq.s   slt_2
        add.w   d0,d2
        add.w   d0,d2
        move.w  (a5,d2.l),O_ENVPER(a4)
slt_2:
        move.l  V_STEPACC(a6),d2
        move.l  d2,d3
        sub.l   O_GLCAR(a4),d3
        add.l   #$10000,d3
        cmp.l   d2,d3
        bge.s   slt_3
        move.l  d2,d3
slt_3:
        add.l   V_CLK(a6),d3
        move.l  d3,O_GLACC(a4)
        clr.l   O_GLCAR(a4)
so_x:
        rts

; sl_gdq: d1.w = the steps -> d2.l = 2^32 / steps (0 for one step). Clobbers d3.
sl_gdq:
        moveq   #0,d2
        cmp.w   #1,d1
        bls.s   sg_x
        moveq   #1,d2
        swap    d2
        divu    d1,d2
        move.w  d2,d3
        swap    d3
        clr.w   d2
        divu    d1,d2
        move.w  d2,d3
        move.l  d3,d2
sg_x:
        rts

; sl_stop: the slide stopped, the share of a step begun since its last one kept (stopGlide()). Clobbers d2.
sl_stop:
        tst.w   O_GLIDE(a4)
        beq.s   ss_x
        move.l  V_STEPACC(a6),d2
        add.l   V_CLK(a6),d2
        sub.l   O_GLACC(a4),d2
        add.l   #$10000,d2
        bpl.s   ss_1
        moveq   #0,d2
ss_1:
        cmp.l   #$10000,d2
        ble.s   ss_2
        move.l  #$10000,d2
ss_2:
        move.l  d2,O_GLCAR(a4)
        clr.w   O_GLIDE(a4)
ss_x:
        rts

; sl_hold: the slide stopped, the note on its target (holdGlide()). Clobbers d0-d3/a0-a1.
sl_hold:
        bsr     sl_stop
        move.l  O_P1(a4),d0
        cmp.l   O_PCUR(a4),d0
        beq     rp_touch
        move.l  d0,O_PCUR(a4)
        bsr     period
        move.w  d0,O_TP(a4)
        tst.b   O_GEN(a4)
        beq     rp_touch
        moveq   #0,d3
        move.l  d3,O_TMS(a4)
        bsr     timerset
        bra     rp_touch

; sl_reshape: d0.w = a curve: the slide in progress takes it, from the pitch of now in its steps left
; (reshapeSlide()). Clobbers d1-d3.
sl_reshape:
        move.l  O_PCUR(a4),O_P0(a4)
        move.w  O_GLIDE(a4),d1
        move.w  d1,O_GLN(a4)
        clr.l   O_GQ(a4)
        bsr     sl_gdq
        move.l  d2,O_GDQ(a4)
        cmp.w   #13,d0
        bls.s   sr_1
        moveq   #13,d0
sr_1:
        move.w  d0,O_CURVE(a4)
        rts

; sl_div: d0.l / d1.w -> d0.l, exactly (two DIVU). Clobbers d2-d3.
sl_div:
        move.l  d0,d2
        clr.w   d2
        swap    d2
        divu    d1,d2
        move.w  d2,d3
        swap    d3
        move.w  d0,d2
        divu    d1,d2
        move.w  d2,d3
        move.l  d3,d0
        rts

; glides: d0.l = a time (16.16 ticks from this tick): the steps of the slides due by then, voice by voice
; (glides()). Clobbers d0-d7/a0-a4.
glides:
        move.w  VOICES+O_GLIDE(a6),d1
        or.w    VOICES+V_SIZE+O_GLIDE(a6),d1
        or.w    VOICES+2*V_SIZE+O_GLIDE(a6),d1
        beq.s   gl_x
gl_go:
        lea     VOICES(a6),a4
        moveq   #0,d7
gl_l:
        tst.w   O_GLIDE(a4)
        beq.s   gl_n
        tst.b   O_STATE(a4)
        beq.s   gl_n
        move.l  O_GLACC(a4),d1
        sub.l   V_CLK(a6),d1
        cmp.l   d1,d0
        blt.s   gl_n
        move.l  d0,-(sp)
        bsr     sl_step
        move.l  (sp)+,d0
        bra.s   gl_l
gl_n:
        lea     V_SIZE(a4),a4
        addq.w  #1,d7
        cmp.w   #3,d7
        bne.s   gl_l
gl_x:
        rts

; sl_step: a4 = the voice, d7 = its channel: one step of its slide, the pitch on its curve (the table of the curve,
; or Linear, Stepped, Chromatic, Scale-locked computed), the last one on the target, except with Custom
; (glideStep()). Clobbers d0-d6/a0-a1.
sl_step:
        subq.w  #1,O_GLIDE(a4)
        move.l  O_GDQ(a4),d0
        add.l   d0,O_GQ(a4)
        move.l  O_P1(a4),d4             ; the target
        move.l  d4,d5
        sub.l   O_P0(a4),d5             ; the interval, -32767 to 32767
        cmp.l   #32767,d5
        ble.s   gs_n1
        move.l  #32767,d5
gs_n1:
        cmp.l   #-32767,d5
        bge.s   gs_n2
        move.l  #-32767,d5
gs_n2:
        move.w  O_CURVE(a4),d6
        tst.w   O_GLIDE(a4)
        bne.s   gs_mid
        cmp.w   #12,d6
        bne     gs_p                    ; the last step: on the target
        move.l  V_SLDB(a6),a0           ; Custom: its last point
        moveq   #0,d0
        move.w  24(a0),d0
        lea     (a5,d0.l),a0
        move.w  1024(a0),d1
        bra.s   gs_tab
gs_mid:
        cmp.w   #4,d6
        beq.s   gs_st
        cmp.w   #13,d6
        beq     gs_pd
        move.l  V_SLDB(a6),a0
        move.w  d6,d0
        add.w   d0,d0
        moveq   #0,d1
        move.w  (a0,d0.w),d1
        beq.s   gs_lin
        lea     (a5,d1.l),a0            ; the table: between its points i and i + 1
        moveq   #0,d2
        move.w  O_GQ(a4),d2
        move.w  d2,d3
        lsr.w   #7,d2
        add.w   d2,d2
        and.w   #127,d3
        move.w  (a0,d2.w),d1
        move.w  2(a0,d2.w),d0
        sub.w   d1,d0
        muls    d3,d0
        asr.l   #7,d0
        add.w   d0,d1
gs_tab:
        muls    d5,d1                   ; the interval x the profile (1/16384), rounded
        add.l   #8192,d1
        asr.l   #8,d1
        asr.l   #6,d1
        move.l  O_P0(a4),d4
        add.l   d1,d4
        bra.s   gs_q
gs_st:
        move.w  O_GLN(a4),d1            ; Stepped: six plateaus, (steps done x 6 / steps) / 5
        move.w  d1,d0
        sub.w   O_GLIDE(a4),d0
        mulu    #6,d0
        divu    d1,d0
        cmp.w   #5,d0
        bls.s   gs_s1
        moveq   #5,d0
gs_s1:
        add.w   d0,d0
        move.w  gs_k5(pc,d0.w),d1
        bra.s   gs_tab
gs_k5:
        dc.w    0,3277,6554,9830,13107,16384
gs_lin:
        move.w  O_GQ(a4),d0             ; Linear: the interval x t, rounded
        move.l  d5,d1
        bpl.s   gs_l1
        neg.l   d1
        mulu    d0,d1
        neg.l   d1
        bra.s   gs_l2
gs_l1:
        mulu    d0,d1
gs_l2:
        add.l   #$8000,d1
        swap    d1
        ext.l   d1
        move.l  O_P0(a4),d4
        add.l   d1,d4
gs_q:
        cmp.w   #7,d6                   ; Chromatic: the nearest note; Scale-locked: then the nearest degree
        blo.s   gs_p
        cmp.w   #8,d6
        bhi.s   gs_p
        add.l   #128,d4
        asr.l   #8,d4
        cmp.w   #8,d6
        bne.s   gs_q2
        move.l  d4,d0
        bpl.s   gs_q0
        moveq   #0,d0
gs_q0:
        cmp.l   #127,d0
        ble.s   gs_q1
        moveq   #127,d0
gs_q1:
        move.l  V_SLDB(a6),a0
        move.b  28(a0,d0.w),d0
        ext.w   d0
        ext.l   d0
        add.l   d0,d4
gs_q2:
        lsl.l   #8,d4
gs_p:
        move.l  d4,O_PCUR(a4)
        move.l  d4,d0
        bsr     period
        move.w  d0,O_TP(a4)
        tst.b   O_GEN(a4)
        beq.s   gs_t
        moveq   #0,d3
        move.l  d3,O_TMS(a4)
        bsr     timerset
gs_t:
        tst.w   O_GLIDE(a4)
        beq.s   gs_e
        addq.w  #1,O_GLACC(a4)          ; the next step a tick later
        bra     rp_touch
gs_e:
        clr.l   O_GLCAR(a4)
        bra     rp_touch
; Period: the tone period linear from the start's P0 to the target's P1, P0 + (P1 - P0) x t (16.16), back
; to a pitch, the start's moved by log2(P0 / P) x 3072 (periodSlide()).
gs_pd:
        move.l  O_P1(a4),d0
        bsr.s   gs_p16
        move.l  d0,d5                   ; P1 (12.4)
        move.l  O_P0(a4),d0
        bsr.s   gs_p16
        move.l  d0,d4                   ; P0 (12.4)
        swap    d0
        bsr.s   gs_log
        move.l  d1,d6                   ; log2(P0 x 65536)
        move.l  d4,d0
        sub.l   d4,d5                   ; P1 - P0
        swap    d0
        move.w  O_GQ(a4),d2             ; t
        tst.l   d5
        bpl.s   gs_pd1
        neg.l   d5
        mulu    d2,d5
        sub.l   d5,d0
        bra.s   gs_pd2
gs_pd1:
        mulu    d2,d5
        add.l   d5,d0
gs_pd2:
        bsr.s   gs_log
        sub.l   d1,d6                   ; log2(P0 / P), in 1/16384 octave
        move.l  d6,d1
        add.l   d6,d6
        add.l   d1,d6
        addq.l  #8,d6
        asr.l   #4,d6                   ; x 3 / 16: in 1/256 semitone, rounded
        move.l  O_P0(a4),d4
        add.l   d6,d4
        bra     gs_p
; gs_p16: d0.l = pitch -> d0.l = its tone period in 12.4, unrounded: the 12.4 period of its semitone times
; 2^(-f/3072) (period16()). Clobbers d1/a0.
gs_p16:
        move.w  d0,d1
        asr.l   #8,d0                   ; n
        bpl.s   gp_1
        moveq   #0,d0
        moveq   #0,d1
gp_1:
        cmp.w   #127,d0
        bls.s   gp_2
        moveq   #127,d0
        moveq   #0,d1
gp_2:
        add.w   d0,d0
        move.l  V_BASE(a6),a0
        move.w  (a0,d0.w),d0
        and.l   #$ffff,d0
        and.w   #255,d1                 ; f
        beq.s   gp_x
        add.w   d1,d1
        move.l  V_FACT(a6),a0
        mulu    24(a0,d1.w),d0
        add.l   #$8000,d0
        clr.w   d0
        swap    d0
gp_x:
        rts
; gs_log: d0.l > 0 -> d1.l = log2(d0) in 1/16384 octave: the place of its top bit, then the 16 bits below it in the
; module's table of log2(1 + i / 512), interpolated (log2Of()). Clobbers d0/d2-d3/a0.
gs_log:
        moveq   #31,d1
        tst.l   d0
        bmi.s   gl_l2
gl_l1:
        subq.w  #1,d1
        add.l   d0,d0
        bpl.s   gl_l1
gl_l2:
        swap    d1                      ; the place, x 65536 / 4: x 16384
        clr.w   d1
        lsr.l   #2,d1
        add.l   d0,d0                   ; the 16 bits below the top one
        swap    d0
        move.w  d0,d3
        lsr.w   #7,d0
        add.w   d0,d0
        and.w   #127,d3
        move.l  V_SLDB(a6),a0
        moveq   #0,d2
        move.w  26(a0),d2
        lea     (a5,d2.l),a0
        move.w  (a0,d0.w),d2
        move.w  2(a0,d0.w),d0
        sub.w   d2,d0
        muls    d3,d0
        asr.l   #7,d0
        add.w   d0,d2
        ext.l   d2
        add.l   d2,d1
        rts
        endc

        ifne    ECHO+ARP
; ---------------------------------------------------------------------------------------------- Echo 
; ldiv: d0.l / d1.l (not 0) -> d0.l, rounded down. Clobbers d1-d3. (with ARP too, for the Song's tempo.)
ldiv:
        moveq   #0,d2                   ; the remainder
        moveq   #31,d3
ldv_l:
        add.l   d0,d0
        addx.l  d2,d2
        cmp.l   d1,d2
        blo.s   ldv_n
        sub.l   d1,d2
        addq.l  #1,d0
ldv_n:
        dbra    d3,ldv_l
        rts
        endc
        ifne    ECHO

; echorel: a4 = a voice, d0.l = a time (16.16 ticks): its note ends then, its repeats will be released as far from
; theirs (echoRelease()).
echorel:
        tst.w   O_ECID(a4)
        beq.s   er_x
        tst.b   O_ECHO(a4)
        bne.s   er_x
        movem.l d0-d2/a0,-(sp)
        move.w  O_ECID(a4),d1
        clr.w   O_ECID(a4)
        lea     V_ESLOTS(a6),a0
        moveq   #ESLOTS-1,d2
er_l:
        cmp.w   E_ID(a0),d1
        bne.s   er_n
        tst.b   E_ENDED(a0)
        bne.s   er_n
        st      E_ENDED(a0)
        cmp.l   E_START(a0),d0
        bge.s   er_1
        move.l  E_START(a0),d0
er_1:
        add.l   E_PER(a0),d0            ; its first release
        move.l  d0,E_NXOFF(a0)
        bsr.s   eslot
        bsr.s   echocand
        bra.s   er_y
er_n:
        lea     E_SIZE(a0),a0
        dbra    d2,er_l
er_y:
        movem.l (sp)+,d0-d2/a0
er_x:
        rts

; eslot: a0 = a slot: E_NXT, the earliest of its attack and release to come (E_KIND 1: none, 0). Clobbers d1.
eslot:
        move.l  #$7fffffff,E_NXT(a0)
        move.b  #1,E_KIND(a0)
        move.w  E_ON(a0),d1
        cmp.w   E_REPS(a0),d1
        bhi.s   esl_r
        move.l  E_NXON(a0),E_NXT(a0)
        clr.b   E_KIND(a0)
esl_r:
        tst.b   E_ENDED(a0)
        beq.s   esl_x
        move.w  E_OFF(a0),d1
        cmp.w   E_ON(a0),d1
        bhs.s   esl_x
        clr.b   E_KIND(a0)
        move.l  E_NXOFF(a0),d1
        cmp.l   E_NXT(a0),d1
        bge.s   esl_x
        move.l  d1,E_NXT(a0)
esl_x:
        rts

; ekind: a0 = a slot, d1.l = a time: V_EON, its attack if that comes by then, otherwise its release.
ekind:
        move.l  d2,-(sp)
        sf      V_EON(a6)
        move.w  E_ON(a0),d2
        cmp.w   E_REPS(a0),d2
        bhi.s   ek_x
        cmp.l   E_NXON(a0),d1
        blt.s   ek_x
        st      V_EON(a6)
ek_x:
        move.l  (sp)+,d2
        rts

; echocand: a0 = a slot whose events came earlier (eslot done): the next event of the echo again, without going
; through the slots where the order of echonext stays.
echocand:
        cmp.l   V_ESLOT(a6),a0
        beq     echonext
        move.l  E_NXT(a0),d0
        moveq   #ETIE,d1
        add.l   d0,d1
        cmp.l   V_ENEXT(a6),d1
        blt.s   ec_take                 ; before all the others
        sub.l   #2*ETIE,d1
        cmp.l   V_ENEXT(a6),d1
        bgt.s   ec_x                    ; after the next one and its sample
        bra     echonext
ec_take:
        move.l  d0,V_ENEXT(a6)
        move.l  a0,V_ESLOT(a6)
        bsr.s   ekind
        cmp.l   V_NEXT(a6),d0
        bge.s   ec_x
        move.l  d0,V_NEXT(a6)
ec_x:
        rts

; echonext: the next event of the echo (echoNext()): V_ENEXT the earliest time ($7FFFFFFF: none); V_ESLOT the
; first slot with an event by ETIE after it, the engine's sample (0: none), V_EON its attack; V_NEXT no later.
echonext:
        movem.l d0-d2/a0-a1,-(sp)
        move.l  #$7fffffff,d0
        lea     V_ESLOTS(a6),a0
        move.w  V_ECNT(a6),d2           ; the slots taken, no further
        bra.s   en_e
en_s:
        lea     E_SIZE(a0),a0
en_l:
        tst.w   E_ID(a0)
        beq.s   en_s
        cmp.l   E_NXT(a0),d0
        ble.s   en_n
        move.l  E_NXT(a0),d0
en_n:
        lea     E_SIZE(a0),a0
en_e:
        dbra    d2,en_l
        sub.l   a1,a1
        cmp.l   #$7fffffff,d0
        beq.s   en_z
        moveq   #ETIE,d1
        add.l   d0,d1
        lea     V_ESLOTS(a6),a1
        bra.s   en_2
en_t:
        lea     E_SIZE(a1),a1
en_2:
        tst.w   E_ID(a1)
        beq.s   en_t
        cmp.l   E_NXT(a1),d1
        blt.s   en_t
        move.l  a1,a0
        bsr     ekind
en_z:
        move.l  d0,V_ENEXT(a6)
        move.l  a1,V_ESLOT(a6)
        cmp.l   V_NEXT(a6),d0
        bge.s   en_x
        move.l  d0,V_NEXT(a6)
en_x:
        movem.l (sp)+,d0-d2/a0-a1
        rts

; echoatk: d7 = track, a2 = its fields, a3 = its lane, a4 = its voice, attacked: a sound with the echo schedules
; the repeats of the note, one period of the tempo of now apart; all the slots taken, the oldest note gives up its
; repeats (those playing are released) (echoAttack()). Clobbers d0-d4/a0-a1.
echoatk:
ea_go:
        sf      V_ESTEAL(a6)
        lea     V_ESLOTS(a6),a1         ; a free slot
        moveq   #ESLOTS-1,d2
ea_f:
        tst.w   E_ID(a1)
        beq.s   ea_ok
        lea     E_SIZE(a1),a1
        dbra    d2,ea_f
        lea     V_ESLOTS(a6),a1         ; otherwise the oldest note's, the first of them
        lea     E_SIZE(a1),a0
        moveq   #ESLOTS-2,d2
ea_o:
        move.l  E_START(a0),d0
        cmp.l   E_START(a1),d0
        bge.s   ea_o1
        move.l  a0,a1
ea_o1:
        lea     E_SIZE(a0),a0
        dbra    d2,ea_o
        move.w  E_OFF(a1),d4
ea_c:
        cmp.w   E_ON(a1),d4
        bhs.s   ea_st
        move.w  d4,d0
        move.l  V_STEPACC(a6),d1
        bsr     echostop
        addq.w  #1,d4
        bra.s   ea_c
ea_st:
        st      V_ESTEAL(a6)            ; (its events gone: all searched again)
        subq.w  #1,V_ECNT(a6)           ; (taken again below)
ea_ok:
        addq.w  #1,V_ECNT(a6)
        move.l  O_SND(a4),a0
        addq.w  #1,V_ESER(a6)
        bne.s   ea_1
        addq.w  #1,V_ESER(a6)
ea_1:
        move.w  V_ESER(a6),d0
        move.w  d0,E_ID(a1)
        move.w  d0,O_ECID(a4)
        ifeq    VOLSUB
        move.w  d7,E_SRC(a1)
        endc
        ifne    VOLSUB
        move.w  L_ATT+2(a3),E_SRC(a1)   ; its table: the track's or the other Step volume's (vxx)
        endc
        move.l  a0,E_SND(a1)
        ifne    PTAB
        move.w  O_BANKN(a4),d0          ; (the high byte: the note's table of the bank)
        endc
        ifeq    PTAB
        moveq   #0,d0
        endc
        move.b  S_VOL(a0),d0
        move.w  d0,E_SV(a1)
        move.w  F_NOTE(a2),E_NOTE(a1)
        move.w  F_VOL(a2),E_VOL(a1)
        move.l  V_STEPACC(a6),d0
        move.l  d0,E_START(a1)
        move.w  V_CMDBPM(a6),d1         ; the period: beatK / the tempo of now
        bne.s   ea_4
        move.w  V_ENTRYBPM(a6),d1
        bne.s   ea_4
        move.w  V_ETEMPO(a6),d1
        bne.s   ea_4
        moveq   #1,d1
ea_4:
        move.l  S_ECBK(a0),d2
        cmp.w   V_ECBPM(a6),d1          ; the period of the echo attacked before, at the same tempo
        bne.s   ea_6
        cmp.l   V_ECBK(a6),d2
        bne.s   ea_6
        move.l  V_ECPER(a6),d4
        bra.s   ea_5
ea_6:
        move.w  d1,V_ECBPM(a6)
        move.l  d2,V_ECBK(a6)
        move.l  d2,d3
        clr.w   d3
        swap    d3
        divu    d1,d3
        move.w  d3,d4
        swap    d4
        move.w  d2,d3
        divu    d1,d3
        move.w  d3,d4
        tst.l   d4
        bne.s   ea_7
        moveq   #1,d4
ea_7:
        move.l  d4,V_ECPER(a6)
ea_5:
        move.l  d4,E_PER(a1)
        add.l   d4,d0
        move.l  d0,E_NXON(a1)
        moveq   #0,d0
        move.b  S_ECREP(a0),d0
        move.w  d0,E_REPS(a1)
        move.b  S_ECDROP(a0),d0
        move.w  d0,E_DROP(a1)
        move.l  #$00010001,E_ON(a1)     ; and E_OFF
        sf      E_ENDED(a1)
        moveq   #0,d0                   ; the channel of the repeats
        move.b  S_ECDST(a0),d0
        cmp.w   #3,d0
        blo.s   ea_2
        move.w  d7,d0
ea_2:
        move.w  d0,E_DST(a1)
        cmp.w   d7,d0                   ; another channel, a note without instrument: that track's own sound
        beq.s   ea_3
        cmp.l   L_OWN(a3),a0
        bne.s   ea_3
        mulu    #L_SIZE,d0
        lea     LANES(a6),a0
        move.l  L_OWN(a0,d0.l),E_SND(a1)
ea_3:
        move.l  a1,a0                   ; its first repeat
        bsr     eslot
        tst.b   V_ESTEAL(a6)
        bne     echonext
        bra     echocand

; echostop: a1 = a slot, d0.w = k, d1.l = a time: the release of its repeat k, on the voice that still plays it
; (echoStop()).
echostop:
        movem.l d0-d7/a0-a4,-(sp)
        move.w  d0,d4
        move.l  d1,d5
        neg.l   d5                      ; the age
        moveq   #0,d7
        lea     VOICES(a6),a4
es_l:
        tst.b   O_STATE(a4)
        beq.s   es_n
        tst.b   O_ECHO(a4)
        beq.s   es_n
        move.w  E_ID(a1),d0
        cmp.w   O_ECID(a4),d0
        bne.s   es_n
        cmp.b   O_ECREP(a4),d4
        bne.s   es_n
        move.l  d5,d0
        moveq   #32,d1
        bsr     release
        bsr     rp_touch
es_n:
        lea     V_SIZE(a4),a4
        addq.w  #1,d7
        cmp.w   #3,d7
        bne.s   es_l
        movem.l (sp)+,d0-d7/a0-a4
        rts

        ifne    PTAB
ch_ln:
        dc.w    LANES,LANES+L_SIZE,LANES+2*L_SIZE
        endc
; echoplay: a1 = a slot, d0.w = k, d5.l = the time: repeat k on the channel of its track, unless that plays a note
; of its own, k x drop steps lower: its sound attacked as by a lane without commands (echoPlay()). Clobbers
; d0-d7/a0-a4.
echoplay:
        move.w  d0,d4
        move.w  E_DST(a1),d7
        bsr     chvoice
        cmp.b   #ST_ON,O_STATE(a4)
        bne.s   ep_1
        tst.b   O_ECHO(a4)
        beq     ep_x
ep_1:
        move.l  d5,d0
        bsr     echorel
        move.w  d4,d0                   ; the volume table of drop j = k x drop (14 at most)
        mulu    E_DROP(a1),d0
        cmp.w   #14,d0
        bls.s   ep_2
        moveq   #14,d0
ep_2:
        move.l  V_ATTEN(a6),a0
        tst.w   d0
        beq.s   ep_3
        add.w   d0,d0
        move.l  V_EDIR(a6),a0
        moveq   #0,d1
        move.w  (a0,d0.w),d1
        lea     (a5,d1.l),a0
ep_3:
        move.w  E_SRC(a1),d0
        ifeq    VOLSUB
        lsl.w   #8,d0
        endc
        ifne    VOLSUB
        sub.w   V_ATTEN+2(a6),d0        ; (the table's offset from the track's first, -6 x 256 below with vxx)
        endc
        lea     (a0,d0.w),a0
        lea     V_ELANE(a6),a3
        move.l  a0,L_ATT(a3)
        move.l  E_SND(a1),a0
        move.l  a0,L_SNDP(a3)
        clr.l   L_VOLSP(a3)             ; and L_NOISESP
        clr.l   L_FINE(a3)              ; and L_SHAPE
        ifne    PTAB
        move.w  d7,d0
        add.w   d0,d0
        move.w  ch_ln(pc,d0.w),d0
        lea     (a6,d0.w),a2
        move.w  L_VIBOFF(a2),L_VIBOFF(a3)       ; and L_MODOFF: the channel's lane holds them
; Its note's table of the bank: the repeat takes it as a note of a lane that names it, held or not, and
; its channel's lane tells the frames.
        move.b  E_SV(a1),L_MODTAB(a3)
        beq.s   ep_b
        tst.b   L_MODOFF(a3)
        bmi.s   ep_b
        move.b  #2,L_MODOFF(a3)
        tst.b   L_MODOFF(a2)
        bne.s   ep_b
        addq.b  #1,L_MODOFF(a2)
ep_b:
        lea     V_EF(a6),a2
        move.w  E_NOTE(a1),F_NOTE(a2)
        moveq   #0,d0
        move.b  E_SV+1(a1),d0           ; VOL: the note's sound volume, whatever the sound played
        endc
        ifeq    PTAB
        move.w  d7,d0
        mulu    #L_SIZE,d0
        lea     LANES(a6),a2
        move.w  L_VIBOFF(a2,d0.w),L_VIBOFF(a3)  ; and L_MODOFF: the channel's lane holds them
        lea     V_EF(a6),a2
        move.w  E_NOTE(a1),F_NOTE(a2)
        move.w  E_SV(a1),d0             ; VOL: the note's sound volume, whatever the sound played
        endc
        moveq   #0,d1
        move.b  S_VOL(a0),d1
        sub.w   d1,d0
        lsl.w   #4,d0
        add.w   E_VOL(a1),d0
        move.w  d0,F_VOL(a2)
        move.l  V_STEPACC(a6),-(sp)
        move.l  d5,V_STEPACC(a6)        ; (the attack's late)
        move.l  a1,-(sp)
        move.w  d4,-(sp)
        moveq   #0,d5                   ; no field; its first frame not taken ahead
        moveq   #0,d6
        bsr     attack0
        move.w  (sp)+,d4
        move.l  (sp)+,a1
        move.l  (sp)+,V_STEPACC(a6)
        st      O_ECHO(a4)
        move.b  d4,O_ECREP(a4)
        move.w  E_ID(a1),O_ECID(a4)
ep_x:
        rts
        endc

        ifne    PTAB
; banklatch: a3 = a lane whose L_MODOFF is not 0, a4 = its voice, attacked (a2 = the fields of its step, d5 and d6
; as attack has them, d4 = 0): the voice takes the table of the bank the lane names (L_MODTAB; none for a drum, or
; a table the module does not hold) from its first step, or none when the lane names none (L_MODOFF 1: the voice
; before had one), and the lane's L_MODOFF follows; its VBL frames on (O_VBLON, but under M00: 1 when the table is
; the one of the note before). Then the voice after its first VBL frame, as attack does for a
; lane at rest (d4 = $FF): when the sound says so (bit 0 of its S_F0 without a table of the bank; bit 1 with one,
; whose first step then moves nothing: no pitch, no PER, no FIX), under the same conditions. Clobbers d0/a0-a1.
banklatch:
        move.l  O_BANKP(a4),d0
        bne.s   bl_s
        clr.b   V_BKOLD+4(a6)           ; no table before: its fields are 0 already
        bra.s   bl_c
bl_s:
        move.l  d0,V_BKOLD(a6)
        move.w  O_BANKN(a4),V_BKOLD+4(a6)       ; and O_BKCNT
        clr.l   O_BANKP(a4)
        clr.l   O_BANKL(a4)
        clr.w   O_BANKN(a4)             ; and O_BKCNT
bl_c:
        move.b  L_MODOFF(a3),d0
        bpl.s   bl_1
        rts                             ; M00: held
bl_1:
        st      O_VBLON(a4)
        move.l  O_SND(a4),a1
        subq.b  #1,d0
        bne.s   bl_2
        clr.b   L_MODOFF(a3)
        bra.s   bl_5
bl_2:
        moveq   #0,d0
        move.b  L_MODTAB(a3),d0
        beq.s   bl_5
        cmp.b   #GEN_DRUM,S_GEN(a1)
        beq.s   bl_5
        cmp.b   73(a5),d0               ; the tables of the module
        bhi.s   bl_5
        move.b  d0,O_BANKN(a4)
        add.w   d0,d0
        move.w  74-2(a5,d0.w),d0        ; its offset (0: no Mxx of the module names it)
        beq.s   bl_4
        lea     (a5,d0.l),a0
        move.l  a0,O_BANKP(a4)
        move.b  7(a0),O_BKCNT(a4)
        addq.b  #1,O_BANKF(a4)
        move.b  O_BANKN(a4),d0
        cmp.b   V_BKOLD+4(a6),d0
        bne.s   bl_3
        move.b  #1,O_VBLON(a4)          ; the table of the note before: the track arpeggio lets it go on (at_yp)
bl_3:
        btst    #1,S_F0(a1)
        beq.s   bl_9
        tst.l   2(a0)                   ; its first step: pitch and PER
        bne.s   bl_9
        btst    #0,6(a0)                ; FIX
        bne.s   bl_9
        bsr.s   bl_f
        beq.s   bl_9
        subq.b  #1,O_BKCNT(a4)          ; its first frame played
        bne.s   bl_9
        move.l  O_BANKP(a4),a0
        move.b  7(a0),O_BKCNT(a4)
        move.w  (a0),d0
        ext.l   d0
        add.l   a0,d0
        move.l  d0,O_BANKP(a4)
        bra.s   bl_9
bl_4:
        clr.b   O_BANKN(a4)
bl_5:
        btst    #0,S_F0(a1)             ; the sound's own table
        beq.s   bl_9
        bsr.s   bl_f
bl_9:
        rts
; The first frame ahead when the track has the vibrato on, the step no SRC row, and no other step plays in this
; tick: a1 = the sound; the voice from O_MIXCUR to O_TABP after that frame, d4 = $FF (Z clear), or nothing and Z
; set. Clobbers d0/a0-a1.
bl_f:
        tst.b   L_VIBOFF(a3)
        bne.s   bl_n
        cmp.l   #$10000,d6
        blo.s   bl_n
        btst    #FB_SRC,d5
        beq.s   bl_g
        tst.w   F_SRC(a2)
        bne.s   bl_n
bl_g:
        lea     S_IMGF(a1),a0
        lea     O_MIXCUR(a4),a1
        move.l  (a0)+,(a1)+
        move.l  (a0)+,(a1)+
        move.l  (a0)+,(a1)+
        move.l  (a0)+,(a1)+
        moveq   #0,d0
        move.w  (a0)+,d0
        add.l   a5,d0
        move.l  d0,(a1)+                ; the table
        moveq   #-1,d4                  ; (Z clear)
        rts
bl_n:
        moveq   #0,d0
        rts
; sp_mod: the Mxx of a step (a2 = its fields, a3 = its lane, a4 = its voice): M00 holds the tables, M01 leaves the
; notes to come their sound's own table, beyond it they take table xx - 1 of the bank; the note that sounds keeps
; the table of its attack. Clobbers d0.
sp_mod:
        move.w  F_MOD(a2),d0
        bne.s   sm_1
        st      L_MODOFF(a3)
        clr.b   L_MODTAB(a3)
        rts
sm_1:
        subq.b  #1,d0
        move.b  d0,L_MODTAB(a3)
        beq.s   sm_2
        move.b  #2,L_MODOFF(a3)
        rts
sm_2:
        move.b  O_BANKF(a4),L_MODOFF(a3)
        rts
; fr_mo: out of the frame's table body (frame), whose lane is not at rest. M00: no table. A voice with a
; table of the bank: its pitch, PER and FIX from the step of that table, the other rows from the step of its sound's
; table; both tables move on, each at its own rate. Otherwise (the lane names a table for its next note): the
; sound's table as ever.
fr_mo:
        bmi     fr_nt
        move.l  O_BANKP(a4),d0
        beq     fr_tb
        bset    #31,d6
        move.l  d0,a0
        move.w  2(a0),d3                ; pitch
        ext.l   d3
        move.w  4(a0),d4                ; PER
        move.b  6(a0),d5                ; not 0; bit 0: FIX
        subq.b  #1,O_BKCNT(a4)          ; the next step every rate frames
        bne.s   fr_m1
        move.b  7(a0),O_BKCNT(a4)
        move.w  (a0),d0
        ext.l   d0
        add.l   a0,d0
        move.l  d0,O_BANKP(a4)
fr_m1:
        move.l  O_TABP(a4),a0           ; the sound's step
        move.w  (a0)+,d0
        subq.b  #1,O_ORNCNT(a4)
        bne.s   fr_m2
        move.b  S_RATE(a2),O_ORNCNT(a4)
        ext.l   d0
        add.l   a0,d0
        subq.l  #2,d0
        move.l  d0,O_TABP(a4)
fr_m2:
        addq.l  #2,a0
        move.l  (a0)+,d0                ; ENV and EPR rows
        cmp.l   O_ESEMI(a4),d0
        beq.s   fr_m3
        move.l  d0,O_ESEMI(a4)
        st      V_EPD(a6)
fr_m3:
        move.b  (a0)+,d6
        tst.b   (a0)+
        smi     d0                      ; table noise
        cmp.b   O_ORNNOISE(a4),d0
        beq.s   fr_m4
        move.b  d0,O_ORNNOISE(a4)
        move.b  O_NOISEON(a4),d0        ; the sound's noise or the attack's is on: the table's changes nothing
        or.b    O_ATKNOISE(a4),d0
        bne.s   fr_m4
        lea     $100(a1),a1
fr_m4:
        btst    #6,d1
        beq     fr_ad
        addq.l  #2,a0
        bra     fr_t3n                  ; its NP and MIX rows
        endc

; attack: d7 = track, a2 = its fields, a3 = its lane, a4 = its voice (setupVoice() of a Chip Voice); with the echo,
; the note before ends there and the repeats of this one are scheduled (attack1: without them, a hit of RTG).
attack:
        ifne    ECHO
        tst.w   O_ECID(a4)
        beq.s   atk_e0
        move.l  V_STEPACC(a6),d0
        bsr     echorel
atk_e0:
        bsr.s   attack0
        move.l  O_SND(a4),a0
        tst.b   S_ECREP(a0)
        bne     echoatk
        rts
attack1:
        tst.w   O_ECID(a4)
        beq.s   attack0
        move.l  V_STEPACC(a6),d0
        bsr     echorel
attack0:
        endc
        move.l  L_SNDP(a3),a0           ; the sound
        moveq   #0,d1
        move.b  S_VOL(a0),d1
        lsl.w   #4,d1
        add.w   F_VOL(a2),d1
        move.l  L_ATT(a3),a1
        move.b  (a1,d1.w),d1            ; the 4-bit volume
        move.w  F_NOTE(a2),d0
        move.w  S_DET(a0),d2
        or.w    L_FINE(a3),d2
        bne.w   at_pitch
        add.w   d0,d0
        move.l  V_PER(a6),a1
        move.w  (a1,d0.w),d0            ; the note's own period
at_tp:
        ifne    SLD
        move.w  F_NOTE(a2),d2           ; the pitch of now and of the target: the note's 
        ext.l   d2
        lsl.l   #8,d2
        move.w  S_DET(a0),d4            ; (the detune and the fine tune: a word together)
        add.w   L_FINE(a3),d4
        ext.l   d4
        add.l   d4,d2
        move.l  d2,O_PCUR(a4)
        move.l  d2,O_P1(a4)
        moveq   #0,d4
        move.l  d4,O_GLIDE(a4)          ; and O_SLCOV
        move.l  d4,O_GLCAR(a4)
        endc
; The voice, field after field (O_STATE to O_AGE).
        move.l  a4,a1
        move.b  #ST_ON,(a1)+
        move.b  (a0),(a1)+              ; flags
        move.l  a0,(a1)+
        move.w  F_NOTE(a2),(a1)+
        move.w  L_FINE(a3),(a1)+
        move.w  d0,(a1)+                ; tone period
        clr.w   (a1)+
        ifne    VOLSUB
        moveq   #15,d2                  ; the steps VOL takes off, in the high nibble 
        and.b   d1,d2
        lsr.b   #4,d1
        move.b  d1,O_VSUB(a4)
        move.b  d2,(a1)+
        sub.b   d1,d2
        bcc.s   at_vs
        moveq   #0,d2
at_vs:
        move.b  d2,(a1)+
        endc
        ifeq    VOLSUB
        move.b  d1,(a1)+
        move.b  d1,(a1)+
        endc
        lea     S_IMAGE(a0),a0
        move.l  (a0)+,(a1)+             ; tone, noise, envelope volume, and the sound's own; noise periods;
        move.l  (a0)+,(a1)+             ; overrides, table and attack noise; envelope period, shape, VBL frames
        move.l  (a0)+,(a1)+
        move.l  (a0)+,(a1)+
; The voice after its first VBL frame, when that frame is the sound's own: its track has the table and the vibrato
; on, the step no SRC row, and no other step plays in this tick.
        moveq   #0,d4
        btst    #0,S_F0-S_IMGB(a0)
        beq.s   at_b
        tst.w   L_VIBOFF(a3)            ; and L_MODOFF
        bne.s   at_b
        cmp.l   #$10000,d6
        blo.s   at_b
        btst    #FB_SRC,d5
        beq.s   at_bf
        tst.w   F_SRC(a2)
        bne.s   at_b
at_bf:
        lea     S_IMGF-S_IMGB(a0),a0
        st      d4
at_b:
        move.l  (a0)+,(a1)+             ; rows in force, counts; frame, vibrato phase; ENV and EPR rows; ADSR
        move.l  (a0)+,(a1)+
        move.l  (a0)+,(a1)+
        move.l  (a0)+,(a1)+
        moveq   #0,d0
        move.w  (a0)+,d0
        add.l   a5,d0
        move.l  d0,(a1)+                ; the table
        moveq   #0,d0
        move.l  d0,(a1)+                ; slides
        move.l  #$ff0000ff,(a1)+        ; restart, for the envelope and for the noise
        move.l  V_STEPACC(a6),d1
        neg.l   d1
        move.w  d1,(a1)+                ; late
        move.w  d0,(a1)+
        move.l  d0,(a1)+
        addq.l  #1,V_STAMP(a6)
        move.l  V_STAMP(a6),(a1)+       ; age
        move.w  d0,(a1)+                ; O_PEND, O_F0
        move.b  d0,(a1)                 ; O_GEN
        move.l  O_SND(a4),a0
        ifne    CHIPVIB
        move.b  L_VIBST(a3),O_CHIPIX(a4)        ; its chip vibrato from the step of the track's Vxx (a
        beq.s   at_cv0                          ; repeat of the echo, whose lane has none: from the first)
        subq.b  #1,O_CHIPIX(a4)
at_cv0:
; A cycle on Free run: the step it is on at this tick, (V_TICK - L_VIBORG) modulo its steps (32 at most:
; two divisions of a word; the lane of the echo's repeats keeps the origin 0).
        move.w  S_CHIP(a0),d0
        beq.s   at_cv
        btst    #1,1(a5,d0.l)
        beq.s   at_cv1
        movem.l d1-d2,-(sp)
        moveq   #0,d2
        move.b  (a5,d0.l),d2
        move.l  V_TICK(a6),d1
        sub.l   L_VIBORG(a3),d1
        moveq   #0,d0
        swap    d1
        move.w  d1,d0
        divu    d2,d0                   ; the high word first: its remainder above the low one
        swap    d1
        move.w  d1,d0
        divu    d2,d0
        swap    d0
        move.b  d0,O_CHIPIX(a4)
        movem.l (sp)+,d1-d2
at_cv1:
        moveq   #0,d0
at_cv:
        endc
        ifne    ECHO
        move.l  d0,O_ECHO(a4)           ; no repeat, no echo yet (and O_ECREP, O_ECID)
        endc
        ifne    LFO
        move.l  d0,O_LFOP(a4)           ; its LFO from the start (startLfo())
        move.w  d0,O_LFON(a4)
        move.w  S_LFO(a0),d0
        beq.s   at_l0
        lea     (a5,d0.l),a1
        btst    #2,(a1)+
        sne     O_LFOM(a4)
        addq.l  #1,a1
        move.w  (a1)+,O_LFOC(a4)
        move.l  a1,O_LFOP(a4)
at_l0:
        endc
        tst.b   S_GEN(a0)
        bne     at_tm
at_tmx:
        tst.b   O_ENVVOL(a4)
        beq.s   at_e1
        tst.b   V_BUZ(a6)               ; a Sync Buzzer may live, which comes first: the owner to find
        bne.s   at_e0
        move.w  d7,V_EOWN(a6)           ; the most recent voice at envelope volume: the envelope's owner
        st      V_EOK(a6)
        bra.s   at_e2
at_e0:
        sf      V_EOK(a6)
        bra.s   at_e2
at_e1:
        cmp.w   V_EOWN(a6),d7           ; the owner replaced: another one to find
        bne.s   at_e2
        sf      V_EOK(a6)
at_e2:
        move.w  L_SHAPE(a3),d0
        beq.s   at_1
        move.b  d0,O_SHAPE(a4)
at_1:
; VBL frames when anything modulates the voice: the sound's own reasons are in its image.
        btst    #3,O_FLAGS(a4)
        beq.s   at_2
        tst.b   L_MODOFF(a3)
        beq.s   at_3
        ifne    PTAB
; The lane is not at rest: the voice takes the table its lane names, or none; M00 holds it with the sound's.
        bsr     banklatch
        tst.b   L_MODOFF(a3)
        bpl.s   at_4
        endc
at_2:
        move.w  L_VOLSP(a3),d0
        or.w    L_NOISESP(a3),d0
        beq.s   at_4
at_3:
        st      O_VBLON(a4)
at_4:
        st      V_EPD(a6)
        tst.b   d4
        beq     applychip
; The noise and the envelope see the voice as it is before its first frame, as in the model; then what that frame
; leaves: the table noise, the noise period, the volume and the period.
        bsr     applychip
        move.l  O_SND(a4),a0
        lea     S_F0(a0),a0
        move.b  (a0)+,O_F0(a4)
        move.b  (a0)+,d1                ; period mode
        move.b  (a0)+,O_ORNNOISE(a4)
        move.b  (a0)+,O_NP(a4)
        moveq   #0,d2
        move.b  O_VOLBASE(a4),d2
        ifeq    VOLSUB
        move.b  S_F0VOL-S_F0-4(a0,d2.w),O_VOL4(a4)
        endc
        ifne    VOLSUB
        move.b  S_F0VOL-S_F0-4(a0,d2.w),d2
        sub.b   O_VSUB(a4),d2
        bcs.s   at_f0z
at_f0s:
        move.b  d2,O_VOL4(a4)
        endc
        tst.b   d1
        beq.s   at_fx
        move.w  (a0)+,d0                ; the pitch's move (C1), or the period itself
        subq.b  #1,d1
        bne.s   at_f2
        addq.l  #2,a0                   ; (a word unused)
        tst.w   d0
        bne.s   at_fq
        move.w  O_TP(a4),d0             ; no move: the note's own period
        bra.s   at_f1
at_fq:
        move.l  a0,-(sp)                ; the period of the note's pitch moved, read in the table (period)
        ext.l   d0
        ifne    SLD
        add.l   O_PCUR(a4),d0
        endc
        ifeq    SLD
        move.w  O_NOTE(a4),d1
        ext.l   d1
        lsl.l   #8,d1
        add.l   d1,d0
        move.l  O_SND(a4),a0
        move.w  S_DET(a0),d1
        ext.l   d1
        add.l   d1,d0
        move.w  O_FINE(a4),d1
        ext.l   d1
        add.l   d1,d0
        endc
        bsr     period
        move.l  (sp)+,a0
at_f1:
        move.w  (a0)+,d1                ; PER row
        beq.s   at_f2
        add.w   d1,d0
        bgt.s   at_f3
        moveq   #1,d0
at_f3:
        cmp.w   #4095,d0
        ble.s   at_f2
        move.w  #4095,d0
at_f2:
        cmp.w   O_TP(a4),d0
        bne.s   at_f4
        moveq   #0,d0
at_f4:
        move.w  d0,O_TPEFF(a4)
at_fx:
        rts
        ifne    VOLSUB
at_f0z:
        moveq   #0,d2                   ; (below 0)
        bra.s   at_f0s
        endc
; A sound with a timer, on a channel that may use its own: the timer of the note, to start at the end of the tick.
at_tm:
        tst.b   O_TALLOW(a4)
        beq     at_tmx
        move.b  S_GEN(a0),O_GEN(a4)
        st      O_FXST(a4)
        st      V_TMR(a6)
        cmp.b   #GEN_BUZ,O_GEN(a4)
        bhi.s   at_tmf
        bne.s   at_tm1
        st      V_BUZ(a6)               ; the owner of the envelope is to find while a Sync Buzzer may live
        moveq   #0,d0
        move.w  S_ENVT(a0),d0           ; a tuned Sync Buzzer: the envelope period of its note
        beq.s   at_tm1
        add.w   O_NOTE(a4),d0
        add.w   O_NOTE(a4),d0
        move.w  (a5,d0.l),O_ENVPER(a4)
at_tm1:
        moveq   #0,d3
        move.l  d3,O_TMS(a4)
        bsr     timerset
        bra     at_tmx
; An FM Voice: the tone registers are its interrupt's from here on. O_TTYPE says so until the timer starts ($80:
; no timer runs), for the end of the tick to give them back if the voice is over by then.
at_tmf:
        bset    #7,O_RTONE(a4)
        clr.w   O_FMTP(a4)
        cmp.b   #GEN_FM,O_TTYPE(a4)
        beq.s   at_tm1
        move.l  a0,-(sp)
        bsr     timeroff
        move.l  (sp)+,a0
        move.b  #$80,O_TTYPE(a4)
        bra.s   at_tm1
at_pitch:
        ext.l   d0                      ; a detune or a fine tune: the period computed
        lsl.l   #8,d0
        move.w  S_DET(a0),d2
        ext.l   d2
        add.l   d2,d0
        move.w  L_FINE(a3),d2
        ext.l   d2
        add.l   d2,d0
        cmp.l   L_PKEY(a3),d0           ; the pitch that prepare saw, or the same as the track's last one
        bne.s   at_pc
        move.w  L_PVAL(a3),d0
        bra.w   at_tp
at_pc:
        move.l  d0,L_PKEY(a3)
        move.l  a0,-(sp)
        move.w  d1,-(sp)
        bsr     period
        move.w  (sp)+,d1
        move.l  (sp)+,a0
        move.w  d0,L_PVAL(a3)
        bra.w   at_tp

; applymix: d0.w = SRC (0: nothing), a4 = voice, d7 = channel (applyMix()).
applymix:
        tst.w   d0
        beq.s   am_x
        moveq   #0,d1
        cmp.w   #8,d0
        beq.s   am_1
        move.w  d0,d1
        cmp.w   #4,d0
        blo.s   am_1
        subq.w  #4,d1
am_1:
        btst    #0,d1
        sne     O_TONEON(a4)
        btst    #1,d1
        sne     O_NOISEON(a4)
        move.b  O_BENV(a4),d1
        cmp.w   #4,d0
        blo.s   am_2
        cmp.w   #8,d0
        beq.s   am_2
        st      d1
am_2:
        st      O_MIXCUR(a4)            ; the frame sets its MIX row again
        tst.b   O_GEN(a4)               ; a Sync Buzzer always has the envelope volume (a SID)
        beq.s   am_3
        cmp.b   #GEN_FM,O_GEN(a4)
        beq.s   am_3
        cmp.b   #GEN_SID,O_GEN(a4)
        beq.s   am_3
        st      d1
; d1.b = the envelope volume of the voice from now on, its tone and its noise set: the envelope owner to compute
; again when the voice comes to the envelope, or leaves it as its owner.
am_3:
        cmp.b   O_ENVVOL(a4),d1
        beq     applychip
        move.b  d1,O_ENVVOL(a4)
        bne.s   am_4
        cmp.w   V_EOWN(a6),d7
        bne     applychip
am_4:
        sf      V_EOK(a6)
        bra     applychip
am_x:
        rts

; frame: d7 = channel, a3 = its lane, a4 = its voice (vblEvent()). Returns in d0 what it changed: 0 (and Z) nothing
; that the chip plays, less than $100 the tone (bit 0) or the volume ($40), $100 or more the noise or the mixer
; too, $1000 or more the envelope volume too. Clobbers d0-d6/a0-a2.
frame:
        sub.l   a1,a1
        move.l  O_SND(a4),a2
        tst.w   O_FRAME(a4)
        beq.s   fr_1
        ifne    ECHO
        tst.b   O_ECHO(a4)              ; (a repeat: not the lane's)
        bne.s   fr_1
        endc
        move.l  L_VOLSP(a3),d0          ; and L_NOISESP: slideFrame()
        beq.s   fr_1
        swap    d0
        tst.w   d0
        beq.s   fr_s1
        add.w   O_SLVOL(a4),d0
        moveq   #60,d1
        cmp.w   d1,d0
        ble.s   fr_s0
        move.w  d1,d0
fr_s0:
        neg.w   d1
        cmp.w   d1,d0
        bge.s   fr_s00
        move.w  d1,d0
fr_s00:
        move.w  d0,O_SLVOL(a4)
fr_s1:
        swap    d0
        tst.w   d0
        beq.s   fr_1
        add.w   O_SLNOISE(a4),d0
        moveq   #124,d1
        cmp.w   d1,d0
        ble.s   fr_s2
        move.w  d1,d0
fr_s2:
        neg.w   d1
        cmp.w   d1,d0
        bge.s   fr_s3
        move.w  d1,d0
fr_s3:
        cmp.w   O_SLNOISE(a4),d0
        beq.s   fr_1
        move.w  d0,O_SLNOISE(a4)
        cmp.w   C_NOWNER(a6),d7         ; R6 follows the owner of the noise alone
        bne.s   fr_1
        lea     $100(a1),a1
fr_1:
        moveq   #0,d3                   ; pitch (1/256 semitone)
        moveq   #0,d4                   ; PER row
        moveq   #0,d5                   ; the step's flags: not 0 when the table plays, bit 0 FIX
        moveq   #15,d6                  ; table volume; bit 31: the table or the ADSR scales the volume
        move.b  O_FLAGS(a4),d1          ; read once, kept in d1 up to fr_ad (A7)
        btst    #3,d1
        beq     fr_nt
        tst.b   L_MODOFF(a3)
        ifne    PTAB
        bne     fr_mo
fr_tb:
        endc
        ifeq    PTAB
        bne     fr_nt
        endc
        bset    #31,d6
        move.l  O_TABP(a4),a0
        move.w  (a0)+,d0
        subq.b  #1,O_ORNCNT(a4)         ; the next step every rate frames
        bne.s   fr_t1
        move.b  S_RATE(a2),O_ORNCNT(a4)
        ext.l   d0
        add.l   a0,d0
        subq.l  #2,d0
        move.l  d0,O_TABP(a4)
fr_t1:
        move.w  (a0)+,d3
        ext.l   d3
        move.l  (a0)+,d0                ; ENV and EPR rows
        cmp.l   O_ESEMI(a4),d0
        beq.s   fr_t2
        move.l  d0,O_ESEMI(a4)
        st      V_EPD(a6)
fr_t2:
        move.b  (a0)+,d6
        move.b  (a0)+,d5
        smi     d0                      ; table noise
        cmp.b   O_ORNNOISE(a4),d0
        beq.s   fr_t3
        move.b  d0,O_ORNNOISE(a4)
        move.b  O_NOISEON(a4),d0        ; the sound's noise or the attack's is on: the table's changes nothing
        or.b    O_ATKNOISE(a4),d0
        bne.s   fr_t3
        lea     $100(a1),a1
fr_t3:
        btst    #6,d1
        beq.s   fr_ad
        move.w  (a0)+,d4
        ifne    PTAB
fr_t3n:
        endc
        move.b  (a0)+,d0                ; NP row: the row's period, or the sound's again
        cmp.b   O_NPCUR(a4),d0
        beq.s   fr_t5
        move.b  d0,O_NPCUR(a4)
        bne.s   fr_t4
        move.b  O_BNP(a4),d0
fr_t4:
        move.b  d0,O_NP(a4)
        cmp.w   C_NOWNER(a6),d7
        bne.s   fr_t5
        lea     $100(a1),a1
fr_t5:
        move.b  (a0)+,d0                ; MIX row
        cmp.b   O_MIXCUR(a4),d0
        beq.s   fr_ad
        bsr     framemix
        bra.s   fr_ad
fr_nt:
        tst.l   O_ESEMI(a4)             ; no table: no ENV nor EPR row
        beq.s   fr_ad
        clr.l   O_ESEMI(a4)
        st      V_EPD(a6)
fr_ad:
; Chip ADSR: the level of the frame in d2.
        btst    #5,d1
        beq.s   fr_vol
        bset    #31,d6
        tst.b   O_FROZEN(a4)
        beq.s   fr_a1
        bpl     fr_fz
        move.w  O_ADSR(a4),d2
        bra.s   fr_v0
fr_a1:
        cmp.b   #ST_REL,O_STATE(a4)
        beq     fr_rel
fr_a2:
        moveq   #0,d0
        move.w  S_ADSR(a2),d0
        lea     (a5,d0.l),a0
        move.w  (a0)+,d0
        subq.w  #1,d0
        move.w  O_FRAME(a4),d1
        cmp.w   d0,d1
        bls.s   fr_a3
        move.w  d0,d1
fr_a3:
        add.w   d1,d1
        move.w  (a0,d1.w),d2
fr_a9:
        move.w  d2,O_ADSR(a4)
; The volume of the frame, unless the envelope has the volume of the voice: O_VOL4 is not played then, and a voice
; that leaves the envelope volume has its frame, in the same tick, before its volume goes to the chip.
fr_v0:
        tst.b   O_ENVVOL(a4)
        bne     fr_v4
; volBase x table volume / 15 x level / 32768, rounded: the factor from volvtab, then one multiplication.
        moveq   #0,d0
        move.b  O_VOLBASE(a4),d0
        lsl.w   #4,d0
        add.w   d6,d0
        add.w   d0,d0
        lea     volvtab(pc),a0
        move.w  (a0,d0.w),d0            ; volBase x table volume x 4096 / 15
        mulu    d2,d0                   ; x level
        add.l   #$4000000,d0
        rol.l   #5,d0                   ; >> 27
        and.w   #15,d0
        bra.s   fr_v1
        ifne    VOLSUB
fr_vz:
        moveq   #0,d0                   ; (below 0)
        bra.s   fr_vs
        endc
fr_vol:
        tst.b   O_ENVVOL(a4)
        bne     fr_v4
        moveq   #0,d0
        move.b  O_VOLBASE(a4),d0
        tst.l   d6
        bpl.s   fr_v1
        lsl.w   #4,d0                   ; volBase x table volume / 15, rounded: one read of volbtab 
        add.b   d6,d0
        lea     volbtab(pc),a0
        move.b  (a0,d0.w),d0
fr_v1:
        ifne    VOLSUB
        sub.b   O_VSUB(a4),d0           ; VOL's steps off, after the table 
        bcs.s   fr_vz
fr_vs:
        endc
        ifne    LFO
        move.l  O_LFOP(a4),d1           ; the LFO's volume, before the slide's
        beq.s   fr_vl
        move.l  d1,a0
        move.b  (a0),d1
        beq.s   fr_vl
        ext.w   d1
        add.w   d1,d0
        bpl.s   fr_vl0
        moveq   #0,d0
fr_vl0:
        cmp.w   #15,d0
        ble.s   fr_vl
        moveq   #15,d0
fr_vl:
        endc
        move.w  O_SLVOL(a4),d1
        beq.s   fr_v3
        addq.w  #2,d1
        asr.w   #2,d1
        add.w   d1,d0
        bpl.s   fr_v2
        moveq   #0,d0
fr_v2:
        cmp.w   #15,d0
        ble.s   fr_v3
        moveq   #15,d0
fr_v3:
        cmp.b   O_VOL4(a4),d0
        beq.s   fr_v4
        move.b  d0,O_VOL4(a4)
        lea     $40(a1),a1              ; the volume ($40), apart from the period (1): B3
fr_v4:
        tst.b   O_ATKNOISE(a4)          ; attack noise: on for its first frames
        beq.s   fr_n1
        subq.b  #1,O_ATKCNT(a4)
        bcc.s   fr_n1
        sf      O_ATKNOISE(a4)
        lea     $100(a1),a1
fr_n1:
        ifne    LFO
; The LFO's noise and pitch, then its next frame.
        move.l  O_LFOP(a4),d1
        beq.s   fr_l9
        move.l  d1,a0
        move.b  1(a0),d1
        ext.w   d1
        cmp.w   O_LFON(a4),d1
        beq.s   fr_l1
        move.w  d1,O_LFON(a4)
        cmp.w   C_NOWNER(a6),d7         ; R6 follows the owner of the noise alone
        bne.s   fr_l1
        lea     $100(a1),a1
fr_l1:
        tst.b   O_LFOM(a4)
        beq.s   fr_l2
        move.w  2(a0),d1
        ext.l   d1
        add.l   d1,d3
        bset    #1,d5                   ; the frame has a period of its own
fr_l2:
        addq.l  #4,a0
        subq.w  #1,O_LFOC(a4)
        bne.s   fr_l3
        move.w  (a0),d1                 ; the end: its cycle again
        move.w  d1,O_LFOC(a4)
        lsl.w   #2,d1
        sub.w   d1,a0
fr_l3:
        move.l  a0,O_LFOP(a4)
fr_l9:
        endc
; Vibrato, then the period of the frame.
        move.w  S_VDEPTH(a2),d1
        beq.s   fr_p1
        tst.b   L_VIBOFF(a3)
        bne.s   fr_p1
        move.w  O_FRAME(a4),d0
        cmp.w   S_VDELAY(a2),d0
        blo.s   fr_p1
        move.w  S_VINC(a2),d0
        add.w   d0,O_VIBPH(a4)
        moveq   #0,d0
        move.b  O_VIBPH(a4),d0          ; phase >> 8
        add.w   d0,d0
        move.l  V_SINE(a6),a0
        move.w  (a0,d0.w),d0
        muls    d1,d0
        add.l   d0,d0
        add.l   d0,d0
        swap    d0
        ext.l   d0                      ; >> 14
        add.l   d0,d3
        ifne    CHIPVIB
        bset    #1,d5                   ; the frame has a period of its own
        endc
        ifeq    CHIPVIB
        bra.s   fr_p3
        endc
fr_p1:
        ifne    CHIPVIB
; Chip vibrato: the period units of this frame's step of the sound's cycle, added to the PER row; the steps
; go on under V00. The units doubled at each octave below note 72 when the cycle says so, by the semitone the frame
; plays (the pitch of now, or the fixed note's, moved by d3 and rounded).
        moveq   #0,d0
        move.w  S_CHIP(a2),d0
        beq.s   fr_cv9
        lea     (a5,d0.l),a0
        moveq   #0,d0
        move.b  O_CHIPIX(a4),d0
fr_cv1:
        cmp.b   (a0),d0                 ; (a start beyond the cycle: its step in it)
        blo.s   fr_cv2
        sub.b   (a0),d0
        bra.s   fr_cv1
fr_cv2:
        move.b  2(a0,d0.w),d1
        addq.b  #1,d0
        move.b  d0,O_CHIPIX(a4)
        ext.w   d1
        beq.s   fr_cv9
        tst.b   L_VIBOFF(a3)
        bne.s   fr_cv9
        bset    #1,d5                   ; the frame has a period of its own
        btst    #0,1(a0)                ; (bit 1 of the flags: Free run)
        beq.s   fr_cv8
        move.l  O_PCUR(a4),d0
        btst    #0,d5
        beq.s   fr_cv3
        moveq   #0,d0                   ; FIX row: the fixed note with the detune
        move.b  S_FIX(a2),d0
        lsl.w   #8,d0
        move.w  S_DET(a2),d2
        ext.l   d2
        add.l   d2,d0
fr_cv3:
        add.l   d3,d0
        moveq   #64,d2
        add.l   d2,d0
        add.l   d2,d0
        asr.l   #8,d0                   ; the semitone played
        moveq   #72,d2
        sub.w   d0,d2                   ; semitones below note 72: one doubling per octave begun, five at most
        ble.s   fr_cv8
        moveq   #60,d0
        cmp.w   d0,d2
        ble.s   fr_cv4
        move.w  d0,d2
fr_cv4:
        add.w   d1,d1
        sub.w   #12,d2
        bgt.s   fr_cv4
fr_cv8:
        add.w   d1,d4
fr_cv9:
        endc
        tst.b   d5                      ; neither table nor vibrato: no period of the frame's own
        bne.s   fr_p3
        moveq   #0,d0
        bra     fr_p8
fr_p3:
; The period of the pitch played (C1): the note's (its slide's, or the fixed note's) moved by d3, read in the
; table of periods (period), not the note's period scaled. No move: the note's own period.
        btst    #0,d5
        bne.s   fr_pf
        move.w  O_TP(a4),d0
        tst.l   d3
        beq.s   fr_p6
        ifne    SLD
        move.l  O_PCUR(a4),d0
        endc
        ifeq    SLD
        move.w  O_NOTE(a4),d0
        ext.l   d0
        lsl.l   #8,d0
        move.w  S_DET(a2),d1
        ext.l   d1
        add.l   d1,d0
        move.w  O_FINE(a4),d1
        ext.l   d1
        add.l   d1,d0
        endc
        bra.s   fr_pq
fr_pf:
        moveq   #0,d0                   ; FIX row: the fixed note with the detune
        move.b  S_FIX(a2),d0
        lsl.l   #8,d0
        move.w  S_DET(a2),d1
        ext.l   d1
        add.l   d1,d0
fr_pq:
        add.l   d3,d0                   ; period, in line
        move.w  d0,d1
        asr.l   #8,d0                   ; n
        bmi.s   fr_pz
        cmp.w   #127,d0
        bhi.s   fr_ph
        add.w   d0,d0
        and.w   #255,d1                 ; f
        beq.s   fr_pw
        move.l  V_BASE(a6),a0
        move.w  (a0,d0.w),d0            ; 12.4 period x 2^(-f/3072), rounded
        add.w   d1,d1
        move.l  V_FACT(a6),a0
        mulu    24(a0,d1.w),d0
        add.l   #$80000,d0
        clr.w   d0
        swap    d0
        lsr.w   #4,d0                   ; >> 20
        bne.s   fr_pc
        moveq   #1,d0
fr_pc:
        cmp.w   #4095,d0
        bls.s   fr_p6
        move.w  #4095,d0
        bra.s   fr_p6
fr_pz:
        moveq   #0,d0                   ; below the lowest note: its period (as period)
        bra.s   fr_pw
fr_ph:
        move.w  #254,d0                 ; above the highest: its period
fr_pw:
        move.l  V_PER(a6),a0
        move.w  (a0,d0.w),d0            ; a whole semitone: the note's exact period
fr_p6:
        tst.w   d4                      ; PER row
        beq.s   fr_p7
        add.w   d4,d0
        bgt.s   fr_c2
        moveq   #1,d0
fr_c2:
        cmp.w   #4095,d0
        ble.s   fr_p7
        move.w  #4095,d0
fr_p7:
        cmp.w   O_TP(a4),d0             ; the note's own period: no effective period, as without modulation
        bne.s   fr_p8
        moveq   #0,d0
fr_p8:
        cmp.w   O_TPEFF(a4),d0
        beq.s   fr_px
        move.w  d0,O_TPEFF(a4)
        addq.l  #1,a1
fr_px:
        addq.w  #1,O_FRAME(a4)
        tst.b   O_GEN(a4)               ; the timer follows the table and the vibrato
        beq.s   fr_py
        cmp.l   O_TMS(a4),d3
        beq.s   fr_py
        move.l  d3,O_TMS(a4)
        bsr     timerset
fr_py:
        move.l  a1,d0                   ; not zero: the chip has work
        rts

; The ADSR's release: the level at the release, down to 0 over the release time.
fr_rel:
        move.l  O_RELAGE(a4),d0
        moveq   #0,d1
        move.w  O_LATE(a4),d1
        sub.l   d1,d0
        bmi     fr_a2
        cmp.l   S_REL(a2),d0            ; the release over: 0
        bhs.s   fr_r0
        move.w  S_INV(a2),d1
        move.l  d0,d2
        swap    d2
        mulu    d1,d2                   ; (age >> 16) x inv
        mulu    d1,d0
        clr.w   d0
        swap    d0
        add.l   d2,d0                   ; drop
        cmp.l   #32768,d0
        bhs.s   fr_r0
        move.l  #32768,d2
        sub.l   d0,d2
        mulu    O_RELLV(a4),d2
        add.l   d2,d2
        swap    d2                      ; >> 15
        bra     fr_a9
fr_r0:
        moveq   #0,d2
        bra     fr_a9
; Frozen in this tick (cutvoice): the level at that time, O_RELAGE before the frame.
fr_fz:
        tst.b   O_ENVVOL(a4)
        bne     fr_v4
        move.l  O_RELAGE(a4),d0
        bsr     adsrnow
        move.w  d2,O_ADSR(a4)
        st      O_FROZEN(a4)
        bra     fr_v0

; framemix: d0.b = the MIX row of the frame, another one than the row in force: the row's mixer, or the sound's
; again.
framemix:
        move.b  d0,O_MIXCUR(a4)
        beq.s   fm_0
        cmp.b   #8,d0
        bls.s   fm_1
        moveq   #8,d0
fm_1:
        subq.b  #1,d0
        btst    #0,d0
        sne     O_TONEON(a4)
        btst    #1,d0
        sne     O_NOISEON(a4)
        btst    #2,d0
        sne     O_ENVVOL(a4)
        st      O_MIXOV(a4)
        tst.b   O_GEN(a4)               ; a Sync Buzzer always has the envelope volume (a SID)
        beq.s   fm_2
        cmp.b   #GEN_FM,O_GEN(a4)
        beq.s   fm_2
        cmp.b   #GEN_SID,O_GEN(a4)
        beq.s   fm_2
        st      O_ENVVOL(a4)
        bra.s   fm_2
fm_0:
        tst.b   O_MIXOV(a4)
        beq.s   fm_x
        move.b  O_BTONE(a4),O_TONEON(a4)
        move.b  O_BNOISE(a4),O_NOISEON(a4)
        move.b  O_BENV(a4),O_ENVVOL(a4)
        sf      O_MIXOV(a4)
fm_2:
        sf      V_EOK(a6)               ; the envelope owner to compute again
        lea     $1100(a1),a1
fm_x:
        rts

; ---------------------------------------------------------------------------------------------- DMA tracks
        ifne    MIXER
; dma_init: a5 = the module. The DMA tracks of the module, if it has any: their own sounds, their volume tables.
; Clobbers d0-d4/a0-a4.
dma_init:
        lea     dvars(pc),a4
        tst.b   DV_PLAY(a4)             ; (an init before this one)
        beq.s   di_0
        ifne    YMMIX
        tst.b   DV_YM(a4)
        bne     di_0
        endc
        ifne    DMA
        clr.b   SND+1.w
        endc
di_0:
        move.l  a4,a0
        move.w  #DVARS_SIZE/2-1,d0
di_clr:
        clr.w   (a0)+
        dbra    d0,di_clr
        ifne    MICROWIRE
        btst    #2,5(a5)                ; the STE's bass and treble, as the Song starts
        beq.s   di_nt
        st      DV_TONE(a4)
        moveq   #0,d2
        move.b  54(a5),d2
        or.w    #$440,d2
        bsr     mw_send
        moveq   #0,d2
        move.b  55(a5),d2
        or.w    #$480,d2
        bsr     mw_send
        btst    #4,5(a5)                ; its volumes and mix: as the TOS leaves them
        beq.s   di_nt
        st      DV_LMC(a4)
        bsr     lmc_flat
di_nt:
        endc
        btst    #1,5(a5)
        beq     di_x
        moveq   #0,d0
        move.w  52(a5),d0
        beq     di_x
        st      (a4)                    ; DV_HAS
        ifne    YMMIX
        btst    #3,5(a5)
        beq.s   di_ny
        st      DV_YM(a4)
        moveq   #0,d1                   ; the YM's volume table
        move.w  56(a5),d1
        lea     (a5,d1.l),a0
        move.l  a0,DV_YTAB(a4)
di_ny:
        endc
        lea     (a5,d0.l),a1
        move.l  a1,DV_BLK(a4)
        move.l  2(a1),DV_WORDS(a4)
        lea     202(a1),a0
        move.l  a0,DV_SNDS(a4)
        lea     DV_LANES(a4),a3
        lea     10(a1),a2               ; the tracks' own sounds, their gates 16 bytes further
        lea     42(a1),a0               ; their volume tables
        moveq   #7,d2
di_l:
        move.w  (a2),d0
        mulu    #20,d0
        add.l   DV_SNDS(a4),d0
        move.l  d0,DL_OWN(a3)
        move.w  16(a2),DL_GATE(a3)
        addq.l  #2,a2
        move.l  a0,DL_VMAP(a3)
        lea     16(a0),a0
        lea     DL_SIZE(a3),a3
        dbra    d2,di_l
; The 16 volume tables: (s x gain + 16384) >> 15 for each sample s, at the byte s of the table.
        lea     170(a1),a2
        lea     DV_VT(a4),a0
        moveq   #15,d2
di_v:
        move.w  (a2)+,d3
        moveq   #0,d1
di_s:
        move.b  d1,d0
        ext.w   d0
        muls    d3,d0
        add.l   #16384,d0
        add.l   d0,d0
        swap    d0
        move.b  d0,(a0)+
        addq.b  #1,d1
        bne.s   di_s
        dbra    d2,di_v
di_x:
        rts

; dma_stop: the STE's DMA stopped.
dma_stop:
        lea     dvars(pc),a0
        ifne    MICROWIRE
        tst.b   DV_TONE(a0)             ; the LMC1992 back to flat
        beq.s   dst_0
        move.w  #$446,d2
        bsr     mw_send
        move.w  #$486,d2
        bsr     mw_send
        tst.b   DV_LMC(a0)
        beq.s   dst_0
        bsr     lmc_flat
dst_0:
        endc
        tst.b   DV_PLAY(a0)
        beq.s   dst_x
        sf      DV_PLAY(a0)
        clr.l   DV_PREV(a0)
        ifne    YMMIX
        tst.b   DV_YM(a0)               ; (timer A: stopped by tmfree)
        bne     dst_x
        endc
        ifne    DMA
        clr.b   SND+1.w
        endc
dst_x:
        rts

; dma_frame: the buffer mixed by the tick before given to the STE, which plays it after the one it plays now.
; Clobbers d0/a0-a1.
dma_frame:
        lea     dvars(pc),a1
        move.l  DV_PREV(a1),d0
        beq.s   df_x
        ifne    YMMIX
        tst.b   DV_YM(a1)               ; for the YM: timer A takes it at the end of the one it plays (its end
        beq.s   df_d                    ; first: the interrupt reads the start, then the end)
        moveq   #0,d1
        move.w  DV_PLEN(a1),d1
        add.l   d0,d1
        move.l  d1,DV_YNEND(a1)
        move.l  d0,DV_YNEXT(a1)
        rts
df_d:
        endc
        ifne    DMA
        lea     SND.w,a0
        swap    d0
        move.b  d0,3(a0)
        swap    d0
        movep.w d0,5(a0)
        moveq   #0,d1
        move.w  DV_PLEN(a1),d1
        add.l   d1,d0
        swap    d0
        move.b  d0,$f(a0)
        swap    d0
        movep.w d0,$11(a0)
        endc
df_x:
        rts

; dma_noff: a NoteOff entry: the looped sounds stop, the tracks at rest. Clobbers d7/a0/a3-a4.
dma_noff:
        lea     dvars(pc),a4
        lea     DV_LANES(a4),a3
        moveq   #7,d7
dn_l:
        bsr     dma_rel
        sf      DL_TIED(a3)
        clr.w   DL_GATEON(a3)           ; and DL_CUTON
        lea     DL_SIZE(a3),a3
        dbra    d7,dn_l
        rts

; dma_rel: a3 = a DMA track: its note released (a looped sound stops). Clobbers a0.
dma_rel:
        tst.b   DL_ON(a3)
        beq.s   drl_x
        move.l  DL_SND(a3),a0
        btst    #0,9(a0)
        beq.s   drl_x
        sf      DL_ON(a3)
drl_x:
        rts

; dma_prep: after prepare, the DMA tracks' part of it: at the first step of a pattern, their streams; the fields
; of the step of each track read from its stream. Their last Sxx goes to the fields of the last of the other
; tracks, where step finds it after the others'. Clobbers d0-d2/d5/d7/a0-a1/a3-a4.
dma_prep:
        lea     dvars(pc),a4
        move.b  (a4),d0                 ; DV_HAS
        or.b    DV_TONE(a4),d0
        beq     dr_x
        st      DV_PRE(a4)
        tst.w   V_STEP(a6)
        bne.s   dr_0
        move.l  V_PAT(a6),a1
        lea     12(a1),a1               ; the streams of the DMA tracks, tracks 4 to 11
        lea     DV_LANES(a4),a3
        moveq   #7,d2
dr_ll:
        move.w  (a1)+,d0
        move.w  d0,(a3)                 ; DL_START
        move.w  d0,DL_PTR(a3)
        clr.w   DL_EMPTY(a3)
        lea     DL_SIZE(a3),a3
        dbra    d2,dr_ll
        ifne    MICROWIRE
        tst.b   DV_TONE(a4)
        beq.s   dr_0
        move.w  (a1),d0                 ; the stream of the bass and treble, the one after them
        move.w  d0,DT_START(a4)
        move.w  d0,DT_PTR(a4)
        clr.w   DT_EMPTY(a4)
        endc
dr_0:
        clr.w   DV_SPEED(a4)
        lea     DV_LANES(a4),a3
        moveq   #4,d7
dr_l:
        clr.w   DL_FMASK(a3)
        move.w  V_MASK(a6),d0
        btst    d7,d0
        beq     dr_n
        moveq   #0,d0
        move.w  (a3),d0                 ; DL_START
        beq     dr_n
        tst.w   DL_EMPTY(a3)
        beq.s   dr_rd
        subq.w  #1,DL_EMPTY(a3)
        bra     dr_n
dr_rd:
        move.w  DL_PTR(a3),d0
        lea     (a5,d0.l),a0
        moveq   #0,d5
        move.b  #15,DL_FVOL(a3)
        ifne    RTG
        sf      DL_FRTG(a3)
        endc
        moveq   #0,d0
dr_c:
        move.b  (a0)+,d0
        bpl.s   dr_note
        cmp.b   #$c0,d0
        ifne    RTG
        bhs     dr_end
        endc
        ifeq    RTG
        bhs.s   dr_end
        endc
        cmp.b   #$80,d0
        beq.s   dr_ins
        cmp.b   #$81,d0
        beq.s   dr_vol
        cmp.b   #$8e,d0
        beq.s   dr_tie
        cmp.b   #$8c,d0
        beq.s   dr_gat
        cmp.b   #$8b,d0
        beq.s   dr_cut
        cmp.b   #$83,d0
        beq.s   dr_spd
        ifne    RTG
        cmp.b   #$98,d0                 ; Dxx: in the high byte of the mask; skipped by DELAY 0
        beq.s   dr_dly
        cmp.b   #$95,d0                 ; RTG 
        beq.s   dr_rtg
        endc
        move.b  (a0)+,DL_FSYNC(a3)      ; Zxx
        bset    #6,d5
        bra.s   dr_c
dr_note:
        move.b  d0,DL_FNOTE(a3)
        bset    #0,d5
        bra.s   dr_c
dr_ins:
        move.b  (a0)+,DL_FINS(a3)
        bset    #1,d5
        bra.s   dr_c
dr_vol:
        move.b  (a0)+,DL_FVOL(a3)
        bset    #2,d5
        bra.s   dr_c
dr_tie:
        bset    #3,d5
        bra.s   dr_c
dr_gat:
        move.b  (a0)+,DL_FGAT(a3)
        move.b  (a0)+,DL_FGAT+1(a3)
        bset    #4,d5
        bra.s   dr_c
dr_cut:
        move.b  (a0)+,DL_FCUT(a3)
        bset    #5,d5
        ifne    RTG
        bra     dr_c
        endc
        ifeq    RTG
        bra.s   dr_c
        endc
dr_spd:
        move.b  (a0)+,d1
        ifne    RTG
        beq     dr_c
        endc
        ifeq    RTG
        beq.s   dr_c
        endc
        move.b  d1,DV_SPEED+1(a4)
        bset    #7,d5
        bra     dr_c
        ifne    RTG
dr_rtg:
        move.b  (a0)+,DL_FRTG(a3)
        bra     dr_c
dr_dly:
        move.b  (a0)+,d1
        ifne    DELAY
        lsl.w   #8,d1
        or.w    d1,d5
        endc
        bra     dr_c
        endc
dr_end:
        cmp.b   #$ff,d0
        bne.s   dr_e1
        move.b  (a0)+,d0
        bra.s   dr_e2
dr_e1:
        sub.b   #$c0,d0
dr_e2:
        move.w  d0,DL_EMPTY(a3)
        move.l  a0,d0
        sub.l   a5,d0
        move.w  d0,DL_PTR(a3)
        move.w  d5,DL_FMASK(a3)
dr_n:
        lea     DL_SIZE(a3),a3
        addq.w  #1,d7
        cmp.w   #12,d7
        bne     dr_l
        ifne    MICROWIRE
; The bxx and the txx of the step.
        move.w  #-1,DT_FB(a4)           ; and DT_FT
        move.l  #-1,DT_FG(a4)           ; and DT_FL, DT_FR, DT_FM
        moveq   #0,d0
        move.w  DT_START(a4),d0
        beq.s   dr_t9
        tst.w   DT_EMPTY(a4)
        beq.s   dr_t0
        subq.w  #1,DT_EMPTY(a4)
        bra.s   dr_t9
dr_t0:
        move.w  DT_PTR(a4),d0
        lea     (a5,d0.l),a0
        moveq   #0,d0
dr_t1:
        move.b  (a0)+,d0
        cmp.b   #$c0,d0
        bhs.s   dr_t3
        sub.b   #$8f,d0                 ; $8F bxx to $94 mxx: DT_FB to DT_FM
        move.b  (a0)+,DT_FB(a4,d0.w)
        bra.s   dr_t1
dr_t3:
        cmp.b   #$ff,d0
        bne.s   dr_t4
        move.b  (a0)+,d0
        bra.s   dr_t5
dr_t4:
        sub.b   #$c0,d0
dr_t5:
        move.w  d0,DT_EMPTY(a4)
        move.l  a0,d0
        sub.l   a5,d0
        move.w  d0,DT_PTR(a4)
dr_t9:
        endc
        move.w  DV_SPEED(a4),d0
        beq.s   dr_x
        lea     FIELDS+(NLANES-1)*F_SIZE(a6),a0
        bset    #FB_SPEED,F_MASK+1(a0)
        move.w  d0,F_SPEED(a0)
dr_x:
        rts

; dma_late: a step is about to be read while the DMA tracks have not played theirs of the step before it, played
; earlier in this tick (steps shorter than a tick): played now. Clobbers d0-d7/a0/a3-a4.
dma_late:
        tst.b   V_ON(a6)                ; (1: a module with DMA tracks, or the STE's bass and treble)
        bmi.s   dla_x
        ifne    DELAY
; The steps of the DMA tracks that wait for their Dxx (the other tracks' are played by now): played before
; their fields are read over.
        lea     dvars(pc),a4
        tst.b   V_DLYN(a6)
        beq.s   dla_0
        lea     DV_LANES(a4),a3
        moveq   #7,d7
dla_l:
        tst.b   DL_DLYON(a3)
        beq.s   dla_n
        move.l  V_STEPACC(a6),d0
        bsr     dma_dly
dla_n:
        lea     DL_SIZE(a3),a3
        dbra    d7,dla_l
dla_0:
        endc
        tst.b   V_DID(a6)
        beq.s   dla_x
        ifeq    DELAY
        lea     dvars(pc),a4
        endc
        move.l  V_STEPDUR(a6),d6
        move.l  V_STEPACC(a6),d4
        sub.l   d6,d4
        bra.s   dma_step
dla_x:
        rts

; dma_step: a4 = the DMA variables, d6 = the duration of the step, d4 = its time: the step of each DMA track
; (dmaStep() of the model), played after the step of the other tracks. The gate and the Cxx of the step before,
; when they come before this step, are played here. Clobbers d0-d3/d5/d7/a0/a3.
dma_step:
        sf      DV_PRE(a4)
        ifne    MICROWIRE
        moveq   #0,d2                   ; bxx, txx: to the LMC1992
        move.b  DT_FB(a4),d2
        bmi.s   dms_b
        or.w    #$440,d2
        bsr     mw_send
dms_b:
        moveq   #0,d2
        move.b  DT_FT(a4),d2
        bmi.s   dms_t
        or.w    #$480,d2
        bsr     mw_send
dms_t:
        move.w  #-1,DT_FB(a4)
        tst.b   DV_LMC(a4)
        beq.s   dms_m9
        moveq   #0,d2                   ; gxx: master volume
        move.b  DT_FG(a4),d2
        bmi.s   dms_g9
        or.w    #$4c0,d2
        bsr     mw_send
dms_g9:
        moveq   #0,d2                   ; lxx: left volume
        move.b  DT_FL(a4),d2
        bmi.s   dms_l9
        or.w    #$540,d2
        bsr     mw_send
dms_l9:
        moveq   #0,d2                   ; rxx: right volume
        move.b  DT_FR(a4),d2
        bmi.s   dms_r9
        or.w    #$500,d2
        bsr     mw_send
dms_r9:
        move.b  DT_FM(a4),d2            ; mxx: 1 the YM with the DMA sound, any other the DMA sound alone
        bmi.s   dms_m8
        cmp.b   #1,d2
        beq.s   dms_m1
        moveq   #2,d2
dms_m1:
        ext.w   d2
        or.w    #$400,d2
        bsr     mw_send
dms_m8:
        move.l  #-1,DT_FG(a4)
dms_m9:
        endc
        lea     DV_LANES(a4),a3
        moveq   #7,d7
dms_l:
        ifne    DELAY
        bsr.s   dms_pre
        bra.s   dms_2b
; dms_pre: the gate and the Cxx of DMA track a3 that come before d4.
dms_pre:
        endc
        tst.b   DL_GATEON(a3)
        beq.s   dms_1
        cmp.l   DL_GATEACC(a3),d4
        ble.s   dms_1
        sf      DL_GATEON(a3)
        bsr     dma_rel
dms_1:
        tst.b   DL_CUTON(a3)
        beq.s   dms_2
        cmp.l   DL_CUTACC(a3),d4
        ble.s   dms_2
        sf      DL_ON(a3)
        sf      DL_GATEON(a3)
        sf      DL_TIED(a3)
        ifne    DELAY
        sf      DL_CUTON(a3)
        endc
dms_2:
        ifne    DELAY
        rts
dms_2b:
        endc
        sf      DL_CUTON(a3)
        ifne    RTG
        sf      DL_RTGON(a3)            ; a step ends the RTG of the one before 
        endc
        move.w  DL_FMASK(a3),d5
        btst    #6,d5
        beq.s   dms_3
        move.b  DL_FSYNC(a3),V_SYNC(a6)
dms_3:
        ifne    DELAY
; Dxx: a tick within the row, and the note, the tie or the release of the step waits for it; its Cxx
; counts from the row.
        moveq   #0,d0
        move.b  DL_FMASK(a3),d0
        beq.s   dms_3n
        swap    d0
        cmp.l   d6,d0
        bge.s   dms_3n
        st      DL_DLYON(a3)
        addq.b  #1,V_DLYN(a6)
        bra     dms_cutc
dms_3n:
        bsr.s   dms_note
        bra     dms_cutc
; dms_note: the note, the tie or the release of the step of DMA track a3 (d5: its mask), at d4, the step lasting
; V_STEPDUR. Clobbers d0-d2/a0.
dms_note:
        endc
        btst    #0,d5
        beq.s   dms_hold
; A note: its sound, its step, its volume table, its gate.
        move.l  DL_OWN(a3),a0
        btst    #1,d5
        beq.s   dms_4
        moveq   #0,d0
        move.b  DL_FINS(a3),d0
        mulu    #20,d0
        move.l  DV_SNDS(a4),a0
        adda.l  d0,a0
dms_4:
        move.l  a0,DL_SND(a3)
        tst.l   4(a0)
        sne     DL_ON(a3)
        clr.l   DL_POS(a3)
        clr.w   DL_FRAC(a3)
        moveq   #0,d0
        move.w  10(a0),d0
        moveq   #0,d1
        move.b  DL_FNOTE(a3),d1
        lsl.w   #2,d1
        add.l   d1,d0
        move.l  (a5,d0.l),DL_STEP(a3)
        bsr     dms_vol
        ifne    RTG
        move.b  DL_FRTG(a3),d0          ; RTG: the hits after the first
        beq.s   dms_rt9
        bsr     dms_rtga
dms_rt9:
        endc
        btst    #3,d5
        sne     DL_TIED(a3)
        seq     DL_GATEON(a3)
        moveq   #0,d0
        move.w  DL_GATE(a3),d0
        btst    #4,d5
        beq.s   dms_5
        move.w  DL_FGAT(a3),d0
dms_5:
        bsr     gatetime
        add.l   d4,d0
        move.l  d0,DL_GATEACC(a3)
        bra.s   dms_cut
; No note: a tied step holds the voice (its VOL, its GAT), another one releases it.
dms_hold:
        btst    #3,d5
        beq.s   dms_rest
        tst.b   DL_TIED(a3)
        beq.s   dms_rest
        tst.b   DL_ON(a3)
        beq.s   dms_rest
        btst    #4,d5
        beq.s   dms_6
        st      DL_GATEON(a3)
        moveq   #0,d0
        move.w  DL_FGAT(a3),d0
        bsr     gatetime
        add.l   d4,d0
        move.l  d0,DL_GATEACC(a3)
dms_6:
        ifne    DELAY
        bsr     dms_vol
        endc
        ifeq    DELAY
        bsr.s   dms_vol
        endc
        bra.s   dms_cut
dms_rest:
        sf      DL_TIED(a3)
        bsr     dma_rel
        sf      DL_GATEON(a3)
dms_cut:
        ifne    DELAY
        rts
; dma_dly: the step of DMA track a3 that waits for its Dxx (dmaLate()), d0 = the time of the next step (the end
; of its row): once its tick has come, the gate and the Cxx that come before it, then its note, which lasts the
; rest of its row. Clobbers d0-d2/d4-d5/a0.
dma_dly:
        moveq   #0,d1
        move.b  DL_FMASK(a3),d1
        swap    d1                      ; the delay
        sub.l   V_STEPDUR(a6),d0
        add.l   d1,d0
        moveq   #0,d2
        move.w  V_SAMPLE16(a6),d2
        sub.l   d2,d0                   ; its time: one host sample early, as every countdown
        bgt.s   ddl_x
        sf      DL_DLYON(a3)
        subq.b  #1,V_DLYN(a6)
        move.l  d0,d4
        move.l  V_STEPDUR(a6),-(sp)
        sub.l   d1,V_STEPDUR(a6)
        bsr     dms_pre
        move.w  DL_FMASK(a3),d5
        bsr     dms_note
        move.l  (sp)+,V_STEPDUR(a6)
ddl_x:
        rts
dms_cutc:
        endc
        btst    #5,d5
        beq.s   dms_n
        moveq   #0,d0
        move.b  DL_FCUT(a3),d0
        bne.s   dms_7
        sf      DL_ON(a3)
        sf      DL_GATEON(a3)
        sf      DL_TIED(a3)
        ifne    RTG
        sf      DL_RTGON(a3)
        endc
        bra.s   dms_n
dms_7:
        swap    d0
        cmp.l   d6,d0
        bge.s   dms_n
        st      DL_CUTON(a3)
        add.l   d4,d0
        moveq   #0,d1
        move.w  V_SAMPLE16(a6),d1
        sub.l   d1,d0
        move.l  d0,DL_CUTACC(a3)
dms_n:
        lea     DL_SIZE(a3),a3
        dbra    d7,dms_l
        rts
; The volume table of the step's VOL.
dms_vol:
        moveq   #0,d0
        move.b  DL_FVOL(a3),d0
        move.l  DL_VMAP(a3),a0
        ifne    RTG
        move.b  (a0,d0.w),d0
        and.b   #15,d0                  ; (the high nibble: the hits of RTG)
        move.b  d0,DL_VOL(a3)
        endc
        ifeq    RTG
        move.b  (a0,d0.w),DL_VOL(a3)
        endc
        rts
        ifne    RTG
; dms_rtga: d0.b = the RTG of the note of DMA track a3 at d4, the step lasting V_STEPDUR: its hits after the first,
; every step / hits. Clobbers d0-d2.
dms_rtga:
        moveq   #0,d1
        move.b  d0,d1
        cmp.b   #3,d1
        bls.s   drg_1
        moveq   #3,d1
drg_1:
        move.b  d1,DL_RTGLEFT(a3)
        addq.w  #1,d1                   ; the hits: the step's duration divided by them, exactly
        move.l  V_STEPDUR(a6),d0
        swap    d0
        moveq   #0,d2
        move.w  d0,d2
        divu    d1,d2
        move.w  d2,d0
        swap    d0
        move.w  d0,d2
        divu    d1,d2
        move.w  d2,d0
        tst.l   d0
        bne.s   drg_2
        moveq   #1,d0
drg_2:
        move.l  d0,DL_RTGPER(a3)
        add.l   d4,d0
        moveq   #0,d1
        move.w  V_SAMPLE16(a6),d1
        sub.l   d1,d0
        move.l  d0,DL_RTGACC(a3)
        move.b  DL_FVOL(a3),DL_RTGVOL(a3)
        st      DL_RTGON(a3)
        st      DV_ARM(a4)
        rts
; dma_rtg: a hit of RTG on DMA track a3: its sound again from its start, at the volume table of the hits;
; the next one, or none. A Cxx before it has ended the voice. Clobbers d0/a0.
dma_rtg:
        tst.b   DL_CUTON(a3)
        beq.s   drt_1
        move.l  DL_CUTACC(a3),d0
        cmp.l   DL_RTGACC(a3),d0
        bgt.s   drt_1
        sf      DL_RTGON(a3)
        rts
drt_1:
        tst.b   DL_GATEON(a3)           ; its gate came first: released, then struck again
        beq.s   drt_0
        move.l  DL_GATEACC(a3),d0
        cmp.l   DL_RTGACC(a3),d0
        bge.s   drt_0                   ; (at the same time: struck, then released, as the engine)
        sf      DL_GATEON(a3)
        bsr     dma_rel
drt_0:
        move.l  DL_SND(a3),a0
        tst.l   4(a0)
        sne     DL_ON(a3)
        clr.l   DL_POS(a3)
        clr.w   DL_FRAC(a3)
        moveq   #0,d0
        move.b  DL_RTGVOL(a3),d0
        move.l  DL_VMAP(a3),a0
        move.b  (a0,d0.w),d0
        lsr.b   #4,d0
        move.b  d0,DL_VOL(a3)
        subq.b  #1,DL_RTGLEFT(a3)
        bne.s   drt_2
        sf      DL_RTGON(a3)
        rts
drt_2:
        move.l  DL_RTGPER(a3),d0
        add.l   d0,DL_RTGACC(a3)
        rts
        endc

; dma_tick: the end of the tick for the DMA tracks: their part of the step played in the tick, the gates and the
; Cxx that are due, then the buffer of the tick mixed from the voices (dmaMixTick() of the model); at the first
; tick, the STE's DMA started on a silent buffer. Clobbers d0-d7/a0-a4.
dma_tick:
        lea     dvars(pc),a4
        tst.b   V_DID(a6)               ; a step played in this tick: the DMA tracks' part of it (the time of
        beq.s   dt_0                    ; the tracks has moved on by one tick since)
        move.l  V_STEPDUR(a6),d6
        move.l  V_STEPACC(a6),d4
        add.l   #$10000,d4
        sub.l   d6,d4
        bsr     dma_step
        st      DV_ARM(a4)              ; (the step may have set a gate or a Cxx)
dt_0:
; The gates and the Cxx that count down: none since the last step left one, nothing to look at.
        tst.b   DV_ARM(a4)
        ifne    RTG
        beq     dt_la
        endc
        ifeq    RTG
        beq.s   dt_la
        endc
        lea     DV_LANES(a4),a3
        moveq   #7,d7
        moveq   #0,d5                   ; not 0: one counts down still
dt_l:
        ifne    DELAY
        tst.b   DL_DLYON(a3)            ; its step waits for its Dxx: played at its tick
        beq.s   dt_d2
        move.l  V_STEPACC(a6),d0
        add.l   #$10000,d0              ; (the time of the tracks has moved on by one tick)
        bsr     dma_dly
        moveq   #1,d5                   ; (it waits still, or its note may have set a gate)
dt_d2:
        endc
        ifne    RTG
dt_r0:
        tst.b   DL_RTGON(a3)            ; the hits of RTG due in the tick 
        beq.s   dt_r9
        tst.l   DL_RTGACC(a3)
        bgt.s   dt_r8
        bsr     dma_rtg
        bra.s   dt_r0
dt_r8:
        subq.w  #1,DL_RTGACC(a3)
        moveq   #1,d5
dt_r9:
        endc
        tst.b   DL_GATEON(a3)
        beq.s   dt_2
        tst.l   DL_GATEACC(a3)
        bgt.s   dt_1
        sf      DL_GATEON(a3)
        bsr     dma_rel
        bra.s   dt_2
dt_1:
        subq.w  #1,DL_GATEACC(a3)       ; (time moves on by one tick)
        moveq   #1,d5
dt_2:
        tst.b   DL_CUTON(a3)
        beq.s   dt_4
        tst.l   DL_CUTACC(a3)
        bgt.s   dt_3
        sf      DL_CUTON(a3)
        sf      DL_ON(a3)
        sf      DL_GATEON(a3)
        sf      DL_TIED(a3)
        ifne    RTG
        sf      DL_RTGON(a3)
        endc
        bra.s   dt_4
dt_3:
        subq.w  #1,DL_CUTACC(a3)
        moveq   #1,d5
dt_4:
        lea     DL_SIZE(a3),a3
        dbra    d7,dt_l
        move.b  d5,DV_ARM(a4)
dt_la:
        tst.b   (a4)                    ; DV_HAS: no DMA track, nothing to mix
        beq     dt_pre
; The length of the tick's buffer: twice the whole part of the words' running sum.
        move.l  DV_ACC(a4),d0
        add.l   DV_WORDS(a4),d0
        move.l  d0,d1
        clr.w   d1
        sub.l   d1,d0
        move.l  d0,DV_ACC(a4)
        swap    d1
        add.w   d1,d1
        cmp.w   #DBUF,d1
        bls.s   dt_5
        move.w  #DBUF,d1
dt_5:
        move.w  d1,d6                   ; samples
; The next of the three buffers.
        move.w  DV_BUFI(a4),d0
        add.w   #DBUF,d0
        cmp.w   #3*DBUF,d0
        blo.s   dt_6
        moveq   #0,d0
dt_6:
        move.w  d0,DV_BUFI(a4)
        lea     DV_BUFS(a4),a2
        adda.w  d0,a2
        move.l  a2,DV_PREV(a4)
        move.w  d6,DV_PLEN(a4)
; The mix loops play blocks of 8 samples: the first block entered where the samples short of 8 are skipped.
        move.w  d6,d0
        addq.w  #7,d0
        lsr.w   #3,d0
        subq.w  #1,d0
        move.w  d0,DV_BLOCKS(a4)
        move.w  d6,d0
        neg.w   d0
        and.w   #7,d0                   ; samples to skip
        add.w   d0,d0
        add.w   d0,d0
        move.w  d0,d1
        add.w   d0,d0
        add.w   d0,d1                   ; x 12: a sample of the first voice's loop
        move.w  d1,DV_JMPM(a4)
        lsr.w   #2,d0
        add.w   d0,d1                   ; x 14: a sample of the others'
        move.w  d1,DV_JMPA(a4)
        lea     DV_LANES(a4),a3
        moveq   #7,d7
        move.l  #$10000,d1              ; bit 16: nothing mixed yet (the index d1.w does not see it)
; The voices in turn, two at a time when two sound (O8, optimisation review, Indus 17/11/2026: one write of the
; buffer per sample for both): the first that sounds writes the buffer, the others add to it.
dt_next:
        tst.b   DL_ON(a3)               ; (dma_voice's own test, without the call)
        beq.s   dt_skip
        bsr     dma_voice
        bne.s   dt_v1
dt_skip:
        lea     DL_SIZE(a3),a3
        dbra    d7,dt_next
        btst    #16,d1
        beq     dt_go
; No voice: silence. The three buffers play in turn: after three silent ticks in a row all of them are clear,
; and nothing is left to do. A buffer is cleared whole.
        cmp.b   #3,DV_SIL(a4)
        bhs     dt_go
        addq.b  #1,DV_SIL(a4)
        moveq   #0,d0
        moveq   #DBUF/8-1,d6
dt_z:
        move.l  d0,(a2)+
        move.l  d0,(a2)+
        dbra    d6,dt_z
        bra     dt_go
; A voice that sounds: its registers kept while the next one that sounds is looked for.
dt_v1:
        sf      DV_SIL(a4)
        movem.l d2-d4/a0-a1/a3,-(sp)
dt_v2:
        subq.w  #1,d7
        bmi     dt_one
        lea     DL_SIZE(a3),a3
        tst.b   DL_ON(a3)
        beq.s   dt_v2
        bsr     dma_voice
        beq.s   dt_v2
; Two voices. The pair's loop wants eight data registers: each position and each step in one register, the fraction
; in the high word and the index (or the whole part) in the low one, the carry of the fractions brought to the index
; by addx of d7 = 0 (the same sum as add.w and addx.w of the plain loops). The first voice: a0, a1, d0, d2; the
; second: a3, a4, d4, d3 (its step is swapped by dma_voice already). d7, its lane and a4 on the stack.
        move.l  a4,-(sp)
        move.l  a3,-(sp)
        move.l  d7,-(sp)
        move.w  DV_JMPM(a4),d5
        add.w   DV_JMPA(a4),d5          ; x 26: a sample of the pair's loops
        move.l  a0,a3
        move.l  a1,a4
        swap    d4
        clr.w   d4
        move.l  16(sp),d2               ; (the first voice: d2, d3, d4, a0, a1, its lane, from 12(sp))
        move.l  20(sp),d0
        swap    d0
        clr.w   d0
        move.l  24(sp),a0
        move.l  28(sp),a1
        moveq   #0,d7
        btst    #16,d1
        beq     dt_pa0
        moveq   #0,d1
        jmp     dt_pm(pc,d5.w)
dt_pm:
        rept    8
        move.b  (a0,d0.w),d1
        move.b  (a1,d1.w),d5
        move.b  (a3,d4.w),d1
        add.b   (a4,d1.w),d5
        move.b  d5,(a2)+
        add.l   d2,d0
        addx.w  d7,d0
        add.l   d3,d4
        addx.w  d7,d4
        endr
        dbra    d6,dt_pm
        bra     dt_pk
dt_pa0:
        jmp     dt_pa(pc,d5.w)
dt_pa:
        rept    8
        move.b  (a0,d0.w),d1
        move.b  (a1,d1.w),d5
        move.b  (a3,d4.w),d1
        add.b   (a4,d1.w),d5
        add.b   d5,(a2)+
        add.l   d2,d0
        addx.w  d7,d0
        add.l   d3,d4
        addx.w  d7,d4
        endr
        dbra    d6,dt_pa
; Both positions after the tick's mix (dma_keep for each); the scan goes on after the second voice.
dt_pk:
        move.l  (sp)+,d7
        move.l  (sp)+,a3
        move.l  (sp)+,a4
        moveq   #0,d5
        move.w  d4,d5
        add.l   d5,DL_POS(a3)
        swap    d4
        move.w  d4,DL_FRAC(a3)
        move.l  20(sp),a0
        move.w  d0,d5
        add.l   d5,DL_POS(a0)
        swap    d0
        move.w  d0,DL_FRAC(a0)
        lea     24(sp),sp
        bra     dt_skip
; A voice alone, the last that sounds: the plain loops.
dt_one:
        movem.l (sp)+,d2-d4/a0-a1/a3
        moveq   #0,d0
        moveq   #0,d7
; A sound played at its own rate (a step of 1.0, a drum on its root note): the sample read in a row, 26 cycles a
; sample for 40.
        tst.w   d2
        bne.s   dt_sl
        cmp.w   #1,d3
        beq     dt_f
dt_sl:
        btst    #16,d1
        beq     dt_a0
        moveq   #0,d1
        move.w  DV_JMPM(a4),d5
        jmp     dt_m(pc,d5.w)
dt_m:
        rept    8
        move.b  (a0,d0.w),d1
        move.b  (a1,d1.w),(a2)+
        add.w   d2,d4
        addx.w  d3,d0
        endr
        dbra    d6,dt_m
        bsr     dma_keep
        bra     dt_skip
dt_a0:
        move.w  DV_JMPA(a4),d5
        jmp     dt_a(pc,d5.w)
dt_a:
        rept    8
        move.b  (a0,d0.w),d1
        move.b  (a1,d1.w),d5
        add.b   d5,(a2)+
        add.w   d2,d4
        addx.w  d3,d0
        endr
        dbra    d6,dt_a
        bsr     dma_keep
        bra     dt_skip
; (the loops at the sound's own rate)
dt_f:
        move.w  DV_JMPA(a4),d5
        sub.w   DV_JMPM(a4),d5          ; 2 x the samples to skip
        btst    #16,d1
        beq.s   dt_fa0
        moveq   #0,d1
        move.w  d5,d0
        add.w   d0,d0
        add.w   d0,d5                   ; x 6: a sample of this loop
        jmp     dt_fm(pc,d5.w)
dt_fm:
        rept    8
        move.b  (a0)+,d1
        move.b  (a1,d1.w),(a2)+
        endr
        dbra    d6,dt_fm
dt_fk:
        move.w  DV_PLEN(a4),d0          ; the samples played: the position moves on by as many
        bsr     dma_keep
        bra     dt_skip
dt_fa0:
        add.w   d5,d5
        add.w   d5,d5                   ; x 8
        jmp     dt_fa(pc,d5.w)
dt_fa:
        rept    8
        move.b  (a0)+,d1
        move.b  (a1,d1.w),d5
        add.b   d5,(a2)+
        endr
        dbra    d6,dt_fa
        bra.s   dt_fk
; At the first tick, the DMA starts on a buffer that is still silent, the one after next: the STE plays in a loop,
; mono, at the rate of the mix.
dt_go:
        tst.b   DV_PLAY(a4)
        bne     dt_pre
        st      DV_PLAY(a4)
        ifne    YMMIX
        tst.b   DV_YM(a4)
        bne     ymx_go
        endc
        ifne    DMA
        lea     SND.w,a0
        clr.b   1(a0)
        move.l  DV_BLK(a4),a1
        move.b  1(a1),$21(a0)
        move.w  DV_BUFI(a4),d0
        add.w   #2*DBUF,d0
        cmp.w   #3*DBUF,d0
        blo.s   dt_g1
        sub.w   #3*DBUF,d0
dt_g1:
        lea     DV_BUFS(a4),a1
        adda.w  d0,a1
        move.l  a1,d0
        swap    d0
        move.b  d0,3(a0)
        swap    d0
        movep.w d0,5(a0)
        moveq   #0,d1
        move.w  DV_PLEN(a4),d1
        add.l   d1,d0
        swap    d0
        move.b  d0,$f(a0)
        swap    d0
        movep.w d0,$11(a0)
        move.b  #3,1(a0)
        endc
; The step that prepare has just read: the DMA tracks' part of it.
dt_pre:
        tst.b   V_PRE(a6)
        beq.s   dt_x
        tst.b   DV_PRE(a4)
        beq     dma_prep
dt_x:
        rts

        ifne    MICROWIRE
; mw_send: d2 = a command for the LMC1992 (11 bits: address %10, 1 bass or 2 treble, the data), sent by the STE's
; Microwire port; returns once its 16 bits are shifted out (the mask back as it was, about 16 microseconds).
mw_send:
        move.w  #$07ff,SND+$24.w
        move.w  d2,SND+$22.w
mw_w:
        cmp.w   #$07ff,SND+$24.w
        bne.s   mw_w
        rts

; lmc_flat: the LMC1992's master, left and right volumes at 0 dB and the YM mixed with the DMA sound, as the TOS
; leaves them. Clobbers d2.
lmc_flat:
        move.w  #$4c0+40,d2
        bsr.s   mw_send
        move.w  #$540+20,d2
        bsr.s   mw_send
        move.w  #$500+20,d2
        bsr.s   mw_send
        move.w  #$401,d2
        bra.s   mw_send
        endc

        ifne    YMMIX
; ymx_go: Sample Mix YM, at the first tick: timer A starts on a buffer that is still silent, the one after next, at
; the rate of the mix (the block's prescaler and data), one buffer and a half long. Then dt_pre.
ymx_go:
        move.w  DV_BUFI(a4),d0
        add.w   #2*DBUF,d0
        cmp.w   #3*DBUF,d0
        blo.s   yg_1
        sub.w   #3*DBUF,d0
yg_1:
        lea     DV_BUFS(a4),a1
        adda.w  d0,a1
        move.l  a1,DV_YPTR(a4)
        moveq   #0,d1                   ; half a buffer more: the next ones come half a tick before they play
        move.w  DV_PLEN(a4),d1
        move.w  d1,d0
        lsr.w   #1,d0
        add.w   d0,d1
        cmp.w   #DBUF,d1
        bls.s   yg_2
        move.w  #DBUF,d1
yg_2:
        add.l   a1,d1
        move.l  d1,DV_YEND(a4)
        clr.l   DV_YNEXT(a4)
        ifne    SMC
        lea     yx_p+2(pc),a2           ; the interrupt's pointer, its end, where it keeps the pointer, its table
        move.l  a1,(a2)
        lea     yx_e+2(pc),a0
        move.l  d1,(a0)
        lea     yx_s+2(pc),a0
        move.l  a2,(a0)
        lea     yx_t+2(pc),a0
        move.l  DV_YTAB(a4),(a0)
        endc
        clr.b   TACR.w                ; (MFP: the read of CLR is harmless)
        lea     ymx_irq(pc),a0
        move.l  a0,VEC_A.w
        move.l  DV_BLK(a4),a1
        move.b  1(a1),$fffffa1f.w       ; TADR
        move.b  (a1),TACR.w
        bra     dt_pre

; ymx_irq: timer A, once per sample of the mix: the next byte of the buffer, as three volumes of the YM. At the end
; of the buffer, the next one the play gave (none yet: the last byte again).
; The table: 16 bytes a byte of the mix, three longs written to $FF8800 (register and volume) and 4 bytes unused.
        ifeq    SMC
ymx_irq:
        movem.l d0/a0-a1,-(sp)
        lea     dvars(pc),a1
        move.l  DV_YPTR(a1),a0
        cmp.l   DV_YEND(a1),a0
        blo.s   yi_1
        move.l  DV_YNEXT(a1),d0
        beq.s   yi_0
        move.l  d0,a0
        clr.l   DV_YNEXT(a1)
        move.l  DV_YNEND(a1),DV_YEND(a1)
        bra.s   yi_1
yi_0:
        subq.l  #1,a0
yi_1:
        moveq   #0,d0
        move.b  (a0)+,d0
        move.l  a0,DV_YPTR(a1)
        lsl.w   #4,d0
        move.l  DV_YTAB(a1),a0
        adda.w  d0,a0
        move.l  (a0)+,YM.w
        move.l  (a0)+,YM.w
        move.l  (a0),YM.w
        movem.l (sp)+,d0/a0-a1
        move.b  #$df,ISRA.w
        rte
        endc
        ifne    SMC
; The same, its pointer, its end and its table in its own instructions (ymx_go sets them; the pointer moves at
; each interrupt, the end with each buffer). Two registers saved instead of three, no variable read.
ymx_irq:
        move.l  a0,-(sp)
yx_p:
        lea     $12345678,a0
yx_e:
        cmpa.l  #$12345678,a0
        bhs.s   yx_n
yx_g:
        move.l  d0,-(sp)
        moveq   #0,d0
        move.b  (a0)+,d0
yx_s:
        move.l  a0,$12345678
        lsl.w   #4,d0
yx_t:
        lea     $12345678,a0
        adda.w  d0,a0
        move.l  (a0)+,YM.w
        move.l  (a0)+,YM.w
        move.l  (a0),YM.w
        move.l  (sp)+,d0
        move.l  (sp)+,a0
        move.b  #$df,ISRA.w
        rte
; The end of the buffer: the next one the play gave, its end into the code (none yet: the last byte again).
yx_n:
        move.l  a1,-(sp)
        lea     dvars(pc),a1
        tst.l   DV_YNEXT(a1)
        beq.s   yx_h
        move.l  DV_YNEXT(a1),a0
        clr.l   DV_YNEXT(a1)
        move.l  DV_YNEND(a1),-(sp)
        lea     yx_e+2(pc),a1
        move.l  (sp)+,(a1)
        move.l  (sp)+,a1
        bra.s   yx_g
yx_h:
        subq.l  #1,a0
        move.l  (sp)+,a1
        bra.s   yx_g
        endc
        endc

; dma_voice: a3 = a DMA track: its voice ready for the tick's mix loop, Z set when it does not sound. A voice at
; the end of its sound stops, or goes back by the length of its loop. -> a0 = its next sample, a1 = its volume
; table, a2 = the buffer, d0 = 0 (the sample's index), d1 = 0 (high byte), d2 = the fraction of its step, d3 = its
; whole part, d4 = the fraction of its position, d6 = the blocks less 1.
dma_voice:
        tst.b   DL_ON(a3)
        beq.s   dvo_x
        move.l  DL_SND(a3),a0
        move.l  DL_POS(a3),d0
        move.l  4(a0),d2
        cmp.l   d2,d0
        blo.s   dvo_2
        btst    #0,9(a0)
        bne.s   dvo_1
        sf      DL_ON(a3)
        rts                             ; (Z set)
dvo_1:
        sub.l   d2,d0
        cmp.l   d2,d0
        bhs.s   dvo_1
        move.l  d0,DL_POS(a3)
dvo_2:
        move.l  (a0),a0
        adda.l  a5,a0
        adda.l  d0,a0
        lea     DV_VT(a4),a1
        adda.w  DL_VOL(a3),a1
        move.l  DV_PREV(a4),a2
        move.l  DL_STEP(a3),d3
        move.w  d3,d2
        swap    d3
        move.w  DL_FRAC(a3),d4
        move.w  DV_BLOCKS(a4),d6
        moveq   #0,d0
        moveq   #1,d5                   ; (Z clear)
dvo_x:
        rts
; dma_keep: the voice's position after the tick's mix.
dma_keep:
        and.l   #$ffff,d0
        add.l   d0,DL_POS(a3)
        move.w  d4,DL_FRAC(a3)
        rts
        endc

; ------------------------------------------------------------------------------------------------- Variables
        even
vars:
        ds.b    VARS_SIZE
tmsave:
        ds.b    K_SIZE
        even
        ifne    MIXER
dvars:
        ds.b    DVARS_SIZE
        even
        endc
