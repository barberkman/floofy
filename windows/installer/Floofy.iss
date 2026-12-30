; The installer, made with Inno Setup 6: installs Floofy, or updates it with everything that belongs
; to it. The deploy target must have been built before, with the same version:
;
;   cmake --preset windows -DFLOOFY_VERSION=1.2.3
;   cmake --build --preset deploy
;   ISCC /DAppVersion=1.2.3 windows\installer\Floofy.iss        ->  build\deploy\Floofy-Setup-v1.2.3.exe

#ifndef AppVersion
  #error Give the version: ISCC /DAppVersion=1.2.3 windows\installer\Floofy.iss
#endif
#ifndef Source
  #define Source "..\..\build\deploy\Floofy"
#endif

[Setup]
; Never change it: it is how Windows knows an installed Floofy.
AppId={{6B7C2C55-3F0A-4C52-9A8D-5D0E3E0C9F41}
AppName=Floofy
AppVersion={#AppVersion}
AppVerName=Floofy {#AppVersion}
AppPublisher=Floofy
AppPublisherURL=https://github.com/barberkman/floofy
VersionInfoVersion={#AppVersion}
; The service is in this folder, see Install.cpp, and uses the same files.
DefaultDirName={autopf}\Floofy
DisableDirPage=yes
UsePreviousAppDir=no
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir=..\..\build\deploy
OutputBaseFilename=Floofy-Setup-v{#AppVersion}
SetupIconFile=..\floofy.ico
UninstallDisplayIcon={app}\Floofy.exe
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
; What is running is ended below, in an order that Windows' Restart Manager does not know.
CloseApplications=no
SetupLogging=yes

[Tasks]
; Only for the first installation. After that the switch in Floofy's settings has it.
Name: autostart; Description: "Start Floofy with Windows"

[InstallDelete]
; Everything the last version had, so no library or plugin of an older Qt stays.
Type: files; Name: "{app}\*.dll"
Type: files; Name: "{app}\Floofy*.exe"
Type: filesandordirs; Name: "{app}\display"
Type: filesandordirs; Name: "{app}\generic"
Type: filesandordirs; Name: "{app}\iconengines"
Type: filesandordirs; Name: "{app}\imageformats"
Type: filesandordirs; Name: "{app}\networkinformation"
Type: filesandordirs; Name: "{app}\platforms"
Type: filesandordirs; Name: "{app}\qml"
Type: filesandordirs; Name: "{app}\styles"
Type: filesandordirs; Name: "{app}\tls"

[Files]
Source: "{#Source}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\Floofy"; Filename: "{app}\Floofy.exe"

[Run]
; As the user, not as administrator. Also after an update without the wizard.
Filename: "{app}\Floofy.exe"; Description: "Open Floofy"; Flags: nowait postinstall runasoriginaluser

[UninstallDelete]
; When the service of a zip version has made the folder, the installer has not and would leave it.
Type: dirifempty; Name: "{app}"

[Code]
const
  ServiceName = 'FloofyService';
  FirewallRule = 'Floofy';
  // Older ones do not know --quit and would show their window instead.
  FirstThatQuits = '0.1.9';

var
  Updating: Boolean;       // Floofy was installed before
  HadService: Boolean;     // and its service was turned on
  ServiceStopped: Boolean; // by us, and not started again yet

function RunHidden(const Exe, Arguments: String): Integer;
begin
  if not Exec(Exe, Arguments, '', SW_HIDE, ewWaitUntilTerminated, Result) then
    Result := -1;
  Log(Format('%s %s: %d', [ExtractFileName(Exe), Arguments, Result]));
end;

function System(const Exe: String): String;
begin
  Result := ExpandConstant('{sys}\') + Exe;
end;

function InitializeSetup: Boolean;
begin
  Updating := FileExists(ExpandConstant('{autopf}\Floofy\unins000.exe'));
  HadService := RegKeyExists(HKLM, 'SYSTEM\CurrentControlSet\Services\' + ServiceName);
  Result := True;
end;

// The first installation asks about the start with Windows, an update only whether to begin.
function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (Updating and (PageID = wpSelectTasks)) or (not Updating and (PageID = wpReady));
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpSelectTasks then
    WizardForm.NextButton.Caption := SetupMessage(msgButtonInstall);
end;

// True when nobody uses it, or it is not there.
function IsFree(const Path: String): Boolean;
var
  Stream: TFileStream;
begin
  Result := True;
  if not FileExists(Path) then
    Exit;
  try
    Stream := TFileStream.Create(Path, fmOpenReadWrite or fmShareExclusive);
    Stream.Free;
  except
    Result := False;
  end;
end;

function WaitUntilFree(const Path: String): Boolean;
var
  I: Integer;
begin
  for I := 1 to 50 do
  begin
    Result := IsFree(Path);
    if Result then
      Exit;
    Sleep(100);
  end;
end;

function KnowsQuit(const Exe: String): Boolean;
var
  Version, First: Int64;
begin
  Result := GetPackedVersion(Exe, Version) and StrToVersion(FirstThatQuits, First) and (ComparePackedVersion(Version, First) >= 0);
end;

// Wherever it runs from: the one that is replaced may be a folder from a zip.
procedure EndFloofy(const Exe: String; AsUser: Boolean);
var
  Code: Integer;
begin
  if KnowsQuit(Exe) then
  begin
    if AsUser then
      ExecAsOriginalUser(Exe, '--quit', '', SW_HIDE, ewWaitUntilTerminated, Code)
    else
      Exec(Exe, '--quit', '', SW_HIDE, ewWaitUntilTerminated, Code);
    Log(Format('--quit: %d', [Code]));
  end;
  RunHidden(System('taskkill.exe'), '/F /IM Floofy.exe');
end;

procedure StartServiceAgain;
begin
  if ServiceStopped then
    RunHidden(System('net.exe'), 'start ' + ServiceName);
  ServiceStopped := False;
end;

// Nothing has been changed yet when this returns a text, which then is the reason.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Folder: String;
begin
  Folder := ExpandConstant('{app}\');
  EndFloofy(Folder + 'Floofy.exe', True);
  if HadService then
  begin
    RunHidden(System('net.exe'), 'stop ' + ServiceName);
    ServiceStopped := True;
  end;
  if not WaitUntilFree(Folder + 'Floofy.exe') then
    Result := 'Floofy is still running and could not be closed. Quit it from the tray, then try again.'
  else if not WaitUntilFree(Folder + 'FloofyService.exe') then
    Result := 'Floofy''s service could not be stopped. Restart this PC, then try again.';
  if Result <> '' then
    StartServiceAgain;
end;

procedure Complain(const Text: String; Code: Integer);
begin
  SuppressibleMsgBox(Format('%s'#13#10#13#10'%s (%d)', [Text, SysErrorMessage(Code), Code]), mbError, MB_OK, IDOK);
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Code: Integer;
  Exe, Service: String;
begin
  if CurStep <> ssPostInstall then
    Exit;
  Exe := ExpandConstant('{app}\Floofy.exe');
  Service := ExpandConstant('{app}\FloofyService.exe');

  // Keeps the port and the key it has, and starts it.
  if HadService then
  begin
    Code := RunHidden(Service, '--install');
    if Code = 0 then
      ServiceStopped := False
    else
      Complain('Floofy is installed, but its service was not updated. Turn it off and on again in Floofy''s settings.', Code);
  end;
  Code := RunHidden(Service, '--update-display');
  if Code <> 0 then
    Complain('Floofy is installed, but its display driver was not updated. Turn "Virtual display" off and on again in Floofy''s settings.', Code);

  // Without the rule Windows asks when Floofy first listens, on a PC where nobody may be sitting.
  RunHidden(System('netsh.exe'), 'advfirewall firewall delete rule name="' + FirewallRule + '"');
  RunHidden(System('netsh.exe'), 'advfirewall firewall add rule name="' + FirewallRule + '" dir=in action=allow program="' + Exe + '" enable=yes');

  if not Updating and WizardIsTaskSelected('autostart') then
    ExecAsOriginalUser(Exe, '--autostart on', '', SW_HIDE, ewWaitUntilTerminated, Code);
end;

// Also after an error or when the user has cancelled.
procedure DeinitializeSetup;
begin
  StartServiceAgain;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Exe, Service, Settings: String;
begin
  Settings := ExpandConstant('{userappdata}\floofy');
  if CurUninstallStep = usUninstall then
  begin
    Exe := ExpandConstant('{app}\Floofy.exe');
    Service := ExpandConstant('{app}\FloofyService.exe');
    EndFloofy(Exe, False);
    RunHidden(Exe, '--autostart off');
    RunHidden(Service, '--uninstall-display');
    RunHidden(Service, '--uninstall');
    RunHidden(System('netsh.exe'), 'advfirewall firewall delete rule name="' + FirewallRule + '"');
    // Only the service had the key, so a later Floofy must not think it is still there.
    DeleteIniEntry('General', 'slaveBulkKey', Settings + '\settings.ini');
  end;
  if (CurUninstallStep = usPostUninstall) and DirExists(Settings)
    and (SuppressibleMsgBox('Delete Floofy''s settings as well? Your PCs, keys and sync pairs are in there. Files you received stay in any case.',
                            mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES) then
  begin
    DelTree(Settings, True, True, True);
    DelTree(ExpandConstant('{localappdata}\floofy'), True, True, True);
  end;
end;
