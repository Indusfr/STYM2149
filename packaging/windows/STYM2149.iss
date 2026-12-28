; STYM2149 — Windows installer for all users
; Programming: Pascal 'Indus' Nowak (with Claude's help).
; Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
;
; Built by the CI with Inno Setup 6.3 or later:
;   ISCC.exe /DAppVersion=0.9.0 [/DBuild=<CI run number>] /DArtefacts=<build-plugin\src\plugin\STYM2149_artefacts\Release>
;            [/DArtefacts32=<the same folder of the Windows x86 build>] /DRepo=<repository>
;            /O<output folder> packaging\windows\STYM2149.iss
; Needs administrator rights. The VST3 and VST2 plugins go to the folders chosen on their own pages,
; which propose C:\Program Files\Common Files\VST3\PRISM and C:\Program Files\VstPlugins\PRISM (Indus, 04/11/2026
; 21:08-21:14; hosts scan the VST3 folder and its subfolders), CLAP to the system-wide folder that hosts scan by default
; (C:\Program Files\Common Files\CLAP), the application to
; C:\Program Files\PRISM\STYM2149 by default,
; the tooltip languages checked on their page (PO files: French, German, Spanish, Portuguese, Italian;
; English is built in) to Languages in the data folder
; chosen on its own page (Indus 04/11/2026 21:21; C:\ProgramData\STYM2149 proposed), which the installer writes
; to the registry value HKLM\SOFTWARE\PRISM\STYM2149\DataDir (in both registry views) for the plugins and the
; application.
; No AAX. Not signed: Windows SmartScreen warns on the first run, as the manual explains.
; With Artefacts32, the installer also holds the 32-bit plugins for 32-bit hosts: CLAP in
; C:\Program Files (x86)\Common Files, VST3 and VST2 in the folders chosen on their own pages, proposing
; C:\Program Files (x86)\Common Files\VST3\PRISM and C:\Program Files (x86)\VSTPlugIns\PRISM.
; It then also runs on 32-bit Windows, where it installs the 32-bit plugins and the 32-bit application. The folder
; constants without "64" are the 64-bit folders in 64-bit install mode, so that the script also runs in 32-bit mode.
;
; The same script makes the single installer of STYM2149, STYM2149 Synth and the STYM2149 Player (Indus
; 15/11/2026 11:33-11:34: four Windows installers, the three of their own and this one):
;   ISCC.exe /DSuite /DArtefacts=... [/DArtefacts32=...] /DArtefactsSynth=<...\STYM2149Synth_artefacts\Release>
;            [/DArtefactsSynth32=<the same folder of the x86 build>] /DArtefactsPlayer=<...\STYM2149Player_artefacts\Release>
;            /DAppVersion=... [/DBuild=...] /DRepo=... /O<output folder> packaging\windows\STYM2149.iss
; STYM2149-Suite-<version>-<arch>-setup.exe, its own AppId: one component per program (STYM2149, STYM2149 Synth, the
; STYM2149 Player), then a page of versions (plugins, application) for STYM2149 and one for STYM2149 Synth,
; the applications in C:\Program Files\PRISM\<program> (the folder chosen is PRISM),
; the plugins of both instruments in the same VST2 and VST3 folders, the languages of the Synth and the Player in
; C:\ProgramData\STYM2149 Synth and C:\ProgramData\STYM2149 Player, where they read them. Before installing a program, it
; runs the uninstaller of that program's own installer when it finds one, so that Windows lists it once.

#ifndef AppVersion
  #error Pass the version: /DAppVersion=x.y.z
#endif
#ifndef Artefacts
  #error Pass the JUCE artefacts folder: /DArtefacts=...\STYM2149_artefacts\Release
#endif
#ifndef Repo
  #define Repo "..\.."
#endif
; Suite: CP prefixes STYM2149's components, AppSub is the folder of STYM2149 in the application folder.
#ifdef Suite
  #ifndef ArtefactsSynth
    #error Pass the STYM2149 Synth artefacts folder: /DArtefactsSynth=...\STYM2149Synth_artefacts\Release
  #endif
  #ifndef ArtefactsPlayer
    #error Pass the STYM2149 Player artefacts folder: /DArtefactsPlayer=...\STYM2149Player_artefacts\Release
  #endif
  #define AppTitle "STYM2149 Suite"
  #define FilePrefix "STYM2149-Suite"
  #define CP "stym2149\"
  #define AppSub "\STYM2149"
#else
  #define AppTitle "STYM2149"
  #define FilePrefix "STYM2149"
  #define CP ""
  #define AppSub ""
#endif
; What an entry needs: a component of the components page (Part("x64\vst3"), PartIf("app", "<check>")), or
; in the suite a version checked on the page of versions of STYM2149 or STYM2149 Synth (Part("synth\x64\vst3")), which
; Inno Setup only reaches through a Check function.
#ifdef Suite
  #define Part(str C) "Check: WantPart('" + C + "')"
  #define PartIf(str C, str K) "Check: WantPart('" + C + "') and " + K
#else
  #define Part(str C) "Components: " + C
  #define PartIf(str C, str K) "Components: " + C + "; Check: " + K
#endif
; The build number, shown by Fuji > Information, goes into the file name and the name of the installed version.
#ifdef Artefacts32
  #define ArchName "windows"
#else
  #define ArchName "windows-x64"
#endif
#ifdef Build
  #define BuildSuffix "-build" + Build
  #define BuildLabel " build " + Build
#else
  #define BuildSuffix ""
  #define BuildLabel ""
#endif

[Setup]
#ifdef Suite
AppId={{5D93ADF7-746C-4466-A6278420C36}
#else
AppId={{50AB0BA1-66D4-4A91-AB65-1FBDB8849998}
#endif
AppName={#AppTitle}
AppVersion={#AppVersion}
AppVerName={#AppTitle} {#AppVersion}{#BuildLabel}
AppPublisher=PRISM
AppPublisherURL=https://github.com/Indusfr/STYM2149
AppSupportURL=https://github.com/Indusfr/STYM2149/issues
AppCopyright=Copyright © 2026 Indus / PRISM
VersionInfoVersion={#AppVersion}
PrivilegesRequired=admin
; Application folder (sixth DAW test, item 71), for an update too: the folder of the former versions
; (C:\Program Files\Indus) is not offered again, its files are removed below.
#ifdef Suite
DefaultDirName={commonpf}\PRISM
#else
DefaultDirName={commonpf}\PRISM\STYM2149
#endif
UsePreviousAppDir=no
DisableDirPage=no
; The old per-user plugin folders are cleaned below; they belong to the user who runs the installer.
UsedUserAreasWarning=no
DefaultGroupName=STYM2149
DisableProgramGroupPage=yes
LicenseFile={#Repo}\LICENSE
OutputBaseFilename={#FilePrefix}-{#AppVersion}{#BuildSuffix}-{#ArchName}-setup
Compression=lzma2/max
SolidCompression=yes
#ifdef Artefacts32
ArchitecturesAllowed=x86compatible x64compatible
#else
ArchitecturesAllowed=x64compatible
#endif
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
; Application icon: the installer's own icon; the application carries it too (ICON_BIG and ICON_SMALL).
SetupIconFile={#Repo}\packaging\icon\STYM2149.ico
UninstallDisplayName={#AppTitle}
UninstallDisplayIcon={app}{#AppSub}\STYM2149.exe

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "pt"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"

[CustomMessages]
; FullInstallation and CustomInstallation are [Messages] of the language files, which {cm:...} cannot read: the setup
; types get their own messages, worded as in those files.
en.TypeFull=Full installation
en.TypeCustom=Custom installation
fr.TypeFull=Installation complète
fr.TypeCustom=Installation personnalisée
de.TypeFull=Vollständige Installation
de.TypeCustom=Benutzerdefinierte Installation
es.TypeFull=Instalación completa
es.TypeCustom=Instalación personalizada
pt.TypeFull=Instalação completa
pt.TypeCustom=Instalação personalizada
it.TypeFull=Installazione completa
it.TypeCustom=Installazione personalizzata
en.CompX64=64-bit plugins
en.CompX86=32-bit plugins
en.CompVst3=VST3
en.CompClap=CLAP
en.CompVst2=VST2
en.DataDirCaption=Data folder
en.DataDirDesc=Where should the STYM2149 data be installed?
en.DataDirHint=The plugins and the application read their data (the interface and tooltip languages, the fonts, icons and sounds) from this folder. Choose a folder, then click Next.
en.Vst3DirCaption=VST3 plugin folder
en.Vst3DirDesc64=Where should the 64-bit VST3 plugin be installed?
en.Vst3DirDesc32=Where should the 32-bit VST3 plugin be installed?
en.Vst3DirHint=Hosts look for VST3 plugins in the VST3 folder of Common Files and its subfolders. Choose a folder, then click Next.
en.Vst2DirCaption=VST2 plugin folder
en.Vst2DirDesc64=Where should the 64-bit VST2 plugin be installed?
en.Vst2DirDesc32=Where should the 32-bit VST2 plugin be installed?
en.Vst2DirHint=Choose the VST2 plugin folder that your host scans, then click Next. If your host does not find STYM2149, add this folder to its VST2 folders.
en.CompApp=Standalone application
en.DesktopIcons=Create desktop icons
en.PartsDesc=Which parts of %1 should be installed?
en.PartsNone=Check at least one part of %1, or go back and uncheck %1.
fr.CompX64=Plugins 64 bits
fr.CompX86=Plugins 32 bits
fr.CompVst3=VST3
fr.CompClap=CLAP
fr.CompVst2=VST2
fr.DataDirCaption=Dossier des données
fr.DataDirDesc=Où installer les données de STYM2149 ?
fr.DataDirHint=Les plugins et l'application lisent leurs données (les langues de l'interface et des infobulles, les polices, les icônes et les sons) dans ce dossier. Choisissez un dossier, puis cliquez sur Suivant.
fr.Vst3DirCaption=Dossier du plugin VST3
fr.Vst3DirDesc64=Où installer le plugin VST3 64 bits ?
fr.Vst3DirDesc32=Où installer le plugin VST3 32 bits ?
fr.Vst3DirHint=Les hôtes cherchent les plugins VST3 dans le dossier VST3 de Common Files et ses sous-dossiers. Choisissez un dossier, puis cliquez sur Suivant.
fr.Vst2DirCaption=Dossier du plugin VST2
fr.Vst2DirDesc64=Où installer le plugin VST2 64 bits ?
fr.Vst2DirDesc32=Où installer le plugin VST2 32 bits ?
fr.Vst2DirHint=Choisissez le dossier de plugins VST2 que parcourt votre hôte, puis cliquez sur Suivant. Si votre hôte ne trouve pas STYM2149, ajoutez ce dossier à ses dossiers VST2.
fr.CompApp=Application autonome
fr.DesktopIcons=Créer des icônes sur le Bureau
fr.PartsDesc=Quels sont les éléments de %1 à installer ?
fr.PartsNone=Cochez au moins un élément de %1, ou revenez en arrière et décochez %1.
de.CompX64=64-Bit-Plugins
de.CompX86=32-Bit-Plugins
de.CompVst3=VST3
de.CompClap=CLAP
de.CompVst2=VST2
de.DataDirCaption=Datenordner
de.DataDirDesc=Wohin sollen die Daten von STYM2149 installiert werden?
de.DataDirHint=Die Plugins und die Anwendung lesen ihre Daten (die Sprachen der Oberfläche und der Tooltips, die Schriften, Symbole und Klänge) aus diesem Ordner. Wählen Sie einen Ordner und klicken Sie auf Weiter.
de.Vst3DirCaption=VST3-Plugin-Ordner
de.Vst3DirDesc64=Wohin soll das 64-Bit-VST3-Plugin installiert werden?
de.Vst3DirDesc32=Wohin soll das 32-Bit-VST3-Plugin installiert werden?
de.Vst3DirHint=Hosts suchen VST3-Plugins im VST3-Ordner von Common Files und seinen Unterordnern. Wählen Sie einen Ordner und klicken Sie auf Weiter.
de.Vst2DirCaption=VST2-Plugin-Ordner
de.Vst2DirDesc64=Wohin soll das 64-Bit-VST2-Plugin installiert werden?
de.Vst2DirDesc32=Wohin soll das 32-Bit-VST2-Plugin installiert werden?
de.Vst2DirHint=Wählen Sie den VST2-Plugin-Ordner, den Ihr Host durchsucht, und klicken Sie auf Weiter. Findet Ihr Host STYM2149 nicht, fügen Sie diesen Ordner zu seinen VST2-Ordnern hinzu.
de.CompApp=Eigenständige Anwendung
de.DesktopIcons=Desktop-Symbole erstellen
de.PartsDesc=Welche Bestandteile von %1 sollen installiert werden?
de.PartsNone=Wählen Sie mindestens einen Bestandteil von %1 aus, oder gehen Sie zurück und deaktivieren Sie %1.
es.CompX64=Plugins de 64 bits
es.CompX86=Plugins de 32 bits
es.CompVst3=VST3
es.CompClap=CLAP
es.CompVst2=VST2
es.DataDirCaption=Carpeta de datos
es.DataDirDesc=¿Dónde instalar los datos de STYM2149?
es.DataDirHint=Los plugins y la aplicación leen sus datos (los idiomas de la interfaz y de la ayuda emergente, las fuentes, los iconos y los sonidos) de esta carpeta. Elija una carpeta y haga clic en Siguiente.
es.Vst3DirCaption=Carpeta del plugin VST3
es.Vst3DirDesc64=¿Dónde instalar el plugin VST3 de 64 bits?
es.Vst3DirDesc32=¿Dónde instalar el plugin VST3 de 32 bits?
es.Vst3DirHint=Los hosts buscan los plugins VST3 en la carpeta VST3 de Common Files y sus subcarpetas. Elija una carpeta y haga clic en Siguiente.
es.Vst2DirCaption=Carpeta del plugin VST2
es.Vst2DirDesc64=¿Dónde instalar el plugin VST2 de 64 bits?
es.Vst2DirDesc32=¿Dónde instalar el plugin VST2 de 32 bits?
es.Vst2DirHint=Elija la carpeta de plugins VST2 que explora su host y haga clic en Siguiente. Si su host no encuentra STYM2149, añada esta carpeta a sus carpetas VST2.
es.CompApp=Aplicación independiente
es.DesktopIcons=Crear iconos en el escritorio
es.PartsDesc=¿Qué elementos de %1 desea instalar?
es.PartsNone=Marque al menos un elemento de %1, o vuelva atrás y desmarque %1.
pt.CompX64=Plugins de 64 bits
pt.CompX86=Plugins de 32 bits
pt.CompVst3=VST3
pt.CompClap=CLAP
pt.CompVst2=VST2
pt.DataDirCaption=Pasta de dados
pt.DataDirDesc=Onde instalar os dados do STYM2149?
pt.DataDirHint=Os plugins e a aplicação leem os seus dados (os idiomas da interface e das dicas, os tipos de letra, os ícones e os sons) desta pasta. Escolha uma pasta e clique em Avançar.
pt.Vst3DirCaption=Pasta do plugin VST3
pt.Vst3DirDesc64=Onde instalar o plugin VST3 de 64 bits?
pt.Vst3DirDesc32=Onde instalar o plugin VST3 de 32 bits?
pt.Vst3DirHint=Os hosts procuram os plugins VST3 na pasta VST3 de Common Files e nas suas subpastas. Escolha uma pasta e clique em Avançar.
pt.Vst2DirCaption=Pasta do plugin VST2
pt.Vst2DirDesc64=Onde instalar o plugin VST2 de 64 bits?
pt.Vst2DirDesc32=Onde instalar o plugin VST2 de 32 bits?
pt.Vst2DirHint=Escolha a pasta de plugins VST2 que o seu host verifica e clique em Avançar. Se o seu host não encontrar o STYM2149, adicione esta pasta às pastas VST2 dele.
pt.CompApp=Aplicativo independente
pt.DesktopIcons=Criar ícones na área de trabalho
pt.PartsDesc=Quais elementos do %1 instalar?
pt.PartsNone=Marque pelo menos um elemento do %1, ou volte e desmarque o %1.
it.CompX64=Plugin a 64 bit
it.CompX86=Plugin a 32 bit
it.CompVst3=VST3
it.CompClap=CLAP
it.CompVst2=VST2
it.DataDirCaption=Cartella dei dati
it.DataDirDesc=Dove installare i dati di STYM2149?
it.DataDirHint=I plugin e l'applicazione leggono i loro dati (le lingue dell'interfaccia e dei suggerimenti, i caratteri, le icone e i suoni) da questa cartella. Scegliere una cartella, quindi fare clic su Avanti.
it.Vst3DirCaption=Cartella del plugin VST3
it.Vst3DirDesc64=Dove installare il plugin VST3 a 64 bit?
it.Vst3DirDesc32=Dove installare il plugin VST3 a 32 bit?
it.Vst3DirHint=Gli host cercano i plugin VST3 nella cartella VST3 di Common Files e nelle sue sottocartelle. Scegliere una cartella, quindi fare clic su Avanti.
it.Vst2DirCaption=Cartella del plugin VST2
it.Vst2DirDesc64=Dove installare il plugin VST2 a 64 bit?
it.Vst2DirDesc32=Dove installare il plugin VST2 a 32 bit?
it.Vst2DirHint=Scegliere la cartella dei plugin VST2 analizzata dall'host, quindi fare clic su Avanti. Se l'host non trova STYM2149, aggiungere questa cartella alle sue cartelle VST2.
it.CompApp=Applicazione standalone
it.DesktopIcons=Crea icone sul desktop
it.PartsDesc=Quali elementi di %1 installare?
it.PartsNone=Selezionare almeno un elemento di %1, oppure tornare indietro e deselezionare %1.

[Types]
Name: "full"; Description: "{cm:TypeFull}"
Name: "custom"; Description: "{cm:TypeCustom}"; Flags: iscustom

[Components]
#ifdef Suite
; The suite (Indus 20/11/2026): this page chooses the programs; the versions of STYM2149 and STYM2149 Synth
; (plugins of each format and architecture, standalone application) are chosen on a page of their own after it, shown
; when the program is checked (see WantPart).
Name: "stym2149"; Description: "STYM2149 (Studio)"; Types: full custom
Name: "synth"; Description: "STYM2149 Synth"; Types: full custom
Name: "player"; Description: "STYM2149 Player"; Types: full custom; Check: Is64BitInstallMode
#else
; The 64-bit plugins only in 64-bit install mode; the 32-bit ones only with Artefacts32.
; Grouped by architecture, 32-bit first, VST2, VST3 and CLAP in each (Indus, 06/11/2026 04:10-04:13).
#ifdef Artefacts32
Name: "x86"; Description: "{cm:CompX86}"; Types: full custom
Name: "x86\vst2"; Description: "{cm:CompVst2}"; Types: full custom
Name: "x86\vst3"; Description: "{cm:CompVst3}"; Types: full custom
Name: "x86\clap"; Description: "{cm:CompClap}"; Types: full custom
#endif
Name: "x64"; Description: "{cm:CompX64}"; Types: full custom; Check: Is64BitInstallMode
Name: "x64\vst2"; Description: "{cm:CompVst2}"; Types: full custom; Check: Is64BitInstallMode
Name: "x64\vst3"; Description: "{cm:CompVst3}"; Types: full custom; Check: Is64BitInstallMode
Name: "x64\clap"; Description: "{cm:CompClap}"; Types: full custom; Check: Is64BitInstallMode
Name: "app"; Description: "{cm:CompApp}"; Types: full custom
#endif

; The languages to install, on a page of their own.
#include "LanguageChoice.iss"

#ifdef Suite
[Code]
// Here, before a section header, so that the lines that follow (";" comments, which [Code] would read as Pascal) end
// it; before Associations.iss too, whose [Code] calls WantPart.
// The versions of STYM2149 and STYM2149 Synth (Indus 20/11/2026): a page for each, titled with its name, with a tree of
// check boxes, after the components page, shown when its program is checked: the 32-bit plugins (VST2, VST3, CLAP; with Artefacts32 and
// ArtefactsSynth32), the 64-bit plugins (in 64-bit install mode), and the standalone application. Keys: 'x86\vst2'...
// 'x64\clap', 'app', as the components of STYM2149 alone; each choice is kept for the next installation.
var
  StudioPage, SynthPage: TWizardPage;
  StudioList, SynthList: TNewCheckListBox;
  StudioKeys, SynthKeys: TArrayOfString;

// True when the version Key is checked in List.
function PartChecked(List: TNewCheckListBox; Keys: TArrayOfString; Key: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  if List = nil then
    Exit;
  for I := 0 to GetArrayLength(Keys) - 1 do
    if Keys[I] = Key then begin
      Result := List.Checked[I];
      Exit;
    end;
end;

// Part: 'stym2149\x64\vst3', 'synth\app'... True when the program is checked on the components page and the version
// on its page.
function WantPart(Part: String): Boolean;
var
  P: Integer;
  Prog, Key: String;
begin
  P := Pos('\', Part);
  Prog := Copy(Part, 1, P - 1);
  Key := Copy(Part, P + 1, Length(Part) - P);
  Result := WizardIsComponentSelected(Prog);
  if not Result then
    Exit;
  if Prog = 'stym2149' then
    Result := PartChecked(StudioList, StudioKeys, Key)
  else
    Result := PartChecked(SynthList, SynthKeys, Key);
end;

// Name of the previous data of the version Key ('Studio_x64_vst3'...).
function PartData(Prefix, Key: String): String;
begin
  Result := Key;
  StringChangeEx(Result, '\', '_', True);
  Result := Prefix + Result;
end;

// Adds a line to the tree of List, checked, with its Key beside ('' for a branch, whose box follows its leaves).
procedure AddPart(List: TNewCheckListBox; var Keys: TArrayOfString; Key, Caption: String; Level: Byte);
var
  N: Integer;
begin
  N := List.AddCheckBox(Caption, '', Level, True, True, False, True, nil);
  SetArrayLength(Keys, N + 1);
  Keys[N] := Key;
end;

// The branch of the plugins of one architecture (Arch: 'x86', 'x64'; Caption: CompX86, CompX64).
procedure AddPlugins(List: TNewCheckListBox; var Keys: TArrayOfString; Arch, Caption: String);
begin
  AddPart(List, Keys, '', CustomMessage(Caption), 0);
  AddPart(List, Keys, Arch + '\vst2', CustomMessage('CompVst2'), 1);
  AddPart(List, Keys, Arch + '\vst3', CustomMessage('CompVst3'), 1);
  AddPart(List, Keys, Arch + '\clap', CustomMessage('CompClap'), 1);
end;

// The page of a program (Indus, 20/11/2026 15:49): its name as title, « Quels sont les éléments de <name> à
// installer ? », and the tree of the components of STYM2149 alone: 32-bit plugins (VST2, VST3, CLAP), 64-bit plugins,
// standalone application. Prefix: of the previous data ('Studio_', 'Synth_'); With32: the 32-bit versions exist.
function NewPartsPage(After: Integer; Prog, Prefix: String; With32: Boolean; var List: TNewCheckListBox;
                      var Keys: TArrayOfString): TWizardPage;
var
  I: Integer;
begin
  Result := CreateCustomPage(After, Prog, FmtMessage(CustomMessage('PartsDesc'), [Prog]));
  List := TNewCheckListBox.Create(Result);
  List.Parent := Result.Surface;
  List.Left := 0;
  List.Top := 0;
  List.Width := Result.SurfaceWidth;
  List.Height := Result.SurfaceHeight;
  if With32 then
    AddPlugins(List, Keys, 'x86', 'CompX86');
  if Is64BitInstallMode then
    AddPlugins(List, Keys, 'x64', 'CompX64');
  if With32 or Is64BitInstallMode then
    AddPart(List, Keys, 'app', CustomMessage('CompApp'), 0);
  // Each leaf as at the previous installation (checked the first time); unchecking it updates its branch's box.
  for I := 0 to GetArrayLength(Keys) - 1 do
    if (Keys[I] <> '') and (GetPreviousData(PartData(Prefix, Keys[I]), '1') <> '1') then
      List.CheckItem(I, coUncheck);
end;

// Keeps the choices of List for the next installation.
procedure KeepParts(PreviousDataKey: Integer; List: TNewCheckListBox; Keys: TArrayOfString; Prefix: String);
var
  I: Integer;
begin
  if List = nil then
    Exit;
  for I := 0 to GetArrayLength(Keys) - 1 do
    if Keys[I] <> '' then begin
      if List.Checked[I] then
        SetPreviousData(PreviousDataKey, PartData(Prefix, Keys[I]), '1')
      else
        SetPreviousData(PreviousDataKey, PartData(Prefix, Keys[I]), '0');
    end;
end;

// True when no version is checked in List.
function NoPart(List: TNewCheckListBox; Keys: TArrayOfString): Boolean;
var
  I: Integer;
begin
  Result := True;
  for I := 0 to GetArrayLength(Keys) - 1 do
    if (Keys[I] <> '') and List.Checked[I] then
      Result := False;
end;
#endif

[Tasks]
#ifdef Suite
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Components: stym2149 or synth or player; Flags: unchecked
; One box per application under it (Indus, 20/11/2026 16:00), the boxes of applications not installed greyed when
; the tasks page shows (CurPageChanged).
Name: "desktopicon\stym"; Description: "STYM2149 (Studio)"; Components: stym2149; Flags: unchecked
Name: "desktopicon\synth"; Description: "STYM2149 Synth"; Components: synth; Flags: unchecked
Name: "desktopicon\player"; Description: "STYM2149 Player"; Components: player; Flags: unchecked
#else
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Components: {#CP}app; Flags: unchecked
#endif

[InstallDelete]
; A previous version of the bundle is replaced as a whole, so that none of its files stays; so are the languages. The
; bundle that versions earlier put directly in the VST3 folder is removed too, so that hosts do not list it twice.
Type: files; Name: "{code:DataDir}\Languages\*.po"
Type: filesandordirs; Name: "{code:DataDir}\Assets"
Type: filesandordirs; Name: "{code:PluginDir|Vst3_64}\STYM2149.vst3"; {#Part(CP + "x64\vst3")}
Type: filesandordirs; Name: "{commoncf}\VST3\STYM2149.vst3"; {#Part(CP + "x64\vst3")}
#ifdef Artefacts32
Type: filesandordirs; Name: "{code:PluginDir|Vst3_32}\STYM2149.vst3"; {#Part(CP + "x86\vst3")}
Type: filesandordirs; Name: "{commoncf32}\VST3\STYM2149.vst3"; {#Part(CP + "x86\vst3")}
#endif
#ifdef Suite
Type: files; Name: "{commonappdata}\STYM2149 Synth\Languages\*.po"; Components: synth
Type: filesandordirs; Name: "{commonappdata}\STYM2149 Synth\Assets"; Components: synth
Type: files; Name: "{commonappdata}\STYM2149 Player\Languages\*.po"; Components: player
Type: filesandordirs; Name: "{commonappdata}\STYM2149 Player\Assets"; Components: player
Type: filesandordirs; Name: "{code:PluginDir|Vst3_64}\STYM2149 Synth.vst3"; {#Part("synth\x64\vst3")}
#ifdef ArtefactsSynth32
Type: filesandordirs; Name: "{code:PluginDir|Vst3_32}\STYM2149 Synth.vst3"; {#Part("synth\x86\vst3")}
#endif
#endif
; Copies left by the former per-user installer are removed, so that hosts do not list STYM2149 twice.
Type: filesandordirs; Name: "{localappdata}\Programs\Common\VST3\STYM2149.vst3"; {#Part(CP + "x64\vst3")}
Type: files; Name: "{localappdata}\Programs\Common\CLAP\STYM2149.clap"; {#Part(CP + "x64\clap")}
; The files that the former versions put in C:\Program Files\Indus, then the folder if nothing else is left in
; it; unless the application is installed there again.
Type: files; Name: "{commonpf}\Indus\STYM2149.exe"; Check: FormerDirLeft
Type: files; Name: "{commonpf}\Indus\LICENSE.txt"; Check: FormerDirLeft
Type: files; Name: "{commonpf}\Indus\README.md"; Check: FormerDirLeft
Type: files; Name: "{commonpf}\Indus\README.fr.md"; Check: FormerDirLeft
Type: files; Name: "{commonpf}\Indus\THIRD_PARTY.md"; Check: FormerDirLeft
Type: files; Name: "{commonpf}\Indus\unins000.*"; Check: FormerDirLeft
Type: filesandordirs; Name: "{commonpf}\Indus\docs"; Check: FormerDirLeft
Type: filesandordirs; Name: "{commonpf}\Indus\licenses"; Check: FormerDirLeft
Type: dirifempty; Name: "{commonpf}\Indus"; Check: FormerDirLeft

[Files]
Source: "{#Artefacts}\VST3\STYM2149.vst3\*"; DestDir: "{code:PluginDir|Vst3_64}\STYM2149.vst3"; {#Part(CP + "x64\vst3")}; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Artefacts}\VST\STYM2149.dll"; DestDir: "{code:PluginDir|Vst2_64}"; {#Part(CP + "x64\vst2")}; Flags: ignoreversion
Source: "{#Artefacts}\CLAP\STYM2149.clap"; DestDir: "{commoncf}\CLAP"; {#Part(CP + "x64\clap")}; Flags: ignoreversion
Source: "{#Artefacts}\Standalone\STYM2149.exe"; DestDir: "{app}{#AppSub}"; {#PartIf(CP + "app", "Is64BitInstallMode")}; Flags: ignoreversion
#ifdef Artefacts32
Source: "{#Artefacts32}\VST3\STYM2149.vst3\*"; DestDir: "{code:PluginDir|Vst3_32}\STYM2149.vst3"; {#Part(CP + "x86\vst3")}; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Artefacts32}\VST\STYM2149.dll"; DestDir: "{code:PluginDir|Vst2_32}"; {#Part(CP + "x86\vst2")}; Flags: ignoreversion
Source: "{#Artefacts32}\CLAP\STYM2149.clap"; DestDir: "{commoncf32}\CLAP"; {#Part(CP + "x86\clap")}; Flags: ignoreversion
Source: "{#Artefacts32}\Standalone\STYM2149.exe"; DestDir: "{app}{#AppSub}"; {#PartIf(CP + "app", "not Is64BitInstallMode")}; Flags: ignoreversion
#endif
; The languages checked on their page; English is built in.
Source: "{#Repo}\languages\fr.po"; DestDir: "{code:DataDir}\Languages"; Check: WantLanguage('fr'); Flags: ignoreversion
Source: "{#Repo}\languages\de.po"; DestDir: "{code:DataDir}\Languages"; Check: WantLanguage('de'); Flags: ignoreversion
Source: "{#Repo}\languages\es.po"; DestDir: "{code:DataDir}\Languages"; Check: WantLanguage('es'); Flags: ignoreversion
Source: "{#Repo}\languages\pt.po"; DestDir: "{code:DataDir}\Languages"; Check: WantLanguage('pt'); Flags: ignoreversion
Source: "{#Repo}\languages\it.po"; DestDir: "{code:DataDir}\Languages"; Check: WantLanguage('it'); Flags: ignoreversion
; The fonts, icons, demo songs, replays and factory sounds that the plugins and the application read.
Source: "{#Artefacts}\Assets\*"; DestDir: "{code:DataDir}\Assets"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Repo}\LICENSE"; DestDir: "{app}{#AppSub}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#Repo}\README.md"; DestDir: "{app}{#AppSub}"; Flags: ignoreversion
Source: "{#Repo}\README.fr.md"; DestDir: "{app}{#AppSub}"; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.md"; DestDir: "{app}{#AppSub}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.fr.md"; DestDir: "{app}{#AppSub}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.md"; DestDir: "{app}{#AppSub}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.fr.md"; DestDir: "{app}{#AppSub}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.pdf"; DestDir: "{app}{#AppSub}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.fr.pdf"; DestDir: "{app}{#AppSub}\docs"; Flags: ignoreversion
; The manual in PDF, with a Start menu entry in the language of the installer.
Source: "{#Repo}\docs\MANUAL.pdf"; DestDir: "{app}{#AppSub}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.fr.pdf"; DestDir: "{app}{#AppSub}\docs"; Flags: ignoreversion
Source: "{#Repo}\THIRD_PARTY.md"; DestDir: "{app}{#AppSub}"; Flags: ignoreversion
Source: "{#Repo}\third_party\licenses\*"; DestDir: "{app}{#AppSub}\licenses"; Flags: ignoreversion
#ifdef Suite
; STYM2149 Synth: its plugins beside STYM2149's, its application, languages and documents.
Source: "{#ArtefactsSynth}\VST3\STYM2149 Synth.vst3\*"; DestDir: "{code:PluginDir|Vst3_64}\STYM2149 Synth.vst3"; {#Part("synth\x64\vst3")}; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ArtefactsSynth}\VST\STYM2149 Synth.dll"; DestDir: "{code:PluginDir|Vst2_64}"; {#Part("synth\x64\vst2")}; Flags: ignoreversion
Source: "{#ArtefactsSynth}\CLAP\STYM2149 Synth.clap"; DestDir: "{commoncf}\CLAP"; {#Part("synth\x64\clap")}; Flags: ignoreversion
Source: "{#ArtefactsSynth}\Standalone\STYM2149 Synth.exe"; DestDir: "{app}\STYM2149 Synth"; {#PartIf("synth\app", "Is64BitInstallMode")}; Flags: ignoreversion
#ifdef ArtefactsSynth32
Source: "{#ArtefactsSynth32}\VST3\STYM2149 Synth.vst3\*"; DestDir: "{code:PluginDir|Vst3_32}\STYM2149 Synth.vst3"; {#Part("synth\x86\vst3")}; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ArtefactsSynth32}\VST\STYM2149 Synth.dll"; DestDir: "{code:PluginDir|Vst2_32}"; {#Part("synth\x86\vst2")}; Flags: ignoreversion
Source: "{#ArtefactsSynth32}\CLAP\STYM2149 Synth.clap"; DestDir: "{commoncf32}\CLAP"; {#Part("synth\x86\clap")}; Flags: ignoreversion
Source: "{#ArtefactsSynth32}\Standalone\STYM2149 Synth.exe"; DestDir: "{app}\STYM2149 Synth"; {#PartIf("synth\app", "not Is64BitInstallMode")}; Flags: ignoreversion
#endif
Source: "{#Repo}\languages\fr.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Components: synth; Check: WantLanguage('fr'); Flags: ignoreversion
Source: "{#Repo}\languages\de.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Components: synth; Check: WantLanguage('de'); Flags: ignoreversion
Source: "{#Repo}\languages\es.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Components: synth; Check: WantLanguage('es'); Flags: ignoreversion
Source: "{#Repo}\languages\pt.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Components: synth; Check: WantLanguage('pt'); Flags: ignoreversion
Source: "{#Repo}\languages\it.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Components: synth; Check: WantLanguage('it'); Flags: ignoreversion
Source: "{#ArtefactsSynth}\Assets\*"; DestDir: "{commonappdata}\STYM2149 Synth\Assets"; Components: synth; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Repo}\LICENSE"; DestDir: "{app}\STYM2149 Synth"; DestName: "LICENSE.txt"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.md"; DestDir: "{app}\STYM2149 Synth\docs"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.fr.md"; DestDir: "{app}\STYM2149 Synth\docs"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.md"; DestDir: "{app}\STYM2149 Synth\docs"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.fr.md"; DestDir: "{app}\STYM2149 Synth\docs"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.pdf"; DestDir: "{app}\STYM2149 Synth\docs"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.fr.pdf"; DestDir: "{app}\STYM2149 Synth\docs"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.pdf"; DestDir: "{app}\STYM2149 Synth\docs"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.fr.pdf"; DestDir: "{app}\STYM2149 Synth\docs"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\THIRD_PARTY.md"; DestDir: "{app}\STYM2149 Synth"; {#Part("synth\app")}; Flags: ignoreversion
Source: "{#Repo}\third_party\licenses\*"; DestDir: "{app}\STYM2149 Synth\licenses"; {#Part("synth\app")}; Flags: ignoreversion
; The STYM2149 Player.
Source: "{#ArtefactsPlayer}\Standalone\STYM2149 Player.exe"; DestDir: "{app}\STYM2149 Player"; Components: player; Flags: ignoreversion
; The Player without its window; Inno Setup takes no comment at the end of an entry.
Source: "{#ArtefactsPlayer}\stym2149-player-cli.exe"; DestDir: "{app}\STYM2149 Player"; Components: player; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#Repo}\languages\fr.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Components: player; Check: WantLanguage('fr'); Flags: ignoreversion
Source: "{#Repo}\languages\de.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Components: player; Check: WantLanguage('de'); Flags: ignoreversion
Source: "{#Repo}\languages\es.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Components: player; Check: WantLanguage('es'); Flags: ignoreversion
Source: "{#Repo}\languages\pt.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Components: player; Check: WantLanguage('pt'); Flags: ignoreversion
Source: "{#Repo}\languages\it.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Components: player; Check: WantLanguage('it'); Flags: ignoreversion
Source: "{#ArtefactsPlayer}\Assets\*"; DestDir: "{commonappdata}\STYM2149 Player\Assets"; Components: player; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Repo}\LICENSE"; DestDir: "{app}\STYM2149 Player"; DestName: "LICENSE.txt"; Components: player; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.md"; DestDir: "{app}\STYM2149 Player\docs"; Components: player; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.fr.md"; DestDir: "{app}\STYM2149 Player\docs"; Components: player; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.md"; DestDir: "{app}\STYM2149 Player\docs"; Components: player; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.fr.md"; DestDir: "{app}\STYM2149 Player\docs"; Components: player; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.pdf"; DestDir: "{app}\STYM2149 Player\docs"; Components: player; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.fr.pdf"; DestDir: "{app}\STYM2149 Player\docs"; Components: player; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.pdf"; DestDir: "{app}\STYM2149 Player\docs"; Components: player; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.fr.pdf"; DestDir: "{app}\STYM2149 Player\docs"; Components: player; Flags: ignoreversion
Source: "{#Repo}\THIRD_PARTY.md"; DestDir: "{app}\STYM2149 Player"; Components: player; Flags: ignoreversion
Source: "{#Repo}\third_party\licenses\*"; DestDir: "{app}\STYM2149 Player\licenses"; Components: player; Flags: ignoreversion
#endif

[Registry]
; The data folder, read by the 64-bit and the 32-bit plugins, each in its own registry view.
Root: HKLM; Subkey: "SOFTWARE\PRISM"; Flags: uninsdeletekeyifempty
Root: HKLM; Subkey: "SOFTWARE\PRISM\STYM2149"; ValueType: string; ValueName: "DataDir"; ValueData: "{code:DataDir}"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKLM32; Subkey: "SOFTWARE\PRISM"; Flags: uninsdeletekeyifempty; Check: Is64BitInstallMode
Root: HKLM32; Subkey: "SOFTWARE\PRISM\STYM2149"; ValueType: string; ValueName: "DataDir"; ValueData: "{code:DataDir}"; Flags: uninsdeletevalue uninsdeletekeyifempty; Check: Is64BitInstallMode

[Icons]
Name: "{group}\STYM2149"; Filename: "{app}{#AppSub}\STYM2149.exe"; {#Part(CP + "app")}
Name: "{group}\Manual (PDF)"; Filename: "{app}{#AppSub}\docs\MANUAL.pdf"; Languages: en de es pt it
Name: "{group}\MIDI controllers manual (PDF)"; Filename: "{app}{#AppSub}\docs\CONTROLLERS.pdf"; Languages: en de es pt it
Name: "{group}\Manuel (PDF)"; Filename: "{app}{#AppSub}\docs\MANUAL.fr.pdf"; Languages: fr
Name: "{group}\Manuel des contrôleurs MIDI (PDF)"; Filename: "{app}{#AppSub}\docs\CONTROLLERS.fr.pdf"; Languages: fr
Name: "{group}\{cm:UninstallProgram,{#AppTitle}}"; Filename: "{uninstallexe}"
#ifdef Suite
Name: "{autodesktop}\STYM2149"; Filename: "{app}{#AppSub}\STYM2149.exe"; {#Part(CP + "app")}; Tasks: desktopicon\stym
#else
Name: "{autodesktop}\STYM2149"; Filename: "{app}{#AppSub}\STYM2149.exe"; {#Part(CP + "app")}; Tasks: desktopicon
#endif
#ifdef Suite
Name: "{group}\STYM2149 Synth"; Filename: "{app}\STYM2149 Synth\STYM2149 Synth.exe"; {#Part("synth\app")}
Name: "{autodesktop}\STYM2149 Synth"; Filename: "{app}\STYM2149 Synth\STYM2149 Synth.exe"; {#Part("synth\app")}; Tasks: desktopicon\synth
Name: "{group}\STYM2149 Player"; Filename: "{app}\STYM2149 Player\STYM2149 Player.exe"; Components: player
Name: "{autodesktop}\STYM2149 Player"; Filename: "{app}\STYM2149 Player\STYM2149 Player.exe"; Components: player; Tasks: desktopicon\player
#endif

[Run]
Filename: "{app}{#AppSub}\STYM2149.exe"; Description: "{cm:LaunchProgram,STYM2149}"; {#Part(CP + "app")}; Flags: nowait postinstall skipifsilent unchecked
#ifdef Suite
Filename: "{app}\STYM2149 Synth\STYM2149 Synth.exe"; Description: "{cm:LaunchProgram,STYM2149 Synth}"; {#Part("synth\app")}; Flags: nowait postinstall skipifsilent unchecked
Filename: "{app}\STYM2149 Player\STYM2149 Player.exe"; Description: "{cm:LaunchProgram,STYM2149 Player}"; Components: player; Flags: nowait postinstall skipifsilent unchecked
#endif

; File associations: STYM2149's projects, and in the suite the Player's tunes and playlists.
#define AssocStymExe "{app}" + AppSub + "\STYM2149.exe"
#define AssocStymCond "; " + Part(CP + "app")
#ifdef Suite
  #define AssocPlayerExe "{app}\STYM2149 Player\STYM2149 Player.exe"
  #define AssocPlayerCond "; Components: player"
#endif
#include "Associations.iss"

[Code]
// The former per-user installation has the same AppId but its own uninstall entry (HKCU), its application in
// %LOCALAPPDATA%\Programs\STYM2149 and its Start menu group and desktop icon for the user: left in place, its
// shortcuts still started the old application. Its uninstaller runs before the files are installed; what it leaves
// (no uninstaller, or a file in use) is removed after it.
const
  PerUserKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{50AB0BA1-66D4-4A91-AB65-1FBDB8849998}_is1';

procedure RemovePerUserInstall();
var
  Uninstaller: String;
  ResultCode: Integer;
begin
  if not RegQueryStringValue(HKCU, PerUserKey, 'UninstallString', Uninstaller) then
    Exit;
  Uninstaller := RemoveQuotes(Uninstaller);
  if FileExists(Uninstaller) then
    Exec(Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  if CompareText(RemoveBackslash(ExpandConstant('{app}{#AppSub}')), ExpandConstant('{userpf}\STYM2149')) <> 0 then
    DelTree(ExpandConstant('{userpf}\STYM2149'), True, True, True);
  DelTree(ExpandConstant('{userprograms}\STYM2149'), True, True, True);
  DeleteFile(ExpandConstant('{userdesktop}\STYM2149.lnk'));
  RegDeleteKeyIncludingSubkeys(HKCU, PerUserKey);
end;

// The installer asks where to put each VST3 and VST2 plugin, as for the application (Indus, 04/11/2026 21:05 and
// 21:14): a folder page after the components, shown when its plugin is checked, proposing the folder of the previous
// installation, else a PRISM folder in the usual folder of the format and architecture (Indus, 21:08 and 21:14). The
// 64-bit pages exist in 64-bit install mode only, the 32-bit ones with Artefacts32 only. Keys: Vst3_64, Vst2_64,
// Vst3_32, Vst2_32 (also the names of the previous data and of the components' pages).
var
  Vst3Page64, Vst2Page64, Vst3Page32, Vst2Page32, DataPage: TInputDirWizardPage;

// Proposed folder, when no previous installation chose one. The 64-bit constants are expanded in 64-bit install mode
// only (they do not exist on 32-bit Windows, where {commoncf32} and {commonpf32} are the only Program Files folders).
function DefaultPluginDir(Key: String): String;
begin
  if Key = 'Vst3_64' then
    Result := ExpandConstant('{commoncf64}\VST3\PRISM')
  else if Key = 'Vst2_64' then
    Result := ExpandConstant('{commonpf64}\VstPlugins\PRISM')
  else if Key = 'Vst3_32' then
    Result := ExpandConstant('{commoncf32}\VST3\PRISM')
  else
    Result := ExpandConstant('{commonpf32}\VSTPlugIns\PRISM');
end;

function PluginPage(Key: String): TInputDirWizardPage;
begin
  if Key = 'Vst3_64' then
    Result := Vst3Page64
  else if Key = 'Vst2_64' then
    Result := Vst2Page64
  else if Key = 'Vst3_32' then
    Result := Vst3Page32
  else
    Result := Vst2Page32;
end;

// Format: 'Vst3' or 'Vst2'; Bits: '64' or '32'.
function NewPluginPage(After: Integer; Format, Bits: String): TInputDirWizardPage;
var
  Key: String;
begin
  Key := Format + '_' + Bits;
  Result := CreateInputDirPage(After, CustomMessage(Format + 'DirCaption'), CustomMessage(Format + 'DirDesc' + Bits),
                               CustomMessage(Format + 'DirHint'), False, '');
  Result.Add('');
  Result.Values[0] := GetPreviousData(Format + 'Dir' + Bits, DefaultPluginDir(Key));
end;

procedure InitializeWizard();
var
  After: Integer;
begin
  // The data folder (Indus 04/11/2026 21:21): always asked, after the application's folder.
  DataPage := CreateInputDirPage(wpSelectDir, CustomMessage('DataDirCaption'), CustomMessage('DataDirDesc'),
                                 CustomMessage('DataDirHint'), False, '');
  DataPage.Add('');
  DataPage.Values[0] := GetPreviousData('DataDir', ExpandConstant('{commonappdata}\STYM2149'));
  // In the order of the components: 32-bit VST2, VST3, then 64-bit VST2, VST3; in the suite after the pages of versions
  // of STYM2149 then STYM2149 Synth.
  After := wpSelectComponents;
#ifdef Suite
#ifdef Artefacts32
  StudioPage := NewPartsPage(After, 'STYM2149 (Studio)', 'Studio_', True, StudioList, StudioKeys);
#else
  StudioPage := NewPartsPage(After, 'STYM2149 (Studio)', 'Studio_', False, StudioList, StudioKeys);
#endif
#ifdef ArtefactsSynth32
  SynthPage := NewPartsPage(StudioPage.ID, 'STYM2149 Synth', 'Synth_', True, SynthList, SynthKeys);
#else
  SynthPage := NewPartsPage(StudioPage.ID, 'STYM2149 Synth', 'Synth_', False, SynthList, SynthKeys);
#endif
  After := SynthPage.ID;
#endif
  // The languages, after the choice of what to install.
  LangPage := NewLanguagesPage(After);
  After := LangPage.ID;
#ifdef Artefacts32
  Vst2Page32 := NewPluginPage(After, 'Vst2', '32');
  Vst3Page32 := NewPluginPage(Vst2Page32.ID, 'Vst3', '32');
  After := Vst3Page32.ID;
#endif
  if Is64BitInstallMode then begin
    Vst2Page64 := NewPluginPage(After, 'Vst2', '64');
    Vst3Page64 := NewPluginPage(Vst2Page64.ID, 'Vst3', '64');
  end;
end;

// A plugin page is shown when STYM2149's plugin of that format and architecture is checked, or STYM2149 Synth's in the
// suite (on the pages of versions): both go to the same folder. Comp: 'x64\vst3', 'x86\vst2'...
function WantsPlugin(Comp: String): Boolean;
begin
#ifdef Suite
  Result := WantPart('stym2149\' + Comp) or WantPart('synth\' + Comp);
#else
  Result := WizardIsComponentSelected(Comp);
#endif
end;

function IsPage(Page: TInputDirWizardPage; PageID: Integer): Boolean;
begin
  Result := (Page <> nil) and (PageID = Page.ID);
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := False;
#ifdef Suite
  // The page of versions of a program that is not checked.
  if (StudioPage <> nil) and (PageID = StudioPage.ID) then
    Result := not WizardIsComponentSelected('stym2149')
  else if (SynthPage <> nil) and (PageID = SynthPage.ID) then
    Result := not WizardIsComponentSelected('synth')
  else
#endif
  if IsPage(Vst3Page64, PageID) then
    Result := not WantsPlugin('x64\vst3')
  else if IsPage(Vst2Page64, PageID) then
    Result := not WantsPlugin('x64\vst2')
#ifdef Artefacts32
  else if IsPage(Vst3Page32, PageID) then
    Result := not WantsPlugin('x86\vst3')
  else if IsPage(Vst2Page32, PageID) then
    Result := not WantsPlugin('x86\vst2')
#endif
  ;
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  SetPreviousData(PreviousDataKey, 'DataDir', DataPage.Values[0]);
  KeepLanguages(PreviousDataKey);
  if Vst3Page64 <> nil then
    SetPreviousData(PreviousDataKey, 'Vst3Dir64', Vst3Page64.Values[0]);
  if Vst2Page64 <> nil then
    SetPreviousData(PreviousDataKey, 'Vst2Dir64', Vst2Page64.Values[0]);
  if Vst3Page32 <> nil then
    SetPreviousData(PreviousDataKey, 'Vst3Dir32', Vst3Page32.Values[0]);
  if Vst2Page32 <> nil then
    SetPreviousData(PreviousDataKey, 'Vst2Dir32', Vst2Page32.Values[0]);
#ifdef Suite
  KeepParts(PreviousDataKey, StudioList, StudioKeys, 'Studio_');
  KeepParts(PreviousDataKey, SynthList, SynthKeys, 'Synth_');
#endif
end;

#ifdef Suite
// The desktop icon task reads « Créer des icônes sur le Bureau » when two or three applications are installed (Indus,
// 20/11/2026 15:57), with a box per application under it (16:00); a task's description is fixed, so its line is renamed
// when the tasks page shows.
procedure CurPageChanged(CurPageID: Integer);
var
  Apps, I: Integer;
  One, Line: String;
begin
  if CurPageID <> wpSelectTasks then
    Exit;
  Apps := 0;
  if WantPart('stym2149\app') then
    Apps := Apps + 1;
  if WantPart('synth\app') then
    Apps := Apps + 1;
  if WizardIsComponentSelected('player') then
    Apps := Apps + 1;
  // The message carries an accelerator (« Créer une icône sur le &Bureau »), which the list may not show.
  One := ExpandConstant('{cm:CreateDesktopIcon}');
  StringChangeEx(One, '&', '', True);
  for I := 0 to WizardForm.TasksList.Items.Count - 1 do begin
    Line := WizardForm.TasksList.ItemCaption[I];
    StringChangeEx(Line, '&', '', True);
    if (Line = One) or (Line = CustomMessage('DesktopIcons')) then begin
      if Apps >= 2 then
        WizardForm.TasksList.ItemCaption[I] := CustomMessage('DesktopIcons')
      else
        WizardForm.TasksList.ItemCaption[I] := One;
    end else if ((Line = 'STYM2149 (Studio)') and not WantPart('stym2149\app')) or
                ((Line = 'STYM2149 Synth') and not WantPart('synth\app')) then begin
      // The program is installed without its application: no icon to create.
      WizardForm.TasksList.CheckItem(I, coUncheck);
      WizardForm.TasksList.ItemEnabled[I] := False;
    end else if (Line = 'STYM2149 (Studio)') or (Line = 'STYM2149 Synth') then
      WizardForm.TasksList.ItemEnabled[I] := True;
  end;
end;

// A page of versions with nothing checked would install the program without any version.
function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (StudioPage <> nil) and (CurPageID = StudioPage.ID) and NoPart(StudioList, StudioKeys) then begin
    MsgBox(FmtMessage(CustomMessage('PartsNone'), ['STYM2149 (Studio)']), mbError, MB_OK);
    Result := False;
  end else if (SynthPage <> nil) and (CurPageID = SynthPage.ID) and NoPart(SynthList, SynthKeys) then begin
    MsgBox(FmtMessage(CustomMessage('PartsNone'), ['STYM2149 Synth']), mbError, MB_OK);
    Result := False;
  end;
end;
#endif

// Folder of a VST3 or VST2 plugin, chosen on its page (Key as for DefaultPluginDir).
function PluginDir(Key: String): String;
begin
  if PluginPage(Key) <> nil then
    Result := RemoveBackslash(PluginPage(Key).Values[0])
  else
    Result := DefaultPluginDir(Key);
end;

// Data folder, chosen on its page.
function DataDir(Param: String): String;
begin
  if DataPage <> nil then
    Result := RemoveBackslash(DataPage.Values[0])
  else
    Result := ExpandConstant('{commonappdata}\STYM2149');
end;

// Former application folder, left for C:\Program Files\PRISM\STYM2149: true unless the user
// installs into it again.
function FormerDirLeft(): Boolean;
begin
  Result := CompareText(RemoveBackslash(ExpandConstant('{app}{#AppSub}')), ExpandConstant('{commonpf}\Indus')) <> 0;
end;

#ifdef Suite
// The suite first runs the uninstaller of the own installer of each program it installs (STYM2149;
// STYM2149 Synth; STYM2149 Player), so that Windows lists each program once, under the suite.
procedure RemoveOwnInstall(AppId: String);
var
  Uninstaller: String;
  ResultCode: Integer;
begin
  if not RegQueryStringValue(HKLM, 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + AppId + '_is1',
                             'UninstallString', Uninstaller) then
    Exit;
  Uninstaller := RemoveQuotes(Uninstaller);
  if FileExists(Uninstaller) then
    Exec(Uninstaller, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;
#endif

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then begin
    RemovePerUserInstall();
#ifdef Suite
    if WizardIsComponentSelected('stym2149') then
      RemoveOwnInstall('{50AB0BA1-66D4-4A91-AB65-1FBDB8849998}');
    if WizardIsComponentSelected('synth') then
      RemoveOwnInstall('{206D41F9-ED4C-43EB-870B-BC59F6E7EA58}');
    if WizardIsComponentSelected('player') then
      RemoveOwnInstall('{64BDAAC3-060D-4DC7-ACC9-16FCED967D5A}');
#endif
  end;
end;
