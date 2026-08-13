#!/usr/bin/env node
// Adversarial live e2e: every probe must produce a STRUCTURED rejection (or a
// documented success) — never a silent success and never a crash. Promoted
// from the Round 3 campaign (stageF/stageH) with the WS3 contracts pinned.
//
// Requirements: REDBEAM running with a project open and one PDF document
// focused (any project; the suite discovers ids, creates its own probes, and
// removes everything it created).
const { raw, query, wait, hydrated } = require('./bridge');

const checks = [];
const check = (name, pass, detail) => {
  checks.push({ name, pass: !!pass });
  process.stdout.write(`${pass ? 'PASS' : 'FAIL'} ${name}${pass ? '' : ` — ${String(detail).slice(0, 140)}`}\n`);
};

async function main() {
  const state = await raw('get_state', {});
  if (!state.document) throw new Error('No focused document. Open a PDF inside a REDBEAM project first.');
  const pageCount = Number(state.pages || 0);
  const scopes = await hydrated(() => raw('list_scopes', {}));
  if (scopes.ok === false) throw new Error(`document never hydrated: ${scopes.code || scopes.error}`);

  // Probe scope (also exercises the no-estimate bootstrap on fresh projects).
  const probe = await raw('create_scope', {
    label: `E2E Probe ${Date.now()}`, type: 'Panels',
    parameters: { panelWidth: '2', panelWidthUnit: 'ft', panelLength: '4', panelLengthUnit: 'ft' },
  });
  check('probe scope created with id', probe.ok !== false && probe.scope && probe.scope.id, JSON.stringify(probe).slice(0, 120));
  const scopeId = probe.scope && probe.scope.id;
  const probePage = Math.min(2, pageCount - 1);

  // --- geometry rejections ---
  const geometry = [
    ['bowtie self-intersecting area', 'create_area', { page: probePage, scopeId, points: [{ x: 0.2, y: 0.2 }, { x: 0.4, y: 0.4 }, { x: 0.4, y: 0.2 }, { x: 0.2, y: 0.4 }] }, 'self_intersecting_geometry'],
    ['collinear zero-area', 'create_area', { page: probePage, scopeId, points: [{ x: 0.2, y: 0.2 }, { x: 0.3, y: 0.2 }, { x: 0.4, y: 0.2 }] }, 'degenerate_geometry'],
    ['two-point area', 'create_area', { page: probePage, scopeId, points: [{ x: 0.2, y: 0.2 }, { x: 0.4, y: 0.4 }] }, 'invalid_geometry'],
    ['out-of-range coordinates', 'create_area', { page: probePage, scopeId, points: [{ x: -0.5, y: 0.2 }, { x: 1.7, y: 0.2 }, { x: 1.7, y: 0.9 }] }, 'coordinates_out_of_range'],
    ['out-of-range rect', 'create_cutout', { page: probePage, scopeId, rect: { left: -0.1, top: 0.2, right: 0.4, bottom: 0.5 } }, 'coordinates_out_of_range'],
    ['area on page 9999', 'create_area', { page: 9999, scopeId, points: [{ x: 0.2, y: 0.2 }, { x: 0.5, y: 0.2 }, { x: 0.5, y: 0.5 }] }, 'page_out_of_range'],
    ['area on negative page', 'create_area', { page: -3, scopeId, points: [{ x: 0.2, y: 0.2 }, { x: 0.5, y: 0.2 }, { x: 0.5, y: 0.5 }] }, 'page_out_of_range'],
  ];
  for (const [name, method, params, expected] of geometry) {
    const r = await raw(method, params);
    check(name, r.ok === false && (r.code === expected || r.errorCode === expected), r.code || r.error || 'ok:true');
  }

  // --- scale rejections ---
  const scale = [
    ['identical calibration points', { page: probePage, points: [{ x: 0.3, y: 0.3 }, { x: 0.3, y: 0.3 }], realFeet: 50 }, null],
    ['zero realFeet', { page: probePage, points: [{ x: 0.2, y: 0.03 }, { x: 0.7, y: 0.03 }], realFeet: 0 }, null],
    ['negative realFeet', { page: probePage, points: [{ x: 0.2, y: 0.03 }, { x: 0.7, y: 0.03 }], realFeet: -25 }, null],
    ['scale on page 9999', { page: 9999, points: [{ x: 0.2, y: 0.03 }, { x: 0.7, y: 0.03 }], realFeet: 100 }, 'page_out_of_range'],
    ['scale garbage realLength', { page: probePage, points: [{ x: 0.2, y: 0.07 }, { x: 0.7, y: 0.07 }], realLength: 'about tree fiddy' }, null],
  ];
  for (const [name, params, expected] of scale) {
    const r = await raw('set_scale', params);
    const pass = r.ok === false && (!expected || r.code === expected);
    check(`set_scale ${name}`, pass, r.code || r.error || 'ok:true');
  }

  // --- scope rejections ---
  let r = await raw('create_scope', { label: 'Mystery', type: 'Gibberish Zone' });
  check('unknown product type rejected', r.ok === false && r.code === 'unknown_product_type', r.code || 'ok:true');
  r = await raw('update_scope', { scopeId, type: 'Wibble' });
  check('update to unknown type rejected', r.ok === false && r.code === 'unknown_product_type', r.code || 'ok:true');
  r = await raw('delete_scope', { scopeId: 'no-such-scope', confirm: true, deleteManagedAnnotations: true });
  check('delete nonexistent scope', r.ok === false && r.code === 'scope_not_found', r.code || 'ok:true');
  r = await raw('delete_scope', { scopeId });
  check('delete without confirm', r.ok === false && r.code === 'confirmation_required', r.code || 'ok:true');

  // --- Custom Assembly typed fallback ---
  r = await raw('create_scope', { label: 'CA E2E Probe', type: 'Custom Assembly' });
  const caId = r.scope && r.scope.id;
  check('Custom Assembly typed', !!caId && r.scope.type === 'Custom Assembly', JSON.stringify(r.scope && r.scope.type));
  if (caId) {
    const calc = await raw('get_scope_calculation', { scopeId: caId });
    check('Custom Assembly manual calculation', calc.manualCalculation === true && calc.available === true, JSON.stringify(calc).slice(0, 100));
    await raw('delete_scope', { scopeId: caId, confirm: true, deleteManagedAnnotations: true });
  }

  // --- orientation rejections ---
  const orientation = [
    ['page+shape conflict', { page: probePage, scopeId, pageDirection: true, shapeUniqueName: 'x', points: [{ x: 0.1, y: 0.5 }, { x: 0.3, y: 0.5 }] }, 'direction_target_conflict'],
    ['scope+page conflict', { page: probePage, scopeId, scopeDirection: true, pageDirection: true, points: [{ x: 0.1, y: 0.5 }, { x: 0.3, y: 0.5 }] }, 'direction_target_conflict'],
    ['no target', { page: probePage, scopeId, points: [{ x: 0.1, y: 0.5 }, { x: 0.3, y: 0.5 }] }, 'direction_target_required'],
    ['zero-length direction', { page: probePage, scopeId, pageDirection: true, points: [{ x: 0.3, y: 0.5 }, { x: 0.3, y: 0.5 }] }, 'degenerate_geometry'],
    ['invalid duplicatePolicy', { page: probePage, scopeId, pageDirection: true, points: [{ x: 0.1, y: 0.5 }, { x: 0.3, y: 0.5 }], duplicatePolicy: 'maybe' }, 'invalid_duplicate_policy'],
  ];
  for (const [name, params, expected] of orientation) {
    const res = await raw('create_pattern_direction', params);
    check(`orientation ${name}`, res.ok === false && res.code === expected, res.code || 'ok:true');
  }

  // --- v2 propose-time validation (WS3 #07) ---
  const documents = (await query('documents')).documents || [];
  const realDoc = documents.length ? documents[0].id : 'no-doc';
  const proposeRejections = [
    ['empty estimate name', 'create_estimate', { name: '' }, 'RB_INVALID_VALUE'],
    ['ghost source estimate', 'copy_estimate', { sourceEstimateId: 'no-such', name: 'Ghost' }, 'RB_ESTIMATE_NOT_FOUND'],
    ['negative calibration', 'set_page_calibration', { documentId: realDoc, pageId: 'x', feetPerPdfPoint: -1 }, 'RB_INVALID_VALUE'],
    ['ghost page calibration', 'set_page_calibration', { documentId: realDoc, pageId: 'no-such-page', feetPerPdfPoint: 0.07 }, 'RB_PAGE_NOT_FOUND'],
    ['ghost document markup', 'create_markup', { documentId: 'no-such-doc', pageId: 'x', kind: 'area', geometry: {} }, 'RB_DOCUMENT_NOT_FOUND'],
    ['ghost markup update', 'update_markup', { markupId: 'no-such', geometry: {} }, 'RB_MARKUP_NOT_FOUND'],
    ['ghost scope specs', 'update_scope_specifications', { scopeId: 'no-such', specifications: {} }, 'RB_SCOPE_NOT_FOUND'],
    ['ghost calculation freeze', 'freeze_layout', { calculationId: 'no-such' }, 'RB_CALCULATION_NOT_FOUND'],
    ['ghost task message', 'submit_task_message', { taskId: 'no-such', content: 'hi' }, 'RB_TASK_NOT_FOUND'],
    ['ghost estimate scope', 'create_scope', { estimateId: 'no-such', label: 'X', scopeType: 'baffle' }, 'RB_ESTIMATE_NOT_FOUND'],
    ['unsupported command', 'nonexistent_command', { foo: 1 }, 'RB_COMMAND_UNSUPPORTED'],
    ['manual-only accept', 'accept_change_set', { changeSetId: 'x' }, 'RB_REVIEW_USER_ACTION_REQUIRED'],
    ['manual-only export', 'export_artifact', { artifactId: 'x' }, 'RB_REVIEW_USER_ACTION_REQUIRED'],
  ];
  const pendingBefore = ((await query('reviews', { limit: 100 })).reviews || []).filter(x => x.state === 'proposed').length;
  for (const [name, command, payload, expected] of proposeRejections) {
    const res = await raw('execute_command', { command, payload });
    check(`propose ${name}`, res.ok === false && (res.code === expected || res.errorCode === expected), res.code || res.errorCode || 'ok:true');
  }
  const pendingAfter = ((await query('reviews', { limit: 100 })).reviews || []).filter(x => x.state === 'proposed').length;
  check('no garbage proposals queued', pendingAfter === pendingBefore, `before=${pendingBefore} after=${pendingAfter}`);

  // --- FTS robustness ---
  const searchResult = await raw('execute_query', { query: 'search_project', parameters: { text: '"unbalanced (quote', limit: 3 } });
  check('FTS syntax-proof', searchResult.ok !== false && (!searchResult.data || !searchResult.data.errorCode), JSON.stringify(searchResult).slice(0, 100));

  // --- app liveness + cleanup ---
  const alive = await raw('get_state', {});
  check('bridge alive after sweep', !!alive.document, 'no state');
  if (scopeId) {
    const del = await raw('delete_scope', { scopeId, confirm: true, deleteManagedAnnotations: true });
    check('probe scope cleaned up', del.ok !== false, JSON.stringify(del).slice(0, 80));
  }

  const failed = checks.filter(c => !c.pass).length;
  process.stdout.write(`\n${checks.length - failed}/${checks.length} checks passed\n`);
  process.exit(failed ? 1 : 0);
}

main().catch(error => {
  process.stderr.write(`${error.stack || error}\n`);
  process.exit(2);
});
