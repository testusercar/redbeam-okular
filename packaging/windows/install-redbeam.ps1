# SPDX-License-Identifier: GPL-2.0-or-later
<#
.SYNOPSIS
    Install a Redbeam Okular portable ZIP for the current Windows user.

.DESCRIPTION
    Expands a Redbeam Okular portable ZIP into a per-user install directory,
    creates Desktop and Start Menu shortcuts, and registers the install in the
    current user's Apps list so it uninstalls like a normal application.
    Existing application files in the install directory are replaced only
    after the ZIP has been extracted to a temporary directory successfully.

    Run with -Uninstall to remove the shortcuts, the Apps-list entry, and the
    install directory.
#>
[CmdletBinding(DefaultParameterSetName = 'Install')]
param(
    [Parameter(Mandatory = $true, ParameterSetName = 'Install')]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Leaf })]
    [string]$ZipPath,

    [Parameter(Mandatory = $false)]
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA 'Programs\RedbeamOkular'),

    [Parameter(Mandatory = $false, ParameterSetName = 'Install')]
    [switch]$NoShortcut,

    [Parameter(Mandatory = $true, ParameterSetName = 'Uninstall')]
    [switch]$Uninstall
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Resolve-FullPath {
    param([Parameter(Mandatory = $true)][string]$Path)
    return [System.IO.Path]::GetFullPath(($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)))
}

$installFullPath = Resolve-FullPath $InstallDir
$uninstallRegistryPath = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\RedbeamOkular'
$desktopShortcut = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) 'REDBEAM Okular.lnk'
$legacyDesktopShortcut = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) 'Redbeam Okular.lnk'
$startMenuShortcut = Join-Path ([Environment]::GetFolderPath('Programs')) 'REDBEAM Okular.lnk'

if ($Uninstall) {
    foreach ($shortcut in @($desktopShortcut, $legacyDesktopShortcut, $startMenuShortcut)) {
        if (Test-Path -LiteralPath $shortcut) {
            Remove-Item -LiteralPath $shortcut -Force
            Write-Host "Removed shortcut $shortcut"
        }
    }
    if (Test-Path -LiteralPath $uninstallRegistryPath) {
        Remove-Item -LiteralPath $uninstallRegistryPath -Recurse -Force
        Write-Host 'Removed the Apps-list registration.'
    }
    if (Test-Path -LiteralPath $installFullPath) {
        # This script usually runs from inside the install directory, so the
        # directory removal is handed to a detached shell that waits for this
        # process to exit first.
        $removal = "timeout /t 2 /nobreak >nul & rmdir /s /q `"$installFullPath`""
        Start-Process -FilePath $env:ComSpec -ArgumentList '/c', $removal -WindowStyle Hidden
        Write-Host "Removing $installFullPath ..."
    }
    Write-Host 'REDBEAM Okular has been uninstalled for the current user.'
    return
}

$zipFullPath = Resolve-FullPath $ZipPath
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

    # Keep a copy of this installer inside the install so the Apps-list
    # uninstall entry has something durable to run.
    $installedScript = Join-Path $installFullPath 'install-redbeam.ps1'
    if ($PSCommandPath -and (Test-Path -LiteralPath $PSCommandPath -PathType Leaf)) {
        Copy-Item -LiteralPath $PSCommandPath -Destination $installedScript -Force
    }

    $brandIcon = Join-Path $installFullPath 'redbeam.ico'
    $shortcutIcon = if (Test-Path -LiteralPath $brandIcon -PathType Leaf) { $brandIcon } else { (Join-Path $installFullPath 'bin\okular.exe') + ',0' }

    if (-not $NoShortcut) {
        $shell = New-Object -ComObject WScript.Shell
        foreach ($shortcutPath in @($desktopShortcut, $startMenuShortcut)) {
            $shortcut = $shell.CreateShortcut($shortcutPath)
            $shortcut.TargetPath = $launcher
            $shortcut.WorkingDirectory = $installFullPath
            $shortcut.IconLocation = $shortcutIcon
            $shortcut.Description = 'REDBEAM Okular'
            $shortcut.Save()
            Write-Host "Created shortcut $shortcutPath"
        }
        if (Test-Path -LiteralPath $legacyDesktopShortcut) {
            Remove-Item -LiteralPath $legacyDesktopShortcut -Force
        }
    }

    # Register in the current user's Apps list so the install behaves like a
    # normal application (visible in Settings > Apps, clean uninstall).
    $packageVersion = 'portable'
    if ((Split-Path -Leaf $zipFullPath) -match '^RedbeamOkular-(?<version>.+)-windows-(?<arch>x64|arm64)\.zip$') {
        $packageVersion = $Matches['version']
    }
    $installedBytes = [long]((Get-ChildItem -LiteralPath $installFullPath -Recurse -File | Measure-Object -Property Length -Sum).Sum)
    New-Item -Path $uninstallRegistryPath -Force | Out-Null
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'DisplayName' -Value 'REDBEAM Okular'
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'DisplayVersion' -Value $packageVersion
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'Publisher' -Value 'REDBEAM (Okular fork)'
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'InstallLocation' -Value $installFullPath
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'DisplayIcon' -Value $(if (Test-Path -LiteralPath $brandIcon) { $brandIcon } else { Join-Path $installFullPath 'bin\okular.exe' })
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'UninstallString' -Value "powershell.exe -NoProfile -ExecutionPolicy Bypass -File `"$installedScript`" -Uninstall"
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'NoModify' -Value 1 -Type DWord
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'NoRepair' -Value 1 -Type DWord
    Set-ItemProperty -Path $uninstallRegistryPath -Name 'EstimatedSize' -Value ([int]($installedBytes / 1KB)) -Type DWord

    Write-Host "Installed REDBEAM Okular $packageVersion to $installFullPath"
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
