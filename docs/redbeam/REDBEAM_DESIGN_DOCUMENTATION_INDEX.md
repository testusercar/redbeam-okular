# REDBEAM Design Documentation Index

Status: Complete product direction and implementation-planning package; Slice 1 project foundation implemented  
Applies to: Okular/KDE/Qt prototype direction  
Last consolidated: July 31, 2026

## 1. Purpose

This index is the entry point for the REDBEAM operating-model and interface design package.

The package defines:

- how projects, windows, documents, scopes, tasks, and outputs relate;
- the intended Project and Context Window layouts;
- ownership of left, right, top, and bottom interface regions;
- how the agent reads, drafts, acts, and requests review;
- how the command system remains discoverable with minimal chrome;
- the visual design language and reusable components;
- current non-goals and future integration boundaries.

This package began as product and implementation direction. The first authorized code-changing vertical slice is now implemented in `okular-redbeam`; later UI, scope, agent, and output phases remain governed by these documents.

The package now also includes:

- a source-based inventory of the working Okular implementation;
- the target project, persistence, window, viewer, agent, and automation architecture;
- an ordered migration, backlog, data-import, and test plan.

## 2. Recommended Reading Order

### 1. Product model

[REDBEAM Operating Model and UI Direction](REDBEAM_OPERATING_MODEL_AND_UI.md)

The approved baseline. Read this first for the product definition, project model, tasks, agent authority, scopes, workspace ownership, outputs, and Excel direction.

### 2. Primary window

[REDBEAM Project Window Screen Specification](REDBEAM_PROJECT_WINDOW_SCREEN_SPEC.md)

Defines the complete full-project workspace: top document bar, left navigation, document canvas, right workspace, and bottom scope workspace.

### 3. Secondary window

[REDBEAM Context Window Screen Specification](REDBEAM_CONTEXT_WINDOW_SCREEN_SPEC.md)

Defines the reduced-chrome secondary view used to split one project across screens without duplicating Chat, tasks, artifacts, or project administration.

### 4. Scope and takeoff work

[REDBEAM Bottom Scope Workspace Specification](REDBEAM_BOTTOM_SCOPE_WORKSPACE_SPEC.md)

Defines the progressive Dock, Shelf, and Workbench; active and visible scopes; typed scope specifications; markups; measurements; quantities; and stored result inputs.

### 4.1 Estimates

[REDBEAM Estimates Model](REDBEAM_ESTIMATES_MODEL.md)

Defines Estimate ownership, safe scope copying, markup-derived contributing files, persistence, exports, and the compact Estimates/Project Center right-workspace structure.

### 5. Agent work and outputs

[REDBEAM Right Workspace Specification](REDBEAM_RIGHT_WORKSPACE_SPEC.md)

Defines Chat, tasks, context, inline review cards, Project Center records, background work, and the Save As lifecycle.

### 6. Projects and windows

[REDBEAM Project Entry and Switching Specification](REDBEAM_PROJECT_ENTRY_AND_SWITCHING_SPEC.md)

Defines Startup Home, project-folder entry, switching among project windows, session restoration, missing folders, Context Window ownership, and running-work behavior.

### 7. Commands

[REDBEAM Commands and Menus Specification](REDBEAM_COMMANDS_AND_MENUS_SPEC.md)

Defines the command palette, compact menus, context menus, keyboard intent, destructive-action rules, and preservation of useful Okular capabilities.

### 8. Visual language

[REDBEAM Design System and Component Library](REDBEAM_DESIGN_SYSTEM_AND_COMPONENT_LIBRARY.md)

Defines visual principles, layout metrics, semantic tokens, reusable components, interaction states, accessibility, writing style, and design QA.

### 9. Current implementation

[REDBEAM Current Architecture Inventory](REDBEAM_CURRENT_ARCHITECTURE_INVENTORY.md)

Maps the active Okular shell, Part, scope panel, HUD, calculations, persistence, scale, overlays, automation bridge, MCP server, and current tests. It identifies what must be retained, wrapped, migrated, or replaced.

### 10. Target architecture

[REDBEAM Target Technical Blueprint](REDBEAM_TARGET_TECHNICAL_BLUEPRINT.md)

Defines the target application and project sessions, `.redbeam` format, SQLite data model, viewer adapters, calculation engine, Project and Context Window ownership, tasks, artifacts, native agent, MCP gateway, indexing, recovery, and privacy boundaries.

### 11. Delivery plan

[REDBEAM Implementation, Migration, and Test Plan](REDBEAM_IMPLEMENTATION_MIGRATION_AND_TEST_PLAN.md)

Defines the staged strangler migration, legacy v3 payload import, implementation backlog, phase gates, test architecture, risk register, end-to-end acceptance scenarios, and the first two safe vertical slices.

### 12. Workflow validation

[REDBEAM Workflow Validation Report](REDBEAM_WORKFLOW_VALIDATION_REPORT.md)

Records the complete modeled architectural-project workflow review, interaction and responsive checks, long-name and twelve-scope stress testing, accessibility findings, implementation corrections, and readiness verdict.

### 13. Real-project validation

[REDBEAM 44 Wall Street Read-Only Validation](REDBEAM_44_WALL_STREET_READ_ONLY_VALIDATION.md)

Records the final no-code pass against a real cloud-synced architectural project, including drawing-set identity, bookmarks, page labels, duplicate and markup-copy relationships, scope-specification evolution, Custom Assembly needs, future workbook roles, cloud-safe persistence, and sanitized implementation fixtures.

### 14. Slice 1 implementation status

[REDBEAM Slice 1 Implementation Status](REDBEAM_SLICE_1_IMPLEMENTATION_STATUS.md)

Records the delivered project-folder entry, registry, manifest, local/cloud-safe SQLite store, document catalog, left project navigation, recent-project startup behavior, focused test evidence, and deliberate limits of the first code-changing slice.

## 3. Authority and Ownership

Where documents overlap, use this hierarchy:

1. the approved operating model controls product relationships and accepted direction;
2. the most specific screen or workspace specification controls that surface's detailed behavior;
3. the commands specification controls where and how actions are discovered;
4. the design system controls shared visual treatment and component states;
5. this index records coverage but does not replace the detailed specifications.

Examples:

- the operating model defines that scopes are project-wide;
- the bottom-workspace specification defines exactly how scopes appear and expand;
- the commands specification defines where **Edit Scope Specifications** can be invoked;
- the design system defines how the scope pill looks and behaves.

## 4. Consolidated Product Model

### 4.1 Project

A project is an ordinary folder on the user's computer.

REDBEAM:

- treats the chosen folder as the project root;
- stores application-managed project data in a hidden `.redbeam` folder;
- reads and writes only inside that project boundary by default;
- begins indexing in the background;
- keeps the original folder usable outside REDBEAM.

### 4.2 Project windows

Multiple projects are represented by multiple full Project Windows, not tabs.

Rules:

- one full Project Window per normalized project root;
- selecting an open project focuses its existing window;
- each project may have reduced-chrome Context Windows;
- Context Windows belong to their project and are not separate recent projects;
- closing a window and closing a project are distinct actions.

### 4.3 Tasks

A task is a persistent project conversation with:

- messages;
- context;
- activity;
- review decisions;
- draft and accepted outputs;
- a recoverable history.

Tasks may continue while the user works in another project or closes the last visible window after choosing to keep work running.

### 4.4 Provider

The agent provider is selected at application Settings level.

Initial provider choices:

- Claude;
- Codex.

There is no provider switcher in Chat and no automatic parallel use of both providers.

### 4.5 Scope

A scope is one project-wide object with:

- a name;
- a color;
- one current set of typed specifications;
- markups across multiple documents;
- measurements and quantity results;
- related evidence and agent context.

There is no extra scope-item hierarchy. Scope specifications follow the current prototype's typed forms.

### 4.6 Prior quantities

Current scope specifications may change as the project develops.

An existing quantity result retains the scope specifications, scale, calibration, and source references used when that result was created. Changing the current scope does not silently rewrite prior quantities.

This provides historical accuracy without introducing a heavy scope-version system.

### 4.7 Document Markup

General markup that is not assigned to a scope remains valid **Document Markup**.

Unscoped markup status appears compactly in the top document bar and links to review or assignment.

### 4.8 Outputs

Initial artifact types:

- marked-up PDF;
- takeoff report;
- evidence report.

Selecting **Accept and Save** begins the Save As flow. The artifact becomes **Exported** only after the file is saved successfully.

Every attempt asks the user where to save. Cancelling or failing Save As leaves the artifact ready for review.

## 5. Workspace Ownership

| Region | Owns | Does not own |
|---|---|---|
| Top | page, scale, zoom, compact Document Markup status | scope forms, Chat, project management |
| Left | documents, TOC/bookmarks, project content Search | Chat, artifacts, scope details |
| Center | PDFs and document work | persistent navigation or reporting |
| Right | Chat, tasks, draft review, artifacts, activity | measuring tools, scope forms |
| Bottom | markup tools, measuring tools, active and visible scopes, scope details, markups, quantities | Chat, task history, artifact export management |

This ownership remains stable across the product.

The Context Window deliberately omits the right workspace.

## 6. Scope Workspace Model

The bottom workspace expands progressively:

### Dock

Always-visible compact tools and scope controls.

### Shelf

Quick scope switching, visibility, current specification summary, recent markups, and quantity summary.

### Workbench

Detailed typed specifications, markup review, measurement data, quantity results, and stored input snapshots.

The expanded workspace docks below the canvas and reduces the document viewport. It does not cover the drawing.

For twelve or more scopes, the Dock shows pinned and recent scopes plus **+N** and a searchable chooser.

## 7. Agent Operating Model

The agent can:

- read and index project files;
- search across drawings, specifications, agreements, and reports;
- answer with evidence references;
- propose scope values, markups, measurements, and reports;
- write project files within its allowed boundary;
- prepare artifacts for review;
- learn from accepted and rejected project work.

The agent works with review boundaries:

- low-risk drafts remain proposed until accepted;
- file writes are reported;
- destructive accepted changes require confirmation;
- uncertainty and missing evidence are shown;
- a task records its context and decisions.

The long-term objective is human-level performance on routine takeoff and document work at much higher speed. Product UX must therefore support training, evaluation, correction, and visible evidence rather than treating the agent as an unreviewable black box.

## 8. Excel Boundary

Native work with an open Excel workbook is a far-future integration, not an immediate dependency.

The preferred eventual model is a native Excel companion or add-in that can:

- read the open workbook with user-granted access;
- map cells and tables to REDBEAM scope and takeoff data;
- move takeoff and specification information between project PDFs and Excel;
- preserve cell-level provenance;
- stage and review writes before committing them.

REDBEAM remains authoritative for evidence, document references, markup, and takeoff provenance. Excel remains authoritative for its workbook and commercial calculations.

## 9. Explicit Non-Goals

The design package does not introduce:

- a replacement for the active Okular-based prototype;
- project tabs inside one full window;
- a duplicate full Project Window for the same project;
- Chat, tasks, or artifacts in a Context Window;
- provider selection per task or per message;
- simultaneous Claude and Codex execution by default;
- nested scope items;
- arbitrary free-form scope metadata as a substitute for typed specifications;
- automatic historical scope versioning;
- silent recalculation of prior quantities;
- automatic overwriting of accepted output files;
- a permanent classic menu bar;
- a loose-file mode that bypasses the project model;
- version-control workflows;
- immediate live Excel integration.

## 10. Coverage Matrix

| Product area | Baseline | Detailed specification |
|---|---|---|
| Project folder model | Operating Model §§2–3 | Project Entry §§2–5 |
| Multi-project operation | Operating Model §3 | Project Entry §§6–9 |
| Context Window | Operating Model §3 | Context Window, entire document |
| Tasks and Chat | Operating Model §§4–7 | Right Workspace §§4–12 |
| Agent drafts and review | Operating Model §6 | Right Workspace §§10–12; Bottom Workspace §11 |
| Provider behavior | Operating Model §5 | Right Workspace composer and Design System §14.3 |
| Scope model | Operating Model §8 | Bottom Workspace, entire document |
| Markup and measurement | Operating Model §§14–16 | Bottom Workspace §§3–11 |
| Main screen layout | Operating Model §§9–13 | Project Window, entire document |
| Navigation and TOC | Operating Model §11 | Project Window §5; Design System §11 |
| Outputs and Save As | Operating Model §19 | Right Workspace §§13–15 |
| Commands and shortcuts | Project Window §§12–13 | Commands and Menus, entire document |
| Visual language | Operating Model §17 | Design System, entire document |
| Excel direction | Operating Model §18 | This index §8 |

Additional implementation coverage:

| Product area | Baseline | Detailed specification |
|---|---|---|
| Current Okular implementation | Current Architecture Inventory | Current Architecture Inventory, entire document |
| `.redbeam` persistence | Operating Model | Target Technical Blueprint, Project Folder Format and Core Data Model |
| Calculation extraction and snapshots | Operating Model | Target Technical Blueprint, Calculation Engine; Migration Plan, Phase 3 |
| Legacy data import | Current Architecture Inventory | Migration Plan, Legacy Data Migration |
| Native agent and MCP | Operating Model | Target Technical Blueprint, Native Agent and MCP sections |
| Implementation order and testing | This index | Implementation, Migration, and Test Plan |
| Workflow and prototype validation | Product and screen specifications | Workflow Validation Report |

## 11. Cross-Document Consistency Rules

The following phrases have one intended meaning throughout the package:

| Term | Meaning |
|---|---|
| Project Window | the one full workspace window for a project |
| Context Window | a reduced-chrome secondary window inside the same project |
| Right workspace | Chat, tasks, reviews, artifacts, and activity |
| Dock | collapsed bottom tool and scope strip |
| Shelf | first bottom expansion level |
| Workbench | detailed bottom expansion level |
| Active scope | destination for new scoped markup |
| Visible scope | a scope whose markup is shown in that window |
| Document Markup | valid markup not assigned to a scope |
| Draft | proposed project data awaiting review |
| Accepted | approved in project data |
| Ready artifact | an output available to review or save |
| Exported or saved | a file successfully written to a user-selected location |
| Freeze Layout | preserve accepted geometry from automatic repositioning |

New documents and implementation copy should use these terms consistently.

## 12. Remaining Implementation-Level Decisions

The product direction, prototype, and technical architecture are complete enough for implementation. The following bounded decisions should be resolved through implementation and real-document testing:

- exact keyboard bindings after Okular/KDE conflict testing;
- exact icon family and any KDE theme adaptation;
- exact light and dark semantic color values;
- final default widths and heights after testing on real drawings;
- how the architecture later expands beyond the first-release limit of one Context Window per project;
- the default initial scope type when creating a scope;
- exact provider authentication and subscription constraints;
- training-data consent, privacy, retention, and evaluation controls;
- the later Excel integration contract.

These are bounded implementation questions. They do not change the operating model.

The target blueprint resolves the principal persistence direction:

- `.redbeam/project.json` provides project identity;
- on normal local roots, `.redbeam/project.db` is the live transactional store;
- on cloud-synced roots, the active transactional store is local and `.redbeam/project.db` is a closed portable snapshot;
- caches and drafts are subordinate and recoverable;
- source PDFs remain read-only by default;
- prior results retain immutable input snapshots.

## 13. Prototype and Implementation Status

The interactive prototype covers the Project Window, Scope Shelf, Scope Workbench, Agent Review, Context Window, project switching, light/dark presentation, and narrow-window behavior.

The first code-changing vertical slice is complete:

1. introduce the application and project registry;
2. create the project manifest and SQLite store;
3. catalog project documents;
4. open the selected PDF through the current Okular viewer;
5. verify that source files remain unchanged.

Scope, calculation, HUD, MCP, and agent behavior should remain untouched in that first slice.

The next bounded phase is the second migration-plan slice: move page calibration and one area markup into authoritative project state while preserving the existing interaction and source PDF.

## 14. Package Completion Checklist

- [x] Operating model
- [x] Project Window
- [x] Context Window
- [x] Bottom scope workspace
- [x] Right Chat, task, output, and activity workspace
- [x] Project entry and switching
- [x] Commands, menus, and reduced-chrome discovery
- [x] Visual design system and component library
- [x] Multi-project and background-work behavior
- [x] Scope history without scope-version complexity
- [x] Mandatory Save As destination choice
- [x] Future Excel boundary
- [x] Explicit non-goals
- [x] Cross-document terminology
- [x] Interactive Project/Context Window prototype
- [x] Current Okular implementation inventory
- [x] Target technical architecture
- [x] `.redbeam` persistence and data model
- [x] Staged migration and legacy import strategy
- [x] Implementation backlog and release gates
- [x] Test architecture and end-to-end acceptance scenarios
- [x] Modeled workflow and responsive validation
- [x] Prioritized pre-implementation correction list
- [x] Read-only validation against a real multi-document architectural project
- [x] Cloud-synced project persistence correction
- [x] Custom Assembly/manual-calculation scope fallback
- [x] Slice 1 project foundation implementation and focused tests

## 15. Final Direction

REDBEAM is a project-based document and takeoff workspace built around an Okular/KDE/Qt document canvas.

Its interface is intentionally organized around four stable edges:

- navigation on the left;
- document state at the top;
- agent work on the right;
- markup, measurement, and scope work at the bottom.

Projects use separate full windows, with reduced-chrome Context Windows for additional monitors. Scopes stay simple and project-wide. Tasks retain conversation, evidence, and outputs. The agent can work quickly, but review state and provenance remain visible. The application asks where to save every accepted output.

That is the controlling direction for implementation. The current inventory explains the starting point, the target blueprint defines the destination, and the migration plan defines how to reach it without discarding the working Okular and takeoff foundation.
