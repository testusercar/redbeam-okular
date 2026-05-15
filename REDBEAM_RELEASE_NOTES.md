# Redbeam Okular Preview Release Notes

This preview build focuses on Windows PDF takeoff workflows.

## Included Redbeam features

- Scope-oriented takeoff sidebar and HUD.
- Calibrated area and dimension annotations.
- Panel, baffle, baffle cassette, and plank quantity summaries.
- Panel half/full layout classification based on fixed module geometry.
- Redbeam takeoff export report PDF and TSV sidecar.

## Known caveats

- The takeoff export report renders relevant drawing pages as raster pages inside the generated PDF; it is not yet a byte-preserving PDF page extraction/merge.
- Packages are unsigned unless a release explicitly says otherwise, so Windows SmartScreen may warn on first launch.
- Portable ZIPs are the first supported install path. MSI/MSIX/NSIS installers can follow later.
