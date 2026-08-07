# REDBEAM Operating Model and UI Direction

Status: Approved product-direction baseline  
Date: 2026-07-30  
Implementation baseline: Okular/KDE/Qt REDBEAM fork

## Purpose

This document records the agreed operating model, information architecture, interface direction, and agent behavior for REDBEAM.

It is a product-direction document, not an implementation plan. The existing Okular-based application is the only active prototype and must remain the technical reference. The discarded application shell is not part of this direction.

## 1. Product Definition

REDBEAM is a project-based architectural document workspace combining:

- Okular-quality PDF viewing
- Scope-based markup and takeoff
- Project-wide document search and evidence collection
- Native agent assistance
- Reports and exported artifacts

The product is an equal hybrid of manual and agent-driven work. Important operations must be available to the user directly and through the agent using the same underlying project commands and data.

Okular remains responsible for the document-viewing foundation:

- PDF loading and rendering
- Zooming and panning
- Page navigation
- Thumbnails and document structure
- Existing PDF annotation behavior where useful
- Printing and basic export

REDBEAM supplies the architectural-work layer:

- Project organization
- Estimate bidding rounds
- Scope specifications
- Scope-bound markups and measurements
- Calculation and takeoff logic
- Agent tasks and review
- Evidence links
- Project memory
- Reports and other outputs

The surrounding application interface may be redesigned completely. Existing Okular chrome is not sacred.

## 2. Projects

A REDBEAM project is an ordinary folder on the user's computer.

The project folder is the agent's working boundary. A hidden `.redbeam` directory stores application-owned project information such as:

- Project settings
- Estimate and scope definitions
- Tasks and conversations
- Search indexes
- Agent memory
- Draft outputs
- Markup metadata
- Calculation records

The user's normal documents remain ordinary files. REDBEAM does not require a proprietary project container.

The logical project record travels with the folder. On a normal local folder, the transactional database may run directly inside `.redbeam`. On a OneDrive, SharePoint, or other cloud-synced/reparse-point root, REDBEAM keeps the live transactional copy in local application storage and checkpoints a closed, single-file portable snapshot back into `.redbeam`. It must not run a live SQLite WAL database inside a sync root.

This storage exception does not expand the agent's file boundary. It protects project integrity while the selected folder remains the only default source and output boundary.

When an outside file is referenced, REDBEAM asks whether to:

- Copy it into the project
- Link it read-only
- Cancel

The initial operating model does not include document version control.

### Working Documents

REDBEAM may access the entire project folder without displaying every file in the primary workspace.

The main interface contains a curated **Working Documents** collection:

- Opening a supported document can add it to Working Documents.
- **All Project Files** remains searchable and accessible.
- Removing a document from Working Documents does not delete the file.
- The agent may search the entire project folder when relevant.

## 3. Multiple Projects and Windows

Projects are not represented as browser-style tabs.

Each project may have one full **Project Window**. The application project switcher lists recent and currently open projects. Selecting an already open project focuses its existing Project Window instead of creating a duplicate.

Multiple Project Windows may be open simultaneously.

### Project Window

The full Project Window contains:

- Left project and document navigation
- Central document canvas
- Right Chat and Estimates workspace with a hidden Project Center
- Bottom scope workspace and markup tools
- Background-agent status

### Context Window

A project may open a secondary **Context Window** for a second monitor or split-screen workflow.

The Context Window intentionally contains very little chrome:

- Compact document navigation
- Document canvas
- Page and scale controls
- Bottom scope controls
- Markup and measuring tools

It does not contain:

- Project switching
- Task lists
- Full chat
- Artifacts
- General application settings

Both windows share project data live. Scope selection follows between them by default. Either window may temporarily unlink its active scope and later relink it.

The first implementation only needs one Context Window per project, but the architecture should not permanently impose that limit.

## 4. Tasks and Conversations

Tasks are project-wide conversations. They are not owned by an individual PDF.

A task may carry pinned context from any combination of:

- Documents
- Pages
- Selected regions
- Scopes
- Markups
- Project files

Explicit background agent work continues when the user changes documents or projects. Progress remains visible through Project Center.

### Task Interface

The right-side Chat header displays the current task title. Selecting it opens a temporary task drawer containing:

- Active and recent tasks
- Task search
- New Task
- Pin
- Archive
- Running or background status

Task names may be generated automatically and renamed by the user.

A permanent conversation list should not consume right-panel space.

### Task Context

Every task automatically has access to the project. The immediate working context is always visible above the message composer as removable context chips:

- Current document and page
- Active scope
- Selected markup
- Selected region
- Manually pinned references

Current-view context updates automatically unless it has been pinned. Typing `@` can add another document, page, scope, markup, or project file.

## 5. Agent Provider

The agent provider is selected globally in application Settings:

- Claude, or
- Codex

There is no provider selector inside projects or tasks.

REDBEAM does not:

- Run Claude and Codex in parallel
- Compare their responses
- Automatically route work between them
- Present provider handoff controls

Changing the application setting changes the provider used for subsequent interactions. Existing task history remains available, with a small system event recording the provider change.

Authentication belongs to the user installation, never to an individual project. REDBEAM must use the authentication method officially supported by the selected provider.

## 6. Agent Authority and Review

The agent may automatically:

- Read and index project files
- Search documents
- Extract specifications and supporting evidence
- Analyze scope information
- Prepare draft markups
- Prepare draft takeoffs
- Prepare draft reports

Agent-created work starts in a draft state:

- Draft markups appear translucent or dashed on the drawing.
- Drafts appear in a **Pending Review** group in the bottom markup list.
- Chat presents compact Accept, Reject, and Revise actions.
- Selecting a review item centers it on its source page.
- Batch acceptance is limited to a clearly identified document, scope, or selected group.

Once accepted, work adopts normal markup styling and becomes part of the quantity record.

Destructive changes to accepted work always require confirmation.

Higher autonomy may be granted for a specific task. It should not silently become a permanent application-wide permission.

## 7. Learning Model

The long-term objective is for the agent to perform basic architectural takeoff and markup work at a skilled human level and at substantially higher speed.

Learning operates at three levels:

1. **Task memory** keeps the immediate conversation coherent.
2. **Project memory** learns terminology, document relationships, and recurring project decisions.
3. **Company skills** capture reusable takeoff methods and working conventions.

Project learning may occur automatically inside that project.

Promotion into a company skill requires explicit approval. REDBEAM may suggest a skill candidate but must never automatically transfer confidential project information across projects.

Longer-term training should use reviewed examples, explicit evaluation, and measured performance. It should not treat every user action as automatically correct training data.

## 8. Scope Model

A scope is one project-wide object containing:

- Name
- Color
- Calculation or product type
- Structured specifications
- Associated markups and measurements
- Quantity results
- Notes and supporting evidence

There are no scope items, nested scope levels, or secondary item/type taxonomies.

The same scope may be used across:

- Specifications
- Project agreements
- Architectural drawings
- Structural drawings
- Electrical drawings
- Other relevant project documents

### Typed Scope Specifications

The typed specification model in the current Okular prototype remains the reference behavior.

Each scope has a calculation/product type. That type determines the specification fields and calculation logic shown to the user.

The current supported forms are:

- **Baffle:** profile, spacing, stock length, connector spacing
- **Baffle Cassette:** baffle fields plus cassette width
- **Panels:** panel width, panel length, trim stock
- **Planks:** plank width, reveal, spacing, stock, rail specifications, trim stock

Real-project validation adds one target form:

- **Custom Assembly:** stable system-description, dimensions, profile/spacing, finish, acoustic, suspension, exclusions, notes, and source-reference sections; calculation remains explicitly manual until a validated engine exists

Measurement inputs continue to accept natural construction notation such as `9'-0"` or `2500mm`, with REDBEAM normalizing the interpreted value and unit.

New calculation types should be added through supported specification forms and calculation logic. The product should not replace this with arbitrary user-created key/value fields.

The Custom Assembly form is the bounded fallback for real hybrid or project-specific assemblies that would otherwise be forced into the wrong calculator. It remains one typed specification set on one scope. It does not introduce scope items, nested products, or user-managed specification versions.

Each current specification set has one overall status, **Draft** or **Confirmed**, plus compact source references. These are properties of the current set rather than a field-level history system.

Current implementation references:

- `okular-redbeam/part/redbeamscopepanel.h`
- `okular-redbeam/part/redbeamscopepanel.cpp`
- `okular-redbeam/part/redbeamscopehud.cpp`

### Specification Changes

A scope always displays its current specifications.

When specifications change:

- New markups use the current specification values.
- Existing quantity results retain the specification values used when they were calculated.
- Updating an existing markup requires an explicit **Recalculate** action.
- Recalculating accepted work requires confirmation.
- A compact **Mixed Inputs** indicator appears when a scope contains quantities calculated with different specification values.

The system may maintain immutable calculation-input records internally, but the user does not manage named configurations or document-set revisions.

Evidence annotations may link to a scope without carrying a calculation-input record.

## 9. Workspace Architecture

```text
┌──────────────────────────────────────────────────────────────────────────────┐
│ Project / Documents      Page  24 / 160     Scale      Zoom     Doc Markup  │
├──────────────┬───────────────────────────────────────────────┬───────────────┤
│ LEFT         │                                               │ RIGHT         │
│              │                                               │               │
│ Files        │              DOCUMENT CANVAS                  │ Chat          │
│ Document     │                                               │ Artifacts     │
│ Search       │                                               │ Activity      │
│              │                                               │               │
├──────────────┴───────────────────────────────────────────────┴───────────────┤
│ SCOPE SWITCHER • ACTIVE SCOPE • MARKUP AND MEASURING TOOLS                  │
│ Progressive scope details, specifications, quantities, and markup list      │
└──────────────────────────────────────────────────────────────────────────────┘
```

## 10. Top Document Bar

The top bar contains only document-level controls:

- Open document tabs
- Previous page
- Current page number and total pages
- Next page
- Current page scale
- Scale warning or calibration state
- Zoom
- Compact **Document Markup** menu

### Document Markup

The Document Markup menu contains general, non-quantity tools:

- Highlight
- Note
- Callout
- Freehand
- Shape or cloud

These markups are neutral and unscoped by default. They may later be assigned to a scope.

Traditional File, Edit, View, and Tools menus are not permanently visible. Less-used commands remain available through:

- Compact application or project menu
- Context menus
- Keyboard shortcuts
- Searchable command palette
- Contextual controls

## 11. Left Navigation

The left side is exclusively for navigation.

### Files

- Working Documents
- Recent documents
- All Project Files

One compact **View** control may filter the catalog to Current Work, Drawings and Issues, Specifications and Decisions, Deliverables, References, or All Files. These are smart views over the same files, not another navigation hierarchy. All Files preserves the real folder tree.

Rows may quietly identify a sheet number, issue date, cloud availability, preferred working copy, exact-copy count, or related markup copy. REDBEAM may collapse duplicate search hits but never hides a real file location.

### Document

- Page thumbnails
- PDF outline/bookmark tree
- User-created Saved locations

The PDF's embedded bookmarks and table of contents are treated as the same document-navigation structure.

When embedded page labels are only numeric or incomplete, REDBEAM may derive the displayed sheet identity from verified outline and title-block data. Document or sheet issue dates remain distinct from filename, folder, received, and file-modified dates.

### Search

Search may target:

- Current document
- Working Documents
- Entire project

Results should show the document, page, matching text, and relevant scope when known.

Only one left-side mode is expanded at a time. The sidebar can collapse completely for maximum drawing space.

Tasks, chat, scopes, artifacts, and agent controls do not appear in the left navigation.

## 12. Right Workspace

The right side has two permanent destinations: Chat and Estimates. Pending Changes, Outputs, and History open through the temporary Project Center instead of occupying permanent tabs.

### Chat

Contains:

- Current task switcher
- Conversation
- Context chips
- Agent action and review cards
- Message composer

### Estimates

Contains:

- Simple Estimate list, with a Create Estimate prompt when empty
- Estimate-level New and Copy actions
- **Pinned** affected-file list derived from markups
- **Scopes** list with one colored-dot row per scope
- In-sidebar scope overview containing **Scope Specifications**, **Scope Quantities**, and **Markup List**
- Back navigation from scope to Estimate and from Estimate to the Estimate list
- Totals and warning summary

The right sidebar is read-oriented. Detailed scope editing and takeoff tools remain in the bottom Scope Workbench.

### Outputs

Initial artifact types are:

- Marked-up PDF
- Scope takeoff report
- Scope evidence report

Estimate export targets include an Excel quantity workbook, PDF takeoff summary, and scope-specific evidence package. Export generators may be delivered in separate implementation slices.

Draft artifacts remain inside `.redbeam`.

Accepting an artifact always opens **Save As**. REDBEAM may suggest a location and filename, but it must never silently assume a destination or overwrite an existing file.

### Project Center

Displays:

- Running work
- Queued work
- Completed operations
- Pending review
- Errors
- Blocked actions

## 13. Bottom Scope Workspace

Markup and measuring tools live at the bottom.

The bottom workspace progressively expands through three states.

### Collapsed Dock

Shows:

- Active scope
- Scope color
- Primary markup and measurement tools
- Expand control

### Scope Shelf

Adds:

- Pinned and recent scope buttons
- Searchable overflow
- Add Scope
- Visible-scope controls

A dozen or more scopes are handled using pinned and recent scopes plus a `+N` overflow. The interface must not create an endlessly growing row of buttons.

The active scope and visible scopes are separate concepts.

### Expanded Workbench

Shows the active scope's:

- Typed specification form
- Quantity summary
- Calculation status
- Markup list
- Evidence and notes
- Secondary preview controls

The specification form remains direct and type-specific.

Secondary preview settings—such as overflow visibility, PDF dimming, connector visibility, and seam behavior—should be visually quieter or collapsed so they do not compete with core specifications.

### Markup List

In the Project Window, the markup list defaults to all active-scope markups grouped by document.

Available filters:

- Project
- Document
- Page
- Selection

In a Context Window, the list defaults to the active document.

## 14. Drawing Visibility

- Active-scope markups display at full color and opacity.
- Other visible scopes remain on-screen but are subdued.
- Hidden scopes are not rendered but retain their data.
- Unscoped markups use a neutral color.
- Selecting a subdued markup temporarily brings it forward.
- Scope state must never be communicated through color alone.

## 15. Markup and Measurement Binding

Quantity-producing tools always bind to the active scope.

General highlights and notes may be:

- Bound to the active scope, or
- Left unscoped

The user's current context should make the default predictable, while the markup properties allow reassignment afterward.

## 16. Scale Model

Each page may have:

- One default scale
- Optional local scale regions

Every measurement records the calibration used when it was created.

Later changes to scale or specifications do not silently alter accepted quantities.

Missing, uncertain, or conflicting scale information appears prominently in:

- The top document bar
- Scope calculation status
- Agent review summaries

## 17. Design Language

REDBEAM uses a restrained ChatGPT/Codex-inspired desktop design language:

- Neutral surfaces
- Minimal borders
- Very limited permanent controls
- Strong typography hierarchy
- Generous drawing space
- Progressive disclosure instead of dense toolbars
- Scope colors reserved for scope identity and markup
- Clear draft, selected, warning, and accepted states

### Foundation

- System UI typeface
- Base spacing increments of 4 and 8 pixels
- Compact controls approximately 32–36 pixels high
- Eight-pixel control corners
- Twelve-pixel cards and panels
- Fully rounded scope pills
- Thin, low-contrast separators
- Soft elevation only for floating scope controls and temporary drawers
- Light and dark themes following the operating-system preference

### Button Hierarchy

- Common actions use recognizable icons and tooltips.
- Primary actions use short text labels.
- Destructive actions remain clearly labeled.
- Buttons appear contextually and disappear when irrelevant.
- Repeated actions retain stable locations to build muscle memory.

### Interaction

- Panels resize and collapse.
- Drawers temporarily overlay rather than permanently consuming space.
- Selection reveals relevant controls.
- Empty states explain the next useful action.
- Keyboard access and command search remain available even when chrome is hidden.

### Motion

Panel expansion, drawers, and state changes use brief, restrained transitions. Animation communicates location and state; it is not decorative.

## 18. Excel Direction

Excel integration is a far-future capability, not an immediate implementation.

The eventual model is a native companion or add-in working with an open Excel workbook:

- REDBEAM reads approved workbook regions.
- Takeoff and specification information can move between PDFs and Excel.
- REDBEAM remains authoritative for evidence, scope, geometry, and takeoff.
- Excel remains authoritative for final estimating and commercial calculations.
- Workbook writes require visible field mapping and review.

## 19. Output Rules

Initial outputs are:

- Marked-up PDF
- Scope takeoff report
- Scope evidence report

Draft outputs remain internal to the project.

Whenever the user accepts an output, REDBEAM asks where to save it. It may suggest a destination and filename, but it never silently saves an accepted output into an assumed location.

## 20. Explicit Non-Goals

The initial operating model does not include:

- Project tabs replacing project windows
- Parallel Claude and Codex operation
- Automatic provider routing
- Nested scope hierarchies
- Scope items or secondary type layers
- Arbitrary user-created specification schemas
- Document version control
- Immediate Excel automation
- Automatic cross-project training
- Silent acceptance of agent work
- Silent export or overwriting of accepted outputs

## 21. Completed Design Package

The non-code design package now includes:

1. [Project Window screen specification](REDBEAM_PROJECT_WINDOW_SCREEN_SPEC.md)
2. [Context Window screen specification](REDBEAM_CONTEXT_WINDOW_SCREEN_SPEC.md)
3. [Collapsed Dock, Shelf, and expanded Workbench states](REDBEAM_BOTTOM_SCOPE_WORKSPACE_SPEC.md)
4. Scope specification, quantity, markup, and review states in the bottom-workspace specification
5. [Right-side Chat, Tasks, Artifacts, and Activity states](REDBEAM_RIGHT_WORKSPACE_SPEC.md)
6. [Project entry, switching, restoration, and window behavior](REDBEAM_PROJECT_ENTRY_AND_SWITCHING_SPEC.md)
7. [Command palette and reduced-chrome menu structure](REDBEAM_COMMANDS_AND_MENUS_SPEC.md)
8. [Shared visual tokens and reusable component specifications](REDBEAM_DESIGN_SYSTEM_AND_COMPONENT_LIBRARY.md)

The [Design Documentation Index](REDBEAM_DESIGN_DOCUMENTATION_INDEX.md) is the entry point for the complete package.

These deliverables remain grounded in the working Okular prototype while allowing the existing application chrome to be replaced.
