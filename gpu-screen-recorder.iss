; GPU Screen Recorder (Windows) - Inno Setup 7 Installer Script
;
; Elevation & Startup Design:
; - Requests administrator privileges on startup via UAC.
; - If administrator privileges are granted, installs with admin rights and
;   enables the "Start GPU Screen Recorder with Windows" option, which creates
;   an elevated Task Scheduler logon task (UTF-16 XML, RunLevel=HighestAvailable,
;   InteractiveToken, no 72h timeout, allowed on battery, Normal priority,
;   restart on failure) so elevated games and apps can be recorded at all times.
; - If administrator privileges are declined, continues installing per-user
;   with the "Start GPU Screen Recorder with Windows" option unchecked, grayed
;   out, labeled "(administrator)", and explained via tooltip.

#define MyAppName "GPU Screen Recorder"
#define MyAppVersion "6.2.3b"
#define MyAppPublisher "GPU Screen Recorder"
#define MyAppURL "https://git.dec05eba.com/gpu-screen-recorder/about/"
#define MyAppExeName "gsr-ui.exe"
#define MyAppIconName "gpu-screen-recorder.ico"
#define MyTaskName "GPU Screen Recorder"
#define BuildBinDir "build\bin"

[Setup]
AppId={{8F3D2C1A-9B4E-4D7A-A6C2-5E1F8B3D9A04}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=commandline
OutputDir=dist
OutputBaseFilename=GPUScreenRecorder-{#MyAppVersion}-Setup
SetupIconFile={#MyAppIconName}
WizardSmallImageFile={#BuildBinDir}\images\gpu_screen_recorder_logo.png
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
CloseApplicationsFilter=*.exe,*.dll
RestartApplications=no
UninstallDisplayIcon={app}\{#MyAppIconName}
UninstallDisplayName={#MyAppName}
MinVersion=10.0.17763

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "startup"; Description: "Start {#MyAppName} with Windows (elevated Task Scheduler task so elevated games and apps can be recorded at all times)"; GroupDescription: "Windows Startup:"

[Files]
; Application icon
Source: "{#MyAppIconName}"; DestDir: "{app}"; Flags: ignoreversion

; Executables (10)
Source: "{#BuildBinDir}\gpu-screen-recorder.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-cli.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-ui.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-ui-cli.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-game-tracker.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-notify.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-video-editor.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-video-metadata.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-video-player.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\gsr-video-thumbnailer.exe"; DestDir: "{app}"; Flags: ignoreversion

; FFmpeg 9.0 DLLs (6)
Source: "{#BuildBinDir}\avcodec-63.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\avfilter-12.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\avformat-63.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\avutil-61.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\swresample-7.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#BuildBinDir}\swscale-10.dll"; DestDir: "{app}"; Flags: ignoreversion

; Resource directories (4)
Source: "{#BuildBinDir}\images\*"; DestDir: "{app}\images"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildBinDir}\shaders\*"; DestDir: "{app}\shaders"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildBinDir}\translations\*"; DestDir: "{app}\translations"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#BuildBinDir}\gsr-notify\*"; DestDir: "{app}\gsr-notify"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#MyAppIconName}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#MyAppIconName}"; Tasks: desktopicon

[Run]
; If the elevated Task Scheduler task was created, launch via Task Scheduler so it runs with the exact configured elevated token
Filename: "{sys}\schtasks.exe"; Parameters: "/Run /TN ""{#MyTaskName}"""; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent runhidden; Check: ShouldLaunchViaTaskScheduler
; Otherwise launch normally in the user session
Filename: "{app}\{#MyAppExeName}"; Parameters: "launch-hide-announce"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent; Check: not ShouldLaunchViaTaskScheduler

[UninstallRun]
Filename: "{sys}\taskkill.exe"; Parameters: "/IM gsr-ui.exe /T /F"; Flags: runhidden; RunOnceId: "KillGsrUi"
Filename: "{sys}\taskkill.exe"; Parameters: "/IM gpu-screen-recorder.exe /T /F"; Flags: runhidden; RunOnceId: "KillGsrCore"
Filename: "{sys}\taskkill.exe"; Parameters: "/IM gsr-game-tracker.exe /T /F"; Flags: runhidden; RunOnceId: "KillGsrTracker"
Filename: "{sys}\schtasks.exe"; Parameters: "/Delete /TN ""{#MyTaskName}"" /F"; Flags: runhidden; RunOnceId: "DeleteStartupTask"

[Code]
function SetForegroundWindow(hWnd: HWND): BOOL;
  external 'SetForegroundWindow@user32.dll stdcall';

function ShellExecuteW(hwnd: HWND; lpOperation, lpFile, lpParameters, lpDirectory: String; nShowCmd: Integer): THandle;
  external 'ShellExecuteW@shell32.dll stdcall';

var
  StartupTaskCreated: Boolean;
  DeclinedElevation: Boolean;

function XmlEscape(const S: String): String;
begin
  Result := S;
  StringChangeEx(Result, '&', '&amp;', True);
  StringChangeEx(Result, '<', '&lt;', True);
  StringChangeEx(Result, '>', '&gt;', True);
  StringChangeEx(Result, '"', '&quot;', True);
  StringChangeEx(Result, '''', '&apos;', True);
end;

function SaveStringToUTF16LEFile(const FileName, S: String): Boolean;
var
  Bytes: AnsiString;
  I, Len, Code: Integer;
begin
  Len := Length(S);
  SetLength(Bytes, 2 + Len * 2);
  Bytes[1] := Chr($FF);
  Bytes[2] := Chr($FE);
  for I := 1 to Len do
  begin
    Code := Ord(S[I]);
    Bytes[2 + (I - 1) * 2 + 1] := Chr(Code and $FF);
    Bytes[2 + (I - 1) * 2 + 2] := Chr((Code shr 8) and $FF);
  end;
  Result := SaveStringToFile(FileName, Bytes, False);
end;

function GetCurrentDomainUser(): String;
var
  Domain, User: String;
begin
  Domain := GetEnv('USERDOMAIN');
  User := GetUserNameString();
  if (Domain <> '') and (User <> '') then
    Result := Domain + '\' + User
  else
    Result := User;
end;

function GetTargetUser(): String;
begin
  Result := ExpandConstant('{param:TARGETUSER|}');
  if Result = '' then
    Result := GetCurrentDomainUser();
end;

function HasCmdLineSwitch(const SwitchName: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
  begin
    if CompareText(ParamStr(I), SwitchName) = 0 then
    begin
      Result := True;
      Exit;
    end;
  end;
end;

function InitializeSetup(): Boolean;
var
  Params, TargetUser, ExePath, WorkDir: String;
  ExecResult: THandle;
begin
  Result := True;
  StartupTaskCreated := False;
  DeclinedElevation := False;

  { Prompt for administrator permissions on startup unless already elevated or explicitly run non-elevated/silently }
  if (not IsAdmin) and (not WizardSilent) and
     (not HasCmdLineSwitch('/CURRENTUSER')) and (not HasCmdLineSwitch('/NOELEVATE')) then
  begin
    ExePath := ExpandConstant('{srcexe}');
    WorkDir := ExtractFileDir(ExePath);
    TargetUser := GetCurrentDomainUser();
    Params := '/ALLUSERS';
    if TargetUser <> '' then
      Params := Params + ' /TARGETUSER="' + TargetUser + '"';

    Log('Requesting elevation via ShellExecuteW(runas): ' + ExePath + ' ' + Params);
    ExecResult := ShellExecuteW(0, 'runas', ExePath, Params, WorkDir, SW_SHOWNORMAL);
    if ExecResult > 32 then
    begin
      { Elevated instance launched; close this non-elevated instance before showing any UI }
      Log('Elevated instance launched (ShellExecuteW=' + IntToStr(ExecResult) + '); exiting non-elevated instance.');
      Result := False;
      Exit;
    end;
    { User declined UAC (or elevation failed): continue non-elevated with the startup task grayed out }
    Log('Elevation declined or failed (ShellExecuteW=' + IntToStr(ExecResult) + '); continuing non-elevated.');
    DeclinedElevation := True;
  end;
end;

procedure ConfigureStartupTaskUI();
var
  I: Integer;
begin
  if IsAdmin then
    Exit;

  for I := 0 to WizardForm.TasksList.Items.Count - 1 do
  begin
    if Pos('Start {#MyAppName} with Windows', WizardForm.TasksList.ItemCaption[I]) > 0 then
    begin
      WizardForm.TasksList.Checked[I] := False;
      WizardForm.TasksList.ItemEnabled[I] := False;
      WizardForm.TasksList.ItemCaption[I] := 'Start {#MyAppName} with Windows (administrator)';
      WizardForm.TasksList.Hint := 'Start {#MyAppName} with Windows requires administrator permissions.';
      WizardForm.TasksList.ShowHint := True;
      Break;
    end;
  end;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if (CurPageID = wpWelcome) and DeclinedElevation then
    SetForegroundWindow(WizardForm.Handle);
  if CurPageID = wpSelectTasks then
    ConfigureStartupTaskUI();
end;

function ShouldLaunchViaTaskScheduler(): Boolean;
begin
  Result := StartupTaskCreated;
end;

procedure StopRunningProcesses();
var
  ResultCode: Integer;
begin
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM gsr-ui.exe /T /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM gpu-screen-recorder.exe /T /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM gsr-game-tracker.exe /T /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopRunningProcesses();
  Result := '';
end;

function CreateElevatedStartupTask(): Boolean;
var
  XmlPath, XmlContent, AppDir, ExePath, UserId: String;
  ResultCode: Integer;
begin
  Result := False;
  AppDir := ExpandConstant('{app}');
  ExePath := AppDir + '\{#MyAppExeName}';
  UserId := GetTargetUser();

  XmlContent :=
    '<?xml version="1.0" encoding="UTF-16"?>' + #13#10 +
    '<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">' + #13#10 +
    '  <RegistrationInfo>' + #13#10 +
    '    <Description>Starts GPU Screen Recorder UI at user logon with elevated privileges so elevated games and applications can be recorded at all times.</Description>' + #13#10 +
    '  </RegistrationInfo>' + #13#10 +
    '  <Triggers>' + #13#10 +
    '    <LogonTrigger>' + #13#10 +
    '      <Enabled>true</Enabled>' + #13#10;
  if UserId <> '' then
    XmlContent := XmlContent +
      '      <UserId>' + XmlEscape(UserId) + '</UserId>' + #13#10;
  XmlContent := XmlContent +
    '    </LogonTrigger>' + #13#10 +
    '  </Triggers>' + #13#10 +
    '  <Principals>' + #13#10 +
    '    <Principal id="Author">' + #13#10;
  if UserId <> '' then
    XmlContent := XmlContent +
      '      <UserId>' + XmlEscape(UserId) + '</UserId>' + #13#10;
  XmlContent := XmlContent +
    '      <LogonType>InteractiveToken</LogonType>' + #13#10 +
    '      <RunLevel>HighestAvailable</RunLevel>' + #13#10 +
    '    </Principal>' + #13#10 +
    '  </Principals>' + #13#10 +
    '  <Settings>' + #13#10 +
    '    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>' + #13#10 +
    '    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>' + #13#10 +
    '    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>' + #13#10 +
    '    <AllowHardTerminate>false</AllowHardTerminate>' + #13#10 +
    '    <StartWhenAvailable>true</StartWhenAvailable>' + #13#10 +
    '    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>' + #13#10 +
    '    <IdleSettings>' + #13#10 +
    '      <StopOnIdleEnd>false</StopOnIdleEnd>' + #13#10 +
    '      <RestartOnIdle>false</RestartOnIdle>' + #13#10 +
    '    </IdleSettings>' + #13#10 +
    '    <AllowStartOnDemand>true</AllowStartOnDemand>' + #13#10 +
    '    <Enabled>true</Enabled>' + #13#10 +
    '    <Hidden>false</Hidden>' + #13#10 +
    '    <RunOnlyIfIdle>false</RunOnlyIfIdle>' + #13#10 +
    '    <WakeToRun>false</WakeToRun>' + #13#10 +
    '    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>' + #13#10 +
    '    <Priority>5</Priority>' + #13#10 +
    '    <RestartOnFailure>' + #13#10 +
    '      <Interval>PT1M</Interval>' + #13#10 +
    '      <Count>3</Count>' + #13#10 +
    '    </RestartOnFailure>' + #13#10 +
    '  </Settings>' + #13#10 +
    '  <Actions Context="Author">' + #13#10 +
    '    <Exec>' + #13#10 +
    '      <Command>' + XmlEscape(ExePath) + '</Command>' + #13#10 +
    '      <Arguments>launch-daemon</Arguments>' + #13#10 +
    '      <WorkingDirectory>' + XmlEscape(AppDir) + '</WorkingDirectory>' + #13#10 +
    '    </Exec>' + #13#10 +
    '  </Actions>' + #13#10 +
    '</Task>';

  XmlPath := ExpandConstant('{tmp}\gsr-startup-task.xml');
  if SaveStringToUTF16LEFile(XmlPath, XmlContent) then
  begin
    if Exec(ExpandConstant('{sys}\schtasks.exe'),
            '/Create /TN "{#MyTaskName}" /XML "' + XmlPath + '" /F',
            '', SW_HIDE, ewWaitUntilTerminated, ResultCode) and (ResultCode = 0) then
    begin
      Result := True;
    end;
    DeleteFile(XmlPath);
  end;
end;

procedure RemoveLegacyRegistryAutostart();
begin
  RegDeleteValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Run', 'GPUScreenRecorderUI');
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  ResultCode: Integer;
begin
  if CurStep = ssPostInstall then
  begin
    if IsAdmin and WizardIsTaskSelected('startup') then
    begin
      { Remove any legacy HKCU\Run entry so gsr-ui.exe is not launched twice }
      RemoveLegacyRegistryAutostart();
      StartupTaskCreated := CreateElevatedStartupTask();
      if not StartupTaskCreated then
      begin
        MsgBox(
          'GPU Screen Recorder was installed, but creating the Windows Task Scheduler startup task failed.' + #13#10 +
          'You can re-run the installer as Administrator to create it.',
          mbError, MB_OK);
      end;
    end
    else if IsAdmin then
    begin
      { If upgrading with startup unchecked, clean up any previously registered task }
      Exec(ExpandConstant('{sys}\schtasks.exe'), '/Delete /TN "{#MyTaskName}" /F', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
    end;
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usPostUninstall then
  begin
    RemoveLegacyRegistryAutostart();
  end;
end;
