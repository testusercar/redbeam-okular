# Building Redbeam Okular on Windows

Redbeam Okular uses KDE Craft for Windows builds.

## Architectures

- x64: Visual Studio 2022 `amd64`, Craft ABI `windows-cl-msvc2022-x86_64`
- ARM64: Visual Studio 2022 `arm64`, Craft ABI `windows-cl-msvc2022-arm64`

## Build

From the repository root:

```powershell
.\packaging\windows\invoke-craft.ps1 -Architecture x64 -CraftRoot C:\CraftRootX64 -CraftArgs @('-i','--compile','--install','--qmerge','kde/applications/okular')
.\packaging\windows\invoke-craft.ps1 -Architecture arm64 -CraftRoot C:\CraftRootArm64 -CraftArgs @('-i','--compile','--install','--qmerge','kde/applications/okular')
```

The Craft root must be bootstrapped separately for the target architecture. Configure Craft so `kde/applications/okular` uses this repository as its local source tree.

## Portable packages

After a successful qmerge:

```powershell
.\packaging\windows\package-portable.ps1 -Architecture x64 -CraftRoot C:\CraftRootX64 -OutDir .\artifacts -Version 0.1.0-preview
.\packaging\windows\package-portable.ps1 -Architecture arm64 -CraftRoot C:\CraftRootArm64 -OutDir .\artifacts -Version 0.1.0-preview
```

The script writes a portable ZIP plus `.sha256` checksum.
