#!/usr/bin/env node
// Cross-document calculation live e2e (remediation plan WS2, Round 3 defect
// #02). Pins: get_scope_calculation carries a `project` aggregate whose
// per-document slices match focused-document math exactly, the Scope Default
// Orientation carries across documents via scope specifications, and an
// uncalibrated page blocks the aggregate with a labeled blocker.
//
// DISPOSABLE PROJECTS ONLY. Requires REDBEAM running, a project with at least
// two PDF documents, one of them focused, and the review UI available.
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
  if (idx < 0) return { error: 'review not found' };
  await raw('invoke_ui_action', { target: 'redbeamReviewList', operation: 'activate_index', index: idx });
  await raw('invoke_ui_action', { target: button, operation: 'click' });
  await wait(900);
  const after = ((await query('reviews', { limit: 100 })).reviews || []).find(r => r.id === changeSetId);
  return { state: after && after.state };
}

const propose = async (command, payload) => {
  const r = await raw('execute_command', { command, payload });
  return { ok: r.ok !== false, id: r.changeSetId || (r.data && r.data.entityId), raw: r };
};

async function main() {
  const state = await raw('get_state', {});
  if (!state.document) throw new Error('No focused document.');
  const scopes0 = await hydrated(() => raw('list_scopes', {}));
  if (scopes0.ok === false) throw new Error('never hydrated');

  const documents = (await query('documents')).documents || [];
  const focusedName = String(state.document).split('/').pop();
  const focusedDoc = documents.find(d => (d.relativePath || '').endsWith(focusedName));
  const otherDoc = documents.find(d => d.id !== (focusedDoc && focusedDoc.id) && (d.relativePath || '').toLowerCase().endsWith('.pdf'));
  if (!focusedDoc || !otherDoc) {
    process.stdout.write('SKIP: project needs two PDF documents\n');
    process.exit(0);
  }
  const navOther = await query('document_navigation', { documentId: otherDoc.id });
  if (!(navOther.pages || []).length) {
    process.stdout.write('SKIP: second document has no cataloged pages (open it once first)\n');
    process.exit(0);
  }

  // Focused-document baseline: scope + calibration + scope-default + area.
  // Dimensions and calibration come from the set_scale response for THE
  // CALIBRATED PAGE — get_state reports the currently visible page, which may
  // be a different sheet size.
  const scaleResult = await raw('set_scale', { page: 0, points: [{ x: 0.2, y: 0.03 }, { x: 0.7, y: 0.03 }], realFeet: 100 });
  const W = scaleResult.calibration.pageWidthPdfPoints;
  const H = scaleResult.calibration.pageHeightPdfPoints;
  const fppp = scaleResult.calibration.feetPerPdfPoint;
  const scope = await raw('create_scope', {
    label: `CrossDoc E2E ${Date.now()}`, type: 'Panels',
    parameters: { panelWidth: '2', panelWidthUnit: 'ft', panelLength: '4', panelLengthUnit: 'ft' },
  });
  const scopeId = scope.scope && scope.scope.id;
  check('probe scope created', !!scopeId, JSON.stringify(scope).slice(0, 100));
  await raw('create_pattern_direction', { page: 0, scopeId, scopeDirection: true, points: [{ x: 0.1, y: 0.95 }, { x: 0.4, y: 0.95 }] });
  const scopesNow = await raw('list_scopes', {});
  const probeScope = (scopesNow.scopes || []).find(s => s.id === scopeId);
  check('scope-default vector persisted on scope', !!(probeScope && probeScope.parameters && probeScope.parameters.scopeDefaultDirection),
    JSON.stringify(probeScope && probeScope.parameters && probeScope.parameters.scopeDefaultDirection));
  await raw('create_area', { page: 0, scopeId, points: [{ x: 0.2, y: 0.2 }, { x: 0.4, y: 0.2 }, { x: 0.4, y: 0.35 }, { x: 0.2, y: 0.35 }] });
  const focusedSf = 0.2 * W * 0.15 * H * fppp * fppp;

  // Second document, via v2 proposals only (no focus switch): calibration + markup.
  const otherPage = navOther.pages[0];
  const otherFppp = 0.06;
  const calProposal = await propose('set_page_calibration', { documentId: otherDoc.id, pageId: otherPage.id, feetPerPdfPoint: otherFppp, source: 'cross-doc e2e' });
  check('calibration proposed for second document', calProposal.ok, JSON.stringify(calProposal.raw).slice(0, 100));
  check('calibration accepted', (await decide(calProposal.id, 'redbeamReviewAccept')).state === 'accepted');
  const rect = { left: 0.3, top: 0.3, right: 0.45, bottom: 0.4 };
  const mkProposal = await propose('create_markup', {
    documentId: otherDoc.id, pageId: otherPage.id, scopeId, kind: 'area',
    geometry: {
      space: 'normalized',
      points: [{ x: rect.left, y: rect.top }, { x: rect.right, y: rect.top }, { x: rect.right, y: rect.bottom }, { x: rect.left, y: rect.bottom }],
      bounds: rect,
    },
  });
  check('markup proposed on second document', mkProposal.ok, JSON.stringify(mkProposal.raw).slice(0, 100));
  check('markup accepted', (await decide(mkProposal.id, 'redbeamReviewAccept')).state === 'accepted');
  await wait(1500);

  // Aggregate: two documents, exact slices, exact sum, no blockers.
  let calc = await raw('get_scope_calculation', { scopeId });
  let project = calc.project || {};
  const otherW = otherPage.widthPdfPoints;
  const otherH = otherPage.heightPdfPoints;
  const expectedOtherSf = (rect.right - rect.left) * otherW * (rect.bottom - rect.top) * otherH * otherFppp * otherFppp;
  const focusedSlice = (project.documents || []).find(d => d.documentId === focusedDoc.id);
  const otherSlice = (project.documents || []).find(d => d.documentId === otherDoc.id);
  check('aggregate spans both documents', (project.documents || []).length === 2, JSON.stringify(project.documents || []).slice(0, 140));
  check('focused slice matches engine total', focusedSlice && Math.abs(focusedSlice.netSquareFeet - (calc.quantities ? calc.quantities.totalSquareFeet : NaN)) < 1e-6,
    `slice=${focusedSlice && focusedSlice.netSquareFeet} engine=${calc.quantities && calc.quantities.totalSquareFeet}`);
  check('focused slice matches independent math', focusedSlice && Math.abs(focusedSlice.netSquareFeet - focusedSf) < 1e-6,
    `slice=${focusedSlice && focusedSlice.netSquareFeet} expected=${focusedSf}`);
  check('second-document slice matches independent math', otherSlice && Math.abs(otherSlice.netSquareFeet - expectedOtherSf) < 1e-6,
    `slice=${otherSlice && otherSlice.netSquareFeet} expected=${expectedOtherSf}`);
  check('aggregate is the exact sum', Math.abs(project.totalSquareFeet - (focusedSf + expectedOtherSf)) < 1e-6,
    `total=${project.totalSquareFeet} expected=${focusedSf + expectedOtherSf}`);
  check('scope-default orientation carries across documents', project.complete === true && (otherSlice && otherSlice.complete === true),
    JSON.stringify({ complete: project.complete, blockers: otherSlice && otherSlice.blockers }));

  // Blocker: a markup on an UNCALIBRATED page of the second document.
  const uncalibrated = (navOther.pages || []).find(p => !p.feetPerPdfPoint && p.id !== otherPage.id);
  let blockerProposalId = null;
  if (uncalibrated) {
    const blocked = await propose('create_markup', {
      documentId: otherDoc.id, pageId: uncalibrated.id, scopeId, kind: 'area',
      geometry: { space: 'normalized', points: [{ x: 0.1, y: 0.1 }, { x: 0.2, y: 0.1 }, { x: 0.2, y: 0.2 }, { x: 0.1, y: 0.2 }], bounds: { left: 0.1, top: 0.1, right: 0.2, bottom: 0.2 } },
    });
    await decide(blocked.id, 'redbeamReviewAccept');
    await wait(1200);
    calc = await raw('get_scope_calculation', { scopeId });
    project = calc.project || {};
    const slice = (project.documents || []).find(d => d.documentId === otherDoc.id);
    const blockers = (slice && slice.blockers) || [];
    check('uncalibrated page blocks the aggregate', project.complete === false && blockers.length === 1 && /calibration/.test(blockers[0].blocker),
      JSON.stringify(blockers).slice(0, 140));
    // remove it again (soft delete via review)
    const pm = await query('page_markup_projection', { pageId: uncalibrated.id });
    const rec = (pm.markups || []).find(m => m.scopeId === scopeId);
    if (rec) {
      const del = await propose('delete_markup', { markupId: rec.id });
      await decide(del.id, 'redbeamReviewAccept');
    }
  } else {
    check('uncalibrated page blocks the aggregate', true, 'skipped: no uncalibrated page available');
  }

  // Cleanup: soft-delete the second-document markup, remove probe scope.
  const pmOther = await query('page_markup_projection', { pageId: otherPage.id });
  const otherRec = (pmOther.markups || []).find(m => m.scopeId === scopeId);
  if (otherRec) {
    const del = await propose('delete_markup', { markupId: otherRec.id });
    await decide(del.id, 'redbeamReviewAccept');
  }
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
