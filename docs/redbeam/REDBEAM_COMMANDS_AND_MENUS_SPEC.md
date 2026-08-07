# REDBEAM Commands and Menus Specification

Status: Draft for product review  
Applies to: Okular/KDE/Qt prototype direction  
Companion documents:

- `REDBEAM_PROJECT_WINDOW_SCREEN_SPEC.md`
- `REDBEAM_CONTEXT_WINDOW_SCREEN_SPEC.md`
- `REDBEAM_PROJECT_ENTRY_AND_SWITCHING_SPEC.md`

## 1. Purpose

This specification defines how REDBEAM exposes commands without filling the interface with permanent toolbars and menus.

The governing principle is:

> Common work stays visible. Infrequent work stays easy to find.

The application uses five complementary command surfaces:

1. visible contextual controls;
2. the command palette;
3. compact application menus;
4. right-click context menus;
5. keyboard shortcuts.

No critical action may exist only behind an undiscoverable shortcut or right-click menu.

## 2. Reduced-Chrome Model

REDBEAM does not use a permanently expanded classic menu bar or rows of legacy PDF toolbar buttons.

The default Project Window permanently exposes only:

- project and document navigation;
- page, scale, and zoom status;
- Document Markup;
- the right-workspace trigger;
- the bottom markup, measurement, and scope workspace.

Less common Okular and REDBEAM commands remain available through the command palette and compact menus.

Reduced chrome means fewer persistent controls, not fewer capabilities.

## 3. Command Surface Priority

Commands should be placed according to frequency and context.

### 3.1 Always visible

Use an always-visible control when the command is:

- performed repeatedly during normal takeoff;
- necessary to understand the current drawing state;
- unsafe to hide because its state changes the meaning of the work.

Examples:

- active markup or measurement tool;
- current page;
- scale status;
- active scope;
- Accept, Reject, and Revise on an agent draft.

### 3.2 Contextually visible

Use a contextual control when the command applies to the current selection or mode.

Examples:

- finish a measurement;
- assign a selected markup to a scope;
- edit a selected scope specification;
- open evidence connected to an answer.

### 3.3 Palette or menu

Use the command palette or compact menu for lower-frequency commands.

Examples:

- rotate pages;
- compare documents;
- open a Context Window;
- rebuild an index;
- manage linked external files;
- open application settings.

### 3.4 Context menu

Use a context menu for predictable object actions, but mirror important actions elsewhere.

Examples:

- rename a scope;
- show a document in Windows Explorer;
- pin a markup to Chat;
- duplicate an artifact as a new draft.

## 4. Command Palette

### 4.1 Role

The command palette is the universal command-finding surface. It opens over the current window and searches actions and destinations in one place.

It is available in:

- Project Windows;
- Context Windows;
- Startup Home.

The palette understands which window, document, page, scope, task, and selection invoked it.

### 4.2 Layout

The palette is a centered overlay, approximately 640 pixels wide, with:

- a single search field;
- grouped results;
- optional shortcut labels;
- one-line explanations where a result could be ambiguous;
- a small contextual footer such as **In Architectural Drawings · Page A401**.

It does not become a chat box.

### 4.3 Result groups

Results may be grouped as:

1. **Commands**
2. **Projects**
3. **Documents and Pages**
4. **Scopes**
5. **Tasks**
6. **Artifacts**
7. **Recent Destinations**

Only groups with matching results appear.

### 4.4 Search behavior

The palette supports plain-language aliases.

Examples:

- “second window” finds **Open Context Window**;
- “freeze” finds **Freeze Layout**;
- “unscoped” finds **Show Unscoped Markups**;
- “save report” finds the relevant ready artifact and **Save As**;
- “rotate” finds clockwise and counter-clockwise page rotation.

Search ranking favors:

1. exact action names;
2. commands valid for the current selection;
3. recently used commands;
4. destinations in the current project;
5. other open projects.

### 4.5 Safe execution

Choosing a navigation result acts immediately.

Choosing a command that requires more information opens the smallest relevant popover, drawer, or dialog.

Choosing a destructive command opens the required confirmation; the palette never bypasses safeguards.

### 4.6 Unavailable commands

An unavailable command can appear when its presence helps discovery, but it must explain why.

Examples:

- **Measure Area — Set page scale first**
- **Accept Output — No draft selected**
- **Open Context Window — No document is open**

Commands must not silently fail or appear as unexplained disabled icons.

## 5. Search Versus Commands

The left navigation Search searches project content:

- filenames;
- bookmarks and table-of-contents entries;
- PDF text;
- markups;
- scopes;
- evidence references.

The command palette searches actions and destinations.

The two surfaces may share matching technology, but they retain distinct labels, icons, and keyboard entry points.

Typing a question intended for the agent belongs in Chat on the right.

## 6. Project Window Application Menu

The compact application menu is opened from the upper-left project area or a conventional overflow control. It is divided into short groups.

### 6.1 Project

- Project Home
- Open Project Folder
- Open Recent Project
- Show Project Folder
- Project Details
- Close Project

### 6.2 Window

- Open Context Window
- Show Current View in Context Window
- Reopen Closed Context Window
- Full Screen

### 6.3 Document

- Add Existing Files
- Link External Reference
- Show Current Document in Folder
- Document Properties
- Print
- Close Document

### 6.4 View

- Command Palette
- Toggle Navigation
- Toggle Right Workspace
- Toggle Bottom Workspace
- Presentation or Full-Page View
- Restore Default Layout

### 6.5 Tools

- Review Unscoped Markups
- Manage Scales
- Validate Project Index
- Diagnostics

### 6.6 Application

- Settings
- Keyboard Shortcuts
- Help
- About REDBEAM
- Exit

Items that do not apply are omitted or shown with a reason, depending on whether their presence helps discovery.

## 7. Context Window Menu

The Context Window menu is deliberately shorter.

It contains:

- Open Full Project Window;
- Return View to Project Window;
- Link Active Scope to Project Window;
- Unlink Active Scope;
- Toggle Navigation;
- Toggle Bottom Workspace;
- Full Screen;
- Keyboard Shortcuts;
- Close Context Window.

Chat, tasks, artifacts, provider settings, and project administration are not introduced into the Context Window menu.

## 8. Context Menus

### 8.1 Canvas

When no object is selected:

- Paste;
- Add Document Markup;
- Start Measurement;
- Set or Change Page Scale;
- Add View to Chat Context;
- Show This View in Context Window;
- Copy Page Reference.

### 8.2 Selected markup or measurement

- Edit;
- Duplicate;
- Assign to Scope;
- Move to Document Markup;
- Show Scope Details;
- Add to Chat Context;
- Freeze or Unfreeze Layout, when applicable;
- Delete.

Delete identifies the selected object and remains recoverable through Undo.

### 8.3 Document tree item

- Open;
- Open in Context Window;
- Open Side by Side;
- Rename Display Label;
- Show in Folder;
- Reindex Document;
- Remove from Project View;
- Delete File.

**Remove from Project View** and **Delete File** are visually separated and use distinct confirmation language.

### 8.4 Bookmark or table-of-contents item

- Go to Page;
- Open in Context Window;
- Add Reference to Chat;
- Copy Page Reference.

TOC entries and PDF bookmarks share this navigation model rather than appearing as two unrelated systems.

### 8.5 Scope

- Make Active;
- Show or Hide;
- Open Scope Details;
- Edit Specifications;
- Review Markups;
- Pin or Unpin;
- Rename;
- Duplicate Scope;
- Archive Scope.

Archiving a scope does not delete its prior markups or quantity results.

### 8.6 Task

- Open;
- Rename;
- Pin or Unpin;
- Add Current View as Context;
- Stop Task, when running;
- Archive.

### 8.7 Artifact

- Open;
- Review;
- Accept and Save, when ready;
- Save As, when exporting again;
- Revise;
- Add to Chat Context;
- Show Evidence;
- Archive.

**Save As** always asks for the destination of an accepted output.

## 9. Visible Tool Controls

### 9.1 Top bar

The top bar exposes compact controls for:

- current page and total pages;
- page navigation;
- scale state;
- zoom;
- general Document Markup;
- unscoped-markup status.

Additional page and view commands are available through the palette or control-specific popovers.

### 9.2 Bottom tool strip

The bottom strip exposes:

- Select;
- Pan;
- markup tools;
- measurement tools;
- current active scope;
- visible-scope controls;
- the expandable scope Dock.

A tool with secondary settings uses one adjacent disclosure control or a compact popover. It does not create another toolbar row.

### 9.3 Right workspace

Chat and review cards expose their own commands where the decision is made:

- Send;
- Stop;
- Accept;
- Reject;
- Revise;
- Accept and Save;
- Open Evidence.

These decision commands are not hidden in menus.

## 10. Keyboard Model

### 10.1 Principles

- Frequent navigation and markup actions must be keyboard accessible.
- Shortcuts must not conflict with text entry.
- Context Window shortcuts should match the Project Window where the action exists.
- Existing Okular conventions should be retained where they are familiar and do not conflict with REDBEAM.
- Exact bindings remain configurable.

### 10.2 Recommended default intents

The initial shortcut set should cover:

- open command palette;
- open project switcher;
- focus project Search;
- focus Chat composer;
- toggle left navigation;
- toggle right workspace;
- expand or collapse bottom workspace;
- open Context Window;
- next and previous page;
- go to page;
- zoom in, out, and fit;
- Select and Pan;
- repeat last markup tool;
- repeat last measurement tool;
- finish or cancel current drawing;
- show unscoped markups;
- Undo and Redo;
- Accept and Save the current ready artifact.

The implementation should validate exact keys against Okular, KDE, Windows, and text-editing conventions before they are locked.

### 10.3 Temporary tool behavior

Holding a navigation modifier may temporarily activate Pan while a drawing tool is selected. Releasing it returns to the prior tool.

Escape follows a predictable ladder:

1. cancel the current in-progress geometry;
2. clear the current selection;
3. close the active popover or overlay;
4. return focus to the document.

Escape never closes the project.

## 11. Naming and Copy Rules

Command labels use direct verb-object language:

- Open Context Window
- Edit Scope Specifications
- Review Unscoped Markups
- Freeze Layout
- Save As
- Show Evidence

Avoid:

- unexplained acronyms;
- implementation language;
- vague labels such as **Process**, **Execute**, or **Manage** when a specific verb exists;
- multiple names for the same action.

The same action keeps the same label in buttons, menus, the command palette, tooltips, and documentation.

## 12. Confirmation and Undo

### 12.1 Undo first

Use Undo for ordinary, local editing actions such as:

- moving a markup;
- changing a scope assignment;
- editing a specification field;
- deleting a markup;
- changing visible-scope combinations.

### 12.2 Confirmation required

Use explicit confirmation for:

- deleting a source file;
- deleting or replacing an accepted file on disk;
- stopping running work;
- closing all windows for a project with unresolved direct document edits;
- rebuilding or discarding project-managed data;
- destructive agent-proposed changes.

The confirmation names the exact object and consequence.

### 12.3 No confirmation fatigue

Do not confirm:

- navigation;
- hiding a panel;
- switching scopes;
- closing a popover;
- archiving a task or artifact when it is immediately recoverable;
- removing a project from Recents.

## 13. Discovery

### 13.1 Tooltips

Icon-only controls have tooltips containing:

- command name;
- current shortcut, when one exists;
- one short state explanation when needed.

### 13.2 First-use guidance

First-use guidance is limited to a few dismissible hints:

- project name opens the project switcher;
- the bottom strip contains markup, measuring, and scopes;
- Chat and outputs live on the right;
- the command palette finds less common actions.

Guidance does not become a permanent onboarding layer.

### 13.3 Recently used commands

The palette may show a short recent-command group before typing. It must not reorder visible menus unpredictably.

## 14. Focus and Accessibility

- Every command surface is keyboard operable.
- Focus order follows the visual layout.
- Opening a menu or palette moves focus into it.
- Closing it returns focus to the invoking control or prior document position.
- Selected, pressed, and active states are not communicated by color alone.
- Icon-only actions have accessible names.
- Destructive actions use text labels in confirmations.
- Screen readers receive the current project, document, page, scale state, active scope, and tool state.

## 15. Okular Capability Preservation

The redesign may remove legacy toolbar placement, but it must not accidentally remove important PDF-viewing capabilities inherited from Okular.

Before implementation, existing commands should be inventoried and assigned to:

- a visible REDBEAM control;
- the command palette;
- a compact menu;
- a context menu;
- intentionally unsupported functionality with a recorded reason.

This inventory includes at least:

- navigation;
- zoom and fit modes;
- rotation;
- selection and copying;
- print;
- presentation mode;
- document properties;
- bookmarks and table of contents;
- annotations;
- search;
- text and area selection;
- accessibility commands.

## 16. Acceptance Criteria

The command system is acceptable when:

- the default interface has no permanent classic menu bar or multi-row toolbar;
- a new user can discover all critical commands without knowing shortcuts;
- an experienced user can operate common takeoff work primarily from the keyboard;
- project content Search and command search are clearly distinct;
- Context Windows do not acquire full-project commands through their menu;
- unavailable commands explain what is required;
- destructive commands retain confirmation or Undo;
- command labels remain consistent across all surfaces;
- retained Okular capabilities have an intentional home.

## 17. Decisions Locked by This Specification

- REDBEAM uses a command palette as its universal command-finding surface.
- Critical actions remain visibly available at the point of work.
- The classic permanent menu bar is replaced by compact menus and the palette.
- Right-click menus supplement but do not exclusively own critical actions.
- Context Windows receive a deliberately reduced command set.
- Exact keyboard bindings remain configurable and require an Okular/KDE conflict review.
- Reduced chrome does not justify silently deleting useful Okular capabilities.

## 18. Next Specification

The next document defines the visual design language, layout tokens, interaction states, and reusable component library shared by every REDBEAM surface.
