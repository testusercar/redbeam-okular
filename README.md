# Redbeam Okular

Redbeam Okular is a construction takeoff-focused fork of [KDE Okular](https://invent.kde.org/graphics/okular). It keeps Okular's PDF viewing foundation and adds Redbeam tools for calibrated measurements, scoped ceiling takeoffs, panel/baffle/plank quantity workflows, scope overlays, and export reporting.

> This project is not official KDE Okular and is not endorsed by KDE e.V. unless explicitly stated.

## Current status

This is an early public preview of a Redbeam-focused Okular fork for Windows. The current priority is Windows PDF takeoff workflows.

Supported packaging targets:

- Windows x64 portable package
- Windows ARM64 portable package

The preferred install path is a portable ZIP from GitHub Releases. Installer packaging can be added after the portable packages are stable and signed.

## Install from a release

1. Download the ZIP matching your system architecture:
   - `Redbeam-Okular-<version>-windows-x64-portable.zip`
   - `Redbeam-Okular-<version>-windows-arm64-portable.zip`
2. Extract it to a folder you control.
3. Run `Redbeam Okular.cmd` from the extracted folder, or run `bin\okular.exe` directly.

Optional user-local install:

```powershell
powershell -ExecutionPolicy Bypass -File .\packaging\windows\install-redbeam.ps1 -ZipPath .\Redbeam-Okular-<version>-windows-x64-portable.zip
```

## Build/package docs

- [Windows build instructions](docs/BUILD_WINDOWS.md)
- [Release process](docs/RELEASE.md)
- [License compliance](docs/LICENSE_COMPLIANCE.md)
- [Publication checklist](docs/PUBLICATION_CHECKLIST.md)

## License and attribution

Redbeam Okular is a fork/distribution of KDE Okular. Source files retain their upstream SPDX license headers. License texts are in [`LICENSES/`](LICENSES/).

Binary releases include Qt, KDE Frameworks, Poppler, and other dependencies as packaged by KDE Craft. See [NOTICE.md](NOTICE.md) and [docs/LICENSE_COMPLIANCE.md](docs/LICENSE_COMPLIANCE.md).
