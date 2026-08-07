# REDBEAM Context Window Screen Specification

Status: Draft for product review  
Date: 2026-07-30  
Parent documents:

- `docs/REDBEAM_OPERATING_MODEL_AND_UI.md`
- `docs/REDBEAM_PROJECT_WINDOW_SCREEN_SPEC.md`

Implementation baseline: Okular/KDE/Qt REDBEAM fork

## Purpose

This document defines the secondary Context Window used to split one REDBEAM project across two screens.

The Context Window is not a second Project Window and is not a separate copy of the project. It is a reduced-chrome view into the same live project state.

Its purpose is to keep a supporting drawing, specification, agreement, detail, or second location visible while the full Project Window remains available for chat, tasks, artifacts, and project management.

## 1. Core Principle

The Context Window contains only what is required to navigate documents, inspect or mark up a drawing, and work with scopes.

It contains:

- Compact document navigation
- Document canvas
- Page, scale, and zoom controls
- General document markup
- Bottom scope controls
- Scope-bound markup and measuring tools
- Scope specifications, quantities, and markup list when expanded

It does not contain:

- Project switching
- Task list
- Full chat
- Artifacts
- Activity feed
- Provider selection
- General application settings

## 2. Relationship to the Project Window

One project may have:

- One full Project Window
- One Context Window in the initial implementation

The architecture must not assume that one is the permanent maximum.

The two windows share the same project model, scope data, markups, calculations, agent drafts, and document index.

They do not share viewport state. Each window may independently display:

- A different document
- A different page
- A different region of the same page
- A different zoom level
- Different visible-scope combinations

This makes the Context Window useful for comparing documents or maintaining a supporting reference on another monitor.

## 3. Reference Layout

The reference Context Window is designed at 1280 x 800 logical pixels.

Recommended behavior:

- Comfortable: 1280 x 800 and larger
- Compact: 960 x 650 through 1279 x 799
- Minimum supported layout: 800 x 600

The document canvas receives all space not used by visible navigation and the bottom scope workspace.

```text
+--------------------------------------------------------------------------------+
| Project name | Current document v       Page 24/160 | Scale | Zoom | Markup    |
+-----+----------------------+---------------------------------------------------+
| L   | COMPACT NAVIGATION   |                                                   |
| E   |                      |                                                   |
| F   | Documents            |                DOCUMENT CANVAS                    |
| T   | Pages / Outline      |                                                   |
|     | Search               |                                                   |
| R   |                      |                                                   |
| A   |                      |                                                   |
| I   |                      |                                                   |
| L   |                      |                                                   |
+-----+----------------------+---------------------------------------------------+
|            ACTIVE SCOPE + LINK STATE + MARKUP / MEASURING TOOLS               |
+--------------------------------------------------------------------------------+
```

There is no right-side workspace or right rail.

## 4. Window Identity

The operating-system title identifies both the project and the window role:

```text
Project Name - REDBEAM Context
```

The project name is shown in the top bar as a passive identifier. It is not a project switcher.

The Context Window may provide a compact overflow command to return to or reopen the full Project Window, but it cannot switch to another project.

## 5. Opening the Context Window

The Context Window may be opened from:

- The Project Window application menu
- A document context menu
- A page, search result, markup, or artifact action labeled **Show in Context Window**
- The command palette

### Open Context Window

When no Context Window exists:

- A new Context Window opens.
- It initially copies the current document, page, zoom, and view position.
- Its active scope begins linked to the Project Window.
- Its scope-visibility state initially copies the originating window.

When the Context Window already exists:

- **Open Context Window** focuses it without changing its current view.
- **Show in Context Window** focuses it and navigates it to the selected document, page, region, or markup.

This distinction prevents a supporting reference from being replaced accidentally.

Closing the Context Window does not close the Project Window or project.

If the full Project Window is closed while the Context Window remains open, the Context Window continues to function. A compact **Open Project Window** command restores the full workspace.

The application exits only when all project windows have closed.

## 6. Top Context Bar

### Dimensions

- Height: 40 px
- One horizontal row
- Full Context Window width

The bar contains:

1. Passive project identity
2. Current-document switcher
3. Page navigation
4. Scale
5. Zoom
6. Document Markup
7. Compact overflow

### Project Identity

The project name appears at the far left with a subtle Context label.

Selecting it focuses the full Project Window when one exists. It does not open a project picker.

### Current-Document Switcher

The Context Window uses one compact document switcher instead of a permanent document-tab strip.

The switcher shows:

- Current document title
- Optional sheet number
- Dropdown affordance

Its menu contains:

- Open documents
- Working Documents
- Recent documents in this project
- Search documents

Selecting a document replaces the current Context Window view. It does not affect the document shown in the Project Window.

### Page Navigation

The page control matches the Project Window:

```text
<   24 / 160   >
```

It supports page number or page label entry.

### Scale and Zoom

Scale and zoom use the same language and states as the Project Window:

- Known scale
- Local scale
- Scale needed
- Scale conflict

The current scale is shared project/document data. Zoom is window-local.

### Document Markup

The same compact Document Markup menu remains available:

- Highlight
- Note
- Callout
- Freehand
- Shape
- Cloud

These tools create neutral, unscoped markups by default. Quantity-producing tools remain in the bottom scope workspace.

### Overflow

The compact overflow contains Context Window commands only:

- Open or focus Project Window
- Show current view in Project Window
- Print
- Enter Full Screen
- Close Context Window

It does not duplicate general Settings or project management.

## 7. Compact Left Navigation

### Structure

The left side contains:

- A 40 px rail
- An optional resizable navigation panel

Default panel width: 248 px  
Minimum panel width: 216 px  
Maximum panel width: 360 px

The rail contains:

- Documents
- Document
- Search

Selecting the active rail icon collapses the panel. The rail remains visible.

### Documents Mode

Documents shows:

- Open documents
- Working Documents
- Recent documents

It does not expose a complete project-folder browser. Full project file management belongs to the Project Window.

Selecting a document changes only the Context Window.

### Document Mode

Document contains:

- Pages
- Outline
- Saved locations

The Outline is the PDF's embedded bookmark or table-of-contents tree. TOC and PDF bookmarks remain one concept.

### Search Mode

Search may target:

- Current document
- Working Documents
- Entire project

Results may open any supported document in the Context Window. Search does not expose task or artifact results.

## 8. Document Canvas

The Context Window uses the same Okular rendering and REDBEAM overlay behavior as the Project Window.

It supports:

- PDF navigation
- Text selection
- Links
- Zoom and pan
- General markup
- Scope-bound markup
- Measurement
- Scale calibration
- Agent draft display

### Independent View State

The following are local to the Context Window:

- Current document
- Current page
- Scroll and pan position
- Zoom
- Page display mode
- Left-navigation mode and width
- Visible-scope combination
- Selected markup
- Active drawing tool
- Bottom-workspace state and height

### Shared Project State

The following update live across all windows:

- Scope definitions
- Current scope specifications
- Markups and measurements
- Accepted and draft status
- Quantity results
- Page calibration
- Evidence links
- Working Documents
- Agent-created drafts

### Simultaneous Editing

Selection is window-local.

While a markup is actively being edited in one window, the other window displays its live result but does not allow a conflicting edit to begin. The second window may select or inspect it after the first edit completes.

This is a short interaction lock, not a checkout or version-control system.

## 9. Scope Linking

The Context Window's active scope is linked to the Project Window by default.

### Linked State

When linked:

- Changing the active scope in either window changes it in the other.
- The active-scope pill displays a linked indicator.
- The Context Window may use the same scope while displaying a different document or page.

This is the default state whenever a new Context Window opens.

### Unlinked State

Selecting the link control on the active-scope pill temporarily unlinks the Context Window.

When unlinked:

- The Context Window may select another active scope.
- The Project Window retains its own active scope.
- Scope definitions, specifications, markups, and quantities remain shared.
- Only active-scope selection becomes window-local.

The unlinked state is clearly labeled. It must not rely on a broken-chain icon alone.

### Relinking

Relinking causes the Context Window to adopt the Project Window's current active scope.

If the Project Window is closed, relinking adopts the project's last shared active scope.

Unlinking is a session-level viewing choice. A newly created Context Window always begins linked.

### Visible Scopes

Visible-scope combinations are window-local, even while the active scope is linked.

This allows:

- The Project Window to show several scopes together.
- The Context Window to isolate one scope.
- Both windows to share the same active scope without requiring identical overlays.

## 10. Focused Task Context

The Context Window has no Chat panel, but its view may still become context for the active project task.

Automatic current-view context follows the most recently focused project window:

- If the user is working in the Project Window, its document, page, scope, and selection are current.
- If the user focuses the Context Window, its document, page, scope, and selection become current.

The Project Window's visible context chips update accordingly.

Pinned task context never changes automatically.

The Context Window context menu and command palette include:

- Pin current page to active task
- Pin selected region to active task
- Pin selected markup to active task

These actions add persistent task context without adding Chat chrome to the Context Window.

## 11. Bottom Scope Workspace

The Context Window uses the same three progressive states as the Project Window:

1. Collapsed Dock
2. Scope Shelf
3. Expanded Workbench

Markup and measuring tools remain at the bottom.

### Collapsed Dock

The dock floats over the bottom center of the canvas.

It contains:

- Active scope
- Linked or Unlinked label
- Scope visibility
- Primary quantity tools
- Contextual layout tools
- Scope annotation tools
- Expand control

The dock is slightly more compact than the Project Window version because there is no need to reserve space for right-panel interactions.

### Scope Shelf

The shelf contains:

- Active scope
- Pinned scopes
- Recent scopes
- Searchable `+N` overflow
- Add Scope
- Visible-scope controls
- Link or Unlink control

The active scope and visible scopes remain separate concepts.

### Expanded Workbench

The expanded workbench docks across the bottom of the Context Window and reduces the canvas height. It never covers the drawing.

Default height: 300 px  
Minimum height: 220 px  
Maximum height: 44 percent of the available window height

```text
+--------------------------------------------------------------------------------+
| Compact top bar                                                                |
+-----+----------------------+---------------------------------------------------+
|     | NAVIGATION           | DOCUMENT CANVAS                                   |
|     |                      |                                                   |
+-----+----------------------+---------------------------------------------------+
| Active scope | Linked/Unlinked | Scope shelf | Tools                           |
+----------------------------+----------------------+----------------------------+
| SPECIFICATIONS             | QUANTITIES           | ACTIVE DOCUMENT MARKUPS    |
| Typed current fields       | Current totals       | Pending Review             |
| Calculation status         | Mixed Inputs         | Document/Page/Selection    |
+----------------------------+----------------------+----------------------------+
```

The same project-wide scope specifications and quantity results are shown as in the Project Window.

The Markups area defaults to **Document** rather than **Project**.

Available filters remain:

- Project
- Document
- Page
- Selection

### Scope Specification Changes

Specification editing follows the same safety model in either window:

- Changed specifications become current for new work.
- Existing calculated markups retain stored inputs.
- Recalculate is explicit.
- Recalculating accepted work requires confirmation.
- Mixed Inputs appears when applicable.

## 12. Agent Drafts and Review

Agent draft markups appear live in the Context Window using draft styling.

Because there is no Chat panel:

- Pending Review count appears on the active-scope pill.
- Pending items appear in the expanded markup list.
- Selecting an item centers it on the drawing.
- Markup-level Accept, Reject, and Revise remain available in the list.
- Task-level explanation and broad batch review remain in the Project Window.

Selecting **Review in Project Window** focuses the full Project Window and opens the relevant task review card.

The Context Window does not show the general Activity feed.

## 13. Key Screen States

### Linked Supporting View

The normal state:

- Different document or page from the Project Window
- Same active scope
- Window-local visible scopes and zoom

### Unlinked Scope View

The scope pill clearly shows **Unlinked**.

Changing scopes affects only the Context Window until relinked.

### Same Document, Different Location

Both windows may display the same document at different pages or zoom levels.

Markups and scale changes update in both without changing either viewport.

### Context Window Without Project Window

The Context Window continues to support navigation, markup, measurement, and scope work.

The passive project label offers **Open Project Window**.

Tasks and artifacts remain unavailable until the full Project Window is reopened.

### Scale Missing

Scale status appears in the compact top bar. Quantity tools trigger the same calibration flow as the Project Window.

### Pending Agent Draft

Draft geometry appears on the canvas and the bottom dock shows a review count. No unrelated task notification is displayed.

### Document Missing or Moved

The canvas shows a focused recovery state:

- Locate file
- Remove from Working Documents
- Return to previous document

The project and scope data remain intact.

## 14. Full Screen and Presentation

Full Screen prioritizes the supporting document:

- Operating-system window chrome hides.
- The compact top bar auto-hides.
- Left navigation collapses to the rail.
- The bottom collapsed scope dock remains available.

Moving the pointer to the top reveals the document bar. Expanding the scope workbench exits the auto-hidden state but does not exit Full Screen.

## 15. Persistence

The application remembers:

- Context Window size
- Screen or monitor placement
- Left-panel visibility and width
- Bottom-workspace state and height
- Last document and view position

Active-scope unlinking does not become the default for newly created Context Windows.

When a project session restores a previous Context Window, REDBEAM may restore its document and viewport but begins scope-linked unless the user explicitly chooses to preserve the prior session's unlinked state.

## 16. Compact-Width Behavior

At widths below 960 px:

- The left panel overlays temporarily instead of permanently reducing the canvas.
- The document switcher abbreviates the title.
- Page, scale-warning, and active-scope status remain visible.
- Bottom tools move less-used actions into More.
- The expanded workbench changes from three columns to a vertically scrollable single-column arrangement.

The Context Window never gains a right workspace to solve width constraints.

## 17. Keyboard and Focus

The Context Window supports keyboard access to:

- Current-document switcher
- Page field
- Left navigation
- Scope link or unlink
- Active-scope switcher
- Bottom-workspace expansion
- Drawing tools
- Current-view pinning
- Full Screen
- Focus Project Window

Escape exits an active drawing tool before closing any panel or window.

Keyboard focus is visible, and every icon-only control has an accessible name and tooltip.

## 18. Visual Rules

The Context Window uses the same design language as the Project Window:

- Neutral surfaces
- Minimal borders
- System theme
- Restrained elevation
- Scope colors limited to scope identity and markup
- Brief functional motion

The Context Window should appear lighter than the full Project Window because it has:

- No right rail
- No task header
- No project-switcher control
- No general menu structure

The document and bottom scope controls are the dominant interface elements.

## 19. Relationship to the Current Prototype

The Context Window preserves:

- Okular rendering and page navigation
- Scope-bound markup geometry
- Typed scope specification forms
- Scale and quantity behavior
- Current bottom floating scope-tool concept

It replaces the current detached-scope-panel concept with a complete contextual document window backed by the same project and scope model.

The existing detached scope panel is therefore not the future Context Window. It is only evidence that multiple views can share a scope store.

## 20. Acceptance Criteria

The Context Window design is successful when:

- A user can keep a second project document visible without duplicating full application chrome.
- It is impossible to switch to another project from the Context Window accidentally.
- The Context Window and Project Window can display different documents or different parts of the same document.
- Scope data, markups, quantities, and drafts update live in both.
- Active-scope linking is the default and is clearly visible.
- Unlinking changes only the active-scope selection, not scope data.
- Visible scopes may differ between windows.
- The active task can receive pinned context from the Context Window without adding Chat.
- Markup and measuring tools remain available at the bottom.
- Expanded scope details do not obscure the document.
- Pending agent drafts can be located and reviewed without adding an Activity or Chat panel.
- Closing either window does not discard project work.

## 21. Follow-on Specification

After this Context Window specification is accepted, the next document should define the bottom scope workspace as a reusable component shared by both window types:

- Collapsed Dock
- Scope Shelf
- Expanded Workbench
- Scope switching and overflow
- Typed specifications
- Quantities
- Markup and review list
- Tool behavior

