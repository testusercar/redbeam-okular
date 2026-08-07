# SPDX-License-Identifier: GPL-2.0-or-later

function Find-RedbeamLatestRuntimeBin {
    param([Parameter(Mandatory = $true)][string]$Pattern)

    $match = Get-ChildItem -Path $Pattern -Directory -ErrorAction SilentlyContinue |
        Sort-Object -Property LastWriteTimeUtc -Descending |
        Select-Object -First 1
    if (-not $match) {
        return $null
    }

    $bin = Join-Path $match.FullName 'bin'
    if (Test-Path -LiteralPath $bin -PathType Container) {
        return $bin
    }
    return $null
}

function Get-RedbeamWindowsRuntimeDirectories {
    param(
        [Parameter(Mandatory = $true)][string]$BuildRoot,
        [Parameter(Mandatory = $true)][string]$CraftRoot,
        [switch]$IncludeInstallBin
    )

    $directories = @(
        (Join-Path $BuildRoot 'bin')
        $(if ($IncludeInstallBin) {
            Join-Path (Split-Path -Parent $BuildRoot) "$(Split-Path -Leaf $BuildRoot)-install\bin"
        })
        # Craft's Okular archive contains the exact runtime set used to link
        # this build. Keep it ahead of the global Craft bin as a stable
        # fallback when dependency image directories have been cleaned.
        (Join-Path $CraftRoot 'build\kde\applications\okular\archive\bin')
        (Join-Path $CraftRoot 'bin')
        (Find-RedbeamLatestRuntimeBin (Join-Path $CraftRoot 'build\libs\libbzip2\image-*'))
        (Find-RedbeamLatestRuntimeBin (Join-Path $CraftRoot 'build\libs\libb2\image-*'))
        (Find-RedbeamLatestRuntimeBin (Join-Path $CraftRoot 'build\libs\brotli\image-*'))
    ) | Where-Object { $_ } | Select-Object -Unique

    return @($directories)
}
