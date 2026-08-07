# REDBEAM Estimates Model

Status: Adopted implementation direction  
Date: 2026-08-02

## Purpose

An Estimate is a project-owned bidding round. It may use any document in the project regardless of the document's folder. Scope definitions belong to an Estimate rather than directly to the Project.

## Ownership

```text
Project
  Estimates
    Estimate
      Scope instances
        Markups -> document and page
        Calculations
      Contributing files (derived)
```

- A new project begins with no Estimate and presents a direct Create Estimate prompt.
- Creating an Estimate starts an empty bidding round.
- Copying an Estimate creates independent copies of its active scope definitions.
- Editing, adding, or archiving a scope in the copy does not change the source Estimate.
- Markups and calculated quantities are not silently copied into a new bidding round.
- An Estimate's contributing-file set is derived from accepted, non-deleted markups assigned to its scopes.
- A document disappears from the Estimate view when it no longer contains an accepted markup for that Estimate. The source document remains in the Project catalog.

Existing project-level scopes are migrated into an initial Estimate automatically so upgraded projects do not lose scope ownership.

## Persistence and Export

Estimate data remains authoritative inside the project's `.redbeam` store before and after export. Export creates a derivative artifact; it does not remove or relocate the Estimate.

Planned Estimate exports are:

- Excel quantity workbook;
- PDF takeoff summary package;
- scope-specific evidence package containing relevant sections, reflected ceiling plans, plans, elevations, specification sections, schedules, and other referenced pages.

Each successful export must retain the Estimate identifier and an immutable snapshot of the scope, specification, markup, calibration, source, and quantity inputs used to create it.

## Right Workspace

The persistent right workspace has two destinations:

- **Chat**
- **Estimates**

The Estimates tab uses three in-sidebar levels:

1. a simple Estimate list, with a creation prompt when the list is empty;
2. an Estimate overview where **Pinned** contains markup-derived affected files and **Scopes** contains one colored-dot row per scope;
3. a scope overview with a Back action and the sections **Scope Specifications**, **Scope Quantities**, and **Markup List**.

The sidebar provides a concise readable overview. Full typed editing and takeoff tools remain in the bottom Scope Workbench.

Secondary project records are available through the hidden **Project Center**:

- Pending Changes;
- Outputs;
- History.

Review remains a functional approval boundary for agent-proposed mutations, but it is not a permanent right-sidebar tab.
