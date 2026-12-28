#!/bin/bash
# STYM2149 — the macOS installers: four .pkg, as the four Windows setups: STYM2149, STYM2149 Synth, the
# STYM2149 Player, and the Suite that holds the three.
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
#
# Usage: make_pkgs.sh <version> <STYM2149 artefacts> <Synth artefacts> <Player artefacts> <output folder>
# The artefacts folders are the ones JUCE builds (build/src/plugin/<base>_artefacts/Release), their bundles universal
# and signed already (macos.yml). Writes STYM2149-<version>-macos.pkg, STYM2149-Synth-<version>-macos.pkg,
# STYM2149-Player-<version>-macos.pkg and STYM2149-Suite-<version>-macos.pkg.
#
# Apple's own tools, free and on every Mac: pkgbuild makes one component package for each part (a bundle and its
# folder), productbuild puts parts together into an installer, with the licence and one check box per part. A part has
# the same identifier in every installer, so that the Suite installs over a program installed alone and macOS keeps one
# receipt of it. Where each part goes:
#   applications                 /Applications
#   AU, VST3, VST2, CLAP         /Library/Audio/Plug-Ins/Components, VST3, VST, CLAP (for every user)
#   languages, the CLI's Assets  /Library/Application Support/<program> (DataFolders.cpp reads them there)
#   stym2149-player-cli          /usr/local/bin
#   the manuals, the licence     /Library/Documentation/<program>; the man pages in /usr/local/share/man
# The AAX is left out, as on Windows: not signed for Pro Tools, it comes with 1.0.0. Not signed with a Developer ID
# (no Apple Developer account): Gatekeeper asks for a confirmation once (the README says how).
set -euo pipefail

if [ $# -ne 5 ]; then
    echo "usage: $0 <version> <STYM2149 artefacts> <Synth artefacts> <Player artefacts> <output folder>" >&2
    exit 2
fi
version=$1
studio=$(cd "$2" && pwd)
synth=$(cd "$3" && pwd)
player=$(cd "$4" && pwd)
mkdir -p "$5"
out=$(cd "$5" && pwd)
root=$(cd "$(dirname "$0")/../.." && pwd)
PKGBUILD=${PKGBUILD:-pkgbuild}
PRODUCTBUILD=${PRODUCTBUILD:-productbuild}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
parts="$work/parts"
mkdir -p "$parts" "$work/res"
cp "$root/LICENSE" "$work/res/LICENSE.txt"
ID=io.github.indusfr

# part <id> <install location> <item>...: one component package, $parts/<id>.pkg. The bundles are not relocatable:
# a copy of the same bundle elsewhere on the disk is not updated in its place, the part goes where it says.
part() {
    local id=$1 loc=$2
    shift 2
    local stage="$work/stage/$id"
    mkdir -p "$stage"
    local item
    for item in "$@"; do
        ditto "$item" "$stage/$(basename "$item")"
    done
    local args=(--root "$stage" --identifier "$ID.$id" --version "$version" --install-location "$loc")
    if [ -z "${DRY_RUN:-}" ] && find "$stage" -maxdepth 1 -name '*.*' -type d | grep -q .; then
        "$PKGBUILD" --analyze --root "$stage" "$work/$id.plist" >/dev/null
        local n=0
        while /usr/libexec/PlistBuddy -c "Print :$n" "$work/$id.plist" >/dev/null 2>&1; do
            # --analyze does not always write the key: set it whether it is there or not.
            /usr/libexec/PlistBuddy -c "Delete :$n:BundleIsRelocatable" "$work/$id.plist" >/dev/null 2>&1 || true
            /usr/libexec/PlistBuddy -c "Add :$n:BundleIsRelocatable bool false" "$work/$id.plist"
            n=$((n + 1))
        done
        args+=(--component-plist "$work/$id.plist")
    fi
    "$PKGBUILD" "${args[@]}" "$parts/$id.pkg" >/dev/null
}

# docs <program> <id prefix> <man page>...: the manuals and the licence, then the man pages (English and French).
docs() {
    local program=$1 pre=$2
    shift 2
    local d="$work/docs-$pre"
    mkdir -p "$d/$program" "$d/man/share/man/man1" "$d/man/share/man/fr/man1"
    cp "$root/LICENSE" "$root/README.md" "$root/README.fr.md" "$d/$program/"
    cp "$root"/docs/MANUAL.md "$root"/docs/MANUAL.fr.md "$root"/docs/MANUAL.pdf "$root"/docs/MANUAL.fr.pdf \
       "$root"/docs/CONTROLLERS.md "$root"/docs/CONTROLLERS.fr.md "$root"/docs/CONTROLLERS.pdf \
       "$root"/docs/CONTROLLERS.fr.pdf "$d/$program/"
    local m
    for m in "$@"; do
        cp "$root/docs/man/$m.1" "$d/man/share/man/man1/"
        cp "$root/docs/man/fr/$m.1" "$d/man/share/man/fr/man1/"
    done
    part "$pre.docs" /Library/Documentation "$d/$program"
    part "$pre.man" /usr/local "$d/man/share"
}

# data <program> <id prefix>: the tooltip languages (each bundle carries them too, in Contents/Resources).
data() {
    local program=$1 pre=$2
    local d="$work/data-$pre/$program"
    mkdir -p "$d/Languages"
    cp "$root"/languages/*.po "$d/Languages/"
    part "$pre.data" "/Library/Application Support" "$d"
}

PLUG=/Library/Audio/Plug-Ins
part stym2149.app /Applications "$studio/Standalone/STYM2149.app"
part stym2149.au "$PLUG/Components" "$studio/AU/STYM2149.component"
part stym2149.vst3 "$PLUG/VST3" "$studio/VST3/STYM2149.vst3"
part stym2149.vst "$PLUG/VST" "$studio/VST/STYM2149.vst"
part stym2149.clap "$PLUG/CLAP" "$studio/CLAP/STYM2149.clap"
data STYM2149 stym2149
docs STYM2149 stym2149 stym2149

part stym2149synth.app /Applications "$synth/Standalone/STYM2149 Synth.app"
part stym2149synth.au "$PLUG/Components" "$synth/AU/STYM2149 Synth.component"
part stym2149synth.vst3 "$PLUG/VST3" "$synth/VST3/STYM2149 Synth.vst3"
part stym2149synth.vst "$PLUG/VST" "$synth/VST/STYM2149 Synth.vst"
part stym2149synth.clap "$PLUG/CLAP" "$synth/CLAP/STYM2149 Synth.clap"
data "STYM2149 Synth" stym2149synth
docs "STYM2149 Synth" stym2149synth stym2149-synth

part stym2149player.app /Applications "$player/Standalone/STYM2149 Player.app"
mkdir -p "$work/cli/bin"
cp "$player/stym2149-player-cli" "$work/cli/bin/"
part stym2149player.cli /usr/local "$work/cli/bin"
mkdir -p "$work/cli-assets/STYM2149 Player"
[ ! -d "$player/Assets" ] || ditto "$player/Assets" "$work/cli-assets/STYM2149 Player/Assets"  # the app has its own
part stym2149player.assets "/Library/Application Support" "$work/cli-assets/STYM2149 Player"
data "STYM2149 Player" stym2149player
docs "STYM2149 Player" stym2149player stym2149-player stym2149-player-cli

# choice <id> <title> <description> <part>...: a check box and the parts it installs.
choice() {
    local id=$1 title=$2 desc=$3
    shift 3
    echo "    <choice id=\"$id\" title=\"$title\" description=\"$desc\">"
    local p
    for p in "$@"; do echo "        <pkg-ref id=\"$ID.$p\"/>"; done
    echo "    </choice>"
}
refs() {
    local p
    for p in "$@"; do echo "    <pkg-ref id=\"$ID.$p\" version=\"$version\">$p.pkg</pkg-ref>"; done
}
lines() {
    local c
    for c in "$@"; do echo "        <line choice=\"$c\"/>"; done
}

# The choices of one program: its application, each plugin format, its data and its documentation.
studio_choices() {
    choice s.app "STYM2149 application" "The standalone application, in /Applications." stym2149.app
    choice s.au "STYM2149 AU" "The Audio Unit, in /Library/Audio/Plug-Ins/Components." stym2149.au
    choice s.vst3 "STYM2149 VST3" "The VST3 plugin, in /Library/Audio/Plug-Ins/VST3." stym2149.vst3
    choice s.vst "STYM2149 VST2" "The VST2 plugin, in /Library/Audio/Plug-Ins/VST." stym2149.vst
    choice s.clap "STYM2149 CLAP" "The CLAP plugin, in /Library/Audio/Plug-Ins/CLAP." stym2149.clap
    choice s.data "STYM2149 languages" "The tooltip languages, in /Library/Application Support/STYM2149." stym2149.data
    choice s.docs "STYM2149 manuals" "The manuals and the licence in /Library/Documentation, the man pages in /usr/local/share/man." stym2149.docs stym2149.man
}
synth_choices() {
    choice y.app "STYM2149 Synth application" "The standalone application, in /Applications." stym2149synth.app
    choice y.au "STYM2149 Synth AU" "The Audio Unit, in /Library/Audio/Plug-Ins/Components." stym2149synth.au
    choice y.vst3 "STYM2149 Synth VST3" "The VST3 plugin, in /Library/Audio/Plug-Ins/VST3." stym2149synth.vst3
    choice y.vst "STYM2149 Synth VST2" "The VST2 plugin, in /Library/Audio/Plug-Ins/VST." stym2149synth.vst
    choice y.clap "STYM2149 Synth CLAP" "The CLAP plugin, in /Library/Audio/Plug-Ins/CLAP." stym2149synth.clap
    choice y.data "STYM2149 Synth languages" "The tooltip languages, in /Library/Application Support/STYM2149 Synth." stym2149synth.data
    choice y.docs "STYM2149 Synth manuals" "The manuals and the licence in /Library/Documentation, the man pages in /usr/local/share/man." stym2149synth.docs stym2149synth.man
}
player_choices() {
    choice p.app "STYM2149 Player application" "The application, in /Applications." stym2149player.app
    choice p.cli "Command line" "stym2149-player-cli in /usr/local/bin, its Assets in /Library/Application Support/STYM2149 Player." stym2149player.cli stym2149player.assets
    choice p.data "STYM2149 Player languages" "The tooltip languages, in /Library/Application Support/STYM2149 Player." stym2149player.data
    choice p.docs "STYM2149 Player manuals" "The manuals and the licence in /Library/Documentation, the man pages in /usr/local/share/man." stym2149player.docs stym2149player.man
}
STUDIO_PARTS="stym2149.app stym2149.au stym2149.vst3 stym2149.vst stym2149.clap stym2149.data stym2149.docs stym2149.man"
SYNTH_PARTS="stym2149synth.app stym2149synth.au stym2149synth.vst3 stym2149synth.vst stym2149synth.clap stym2149synth.data stym2149synth.docs stym2149synth.man"
PLAYER_PARTS="stym2149player.app stym2149player.cli stym2149player.assets stym2149player.data stym2149player.docs stym2149player.man"
STUDIO_LINES="s.app s.au s.vst3 s.vst s.clap s.data s.docs"
SYNTH_LINES="y.app y.au y.vst3 y.vst y.clap y.data y.docs"
PLAYER_LINES="p.app p.cli p.data p.docs"

# distribution <title> <outline> <choices function>... : the installer's description, for productbuild.
distribution() {
    local title=$1 outline=$2
    shift 2
    cat <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>$title $version</title>
    <license file="LICENSE.txt"/>
    <options customize="always" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <domains enable_anywhere="false" enable_currentUserHome="false" enable_localSystem="true"/>
    <os-version min="11.0"/>
    <choices-outline>
$outline
    </choices-outline>
EOF
    local f
    for f in "$@"; do $f; done
    echo "</installer-gui-script>"
}

# installer <file name> <title> <outline> <parts> <choices function>...
installer() {
    local file=$1 title=$2 outline=$3 partlist=$4
    shift 4
    {
        distribution "$title" "$outline" "$@" | sed '$d'
        # shellcheck disable=SC2086
        refs $partlist
        echo "</installer-gui-script>"
    } >"$work/$file.xml"
    "$PRODUCTBUILD" --distribution "$work/$file.xml" --package-path "$parts" --resources "$work/res" "$out/$file.pkg" >/dev/null
    echo "$out/$file.pkg"
}

# shellcheck disable=SC2086
installer "STYM2149-$version-macos" STYM2149 "$(lines $STUDIO_LINES)" "$STUDIO_PARTS" studio_choices
# shellcheck disable=SC2086
installer "STYM2149-Synth-$version-macos" "STYM2149 Synth" "$(lines $SYNTH_LINES)" "$SYNTH_PARTS" synth_choices
# shellcheck disable=SC2086
installer "STYM2149-Player-$version-macos" "STYM2149 Player" "$(lines $PLAYER_LINES)" "$PLAYER_PARTS" player_choices
# The Suite: one group of check boxes per program.
suite_outline() {
    echo '        <line choice="g.studio">'
    # shellcheck disable=SC2086
    lines $STUDIO_LINES | sed 's/^/    /'
    echo '        </line>'
    echo '        <line choice="g.synth">'
    # shellcheck disable=SC2086
    lines $SYNTH_LINES | sed 's/^/    /'
    echo '        </line>'
    echo '        <line choice="g.player">'
    # shellcheck disable=SC2086
    lines $PLAYER_LINES | sed 's/^/    /'
    echo '        </line>'
}
groups() {
    echo '    <choice id="g.studio" title="STYM2149" description="The instrument and its Studio: application and plugins."/>'
    echo '    <choice id="g.synth" title="STYM2149 Synth" description="The Synth view on its own: application and plugins."/>'
    echo '    <choice id="g.player" title="STYM2149 Player" description="The player of Atari music: application and command line."/>'
}
installer "STYM2149-Suite-$version-macos" "STYM2149 Suite" "$(suite_outline)" "$STUDIO_PARTS $SYNTH_PARTS $PLAYER_PARTS" \
    groups studio_choices synth_choices player_choices
