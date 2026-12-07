// STYM2149 — ymio: Arkos Tracker songs played tick by tick
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Port of Arkos Tracker 3's song player (SongPlayer, ChannelPlayer, PsgPeriod, FpFloat, CellEffectsChecker,
// ExpressionBuilder, PsgPart::buildLowLevelCell, NumberUtil; Copyright (c) 2016-2024 Julien Nevo, MIT licence, see
// THIRD_PARTY.md). The order of the operations and the integer arithmetic are kept as they are.
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#include "ymio/ArkosPlayer.h"

#include <algorithm>
#include <cmath>

namespace stym::ymio {

namespace {

constexpr int kMaxSoftwarePeriod = 0xFFF;
constexpr int kMaxHardwarePeriod = 0xFFFF;

// NumberUtil::restrictWithLoop.
int restrictWithLoop(int n, int high) noexcept {  // wraps n into 0..high
    if (n > high) return n % (high + 1);
    if (n < 0) {
        const int positive = -n % (high + 1);
        return positive == 0 ? 0 : high + 1 - positive;
    }
    return n;
}

// A note out of range wraps around (0 to kArkosMaxNote) instead of being clamped, as in Arkos Tracker.
int correctNote(int note) noexcept { return restrictWithLoop(note, kArkosMaxNote); }

// The tone frequency in Hz of a PSG period: psgHz / 16 / period (the period is > 0, checked by the caller). The PSG's
// real divider. arkosPeriod below divides by 8 instead: note 45 gets 1 MHz / 8 / 440 = 284, which the PSG plays at
// 1 MHz / 16 / 284 = 220 Hz, the octave below the reference. Both are Arkos Tracker 3's own formulas (PsgPeriod and
// the pitch of its effects), kept as they are so that the periods match those Arkos Tracker writes.
double periodFrequency(int psgHz, int period) noexcept { return (1.0 / period) * (double(psgHz) / 16.0); }

// NumberUtil::calculateBalance.
std::pair<int, int> balance(int nb1, int nb2, int percent, int minimum, int maximum) noexcept {
    const double shelf1 = double(percent) * 2.0 / 100.0;
    const double shelf2 = 2.0 - shelf1;
    const bool addOnShelf1 = percent <= 50;
    const double lowestBalance = shelf1 <= shelf2 ? shelf1 : shelf2;
    const int lowestPeriod = std::min(nb1, nb2);
    int offset = lowestPeriod - int(lowestPeriod * lowestBalance);
    const int correction = (lowestPeriod - offset) < minimum ? minimum : 0;
    offset -= correction;
    return {std::min(maximum, nb1 + (addOnShelf1 ? offset : -offset)),
            std::min(maximum, nb2 + (addOnShelf1 ? -offset : offset))};
}

// A PSG instrument cell with its auto-spread applied, software and hardware sides sorted out (LowLevelPsgInstrumentCell).
struct LowCell {
    ArkosLink link = ArkosLink::NoSoftNoHard;
    int volume = 0, noise = 0;
    int softwarePeriod = 0, softwareArpeggio = 0, softwarePitch = 0;
    int ratio = 4, hardwareEnvelope = 8;
    int hardwarePeriod = 0, hardwareArpeggio = 0, hardwarePitch = 0;
    bool retrig = false;
    bool sid = false;
    int sidBalance = 50, sidLowVolume = 0, sidRatio = 2, sidArpeggio = 0, sidPitch = 0;
};

// The cell at an index of the instrument; past the end, an empty cell.
const ArkosPsgCell& cellAt(const ArkosInstrument& ins, int index) {
    static const ArkosPsgCell kEmpty{};
    return index >= 0 && size_t(index) < ins.cells.size() ? ins.cells[size_t(index)] : kEmpty;
}

// PsgPart::buildLowLevelCell: the cell played at an index, each field taken from its own auto-spread loop. The
// "primary" side is the software (tone) side for the links without hardware or with software leading, the hardware
// (envelope) side for the others; periods are clamped to 12 bits (tone) or 16 bits (envelope).
LowCell lowLevelCell(const ArkosInstrument& ins, int index) {
    LowCell out;
    if (index < 0 || size_t(index) >= ins.cells.size()) return out;  // the empty cell
    const ArkosPsgCell& original = ins.cells[size_t(index)];
    // PsgPart::determineValueInCellSlot: past an auto-spread loop's end, the cell of the loop that repeats there.
    auto from = [&](ArkosSection s) -> const ArkosPsgCell& {
        const ArkosLoop& l = ins.spread[size_t(s)];
        if (!l.looping || index <= l.end) return original;
        return cellAt(ins, ((index - l.start) % l.length()) + l.start);
    };
    const ArkosLink link = from(ArkosSection::SoundType).link;
    const ArkosPsgCell& env = from(ArkosSection::Envelope);
    const int pPeriod = from(ArkosSection::PrimaryPeriod).primaryPeriod;
    const int pArp = from(ArkosSection::PrimaryArpeggioNoteInOctave).primaryArpeggioNoteInOctave +
                     from(ArkosSection::PrimaryArpeggioOctave).primaryArpeggioOctave * 12;
    const int pPitch = from(ArkosSection::PrimaryPitch).primaryPitch;
    const int sPeriod = from(ArkosSection::SecondaryPeriod).secondaryPeriod;
    const int sArp = from(ArkosSection::SecondaryArpeggioNoteInOctave).secondaryArpeggioNoteInOctave +
                     from(ArkosSection::SecondaryArpeggioOctave).secondaryArpeggioOctave * 12;
    const int sPitch = from(ArkosSection::SecondaryPitch).secondaryPitch;
    out.link = link;
    out.volume = env.volume;
    out.noise = from(ArkosSection::Noise).noise;
    out.ratio = env.ratio;
    out.hardwareEnvelope = env.hardwareEnvelope;
    out.retrig = env.retrig;
    const ArkosPsgCell& sid = from(ArkosSection::SidIsActivated);
    out.sid = sid.sid;
    out.sidRatio = sid.sidRatio;
    out.sidBalance = from(ArkosSection::SidBalancePercent).sidBalancePercent;
    out.sidLowVolume = from(ArkosSection::SidLowShelfVolume).sidLowShelfVolume;
    out.sidArpeggio = from(ArkosSection::SidArpeggio).sidArpeggio;
    out.sidPitch = from(ArkosSection::SidPitch).sidPitch;
    const bool software = link == ArkosLink::NoSoftNoHard || link == ArkosLink::SoftOnly;
    if (software || link == ArkosLink::SoftToHard || link == ArkosLink::SoftAndHard) {
        out.softwarePeriod = std::clamp(pPeriod, 0, kMaxSoftwarePeriod);
        out.softwareArpeggio = pArp;
        out.softwarePitch = pPitch;
        out.hardwarePeriod = std::clamp(sPeriod, 0, kMaxHardwarePeriod);
        out.hardwareArpeggio = sArp;
        out.hardwarePitch = sPitch;
    } else {
        out.hardwarePeriod = std::clamp(pPeriod, 0, kMaxHardwarePeriod);
        out.hardwareArpeggio = pArp;
        out.hardwarePitch = pPitch;
        out.softwarePeriod = std::clamp(sPeriod, 0, kMaxSoftwarePeriod);
        out.softwareArpeggio = sArp;
        out.softwarePitch = sPitch;
    }
    return out;
}

// CellEffectsChecker::correctEffects: an effect that repeats a kind already given, or that comes before a reset (or
// that the rules forbid), is dropped.
std::array<ArkosEffect, kArkosEffects> correctEffects(const ArkosCell& cell) {
    std::array<ArkosEffect, kArkosEffects> fx = cell.effects;
    std::array<bool, kArkosEffects> drop{};
    int resetIndex = -1;
    for (int k = 0; k < kArkosEffects; ++k)
        if (fx[size_t(k)].fx == ArkosFx::Reset) {
            resetIndex = k;
            break;
        }
    for (int k = 0; k < resetIndex; ++k)
        if (fx[size_t(k)].fx != ArkosFx::None) drop[size_t(k)] = true;
    const bool note = cell.note >= 0, instrument = cell.instrument >= 0;
    int setVolume = 0, volumeSlide = 0, pitch = 0, pitchTable = 0, arpeggio = 0, reset = 0, legato = 0, forceArp = 0,
        forceInstrument = 0, forcePitch = 0;
    for (int k = 0; k < kArkosEffects; ++k) {
        const ArkosEffect& e = fx[size_t(k)];
        const bool zero = e.value == 0;
        const bool resetFound = reset > 0;
        const bool zeroAfterReset = resetFound && zero;
        bool error = false;
        switch (e.fx) {
        case ArkosFx::None: continue;
        case ArkosFx::Legato: error = legato++ > 0; break;
        case ArkosFx::Reset: error = reset++ > 0; break;
        case ArkosFx::Volume: error = setVolume++ > 0 || volumeSlide > 0 || reset > 0; break;
        case ArkosFx::VolumeIn:
        case ArkosFx::VolumeOut: error = volumeSlide++ > 0 || zeroAfterReset; break;
        case ArkosFx::Arpeggio3Notes:
        case ArkosFx::Arpeggio4Notes:
        case ArkosFx::ArpeggioTable: error = arpeggio++ > 0 || forceArp > 0 || zeroAfterReset; break;
        case ArkosFx::PitchDown:
        case ArkosFx::PitchUp:
        case ArkosFx::FastPitchDown:
        case ArkosFx::FastPitchUp:
        case ArkosFx::PitchGlide: {
            const bool glide = e.fx == ArkosFx::PitchGlide;
            error = pitch++ > 0 || zeroAfterReset || (resetFound && glide) || (note && instrument && glide) ||
                    (note && instrument && zero) || (note && !instrument && zero && glide);
            break;
        }
        case ArkosFx::PitchTable: error = pitchTable++ > 0 || forcePitch > 0 || zeroAfterReset; break;
        case ArkosFx::ForceArpeggioSpeed: error = forceArp++ > 0 || zeroAfterReset; break;
        case ArkosFx::ForceInstrumentSpeed: error = forceInstrument++ > 0 || zeroAfterReset; break;
        case ArkosFx::ForcePitchTableSpeed: error = forcePitch++ > 0 || zeroAfterReset; break;
        }
        if (error) drop[size_t(k)] = true;
    }
    for (int k = 0; k < kArkosEffects; ++k)
        if (drop[size_t(k)]) fx[size_t(k)] = {};
    return fx;
}

}  // namespace

// PsgPeriod: the PSG period of a note (clamped to 0..kArkosMaxNote). The reference pitch (440 Hz by default) is the
// 10th note of octave 3, note 45; the reference is narrowed to float and the divider is psgHz / 8, both as in Arkos
// Tracker.
int arkosPeriod(int psgHz, double referenceHz, int note) noexcept {
    note = std::clamp(note, 0, kArkosMaxNote);
    const double divider = double(psgHz) / 8.0;
    const int octave = note / 12 - 3;
    const int inOctave = note % 12 + 1;
    const double frequency = double(float(referenceHz)) * std::pow(2.0, double(octave) + (double(inOctave) - 10.0) / 12.0);
    return int(std::round(divider / frequency));
}

double arkosSampleRate(int samplePlayerHz, double referenceHz, int note, int pitchOffset) noexcept {
    // TemperedScaleUtil::getSampleFrequency (in float), less the pitch; the step of PsgStreamGenerator::prepareSample.
    float pitchHz = float((float(referenceHz) / 32.0) * std::pow(2.0, (double(note) - 12.0) / 12.0));
    pitchHz -= float(int16_t(uint16_t(pitchOffset)));
    if (referenceHz <= 0) return 0;
    return double(samplePlayerHz) * double(pitchHz) / double(float(referenceHz));
}

// ChannelPlayer of Arkos Tracker 3.
struct ArkosPlayer::Channel {
    const ArkosSong* song = nullptr;
    const ArkosSubsong* sub = nullptr;
    int index = 0;
    int psgHz = 1'000'000;
    double referenceHz = 440;
    int samplePlayerHz = 8000;

    // Inline arpeggio (Expression with one value 0, speed 0).
    struct Inline {
        std::vector<int> values{0};
        int loopStart = 0, end = 0, speed = 0;
    } inlineArp;

    int newNote = -1;
    bool newCell = false;
    int baseNote = 0, trackNote = 0, noise = 0;
    bool soundOpen = false;
    Fp trackPitch, trackPitchSlide, trackVolume, trackVolumeSlide;
    bool glideActive = false;
    uint16_t glideGoal = 0, glideFinalPitch = 0, glideInitial = 0;
    bool glideIncreasing = false;
    int pitchFromTable = 0;
    int instrument = -1;  // -1: none
    int volume = 0;       // instrument's volume (0-15) or 16 (envelope)
    int instrumentLine = 0, instrumentTick = 0;
    int forcedInstrumentSpeed = -1;
    int hardwareEnvelope = 8;
    bool hardwareRetrig = false;
    int hardwarePeriod = 0, softwarePeriod = 0;
    bool useInline = false;
    int tableArp = -1;
    int arpStep = 0, arpTick = 0, arpSpeed = 0, arpEnd = 0, arpLoop = 0, forcedArpSpeed = -1;
    int pitchTable = -1;
    int pitchStep = 0, pitchTick = 0, pitchSpeed = 0, pitchEnd = 0, pitchLoop = 0, forcedPitchSpeed = -1;
    bool sid = false;
    int sidHigh = 0, sidLow = 0, sidLowVolume = 0;
    // Sample instrument.
    bool sampleRestarted = false;

    Channel() { trackVolume.set(15); }

    const ArkosInstrument* instrumentOf(int id) const noexcept {
        return id >= 0 && size_t(id) < song->instruments.size() ? &song->instruments[size_t(id)] : nullptr;
    }
    static const ArkosExpression* expression(const std::vector<ArkosExpression>& list, int id) noexcept {
        return id >= 0 && size_t(id) < list.size() ? &list[size_t(id)] : nullptr;
    }
    int expressionId(bool arpeggio, int number) const noexcept {
        const auto& list = arpeggio ? song->arpeggios : song->pitches;
        return number >= 0 && size_t(number) < list.size() ? number : -1;
    }
    static int expressionValue(const ArkosExpression* e, int index) noexcept {
        if (!e) return 0;
        if (index < e->shift) return 0;
        const int k = index - e->shift;
        return k < int(e->values.size()) ? e->values[size_t(k)] : 0;
    }

    void stop() {
        instrument = -1;
        tableArp = -1;
        pitchTable = -1;
        setVolume(15);
        resetInline();
    }

    void setVolume(int v) {
        trackVolume.set(uint16_t(v));
        trackVolumeSlide.reset();
    }

    void resetInline() {
        inlineArp = Inline{};
        arpSpeed = 0;
        arpStep = 0;
        arpTick = 0;
    }

    void updateArpeggioMetadata(bool resetSpeed) {
        if (resetSpeed) forcedArpSpeed = -1;
        if (useInline) {
            arpLoop = inlineArp.loopStart;
            arpEnd = inlineArp.end;
            arpSpeed = inlineArp.speed;
        } else {
            const ArkosExpression* e = expression(song->arpeggios, tableArp);
            arpLoop = e ? e->loopStart + e->shift : 0;
            arpEnd = e ? e->end + e->shift : 0;
            arpSpeed = e ? e->speed : 0;
        }
        if (forcedArpSpeed >= 0) arpSpeed = forcedArpSpeed;
    }

    void updatePitchMetadata(bool resetSpeed) {
        if (resetSpeed) forcedPitchSpeed = -1;
        const ArkosExpression* e = expression(song->pitches, pitchTable);
        pitchLoop = e ? e->loopStart + e->shift : 0;
        pitchEnd = e ? e->end + e->shift : 0;
        pitchSpeed = e ? e->speed : 0;
        if (forcedPitchSpeed >= 0) pitchSpeed = forcedPitchSpeed;
    }

    int readArpeggioAndAdvance() {
        updateArpeggioMetadata(false);
        if (arpStep > arpEnd) arpStep = 0;
        const int v = useInline ? (arpStep < int(inlineArp.values.size()) ? inlineArp.values[size_t(arpStep)] : 0)
                                : expressionValue(expression(song->arpeggios, tableArp), arpStep);
        if (++arpTick > arpSpeed) {
            arpTick = 0;
            if (++arpStep > arpEnd) arpStep = arpLoop;
        }
        return v;
    }

    int readPitchTableAndAdvance() {
        updatePitchMetadata(false);
        if (pitchStep > pitchEnd) pitchStep = 0;
        const int v = expressionValue(expression(song->pitches, pitchTable), pitchStep);
        if (++pitchTick > pitchSpeed) {
            pitchTick = 0;
            if (++pitchStep > pitchEnd) pitchStep = pitchLoop;
        }
        return v;
    }

    bool sampleInstrument() const noexcept {
        const ArkosInstrument* i = instrumentOf(instrument);
        return i && i->sample;
    }

    void readCell(const ArkosCell& cell, int transposition) {
        const std::array<ArkosEffect, kArkosEffects> effects = correctEffects(cell);
        bool glide = false;
        for (const ArkosEffect& e : effects) {
            if (e.fx == ArkosFx::PitchGlide) {
                trackPitchSlide.fromDigits(e.value);
                glideActive = true;
                glide = true;
                break;
            }
        }
        if (cell.note >= 0) {
            const int note = cell.note + transposition;
            newNote = note;
            if (glide) {
                int goal, base;
                if (!sampleInstrument()) {
                    goal = arkosPeriod(psgHz, referenceHz, note);
                    base = arkosPeriod(psgHz, referenceHz, baseNote);
                } else {
                    base = int(float((float(referenceHz) / 32.0) * std::pow(2.0, (double(note) - 12.0) / 12.0)));
                    goal = int(float((float(referenceHz) / 32.0) * std::pow(2.0, (double(baseNote) - 12.0) / 12.0)));
                }
                glideFinalPitch = uint16_t(goal - base);
                glideGoal = uint16_t(goal);
                const uint16_t basePitched = uint16_t(unsigned(base) + trackPitch.i);
                glideInitial = uint16_t(base);
                glideIncreasing = goal >= int(basePitched);
            } else {
                baseNote = note;
                trackPitch.reset();
                trackPitchSlide.reset();
                glideActive = false;
                if (cell.instrument >= 0) {
                    trackVolumeSlide.reset();
                    updateArpeggioMetadata(true);
                    arpStep = 0;
                    arpTick = 0;
                    updatePitchMetadata(true);
                    pitchStep = 0;
                    pitchTick = 0;
                    instrumentLine = 0;
                    instrumentTick = 0;
                    instrument = instrumentOf(cell.instrument) ? cell.instrument : -1;
                    if (!sampleInstrument()) {
                        forcedInstrumentSpeed = -1;
                    } else {
                        sampleRestarted = true;
                        noise = 0;
                        soundOpen = false;
                        volume = 0;
                    }
                }
            }
        }
        for (const ArkosEffect& e : effects) {
            switch (e.fx) {
            case ArkosFx::Volume: setVolume(e.value); break;
            case ArkosFx::VolumeIn: trackVolumeSlide.fromDigits(e.value); break;
            case ArkosFx::VolumeOut:
                trackVolumeSlide.fromDigits(e.value);
                trackVolumeSlide.negate();
                break;
            case ArkosFx::PitchUp:
            case ArkosFx::FastPitchUp:
                trackPitchSlide.fromDigits(e.fx == ArkosFx::FastPitchUp ? int(unsigned(e.value) << 4) : e.value);
                trackPitchSlide.negate();
                glideActive = false;
                break;
            case ArkosFx::PitchDown:
            case ArkosFx::FastPitchDown:
                trackPitchSlide.fromDigits(e.fx == ArkosFx::FastPitchDown ? int(unsigned(e.value) << 4) : e.value);
                glideActive = false;
                break;
            case ArkosFx::PitchTable:
                pitchTable = expressionId(false, e.value);
                pitchStep = 0;
                pitchTick = 0;
                updatePitchMetadata(true);
                break;
            case ArkosFx::Reset:
                trackVolume.set(uint16_t(15 - (unsigned(e.value) & 0xF)));
                trackVolumeSlide.reset();
                trackPitchSlide.reset();
                resetInline();
                tableArp = expressionId(true, 0);
                useInline = false;
                pitchTable = expressionId(false, 0);
                pitchStep = 0;
                pitchTick = 0;
                pitchSpeed = 0;
                pitchEnd = 0;
                pitchLoop = 0;
                break;
            case ArkosFx::ForceInstrumentSpeed: forcedInstrumentSpeed = e.value; break;
            case ArkosFx::ForceArpeggioSpeed: forcedArpSpeed = e.value; break;
            case ArkosFx::ForcePitchTableSpeed: forcedPitchSpeed = e.value; break;
            case ArkosFx::Arpeggio3Notes:
                resetInline();
                inlineArp.values = {0, (e.value >> 4) & 0xF, e.value & 0xF};
                inlineArp.loopStart = 0;
                inlineArp.end = 2;
                useInline = true;
                forcedArpSpeed = -1;
                break;
            case ArkosFx::Arpeggio4Notes:
                resetInline();
                inlineArp.values = {0, (e.value >> 8) & 0xF, (e.value >> 4) & 0xF, e.value & 0xF};
                inlineArp.loopStart = 0;
                inlineArp.end = 3;
                useInline = true;
                forcedArpSpeed = -1;
                break;
            case ArkosFx::ArpeggioTable:
                useInline = false;
                tableArp = expressionId(true, e.value);
                arpStep = 0;
                arpTick = 0;
                updateArpeggioMetadata(true);
                break;
            default: break;
            }
        }
    }

    void setGlideComplete() {
        trackPitch.set(glideFinalPitch);
        glideActive = false;
        trackPitchSlide.set(0);
    }

    void trailing(bool withinLine) {
        const int arp = readArpeggioAndAdvance();
        trackNote = correctNote(baseNote + arp);
        if (withinLine) {
            if (glideActive) {
                if (glideIncreasing) trackPitch.add(trackPitchSlide);
                else trackPitch.sub(trackPitchSlide);
                const uint16_t current = uint16_t(glideInitial + trackPitch.i);
                if (current == glideGoal) setGlideComplete();
                else if (glideGoal > current) {
                    if (!glideIncreasing) setGlideComplete();
                } else if (glideIncreasing) {
                    setGlideComplete();
                }
            }
            if (!glideActive) trackPitch.add(trackPitchSlide);
            trackVolume.add(trackVolumeSlide);
            trackVolume.clampTo(15);
        }
        pitchFromTable = readPitchTableAndAdvance();
    }

    void sidPeriods(const LowCell& c, int period) {
        const ArkosSidCapability& cap = sub->sid;
        const unsigned ratio = unsigned(c.sidRatio);
        const bool carry = ratio == 0 ? false : (unsigned(period) & (1u << (ratio - 1u))) != 0;
        int divided = int(unsigned(period) / (1u << ratio)) + (carry ? 1 : 0);
        double frequency = periodFrequency(psgHz, divided);
        if (c.sidArpeggio != 0) {
            frequency *= std::pow(2, c.sidArpeggio / 12.0);
            divided = int((psgHz / 16.0) / frequency);
        }
        divided = std::clamp(divided - c.sidPitch, 0, 65535);
        const int high = divided / 2;
        const int low = high + ((divided & 1) ? 1 : 0);
        const auto [h, l] = balance(high, low, c.sidBalance, cap.minimumPeriod, cap.maximumPeriod);
        sidHigh = h;
        sidLow = l;
        sidLowVolume = c.sidLowVolume;
    }

    void playPsgFrame(bool newNotePlayed) {
        const ArkosInstrument* ins = instrumentOf(instrument);
        int speed = 0;
        ArkosLoop loop;
        bool instrumentRetrig = false;
        LowCell c;
        if (ins) {
            speed = ins->speed;
            loop = ins->loop;
            instrumentRetrig = ins->retrig;
            c = lowLevelCell(*ins, instrumentLine);
        }
        hardwareRetrig = newNotePlayed && instrumentTick == 0 && instrumentRetrig;
        noise = c.noise;
        const ArkosLink link = c.link;
        sid = c.sid;
        soundOpen = link != ArkosLink::HardOnly && link != ArkosLink::NoSoftNoHard;
        if (link == ArkosLink::NoSoftNoHard || link == ArkosLink::SoftOnly) volume = c.volume;
        if (link == ArkosLink::SoftAndHard || link == ArkosLink::SoftToHard || link == ArkosLink::HardOnly ||
            link == ArkosLink::HardToSoft) {
            volume = 16;
            hardwareEnvelope = c.hardwareEnvelope;
            if (!hardwareRetrig) hardwareRetrig = c.retrig && instrumentTick == 0;
        }
        if (link == ArkosLink::SoftOnly || link == ArkosLink::SoftAndHard || link == ArkosLink::SoftToHard ||
            (link == ArkosLink::NoSoftNoHard && sid)) {
            if (c.softwarePeriod != 0) {
                softwarePeriod = c.softwarePeriod;
            } else {
                const int note = correctNote(trackNote + c.softwareArpeggio);
                softwarePeriod = arkosPeriod(psgHz, referenceHz, note);
                softwarePeriod += int16_t(trackPitch.i);
                softwarePeriod -= pitchFromTable;
                softwarePeriod -= c.softwarePitch;
            }
        }
        if (link == ArkosLink::SoftToHard) {
            const int ratio = c.ratio;
            hardwarePeriod = softwarePeriod >> ratio;
            if (ratio > 0 && ((softwarePeriod >> (ratio - 1)) & 1) != 0) ++hardwarePeriod;
            hardwarePeriod -= c.hardwarePitch;
        } else if (link == ArkosLink::HardOnly || link == ArkosLink::HardToSoft || link == ArkosLink::SoftAndHard) {
            if (c.hardwarePeriod != 0) {
                hardwarePeriod = c.hardwarePeriod;
            } else {
                hardwarePeriod = arkosPeriod(psgHz, referenceHz, trackNote + c.hardwareArpeggio);
                hardwarePeriod += int16_t(trackPitch.i);
                hardwarePeriod -= pitchFromTable;
                hardwarePeriod -= c.hardwarePitch;
            }
        }
        if (link == ArkosLink::HardToSoft) {
            softwarePeriod = hardwarePeriod << c.ratio;
            softwarePeriod -= c.softwarePitch;
        }
        softwarePeriod = restrictWithLoop(softwarePeriod, kMaxSoftwarePeriod);
        hardwarePeriod = restrictWithLoop(hardwarePeriod, kMaxHardwarePeriod);
        if (volume <= 15) volume = std::max(volume - (15 - int(trackVolume.i)), 0);
        if (sid) {
            const bool hard = link == ArkosLink::HardOnly || link == ArkosLink::HardToSoft;
            sidPeriods(c, hard ? hardwarePeriod : softwarePeriod);
        }
        const int currentSpeed = forcedInstrumentSpeed >= 0 ? forcedInstrumentSpeed : speed;
        if (++instrumentTick > currentSpeed) {
            instrumentTick = 0;
            if (++instrumentLine > loop.end) {
                if (loop.looping) {
                    instrumentLine = loop.start;
                } else {
                    instrumentLine = 0;
                    instrument = -1;
                }
            }
        }
    }
};

ArkosPlayer::ArkosPlayer(const ArkosSong& song, int subsong)
    : song_(song), sub_(song.subsongs.at(size_t(std::clamp(subsong, 0, int(song.subsongs.size()) - 1)))) {
    const int channels = sub_.channels();
    channels_.resize(size_t(channels));
    for (int c = 0; c < channels; ++c) {
        Channel& ch = channels_[size_t(c)];
        ch.song = &song_;
        ch.sub = &sub_;
        ch.index = c;
        const ArkosPsg& psg = sub_.psgs[size_t(c / kArkosChannelsPerPsg)];
        ch.psgHz = psg.frequencyHz;
        ch.referenceHz = psg.referenceHz;
        ch.samplePlayerHz = psg.samplePlayerHz;
        ch.stop();  // the exports play with the sounds stopped first
    }
    out_.resize(sub_.psgs.size());
    for (ArkosPsgTick& p : out_) {
        p.reg[7] = 0x3F;
        p.reg[13] = 8;
    }
    chTick_.resize(size_t(channels));
    // DetermineSpeed at the first line: the initial speed, or the speed track's cell there.
    speed_ = sub_.initialSpeed;
}

ArkosPlayer::~ArkosPlayer() = default;

// Reads the line at line_ of the current position: the speed track (a non-zero value sets the speed), each channel's
// cell (empty cells leave the channel as it is; the position's transposition is added to the note) and the event
// track. A note with a pitch glide does not restart the instrument.
void ArkosPlayer::readLine() {
    const ArkosPosition& pos = sub_.positions[size_t(position_)];
    const ArkosPattern* pat =
        pos.pattern >= 0 && size_t(pos.pattern) < sub_.patterns.size() ? &sub_.patterns[size_t(pos.pattern)] : nullptr;
    auto special = [&](const std::vector<ArkosSpecialTrack>& tracks, int index) {
        return index >= 0 && size_t(index) < tracks.size() ? tracks[size_t(index)].at(line_) : 0;
    };
    if (pat) {
        const int sp = special(sub_.speedTracks, pat->speedTrack);
        if (sp != 0) speed_ = sp;
    }
    for (size_t c = 0; c < channels_.size(); ++c) {
        if (!pat || c >= pat->tracks.size()) continue;
        const int t = pat->tracks[c];
        if (t < 0 || size_t(t) >= sub_.tracks.size()) continue;
        const ArkosCell& cell = *sub_.tracks[size_t(t)].at(line_);
        if (cell.empty()) continue;
        Channel& ch = channels_[c];
        ch.newCell = true;
        ArkosChannelTick& k = chTick_[c];
        k.cell = true;
        ch.readCell(cell, pos.transposition(int(c)));
        k.note = ch.newNote;
        if (cell.note >= 0) {
            for (const ArkosEffect& e : correctEffects(cell))
                if (e.fx == ArkosFx::PitchGlide) k.glide = true;
            k.instrument = cell.instrument >= 0 && !k.glide;
        }
    }
    event_ = pat ? special(sub_.eventTracks, pat->eventTrack) : 0;
}

// After each tick: a line lasts speed_ ticks and a position lasts its height in lines; past sub_.end (or the last
// position) the song goes back to loopStart and loops_ grows by one.
void ArkosPlayer::advance() {
    const int height = sub_.positions[size_t(position_)].height;
    if (++tick_ >= speed_) {
        tick_ = 0;
        if (++line_ >= height) {
            line_ = 0;
            ++position_;
        }
        if (position_ > sub_.end || position_ >= int(sub_.positions.size())) {
            position_ = std::clamp(sub_.loopStart, 0, int(sub_.positions.size()) - 1);
            line_ = 0;
            ++loops_;
        }
    }
}

// One player tick (one frame): a new line is read on its first tick; then each channel runs its trailing effects and
// plays its instrument frame (a sample, or a PSG cell turned into registers). An event on the event track also starts
// a digidrum, the sample instrument of that number at volume 15, on the digidrum channel. The registers follow
// SongPlayer::fillWithChannelResult: R7 has its tone and noise bits cleared for an open channel, and the envelope
// registers come from the last channel at volume 16. advance() moves the song on afterwards.
ArkosTick ArkosPlayer::tick() {
    ArkosTick t;
    t.position = position_;
    t.line = line_;
    const bool first = tick_ == 0;
    const bool withinLine = tick_ < speed_;
    t.rowStart = first;
    for (ArkosChannelTick& k : chTick_) k = ArkosChannelTick{};
    for (Channel& ch : channels_) {
        ch.newNote = -1;
        ch.newCell = false;
    }
    event_ = 0;
    if (first) readLine();
    t.speed = speed_;
    t.event = event_;
    // The digidrum of the event track: the sample instrument numbered by the event, on the digidrum channel.
    const ArkosInstrument* digi = nullptr;
    if (event_ > 0 && size_t(event_) < song_.instruments.size() && song_.instruments[size_t(event_)].sample)
        digi = &song_.instruments[size_t(event_)];
    for (size_t c = 0; c < channels_.size(); ++c) {
        Channel& ch = channels_[c];
        ch.trailing(withinLine);
        ArkosChannelTick& k = chTick_[c];
        k.playing = ch.instrument;
        const ArkosInstrument* ins = ch.instrumentOf(ch.instrument);
        if (ins && ins->sample) {
            // playSampleInstrumentFrame: the sample at the track's volume and the note's rate, less the pitch.
            k.sample.instrument = ch.instrument;
            k.sample.start = ch.sampleRestarted;
            k.sample.loop = ins->sampleLoop.looping;
            k.sample.volume = std::max(0, int(ch.trackVolume.i));
            k.sample.rate = arkosSampleRate(ch.samplePlayerHz, ch.referenceHz, ch.trackNote, ch.trackPitch.i);
            ch.sampleRestarted = false;
        } else {
            ch.playPsgFrame(ch.newNote >= 0);
            k.sid = ch.sid;
            k.sidHigh = ch.sidHigh;
            k.sidLow = ch.sidLow;
            k.sidLowVolume = ch.sidLowVolume;
        }
        if (digi && int(c) == sub_.digiChannel) {
            k.sample.instrument = event_;
            k.sample.start = true;
            k.sample.priority = true;
            k.sample.loop = false;
            k.sample.volume = 15;
            k.sample.rate = arkosSampleRate(ch.samplePlayerHz, ch.referenceHz, digi->digiNote);
        }
        // SongPlayer::fillWithChannelResult.
        ArkosPsgTick& p = out_[c / kArkosChannelsPerPsg];
        const int ci = int(c % kArkosChannelsPerPsg);
        p.reg[size_t(ci * 2)] = uint8_t(ch.softwarePeriod & 0xFF);
        p.reg[size_t(ci * 2 + 1)] = uint8_t((ch.softwarePeriod >> 8) & 0xFF);
        const bool isNoise = ch.noise > 0;
        if (isNoise) p.reg[6] = uint8_t(ch.noise);
        if (isNoise) p.reg[7] = uint8_t(p.reg[7] & ~(1 << (ci + 3)));
        else p.reg[7] = uint8_t(p.reg[7] | (1 << (ci + 3)));
        if (ch.soundOpen) p.reg[7] = uint8_t(p.reg[7] & ~(1 << ci));
        else p.reg[7] = uint8_t(p.reg[7] | (1 << ci));
        p.reg[size_t(8 + ci)] = uint8_t(ch.volume);
        // The envelope of the last channel that plays it; its retrig stays until a channel plays the envelope again.
        if (ch.volume == 16) {
            p.reg[11] = uint8_t(ch.hardwarePeriod & 0xFF);
            p.reg[12] = uint8_t((ch.hardwarePeriod >> 8) & 0xFF);
            p.reg[13] = uint8_t(ch.hardwareEnvelope);
            p.retrig = ch.hardwareRetrig;
        }
    }
    t.psgs = out_;
    t.ch = chTick_;
    advance();
    return t;
}

}  // namespace stym::ymio
