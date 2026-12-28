; STYM2149 Synth — Windows installer for all users (Indus 15/11/2026 11:18), as STYM2149's
; Programming: Pascal 'Indus' Nowak (with Claude's help).
; Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
;
; Built by the CI with Inno Setup 6.3 or later:
;   ISCC.exe /DAppVersion=0.9.0 [/DBuild=<CI run number>]
;            /DArtefacts=<build-plugin\src\plugin\STYM2149Synth_artefacts\Release> /DRepo=<repository>
;            /O<output folder> packaging\windows\STYM2149Synth.iss
; Needs administrator rights. The 64-bit plugins and the application, each a component: VST3 and VST2 go to the folders
; chosen on their own pages, which propose those of STYM2149 (C:\Program Files\Common Files\VST3\PRISM and
; C:\Program Files\VstPlugins\PRISM), CLAP to C:\Program Files\Common Files\CLAP, the application to
; C:\Program Files\PRISM\STYM2149 Synth by default, the tooltip languages checked on their page (PO files) to
; C:\ProgramData\STYM2149 Synth\Languages, where the plugins and the application read them. Its own AppId and file
; names ("STYM2149 Synth.*"): it installs and uninstalls beside STYM2149 and the STYM2149 Player. No 32-bit build yet.
; Not signed: Windows SmartScreen warns on the first run.

#ifndef AppVersion
  #error Pass the version: /DAppVersion=x.y.z
#endif
#ifndef Artefacts
  #error Pass the JUCE artefacts folder: /DArtefacts=...\STYM2149Synth_artefacts\Release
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
AppId={{206D41F9-ED4C-43EB-870B-BC59F6E7EA58}
AppName=STYM2149 Synth
AppVersion={#AppVersion}
AppVerName=STYM2149 Synth {#AppVersion}{#BuildLabel}
AppPublisher=PRISM
AppPublisherURL=https://github.com/Indusfr/STYM2149
AppSupportURL=https://github.com/Indusfr/STYM2149/issues
AppCopyright=Copyright © 2026 Indus / PRISM
VersionInfoVersion={#AppVersion}
PrivilegesRequired=admin
DefaultDirName={commonpf64}\PRISM\STYM2149 Synth
DefaultGroupName=STYM2149 Synth
DisableProgramGroupPage=yes
LicenseFile={#Repo}\LICENSE
OutputBaseFilename=STYM2149-Synth-{#AppVersion}{#BuildSuffix}-windows-x64-setup
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
SetupIconFile={#Repo}\packaging\icon\STYM2149Synth.ico
UninstallDisplayName=STYM2149 Synth
UninstallDisplayIcon={app}\STYM2149 Synth.exe
CloseApplications=yes

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "pt"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"

[CustomMessages]
; The texts of STYM2149's installer (FullInstallation and CustomInstallation cannot be read by {cm:...}).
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
en.CompVst3=VST3
en.CompClap=CLAP
en.CompVst2=VST2
en.Vst3DirCaption=VST3 plugin folder
en.Vst3DirDesc64=Where should the 64-bit VST3 plugin be installed?
en.Vst3DirHint=Hosts look for VST3 plugins in the VST3 folder of Common Files and its subfolders. Choose a folder, then click Next.
en.Vst2DirCaption=VST2 plugin folder
en.Vst2DirDesc64=Where should the 64-bit VST2 plugin be installed?
en.Vst2DirHint=Choose the VST2 plugin folder that your host scans, then click Next. If your host does not find STYM2149 Synth, add this folder to its VST2 folders.
en.CompApp=Standalone application
fr.CompX64=Plugins 64 bits
fr.CompVst3=VST3
fr.CompClap=CLAP
fr.CompVst2=VST2
fr.Vst3DirCaption=Dossier du plugin VST3
fr.Vst3DirDesc64=Où installer le plugin VST3 64 bits ?
fr.Vst3DirHint=Les hôtes cherchent les plugins VST3 dans le dossier VST3 de Common Files et ses sous-dossiers. Choisissez un dossier, puis cliquez sur Suivant.
fr.Vst2DirCaption=Dossier du plugin VST2
fr.Vst2DirDesc64=Où installer le plugin VST2 64 bits ?
fr.Vst2DirHint=Choisissez le dossier de plugins VST2 que parcourt votre hôte, puis cliquez sur Suivant. Si votre hôte ne trouve pas STYM2149 Synth, ajoutez ce dossier à ses dossiers VST2.
fr.CompApp=Application autonome
de.CompX64=64-Bit-Plugins
de.CompVst3=VST3
de.CompClap=CLAP
de.CompVst2=VST2
de.Vst3DirCaption=VST3-Plugin-Ordner
de.Vst3DirDesc64=Wohin soll das 64-Bit-VST3-Plugin installiert werden?
de.Vst3DirHint=Hosts suchen VST3-Plugins im VST3-Ordner von Common Files und seinen Unterordnern. Wählen Sie einen Ordner und klicken Sie auf Weiter.
de.Vst2DirCaption=VST2-Plugin-Ordner
de.Vst2DirDesc64=Wohin soll das 64-Bit-VST2-Plugin installiert werden?
de.Vst2DirHint=Wählen Sie den VST2-Plugin-Ordner, den Ihr Host durchsucht, und klicken Sie auf Weiter. Findet Ihr Host STYM2149 Synth nicht, fügen Sie diesen Ordner zu seinen VST2-Ordnern hinzu.
de.CompApp=Eigenständige Anwendung
es.CompX64=Plugins de 64 bits
es.CompVst3=VST3
es.CompClap=CLAP
es.CompVst2=VST2
es.Vst3DirCaption=Carpeta del plugin VST3
es.Vst3DirDesc64=¿Dónde instalar el plugin VST3 de 64 bits?
es.Vst3DirHint=Los hosts buscan los plugins VST3 en la carpeta VST3 de Common Files y sus subcarpetas. Elija una carpeta y haga clic en Siguiente.
es.Vst2DirCaption=Carpeta del plugin VST2
es.Vst2DirDesc64=¿Dónde instalar el plugin VST2 de 64 bits?
es.Vst2DirHint=Elija la carpeta de plugins VST2 que explora su host y haga clic en Siguiente. Si su host no encuentra STYM2149 Synth, añada esta carpeta a sus carpetas VST2.
es.CompApp=Aplicación independiente
pt.CompX64=Plugins de 64 bits
pt.CompVst3=VST3
pt.CompClap=CLAP
pt.CompVst2=VST2
pt.Vst3DirCaption=Pasta do plugin VST3
pt.Vst3DirDesc64=Onde instalar o plugin VST3 de 64 bits?
pt.Vst3DirHint=Os hosts procuram os plugins VST3 na pasta VST3 de Common Files e nas suas subpastas. Escolha uma pasta e clique em Avançar.
pt.Vst2DirCaption=Pasta do plugin VST2
pt.Vst2DirDesc64=Onde instalar o plugin VST2 de 64 bits?
pt.Vst2DirHint=Escolha a pasta de plugins VST2 que o seu host verifica e clique em Avançar. Se o seu host não encontrar o STYM2149 Synth, adicione esta pasta às pastas VST2 dele.
pt.CompApp=Aplicativo independente
it.CompX64=Plugin a 64 bit
it.CompVst3=VST3
it.CompClap=CLAP
it.CompVst2=VST2
it.Vst3DirCaption=Cartella del plugin VST3
it.Vst3DirDesc64=Dove installare il plugin VST3 a 64 bit?
it.Vst3DirHint=Gli host cercano i plugin VST3 nella cartella VST3 di Common Files e nelle sue sottocartelle. Scegliere una cartella, quindi fare clic su Avanti.
it.Vst2DirCaption=Cartella del plugin VST2
it.Vst2DirDesc64=Dove installare il plugin VST2 a 64 bit?
it.Vst2DirHint=Scegliere la cartella dei plugin VST2 analizzata dall'host, quindi fare clic su Avanti. Se l'host non trova STYM2149 Synth, aggiungere questa cartella alle sue cartelle VST2.
it.CompApp=Applicazione standalone

[Types]
Name: "full"; Description: "{cm:TypeFull}"
Name: "custom"; Description: "{cm:TypeCustom}"; Flags: iscustom

[Components]
; As in STYM2149's installer: VST2, VST3 and CLAP, then the application.
Name: "x64"; Description: "{cm:CompX64}"; Types: full custom
Name: "x64\vst2"; Description: "{cm:CompVst2}"; Types: full custom
Name: "x64\vst3"; Description: "{cm:CompVst3}"; Types: full custom
Name: "x64\clap"; Description: "{cm:CompClap}"; Types: full custom
Name: "app"; Description: "{cm:CompApp}"; Types: full custom

; The languages to install, on a page of their own.
#include "LanguageChoice.iss"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Components: app; Flags: unchecked

[InstallDelete]
; A previous version of the bundle is replaced as a whole, so that none of its files stays; so are the languages.
Type: files; Name: "{commonappdata}\STYM2149 Synth\Languages\*.po"
Type: filesandordirs; Name: "{commonappdata}\STYM2149 Synth\Assets"
Type: filesandordirs; Name: "{code:PluginDir|Vst3}\STYM2149 Synth.vst3"; Components: x64\vst3

[Files]
Source: "{#Artefacts}\VST3\STYM2149 Synth.vst3\*"; DestDir: "{code:PluginDir|Vst3}\STYM2149 Synth.vst3"; Components: x64\vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Artefacts}\VST\STYM2149 Synth.dll"; DestDir: "{code:PluginDir|Vst2}"; Components: x64\vst2; Flags: ignoreversion
Source: "{#Artefacts}\CLAP\STYM2149 Synth.clap"; DestDir: "{commoncf64}\CLAP"; Components: x64\clap; Flags: ignoreversion
Source: "{#Artefacts}\Standalone\STYM2149 Synth.exe"; DestDir: "{app}"; Components: app; Flags: ignoreversion
; The languages checked on their page; English is built in.
Source: "{#Repo}\languages\fr.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Check: WantLanguage('fr'); Flags: ignoreversion
Source: "{#Repo}\languages\de.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Check: WantLanguage('de'); Flags: ignoreversion
Source: "{#Repo}\languages\es.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Check: WantLanguage('es'); Flags: ignoreversion
Source: "{#Repo}\languages\pt.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Check: WantLanguage('pt'); Flags: ignoreversion
Source: "{#Repo}\languages\it.po"; DestDir: "{commonappdata}\STYM2149 Synth\Languages"; Check: WantLanguage('it'); Flags: ignoreversion
; Fonts, icons, pictures and data read when the program starts.
Source: "{#Artefacts}\Assets\*"; DestDir: "{commonappdata}\STYM2149 Synth\Assets"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Repo}\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#Repo}\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Repo}\README.fr.md"; DestDir: "{app}"; Flags: ignoreversion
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
Name: "{group}\STYM2149 Synth"; Filename: "{app}\STYM2149 Synth.exe"; Components: app
Name: "{group}\Manual (PDF)"; Filename: "{app}\docs\MANUAL.pdf"; Languages: en de es pt it
Name: "{group}\MIDI controllers manual (PDF)"; Filename: "{app}\docs\CONTROLLERS.pdf"; Languages: en de es pt it
Name: "{group}\Manuel (PDF)"; Filename: "{app}\docs\MANUAL.fr.pdf"; Languages: fr
Name: "{group}\Manuel des contrôleurs MIDI (PDF)"; Filename: "{app}\docs\CONTROLLERS.fr.pdf"; Languages: fr
Name: "{group}\{cm:UninstallProgram,STYM2149 Synth}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\STYM2149 Synth"; Filename: "{app}\STYM2149 Synth.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\STYM2149 Synth.exe"; Description: "{cm:LaunchProgram,STYM2149 Synth}"; Components: app; Flags: nowait postinstall skipifsilent unchecked

[Code]
// A folder page for the VST2 and the VST3 plugin after the components, shown when its plugin is checked, proposing
// the folder of the previous installation, else the PRISM folder of STYM2149's installer. Keys: Vst3, Vst2.
var
  Vst3Page, Vst2Page: TInputDirWizardPage;

function DefaultPluginDir(Key: String): String;
begin
  if Key = 'Vst3' then
    Result := ExpandConstant('{commoncf64}\VST3\PRISM')
  else
    Result := ExpandConstant('{commonpf64}\VstPlugins\PRISM');
end;

function NewPluginPage(After: Integer; Key: String): TInputDirWizardPage;
begin
  Result := CreateInputDirPage(After, CustomMessage(Key + 'DirCaption'), CustomMessage(Key + 'DirDesc64'),
                               CustomMessage(Key + 'DirHint'), False, '');
  Result.Add('');
  Result.Values[0] := GetPreviousData(Key + 'Dir', DefaultPluginDir(Key));
end;

procedure InitializeWizard();
begin
  // The languages, after the components.
  LangPage := NewLanguagesPage(wpSelectComponents);
  Vst2Page := NewPluginPage(LangPage.ID, 'Vst2');
  Vst3Page := NewPluginPage(Vst2Page.ID, 'Vst3');
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := False;
  if PageID = Vst3Page.ID then
    Result := not WizardIsComponentSelected('x64\vst3')
  else if PageID = Vst2Page.ID then
    Result := not WizardIsComponentSelected('x64\vst2');
end;

procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  KeepLanguages(PreviousDataKey);
  SetPreviousData(PreviousDataKey, 'Vst3Dir', Vst3Page.Values[0]);
  SetPreviousData(PreviousDataKey, 'Vst2Dir', Vst2Page.Values[0]);
end;

// Folder of the VST3 or VST2 plugin, chosen on its page.
function PluginDir(Key: String): String;
begin
  if Key = 'Vst3' then
    Result := RemoveBackslash(Vst3Page.Values[0])
  else
    Result := RemoveBackslash(Vst2Page.Values[0]);
end;
