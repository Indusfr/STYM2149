#!/bin/sh
# STYM2149 Synth — Linux archive: the plugins (VST3, VST2, LV2, CLAP), the standalone application, the
# tooltip and interface languages, install.sh and the licences, as STYM2149's archive.
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#
# Usage: make_synth_tarball.sh <artefacts folder> <version> <output folder>
# The artefacts folder is the one JUCE builds (build-plugin/src/plugin/STYM2149Synth_artefacts/Release). Prints the
# path of the archive, STYM2149-Synth-<version>-linux-<machine>.tar.gz.
set -eu

if [ $# -ne 3 ]; then
    echo "usage: $0 <artefacts folder> <version> <output folder>" >&2
    exit 2
fi
art=$1
version=$2
out=$3
root=$(cd "$(dirname "$0")/../.." && pwd)
app="STYM2149 Synth"
name="STYM2149-Synth-$version-linux-$(uname -m)"

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
dir="$stage/$name"
mkdir -p "$dir/licenses" "$dir/docs" "$dir/icons" "$dir/Languages"
cp -R "$art/VST3/$app.vst3" "$art/LV2/$app.lv2" "$dir/"
cp "$art/CLAP/$app.clap" "$art/Standalone/$app" "$dir/"
cp "$art/VST/lib$app.so" "$dir/$app.so"
cp "$root/packaging/linux/install_synth.sh" "$dir/install.sh"
cp "$root"/packaging/icon/STYM2149Synth-*.png "$dir/icons/"
cp "$root"/languages/*.po "$dir/Languages/"
# Fonts, icons and data, read when the program starts: beside it, and installed by install.sh.
cp -R "$art/Assets" "$dir/"
cp "$root/README.md" "$root/README.fr.md" "$root/LICENSE" "$root/THIRD_PARTY.md" "$dir/"
cp "$root/docs/MANUAL.md" "$root/docs/MANUAL.fr.md" "$root/docs/MANUAL.pdf" "$root/docs/MANUAL.fr.pdf" "$root/docs/CONTROLLERS.md" "$root/docs/CONTROLLERS.fr.md" "$root/docs/CONTROLLERS.pdf" "$root/docs/CONTROLLERS.fr.pdf" "$dir/docs/"
# The man pages, for install.sh.
mkdir -p "$dir/man/man1" "$dir/man/fr/man1"
for p in stym2149-synth; do
    cp "$root/docs/man/$p.1" "$dir/man/man1/"
    cp "$root/docs/man/fr/$p.1" "$dir/man/fr/man1/"
done
cp "$root"/third_party/licenses/* "$dir/licenses/"
chmod 755 "$dir/install.sh" "$dir/$app"
# Symbol tables are not needed to run: about a fifth of each binary.
if command -v strip >/dev/null; then
    strip --strip-unneeded "$dir/$app" "$dir/$app.clap" "$dir/$app.so" "$dir/$app.lv2/lib$app.so" \
        "$dir/$app.vst3/Contents/$(uname -m)-linux/$app.so"
fi

mkdir -p "$out"
out=$(cd "$out" && pwd)
tar -C "$stage" -czf "$out/$name.tar.gz" --owner=0 --group=0 "$name"
echo "$out/$name.tar.gz"
