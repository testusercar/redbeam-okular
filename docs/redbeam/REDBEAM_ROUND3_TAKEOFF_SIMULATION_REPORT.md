# REDBEAM Round 3 Takeoff Simulation Report

Status: Complete
Prepared: August 12, 2026
Build under test: `build-slice1` x64 (source @ working tree of 2026-08-11, including commit `16627d2e4`), packaged app + `redbeam-mcp-server` 0.6.0 (71 tools after this round's additions)
Test project: disposable copy of the Barclays Midrise CD set — `PKG-A-ARCH.pdf` (75 pages), `PKG-B-ARCH.pdf` (43 pages), `PROJECT-MANUAL.pdf` — opened as a fresh REDBEAM project folder in the session scratchpad. No production/client project data was touched.

## 1. What this round covered

This round went beyond the prior round (commit `16627d2e4`, single synthetic PDF, focused-document v1 surface) to the full product surface on real construction documents:

- Real multi-page takeoff on 8 reflected ceiling plan sheets across floors 13–20.
- Four product types in one estimate (Panels, Planks, Baffle, Baffle Cassette) with complete specifications; a fifth (`custom_assembly`) via the v2 path.
- Areas (rect + L-shaped polygons), cutouts (contained, straddling, nested, outside), orientation precedence (Area → Page → Scope Default), both duplicate policies, direction zones with rollback, polylines, dimensions.
- Per-page calibration including deliberate omission (blocker path), late calibration, `realLength` string parsing.
- A takeoff spanning two PDFs under one scope.
- Four estimates: UI-created, proposal-created, copy_estimate, plus active-estimate switching and isolation checks.
- The complete v2 proposal/review lifecycle for all 17 commands — including accept, reject, atomic change sets, idempotent replay, idempotency conflicts, stale-target rejection — exercised through a newly built Reviews UI (see §2.1).
- Search: v1 text-layer search, forced OCR fallback (easyocr), project FTS, FTS syntax edges.
- Native PDF geometry tools (extract / patterns / trace / compare) with region filters, plus the repaired region render.
- ML takeoff inference (start/status/cancel) through newly built MCP tools.
- Adversarial sweep: degenerate/self-intersecting/out-of-range geometry, scale pathologies, scope/orientation/annotation misuse, v2 garbage proposals, an 8-way parallel mutation burst, and accept-time atomicity attacks. Zero crashes.
- Durability: hard process kill mid-inference; full state verified afterwards.
- Save As cancel semantics for takeoff export.

Baseline suites: `npm test` (contract, 71 tools), `smoke`, `smoke:v2`, `smoke:v2:proposal`, `live-e2e.js` — all pass (after fixes below).

## 2. Changes made during this round

### 2.1 Review UI built (app, `shell/redbeamworkspace.cpp`)

**The propose-then-review loop had no closing half.** `m_reviewList` was declared but never instantiated in any commit; `acceptReview()/rejectReview()/requestReviewRevision()` were dead slots connected to nothing. The bridge hard-blocks `accept_change_set` by design (`RB_REVIEW_USER_ACTION_REQUIRED`), so every MCP/Chat proposal was permanently stuck at `proposed`, with no way for anyone to accept anything.

Added a minimal Reviews section to the estimates panel: `redbeamReviewSection` / `redbeamReviewList` / `redbeamReviewAccept` / `redbeamReviewReject` / `redbeamReviewRevise`, wired to the existing (already-correct) slots, hidden while empty. Verified end-to-end: accept materializes state; reject leaves none; failed accepts warn and stay `proposed`. This is deliberately minimal — the designed review card (evidence, impact, per-item detail) remains to be built.

### 2.2 MCP server (`redbeam-mcp-server`, 68 → 71 tools)

- `v2-live-smoke.js` pinned server version `0.5.0` while the server is `0.6.0` — both v2 smokes failed. Now pins to `package.json`.
- `redbeam_render_page_region` shelled out to a nonexistent `pdf-tool` binary and always failed. Replaced with a pypdfium2 render (same optional Python stack as the geometry tools) with a pixel cap for E-size sheets. Verified: image + crop + line analysis.
- Added `redbeam_start_takeoff_inference`, `redbeam_resume_takeoff_inference`, `redbeam_cancel_takeoff_inference` — these bridge methods existed but were unreachable over MCP.
- `redbeam_invoke_ui_action` now exposes `set_value` and `double_click_path` (implemented in C++ but missing from the MCP schema) and a `value` property.

All changes are uncommitted in the working tree alongside the pre-existing Aug-11 modifications.

## 3. Open defects (ordered by severity)

### Critical / High

1. **Accepted v2 markups never reach the canvas or the desktop totals.** The v1→v2 mirror is one-way. A markup proposed over MCP, accepted in review, appears in `page_markup_projection` and `scope_workspace` — but no canvas annotation materializes and `get_scope_calculation` (the number the desktop UI shows) is unchanged (11,374.80 SF before and after accepting a ~3,800 SF area). Until this lands, agent-proposed takeoff work is cosmetic: reviewers approve markups that never change quantities.

2. **No cross-document quantity aggregation.** `get_scope_calculation` is focused-document-only. The same Panels scope reports "complete — 11,374.80 SF" with PKG-A focused and "complete — 5,231.73 SF" with PKG-B focused; the project-wide total (16,606.5 SF) is never computed anywhere, and `scope_workspace` carries no quantity roll-up. A multi-PDF takeoff cannot produce its actual total. Related: **Scope Default Orientation does not span documents** — pages in the second PDF stay blocked until a per-document orientation is added.

3. **`create_scope` silently no-ops when the project has no estimate.** `RedbeamScopeStore::addScope` fails (empty `activeEstimateId`), returns `{}`, and the bridge reports `ok:true, scope:{}, readyToCalculate:true` (`redbeamautomationbridge.cpp:2572` never checks `scope.id`). Repro: fresh project, no estimate, `create_scope` → success-shaped nothing. Should either bootstrap a default estimate or fail with a structured `RB_NO_ACTIVE_ESTIMATE`.

4. **`set_scale` clamps out-of-range pages onto a real page.** `set_scale {page: 9999}` silently calibrated page 74 (the last page — a RENDERINGS sheet). `create_area` correctly rejects `page_out_of_range`; `set_scale` (and `get_scale`) clamp instead. Misdirected calibration writes are quantity corruption.

5. **Takeoff inference wedges the app and cannot be cancelled.** `start_takeoff_inference` (2 candidate pages, shadow mode) rendered 1,000+ detail tiles for the first page while the bridge timed out (60s+) continuously and the job drove the real document tabs. `cancel_takeoff_inference` returned `{}` and the job kept rendering (checkpoint has no `cancelRequested`). `get_job_status` returns an empty object for a live job — the v2 `jobs` table stays empty; state lives only in the cache-folder JSON, so the documented poll contract is broken. Recovery required killing the process (no data was lost — see §5).

6. **Project search covers only visited pages.** Text indexing is view-driven: after the campaign, 11 of 118 pages were indexed and no background indexing job exists (`jobs` empty). `search_project` silently misses everything unvisited, while `project_summary` initially reported `nativeTextPageCount: 0` / "OCR recommended" for a document set whose text layer is searchable. "Search across the project" is currently "search across pages someone has looked at."

### Medium

7. **No propose-time validation on v2 commands.** Proposals referencing a nonexistent `pageId`, an empty estimate name, a negative `feetPerPdfPoint`, or a nonexistent source estimate are all created `ok:true` and sit in the queue titled "Proposed REDBEAM change." Accept-time validation is solid (every one failed cleanly; atomicity held; a failed set's `create_task` did not survive) — but the caller learns nothing at propose time and the reviewer can't tell why a card won't accept. Validate on propose, or title cards with the failing reason.

8. **Out-of-range coordinates are silently clamped.** An area with x from −0.5 to 1.7 is accepted and stored clamped to page bounds — silently different geometry (here, ~30,000 SF of it). Reject, or return `clamped: true` with the stored polygon.

9. **Canvas does not filter markups by active estimate.** Base Bid's markups render identically while Base Bid R2 or Alternate 1 is active. Estimator sees another bidding round's takeoff on the sheets they're marking.

10. **No automation path for export.** `exportTakeoffPackage` is UI-only and ends in a native Save dialog. The cancel branch behaves exactly as designed (artifact remains `accepted_pending_save`; cancellation never mistaken for success — verified), but the happy path is untestable headlessly and agents cannot deliver the final artifact. A bridge-managed export-to-managed-path would close this.

### Low

11. Page labels are stored with trailing NUL bytes from the PDF (`"...FLOOR 14\u0000"`, every PKG-B page) — sanitize at catalog time.
12. Raw user text goes into FTS5 `MATCH`: an unbalanced quote returns `RB_SEARCH_FAILED: unterminated string`. Escape/quote the input.
13. FTS snippets render the ellipsis as U+FFFD (`�REFLECTED <b>CEILING</b>…`) — encoding of the snippet marker.
14. Unknown v1 product types (`"Gibberish Zone"`) silently become Baffle scopes.
15. `unscopedMarkupCount` counts calibrations/measurements/dimensions — kinds that can never be scoped — alongside attention-worthy unscoped areas.
16. `live-e2e.js` cleanup removes v1 calibration annotations but leaves the v2 project calibration rows for pages 0–1 (also a design fact: deleting a calibration annotation intentionally does not clear the calibration — the UX may surprise users).
17. OCR fallback responses don't say which pages were OCR'd or whether the page budget was hit.
18. MCP single-command proposals get the generic review title "Proposed REDBEAM change" — no command summary for the reviewer.

## 4. Verified correct (highlights)

- **Geometry engine:** areas, L-shapes, cutouts agree with independent shoelace computation to 12+ significant digits on both documents at different calibrations. Cutouts clip to their area (verified 1,512.14 vs predicted 1,512.14), outside cutouts don't subtract, nested cutouts behave, and the prior round's cutout-sign fix holds. Panels multi-page total exact: 11,374.803125 SF.
- **Blockers:** per-page, specific, and staged correctly ("set scale/calibration" → "add an Area, Page, or Scope Default Orientation") with sheet labels in messages.
- **v2 lifecycle:** all 17 queries + 17 commands work; accept/reject/atomic change sets/idempotent replay/conflict rejection/stale-target rejection all behave; `custom_assembly` is a real typed fallback in both layers.
- **Estimates:** create/copy/switch/isolate correctly; copies carry scope definitions only; the v1 layer follows the active estimate exactly (verified by ID).
- **Robustness:** the entire adversarial sweep produced structured errors, zero crashes; 8-way parallel mutation burst landed 8/8 cleanly; direction-zone rollback is transactional with no orphans.
- **Durability:** hard `Stop-Process` mid-inference lost nothing — scopes, quantities (exact SF), estimates, and review states all intact on relaunch (WAL).
- **Search:** two-stage search works (text layer, then OCR at ~30s per E-size sheet via easyocr, honest empties); FTS matches with snippets on indexed pages; v1 calibrations propagate into the v2 page catalog.
- **Native geometry tools:** extraction (89,781 path objects on one sheet, bounded output), region rect/polygon filters, pattern analysis, trace, and markup-vs-PDF compare all function against real CD sheets.

## 5. Not covered (known residue)

Export happy path (needs interactive Save), report PDF fidelity (alpha caveat stands), `resume_takeoff_inference` (no job ever finished a page), cloud-safe storage mode and recovery read-only, legacy imports/conflicts, Chat/agent provider turns, count/callout/highlight markups (no bridge creation path exists), the designed rich review card, Context Window/second screen, ARM64 packaged build (the deployed `C:\CraftRootArm64` binary is v1-only and stale — worth refreshing or retiring).

## 6. Artifacts

- Stage scripts + raw evidence JSON: session scratchpad `round3/` (stageA–stageG, evidence PNGs).
- Disposable project with full campaign state: session scratchpad `rb-round3-project/` (`.redbeam/project.db`, 4 estimates, 6+ scopes, 60+ markups).
- This report: `docs/redbeam/REDBEAM_ROUND3_TAKEOFF_SIMULATION_REPORT.md`.
