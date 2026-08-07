# REDBEAM settings consolidation and focused-build ledger

This document is the implementation and removal ledger for the REDBEAM desktop settings work. It applies only to the native `okular-redbeam` product.

## Product boundary

- Application Settings are global, reversible preferences. Project, document, page, scale, estimate, scope, calculation, panel, and temporary window state stay in their owning workspaces.
- The supported in-app viewer formats are PDF, PNG, JPEG, and TIFF. Other files remain project references and open in their Windows-associated application.
- Source documents, takeoff calculations, project data, recent projects, and credentials are outside every preference reset.
- Credentials remain behind the provider adapters and Windows Credential Manager. The settings registry never stores credential material.

## Settings implementation

`RedbeamSettingsService` is the application-owned boundary. Its descriptor registry supplies stable IDs, categories, labels, descriptions, aliases, types, defaults, ranges or choices, and explicit-action policy. The same registry drives the ten pages, search, validation, category reset, global reset, and registry tests.

Canonical values are stored under `Redbeam/AppSettings`. Schema version 1 performs one idempotent migration of retained Okular/KConfig and REDBEAM provider values. Old keys are read or mirrored where the retained viewer still consumes them, but they are never removed. Presentation, editor/source-sync, speech, backend selection, tab, signing-authoring, and other retired preferences are not migrated.

The project shell exposes `openSettings(categoryId, settingId)` and `returnToWorkspace()`. Settings replaces the central route while retaining the project widget in memory. The shell records and restores the exact central widget, focused control, left sidebar, right workspace, and bottom workspace visibility. Viewer page, scroll, and panel state are therefore not reconstructed. A Context Window forwards `Ctrl+,` to its owning Project Window.

Global changes are emitted immediately and broadcast to all open Project and Context Window viewers. A failed settings sync rolls the attempted value back and the Settings page displays an inline error. Provider authentication, sign-out, diagnostics, Windows display settings, license viewing, and global resets remain explicit actions.

Keyboard overrides are keyed by stable action IDs. Defaults are captured before startup overrides are applied, so overrides survive restart while reset still restores the real application default. The editor detects active conflicts before saving.

## De-bloating evidence ledger

| Feature family | Product disposition | Build/package evidence | Rollback and source-removal status |
|---|---|---|---|
| PDF | Retained, including forms, attachments, printing, and inspection of existing signatures | Focused generator list requires `okularGenerator_poppler`; application MIME metadata claims only PDF for this generator | Retained |
| PNG and JPEG | Retained | Focused list requires `okularGenerator_kimgio`; metadata narrowed to PNG/JPEG | Retained |
| TIFF | Retained | Focused list requires `okularGenerator_tiff`; TIFF generator test remains enabled | Retained |
| Presentation/slideshow and presentation drawing | Hidden from menus, toolbars, command search, settings, and REDBEAM routes | Focused compile definition marks the product surface; no presentation metadata or mobile application is installed | Source remains for the one-release rollback window; deletion candidate after focused package/manual Full Screen regression evidence |
| Text to speech | Removed from normal workflows | Focused configure does not discover or link Qt TextToSpeech; package rejects its DLL | Source is excluded from the target and is a deletion candidate after package audit |
| PDF JavaScript | Disabled | Focused configure does not discover or link Qt QML; JavaScript tests are excluded; package rejects QML/Quick DLLs and does not copy the QML tree | Executor source remains for rollback; deletion candidate after supported PDF/form fixtures pass |
| Embedded audio/video | Disabled | Focused configure does not discover or link Phonon; package rejects Phonon and media-backend artifacts | Viewer glue source remains for rollback; deletion candidate after attachment/form/signature inspection regression |
| Share and online integrations | Removed from normal workflows | Focused configure does not discover or link KF Purpose; package rejects Purpose DLLs | Source guarded by the existing feature switch; deletion candidate after menu/action audit |
| External editor and source-sync/LaTeX | Removed from REDBEAM routes and settings migration | Actions/preferences are hidden and no focused Settings descriptor exists | Shared upstream source remains for rollback; deletion candidate after command-palette and CLI audit |
| Digital-signature creation and certificate management | Hidden and unreachable; passive signature status stays | Focused action policy is reapplied after every UI merge; unsigned-field clicks and context actions cannot start signing; authoring fixtures are omitted while passive inspection remains | Shared inspection/authoring source is intentionally retained until passive-inspection separation is proven |
| Annotation/drawing editors | Replaced by curated takeoff preset entry points | Legacy editor actions and XML rows are hidden; deep links route to Takeoff Defaults | Underlying editor source remains a deletion candidate until every shipped preset is regression-tested |
| XPS, DVI, fax, comic, FictionBook, text, PostScript, DjVu, EPUB, Markdown, Mobipocket, and other generators | Unsupported | Focused generator CMake returns after Poppler, KImageIO, and TIFF; the Windows test loads exactly those three runtime modules; packaging fails on any additional generator DLL | Source directories remain for rollback until a focused portable archive passes supported fixtures and clean-machine installation |
| Mobile targets | Unsupported | Focused configure forces desktop-only; package omits QML and rejects mobile assets | Source remains upstream-compatible but cannot enter a focused build/package |
| Development/Craft artifacts | Unsupported in release | Portable packaging removes development trees and executables, rejects `.craft_autoremove`, and writes a SHA-256 runtime manifest | Not applicable |

Source deletion is deliberately gated by the plan's “disable and prove” stage. A source family must not be deleted merely because its UI is hidden. The evidence above identifies the remaining deletion candidates; a passing focused portable archive, supported-format regression suite, license/notice audit, and clean-machine pilot are the required proof for the irreversible removal pass.

## Package acceptance evidence

The portable packager enforces the exact three-generator allowlist, architecture, optional verified `okularpart.dll` hash, mobile/QML exclusion, disabled-feature DLL exclusion, development-tool exclusion, stale Craft-file exclusion, private-path scan, license copying, per-file SHA-256 manifest, archive SHA-256, and component-level size report.

The recorded pre-consolidation baseline is 400,802,720 bytes. Packaging writes `*.zip.size-report.json` and fails unless the resulting archive is smaller. This is a comparison gate, not an arbitrary target.

## Automated coverage

- `redbeamsettingstest`: registry defaults, validation, persistence, signals, resets, migration idempotence, legacy-key preservation, failure rollback, and shortcut persistence/reset.
- `redbeamsettingspagetest`: ten accessible categories, distinct scroll pages, alias search, deep links/highlight, session scroll retention, command table, and Back navigation.
- `mainshelltest`: Settings route, 960 by 640 minimum, deep link, hidden docks, and exact workspace/dock/focus restoration.
- `generatorstest`: exactly Poppler, KImageIO, and TIFF in focused builds.
- Existing PDF, image, forms, attachments/signatures, printing, bookmarks/search, annotation, takeoff, scale, project, and packaging suites remain the regression boundary.

Manual release sign-off is still required at Windows 100%, 125%, 150%, and 200% display scaling and on a clean machine. Package-generation evidence is recorded by the package manifest and size report rather than committed from a developer-specific Craft root.
