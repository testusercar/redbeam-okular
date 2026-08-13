#!/usr/bin/env node
// Markup-materialization live e2e (remediation plan WS1, Round 3 defect #01).
// Full loop: propose a markup over the bridge -> accept in the review UI ->
// the annotation materializes on the canvas with a scope-attributed canonical
// uniqueName -> the desktop calculation includes it exactly -> propose delete
// -> accept -> the canvas and the calculation return to baseline.
//
// DISPOSABLE PROJECTS ONLY: calibrates a page and creates/deletes scopes and
// markups. Requires REDBEAM running with a project open, a multi-page PDF
// focused, and the review UI available.
const { raw, query, wait, hydrated } = require('./bridge');

const checks = [];
const check = (name, pass, detail) => {
  checks.push({ name, pass: !!pass });
  process.stdout.write(`${pass ? 'PASS' : 'FAIL'} ${name}${pass ? '' : ` — ${String(detail).slice(0, 160)}`}\n`);
};

async function decide(changeSetId, button) {
  await wait(800);
  const reviews = (await query('reviews', { limit: 100 })).reviews || [];
  const idx = reviews.findIndex(r => r.id === changeSetId && r.state === 'proposed');
  if (idx < 0) return { error: 'review not found/proposed' };
  await raw('invoke_ui_action', { target: 'redbeamReviewList', operation: 'activate_index', index: idx });
  await raw('invoke_ui_action', { target: button, operation: 'click' });
  await wait(900);
  const after = ((await query('reviews', { limit: 100 })).reviews || []).find(r => r.id === changeSetId);
  return { state: after && after.state };
}

async function main() {
  const state = await raw('get_state', {});
  if (!state.document) throw new Error('No focused document.');
  const scopes = await hydrated(() => raw('list_scopes', {}));
  if (scopes.ok === false) throw new Error('document never hydrated');

  const page = 0;

  // Baseline scope with calibration + orientation + one v1 area. Dimensions
  // and calibration come from the set_scale response for the calibrated page —
  // get_state reports the currently visible page, which may differ.
  const scaleResult = await raw('set_scale', { page, points: [{ x: 0.2, y: 0.03 }, { x: 0.7, y: 0.03 }], realFeet: 100 });
  const W = scaleResult.calibration.pageWidthPdfPoints;
  const H = scaleResult.calibration.pageHeightPdfPoints;
  const fppp = scaleResult.calibration.feetPerPdfPoint;
  const scope = await raw('create_scope', {
    label: `Materialization E2E ${Date.now()}`, type: 'Panels',
    parameters: { panelWidth: '2', panelWidthUnit: 'ft', panelLength: '4', panelLengthUnit: 'ft' },
  });
  const scopeId = scope.scope && scope.scope.id;
  check('baseline scope created', !!scopeId, JSON.stringify(scope).slice(0, 100));
  await raw('create_pattern_direction', { page, scopeId, scopeDirection: true, points: [{ x: 0.1, y: 0.95 }, { x: 0.4, y: 0.95 }] });
  const v1area = await raw('create_area', { page, scopeId, points: [{ x: 0.2, y: 0.2 }, { x: 0.4, y: 0.2 }, { x: 0.4, y: 0.35 }, { x: 0.2, y: 0.35 }] });
  check('baseline v1 area created', v1area.ok !== false, JSON.stringify(v1area).slice(0, 80));
  let calc = await raw('get_scope_calculation', { scopeId });
  const baselineSf = calc.quantities && calc.quantities.totalSquareFeet;
  check('baseline calc complete', calc.complete === true && baselineSf > 0, JSON.stringify(calc).slice(0, 120));

  // v2 markup: propose over the bridge, accept in the review UI.
  const documents = (await query('documents')).documents || [];
  const focusedName = String(state.document).split('/').pop();
  const doc = documents.find(d => (d.relativePath || '').endsWith(focusedName)) || documents[0];
  const nav = await query('document_navigation', { documentId: doc.id });
  const pageRecord = (nav.pages || []).find(p => p.pageNumber === page);
  const rect = { left: 0.55, top: 0.55, right: 0.7, bottom: 0.65 };
  const proposal = await raw('execute_command', {
    command: 'create_markup',
    payload: {
      documentId: doc.id, pageId: pageRecord.id, scopeId, kind: 'area',
      geometry: {
        space: 'normalized',
        points: [{ x: rect.left, y: rect.top }, { x: rect.right, y: rect.top }, { x: rect.right, y: rect.bottom }, { x: rect.left, y: rect.bottom }],
        bounds: rect,
      },
      style: { color: '#E4572E' },
      content: { label: 'materialization e2e probe' },
    },
  });
  const changeSetId = proposal.changeSetId || (proposal.data && proposal.data.entityId);
  check('markup proposed', proposal.ok !== false && !!changeSetId, JSON.stringify(proposal).slice(0, 100));
  const accepted = await decide(changeSetId, 'redbeamReviewAccept');
  check('markup accepted in review UI', accepted.state === 'accepted', JSON.stringify(accepted));
  await wait(1500);

  // The annotation must exist with a scope-attributed canonical name...
  const anns = await raw('list_annotations', { page, redbeamOnly: true });
  const materialized = (anns.annotations || []).find(a => (a.uniqueName || '').startsWith(`redbeam-area-mcp-scope-${scopeId}-`) && !(a.uniqueName || '').includes(v1area.annotation.uniqueName));
  check('materialized with canonical scope-attributed name', !!materialized, JSON.stringify((anns.annotations || []).map(a => a.uniqueName)).slice(0, 200));

  // ...and the desktop calculation must include it exactly.
  const expectedDelta = ((rect.right - rect.left) * W) * ((rect.bottom - rect.top) * H) * fppp * fppp;
  calc = await raw('get_scope_calculation', { scopeId });
  const withMarkupSf = calc.quantities && calc.quantities.totalSquareFeet;
  check('calculation includes accepted markup exactly', Math.abs(withMarkupSf - (baselineSf + expectedDelta)) < 1e-6,
    `baseline=${baselineSf} +${expectedDelta} expected=${baselineSf + expectedDelta} got=${withMarkupSf}`);

  // MCP-authored content must survive the canvas sync untouched.
  const pm = await query('page_markup_projection', { pageId: pageRecord.id });
  const record = (pm.markups || []).find(m => (m.content || {}).label === 'materialization e2e probe');
  check('foreign content preserved after sync', !!record, JSON.stringify((pm.markups || []).map(m => m.content)).slice(0, 160));

  // Soft-delete via review: annotation leaves the canvas, totals return.
  if (record) {
    const del = await raw('execute_command', { command: 'delete_markup', payload: { markupId: record.id } });
    const delDecision = await decide(del.changeSetId || (del.data && del.data.entityId), 'redbeamReviewAccept');
    check('delete accepted', delDecision.state === 'accepted', JSON.stringify(delDecision));
    await wait(1500);
    const after = await raw('list_annotations', { page, redbeamOnly: true });
    const stillThere = (after.annotations || []).some(a => (a.uniqueName || '').endsWith(record.id));
    check('deleted markup left the canvas', !stillThere, JSON.stringify((after.annotations || []).map(a => a.uniqueName)).slice(0, 160));
    calc = await raw('get_scope_calculation', { scopeId });
    check('calculation returned to baseline', Math.abs((calc.quantities && calc.quantities.totalSquareFeet) - baselineSf) < 1e-6,
      `got=${calc.quantities && calc.quantities.totalSquareFeet} baseline=${baselineSf}`);
  }

  // Cleanup.
  const del = await raw('delete_scope', { scopeId, confirm: true, deleteManagedAnnotations: true });
  check('cleanup', del.ok !== false, JSON.stringify(del).slice(0, 80));

  const failed = checks.filter(c => !c.pass).length;
  process.stdout.write(`\n${checks.length - failed}/${checks.length} checks passed\n`);
  process.exit(failed ? 1 : 0);
}

main().catch(error => {
  process.stderr.write(`${error.stack || error}\n`);
  process.exit(2);
});
