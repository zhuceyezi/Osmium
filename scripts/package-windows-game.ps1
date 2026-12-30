param(
    [Parameter(Mandatory)] [string] $OutputPath,
    [string] $AppDirectory = "$PSScriptRoot/../src/Osmium.App/bin/x64/Release/net10.0-windows10.0.26100.0/win-x64",
    [switch] $ZipOnly
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = (Resolve-Path -LiteralPath "$PSScriptRoot/..").Path
$app = (Resolve-Path -LiteralPath $AppDirectory).Path.TrimEnd('\', '/')
$destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputPath)
if ($destination.StartsWith("$app\", [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Choose an output location outside the application directory.'
}
if ([IO.Path]::GetExtension($destination) -ne '.zip') {
    throw 'The output path must end in .zip. The installer will be saved alongside it.'
}
foreach ($file in 'Osmium.exe','Osmium.dll','Osmium.Core.dll','OsmiumEngine.dll','osmium_h3.dll',
        'SDL3.dll','avcodec-62.dll','avutil-60.dll','swscale-9.dll','swresample-6.dll','Osmium.pri') {
    if (!(Test-Path -LiteralPath (Join-Path $app $file) -PathType Leaf)) { throw "Missing $file" }
}
if (Test-Path -LiteralPath (Join-Path $app 'OsmiumData')) {
    throw 'Package a clean build directory without local user data.'
}

$archive = [IO.Compression.ZipFile]::Open($destination, [IO.Compression.ZipArchiveMode]::Create)
try {
    function Add-GamePackageFile([string] $Source, [string] $Name) {
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $Source, $Name.Replace('\', '/'))
    }
    foreach ($file in Get-ChildItem -LiteralPath $app -File -Recurse) {
        $name = $file.FullName.Substring($app.Length + 1)
        if ($file.Extension -in '.pdb', '.lib', '.exp', '.xml', '.log', '.dmp', '.pfx', '.p12', '.jks', '.keystore', '.key') { continue }
        if ($name -match '^(portable\.dat$|updater[\\/]|osmium-update.*\.json$)') { continue }
        Add-GamePackageFile $file.FullName $name
    }
    [void]$archive.CreateEntry('portable.dat')
    Add-GamePackageFile "$root/README-Game.md" 'README-Game.md'
    Add-GamePackageFile "$root/native/deps/opus/COPYING" 'licenses/Opus/COPYING'
    Add-GamePackageFile "$root/native/deps/sdl3/LICENSE.txt" 'licenses/SDL3/LICENSE.txt'
    Add-GamePackageFile "$root/native/deps/ffmpeg/LICENSE.txt" 'licenses/FFmpeg/LICENSE.txt'
    foreach ($license in Get-ChildItem -LiteralPath "$root/native/deps/ffmpeg/licenses" -File) {
        Add-GamePackageFile $license.FullName "licenses/FFmpeg/$($license.Name)"
    }
}
finally {
    $archive.Dispose()
}
Get-Item -LiteralPath $destination
if (!$ZipOnly) {
    & "$PSScriptRoot/new-windows-game-installer.ps1" -ArchivePath $destination
}
