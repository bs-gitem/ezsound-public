; SPDX-License-Identifier: AGPL-3.0-or-later
; The installer of EZ Sound Public. scripts/build_installer.ps1 compiles it with Inno Setup 7.
; The folder is fixed: src/InstallPlace.h lets only this folder start the driver setup program as administrator.
; No Permissions entries: the files keep the rights of Program Files, where a normal user can only read and run.

#ifndef Package
  #error Pass /DPackage=<finished Public package folder>
#endif
#ifndef AppVersion
  #error Pass /DAppVersion=<version of ezSound.exe>
#endif

; A define, so that the public scan does not read an import name as an e-mail address.
#define FromUser32 "@user32.dll stdcall"

[Setup]
AppId={{6C1F6D0B-6B7E-4F0C-9C55-0E5A2B7D41A9}
AppName=EZ Sound
AppVersion={#AppVersion}
AppPublisher=the EZ Sound project
LicenseFile={#Package}\LICENSE
VersionInfoVersion={#AppVersion}
DefaultDirName={commonpf64}\EZ Sound
DisableDirPage=yes
UsePreviousAppDir=no
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
UninstallDisplayName=EZ Sound
UninstallDisplayIcon={app}\ezSound.exe
; EZ Sound is closed by the script below. Windows must not end it: it gives the default output back when it closes.
CloseApplications=no
SetupMutex=Global\EZSoundSetup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
OutputBaseFilename=EZSound-Setup-{#AppVersion}

[InstallDelete]
; Files that an older version had and this one does not. User data is not in these folders.
Type: filesandordirs; Name: "{app}\assets"
Type: filesandordirs; Name: "{app}\Factsoft"

[Files]
Source: "{#Package}\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
Name: "{autoprograms}\EZ Sound"; Filename: "{app}\ezSound.exe"

[Run]
; Explorer starts the app as the signed-in user, so it is not elevated even when Setup was started as administrator.
Filename: "{win}\explorer.exe"; Parameters: """{app}\ezSound.exe"""; Description: "Start EZ Sound"; Flags: postinstall nowait skipifsilent runasoriginaluser

[Code]
const
  UninstallKey = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{6C1F6D0B-6B7E-4F0C-9C55-0E5A2B7D41A9}_is1';
  WindowProperty = 'EZSound.Public.Console';   { src/EZConsole.h consoleWindowProperty }
  CloseSentence = 'EZ Sound is still running. Close EZ Sound, then try again. Nothing changed.';
  WM_CLOSE_MESSAGE = $0010;
  { src/EqualizerDriverCodes.h }
  DriverOk = 0;
  DriverRestartNeeded = 11;
  DriverFxSoundInstalled = 21;
  DriverEzSoundRunning = 25;
  DriverNothingOfOurs = 26;

var
  DriverNeedsRestart: Boolean;

function FindWindowExW(Parent, After, ClassName, WindowName: NativeInt): NativeInt;
  external 'FindWindowExW{#FromUser32}';
function GetPropW(Window: NativeInt; Name: String): NativeInt;
  external 'GetPropW{#FromUser32}';

procedure Tell(const Sentence: String);
begin
  Log(Sentence);
  SuppressibleMsgBox(Sentence, mbError, MB_OK, IDOK);
end;

{ A running program cannot be opened for writing, whoever runs it. }
function ProgramRuns(const Path: String): Boolean;
var
  Stream: TFileStream;
begin
  Result := False;
  if not FileExists(Path) then exit;
  try
    Stream := TFileStream.Create(Path, fmOpenReadWrite or fmShareExclusive);
    Stream.Free;
  except
    Result := True;
  end;
end;

{ Asks each EZ Sound window to close, as its X button does. It never ends a process. }
function CloseEzSound(const Folder: String): Boolean;
var
  Window: NativeInt;
  Tries: Integer;
begin
  Window := FindWindowExW(0, 0, 0, 0);
  while Window <> 0 do
  begin
    if GetPropW(Window, WindowProperty) <> 0 then PostMessage(Window, WM_CLOSE_MESSAGE, 0, 0);
    Window := FindWindowExW(0, Window, 0, 0);
  end;
  Tries := 0;
  while ProgramRuns(Folder + '\ezSound.exe') and (Tries < 80) do
  begin
    Sleep(250);
    Tries := Tries + 1;
  end;
  Result := not ProgramRuns(Folder + '\ezSound.exe');
end;

function InstallFolder: String;
begin
  Result := ExpandConstant('{commonpf64}\EZ Sound');
end;

function InitializeSetup: Boolean;
var
  Old: String;
  OldVersion, NewVersion: Int64;
begin
  Result := True;
  if RegQueryStringValue(HKLM64, UninstallKey, 'DisplayVersion', Old)
     and StrToVersion(Old, OldVersion) and StrToVersion('{#AppVersion}', NewVersion)
     and (ComparePackedVersion(NewVersion, OldVersion) < 0) then
  begin
    Tell('EZ Sound ' + Old + ' is installed and is newer than this installer. Remove it first. Nothing changed.');
    Result := False;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  { /DIR= and /LOADINF= can name another folder even though the folder page is off. }
  if CompareText(RemoveBackslash(ExpandConstant('{app}')), InstallFolder) <> 0 then
    Result := 'EZ Sound installs only into ' + InstallFolder + '. Nothing changed.'
  else if not CloseEzSound(InstallFolder) then
    Result := CloseSentence;
end;

{ The driver stays in place when FxSound is installed or when EZ Sound never made a device. }
function RemoveDriver: Boolean;
var
  Code: Integer;
begin
  if not Exec(ExpandConstant('{app}\driver\ezSound-eq-driver.exe'), 'remove', '', SW_HIDE, ewWaitUntilTerminated, Code) then
    Code := -1;
  Log('ezSound-eq-driver remove: ' + IntToStr(Code));
  DriverNeedsRestart := Code = DriverRestartNeeded;
  Result := (Code = DriverOk) or (Code = DriverRestartNeeded) or (Code = DriverFxSoundInstalled)
            or (Code = DriverNothingOfOurs);
  { Another EZ Sound copy runs, for example one from a ZIP folder. Removing the files would not help. }
  if Code = DriverEzSoundRunning then Tell(CloseSentence)
  else if not Result then
    Result := SuppressibleMsgBox('Windows could not remove the EZ Sound driver device (code ' + IntToStr(Code) + ').'
      + #13#10 + #13#10 + 'Remove EZ Sound anyway? The driver device then stays on this PC.',
      mbError, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES;
end;

{ Every signed-in user, because the uninstaller can run under another administrator account. }
procedure RemoveStartWithWindows;
var
  Users: TArrayOfString;
  Key, Value: String;
  I: Integer;
begin
  if not RegGetSubkeyNames(HKU, '', Users) then exit;
  for I := 0 to GetArrayLength(Users) - 1 do
  begin
    Key := Users[I] + '\Software\Microsoft\Windows\CurrentVersion\Run';
    { Only the value of this copy: a value of another EZ Sound folder stays. }
    if RegQueryStringValue(HKU, Key, 'EZ Sound', Value)
       and (CompareText(Value, '"' + ExpandConstant('{app}\ezSound.exe') + '" --minimized') = 0) then
      RegDeleteValue(HKU, Key, 'EZ Sound');
  end;
end;

{ User data stays. This program is elevated and can run under another account: the user deletes it (README). }
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep <> usUninstall then exit;
  { Abort here: the user has confirmed and nothing is removed yet. }
  if not CloseEzSound(ExpandConstant('{app}')) then
  begin
    Tell(CloseSentence);
    Abort;
  end;
  if not RemoveDriver then Abort;
  RemoveStartWithWindows;
end;

function UninstallNeedRestart: Boolean;
begin
  Result := DriverNeedsRestart;
end;
