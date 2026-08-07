# REDBEAM Right Workspace Specification

Status: Draft for product review  
Date: 2026-08-02  
Parent documents:

- `docs/REDBEAM_OPERATING_MODEL_AND_UI.md`
- `docs/REDBEAM_PROJECT_WINDOW_SCREEN_SPEC.md`
- `docs/REDBEAM_CONTEXT_WINDOW_SCREEN_SPEC.md`
- `docs/REDBEAM_BOTTOM_SCOPE_WORKSPACE_SPEC.md`

## Purpose

This document defines the right-side workspace in the full REDBEAM Project Window.

The persistent right workspace contains:

- Chat
- Estimates

Chat retains project tasks, agent context, and inline approval cards. Estimate navigation and concise scope summaries live in Estimates. Pending Changes, Outputs, and History remain available through the hidden Project Center rather than consuming permanent tab space.

The Estimates destination may display scope specifications, latest quantities, and the markup list as a compact read-oriented overview. Full specification editing, calculation controls, and markup tools remain in the bottom scope workspace.

The Context Window does not have a right workspace.

## 1. Core Rules

1. Chat and Estimates are the only permanent right-side destinations.
2. Only one right-side mode is visible at a time.
3. A permanent task list does not consume panel width.
4. Tasks are project-wide, not owned by individual documents.
5. Every task automatically has project access.
6. Immediate agent context is visible and editable.
7. The agent may create drafts, but consequential project mutations require inline or Project Center approval.
8. The agent provider is selected in application Settings, not in a task.
9. Explicit background work continues when the user changes documents or projects.
10. Accepting an output asks where to save every time.

## 2. Right Workspace Anatomy

The right side consists of:

- A resizable content panel
- Two persistent tabs: Chat and Estimates
- A compact Project Center affordance

Dimensions:

- Default content width: 380 px
- Minimum content width: 320 px
- Maximum content width: 560 px

```text
+--------------------------------------+
| CHAT | ESTIMATES                 ••• |
+--------------------------------------+
|                                      |
| Current destination                  |
|                                      |
+--------------------------------------+
```

The `•••` affordance opens Project Center as temporary UI containing Pending Changes, Outputs, and History.

The panel reduces available canvas width. It does not overlay the drawing during normal use.

## 3. Persistent Destinations and Project Center

The persistent tabs contain:

- Chat
- Estimates

Project Center contains:

- Pending Changes
- Outputs
- History

### Status

The right workspace may show:

- Chat: user action required
- Estimates: Estimate warnings or changed-since-export state
- Project Center: pending approval, running work, or error

Badges are reserved for actionable or currently running states. Routine completed work does not create persistent badge noise.

The rail uses icon, accessible label, tooltip, and state treatment. Meaning never depends on color alone.

### Mode Persistence

The Project Window remembers:

- Last active right-side mode
- Panel visibility
- Panel width

Changing projects restores that project's last right-workspace destination while using the user's preferred width.

Later sections in this document still define the underlying Chat, review, artifact, and activity behaviors. References to a permanent Artifact, Review, or Activity mode are implemented through inline cards or Project Center instead.

### Estimates Navigation

Estimates uses one sidebar-sized navigation stack:

```text
Estimate list
  -> Estimate overview
       Pinned: affected files
       Scopes: colored-dot scope rows
         -> Scope overview
              Scope Specifications
              Scope Quantities
              Markup List
```

- An empty Estimate list presents a Create Estimate prompt.
- Opening an Estimate changes the project active Estimate.
- **Pinned** is derived from files containing accepted markups for the Estimate; it is not a manually maintained file list.
- Opening a scope stays in the right sidebar.
- The scope-level Back action returns to its Estimate; the Estimate-level Back action returns to the Estimate list.

## 4. Chat Mode

Chat is divided into four vertical regions:

1. Task header
2. Conversation
3. Context and pending action area
4. Composer

```text
+--------------------------------------+
| Task title v          Running / menu |
+--------------------------------------+
|                                      |
| Conversation                         |
|                                      |
| [Agent review or action card]        |
|                                      |
+--------------------------------------+
| Context: [A101 p24] [CLG-09] [Area]  |
| Message...                        -> |
+--------------------------------------+
```

## 5. Task Header

The Task header contains:

- Current task title
- Task-drawer affordance
- Running/background status when applicable
- Compact task menu

The selected provider, Claude or Codex, does not appear as a routine header control. Provider selection belongs to application Settings.

### Task Menu

The compact task menu contains:

- Rename
- Pin or unpin
- Archive
- Task-scoped autonomy
- View task details

Destructive or broad autonomy changes require clear confirmation.

### Provider Change

When the user changes the app-wide provider, existing task history remains visible.

The conversation receives a small system event:

```text
Agent provider changed to Codex.
```

There is no task-level provider override, comparison, or handoff.

## 6. Task Drawer

Selecting the task title opens a temporary drawer over the Chat panel.

The drawer:

- Uses the right panel's existing width
- Does not resize the canvas
- Closes after a task is selected
- Is not permanently visible

### Drawer Structure

```text
+--------------------------------------+
| Search tasks                    + New|
+--------------------------------------+
| RUNNING                              |
| - Review reflected ceiling plans    |
|                                      |
| PINNED                               |
| - CLG-09 scope takeoff               |
|                                      |
| RECENT                               |
| - Find panel specifications          |
| - Agreement exclusions               |
|                                      |
| Archived tasks...                    |
+--------------------------------------+
```

Each task row may show:

- Title
- Last activity
- Running, queued, review, error, or completed status
- Quiet pinned state

The task row does not show provider identity.

### Task Search

Task search covers:

- Titles
- Conversation text
- Referenced documents
- Referenced scopes

Archived tasks appear through search or the Archived section. Archiving does not delete history or project work.

### New Task

New Task:

- Creates a project-wide conversation
- Generates an editable title after the first exchange
- Inherits the current focused-window context as automatic context
- Starts with no permanently pinned context unless the user explicitly pins it

The current focused window may be the Project Window or its Context Window.

## 7. Conversation

### Message Presentation

Messages use restrained surfaces and readable spacing.

The conversation distinguishes:

- User messages
- Agent messages
- Small system events
- Review and approval cards
- Errors requiring action

Routine tool activity is summarized. File reads, searches, indexing, and calculation steps do not become a long stream of technical logs.

Detailed execution information remains available on demand for troubleshooting.

### Source References

When an answer relies on project material, references are interactive:

- Document
- Page
- Region
- Scope
- Markup

Selecting a reference:

- Opens the source document if necessary
- Navigates to the page
- Emphasizes the source
- Updates immediate context

The user may choose **Show in Context Window** from the reference menu.

### Agent Streaming

While the agent responds:

- Text may stream normally.
- One compact progress row summarizes the current operation.
- Stop remains available.
- The user may continue navigating documents.

Long work may be moved into explicit background execution. Background work no longer occupies the active response stream but remains connected to the task.

## 8. Immediate and Pinned Context

Every task implicitly has access to the project folder.

The visible context area explains the immediate working context without presenting the whole project as a chip.

### Automatic Context

Automatic context may include:

- Current document
- Current page
- Active scope
- Selected markup
- Selected region

It follows the most recently focused project window.

If the Context Window is focused, its current document, page, scope, and selection become the automatic context shown in the Project Window Chat composer.

Automatic context updates as the user navigates.

### Pinned Context

Pinned context remains until removed.

It may include:

- Document
- Page
- Region
- Scope
- Markup
- Project file

Pinned chips are visually distinct from automatic current-view chips.

### Context Chip Behavior

Each chip supports:

- Inspect
- Pin or unpin when applicable
- Remove from the next message

Removing an automatic chip suppresses it for the next message without removing the task's project access.

### Adding Context

Typing `@` searches:

- Working Documents
- All Project Files
- Pages and saved locations
- Scopes
- Markups

Dragging or pasting an outside file triggers the project-boundary choice:

- Copy into project
- Link read-only
- Cancel

## 9. Composer

The composer supports:

- Multiline text
- `@` context insertion
- Send
- Stop
- Compact task actions

Recommended keyboard behavior:

- Enter sends
- Shift+Enter inserts a line break
- Escape exits context search or closes a temporary menu

The composer expands vertically to a practical limit, then scrolls internally.

### Running State

While an ordinary response is running:

- Send becomes Stop.
- The user may continue editing a follow-up draft.
- Sending a follow-up queues it behind the current turn unless the user explicitly interrupts.

### Authentication State

When provider authentication is required:

- Existing conversation remains readable.
- The composer becomes a concise sign-in state.
- Sign-in opens the provider's supported application-level authentication flow.
- No credential is stored in the project.

## 10. Task-Scoped Autonomy

Task-scoped autonomy is available through the task menu, not as a permanent composer control.

Default authority:

- Read and index project files
- Search and analyze
- Create draft markups
- Create draft reports and takeoffs

Task-scoped higher autonomy may allow a bounded workflow to continue without repeated approval for reversible draft operations.

It never allows:

- Silent destructive changes to accepted work
- Access outside the project boundary without the external-file choice
- Silent acceptance of markups
- Silent export of accepted artifacts

The task header shows a quiet autonomy indicator only while a non-default task permission is active.

## 11. Agent Action and Review Cards

Cards appear only when a decision, approval, or focused review is needed.

### Common Card Anatomy

Each review card contains:

- Proposed action
- Scope
- Source documents and pages
- Number and kinds of records affected
- Draft or accepted status
- Material warning
- Preview or Show Source
- Accept
- Reject
- Revise

The card uses plain language. Technical payloads remain in details.

### Draft Markup Card

Summarizes:

- Number of draft markups
- Scope
- Documents and pages
- Proposed quantities
- Any scale or specification warnings

Selecting the card:

- Opens the first relevant source
- Highlights the draft set
- Expands Pending Review in the bottom markup list

Chat and bottom review stay synchronized.

### Specification Change Card

Shows:

- Field
- Current value
- Proposed value
- Reason or source

Accepting changes the scope's current specifications for new work. It does not silently recalculate existing accepted quantities.

Recalculation remains a separate explicit action.

### Accepted-Work Change Card

When accepted markups or quantities would change, the card must show:

- Exact number of accepted records
- Before and after summary
- Scope and document range
- Confirmation requirement

Accept is not enabled until the impact summary is available.

### File-Write Card

For a normal project working file, the card shows:

- Proposed project-relative path
- Create or replace
- Short contents summary

Replacing an existing user file requires confirmation.

Generated outputs follow the Artifact flow instead of this generic file-write card.

## 12. Review Synchronization

Review state is shared across:

- Chat review card
- Bottom Pending Review group
- Canvas draft styling
- Activity

Accepting or rejecting in one place updates the others immediately.

Batch acceptance is limited to an identified:

- Document
- Scope
- Page range
- Explicit selection

There is no ambiguous project-wide **Accept All** action.

## 13. Artifacts Mode

Artifacts contains generated outputs rather than ordinary working files.

Initial artifact types:

- Marked-up PDF
- Scope takeoff report
- Scope evidence report

Excel-oriented outputs are future capabilities.

### Artifact List

Artifacts group by:

1. Ready for Review
2. Draft
3. Exported

Each row shows:

- Name
- Type
- Related task
- Scope or project range
- Created time
- Status

There is no user-managed version-control interface.

### Artifact Detail

Selecting an artifact shows:

- Preview
- Contents summary
- Sources
- Included scopes and documents
- Warnings
- Accept and Save
- Reject
- Regenerate or Revise

Preview may open:

- In a temporary central preview tab
- In the Context Window

Temporary preview does not automatically add the artifact to Working Documents.

## 14. Artifact Lifecycle

### Draft

The agent creates the draft inside project-owned `.redbeam` storage.

Drafts are internal and may be regenerated without asking for an external destination.

### Ready for Review

An artifact becomes Ready for Review when:

- Generation is complete
- Required source checks are complete
- Known warnings are attached

The user may preview it without exporting it.

### Accept and Save

Accepting an artifact always starts Save As.

Sequence:

1. User selects **Accept and Save**.
2. REDBEAM opens the operating-system Save As dialog.
3. REDBEAM may suggest a filename and location.
4. The user chooses the final destination.
5. Saving completes successfully.
6. The artifact becomes Exported and records the selected path.

If the user cancels Save As:

- The artifact remains Ready for Review.
- It is not treated as accepted or exported.
- No external file is created.

If saving fails:

- The artifact remains Ready for Review.
- The error and recovery action remain visible.

If the chosen destination exists:

- The operating-system overwrite confirmation is shown.
- REDBEAM never overwrites silently.

Every later accepted export asks where to save again, even if the artifact was previously exported.

### Reject

Rejecting an artifact:

- Removes it from Ready for Review
- Retains the originating task history
- Does not delete an already exported external file

### Revise

Revise returns the artifact and requested change to its originating task. The existing draft remains available until replaced or rejected.

## 15. Artifact Naming Suggestions

REDBEAM may suggest names using:

- Project name
- Scope name
- Output type
- Current date

Example:

```text
Project-Name_CLG-09_Takeoff_2026-07-30.pdf
```

The suggestion is editable and never determines the final save location automatically.

## 16. Activity Mode

Activity is the operational status view for the project.

It contains:

- Running
- Queued
- Pending Review
- Completed
- Error
- Blocked

It is not a second task list and does not duplicate complete conversations.

### Activity Row

Each row may show:

- Operation
- Originating task
- Scope or document
- Current state
- Start or completion time
- Concise progress

Selecting a row opens the related task, artifact, document, or review.

### Running

Running rows show:

- Current plain-language step
- Progress when measurable
- Stop or Cancel when safely supported

The user may switch projects or close the panel while work continues.

### Queued

Queued rows show:

- Operation
- Position only when meaningful
- Reason for waiting when blocked by another operation

The initial interface does not require drag-to-reorder.

### Pending Review

Pending Review rows connect to:

- Draft markup card
- Specification change
- Accepted-work change
- Artifact Ready for Review

Selecting the row opens the appropriate review surface.

### Completed

Completed activity is compact and time-ordered.

Routine successful operations may age out of the default view while remaining available through task history.

### Error

An error row shows:

- What failed
- What work, if any, was preserved
- Retry or corrective action
- Optional technical details

Errors are never represented only by a red icon.

### Blocked

Blocked means progress requires:

- User input
- Authentication
- A missing file
- Scale or specification correction
- External-state change

The row names the required next action.

## 17. Background Work

Background execution begins only from an explicit task operation or user-approved workflow.

When moved to background:

- The task remains identifiable.
- Activity owns detailed status.
- Chat shows a compact background card.
- The user may work in another document or project.
- Completion creates a quiet notification and updates the task.

Background status is project-scoped. The application-level project switcher may show that another project has running work without exposing details.

Closing a Project Window does not silently cancel approved background work. Exiting the application with running work requires a clear choice appropriate to whether work can continue.

## 18. Project Memory and Skill Suggestions

Project memory is not shown as a permanent Chat mode.

When useful, the agent may present:

- A remembered project fact
- The source supporting it
- An option to correct or forget it

A proposed company skill appears as a review card explaining:

- What method was learned
- Which project examples support it
- What information would be generalized
- What confidential information would be excluded

Promotion requires explicit approval.

## 19. Empty and Recovery States

### No Tasks

Chat shows:

- New Task
- Short examples based on project work

It does not show a generic marketing screen.

### Empty Task

The composer is ready and immediate context is visible.

Suggested actions may include:

- Find specifications for the active scope
- Summarize this page
- Review selected area

Suggestions remain secondary.

### No Artifacts

Artifacts explains that generated reports and marked-up PDFs will appear here.

It may offer **Create artifact from current task** when a task has suitable work.

### No Activity

Activity shows a quiet empty state:

```text
No work is running.
```

### Authentication Required

Chat provides sign-in. Artifacts remain viewable. Existing project documents and manual markup remain fully functional.

### Offline or Provider Unavailable

The task remains readable. Unsent text remains in the composer. Manual project work continues.

### External File Request

The review surface offers only:

- Copy into project
- Link read-only
- Cancel

It never implies that an outside location is already authorized for agent writing.

## 20. Compact-Width Behavior

At narrow Project Window widths:

- The right content panel remains at least 320 px.
- Opening the right panel may collapse the left panel to preserve the canvas.
- The rail remains visible.
- Review-card details collapse before primary actions.
- Context chips wrap to no more than two visible lines, with overflow available.
- Artifact and Activity metadata becomes secondary detail.

The right panel does not convert into a bottom sheet on desktop.

## 21. Keyboard and Accessibility

Required keyboard behavior:

- Focus Chat composer
- Open task drawer
- Create task
- Switch Chat, Artifacts, and Activity
- Add context
- Send
- Stop
- Accept, Reject, or Revise focused review
- Collapse right panel

Accessibility:

- All rail icons have labels and tooltips.
- Review cards announce affected record counts.
- Destructive confirmations identify affected accepted work.
- Context chips are keyboard removable.
- Running status is not communicated through animation alone.
- Source references describe document and page.
- Save As remains an operating-system-accessible dialog.

## 22. Visual Language

The right workspace follows the ChatGPT/Codex-inspired application language:

- Neutral surfaces
- Minimal card use
- Strong spacing hierarchy
- Limited permanent buttons
- Short readable status
- No decorative provider branding in tasks
- Scope colors only where scope identity matters

Cards are reserved for:

- Review
- Approval
- Artifact summary
- Error recovery

Routine messages and status do not each receive heavy card chrome.

## 23. Relationship to Other Components

### Left Navigation

Source selection may navigate the left panel, but tasks and artifacts never move there.

### Document Canvas

Source references and review cards focus relevant geometry without adding persistent canvas chrome.

### Bottom Scope Workspace

Chat review and bottom review remain synchronized.

Scope specifications and quantities remain editable at the bottom, not duplicated in Chat.

### Context Window

The Context Window supplies focused current-view context and markup-level review but has no right workspace.

## 24. Acceptance Criteria

The right workspace is successful when:

- Tasks, chat, artifacts, and activity are clearly right-side concepts.
- Only one mode consumes panel width at a time.
- The task list is accessible without remaining permanently visible.
- The current task and running state are immediately understandable.
- The user can see exactly what context the agent is using.
- Context may come from either Project or Context Window.
- Provider selection cannot vary by task.
- Agent draft review is synchronized with the canvas and bottom markup list.
- Accepted-work changes always show their impact.
- Background work remains visible without monopolizing Chat.
- Artifact acceptance asks where to save every time.
- Canceling or failing Save As does not falsely mark an artifact accepted.
- No accepted artifact is silently overwritten.
- Manual document and scope work remains usable during authentication or provider failure.

## 25. Follow-on Specification

After this right-workspace specification is accepted, the next document should define project entry and switching:

- Startup screen
- Recent projects
- Open Project Folder
- Project switcher
- Existing-window focus behavior
- Multiple Project Windows
- Running-project status
