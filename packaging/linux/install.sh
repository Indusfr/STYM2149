#!/bin/sh
# STYM2149 — per-user install on Linux: VST3, VST2, LV2, CLAP, the standalone application and
# the tooltip languages.
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#
# Usage: ./install.sh              copy the plugins to ~/.vst3, ~/.vst, ~/.lv2 and ~/.clap, the application to
#                                  ~/.local/bin with its menu entry and its icon in ~/.local/share, the
#                                  tooltip languages to ~/.local/share/STYM2149/Languages, where the plugins read them
#                                  and the man pages to ~/.local/share/man
#        ./install.sh --uninstall  remove what install.sh copied (the settings file of the user stays)
# No root access is needed and nothing outside the home folder is touched.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
vst3="$HOME/.vst3"
vst2="$HOME/.vst"
lv2="$HOME/.lv2"
clap="$HOME/.clap"
bin="$HOME/.local/bin"
share="${XDG_DATA_HOME:-$HOME/.local/share}"
pages="stym2149"  # the man pages

case "${1:-}" in
--uninstall)
    rm -rf "$vst3/STYM2149.vst3" "$lv2/STYM2149.lv2"
    rm -f "$vst2/STYM2149.so" "$clap/STYM2149.clap" "$bin/STYM2149" "$share/applications/stym2149.desktop"
    rm -rf "$share/STYM2149/Languages" "$share/STYM2149/Assets"
    rmdir "$share/STYM2149" 2>/dev/null || true
    for size in 16 32 48 256; do rm -f "$share/icons/hicolor/${size}x$size/apps/stym2149.png"; done
    rm -f "$share/mime/packages/stym2149.xml"
    if command -v update-mime-database >/dev/null; then update-mime-database "$share/mime" >/dev/null 2>&1 || true; fi
    for p in $pages; do rm -f "$share/man/man1/$p.1" "$share/man/fr/man1/$p.1"; done
    echo "STYM2149 removed."
    exit 0
    ;;
"") ;;
*)
    echo "usage: $0 [--uninstall]" >&2
    exit 2
    ;;
esac

for f in STYM2149.vst3 STYM2149.so STYM2149.lv2 STYM2149.clap STYM2149 Languages Assets; do
    if [ ! -e "$here/$f" ]; then
        echo "$f is missing next to install.sh: extract the whole archive first." >&2
        exit 1
    fi
done

mkdir -p "$vst3" "$vst2" "$lv2" "$clap" "$bin"
# A previous version is replaced as a whole, so that no file of it stays in the bundles.
rm -rf "$vst3/STYM2149.vst3" "$lv2/STYM2149.lv2"
cp -R "$here/STYM2149.vst3" "$vst3/"
cp -R "$here/STYM2149.lv2" "$lv2/"
cp "$here/STYM2149.so" "$vst2/"
cp "$here/STYM2149.clap" "$clap/"
cp "$here/STYM2149" "$bin/"
chmod 755 "$bin/STYM2149"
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
# Tooltip languages, replaced as a whole like the bundles; the user's own files stay in ~/.config/STYM2149.
rm -rf "$share/STYM2149/Languages"
mkdir -p "$share/STYM2149"
cp -R "$here/Languages" "$share/STYM2149/"
# Fonts, icons and data, replaced as a whole too.
rm -rf "$share/STYM2149/Assets"
cp -R "$here/Assets" "$share/STYM2149/"
# Menu entry of the application, with its icon at the sizes drawn.
for size in 16 32 48 256; do
    if [ -e "$here/icons/STYM2149-$size.png" ]; then
        mkdir -p "$share/icons/hicolor/${size}x$size/apps"
        cp "$here/icons/STYM2149-$size.png" "$share/icons/hicolor/${size}x$size/apps/stym2149.png"
    fi
done
# The files it opens: its types in the user's shared-mime-info, and in its menu entry.
mimetype=""
if [ -e "$here/mime/MimeType" ]; then mimetype=$(cat "$here/mime/MimeType"); fi
if [ -s "$here/mime/stym2149.xml" ]; then
    mkdir -p "$share/mime/packages"
    cp "$here/mime/stym2149.xml" "$share/mime/packages/"
    if command -v update-mime-database >/dev/null; then update-mime-database "$share/mime" >/dev/null 2>&1 || true; fi
fi
mkdir -p "$share/applications"
cat >"$share/applications/stym2149.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=STYM2149
Comment=YM2149F synthesizer
Exec="$bin/STYM2149" %F
$mimetype
Icon=stym2149
Terminal=false
Categories=AudioVideo;Audio;Music;
EOF

echo "STYM2149 installed:"
echo "  VST3        $vst3/STYM2149.vst3"
echo "  VST2        $vst2/STYM2149.so"
echo "  LV2         $lv2/STYM2149.lv2"
echo "  CLAP        $clap/STYM2149.clap"
echo "  Standalone  $bin/STYM2149"
echo "  Menu entry  $share/applications/stym2149.desktop"
echo "  Languages   $share/STYM2149/Languages"
echo "  Assets      $share/STYM2149/Assets"
if [ -d "$here/man" ]; then echo "  Man pages   $share/man/man1 ($pages)"; fi
case ":$PATH:" in
*":$bin:"*) ;;
*) echo "Note: $bin is not in PATH; start the application with its full path." ;;
esac
echo "Let the host rescan its plugins to find STYM2149."
