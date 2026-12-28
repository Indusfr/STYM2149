#!/bin/sh
# STYM2149 Player — Linux archive: the application, the tooltip languages next to it, install.sh, the icons
# and the licences. Extracted, it runs as it is (no installer); install.sh installs it for the user.
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#
# Usage: make_player_tarball.sh <artefacts folder> <version> <output folder>
# The artefacts folder is the one JUCE builds (build-plugin/src/plugin/STYM2149Player_artefacts/Release). Prints the
# path of the archive, STYM2149-Player-<version>-linux-<machine>.tar.gz.
set -eu

if [ $# -ne 3 ]; then
    echo "usage: $0 <artefacts folder> <version> <output folder>" >&2
    exit 2
fi
art=$1
version=$2
out=$3
root=$(cd "$(dirname "$0")/../.." && pwd)
name="STYM2149-Player-$version-linux-$(uname -m)"

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
dir="$stage/$name"
mkdir -p "$dir/licenses" "$dir/docs" "$dir/icons" "$dir/Languages"
cp "$art/Standalone/STYM2149 Player" "$dir/"
# The Player without its window, when it was built.
if [ -f "$art/stym2149-player-cli" ]; then cp "$art/stym2149-player-cli" "$dir/"; chmod 755 "$dir/stym2149-player-cli"; fi
cp "$root/packaging/linux/install_player.sh" "$dir/install.sh"
# File types: the MimeType line of the menu entry and the shared-mime-info XML, for install.sh.
mkdir -p "$dir/mime"
python3 "$root/packaging/linux/make_packages.py" --mime player >"$stage/mime.txt"
head -n 1 "$stage/mime.txt" >"$dir/mime/MimeType"
tail -n +2 "$stage/mime.txt" >"$dir/mime/stym2149-player.xml"
cp "$root"/packaging/icon/STYM2149Player-*.png "$dir/icons/"
cp "$root"/languages/*.po "$dir/Languages/"
# Fonts, icons and data, read when the program starts: beside it, and installed by install.sh.
cp -R "$art/Assets" "$dir/"
cp "$root/LICENSE" "$root/THIRD_PARTY.md" "$dir/"
cp "$root/docs/MANUAL.md" "$root/docs/MANUAL.fr.md" "$root/docs/MANUAL.pdf" "$root/docs/MANUAL.fr.pdf" "$root/docs/CONTROLLERS.md" "$root/docs/CONTROLLERS.fr.md" "$root/docs/CONTROLLERS.pdf" "$root/docs/CONTROLLERS.fr.pdf" "$dir/docs/"
# The man pages, for install.sh.
mkdir -p "$dir/man/man1" "$dir/man/fr/man1"
for p in stym2149-player stym2149-player-cli; do
    cp "$root/docs/man/$p.1" "$dir/man/man1/"
    cp "$root/docs/man/fr/$p.1" "$dir/man/fr/man1/"
done
cp "$root"/third_party/licenses/* "$dir/licenses/"
chmod 755 "$dir/install.sh" "$dir/STYM2149 Player"
if command -v strip >/dev/null; then
    strip --strip-unneeded "$dir/STYM2149 Player"
    if [ -f "$dir/stym2149-player-cli" ]; then strip --strip-unneeded "$dir/stym2149-player-cli"; fi
fi

mkdir -p "$out"
out=$(cd "$out" && pwd)
tar -C "$stage" -czf "$out/$name.tar.gz" --owner=0 --group=0 "$name"
echo "$out/$name.tar.gz"
