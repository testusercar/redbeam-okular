# REDBEAM Current Architecture Inventory

Status: Implementation baseline for the working Okular-based application  
Applies to: `okular-redbeam` and `redbeam-mcp-server`  
Prepared: July 30, 2026

## 1. Purpose

This document records what exists before the redesign begins.

It is intentionally descriptive rather than aspirational. Its job is to:

- identify the working parts that must be preserved;
- locate the current REDBEAM responsibilities in the Okular fork;
- explain how data is currently stored and recovered;
- identify where the current document-based model conflicts with the approved project model;
- establish a testable baseline for staged migration.

The active product is the Okular-based application. The older Tauri shell is discarded and is not an implementation target.

No application code was changed while preparing this inventory.

## 2. Executive Finding

The current prototype has a strong document engine and a useful takeoff engine, but its REDBEAM product responsibilities are concentrated in document-level UI classes.

The working foundation is:

- Okular document loading, rendering, navigation, text search, bookmarks, annotations, printing, and PDF interaction;
- normalized page-coordinate geometry;
- page calibration expressed canonically as feet per PDF point;
- typed scope calculations for Baffle, Baffle Cassette, Panels, and Planks;
- REDBEAM markup and measurement tools integrated with `PageViewAnnotator`;
- takeoff package generation;
- a local automation bridge and MCP server with passing contract and regression tests.

The principal constraint is architectural:

- scopes are currently owned by one document;
- persistence is split across `QSettings`, hidden PDF annotations, and native PDF save behavior;
- scope UI, calculations, annotation lifecycle, persistence, and export live together in one large panel;
- the bridge addresses the currently active document rather than a project;
- the shell is organized around document tabs rather than project sessions.

The redesign should keep the working PDF and geometry substrate, then move REDBEAM state and product behavior outward into a project session and project store.

## 3. Runtime Shape Today

```mermaid
flowchart LR
    Shell["Okular Shell<br/>KParts main window"] --> Tabs["QTabWidget<br/>one Part per document"]
    Tabs --> Part["Okular Part"]
    Part --> Document["Okular Document"]
    Part --> PageView["PageView + PageViewAnnotator"]
    Part --> ScopePanel["RedbeamScopePanel<br/>right-side widget"]
    Part --> ScopeHud["RedbeamScopeHud<br/>bottom overlay"]
    Part --> Bridge["RedbeamAutomationBridge<br/>local named pipe"]
    ScopePanel --> Settings["QSettings"]
    ScopePanel --> PdfPayload["Hidden payload annotations<br/>inside PDF model"]
    ScopePanel --> Overlay["RedbeamOverlayManager"]
    Bridge --> Discovery["Single temp discovery file"]
    Discovery --> MCP["redbeam-mcp-server"]
```

This shape is document-centric. Opening another PDF creates another `Part`, another scope store, another panel, and another bridge.

## 4. Source Inventory

### 4.1 Okular shell and part

| Source | Current responsibility | Redesign disposition |
|---|---|---|
| `okular-redbeam/shell/shell.cpp` | Main window, welcome state, document tabs, active Part switching, shell actions | Replace the visible document-tab product shell with a project shell; reuse applicable KParts hosting behavior |
| `okular-redbeam/part/part.cpp` | Creates the document, PageView, sidebar, REDBEAM panel, HUD, bridge, scale controls, export action, hydration, and autosave behavior | Keep as the viewer integration seam initially; progressively remove project data, REDBEAM persistence, and product chrome |
| `okular-redbeam/part/part.h` | Part API and REDBEAM hydration/autosave state | Narrow to a viewer adapter contract |
| Okular core and generators | PDF rendering, navigation, text, annotations, printing, document formats | Preserve and avoid unnecessary modification |
| `PageView` and `PageViewAnnotator` | PDF canvas, input, annotation tools, REDBEAM geometry interactions and snapping | Preserve working behavior; wrap REDBEAM commands behind an adapter before extraction |

### 4.2 REDBEAM components in the Part

| Source | Current responsibility | Observed constraint | Redesign disposition |
|---|---|---|---|
| `redbeamscopepanel.cpp` | Scope CRUD, specification forms, calculations, previews, BOM, markup lists, persistence, payload restore, annotation lifecycle, export, and detached panel | Approximately 7,800 lines and more than 370 KB; combines domain, storage, viewer, and UI concerns | Characterize first, then split by responsibility |
| `redbeamscopepanel.h` | Scope definition/store and panel surface | Scope store is tied to `documentPath` | Replace with project-level repositories and view models |
| `redbeamscopehud.cpp` | Bottom scope pills and markup/measurement actions | Directly drives annotator state; all scopes are rendered as pills | Reuse interaction intent; replace visual implementation with Dock/Shelf/Workbench |
| `redbeamautomationbridge.cpp` | Local JSON protocol, scope/scale/markup/navigation automation | One bridge per Part and one fixed discovery file | Preserve protocol behavior initially; move endpoint to the application/project service |
| `redbeamscalecontext.cpp` | Canonical PDF-point conversions, calibration persistence, legacy conversion | Calibration persistence is path/page keyed in `QSettings` | Retain math; move persisted values to the project store |
| `redbeamoverlaymanager.cpp` | Paints line, dot, polygon, and dim overlays | Global static state keyed by raw `Okular::Page*` | Replace storage with viewer-owned overlay projections |
| `redbeamtakeoffexporter.cpp` | Writes takeoff report PDF and TSV sidecar | Writes immediately; report pages are rasterized | Keep exporter behind artifact review and Save As; improve fidelity later |
| `redbeamdocumentidentity.cpp` | Path and content fingerprints | Useful recovery identity, not an authoritative project document ID | Retain as evidence for reconciliation; add project-assigned document UUIDs |

### 4.3 MCP server

`redbeam-mcp-server` is an external, dependency-light Node.js MCP server. It:

- reads the REDBEAM bridge discovery file;
- connects to the application's local named pipe;
- exposes navigation, search, scale, scope, calculation, markup, geometry, pattern, comparison, and deletion tools;
- uses source-PDF and optional geometry/OCR helpers for some operations;
- restores viewer state after temporary navigation where applicable.

The server is already a useful product surface. It should not be replaced merely to build native Chat. Native Chat and MCP should ultimately share the same application service and command contracts.

## 5. Current Scope Model

The current scope definition is:

```text
Scope
  id
  label
  type
  parameters JSON object
```

The canonical product types are:

- Baffle;
- Baffle Cassette;
- Panels;
- Planks.

The current parameters include a common set and type-specific values.

### 5.1 Common calculation and display inputs

- scope color;
- profile width and height;
- spacing and unit;
- stock length and unit;
- maximum connector spacing and unit;
- yield granularity;
- seam alignment;
- layout preview state;
- overflow-preview visibility;
- dim-PDF behavior;
- joiner, end-cap, and connector visibility.

### 5.2 Type-specific inputs

- Baffle Cassette: cassette width and unit;
- Panels: panel width, panel length, perimeter trim stock, and panel granularity;
- Planks: plank width, reveal spacing, rail length, minimum and maximum rail spacing, and perimeter trim stock.

These fields are the baseline for the approved typed scope specifications. The redesign should preserve their meaning and calculations even if labels, validation, storage shape, and UI are improved.

### 5.3 Current ownership

`RedbeamScopeStore::setDocumentPath()` loads the scope list for that document. The settings key is derived from the document path fingerprint, with a content-fingerprint recovery key for moved or renamed files.

Consequences:

- the same logical scope must currently be recreated in each PDF;
- a scope cannot naturally span specifications, agreements, and several drawing disciplines;
- changing one document's scope definition does not update the equivalent scope in another document;
- project-level Chat and reporting do not have one authoritative scope record.

This is the central model mismatch the migration must resolve.

## 6. Current Markup and Geometry Model

REDBEAM geometry is represented through Okular annotations and normalized page coordinates.

Current managed items include:

- scope areas;
- cutouts;
- pattern origins;
- pattern directions and direction zones;
- polyline measurements;
- dimensions;
- generated or frozen layout annotations;
- REDBEAM payload annotations.

Scope membership and markup kind are inferred in part from the annotation `uniqueName`. Scope identifiers are encoded into names using a scope slug.

This has enabled fast prototyping, but names are carrying database semantics. The target model should:

- assign every markup a stable UUID;
- store scope membership as an explicit nullable foreign key;
- store kind as an explicit field;
- store normalized geometry as structured data;
- use Okular annotations as an interaction/rendering adapter, not the authoritative database.

The canonical geometry convention should remain normalized page coordinates. It is one of the prototype's most valuable compatibility decisions.

## 7. Current Calculation Model

Scope layout and quantity calculations are presently implemented largely as static and member functions in `redbeamscopepanel.cpp`.

They read:

- the current scope parameters;
- page geometry and REDBEAM annotations;
- page calibration;
- direction and origin annotations;
- cutouts and area boundaries.

They produce:

- computed product layouts;
- component segments and points;
- preview overlays;
- quantity and BOM values;
- warnings and preflight failures;
- report tables and rendered pages.

The calculations work, but their inputs are reached through UI and Okular objects. This makes them difficult to test independently and prevents clean historical snapshots.

The target calculation engine should be deterministic and headless:

```text
CalculationInput
  typed scope specification
  page geometry
  normalized accepted markups
  calibration snapshot
  source document fingerprint

CalculationOutput
  quantities
  component geometry
  warnings
  trace and input snapshot
```

The existing algorithms should be moved, not reimagined, after regression fixtures exist.

## 8. Current Scale Model

The canonical stored and calculated scale is feet per PDF point.

`redbeamscalecontext` already supplies:

- PDF-page dimensional context;
- normalized-point to PDF-point conversion;
- length and area calculations;
- scale preset conversion;
- migration from a legacy Okular-unit basis;
- page-level scale read and write.

This convention should remain authoritative.

The persistence location should change from `QSettings` keyed by document path/page to a project-store calibration record keyed by project document UUID and page index.

Every accepted quantity result should retain its calibration value and calibration provenance. Later scale changes must not silently alter a prior result.

## 9. Current Persistence and Recovery

The prototype uses three overlapping persistence mechanisms.

### 9.1 `QSettings`

`QSettings` stores:

- document-keyed scopes;
- managed annotation XML payloads;
- payload backups and content-fingerprint recovery values;
- page calibration values and scale presets;
- UI and autosave preferences.

This data is machine/profile local and not naturally project portable.

### 9.2 Hidden PDF payload annotations

The panel creates hidden, non-printing text annotations on page 1. A compressed and Base64-encoded payload is split into chunks named `redbeam-payload-####`.

Payload version 3 contains:

- document path hint;
- scopes;
- serialized managed annotations;
- calibration unit;
- page calibration values.

This makes some REDBEAM state travel with the PDF, but it also couples project data to the source document and creates save/reload complexity.

### 9.3 Native PDF save and autosave

The Part has additional logic to:

- gate hydration until REDBEAM state is restored;
- suppress saves under several conditions;
- strip and restore managed annotations around native save;
- preserve viewport state;
- avoid data loss during copy/swap behavior;
- handle cloud-synced, read-only, externally modified, and protected files.

This is operationally risky for a project application whose source PDFs should normally remain source evidence.

### 9.4 Target persistence rule

The source PDF should be read-only by default from REDBEAM's perspective.

REDBEAM project data should live in `.redbeam`. A marked-up PDF should be generated as an artifact and written only after explicit Save As. Native PDF editing can remain available as a separate Okular capability, but it should not be how project scopes and takeoff state are persisted.

## 10. Current Window and Navigation Model

The Okular shell uses a `QTabWidget`:

- each open document is a separate `Part`;
- one shell window may show several document tabs;
- the active Part provides the current sidebar and actions;
- the tab bar is hidden when only one document is open.

The REDBEAM scope panel is inserted beside the document in a splitter. The HUD floats over the lower edge of the viewer.

The panel can be popped out, but the result is a detached scope panel, not the approved Context Window.

The target model differs:

- one Project Window per project;
- several projects may have separate top-level windows;
- documents are selected in the left navigation rather than presented as project tabs;
- one reduced-chrome Context Window may show another document or page in the same project;
- both windows share one project session and project data;
- only the Project Window owns Chat, tasks, artifacts, and activity.

## 11. Current Automation Boundary

The automation bridge:

- creates a unique local server name and random token;
- writes server name, token, process ID, protocol version, timestamp, and current document to a discovery file;
- uses newline-delimited JSON requests and responses;
- blocks REDBEAM methods until document hydration completes;
- reports protocol version 1.

The bridge supports methods for:

- state and viewport screenshots;
- text search and page navigation;
- scale read/write;
- scope list, create, update, delete, and calculation;
- area, cutout, direction, polyline, and dimension creation;
- annotation list and deletion.

The discovery path is a single fixed temp file. The last active Part to write it wins. This is not sufficient for multiple documents, project windows, or contextual windows.

The target automation boundary should expose:

- an application endpoint;
- a project registry;
- explicit `projectId`, `documentId`, and optional `windowId` targeting;
- capability and protocol negotiation;
- one authorization and audit path shared by MCP and native agent tools.

## 12. Baseline Tests

### 12.1 Existing C++ coverage

The visible REDBEAM-specific C++ autotest covers document identity:

- a content identity survives a rename;
- content identity changes when file content changes.

There is not yet comparable isolated C++ coverage for the calculation engine, scope persistence, migration, markup geometry, or multi-window state.

### 12.2 Existing MCP coverage

The MCP server includes:

- contract tests;
- calculation regression contract tests;
- deletion lifecycle regression tests;
- smoke and live end-to-end scripts.

On July 30, 2026, the non-live suite passed:

```text
Redbeam MCP contract tests passed.
Redbeam calculation regression contract tests passed.
Redbeam explicit deletion lifecycle regression checks passed.
```

These contracts form an immediate compatibility gate during migration.

## 13. Design-to-Code Gap

| Approved direction | Current implementation | Required change |
|---|---|---|
| Project folder plus `.redbeam` | Loose document plus `QSettings` and PDF payload | Add project session and project store |
| Project-wide scopes | Document-owned scopes | Lift scope repository above Part |
| Prior quantity input snapshots | Calculations read current scope and page state | Persist immutable calculation snapshots |
| Left navigation | Okular sidebar plus shell tabs | Build project navigation model around documents and TOC/bookmarks |
| Right Chat/tasks/artifacts | Scope panel occupies right side | Replace with project right workspace |
| Bottom scope workspace | HUD plus right scope panel | Build Dock/Shelf/Workbench using project view models |
| Context Window | Detached scope panel | Add a second viewer host sharing the project session |
| Multi-project windows | Document-centric shell | Add app-level project registry and window manager |
| Native Chat | External MCP only | Add provider adapter and project tool orchestrator |
| Output review and Save As | Direct export | Add artifact draft/review/export lifecycle |
| Source PDFs preserved | REDBEAM state embedded and autosaved in PDF | Store REDBEAM data beside source documents |
| Twelve-plus scopes | One pill per scope | Pinned/recent overflow and searchable chooser |

## 14. What Must Be Protected

The following are migration invariants:

1. Okular remains the PDF substrate.
2. Normalized page coordinates remain the stored geometry convention.
3. Feet per PDF point remains the canonical scale convention.
4. The four current scope types and their calculation meaning remain supported.
5. Existing managed annotations and payload version 3 remain importable.
6. Existing MCP contracts remain green until a deliberately versioned replacement is available.
7. Source documents are never silently overwritten by the new project data model.
8. Existing takeoff results must be reproducible from stored inputs.
9. Multi-window work must not create two competing copies of project state.
10. Redesign work must stay isolated enough that future Okular upstream merges remain practical.

## 15. Architectural Conclusion

REDBEAM does not need a new PDF viewer or a ground-up calculation rewrite.

It needs a project application layer around the working viewer:

- a project registry and shared project session;
- a durable project store;
- explicit domain models and commands;
- a calculation library separated from widgets;
- viewer adapters that translate domain markup to and from Okular;
- project-aware automation and agent services;
- new Project and Context Window compositions.

The safest implementation path is therefore a staged strangler migration: introduce the project layer beside the existing document implementation, route behavior through it one vertical slice at a time, and remove the old persistence and UI only after imported data and calculations are proven equivalent.
