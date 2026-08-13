# REDBEAM Remediation Execution Report — Phases 1–4 (+ Phase 5 partial)

Status: Phases 1–4 complete and verified live; Phase 5 partially executed, remainder scoped
Prepared: August 13, 2026 (updated same day with Phases 4–5)
Plan: `REDBEAM_ROUND3_REMEDIATION_PLAN.md` · Findings input: `REDBEAM_ROUND3_TAKEOFF_SIMULATION_REPORT.md`
Branch: `codex/redbeam-audit-release` (local, not pushed)

## 1. Outcome

Four of the plan's five phases are executed, live-verified against the Round 3 disposable project, and committed as reviewable increments; Phase 5 is partially executed with the remainder scoped. **All 18 Round 3 defects are closed** (plus the missing review UI). The standing gates hold throughout: the Round 3 quantity cross-checks reproduce to the digit, all five suite families are green (contract 72 tools · adversarial 41 · materialization 12 · cross-document 14 · export 11), and the app survived every kill/restart with zero data loss.

| Commit | Content |
|---|---|
| `c341aad1a` | Aug-11 working-tree checkpoint (estimates workspace, edge-pan, undo re-entrancy) |
| `dcd1376fe` | Review decision surface (F1: the missing accept/reject UI) |
| `cc3ae831c` | MCP server: inference tools, region render on pypdfium2, smoke unpin |
| `c2b6853fb` | Round 3 report + remediation plan documents |
| `9e33bc5a1` | **WS3 correctness batch** — all eleven fixes |
| `b931a6e0f` | Adversarial sweep promoted to `npm run e2e:adversarial` |
| `f9739ac0f` | **WS1** — accepted markups materialize with scope attribution; estimate filtering |
| `ced2dd152` | **WS2** — cross-document aggregation; scope-default orientation lift; true-PDF-point catalog |
| `f87e0a15d` | **WS4+WS5** — out-of-process render, working cancel/resume, full background indexing |

## 2. Phase 1 — correctness batch (WS3, WS8.7–8.8)

All eleven small fixes landed and verified 30/30 live, then pinned as the 41-check portable adversarial suite:

- **#03** `create_scope` on an estimate-less project bootstraps "Estimate 1" (verified on a fresh project) instead of returning `ok:true` with an empty scope; inactive-estimates case returns `RB_NO_ACTIVE_ESTIMATE`.
- **#04** `set_scale` rejects out-of-range pages (`page_out_of_range`) instead of silently calibrating the clamped last page.
- **#07** Propose-time validation for every v2 command: ghost estimates/scopes/documents/pages/markups/calculations/tasks, empty names, and non-positive calibrations reject with typed codes **before** the change-set insert (a ghost taskId is `RB_TASK_NOT_FOUND`, not a foreign-key failure). Garbage no longer reaches the review queue.
- **#08** Out-of-range coordinates reject with `coordinates_out_of_range` listing offending values, on every geometry-taking method.
- **#11** Page labels sanitized at catalog time + C++ backfill (SQLite `replace()` cannot match a NUL needle).
- **#12/#13** FTS user text quoted as phrase tokens (unbalanced quotes can no longer produce raw fts5 errors); snippet ellipsis bound as a parameter (no more U+FFFD).
- **#14** Unknown product types reject with the accepted list; **Custom Assembly** is a first-class type that reports `manualCalculation:true` instead of silently running the Baffle calculator (the 44 Wall Street requirement).
- **#15** `unscopedMarkupCount` counts only scope-eligible kinds.
- **#17** OCR fallback reports its page budget and truncation.
- **#18** Generated review titles ("Create area markup", …) and durable accept-failure reasons (`change_sets.last_error`, schema migration 7) surfaced in the reviews query and the review list.

## 3. Phase 2 — source of truth (WS1, WS2)

**WS1 — accepted markups are real now.** The projection machinery existed but materialized annotations under generic names the scope panel cannot attribute (kind and ownership resolve through uniqueName conventions). `fromProjectRecord` now reconstructs the canonical name (terminal UUID preserved so ids round-trip), closes area/cutout outlines, and falls back to bounds-derived points; the canvas projects only the **active estimate** (#09) and re-projects on estimate switch; structural record comparison stops the remove/re-add churn and the sync overwriting MCP-authored content. Verified end-to-end: propose → accept → annotation appears with scope attribution → **desktop totals moved 11,374.80 → 13,210.97 SF** with the delta matching independent math → delete → totals return. Estimate switching swaps the visible takeoff losslessly. Pinned: `e2e:materialization` (12).

**WS2 — one scope, one truth.** `get_scope_calculation` gains a `project` block: per-document slices (marked/ready pages, net SF, labeled blockers) plus the aggregate, computed from accepted project markups with the same boolean-path semantics as the engine. Slices equal each document's focused-engine total to the last digit (13,210.973125 + 5,231.734375 = 18,442.7075). The Scope Default Orientation vector persists on the scope (`scopeDefaultDirection`), is backfilled at open, and both the engine and the preflight blocker fall back to it — a fresh page in the second PDF calculated ready with **no orientation anywhere in that document**. Two latent data bugs fixed on the way: the page catalog stored device-dependent Okular units (the aggregate came out exactly 5.53× high), and piece counts remain focused-document values (pooling across documents deferred to the export rework). Pinned: `e2e:crossdoc` (14).

## 4. Phase 3 — long-running work (WS4, WS5)

**WS4 — inference no longer wedges the app.** The root causes from Round 3 were confirmed in code: one `renderPage` call rendered an entire E-size tile pyramid synchronously on the main thread, and the cancel was resurrected by the loop re-inserting the context it had taken. An in-process time-sliced render was implemented first and **crashes Okular core deterministically** (0xc0000005 at the same TilesManager-adjacent offset in two different Okular6Core builds) — the render walk cannot be interrupted across event-loop turns safely. Model-input pages therefore render **out of process** (`part/redbeam-takeoff-page-renderer.py`, pypdfium2), orchestrated by the bridge over QProcess with streamed tile progress into the durable job row. Measured results:

- `get_state` during a render: **median 4 ms, p95 41 ms** (Round 3: 60-second timeouts for minutes on end).
- Cancel kills the worker: **zero tile growth after cancel**, job state `cancelled`, bridge alive.
- Kill-and-resume: job marked `interrupted` at 35% on restart; `resume_takeoff_inference` continued from the checkpoint's `nextPage` and completed.
- Missing ONNX worker terminates with typed `RB_TAKEOFF_WORKER_MISSING` instead of an eternal "inference" stage.
- Rendering from true PDF points shrank the tile grid to its correct size (221 vs 1,000+ per page — the old grid was inflated by the display ratio squared).

**WS5 — search covers the whole project.** The drip indexer only queued pages whose text page had been generated *by viewing them*. It now queues every not-yet-indexed page, requests missing text pages with bounded retries, records honestly-empty text on give-up, resumes across sessions, pauses while a render job owns the generator, and keeps `pages.native_text_available` truthful. Measured: a 75-page set indexes at ~8 pages/second with real content and zero false empties; `search_project` reports `indexedPageCount/totalPageCount` so empty results over partial coverage are legible.

## 5. Corrections to the Round 3 record

Three Round 3 sub-findings were my own probes reading the wrong response fields, not product bugs — the harness suites now encode the correct contracts: jobs **are** durable rows (with interrupted-marking recovery on restart), `job_status` works, and the OCR response already carried `ocrScannedPages`/`ocrCandidateStrategy`. The genuinely broken parts of defect #05/#06 (wedge, dead cancel, view-driven indexing) were real and are fixed above.

## 6. Environment facts worth keeping

- The CraftRoot x64 Qt runtime (`qtpaths.exe`, `okular.exe` in `C:\CraftRoot\bin`) does not run on this machine (0xc0000135 even with a minimal PATH) — so the configured build tree **cannot re-run CMake**. `shell/CMakeLists.txt` must keep an mtime older than `build-slice1/build.ninja`; the renderer script is deployed next to the binaries by hand, and its CMake install rule is deferred until the Craft environment is repaired.
- Deploy all four artifacts together (okularpart.dll ×2 locations, redbeamproject.dll, okular.exe, **Okular6Core.dll**): the packaged app carried an Aug-3 core against an Aug-10 toolchain for two days — a live ABI mismatch.
- The packaged app lacks `redbeam-takeoff-worker.exe`; the typed failure is correct behavior, but Phase 5 packaging should include the worker and the renderer script.

## 7. Phase 4 — export & review experience (WS7, WS6 partial)

**WS7 — the export happy path is finally tested (defect #10 closed).** `RedbeamScopePanel::generateTakeoffExport` runs the interactive gate headlessly; the bridge's `generate_takeoff_export` (MCP: `redbeam_generate_takeoff_export`, server now 72 tools) renders the report PDF + TSV into `.redbeam/artifacts/drafts/<id>/`, fingerprints the PDF, and proposes the artifact record through the normal Mcp-origin review path — acceptance records it `accepted_pending_save`; Save As delivery outside the project remains manual. The gate also consults the cross-document aggregate (WS2 residue): a scope incomplete in an *unfocused* document blocks with blockers labeled by scope and document. Pinned by `npm run e2e:export` — 11 checks: real `%PDF-` magic, TSV rows naming the scopes, record absent before acceptance / recorded after, labeled blocker on an incomplete scope.

**WS6 —** decision failures no longer pop a modal (the reason is durable on the card and a modal both hid it and blocked automation); a selectable `redbeamReviewDetail` pane shows the selected proposal's per-command facts and last error. Deferred with rationale: impact preview, workbench per-document chips, Outputs Save As/Discard buttons, report-fidelity spike, cross-document piece pooling (layout engine per non-focused document).

## 8. Phase 5 — partial

- **Corruption behavior validated (8.3):** launching on a project whose `project.db` was overwritten with garbage produces a clean, diagnosed refusal (`PRAGMA journal_mode = WAL: file is not a database` in the diagnostics log, user-facing error, process exits) — no silent repair, no crash, no source files touched. The full `recoveryReadOnly` state requires staging a cloud-safe snapshot conflict and remains open.
- **Remaining:** cloud-safe storage validation (8.2), legacy-import validation (8.4), count/callout/highlight bridge+MCP creation paths (8.5), packaging of `redbeam-takeoff-worker.exe` + the page-renderer script (blocked on the broken Craft environment for the CMake rule), and the ARM64 rebuild-or-retire decision (owner: Aaron).
