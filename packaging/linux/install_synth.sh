#!/bin/sh
# STYM2149 Synth — per-user install on Linux, as STYM2149's install.sh: VST3, VST2, LV2, CLAP, the
# standalone application with its menu entry and its icon, the tooltip and interface languages.
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#
# Usage: ./install.sh              copy the plugins to ~/.vst3, ~/.vst, ~/.lv2 and ~/.clap, the application to
#                                  ~/.local/bin with its menu entry and its icon in ~/.local/share, the languages to
#                                  ~/.local/share/STYM2149 Synth/Languages, where the plugins read them
#                                  and the man pages to ~/.local/share/man
#        ./install.sh --uninstall  remove what install.sh copied (the settings file of the user stays)
# No root access is needed and nothing outside the home folder is touched. STYM2149 and STYM2149 Synth install side by
# side: their files have different names.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
app="STYM2149 Synth"
vst3="$HOME/.vst3"
vst2="$HOME/.vst"
lv2="$HOME/.lv2"
clap="$HOME/.clap"
bin="$HOME/.local/bin"
share="${XDG_DATA_HOME:-$HOME/.local/share}"
pages="stym2149-synth"  # the man pages

case "${1:-}" in
--uninstall)
    rm -rf "$vst3/$app.vst3" "$lv2/$app.lv2"
    rm -f "$vst2/$app.so" "$clap/$app.clap" "$bin/$app" "$share/applications/stym2149synth.desktop"
    rm -rf "$share/$app/Languages" "$share/$app/Assets"
    rmdir "$share/$app" 2>/dev/null || true
    for size in 16 32 48 256; do rm -f "$share/icons/hicolor/${size}x$size/apps/stym2149synth.png"; done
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

for f in "$app.vst3" "$app.so" "$app.lv2" "$app.clap" "$app" Languages Assets; do
    if [ ! -e "$here/$f" ]; then
        echo "$f is missing next to install.sh: extract the whole archive first." >&2
        exit 1
    fi
done

mkdir -p "$vst3" "$vst2" "$lv2" "$clap" "$bin"
# A previous version is replaced as a whole, so that no file of it stays in the bundles.
rm -rf "$vst3/$app.vst3" "$lv2/$app.lv2"
cp -R "$here/$app.vst3" "$vst3/"
cp -R "$here/$app.lv2" "$lv2/"
cp "$here/$app.so" "$vst2/"
cp "$here/$app.clap" "$clap/"
cp "$here/$app" "$bin/"
chmod 755 "$bin/$app"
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
# Languages, replaced as a whole like the bundles; the user's own files stay in ~/.config/STYM2149 Synth.
rm -rf "$share/$app/Languages"
mkdir -p "$share/$app"
cp -R "$here/Languages" "$share/$app/"
# Fonts, icons and data, replaced as a whole too.
rm -rf "$share/$app/Assets"
cp -R "$here/Assets" "$share/$app/"
# Menu entry of the application, with its icon.
for size in 16 32 48 256; do
    if [ -e "$here/icons/STYM2149Synth-$size.png" ]; then
        mkdir -p "$share/icons/hicolor/${size}x$size/apps"
        cp "$here/icons/STYM2149Synth-$size.png" "$share/icons/hicolor/${size}x$size/apps/stym2149synth.png"
    fi
done
mkdir -p "$share/applications"
cat >"$share/applications/stym2149synth.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=STYM2149 Synth
Comment=YM2149F synthesizer, instrument alone
Exec="$bin/$app"
Icon=stym2149synth
Terminal=false
Categories=AudioVideo;Audio;Music;
DESKTOP

echo "$app installed:"
echo "  VST3        $vst3/$app.vst3"
echo "  VST2        $vst2/$app.so"
echo "  LV2         $lv2/$app.lv2"
echo "  CLAP        $clap/$app.clap"
echo "  Standalone  $bin/$app"
echo "  Menu entry  $share/applications/stym2149synth.desktop"
echo "  Languages   $share/$app/Languages"
echo "  Assets      $share/$app/Assets"
if [ -d "$here/man" ]; then echo "  Man pages   $share/man/man1 ($pages)"; fi
case ":$PATH:" in
*":$bin:"*) ;;
*) echo "Note: $bin is not in PATH; start the application with its full path." ;;
esac
echo "Let the host rescan its plugins to find $app."
