#!/usr/bin/env python3
# STYM2149 — Linux .deb and .rpm packages of STYM2149, of the STYM2149 Player (Indus, 06/11/2026 12:39) and of
# STYM2149 Synth (Indus, 15/11/2026 11:18).
# Programming: Pascal 'Indus' Nowak (with Claude's help).
# Copyright © 2026 Indus / PRISM. Licence: AGPLv3 (see LICENSE).
#
# Usage: make_packages.py stym2149|player|synth <artefacts folder> <version> <build> <output folder>
# The artefacts folder is the one JUCE builds (build-plugin/src/plugin/STYM2149_artefacts/Release,
# STYM2149Player_artefacts/Release or STYM2149Synth_artefacts/Release). Installed for the whole system:
#   stym2149         VST3 /usr/lib/vst3, VST2 /usr/lib/vst, LV2 /usr/lib/lv2, CLAP /usr/lib/clap, the
#                    application /usr/lib/stym2149 with the command stym2149, its menu entry and icons, the tooltip
#                    languages /usr/share/STYM2149/Languages, the fonts, icons and data /usr/share/STYM2149/Assets
#                    (the same Assets folder for the two others, in their own data folder)
#   stym2149-player  the application /usr/lib/stym2149-player with the command stym2149-player, its menu entry and
#                    icons, the tooltip languages /usr/share/STYM2149 Player/Languages, and the command
#                    stym2149-player-cli
#   stym2149-synth   as stym2149, with its own names: "STYM2149 Synth.vst3", .so, .lv2 and .clap, the application
#                    /usr/lib/stym2149-synth with the command stym2149-synth, the languages
#                    /usr/share/STYM2149 Synth/Languages; it installs beside stym2149
# each with its manual (Markdown and PDF) in /usr/share/doc/<name> and its man pages in /usr/share/man,
# where the applications and plugins read the languages (the XDG data folders). The .deb is written here (standard
# library only: ar and tar); the .rpm by rpmbuild when it is installed (dnf install rpm-build), otherwise skipped with
# a warning. Prints the paths of the packages.
import gzip
import hashlib
import io
import os
import shutil
import stat
import subprocess
import sys
import tarfile
import tempfile
import time

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
MAINTAINER = "Pascal 'Indus' Nowak <https://github.com/Indusfr>"

# Libraries the applications and plugins link to, and those JUCE opens at run time for its windows (X11).
DEB_DEPENDS = ('libc6 (>= 2.34), libstdc++6, libgcc-s1, libasound2 | libasound2t64, libfreetype6, libfontconfig1, '
               'libx11-6, libxext6, libxrandr2, libxinerama1, libxcursor1')
RPM_REQUIRES = 'alsa-lib, freetype, fontconfig, libX11, libXext, libXrandr, libXinerama, libXcursor'

APPS = {
    'stym2149': {
        'name': 'stym2149', 'title': 'STYM2149', 'exe': 'STYM2149', 'icon': 'STYM2149', 'data': 'STYM2149',
        'summary': 'YM2149F synthesizer: VST3, VST2, LV2, CLAP plugins and standalone application',
        'description': 'STYM2149 emulates the Yamaha YM2149F of the Atari ST and STE as an instrument: 3, 2x3, 16 or '
                       '32 channels, buzzer, sync buzzer, SID and FM voices, chipdrums, digidrums and STE DMA.',
        'categories': 'AudioVideo;Audio;Music;',
        'url': 'https://github.com/Indusfr/STYM2149',
        'plugin': 'STYM2149', 'readme': True,
        'mime': ['application/x-stym2149-project'],
    },
    'player': {
        'name': 'stym2149-player', 'title': 'STYM2149 Player', 'exe': 'STYM2149 Player', 'icon': 'STYM2149Player',
        'data': 'STYM2149 Player',
        'summary': 'YM, SNDH, maxYMiser, TTrak, YM-Tracker and module player of the Atari ST',
        'description': 'STYM2149 Player plays the tunes of the Atari ST (YM, SNDH, maxYMiser, TTrak, YM-Tracker) and '
                       'XM, MOD, S3M and OKT modules through the YM2149 or the STE DMA, with playlists and exports.',
        'categories': 'AudioVideo;Audio;Player;',
        'url': 'https://github.com/Indusfr/STYM2149',
        'plugin': None, 'readme': False,
        'mime': ['audio/x-sndh', 'audio/x-sc68', 'audio/x-ym', 'audio/x-maxymiser', 'audio/x-ym-tracker',
                 'audio/x-ttrak', 'audio/x-arkos-tracker', 'audio/x-xm', 'audio/x-mod', 'audio/x-s3m',
                 'audio/x-oktalyzer', 'audio/x-mpegurl', 'application/vnd.apple.mpegurl',
                 'application/x-stym2149-project'],
    },
    'synth': {
        'name': 'stym2149-synth', 'title': 'STYM2149 Synth', 'exe': 'STYM2149 Synth', 'icon': 'STYM2149Synth',
        'data': 'STYM2149 Synth',
        'summary': 'YM2149F synthesizer, instrument alone: VST3, VST2, LV2, CLAP plugins and standalone application',
        'description': 'STYM2149 Synth is the Synth view of STYM2149 as an instrument of its own: one sound of the '
                       'Yamaha YM2149F of the Atari ST and STE played from the keyboard, with the 1024 factory sounds.',
        'categories': 'AudioVideo;Audio;Music;',
        'url': 'https://github.com/Indusfr/STYM2149',
        'plugin': 'STYM2149 Synth', 'readme': True,
        'mime': [],
    },
}

# File types: those freedesktop.org's shared-mime-info lacks, declared by the packages that open them (the
# file managers then offer the program; update-mime-database runs from the system's triggers). .snd is left out: it is
# Sun's audio/basic too.
MIME_TYPES = {
    'audio/x-sndh': ('Atari SNDH tune', ['*.sndh']),
    'audio/x-sc68': ('Atari SC68 tune', ['*.sc68']),
    'audio/x-ym': ('YM tune of the Atari ST', ['*.ym', '*.ym2', '*.ym3', '*.ym5', '*.ym6']),
    'audio/x-maxymiser': ('maxYMiser song', ['*.mys', '*.myv']),
    'audio/x-ym-tracker': ('YM-Tracker song', ['*.ymt']),
    'audio/x-ttrak': ('TTrak song', ['*.tpm']),
    'audio/x-arkos-tracker': ('Arkos Tracker song', ['*.aks']),
    'audio/x-oktalyzer': ('Oktalyzer module', ['*.okt']),
    'application/x-stym2149-project': ('STYM2149 project', ['*.stym', '*.stympat', '*.stymsng']),
}
MIME_OWN = {'stym2149': ['application/x-stym2149-project'],
            'player': [t for t in MIME_TYPES if t != 'application/x-stym2149-project'] + ['application/x-stym2149-project'],
            'synth': []}


def mime_xml(app):
    out = ['<?xml version="1.0" encoding="UTF-8"?>',
           '<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">']
    for t in MIME_OWN[app]:
        comment, globs = MIME_TYPES[t]
        out.append(f'  <mime-type type="{t}">')
        out.append(f'    <comment>{comment}</comment>')
        out.extend(f'    <glob pattern="{g}"/>' for g in globs)
        out.append('  </mime-type>')
    out.append('</mime-info>')
    return '\n'.join(out) + '\n'


def copy(src, dst, mode=0o644):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)
    os.chmod(dst, mode)


def copytree(src, dst):
    for base, _, files in os.walk(src):
        for f in files:
            s = os.path.join(base, f)
            mode = 0o755 if os.access(s, os.X_OK) and f.endswith(('.so', '.clap')) else 0o644
            copy(s, os.path.join(dst, os.path.relpath(s, src)), mode)


def stage(app, art, tree):
    """The installed files under `tree`, as they land from /."""
    a = APPS[app]
    lib = os.path.join(tree, 'usr', 'lib', a['name'])
    copy(os.path.join(art, 'Standalone', a['exe']), os.path.join(lib, a['exe']), 0o755)
    os.makedirs(os.path.join(tree, 'usr', 'bin'), exist_ok=True)
    os.symlink(f'../lib/{a["name"]}/{a["exe"]}', os.path.join(tree, 'usr', 'bin', a['name']))
    # The Player without its window: /usr/bin/stym2149-player-cli, beside the Standalone folder.
    cli = os.path.join(art, 'stym2149-player-cli')
    if app == 'player' and os.path.exists(cli):
        copy(cli, os.path.join(lib, 'stym2149-player-cli'), 0o755)
        os.symlink(f'../lib/{a["name"]}/stym2149-player-cli', os.path.join(tree, 'usr', 'bin', 'stym2149-player-cli'))
    p = a['plugin']
    if p:
        copytree(os.path.join(art, 'VST3', f'{p}.vst3'), os.path.join(tree, 'usr', 'lib', 'vst3', f'{p}.vst3'))
        copy(os.path.join(art, 'VST', f'lib{p}.so'), os.path.join(tree, 'usr', 'lib', 'vst', f'{p}.so'), 0o755)
        copytree(os.path.join(art, 'LV2', f'{p}.lv2'), os.path.join(tree, 'usr', 'lib', 'lv2', f'{p}.lv2'))
        copy(os.path.join(art, 'CLAP', f'{p}.clap'), os.path.join(tree, 'usr', 'lib', 'clap', f'{p}.clap'), 0o755)
    share = os.path.join(tree, 'usr', 'share')
    for f in sorted(os.listdir(os.path.join(ROOT, 'languages'))):
        if f.endswith('.po'):
            copy(os.path.join(ROOT, 'languages', f), os.path.join(share, a['data'], 'Languages', f))
    # Fonts, icons and data read when the program starts: /usr/share/<data>/Assets.
    copytree(os.path.join(art, 'Assets'), os.path.join(share, a['data'], 'Assets'))
    for size in (16, 32, 48, 256):
        copy(os.path.join(ROOT, 'packaging', 'icon', f'{a["icon"]}-{size}.png'),
             os.path.join(share, 'icons', 'hicolor', f'{size}x{size}', 'apps', f'{a["name"]}.png'))
    desktop = os.path.join(share, 'applications', f'{a["name"]}.desktop')
    os.makedirs(os.path.dirname(desktop), exist_ok=True)
    with open(desktop, 'w', encoding='utf-8') as f:
        f.write(f'[Desktop Entry]\nType=Application\nName={a["title"]}\nComment={a["summary"]}\n'
                f'Exec={a["name"]} %F\nIcon={a["name"]}\nTerminal=false\nCategories={a["categories"]}\n')
        if a['mime']:
            f.write('MimeType=' + ';'.join(a['mime']) + ';\n')
    if MIME_OWN[app]:
        xml = os.path.join(share, 'mime', 'packages', f'{a["name"]}.xml')
        os.makedirs(os.path.dirname(xml), exist_ok=True)
        with open(xml, 'w', encoding='utf-8') as f:
            f.write(mime_xml(app))
    doc = os.path.join(share, 'doc', a['name'])
    for f in ('LICENSE', 'THIRD_PARTY.md'):
        copy(os.path.join(ROOT, f), os.path.join(doc, f))
    for f in ('MANUAL.md', 'MANUAL.fr.md', 'MANUAL.pdf', 'MANUAL.fr.pdf', 'CONTROLLERS.md', 'CONTROLLERS.fr.md',
              'CONTROLLERS.pdf', 'CONTROLLERS.fr.pdf'):
        copy(os.path.join(ROOT, 'docs', f), os.path.join(doc, f))
    # The man pages, compressed as the distributions keep them: /usr/share/man/man1, /usr/share/man/fr/man1.
    pages = [a['name']] + (['stym2149-player-cli'] if app == 'player' and os.path.exists(cli) else [])
    for page in pages:
        for lang in ('', 'fr'):
            with open(os.path.join(ROOT, 'docs', 'man', lang, f'{page}.1'), 'rb') as f:
                data = gzip.compress(f.read(), compresslevel=9, mtime=0)
            dst = os.path.join(share, 'man', lang, 'man1', f'{page}.1.gz')
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, 'wb') as f:
                f.write(data)
    if a['readme']:
        for f in ('README.md', 'README.fr.md'):
            copy(os.path.join(ROOT, f), os.path.join(doc, f))
    lic = os.path.join(ROOT, 'third_party', 'licenses')
    for f in sorted(os.listdir(lic)):
        copy(os.path.join(lic, f), os.path.join(doc, 'licenses', f))
    if shutil.which('strip'):  # symbol tables are not needed to run
        for base, _, files in os.walk(os.path.join(tree, 'usr', 'lib')):
            for f in files:
                p = os.path.join(base, f)
                if not os.path.islink(p) and (f.endswith(('.so', '.clap')) or f in (a['exe'], 'stym2149-player-cli')):
                    subprocess.run(['strip', '--strip-unneeded', p], check=False)


def tar_bytes(tree, members, mtime):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode='w:gz', format=tarfile.GNU_FORMAT) as t:
        for rel in members:
            info = t.gettarinfo(os.path.join(tree, rel), arcname='./' + rel if rel else '.')
            info.uid = info.gid = 0
            info.uname = info.gname = 'root'
            info.mtime = mtime
            if info.isfile():
                with open(os.path.join(tree, rel), 'rb') as f:
                    t.addfile(info, f)
            else:
                t.addfile(info)
    return buf.getvalue()


def walk(tree):
    out = ['']
    for base, dirs, files in os.walk(tree):
        dirs.sort()
        for n in sorted(dirs) + sorted(files):
            out.append(os.path.relpath(os.path.join(base, n), tree))
    return out


def deb(app, tree, version, build, outdir):
    a = APPS[app]
    mtime = int(time.time())
    members = walk(tree)
    data = tar_bytes(tree, members, mtime)
    size = sum(os.lstat(os.path.join(tree, m)).st_size for m in members if m and os.path.isfile(os.path.join(tree, m)))
    sums = ''
    for m in members:
        p = os.path.join(tree, m)
        if m and os.path.isfile(p) and not os.path.islink(p):
            with open(p, 'rb') as f:
                sums += f'{hashlib.md5(f.read()).hexdigest()}  {m}\n'
    control = (f'Package: {a["name"]}\nVersion: {version}-{build}\nArchitecture: amd64\nMaintainer: {MAINTAINER}\n'
               f'Installed-Size: {(size + 1023) // 1024}\nDepends: {DEB_DEPENDS}\nSection: sound\nPriority: optional\n'
               f'Homepage: {a["url"]}\nDescription: {a["summary"]}\n {a["description"]}\n')
    with tempfile.TemporaryDirectory() as c:
        with open(os.path.join(c, 'control'), 'w', encoding='utf-8') as f:
            f.write(control)
        with open(os.path.join(c, 'md5sums'), 'w', encoding='utf-8') as f:
            f.write(sums)
        ctrl = tar_bytes(c, ['', 'control', 'md5sums'], mtime)
    path = os.path.join(outdir, f'{a["name"]}_{version}-{build}_amd64.deb')
    with open(path, 'wb') as f:  # ar archive: debian-binary, control.tar.gz, data.tar.gz
        f.write(b'!<arch>\n')
        for name, body in (('debian-binary', b'2.0\n'), ('control.tar.gz', ctrl), ('data.tar.gz', data)):
            f.write(f'{name:<16}{mtime:<12}{0:<6}{0:<6}{"100644":<8}{len(body):<10}`\n'.encode())
            f.write(body)
            if len(body) % 2:
                f.write(b'\n')
    return path


def rpm(app, tree, version, build, outdir):
    a = APPS[app]
    if not shutil.which('rpmbuild'):
        print('::warning::rpmbuild missing (dnf install rpm-build): no .rpm of ' + a['name'], file=sys.stderr)
        return None
    files = []
    for m in walk(tree)[1:]:
        p = os.path.join(tree, m)
        q = '"/' + m.replace('%', '%%') + '"'
        if os.path.isdir(p) and not os.path.islink(p):
            # Only the folders of the package itself, not the system's (/usr, /usr/lib, /usr/share/icons...).
            mine = (m.startswith(('usr/lib/' + a['name'], 'usr/share/' + a['data'], 'usr/share/doc/' + a['name']))
                    or m.endswith(('.vst3', '.lv2')) or '.vst3/' in m or '.lv2/' in m)
            if mine:
                files.append('%dir ' + q)
        else:
            files.append(q)
    spec = (f'Name: {a["name"]}\nVersion: {version}\nRelease: {build}\nSummary: {a["summary"]}\nLicense: AGPL-3.0-only\n'
            f'URL: {a["url"]}\nBuildArch: x86_64\nRequires: {RPM_REQUIRES}\nAutoReqProv: yes\n\n'
            f'%description\n{a["description"]}\n\n%install\ncp -a "{tree}/." "%{{buildroot}}/"\n\n'
            '%files\n' + '\n'.join(files) + '\n')
    with tempfile.TemporaryDirectory() as top:
        sp = os.path.join(top, 'pkg.spec')
        with open(sp, 'w', encoding='utf-8') as f:
            f.write(spec)
        subprocess.run(['rpmbuild', '-bb', '--quiet', '--define', f'_topdir {top}',
                        '--define', '__strip /bin/true', '--define', '_build_id_links none',
                        '--define', 'debug_package %{nil}', sp], check=True)
        for base, _, fs in os.walk(os.path.join(top, 'RPMS')):
            for f in fs:
                shutil.copy(os.path.join(base, f), outdir)
                return os.path.join(outdir, f)
    return None


def main():
    # The per-user install of the archives (install.sh): `--mime stym2149|player` prints the MimeType line of
    # its menu entry, then the shared-mime-info XML of its types.
    if len(sys.argv) == 3 and sys.argv[1] == '--mime' and sys.argv[2] in APPS:
        a = APPS[sys.argv[2]]
        print('MimeType=' + ';'.join(a['mime']) + ';' if a['mime'] else '')
        if MIME_OWN[sys.argv[2]]:
            print(mime_xml(sys.argv[2]), end='')
        return 0
    if len(sys.argv) != 6 or sys.argv[1] not in APPS:
        print(__doc__ or 'usage: make_packages.py stym2149|player|synth <artefacts> <version> <build> <output>',
              file=sys.stderr)
        return 2
    app, art, version, build, outdir = sys.argv[1:]
    os.makedirs(outdir, exist_ok=True)
    outdir = os.path.abspath(outdir)
    with tempfile.TemporaryDirectory() as tree:
        os.chmod(tree, 0o755)  # the root of the package: /
        stage(app, os.path.abspath(art), tree)
        for p in (deb(app, tree, version, build, outdir), rpm(app, tree, version, build, outdir)):
            if p:
                print(p)
    return 0


if __name__ == '__main__':
    sys.exit(main())
