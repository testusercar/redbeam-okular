# REDBEAM Project Entry and Switching Specification

Status: Draft for product review  
Applies to: Okular/KDE/Qt prototype direction  
Companion documents:

- `REDBEAM_OPERATING_MODEL_AND_UI.md`
- `REDBEAM_PROJECT_WINDOW_SCREEN_SPEC.md`
- `REDBEAM_CONTEXT_WINDOW_SCREEN_SPEC.md`

## 1. Purpose

This specification defines how a user opens, creates, switches, restores, and closes REDBEAM projects.

The model is deliberately simple:

- a project is an ordinary folder on the user's computer;
- each open project has one full Project Window;
- the first release allows one reduced-chrome Context Window per project, while the architecture may support more later;
- projects are not represented as tabs inside one application window;
- selecting an already-open project brings its existing Project Window forward;
- indexing and agent work may continue while the user works in another project.

The interface should make multiple active projects feel natural without turning the application into a window-management system.

## 2. Project Identity

### 2.1 The folder is the project

Opening a folder as a project does not convert it into a proprietary package. REDBEAM treats the selected folder as the project root and creates or uses a hidden `.redbeam` folder for application-managed data.

If the root is OneDrive, SharePoint, a reparse point, or another cloud-synced location, REDBEAM uses a local active database and a closed portable snapshot in `.redbeam`. The live database never uses WAL inside the sync root. This integrity measure is invisible in normal project navigation and does not change the selected-folder boundary.

The selected folder contains:

- source documents;
- working files;
- accepted reports and exports, where the user chooses to save them;
- the hidden REDBEAM project data needed to restore scopes, markups, tasks, evidence links, and application state.

Moving the whole folder should move the project with it.

### 2.2 Display name

The folder name is the default project name. A user may set a friendlier display name without renaming the Windows folder.

Where space permits, REDBEAM shows both:

- the project display name;
- the shortened folder path.

This prevents two similarly named projects from becoming ambiguous.

### 2.3 Duplicate-path prevention

REDBEAM recognizes equivalent paths as the same project even when they differ only by letter case, drive mapping, or another Windows path alias that resolves to the same location.

Opening the same project again must focus its existing Project Window instead of creating a duplicate full window.

## 3. Startup Home

### 3.1 Role

Startup Home is a lightweight entry surface, not a permanent management dashboard.

It appears when:

- REDBEAM starts with no project restored;
- all project windows are closed while the application remains open;
- the user explicitly chooses **Project Home**.

It contains:

1. **Open Project Folder**
2. **Create Project in Folder**
3. **Restore Previous Session**, when a recoverable session exists
4. a searchable list of pinned, open, running, and recent projects

No drawing tools, scope controls, Chat, or project artifacts appear on Startup Home.

### 3.2 Opening from Home

If Home is the only REDBEAM window, choosing a project transforms that window into the project's Project Window.

If another project is already open, choosing a project opens or focuses that project's own Project Window.

This avoids leaving behind unnecessary Home windows.

### 3.3 Project list

Each row may show:

- project name;
- shortened folder path;
- last opened time;
- pinned state;
- **Open** or **Running** state;
- a quiet background-work indicator;
- **Folder missing** when the path cannot be found.

The list order is:

1. pinned projects;
2. currently open or running projects;
3. recently opened projects.

The row remains compact. It should not show document thumbnails, task details, or scope details.

### 3.4 Recent-project actions

A recent-project row supports:

- Open or Focus;
- Pin or Unpin;
- Show Folder;
- Remove from Recents.

**Remove from Recents** only removes the shortcut. It never deletes the folder or any REDBEAM data.

## 4. Opening and Creating Projects

### 4.1 Open Project Folder

The folder picker explains that REDBEAM will be able to work only within the selected folder.

After selection:

1. the Project Window opens immediately;
2. REDBEAM detects local-folder or cloud-safe storage mode;
3. the document tree begins populating;
4. indexing starts in the background;
5. the project becomes usable before indexing finishes.

The user should never wait at a blocking import screen for a normal project.

### 4.2 Create Project in Folder

This action creates or selects an ordinary folder, gives it a project display name, and initializes the hidden REDBEAM data.

It does not impose a mandatory folder template. Optional templates can be introduced later without changing the project model.

### 4.3 Existing REDBEAM project

If the chosen folder already contains `.redbeam`, REDBEAM restores its project state.

For a cloud-safe project, restoration chooses the newest valid local active store or portable snapshot and reports any external snapshot conflict rather than merging silently.

If the folder contains documents but no `.redbeam`, REDBEAM initializes it as a new project without moving or modifying the user's existing documents.

### 4.4 Empty projects

An empty project opens normally and shows a restrained empty state:

> Add or copy project documents into this folder to begin.

Available actions:

- Show Project Folder;
- Add Existing Files;
- Create a Task.

The application continues watching the folder so files added through Windows Explorer appear automatically.

## 5. Opening Individual Files

REDBEAM is project-based and should not develop a competing loose-document mode.

When a user opens a PDF or other supported file that is outside the current project, REDBEAM offers:

1. **Open Its Folder as a Project**
2. **Copy into Current Project**
3. **Link Read-Only to Current Project**
4. **Cancel**

### 5.1 Open its folder as a project

This is the recommended default. It preserves the ordinary-folder model and opens or focuses a Project Window for that folder.

### 5.2 Copy into current project

The user selects a destination inside the current project. REDBEAM copies the file and opens the project copy.

### 5.3 Link read-only

This is an exception for reference material that should remain outside the project.

A linked file:

- is visibly marked **External reference**;
- can be viewed and searched;
- cannot receive project-managed markup in place;
- must be copied into the project before REDBEAM writes a marked-up version or other adjacent project data.

The agent may read the linked file only after the user explicitly links it. The project folder remains the default write boundary.

## 6. Project Switcher

### 6.1 Entry point

The project name at the upper-left of a Project Window opens the Project Switcher.

The switcher is a compact overlay, approximately 400 pixels wide, anchored to the project name. It is not a full-screen project manager.

It contains:

- a search field;
- currently open and running projects;
- pinned projects;
- recent projects;
- **Open Project Folder**;
- **Project Home**.

### 6.2 Switching behavior

Selecting an already-open project focuses its existing Project Window.

Selecting a recent project that is not open creates its Project Window and starts background indexing.

The current project is clearly marked and is not selectable as a duplicate.

### 6.3 Window model

The governing rules are:

- one full Project Window per project;
- no project tabs;
- no duplicate full windows for the same project;
- each Project Window can be positioned on any monitor;
- Context Windows belong to their parent project and are not separate projects.

The operating system's normal taskbar, window switching, and monitor placement remain available. REDBEAM supplements them with a reliable in-app project switcher.

### 6.4 Window count

An open-project row may show a quiet indicator such as **2 windows** when the project has a Project Window plus a Context Window.

The indicator is informational. Clicking the project still focuses the main Project Window; a secondary menu can list its Context Windows if more than one exists.

## 7. Context Windows and Project Entry

A Context Window is opened from within a project by commands such as:

- **Open Context Window**
- **Show in Context Window**
- **Move View to Context Window**

It inherits:

- the same project folder;
- the same documents;
- the same scope records;
- the same tasks and artifacts;
- the same agent boundary.

It maintains its own:

- open document;
- page and zoom;
- visible scopes;
- optional active-scope link state;
- geometry and monitor position.

A Context Window never appears in Recents as a separate project.

## 8. Session Restoration

### 8.1 Normal restoration

The recommended default setting is **Reopen previous projects**.

On a normal launch, REDBEAM restores:

- each open Project Window;
- each open Context Window;
- window position, size, and monitor where available;
- open documents;
- page, zoom, rotation, and split-view state;
- left, right, and bottom workspace expansion states;
- active and visible scopes;
- unfinished tasks and background-work state.

Restoration occurs progressively. Windows become usable while documents and indexes finish loading.

### 8.2 Unclean shutdown

After a crash, forced restart, or incomplete shutdown, REDBEAM shows:

> REDBEAM did not close normally. Restore the previous session?

Actions:

- **Restore Session**
- **Open Project Home**

The application should not automatically reopen every window after an unclean shutdown without giving the user a choice.

### 8.3 Missing monitors

If a previous monitor is unavailable, REDBEAM moves the window to a visible area on the primary display while retaining sensible dimensions.

No restored window may remain off-screen.

### 8.4 Missing documents

If a previously open document has moved or been deleted, the window restores the rest of the project and shows a non-blocking missing-document notice with:

- Locate File;
- Remove from Project View;
- Dismiss.

## 9. Closing Windows and Projects

### 9.1 Closing a Context Window

Closing a Context Window:

- closes only that window;
- does not close the project;
- does not stop tasks;
- preserves its layout for optional restoration.

### 9.2 Closing the Project Window

If a Context Window remains open, closing the full Project Window does not close the project. The Context Window remains usable and offers **Open Full Project Window** in its compact menu.

If no other project window remains, closing the Project Window evaluates running work before the project is released.

### 9.3 Close Project

**Close Project** is distinct from closing a window. It closes the full Project Window and all Context Windows belonging to that project.

Before closing, REDBEAM checks:

- running tasks;
- draft reviews awaiting a decision;
- unsaved direct document changes;
- active exports or file writes.

Ready artifacts that have not yet been saved are project data and remain available when the project is reopened.

### 9.4 Running work

When the last window for a project closes while work is running, REDBEAM asks:

> Work is still running in this project.

Actions:

1. **Keep Running in Background**
2. **Stop Tasks and Close**
3. **Cancel**

**Keep Running in Background** leaves the project in the switcher and Home with a **Running** indicator. Completion produces a normal notification and the results remain in the project's right workspace.

**Stop Tasks and Close** requests a safe task stop. If a task is in the middle of an indivisible file operation, REDBEAM waits for that operation to finish or clearly explains why the project cannot close yet.

REDBEAM never silently cancels agent work because a window was closed.

### 9.5 Closing the application

If the user exits REDBEAM while work is running, the application asks whether to:

- keep REDBEAM running in the background;
- stop tasks and exit;
- cancel the exit.

This behavior may later be governed by a user setting, but the initial implementation must always ask.

## 10. Missing or Moved Project Folders

If a recent or restored project folder cannot be found, its row shows **Folder missing**.

Available actions:

- **Locate Project Folder**
- **Remove from Recents**
- **Cancel**

When the user locates the folder, REDBEAM verifies the existing `.redbeam` data and reconnects the recent-project entry.

If the whole project folder was moved, its scopes, tasks, markups, and application state travel with it.

REDBEAM must not create a new empty project at the old path automatically.

## 11. Indexing and Background Status

### 11.1 Non-blocking indexing

Opening a project starts or resumes:

- folder discovery;
- cloud-availability discovery without deliberately downloading all online-only files;
- PDF text and page indexing;
- bookmark and table-of-contents discovery;
- evidence-link validation;
- document-change detection.

The project remains navigable while this occurs.

### 11.2 Status language

Status is expressed in plain language:

- Discovering documents
- Indexing 14 of 38 documents
- Ready
- 2 documents changed
- Attention needed

Technical logs remain in diagnostic views and do not occupy the normal project chrome.

### 11.3 Partial capability

While indexing is incomplete:

- already discovered documents can be opened;
- locally available files remain usable while online-only files show their availability state;
- markups and measurements remain available;
- project-wide search clearly says results may be incomplete;
- the agent identifies which requested sources are not yet ready.

## 12. Keyboard and Accessibility

The project switcher and Home must be completely keyboard operable.

Required behavior:

- typing in the switcher searches immediately;
- arrow keys move through results;
- Enter opens or focuses;
- Escape closes the overlay;
- every project status has a text label, not color alone;
- focus returns to the invoking project-name control when the switcher closes;
- missing-folder and running-work prompts use explicit verbs.

Exact shortcut assignments are defined in the commands specification.

## 13. Error and Recovery Principles

- Opening a project should fail safely without changing its files.
- A corrupt `.redbeam` item should not prevent unaffected source documents from opening.
- Recovery choices should preserve original files.
- No action called **Remove**, **Forget**, or **Close** may imply deletion of the user's project folder.
- Deletion of files is always a separate, explicit action with the exact target shown.
- Background-work failure remains attached to the originating project and task.

## 14. Acceptance Criteria

The project-entry model is acceptable when:

- a user can open three projects and switch among their distinct windows without project tabs;
- opening an already-open project focuses its existing full window;
- a project can have a secondary Context Window on another monitor;
- closing the Project Window does not unexpectedly close a surviving Context Window;
- running work is never silently cancelled by closing a window;
- the previous multi-project session can be restored;
- missing folders and documents have recoverable, non-destructive paths;
- an ordinary folder can be moved and reconnected without losing REDBEAM project state;
- a cloud-synced project does not run a live SQLite WAL database in the sync root or bulk-download files without a clear user action;
- initial indexing does not block document viewing;
- no loose-file mode weakens the project-folder boundary.

## 15. Decisions Locked by This Specification

- Project switching uses separate full Project Windows, not project tabs.
- Each normalized project root has at most one full Project Window.
- Startup Home is a lightweight entry surface.
- Context Windows belong to one project and do not appear as separate recent projects.
- Session restoration is progressive and multi-window.
- Closing a window and closing a project are different actions.
- REDBEAM asks what to do with running work when the last project window closes.
- External files must be opened as projects, copied in, or explicitly linked read-only.

## 16. Next Specification

The next document defines command discovery, the command palette, compact menus, contextual menus, and keyboard behavior in the reduced-chrome interface.
