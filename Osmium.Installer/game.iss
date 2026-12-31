#ifndef Payload
  #error "Run scripts/new-windows-game-installer.ps1 to stage a clean Game package."
#endif
#define GameName "Osmium Aleafy"
#define GameVersion GetFileVersion(Payload + "\Osmium.exe")
#define GameExe "Osmium.exe"

[Setup]
AppId={{DFDA1BEB-AC67-4BBE-A053-9D53ED7E2A48}
AppName={#GameName}
AppVersion={#GameVersion}
AppPublisher={#GameName}
AppPublisherURL=https://github.com/zhuceyezi/Osmium
VersionInfoVersion={#GameVersion}
VersionInfoDescription={#GameName} Setup
DefaultDirName={autopf}\{#GameName}
PrivilegesRequired=admin
UsePreviousAppDir=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
DisableDirPage=yes
DisableProgramGroupPage=yes
AllowNoIcons=yes
WizardStyle=modern
SetupIconFile=..\assets\osmium.ico
UninstallDisplayIcon={app}\{#GameExe}
UninstallDisplayName={#GameName}
CloseApplications=no
RestartApplications=no
OutputDir=installer
OutputBaseFilename=Osmium-Aleafy-Windows-x64-Setup
Compression=lzma2/normal
; Keep unchanged payload files byte-identical across releases for differential updates.
SolidCompression=no
ShowLanguageDialog=no
LanguageDetectionMethod=uilanguage

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "chs"; MessagesFile: "ChineseSimplified.isl"

[CustomMessages]
en.UnrelatedInstall=This folder contains another Osmium installation. Choose a new folder for Osmium Aleafy.
chs.UnrelatedInstall=这个目录已有其他版本的 Osmium，请为 Osmium Aleafy 选择独立目录。
en.GameRunning=Exit Osmium Aleafy from the system tray before continuing. You can keep the original Osmium running.
chs.GameRunning=请从系统托盘退出 Osmium Aleafy 后再继续。原版 Osmium 可以保持运行。
en.InstallWebView=Installing Microsoft Edge WebView2 Runtime…
chs.InstallWebView=正在安装 Microsoft Edge WebView2 运行时…
en.WebViewMissing=WebView2 could not be installed. Install Microsoft Edge WebView2 Runtime to use web sign-in and remote terminals.
chs.WebViewMissing=WebView2 安装未完成。如需使用网页登录或远程终端，请安装 Microsoft Edge WebView2 运行时。

chs.DriverTask=安装虚拟 USB、虚拟显示器和 HIDMaestro 手柄驱动
en.DriverTask=Install virtual USB, virtual display and HIDMaestro gamepad drivers
chs.ForeignService=另一版本的 Osmium 正在管理系统服务。本次保留该服务。要使用 Aleafy 开机受控，请先卸载原版，再重新运行本安装程序。
en.ForeignService=Another edition owns OsmiumSvc. To enable unattended access with Aleafy, uninstall the other edition and run this installer again.
chs.ComponentFailed=组件安装未完成，请重新运行安装程序或在设置中修复。
en.ComponentFailed=A component could not be installed. Rerun Setup or repair it in Settings.
chs.AutoStart=登录后启动 Osmium Aleafy
en.AutoStart=Start Osmium Aleafy at sign-in

chs.DataFailed=无法设置用户数据目录权限。请重新运行安装程序。
en.DataFailed=Could not set permissions on the data directory. Run Setup again.

[Tasks]
Name: "installdrivers"; Description: "{cm:DriverTask}"
Name: "autostart"; Description: "{cm:AutoStart}"; Flags: unchecked
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Dirs]
Name: "{app}\OsmiumData"; Flags: uninsneveruninstall

[Files]
Source: "{srcexe}"; DestDir: "{app}"; DestName: "update-base.bin"; Flags: external ignoreversion skipifsourcedoesntexist
Source: "{#Payload}\*"; DestDir: "{app}"; Excludes: "portable.dat,OsmiumData\*,*.log,*.pdb,*.dmp"; Flags: ignoreversion recursesubdirs
Source: "{#WebViewSetup}"; DestDir: "{tmp}"; DestName: "MicrosoftEdgeWebView2Setup.exe"; Flags: deleteafterinstall; Check: NeedsWebView

[Icons]
Name: "{autoprograms}\{#GameName}"; Filename: "{app}\{#GameExe}"; WorkingDir: "{app}"; Check: not WizardNoIcons
Name: "{autodesktop}\{#GameName}"; Filename: "{app}\{#GameExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "OsmiumGamePortable"; ValueData: """{app}\{#GameExe}"" --startup"; Tasks: autostart

[Run]
Filename: "{tmp}\MicrosoftEdgeWebView2Setup.exe"; Parameters: "/silent /install"; StatusMsg: "{cm:InstallWebView}"; Flags: runhidden waituntilterminated; Check: NeedsWebView; AfterInstall: CheckWebView
Filename: "{app}\{#GameExe}"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,{#GameName}}"; Flags: nowait postinstall skipifsilent runasoriginaluser
Filename: "{app}\{#GameExe}"; WorkingDir: "{app}"; Flags: nowait skipifnotsilent runasoriginaluser; Check: IsRemoteUpdate

[UninstallRun]
Filename: "{app}\{#GameExe}"; Parameters: "--restore-wol"; Flags: runhidden waituntilterminated skipifdoesntexist; Check: OwnsService; RunOnceId: "AleafyWol"
Filename: "{app}\{#GameExe}"; Parameters: "--disable-boot-service"; Flags: runhidden waituntilterminated skipifdoesntexist; Check: OwnsService; RunOnceId: "AleafyBoot"
Filename: "{app}\{#GameExe}"; Parameters: "--uninstall-service"; Flags: runhidden waituntilterminated skipifdoesntexist; Check: OwnsService; RunOnceId: "AleafyService"

[Code]
type
  TOsmiumServiceStatus = record
    ServiceType: Cardinal;
    CurrentState: Cardinal;
    Accepted: Cardinal;
    ExitCode: Cardinal;
    ServiceExitCode: Cardinal;
    CheckPoint: Cardinal;
    WaitHint: Cardinal;
  end;

var
  RestartAfterCancel: Boolean;

function OpenSetupManager(Machine, Database: THandle; Access: Cardinal): THandle;
  external 'OpenSCManagerW@advapi32.dll stdcall';
function OpenSetupService(Manager: THandle; Name: String; Access: Cardinal): THandle;
  external 'OpenServiceW@advapi32.dll stdcall';
function ReadSetupService(Service: THandle; var Status: TOsmiumServiceStatus): Boolean;
  external 'QueryServiceStatus@advapi32.dll stdcall';
function StopSetupService(Service: THandle; Control: Cardinal; var Status: TOsmiumServiceStatus): Boolean;
  external 'ControlService@advapi32.dll stdcall';
function CloseSetupService(Service: THandle): Boolean;
  external 'CloseServiceHandle@advapi32.dll stdcall';

function StopOsmiumForInstall: Boolean;
var
  Manager, Service: THandle;
  Status: TOsmiumServiceStatus;
  Attempt: Integer;
  Requested: Boolean;
begin
  Result := False;
  Manager := OpenSetupManager(0, 0, 1);
  if Manager = 0 then Exit;
  try
    Service := OpenSetupService(Manager, 'OsmiumSvc', $24);
    if Service = 0 then
    begin
      Result := DLLGetLastError = 1060;
      Exit;
    end;
    try
      Requested := False;
      for Attempt := 1 to 150 do
      begin
        if not ReadSetupService(Service, Status) then Exit;
        if Status.CurrentState = 1 then
        begin
          Result := True;
          Exit;
        end;
        if not Requested and ((Status.CurrentState = 4) or (Status.CurrentState = 7)) then
          Requested := StopSetupService(Service, 1, Status);
        Sleep(100);
      end;
    finally
      CloseSetupService(Service);
    end;
  finally
    CloseSetupService(Manager);
  end;
end;


function OwnsService: Boolean;
var
  Command: String;
begin
  Result := RegQueryStringValue(HKLM64, 'SYSTEM\CurrentControlSet\Services\OsmiumSvc',
    'ImagePath', Command) and
    (CompareText(Trim(Command), ExpandConstant('"{app}\{#GameExe}" --service')) = 0);
end;

function ForeignService: Boolean;
begin
  Result := RegKeyExists(HKLM64, 'SYSTEM\CurrentControlSet\Services\OsmiumSvc') and not OwnsService;
end;

procedure InstallComponent(Argument: String);
var
  Code: Integer;
begin
  if not Exec(ExpandConstant('{app}\{#GameExe}'), Argument, ExpandConstant('{app}'),
              SW_HIDE, ewWaitUntilTerminated, Code) or ((Code <> 0) and (Code <> 3010)) then
    SuppressibleMsgBox(CustomMessage('ComponentFailed') + #13#10 + Argument +
      ' (' + IntToStr(Code) + ')', mbError, MB_OK, IDOK);
end;

procedure PrepareDataDirectory;
var
  Code: Integer;
  Arguments: String;
begin
  { Users may create a profile, but only its creator, administrators and SYSTEM
    can access its contents. Never grant write access to executables. }
  Arguments := ExpandConstant('"{app}\OsmiumData" /inheritance:r /grant:r ' +
    '"*S-1-5-18:(OI)(CI)F" "*S-1-5-32-544:(OI)(CI)F" ' +
    '"*S-1-5-32-545:(AD,X,RA,REA,RC,S)" "*S-1-3-0:(OI)(CI)(IO)F"');
  if not Exec(ExpandConstant('{sys}\icacls.exe'), Arguments, '', SW_HIDE,
              ewWaitUntilTerminated, Code) or (Code <> 0) then
    RaiseException(CustomMessage('DataFailed'));
end;

procedure RestoreService;
var
  Code: Integer;
begin
  if RestartAfterCancel and OwnsService then
    Exec(ExpandConstant('{sys}\sc.exe'), 'start OsmiumSvc', '', SW_HIDE,
         ewWaitUntilTerminated, Code);
  RestartAfterCancel := False;
end;

procedure DeinitializeSetup;
begin
  RestoreService;
end;

procedure DeinitializeUninstall;
begin
  RestoreService;
end;

procedure MigrateStartup;
var
  Key, Previous: String;
begin
  Key := 'Software\Microsoft\Windows\CurrentVersion\Run';
  if RegQueryStringValue(HKCU, Key, 'OsmiumGamePortable', Previous) and
     (CompareText(Previous, ExpandConstant('"{localappdata}\Programs\Osmium Game\{#GameExe}" --startup')) = 0) then
    RegWriteStringValue(HKCU, Key, 'OsmiumGamePortable',
      ExpandConstant('"{app}\{#GameExe}" --startup'));
end;

procedure CurStepChanged(Step: TSetupStep);
begin
  if Step <> ssPostInstall then Exit;
  PrepareDataDirectory;
  MigrateStartup;
  if ForeignService then
    SuppressibleMsgBox(CustomMessage('ForeignService'), mbInformation, MB_OK, IDOK)
  else
    InstallComponent('--install-service');
  RestartAfterCancel := False;
  if WizardIsTaskSelected('installdrivers') then
  begin
    InstallComponent('--install-input-drivers');
    InstallComponent('--install-vdd');
  end;
end;

function HasWebView(Root: Integer): Boolean;
var
  Version: String;
begin
  Result := RegQueryStringValue(Root,
    'Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}',
    'pv', Version) and (Version <> '') and (Version <> '0.0.0.0');
end;

function NeedsWebView: Boolean;
begin
  Result := not (HasWebView(HKLM32) or HasWebView(HKCU) or HasWebView(HKLM64));
end;

procedure CheckWebView;
begin
  if NeedsWebView then
    SuppressibleMsgBox(CustomMessage('WebViewMissing'), mbInformation, MB_OK, IDOK);
end;

function IsRemoteUpdate: Boolean;
begin
  Result := ExpandConstant('{param:OSMIUMREMOTEUPDATE|0}') = '1';
end;

function GameInUse: Boolean;
var
  Exe: String;
  Stream: TFileStream;
begin
  Result := False;
  Exe := ExpandConstant('{app}\{#GameExe}');
  if not FileExists(Exe) then Exit;
  try
    Stream := TFileStream.Create(Exe, fmOpenReadWrite or fmShareDenyNone);
    Stream.Free;
  except
    Result := True;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Attempts: Integer;
begin
  Result := '';
  if CompareText(ExpandConstant('{app}'), ExpandConstant('{autopf}\{#GameName}')) <> 0 then
    Result := CustomMessage('UnrelatedInstall')
  else if FileExists(ExpandConstant('{app}\{#GameExe}')) and
     not FileExists(ExpandConstant('{app}\aleafy.dat')) then
    Result := CustomMessage('UnrelatedInstall')
  else
  begin
    RestartAfterCancel := OwnsService;
    if RestartAfterCancel and not StopOsmiumForInstall then
    begin
      RestoreService;
      Result := CustomMessage('GameRunning');
      Exit;
    end;
    if IsRemoteUpdate then
      for Attempts := 1 to 100 do
      begin
        if not GameInUse then Break;
        Sleep(100);
      end;
    if GameInUse then
    begin
      RestoreService;
      Result := CustomMessage('GameRunning');
    end;
  end;
end;

function InitializeUninstall: Boolean;
begin
  RestartAfterCancel := OwnsService;
  Result := not RestartAfterCancel or StopOsmiumForInstall;
  if Result then Result := not GameInUse;
  if not Result then
    SuppressibleMsgBox(CustomMessage('GameRunning'), mbError, MB_OK, IDOK);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  RunKey, Command: String;
begin
  if CurUninstallStep <> usUninstall then Exit;
  RestartAfterCancel := False;
  RunKey := 'Software\Microsoft\Windows\CurrentVersion\Run';
  if RegQueryStringValue(HKCU, RunKey, 'OsmiumGamePortable', Command) and
     (CompareText(Command, ExpandConstant('"{app}\{#GameExe}" --startup')) = 0) then
    RegDeleteValue(HKCU, RunKey, 'OsmiumGamePortable');
end;
