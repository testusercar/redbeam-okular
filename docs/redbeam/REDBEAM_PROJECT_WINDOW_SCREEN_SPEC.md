# REDBEAM Project Window Screen Specification

Status: Draft for product review  
Date: 2026-07-30  
Parent document: `docs/REDBEAM_OPERATING_MODEL_AND_UI.md`  
Implementation baseline: Okular/KDE/Qt REDBEAM fork

## Purpose

This document defines the full REDBEAM Project Window at a screen and interaction level. It translates the approved operating model into a buildable desktop interface without prescribing an implementation sequence.

The screen retains the working Okular document engine and REDBEAM scope behavior while replacing the current permanent menu, toolbar, and dock-window chrome.

## 1. Design Objective

The Project Window should feel like a focused architectural workspace, not a collection of toolbars.

The document remains visually dominant. Navigation stays left, tasks and agent work stay right, and scope work stays at the bottom. Controls appear in stable locations but only when they are useful.

The screen must support:

- Several open documents within one project
- A dozen or more project scopes
- Long-running tasks and agent review
- Large architectural drawings
- Simultaneous use with a secondary Context Window
- Both manual and agent-driven takeoff

## 2. Reference Window

The reference layout is designed at 1440 x 900 logical pixels.

Recommended desktop behavior:

- Comfortable: 1440 x 900 and larger
- Compact: 1180 x 720 through 1439 x 899
- Minimum supported desktop layout: 1024 x 700

The document canvas always receives the remaining space after visible panels. No fixed canvas width is assumed.

## 3. Default Screen Anatomy

```text
+--------------------------------------------------------------------------------------+
| Project | document tabs                         Page 24/160 | Scale | Zoom | Markup  |
+-----+----------------+--------------------------------------+------------------+-----+
| L   |                |                                      |                  | R   |
| E   | LEFT PANEL     |                                      | RIGHT PANEL      | A   |
| F   | Files          |          DOCUMENT CANVAS             | Chat             | I   |
| T   | Document       |                                      | Artifacts        | L   |
|     | Search         |                                      | Activity         |     |
| R   |                |                                      |                  |     |
| A   |                |                                      |                  |     |
| I   |                |                                      |                  |     |
| L   |                |                                      |                  |     |
+-----+----------------+--------------------------------------+------------------+-----+
|                    FLOATING ACTIVE SCOPE + TOOL DOCK                              |
+--------------------------------------------------------------------------------------+
```

The screen has five persistent spatial zones:

1. Top document bar
2. Left navigation rail and optional panel
3. Central document canvas
4. Right workspace rail and optional panel
5. Bottom scope workspace

The rails remain available when their panels are collapsed.

## 4. Top Document Bar

### Dimensions

- Height: 44 px
- Full window width
- One horizontal row
- No second permanent toolbar row

### Left Zone: Project and Documents

The left portion contains:

- Compact project switcher
- Current project name
- Open document tabs
- New/open document action when space permits

The project switcher is not a project tab. Selecting it opens a recent-project overlay. Selecting a project already open in another Project Window focuses that window.

### Document Tabs

Document tabs represent documents inside the current project only.

Behavior:

- Active tab has a quiet filled background.
- Inactive tabs use text and hover state without individual borders.
- Long names are middle-elided so sheet numbers and file extensions remain recognizable.
- A modified or unsaved-document indicator appears beside the title.
- Closing a tab removes it from the open view, not from Working Documents.
- Overflow becomes a searchable document menu rather than multiple compressed rows.
- Tabs may be reordered.

The tab strip consumes flexible space and yields first to the page controls when the window narrows.

### Center Zone: Page Navigation

The center contains:

- Previous page
- Editable current-page field
- Total page count
- Next page

Example:

```text
<   24 / 160   >
```

Entering a page label or number navigates immediately after confirmation. Invalid entries return to the current page and show a short inline explanation.

### Right Zone: Document State

The right portion contains:

- Scale status
- Zoom control
- Document Markup menu
- Compact application menu

Scale is shown as a status control, not just text:

- `1/8" = 1'-0"` when known
- `Local scale` when the pointer or selection is inside a local calibration region
- `Scale needed` when missing
- `Scale conflict` when uncertain or inconsistent

Warning states use an icon and label. Color alone is insufficient.

The zoom control shows the current percentage. Fit Page, Fit Width, and other less-used zoom modes live in its menu.

### Document Markup Menu

This is the only top-bar markup entry point.

It contains general, non-quantity tools:

- Highlight
- Note
- Callout
- Freehand
- Shape
- Cloud

These create neutral, unscoped markups by default. They may later be assigned to a scope.

Quantity tools never appear in this menu.

### Application Menu

The compact application menu contains commands that do not deserve permanent chrome:

- Open project
- Open document
- Create Context Window
- Save and export commands
- Print
- View options
- Settings
- Help
- Exit

The traditional permanent File, Edit, View, and Tools menu bar is removed from the normal workspace.

## 5. Left Navigation

### Structure

The left side consists of:

- A 44 px navigation rail
- An optional resizable panel

Default panel width: 280 px  
Minimum panel width: 232 px  
Maximum panel width: 420 px

The rail contains three primary modes:

- Files
- Document
- Search

Only one mode is active. Selecting the active icon collapses the panel while leaving the rail visible.

The left panel is for navigation only. It never contains tasks, chat, scopes, artifacts, or agent controls.

### Files Mode

The Files panel contains:

1. Working Documents
2. Recent Documents
3. All Project Files

Working Documents is the default expanded section.

Each document row may show:

- File or document icon
- Filename or friendly title
- Optional sheet number
- Open-state indicator
- Quiet status for missing, moved, or externally modified files
- Quiet status for local, online-only, downloading, or unavailable cloud files
- Optional issue date, Working/Preferred state, exact-copy count, or related markup-copy indicator

The row does not show repeated action buttons. Secondary actions appear in the context menu.

All Project Files follows the project's real folder structure. REDBEAM-specific data in `.redbeam` is hidden from the normal file browser.

A single compact **View** control may filter the same catalog to:

- Current Work;
- Drawings and Issues;
- Specifications and Decisions;
- Deliverables;
- References;
- All Files.

This is not another navigation level. Selecting **All Files** always returns to the real folder tree.

### Document Mode

The Document panel contains two presentations of the active PDF:

- Pages
- Outline

Pages shows thumbnails and page labels.

The displayed label uses the best verified identity in this order: embedded sheet label, extracted sheet number, PDF page label, physical page number. Whitespace is normalized. A filename or folder date never overrides a title-block issue date.

Outline shows the PDF's embedded bookmark tree, which is treated as the document's interactive table of contents. There is no separate top-level TOC mode.

A small Saved section appears above the outline or page list when user-created saved locations exist.

Saved locations may point to:

- A page
- A visible region
- A selected markup

### Search Mode

The Search panel contains:

- Search field
- Scope selector: Current Document, Working Documents, or Entire Project
- Results

Each result includes:

- Document name
- Page label
- Short matching excerpt
- Scope indicator when known

Selecting a result opens the document, navigates to the page, and briefly emphasizes the match.

Search options and advanced filters remain collapsed until requested.

Exact duplicate hits are collapsed by default with all paths still reachable. Advanced filters may include document type, discipline, project phase, client/source versus internal, current versus superseded, related copies, and cloud availability.

## 6. Central Document Canvas

The canvas is the visual priority of the application.

### Base Behavior

The existing Okular engine continues to provide:

- PDF rendering
- Zoom and pan
- Page layout
- Text selection
- Links
- Printing
- Existing supported annotation behavior

The canvas background is a neutral surface distinct from both the PDF page and application panels.

The active PDF page remains centered when space permits. Resizing panels should preserve the user's document location rather than unexpectedly recentering to another region.

### Scope Rendering

- Active-scope markups render at full color and opacity.
- Other visible scopes render in a subdued state.
- Hidden scopes do not render.
- Unscoped markups use neutral styling.
- Selecting a subdued markup temporarily brings it to full visual prominence.

Agent drafts use a dashed or translucent treatment in addition to the scope color.

### Selection

Selecting a markup:

- Emphasizes it on the canvas
- Selects the corresponding row in the bottom markup list
- Exposes its details in the expanded scope workbench
- Updates task context when appropriate

The canvas does not gain a large floating properties toolbar. Delete, duplicate, assignment, and properties remain available through:

- Keyboard commands
- Context menu
- Bottom workbench
- Command palette

### Page and Scale Warnings

When scale is missing, the drawing remains usable for navigation and non-quantity markup.

Attempting a quantity measurement presents a focused calibration prompt near the bottom workspace. It does not replace the whole document with a blocking screen.

## 7. Right Workspace

### Structure

The right side consists of:

- A resizable panel
- A 44 px mode rail at the outside edge

Default panel width: 380 px  
Minimum panel width: 320 px  
Maximum panel width: 560 px

The rail contains:

- Chat
- Artifacts
- Activity

Only one right-side mode is visible at a time.

Selecting the active rail icon collapses the panel. The rail remains visible.

### Chat Mode

The Chat panel is divided into:

1. Task header
2. Conversation
3. Context and review area
4. Composer

#### Task Header

The header shows:

- Current task title
- Background/running indicator when applicable
- Task-drawer affordance
- Compact task menu

Selecting the title opens the task drawer over the Chat panel. The task drawer is temporary and does not resize the document.

#### Conversation

Messages use simple alternating alignment and restrained surfaces. Long tool execution details are collapsed by default.

Agent actions appear as structured cards only when they require:

- Review
- Approval
- A decision
- Error recovery

Routine file reads and searches remain summarized rather than becoming a stream of technical logs.

#### Context Area

Context chips sit directly above the composer.

Automatic chips:

- Current document
- Current page
- Active scope
- Selected markup or region

Pinned context remains until removed. Automatic current-view context updates as the user navigates.

#### Composer

The composer supports:

- Multiline text
- `@` context insertion
- Send
- Stop while the agent is running
- Task-scoped autonomy control when explicitly enabled

The selected provider, Claude or Codex, does not appear as a routine task control because provider selection belongs to application Settings.

### Agent Review Card

A review card contains:

- What the agent created or proposes to change
- Document and page range
- Scope
- Number of markups or quantity records affected
- Warning when accepted records would be changed
- Accept
- Reject
- Revise

Selecting the card focuses the corresponding markup set on the drawing and in the bottom list.

### Artifacts Mode

Artifacts are grouped by:

- Draft
- Ready for review
- Accepted or exported

Initial artifact types:

- Marked-up PDF
- Scope takeoff report
- Scope evidence report

Selecting an artifact previews it in the central workspace or opens it in a Context Window.

Accepting an artifact always opens Save As. REDBEAM may suggest a path and filename but never silently chooses the final destination.

### Activity Mode

Activity shows:

- Running
- Queued
- Pending Review
- Completed
- Error
- Blocked

Each activity row shows the task, current operation, relevant scope or document, and time. Technical detail is available on demand.

Activity is a status view, not a second task inbox.

## 8. Bottom Scope Workspace

The bottom scope workspace has three progressive states:

1. Collapsed Dock
2. Scope Shelf
3. Expanded Workbench

Markup and measuring tools always live here.

### State A: Collapsed Dock

The collapsed dock floats over the bottom center of the canvas.

Target height: 60 px  
Target minimum horizontal padding from canvas edges: 24 px

It contains:

- Active scope pill
- Scope visibility indicator
- Primary quantity tools
- Primary scope-markup tools
- Expand affordance

The active scope pill contains:

- Color swatch
- Scope name
- Compact calculation/status indicator

Selecting the active scope pill opens the Scope Shelf.

### Tool Organization

Tools are grouped by purpose but shown as one calm row.

Primary quantity tools:

- Area
- Cutout
- Length or Dimension

Layout-specific tools appear when required by the active scope:

- Pattern Origin
- Orientation

Scope annotation tools:

- Markup
- Highlight
- Callout

Only the most relevant tools remain visible. Less-used tools move into a More menu rather than expanding the dock indefinitely.

The currently active drawing tool receives the strongest state treatment. Escape exits the tool and returns to selection/pan behavior.

### State B: Scope Shelf

The shelf expands upward from the dock without becoming a full data panel.

Target height: 108 px

It adds:

- Pinned scope pills
- Recent scope pills
- Searchable `+N` overflow
- Add Scope
- Visible-scope control

A dozen or more scopes are managed as follows:

- The active scope is always visible.
- Pinned scopes remain visible while space permits.
- Recent scopes fill remaining space.
- All other scopes move into searchable overflow.
- The shelf remains a single row at normal desktop widths.

Selecting another scope changes the active scope. It does not automatically hide other visible scopes.

### State C: Expanded Workbench

The expanded workbench docks to the bottom of the full Project Window and reduces the height of the content above it. It does not cover the drawing.

Default height: 320 px  
Minimum height: 240 px  
Maximum height: 42 percent of the available window height

The workbench may be resized vertically.

```text
+--------------------------------------------------------------------------------------+
| Project/document bar                                                                |
+-----+-------------------------+-------------------------------+----------------+-----+
|     | LEFT NAV                | DOCUMENT CANVAS               | RIGHT PANEL    |     |
|     |                         |                               |                |     |
+-----+-------------------------+-------------------------------+----------------+-----+
| Scope shelf and active tools                                                        |
+----------------------------+----------------------+----------------------------------+
| SPECIFICATIONS             | QUANTITIES           | MARKUPS                          |
| Typed current fields       | Current totals       | Pending Review                   |
| Calculation status         | Mixed Inputs status  | Grouped by document              |
| Secondary settings         | Recalculate actions  | Project/Doc/Page/Selection       |
+----------------------------+----------------------+----------------------------------+
```

The expanded workbench spans the application interior so the specification and markup areas are not squeezed into the remaining canvas width.

### Workbench Header

The header contains:

- Active scope pill and color
- Current calculation/product type
- Visibility
- Mixed Inputs indicator when applicable
- Pending Review count
- Collapse control

The type is a property of the scope, not a secondary hierarchy.

### Specifications Area

The Specifications area uses the current prototype's typed fields.

It includes:

- Scope name
- Scope color
- Calculation/product type
- Type-specific specification fields
- Calculation readiness or missing-field status

For example:

- Baffle: profile, spacing, stock, connector maximum
- Panels: width, length, trim stock
- Planks: width, reveal, spacing, stock, rail values, trim stock

Construction notation is accepted directly and the interpreted unit is shown beside the field.

Secondary preview controls remain collapsed under **Layout display**:

- Overflow preview
- Dim PDF
- Joiners
- End caps
- Connectors or backing
- Seam alignment
- Yield or panel granularity

Changing a current specification affects new work. Existing calculated markups retain their stored inputs until explicitly recalculated.

### Quantities Area

The Quantities area shows the current scope rollup produced by its calculation type.

It contains:

- Calculation coverage/status
- Primary quantities
- Secondary quantities
- Copy summary
- Recalculate Selected

It does not present cost or commercial estimating fields.

When the scope contains more than one stored calculation-input set, **Mixed Inputs** appears with a concise explanation. Expanding it groups quantity records by the specifications used.

### Markups Area

The Markups area is the largest workbench region.

Default grouping:

- Pending Review
- Accepted markups grouped by document
- Unaccepted or invalid items requiring attention

Filters:

- Project
- Document
- Page
- Selection

Each row may show:

- Status
- Page
- Kind
- Quantity or contents
- Calculation-input warning

Selecting a row centers the corresponding source on the drawing.

Evidence and notes appear as markup kinds or linked references in this list. They do not create another scope hierarchy.

## 9. Scope Creation

Selecting Add Scope opens a compact dialog.

Required:

- Scope name
- Calculation/product type

Optional:

- Color, with an automatically suggested distinct default

After creation:

- The scope becomes active.
- The workbench opens to its typed specifications.
- The first required field receives focus.

The current prototype's behavior of creating Baffle by default should be replaced by an explicit type choice unless a remembered project/company default exists.

Duplicating a scope copies:

- Name with a Copy suffix
- Calculation/product type
- Specifications
- Secondary layout settings

It receives a new ID and a distinct suggested color. It does not copy markups or quantities.

## 10. Key Screen States

### No Project Open

The Project Window is replaced by a simple project-opening surface:

- Recent projects
- Open Project Folder
- Create Project in Folder

No empty sidebars or toolbars are shown.

### Project Open, No Document

The left Files panel is open. The canvas presents Working Documents and a compact Open Document action.

The right panel may remain available for project-level chat.

The bottom scope dock is visible only if scopes exist. It may be used to prepare specifications before opening a drawing.

### Document Open, No Scopes

The bottom dock shows a single **Add scope** action and a short explanation. Document Markup remains available at the top.

### Scale Missing

The top bar displays **Scale needed**.

Quantity tools remain visible but prompt for calibration before completing a measurement. General document markup remains fully available.

### Agent Work Pending Review

The affected scope pill shows a review count.

Draft geometry is visible with draft styling. The Chat review card and bottom Pending Review group remain synchronized.

### Background Task Running

The Activity rail icon shows a subtle running indicator. The user may continue working normally.

### Provider Authentication Required

Chat remains readable. The composer shows a sign-in action and concise explanation. The rest of the project workspace remains functional.

## 11. Panel and Window Behavior

### Persistence

The application remembers per user:

- Left panel visibility and width
- Right panel visibility and width
- Last active left and right modes
- Bottom workspace state and height

The project remembers:

- Active document
- Active page and view position
- Active scope
- Visible scopes
- Open document set

### Compact Width

At compact widths:

- The left and right panels may not both open at their maximum widths.
- Opening one panel may reduce or temporarily collapse the other when necessary to preserve a usable canvas.
- Rails remain visible.
- The bottom workbench changes from three columns to two columns, then to one vertically scrollable content area if necessary.

The top bar moves document overflow into menus before hiding page, scale, or warning status.

### Full Screen

Full Screen hides:

- Window chrome
- Left and right panels
- Top bar until pointer or keyboard reveal

The collapsed scope dock remains available because it contains active takeoff tools.

## 12. Command Palette

The command palette is the universal path to commands removed from permanent chrome.

It can search:

- Application commands
- Projects
- Documents
- Pages and saved locations
- Scopes
- Tasks

Results are grouped by kind. Frequently used results may show their keyboard shortcut.

The command palette does not replace left-side content search; it navigates and invokes commands.

## 13. Keyboard and Focus

Exact shortcuts remain subject to conflict review with Okular and KDE conventions.

Required keyboard behaviors:

- Open command palette
- Move to page field
- Toggle left panel
- Toggle right panel
- Expand or collapse scope workspace
- Switch active scope
- Exit active drawing tool
- Delete selected markup
- Focus chat composer

Keyboard focus must be visible. Icon-only controls require accessible labels and tooltips.

## 14. Visual Rules for This Screen

### Surfaces

- The canvas is visually dominant.
- Side panels use the same neutral surface family.
- Borders are thin and low contrast.
- The bottom dock uses the only persistent elevated surface.
- Drawers and command search use temporary elevation.

### Typography

- Project and active task titles use medium emphasis.
- Panel headings use normal text with strong hierarchy through spacing.
- Metadata is smaller but remains readable.
- File paths and technical IDs are secondary and hidden until useful.

### Scope Color

Scope color appears in:

- Scope pills
- Active markup geometry
- Small row indicators

It does not fill large workbench surfaces or color general interface text.

### Status

Every important status combines:

- Label
- Icon or shape
- Optional color

Draft, warning, error, accepted, active, and hidden states must remain distinguishable in grayscale.

## 15. Interaction Priorities

When several UI elements compete for attention, priority is:

1. Destructive confirmation or Save As
2. Agent approval requiring user action
3. Scale or calculation blocker
4. Current drawing interaction
5. Background status
6. Informational notification

Only one temporary drawer, command palette, or modal decision surface should be active at a time.

## 16. Relationship to the Current Prototype

The Project Window redesign preserves:

- Okular document rendering and navigation
- Existing scope-bound annotation geometry
- Current typed scope specification forms
- Natural construction-unit parsing
- Scope colors
- Layout and quantity calculation behavior
- Bottom floating scope-tool concept

It replaces or reorganizes:

- Permanent KDE menu bar
- Permanent general-purpose toolbar
- Generic dock/sidebar structure
- Current scope-details placement
- Current all-tools-at-once HUD density
- Document-owned scope persistence in favor of project-owned scopes

## 17. Acceptance Criteria for the Screen Design

The Project Window design is successful when:

- A first-time user can identify the project, document, page, scale, active scope, and current task without opening a menu.
- The drawing remains the largest visual element.
- Navigation, task work, and scope work never compete for the same panel.
- Twelve or more scopes do not create a row of tiny buttons.
- Quantity tools cannot accidentally create unscoped quantity records.
- General document markup remains available without selecting a scope.
- Agent drafts are visibly distinct from accepted work.
- A markup can be traced to its document, page, scope, stored calculation inputs, and review status.
- The classic menu and toolbar can remain hidden without making commands undiscoverable.
- The screen continues to function when either side panel is collapsed.
- Expanding scope details does not cover the drawing.

## 18. Follow-on Screen Specifications

After this Project Window specification is accepted, the next documents should define:

1. Context Window
2. Bottom scope workbench component details
3. Right-side Chat and agent review states
4. Project switcher and startup
5. Task drawer
6. Artifacts and Save As flow
7. Shared design tokens and reusable components
