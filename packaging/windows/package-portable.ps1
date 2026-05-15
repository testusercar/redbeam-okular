param(
    [ValidateSet('x64','arm64')]
    [string]$Architecture = 'x64',
    [string]$CraftRoot = $(if ($Architecture -eq 'arm64') { 'C:\CraftRootArm64' } else { 'C:\CraftRootX64' }),
    [string]$OutDir = (Join-Path (Get-Location) 'artifacts'),
    [string]$Version = '0.1.0-preview'
)

$ErrorActionPreference = 'Stop'

$okularExe = Join-Path $CraftRoot 'bin\okular.exe'
if (!(Test-Path $okularExe)) {
    throw "Could not find okular.exe at $okularExe. Build and qmerge Okular before packaging."
}

$packageName = "Redbeam-Okular-$Version-windows-$Architecture-portable"
$stage = Join-Path $OutDir $packageName
$zip = Join-Path $OutDir "$packageName.zip"

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path $stage, $OutDir | Out-Null

$runtimeDirs = @('bin','lib','libexec','plugins','qml','share','translations','etc','metatypes')
foreach ($dir in $runtimeDirs) {
    $src = Join-Path $CraftRoot $dir
    if (Test-Path $src) {
        Copy-Item -Path $src -Destination (Join-Path $stage $dir) -Recurse -Force
    }
}

Copy-Item -Path (Join-Path $PSScriptRoot 'Redbeam-Okular.cmd') -Destination (Join-Path $stage 'Redbeam Okular.cmd') -Force

@"
Redbeam Okular $Version ($Architecture)

Run: Redbeam Okular.cmd

This is a portable preview package. It is not official KDE Okular.
License texts are included from the source repository under LICENSES/.
"@ | Set-Content -Path (Join-Path $stage 'README.txt') -Encoding UTF8

if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -Force
$hash = Get-FileHash -Algorithm SHA256 -Path $zip
"$($hash.Hash)  $(Split-Path $zip -Leaf)" | Set-Content -Path "$zip.sha256" -Encoding ASCII

Write-Host "Created $zip"
Write-Host "Created $zip.sha256"
