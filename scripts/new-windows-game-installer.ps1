[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $ArchivePath,
    [string] $OutputPath,
    [string] $IsccPath = $env:OSMIUM_ISCC,
    [string] $VcRuntimePath = $env:OSMIUM_VCRUNTIME_X64,
    [string] $WebView2Bootstrapper = $env:OSMIUM_WEBVIEW2_SETUP
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = (Get-Item -LiteralPath $ArchivePath).FullName
if (!$OutputPath) {
    $fileName = [IO.Path]::GetFileNameWithoutExtension($archive) + '-Setup.exe'
    $OutputPath = Join-Path ([IO.Path]::GetDirectoryName($archive)) $fileName
}
$outputFile = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputPath)
if ([IO.Path]::GetExtension($outputFile) -ne '.exe' -or (Test-Path -LiteralPath $outputFile)) {
    throw "Choose a new .exe output path: $outputFile"
}

if (!$IsccPath) {
    $IsccPath = (Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source
    if (!$IsccPath) {
        $IsccPath = @(
            "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
            "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe"
            "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
        ) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
    }
}
if (!$IsccPath) {
    throw 'Install Inno Setup 6.7 or set OSMIUM_ISCC to ISCC.exe.'
}
$IsccPath = (Resolve-Path -LiteralPath $IsccPath).Path

if (!$VcRuntimePath) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $VcRuntimePath = & $vswhere -latest -products '*' -find 'VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT\vcruntime140.dll' |
            Sort-Object -Descending | Select-Object -First 1
    }
}
if (!$VcRuntimePath) {
    throw 'Set OSMIUM_VCRUNTIME_X64 to the x64 vcruntime140.dll in the Visual C++ Redistributable.'
}

function Assert-MicrosoftFile([string] $Path) {
    $signature = Get-AuthenticodeSignature -LiteralPath $Path
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch '(^|, )O=Microsoft Corporation(,|$)') {
        throw "Expected a valid Microsoft signature on $Path"
    }
}

function Assert-X64Image([string] $Path) {
    $reader = [IO.BinaryReader]::new([IO.File]::OpenRead($Path))
    try {
        $reader.BaseStream.Position = 0x3c
        $reader.BaseStream.Position = $reader.ReadUInt32()
        if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne 0x8664) {
            throw "Expected a Windows x64 executable: $Path"
        }
    }
    finally {
        $reader.Dispose()
    }
}

$tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')
$stage = Join-Path $tempRoot ("OsmiumGame-" + [Guid]::NewGuid().ToString('N'))
$payload = Join-Path $stage 'payload'
[void][IO.Directory]::CreateDirectory($stage)
try {
    [IO.Compression.ZipFile]::ExtractToDirectory($archive, $payload)
    foreach ($file in 'portable.dat', 'Osmium.exe', 'Osmium.dll', 'Osmium.Core.dll', 'OsmiumEngine.dll',
            'osmium_h3.dll', 'Osmium.pri', 'coreclr.dll', 'Microsoft.WindowsAppRuntime.dll', 'WebView2Loader.dll',
            'drivers\usbip2_ude\usbip2_ude.inf', 'drivers\usbip2_ude\usbip2_ude.sys', 'drivers\usbip2_ude\usbip2_ude.cat',
            'drivers\osmium_vdd\OsmiumVdd.inf', 'drivers\osmium_vdd\OsmiumVdd.dll', 'drivers\osmium_vdd\osmiumvdd.cat',
            'HIDMaestro.Core.dll', 'SDL3.dll', 'avcodec-62.dll', 'avutil-60.dll', 'swscale-9.dll', 'swresample-6.dll') {
        if (!(Test-Path -LiteralPath (Join-Path $payload $file) -PathType Leaf)) {
            throw "Incomplete Game ZIP. Missing $file"
        }
    }
    if (Test-Path -LiteralPath "$payload\OsmiumData") {
        throw 'Use a fresh Game ZIP without device data.'
    }
    Copy-Item -LiteralPath "$PSScriptRoot\..\README-Game.md" -Destination "$payload\README-Game.md" -Force
    [IO.File]::WriteAllText("$payload\aleafy.dat", 'Aleafy')
    Assert-X64Image "$payload\Osmium.exe"
    Assert-X64Image "$payload\OsmiumEngine.dll"
    Assert-MicrosoftFile $VcRuntimePath
    Assert-X64Image (Resolve-Path -LiteralPath $VcRuntimePath).Path
    if ((Get-Item -LiteralPath $VcRuntimePath).VersionInfo.OriginalFilename -ne 'vcruntime140.dll') {
        throw 'Expected the x64 vcruntime140.dll runtime.'
    }
    Copy-Item -LiteralPath $VcRuntimePath -Destination "$payload\vcruntime140.dll" -Force
    if (!$WebView2Bootstrapper) {
        $WebView2Bootstrapper = Join-Path $stage 'MicrosoftEdgeWebview2Setup.exe'
        Invoke-WebRequest -Uri 'https://go.microsoft.com/fwlink/p/?LinkId=2124703' -UseBasicParsing -OutFile $WebView2Bootstrapper
    }
    $WebView2Bootstrapper = (Resolve-Path -LiteralPath $WebView2Bootstrapper).Path
    Assert-MicrosoftFile $WebView2Bootstrapper
    if ((Get-Item -LiteralPath $WebView2Bootstrapper).VersionInfo.OriginalFilename -ne 'MicrosoftEdgeUpdateSetup.exe') {
        throw 'Expected the Microsoft Edge WebView2 Evergreen bootstrapper.'
    }

    $script = Join-Path $PSScriptRoot '..\Osmium.Installer\game.iss'
    & $IsccPath /Q "/DPayload=$payload" "/DWebViewSetup=$WebView2Bootstrapper" "/O$stage" /FSetupGame $script
    if ($LASTEXITCODE -ne 0) {
        throw "Inno Setup failed (exit code $LASTEXITCODE)."
    }
    [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($outputFile))
    [IO.File]::Copy("$stage\SetupGame.exe", $outputFile, $false)
    Get-Item -LiteralPath $outputFile
}
finally {
    $resolved = (Get-Item -LiteralPath $stage -Force).FullName
    if ($resolved -eq $stage -and [IO.Path]::GetDirectoryName($resolved) -eq $tempRoot) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
