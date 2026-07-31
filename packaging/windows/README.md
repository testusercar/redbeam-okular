# Windows packaging for Redbeam Okular

This directory contains a small, public-safe packaging layer for the Redbeam Okular Windows fork.

The supported first release format is a **portable ZIP** built from a KDE Craft runtime that has already been built and qmerged. Installer technologies such as NSIS or Inno Setup can be added later.

## Supported Windows architectures

- Windows x64 (`x64`)
- Windows ARM64 (`arm64`)

ARM64 support is intended for native Windows on Arm systems. At the time this packaging layer was added, ARM64 builds had been validated in a local Craft environment but depended on local Craft patches; see [../../REDBEAM_RELEASE_NOTES.md](../../REDBEAM_RELEASE_NOTES.md) for reproducibility caveats. x64 packaging is supported by the scripts and workflow, but local x64 binaries should not be advertised unless an x64 Craft build has actually been produced.

## Source tree scope

For a public repository, publish this `okular-redbeam` source tree only. Do not publish parent project directories, local build roots, downloaded Craft caches, private documents, or generated client data.

## Prerequisites

1. Windows 11 or Windows 10 for x64; Windows 11 on Arm for ARM64.
2. PowerShell 7 or Windows PowerShell 5.1.
3. Python and Microsoft Visual Studio with the **Desktop development with C++** workload.
4. KDE Craft installed and initialized for the target architecture.
5. A completed Okular build installed/qmerged into a CraftRoot that contains `bin\okular.exe`.

KDE Craft setup changes over time. Follow the official KDE Craft documentation first:

- <https://develop.kde.org/docs/getting-started/building/craft/>

## Build with KDE Craft

From a Craft shell, build this fork from the repository checkout. Exact blueprint details may change as the public repository evolves, but the intended flow is:

```powershell
# Inside an initialized Craft environment for the target architecture.
cd C:\path\to\redbeam-okular
craft --compile --install --qmerge okular
```

If using a custom Craft blueprint while the public repository is new, point the blueprint source directory at this checkout and keep the blueprint outside the published source tree unless it is generalized and reviewed for public release.

## Package a portable ZIP

After Craft has produced a qmerged runtime, run:

```powershell
# x64 example
.\packaging\windows\package-portable.ps1 `
  -Architecture x64 `
  -CraftRoot C:\CraftRoot `
  -OutDir .\artifacts `
  -Version 0.1.0-alpha.1

# ARM64 example
.\packaging\windows\package-portable.ps1 `
  -Architecture arm64 `
  -CraftRoot C:\CraftRootArm64 `
  -OutDir .\artifacts `
  -Version 0.1.0-alpha.1 `
  -McpServerRoot ..\redbeam-mcp-server `
  -ExpectedOkularPartSha256 <verified-build-sha256>
```

The script creates:

- `RedbeamOkular-<version>-windows-<architecture>.zip`
- `RedbeamOkular-<version>-windows-<architecture>.zip.sha256`
- `install-redbeam.ps1`

The package includes launchers, runtime folders required by Qt/KDE applications, upstream license files from `LICENSES/`, and a README inside the ZIP. It deliberately excludes build roots, downloads, caches, logs, source directories, and development metadata.

When `-McpServerRoot` is supplied, the production MCP runtime and launcher are
included. The mutating E2E harness and regression-test sources remain outside
the production ZIP. `-ExpectedOkularPartSha256` pins the package to a build that
has already passed acceptance testing.

## Install a portable ZIP

For a per-user install:

```powershell
.\packaging\windows\install-redbeam.ps1 -ZipPath .\artifacts\RedbeamOkular-0.1.0-alpha.1-windows-x64.zip
```

Keep the `.zip.sha256` file beside the ZIP. The installer refuses to replace an
existing installation unless both the archive checksum and every entry in the
embedded runtime manifest validate successfully.

By default the installer expands the ZIP to:

```text
%LOCALAPPDATA%\Programs\RedbeamOkular
```

It also creates a Desktop shortcut unless `-NoShortcut` is passed.

Custom install directory:

```powershell
.\packaging\windows\install-redbeam.ps1 `
  -ZipPath .\artifacts\RedbeamOkular-0.1.0-alpha.1-windows-arm64.zip `
  -InstallDir "$env:LOCALAPPDATA\Programs\RedbeamOkularArm64"
```

## Public release checklist

Before attaching ZIPs to a public GitHub release:

1. Confirm the repository contains no private paths, client names, documents, logs, caches, or generated reports.
2. Run `git diff --check`.
3. Run targeted string searches across new release/packaging files.
4. Verify `bin\okular.exe` starts from the extracted ZIP on a clean machine or VM for the matching architecture.
5. Publish source availability and licensing notes consistent with KDE Okular and the GPL-covered code in this fork.
