// STYM2149 — pluginui: icons and cursors of the prototype as bitmaps (Fuji logo, R13 envelope shapes, sequencer)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// The PNG files of icons/ in the Assets folder (rasterised from the prototype's SVGs), read when first drawn;
// the Atari logo with its outline from icons/menu/. Each converts to the gemui::Bitmap it draws.
#pragma once
#include <array>

#include "gemui/AssetPicture.h"
#include "gemui/Painter.h"

namespace stym::pluginui::icons {

extern const gemui::AssetBitmap kFuji;                 // 17 × 14 with its outline, menu bar
extern const std::array<gemui::AssetBitmap, 16> kShapes;  // 36 × 16, envelope shapes 0 to F (SHAPE_SVG)

// Sequencer, 15 × 15: tools (TOOLS) and clipboard (CLIPS). Names in capitals are the prototype's tables these come
// from (SHAPE_SVG, TOOLS, CLIPS, ICONS, FIGS).
extern const gemui::AssetBitmap kToolMove, kToolDraw, kToolErase, kToolSplit, kToolJoin, kToolSelect;
extern const gemui::AssetBitmap kClipCopy, kClipCut, kClipPaste;
// Toolbars of the Piano Roll, Tracker, Sequencer and Song windows, 15 x 15, drawn for STYM2149.
extern const gemui::AssetBitmap kTbAllUses, kTbBmGo, kTbBmSet, kTbChordArp, kTbClone, kTbNewPattern, kTbConsolidate, kTbDegDown,
    kTbDegUp, kTbDeselect, kTbDma, kTbDuplicate, kTbFadeIn, kTbFadeOut, kTbFind, kTbFindNext, kTbFixed, kTbFlood,
    kTbGoto, kTbHumanize, kTbInterpolate, kTbInvert, kTbLegato, kTbLonger, kTbLoop, kTbLoopEntry, kTbLoopPoint,
    kTbMarker, kTbMoveLeft, kTbMoveRight, kTbMutate, kTbNoloop, kTbNoteoff, kTbPasteRep, kTbRandom, kTbRemove,
    kTbReplace, kTbRest, kTbRetro, kTbReverse, kTbSelectAll, kTbShorter, kTbSqueeze, kTbStretch, kTbTempo, kTbTranspose,
    kTbVolume;
// The Sample Editor's tools, zoom and Listen buttons, 15 x 15, drawn for STYM2149.
// The Session's toolbar: the editors, Play the curves and the launch the other way.
extern const gemui::AssetBitmap kTbPianoRoll, kTbTracker, kTbCurves, kTbLaunchCurves;
extern const gemui::AssetBitmap kSedUndo, kSedRedo, kSedSilence, kSedTrim, kSedZoomOut, kSedZoomIn, kSedZoomSel,
    kSedZoomAll, kSedPlay, kSedPlaySel, kSedPlayCursor, kSedStop;
// Transport (ICONS): 20 × 20 in the Piano Roll window (metronome included), 11 × 11 in the Song window.
extern const gemui::AssetBitmap kBigPlay, kBigStop, kBigPause, kBigRec, kBigLoop, kBigMetro, kBigStart, kBigPrev,
    kBigNext;
extern const gemui::AssetBitmap kSmallPlay, kSmallStop, kSmallPause, kSmallRec, kSmallLoop, kSmallStart, kSmallPrev,
    kSmallNext;
// Note values of the Note menu (figIcon, FIGS), 36 × 16: Step, 1/1 … 1/64, dotted, triplets to 1/32T.
extern const std::array<gemui::AssetBitmap, 15> kFigures;

// Drawn cursors of the prototype (CSS cursor:url): black pixels (ink), opaque pixels, white or black (mask), hot
// spot.
// A mouse pointer: its ink (black) and its mask (black and white), from the same PNG; its hot spot from
// icons/cursors/hotspots.txt, read with them.
struct Cursor {
    gemui::AssetBitmap ink, mask;
    const char* name;  // in hotspots.txt
    int hotX() const;
    int hotY() const;
};
extern const Cursor kCursorPencil;    // 18 × 18, Draw tool
extern const Cursor kCursorScissors;  // 22 × 22, Alt on a note
extern const Cursor kCursorBee;       // 24 × 24, GEM bee of long jobs (body.busy)

}  // namespace stym::pluginui::icons
