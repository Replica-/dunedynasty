; Dune Dynasty (Replica) installer, built with Inno Setup 6.
;
;   python installer/make-art.py                     (once: the wizard pictures)
;   ISCC.exe /DDistDir=<folder with the built game> installer\dunedynasty.iss
;
; The installer carries no Dune II data.  It asks for the folder of the user's own
; copy of Dune II (EU v1.07, English) and copies the .PAK files from there into
; the game's data folder.  /DUNEDIR="C:\path" on the command line (with /SILENT) skips the question.
;
; It carries none of Super Dune II either, as its authors gave no leave to share it.  An optional page
; takes the player's own SD2CLASS.ZIP and unpacks the missions and their texts from it, without
; running the DOS installer inside.  /SD2ZIP="C:\path\SD2CLASS.ZIP" does the same on the command line.

#ifndef AppVersion
  #define AppVersion "1.6.4-replica.1"
#endif
#ifndef AppFileVersion
  #define AppFileVersion "1.6.4.1"
#endif
#ifndef DistDir
  #define DistDir "..\dist"
#endif

[Setup]
AppId={{B0D5E1B4-6C3A-4F0E-9E55-DD2A1F0C7A21}
AppName=Dune Dynasty (Replica)
AppVersion={#AppVersion}
AppVerName=Dune Dynasty (Replica) {#AppVersion}
AppPublisher=Replica
AppPublisherURL=https://github.com/Replica-/dunedynasty
AppSupportURL=https://github.com/Replica-/dunedynasty/issues
VersionInfoVersion={#AppFileVersion}
DefaultDirName={autopf}\Dune Dynasty
DefaultGroupName=Dune Dynasty
DisableProgramGroupPage=yes
DisableWelcomePage=no
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=classic
WizardImageFile=art\wizard-164.bmp,art\wizard-192.bmp,art\wizard-246.bmp,art\wizard-328.bmp
WizardSmallImageFile=art\wizard-small-55.bmp,art\wizard-small-64.bmp,art\wizard-small-83.bmp,art\wizard-small-110.bmp
WizardImageStretch=no
SetupIconFile=..\src\icon\dune2_icon.ico
UninstallDisplayIcon={app}\dunedynasty.exe
Compression=lzma2/max
SolidCompression=yes
ArchiveExtraction=full
OutputDir=output
OutputBaseFilename=DuneDynasty-Replica-{#AppVersion}-setup

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
WelcomeLabel1=Dune Dynasty
WelcomeLabel2=This installs Dune Dynasty (Replica Edition) {#AppVersion}, a modern engine for Dune II.%n%nIt needs the data files of your own copy of Dune II: The Building of a Dynasty, the European release, version 1.07 (English). The installer will ask you to point to the folder where Dune II is installed, and copies the files it needs from there.
FinishedHeadingLabel=The Spice must flow
FinishedLabel=Dune Dynasty has been installed. Good luck, Commander.

[Tasks]
Name: "desktopicon"; Description: "Create a &desktop shortcut"; Flags: unchecked

[Files]
; The game, built by the release script.  No Dune II data in here.
Source: "{#DistDir}\*"; DestDir: "{app}"; Excludes: "*.PAK,*.pak,dunedynasty.cfg"; Flags: recursesubdirs createallsubdirs ignoreversion
; The title font, for the installer's own headings.
Source: "..\assets\Dune2k.ttf"; Flags: dontcopy
; The player's own Dune II files, copied from the folder they pointed to.
Source: "{code:DuneDir}\ATRE.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\DUNE.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\ENGLISH.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\FINALE.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\HARK.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\INTRO.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\INTROVOC.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\MENTAT.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\MERC.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\ORDOS.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\SCENARIO.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\SOUND.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
Source: "{code:DuneDir}\VOC.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion
; Not needed for English, but harmless when the player's copy has them.
Source: "{code:DuneDir}\FRENCH.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion skipifsourcedoesntexist
Source: "{code:DuneDir}\GERMAN.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion skipifsourcedoesntexist
Source: "{code:DuneDir}\HERC.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion skipifsourcedoesntexist
Source: "{code:DuneDir}\XTRE.PAK"; DestDir: "{app}\data"; Flags: external ignoreversion skipifsourcedoesntexist
; Super Dune II, unpacked from the player's own ZIP.
Source: "{tmp}\sd2\SCENARIO.SD2"; DestDir: "{app}\campaign\superdune2"; Flags: external ignoreversion; Check: WantSD2
Source: "{tmp}\sd2\ENGLISH.SD2"; DestDir: "{app}\campaign\superdune2"; Flags: external ignoreversion; Check: WantSD2

[Icons]
Name: "{group}\Dune Dynasty"; Filename: "{app}\dunedynasty.exe"; WorkingDir: "{app}"
Name: "{group}\Uninstall Dune Dynasty"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Dune Dynasty"; Filename: "{app}\dunedynasty.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\dunedynasty.exe"; Description: "Play Dune Dynasty now"; WorkingDir: "{app}"; Flags: nowait postinstall skipifsilent

[Code]
const
  FR_PRIVATE = $10;
  RequiredCount = 13;

  { Super Dune II Classic v1.5g, as MrFlibble put it on ModDB, and where the RAR archive starts in its INSTALL.EXE. }
  SD2ZipMD5 = 'fab4713744052cf5427d35a58950a4d7';
  SD2RarStart = 29489;

  { Colours, as BGR: the dark brown of the game's menus, its gold, and a pale parchment. }
  clDeep = $00060C14;
  clPanel = $00081220;
  clField = $000C1A28;
  clGold = $0020A8E8;
  clParchment = $0096D6F0;

var
  RequiredFile: array[0..RequiredCount - 1] of String;
  RequiredMD5: array[0..RequiredCount - 1] of String;
  DunePage: TInputDirWizardPage;
  StatusLabel: TNewStaticText;
  SD2Page: TInputFileWizardPage;
  SD2Box: TNewCheckBox;
  SD2Caption: TNewStaticText;
  SD2Label: TNewStaticText;
  TitleFontOK: Boolean;

function AddFontResourceEx(Name: String; Flags: DWORD; Reserved: DWORD): Integer;
  external 'AddFontResourceExW@gdi32.dll stdcall';

procedure InitTables;
begin
  { The EU v1.07 files and their checksums, as listed in data/FILELIST.TXT. }
  RequiredFile[0] := 'ATRE.PAK';     RequiredMD5[0] := '9f0fd308f64709b749fed88b1490b6a4';
  RequiredFile[1] := 'DUNE.PAK';     RequiredMD5[1] := 'c6243b437711111b1aff1082e6fb8ea6';
  RequiredFile[2] := 'ENGLISH.PAK';  RequiredMD5[2] := '5cff0b41bc7e246da094641feeb79974';
  RequiredFile[3] := 'FINALE.PAK';   RequiredMD5[3] := '20f91f6b67c20305936b79528a7b4ca5';
  RequiredFile[4] := 'HARK.PAK';     RequiredMD5[4] := '72268db03ec685241be7fdceb93fde39';
  RequiredFile[5] := 'INTRO.PAK';    RequiredMD5[5] := 'fcdfda49a0765cdf155112158847b296';
  RequiredFile[6] := 'INTROVOC.PAK'; RequiredMD5[6] := 'f7e2cd778899a542538ca0ba24c3fef8';
  RequiredFile[7] := 'MENTAT.PAK';   RequiredMD5[7] := '7213c73939a817e001bcd20d051ff006';
  RequiredFile[8] := 'MERC.PAK';     RequiredMD5[8] := 'bd06bcc712c09a88ce226d86bb91a8d9';
  RequiredFile[9] := 'ORDOS.PAK';    RequiredMD5[9] := '1e8551ee6d25ce6334db71d6d3716895';
  RequiredFile[10] := 'SCENARIO.PAK'; RequiredMD5[10] := '45fa0eaca986558c8fcade5551b07fd9';
  RequiredFile[11] := 'SOUND.PAK';   RequiredMD5[11] := '515e86d995222776d59d4634dafdb57a';
  RequiredFile[12] := 'VOC.PAK';     RequiredMD5[12] := 'afe359874848e2cd65913b6d9765302b';
end;

function DuneDir(Param: String): String;
begin
  if DunePage <> nil then
    Result := RemoveBackslashUnlessRoot(DunePage.Values[0])
  else
    Result := '';
end;

function MissingFiles(Dir: String): String;
var
  I: Integer;
begin
  Result := '';
  for I := 0 to RequiredCount - 1 do
    if not FileExists(AddBackslash(Dir) + RequiredFile[I]) then
      Result := Result + '    ' + RequiredFile[I] + #13#10;
end;

{ How many of the files are exactly those of the stock EU v1.07 release. }
function StockCount(Dir: String): Integer;
var
  I: Integer;
  Name: String;
begin
  Result := 0;
  for I := 0 to RequiredCount - 1 do begin
    Name := AddBackslash(Dir) + RequiredFile[I];
    if FileExists(Name) and (CompareText(GetMD5OfFile(Name), RequiredMD5[I]) = 0) then
      Result := Result + 1;
  end;
end;

procedure UpdateStatus;
var
  Dir, Missing: String;
  Stock: Integer;
begin
  Dir := Trim(DunePage.Values[0]);
  if Dir = '' then begin
    StatusLabel.Font.Color := clParchment;
    StatusLabel.Caption := 'Choose the folder that holds Dune II''s .PAK files (DUNE.PAK, ENGLISH.PAK, SCENARIO.PAK and so on).';
    Exit;
  end;

  Missing := MissingFiles(Dir);
  if Missing <> '' then begin
    StatusLabel.Font.Color := $005050FF;
    StatusLabel.Caption := 'This does not look like Dune II. Missing:' + #13#10 + Missing;
    Exit;
  end;

  Stock := StockCount(Dir);
  if Stock = RequiredCount then begin
    StatusLabel.Font.Color := $0050E070;
    StatusLabel.Caption := 'Dune II, EU version 1.07 (English) found. All ' + IntToStr(RequiredCount) + ' data files are as expected.';
  end else begin
    StatusLabel.Font.Color := clGold;
    StatusLabel.Caption := 'Dune II found: all ' + IntToStr(RequiredCount) + ' data files are there, but ' +
      IntToStr(RequiredCount - Stock) + ' differ from the stock EU v1.07 release (a patched or repacked copy). It will probably still work.';
  end;
end;

procedure DirChanged(Sender: TObject);
begin
  UpdateStatus;
end;

function SD2Zip: String;
begin
  Result := Trim(SD2Page.Values[0]);
end;

function WantSD2: Boolean;
begin
  Result := SD2Box.Checked;
end;

{ Why this file cannot be used, or nothing if it can. }
function SD2Problem(Name: String): String;
begin
  Result := '';
  if Name = '' then
    Result := 'Choose your SD2CLASS.ZIP.'
  else if not FileExists(Name) then
    Result := 'There is no such file.'
  else if CompareText(GetMD5OfFile(Name), SD2ZipMD5) <> 0 then
    Result := 'This is not the SD2CLASS.ZIP of Super Dune II Classic v1.5g.';
end;

procedure UpdateSD2Status;
var
  Problem: String;
begin
  SD2Page.Edits[0].Enabled := WantSD2;
  SD2Page.Buttons[0].Enabled := WantSD2;

  if not WantSD2 then begin
    SD2Label.Font.Color := clParchment;
    SD2Label.Caption := 'Super Dune II will not be added. You can run this installer again later to add it.';
    Exit;
  end;

  Problem := SD2Problem(SD2Zip);
  if Problem = '' then begin
    SD2Label.Font.Color := $0050E070;
    SD2Label.Caption := 'Super Dune II Classic v1.5g found. Its missions will be added. ' +
      'In Replica mode you choose the two houses on the same screen as the others.';
  end else begin
    SD2Label.Font.Color := $005050FF;
    SD2Label.Caption := Problem;
  end;
end;

procedure SD2Changed(Sender: TObject);
begin
  UpdateSD2Status;
end;

procedure SD2CaptionClicked(Sender: TObject);
begin
  SD2Box.Checked := not SD2Box.Checked;
  UpdateSD2Status;
end;

function FindSD2: String;
begin
  Result := ExpandConstant('{src}\SD2CLASS.ZIP');
  if FileExists(Result) then
    Exit;
  Result := ExpandConstant('{%USERPROFILE}\Downloads\SD2CLASS.ZIP');
  if not FileExists(Result) then
    Result := '';
end;

{ The ZIP holds a DOS program with a RAR archive behind it: cut that out, and unpack it. }
procedure UnpackSD2;
var
  Dir: String;
  Exe, Rar: TFileStream;
begin
  Dir := ExpandConstant('{tmp}\sd2');
  ForceDirectories(Dir);
  ExtractArchive(SD2Zip, Dir, '', True, nil);

  Exe := TFileStream.Create(Dir + '\INSTALL.EXE', fmOpenRead);
  try
    Rar := TFileStream.Create(Dir + '\sd2.rar', fmCreate);
    try
      Exe.Seek(SD2RarStart, soFromBeginning);
      Rar.CopyFrom(Exe, Exe.Size - SD2RarStart, 65536);
    finally
      Rar.Free;
    end;
  finally
    Exe.Free;
  end;

  ExtractArchive(Dir + '\sd2.rar', Dir, '', True, nil);
  if not FileExists(Dir + '\SCENARIO.SD2') or not FileExists(Dir + '\ENGLISH.SD2') then
    RaiseException('the missions are not in it');
end;

function LooksLikeDune(Dir: String): Boolean;
begin
  Result := FileExists(AddBackslash(Dir) + 'DUNE.PAK') and FileExists(AddBackslash(Dir) + 'ENGLISH.PAK');
end;

{ The usual places Dune II lives, so most people only have to click Next. }
function FindDune: String;
var
  Roots: array[0..7] of String;
  I: Integer;
begin
  Roots[0] := ExpandConstant('{src}\data');
  Roots[1] := ExpandConstant('{src}\DUNE2');
  Roots[2] := 'C:\GOG Games\Dune II';
  Roots[3] := ExpandConstant('{autopf32}\GOG Galaxy\Games\Dune II');
  Roots[4] := ExpandConstant('{autopf32}\Steam\steamapps\common\Dune II');
  Roots[5] := 'C:\DUNE2';
  Roots[6] := 'C:\Games\Dune II';
  Roots[7] := ExpandConstant('{userdocs}\Dune II');
  Result := '';
  for I := 0 to 7 do
    if LooksLikeDune(Roots[I]) then begin
      Result := Roots[I];
      Exit;
    end;
end;

{ Paints the dark Dune theme over every control of the wizard. }
procedure Theme(C: TControl);
var
  I: Integer;
begin
  if C is TNewStaticText then
    TNewStaticText(C).Font.Color := clParchment
  else if C is TPanel then begin
    TPanel(C).ParentBackground := False;
    TPanel(C).Color := clPanel;
  end else if C is TNewNotebookPage then
    TNewNotebookPage(C).Color := clDeep
  else if C is TNewCheckListBox then begin
    TNewCheckListBox(C).Color := clDeep;
    TNewCheckListBox(C).Font.Color := clParchment;
  end else if C is TEdit then begin
    TEdit(C).Color := clField;
    TEdit(C).Font.Color := clParchment;
  end;

  if C is TWinControl then
    for I := 0 to TWinControl(C).ControlCount - 1 do
      Theme(TWinControl(C).Controls[I]);
end;

procedure Heading(L: TNewStaticText; Size: Integer);
begin
  L.Font.Color := clGold;
  L.Font.Size := Size;
  if TitleFontOK then
    L.Font.Name := 'Dune2k';
end;

function InitializeSetup: Boolean;
begin
  InitTables;
  Result := True;

  { The game's title font, for this process only. }
  try
    ExtractTemporaryFile('Dune2k.ttf');
    TitleFontOK := AddFontResourceEx(ExpandConstant('{tmp}\Dune2k.ttf'), FR_PRIVATE, 0) > 0;
  except
    TitleFontOK := False;
  end;
end;

procedure InitializeWizard;
var
  Start: String;
  Down: Integer;
begin
  WizardForm.Color := clDeep;
  WizardForm.InnerPage.Color := clDeep;
  Theme(WizardForm);
  WizardForm.WizardBitmapImage.BackColor := clDeep;
  WizardForm.WizardBitmapImage2.BackColor := clDeep;
  WizardForm.WizardSmallBitmapImage.BackColor := clPanel;

  Heading(WizardForm.WelcomeLabel1, 26);
  Heading(WizardForm.FinishedHeadingLabel, 22);
  Heading(WizardForm.PageNameLabel, 13);
  { The title font is taller than the line it gets. }
  WizardForm.PageNameLabel.Top := ScaleY(6);
  WizardForm.PageNameLabel.Height := ScaleY(25);
  WizardForm.PageDescriptionLabel.Top := ScaleY(33);
  WizardForm.PageDescriptionLabel.Font.Color := clParchment;

  DunePage := CreateInputDirPage(wpWelcome,
    'Find your copy of Dune II',
    'Dune Dynasty needs the data files of the original game: Dune II, EU v1.07, English.',
    'Point to the folder where Dune II is installed. The installer copies its data files (the .PAK files) ' +
    'into Dune Dynasty; nothing in your Dune II folder is changed.',
    False, '');
  DunePage.Add('Dune II folder:');
  Theme(DunePage.Surface);

  Start := ExpandConstant('{param:DUNEDIR|}');
  if Start = '' then
    Start := FindDune;
  DunePage.Values[0] := Start;

  StatusLabel := TNewStaticText.Create(DunePage);
  StatusLabel.Parent := DunePage.Surface;
  StatusLabel.AutoSize := False;
  StatusLabel.WordWrap := True;
  StatusLabel.Left := 0;
  StatusLabel.Width := DunePage.SurfaceWidth;
  StatusLabel.Top := DunePage.Edits[0].Top + DunePage.Edits[0].Height + ScaleY(54);
  StatusLabel.Height := ScaleY(110);
  StatusLabel.Font.Color := clParchment;

  DunePage.Edits[0].OnChange := @DirChanged;
  UpdateStatus;

  SD2Page := CreateInputFilePage(DunePage.ID,
    'Super Dune II (optional)',
    'Fan-made campaigns for the Fremen and the Sardaukar.',
    'To add them you need SD2CLASS.ZIP, Super Dune II Classic v1.5g, which you can get from ModDB. ' +
    'It is by Power C, Shadow Knight and MrFlibble, and is not included here.');
  SD2Page.Add('SD2CLASS.ZIP:', 'ZIP files|*.zip|All files|*.*', '.zip');
  Theme(SD2Page.Surface);

  { A silent install shows no page, so it only adds what was asked for. }
  Start := ExpandConstant('{param:SD2ZIP|}');
  if (Start = '') and not WizardSilent then
    Start := FindSD2;
  SD2Page.Values[0] := Start;

  SD2Box := TNewCheckBox.Create(SD2Page);
  SD2Box.Parent := SD2Page.Surface;
  SD2Box.Left := 0;
  SD2Box.Top := SD2Page.PromptLabels[0].Top;
  SD2Box.Width := ScaleX(17);   { A themed caption would be black on the dark page, so a label stands beside it. }
  SD2Box.Height := ScaleY(17);
  SD2Box.Checked := ExpandConstant('{param:SD2ZIP|}') <> '';
  SD2Box.OnClick := @SD2Changed;

  SD2Caption := TNewStaticText.Create(SD2Page);
  SD2Caption.Parent := SD2Page.Surface;
  SD2Caption.Left := SD2Box.Width + ScaleX(4);
  SD2Caption.Top := SD2Box.Top + ScaleY(1);
  SD2Caption.Caption := '&Add Super Dune II to the game';
  SD2Caption.FocusControl := SD2Box;
  SD2Caption.OnClick := @SD2CaptionClicked;
  SD2Caption.Font.Color := clGold;

  Down := ScaleY(26);
  SD2Page.PromptLabels[0].Top := SD2Page.PromptLabels[0].Top + Down;
  SD2Page.Edits[0].Top := SD2Page.Edits[0].Top + Down;
  SD2Page.Buttons[0].Top := SD2Page.Buttons[0].Top + Down;

  SD2Label := TNewStaticText.Create(SD2Page);
  SD2Label.Parent := SD2Page.Surface;
  SD2Label.AutoSize := False;
  SD2Label.WordWrap := True;
  SD2Label.Left := 0;
  SD2Label.Width := SD2Page.SurfaceWidth;
  SD2Label.Top := SD2Page.Edits[0].Top + SD2Page.Edits[0].Height + ScaleY(20);
  SD2Label.Height := ScaleY(70);

  SD2Page.Edits[0].OnChange := @SD2Changed;
  UpdateSD2Status;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dir, Missing: String;
  Stock: Integer;
begin
  Result := True;

  if (CurPageID = SD2Page.ID) and WantSD2 and not WizardSilent then begin
    Missing := SD2Problem(SD2Zip);
    if Missing <> '' then begin
      MsgBox(Missing + #13#10#13#10 + 'Choose SD2CLASS.ZIP, or clear the tick to go on without Super Dune II.', mbError, MB_OK);
      Result := False;
    end;
  end;

  if CurPageID <> DunePage.ID then
    Exit;

  Dir := Trim(DunePage.Values[0]);
  Missing := MissingFiles(Dir);
  if Missing <> '' then begin
    MsgBox('That folder is missing Dune II files:' + #13#10#13#10 + Missing + #13#10 +
      'Choose the folder with your Dune II data (the one that holds DUNE.PAK).', mbError, MB_OK);
    Result := False;
    Exit;
  end;

  { A silent install has nobody to ask: the files are all there, so go on. }
  if WizardSilent then
    Exit;

  Stock := StockCount(Dir);
  if Stock < RequiredCount then
    Result := MsgBox(IntToStr(RequiredCount - Stock) + ' of the ' + IntToStr(RequiredCount) +
      ' data files differ from the stock Dune II EU v1.07 release.' + #13#10#13#10 +
      'That is normal for a patched or repacked copy and the game will probably run, ' +
      'but if it does not, use the original v1.07 files.' + #13#10#13#10 + 'Use these files anyway?',
      mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES;
end;

{ Silent installs never reach the page above, so check the folder here too. }
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Missing: String;
begin
  Result := '';
  Missing := MissingFiles(Trim(DunePage.Values[0]));
  if Missing <> '' then
    Result := 'The Dune II folder is missing:' + #13#10 + Missing + 'Run the installer again with /DUNEDIR="<folder>" or without /SILENT.'
  else if WantSD2 then begin
    Result := SD2Problem(SD2Zip);
    if Result <> '' then
      Result := 'Super Dune II: ' + Result
    else
      try
        UnpackSD2;
      except
        Result := 'Super Dune II could not be unpacked: ' + GetExceptionMessage;
      end;
  end;
end;
