; STYM2149 Player — Windows installer for all users, as STYM2149's
; Programming: Pascal 'Indus' Nowak (with Claude's help).
; Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
;
; Built by the CI with Inno Setup 6.3 or later:
;   ISCC.exe /DAppVersion=0.9.0 [/DBuild=<CI run number>]
;            /DArtefacts=<build-plugin\src\plugin\STYM2149Player_artefacts\Release> /DRepo=<repository>
;            /O<output folder> packaging\windows\STYM2149Player.iss
; Needs administrator rights. The application goes to C:\Program Files\PRISM\STYM2149 Player by default, the tooltip
; languages checked on their page (PO files) to C:\ProgramData\STYM2149 Player\Languages, where it reads them. Its own AppId: it installs and
; uninstalls beside STYM2149. The archive without installer (the .zip of the CI) holds the same files, the languages
; in a Languages folder next to the application, which it reads too.
; Not signed: Windows SmartScreen warns on the first run.

#ifndef AppVersion
  #error Pass the version: /DAppVersion=x.y.z
#endif
#ifndef Artefacts
  #error Pass the JUCE artefacts folder: /DArtefacts=...\STYM2149Player_artefacts\Release
#endif
#ifndef Repo
  #define Repo "..\.."
#endif
#ifdef Build
  #define BuildSuffix "-build" + Build
  #define BuildLabel " build " + Build
#else
  #define BuildSuffix ""
  #define BuildLabel ""
#endif

[Setup]
AppId={{64BDAAC3-060D-4DC7-ACC9-16FCED967D5A}
AppName=STYM2149 Player
AppVersion={#AppVersion}
AppVerName=STYM2149 Player {#AppVersion}{#BuildLabel}
AppPublisher=PRISM
AppPublisherURL=https://github.com/Indusfr/STYM2149
AppSupportURL=https://github.com/Indusfr/STYM2149/issues
AppCopyright=Copyright © 2026 Indus / PRISM
VersionInfoVersion={#AppVersion}
PrivilegesRequired=admin
DefaultDirName={commonpf64}\PRISM\STYM2149 Player
DefaultGroupName=STYM2149 Player
DisableProgramGroupPage=yes
LicenseFile={#Repo}\LICENSE
OutputBaseFilename=STYM2149-Player-{#AppVersion}{#BuildSuffix}-windows-x64-setup
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
SetupIconFile={#Repo}\packaging\icon\STYM2149Player.ico
UninstallDisplayName=STYM2149 Player
UninstallDisplayIcon={app}\STYM2149 Player.exe
CloseApplications=yes

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "pt"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"

; The languages to install, on a page of their own.
#include "LanguageChoice.iss"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[InstallDelete]
; A previous version's languages are replaced as a whole.
Type: files; Name: "{commonappdata}\STYM2149 Player\Languages\*.po"
Type: filesandordirs; Name: "{commonappdata}\STYM2149 Player\Assets"

[Files]
Source: "{#Artefacts}\Standalone\STYM2149 Player.exe"; DestDir: "{app}"; Flags: ignoreversion
; The Player without its window, a console program: stym2149-player-cli.exe --play ...
Source: "{#Artefacts}\stym2149-player-cli.exe"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
; The languages checked on their page; English is built in.
Source: "{#Repo}\languages\fr.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Check: WantLanguage('fr'); Flags: ignoreversion
Source: "{#Repo}\languages\de.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Check: WantLanguage('de'); Flags: ignoreversion
Source: "{#Repo}\languages\es.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Check: WantLanguage('es'); Flags: ignoreversion
Source: "{#Repo}\languages\pt.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Check: WantLanguage('pt'); Flags: ignoreversion
Source: "{#Repo}\languages\it.po"; DestDir: "{commonappdata}\STYM2149 Player\Languages"; Check: WantLanguage('it'); Flags: ignoreversion
; Fonts, icons, pictures and data read when the program starts.
Source: "{#Artefacts}\Assets\*"; DestDir: "{commonappdata}\STYM2149 Player\Assets"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Repo}\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.fr.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.fr.md"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.pdf"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\CONTROLLERS.fr.pdf"; DestDir: "{app}\docs"; Flags: ignoreversion
; The manual in PDF, with a Start menu entry in the language of the installer.
Source: "{#Repo}\docs\MANUAL.pdf"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#Repo}\docs\MANUAL.fr.pdf"; DestDir: "{app}\docs"; Flags: ignoreversion
Source: "{#Repo}\THIRD_PARTY.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Repo}\third_party\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion

[Icons]
Name: "{group}\STYM2149 Player"; Filename: "{app}\STYM2149 Player.exe"
Name: "{group}\Manual (PDF)"; Filename: "{app}\docs\MANUAL.pdf"; Languages: en de es pt it
Name: "{group}\MIDI controllers manual (PDF)"; Filename: "{app}\docs\CONTROLLERS.pdf"; Languages: en de es pt it
Name: "{group}\Manuel (PDF)"; Filename: "{app}\docs\MANUAL.fr.pdf"; Languages: fr
Name: "{group}\Manuel des contrôleurs MIDI (PDF)"; Filename: "{app}\docs\CONTROLLERS.fr.pdf"; Languages: fr
Name: "{group}\{cm:UninstallProgram,STYM2149 Player}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\STYM2149 Player"; Filename: "{app}\STYM2149 Player.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\STYM2149 Player.exe"; Description: "{cm:LaunchProgram,STYM2149 Player}"; Flags: nowait postinstall skipifsilent unchecked

; File associations: the tunes, playlists and projects the Player opens.
#define AssocPlayerExe "{app}\STYM2149 Player.exe"
#include "Associations.iss"

[Code]
procedure InitializeWizard();
begin
  // The languages, after the application's folder.
  LangPage := NewLanguagesPage(wpSelectDir);
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  KeepLanguages(PreviousDataKey);
end;
