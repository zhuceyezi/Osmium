#ifndef Payload
  #error "Run scripts/new-windows-game-installer.ps1 to stage a clean Game package."
#endif
#define GameName "Osmium Game"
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
DefaultDirName={localappdata}\Programs\{#GameName}
PrivilegesRequired=lowest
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
OutputBaseFilename=Osmium-Game-Windows-x64-Setup
Compression=lzma2/normal
SolidCompression=yes
ShowLanguageDialog=no
LanguageDetectionMethod=uilanguage

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "chs"; MessagesFile: "ChineseSimplified.isl"

[CustomMessages]
en.UnrelatedInstall=This folder contains another Osmium installation. Choose a new folder for Osmium Game.
chs.UnrelatedInstall=这个目录已有其他版本的 Osmium，请为 Osmium Game 选择独立目录。
en.GameRunning=Exit Osmium Game from the system tray before continuing. You can keep the original Osmium running.
chs.GameRunning=请从系统托盘退出 Osmium Game 后再继续。原版 Osmium 可以保持运行。
en.InstallWebView=Installing Microsoft Edge WebView2 Runtime…
chs.InstallWebView=正在安装 Microsoft Edge WebView2 运行时…
en.WebViewMissing=WebView2 could not be installed. Install Microsoft Edge WebView2 Runtime to use web sign-in and remote terminals.
chs.WebViewMissing=WebView2 安装未完成。如需使用网页登录或远程终端，请安装 Microsoft Edge WebView2 运行时。

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
; portable.dat keeps the Game profile, instance and service behavior independent.
Source: "{#Payload}\*"; DestDir: "{app}"; Excludes: "OsmiumData\*,*.log,*.pdb,*.dmp"; Flags: ignoreversion recursesubdirs
Source: "{#WebViewSetup}"; DestDir: "{tmp}"; DestName: "MicrosoftEdgeWebView2Setup.exe"; Flags: deleteafterinstall; Check: NeedsWebView

[Icons]
Name: "{userprograms}\{#GameName}"; Filename: "{app}\{#GameExe}"; WorkingDir: "{app}"; Check: not WizardNoIcons
Name: "{userdesktop}\{#GameName}"; Filename: "{app}\{#GameExe}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{tmp}\MicrosoftEdgeWebView2Setup.exe"; Parameters: "/silent /install"; StatusMsg: "{cm:InstallWebView}"; Flags: runhidden waituntilterminated; Check: NeedsWebView; AfterInstall: CheckWebView
Filename: "{app}\{#GameExe}"; WorkingDir: "{app}"; Description: "{cm:LaunchProgram,{#GameName}}"; Flags: nowait postinstall skipifsilent

[Code]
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
begin
  Result := '';
  if FileExists(ExpandConstant('{app}\{#GameExe}')) and
     not FileExists(ExpandConstant('{app}\portable.dat')) then
    Result := CustomMessage('UnrelatedInstall')
  else if GameInUse then
    Result := CustomMessage('GameRunning');
end;

function InitializeUninstall: Boolean;
begin
  Result := not GameInUse;
  if not Result then
    SuppressibleMsgBox(CustomMessage('GameRunning'), mbError, MB_OK, IDOK);
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  RunKey, Command: String;
begin
  if CurUninstallStep <> usUninstall then Exit;
  RunKey := 'Software\Microsoft\Windows\CurrentVersion\Run';
  if RegQueryStringValue(HKCU, RunKey, 'OsmiumGamePortable', Command) and
     (CompareText(Command, ExpandConstant('"{app}\{#GameExe}" --startup')) = 0) then
    RegDeleteValue(HKCU, RunKey, 'OsmiumGamePortable');
end;
