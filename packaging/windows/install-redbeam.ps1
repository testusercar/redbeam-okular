# SPDX-License-Identifier: GPL-2.0-or-later
<#
.SYNOPSIS
    Install a Redbeam Okular portable ZIP for the current Windows user.

.DESCRIPTION
    Expands a Redbeam Okular portable ZIP into a per-user install directory and
    optionally creates a Desktop shortcut. Existing application files in the
    install directory are replaced only after the ZIP has been extracted to a
    temporary directory successfully.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Leaf })]
    [string]$ZipPath,

    [Parameter(Mandatory = $false)]
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA 'Programs\RedbeamOkular'),

    [Parameter(Mandatory = $false)]
    [switch]$NoShortcut
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Resolve-FullPath {
    param([Parameter(Mandatory = $true)][string]$Path)
    return [System.IO.Path]::GetFullPath(($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)))
}

$zipFullPath = Resolve-FullPath $ZipPath
$installFullPath = Resolve-FullPath $InstallDir
$installParent = Split-Path -Parent $installFullPath
$tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("redbeam-okular-install-$([System.Guid]::NewGuid().ToString('N'))")
$tempInstall = "$installFullPath.new-$([System.Guid]::NewGuid().ToString('N'))"
$backupInstall = "$installFullPath.backup-$([System.Guid]::NewGuid().ToString('N'))"
$installReady = $false

try {
    $checksumFullPath = "$zipFullPath.sha256"
    if (-not (Test-Path -LiteralPath $checksumFullPath -PathType Leaf)) {
        throw "Missing package checksum: $checksumFullPath"
    }
    $declaredHash = ((Get-Content -LiteralPath $checksumFullPath -Raw).Trim() -split '\s+')[0].ToUpperInvariant()
    if ($declaredHash -notmatch '^[A-F0-9]{64}$') {
        throw "Invalid package checksum file: $checksumFullPath"
    }
    $actualHash = (Get-FileHash -LiteralPath $zipFullPath -Algorithm SHA256).Hash
    if ($actualHash -ne $declaredHash) {
        throw "Package checksum mismatch. Expected $declaredHash, found $actualHash."
    }

    New-Item -ItemType Directory -Force -Path $tempRoot | Out-Null
    Expand-Archive -LiteralPath $zipFullPath -DestinationPath $tempRoot -Force

    $candidateRoots = @($tempRoot) + @(Get-ChildItem -LiteralPath $tempRoot -Directory -Recurse -Force | Select-Object -ExpandProperty FullName)
    $payloadRoot = $candidateRoots |
        Where-Object {
            (Test-Path -LiteralPath (Join-Path $_ 'redbeam-okular.cmd') -PathType Leaf) -or
            (Test-Path -LiteralPath (Join-Path $_ 'bin\okular.exe') -PathType Leaf)
        } |
        Select-Object -First 1

    if (-not $payloadRoot) {
        throw "The ZIP does not look like a Redbeam Okular package: $zipFullPath"
    }

    $runtimeManifestPath = Join-Path $payloadRoot 'RUNTIME-FILE-MANIFEST.csv'
    if (-not (Test-Path -LiteralPath $runtimeManifestPath -PathType Leaf)) {
        throw "The package is missing its runtime file manifest: $runtimeManifestPath"
    }
    $payloadRootPrefix = ([System.IO.Path]::GetFullPath($payloadRoot).TrimEnd('\') + '\')
    foreach ($entry in (Import-Csv -LiteralPath $runtimeManifestPath)) {
        $entryPath = [System.IO.Path]::GetFullPath((Join-Path $payloadRoot ($entry.Path.Replace('/', '\'))))
        if (-not $entryPath.StartsWith($payloadRootPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
            throw "Runtime manifest entry escapes the package root: $($entry.Path)"
        }
        if (-not (Test-Path -LiteralPath $entryPath -PathType Leaf)) {
            throw "Runtime manifest file is missing: $($entry.Path)"
        }
        $file = Get-Item -LiteralPath $entryPath
        if ($file.Length -ne [long]$entry.Bytes) {
            throw "Runtime manifest size mismatch: $($entry.Path)"
        }
        $entryHash = (Get-FileHash -LiteralPath $entryPath -Algorithm SHA256).Hash
        if ($entryHash -ne $entry.SHA256.ToUpperInvariant()) {
            throw "Runtime manifest hash mismatch: $($entry.Path)"
        }
    }

    New-Item -ItemType Directory -Force -Path $installParent | Out-Null
    if (Test-Path -LiteralPath $tempInstall) {
        Remove-Item -LiteralPath $tempInstall -Recurse -Force
    }
    New-Item -ItemType Directory -Force -Path $tempInstall | Out-Null

    $payloadItems = @(Get-ChildItem -LiteralPath $payloadRoot -Force)
    if ($payloadItems.Count -eq 0) {
        throw "The Redbeam Okular package is empty: $zipFullPath"
    }
    $payloadItems | Copy-Item -Destination $tempInstall -Recurse -Force

    try {
        if (Test-Path -LiteralPath $installFullPath) {
            Move-Item -LiteralPath $installFullPath -Destination $backupInstall
        }
        Move-Item -LiteralPath $tempInstall -Destination $installFullPath
        $installReady = $true
    } catch {
        if ((-not (Test-Path -LiteralPath $installFullPath)) -and (Test-Path -LiteralPath $backupInstall)) {
            Move-Item -LiteralPath $backupInstall -Destination $installFullPath
        }
        throw
    }

    if (Test-Path -LiteralPath $backupInstall) {
        Remove-Item -LiteralPath $backupInstall -Recurse -Force
    }

    $launcher = Join-Path $installFullPath 'redbeam-okular.cmd'
    if (-not (Test-Path -LiteralPath $launcher -PathType Leaf)) {
        $launcher = Join-Path $installFullPath 'bin\okular.exe'
    }

    if (-not $NoShortcut) {
        $desktop = [Environment]::GetFolderPath('DesktopDirectory')
        if (-not $desktop) {
            throw 'Could not resolve the Desktop folder for the current user.'
        }

        $shortcutPath = Join-Path $desktop 'Redbeam Okular.lnk'
        $shell = New-Object -ComObject WScript.Shell
        $shortcut = $shell.CreateShortcut($shortcutPath)
        $shortcut.TargetPath = $launcher
        $shortcut.WorkingDirectory = $installFullPath

        $iconPath = Join-Path $installFullPath 'bin\okular.exe'
        if (Test-Path -LiteralPath $iconPath -PathType Leaf) {
            $shortcut.IconLocation = "$iconPath,0"
        }

        $shortcut.Description = 'Redbeam Okular'
        $shortcut.Save()
        Write-Host "Created shortcut $shortcutPath"
    }

    Write-Host "Installed Redbeam Okular to $installFullPath"
} finally {
    if (Test-Path -LiteralPath $tempRoot) {
        Remove-Item -LiteralPath $tempRoot -Recurse -Force -ErrorAction SilentlyContinue
    }
    if (Test-Path -LiteralPath $tempInstall) {
        Remove-Item -LiteralPath $tempInstall -Recurse -Force -ErrorAction SilentlyContinue
    }
    if ($installReady -and (Test-Path -LiteralPath $backupInstall)) {
        Remove-Item -LiteralPath $backupInstall -Recurse -Force -ErrorAction SilentlyContinue
    }
}
