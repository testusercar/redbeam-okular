# SPDX-License-Identifier: GPL-2.0-or-later
<#
.SYNOPSIS
    Run the non-interactive REDBEAM internal-pilot release gates.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Container })]
    [string]$BuildDir,

    [Parameter(Mandatory = $true)]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Container })]
    [string]$McpServerRoot,

    [Parameter(Mandatory = $false)]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Leaf })]
    [string]$MsixPath,

    [Parameter(Mandatory = $false)]
    [ValidateSet('x64', 'arm64')]
    [string]$Architecture = 'x64',

    [Parameter(Mandatory = $false)]
    [string]$CraftRoot = 'C:\CraftRoot',

    [Parameter(Mandatory = $false)]
    [string]$ReportPath = (Join-Path $PSScriptRoot 'out\internal-pilot-validation.json')
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'redbeam-runtime.ps1')

function Resolve-FullPath {
    param([Parameter(Mandatory = $true)][string]$Path)
    return [System.IO.Path]::GetFullPath(($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)))
}

function Read-PeMachine {
    param([Parameter(Mandatory = $true)][string]$Path)
    $stream = [System.IO.File]::OpenRead($Path)
    try {
        $reader = [System.IO.BinaryReader]::new($stream)
        try {
            $stream.Position = 0x3C
            $offset = $reader.ReadInt32()
            $stream.Position = $offset
            if ($reader.ReadUInt32() -ne 0x00004550) { throw "Not a PE file: $Path" }
            return $reader.ReadUInt16()
        } finally { $reader.Dispose() }
    } finally { $stream.Dispose() }
}

function Invoke-Gate {
    param([string]$Name, [scriptblock]$Action)
    $started = [DateTime]::UtcNow
    try {
        $global:LASTEXITCODE = 0
        $captured = @(& $Action 2>&1 | ForEach-Object { $_.ToString() })
        if ($LASTEXITCODE -ne 0) { throw "$Name exited with code $LASTEXITCODE." }
        return [ordered]@{ name = $Name; passed = $true; startedUtc = $started.ToString('o'); completedUtc = [DateTime]::UtcNow.ToString('o'); output = $captured }
    } catch {
        return [ordered]@{ name = $Name; passed = $false; startedUtc = $started.ToString('o'); completedUtc = [DateTime]::UtcNow.ToString('o'); error = $_.Exception.Message }
    }
}

$buildRoot = Resolve-FullPath $BuildDir
$craftRootPath = Resolve-FullPath $CraftRoot
$mcpRoot = Resolve-FullPath $McpServerRoot
$report = Resolve-FullPath $ReportPath
$bin = Join-Path $buildRoot 'bin'
$runtimeDirectories = @(Get-RedbeamWindowsRuntimeDirectories `
    -BuildRoot $buildRoot `
    -CraftRoot $craftRootPath)
$runtimePath = (($runtimeDirectories + @($env:PATH)) -join ';')
$expectedMachine = if ($Architecture -eq 'arm64') { 0xAA64 } else { 0x8664 }
$gates = @()

$gates += Invoke-Gate 'binary-architecture' {
    foreach ($binary in @((Join-Path $bin 'okular.exe'), (Join-Path $bin 'okularpart.dll'))) {
        if (-not (Test-Path -LiteralPath $binary -PathType Leaf)) { throw "Missing release binary: $binary" }
        $machine = Read-PeMachine $binary
        if ($machine -ne $expectedMachine) { throw ('Architecture mismatch for {0}: 0x{1:X4}' -f $binary, $machine) }
    }
}
$gates += Invoke-Gate 'project-session-integration' {
    $env:PATH = $runtimePath
    & (Join-Path $bin 'redbeamprojectsessiontest.exe')
}
$gates += Invoke-Gate 'pilot-scale' {
    $env:PATH = $runtimePath
    & (Join-Path $bin 'redbeamprojectscaletest.exe')
}
$gates += Invoke-Gate 'mcp-contract' {
    Push-Location $mcpRoot
    try { & (Join-Path $env:ProgramFiles 'nodejs\npm.cmd') test } finally { Pop-Location }
}
if ($MsixPath) {
    $resolvedMsix = Resolve-FullPath $MsixPath
    $gates += Invoke-Gate 'signed-msix' {
        $signature = Get-AuthenticodeSignature -LiteralPath $resolvedMsix
        if ($signature.Status -ne [System.Management.Automation.SignatureStatus]::Valid) {
            throw "MSIX signature is not valid: $($signature.StatusMessage)"
        }
        $checksum = "$resolvedMsix.sha256"
        if (-not (Test-Path -LiteralPath $checksum -PathType Leaf)) { throw "Missing MSIX checksum: $checksum" }
        $declared = ((Get-Content -LiteralPath $checksum -Raw).Trim() -split '\s+')[0].ToUpperInvariant()
        $observed = (Get-FileHash -LiteralPath $resolvedMsix -Algorithm SHA256).Hash
        if ($declared -ne $observed) { throw 'MSIX checksum does not match.' }
    }
}

$result = [ordered]@{
    generatedUtc = [DateTime]::UtcNow.ToString('o')
    architecture = $Architecture
    passed = -not ($gates | Where-Object { -not $_.passed })
    gates = $gates
    manualGatesRemaining = @(
        'Clean Windows 11 install and launch',
        'Keyboard-only and screen-reader pass',
        'High-DPI, dark/light, multi-monitor, and 960x640 visual pass',
        'Representative-project migration copy sign-off',
        'Field workflow sign-off'
    )
}
$reportParent = Split-Path -Parent $report
New-Item -ItemType Directory -Force -Path $reportParent | Out-Null
$result | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $report -Encoding UTF8
if (-not $result.passed) {
    $failed = ($gates | Where-Object { -not $_.passed } | ForEach-Object { $_.name }) -join ', '
    throw "Internal pilot validation failed: $failed. See $report"
}
Write-Host "Automated internal-pilot gates passed. Report: $report"
