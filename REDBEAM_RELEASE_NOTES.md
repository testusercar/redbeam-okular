# Redbeam Okular alpha release notes

These notes are intended for early public GitHub releases of the Redbeam Okular fork.

## Project status

Redbeam Okular is an alpha-stage fork of KDE Okular with construction-focused Redbeam functionality layered onto the desktop viewer. It is not affiliated with, endorsed by, or supported by KDE e.V. or the upstream Okular maintainers.

Upstream Okular remains the document viewing foundation. Redbeam-specific work focuses on takeoff, scale, measurement, sidecar data, reporting, and related construction workflows.

## Licensing and source obligations

Okular is KDE software with GPL/KDE licensing context. This fork preserves upstream license files and notices. If binaries are distributed, provide corresponding source code and license information as required by the applicable licenses.

Do not remove the `LICENSES/` directory or upstream copyright notices from source or packaged releases.

## Windows packages

The first supported release format is a portable ZIP for Windows:

- Windows x64
- Windows ARM64

The ZIP format is intentionally simple: extract it and run `redbeam-okular.cmd`, or use `packaging/windows/install-redbeam.ps1` for a per-user install under `%LOCALAPPDATA%\Programs\RedbeamOkular` with an optional Desktop shortcut.

Installer technologies such as NSIS, Inno Setup, MSIX, or store distribution may be added later.

## ARM64 caveat

Native Windows ARM64 packaging is supported by the packaging scripts and GitHub Actions matrix. At the time these release assets were added, ARM64 builds had worked in a local KDE Craft environment but depended on local Craft patches. Public ARM64 reproducibility should be revalidated in clean CI before treating ARM64 artifacts as generally available.

## x64 caveat

The packaging layer supports x64. Do not claim that x64 release binaries exist until a clean x64 KDE Craft build has been completed and verified.

## Generated report PDF caveat

Generated report PDF export is currently alpha quality. In particular, raster page export may not preserve every vector/PDF detail with the fidelity expected from a final construction deliverable workflow. Review generated reports before external use.

## Data and privacy

Public source and release packages must not include client drawings, sidecar data, generated client reports, local logs, local Craft caches, or private build paths. Release ZIPs should contain only application runtime files, launchers, license notices, and package documentation.

## Recommended installation path

Portable ZIP releases can be installed per user under:

```text
%LOCALAPPDATA%\Programs\RedbeamOkular
```

Users who need stricter provenance or customization should build from source using KDE Craft and the instructions in [packaging/windows/README.md](packaging/windows/README.md).
