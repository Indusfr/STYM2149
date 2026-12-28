// STYM2149 — ymio: standard MIDI files (SMF), reading formats 0 and 1 and writing format 1
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Standard MIDI File (SMF, big-endian chunks "MThd" and "MTrk") reading and writing, for the MIDI import and export of
// the sequencer. ("The prototype" below is the author's HTML/JavaScript prototype of STYM2149, which this code
// was ported from; it is not part of the repository.)
//
// Reading: the prototype's parseMidiFile, with bounds. Only notes count: a note on (velocity > 0) opens the note of
// its channel and pitch (a note already open is replaced), a note off or a note on of velocity 0 closes it; notes
// still open at the end of the track are lost. The first tempo of the file (meta 0x51) gives the BPM, rounded and
// clamped to 20-300 (120 without tempo). Running status is followed; controllers, pressure, program changes, pitch
// bend, meta and SysEx are skipped, except the track name (meta 0x03), kept as the name of the channels of the
// track's notes. Notes are stored in the order in which they close, track after track. Refused:
// missing header, SMPTE or zero division.
// Bounds: a track stops at the end of its chunk or of the file; an event cut by this end stops the track; beyond
// kSmfMaxNotes notes, the following ones are ignored (`notesDropped`).
//
// Writing: the prototype's midiBlob. Format 1 header, then each track with its events in the given order, their
// deltas as variable-length quantities, and the end of track (meta 0x2F).
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace stym::ymio {

inline constexpr size_t kSmfMaxNotes = size_t(1) << 20;  // ~1M notes: bounds a hostile file's memory

// One note read from the file, from its note on to its note off.
struct SmfNote {
    int channel = 0;   // 0-15 (9: GM percussion)
    int note = 0;      // 0-127
    int velocity = 0;  // 1-127 (that of the note on)
    int64_t start = 0, end = 0;  // in ticks from the start of the track
};

// The notes of a file, all tracks together, with its timing.
struct SmfSong {
    int division = 96;   // ticks per quarter note
    int bpm = 120;       // first tempo of the file, clamped to 20-300
    bool tempo = false;  // a tempo was read
    std::vector<SmfNote> notes;  // in the order in which they closed, track after track
    bool notesDropped = false;  // more than kSmfMaxNotes: the extra ones were ignored
    // Name of each channel (the MIDI import box): the track name (meta 0x03) of the first track whose notes
    // are on it, printable ASCII, spaces trimmed; empty when none.
    std::array<std::string, 16> names{};
};

// Empty for a refused file (see the file comment).
std::optional<SmfSong> readSmf(std::span<const uint8_t> bytes);

// Written event: absolute tick and bytes (status and data, or meta FF type length data).
struct SmfEvent {
    uint32_t tick = 0;  // absolute, in ticks of the file's division
    std::vector<uint8_t> bytes;  // written as they are after the delta
};

// Variable-length quantity (midiVar), clamped to 0x0FFFFFFF (four bytes).
void appendVarLen(std::vector<uint8_t>& out, uint32_t v);

// Format 1 file: one track per event list, sorted by tick (a negative delta is written as 0).
std::vector<uint8_t> writeSmf(uint16_t division, std::span<const std::vector<SmfEvent>> tracks);

// Common events. Tempo in microseconds per quarter note; time signature denominator as a note value (4: quarter),
// stored as a power of two.
SmfEvent smfTempo(uint32_t tick, uint32_t microsPerQuarter);
SmfEvent smfTimeSignature(uint32_t tick, int numerator, int denominator);  // meta 0x58
SmfEvent smfTrackName(uint32_t tick, const std::string& name);  // meta 0x03
SmfEvent smfNoteOn(uint32_t tick, int channel, int note, int velocity);  // channel 0-15, note and velocity 0-127
SmfEvent smfNoteOff(uint32_t tick, int channel, int note);  // status 0x8n, velocity 0

}  // namespace stym::ymio
