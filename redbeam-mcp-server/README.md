# Redbeam Local MCP Server

Local no-dependency MCP server for AI operation of the Redbeam/Okular fork.

## Architecture

```text
MCP client/stdin
  -> redbeam-mcp-server/index.js
  -> Qt local named pipe from `%TEMP%/redbeam-okular-bridge.json`
  -> RedbeamAutomationBridge inside okularpart
  -> Okular Document/PageView/Annotation APIs
```

## Requirements

1. Run the patched Redbeam Okular build.
2. Install Node.js 20 or newer.
3. The app writes bridge discovery to:
   - `%TEMP%/redbeam-okular-bridge.json`
4. Start this MCP server from its own folder with:

```powershell
node .\index.js
```

OCR and native-PDF geometry tools additionally use Python. Their optional
packages are listed in `requirements-optional.txt`; the rest of the MCP server
works without them.

## Smoke test

With Okular running:

```powershell
node .\smoke.js
```

Expected: a JSON summary containing negotiated bridge capabilities, the active project/document/window identities, current page, scope count, and validated calculation status for each legacy focused-document scope.

The smoke test is read-only. It also lists scopes and calls `get_scope_calculation` for each one, validating the same completeness/page-blocker contract used by the desktop totals UI. If the document has no scopes, it verifies the method safely through its structured `scope_not_found` response.

For a read-only end-to-end check of the MCP stdio transport, live bridge,
project targeting, project summary/list queries, and target-mismatch rejection,
open a project in REDBEAM and run:

```powershell
npm run smoke:v2
```

This check does not create a proposal or change project data.

To exercise the review boundary in a disposable test project, run
`npm run smoke:v2:proposal`. It creates one unaccepted estimate proposal,
verifies its Review record, verifies an idempotent replay, and verifies that
conflicting reuse of the same idempotency key is rejected. It never accepts the
proposal or creates the estimate.

For an isolated disposable-document mutation test, open a copied multipage PDF in Redbeam and run:

```powershell
node live-e2e.js "C:\path\to\disposable-copy.pdf"
```

This creates a temporary Panels scope, calibrates and marks pages 1 and 2, applies a Scope Default Orientation, asserts a complete `2/2` shared calculation with quantities, and deletes the temporary scope and calibration annotations before exiting. Never point it at a production document.

## MCP v2 project tools

MCP v2 shares the same project query service, command validation, immutable calculation records, review queue, and activity log as native REDBEAM Chat. Read operations execute immediately. Every MCP mutation creates a proposed change set; it cannot directly alter accepted project state. Accept, Reject, Revise, and final artifact Save As/export remain user actions inside REDBEAM.

Use `redbeam_get_capabilities` to negotiate the current bridge. Generic forward-compatible entry points remain available as `redbeam_execute_query` and `redbeam_propose_command`, but the typed tools below provide precise schemas and should be preferred.

Authoritative project queries:

- `redbeam_get_project_summary`
- `redbeam_list_estimates` / `redbeam_get_estimate`
- `redbeam_list_project_documents` / `redbeam_get_document_navigation` / `redbeam_search_project`
- `redbeam_list_project_scopes` / `redbeam_get_scope_workspace`
- `redbeam_get_page_markups` / `redbeam_get_calculation_result`
- `redbeam_list_tasks` / `redbeam_get_task`
- `redbeam_list_reviews` / `redbeam_list_artifacts`
- `redbeam_list_legacy_imports` / `redbeam_list_activity` / `redbeam_get_job_status`

Review-first proposals:

- `redbeam_propose_create_estimate` / `redbeam_propose_copy_estimate`
- `redbeam_propose_create_scope` / `redbeam_propose_update_scope_specifications` / `redbeam_propose_archive_scope`
- `redbeam_propose_set_page_calibration`
- `redbeam_propose_create_markup` / `redbeam_propose_update_markup` / `redbeam_propose_assign_markup`
- `redbeam_propose_delete_markup` / `redbeam_propose_restore_markup`
- `redbeam_propose_run_scope_calculation` / `redbeam_propose_freeze_layout`
- `redbeam_propose_create_task` / `redbeam_propose_submit_task_message`
- `redbeam_propose_change_set` for one atomic multi-command proposal
- `redbeam_propose_generate_artifact` for project-managed draft metadata only

Every typed project tool accepts an optional `projectId`. Generic bridge calls
also accept focused `documentId` and `windowId` targets where relevant.
Supplying a stale or mismatched target is rejected with a stable error instead
of operating on newly focused context. Proposal tools accept an optional
`idempotencyKey`; replaying the same request is safe, while reusing the key for
different input is rejected.

## Focused-document compatibility tools

The v1 tools remain available for existing clients during the compatibility release. Scope, scale, and annotation mutations in this section operate directly on the focused legacy document model; new project-aware clients should use the v2 query/proposal tools above.

Navigation / inspection:

- `redbeam_get_state`
- `redbeam_screenshot_viewport`
- `redbeam_search_text`
- `redbeam_go_to_page`
- `redbeam_center_on_rect`
- `redbeam_get_scale`
- `redbeam_list_scopes`
- `redbeam_get_scope_calculation`
- `redbeam_create_scope`
- `redbeam_update_scope`
- `redbeam_delete_scope`
- `redbeam_render_page_region`

Legacy scope CRUD:

- `redbeam_create_scope` - directly creates a focused-document scope from product defaults plus optional parameter/color overrides. Dimensional specifications (Panel W/L, Plank W, profile size, cassette width) are deliberately blank in those defaults, because a guessed product size would produce confident but wrong quantities. The response reports `readyToCalculate`, and when that is false, the `requiredSpecifications` still to be supplied via `redbeam_update_scope`.
- `redbeam_update_scope` - directly updates focused-document label/type/color/parameters by exact `scopeId`. Parameter keys that neither the scope's product type defines nor the scope already carries are still stored, but are named back in `unrecognizedParameters` so that sending, say, `panelWidth` to a Planks scope no longer looks like a successful edit. The response also reports `readyToCalculate` / `requiredSpecifications`.
- `redbeam_delete_scope` - requires `confirm: true`; if matching annotations exist, it also requires an explicit `deleteManagedAnnotations: true` or `preserveManagedAnnotations: true` decision.
- `redbeam_get_scope_calculation` - returns the same all-page completeness and per-page blocker result used by the desktop totals UI.

Native PDF geometry (preview/compare-first; these do **not** create annotations):

- `redbeam_extract_page_geometry` - extracts PDF text boxes and vector line/rect-edge/curve segments with normalized coordinates and rect/polygon filtering.
- `redbeam_analyze_region_patterns` - clusters native linework by orientation/spacing and compares observed spacing/lengths to current scope dimensions when scale/scope data is available.
- `redbeam_trace_finish_region` - returns preview-only candidate polygons inferred from native linework.
- `redbeam_compare_markup_to_pdf_geometry` - compares an existing/user markup polygon against native vector geometry inside the region.

Markup / measurement creation:

- `redbeam_set_scale`
- `redbeam_create_area`
- `redbeam_create_cutout`
- `redbeam_create_pattern_direction`
- `redbeam_create_direction_zone`
- `redbeam_create_polyline_measurement`
- `redbeam_create_dimension`
- `redbeam_list_annotations`
- `redbeam_delete_annotation` - requires `confirm: true`; prefer the restorable v2 `redbeam_propose_delete_markup` path.

`redbeam_search_text` now works in two stages:

1. Search the PDF text layer directly.
2. If nothing is found, automatically OCR fit-page screenshots of likely reflected ceiling plan sheets and return normalized page rectangles for matched text.

This is specifically meant to recover ceiling tags/callouts like `CLG9` / `CLG-9` that may be plotted as graphics or flattened vector text instead of searchable PDF text.

Coordinates are normalized page coordinates (`0..1`) unless otherwise noted.

Area and orientation mutations validate document pages, scope IDs, and area references before creating annotations. Orientation precedence matches the desktop app: Area, then Page, then Scope Default. Create the fallback with `scopeDirection: true`; it is mutually exclusive with `pageDirection` and shape targets. A target can have one orientation: the default `duplicatePolicy: "replace"` matches the desktop interaction, while `"reject"` returns the existing annotation IDs without changing the document. Scope Default replacement searches every page in the document.

`redbeam_create_direction_zone` is transactional at the MCP layer. If its orientation cannot be created, it removes the area that the same call just created and returns rollback status.

## Contract tests

The no-dependency checks validate all 17 project queries, all 17 proposal commands, target and idempotency routing, review-only boundaries, public legacy schemas, structured error normalization, direction-zone identity binding, and rollback behavior:

```powershell
npm test
```

Native geometry tools use the active PDF file directly through Python (`pypdfium2` plus `cv2`/`numpy` for preview tracing). They are intended to make extraction and validation authoritative against PDF objects instead of fuzzy viewport screenshots. Keep outputs bounded with `maxTextItems`, `maxSegments`, `maxClusters`, and `maxCandidates` on dense drawing sheets.
