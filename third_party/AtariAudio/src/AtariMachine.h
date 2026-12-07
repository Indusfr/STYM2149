//----------------------------------------------------------
//
//	AtariAudio 1.26
//	Small & accurate ATARI-ST audio emulation
//	by Arnaud Carré aka Leonard/Oxygene (@leonard_coder)
//
//----------------------------------------------------------
#pragma once
#include <vector>
#include <stdint.h>
#include "ym2149c.h"
#include "Mk68901.h"
#include "SteDac.h"
#include "Blitter.h"
#include "external/Musashi/m68k.h"
#include "external/Musashi/m68kops.h"


class AtariMachine
{
public:
	AtariMachine();
	~AtariMachine();

	enum ExitCode
	{
		kCrash = (1 << 0),
		kReset = (1 << 1),
	};

	void		Startup(uint32_t hostReplayRate);
	bool		Upload(const void* src, uint32_t addr, uint32_t size);
	bool 		PlayerTick(uint32_t musicDriverCallAddr);
	bool		Jsr(uint32_t addr, uint32_t d0);
	int16_t		ComputeNextSample();
	uint32_t	ComputeCurrentVisualLevels() const;
	// STYM2149 (addition, see PROVENANCE.md, D-1054): the STE DAC's left and right levels as the STE plays them
	// (SteDac::StymLeft), after the last ComputeNextSample.
	int16_t		SteDacLeft() const { return m_steDac.StymLeft(); }
	int16_t		SteDacRight() const { return m_steDac.StymRight(); }

	unsigned int	memRead8(unsigned int address);
	unsigned int	memRead16(unsigned int address);
	void			memWrite8(unsigned int address, unsigned int value);
	void			memWrite16(unsigned int address, unsigned int value);
	int				TrapInstructionCallback(int v);
	void			ResetCb(void);
	void 			IllegalCb(void);
	void 			MuteVoices(uint32_t muteMask);

	// STYM2149 (addition, see PROVENANCE.md): observer of the writes to the chip port (port 0: register select,
	// port 2: data), called just before each write, including those of Xbios(32) (DoSound). Also called with the
	// port YM_OBSERVER_TIMER_IRQ_END just after each exit from a timer interrupt
	// (Ym2149c::InsideTimerIrq(false), where the chip resets the "square-sync" edges).
	typedef void (*YmPortObserver)(void* user, uint8_t port, uint8_t value);
	static	const	uint8_t	YM_OBSERVER_TIMER_IRQ_END = 0xff;
	void		SetYmPortObserver(YmPortObserver observer, void* user) { m_ymObserver = observer; m_ymObserverUser = user; }
	// STYM2149 (addition, see PROVENANCE.md): observer of the word writes to the Microwire data register ($FF8922),
	// called just before each, with the data and the mask register ($FF8924) it is sent with.
	typedef void (*MicrowireObserver)(void* user, uint16_t data, uint16_t mask);
	void		SetMicrowireObserver(MicrowireObserver observer, void* user) { m_mwObserver = observer; m_mwObserverUser = user; }
	// STYM2149 (addition, see PROVENANCE.md): 68000 cycles run by the last Jsr (the routine, plus the reset and the
	// RESET instruction it returns to), for the cycle ceilings of the tests of STYMREPL (D-1010).
	int			LastCycles() const { return m_lastCycles; }
	// STYM2149 (addition, see PROVENANCE.md, D-1385): the 68000 time of the routines the machine runs (Jsr, PlayerTick
	// and the timer interrupts of ComputeNextSample), for the load shown by STYM2149's exports. While it is on, the
	// routines run one instruction at a time; each instruction counts its cycles, rounded up to a multiple of 4 with
	// stRounding (the ST's bus, as Hatari counts it, without its pairing), the return to the machine (its RESET) left
	// out; each timer interrupt counts kIrqEntryCycles more for its exception. Off by default: the original behaviour.
	static	const	int	kIrqEntryCycles = 56;	// 44 for the 68000's exception, 12 for the MFP's acknowledge
	void		SetCycleCount(bool on, bool stRounding) { m_count = on; m_countRound = stRounding; }
	// STYM2149 (addition, see PROVENANCE.md, D-1440): off, ComputeNextSample leaves out the chip's synthesis (its level
	// 0), which nothing the 68000 reads depends on: the load measure runs faster, its cycles unchanged. On by default.
	void		SetSynth(bool on) { m_synth = on; }
	uint64_t	CountedCycles() const { return m_counted; }
	uint32_t	CountedIrqs() const { return m_countedIrqs; }
	// STYM2149 (addition, see PROVENANCE.md, D-1151): sets a 68000 register (M68K_REG_D0 to M68K_REG_A6) before a
	// Jsr, which keeps it (the reset of the CPU loads only the stack pointer and the program counter): the registers an
	// SC68 file's init is called with.
	void		SetCpuRegister(int reg, uint32_t value) { m_cpu.m68k_set_reg(m68k_register_t(reg), value); }
	// STYM2149 (addition, see PROVENANCE.md, D-1151): a Jsr whose routine may end with RTE as well as RTS (SC68 files
	// whose init or play jumps into a timer handler): the frame on the stack reads as a return address and as SR + PC.
	void		SetRteSafeReturn(bool on) { m_rteSafeReturn = on; }
	// STYM2149 (addition, see PROVENANCE.md, D-1380): the MIDI ACIA ($FFFC04 status/control, $FFFC06 data), for the
	// MIDI sync of STYMREPL's Multi-PSG: the bytes the 68000 sends are kept (MidiSent), the bytes given by MidiReceive
	// are read one by one (status bit 0 while one is waiting), the last control byte written is kept (MidiControl).
	void		MidiReceive(uint8_t byte) { m_midiIn.push_back(byte); }
	const std::vector<uint8_t>& MidiSent() const { return m_midiOut; }
	void		MidiClearSent() { m_midiOut.clear(); }
	size_t		MidiWaiting() const { return m_midiIn.size() - m_midiInAt; }
	int			MidiControl() const { return m_midiControl; }

private:
	static	const	uint32_t	RAM_SIZE = 4*1024*1024;
	static	const	uint32_t	RTE_INSTRUCTION_ADDR = 0x500;
	static	const	uint32_t	RESET_INSTRUCTION_ADDR = 0x502;
	static	const	uint32_t	RTE_SAFE_RESET_ADDR = 0x2700;	// STYM2149 (addition, see PROVENANCE.md)
	static	const	uint32_t	GEMDOS_MALLOC_EMUL_BUFFER = RAM_SIZE-0x100000;

	// Peter Johnson used Xbios(32) (DoSound) for Arkanoid and Wizball!!
	void 		DoSoundTick();
	void		ConfigureReturnByRts();
	void		ConfigureReturnByRte();
	bool		JmpBinary(uint32_t pc, int timeOut50Hz);
	void		Gemdos(int func, uint32_t a7);
	void		XBios(int func, uint32_t a7);
	void		XbiosTimerSet(int ctrlPort, int dataPort, int enablePort, int bit, int mask, int ctrlValue, int dataValue);

	uint32_t m_doSndPtr;
	uint8_t m_doSndVal;
	uint8_t m_doSndDelay;
	uint8_t*	m_RAM;
	int			m_exitCode;
	uint32_t	m_nextGemdosMallocAd;
	uint32_t 	m_muteMask;
	Ym2149c		m_ym2149;
	Mk68901		m_mfp;
	SteDac		m_steDac;
	Blitter 	m_blitter;
	M68k m_cpu;

	// STYM2149 (addition): write to the chip port, passed to the observer first.
	void		YmWritePort(uint8_t port, uint8_t value);
	YmPortObserver	m_ymObserver = nullptr;
	void*		m_ymObserverUser = nullptr;
	MicrowireObserver	m_mwObserver = nullptr;
	void*		m_mwObserverUser = nullptr;
	int			m_lastCycles = 0;
	bool		m_count = false, m_countRound = true;	// STYM2149 (addition, see PROVENANCE.md, D-1385)
	bool		m_synth = true;	// STYM2149 (addition, see PROVENANCE.md, D-1440)
	uint64_t	m_counted = 0;
	uint32_t	m_countedIrqs = 0;
	int			JmpCounted(int timeOut50Hz);
	bool		m_rteSafeReturn = false;	// STYM2149 (addition, see PROVENANCE.md)
	// STYM2149 (addition, see PROVENANCE.md, D-1380): the MIDI ACIA.
	std::vector<uint8_t>	m_midiIn, m_midiOut;
	size_t		m_midiInAt = 0;
	int			m_midiControl = -1;
	unsigned int	AciaRead8(unsigned int address);
	void		AciaWrite8(unsigned int address, unsigned int value);
};
