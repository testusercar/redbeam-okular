# REDBEAM Design System and Component Library

Status: Draft for product review  
Applies to: Okular/KDE/Qt prototype direction  
Design reference: the quiet, neutral, content-first character of the ChatGPT and Codex desktop experience, adapted for dense construction-document work

## 1. Purpose

This document defines a shared visual and interaction language for REDBEAM.

It is not a collection of decorative preferences. It establishes:

- the hierarchy of the application;
- the visual meaning of state;
- the dimensions shared by windows and workspaces;
- reusable components;
- interaction and accessibility requirements;
- design QA rules.

The goal is a calm application that can hold complicated architectural work without looking complicated.

## 2. Design Principles

### 2.1 The document is the visual center

Drawings, specifications, agreements, and reports receive the largest uninterrupted area and the strongest contrast.

Application chrome is quiet and compact. Panels should feel attached to the work, not layered over it.

### 2.2 Reveal depth progressively

The default window shows only what is needed to navigate and mark up.

Detail expands in place:

- navigation expands from the left rail;
- Chat, tasks, reviews, outputs, and activity expand from the right;
- scopes, specifications, markups, and quantities expand from the bottom.

The application avoids launching separate dialogs for routine work.

### 2.3 Stable placement builds speed

Navigation stays left. Agent work stays right. Markup, measurement, and scope work stays bottom.

Buttons should not jump between distant locations as state changes. Dynamic surfaces may expand, but their anchor remains stable.

### 2.4 State must be honest

REDBEAM distinguishes:

- selected from active;
- active from visible;
- draft from accepted;
- running from complete;
- accepted project edits from exported artifact files;
- current scope specifications from stored result inputs.

State is expressed through text, shape, icon, and tone—not color alone.

### 2.5 Quiet does not mean faint

Minimal controls must remain legible, targetable, and discoverable.

Low visual noise is achieved through hierarchy and progressive disclosure, not tiny type, low contrast, or ambiguous icons.

### 2.6 Scope color is an accent, not a paint bucket

A scope's color helps identify markups and compact scope controls. It should not fill large panels, tables, or forms.

The interface remains predominantly neutral so multiple scopes can coexist without creating a rainbow dashboard.

### 2.7 Native where it helps

The implementation should feel at home on Windows while remaining internally consistent.

Native file pickers, Save As dialogs, focus behavior, window controls, and accessibility patterns are preferred. Visual styling should not fight the operating system.

## 3. Visual Character

The intended character is:

- minimal;
- precise;
- neutral;
- slightly warm rather than clinical;
- dense enough for professional work;
- spacious enough to remain calm;
- confident without looking ornamental.

Avoid:

- oversized cards;
- heavy gradients;
- glossy or skeuomorphic tools;
- floating controls without a clear anchor;
- saturated color across whole panels;
- thick borders around every region;
- novelty animation;
- a dashboard aesthetic inside the document workspace.

## 4. Foundations

### 4.1 Base unit

The spacing system uses a 4-pixel base unit.

Primary spacing tokens:

| Token | Size | Typical use |
|---|---:|---|
| `space-1` | 4 px | icon-to-label gap, compact internal spacing |
| `space-2` | 8 px | control groups, compact row padding |
| `space-3` | 12 px | standard row and card padding |
| `space-4` | 16 px | panel padding, form rhythm |
| `space-6` | 24 px | section separation |
| `space-8` | 32 px | major empty-state and dialog spacing |

One-off spacing values should be avoided.

### 4.2 Density

The initial product uses one professional-density mode.

It favors:

- 32–36 pixel compact controls;
- 40–44 pixel primary bars;
- 36–44 pixel list rows;
- 16 pixel minimum icon geometry inside a larger hit target.

A future comfortable-density option may increase row height and spacing, but it must use the same component structure.

### 4.3 Radius

| Token | Radius | Typical use |
|---|---:|---|
| `radius-sm` | 6 px | compact inputs, tool buttons |
| `radius-md` | 8 px | cards, menus, list selections |
| `radius-lg` | 12 px | drawers, command palette, major floating surfaces |
| `radius-pill` | fully rounded | scope and status pills only |

Large rounded cards should not be nested repeatedly.

### 4.4 Borders

Borders are 1 pixel and low contrast.

Use borders to:

- separate persistent regions;
- define inputs;
- clarify a selected or focused object;
- contain menus and floating surfaces.

Do not outline every card when spacing or a surface change can establish grouping.

### 4.5 Elevation

Use only three elevation levels:

| Level | Meaning |
|---|---|
| 0 | document, rails, attached panels |
| 1 | expandable Dock, drawers, anchored popovers |
| 2 | menus, command palette, dialogs |

Shadows are soft and restrained. Attached panels primarily use borders; floating surfaces use a small shadow plus border.

## 5. Color System

### 5.1 Theme modes

REDBEAM supports:

- System;
- Light;
- Dark.

System is the default.

Both themes preserve drawing and PDF colors faithfully. Theme changes affect application chrome, not the rendered document itself.

### 5.2 Neutral roles

Exact values should be tuned in visual prototypes, but implementation must use semantic roles:

- `surface-document`
- `surface-app`
- `surface-panel`
- `surface-raised`
- `surface-selected`
- `surface-hover`
- `border-subtle`
- `border-strong`
- `text-primary`
- `text-secondary`
- `text-tertiary`
- `icon-primary`
- `icon-secondary`
- `focus-ring`

Components consume roles rather than hard-coded colors.

### 5.3 Status roles

Status colors have both light and dark variants:

- `status-draft`
- `status-running`
- `status-ready`
- `status-accepted`
- `status-warning`
- `status-error`
- `status-disabled`

Every status includes a text label or recognizable icon with an accessible name.

Recommended meanings:

| Status | Meaning |
|---|---|
| Draft | proposed, editable, not committed |
| Running | active background or agent work |
| Ready | complete and awaiting review or save |
| Accepted | approved in project data |
| Warning | usable but needs attention |
| Error | action failed or data unavailable |

### 5.4 Scope colors

Each scope has one identifying color chosen from an accessible palette.

The color appears in:

- a small swatch in the scope pill;
- markup strokes and fills;
- a narrow selection accent;
- chart or quantity identifiers only where needed.

Scope panels and pills remain mostly neutral.

For overlapping scope geometry, REDBEAM varies:

- stroke pattern;
- opacity;
- outline emphasis;
- selection treatment.

It must not rely on hue alone.

### 5.5 Draft geometry

Agent-proposed or incomplete markup uses:

- a dashed or otherwise differentiated stroke;
- lower fill opacity;
- a **Draft** label in the associated review card;
- handles only when selected.

Accepted geometry uses the normal scope style.

## 6. Typography

### 6.1 Typeface

Use the system interface font for application UI and a suitable monospaced system font only for diagnostics, formulas, and fixed-width values.

Do not use a branded display font.

### 6.2 Type scale

| Role | Size | Weight | Use |
|---|---:|---:|---|
| Micro | 11 px | 500 | compact metadata, only when necessary |
| Caption | 12 px | 400–500 | secondary labels, status detail |
| Body | 13 px | 400 | standard UI copy and tables |
| Strong body | 13 px | 600 | selected or important row labels |
| Section | 14 px | 600 | drawer and panel section names |
| Panel title | 15 px | 600 | major workspace titles |
| Screen title | 18 px | 600 | Startup Home and empty-project title |

Avoid weights above 600 in the application interface.

### 6.3 Numeric values

Measurements and quantities use tabular numerals where supported.

Units remain visually adjacent to values:

- `42.6 m²`
- `118 ea`
- `1:100`

Decimal precision follows the measurement or scope configuration rather than a visual formatting guess.

### 6.4 Text hierarchy

One component should rarely use more than three text levels:

1. primary label;
2. supporting detail;
3. quiet metadata.

If more hierarchy is needed, the information should probably be split into sections or progressive detail.

## 7. Iconography

Use one coherent, outline-first icon set compatible with Qt/KDE rendering.

Icons should:

- use consistent stroke weight;
- align to 16-, 18-, or 20-pixel geometry;
- avoid mixing filled, outlined, and illustrative families arbitrarily;
- include a visible selected state where the icon represents a mode;
- remain comprehensible at Windows display scaling.

Common actions with clear platform symbols may use familiar icons:

- search;
- more;
- add;
- close;
- back and forward;
- zoom;
- visibility;
- pin;
- lock or freeze;
- download or Save As.

Scope-specific concepts that are not obvious receive a text label with the icon.

## 8. Motion

Motion clarifies spatial relationships.

Recommended durations:

- hover and pressed state: 80–120 ms;
- popover and menu: 120–150 ms;
- attached panel expansion: 160–180 ms;
- major Dock-to-Workbench transition: 180–220 ms.

Use standard ease-out for opening and ease-in for closing.

Do not animate:

- document rendering;
- measurement geometry during precision placement beyond direct pointer response;
- large page repositioning after a user commits a measurement;
- running status with constant distracting motion.

Respect the system's reduced-motion setting. Progress may use a static changing label instead of an indeterminate animation.

## 9. Layout Metrics

These are target metrics for visual prototyping and implementation tuning.

### 9.1 Project Window

| Region | Default metric |
|---|---:|
| Top bar | 44 px high |
| Left rail | 44 px wide |
| Expanded left panel | 280 px wide |
| Right workspace | 380 px default, resizable |
| Bottom tool strip | 44 px high |
| Expanded Shelf | approximately 180–240 px high |
| Expanded Workbench | approximately 320–440 px high, resizable |

### 9.2 Context Window

| Region | Default metric |
|---|---:|
| Top bar | 40 px high |
| Left rail | 40 px wide |
| Expanded navigation | 240 px wide |
| Bottom tool strip | 40–44 px high |
| Expanded scope Shelf | approximately 160–220 px high |

The Context Window has no right workspace.

### 9.3 Minimum canvas protection

Panels may be resizable, but they must preserve a meaningful document area.

When the window becomes too small:

1. expanded secondary panels collapse;
2. text labels shorten;
3. lower-priority controls move to overflow;
4. the canvas remains visible.

Panels must not cover the drawing during ordinary work. Expanded bottom surfaces dock below and reduce the canvas viewport.

## 10. Core Components

Every component defines:

- default;
- hover;
- pressed;
- keyboard focus;
- selected or active, where applicable;
- disabled;
- loading or running, where applicable;
- warning and error, where applicable.

### 10.1 Icon button

Use for universally understood actions in constrained bars.

Requirements:

- 32–36 pixel visual control;
- at least a 36-pixel hit target, preferably 40;
- tooltip with command name and shortcut;
- visible focus ring;
- persistent pressed state for tools or toggles.

Do not place more than three unrelated icon buttons together without grouping or an overflow.

### 10.2 Text button

Use for clear secondary actions such as **Cancel**, **Show Evidence**, or **Open Full Project Window**.

Text buttons are neutral by default. A subtle surface appears on hover and press.

### 10.3 Primary button

Use sparingly for the one recommended action in a dialog or decision state:

- Open Project Folder;
- Accept;
- Accept and Save;
- Restore Session.

There should normally be no more than one primary button in a contained decision area.

### 10.4 Destructive button

Use only in confirmations. It includes a text label and a destructive status color.

Never use a red icon alone to represent a destructive action.

### 10.5 Tool button

Tool buttons represent active canvas modes.

They use:

- an icon;
- an optional short label when space permits;
- a distinct pressed state;
- an optional adjacent disclosure for tool settings;
- a scope swatch when the tool will create scoped markup.

Selecting a tool should not open a settings dialog before the user can begin.

### 10.6 Segmented control

Use for two to four mutually exclusive, closely related views.

Examples:

- Chat / Tasks;
- Markups / Quantities;
- Current Page / All Documents, where applicable.

Do not use a segmented control for a long list of scopes.

### 10.7 Scope pill

The scope pill contains:

- a small color swatch;
- scope name;
- optional visibility icon;
- optional quiet count;
- optional disclosure.

States:

- **Active:** stronger outline, strong label, active indicator;
- **Visible but not active:** neutral surface with scope swatch;
- **Hidden:** muted label and hidden icon;
- **Attention:** small warning marker plus text in expanded detail.

The pill is never filled edge to edge with saturated scope color.

Long scope names truncate with a tooltip. A dozen or more scopes collapse into pinned/recent pills plus a **+N** control and searchable chooser.

### 10.8 Status pill

Use for compact states such as **Draft**, **Running**, **Ready**, or **Accepted**.

Status pills have:

- short text;
- optional icon;
- subdued tinted background;
- accessible contrast.

They are informational unless the pointer and focus treatment clearly indicates a menu.

### 10.9 Context chip

A context chip represents a document, page, region, scope, markup, or file attached to Chat or a task.

It shows:

- type icon;
- short label;
- location metadata;
- remove action when editable.

Examples:

- `A401 · Page 18`
- `Structural drawings · selected region`
- `Scope: Wood baffles`
- `Markup M-104`

Scope color may appear as a small accent only.

### 10.10 Input

Inputs use:

- a persistent label when meaning could be lost;
- 32–36 pixel height;
- 8–12 pixel horizontal padding;
- explicit unit suffix for measurements;
- inline validation below or beside the field;
- selection-all behavior appropriate to numeric editing.

Placeholder text never substitutes for a required label.

### 10.11 Select and searchable chooser

Short, stable lists use a select. Long or changing lists use a searchable chooser.

The scope chooser supports:

- pinned;
- recent;
- visible;
- all scopes;
- create new scope.

### 10.12 List row

A standard row contains:

- leading icon, swatch, or thumbnail;
- primary label;
- optional secondary line;
- trailing status, count, or action.

Row actions appear on focus or hover unless their state must always be visible.

### 10.13 Table

Use tables for exact repeated data such as quantity results, scale definitions, and artifact metadata.

Requirements:

- sticky header in scrolling regions;
- right-aligned numeric values;
- visible units;
- restrained row separators;
- sortable columns only where sorting is meaningful;
- keyboard row navigation;
- selection that is distinct from active scope or accepted state.

### 10.14 Card

Cards are reserved for bounded decisions or outputs:

- agent draft review;
- attention-required item;
- ready artifact;
- project recovery notice.

Routine navigation rows should not become cards.

### 10.15 Empty state

An empty state contains:

- one plain-language title;
- one sentence of explanation;
- one primary action;
- at most one secondary action.

Avoid illustration-heavy empty states inside the professional workspace.

### 10.16 Notice

Notices attach to the affected surface.

Levels:

- informational;
- warning;
- error;
- recovery.

They state:

1. what happened;
2. what it affects;
3. the next available action.

### 10.17 Progress

Progress combines a quiet indicator with specific text:

- Indexing 14 of 38 documents
- Reading specifications
- Preparing marked-up PDF
- Waiting for review

Avoid indefinite labels such as **Working** when a more specific state is known.

## 11. Navigation Components

### 11.1 Left rail

The left rail uses one icon per navigation mode:

- Documents;
- TOC and Bookmarks;
- Search;
- optional Project Overview.

Only one expanded left panel appears at a time.

The selected rail item has:

- a subtle selected surface;
- a visible edge or icon emphasis;
- an accessible selected state.

### 11.2 Document tree

The document tree supports:

- folders;
- documents;
- discipline or user groupings;
- open-document state;
- changed-file indicators;
- indexing state.

Indentation remains compact and consistent. File-type icons are secondary to names.

### 11.3 TOC and Bookmarks

PDF table-of-contents data and PDF bookmarks appear in one navigation mode.

Where both exist:

- the PDF-provided structure is shown first;
- user bookmarks appear in a clearly labelled subsection;
- duplicates should not be presented as separate unexplained entries.

### 11.4 Search results

Search result rows show:

- document;
- page;
- short matched excerpt;
- result type;
- optional scope or markup association.

Choosing a result moves the canvas and briefly emphasizes the match.

## 12. Top-Bar Components

### 12.1 Project switcher

The project name is a compact text control with a disclosure indicator.

It should feel like location context, not a large page title.

### 12.2 Document switcher

The current document name uses available center space and truncates gracefully.

If multiple documents are open, the switcher may expose a compact recent-document list. It does not become a horizontal tab strip that competes with page space.

### 12.3 Page control

The page control contains:

- previous;
- editable current page;
- total pages;
- next.

The editable page accepts both physical page number and drawing label where unambiguous.

### 12.4 Scale control

The scale component shows one of:

- `1:100`;
- `Calibrated`;
- `Scale needed`;
- `Mixed scales`.

A warning state is explicit before measurement begins. Selecting the control opens page-scale detail, not a generic settings dialog.

### 12.5 Zoom control

The default compact form shows current zoom and one disclosure.

The popover includes:

- zoom percentage;
- Fit Page;
- Fit Width;
- Actual Size;
- optional custom presets.

## 13. Bottom Workspace Components

### 13.1 Dock

The Dock is the persistent compact bottom strip.

It contains:

- markup and measurement tools;
- active scope;
- visible-scope summary;
- expand affordance.

It remains visually attached to the bottom edge and does not float over the drawing.

### 13.2 Shelf

The Shelf is the first expansion level.

It presents quick scope work:

- searchable scope list;
- active and visible states;
- current specifications summary;
- recent markups;
- quantity summary.

The Shelf favors list rows and compact sections.

### 13.3 Workbench

The Workbench is the detailed expansion level.

It uses the full available width below the canvas and supports:

- full scope specification forms;
- markup review;
- measurement data;
- quantity-result details;
- stored input snapshots;
- scope comparison where explicitly useful.

It is resizable and never covers the canvas.

### 13.4 Specification field group

A scope specification group uses the fields and structure of the current prototype rather than arbitrary key-value metadata.

The component includes:

- section title;
- typed controls;
- units;
- concise validation;
- optional source reference;
- changed-since-result indicator when relevant.

### 13.5 Quantity result row

A quantity result shows:

- quantity;
- unit;
- source documents or pages;
- scope;
- status;
- stored specification and calibration snapshot;
- date or task provenance.

If current scope specifications differ from stored result inputs, the row says:

> Uses earlier scope specifications

It does not silently recalculate or rewrite the prior result.

### 13.6 Markup row

A markup row shows:

- type icon;
- scope swatch or **Document Markup**;
- document and page;
- quantity contribution where applicable;
- draft, accepted, hidden, or warning state.

Selecting it moves the canvas to the markup.

## 14. Right Workspace Components

### 14.1 Right workspace shell

The right workspace uses a stable header and one primary scroll area.

Primary modes:

- Chat;
- Tasks.

Artifacts and Activity are reachable in the same right-side system and may use a secondary navigation level without creating another sidebar.

### 14.2 Chat message

User and agent messages are differentiated through alignment, subtle surface, and author label—not loud bubbles.

Agent messages may include:

- evidence links;
- context chips;
- proposed actions;
- draft review cards;
- file-write notices;
- artifact cards.

Long evidence or technical detail collapses behind an explicit disclosure.

### 14.3 Composer

The composer includes:

- multi-line text;
- attached context chips;
- Send or Stop;
- one compact add-context action.

Provider selection does not appear in the composer. The provider is set at application Settings level.

### 14.4 Task row

A task row contains:

- task title;
- status;
- short latest activity;
- context summary;
- time;
- optional attention marker.

Rows are denser than Chat messages and remain scannable across many tasks.

### 14.5 Draft review card

The draft review card contains:

- a plain-language summary;
- proposed markup, data, or file changes;
- source and evidence links;
- limitations or unresolved items;
- Accept;
- Reject;
- Revise.

The primary button may be **Accept** only when the action is reversible or its consequence is fully clear. Destructive accepted changes receive an additional confirmation.

### 14.6 Artifact row

An artifact row contains:

- type;
- name;
- originating task;
- Ready, Draft, or Exported status;
- last updated;
- Review or Accept and Save action when ready;
- Save As action when exporting a completed artifact again.

An artifact becomes **Exported** only after Accept and Save completes successfully. A ready artifact remains ready if Save As is cancelled or fails.

### 14.7 Activity row

Activity uses concise, human-readable events:

- Indexed Architectural Drawings.pdf
- Updated scope specifications
- Accepted 12 proposed markups
- Saved takeoff report
- Task needs scale confirmation

Diagnostics and raw agent traces do not appear here.

## 15. Floating and Modal Components

### 15.1 Anchored popover

Use for:

- tool settings;
- scale details;
- zoom choices;
- compact scope chooser;
- project switcher.

It aligns to its invoking control and closes on outside click or Escape.

### 15.2 Drawer

Use a drawer for deeper work that remains part of the current context, such as:

- task details;
- artifact review;
- evidence inspection;
- document properties.

Drawers belong to the side or bottom system that owns the information.

### 15.3 Dialog

Reserve modal dialogs for:

- choices that must be resolved before continuing;
- destructive confirmation;
- application-level Settings;
- project-folder selection;
- recovery;
- Save As through the native Windows dialog.

Routine scope editing does not use a modal dialog.

### 15.4 Command palette

The command palette uses the highest non-modal elevation, clear focus, grouped results, and a contextual footer.

It never competes visually with Chat.

## 16. Interaction States

### 16.1 Selected versus active

- **Selected** means the object will receive the next local action.
- **Active scope** means new scoped markup is assigned there.
- **Visible scope** means its markup is shown.
- **Open document** means displayed in the canvas.
- **Focused window** means its view may update project Chat context.

Components must not reuse one styling treatment for all of these meanings.

### 16.2 Hover

Hover reveals available row actions and increases surface contrast slightly.

It must not change layout or reveal required information that keyboard and touch users cannot reach.

### 16.3 Focus

Keyboard focus uses a clear, high-contrast ring with sufficient separation from selected and error borders.

Focus is always visible when navigating by keyboard.

### 16.4 Disabled

Disabled controls use reduced emphasis but retain readable labels. When the user may reasonably wonder why an action is unavailable, a tooltip or inline message explains the prerequisite.

### 16.5 Loading

Loading states preserve component dimensions to prevent jumping.

Skeletons may be used for a small number of predictable rows. Plain status text is preferred for indexing and agent work.

### 16.6 Error

An error belongs as close as possible to the failed action. It includes a recovery action when one exists.

A temporary notification alone is not enough for an unresolved failure.

## 17. Notifications

Use three notification levels:

1. inline status for work affecting the current surface;
2. quiet in-app toast for completed reversible actions;
3. Windows notification for background project work when REDBEAM is not focused.

Notifications should identify the project when several projects are open.

Examples:

- **North Tower — Takeoff draft ready for review**
- **Station Package — Indexing needs attention**

No notification may imply a file was saved unless the Save As operation succeeded.

## 18. Writing Style

Interface copy is:

- concise;
- direct;
- specific;
- non-technical;
- honest about uncertainty.

Preferred:

- Scale needed
- Uses earlier scope specifications
- 3 markups are not assigned to a scope
- Save As cancelled. The artifact is still ready.
- I could not read 2 referenced pages.

Avoid:

- Operation failed
- Invalid state
- Processing object graph
- AI magic language
- certainty when evidence is incomplete.

Chat may be conversational. Controls and system messages remain compact and literal.

## 19. Accessibility

Minimum requirements:

- WCAG AA contrast for text and essential controls;
- non-color indicators for scope and status;
- logical keyboard traversal;
- visible focus;
- accessible labels for icon-only controls;
- minimum practical target sizes for high-density desktop use;
- screen-reader announcements for task completion, scale warnings, scope changes, and draft state;
- support for Windows text scaling and display scaling;
- reduced-motion support;
- no information available only on hover.

PDF accessibility inherited from Okular should be preserved wherever possible.

## 20. Scaling and Responsive Behavior

### 20.1 Windows display scaling

Components must be tested at:

- 100%;
- 125%;
- 150%;
- 200%.

Icons, focus rings, dividers, and measurement handles must remain crisp and usable.

### 20.2 Narrow windows

At reduced width:

- right workspace may overlay only as an explicit temporary drawer if docking would destroy the canvas;
- text labels collapse before icons disappear;
- document name truncates;
- scope pills reduce to pinned/recent items plus **+N**;
- the command palette remains within visible bounds.

### 20.3 Small Context Window

The Context Window may reduce to:

- compact top page and scale controls;
- canvas;
- collapsed left navigation;
- bottom tools and active scope.

It must not introduce the full right workspace as a responsive fallback.

## 21. Component Reuse Map

| Component | Home | Project Window | Context Window | Right Workspace | Bottom Workspace |
|---|---:|---:|---:|---:|---:|
| Project row | Yes | Switcher | No | No | No |
| Icon button | Yes | Yes | Yes | Yes | Yes |
| Scope pill | No | Yes | Yes | Context only | Yes |
| Context chip | No | Canvas action | Canvas action | Yes | Reference only |
| List row | Yes | Yes | Yes | Yes | Yes |
| Status pill | Yes | Yes | Yes | Yes | Yes |
| Table | No | Limited | Limited | Artifacts | Yes |
| Review card | No | No | No | Yes | Markup review summary |
| Notice | Yes | Yes | Yes | Yes | Yes |
| Command palette | Yes | Yes | Yes | Window-level | Window-level |

Components should be implemented once with context-specific content, not recreated with slightly different geometry in each region.

## 22. Design QA Checklist

Every new screen or component should pass:

### Hierarchy

- Is the document or primary content visually dominant?
- Is there one obvious primary action, if a decision is required?
- Are secondary details progressively disclosed?

### Consistency

- Does the action use the same name everywhere?
- Does the component reuse an existing token and state?
- Is selected distinct from active, visible, and accepted?

### Density

- Could any permanent button move to a palette or contextual surface?
- Are repeated card borders creating unnecessary noise?
- Does the canvas remain usable?

### State

- Can the user tell draft from accepted?
- Can the user tell project data from a saved file?
- Is background work visible without being distracting?
- Is an error still findable after a toast disappears?

### Accessibility

- Is it keyboard operable?
- Is focus visible?
- Is meaning available without color?
- Does it work at 150% and 200% scaling?

### Language

- Does the message say what happened and what to do next?
- Is it free of implementation language?
- Does it avoid overstating agent certainty?

## 23. Acceptance Criteria

The design system is acceptable when:

- all primary windows use the same spacing, typography, color roles, and interaction states;
- the drawing remains the visual center;
- left, right, and bottom systems have stable ownership;
- scope colors identify work without dominating the interface;
- twelve or more scopes remain usable through compact pills and search;
- draft agent geometry is visibly different from accepted geometry;
- accepted markups and other project edits are visibly distinct from artifact files exported to disk;
- the product remains usable at common Windows display scales;
- every critical state is understandable without color alone;
- component reuse prevents separate visual languages from emerging across the application.

## 24. Decisions Locked by This Specification

- REDBEAM uses a neutral, document-first design language.
- The base spacing unit is 4 pixels.
- Scope color is used as a restrained identifying accent.
- The interface supports System, Light, and Dark themes.
- Panels are attached to the left, right, and bottom rather than scattered as floating windows.
- The bottom Workbench docks below and resizes the canvas; it does not cover the drawing.
- Cards are reserved for bounded decisions and outputs.
- Provider selection does not appear in Chat.
- Accessibility and Windows scaling are component requirements, not later polish.
