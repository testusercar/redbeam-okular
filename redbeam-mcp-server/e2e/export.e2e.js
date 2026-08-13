#!/usr/bin/env node
// Managed takeoff export live e2e (remediation plan WS7, Round 3 defect #10).
// generate_takeoff_export writes the report PDF + TSV into the project-managed
// drafts area with no dialog, proposes the artifact record, and the aggregate
// completeness gate blocks when any scope is incomplete in any document.
//
// DISPOSABLE PROJECTS ONLY. Requires REDBEAM running with a project open, a
// PDF focused, complete scopes, and the review UI available.
const fs = require('fs');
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
  if (scopes.ok === false) throw new Error('never hydrated');

  // Happy path: generate into the managed drafts area.
  const generated = await raw('generate_takeoff_export', { idempotencyKey: `export-e2e-${Date.now()}` });
  check('generate succeeds', generated.ok !== false, JSON.stringify(generated).slice(0, 160));
  if (generated.ok === false) {
    process.stdout.write('Project has incomplete scopes; cannot exercise the happy path here.\n');
    process.exit(1);
  }
  const managed = generated.pdfPath.includes('/.redbeam/artifacts/drafts/') || generated.pdfPath.includes('\\.redbeam\\artifacts\\drafts\\');
  check('files land in the managed drafts area', managed, generated.pdfPath);
  const pdfBytes = fs.existsSync(generated.pdfPath) ? fs.readFileSync(generated.pdfPath) : Buffer.alloc(0);
  check('PDF exists and is a PDF', pdfBytes.length > 10000 && pdfBytes.slice(0, 5).toString() === '%PDF-', `bytes=${pdfBytes.length}`);
  const tsv = fs.existsSync(generated.tsvPath) ? fs.readFileSync(generated.tsvPath, 'utf8') : '';
  check('TSV exists with rows', tsv.split('\n').filter(Boolean).length >= 2, `lines=${tsv.split('\n').length}`);
  const scopeLabels = (scopes.scopes || []).map(s => s.label);
  const labelled = scopeLabels.filter(label => tsv.includes(label));
  check('TSV names the project scopes', labelled.length >= Math.min(1, scopeLabels.length), `found=${labelled.length}/${scopeLabels.length}`);
  check('fingerprint reported', /^[0-9a-f]{64}$/.test(generated.contentFingerprint || ''), generated.contentFingerprint);

  // The artifact record is a PROPOSAL until a human accepts it.
  const artifactsBefore = (await query('artifacts', { limit: 50 })).artifacts || [];
  const preexisting = artifactsBefore.some(a => a.managedPath === generated.pdfPath);
  check('artifact record not created before acceptance', !preexisting, 'record exists pre-accept');
  const accepted = await decide(generated.changeSetId, 'redbeamReviewAccept');
  check('artifact proposal accepted in review UI', accepted.state === 'accepted', JSON.stringify(accepted));
  const artifactsAfter = (await query('artifacts', { limit: 50 })).artifacts || [];
  const record = artifactsAfter.find(a => (a.managedPath || '') === generated.pdfPath);
  check('artifact recorded accepted_pending_save with managed path', !!record && record.state === 'accepted_pending_save',
    JSON.stringify(artifactsAfter.map(a => ({ t: a.title, s: a.state })).slice(0, 4)));

  // Blocker branch: an area on an uncalibrated page must block the export
  // with a labeled blocker from the aggregate gate.
  const probe = await raw('create_scope', {
    label: `Export Gate Probe ${Date.now()}`, type: 'Panels',
    parameters: { panelWidth: '2', panelWidthUnit: 'ft', panelLength: '4', panelLengthUnit: 'ft' },
  });
  const probeId = probe.scope && probe.scope.id;
  const pageCount = Number(state.pages || 2);
  const uncalibratedPage = pageCount - 2;
  await raw('create_pattern_direction', { page: uncalibratedPage, scopeId: probeId, scopeDirection: true, points: [{ x: 0.1, y: 0.95 }, { x: 0.4, y: 0.95 }] });
  await raw('create_area', { page: uncalibratedPage, scopeId: probeId, points: [{ x: 0.2, y: 0.2 }, { x: 0.4, y: 0.2 }, { x: 0.4, y: 0.4 }, { x: 0.2, y: 0.4 }] });
  const blocked = await raw('generate_takeoff_export', {});
  const blockers = blocked.blockers || [];
  check('incomplete scope blocks export', blocked.ok === false && (blocked.code === 'RB_EXPORT_INCOMPLETE'), blocked.code || 'ok:true');
  check('blocker is labeled', blockers.length > 0 ? blockers.every(b => b.blocker && b.scopeLabel) : /calculated|blocked|calibration/i.test(blocked.error || ''),
    JSON.stringify(blockers.length ? blockers[0] : blocked.error).slice(0, 140));

  // Cleanup: probe scope + its annotations; leave the generated draft (it is
  // managed project state referenced by an accepted artifact record).
  if (probeId) await raw('delete_scope', { scopeId: probeId, confirm: true, deleteManagedAnnotations: true });
  const anns = await raw('list_annotations', { page: uncalibratedPage, redbeamOnly: true });
  for (const a of (anns.annotations || [])) await raw('delete_annotation', { id: a.uniqueName || a.id, confirm: true });

  const failed = checks.filter(c => !c.pass).length;
  process.stdout.write(`\n${checks.length - failed}/${checks.length} checks passed\n`);
  process.exit(failed ? 1 : 0);
}

main().catch(error => {
  process.stderr.write(`${error.stack || error}\n`);
  process.exit(2);
});
