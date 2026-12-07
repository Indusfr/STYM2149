#!/bin/sh
# STYM2149 Player — per-user install on Linux, as STYM2149's install.sh: the application, its menu
# entry, its icon and the tooltip languages.
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#
# Usage: ./install.sh              copy the application to ~/.local/bin, its menu entry and its icon to ~/.local/share,
#                                  the tooltip languages to ~/.local/share/STYM2149 Player/Languages, where it reads them
#                                  and the man pages to ~/.local/share/man
#        ./install.sh --uninstall  remove what install.sh copied (the settings file of the user stays)
# Without installing, the application also runs from the extracted archive: it reads the Languages folder next to it.
# No root access is needed and nothing outside the home folder is touched.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
app="STYM2149 Player"
bin="$HOME/.local/bin"
share="${XDG_DATA_HOME:-$HOME/.local/share}"
pages="stym2149-player stym2149-player-cli"  # the man pages

case "${1:-}" in
--uninstall)
    rm -f "$bin/$app" "$bin/stym2149-player-cli" "$share/applications/stym2149player.desktop"
    rm -rf "$share/$app/Languages" "$share/$app/Assets"
    rmdir "$share/$app" 2>/dev/null || true
    for size in 16 32 48 256; do rm -f "$share/icons/hicolor/${size}x$size/apps/stym2149player.png"; done
    rm -f "$share/mime/packages/stym2149-player.xml"
    if command -v update-mime-database >/dev/null; then update-mime-database "$share/mime" >/dev/null 2>&1 || true; fi
    for p in $pages; do rm -f "$share/man/man1/$p.1" "$share/man/fr/man1/$p.1"; done
    echo "$app removed."
    exit 0
    ;;
"") ;;
*)
    echo "usage: $0 [--uninstall]" >&2
    exit 2
    ;;
esac

for f in "$app" Languages Assets; do
    if [ ! -e "$here/$f" ]; then
        echo "$f is missing next to install.sh: extract the whole archive first." >&2
        exit 1
    fi
done

mkdir -p "$bin"
cp "$here/$app" "$bin/"
chmod 755 "$bin/$app"
# The Player without its window.
if [ -e "$here/stym2149-player-cli" ]; then
    cp "$here/stym2149-player-cli" "$bin/"
    chmod 755 "$bin/stym2149-player-cli"
fi
# The man pages: man finds them in ~/.local/share/man when ~/.local/bin is in PATH.
if [ -d "$here/man" ]; then
    for p in $pages; do
        for d in man1 fr/man1; do
            if [ -e "$here/man/$d/$p.1" ]; then
                mkdir -p "$share/man/$d"
                cp "$here/man/$d/$p.1" "$share/man/$d/"
            fi
        done
    done
fi
rm -rf "$share/$app/Languages"
mkdir -p "$share/$app"
cp -R "$here/Languages" "$share/$app/"
# Fonts, icons and data, replaced as a whole too.
rm -rf "$share/$app/Assets"
cp -R "$here/Assets" "$share/$app/"
for size in 16 32 48 256; do
    if [ -e "$here/icons/STYM2149Player-$size.png" ]; then
        mkdir -p "$share/icons/hicolor/${size}x$size/apps"
        cp "$here/icons/STYM2149Player-$size.png" "$share/icons/hicolor/${size}x$size/apps/stym2149player.png"
    fi
done
# The files it opens: its types in the user's shared-mime-info, and in its menu entry.
mimetype=""
if [ -e "$here/mime/MimeType" ]; then mimetype=$(cat "$here/mime/MimeType"); fi
if [ -s "$here/mime/stym2149-player.xml" ]; then
    mkdir -p "$share/mime/packages"
    cp "$here/mime/stym2149-player.xml" "$share/mime/packages/"
    if command -v update-mime-database >/dev/null; then update-mime-database "$share/mime" >/dev/null 2>&1 || true; fi
fi
mkdir -p "$share/applications"
cat >"$share/applications/stym2149player.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=STYM2149 Player
Comment=YM, SNDH and module player
Exec="$bin/$app" %F
$mimetype
Icon=stym2149player
Terminal=false
Categories=AudioVideo;Audio;Player;
EOF

echo "$app installed:"
echo "  Application $bin/$app"
if [ -e "$bin/stym2149-player-cli" ]; then echo "  Command     $bin/stym2149-player-cli"; fi
echo "  Menu entry  $share/applications/stym2149player.desktop"
echo "  Languages   $share/$app/Languages"
echo "  Assets      $share/$app/Assets"
if [ -d "$here/man" ]; then echo "  Man pages   $share/man/man1 ($pages)"; fi
case ":$PATH:" in
*":$bin:"*) ;;
*) echo "Note: $bin is not in PATH; start the application from the menu or with its full path." ;;
esac
