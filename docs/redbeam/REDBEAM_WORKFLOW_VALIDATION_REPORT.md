# REDBEAM Workflow Validation Report

Status: Scenario validation complete; follow-on real-project validation complete  
Applies to: Approved REDBEAM operating model and interactive workspace prototype  
Prepared: July 30, 2026

## 1. Verdict

The operating model is sound and does not require another architectural redesign.

The prototype successfully demonstrates:

- project switching without project tabs;
- project-wide scope navigation;
- left-side document navigation;
- right-side Chat, tasks, artifacts, and activity;
- bottom Dock, Shelf, and Workbench;
- a reduced-chrome Context Window;
- earlier quantity results retaining earlier specification inputs;
- reviewable agent proposals;
- twelve-scope discovery through direct controls and `+N`.

The design is **conditionally ready for implementation**.

Before the visible Qt workspace is implemented, four prototype-level issues must be treated as requirements:

1. the scope Dock must remain one row with realistic long names;
2. the top bar must remain one row and truncate low-priority text;
3. the Project Window must have a defined minimum size and a reachable narrow-window right workspace;
4. the complete Save As success, cancel, and failure states must be exercised.

These issues do not change the project, scope, window, task, agent, or persistence model.

## 2. Initial Validation Boundary

At the time of this modeled pass, the REDBEAM repository did not contain a representative architectural drawing/specification/agreement PDF package. No confidential external project folder was selected implicitly.

This validation therefore used the prototype's modeled `North Tower Bid` package:

- Architectural Drawings, Addendum 04;
- Structural Drawings;
- Electrical Drawings;
- Project Specifications;
- Project Agreement;
- superseded documents;
- a twelve-scope workload;
- DD and later-addendum quantity results.

This validates workflow structure, information ownership, interaction state, and responsive behavior. It does not validate:

- extraction accuracy against real specifications;
- PDF rendering or annotation fidelity;
- scale calibration on real sheets;
- takeoff quantity accuracy;
- real bookmark/TOC quality;
- real project indexing performance.

Those require a user-selected project folder and can be performed read-only.

## 3. Method

The validation exercised:

- all six prototype scenes;
- project switching;
- Documents, TOC/Bookmarks, and Search navigation;
- Chat, Tasks, Artifacts, and Activity switching;
- active and visible scope state;
- Dock to Shelf to Workbench progression;
- Context Window composition;
- twelve scopes;
- long project, document, and scope names;
- widths of 1280, 1024, 736, 480, and 320 CSS pixels;
- accessible control names and input labels;
- horizontal overflow and clipped-control detection.

Thirty scene/width combinations were measured.

## 4. Workflow Results

| Workflow | Result | Finding |
|---|---|---|
| Enter or switch projects | Pass | The compact switcher distinguishes open projects, running work, and recent projects |
| Multiple projects at once | Pass | Project Home and switcher make top-level project-window behavior understandable |
| Navigate project documents | Pass | Documents remain on the left and cover drawings, specifications, agreement, superseded sets, and references |
| Use TOC and PDF bookmarks together | Pass | One outline destination is represented; implementation should adapt Okular's available data |
| Search across the project | Pass | Search is left-owned and results link documents/pages |
| Keep Chat and tasks on the right | Pass | Chat, Tasks, Artifacts, and Activity remain one right workspace |
| Mark up and measure from the bottom | Pass | Tool placement and active scope remain distinct from Chat |
| Use twelve or more scopes | Conditional | Searchable Shelf and `+N` work conceptually; long names cause the prototype Dock to wrap |
| Use one scope across several documents | Pass | The same active scope is visible across drawings and the specification Context Window |
| Preserve DD quantity inputs after a specification change | Pass | Workbench shows current Addendum 04 result and DD result marked `Earlier specs` |
| Split a project across two screens | Pass | Context Window retains navigation and scope while omitting Chat/tasks/artifacts |
| Review agent-proposed work | Pass | Draft, evidence, impact, and Accept/Revise/Reject are visible together |
| Manage artifacts | Pass | Ready, Draft, and Exported states are represented |
| Ask where to save accepted output | Defined, not exercised | Copy is correct, but native Save As cancel/failure/success is not interactive in the prototype |
| Work at narrow desktop width | Conditional | No baseline-label horizontal overflow, but right workspace availability and panel height need explicit implementation rules |
| Keyboard/accessibility semantics | Conditional | Named buttons are strong overall; several prototype fields and Context Window page buttons need labels |

## 5. Interaction Results

The following prototype behaviors worked:

- project switcher opened, reported `aria-expanded=true`, and closed correctly;
- Documents, Outline, and Search each selected the correct left view;
- Chat, Tasks, Artifacts, and Activity each selected the correct right view;
- scope visibility updated independently from active scope;
- changing active scope updated matching scope controls throughout the workspace;
- the bottom expansion control cycled `Project -> Shelf -> Workbench -> Project`;
- no duplicate DOM IDs were found;
- baseline labels produced no horizontal document overflow at tested widths.

The prototype right workspace includes:

- a task ready for review;
- a running comparison task;
- a completed agreement summary;
- an unscoped-markup review task;
- ready, exported, and draft artifacts;
- an explicit note that Save As asks for a destination every time.

## 6. Architectural Scenario Results

### 6.1 One scope across documents

Modeled flow:

1. select `Wood baffles`;
2. inspect 09 54 26 in the Context Window;
3. retain Architectural Drawings in the Project Window;
4. view agreement evidence through project search;
5. keep one active scope across the windows.

Result: Pass.

The window model supports the required workflow without duplicating the scope or opening another full project application.

### 6.2 DD to Addendum specification change

The Workbench shows:

- A401 Addendum 04: current specifications;
- A402 DD set: earlier specifications;
- a visible explanation that the DD result retains 75 mm spacing and its original page calibration;
- `View stored inputs`.

Result: Pass.

This is the correct simplified answer to specification change over time:

- one current scope;
- accepted historical result snapshots;
- explicit recalculation;
- no scope-version hierarchy.

### 6.3 Agent review

The modeled agent:

- identifies revised drawing information;
- cites the drawing and specification;
- proposes seventeen baffle runs;
- states the affected area and calculation inputs;
- waits for Accept, Revise, or Reject.

Result: Pass.

The review card contains enough information for a first-pass decision. Implementation must keep evidence links navigable and must show the exact affected markups before acceptance.

### 6.4 Artifact workflow

The right workspace correctly separates:

- generating work;
- ready output;
- exported output;
- draft markup output.

Result: Conditional pass.

The Save As rules are complete in the written specification but the prototype does not execute:

- save success;
- user cancellation;
- write failure;
- repeated export to a new destination.

These become mandatory acceptance tests rather than a reason to reopen the layout.

## 7. Scope-Scale Stress Test

### 7.1 Baseline names

The prototype displays twelve scopes in the Shelf and three direct Dock scopes plus `+9`.

At 1280, 1024, and 736 pixels:

- no horizontal page overflow occurred;
- no controls were clipped;
- active-scope selection stayed consistent.

### 7.2 Realistic long names

The stress set used names such as:

- `Architectural Linear Wood Ceiling - East Lobby`;
- `Acoustic Ceiling Clouds - Conference Level`;
- `Integrated Lighting Coordination Allowance`;
- `Exterior Metal Soffit and Ceiling Panels`;
- `Full-Size Mockup and Approval Requirements`.

The Shelf did not overflow horizontally, but its height grew substantially at 736 pixels.

The Dock wrapped:

| Width | Dock height | Result |
|---|---:|---|
| 1280 | 34 px | Pass |
| 1024 | 63 px | Fail |
| 736 | 63 px | Fail |
| 600 | 92 px | Fail |
| 480 | 106 px | Fail |

This conflicts with the approved minimal Dock behavior.

### Required resolution

The implementation must:

- keep the Dock to one row;
- show the active scope first;
- truncate the active label with a tooltip;
- show only pinned/recent scopes that fit;
- move every remaining scope into `+N`;
- never wrap scope pills;
- never let scope labels displace markup and measurement tools.

This resolution already matches the Bottom Scope Workspace and Design System specifications. The prototype is the divergent artifact.

## 8. Top-Bar Stress Test

The test used a long project and document identity:

- `Ontario Line Southern Civil - Station Architectural Package`;
- `Architectural Reflected Ceiling Plans - Addendum 12 - Issued for Tender`.

The prototype top bar grew from one row to:

- 55 px at 1280;
- 76 px at 1024 and below.

At 480 pixels it also overflowed and clipped controls.

### Required resolution

The implementation must preserve this order:

1. page navigation;
2. scale status;
3. zoom;
4. warning/status indicator;
5. command access;
6. document title;
7. project label.

The project and document names truncate first. Lower-priority labels move into menus. The bar does not wrap.

This also already matches the written Project Window and Design System specifications.

## 9. Window-Size Contract

REDBEAM is a desktop drawing application, not a mobile layout.

Recommended first-release contract:

- Project Window minimum: 960 x 640 logical pixels;
- Context Window minimum: 640 x 480 logical pixels;
- normal half-screen use on a 1920-wide display remains supported;
- the Project Window right workspace stays docked at supported widths;
- if a future compact mode permits widths below the minimum, the right workspace becomes an explicit temporary drawer;
- Chat cannot simply disappear with no access path;
- the Context Window remains the preferred compact second-screen surface.

At 900 pixels and below, the prototype correctly removes the expanded left panel while retaining its navigation rail. That behavior should be preserved.

## 10. Bottom-Workspace Height Contract

At 736 pixels with long names, the Shelf grew to approximately 727 px in the browser test. The Workbench also became taller than the available viewport in several tested states.

The Qt implementation should behave like an application dock:

- Shelf default height remains compact;
- Workbench has a bounded maximum height;
- detailed columns scroll internally;
- dragging the top boundary resizes the bottom workspace;
- the canvas retains a documented minimum usable height;
- expansion never makes the entire application window scroll.

## 11. Accessibility Findings

### Pass

- no duplicate IDs;
- no unnamed visible buttons in Project, Shelf, Workbench, Review, or Home states;
- primary navigation and mode controls expose selected/pressed state;
- scope state is not conveyed by color alone in the written design;
- reduced-motion styling is included.

### Corrections

The prototype has:

- an unlabeled project-search field;
- an unlabeled scope-search field;
- two unnamed previous/next page buttons in the Context Window;
- no semantic heading inside most workspace scenes.

Implementation requirements:

- visible labels or accessible names for every search field;
- accessible names and tooltips for every icon-only control;
- proper tab/tablist or equivalent selectable-view semantics;
- semantic accessible names for Project Window, document canvas, right workspace, and bottom workspace;
- logical focus restoration after closing menus, Search, Scope chooser, and command palette.

These are component-level corrections, not layout changes.

## 12. Missing States to Test During Implementation

The following states do not need another conceptual design phase, but they require fixtures and UI acceptance tests:

### Project and document

- empty project;
- indexing in progress;
- indexing failed;
- missing project folder;
- missing document;
- source PDF replaced or changed;
- password-protected PDF;
- document with no bookmarks/TOC;
- search with no results.

### Scope and calculation

- no scopes;
- fifty scopes;
- missing scale;
- invalid scale;
- invalid or incomplete typed specifications;
- no markup for a scope;
- stale result after source change;
- calculation warning;
- calculation failure;
- legacy scope merge conflict.

### Agent

- provider not configured;
- provider authentication expired;
- provider offline;
- task cancelled;
- partial tool failure;
- evidence unavailable;
- destructive accepted action requiring confirmation.

### Artifacts

- generation in progress;
- generation failure;
- native Save As cancellation;
- destination write failure;
- same artifact exported repeatedly;
- destination already exists;
- source result later becomes stale.

## 13. Prioritized Punch List

### P0 - Before visible Qt workspace implementation

| ID | Correction | Acceptance |
|---|---|---|
| VAL-001 | Enforce one-row adaptive scope Dock | Long names at 960 px never wrap; active scope and `+N` remain visible |
| VAL-002 | Enforce one-row adaptive top bar | Long project/document names truncate; page, scale, zoom, status, and command access remain visible |
| VAL-003 | Adopt the window-size contract | Project and Context Windows enforce supported minimums; no unreachable right workspace |
| VAL-004 | Build Save As state fixture | Success, cancel, failure, overwrite prompt, and repeat export all behave as specified |
| VAL-005 | Bound Shelf/Workbench height | Bottom workspace scrolls internally and preserves usable canvas |

### P1 - During the corresponding vertical slice

| ID | Correction | Acceptance |
|---|---|---|
| VAL-101 | Complete accessible names and labels | Accessibility scan finds no unnamed controls or unlabeled fields |
| VAL-102 | Make source snapshot navigable | Every historical result can open its document/page and stored inputs |
| VAL-103 | Clarify specification-save copy | Saving current specs explicitly states that accepted prior results remain unchanged |
| VAL-104 | Add empty/error/stale fixtures | Each state in Section 12 has visible recovery behavior |
| VAL-105 | Verify Context linking | Linked/unlinked active scope is obvious and never changes project data accidentally |
| VAL-106 | Test real bookmarks and TOCs | Combined navigation remains clear for PDFs with either, both, or neither |

### P2 - Hardening

| ID | Correction | Acceptance |
|---|---|---|
| VAL-201 | Test fifty scopes | Search, active switching, and visibility remain responsive |
| VAL-202 | Complete high-DPI visual QA | 100, 125, 150, and 200 percent Windows scaling pass |
| VAL-203 | Complete keyboard workflow | Common takeoff workflow can be performed without a pointer |
| VAL-204 | Test large two-window documents | Memory and interaction remain acceptable with Project and Context viewers |

## 14. Readiness Assessment

| Area | Status |
|---|---|
| Project operating model | Ready |
| Project and Context Window ownership | Ready |
| Left/right/top/bottom information architecture | Ready |
| Project-wide scope model | Ready |
| Historical quantity handling | Ready |
| Agent review model | Ready |
| Task and artifact ownership | Ready |
| Persistence architecture | Ready |
| Migration plan | Ready |
| Baseline visual prototype | Conditionally ready after P0 corrections |
| Real-document product and architecture fit | Validated with bounded corrections in `REDBEAM_44_WALL_STREET_READ_ONLY_VALIDATION.md` |
| Real takeoff quantity accuracy | Not yet validated; requires implementation and calibrated calculation testing |

## 15. Completed Follow-On Validation

The final no-code validation was completed against the user-selected 44 Wall Street project folder. It included:

- client and internal architectural drawing packages;
- current and earlier drawing issues;
- project specifications and scope language;
- meeting notes and technical references;
- duplicated files and same-base/different-annotation drawing copies;
- project workbooks, models, and Design Release lifecycle folders at an inventory level.

That run verified:

- real document naming and navigation;
- TOC/bookmark behavior;
- real page labels;
- the fit of the page-specific scale model, without running calibrated quantity calculations;
- cross-document scope ownership;
- real specification evolution supporting the immutable-result-snapshot contract;
- evidence navigation;
- the fit of the proposed quantity information density, without certifying takeoff accuracy.

The detailed evidence and required amendments are recorded in [REDBEAM 44 Wall Street Read-Only Validation](REDBEAM_44_WALL_STREET_READ_ONLY_VALIDATION.md).

The updated readiness statement is:

> REDBEAM's operating model fits a real architectural project. Implementation must incorporate cloud-safe active persistence, a typed Custom Assembly/manual-calculation form, related-copy grouping, and authoritative sheet/issue identity. Quantity correctness remains an implementation test.
