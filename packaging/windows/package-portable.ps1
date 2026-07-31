# SPDX-License-Identifier: GPL-2.0-or-later
<#
.SYNOPSIS
    Create a portable Redbeam Okular ZIP from a qmerged KDE Craft runtime.

.DESCRIPTION
    This script packages an already-built, qmerged CraftRoot runtime. It does
    not build Okular and does not download dependencies. The input CraftRoot is
    expected to contain bin\okular.exe plus the runtime DLLs, plugins, QML,
    translations, icons, and configuration files installed by KDE Craft.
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

# Runtime-oriented top-level entries used by KDE/Qt applications on Windows.
# Deliberately omit build/download/cache/source/development roots.
$runtimeEntries = @(
    'bin',
    'lib',
    'libexec',
    'plugins',
    'qml',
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

# Keep useful root-level runtime config files if Craft produced them.
foreach ($fileName in @('qt.conf', 'prefix.bat', 'prefix.ps1')) {
    $source = Join-Path $craftRootPath $fileName
    if (Test-Path -LiteralPath $source -PathType Leaf) {
        Copy-Item -LiteralPath $source -Destination (Join-Path $stageRoot $fileName) -Force
    }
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

$stagedOkularExe = Join-Path $stageRoot 'bin\okular.exe'
if (-not (Test-Path -LiteralPath $stagedOkularExe -PathType Leaf)) {
    throw 'Packaging removed bin\okular.exe unexpectedly.'
}

$launcherCmd = @'
@echo off
setlocal
set "ROOT=%~dp0"
set "QT_PLUGIN_PATH=%ROOT%plugins"
set "QML2_IMPORT_PATH=%ROOT%qml"
set "QT_TRANSLATIONS_PATH=%ROOT%translations"
start "" "%ROOT%bin\okular.exe" %*
'@
Set-Content -LiteralPath (Join-Path $stageRoot 'redbeam-okular.cmd') -Value $launcherCmd -Encoding ASCII

$launcherPs1 = @'
# SPDX-License-Identifier: GPL-2.0-or-later
$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Exe = Join-Path $Root 'bin\okular.exe'
if (-not (Test-Path -LiteralPath $Exe -PathType Leaf)) {
    throw "Could not find $Exe"
}
$env:QT_PLUGIN_PATH = Join-Path $Root 'plugins'
$env:QML2_IMPORT_PATH = Join-Path $Root 'qml'
$env:QT_TRANSLATIONS_PATH = Join-Path $Root 'translations'
& $Exe @args
exit $LASTEXITCODE
'@
Set-Content -LiteralPath (Join-Path $stageRoot 'redbeam-okular.ps1') -Value $launcherPs1 -Encoding UTF8

$qtConf = @'
[Paths]
Prefix=..
Plugins=plugins
Qml2Imports=qml
Translations=translations
'@
Set-Content -LiteralPath (Join-Path $stageRoot 'bin\qt.conf') -Value $qtConf -Encoding ASCII

$mcpPackageNote = if ($McpServerRoot) {
    '- redbeam-mcp.cmd starts the bundled MCP companion when Node.js 20 or newer is installed.'
} else {
    ''
}
$packageReadme = @"
# Redbeam Okular Portable Package

This archive contains a portable Windows build of the Redbeam Okular fork.

- Version: $Version
- Architecture: Windows $Architecture
- Packaged: $((Get-Date).ToUniversalTime().ToString('yyyy-MM-dd HH:mm:ss')) UTC

## Run

Extract the ZIP to a writable folder and run redbeam-okular.cmd.
The launcher starts bin\\okular.exe with any command-line arguments you pass.

## Notes

- This package is portable and does not include project/client data.
- Keep the extracted directory together; Qt/KDE DLLs, plugins, translations, and icons are loaded by relative path.
$mcpPackageNote
- The Microsoft Visual C++ 2015-2022 ARM64 runtime is required.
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
    packagedUtc = (Get-Date).ToUniversalTime().ToString('o')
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

Remove-Item -LiteralPath $stageRoot -Recurse -Force
if ((Test-Path -LiteralPath $stageParent) -and -not (Get-ChildItem -LiteralPath $stageParent -Force)) {
    Remove-Item -LiteralPath $stageParent -Force
}

Write-Host "Created $zipPath"
Write-Host "Created $checksumPath"
