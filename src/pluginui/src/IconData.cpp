// STYM2149 — pluginui: the icons of the interface, read from icons/ in the Assets folder
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Envelope shapes, sequencer tools, transport, note values and mouse pointers (the prototype's SVGs rasterised without
// antialiasing), and the Atari logo of the menu bar with its outline (Simple Icons, CC0 1.0, fitted). The
// sizes are the code's: a file of another size reads as a blank icon (assets/README.md).
#include "pluginui/IconData.h"

#include <sstream>
#include <string>

#include "stymassets/Assets.h"

namespace stym::pluginui::icons {

using gemui::AssetBitmap;

const AssetBitmap kFuji{"icons/menu/fuji.png", 17, 14, "#", "icons/menu/fuji.svg"};

const std::array<AssetBitmap, 16> kShapes = {{
    {"icons/envelope/shape-0.png", 36, 16}, {"icons/envelope/shape-1.png", 36, 16},
    {"icons/envelope/shape-2.png", 36, 16}, {"icons/envelope/shape-3.png", 36, 16},
    {"icons/envelope/shape-4.png", 36, 16}, {"icons/envelope/shape-5.png", 36, 16},
    {"icons/envelope/shape-6.png", 36, 16}, {"icons/envelope/shape-7.png", 36, 16},
    {"icons/envelope/shape-8.png", 36, 16}, {"icons/envelope/shape-9.png", 36, 16},
    {"icons/envelope/shape-a.png", 36, 16}, {"icons/envelope/shape-b.png", 36, 16},
    {"icons/envelope/shape-c.png", 36, 16}, {"icons/envelope/shape-d.png", 36, 16},
    {"icons/envelope/shape-e.png", 36, 16}, {"icons/envelope/shape-f.png", 36, 16},
}};

const AssetBitmap kToolMove{"icons/sequencer/tool-move.png", 15, 15};
const AssetBitmap kToolDraw{"icons/sequencer/tool-draw.png", 15, 15};
const AssetBitmap kToolErase{"icons/sequencer/tool-erase.png", 15, 15};
const AssetBitmap kToolSplit{"icons/sequencer/tool-split.png", 15, 15};
const AssetBitmap kToolJoin{"icons/sequencer/tool-join.png", 15, 15};
const AssetBitmap kToolSelect{"icons/sequencer/tool-select.png", 15, 15};
const AssetBitmap kClipCopy{"icons/sequencer/clip-copy.png", 15, 15};
const AssetBitmap kClipCut{"icons/sequencer/clip-cut.png", 15, 15};
const AssetBitmap kClipPaste{"icons/sequencer/clip-paste.png", 15, 15};

const AssetBitmap kTbPianoRoll{"icons/toolbar/piano-roll.png", 15, 15};
const AssetBitmap kTbTracker{"icons/toolbar/tracker.png", 15, 15};
const AssetBitmap kTbCurves{"icons/toolbar/curves.png", 15, 15};
const AssetBitmap kTbLaunchCurves{"icons/toolbar/launch-curves.png", 15, 15};
const AssetBitmap kSedUndo{"icons/toolbar/sed-undo.png", 15, 15};
const AssetBitmap kSedRedo{"icons/toolbar/sed-redo.png", 15, 15};
const AssetBitmap kSedSilence{"icons/toolbar/sed-silence.png", 15, 15};
const AssetBitmap kSedTrim{"icons/toolbar/sed-trim.png", 15, 15};
const AssetBitmap kSedZoomOut{"icons/toolbar/sed-zoom-out.png", 15, 15};
const AssetBitmap kSedZoomIn{"icons/toolbar/sed-zoom-in.png", 15, 15};
const AssetBitmap kSedZoomSel{"icons/toolbar/sed-zoom-sel.png", 15, 15};
const AssetBitmap kSedZoomAll{"icons/toolbar/sed-zoom-all.png", 15, 15};
const AssetBitmap kSedPlay{"icons/toolbar/sed-play.png", 15, 15};
const AssetBitmap kSedPlaySel{"icons/toolbar/sed-play-sel.png", 15, 15};
const AssetBitmap kSedPlayCursor{"icons/toolbar/sed-play-cursor.png", 15, 15};
const AssetBitmap kSedStop{"icons/toolbar/sed-stop.png", 15, 15};

const AssetBitmap kTbAllUses{"icons/toolbar/all-uses.png", 15, 15};
const AssetBitmap kTbBmGo{"icons/toolbar/bm-go.png", 15, 15};
const AssetBitmap kTbBmSet{"icons/toolbar/bm-set.png", 15, 15};
const AssetBitmap kTbChordArp{"icons/toolbar/chord-arp.png", 15, 15};
const AssetBitmap kTbClone{"icons/toolbar/clone.png", 15, 15};
const AssetBitmap kTbNewPattern{"icons/toolbar/new-pattern.png", 15, 15};
const AssetBitmap kTbConsolidate{"icons/toolbar/consolidate.png", 15, 15};
const AssetBitmap kTbDegDown{"icons/toolbar/deg-down.png", 15, 15};
const AssetBitmap kTbDegUp{"icons/toolbar/deg-up.png", 15, 15};
const AssetBitmap kTbDeselect{"icons/toolbar/deselect.png", 15, 15};
const AssetBitmap kTbDma{"icons/toolbar/dma.png", 15, 15};
const AssetBitmap kTbDuplicate{"icons/toolbar/duplicate.png", 15, 15};
const AssetBitmap kTbFadeIn{"icons/toolbar/fade-in.png", 15, 15};
const AssetBitmap kTbFadeOut{"icons/toolbar/fade-out.png", 15, 15};
const AssetBitmap kTbFind{"icons/toolbar/find.png", 15, 15};
const AssetBitmap kTbFindNext{"icons/toolbar/find-next.png", 15, 15};
const AssetBitmap kTbFixed{"icons/toolbar/fixed.png", 15, 15};
const AssetBitmap kTbFlood{"icons/toolbar/flood.png", 15, 15};
const AssetBitmap kTbGoto{"icons/toolbar/goto.png", 15, 15};
const AssetBitmap kTbHumanize{"icons/toolbar/humanize.png", 15, 15};
const AssetBitmap kTbInterpolate{"icons/toolbar/interpolate.png", 15, 15};
const AssetBitmap kTbInvert{"icons/toolbar/invert.png", 15, 15};
const AssetBitmap kTbLegato{"icons/toolbar/legato.png", 15, 15};
const AssetBitmap kTbLonger{"icons/toolbar/longer.png", 15, 15};
const AssetBitmap kTbLoop{"icons/toolbar/loop.png", 15, 15};
const AssetBitmap kTbLoopEntry{"icons/toolbar/loop-entry.png", 15, 15};
const AssetBitmap kTbLoopPoint{"icons/toolbar/loop-point.png", 15, 15};
const AssetBitmap kTbMarker{"icons/toolbar/marker.png", 15, 15};
const AssetBitmap kTbMoveLeft{"icons/toolbar/move-left.png", 15, 15};
const AssetBitmap kTbMoveRight{"icons/toolbar/move-right.png", 15, 15};
const AssetBitmap kTbMutate{"icons/toolbar/mutate.png", 15, 15};
const AssetBitmap kTbNoloop{"icons/toolbar/noloop.png", 15, 15};
const AssetBitmap kTbNoteoff{"icons/toolbar/noteoff.png", 15, 15};
const AssetBitmap kTbPasteRep{"icons/toolbar/paste-rep.png", 15, 15};
const AssetBitmap kTbRandom{"icons/toolbar/random.png", 15, 15};
const AssetBitmap kTbRemove{"icons/toolbar/remove.png", 15, 15};
const AssetBitmap kTbReplace{"icons/toolbar/replace.png", 15, 15};
const AssetBitmap kTbRest{"icons/toolbar/rest.png", 15, 15};
const AssetBitmap kTbRetro{"icons/toolbar/retro.png", 15, 15};
const AssetBitmap kTbReverse{"icons/toolbar/reverse.png", 15, 15};
const AssetBitmap kTbSelectAll{"icons/toolbar/select-all.png", 15, 15};
const AssetBitmap kTbShorter{"icons/toolbar/shorter.png", 15, 15};
const AssetBitmap kTbSqueeze{"icons/toolbar/squeeze.png", 15, 15};
const AssetBitmap kTbStretch{"icons/toolbar/stretch.png", 15, 15};
const AssetBitmap kTbTempo{"icons/toolbar/tempo.png", 15, 15};
const AssetBitmap kTbTranspose{"icons/toolbar/transpose.png", 15, 15};
const AssetBitmap kTbVolume{"icons/toolbar/volume.png", 15, 15};

const AssetBitmap kBigPlay{"icons/transport/play-20.png", 20, 20};
const AssetBitmap kBigStop{"icons/transport/stop-20.png", 20, 20};
const AssetBitmap kBigPause{"icons/transport/pause-20.png", 20, 20};
const AssetBitmap kBigRec{"icons/transport/rec-20.png", 20, 20};
const AssetBitmap kBigLoop{"icons/transport/loop-20.png", 20, 20};
const AssetBitmap kBigMetro{"icons/transport/metro-20.png", 20, 20};
const AssetBitmap kBigStart{"icons/transport/start-20.png", 20, 20};
const AssetBitmap kBigPrev{"icons/transport/prev-20.png", 20, 20};
const AssetBitmap kBigNext{"icons/transport/next-20.png", 20, 20};
const AssetBitmap kSmallPlay{"icons/transport/play-11.png", 11, 11};
const AssetBitmap kSmallStop{"icons/transport/stop-11.png", 11, 11};
const AssetBitmap kSmallPause{"icons/transport/pause-11.png", 11, 11};
const AssetBitmap kSmallRec{"icons/transport/rec-11.png", 11, 11};
const AssetBitmap kSmallLoop{"icons/transport/loop-11.png", 11, 11};
const AssetBitmap kSmallStart{"icons/transport/start-11.png", 11, 11};
const AssetBitmap kSmallPrev{"icons/transport/prev-11.png", 11, 11};
const AssetBitmap kSmallNext{"icons/transport/next-11.png", 11, 11};

// The note values of the Note menu, in its order: step, whole to 64th, dotted, triplets.
const std::array<AssetBitmap, 15> kFigures = {{
    {"icons/note-values/00-step.png", 36, 16},           {"icons/note-values/01-whole.png", 36, 16},
    {"icons/note-values/02-half.png", 36, 16},           {"icons/note-values/03-quarter.png", 36, 16},
    {"icons/note-values/04-eighth.png", 36, 16},         {"icons/note-values/05-16th.png", 36, 16},
    {"icons/note-values/06-32nd.png", 36, 16},           {"icons/note-values/07-64th.png", 36, 16},
    {"icons/note-values/08-quarter-dotted.png", 36, 16}, {"icons/note-values/09-eighth-dotted.png", 36, 16},
    {"icons/note-values/10-16th-dotted.png", 36, 16},    {"icons/note-values/11-quarter-triplet.png", 36, 16},
    {"icons/note-values/12-eighth-triplet.png", 36, 16}, {"icons/note-values/13-16th-triplet.png", 36, 16},
    {"icons/note-values/14-32nd-triplet.png", 36, 16},
}};

const Cursor kCursorPencil{{"icons/cursors/pencil.png", 18, 18, "#"}, {"icons/cursors/pencil.png", 18, 18, "#o"},
                           "pencil"};
const Cursor kCursorScissors{{"icons/cursors/scissors.png", 22, 22, "#"},
                             {"icons/cursors/scissors.png", 22, 22, "#o"}, "scissors"};
const Cursor kCursorBee{{"icons/cursors/bee.png", 24, 24, "#"}, {"icons/cursors/bee.png", 24, 24, "#o"}, "bee"};

namespace {
// Hot spot of a pointer in icons/cursors/hotspots.txt: lines « name x y », '#' starting a comment line; 0, 0 when it
// is not there.
std::pair<int, int> hotspot(const char* name) {
    std::istringstream in(assets::text("icons/cursors/hotspots.txt"));
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream l(line);
        std::string n;
        int x = 0, y = 0;
        if (l >> n >> x >> y && n == name) return {x, y};
    }
    return {0, 0};
}
}  // namespace

int Cursor::hotX() const { return hotspot(name).first; }
int Cursor::hotY() const { return hotspot(name).second; }

}  // namespace stym::pluginui::icons
