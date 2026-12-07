// STYM2149 — pluginui: the icons of the GEM desktop, read from icons/desktop/ in the Assets folder
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Black: the picture, white: its mask. The floppy disk and the trash with their masks are those of the EmuTOS desktop
// (© The EmuTOS development team, GPL; THIRD_PARTY.md), from its desk/icon.rsc (ICONBLKs 1 and 3); the
// project, a page of music, is STYM2149's own, as the tune and the playlist of the shortcuts.
#include "pluginui/DeskIcons.h"

namespace stym::pluginui::icons {

const gemui::AssetBitmap kFloppy{"icons/desktop/floppy.png", 32, 32, "#"};
const gemui::AssetBitmap kFloppyMask{"icons/desktop/floppy.png", 32, 32, "#o"};
const gemui::AssetBitmap kTrash{"icons/desktop/trash.png", 32, 32, "#"};
const gemui::AssetBitmap kTrashMask{"icons/desktop/trash.png", 32, 32, "#o"};
const gemui::AssetBitmap kProject{"icons/desktop/project.png", 32, 32, "#"};
const gemui::AssetBitmap kProjectMask{"icons/desktop/project.png", 32, 32, "#o"};
const gemui::AssetBitmap kTune{"icons/desktop/tune.png", 32, 32, "#"};
const gemui::AssetBitmap kTuneMask{"icons/desktop/tune.png", 32, 32, "#o"};
const gemui::AssetBitmap kPlaylist{"icons/desktop/playlist.png", 32, 32, "#"};
const gemui::AssetBitmap kPlaylistMask{"icons/desktop/playlist.png", 32, 32, "#o"};

}  // namespace stym::pluginui::icons
