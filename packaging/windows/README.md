# Windows packaging for Redbeam Okular

This directory contains a small, public-safe packaging layer for the Redbeam Okular Windows fork.

The internal pilot release format is a **signed MSIX installer** built from a KDE Craft runtime that has already been built and qmerged. The portable ZIP remains available as a diagnostic and recovery artifact, but it is not the production pilot handoff.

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
  -McpServerRoot .\redbeam-mcp-server `
  -ExpectedOkularPartSha256 <verified-build-sha256>
```

The script creates:

- `RedbeamOkular-<version>-windows-<architecture>.zip`
- `RedbeamOkular-<version>-windows-<architecture>.zip.sha256`
- `RedbeamOkular-<version>-windows-<architecture>.zip.size-report.json`
- `RedbeamOkular-<version>-windows-<architecture>-source.zip`
- `RedbeamOkular-<version>-windows-<architecture>-source.zip.sha256`
- `install-redbeam.ps1`

The package uses an audited desktop runtime-root allowlist and includes launchers, the Qt/KDE runtime, inherited Craft dependency notices under `share/licenses`, upstream license files from `LICENSES/`, and a README inside the ZIP. A corresponding-source archive and checksum are published beside the runtime archive. It deliberately excludes QML/mobile trees, build roots, downloads, caches, logs, source directories, and development metadata. Packaging fails unless the generator directory contains exactly Poppler PDF, KImageIO PNG/JPEG, and TIFF; it also fails on stale Craft autoremove files, development executables, or disabled JavaScript, speech, sharing, and media runtime DLLs. The size report compares the archive and top-level components with the recorded 400,802,720-byte pre-consolidation baseline, and packaging fails if the focused archive is not smaller.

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

## Build the signed internal-pilot installer

Install the organization code-signing certificate, including its private key,
in `CurrentUser\My`. Its subject must exactly match the Publisher passed to the
script. Then run:

```powershell
.\packaging\windows\package-msix.ps1 `
  -Architecture x64 `
  -CraftRoot C:\CraftRoot `
  -OutDir .\artifacts `
  -PackageVersion 0.1.0.0 `
  -Publisher 'CN=MAXXiT Group' `
  -CertificateThumbprint <40-character-thumbprint> `
  -McpServerRoot .\redbeam-mcp-server `
  -ExpectedOkularPartSha256 <verified-build-sha256>
```

The script refuses to produce the production-named MSIX when the certificate
is missing, expired, lacks a private key, or does not match the manifest. It
packages with the Windows SDK, signs with SHA-256, verifies the signature, and
writes a SHA-256 checksum beside the installer. Keep updates manual during the
pilot by distributing a newly signed MSIX only after the release checklist.

Run the automated release gates before clean-machine testing:

```powershell
.\packaging\windows\validate-internal-pilot.ps1 `
  -BuildDir ..\..\build-slice1 `
  -McpServerRoot .\redbeam-mcp-server `
  -Architecture x64 `
  -MsixPath .\artifacts\RedbeamOkular-0.1.0.0-windows-x64.msix
```

The validation report keeps automated results separate from the required
manual clean-machine, accessibility, high-DPI, multi-monitor, migration-copy,
and field-workflow sign-offs.

## Diagnostics and local launching

REDBEAM writes rotating application diagnostics to:

```text
%LOCALAPPDATA%\REDBEAM\logs\redbeam.log
```

The Windows launchers also write `bootstrap.log` in that folder before the
application process starts. This makes missing DLLs and other loader failures
diagnosable even when Windows rejects the executable before Qt can initialize.
Inside REDBEAM, use **Help > Open REDBEAM Diagnostics Folder** to open the log
location.

For an unmerged local build, use the dependency-preflighting development
launcher:

```powershell
.\packaging\windows\launch-redbeam-dev.ps1 `
  -BuildDir .\build-slice1 `
  -CraftRoot C:\CraftRoot
```

For deterministic MCP-driven screenshots that must not open a desktop window,
launch the same build on Qt's offscreen platform:

```powershell
.\packaging\windows\launch-redbeam-dev.ps1 `
  -BuildDir .\build-slice1 `
  -Headless `
  -ApplicationArguments 'C:\path\to\project'
```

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
