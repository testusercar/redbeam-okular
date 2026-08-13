# REDBEAM Round 3 Remediation Plan

Status: Proposed — no work started
Prepared: August 13, 2026
Input: `REDBEAM_ROUND3_TAKEOFF_SIMULATION_REPORT.md` (18 open defects, 4 minimal fixes shipped during the round, §5 coverage residue)
Scope: every open defect, every "shipped but minimal" item, and every not-covered residue item from Round 3.

---

## 0. Principles

1. **The review boundary stays.** Accept, Reject, Revise, and final Save As remain human actions in REDBEAM. Nothing in this plan gives automation a path around review; several items *strengthen* the boundary by making it legible (failure reasons, real titles, rich cards).
2. **One source of truth per fact.** Most of Round 3's worst findings are two stores disagreeing (canvas vs project DB, focused-document calc vs project reality, in-memory job context vs jobs table). Each workstream below names which store wins and makes the other a projection.
3. **Every fix lands with a pinning test.** The MCP harness (`redbeam-mcp-server`, 71 tools) is now good enough to regression-pin nearly everything found; each item lists its test. Round 3's stage scripts (session scratchpad `round3/`) are the seed corpus.
4. **Phases are shippable.** Each phase ends with the app in a releasable state and the full harness green.

Defect numbers (`#01`–`#18`) refer to the Round 3 report. File/line references are to the current working tree.

---

## 1. Architectural decisions (settle before Phase 2)

**D1 — Project DB is the source of truth for markups; the canvas is a projection.**
Today `part.cpp` syncs canvas→DB (annotations diffed per page via `RedbeamAnnotationAdapter`, `part.cpp:2840–2900`) and materializes DB→canvas only in a narrow page-load branch (`part.cpp:2941`). Decision: make DB→canvas materialization unconditional and per-markup, so an accepted project markup *always* has a live annotation, and the canvas becomes a faithful projection of accepted, non-deleted markups for the active estimate.

**D2 — Calculation is a project service, not a scope-panel feature.**
`redbeamComputeLayoutsForScope` (`part/redbeamscopepanel.cpp` ~1807) walks the focused `Okular::Document`. Decision: extract a `RedbeamTakeoffCalculationService` in `redbeam/` that computes per-(scope, document, page) from **project markups + project calibrations**, aggregates across documents, and exposes one result object both the desktop panel and the bridge serve. The scope panel keeps only presentation.

**D3 — Anything longer than ~100 ms runs as a durable job off the UI thread.**
Inference tile rendering currently self-requeues on the main thread (`QTimer::singleShot(0, …)` at `redbeamautomationbridge.cpp:1553/1608/1677`), starving the bridge, the UI, and its own cancel. Decision: one job runner (worker thread pool + durable `jobs` rows + cooperative cancellation flag checked between units) used by inference rendering, text indexing (new), and any future OCR/export batch work.

---

## 2. Workstreams

### WS1 — Markup unification (defects #01, #09) — **XL**

*Goal: an accepted v2 markup is indistinguishable from a canvas-drawn one; the canvas shows only the active estimate's takeoff.*

| Step | Change | Where |
|---|---|---|
| 1.1 | Trace and remove the gating that keeps `fromProjectRecord` materialization from running when a page already has managed annotations. Replace the all-or-nothing branch with a per-markup ID diff: for every accepted, non-deleted project markup on a loaded page with no matching managed annotation, materialize it. | `part/part.cpp:2900–2960` |
| 1.2 | Materialize reactively, not only on page load: on `projectChanged("markup", id)` (accept of create/update/restore, delete), update/create/remove the corresponding annotation on any loaded page. Register materialized IDs in `m_redbeamKnownMarkupIds` immediately so the next canvas→DB sync doesn't soft-delete or duplicate them (the race noted in Round 3). | `part/part.cpp`, `RedbeamProjectSession::projectChanged` |
| 1.3 | Extend `RedbeamAnnotationAdapter::fromProjectRecord` to cover every kind the forward adapter emits (area, cutout, all three orientation kinds, measurement, dimension, calibration_reference, polygon/highlight/callout/count) with round-trip tests: annotation → record → annotation → record must be stable. | `part/redbeamannotationadapter.cpp:147` |
| 1.4 | Active-estimate filtering (#09): the canvas projection renders only markups whose scope belongs to the active estimate (plus unscoped kinds). Dim-or-hide is a product call — default **hide**, with a `View → Show other estimates' markups` toggle rendering them at reduced opacity. Re-run projection on `activeEstimateChanged`. | `part/part.cpp`, `part/pageview.cpp`, scope panel visibility plumbing |
| 1.5 | Update-markup and assign-markup accepts must retarget/restyle the live annotation, not just the row. | same as 1.2 |

**Acceptance:** propose markup over MCP → accept → `list_annotations` shows it, desktop totals move, quantities match independent math; switch estimate → other round's markups leave the canvas; hard-kill/reload → identical projection. Pin with a new `markup-materialization.e2e.js`.
**Risk:** the canvas→DB differ misreading materialized annotations as user edits → duplicate UpdateMarkup commands. Mitigate with an origin tag on materialized annotations and idempotent update payload comparison before emitting commands.
**Depends on:** D1. Nothing else blocks it; do it first — it unblocks WS2's data model.

### WS2 — Project-wide calculation (defect #02) — **XL**

*Goal: one scope, one truth: totals aggregate every marked page in every document, and per-document views are labeled slices.*

| Step | Change | Where |
|---|---|---|
| 2.1 | Extract the layout/quantity math from `redbeamComputeLayoutsForScope` into `redbeam/redbeamtakeoffcalculationservice.{h,cpp}` operating on project markups + `calibrations` rows (not the live Okular document). Poppler page sizes come from the `pages` table (already stored). Waste-family pooling must pool **across documents** the way it pools across pages today (`redbeamOrderStockPieceCount`, pooling noted at `redbeamscopepanel.cpp:1844`). | new file + `part/redbeamscopepanel.cpp` |
| 2.2 | Scope Default Orientation becomes project-scoped (fixes the cross-document blocker): store it as scope state (a `specifications` key or dedicated column), not a per-document annotation. Per-document/page/area overrides keep precedence Area → Page → Scope Default. Migration: existing scope-default annotations lift into scope state (migration 7). | `redbeam/redbeamprojectsession.cpp`, schema migration, adapter |
| 2.3 | `get_scope_calculation` (bridge) and the desktop totals consume the service: response gains `documents[]` (per-document readiness/SF) plus the aggregate; `complete` means *all marked pages in all documents ready*. Keep a `focusedDocumentOnly:true` request flag for legacy callers, default off after one compatibility release. | `part/redbeamautomationbridge.cpp:2606`, `redbeamscopepanel.cpp:5346` |
| 2.4 | `scope_workspace` v2 query gains the same aggregate quantity block; estimates panel Workbench shows per-document chips ("PKG-A 3/3 · PKG-B 1/1"). | `redbeam/redbeamprojectsession.cpp`, `shell/redbeamworkspace.cpp` |
| 2.5 | Export completeness gate (`exportTakeoffPackage`, `redbeamscopepanel.cpp:8048`) uses the service, so a scope incomplete in an *unfocused* document correctly blocks export. | `part/redbeamscopepanel.cpp` |

**Acceptance:** Round 3's exact scenario — Panels scope over PKG-A (3 pages) + PKG-B (1 page) — reports 16,606.5375 SF aggregate, with per-document slices 11,374.803125 / 5,231.734375; removing PKG-B's page orientation blocks the aggregate with a PKG-B-labeled blocker. Pin in `cross-document-calculation.e2e.js`.
**Depends on:** WS1 (markups as the calculation input), D2.

### WS3 — Bridge & command correctness batch (defects #03, #04, #07, #08, #11, #12, #13, #14, #15, #17, #18) — **M total; each item S**

Small, precise, independent fixes; land as one reviewed batch with tests per item.

| # | Fix | Where |
|---|---|---|
| #03 | `createScope`: check `scope.id.isEmpty()` after `addScope`; return structured `RB_NO_ACTIVE_ESTIMATE` (bridge) and surface the same from the HUD path. Product call: also offer auto-bootstrap — if the project has zero estimates, create "Estimate 1" inside the same command so first-run automation works; log it to activity. | `part/redbeamautomationbridge.cpp:2572`, `part/redbeamscopehud.cpp:527` |
| #04 | `setScale`/`getScale`: replace `qBound(0, page, pages-1)` with the same `page_out_of_range` rejection `create_area` uses. | `redbeamautomationbridge.cpp` `setScale` head |
| #08 | Out-of-range polygon coords: reject with `coordinates_out_of_range` listing offending indices (preferred over silent clamping — clamped geometry changed quantities by ~30,000 SF in Round 3). If clamping is ever wanted, return `clamped:true` + stored polygon. Apply to area, cutout, direction, polyline, dimension, calibration points. | shared point-parsing helper in the bridge |
| #07 | Propose-time validation for v2 commands: referenced entity existence (pageId, documentId, scopeId, estimateId, markupId, calculationId), value ranges (`feetPerPdfPoint > 0`, non-empty names), duplicate-name warnings. Invalid → structured rejection at propose time; the change set is never created. Accept-time validation stays as the backstop. | `redbeam/redbeamprojectsession.cpp` command validation (shared by bridge + Chat) |
| #18 | Review titles: single-command proposals get a generated title ("Create markup — area on A-413A for Metal Mesh Panels"), and failed accepts store `lastError` on the change set surfaced by the reviews query. Add a `failed` sub-state chip in the UI list. | session `ProposeChangeSet` path + `refreshReviews` |
| #11 | Sanitize page labels (strip control chars incl. NUL, trim) at catalog time; migration pass fixes stored rows. | `redbeamprojectsession.cpp:987` + migration |
| #12 | FTS input: wrap user text as quoted FTS5 phrases (escape embedded `"`), or fall back to a LIKE scan on syntax error; never surface raw fts5 parse errors. | `redbeamprojectsession.cpp:1668–1685` |
| #13 | Snippet ellipsis mojibake: pass the marker as a bound parameter or ASCII `…`-equivalent (`...`); verify UTF-8 round-trip. | same query |
| #14 | Unknown v1 product type: reject with `unknown_product_type` + accepted values, instead of silently becoming Baffle. (Aliases keep working; only unrecognized strings reject.) | `redbeamscopepanel.cpp:411` canonicalizer callers in bridge |
| #15 | `unscopedMarkupCount` counts only scope-eligible kinds (area, cutout, polygon, count); calibrations/measurements/dimensions/orientations excluded. Add `unscopableMarkupCount` if the total is still wanted. | project_summary query |
| #17 | OCR fallback response: add `ocrPages[]`, `ocrPageBudget`, `budgetExhausted`, per-page timing. | `redbeam-mcp-server/index.js` `ocrFallbackSearch` |

**Acceptance:** each item gets a case in `calculation-regression.test.js` / a new `bridge-validation.test.js`; the Round 3 adversarial script (`stageF.js`, promoted into the repo as `adversarial.e2e.js`) reruns green with the new expected codes.
**Depends on:** nothing — this is Phase 1.

### WS4 — Jobs, inference, responsiveness (defect #05 + resume residue) — **L/XL**

| Step | Change | Where |
|---|---|---|
| 4.1 | Build the shared job runner (D3): worker-thread execution, durable `jobs` rows (investigate why Round 3's rows vanished — created at `redbeamautomationbridge.cpp:1523` then absent after restart; suspect startup purge or missing commit), progress heartbeats, cooperative `cancelRequested` checked between work units, tombstones for finished jobs. `job_status` must return live state for any job the app has ever started. | `redbeam/` job manager |
| 4.2 | Move takeoff tile rendering into the runner: replace the `QTimer::singleShot(0, …)` self-requeue (`redbeamautomationbridge.cpp:1553/1608/1677`) with queued work items on the pool (reuse the bounded worker queue from commit `2eaf870`). The bridge and UI must stay responsive (<250 ms) throughout a render. Renders must not drive visible document tabs — render pages off-screen via the generator, not by focusing tabs. | bridge + `RedbeamTakeoffRenderService` |
| 4.3 | Fix cancel: `cancelTakeoffInference` currently `take()`s the context that `continueTakeoffRender` re-inserts — a race that resurrects the job. With 4.2 the cancel flag lives on the durable job row; the worker checks it per tile; checkpoint gains `cancelRequested`/`cancelledAt`. Verify tiles stop within one tile of cancel. | `redbeamautomationbridge.cpp:1680` |
| 4.4 | Tile budget sanity: 1,000+ tiles for one E-size page needs a profile — cap tile DPI/count by page area with an explicit quality knob; record tile counts in the checkpoint. | render service |
| 4.5 | `resume_takeoff_inference` end-to-end test (never exercised in Round 3 because no job ever finished a page): kill mid-job, resume from checkpoint, verify no duplicate tiles and correct `nextPage`. | harness `inference.e2e.js` |
| 4.6 | The ONNX worker contract (`redbeam-takeoff-onnx-worker.py`, `modelVersion: "unconfigured"`) fails soft with a typed job error rather than an eternal `rendering` stage. | inference client |

**Acceptance:** start 2-page shadow inference → bridge answers `get_state` within 250 ms continuously; `redbeam_get_job_status` streams progress; cancel stops tile writes within one tile; resume works after kill; jobs table survives restart.
**Depends on:** D3. Phase 3.

### WS5 — Search & indexing (defect #06) — **L**

| Step | Change | Where |
|---|---|---|
| 5.1 | Background full-document text indexing as a job (uses WS4 runner): on project open / document add / fingerprint change, queue text extraction for every page of every PDF (Poppler text, no OCR), throttled, resumable, off-thread. Remove the view-driven-only population. | new indexing job + `redbeamprojectsession.cpp:1095` upsert |
| 5.2 | `project_summary` OCR metrics (`nativeTextPageCount`, `ocrCandidateRatio`, `ocrRecommended`) computed after indexing, not from the unindexed default — Round 3 saw "0 native text / OCR recommended" for a searchable set. | summary query |
| 5.3 | Optional OCR-assisted indexing for pages with no native text, as an explicitly user-triggered job (easyocr at ~30 s/E-sheet is too heavy to run implicitly). Results stored in `page_text` flagged `source='ocr'`. | indexing job |
| 5.4 | `search_project` response gains `indexedPageCount`/`totalPageCount` so callers can see coverage instead of trusting silence. | search query |

**Acceptance:** fresh project open → within N minutes `search_project "CEILING"` hits sheets nobody has viewed; summary shows honest native-text counts; coverage fields present. Pin in `search-index.e2e.js`.
**Depends on:** WS4 runner. Phase 3.

### WS6 — Review experience (rich card; completes the Round 3 minimal UI) — **L**

| Step | Change | Where |
|---|---|---|
| 6.1 | Replace the minimal list rows with the designed review card (`REDBEAM_OPERATING_MODEL_AND_UI.md`, `REDBEAM_RIGHT_WORKSPACE_SPEC.md`): per-item command list with human summaries, evidence links (document/page/markup context references that navigate on click), impact preview (quantity delta where computable — needs WS2 service), and Accept / Revise / Reject with confirmation for multi-item sets. | `shell/redbeamworkspace.cpp` review section |
| 6.2 | Failure surfacing: failed accepts render the stored `lastError` (WS3 #18) inline on the card — no modal QMessageBox (modals blocked Round 3 automation and hide the reason after dismissal). | same |
| 6.3 | Non-blocking notification when new proposals arrive while the panel is closed (badge on the right-workspace toggle). | `shell/shell.cpp` top bar |
| 6.4 | Bridge/UI parity: keep stable objectNames (`redbeamReviewList`, `redbeamReviewAccept/Reject/Revise`) and add `redbeamReviewDetail` so automation can assert card contents. | same |

**Acceptance:** each Round 3 garbage proposal, replayed, shows a card naming exactly why it can't apply; accepting a markup proposal shows the quantity delta before acceptance; ui-driver scenario suite gains `review-card` captures.
**Depends on:** WS3 #18 (titles/errors); impact preview depends on WS2. Phase 4 (card shell can start in Phase 2).

### WS7 — Export & artifact lifecycle (defect #10 + report-fidelity residue) — **L**

| Step | Change | Where |
|---|---|---|
| 7.1 | Split `exportTakeoffPackage` (`redbeamscopepanel.cpp:8041`) into generate (headless: render report PDF + TSV to a project-managed path under `.redbeam/artifacts/<artifactId>/`) and deliver (the existing user Save As copies the managed file out). The review boundary holds: automation may *generate* drafts; only a human Saves As. | `part/redbeamscopepanel.cpp` |
| 7.2 | New v2 command `generate_takeoff_export` (proposal → accept → job runs the generation via WS4 runner) producing an artifact in `accepted_pending_save` with the managed file attached; `export_artifact` stays manual-only. | session commands + bridge + MCP tool |
| 7.3 | Artifact lifecycle affordance: the estimates Outputs section lists `accepted_pending_save` artifacts with "Save As…" and "Discard" actions (Round 3 left one stranded with no visible resolution path). | `shell/redbeamworkspace.cpp` |
| 7.4 | Export happy-path automation test against the managed path (no dialog): assert PDF page count, TSV quantity rows equal to the calculation service output. | harness `export.e2e.js` |
| 7.5 | Report fidelity (alpha caveat + the one in-code limitation at `redbeamscopepanel.cpp:7918`): spike byte-preserving page embedding (qpdf or pikepdf-style page import) instead of raster re-render; go/no-go after the spike. | report generator |

**Acceptance:** propose export → accept → managed PDF+TSV exist and match service quantities; Save As delivers a byte-identical copy; cancel still never marks exported.
**Depends on:** WS2 (quantities), WS4 (job). Phase 4.

### WS8 — Platform, coverage residue & test infrastructure — **M/L**

| Item | Work |
|---|---|
| 8.1 ARM64 | The deployed `C:\CraftRootArm64` binary is v1-only (Jul 30). Either rebuild slice-1 for ARM64 in the local Craft env and redeploy the launcher, or retire the launcher script until CI produces ARM64 (per release notes caveat). Decision owner: Aaron. |
| 8.2 Cloud-safe storage | Validation pass for `CloudSafe` mode (live DB under `%GenericDataLocation%`, portable snapshot publish, external-change detection): scripted test opening a project on a simulated reparse/OneDrive path. Never ran in any round. |
| 8.3 Recovery read-only | Corrupt a scratch project.db copy; assert `recoveryReadOnly` surfaces in summary + UI and mutations reject cleanly. |
| 8.4 Legacy imports | Seed a PDF with embedded v3 payload + conflicting QSettings; assert precedence, `legacy_import_reports` staging, and the (already-shipped) refusal to auto-merge. |
| 8.5 Count/callout/highlight | Add bridge creation methods (`create_count`, `create_callout`, `create_highlight`) mirroring the UI tools, plus MCP tools — the only markup kinds with no automation path. Needed for full-surface regression of WS1's adapter. |
| 8.6 Chat/agent turns | Provider-loop validation once WS6 lands (out of Round 3 scope; needs provider credentials — schedule separately). |
| 8.7 Harness consolidation | Promote Round 3 stage scripts into `redbeam-mcp-server/e2e/` (multi-doc takeoff, adversarial, materialization, cross-doc calc, inference, search-index, export), wired as `npm run e2e` with a disposable-project bootstrapper that also creates the first estimate (kills the #03 footgun in CI). Fix `live-e2e.js` to remove v2 calibration rows it creates. |
| 8.8 Commit hygiene | The working tree still carries the Aug-11 changes + Round 3's review UI + MCP server changes, uncommitted. First action of Phase 1: land these as reviewed commits (review UI; MCP fixes; then this plan's work in small commits per WS item). |

---

## 3. Phasing & dependencies

```
Phase 1  (correctness batch — ~1 week)
  WS8.8 commit backlog → WS3 all items → WS8.7 harness promotion
  Gate: adversarial.e2e.js green with new codes; npm test green; no silent-success paths left in the bridge.

Phase 2  (source of truth — ~2-3 weeks)
  D1 → WS1 (materialization, estimate filtering)
  D2 → WS2 (calc service, scope-default lift, aggregate totals)   [WS2 starts after WS1.1–1.3]
  WS6.1 card shell (static) in parallel
  Gate: markup-materialization.e2e.js + cross-document-calculation.e2e.js green;
        16,606.5375 SF scenario passes; desktop shows aggregate + per-doc chips.

Phase 3  (long-running work — ~2 weeks)
  D3 → WS4 (runner, inference move, cancel, resume) → WS5 (indexing)
  Gate: inference.e2e.js + search-index.e2e.js green; bridge p95 < 250 ms during a render;
        cancel halts within one tile; fresh project searchable unvisited.

Phase 4  (experience & delivery — ~2 weeks)
  WS6 (rich card, failure surfacing, badge) + WS7 (managed export, artifact lifecycle, fidelity spike)
  Gate: export.e2e.js green; review card shows impact preview; no modal error dialogs remain.

Phase 5  (platform & residue — ~1 week + CI time)
  WS8.1–8.6
  Gate: cloud-safe/recovery/legacy scripted validations documented; ARM64 decision executed.
```

Rough total: **8–10 engineering weeks** solo, with Phases 1 and 5 highly parallelizable if a second pair of hands exists. Estimates are working-tree-informed but not load-tested; treat ±40%.

## 4. Standing acceptance gates (every phase)

- `npm test` (contract) and full `npm run e2e` green against a freshly bootstrapped disposable project.
- Round 3's exact quantity cross-checks reproduce to the digit (11,374.803125 / 5,231.734375 / 1,512.14 / 90.00 LF / 36.003 ft) — any drift is a calc regression, not noise.
- Zero crashes across the adversarial suite; every rejection is a structured code.
- Hard-kill durability check after each phase (kill mid-work, relaunch, assert state).

## 5. Risk register

| Risk | Impact | Mitigation |
|---|---|---|
| WS1 sync loop (materialized annotation re-synced as user edit → duplicate commands) | data noise, review spam | origin-tag materialized annotations; payload-equality check before emitting UpdateMarkup; e2e asserts activity-log silence on pure materialization |
| WS2 changes shipped totals (pooling across documents alters stock counts vs. per-doc pooling) | estimator-visible number changes | ship behind the `documents[]` response first; one release with both numbers surfaced; document the pooling rule change in release notes |
| Scope-default migration (2.2) misreads existing annotation orientations | wrong pattern directions | migration writes a legacy_import_report per lifted orientation; reversible (annotation kept until confirmed) |
| Job-runner rewrite destabilizes the working v1 canvas path | regressions in the good parts | runner lands first for *new* work (indexing) before inference moves onto it |
| Report fidelity spike fails (no viable byte-preserving embed) | export stays raster | acceptable; keep alpha caveat, revisit post-plan |
| Uncommitted Aug-11 tree entangles Phase 1 commits | messy history | WS8.8 lands the backlog as separate reviewed commits before any new work |

## 6. Traceability

| Round 3 item | Covered by |
|---|---|
| #01 accepted markups invisible | WS1.1–1.3, 1.5 |
| #02 cross-doc totals + orientation span | WS2.1–2.5 |
| #03 create_scope silent no-op | WS3 |
| #04 set_scale clamp | WS3 |
| #05 inference wedge/cancel/status | WS4.1–4.4, 4.6 |
| #06 search covers viewed pages only | WS5.1–5.4 |
| #07 propose-time validation | WS3 |
| #08 coordinate clamping | WS3 |
| #09 estimate canvas filtering | WS1.4 |
| #10 export automation path | WS7.1–7.4 |
| #11–#18 sharp edges | WS3 (+#17 in MCP server) |
| Minimal review UI | WS6 |
| Export happy path / report fidelity | WS7.4, 7.5 |
| resume_takeoff_inference | WS4.5 |
| Cloud-safe / recovery / legacy | WS8.2–8.4 |
| count/callout/highlight automation | WS8.5 |
| Chat/agent provider turns | WS8.6 |
| ARM64 staleness | WS8.1 |
| Uncommitted working tree | WS8.8 |
