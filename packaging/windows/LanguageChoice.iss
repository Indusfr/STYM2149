; STYM2149 — the languages to install, a page of the Windows installers
; Programming: Pascal 'Indus' Nowak (with Claude's help).
; Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
;
; Indus, 26/11/2026 05:40-05:41: the interface and tooltip languages (the .po files of languages/) are chosen on a page
; of their own, a list of check boxes: English always (built into the programs, its box checked and greyed), French,
; German, Spanish, Portuguese and Italian optional, the installer's language checked the first time, the choice of the
; previous installation after. Included by STYM2149.iss (and the suite), STYM2149Synth.iss and STYM2149Player.iss
; before their own [Code], which creates the page (NewLanguagesPage) and keeps the choice (KeepLanguages); each .po
; file is then copied with « Check: WantLanguage('<code>') ». A previous version's .po files are deleted as a whole
; ([InstallDelete]), so a language unchecked here is removed. A program whose chosen language is gone falls back to
; English (pluginui/Languages.cpp).

[CustomMessages]
en.LangCaption=Languages
en.LangDesc=Which languages of the interface and tooltips should be installed?
en.LangHint=English is always installed. Check the other languages to install, then click Next. Running this installer again adds or removes languages.
fr.LangCaption=Langues
fr.LangDesc=Quelles langues de l'interface et des infobulles faut-il installer ?
fr.LangHint=L'anglais est toujours installé. Cochez les autres langues à installer, puis cliquez sur Suivant. Relancer ce programme d'installation permet d'en ajouter ou d'en retirer.
de.LangCaption=Sprachen
de.LangDesc=Welche Sprachen der Oberfläche und der Tooltips sollen installiert werden?
de.LangHint=Englisch wird immer installiert. Wählen Sie die weiteren Sprachen aus und klicken Sie dann auf „Weiter“. Ein erneuter Aufruf dieses Setups fügt Sprachen hinzu oder entfernt sie.
es.LangCaption=Idiomas
es.LangDesc=¿Qué idiomas de la interfaz y de la información sobre herramientas desea instalar?
es.LangHint=El inglés se instala siempre. Marque los demás idiomas que desea instalar y haga clic en Siguiente. Al ejecutar de nuevo este instalador puede añadir o quitar idiomas.
pt.LangCaption=Idiomas
pt.LangDesc=Quais idiomas da interface e das dicas devem ser instalados?
pt.LangHint=O inglês é sempre instalado. Marque os outros idiomas a instalar e clique em Avançar. Executar este instalador novamente permite adicionar ou remover idiomas.
it.LangCaption=Lingue
it.LangDesc=Quali lingue dell'interfaccia e dei suggerimenti installare?
it.LangHint=L'inglese è sempre installato. Seleziona le altre lingue da installare, quindi fai clic su Avanti. Eseguendo di nuovo questo programma di installazione puoi aggiungere o rimuovere lingue.

[Code]
// Here, before the including script's next section header, so that its ";" comments are not read as Pascal.
var
  LangPage: TWizardPage;
  LangList: TNewCheckListBox;
  LangCodes: TArrayOfString;

// Adds the language Code to the list, each under its own name (« Français »...), checked as at the previous
// installation, else when it is the installer's language.
procedure AddLanguage(Code, Name: String);
var
  N: Integer;
  Previous: String;
begin
  Previous := GetPreviousData('Lang_' + Code, '');
  if Previous = '' then
    N := LangList.AddCheckBox(Name, '', 0, ActiveLanguage = Code, True, False, False, nil)
  else
    N := LangList.AddCheckBox(Name, '', 0, Previous = '1', True, False, False, nil);
  SetArrayLength(LangCodes, N + 1);
  LangCodes[N] := Code;
end;

// The page of languages after the page After: its hint, then the list, English first (checked, greyed).
function NewLanguagesPage(After: Integer): TWizardPage;
var
  Hint: TNewStaticText;
begin
  Result := CreateCustomPage(After, CustomMessage('LangCaption'), CustomMessage('LangDesc'));
  Hint := TNewStaticText.Create(Result);
  Hint.Parent := Result.Surface;
  Hint.Left := 0;
  Hint.Top := 0;
  Hint.Width := Result.SurfaceWidth;
  Hint.AutoSize := False;
  Hint.WordWrap := True;
  Hint.Caption := CustomMessage('LangHint');
  Hint.Height := ScaleY(40);
  LangList := TNewCheckListBox.Create(Result);
  LangList.Parent := Result.Surface;
  LangList.Left := 0;
  LangList.Top := Hint.Top + Hint.Height + ScaleY(8);
  LangList.Width := Result.SurfaceWidth;
  LangList.Height := Result.SurfaceHeight - LangList.Top;
  LangList.AddCheckBox('English', '', 0, True, False, False, False, nil);
  SetArrayLength(LangCodes, 1);
  LangCodes[0] := 'en';
  AddLanguage('fr', 'Français');
  AddLanguage('de', 'Deutsch');
  AddLanguage('es', 'Español');
  AddLanguage('pt', 'Português');
  AddLanguage('it', 'Italiano');
end;

// True when the language Code ('fr'...) is checked; English always.
function WantLanguage(Code: String): Boolean;
var
  I: Integer;
begin
  Result := Code = 'en';
  if LangList = nil then
    Exit;
  for I := 0 to GetArrayLength(LangCodes) - 1 do
    if LangCodes[I] = Code then
      Result := LangList.Checked[I];
end;

// Keeps the choice for the next installation.
procedure KeepLanguages(PreviousDataKey: Integer);
var
  I: Integer;
begin
  for I := 1 to GetArrayLength(LangCodes) - 1 do
    if LangList.Checked[I] then
      SetPreviousData(PreviousDataKey, 'Lang_' + LangCodes[I], '1')
    else
      SetPreviousData(PreviousDataKey, 'Lang_' + LangCodes[I], '0');
end;
