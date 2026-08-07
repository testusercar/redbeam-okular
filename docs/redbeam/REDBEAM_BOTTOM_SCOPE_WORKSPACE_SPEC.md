# REDBEAM Bottom Scope Workspace Specification

Status: Draft for product review  
Date: 2026-07-30  
Parent documents:

- `docs/REDBEAM_OPERATING_MODEL_AND_UI.md`
- `docs/REDBEAM_PROJECT_WINDOW_SCREEN_SPEC.md`
- `docs/REDBEAM_CONTEXT_WINDOW_SCREEN_SPEC.md`

Implementation baseline: Okular/KDE/Qt REDBEAM fork

## Purpose

This document defines the bottom scope workspace shared by the full Project Window and the secondary Context Window.

The component combines:

- Active-scope selection
- Scope visibility
- Markup and measuring tools
- Typed scope specifications
- Quantity results
- Scope markup and evidence list
- Agent draft review

It replaces the current combination of a dense floating scope toolbar and a separate scope-details panel.

The Collapsed Dock, Scope Shelf, and Expanded Workbench are presentation states of one component. They are not additional layers in the scope data model.

## 1. Core Rules

The bottom workspace follows these rules:

1. A scope is one project-wide object with one current set of typed specifications.
2. There are no scope items, nested scopes, or secondary type hierarchies.
3. Quantity-producing tools always bind to the active scope.
4. Markup and measuring tools live at the bottom.
5. General unscoped document markup remains in the top Document Markup menu.
6. The active scope and visible scopes are separate concepts.
7. The active scope is always visible.
8. Specification changes affect new work; existing results retain their stored calculation inputs.
9. Agent-created work remains draft until reviewed.
10. Expanding the workspace never covers the drawing.

## 2. Shared Component States

The workspace has three progressive states:

1. **Collapsed Dock:** active scope and immediate tools
2. **Scope Shelf:** scope switching and visibility
3. **Expanded Workbench:** specifications, quantities, markups, and review

The user can move between these states without losing:

- Active scope
- Active drawing tool
- Selected markup
- Markup-list filter
- Workbench scroll position

### State Transitions

```text
Collapsed Dock
    |
    | Select active scope / expand scopes
    v
Scope Shelf
    |
    | Open details
    v
Expanded Workbench

Escape:
- exits an active drawing tool first
- then closes temporary menus
- then reduces Shelf to Dock
- does not unexpectedly collapse an actively edited Workbench
```

The Expanded Workbench collapses directly to the user's last compact state, normally the Collapsed Dock.

## 3. Collapsed Dock

### Purpose

The Collapsed Dock supports the most common workflow:

1. Confirm the active scope.
2. Choose a markup or measurement tool.
3. Work on the drawing.

It should not display specifications, quantity tables, or long status messages.

### Position and Size

The dock floats above the bottom center of the document canvas.

Target:

- Height: 60 px in the Project Window
- Height: 56 px in the Context Window
- Minimum distance from canvas edges: 24 px
- Fully rounded outer surface

The dock grows horizontally only until the safe canvas margin is reached. Less-used tools move into overflow before the dock becomes crowded.

### Anatomy

```text
+--------------------------------------------------------------------------------+
| [Scope color | CLG-09 v | status] | Area | Cutout | Length | Layout | Markup | ^ |
+--------------------------------------------------------------------------------+
```

The dock has three zones:

1. Active-scope control
2. Contextual tool row
3. Expand control

### Active-Scope Control

The active-scope control shows:

- Small scope-color swatch
- Scope name
- Dropdown affordance
- One compact status indicator when needed

Possible status indicators:

- Scale needed
- Specifications incomplete
- Mixed Inputs
- Pending Review count
- Calculation warning

Only the highest-priority status appears in the Collapsed Dock. The remaining status details appear in the Shelf or Workbench.

Selecting the scope name opens the Scope Shelf.

### Scope Color Treatment

Scope color identifies the scope without filling the entire dock:

- A small swatch is always visible.
- The active pill may use a subtle tinted background.
- Text remains neutral and readable.
- Scope color never becomes the primary text color.

This preserves the current prototype's strong scope identity while reducing the visual weight of fully saturated pills.

## 4. Scope Shelf

### Purpose

The Scope Shelf supports:

- Switching scopes
- Finding scopes
- Pinning frequently used scopes
- Controlling which scopes are visible
- Adding a scope
- Linking or unlinking Context Window scope selection

It does not expose full specifications or quantities.

### Position and Size

The Shelf expands upward from the dock.

Target height:

- Project Window: 108 px
- Context Window: 104 px

It remains one horizontal shelf at normal desktop widths.

### Scope Ordering

The shelf orders scope controls as:

1. Active scope
2. Pinned scopes
3. Recent scopes
4. Searchable overflow

The active scope is always visible.

Pinned scopes receive space before recent scopes. Recent scopes fill whatever space remains. Scope count is not limited by the number of visible pills.

### Scope Pills

Each pill contains:

- Color swatch
- Scope name
- Optional quiet status icon

Pill states:

- Active
- Inactive but visible
- Inactive and hidden
- Pending Review
- Warning

Active status uses shape, fill, and label treatment rather than color alone.

The pill does not display the entire scope type or specification summary. Those details appear in the Workbench and tooltip.

### Overflow

When scopes do not fit, the shelf shows a `+N` control.

Selecting it opens a searchable scope picker containing:

- Search
- Pinned scopes
- Recent scopes
- All scopes
- Visibility state
- Pin or unpin

The picker supports keyboard navigation and type-to-search.

It does not reduce scope names to tiny buttons or create a second row of pills.

### Active and Visible Scopes

Selecting a pill makes that scope active.

The active scope becomes visible automatically.

Changing the active scope does not hide other visible scopes.

Visibility is controlled through:

- A visibility action on the scope picker row
- A compact visible-scopes menu in the Shelf
- Scope context menu

The visible-scopes menu supports:

- Show active only
- Show all
- Hide all except active
- Individual scope visibility

These are view commands and do not change project data.

### Context Window Link State

In a Context Window, the Shelf also shows:

- **Linked** when active scope follows the Project Window
- **Unlinked** when active scope selection is local

The label and icon are both visible. Relinking causes the Context Window to adopt the Project Window's active scope.

Visible-scope settings remain local to each window.

### Add Scope

Add Scope opens a compact creation dialog requesting:

- Scope name
- Calculation/product type
- Optional color

The new scope becomes active and visible. The Expanded Workbench opens with focus on the first required specification.

The type is a property selecting the correct specification form and calculator. It is not a child level under the scope.

## 5. Tool Row

### General Behavior

The tool row belongs to the active scope.

When a tool is chosen:

- The active scope ID is bound before drawing begins.
- New geometry uses the scope's color.
- Quantity work records the current specification and scale inputs.
- The chosen tool remains active for repeated work until Escape or another tool is selected.

Tool state is local to each window.

### Primary Quantity Tools

The default visible quantity tools are:

- Area
- Cutout
- Length or Dimension

The exact label may adapt to the calculation type, but the underlying geometry behavior remains consistent.

### Layout Tools

Layout-driven scopes expose:

- Pattern Origin
- Orientation

Orientation uses one menu with:

- Selected Area
- Current Page
- Scope Default

The default action uses Selected Area when a valid area is selected; otherwise it uses Current Page. Scope Default remains an explicit menu choice.

Pattern Origin is optional where the calculator can choose a useful automatic origin.

### Scope Annotation Tools

Scope-linked non-quantity annotation tools are:

- Markup polygon
- Highlight
- Callout

These use the scope color and appear in the scope's markup list but do not contribute to quantities.

### More Menu

Less-used scope tools move into More.

The dock should show no more than the tools that fit comfortably. It must not reproduce the current all-tools-at-once density at narrow widths.

### Tool Availability

Tool availability follows these rules:

- No active scope: quantity and scope-annotation tools are disabled.
- Missing scale: geometry may be drawn, but quantity status remains pending until calibration.
- Missing required specifications: markup may be drawn, but layout or final quantity calculation remains pending.
- Incompatible selected geometry: relevant commands explain what must be selected.
- Hidden scope selected from search: it becomes visible when made active.

Disabled tools provide a short reason through tooltip or inline status. They are not silently unresponsive.

## 6. Expanded Workbench

### Purpose

The Expanded Workbench is the scope-specific work surface. It answers:

- What are this scope's current specifications?
- Is it ready to calculate?
- What quantities exist?
- Which documents and pages contain its markups?
- What agent work requires review?

It must not become a general project dashboard.

### Position and Size

The Workbench docks across the bottom of the application interior and reduces the height of the content above.

Project Window:

- Default height: 320 px
- Minimum height: 240 px
- Maximum height: 42 percent of available window height

Context Window:

- Default height: 300 px
- Minimum height: 220 px
- Maximum height: 44 percent of available window height

The top edge is vertically resizable.

### Layout

At comfortable desktop widths, the Workbench uses three visual regions:

1. Specifications
2. Quantities
3. Markups

```text
+--------------------------------------------------------------------------------------+
| Active scope | Type | Visibility | Status | Pending Review | Scope menu | Collapse   |
+------------------------------+----------------------+--------------------------------+
| SPECIFICATIONS               | QUANTITIES           | MARKUPS                        |
| Current typed fields         | Calculation status   | Pending Review                 |
| Required-field status        | Rollup               | Grouped by document            |
| Layout display (collapsed)   | Mixed Inputs          | Project/Document/Page/Selection|
+------------------------------+----------------------+--------------------------------+
```

These are visual regions within one scope surface, not separate scope objects or navigation layers.

### Workbench Header

The header contains:

- Scope color and name
- Calculation/product type
- Visible or hidden state
- Calculation status
- Mixed Inputs when applicable
- Pending Review count
- Scope menu
- Collapse

The scope menu contains infrequent actions:

- Rename
- Duplicate
- Change color
- Pin or unpin
- Delete

Destructive actions require clear confirmation and must describe the effect on existing markups and quantities.

Export does not occupy permanent space in this header. Reports and exported artifacts belong to the right-side Artifacts workflow or command palette.

## 7. Typed Specifications Region

### Reference Model

The typed specification behavior in `okular-redbeam/part/redbeamscopepanel.cpp` remains the reference.

Supported calculation/product types:

- Baffle
- Baffle Cassette
- Panels
- Planks

The selected type determines the visible fields and calculator.

### Common Fields

Every scope shows:

- Name
- Color
- Calculation/product type

The scope ID is not shown in the normal interface.

### Baffle

Fields:

- Profile width
- Profile height
- Spacing on center
- Stock length
- Maximum connector spacing

### Baffle Cassette

Fields:

- Profile width
- Profile height
- Spacing on center
- Stock length
- Maximum backing spacing
- Cassette width

### Panels

Fields:

- Panel width
- Panel length
- Trim stock length

### Planks

Fields:

- Plank width
- Reveal
- Spacing on center
- Stock length
- Rail stock length
- Minimum rail spacing
- Maximum rail spacing
- Trim stock length

### Measurement Entry

Measurement fields accept natural construction notation:

- `9'-0"`
- `108 in`
- `2500mm`
- `2.5 m`

The interpreted value and unit appear beside the field after parsing.

Invalid entries:

- Remain visible
- Receive an inline validation state
- Do not replace the last valid calculation input
- Explain the accepted notation

### Required Fields

Missing required fields appear as a concise checklist at the top of the region.

Examples:

- Panels require Panel Width and Panel Length.
- Planks require Plank Width and Stock Length.
- Baffle-like scopes require Spacing, Stock Length, and Connector or Backing Maximum.

Optional fields remain visually secondary.

### Editing Current Specifications

Editing a field changes the scope's current specifications.

The effect is stated directly:

```text
Applies to new work. Existing calculated markups keep their stored inputs.
```

The interface does not ask the user to create or name a new configuration.

Agent-proposed specification changes appear as a reviewable before/after change. The agent does not silently replace an accepted value.

### Changing Calculation/Product Type

Changing type requires confirmation when the scope already contains calculated markups.

The confirmation explains:

- New work will use the new typed form and calculator.
- Existing quantities retain their original stored inputs and results.
- Recalculation is optional and explicit.

Fields shared between types may be retained. Type-specific fields remain stored for recovery but are hidden from the active form.

## 8. Layout Display

Secondary calculation and preview behavior is grouped under one collapsed **Layout display** section.

Depending on scope type, it may contain:

- Overflow preview
- Dim PDF
- Show joiners
- Show end caps
- Show connectors or backing
- Align seams
- Linear yield
- Panel granularity

These are real calculation or display controls from the current prototype, but they should not visually compete with primary specifications.

### Preview and Freeze

When specifications, geometry, and scale are sufficient, REDBEAM shows a live layout preview.

The existing **Bake Layout** behavior should use clearer user-facing language:

- **Freeze Layout** converts the current automatic layout into a fixed accepted layout.
- A frozen layout no longer regenerates automatically from later cutout edits.

Freeze is not required for ordinary quantity review. It is an explicit action for a layout the user wants to preserve.

## 9. Quantities Region

### Purpose

The Quantities region presents the active scope's calculated takeoff results. It does not contain pricing or commercial estimating.

### Status

The first row is calculation status:

- Ready
- Waiting for scale
- Missing specifications
- Missing area
- Missing orientation when required
- Warning
- Mixed Inputs

The status names the blocking page or field when possible.

### Baffle Quantities

The current prototype's baffle outputs remain available:

- Net linear feet
- Total square feet
- Produced stock pieces
- Placed segments
- Theoretical full-length equivalent
- Piece mix
- Connector points
- End caps
- Joiners

### Baffle Cassette Quantities

Outputs:

- Net linear feet
- Total square feet
- Produced stock pieces
- Placed segments
- Theoretical full-length equivalent
- Piece mix
- Backing points
- Joiners

### Panel Quantities

Outputs:

- Total square feet
- Panel count
- Panel mix
- Trim linear feet
- Trim pieces

### Plank Quantities

Outputs:

- Net linear feet
- Total square feet
- Plank count
- Suspension rails
- Trim linear feet
- Trim pieces

### Quantity Actions

Available actions:

- Copy Summary
- Select Source Markups
- Recalculate Selected
- Explain Calculation

Creating a report or exported file belongs to Artifacts rather than this compact region.

### Mixed Inputs

Mixed Inputs appears when quantity records under one scope were calculated with different stored specification or calibration inputs.

The default view remains one total.

Expanding Mixed Inputs shows groups by the actual inputs used, for example:

```text
Panel 24 x 48 in     18 markups     1,840 SF
Panel 24 x 60 in      6 markups       620 SF
```

These groups are generated evidence, not user-managed configurations.

Selecting a group filters and selects its source markups.

### Recalculation

Recalculate Selected:

- Uses the scope's current specifications and current applicable scale
- Shows the number of records affected
- Shows a before/after preview
- Requires confirmation for accepted records

Draft records may be recalculated without destructive confirmation, but the change remains draft.

## 10. Markups Region

### Purpose

The Markups region is the source list for the active scope.

It includes:

- Quantity geometry
- Layout controls
- Scope-linked annotations
- Evidence
- Agent drafts
- Invalid or attention-required records

### Default Scope

Project Window default:

- Project
- Grouped by document

Context Window default:

- Active Document
- Grouped by page

Available filters:

- Project
- Document
- Page
- Selection

### Grouping

The default order is:

1. Pending Review
2. Needs Attention
3. Accepted markups

Accepted markups group by document, then page.

Groups remain compact and collapsed when they do not contain the current selection.

### Row Content

Each row may show:

- Status or kind icon
- Page label
- Markup kind
- Quantity or short contents
- Draft/accepted state
- Mixed-input warning when relevant

Internal annotation IDs remain available in details but are not normal visible columns.

### Row Kinds

Examples:

- Area
- Cutout
- Length
- Pattern Origin
- Area Orientation
- Page Orientation
- Scope Default Orientation
- Markup
- Highlight
- Callout
- Layout
- Evidence

Evidence and notes do not contribute to quantity totals.

### Selection Synchronization

Selecting a row:

- Opens its document if necessary
- Navigates to the page
- Centers and emphasizes the source geometry
- Selects it on the canvas
- Updates automatic task context

Selecting geometry on the canvas selects the matching row.

### Multi-Selection

Multi-selection supports:

- Accept
- Reject
- Reassign scope
- Recalculate
- Hide or show
- Delete

The action bar appears only when multiple rows are selected.

Batch actions always state:

- Number of records
- Document range
- Scope
- Whether accepted work is affected

## 11. Agent Draft Review

### Pending Review Group

Agent-created markups enter Pending Review.

Draft rows show:

- Agent-created status
- Proposed markup kind
- Document and page
- Proposed quantity or contents
- Source task

Selecting a draft centers its geometry on the canvas.

### Review Actions

Markup-level actions:

- Accept
- Reject
- Revise

Accept:

- Converts the draft to an accepted markup
- Applies normal styling
- Adds its result to accepted quantities

Reject:

- Removes the draft from the active proposal set
- Retains enough task history to explain what was rejected

Revise:

- Sends the selected markup and requested change back to the originating task
- Keeps the current proposal visible until replacement or rejection

### Project and Context Window Difference

Project Window:

- Bottom review and Chat review card remain synchronized.
- Broader task explanation is available in Chat.

Context Window:

- Markup-level review remains available in the list.
- **Review in Project Window** opens the relevant task for broader review.

## 12. Scope Context Menu

The scope context menu contains:

- Make Active
- Show or Hide
- Pin or Unpin
- Open Details
- Rename
- Duplicate
- Change Color
- Copy Quantity Summary
- Delete

The menu does not contain:

- Provider controls
- Project switching
- Artifact history
- Version or revision management

## 13. Empty and Error States

### No Scopes

The dock becomes:

```text
[ Add scope ]
```

Document Markup remains available in the top bar.

### Scope Has No Markups

The Quantities region explains:

```text
No takeoff geometry yet.
Choose Area, Length, or another scope tool to begin.
```

### Missing Scale

The Quantities status shows **Scale needed** with a calibration action.

Geometry and non-quantity scope annotations remain available.

### Missing Specifications

The missing fields are listed in the Specifications region. The related fields receive emphasis.

### Layout Warning

The status explains:

- Page
- Missing or conflicting condition
- Suggested corrective action

The interface does not expose raw diagnostic logs unless requested.

### Orphaned Markup

If a markup references a missing scope, it appears under Needs Attention with:

- Assign to scope
- Leave unscoped
- Delete

It never disappears silently.

## 14. Resizing and Compact Behavior

### Comfortable Width

Specifications, Quantities, and Markups display as three regions.

Recommended proportions:

- Specifications: 30 percent
- Quantities: 22 percent
- Markups: 48 percent

### Medium Width

Specifications and Quantities share the left half. Markups retain the right half.

### Compact Width

The Workbench becomes one vertically scrollable surface in this order:

1. Status
2. Specifications
3. Quantities
4. Markups

This is responsive presentation, not tab navigation.

The Collapsed Dock moves less-used tools into More before reducing label readability.

## 15. Persistence

Per user and window, REDBEAM remembers:

- Compact state: Dock or Shelf
- Workbench height
- Markup filter
- Region widths where applicable
- Pinned scopes

Per project, REDBEAM remembers:

- Active shared scope
- Scope order
- Scope definitions
- Scope specifications

Per window, REDBEAM remembers:

- Visible scopes
- Context Window linked or unlinked state for the current session

## 16. Keyboard and Accessibility

Required keyboard behavior:

- Open scope picker
- Move to previous or next scope
- Show active scope only
- Toggle Workbench
- Choose primary tools
- Exit active tool
- Move between Specifications, Quantities, and Markups
- Accept or reject selected draft

Accessibility requirements:

- Scope color is never the only identifier.
- Every icon-only tool has a name and tooltip.
- Active, visible, hidden, draft, warning, and accepted states remain distinguishable in grayscale.
- Input validation is announced and remains adjacent to the field.
- Focus order follows the visual layout.
- Quantity values use readable alignment and units.

## 17. Visual Language

The bottom workspace uses:

- Neutral shell surfaces
- One subtle elevated dock
- Low-contrast separators
- Scope color as a small identity accent
- Stronger selected-tool state
- Short labels
- No decorative gradients
- Brief state transitions

The Workbench is visually part of the application frame, not a stack of floating cards.

## 18. Relationship to the Current Prototype

The component preserves:

- Floating bottom scope control
- Current scope-bound tool behavior
- Area, Cutout, Pattern Origin, Orientation, Markup, Highlight, and Callout
- Scope color
- Baffle, Baffle Cassette, Panel, and Plank specification forms
- Construction-unit parsing
- Layout preview
- Freeze/Bake semantics
- Quantity rollups
- Scope markup listing

It changes:

- Fully saturated, oversized scope pills become quieter scope controls.
- Tool exposure becomes contextual and overflow-aware.
- Specifications move into the bottom Workbench.
- Quantities and markups become directly adjacent to specifications.
- Export leaves the scope panel and moves to Artifacts.
- Raw annotation IDs disappear from the default markup list.
- Scope data becomes project-wide rather than owned by one document.

## 19. Acceptance Criteria

The bottom scope workspace is successful when:

- The active scope is always obvious.
- A dozen or more scopes remain searchable without shrinking into tiny buttons.
- The active scope and visible scopes remain separate.
- Quantity geometry can never be created without an active scope.
- The tool row remains compact at normal widths.
- The current prototype's typed scope specifications remain available.
- Changing specifications does not silently alter existing accepted quantities.
- Mixed Inputs explains differing historical inputs without adding user-managed configurations.
- Project and Context Windows share the same component and data.
- The Project Window defaults to project-wide markups.
- The Context Window defaults to active-document markups.
- Agent drafts are visible on both the canvas and markup list.
- Expanded details never cover the drawing.
- General unscoped document markup remains available independently at the top.

## 20. Follow-on Specification

After this component specification is accepted, the next document should define the right-side workspace:

- Chat
- Task switcher and task drawer
- Context chips
- Agent action and review cards
- Artifacts
- Activity
- Background work

