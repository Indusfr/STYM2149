// STYM2149 — ymio: reading XM modules
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Fasttracker II XM 1.04 format, from its public description ("The XM module format description for XM files
// version $0104", Mr.H / Triton, 1995): "Extended Module:" header, order table, packed patterns (flag byte with
// bit 7, or five bytes), instruments (table from notes to samples, envelopes ignored here) and 8 or 16-bit
// delta-coded samples. Bounded reading: a cut or inconsistent file is refused, except the data of the last sample,
// kept up to the end of the file (a common case) and flagged.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace stym::ymio {

inline constexpr int kXmMaxChannels = 64;  // 32 for Fasttracker II; more recent trackers go up to 64
// Bounds of the reader (the format's own limits): a file beyond them is refused.
inline constexpr int kXmMaxPatterns = 256;
inline constexpr int kXmMaxInstruments = 128;
inline constexpr int kXmMaxSamples = 16;  // per instrument
inline constexpr int kXmMaxRows = 256;
inline constexpr uint8_t kXmKeyOff = 97;  // note 97: release; 1 to 96: C-0 to B-7

// One cell of a pattern (one row of one channel), with the values of the file as they are.
struct XmCell {
    uint8_t note = 0;        // 0: nothing; 1-96; 97: release
    uint8_t instrument = 0;  // 0: nothing; 1-128
    uint8_t volume = 0;      // volume column (0x10-0x50: volume 0-64; beyond, effects)
    uint8_t effect = 0;      // 0-35 (0-9, then A = 10 … Z = 35)
    uint8_t param = 0;  // effect parameter, 0-255
    // An effect of the module's own format (an S3M or OKT module) that has no XM effect the import
    // renders: 1 + its index into XmModule::foreignEffects, the effect column then empty; 0: none.
    uint8_t foreign = 0;
    bool operator==(const XmCell&) const = default;
};

// One pattern; an empty pattern of the file (no packed data) holds empty cells.
struct XmPattern {
    int rows = 64;  // 1-256
    std::vector<XmCell> cells;  // row by row, rows × channels
};

// One sample of an instrument. Loop type 3 becomes "no loop"; once the data are decoded, the loop is bounded to them
// and a loop of length 0 becomes "no loop" too.
struct XmSample {
    std::string name;
    uint32_t loopStart = 0, loopLength = 0;  // in frames
    uint8_t volume = 64;                     // 0-64
    int8_t finetune = 0;                     // -128 to 127: 1/128 of a semitone
    uint8_t loopType = 0;                    // 0: no loop, 1: forward, 2: ping-pong
    bool sixteenBit = false;  // stored as 16-bit deltas in the file
    uint8_t panning = 128;  // 0-255, left to right
    int8_t relativeNote = 0;  // semitones added to the played note
    bool adpcm = false;       // ModPlug ADPCM compression: data not read
    std::vector<int16_t> data;  // decoded frames, at 16-bit scale (8 bits × 256)
};

// One instrument: only its name, its samples and the sample of each note are kept.
struct XmInstrument {
    std::string name;
    std::array<uint8_t, 96> keymap{};  // note 1-96 → sample of the instrument (index from 0 into `samples`)
    std::vector<XmSample> samples;
};

// The module as read from the file, converted afterwards by plugincore's importXm. Order entries that name a missing
// pattern are set to 0.
struct XmModule {
    std::string name, tracker;
    uint16_t version = 0x0104;  // from the header; 0x0104 is the only layout read
    int channels = 0;  // 1 to kXmMaxChannels
    int restart = 0;     // entry of the order table where the song restarts
    bool linear = true;  // linear frequency table (otherwise Amiga)
    int tempo = 6;       // ticks per row
    int bpm = 125;       // tick rate: a tick lasts 2.5 / bpm seconds
    // Rate of the C-4 of a sample without relative note or fine tune: 8363 Hz in an XM; in a MOD (ymio/Mod.h), the
    // Amiga PAL rate of period 428.
    double c4Hz = 8363;
    // Pan of each channel at the start, 0-255 (a MOD: the Amiga's L R R L); empty: 128 for all. In an XM an instrument
    // sets the pan of its sample; a MOD has no sample pan (samplePanning false), the channel keeps its own.
    std::vector<uint8_t> channelPan;
    bool samplePanning = true;  // see channelPan
    std::vector<uint8_t> order;  // order table (song length)
    std::vector<XmPattern> patterns;  // indexed by the order table
    std::vector<XmInstrument> instruments;
    bool truncatedSamples = false;  // sample data cut by the end of the file
    // Names of the effects of the module's own format kept out of the XM shape ("Exx", "S1x"…), counted by the import
    // with that name where they are played (XmCell::foreign), and lines the reader adds to the import's alert (AdLib
    // instruments of an S3M module…).
    std::vector<std::string> foreignEffects;
    std::vector<std::string> notes;  // the reader's lines for the alert

    // The XmCell::foreign value of an effect of the module's format, its name added on first use (255 names at most;
    // beyond, 0).
    uint8_t foreignEffect(const std::string& effect) {
        for (size_t i = 0; i < foreignEffects.size(); ++i)
            if (foreignEffects[i] == effect) return uint8_t(i + 1);
        if (foreignEffects.size() >= 255) return 0;
        foreignEffects.push_back(effect);
        return uint8_t(foreignEffects.size());
    }

    // No bound check: pattern, row and channel must be in range.
    const XmCell& cell(int pattern, int row, int channel) const {
        return patterns[size_t(pattern)].cells[size_t(row * channels + channel)];
    }
};

// Either a module, or no module and the reason shown to the user in the "XM not imported" alert.
struct XmParseResult {
    std::optional<XmModule> module;
    std::string error;
};

// Reads a whole XM file held in memory. Pure function, no shared state.
XmParseResult parseXm(std::span<const uint8_t> file);

}  // namespace stym::ymio
