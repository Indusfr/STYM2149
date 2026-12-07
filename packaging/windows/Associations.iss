; STYM2149 — the file associations of the Windows installers (Indus, 15/11/2026 20:35-20:40)
; Programming: Pascal 'Indus' Nowak (with Claude's help).
; Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
;
; Included by STYM2149Player.iss and STYM2149.iss (STYM2149 alone and the suite). Before the #include, the script
; defines what it installs:
;   AssocPlayerExe   the STYM2149 Player's executable ("{app}\STYM2149 Player.exe"...), and AssocPlayerCond the end of
;                    its lines ("; Components: player" in the suite, "" otherwise);
;   AssocStymExe     STYM2149's executable, and AssocStymCond the end of its lines.
; In the suite, WantPart is defined before the #include: STYM2149's application is a version checked on its
; own page; the task, whose Check is called before that page, follows the program's component.
; Each program is listed in Open with for its files (OpenWithProgids, always); the tasks make it the default program:
; the Atari tunes and the playlists checked, the PC modules (which another player may own) unchecked. A .stym project
; opens in STYM2149 by default, in the STYM2149 Player when STYM2149 is not installed. The uninstaller takes back
; what it wrote.

#ifndef AssocPlayerCond
  #define AssocPlayerCond ""
#endif
#ifndef AssocStymCond
  #define AssocStymCond ""
#endif

[Setup]
ChangesAssociations=yes

[CustomMessages]
en.AssocGroup=File associations:
fr.AssocGroup=Associations de fichiers :
de.AssocGroup=Dateizuordnungen:
es.AssocGroup=Asociaciones de archivos:
pt.AssocGroup=Associações de arquivos:
it.AssocGroup=Associazioni dei file:
en.AssocTunes=Open the Atari tunes with STYM2149 Player (.sndh, .sc68, .snd, .ym, .mys, .ymt, .tpm, .aks...)
fr.AssocTunes=Ouvrir les musiques Atari avec STYM2149 Player (.sndh, .sc68, .snd, .ym, .mys, .ymt, .tpm, .aks...)
de.AssocTunes=Atari-Musik mit STYM2149 Player öffnen (.sndh, .sc68, .snd, .ym, .mys, .ymt, .tpm, .aks...)
es.AssocTunes=Abrir las músicas Atari con STYM2149 Player (.sndh, .sc68, .snd, .ym, .mys, .ymt, .tpm, .aks...)
pt.AssocTunes=Abrir as músicas Atari com o STYM2149 Player (.sndh, .sc68, .snd, .ym, .mys, .ymt, .tpm, .aks...)
it.AssocTunes=Aprire le musiche Atari con STYM2149 Player (.sndh, .sc68, .snd, .ym, .mys, .ymt, .tpm, .aks...)
en.AssocMods=Open the PC modules with STYM2149 Player (.xm, .mod, .s3m, .okt)
fr.AssocMods=Ouvrir les modules PC avec STYM2149 Player (.xm, .mod, .s3m, .okt)
de.AssocMods=PC-Module mit STYM2149 Player öffnen (.xm, .mod, .s3m, .okt)
es.AssocMods=Abrir los módulos PC con STYM2149 Player (.xm, .mod, .s3m, .okt)
pt.AssocMods=Abrir os módulos PC com o STYM2149 Player (.xm, .mod, .s3m, .okt)
it.AssocMods=Aprire i moduli PC con STYM2149 Player (.xm, .mod, .s3m, .okt)
en.AssocLists=Open the playlists with STYM2149 Player (.m3u, .m3u8)
fr.AssocLists=Ouvrir les listes de lecture avec STYM2149 Player (.m3u, .m3u8)
de.AssocLists=Wiedergabelisten mit STYM2149 Player öffnen (.m3u, .m3u8)
es.AssocLists=Abrir las listas de reproducción con STYM2149 Player (.m3u, .m3u8)
pt.AssocLists=Abrir as listas de reprodução com o STYM2149 Player (.m3u, .m3u8)
it.AssocLists=Aprire le playlist con STYM2149 Player (.m3u, .m3u8)
en.AssocStym=Open the STYM2149 projects (.stym, .stympat, .stymsng)
fr.AssocStym=Ouvrir les projets STYM2149 (.stym, .stympat, .stymsng)
de.AssocStym=STYM2149-Projekte öffnen (.stym, .stympat, .stymsng)
es.AssocStym=Abrir los proyectos STYM2149 (.stym, .stympat, .stymsng)
pt.AssocStym=Abrir os projetos STYM2149 (.stym, .stympat, .stymsng)
it.AssocStym=Aprire i progetti STYM2149 (.stym, .stympat, .stymsng)
en.AssocTuneType=Atari tune
fr.AssocTuneType=Musique Atari
de.AssocTuneType=Atari-Musik
es.AssocTuneType=Música Atari
pt.AssocTuneType=Música Atari
it.AssocTuneType=Musica Atari
en.AssocListType=Playlist
fr.AssocListType=Liste de lecture
de.AssocListType=Wiedergabeliste
es.AssocListType=Lista de reproducción
pt.AssocListType=Lista de reprodução
it.AssocListType=Playlist
en.AssocStymType=STYM2149 project
fr.AssocStymType=Projet STYM2149
de.AssocStymType=STYM2149-Projekt
es.AssocStymType=Proyecto STYM2149
pt.AssocStymType=Projeto STYM2149
it.AssocStymType=Progetto STYM2149

[Tasks]
#ifdef AssocPlayerExe
Name: "assoctunes"; Description: "{cm:AssocTunes}"; GroupDescription: "{cm:AssocGroup}"{#AssocPlayerCond}
Name: "assocmods"; Description: "{cm:AssocMods}"; GroupDescription: "{cm:AssocGroup}"; Flags: unchecked{#AssocPlayerCond}
Name: "assoclists"; Description: "{cm:AssocLists}"; GroupDescription: "{cm:AssocGroup}"{#AssocPlayerCond}
#endif
#if defined(AssocPlayerExe) && defined(AssocStymExe)
Name: "assocstym"; Description: "{cm:AssocStym}"; GroupDescription: "{cm:AssocGroup}"; Components: stym2149 or player
#elif defined(AssocStymExe)
Name: "assocstym"; Description: "{cm:AssocStym}"; GroupDescription: "{cm:AssocGroup}"{#AssocStymCond}
#else
Name: "assocstym"; Description: "{cm:AssocStym}"; GroupDescription: "{cm:AssocGroup}"{#AssocPlayerCond}
#endif

[Registry]
; The program types (ProgID): their name, icon and open command.
#ifdef AssocPlayerExe
#define public PlayerOpen '"""' + AssocPlayerExe + '"" ""%1"""'
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Tune"; ValueType: string; ValueName: ""; ValueData: "{cm:AssocTuneType}"; Flags: uninsdeletekey{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Tune\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{#AssocPlayerExe},0"{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Tune\shell\open\command"; ValueType: string; ValueName: ""; ValueData: {#PlayerOpen}{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Playlist"; ValueType: string; ValueName: ""; ValueData: "{cm:AssocListType}"; Flags: uninsdeletekey{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Playlist\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{#AssocPlayerExe},0"{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Playlist\shell\open\command"; ValueType: string; ValueName: ""; ValueData: {#PlayerOpen}{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Project"; ValueType: string; ValueName: ""; ValueData: "{cm:AssocStymType}"; Flags: uninsdeletekey{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{#AssocPlayerExe},0"{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\STYM2149Player.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: {#PlayerOpen}{#AssocPlayerCond}
; Open with: the Player for every file it plays.
#define public PlayerExeName "STYM2149 Player.exe"
Root: HKA; Subkey: "Software\Classes\Applications\{#PlayerExeName}"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "STYM2149 Player"; Flags: uninsdeletekey{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\Applications\{#PlayerExeName}\shell\open\command"; ValueType: string; ValueName: ""; ValueData: {#PlayerOpen}{#AssocPlayerCond}
#sub PlayerExt
Root: HKA; Subkey: "Software\Classes\{#AssocExt}\OpenWithProgids"; ValueType: string; ValueName: "{#AssocProg}"; ValueData: ""; Flags: uninsdeletevalue{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\Applications\{#PlayerExeName}\SupportedTypes"; ValueType: string; ValueName: "{#AssocExt}"; ValueData: ""{#AssocPlayerCond}
Root: HKA; Subkey: "Software\Classes\{#AssocExt}"; ValueType: string; ValueName: ""; ValueData: "{#AssocProg}"; Flags: uninsdeletevalue; Tasks: {#AssocTask}; Check: {#AssocCheck}{#AssocPlayerCond}
#endsub
; A Check takes functions only (ISCC refuses the literal True): AssocAlways, in [Code] below.
#define AssocCheck "AssocAlways"
#define AssocProg "STYM2149Player.Tune"
#define AssocTask "assoctunes"
#define AssocExt ".sndh"
#expr PlayerExt
#define AssocExt ".sc68"
#expr PlayerExt
#define AssocExt ".snd"
#expr PlayerExt
#define AssocExt ".ym"
#expr PlayerExt
#define AssocExt ".ym2"
#expr PlayerExt
#define AssocExt ".ym3"
#expr PlayerExt
#define AssocExt ".ym5"
#expr PlayerExt
#define AssocExt ".ym6"
#expr PlayerExt
#define AssocExt ".mys"
#expr PlayerExt
#define AssocExt ".myv"
#expr PlayerExt
#define AssocExt ".ymt"
#expr PlayerExt
#define AssocExt ".tpm"
#expr PlayerExt
#define AssocExt ".aks"
#expr PlayerExt
#define AssocTask "assocmods"
#define AssocExt ".xm"
#expr PlayerExt
#define AssocExt ".mod"
#expr PlayerExt
#define AssocExt ".s3m"
#expr PlayerExt
#define AssocExt ".okt"
#expr PlayerExt
#define AssocProg "STYM2149Player.Playlist"
#define AssocTask "assoclists"
#define AssocExt ".m3u"
#expr PlayerExt
#define AssocExt ".m3u8"
#expr PlayerExt
; A project: the Player is its default program only when STYM2149 is not installed (nor being installed).
#define AssocProg "STYM2149Player.Project"
#define AssocTask "assocstym"
#define AssocCheck "not StymOwnsProjects"
#define AssocExt ".stym"
#expr PlayerExt
#define AssocExt ".stympat"
#expr PlayerExt
#define AssocExt ".stymsng"
#expr PlayerExt
#endif

#ifdef AssocStymExe
#define public StymOpen '"""' + AssocStymExe + '"" ""%1"""'
Root: HKA; Subkey: "Software\Classes\STYM2149.Project"; ValueType: string; ValueName: ""; ValueData: "{cm:AssocStymType}"; Flags: uninsdeletekey{#AssocStymCond}
Root: HKA; Subkey: "Software\Classes\STYM2149.Project\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{#AssocStymExe},0"{#AssocStymCond}
Root: HKA; Subkey: "Software\Classes\STYM2149.Project\shell\open\command"; ValueType: string; ValueName: ""; ValueData: {#StymOpen}{#AssocStymCond}
#sub StymExt
Root: HKA; Subkey: "Software\Classes\{#AssocExt}\OpenWithProgids"; ValueType: string; ValueName: "STYM2149.Project"; ValueData: ""; Flags: uninsdeletevalue{#AssocStymCond}
Root: HKA; Subkey: "Software\Classes\{#AssocExt}"; ValueType: string; ValueName: ""; ValueData: "STYM2149.Project"; Flags: uninsdeletevalue; Tasks: assocstym{#AssocStymCond}
#endsub
#define AssocExt ".stym"
#expr StymExt
#define AssocExt ".stympat"
#expr StymExt
#define AssocExt ".stymsng"
#expr StymExt
#endif

[Code]
// The Check of the associations that have no condition.
function AssocAlways(): Boolean;
begin
  Result := True;
end;

// The projects belong to STYM2149 when it is being installed by this setup, or already is (its program type exists).
function StymOwnsProjects(): Boolean;
begin
#if defined(AssocStymExe) && defined(AssocPlayerExe)
  Result := WantPart('stym2149\app');
#elif defined(AssocStymExe)
  Result := True;
#else
  Result := RegKeyExists(HKEY_LOCAL_MACHINE, 'Software\Classes\STYM2149.Project');
#endif
end;
