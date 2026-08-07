# REDBEAM Target Technical Blueprint

Status: Controlling technical direction for implementation planning  
Applies to: The working Okular/KDE/Qt application  
Prepared: July 30, 2026

## 1. Outcome

REDBEAM should become a project-based Windows desktop application built around the proven Okular viewer.

The target is not an Okular skin with more panels. It is a REDBEAM application with:

- one shared project session per project folder;
- one full Project Window and, initially, up to one Context Window per project;
- project-owned Estimates with estimate-specific scopes and typed specifications;
- source-preserving markup and takeoff persistence;
- deterministic calculation snapshots;
- native tasks, Chat, review, artifacts, and background work;
- a shared command surface for the UI, native agent, and MCP clients.

Okular remains the document engine. REDBEAM owns the project, workflow, domain data, agent, and application shell.

## 2. Architectural Principles

### 2.1 Preserve the substrate

Do not rewrite PDF rendering, page navigation, text search, bookmarks, printing, annotation input, or proven takeoff geometry without a demonstrated need.

### 2.2 Project state lives beside source files

The project folder is the product boundary. REDBEAM-managed data lives in `.redbeam`; source PDFs are read-only by default.

### 2.3 One source of truth

Project Window, Context Window, native Chat, and MCP all operate on one `ProjectSession` and one committed project store.

### 2.4 Commands, not widget reach-through

Actions are expressed as typed commands and queries. UI widgets and agent tools do not directly manipulate one another.

### 2.5 Drafts are not accepted data

Agent proposals, generated markups, scope edits, and artifacts remain drafts until reviewed. Acceptance is an explicit domain transition.

### 2.6 Historical accuracy without a user-facing version system

A scope has one current specification set. Every accepted quantity result stores the specification, calibration, geometry, and source identity used to create it.

### 2.7 Derived data is disposable

Indexes, thumbnails, OCR, previews, and generated caches can be rebuilt. Accepted project facts and review decisions cannot.

### 2.8 Keep the Okular fork narrow

New REDBEAM product code should live in REDBEAM-owned modules. Okular modifications should be limited to stable adapter hooks so upstream maintenance stays manageable.

## 3. Process and Window Architecture

The recommended first implementation is one application process with multiple top-level windows.

```mermaid
flowchart TB
    App["RedbeamApplication"] --> Registry["ProjectRegistry"]
    App --> Providers["ProviderManager<br/>app-level Claude or Codex"]
    App --> Jobs["GlobalJobScheduler"]
    App --> Automation["AutomationGateway"]

    Registry --> SessionA["ProjectSession A"]
    Registry --> SessionB["ProjectSession B"]

    SessionA --> ProjectWindow["Project Window A"]
    SessionA --> ContextWindow["Context Window A"]
    SessionA --> Store["ProjectStore"]
    SessionA --> Services["Project services"]
    SessionA --> Index["Search and evidence index"]

    ProjectWindow --> Viewer1["ViewerHost"]
    ContextWindow --> Viewer2["ViewerHost"]
    Viewer1 --> Okular1["Okular Part/PageView"]
    Viewer2 --> Okular2["Okular Part/PageView"]
```

### 3.1 `RedbeamApplication`

Application-level owner for:

- startup and shutdown;
- global Settings;
- selected provider and authentication state;
- recent projects;
- project registry;
- top-level window creation and focus;
- automation endpoint;
- global job scheduling and resource limits;
- session restoration.

### 3.2 `ProjectRegistry`

Maps normalized canonical project roots to a single `ProjectSession`.

Rules:

- opening an already-open project focuses its Project Window;
- two project paths that resolve to the same canonical root cannot create duplicate sessions;
- a project session may outlive its last visible window while background work is running;
- a session closes after all windows and jobs are closed or explicitly stopped;
- the first release permits one Project Window and one Context Window per session.

### 3.3 `ProjectSession`

The in-memory composition root for one project.

It owns:

- project identity and root boundary;
- database connection and repositories;
- document catalog;
- domain services;
- command dispatcher and query facade;
- undo/redo coordinator;
- index and file watcher;
- project job queue;
- agent task manager;
- activity/audit stream;
- open viewer registrations;
- window-local view-state registry.

No `Part`, panel, or window owns project data.

### 3.4 Viewer ownership

For the first safe implementation, each top-level window may host its own Okular `Part`/`PageView` for the displayed PDF. Both viewer hosts share REDBEAM state through `ProjectSession`.

This avoids trying to share QWidget ownership or one mutable Part between windows. Because REDBEAM state no longer autosaves into source PDFs, two viewers cannot race to persist project markup into the document.

Later optimization may reuse one Okular `Document` with multiple registered views if profiling proves that worthwhile. It is not a prerequisite.

## 4. Target Layering

```text
redbeam/
  app/
    application, settings, project registry, window manager
  domain/
    project, document, scope, markup, calibration, calculation,
    task, review, artifact, activity
  application/
    commands, queries, services, transactions, policies
  persistence/
    project manifest, SQLite store, migrations, repositories
  viewer/
    Okular adapters, viewer host, annotator adapter, overlay projection
  ui/
    project window, context window, left navigation,
    right workspace, bottom workspace, design-system widgets
  agent/
    provider adapters, orchestrator, tool registry, review changesets
  automation/
    local gateway, discovery registry, protocol adapters
  indexing/
    file catalog, extractors, OCR, search, evidence references
  artifacts/
    marked PDF, takeoff report, evidence report, export coordinator
  diagnostics/
    structured logs, support bundle, performance counters
```

Dependencies point inward:

- domain code has no QWidget, Okular, `QSettings`, provider, or database dependency;
- application services depend on domain interfaces;
- persistence and viewer modules implement interfaces;
- UI, agent, and automation call application commands and queries;
- the calculation library is headless and deterministic.

## 5. Project Folder Format

Recommended project layout:

```text
Project Folder/
  Drawings/
  Specifications/
  Agreements/
  Reports/
  .redbeam/
    project.json
    project.db
    cache/
      text/
      ocr/
      thumbnails/
      previews/
    drafts/
      artifacts/
      agent/
    logs/
```

### 5.1 `project.json`

A small, human-readable manifest:

```json
{
  "format": "redbeam-project",
  "schemaVersion": 1,
  "projectId": "uuid",
  "name": "Project name",
  "createdAt": "ISO-8601 timestamp",
  "database": "project.db",
  "storageMode": "auto"
}
```

The manifest is for project identity and format discovery, not bulk state.

### 5.2 `project.db` and the active store

SQLite is the recommended authoritative store.

Reasons:

- atomic transactions across related scope, markup, result, task, and artifact changes;
- reliable recovery and integrity checking;
- efficient filtering and full project queries;
- a clean schema-migration mechanism;
- concurrent readers for Project and Context Windows;
- fewer partial-write cases than a graph of JSON files;
- easy local backup as one database plus one manifest.

For a normal local project root, use:

- WAL mode while the project is open;
- foreign keys;
- explicit schema migrations;
- prepared statements;
- bounded busy timeouts;
- transaction-scoped repository writes;
- periodic checkpointing;
- startup integrity checks after an unclean shutdown.

For a OneDrive, SharePoint, reparse-point, or other cloud-synced project root, do not open the portable `.redbeam/project.db` in WAL mode. Use cloud-safe mode:

- keep the active transactional database at `%LOCALAPPDATA%\REDBEAM\Projects\<projectId>\project.db`;
- retain `.redbeam/project.json` as portable project identity;
- treat `.redbeam/project.db` as a closed, single-file portable snapshot;
- checkpoint the active store and use SQLite's backup API to create a complete temporary snapshot;
- close the temporary snapshot before atomically replacing the portable copy;
- retain the local active store for crash recovery;
- detect an externally changed portable snapshot and require reconciliation rather than silently merging;
- keep rebuildable caches and large working drafts local unless the user explicitly exports them.

`storageMode: auto` selects local-folder or cloud-safe behavior from the canonical root and records the resolved mode in runtime diagnostics. Moving the folder must still preserve project identity and enough portable state to reopen it elsewhere.

SQLite schema versioning is file-format maintenance. It is not a user-facing version-control feature.

### 5.3 `cache`

Contains derived, rebuildable data:

- extracted text;
- OCR output;
- thumbnail cache;
- document render cache;
- preview images;
- optional embeddings or local search indexes.

Deleting `cache` must not delete accepted work.

### 5.4 `drafts`

Contains recoverable working files too large or unsuitable for inline database storage:

- draft artifact bodies;
- temporary marked-PDF builds;
- agent-produced intermediate files.

Database records remain authoritative for status and provenance.

### 5.5 Project boundary

By default, REDBEAM may:

- read project-root content;
- write within `.redbeam`;
- write elsewhere only after a user-selected Save As or explicit file action.

Absolute external source references may be supported later, but the first release should favor project-relative documents.

## 6. Core Data Model

All primary records use stable UUIDs. Timestamps are UTC and rendered in local time.

### 6.1 Project and document records

#### `projects`

- `id`
- `name`
- `root_path_hint`
- `created_at`
- `updated_at`

#### `documents`

- `id`
- `relative_path`
- `display_name`
- `kind` such as drawing, specification, agreement, report, spreadsheet, other
- `discipline`
- `status`
- `size_bytes`
- `modified_at_observed`
- `content_fingerprint`
- `base_content_fingerprint`, nullable
- `annotation_fingerprint`, nullable
- `issue_date`, nullable
- `file_date_hint`, nullable
- `availability` such as local, online_only, downloading, unavailable
- `preferred_working_copy`
- `page_count`
- `missing`
- `created_at`
- `updated_at`

The project-assigned document UUID is authoritative. Path and content fingerprints reconcile moves, renames, and replacements. Derived fingerprints may group exact duplicates and PDFs with the same base pages but different annotations. Those relationships improve navigation and search; they do not form a user-managed document-version tree.

#### `pages`

- `id`
- `document_id`
- `page_index`
- `page_label`
- `sheet_number`, nullable
- `sheet_title`, nullable
- `issue_date`, nullable
- `width_pdf_points`
- `height_pdf_points`
- `rotation`

### 6.2 Scope records

#### `estimates`

- `id`
- `name`
- `state`
- `source_estimate_id`, nullable
- `created_at`
- `updated_at`
- `exported_at`, nullable

An Estimate is one bidding round under a Project. Creating an Estimate starts empty. Copying an Estimate creates independent copies of its active scope definitions without silently copying markups or accepted quantities.

#### `estimate_scopes`

- `estimate_id`
- `scope_id`
- `copied_from_scope_id`, nullable
- `position`
- `created_at`

The contributing documents for an Estimate are derived from accepted markups assigned to its scopes. Folder location does not determine membership.

#### `scopes`

- `id`
- `name`
- `product_type`
- `color`
- `spec_schema_version`
- `spec_json`
- `spec_status` such as draft, confirmed
- `source_refs_json`
- `created_at`
- `updated_at`
- `archived_at`, nullable

A scope contains one current typed specification set. It does not contain nested scope items or a user-facing revision tree.

`spec_json` is validated against the selected type. Application code converts it into typed domain structures:

```text
BaffleSpec
BaffleCassetteSpec
PanelSpec
PlankSpec
CustomAssemblySpec
```

JSON storage provides schema evolution; typed C++ structures provide calculation safety.

### 6.3 Calibration

#### `calibrations`

- `id`
- `document_id`
- `page_index`
- `feet_per_pdf_point`
- `method` such as preset, measured, imported, inferred
- `evidence_json`
- `updated_at`

Only one current calibration is active per page. Results snapshot it.

### 6.4 Markup

#### `markups`

- `id`
- `document_id`
- `page_index`
- `scope_id`, nullable
- `kind`
- `geometry_schema_version`
- `geometry_json`
- `style_json`
- `contents`
- `state` such as draft, accepted, rejected, deleted
- `origin` such as human, agent, import, MCP
- `created_by_task_id`, nullable
- `created_at`
- `updated_at`
- `accepted_at`, nullable
- `deleted_at`, nullable

`scope_id = null` means Document Markup.

Geometry remains normalized to the page:

```json
{
  "coordinateSpace": "normalized-page",
  "points": [[0.125, 0.240], [0.512, 0.240]],
  "closed": false
}
```

Generated layout geometry is stored separately from source markups so it can be recomputed without destroying accepted user input.

### 6.5 Layout and quantity results

#### `calculation_runs`

- `id`
- `scope_id`
- `status`
- `engine_version`
- `input_hash`
- `spec_snapshot_json`
- `calibration_snapshot_json`
- `source_snapshot_json`
- `input_markup_snapshot_json` or normalized referenced snapshot
- `warnings_json`
- `started_at`
- `completed_at`

#### `quantity_results`

- `id`
- `calculation_run_id`
- `scope_id`
- `document_id`, nullable
- `page_index`, nullable
- `quantity_kind`
- `value`
- `unit`
- `breakdown_json`
- `created_at`

#### `layout_components`

- `id`
- `calculation_run_id`
- `document_id`
- `page_index`
- `component_kind`
- `geometry_json`
- `attributes_json`
- `frozen`

This model resolves the DD-to-CD example:

- the scope name and current specifications may remain the same;
- changing panel size affects new calculations;
- a prior result retains the panel-size, calibration, markup, and source fingerprints used when it was calculated;
- the user is not asked to manage a scope-version hierarchy.

### 6.6 Tasks, messages, and context

#### `tasks`

- `id`
- `title`
- `status`
- `provider_at_creation`
- `created_at`
- `updated_at`
- `last_activity_at`

#### `messages`

- `id`
- `task_id`
- `role`
- `body`
- `status`
- `created_at`

#### `context_references`

- `id`
- `task_id`
- `document_id`, nullable
- `page_index`, nullable
- `scope_id`, nullable
- `markup_id`, nullable
- `evidence_locator_json`
- `label`

#### `change_sets`

- `id`
- `task_id`
- `title`
- `summary`
- `risk`
- `status` such as proposed, accepted, rejected, superseded
- `operations_json`
- `created_at`
- `decided_at`

Every agent mutation is represented as one or more explicit operations in a change set before acceptance.

### 6.7 Artifacts

#### `artifacts`

- `id`
- `task_id`, nullable
- `type` such as marked_pdf, takeoff_report, evidence_report
- `title`
- `status` such as generating, ready, saving, exported, failed
- `draft_path`
- `content_hash`
- `provenance_json`
- `created_at`
- `updated_at`

#### `artifact_exports`

- `id`
- `artifact_id`
- `destination_path`
- `result`
- `error`
- `exported_at`

Each `Accept and Save` invocation opens Save As. A previous export path is history, not an automatic overwrite destination.

### 6.8 Activity and jobs

#### `activity`

- `id`
- `actor`
- `action`
- `entity_type`
- `entity_id`
- `summary`
- `details_json`
- `created_at`

#### `jobs`

- `id`
- `type`
- `task_id`, nullable
- `status`
- `progress`
- `checkpoint_json`
- `error`
- `created_at`
- `updated_at`

## 7. Scope Specification Contracts

The first schema version should encode the prototype's current meaning with stronger types.

### 7.1 Shared fields

- profile width and height in canonical units;
- spacing;
- stock length;
- maximum connector spacing;
- yield granularity;
- seam alignment where applicable;
- preview-display preferences separated from calculation inputs.

### 7.2 Type fields

- Baffle Cassette: cassette width;
- Panels: panel width, panel length, perimeter trim stock, panel granularity;
- Planks: plank width, reveal spacing, rail length, minimum rail spacing, maximum rail spacing, perimeter trim stock.
- Custom Assembly: system description, primary and module dimensions, member/profile dimensions, spacing pattern, finish/material, perforation/acoustics, suspension/attachment, exclusions, notes, and source references. Its calculation mode is manual until a validated engine is registered.

The Custom Assembly contract is a typed fallback, not arbitrary user-defined key/value metadata. It allows real hybrid systems to remain accurate without inventing scope hierarchy or pretending that an unsupported calculator applies.

### 7.3 Separate calculation from presentation

Values such as:

- dim PDF;
- show overflow;
- show joiners;
- show caps;
- show connectors;
- preview active;

are viewer preferences, not material specifications. They may remain associated with a scope for convenience, but should be stored in scope presentation settings rather than included in the calculation input hash.

### 7.4 Validation

Every specification edit is validated before commit:

- positive dimensions;
- recognized units;
- valid minimum/maximum relationships;
- valid granularity values;
- product-type-specific required fields;
- no silent fallback from invalid strings.

The UI may preserve an unfinished draft form, but an invalid form cannot become the accepted current specification.

## 8. Command and Query Architecture

All meaningful mutations use typed commands:

```text
CreateScope
UpdateScopeSpecifications
ArchiveScope
SetPageCalibration
CreateMarkup
UpdateMarkup
AssignMarkupToScope
DeleteMarkup
RunScopeCalculation
FreezeLayout
CreateTask
SubmitTaskMessage
ProposeChangeSet
AcceptChangeSet
RejectChangeSet
GenerateArtifact
ExportArtifact
```

Queries are read-only:

```text
GetProjectSummary
ListDocuments
GetDocumentNavigation
SearchProject
ListScopes
GetScopeWorkspace
GetPageMarkupProjection
GetCalculationResult
GetTask
ListArtifacts
GetActivity
GetJobStatus
```

Each command:

- validates project and entity identity;
- checks the project boundary and authority;
- runs in a transaction where data changes;
- emits domain events after commit;
- records activity;
- returns stable error codes plus user-facing text.

UI controls, agent tools, and MCP methods call these same contracts.

## 9. Calculation Engine

### 9.1 Target package

Extract the existing calculation behavior into a headless library:

```text
redbeam/domain/calculation/
  calculation_input.h
  calculation_output.h
  baffle_calculator.*
  cassette_calculator.*
  panel_calculator.*
  plank_calculator.*
  geometry.*
  yield.*
  validation.*
```

### 9.2 Required properties

- deterministic for the same normalized input;
- no QWidget or UI-state dependency;
- no `QSettings`;
- no implicit current document;
- no mutation of Okular annotations;
- explicit warnings and blockers;
- stable serialization for fixtures;
- engine version included in every result.

### 9.3 Preview and accepted result

Live preview may calculate from:

- current accepted scope specifications;
- current accepted markups;
- a window-local draft form.

It is ephemeral until accepted or explicitly frozen.

An accepted result writes a `calculation_run`, quantities, and optionally layout components in one transaction. It includes input snapshots.

### 9.4 Freeze Layout

`Freeze Layout` preserves selected layout geometry from automatic repositioning. It does not change the scope specification and does not imply that every quantity is historically immutable.

Frozen components retain:

- calculation-run origin;
- source document/page;
- normalized geometry;
- component attributes;
- accepted timestamp.

## 10. Viewer Integration

### 10.1 `ViewerHost`

A REDBEAM wrapper around the Okular Part/PageView.

Responsibilities:

- open and display one selected project document;
- expose current page, zoom, rotation, scale, and selection;
- relay page and viewport changes;
- attach the REDBEAM input adapter;
- request project markup projections;
- render overlays;
- provide screenshot and navigation capabilities;
- expose Okular commands through the REDBEAM command registry.

It does not own scopes, markups, calculations, tasks, or artifacts.

### 10.2 `MarkupInputAdapter`

Wraps current `PageViewAnnotator` behavior.

It translates:

```text
pointer interaction
  -> normalized draft geometry
  -> CreateMarkup or UpdateMarkup command
  -> committed markup event
  -> refreshed overlay projection
```

During migration, the adapter may still create temporary Okular annotations internally. The project store becomes authoritative before hidden PDF payload persistence is removed.

### 10.3 `OverlayProjection`

Produces a window-specific render list from project state:

- accepted and draft markups;
- active/visible scope filtering;
- current layout preview;
- frozen components;
- selection and hover state;
- optional document dimming.

The projection is owned by a viewer instance. It must not use global static maps keyed by raw page pointers.

### 10.4 Active and visible scope

The project has scopes; each window has view state:

- active scope;
- visible scopes;
- bottom-workspace expansion level;
- selected markup;
- selected document and page.

Project and Context Windows link active scope by default. The Context Window may be unlinked for comparison. Visibility is always window-local.

## 11. UI Composition

### 11.1 Project Window

```text
ProjectWindow
  ProjectTopBar
  ProjectLeftNavigation
  ViewerHost
  RightWorkspace
    ChatView
    EstimatesView
      EstimateList
      EstimateOverview
        AffectedFiles
        ScopeList
      ScopeOverview
        ScopeSpecifications
        ScopeQuantities
        MarkupList
    ProjectCenter
      ReviewQueue
      ArtifactList
      ActivityView
  BottomScopeWorkspace
    ScopeDock
    ScopeShelf
    ScopeWorkbench
```

### 11.2 Context Window

```text
ContextWindow
  ContextTopBar
  CompactNavigation
  ViewerHost
  BottomScopeWorkspace
```

It does not create:

- a second task list;
- Chat;
- artifacts;
- activity;
- app Settings;
- independent project state.

### 11.3 Left navigation

The left side presents:

- Documents;
- TOC/Bookmarks for the selected PDF as one adaptable navigation surface;
- project Search;
- compact document filters and missing-file state.

The Files projection keeps Working Documents, Recent Documents, and All Project Files. One compact view filter can project Current Work, Drawings and Issues, Specifications and Decisions, Deliverables, References, or All Files over the same catalog. Search collapses exact duplicates by default while retaining every path and groups same-base/different-annotation PDFs as related copies.

Okular's existing thumbnail, bookmark, and TOC data should be adapted into this navigation rather than duplicated.

### 11.4 Bottom workspace

The Dock, Shelf, and Workbench are different projections of the same view model.

For many scopes:

- pinned scopes appear first;
- recent scopes fill remaining direct slots;
- `+N` opens the searchable scope chooser;
- the active scope always remains visible;
- scope chips do not wrap into uncontrolled rows.

Markup and measurement tool activation uses the command registry and `MarkupInputAdapter`.

### 11.5 Right workspace

The right workspace is project-owned, not document-owned. Its context follows the selected task and the user's document/scope focus without losing task history.

## 12. Native Agent Architecture

```mermaid
flowchart LR
    Chat["Right workspace Chat"] --> Orchestrator["AgentOrchestrator"]
    Orchestrator --> Provider["Selected provider adapter"]
    Orchestrator --> ToolRegistry["Project Tool Registry"]
    ToolRegistry --> Queries["Project queries"]
    ToolRegistry --> Drafts["Draft ChangeSet builder"]
    Drafts --> Review["Review manager"]
    Review -->|Accept| Commands["Project commands"]
    Commands --> Store["ProjectStore"]
```

### 12.1 Provider selection

Provider is selected globally in app Settings:

- Claude; or
- Codex.

The Chat composer does not switch providers and the app does not invoke both in parallel by default.

Authentication must use provider-supported mechanisms. Product copy must not promise that an existing consumer subscription can be reused until the relevant provider explicitly supports the chosen desktop integration.

### 12.2 Agent tools

The native agent receives capability-limited tools such as:

- list and search project documents;
- read text and evidence spans;
- navigate or request a page render;
- list scopes and read typed specifications;
- inspect accepted markup and results;
- create draft scopes, markups, measurements, or changes;
- run deterministic calculations;
- generate draft artifacts;
- write a user-authorized project file.

Tools return evidence references and stable entity IDs.

### 12.3 Review boundary

Read-only operations may execute immediately.

Mutating operations produce a change set showing:

- what will change;
- affected documents, pages, scopes, or files;
- evidence used;
- confidence and unresolved uncertainty;
- whether the action is destructive.

Accept applies the change set transactionally. Reject records the decision. Revise returns it to the task with instruction.

Destructive accepted actions require a confirmation at application time.

### 12.4 Learning direction

REDBEAM should capture structured examples of:

- proposed versus accepted geometry;
- proposed versus corrected specifications;
- quantity comparison;
- evidence selected;
- rejection reason;
- task outcome.

This is evaluation and training-data preparation, not automatic model training.

Any later pre-training, fine-tuning, or post-training system requires:

- explicit user and organization consent;
- project confidentiality controls;
- de-identification and retention policy;
- dataset export and deletion controls;
- held-out evaluation;
- provider-specific legal and technical review.

## 13. MCP and Automation Architecture

The local MCP server remains supported.

### 13.1 Application gateway

Replace the fixed per-Part discovery model with one application-level gateway.

The gateway publishes:

- application instance ID;
- protocol version;
- capability list;
- local endpoint and token;
- open project summaries without sensitive content;
- updated timestamp.

Requests explicitly target:

```json
{
  "projectId": "uuid",
  "documentId": "uuid",
  "windowId": "uuid-or-null"
}
```

Window targeting is necessary only for viewport operations. Data operations target the project.

### 13.2 Compatibility

Protocol version 2 should:

- retain version 1 method adapters where practical;
- add project, document, and window addressing;
- add capability negotiation;
- return stable error codes;
- separate draft mutations from accepted mutations;
- surface job IDs for long operations.

The current MCP server can first adapt old tools to the focused project/document. New project-aware tools can be introduced without breaking existing clients.

### 13.3 Shared authority

MCP and native Chat both use the same:

- queries;
- command validation;
- project boundary;
- calculation engine;
- review rules where applicable;
- activity log.

MCP is not allowed to bypass project safety by calling widget internals.

## 14. Search and Evidence

### 14.1 Index pipeline

```text
file watcher
  -> document catalog reconciliation
  -> local/cloud availability check without forced bulk hydration
  -> text extraction
  -> bookmark/TOC extraction
  -> OCR when needed
  -> evidence segmentation
  -> keyword index
  -> optional semantic index
```

### 14.2 Evidence reference

Every agent answer or report citation should be able to point to:

- document UUID and relative path;
- page index and displayed page label;
- extracted sheet number/title and issue date when available;
- text span or normalized region;
- observed source fingerprint;
- extraction method;
- optional snapshot image.

This makes evidence resilient to project-folder moves and explicit when a source document changes.

### 14.3 File changes

When a file changes:

- mark its index stale;
- compute a new observed fingerprint;
- retain existing accepted result snapshots;
- warn when opening a result based on an older source fingerprint;
- reindex in the background;
- never silently recalculate accepted results.

## 15. Tasks and Background Work

Tasks are durable project entities, not transient Chat sessions.

Long work runs as persisted jobs:

- indexing;
- OCR;
- comparison;
- takeoff analysis;
- artifact generation;
- future spreadsheet exchange.

Project switching does not stop a job.

Closing the last visible project window while jobs are active prompts:

- keep working in background;
- stop work and close project;
- cancel.

The app may keep a tray/background process only if this behavior is clear and controllable. Otherwise the process remains open without a visible project window and exposes a compact running-work indicator.

## 16. Artifact Lifecycle

```mermaid
stateDiagram-v2
    [*] --> Generating
    Generating --> Ready
    Generating --> Failed
    Ready --> Saving: Accept and Save
    Saving --> Exported: Save succeeds
    Saving --> Ready: Cancel
    Saving --> Ready: Write fails
    Ready --> Superseded: New draft replaces it
    Exported --> Ready: Regenerate
```

Initial generators:

- marked-up PDF;
- takeoff report;
- evidence report.

The existing takeoff exporter can be wrapped as the first generator. Its raster-page limitation remains visible until a vector-preserving exporter replaces that part.

## 17. Transactions, Undo, and Concurrency

### 17.1 Transactions

Use one database transaction for changes that must stay consistent, such as:

- accepting a change set and all its operations;
- accepting a markup plus its first calculation;
- deleting a scope and unassigning or archiving dependent markups;
- writing a completed calculation run and quantity rows.

### 17.2 Undo

Viewer-local temporary drawing can use existing interaction undo.

Committed project undo should operate on command history:

- command type;
- entity IDs;
- before/after payload;
- transaction ID;
- actor;
- timestamp.

Agent acceptance is one undo boundary. Undo must not rewrite an exported file.

### 17.3 Multi-window consistency

After commit:

- repositories emit domain events;
- both windows refresh affected projections;
- a draft being edited in one window is not silently overwritten by another;
- conflicting scope-form edits show a clear reload/keep-draft decision;
- window view state remains independent.

One process and one `ProjectSession` eliminate most write conflicts.

## 18. Recovery and Data Safety

### 18.1 Startup recovery

On project open:

1. validate `project.json`;
2. open SQLite and apply supported migrations;
3. run a quick integrity check if the last shutdown was unclean;
4. recover or mark interrupted jobs;
5. reconcile document paths and fingerprints;
6. restore Project Window state;
7. restore the Context Window only if the user enabled window restoration;
8. begin incremental indexing.

### 18.2 Atomic files

Manifest, discovery, and small side files use write-temp, flush, and atomic replace.

Artifacts are built in `.redbeam/drafts`, then copied to the chosen destination. A failed copy does not remove the ready draft.

### 18.3 Backups

Before a database schema migration:

- checkpoint WAL in the active store when WAL is enabled;
- create a timestamped database backup in local recovery storage;
- publish a closed portable snapshot to `.redbeam` using temporary-file plus atomic replacement;
- keep a bounded number;
- verify the new schema before removing the migration lock.

This is format recovery, not user-visible version control.

## 19. Security and Privacy

- provider credentials remain in OS/application credential storage, never in the project database;
- the application-level provider setting is separate from project files;
- bridge tokens are short-lived and local-user scoped;
- local automation endpoints reject unauthenticated calls;
- agent file tools enforce canonical project-root boundaries;
- external writes require explicit user selection or authorization;
- task and activity data may contain confidential project information and stays local unless sent deliberately to the selected provider;
- provider calls expose what project content is being sent and respect organization policy;
- logs redact credentials and avoid dumping document content by default.

## 20. Diagnostics

Add structured, bounded diagnostics for:

- project open and migration;
- document reconciliation;
- viewer load;
- command completion and failure;
- calculation duration and input hash;
- index job progress;
- provider request status without hidden chain-of-thought;
- artifact generation/export;
- automation connection and protocol version.

A support bundle should include:

- app/build version;
- schema version;
- recent redacted logs;
- enabled capabilities;
- integrity-check result;
- job summaries.

It should not include source documents or project database content unless the user explicitly selects them.

## 21. Recommended C++ Interfaces

Illustrative contracts:

```cpp
class ProjectSession {
public:
    ProjectId id() const;
    ProjectQueries &queries();
    ProjectCommands &commands();
    ProjectEvents &events();
    JobQueue &jobs();
};

class ProjectCommands {
public:
    Result<ScopeId> createScope(const CreateScope &);
    Result<void> updateScope(const UpdateScopeSpecifications &);
    Result<MarkupId> createMarkup(const CreateMarkup &);
    Result<CalculationRunId> runCalculation(const RunScopeCalculation &);
    Result<void> acceptChangeSet(const AcceptChangeSet &);
};

class ViewerHost {
public:
    Result<void> openDocument(DocumentId);
    ViewerState state() const;
    void setMarkupProjection(const MarkupProjection &);
    ViewerCapabilities capabilities() const;
};

class CalculationEngine {
public:
    CalculationOutput calculate(const CalculationInput &) const;
};
```

The exact names may change. The separation of authority should not.

## 22. Key Architecture Decisions

| Decision | Choice | Reason |
|---|---|---|
| PDF engine | Keep Okular | Working, capable, and already integrated |
| Product shell | REDBEAM project shell | Approved product model is project-based |
| Process model | One process, multiple top-level windows | Shared session and simpler consistency |
| Project persistence | Manifest plus SQLite | Transactions, recovery, queries, migration |
| Cloud-synced roots | Local active SQLite plus portable closed snapshot | Avoid live WAL and sync-lock corruption while preserving folder portability |
| Source PDF behavior | Read-only by default | Protect evidence and remove payload/autosave coupling |
| Geometry | Normalized page coordinates | Existing compatibility and resolution independence |
| Scale | Feet per PDF point | Existing canonical model |
| Estimate history | Independent bidding rounds plus immutable accepted-result snapshots | Scope evolution without manual document-stage management |
| Calculation | Headless deterministic library | Testability and shared use |
| UI/agent/MCP | Shared commands and queries | One behavior and authority model |
| Context Window | Separate viewer host, shared project session | Safe QWidget ownership and shared data |
| Agent mutation | Draft change sets | Reviewable and auditable |
| Provider | One app-level provider | Matches approved UX |
| Artifact saving | Save As every accepted attempt | Matches explicit user decision |

## 23. Definition of Architectural Completion

The target architecture is in place when:

- a project folder opens one shared session and creates `.redbeam`, selecting local-folder or cloud-safe storage correctly;
- two project windows can remain open for different projects;
- a Project and Context Window show different project documents while sharing scopes and markups;
- Estimates own independent scopes and use validated typed specifications, including the non-calculating Custom Assembly fallback;
- REDBEAM markups and calibrations survive restart without modifying source PDFs;
- accepted results retain complete input snapshots;
- Dock, Shelf, Workbench, left navigation, and right workspace use project view models;
- tasks, review cards, and artifacts persist;
- native agent and MCP use the same project services;
- every artifact Save As behaves as specified;
- v3 prototype payloads can be imported;
- protected regression and migration tests pass.
