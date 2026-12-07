// STYM2149 — plugincore: export of the Song as an Arkos Tracker 3 song (.aks)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// What the Song plays in Authentic 3ch, frame by frame (the capture of the register exports, SongCapture.h), written
// as lines and instruments that Arkos Tracker 3's player (our port, ymio/ArkosPlayer.h) plays back to the same
// registers, the other way of ArkosImport.h:
// - the subsong: one PSG per chip (1 to 16 in the Authentic modes; in 16 to 64 ch, one per group of four tracks that plays, the group
//   played as Authentic 3ch), a YM at 2 MHz tuned at the project's A4 (Tuning), replayed at the VBL rate; the SID profile
//   of the Atari ST;
// - lines: one per step of the sequencer, its frames the speed (the speed track where it changes, on the first line
//   and on the loop position); a step on several lines where a digidrum starts or ends within it, or where it lasts
//   more than 255 frames; positions cut at each Song entry (and each repeat of its pattern) and every 128 lines,
//   identical tracks, speed tracks and patterns written once; the song goes back to the restart entry when Loop is
//   on, otherwise it ends on a position that cuts the three channels (instrument 0, which Arkos Tracker plays as
//   silence) and loops on it;
// - notes: the line where the sequencer attacks a note on a channel writes the Arkos note of that note (MIDI note −
//   12) and the instrument of the frames that follow, up to the next line that starts one; where a sound changes kind
//   (a digidrum that starts or ends), the note is written again with the next instrument;
// - PSG instruments: one cell per frame (speed 0), the end held by a loop over its repeating part, or the instrument
//   ended where only silence follows; each cell the mixer, the volume, the noise period, the tone period as the
//   nearest note to it (arpeggio) and the period difference (pitch), so that one instrument plays every note alike;
//   the envelope (its shape, a retrig where it restarts) with its period from the tone period by a ratio and a pitch
//   (software to hardware), or as a note and a pitch (hardware only, software and hardware), or forced where no note
//   reaches it; a SID (Arkos Tracker 3.3) for the SID Voice: the volume, then 0, at the rate of the SID by the ratio,
//   arpeggio and pitch of the cell (exact where the square is closed: the tone period is then free);
//   identical instruments written once, 255 at most (beyond, the least played take the closest one);
// - digidrums: sample instruments, one per Digidrum slot that plays (its source, or its 4-bit values as the chip
//   plays them, from Start to End, unsigned 8-bit), the note giving the rate of the hit (the PSG's sample player at
//   the rate most hits play, the others to the nearest semitone).
// The song is then played by our port of the player and compared with the Song frame by frame: what it does not play
// as heard is reported in lines for the end-of-export alert, with what Arkos Tracker has not (FM Voice, a Sync Buzzer
// whose timer runs apart from its envelope, the STE DMA and its bass and treble).
#pragma once
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "ymio/Arkos.h"

namespace stym::plugin {

// An Arkos Tracker 3 song made from the project, with the counts the end-of-export alert shows.
struct ArkosExport {
    ymio::ArkosSong song;  // ready for ymio's Arkos writer
    int positions = 0;
    int patterns = 0;
    int tracks = 0;
    int instruments = 0;  // PSG and sample instruments, the empty one (0) left out
    int samples = 0;      // sample instruments (digidrums)
    int notes = 0;        // lines that start a note
    uint32_t frameHz = 50;  // replay rate of the subsong, in Hz
    double seconds = 0;   // played once
    bool loops = false;   // the song goes back to the restart entry
    std::vector<std::string> remarks;  // what Arkos Tracker does not play as heard
};
// Either a value or an error.
struct ArkosExportResult {
    std::optional<ArkosExport> value;
    std::string error;  // why nothing is exported
};

// Renders the Song offline (captureSong) and plays the result back to compare: seconds of CPU, so the export worker
// thread (pluginui::BackgroundJob), never the audio thread.
// The Song as Arkos Tracker 3 plays it (see above), `title` its name, in every voice mode: one PSG per chip (one in
// Authentic 3ch, 2 to 16 in Multi-PSG 2 to 16), one per group of four tracks that plays in 16 to 64 ch (each group played as
// Authentic 3ch, its fourth track the Digidrum track); nullopt if `cancel` becomes true.
std::optional<ArkosExportResult> exportArkos(const ParamValues& values, const NonParamState& extras,
                                             const std::string& title, const std::atomic<bool>* cancel = nullptr);
// Lines of the "Arkos Tracker song exported" alert.
std::vector<std::string> arkosExportMessage(const ArkosExport& x, const std::string& fileName);

}  // namespace stym::plugin
