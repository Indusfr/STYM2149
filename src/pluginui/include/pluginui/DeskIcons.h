// STYM2149 — pluginui: pictures of the GEM desktop's icons (floppy disk, trash), from EmuTOS
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Ninth DAW test, item 102: the floppy disks A and B and the trash of a GEM desktop, decorative. The 32 × 32
// pictures of the EmuTOS desktop (© The EmuTOS development team, GPL), which replace those of TOS 1.04 for the AGPLv3
// at Indus's request (25/10/2026 16:09; assets/icons/desktop/*.png, written by tools/icon/make_desk_icons.py
// X, the mask
// in white under it. MainWindow gives them to its gemui::DeskIcon widgets (setPicture, setLetter).
#pragma once

#include "gemui/AssetPicture.h"

namespace stym::pluginui::icons {

extern const gemui::AssetBitmap kFloppy, kFloppyMask;  // the drive letter goes on the label (kFloppyLetterX, Y)
extern const gemui::AssetBitmap kTrash, kTrashMask;
// An open project: a page of music, STYM2149's own picture (assets/icons/desktop/project.png).
extern const gemui::AssetBitmap kProject, kProjectMask;
// The shortcuts of the Player's desktop: a tune (a page with a note) and a playlist (a page of entries),
// STYM2149's own pictures (assets/icons/desktop/tune.png, playlist.png).
extern const gemui::AssetBitmap kTune, kTuneMask, kPlaylist, kPlaylistMask;
// Top-left corner of the drive letter's 6×6 cell in the floppy picture, on the disk's label: ib_xchar and ib_ychar of
// the EmuTOS icon (DeskIcon::setLetter).
inline constexpr int kFloppyLetterX = 13, kFloppyLetterY = 22;

}  // namespace stym::pluginui::icons
