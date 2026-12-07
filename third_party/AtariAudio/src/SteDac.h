//----------------------------------------------------------
//
//	AtariAudio 1.26
//	Small & accurate ATARI-ST audio emulation
//	by Arnaud Carré aka Leonard/Oxygene (@leonard_coder)
//
//----------------------------------------------------------
#pragma once
#include <stdint.h>

class Mk68901;
class SteDac
{
public:
	void		Reset(uint32_t hostReplayRate);

	void		Write8(int ad, uint8_t data);
	void		Write16(int ad, uint16_t data);
	uint8_t		Read8(int ad);
	uint16_t	Read16(int ad);

	int16_t		ComputeNextSample(const int8_t* atariRam, uint32_t ramSize, Mk68901& mfp);
	uint32_t	GetCurrentVisualLevel() const { return uint32_t(m_currentDacLevel >> 8)&255; };
	// STYM2149 (addition, see PROVENANCE.md): the Microwire mask register as the next data write will use it.
	uint16_t	MicrowireMask() const { return m_microwireMask; }
	// STYM2149 (D-1054): the levels of the left and right channel as the STE plays them: every DMA sample at its rate
	// (no 50 to 25 kHz averaging), the same byte on both in mono, the last one held when the DMA stops.
	int16_t		StymLeft() const { return m_stymLeft; }
	int16_t		StymRight() const { return m_stymRight; }
private:
	void		FetchSamplePtr();
	int8_t		FetchSample(const int8_t* atariRam, uint32_t ramSize, uint32_t atariAd);
	uint16_t	MicrowireTick();
	void		MicrowireProceed();
	uint32_t	m_hostReplayRate;
	uint32_t	m_samplePtr;
	uint32_t	m_sampleEndPtr;
	uint32_t	m_innerClock;
	uint16_t	m_microwireMask;
	uint16_t	m_microwireData;
	int			m_microwireShift;
	uint8_t		m_regs[256];
	int			m_masterVolume;
	bool m_50to25;
	int m_50Acc;
	int16_t m_currentDacLevel;
	int16_t m_stymLeft;		// STYM2149 (D-1054)
	int16_t m_stymRight;
};
