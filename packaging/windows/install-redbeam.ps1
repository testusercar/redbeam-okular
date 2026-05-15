param(
    [Parameter(Mandatory=$true)]
    [string]$ZipPath,
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA 'Programs\RedbeamOkular'),
    [switch]$NoShortcut
)

$ErrorActionPreference = 'Stop'

if (!(Test-Path $ZipPath)) { throw "ZIP not found: $ZipPath" }
if (Test-Path $InstallDir) { Remove-Item -Recurse -Force $InstallDir }
New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
Expand-Archive -Path $ZipPath -DestinationPath $InstallDir -Force

$launcher = Join-Path $InstallDir 'Redbeam Okular.cmd'
if (!(Test-Path $launcher)) { throw "Launcher missing after install: $launcher" }

if (!$NoShortcut) {
    $desktop = [Environment]::GetFolderPath('Desktop')
    $shortcutPath = Join-Path $desktop 'Redbeam Okular.lnk'
    $shell = New-Object -ComObject WScript.Shell
    $shortcut = $shell.CreateShortcut($shortcutPath)
    $shortcut.TargetPath = $launcher
    $shortcut.WorkingDirectory = $InstallDir
    $shortcut.Save()
}

Write-Host "Installed Redbeam Okular to $InstallDir"
