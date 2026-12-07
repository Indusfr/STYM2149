// STYM2149 — ymengine: timers of the Atari ST MFP 68901 (STYM2149_SPEC.md §3.3)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Timer effects (SID, Sync Buzzer, Digidrum) are register writes made by an MFP interrupt routine. The "exact"
// model dates each interrupt to the MFP cycle, then converts it to a cycle of the YM master clock: the write
// lands on the intended internal step, not on the host sample (AtariAudio rounds to the host sample).
// MfpTimerAtariAudio reproduces AtariAudio 1.26 (Mk68901.cpp, © 2026 Arnaud Carré, MIT
// licence) for the oracle comparisons.
#pragma once
#include <cstdint>

#include "ymcore/ChipConfig.h"

namespace stym::ymengine {

// Timer clock: 2.4576 MHz crystal of the Atari ST (STYM2149_SPEC.md §3.3; AtariAudio kAtariMfpClock;
// Hatari mfp.c, MFP_TIMER_FREQ). Identical on STF, STE and Mega ST.
inline constexpr uint32_t kMfpClockHz = 2'457'600;
// Prescalers of the "delay" mode, bits 0-2 of TACR, TBCR and TCDCR (Motorola MC68901 datasheet, "Timer
// Control Registers"). Index 0 stops the timer.
inline constexpr uint16_t kMfpPrescalers[8] = {0, 4, 10, 16, 50, 64, 100, 200};

// Setting of a timer: prescaler and data register. The register is 1 to 256 (256 is written as 0).
struct MfpSetting {
    uint8_t prescaler = 0;  // index 1 to 7 in kMfpPrescalers; 0 = stopped
    uint16_t data = 0;      // 1 to 256

    // A setting runs when it has both a prescaler and a data value.
    constexpr bool running() const noexcept { return prescaler != 0 && data != 0; }
    // Period in MFP cycles (0 if stopped).
    constexpr uint32_t periodTicks() const noexcept { return running() ? uint32_t(kMfpPrescalers[prescaler & 7]) * data : 0; }
    // Interrupt rate in Hz (0 if stopped): kMfpClockHz / (prescaler × data).
    double hz() const noexcept { return running() ? double(kMfpClockHz) / double(periodTicks()) : 0.0; }
    constexpr bool operator==(const MfpSetting&) const noexcept = default;
};

// Setting whose pitch is closest to hz (deviation in cents); on a tie, the smallest prescaler.
// A frequency out of reach (above 614 400 Hz or below 48 Hz) gives the closest setting.
// hz ≤ 0 gives a stopped timer.
MfpSetting mfpQuantize(double hz) noexcept;

// Exact conversion between MFP cycles and cycles of the YM master clock (fraction num / den Hz).
// Pure arithmetic on 64-bit counts from the same origin (cycle 0 of both clocks), safe on the audio thread.
class MfpClockMap {
public:
    explicit MfpClockMap(ymcore::MasterClock ym = ymcore::clocks::kDefault) noexcept : ym_(ym) {}
    // First master cycle at the instant of MFP cycle t or after it.
    uint64_t toMaster(uint64_t mfpTick) const noexcept;
    // First MFP cycle at the instant of master cycle c or after it.
    uint64_t toMfp(uint64_t masterCycle) const noexcept;

private:
    ymcore::MasterClock ym_;
};

// One MFP timer in "delay" mode, exact model of the MC68901 datasheet ("Timers"), as Hatari, Steem SSE and MiSTer
// play it (Indus, 11/11/2026 11:49). The main counter counts down once per prescaler period; when it reaches
// 0, it reloads from the data register and the interrupt fires.
// - The data register written while the timer runs only changes the reload value; written while it is stopped, it
//   loads the main counter too.
// - The control register at 0 stops the timer: the main counter keeps its value. Started again, it counts on from
//   there, unless the data register was written in between.
// - A change of prescaler while it runs: the counter keeps its value, its countdowns follow the new prescaler.
// The phase of the prescaler at start is not documented: TO CONFIRM (it shifts the first interrupt by less than one
// prescaler period, 81 µs at most).
// All members are noexcept and allocation-free: the engine drives its timers on the audio thread.
class MfpTimer {
public:
    // Power-on state: stopped, data register and main counter at 256, no interrupt pending.
    void reset() noexcept { *this = MfpTimer{}; }

    // The registers written at instant t (MFP cycles): data 1 to 256 (256 written as 0), prescaler index 0 to 7.
    // The interrupts before t must have been handled (nextFire() > t); otherwise the next one is brought to t + 1.
    void writeData(uint64_t t, uint16_t data) noexcept;
    void writeControl(uint64_t t, uint8_t prescaler) noexcept;
    // A setting as STYMREPL writes it (timerplay): the data register when it differs from the one held, then the
    // control register; a stopped setting writes the control register only (0).
    void write(uint64_t t, MfpSetting s) noexcept;

    // Running: a non-zero prescaler is in the control register. setting(): what is programmed, or a stopped setting.
    bool running() const noexcept { return prescaler_ != 0; }
    MfpSetting setting() const noexcept { return running() ? MfpSetting{prescaler_, data_} : MfpSetting{}; }
    // MFP cycle of the next interrupt; UINT64_MAX when stopped.
    uint64_t nextFire() const noexcept { return running() ? next_ : UINT64_MAX; }
    // The interrupt nextFire() has been served: move to the next one (one reload period later).
    void acknowledge() noexcept { next_ += uint64_t(kMfpPrescalers[prescaler_ & 7]) * data_; }
    // Countdowns left in the main counter while stopped (the next start's, 1 to 256).
    uint16_t heldCount() const noexcept { return counter_; }

private:
    uint8_t prescaler_ = 0;   // control register: prescaler index 0 to 7, 0 = stopped
    uint16_t data_ = 256;     // the data register (reload value), 1 to 256; 0 written = 256
    uint16_t counter_ = 256;  // the main counter while stopped
    uint64_t next_ = UINT64_MAX;  // MFP cycle of the next interrupt while running
};

// Replica of the AtariAudio 1.26 timer (Mk68901::Timer, delay mode): advanced once per host sample, it fires
// only one interrupt per sample even if several periods have elapsed in it. Used to reproduce the AtariAudio
// YM player bit for bit (oracle); never used by default.
class MfpTimerAtariAudio {
public:
    // State of YmRenderer::Load: timer enabled and unmasked, stopped, registers at 0.
    void reset(uint32_t hostRate) noexcept;
    // YmRenderer::SetTimer: control register then data register (prescaler = index 0-7, raw data).
    void write(uint8_t prescaler, uint8_t data) noexcept;
    // One host sample; true if the interrupt fires.
    bool tick() noexcept;

private:
    uint32_t host_ = 48000;  // host sample rate, Hz
    uint8_t control_ = 0;  // control register: prescaler index in bits 0-2, bit 3 = event mode
    uint8_t counter_ = 0;  // main counter (raw, 0 counts as 256 like the chip)
    uint8_t reload_ = 0;   // data register, raw byte as written
    uint32_t inner_ = 0;   // + MFP clock / prescaler per host sample; each host_ of it is one count of counter_
};

// Interrupt jitter (latency before the 68000 takes it): pseudo-random, uniform delay added to each write made by a
// timer routine. Deterministic: same seed, same sequence (STYM2149_SPEC.md §7).
// The real amplitude depends on the instruction being executed at the time of the interrupt: TO CONFIRM.
class IrqJitter {
public:
    // maxMasterCycles = 0: no jitter.
    void configure(uint32_t maxMasterCycles, uint64_t seed) noexcept {
        max_ = maxMasterCycles;
        state_ = seed ? seed : 0x9E3779B97F4A7C15ull;
    }
    // Delay in master cycles, between 0 and maxMasterCycles inclusive.
    uint32_t next() noexcept {
        if (max_ == 0) return 0;
        // xorshift64* (Vigna, 2016).
        state_ ^= state_ >> 12;
        state_ ^= state_ << 25;
        state_ ^= state_ >> 27;
        const uint64_t r = state_ * 0x2545F4914F6CDD1Dull;
        return uint32_t((r >> 32) % (uint64_t(max_) + 1));
    }

private:
    uint32_t max_ = 0;  // largest delay, in master cycles; 0 = jitter off
    uint64_t state_ = 0x9E3779B97F4A7C15ull;  // xorshift64* state, never 0 (golden-ratio constant as default seed)
};

// The ST's 68000 runs at 4 times the YM clock (8 MHz and 2 MHz; Hatari sound.c, "CPU freq / 4").
inline constexpr uint32_t cpuCyclesToYmMaster(uint32_t cpuCycles) noexcept { return (cpuCycles + 3) / 4; }

}  // namespace stym::ymengine
