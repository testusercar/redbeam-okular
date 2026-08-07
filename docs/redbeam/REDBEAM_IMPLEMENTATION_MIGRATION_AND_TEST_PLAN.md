# REDBEAM Implementation, Migration, and Test Plan

Status: Ordered delivery plan for the target technical blueprint  
Applies to: The working Okular/KDE/Qt application  
Prepared: July 30, 2026

## 1. Delivery Strategy

Use a staged strangler migration.

The project application layer is introduced beside the current document implementation. Each capability moves through the following sequence:

1. characterize the current behavior;
2. define a stable domain input and output;
3. route the old UI through the new service;
4. add the new UI against that service;
5. import and verify existing data;
6. remove the superseded persistence or UI path.

At no point should REDBEAM require a simultaneous rewrite of the shell, calculations, annotation tools, persistence, agent bridge, and visual system.

The implementation remains releasable at the completion gate of every phase.

## 2. Non-Negotiable Migration Rules

1. The Okular-based application remains the only implementation target.
2. Existing source PDFs are never bulk rewritten during migration.
3. Existing v3 payload and `QSettings` data are imported, not assumed disposable.
4. The current MCP contract tests stay green until a versioned replacement is proven.
5. Calculation equivalence is established with fixtures before algorithms are extracted.
6. New project data is committed atomically.
7. New UI does not directly own persistence.
8. Project and Context Windows never maintain independent project models.
9. Historical result snapshots are introduced before scopes become project-wide.
10. Old persistence is removed only after a verified import and at least one release of read compatibility.

## 3. Release Gates

```mermaid
flowchart LR
    P0["0. Baseline"] --> P1["1. Project foundation"]
    P1 --> P2["2. Sidecar persistence"]
    P2 --> P3["3. Project-wide scopes"]
    P3 --> P4["4. New workspace shell"]
    P4 --> P5["5. Context Window"]
    P5 --> P6["6. Tasks and artifacts"]
    P6 --> P7["7. Native agent and MCP v2"]
    P7 --> P8["8. Hardening and old-path removal"]
```

Each gate has:

- a working user-visible vertical slice;
- automated tests;
- a migration/recovery test;
- a manual workflow test on real architectural documents;
- a documented rollback boundary.

## 4. Phase 0 - Protect the Working Baseline

### Objective

Make current behavior measurable before restructuring.

### Work

#### RB-0001: Build and test baseline

- record supported build configurations and dependency versions;
- build the current Okular fork in the normal Windows environment;
- run C++ autotests;
- run MCP contract, calculation-regression, and deletion-lifecycle tests;
- record a repeatable smoke workflow.

The MCP non-live suite already passes as of July 30, 2026.

#### RB-0002: Scope calculation fixtures

Create representative fixtures for:

- Baffle;
- Baffle Cassette;
- Panels;
- Planks;
- cutouts;
- pattern direction and origin;
- direction zones;
- seam alignment;
- full and fractional yield modes;
- multiple page scales;
- missing scale and missing required specification fields;
- frozen layout behavior.

For every fixture, record:

- source page dimensions;
- normalized markups;
- specification parameters;
- canonical calibration;
- expected quantities;
- expected component counts;
- expected warnings.

#### RB-0003: Geometry characterization

Test:

- normalized point and polygon round trips;
- polyline lengths;
- polygon and rectangle area;
- rotated pages;
- crop boxes;
- snapping;
- viewport-independent geometry;
- annotation-to-domain conversion.

#### RB-0004: Persistence corpus

Create sanitized samples of:

- empty document;
- settings-only scopes;
- embedded payload v3;
- settings backup plus embedded payload;
- moved/renamed source document;
- legacy calibration values;
- managed annotations with and without scope IDs;
- frozen layout annotations;
- partially corrupt payload chunks.

#### RB-0005: UI action inventory

Inventory current Okular and REDBEAM actions before reducing menus:

- action ID;
- label;
- shortcut;
- current menu/toolbar/context location;
- whether required in command palette, context menu, top bar, or compact menu;
- whether safe in Project and Context Windows.

### Completion gate

- current build is reproducible;
- all existing tests pass;
- calculation and persistence fixtures are committed;
- baseline workflow results are recorded;
- no production behavior has changed.

## 5. Phase 1 - Project Foundation

### Objective

Open an ordinary folder as a REDBEAM project without moving existing scope or markup authority yet.

### Work

#### RB-0101: `RedbeamApplication`

Introduce the application composition root and global Settings service.

#### RB-0102: `ProjectRegistry`

- canonicalize roots;
- prevent duplicate sessions;
- maintain recent projects;
- focus an already-open project;
- track Project and Context Window ownership.

#### RB-0103: Project manifest

- create and validate `.redbeam/project.json`;
- assign a stable project UUID;
- support missing/corrupt manifest recovery;
- use atomic writes.
- record automatic storage-mode selection and portable-snapshot metadata.

#### RB-0104: SQLite store and migrations

- create the live `.redbeam/project.db` for a normal local folder;
- detect reparse-point and cloud-synced roots;
- for a cloud-synced root, create the active database under `%LOCALAPPDATA%\REDBEAM\Projects\<projectId>` and publish only a closed portable `.redbeam/project.db` snapshot;
- implement migration runner;
- enable foreign keys and WAL only on a safe local active store;
- add startup integrity handling;
- add bounded migration backups;
- detect externally changed portable snapshots and never merge them silently.

#### RB-0105: Document catalog

- recursively enumerate supported project files;
- assign document UUIDs;
- store relative paths and fingerprints;
- store sheet identity, issue-date metadata, cloud availability, whole-file fingerprint, base-content fingerprint, and annotation fingerprint where supported;
- group exact copies and same-base/different-annotation PDFs without hiding their paths or creating a version tree;
- reconcile rename, move, replacement, and deletion;
- keep unsupported files visible only where useful.

#### RB-0106: Project startup

Build Startup Home and Open Project Folder behavior from the approved entry specification.

Initial Project Window may still host the current document UI internally. The visible project identity and left document list should be real.

### Completion gate

- two different project folders can be open in two top-level windows;
- opening the same project twice focuses the existing window;
- each project has one manifest and one logical active store, with a portable snapshot in cloud-safe mode;
- a cloud-synced project never runs a live WAL database inside the sync root;
- document catalog survives restart and project-folder relocation;
- current PDF viewing still works;
- current scope behavior is unchanged and clearly marked as legacy during this phase.

## 6. Phase 2 - Authoritative Sidecar Persistence

### Objective

Make the project's active store authoritative for calibration and markup while preserving current viewer interaction. The active store is `.redbeam/project.db` on a normal local root and the local application database in cloud-safe mode.

### Work

#### RB-0201: Domain identifiers and geometry

Implement:

- `ProjectId`;
- `DocumentId`;
- `ScopeId`;
- `MarkupId`;
- normalized geometry types;
- explicit markup kinds;
- nullable scope assignment;
- origin and acceptance state.

#### RB-0202: Calibration repository

Move canonical feet-per-PDF-point values into project storage.

Read precedence during transition:

1. project database;
2. imported embedded payload;
3. legacy `QSettings`;
4. unset.

All writes go to the database after project adoption.

#### RB-0203: Markup repository

Create project commands and queries for:

- create;
- update;
- assign/unassign scope;
- accept/reject;
- soft delete and restore;
- list by document/page/scope/state.

#### RB-0204: Okular markup adapter

Map current annotation interactions to domain markup records.

Transition rules:

- each legacy annotation receives or maps to a stable markup UUID;
- annotation name parsing remains read-compatible;
- new database records contain explicit kind and scope ID;
- viewer rendering is refreshed from committed project state;
- temporary native annotation objects may remain implementation details.

#### RB-0205: Viewer-owned overlay projection

Replace global overlay storage with per-ViewerHost projections.

#### RB-0206: Disable REDBEAM source-PDF autosave for adopted projects

After project-side persistence is verified:

- stop adding new payload chunks;
- stop saving REDBEAM scopes/markups into source PDFs;
- retain normal Okular native annotation editing only as a distinct user action;
- keep v3 payload reading for migration.

### Completion gate

- a markup created in a project survives restart through `.redbeam`;
- source-PDF bytes remain unchanged;
- page scale survives restart;
- unscoped Document Markup is represented explicitly;
- existing v3 annotations import and render equivalently;
- two viewers can read the same committed markup without pointer-sharing;
- export remains available.

## 7. Phase 3 - Project-Wide Scopes and Snapshot Calculations

### Objective

Make one scope span all project documents while keeping prior quantities accurate.

### Work

#### RB-0301: Typed scope domain

Implement validated typed specifications for:

- Baffle;
- Baffle Cassette;
- Panels;
- Planks;
- Custom Assembly with manual calculation status.

Preserve every current calculation-relevant field.

Custom Assembly uses stable system, dimension, finish, acoustic, suspension, exclusion, notes, and source-reference sections. It must not become an arbitrary key/value editor. Each current scope specification set also carries one overall Draft/Confirmed status and compact evidence references.

#### RB-0302: Project scope repository

Scope CRUD becomes project-wide.

Delete behavior:

- default to archive;
- show dependent markups and results;
- destructive permanent deletion requires confirmation;
- removing a scope never silently deletes source markups.

#### RB-0303: Scope importer and merge review

Legacy scopes may appear separately in several documents.

Import workflow:

1. collect all document-owned scope records;
2. group exact matches by normalized name, canonical type, and specification values;
3. suggest merges for near matches;
4. keep ambiguous records separate;
5. show affected documents and markup counts;
6. require user confirmation for non-exact merges;
7. preserve original legacy IDs in migration metadata.

Do not merge solely by scope name.

#### RB-0304: Headless calculation engine

Move algorithms out of `RedbeamScopePanel` behind the fixture-tested engine contract.

Extraction order:

1. scale and geometry helpers;
2. specification validation;
3. input assembly;
4. Baffle calculations;
5. Baffle Cassette;
6. Panels;
7. Planks;
8. explicit no-calculator/manual handling for Custom Assembly;
9. warnings and BOM formatting;
10. preview component projection.

#### RB-0305: Calculation snapshots

Persist accepted runs with:

- current specification JSON;
- engine version;
- page calibration;
- source fingerprint;
- input markup geometry;
- warnings;
- result rows;
- optional layout components.

#### RB-0306: Recalculation state

When current inputs differ from the latest result:

- show `Inputs changed`;
- offer Recalculate;
- retain prior accepted results;
- never silently replace them.

### Completion gate

- one scope can own markups across specs, agreement, architectural, structural, and electrical PDFs;
- editing current panel size changes new preview and new results;
- prior accepted results retain the prior panel-size snapshot;
- calculation fixtures match the protected baseline;
- current MCP calculation contracts remain green through an adapter;
- imported duplicate scopes can be reviewed safely.

## 8. Phase 4 - New Project Workspace

### Objective

Replace the visible document-tab and right-scope-panel composition with the approved REDBEAM Project Window.

### Workflow-validation gate

The visible workspace must also satisfy the P0 corrections in the Workflow Validation Report:

- `VAL-001`: one-row adaptive scope Dock;
- `VAL-002`: one-row adaptive top bar;
- `VAL-003`: Project and Context Window minimum-size contract;
- `VAL-004`: complete Save As state fixture;
- `VAL-005`: bounded Shelf and Workbench height with internal scrolling.

### Work

#### RB-0401: Design-system foundation

Implement:

- semantic color and spacing tokens;
- density and typography rules;
- icon wrapper;
- buttons, chips, segmented controls, status badges, cards, splitters, and empty states;
- light/dark and Windows scaling behavior.

Do not duplicate colors and spacing as local widget styles.

#### RB-0402: Project top bar

Add:

- page switcher;
- scale;
- zoom;
- compact Document Markup count/status;
- document identity;
- minimal contextual controls.

#### RB-0403: Left navigation

Add:

- Documents;
- combined TOC/Bookmarks behavior;
- Search;
- document state and filters.

Adapt Okular bookmark/TOC/thumbnail models.

#### RB-0404: Bottom Dock

Add:

- markup tools;
- measuring tools;
- active scope;
- pinned/recent scopes;
- `+N` searchable chooser;
- expand control.

#### RB-0405: Shelf and Workbench

Add:

- quick scope switching and visibility;
- current specification summary;
- recent markups;
- quantity summary;
- full typed specification forms;
- markup list;
- measurements;
- results and stored snapshots.

#### RB-0406: Command registry and palette

Route Okular and REDBEAM actions through one discoverable command model.

#### RB-0407: Remove visible legacy chrome

After parity:

- hide/remove visible document tabs;
- remove the legacy right scope panel;
- remove the legacy scope HUD;
- remove redundant classic toolbars;
- retain necessary actions in palette, context menus, top bar, or compact menu.

### Completion gate

- the Project Window matches the approved regional ownership;
- twelve to twenty realistic scope names remain usable;
- no required Okular command is lost;
- bottom expansion reduces the canvas rather than covering it;
- keyboard, light/dark, and 100/150/200 percent scaling checks pass;
- scope and markup behavior uses project services, not widget-owned state.

## 9. Phase 5 - Context Window

### Objective

Support two-screen work inside one project without duplicating the project application.

### Work

#### RB-0501: Context Window host

Create a reduced-chrome top-level window with:

- compact navigation;
- top page/scale/zoom state;
- ViewerHost;
- bottom scope workspace;
- no right workspace.

#### RB-0502: Shared project session

Verify:

- both windows use the same repositories and command dispatcher;
- changes appear in both after commit;
- each window retains its own document, page, zoom, and visible scopes;
- active scope is linked by default;
- active-scope unlink is explicit and visible.

#### RB-0503: Context Window lifecycle

- first release maximum of one Context Window per project;
- opening it again focuses the existing window;
- closing it does not close the project;
- Project Window close behavior accounts for the Context Window and active jobs;
- session restoration cannot orphan a Context Window.

### Completion gate

- Project Window can show specifications while Context Window shows drawings;
- a scope markup created in either appears in the other when viewing the same page;
- view state remains independent;
- Chat/tasks/artifacts still exist only in the Project Window;
- no source-PDF write conflict occurs.

## 10. Phase 6 - Tasks, Review, and Artifacts

### Objective

Deliver the persistent right workspace before adding full provider execution.

### Work

#### RB-0601: Task model and task list

- create, rename, archive, and resume tasks;
- persist messages and context references;
- retain task activity and output links;
- let users switch tasks without changing the selected project.

#### RB-0602: Context references

Allow a task to retain:

- project documents;
- pages and regions;
- scopes;
- markups;
- accepted results;
- search evidence.

#### RB-0603: Change-set review

Implement review cards and:

- Accept;
- Reject;
- Revise;
- destructive-action confirmation;
- transactional apply;
- activity recording.

Initially, change sets can be created by test tools or deterministic project commands before a live agent exists.

#### RB-0604: Artifact service

Wrap the current takeoff exporter and add artifact records.

Implement:

- generating;
- ready;
- saving;
- exported;
- failed;
- superseded.

#### RB-0605: Save As coordinator

Every `Accept and Save`:

- opens Save As;
- records success or failure;
- leaves the artifact Ready after cancel/failure;
- never silently overwrites a prior path.

#### RB-0606: Marked PDF and evidence report

Add generators using project markup and evidence references. Preserve source files.

### Completion gate

- tasks persist across restart;
- task switching keeps messages, context, reviews, and artifacts;
- a change set applies atomically;
- all three initial artifact types reach Ready;
- every accepted save asks for a destination;
- cancel/failure behavior is correct;
- artifact and task state are absent from Context Window.

## 11. Phase 7 - Native Agent and Project-Aware MCP

### Objective

Make the built-in agent and external MCP clients use the same project capabilities.

### Work

#### RB-0701: Provider manager

- app-level provider selection;
- provider-supported authentication;
- credential storage;
- availability and error states;
- no task-level provider switcher;
- no default parallel providers.

#### RB-0702: Agent orchestrator

- durable task execution;
- bounded context assembly;
- tool-call loop;
- cancellation;
- background job integration;
- visible progress and error recovery.

#### RB-0703: Project tool registry

Read tools:

- list/search/read documents and evidence;
- inspect pages, scopes, markups, calculations, and artifacts.

Draft tools:

- propose scopes/specification edits;
- propose markup and measurement;
- propose recalculation;
- propose artifacts and project files.

No provider adapter receives direct database or QWidget access.

#### RB-0704: Training/evaluation capture

Record structured proposal, correction, acceptance, and outcome data locally. Add privacy controls before any export or provider training use.

#### RB-0705: Automation gateway v2

- one app-level endpoint;
- project/document/window targeting;
- capability negotiation;
- stable error codes;
- job IDs;
- token rotation;
- multi-project discovery.

#### RB-0706: MCP compatibility adapter

- keep current tools working against the focused project/document where safe;
- add project-aware tools;
- preserve version 1 regression coverage;
- add v2 tests;
- document deprecation before removing any method.

### Completion gate

- a user can run one persistent project task in the right workspace;
- the selected provider can search evidence and create a reviewable draft;
- accepting the draft updates project state through normal commands;
- MCP and native Chat return equivalent results for equivalent commands;
- two projects can be targeted unambiguously;
- provider failure does not corrupt project state;
- credentials never enter project files or logs.

## 12. Phase 8 - Hardening and Legacy Removal

### Objective

Remove old paths only after the replacement has field evidence.

### Work

#### RB-0801: Read-compatibility window

For at least one supported release:

- import legacy v3 payloads;
- read legacy settings recovery;
- write only the new project format;
- show a completed migration report.

#### RB-0802: Remove old write paths

Remove or disable:

- scope writes to document-keyed `QSettings`;
- managed-annotation backup writes;
- hidden payload chunk writes;
- REDBEAM source-PDF autosave;
- fixed per-Part discovery-file ownership;
- legacy scope panel and HUD.

#### RB-0803: Performance

Test:

- projects with thousands of files;
- PDFs with hundreds of pages;
- twelve to fifty scopes;
- tens of thousands of markups/components;
- two viewers and multiple projects;
- long OCR and agent jobs;
- cold and warm startup.

#### RB-0804: Packaging and licensing

- preserve GPL/KDE notices and source obligations;
- verify portable Windows packaging;
- test x64 and any supported ARM64 package separately;
- document third-party components and provider terms.

#### RB-0805: Recovery drills

- interrupted database migration;
- corrupt cache;
- corrupt database with valid backup;
- missing project folder;
- moved documents;
- externally replaced PDF;
- interrupted artifact copy;
- provider outage;
- stale automation token.

### Completion gate

- no current project depends on hidden PDF payload persistence;
- legacy imports are reliable and reported;
- source PDFs are protected;
- large-project performance is acceptable;
- recovery instructions are validated;
- licensing/package obligations are satisfied;
- old UI and persistence paths are removed from production builds.

## 13. Legacy Data Migration

### 13.1 Discovery

When adopting a folder:

1. catalog PDFs;
2. inspect each PDF for REDBEAM payload chunks without changing it;
3. inspect legacy `QSettings` by path fingerprint;
4. inspect content-fingerprint recovery keys;
5. compare sources and select the newest coherent payload;
6. report conflicts rather than merging silently.

### 13.2 Import mapping

| Legacy value | Project value |
|---|---|
| document path | catalog document UUID plus relative path |
| content fingerprint | observed source fingerprint |
| scope ID | imported legacy ID metadata; new or preserved UUID where valid |
| scope label/type | project scope candidate |
| parameters | validated typed spec plus presentation settings |
| annotation page index | markup document/page |
| annotation XML geometry | normalized geometry JSON |
| scope slug in unique name | explicit `scope_id` after verified lookup |
| no scope match | Document Markup |
| calibration page object | page calibration record |
| layout annotation | imported frozen/generated component as classified |

### 13.3 Conflict precedence

Do not use a simple "embedded always wins" rule.

Choose a coherent source using:

- payload version;
- parse validity;
- complete annotation and scope arrays;
- matching document fingerprint/path hint;
- modification timestamps where trustworthy;
- internal references that resolve.

If embedded and settings payloads contain materially different valid work, import both into a review staging area and ask the user which to accept.

### 13.4 Migration transaction

One document migration is committed atomically:

- document reconciliation;
- scope candidates;
- calibration;
- markups;
- import metadata;
- migration report.

The source PDF and legacy settings are not modified.

### 13.5 Verification

After import:

- compare scope count and names;
- compare managed markup count by kind and page;
- compare calibration per page;
- run fixture-compatible calculations;
- compare quantities and warnings;
- render before/after overlays for visual diff;
- record unresolved items.

Only a verified import is marked complete.

## 14. Test Architecture

### 14.1 Unit tests

#### Domain

- typed spec validation;
- unit conversion;
- scope archive/delete rules;
- result snapshot immutability;
- change-set validation;
- artifact state machine.

#### Geometry

- normalized coordinate validation;
- polygon and polyline math;
- rotation and crop transformation;
- cutout composition;
- direction resolution;
- stable serialization.

#### Calculation

- all protected fixtures;
- invalid and missing inputs;
- deterministic input hash;
- no calculation dependency on presentation settings;
- prior result stability after current scope change.

#### Persistence

- repository CRUD;
- foreign-key behavior;
- transaction rollback;
- migration sequence;
- WAL recovery;
- cloud-safe active-store recovery and atomic portable-snapshot publication;
- external portable-snapshot conflict detection;
- backup creation and restore.

### 14.2 Component tests

- ProjectRegistry canonical-root behavior;
- document move/rename/replacement reconciliation;
- exact-copy and same-base/different-annotation grouping;
- sheet-label precedence and issue-date extraction;
- cloud availability without unrequested bulk hydration;
- ProjectSession event propagation;
- ViewerHost projection updates;
- command registry availability by window;
- scope chooser with many scopes;
- task/review/artifact view models;
- provider tool authority;
- automation capability negotiation.

### 14.3 Integration tests

- open project, catalog documents, restart;
- create scope and mark up several PDFs;
- set page scale and calculate;
- change current spec and verify old result;
- open Project and Context Windows;
- accept an agent change set;
- generate and save each artifact type;
- run MCP operations against a chosen project;
- import a v3 project corpus.

### 14.4 UI tests

State coverage:

- empty project;
- indexing;
- selected drawing;
- missing document;
- Document Markup count;
- 1, 12, 20, and 50 scopes;
- Dock, Shelf, and Workbench;
- Chat empty, streaming, failed, review, and artifact states;
- Context Window linked and unlinked;
- background work after window close.

Environment coverage:

- light and dark;
- 100, 150, and 200 percent Windows scaling;
- narrow and wide windows;
- keyboard-only navigation;
- high contrast where supported;
- long project/document/scope names.

### 14.5 Visual regression

Capture stable screenshots for:

- Project Window;
- Shelf;
- Workbench specifications;
- Workbench quantities;
- right-side review;
- artifact state;
- Context Window;
- Startup Home.

Mask changing PDF content and timestamps so layout regressions remain visible.

### 14.6 Performance tests

Measure:

- project open to usable shell;
- first PDF open;
- document switch;
- search first result;
- overlay render;
- live preview calculation;
- accepted calculation;
- project switch;
- Context Window open;
- database checkpoint;
- task restoration.

Set budgets only after recording current hardware baselines. Do not invent targets before measurement.

## 15. End-to-End Acceptance Scenarios

### Scenario A - Multi-document scope

1. Open an architectural project folder.
2. Create scope `Wood Ceiling Panels`.
3. Set Panels specifications.
4. Mark scope evidence in specifications and agreement.
5. Create measured areas in architectural and structural drawings.
6. Open electrical drawings in the Context Window.
7. Add or inspect coordination markup.
8. Return to the Project Window and see one combined scope.

Expected:

- one scope record;
- all source references remain document-specific;
- both windows show committed updates;
- no PDF was changed.

### Scenario B - DD to CD specification change

1. Calculate a DD drawing using one panel size.
2. Accept the result.
3. Replace or add the CD drawing.
4. Update the current panel size.
5. calculate the CD drawing.
6. inspect the DD result.

Expected:

- scope still has one current specification set;
- CD calculation uses the new panel size;
- DD result retains the prior panel size, calibration, markups, and source fingerprint;
- no automatic historical rewrite occurs.

### Scenario C - Many scopes

1. Create twenty realistic scopes.
2. pin four;
3. switch among recently used scopes;
4. use `+N` search;
5. change visible scopes independently in each window.

Expected:

- the Dock does not wrap or become cluttered;
- active scope remains obvious;
- new markup goes to the intended active scope;
- visibility changes do not alter project data.

### Scenario D - Agent review

1. Ask the native agent to find panel requirements in specifications.
2. Agent cites pages and proposes specification values.
3. revise one value;
4. accept the change set.

Expected:

- evidence is navigable;
- proposed values are not current before acceptance;
- acceptance creates one transactional activity entry;
- the selected app-level provider is used;
- Context Window does not gain a duplicate Chat.

### Scenario E - Artifact Save As

1. Generate a takeoff report.
2. select Accept and Save;
3. cancel Save As;
4. repeat and save successfully;
5. repeat a third time.

Expected:

- cancel leaves status Ready;
- success creates an export record;
- the third attempt asks for a destination again;
- source PDFs are untouched.

### Scenario F - Existing prototype import

1. Open a project containing v3 payload PDFs and legacy settings.
2. review detected scopes and suggested merges;
3. complete import;
4. compare calculations and overlays.

Expected:

- counts and calculations match or discrepancies are itemized;
- ambiguous scopes are not silently merged;
- imported data persists in `.redbeam`;
- original PDFs and settings remain recoverable.

## 16. Risk Register

| Risk | Impact | Mitigation |
|---|---|---|
| Calculation behavior changes during extraction | Incorrect takeoffs | Golden fixtures, input/output hashes, dual-run comparison |
| Legacy payload ambiguity | Lost or duplicated work | Staged import, conflict report, source preservation |
| Okular annotations differ from domain geometry | Visual or numeric drift | Adapter round-trip tests and rendered diffs |
| Scope merge by name is wrong | Cross-document contamination | Exact grouping only; user review for near matches |
| Two windows duplicate state | Conflicts and stale UI | One ProjectSession, event propagation, window-local view state only |
| Large PDFs consume memory twice | Context Window instability | Viewer LRU, independent Part lifecycle, profiling before shared-document optimization |
| UI rewrite hides useful Okular actions | Feature regression | Action inventory and command-palette parity test |
| Fixed MCP discovery targets wrong document | Unsafe automation | App-level gateway and explicit project/document IDs |
| Provider subscription/auth assumptions are wrong | Blocked native Chat | Provider adapter, supported auth only, clear availability state |
| Project database is placed in cloud-synced folder | Lock/sync conflicts | Detect and warn, checkpoint carefully, document support boundary |
| Raster takeoff export lacks fidelity | Poor deliverables | Label as current limitation; plan vector-preserving generator |
| Fork diverges from upstream Okular | Maintenance cost | REDBEAM modules and narrow adapters |
| Training capture exposes confidential work | Privacy breach | Local default, consent, retention, export controls |

## 17. Backlog Priority

### P0 - Foundation and safety

- RB-0001 through RB-0005;
- RB-0101 through RB-0106;
- RB-0201 through RB-0206;
- RB-0301 through RB-0306.

These establish the project model, protect source files, and preserve numerical correctness.

### P1 - Approved product workspace

- RB-0401 through RB-0407;
- RB-0501 through RB-0503;
- RB-0601 through RB-0606.

These deliver the approved interface and durable workflow.

### P2 - Agent, automation, and scale

- RB-0701 through RB-0706;
- RB-0801 through RB-0805.

Native Chat should not precede reliable project state and review boundaries.

### Later

- native open-workbook Excel companion/add-in;
- multiple Context Windows per project;
- vector-preserving marked-PDF/report composition improvements;
- organization training/evaluation service;
- optional collaboration or cloud sync;
- additional scope product types.

## 18. First Implementation Slice

Implementation status: **Complete for the bounded project-foundation slice on July 31, 2026.** See [REDBEAM Slice 1 Implementation Status](REDBEAM_SLICE_1_IMPLEMENTATION_STATUS.md) for delivered behavior, test evidence, deviations, and limits.

The first code-changing implementation task should be deliberately small:

### Slice: Open Project and Catalog Documents

Deliver:

- `RedbeamApplication`;
- `ProjectRegistry`;
- project manifest creation;
- SQLite migration 1 with automatic local-folder/cloud-safe storage selection;
- document catalog;
- Startup Home/Open Project Folder;
- one Project Window that can select and open a PDF using the current viewer;
- tests for project identity, duplicate-open prevention, catalog restart, rename reconciliation, and source-file immutability.

Add sanitized fixtures derived from the 44 Wall Street validation for numeric PDF labels with real sheet numbers, duplicate paths, same-base/different-annotation copies, filename/issue-date disagreement, cloud availability states, and Custom Assembly scopes. Do not copy the confidential source project into the repository.

Do not yet:

- move scopes;
- rewrite calculations;
- replace the HUD or scope panel;
- add Chat;
- alter MCP behavior;
- remove old tabs internally if they are still useful as a temporary hosting mechanism.

This slice proves the new ownership model with minimal risk to takeoff work.

Delivered notes:

- the existing Okular application host was retained and a canonical project registry was added rather than creating a redundant application shell;
- generated, non-confidential test projects cover project identity, reopen, rename, exact duplicates, cloud-safe snapshots, and source immutability;
- PDF-internal sheet/issue extraction and same-base/different-annotation identity remain intentionally deferred;
- the source-based scope, calculation, markup, HUD, MCP, and agent systems were not migrated in this slice.

## 19. Second Implementation Slice

### Slice: Project-Side Calibration and One Markup

Deliver one vertical workflow:

1. select a project drawing;
2. set page scale;
3. draw one REDBEAM area using the current interaction;
4. store scale and normalized geometry in `project.db`;
5. close and reopen the project;
6. render the area from project state;
7. verify the source PDF hash did not change.

This slice proves the essential sidecar architecture before broad migration.

## 20. Decision Points That Remain Bounded

These may be resolved during implementation without reopening the operating model:

- exact SQLite wrapper/library;
- exact split between Qt models and REDBEAM view models;
- whether internal document hosting temporarily retains hidden tabs;
- exact provider authentication supported at implementation time;
- exact icon set after KDE/Windows testing;
- exact performance budgets after baseline measurement;
- how long legacy read compatibility remains enabled;
- when vector export replaces raster report pages.

They do not change:

- project-wide scope ownership;
- source-preserving project persistence;
- Project/Context Window roles;
- right-side Chat/tasks/artifacts;
- bottom scope and markup workspace;
- app-level single provider;
- Save As on every accepted output.

## 21. Implementation Readiness Checklist

Before code migration begins:

- [ ] current Windows build procedure is reproduced;
- [ ] calculation fixtures exist for all four calculable scope types, plus explicit manual-state coverage for Custom Assembly;
- [ ] sanitized legacy persistence corpus exists;
- [ ] current Okular/REDBEAM action inventory is complete;
- [ ] schema migration and backup policy is accepted;
- [ ] source-PDF read-only-by-default rule is accepted;
- [ ] first slice branch/workspace is isolated from release builds as appropriate;
- [ ] regression commands are documented;
- [x] a real multi-document project is selected and read-only product-fit validation is documented in `REDBEAM_44_WALL_STREET_READ_ONLY_VALIDATION.md`.

## 22. Final Sequence

The implementation order is:

1. protect calculations and import behavior;
2. add the project session and durable store;
3. make project storage authoritative without changing drawing interaction;
4. lift scopes above documents and snapshot results;
5. replace visible chrome with the approved Project Window;
6. add the shared-session Context Window;
7. add durable tasks, reviews, and artifact Save As;
8. add native agent execution and project-aware MCP;
9. harden, measure, migrate, and remove old paths.

This order preserves what works while resolving the current prototype's central limitation: REDBEAM work belongs to an architectural project, not to one PDF tab.
