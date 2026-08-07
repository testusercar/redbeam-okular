# REDBEAM Slice 1 Implementation Status

Status: Implemented and focused tests passing  
Applies to: `okular-redbeam` only  
Completed: July 31, 2026

## 1. Outcome

The first project-foundation slice is implemented in the working Okular-based application.

A user can open an ordinary folder as a REDBEAM project. The application creates project identity and catalog data under `.redbeam`, keeps the project open independently of any one PDF, presents project navigation on the left, and opens selected PDFs through the existing Okular Part. Opening a second project creates another full project window. Attempting to open a project that is already owned by another window focuses the existing window.

No scope, calculation, markup, HUD, MCP, Chat, agent, or report implementation was moved in this slice.

## 2. Delivered Behavior

### Project entry and switching

- Startup Home uses **Open Project Folder** and lists recent projects rather than recent documents.
- **File > Open Project Folder** is available with `Ctrl+Shift+O`.
- each full window owns at most one project;
- opening another project from an occupied window creates another full window;
- duplicate project ownership is prevented by a canonical-path registry;
- the project remains active when its last document is closed.

### Project persistence

- `.redbeam/project.json` is created atomically and preserves project identity across reopen;
- migration 1 creates the SQLite metadata, migration, and document-catalog tables;
- normal local projects use `.redbeam/project.db` as the live database;
- cloud-safe projects use a local active database and publish a closed `.redbeam/project.db` portable snapshot;
- WAL, foreign keys, transactions, busy timeouts, checkpointing, and atomic snapshot replacement are enabled where appropriate;
- an externally changed portable cloud snapshot is detected rather than silently merged.

The existing Okular application host remains in place; this slice did not introduce a redundant second application shell merely to satisfy the provisional `RedbeamApplication` class name in the plan.

### Document catalog and left navigation

- files under the selected project root are cataloged without cataloging `.redbeam` itself;
- source files are opened read-only only when a bounded fingerprint is needed;
- locally available files up to 128 MB receive SHA-256 content fingerprints in the initial pass;
- exact copies retain distinct paths and document IDs but share a fingerprint;
- exact copies collapse into one expandable item in smart views and remain visible at their real paths in **All Files**;
- a renamed file keeps its REDBEAM document ID when its content can be matched;
- missing, online-only, downloading, unavailable, current, draft, and superseded states have storage/UI support;
- smart views cover Current Work, Drawings and Issues, Specifications and Decisions, Deliverables, References, and All Files;
- only PDFs are opened in the existing viewer during this slice.

### Source boundary

- navigation-opened documents are checked against the active project root;
- the catalog does not write to source PDFs;
- focused tests compare source hashes before and after project creation/cataloging;
- the confidential 44 Wall Street project was not opened through the new writable project path and still has no `.redbeam` folder from this implementation work.

## 3. Verification

The final Windows build completed for:

- the project library and project-store test;
- the Okular/REDBEAM application executable;
- the main shell test executable;
- the annotation-toolbar test executable.

Focused automated results:

- `RedbeamProjectTest`: 8 passed, 0 failed;
- `MainShellTest::testRedbeamProjectFolderSlice`: 3 passed, 0 failed including setup and cleanup.

The focused coverage verifies canonical identity, duplicate-owner prevention, manifest/database creation, catalog persistence across reopen, rename reconciliation, exact-copy fingerprints, local and cloud-safe storage, source immutability, left navigation population, and duplicate-window focus behavior.

The pre-existing annotation-toolbar suite is not a passing gate in this isolated headless build. Embedding `shell.rc` fixed the missing shell resource, but the test environment still lacks the installed Drawing/Annotating Tools XML resources and cannot reliably assert toolbar visibility with the offscreen platform. Existing shell tests that require writable Qt/KConfig test directories are likewise environment-limited because this sandbox cannot create `C:\Users\aaron\AppData\Local\qttest`. These conditions are recorded as test-environment limitations, not claimed as repaired product behavior.

## 4. Deliberate Limits

This is a foundation slice, not the complete target interface.

- Sheet numbers, authoritative issue dates, PDF bookmark/TOC data, and base-content-versus-annotation fingerprints are represented in the data direction but are not extracted from PDF internals yet.
- Exact byte duplicates are grouped now; same-base PDFs with different annotations require the later PDF identity extractor.
- Initial fingerprints are bounded at 128 MB; large-file hashing should move to cancellable background work.
- The reduced-chrome Context Window is not part of this slice.
- Recent-project and smart-view visuals use the existing Qt/KDE shell treatment; the broader design-system rebuild remains later work.
- No installer or release package was produced.

## 5. Next Vertical Slice

The next bounded implementation is project-side calibration plus one markup:

1. select a project drawing;
2. set page scale;
3. create one area markup using the current interaction;
4. store scale and normalized geometry in the active project database;
5. close and reopen the project;
6. render the area from project state;
7. prove the source PDF hash remains unchanged.

That slice should reuse the current markup and measuring interaction while moving one authoritative result into project state. It should not begin the full right-side Chat/tasks/artifacts workspace or the broad bottom-workspace redesign.
