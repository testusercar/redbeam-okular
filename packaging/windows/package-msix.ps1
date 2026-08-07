# SPDX-License-Identifier: GPL-2.0-or-later
<#
.SYNOPSIS
    Build and sign the REDBEAM Windows MSIX used for the internal pilot.

.DESCRIPTION
    Reuses the validated portable runtime staging path, adds an MSIX manifest,
    packages it with MakeAppx, signs it with a certificate already installed in
    CurrentUser\My, and verifies the resulting signature. The script refuses to
    emit a production-named package without a signing certificate.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('x64', 'arm64')]
    [string]$Architecture,

    [Parameter(Mandatory = $true)]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Container })]
    [string]$CraftRoot,

    [Parameter(Mandatory = $true)]
    [ValidatePattern('^[A-Fa-f0-9]{40}$')]
    [string]$CertificateThumbprint,

    [Parameter(Mandatory = $true)]
    [ValidatePattern('^CN=.+')]
    [string]$Publisher,

    [Parameter(Mandatory = $false)]
    [ValidatePattern('^\d+\.\d+\.\d+\.\d+$')]
    [string]$PackageVersion = '0.1.0.0',

    [Parameter(Mandatory = $false)]
    [ValidatePattern('^[A-Za-z0-9.-]+$')]
    [string]$PackageName = 'MAXXiT.REDBEAM',

    [Parameter(Mandatory = $false)]
    [string]$OutDir = (Join-Path $PSScriptRoot 'out'),

    [Parameter(Mandatory = $false)]
    [string]$McpServerRoot,

    [Parameter(Mandatory = $false)]
    [ValidatePattern('^[A-Fa-f0-9]{64}$')]
    [string]$ExpectedOkularPartSha256,

    [Parameter(Mandatory = $false)]
    [ValidatePattern('^https://')]
    [string]$TimestampUrl = 'https://timestamp.digicert.com'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Resolve-FullPath {
    param([Parameter(Mandatory = $true)][string]$Path)
    return [System.IO.Path]::GetFullPath(($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)))
}

function Find-WindowsSdkTool {
    param([Parameter(Mandatory = $true)][string]$Name)
    $sdkBin = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    $architectureFolder = if ($Architecture -eq 'arm64') { 'arm64' } else { 'x64' }
    $tool = Get-ChildItem -LiteralPath $sdkBin -Directory -ErrorAction Stop |
        Sort-Object { [version]$_.Name } -Descending |
        ForEach-Object { Join-Path $_.FullName "$architectureFolder\$Name" } |
        Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
        Select-Object -First 1
    if (-not $tool) { throw "Windows SDK tool '$Name' was not found for $Architecture." }
    return $tool
}

$craftRootPath = Resolve-FullPath $CraftRoot
$outDirPath = Resolve-FullPath $OutDir
New-Item -ItemType Directory -Force -Path $outDirPath | Out-Null
$workRoot = Join-Path $outDirPath ("_msix-$([System.Guid]::NewGuid().ToString('N'))")
$portableOut = Join-Path $workRoot 'portable'
$payloadRoot = Join-Path $workRoot 'payload'
$msixPath = Join-Path $outDirPath ("RedbeamOkular-$PackageVersion-windows-$Architecture.msix")
$checksumPath = "$msixPath.sha256"
$makeAppx = Find-WindowsSdkTool 'makeappx.exe'
$signTool = Find-WindowsSdkTool 'signtool.exe'

$certificate = Get-ChildItem -LiteralPath "Cert:\CurrentUser\My\$CertificateThumbprint" -ErrorAction SilentlyContinue
if (-not $certificate) { throw "The signing certificate is not installed in CurrentUser\My: $CertificateThumbprint" }
if (-not $certificate.HasPrivateKey) { throw 'The signing certificate does not have an accessible private key.' }
if ($certificate.NotAfter.ToUniversalTime() -le [DateTime]::UtcNow) { throw 'The signing certificate has expired.' }
if ($certificate.Subject -ne $Publisher) {
    throw "The manifest Publisher must exactly match the certificate subject. Certificate: '$($certificate.Subject)'; requested: '$Publisher'."
}

try {
    New-Item -ItemType Directory -Force -Path $portableOut,$payloadRoot | Out-Null
    $portableArguments = @{
        Architecture = $Architecture
        CraftRoot = $craftRootPath
        OutDir = $portableOut
        Version = $PackageVersion
    }
    if ($McpServerRoot) { $portableArguments.McpServerRoot = $McpServerRoot }
    if ($ExpectedOkularPartSha256) { $portableArguments.ExpectedOkularPartSha256 = $ExpectedOkularPartSha256 }
    & (Join-Path $PSScriptRoot 'package-portable.ps1') @portableArguments

    $zip = Get-ChildItem -LiteralPath $portableOut -File -Filter '*.zip' | Select-Object -First 1
    if (-not $zip) { throw 'The portable runtime stage did not produce a ZIP.' }
    Expand-Archive -LiteralPath $zip.FullName -DestinationPath $payloadRoot -Force
    $applicationRoot = Get-ChildItem -LiteralPath $payloadRoot -Directory | Select-Object -First 1
    if (-not $applicationRoot -or -not (Test-Path -LiteralPath (Join-Path $applicationRoot.FullName 'bin\okular.exe') -PathType Leaf)) {
        throw 'The staged runtime does not contain bin\okular.exe.'
    }

    # MSIX requires the manifest at the package root, so move the contents out
    # of the portable ZIP's single top-level directory.
    Get-ChildItem -LiteralPath $applicationRoot.FullName -Force | ForEach-Object {
        Move-Item -LiteralPath $_.FullName -Destination $payloadRoot
    }
    Remove-Item -LiteralPath $applicationRoot.FullName -Force

    $sourceLogo = Get-ChildItem -LiteralPath (Join-Path $payloadRoot 'share\icons') -Recurse -File -Filter 'okular.png' -ErrorAction SilentlyContinue |
        Sort-Object Length -Descending |
        Select-Object -First 1
    if (-not $sourceLogo) { throw 'A PNG application icon is required for the MSIX visual assets.' }
    Add-Type -AssemblyName System.Drawing
    $assets = Join-Path $payloadRoot 'Assets'
    New-Item -ItemType Directory -Force -Path $assets | Out-Null
    foreach ($asset in @(
        @{ Name = 'Square44x44Logo.png'; Width = 44; Height = 44 },
        @{ Name = 'Square150x150Logo.png'; Width = 150; Height = 150 },
        @{ Name = 'StoreLogo.png'; Width = 50; Height = 50 }
    )) {
        $sourceBitmap = [System.Drawing.Image]::FromFile($sourceLogo.FullName)
        try {
            $bitmap = [System.Drawing.Bitmap]::new($asset.Width, $asset.Height)
            try {
                $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
                try {
                    $graphics.Clear([System.Drawing.Color]::Transparent)
                    $graphics.DrawImage($sourceBitmap, 0, 0, $asset.Width, $asset.Height)
                } finally { $graphics.Dispose() }
                $bitmap.Save((Join-Path $assets $asset.Name), [System.Drawing.Imaging.ImageFormat]::Png)
            } finally { $bitmap.Dispose() }
        } finally { $sourceBitmap.Dispose() }
    }

    $manifest = @"
<?xml version="1.0" encoding="utf-8"?>
<Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10"
         xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10"
         xmlns:rescap="http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities"
         IgnorableNamespaces="uap rescap">
  <Identity Name="$PackageName" Publisher="$([System.Security.SecurityElement]::Escape($Publisher))" Version="$PackageVersion" ProcessorArchitecture="$Architecture" />
  <Properties>
    <DisplayName>REDBEAM</DisplayName>
    <PublisherDisplayName>MAXXiT Group</PublisherDisplayName>
    <Description>Architectural document markup and takeoff workspace</Description>
    <Logo>Assets\StoreLogo.png</Logo>
  </Properties>
  <Resources><Resource Language="en-us" /></Resources>
  <Dependencies><TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.17763.0" MaxVersionTested="10.0.26100.0" /></Dependencies>
  <Applications>
    <Application Id="REDBEAM" Executable="bin\okular.exe" EntryPoint="Windows.FullTrustApplication">
      <uap:VisualElements DisplayName="REDBEAM" Description="Architectural document markup and takeoff workspace"
                          BackgroundColor="transparent" Square44x44Logo="Assets\Square44x44Logo.png"
                          Square150x150Logo="Assets\Square150x150Logo.png" />
    </Application>
  </Applications>
  <Capabilities><rescap:Capability Name="runFullTrust" /></Capabilities>
</Package>
"@
    Set-Content -LiteralPath (Join-Path $payloadRoot 'AppxManifest.xml') -Value $manifest -Encoding UTF8

    if (Test-Path -LiteralPath $msixPath) { Remove-Item -LiteralPath $msixPath -Force }
    & $makeAppx pack /d $payloadRoot /p $msixPath /o
    if ($LASTEXITCODE -ne 0) { throw "MakeAppx failed with exit code $LASTEXITCODE." }

    $signArguments = @('sign', '/sha1', $CertificateThumbprint, '/fd', 'SHA256')
    if ($TimestampUrl) { $signArguments += @('/tr', $TimestampUrl, '/td', 'SHA256') }
    $signArguments += @('/v', $msixPath)
    & $signTool @signArguments
    if ($LASTEXITCODE -ne 0) { throw "SignTool failed with exit code $LASTEXITCODE." }
    & $signTool verify /pa /v $msixPath
    if ($LASTEXITCODE -ne 0) { throw "The signed MSIX failed verification with exit code $LASTEXITCODE." }

    $hash = Get-FileHash -LiteralPath $msixPath -Algorithm SHA256
    "$($hash.Hash)  $(Split-Path -Leaf $msixPath)" | Set-Content -LiteralPath $checksumPath -Encoding ASCII
    Write-Host "Created and verified $msixPath"
    Write-Host "Created $checksumPath"
} finally {
    $resolvedWorkRoot = [System.IO.Path]::GetFullPath($workRoot)
    $outPrefix = $outDirPath.TrimEnd('\') + '\'
    if ($resolvedWorkRoot.StartsWith($outPrefix, [System.StringComparison]::OrdinalIgnoreCase) -and
        (Split-Path -Leaf $resolvedWorkRoot).StartsWith('_msix-') -and
        (Test-Path -LiteralPath $resolvedWorkRoot)) {
        Remove-Item -LiteralPath $resolvedWorkRoot -Recurse -Force
    }
}
