# SPDX-License-Identifier: GPL-2.0-or-later
<#
.SYNOPSIS
    Create a portable Redbeam Okular ZIP from a qmerged KDE Craft runtime.

.DESCRIPTION
    This script packages an already-built, qmerged CraftRoot runtime. It does
    not build Okular and does not download dependencies. The input CraftRoot is
    expected to contain bin\okular.exe plus the focused desktop runtime DLLs,
    plugins, translations, icons, and configuration files installed by KDE Craft.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('x64', 'arm64')]
    [string]$Architecture,

    [Parameter(Mandatory = $true)]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Container })]
    [string]$CraftRoot,

    [Parameter(Mandatory = $false)]
    [string]$OutDir = (Join-Path $PSScriptRoot 'out'),

    [Parameter(Mandatory = $false)]
    [string]$Version,

    [Parameter(Mandatory = $false)]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Container })]
    [string]$McpServerRoot,

    [Parameter(Mandatory = $false)]
    [ValidatePattern('^[A-Fa-f0-9]{64}$')]
    [string]$ExpectedOkularPartSha256
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Resolve-FullPath {
    param([Parameter(Mandatory = $true)][string]$Path)
    return [System.IO.Path]::GetFullPath(($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)))
}

$repoRoot = Resolve-FullPath (Join-Path $PSScriptRoot '..\..')
$craftRootPath = Resolve-FullPath $CraftRoot
$outDirPath = Resolve-FullPath $OutDir
$gitStatus = @(& git -C $repoRoot status --porcelain)
if ($LASTEXITCODE -ne 0) { throw 'Could not inspect the REDBEAM source checkout.' }
if ($gitStatus.Count) { throw 'Release packaging requires a clean committed checkout so the corresponding-source archive matches the binaries.' }
$sourceCommit = (& git -C $repoRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or -not $sourceCommit) { throw 'Could not identify the REDBEAM source commit.' }

if (-not $Version) {
    $gitVersion = $null
    try {
        $gitVersion = (& git -C $repoRoot describe --tags --always --dirty 2>$null).Trim()
    } catch {
        $gitVersion = $null
    }

    if ($gitVersion) {
        $Version = $gitVersion
    } else {
        $Version = (Get-Date -Format 'yyyyMMdd-HHmmss')
    }
}

$safeVersion = ($Version -replace '[^A-Za-z0-9._-]', '-')
$packageName = "RedbeamOkular-$safeVersion-windows-$Architecture"
$stageParent = Join-Path $outDirPath '_staging'
$stageRoot = Join-Path $stageParent $packageName
$zipPath = Join-Path $outDirPath "$packageName.zip"
$checksumPath = "$zipPath.sha256"

$okularExe = Join-Path $craftRootPath 'bin\okular.exe'
if (-not (Test-Path -LiteralPath $okularExe -PathType Leaf)) {
    throw "Could not find bin\okular.exe under CraftRoot '$craftRootPath'. Build and qmerge Okular with KDE Craft before packaging."
}

$expectedMachine = if ($Architecture -eq 'arm64') { 0xAA64 } else { 0x8664 }
$reader = $null
$stream = [System.IO.File]::OpenRead($okularExe)
try {
    $reader = [System.IO.BinaryReader]::new($stream)
    $stream.Position = 0x3C
    $peOffset = $reader.ReadInt32()
    $stream.Position = $peOffset
    if ($reader.ReadUInt32() -ne 0x00004550) {
        throw "bin\okular.exe is not a valid PE executable: $okularExe"
    }
    $machine = $reader.ReadUInt16()
} finally {
    if ($reader) {
        $reader.Dispose()
    } else {
        $stream.Dispose()
    }
}
if ($machine -ne $expectedMachine) {
    throw ('Architecture mismatch: bin\okular.exe machine 0x{0:X4}, expected 0x{1:X4} for {2}.' -f $machine, $expectedMachine, $Architecture)
}

$okularPart = Join-Path $craftRootPath 'plugins\kf6\parts\okularpart.dll'
if (-not (Test-Path -LiteralPath $okularPart -PathType Leaf)) {
    throw "Could not find the Redbeam Okular part plugin: $okularPart"
}
if ($ExpectedOkularPartSha256) {
    $actualPartHash = (Get-FileHash -LiteralPath $okularPart -Algorithm SHA256).Hash
    if ($actualPartHash -ne $ExpectedOkularPartSha256.ToUpperInvariant()) {
        throw "The installed okularpart.dll does not match the verified build. Expected $ExpectedOkularPartSha256, found $actualPartHash."
    }
}

New-Item -ItemType Directory -Force -Path $outDirPath | Out-Null
if (Test-Path -LiteralPath $stageRoot) {
    Remove-Item -LiteralPath $stageRoot -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $stageRoot | Out-Null

# Audited runtime-root allowlist for the focused Windows desktop product.
# QML/mobile trees and every build/download/cache/source/development root are
# deliberately absent; files outside these roots cannot enter the stage.
$runtimeEntries = @(
    'bin',
    'lib',
    'libexec',
    'licenses',
    'plugins',
    'resources',
    'share',
    'ssl',
    'translations'
)

foreach ($entry in $runtimeEntries) {
    $source = Join-Path $craftRootPath $entry
    if (Test-Path -LiteralPath $source) {
        Copy-Item -LiteralPath $source -Destination (Join-Path $stageRoot $entry) -Recurse -Force
    }
}

# Keep inherited dependency notices in the location used by the in-app About
# page. Enumerate each source item so root files cannot be skipped by a
# wildcard copy.
$craftLicenses = Join-Path $stageRoot 'licenses'
if (Test-Path -LiteralPath $craftLicenses -PathType Container) {
    $runtimeLicenses = Join-Path $stageRoot 'share\licenses'
    New-Item -ItemType Directory -Force -Path $runtimeLicenses | Out-Null
    foreach ($licenseItem in Get-ChildItem -LiteralPath $craftLicenses -Force) {
        Copy-Item -LiteralPath $licenseItem.FullName -Destination (Join-Path $runtimeLicenses $licenseItem.Name) -Recurse -Force
    }
    Remove-Item -LiteralPath $craftLicenses -Recurse -Force
}

# Keep useful root-level runtime config files if Craft produced them.
foreach ($fileName in @('qt.conf', 'prefix.bat', 'prefix.ps1')) {
    $source = Join-Path $craftRootPath $fileName
    if (Test-Path -LiteralPath $source -PathType Leaf) {
        Copy-Item -LiteralPath $source -Destination (Join-Path $stageRoot $fileName) -Force
    }
}

# Ship the REDBEAM brand icon at the package root; the installer uses it for
# shortcuts and the Apps-list entry.
$brandIcon = Join-Path $PSScriptRoot 'redbeam.ico'
if (Test-Path -LiteralPath $brandIcon -PathType Leaf) {
    Copy-Item -LiteralPath $brandIcon -Destination (Join-Path $stageRoot 'redbeam.ico') -Force
}

# Remove development metadata and caches that are not needed in a portable app.
$directoryNamesToRemove = @(
    '.cache', '.git', '.hg', '.svn', '__pycache__',
    'build', 'builds', 'cache', 'cmake', 'craft', 'craft-blueprints', 'craft-blueprints-kde',
    'dev-utils', 'download', 'downloads', 'include', 'log', 'logs', 'mkspecs',
    'pkgconfig', 'source', 'sources', 'src', 'temp', 'tmp'
)

Get-ChildItem -LiteralPath $stageRoot -Directory -Recurse -Force |
    Where-Object { $directoryNamesToRemove -contains $_.Name } |
    Sort-Object FullName -Descending |
    ForEach-Object { Remove-Item -LiteralPath $_.FullName -Recurse -Force }

$filePatternsToRemove = @(
    '*.a', '*.cmake', '*.exp', '*.ilk', '*.la', '*.lib', '*.log', '*.obj',
    '*.pdb', '*.pc', '*.pri', '*.prl', '*.pyc', '*.tmp', 'CMakeCache.txt'
)

foreach ($pattern in $filePatternsToRemove) {
    Get-ChildItem -LiteralPath $stageRoot -File -Recurse -Force -Filter $pattern |
        ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
}

# Shared Craft roots also contain compilers, build tools, and Python developer
# environments. These are not part of the Redbeam desktop runtime.
$developerExePatterns = @(
    'bugpoint*.exe', 'c-index-test*.exe', 'clang*.exe', 'cmake*.exe',
    'craft*.exe', 'diagtool*.exe', 'dsymutil*.exe', 'find-all-symbols*.exe',
    'git*.exe', 'ld*.exe', 'lld*.exe', 'lli*.exe', 'llvm*.exe', 'llc*.exe',
    'modularize*.exe', 'ninja*.exe', 'obj2yaml*.exe', 'opt*.exe',
    'pip*.exe', 'python*.exe', 'qdoc*.exe', 'qmake*.exe', 'sancov*.exe',
    'sanstats*.exe', 'yaml2obj*.exe'
)
foreach ($pattern in $developerExePatterns) {
    Get-ChildItem -LiteralPath (Join-Path $stageRoot 'bin') -File -Force -Filter $pattern |
        ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
}
foreach ($relativeDevPath in @('bin\Lib', 'bin\Scripts', 'bin\Tools')) {
    $devPath = Join-Path $stageRoot $relativeDevPath
    if (Test-Path -LiteralPath $devPath) {
        Remove-Item -LiteralPath $devPath -Recurse -Force
    }
}

$runtimeExeAllowlist = @(
    'dbus-daemon.exe',
    'dbus-launch.exe',
    'dbus-run-session.exe',
    'dbus-send.exe',
    'gdbus.exe',
    'gio-querymodules.exe',
    'gio.exe',
    'glib-compile-resources.exe',
    'glib-compile-schemas.exe',
    'gresource.exe',
    'gsettings.exe',
    'gspawn-win64-helper-console.exe',
    'gspawn-win64-helper.exe',
    'kbuildsycoca6.exe',
    'kconf_update.exe',
    'kde-geo-uri-handler.exe',
    'kiconfinder6.exe',
    'kioworker.exe',
    'kquitapp6.exe',
    'kreadconfig6.exe',
    'ktrash6.exe',
    'ktelnetservice6.exe',
    'kwriteconfig6.exe',
    'okular.exe',
    'redbeam-takeoff-worker.exe',
    'snoretoast.exe',
    'solid-hardware6.exe',
    'update-mime-database.exe'
)
Get-ChildItem -LiteralPath (Join-Path $stageRoot 'bin') -File -Force -Filter '*.exe' |
    Where-Object { $runtimeExeAllowlist -notcontains $_.Name.ToLowerInvariant() } |
    ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }

foreach ($relativePluginPath in @(
    'plugins\designer',
    'plugins\qmllint',
    'plugins\qmlls',
    'plugins\qmltooling'
)) {
    $pluginPath = Join-Path $stageRoot $relativePluginPath
    if (Test-Path -LiteralPath $pluginPath) {
        Remove-Item -LiteralPath $pluginPath -Recurse -Force
    }
}

foreach ($relativeDevArtifact in @(
    'bin\data\doc\gettext\examples\build-aux\csharpexec-test.exe',
    'lib\GNU.Gettext.dll',
    'lib\gettext\msgfmt.net.exe',
    'lib\gettext\msgunfmt.net.exe'
)) {
    $devArtifact = Join-Path $stageRoot $relativeDevArtifact
    if (Test-Path -LiteralPath $devArtifact -PathType Leaf) {
        Remove-Item -LiteralPath $devArtifact -Force
    }
}

# REDBEAM's viewer boundary is deliberately narrow. A shared Craft root is
# acceptable as packaging input only when its installed Okular generator set
# matches the focused build exactly; do not silently ship or delete unexpected
# engines because that would hide a build/configuration regression.
$generatorRoot = Join-Path $stageRoot 'plugins\okular_generators'
$approvedGeneratorDlls = @(
    'okulargenerator_kimgio.dll',
    'okulargenerator_poppler.dll',
    'okulargenerator_tiff.dll'
)
if (-not (Test-Path -LiteralPath $generatorRoot -PathType Container)) {
    throw "The focused Okular generator directory is missing: $generatorRoot"
}
$generatorDlls = @(Get-ChildItem -LiteralPath $generatorRoot -File -Force -Filter 'okularGenerator_*.dll')
$unexpectedGenerators = @($generatorDlls | Where-Object { $approvedGeneratorDlls -notcontains $_.Name.ToLowerInvariant() })
if ($unexpectedGenerators.Count) {
    throw "Unsupported generators reached the package stage: $($unexpectedGenerators.Name -join ', ')"
}
$missingGenerators = @($approvedGeneratorDlls | Where-Object {
    -not (Test-Path -LiteralPath (Join-Path $generatorRoot $_) -PathType Leaf)
})
if ($missingGenerators.Count) {
    throw "The focused generator set is incomplete: $($missingGenerators -join ', ')"
}

$craftAutoremoveFiles = @(Get-ChildItem -LiteralPath $stageRoot -File -Recurse -Force -Filter '*.craft_autoremove')
if ($craftAutoremoveFiles.Count) {
    throw "Stale Craft autoremove files reached the package stage: $($craftAutoremoveFiles.FullName -join ', ')"
}
$mobileAssets = @(Get-ChildItem -LiteralPath $stageRoot -File -Recurse -Force | Where-Object {
    $_.FullName -match '[\\/]mobile[\\/]' -or $_.Name -match '^org\.kde\.mobile\.okular'
})
if ($mobileAssets.Count) {
    throw "Mobile assets reached the desktop package stage: $($mobileAssets.FullName -join ', ')"
}
$forbiddenFeatureArtifacts = @(Get-ChildItem -LiteralPath $stageRoot -File -Recurse -Force | Where-Object {
    # Qt6TextToSpeech.dll itself stays allowed: x64 KF6TextWidgets hard-links
    # it at load time even with the speech feature disabled, so removing it
    # prevents okularpart from loading at all. The speech PLUGINS and the QML
    # variant remain forbidden.
    ($_.Name -match '^(Qt6Qml|Qt6Quick|Qt6TextToSpeech|KF6Purpose|phonon4qt6).*\.dll$' -and $_.Name -ine 'Qt6TextToSpeech.dll') -or
    $_.FullName -match '[\\/](qml|phonon4qt6_backend|texttospeech)[\\/]'
})
if ($forbiddenFeatureArtifacts.Count) {
    throw "Disabled feature runtime artifacts reached the package stage: $($forbiddenFeatureArtifacts.FullName -join ', ')"
}
$unexpectedRuntimeTools = @(Get-ChildItem -LiteralPath (Join-Path $stageRoot 'bin') -File -Force -Filter '*.exe' |
    Where-Object { $runtimeExeAllowlist -notcontains $_.Name.ToLowerInvariant() })
if ($unexpectedRuntimeTools.Count) {
    throw "Development or unapproved executable tools reached the package stage: $($unexpectedRuntimeTools.Name -join ', ')"
}

$stagedOkularExe = Join-Path $stageRoot 'bin\okular.exe'
if (-not (Test-Path -LiteralPath $stagedOkularExe -PathType Leaf)) {
    throw 'Packaging removed bin\okular.exe unexpectedly.'
}

$launcherCmd = @'
@echo off
setlocal
set "ROOT=%~dp0"
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%ROOT%redbeam-okular.ps1" %*
exit /b %ERRORLEVEL%
'@
Set-Content -LiteralPath (Join-Path $stageRoot 'redbeam-okular.cmd') -Value $launcherCmd -Encoding ASCII

$launcherPs1 = @'
# SPDX-License-Identifier: GPL-2.0-or-later
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Exe = Join-Path $Root 'bin\okular.exe'
$LocalData = if ($env:LOCALAPPDATA) { $env:LOCALAPPDATA } else { [System.IO.Path]::GetTempPath() }
$LogDirectory = Join-Path $LocalData 'REDBEAM\logs'
$BootstrapLog = Join-Path $LogDirectory 'bootstrap.log'
New-Item -ItemType Directory -Force -Path $LogDirectory | Out-Null
if ((Test-Path -LiteralPath $BootstrapLog -PathType Leaf) -and
    (Get-Item -LiteralPath $BootstrapLog).Length -ge 2MB) {
    Remove-Item -LiteralPath "$BootstrapLog.1" -Force -ErrorAction SilentlyContinue
    Move-Item -LiteralPath $BootstrapLog -Destination "$BootstrapLog.1"
}
function Write-LaunchLog {
    param([string]$Level, [string]$Message)
    Add-Content -LiteralPath $BootstrapLog -Value "$([DateTime]::UtcNow.ToString('o')) [$Level] $Message" -Encoding UTF8
}
try {
    Write-LaunchLog 'INFO' '--- REDBEAM packaged bootstrap start ---'
    Write-LaunchLog 'INFO' "Executable=$Exe"
    $RequiredFiles = @(
        'bin\okular.exe',
        'bin\redbeamproject.dll',
        'bin\bz2.dll',
        'bin\b2-1.dll',
        'bin\brotlicommon.dll',
        'bin\Qt6Core.dll',
        'bin\KF6Parts.dll',
        'plugins\kf6\parts\okularpart.dll'
    )
    foreach ($RelativePath in $RequiredFiles) {
        $Candidate = Join-Path $Root $RelativePath
        if (-not (Test-Path -LiteralPath $Candidate -PathType Leaf)) {
            Write-LaunchLog 'ERROR' "Missing dependency=$Candidate"
            throw "Required runtime file is missing: $Candidate"
        }
        Write-LaunchLog 'INFO' "Resolved dependency=$Candidate"
    }
    $env:QT_PLUGIN_PATH = Join-Path $Root 'plugins'
    $env:QT_TRANSLATIONS_PATH = Join-Path $Root 'translations'
    Write-LaunchLog 'INFO' "Arguments=$($args -join ' ')"
    & $Exe @args
    $ExitCode = $LASTEXITCODE
    Write-LaunchLog 'INFO' "Process exited. exitCode=$ExitCode"
    exit $ExitCode
} catch {
    Write-LaunchLog 'ERROR' $_.Exception.Message
    Write-Error "REDBEAM launch failed. See $BootstrapLog`n$($_.Exception.Message)"
    exit 1
}
'@
Set-Content -LiteralPath (Join-Path $stageRoot 'redbeam-okular.ps1') -Value $launcherPs1 -Encoding UTF8

$qtConf = @'
[Paths]
Prefix=..
Plugins=plugins
Translations=translations
'@
Set-Content -LiteralPath (Join-Path $stageRoot 'bin\qt.conf') -Value $qtConf -Encoding ASCII

$mcpPackageNote = if ($McpServerRoot) {
    '- redbeam-mcp.cmd starts the bundled MCP companion when Node.js 20 or newer is installed.'
} else {
    ''
}
$visualCppArchitecture = if ($Architecture -eq 'arm64') { 'ARM64' } else { 'x64' }
$packageReadme = @"
# Redbeam Okular Portable Package

This archive contains a portable Windows build of the Redbeam Okular fork.

- Version: $Version
- Architecture: Windows $Architecture
- Packaged: $((Get-Date).ToUniversalTime().ToString('yyyy-MM-dd HH:mm:ss')) UTC

## Run

Extract the ZIP to a writable folder and run redbeam-okular.cmd.
The launcher starts bin\\okular.exe with any command-line arguments you pass.
Startup diagnostics are written to %LOCALAPPDATA%\\REDBEAM\\logs before the
application starts, including failures that occur before Qt can initialize.

## Notes

- This package is portable and does not include project/client data.
- Keep the extracted directory together; Qt/KDE DLLs, plugins, translations, and icons are loaded by relative path.
$mcpPackageNote
- The Microsoft Visual C++ 2015-2022 $visualCppArchitecture runtime is required.
- Redbeam Okular is a KDE Okular fork and preserves the upstream GPL/KDE licensing context.
- If you redistribute this package, include corresponding source availability and license notices as required by the applicable licenses.
"@
Set-Content -LiteralPath (Join-Path $stageRoot 'README-RedbeamOkular.txt') -Value $packageReadme -Encoding UTF8

$repoLicenses = Join-Path $repoRoot 'LICENSES'
if (Test-Path -LiteralPath $repoLicenses -PathType Container) {
    Copy-Item -LiteralPath $repoLicenses -Destination (Join-Path $stageRoot 'LICENSES') -Recurse -Force
}

if ($McpServerRoot) {
    $mcpRootPath = Resolve-FullPath $McpServerRoot
    $mcpRuntime = Join-Path $stageRoot 'mcp\runtime'
    New-Item -ItemType Directory -Force -Path $mcpRuntime | Out-Null

    foreach ($mcpFile in @('index.js', 'smoke.js', 'requirements-optional.txt')) {
        $mcpSource = Join-Path $mcpRootPath $mcpFile
        if (-not (Test-Path -LiteralPath $mcpSource -PathType Leaf)) {
            throw "Missing MCP runtime file: $mcpSource"
        }
        Copy-Item -LiteralPath $mcpSource -Destination (Join-Path $mcpRuntime $mcpFile) -Force
    }

    $runtimeReadmeSource = Join-Path $mcpRootPath 'README.runtime.md'
    if (-not (Test-Path -LiteralPath $runtimeReadmeSource -PathType Leaf)) {
        throw "Missing MCP runtime README: $runtimeReadmeSource"
    }
    Copy-Item -LiteralPath $runtimeReadmeSource -Destination (Join-Path $mcpRuntime 'README.md') -Force

    $sourcePackageJson = Get-Content -LiteralPath (Join-Path $mcpRootPath 'package.json') -Raw | ConvertFrom-Json
    $runtimePackageJson = [ordered]@{
        name = $sourcePackageJson.name
        version = $sourcePackageJson.version
        private = $true
        license = $sourcePackageJson.license
        description = $sourcePackageJson.description
        type = 'commonjs'
        engines = [ordered]@{ node = '>=20' }
        bin = [ordered]@{ 'redbeam-local-mcp-server' = './index.js' }
        scripts = [ordered]@{
            start = 'node index.js'
            smoke = 'node smoke.js'
        }
    }
    $runtimePackageJson |
        ConvertTo-Json -Depth 5 |
        Set-Content -LiteralPath (Join-Path $mcpRuntime 'package.json') -Encoding UTF8

    $mcpLauncher = @'
@echo off
setlocal
where node >nul 2>nul
if errorlevel 1 (
  echo Node.js 20 or newer is required to run the Redbeam MCP server.
  exit /b 1
)
for /f "tokens=1 delims=." %%V in ('node -p "process.versions.node"') do set "NODE_MAJOR=%%V"
if not defined NODE_MAJOR (
  echo Could not determine the installed Node.js version.
  exit /b 1
)
if %NODE_MAJOR% LSS 20 (
  echo Node.js 20 or newer is required to run the Redbeam MCP server.
  exit /b 1
)
node "%~dp0mcp\runtime\index.js"
'@
    Set-Content -LiteralPath (Join-Path $stageRoot 'redbeam-mcp.cmd') -Value $mcpLauncher -Encoding ASCII
}

Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'install-redbeam.ps1') -Destination (Join-Path $outDirPath 'install-redbeam.ps1') -Force

$buildIdentity = [ordered]@{
    version = $Version
    architecture = $Architecture
    okularPartSha256 = (Get-FileHash -LiteralPath (Join-Path $stageRoot 'plugins\kf6\parts\okularpart.dll') -Algorithm SHA256).Hash
    sourceCommit = $sourceCommit
    packagedUtc = (Get-Date).ToUniversalTime().ToString('o')
    approvedGenerators = @('kimgio (PNG/JPEG)', 'poppler (PDF)', 'tiff (TIFF)')
}
$buildIdentity |
    ConvertTo-Json |
    Set-Content -LiteralPath (Join-Path $stageRoot 'BUILD-IDENTITY.json') -Encoding UTF8

$forbiddenPackageFiles = @(Get-ChildItem -LiteralPath $stageRoot -File -Recurse -Force |
    Where-Object {
        $_.Name -ieq 'redbeam-okular-bridge.json' -or
        $_.Name -match '^\.env($|\.)' -or
        $_.Extension -match '^\.(pdf|pdb|log|tmp|bak|jsonl)$'
    })
if ($forbiddenPackageFiles.Count) {
    throw "Forbidden files reached the package stage: $($forbiddenPackageFiles.FullName -join ', ')"
}
$privatePathMatches = @(Get-ChildItem -LiteralPath $stageRoot -File -Recurse -Force |
    Where-Object { $_.Extension -match '^\.(txt|md|json|ini|conf|cfg|xml|csv|js|cmd|ps1)$' } |
    Select-String -Pattern '[A-Za-z]:[\\/]+Users[\\/]' -ErrorAction SilentlyContinue)
if ($privatePathMatches.Count) {
    throw "Private user paths reached the package stage: $($privatePathMatches.Path -join ', ')"
}

$componentSizes = @()
foreach ($component in Get-ChildItem -LiteralPath $stageRoot -Force) {
    # Wrap the whole conditional: PowerShell 5.1 unwraps a single-element
    # array emitted from an if-expression, which left a scalar FileInfo here
    # for any single-file top-level component and broke .Count under
    # StrictMode.
    $componentFiles = @(if ($component.PSIsContainer) {
        Get-ChildItem -LiteralPath $component.FullName -File -Recurse -Force
    } else {
        $component
    })
    $componentSizes += [ordered]@{
        component = $component.Name
        files = $componentFiles.Count
        bytes = [long](($componentFiles | Measure-Object -Property Length -Sum).Sum)
    }
}
$allStagedFiles = @(Get-ChildItem -LiteralPath $stageRoot -File -Recurse -Force)
$baselinePortableBytes = 400802720
$sizeReport = [ordered]@{
    baselinePortableBytes = $baselinePortableBytes
    baselineNote = 'Pre-consolidation portable archive observed before the focused generator/package allowlist.'
    stagedFiles = $allStagedFiles.Count
    stagedBytes = [long](($allStagedFiles | Measure-Object -Property Length -Sum).Sum)
    approvedGenerators = @('okularGenerator_kimgio.dll', 'okularGenerator_poppler.dll', 'okularGenerator_tiff.dll')
    components = $componentSizes
}
$sizeReport |
    ConvertTo-Json -Depth 5 |
    Set-Content -LiteralPath (Join-Path $stageRoot 'PACKAGE-SIZE-REPORT.json') -Encoding UTF8

$runtimeManifestPath = Join-Path $stageRoot 'RUNTIME-FILE-MANIFEST.csv'
Get-ChildItem -LiteralPath $stageRoot -File -Recurse -Force |
    Where-Object { $_.FullName -ne $runtimeManifestPath } |
    Sort-Object FullName |
    ForEach-Object {
        [pscustomobject]@{
            Path = $_.FullName.Substring($stageRoot.Length + 1).Replace('\', '/')
            Bytes = $_.Length
            SHA256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
        }
    } |
    Export-Csv -LiteralPath $runtimeManifestPath -NoTypeInformation -Encoding UTF8

if (Test-Path -LiteralPath $zipPath) {
    Remove-Item -LiteralPath $zipPath -Force
}
if (Test-Path -LiteralPath $checksumPath) {
    Remove-Item -LiteralPath $checksumPath -Force
}

Push-Location $stageParent
try {
    Compress-Archive -Path $packageName -DestinationPath $zipPath -CompressionLevel Optimal -Force
} finally {
    Pop-Location
}

$hash = Get-FileHash -LiteralPath $zipPath -Algorithm SHA256
"$($hash.Hash)  $(Split-Path -Leaf $zipPath)" | Set-Content -LiteralPath $checksumPath -Encoding ASCII

$sourceArchivePath = Join-Path $outDirPath "$packageName-source.zip"
$sourceChecksumPath = "$sourceArchivePath.sha256"
if (Test-Path -LiteralPath $sourceArchivePath) { Remove-Item -LiteralPath $sourceArchivePath -Force }
& git -C $repoRoot archive --format=zip --output=$sourceArchivePath HEAD
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $sourceArchivePath -PathType Leaf)) {
    throw 'Could not create the corresponding REDBEAM source archive from the release commit.'
}
$sourceHash = Get-FileHash -LiteralPath $sourceArchivePath -Algorithm SHA256
"$($sourceHash.Hash)  $(Split-Path -Leaf $sourceArchivePath)" | Set-Content -LiteralPath $sourceChecksumPath -Encoding ASCII

$archiveBytes = (Get-Item -LiteralPath $zipPath).Length
if ($archiveBytes -ge $baselinePortableBytes) {
    throw "The focused package is not smaller than the 400,802,720-byte baseline. Produced $archiveBytes bytes."
}
$publishedSizeReport = [ordered]@{
    baselinePortableBytes = $baselinePortableBytes
    focusedPortableBytes = $archiveBytes
    reductionBytes = $baselinePortableBytes - $archiveBytes
    reductionPercent = [Math]::Round((($baselinePortableBytes - $archiveBytes) / $baselinePortableBytes) * 100, 2)
    stagedFiles = $sizeReport.stagedFiles
    stagedBytes = $sizeReport.stagedBytes
    approvedGenerators = $sizeReport.approvedGenerators
    components = $sizeReport.components
}
$publishedSizeReportPath = "$zipPath.size-report.json"
$publishedSizeReport | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath $publishedSizeReportPath -Encoding UTF8

Remove-Item -LiteralPath $stageRoot -Recurse -Force
if ((Test-Path -LiteralPath $stageParent) -and -not (Get-ChildItem -LiteralPath $stageParent -Force)) {
    Remove-Item -LiteralPath $stageParent -Force
}

Write-Host "Created $zipPath"
Write-Host "Created $checksumPath"
Write-Host "Created $publishedSizeReportPath"
Write-Host "Created $sourceArchivePath"
Write-Host "Created $sourceChecksumPath"
