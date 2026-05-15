param(
    [ValidateSet('x64','arm64')]
    [string]$Architecture = 'x64',
    [string]$CraftRoot = $(if ($Architecture -eq 'arm64') { 'C:\CraftRootArm64' } else { 'C:\CraftRootX64' }),
    [string[]]$CraftArgs
)

$ErrorActionPreference = 'Stop'
$vcArch = if ($Architecture -eq 'arm64') { 'arm64' } else { 'amd64' }
$vcvars = 'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvarsall.bat'
if (!(Test-Path $vcvars)) { $vcvars = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat' }
if (!(Test-Path $vcvars)) { throw 'Could not find Visual Studio 2022 vcvarsall.bat.' }
$craft = Join-Path $CraftRoot 'craft\bin\craft.py'
if (!(Test-Path $craft)) { throw "Craft not found at $craft" }
$python = (Get-Command python -ErrorAction SilentlyContinue).Source
if (!$python) { throw 'python not found in PATH.' }

$env:MSYSTEM = ''
$env:MSYS = ''
$env:CHERE_INVOKING = ''
$env:MSYS2_PATH_TYPE = ''
$env:PATH = $env:PATH.Replace('C:\Program Files\Git\usr\bin;', '')
$env:PATH = $env:PATH.Replace('C:\Program Files\Git\clangarm64\bin;', '')

$argText = ($CraftArgs | ForEach-Object { '"' + ($_ -replace '"','\"') + '"' }) -join ' '
$cmd = "call `"$vcvars`" $vcArch && `"$python`" `"$craft`" $argText"
cmd.exe /d /s /c $cmd
exit $LASTEXITCODE
