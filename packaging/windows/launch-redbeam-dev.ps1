# SPDX-License-Identifier: GPL-2.0-or-later
<#
.SYNOPSIS
    Launch a local REDBEAM build with dependency preflight and persistent logs.

.DESCRIPTION
    Windows can reject an executable before Qt or REDBEAM has a chance to log
    anything. This development launcher records the selected executable,
    dependency resolution, environment roots, process state, and early exit
    code in %LOCALAPPDATA%\REDBEAM\logs\bootstrap.log before starting Okular.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $false)]
    [string]$BuildDir = (Join-Path $PSScriptRoot '..\..\build-slice1'),

    [Parameter(Mandatory = $false)]
    [string]$CraftRoot = 'C:\CraftRoot',

    [Parameter(Mandatory = $false)]
    [switch]$Headless,

    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ApplicationArguments
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'redbeam-runtime.ps1')

function Resolve-FullPath {
    param([Parameter(Mandatory = $true)][string]$Path)
    return [System.IO.Path]::GetFullPath(
        $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)
    )
}

$localAppData = if ($env:LOCALAPPDATA) { $env:LOCALAPPDATA } else { [System.IO.Path]::GetTempPath() }
$logDirectory = Join-Path $localAppData 'REDBEAM\logs'
$bootstrapLog = Join-Path $logDirectory 'bootstrap.log'
$applicationLog = Join-Path $logDirectory 'redbeam.log'
New-Item -ItemType Directory -Force -Path $logDirectory | Out-Null

if ((Test-Path -LiteralPath $bootstrapLog -PathType Leaf) -and
    (Get-Item -LiteralPath $bootstrapLog).Length -ge 2MB) {
    $previousLog = "$bootstrapLog.1"
    Remove-Item -LiteralPath $previousLog -Force -ErrorAction SilentlyContinue
    Move-Item -LiteralPath $bootstrapLog -Destination $previousLog
}

function Write-LaunchLog {
    param(
        [Parameter(Mandatory = $true)][string]$Level,
        [Parameter(Mandatory = $true)][string]$Message
    )
    $timestamp = [DateTime]::UtcNow.ToString('o')
    Add-Content -LiteralPath $bootstrapLog -Value "$timestamp [$Level] $Message" -Encoding UTF8
}

function Find-RuntimeFile {
    param(
        [Parameter(Mandatory = $true)][string]$FileName,
        [Parameter(Mandatory = $true)][string[]]$SearchDirectories
    )
    foreach ($directory in $SearchDirectories) {
        if (-not $directory) { continue }
        $candidate = Join-Path $directory $FileName
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            return $candidate
        }
    }
    return $null
}

try {
    $buildRoot = Resolve-FullPath $BuildDir
    $craftRootPath = Resolve-FullPath $CraftRoot
    $buildBin = Join-Path $buildRoot 'bin'
    $buildInstallRoot = Join-Path (Split-Path -Parent $buildRoot) "$(Split-Path -Leaf $buildRoot)-install"
    $buildInstallPlugins = Join-Path $buildInstallRoot 'lib\plugins'
    $buildInstallData = Join-Path $buildInstallRoot 'bin\data'
    $executable = Join-Path $buildBin 'okular.exe'

    $runtimeDirectories = @(Get-RedbeamWindowsRuntimeDirectories `
        -BuildRoot $buildRoot `
        -CraftRoot $craftRootPath `
        -IncludeInstallBin)

    Write-LaunchLog 'INFO' '--- REDBEAM bootstrap start ---'
    Write-LaunchLog 'INFO' "PowerShell=$($PSVersionTable.PSVersion) OS=$([Environment]::OSVersion.VersionString)"
    Write-LaunchLog 'INFO' "Executable=$executable"
    Write-LaunchLog 'INFO' "BuildInstallRoot=$buildInstallRoot"
    Write-LaunchLog 'INFO' "RuntimeDirectories=$($runtimeDirectories -join ';')"

    if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
        throw "REDBEAM executable was not found: $executable"
    }

    $currentPart = Join-Path $buildInstallPlugins 'kf6\parts\okularpart.dll'
    if (-not (Test-Path -LiteralPath $currentPart -PathType Leaf)) {
        Write-LaunchLog 'ERROR' "Current REDBEAM Okular Part was not found: $currentPart"
        throw "The current REDBEAM Okular Part is not installed. Build and install the local target before launching."
    }
    Write-LaunchLog 'INFO' "REDBEAMPart=$currentPart sha256=$((Get-FileHash -LiteralPath $currentPart -Algorithm SHA256).Hash)"

    $requiredRuntimeFiles = @(
        'redbeamproject.dll',
        'bz2.dll',
        'b2-1.dll',
        'brotlicommon.dll',
        'brotlidec.dll',
        'libcrypto-3-x64.dll',
        'libssl-3-x64.dll',
        'zstd.dll',
        'zlib1.dll',
        'Qt6Core.dll',
        'KF6Parts.dll'
    )
    $missingRuntimeFiles = [System.Collections.Generic.List[string]]::new()
    foreach ($fileName in $requiredRuntimeFiles) {
        $resolvedFile = Find-RuntimeFile -FileName $fileName -SearchDirectories $runtimeDirectories
        if ($resolvedFile) {
            $hash = (Get-FileHash -LiteralPath $resolvedFile -Algorithm SHA256).Hash
            Write-LaunchLog 'INFO' "Dependency $fileName=$resolvedFile sha256=$hash"
        } else {
            $missingRuntimeFiles.Add($fileName)
            Write-LaunchLog 'ERROR' "Dependency $fileName was not found in the configured runtime directories."
        }
    }
    if ($missingRuntimeFiles.Count -gt 0) {
        throw "Required runtime files are missing: $($missingRuntimeFiles -join ', ')"
    }

    $env:PATH = (($runtimeDirectories + @($env:PATH)) -join ';')
    $env:QT_PLUGIN_PATH = @(
        $buildInstallPlugins,
        $buildBin,
        (Join-Path $craftRootPath 'plugins')
    ) -join ';'
    $env:QML2_IMPORT_PATH = Join-Path $craftRootPath 'qml'
    $env:QT_TRANSLATIONS_PATH = Join-Path $craftRootPath 'translations'
    $env:XDG_DATA_DIRS = @($buildInstallData, (Join-Path $craftRootPath 'share')) -join ';'
    if ($Headless) {
        $env:QT_QPA_PLATFORM = 'offscreen'
        $env:QT_SCALE_FACTOR = '1'
        Write-LaunchLog 'INFO' 'Headless validation mode enabled (Qt offscreen platform).'
    }

    $argumentSummary = if ($ApplicationArguments) { $ApplicationArguments -join ' ' } else { '<none>' }
    Write-LaunchLog 'INFO' "Arguments=$argumentSummary"
    $startParameters = @{
        FilePath = $executable
        PassThru = $true
    }
    if ($Headless) {
        $startParameters.WindowStyle = 'Hidden'
    }
    if ($ApplicationArguments) {
        # Start-Process joins its ArgumentList before invoking a native
        # executable. Preserve each argument boundary explicitly so project
        # folders with spaces arrive as one path rather than several document
        # arguments.
        $startParameters.ArgumentList = @($ApplicationArguments | ForEach-Object {
            if ($_ -match '[\s"]') {
                '"' + $_.Replace('"', '\"') + '"'
            } else {
                $_
            }
        })
    }
    $process = Start-Process @startParameters
    Write-LaunchLog 'INFO' "Started pid=$($process.Id)"

    Start-Sleep -Seconds 3
    $process.Refresh()
    if ($process.HasExited) {
        Write-LaunchLog 'ERROR' "Process exited during startup. pid=$($process.Id) exitCode=$($process.ExitCode)"
        throw "REDBEAM exited during startup with code $($process.ExitCode). See $bootstrapLog"
    }

    Write-LaunchLog 'INFO' "Process running. pid=$($process.Id) responding=$($process.Responding) mainWindowHandle=$($process.MainWindowHandle) title=$($process.MainWindowTitle)"
    if ($process.MainWindowHandle -eq 0) {
        Write-LaunchLog 'WARN' 'No REDBEAM window was detected after three seconds. Check for a Windows loader dialog or inspect redbeam.log.'
    }
    Write-Output "REDBEAM started (PID $($process.Id))."
    Write-Output "Bootstrap log: $bootstrapLog"
    Write-Output "Application log: $applicationLog"
} catch {
    Write-LaunchLog 'ERROR' $_.Exception.Message
    Write-Error "REDBEAM launch failed. See $bootstrapLog`n$($_.Exception.Message)"
    exit 1
}
