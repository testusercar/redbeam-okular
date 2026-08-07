#!/usr/bin/env node

const assert = require('assert');
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..');
const panelCpp = fs.readFileSync(path.join(root, 'okular-redbeam', 'part', 'redbeamscopepanel.cpp'), 'utf8');
const panelHeader = fs.readFileSync(path.join(root, 'okular-redbeam', 'part', 'redbeamscopepanel.h'), 'utf8');
const bridgeCpp = fs.readFileSync(path.join(root, 'okular-redbeam', 'part', 'redbeamautomationbridge.cpp'), 'utf8');

function bodyBetween(source, start, end) {
  const startIndex = source.indexOf(start);
  assert(startIndex >= 0, `Missing source marker: ${start}`);
  const endIndex = source.indexOf(end, startIndex + start.length);
  assert(endIndex > startIndex, `Missing source marker after ${start}: ${end}`);
  return source.slice(startIndex, endIndex);
}

function ordered(source, earlier, later, message) {
  const earlierIndex = source.indexOf(earlier);
  const laterIndex = source.indexOf(later);
  assert(earlierIndex >= 0, `Missing earlier source marker: ${earlier}`);
  assert(laterIndex >= 0, `Missing later source marker: ${later}`);
  assert(earlierIndex < laterIndex, message);
}

function main() {
  assert.match(
    panelHeader,
    /bool\s+removeManagedAnnotations\s*\(\s*const QList<QPair<int,\s*QString>> &targets,\s*int \*removedCount = nullptr\s*\)\s*;/,
  );
  assert.match(panelHeader, /void\s+updateAreaChildBindingsAndCascadeDeletes\s*\(\s*bool allowWhileSuspended = false\s*\)\s*;/);

  const removalBody = bodyBetween(
    panelCpp,
    'bool RedbeamScopePanel::removeManagedAnnotations',
    'QString RedbeamScopePanel::areaTakeoffConversionUnavailableReason',
  );
  ordered(
    removalBody,
    'if (matchCount != 1',
    'm_suspendingManagedAnnotationRefresh = true',
    'Every exact target must be uniquely validated before the deletion transaction starts',
  );
  const suspensionStart = removalBody.indexOf('m_suspendingManagedAnnotationRefresh = true');
  const removal = removalBody.indexOf('m_document->removePageAnnotation', suspensionStart);
  const postcondition = removalBody.indexOf('for (const auto &target : targets)', removal);
  const cascade = removalBody.indexOf('updateAreaChildBindingsAndCascadeDeletes(true)', postcondition);
  const finalBaseline = removalBody.indexOf('m_lastKnownManagedAnnotationCount = remainingManagedAnnotations', cascade);
  const suspensionEnd = removalBody.lastIndexOf('m_suspendingManagedAnnotationRefresh = wasSuspendingManagedAnnotationRefresh');
  const finalRefresh = removalBody.indexOf('refreshScopeViews()', suspensionEnd);
  assert(
    suspensionStart >= 0
      && suspensionStart < removal
      && removal < postcondition
      && postcondition < cascade
      && cascade < finalBaseline
      && finalBaseline < suspensionEnd
      && suspensionEnd < finalRefresh,
    'Explicit removal must run as suspend -> remove -> verify -> cascade -> recount -> resume -> persist',
  );
  assert.match(
    removalBody.slice(postcondition, cascade),
    /m_suspendingManagedAnnotationRefresh = wasSuspendingManagedAnnotationRefresh;[\s\S]*return false;/,
    'A failed postcondition must restore the prior suspension state without lowering the recovery baseline',
  );

  const refreshBody = bodyBetween(
    panelCpp,
    'void RedbeamScopePanel::refreshScopeViews',
    'void RedbeamScopePanel::updateAreaChildBindingsAndCascadeDeletes',
  );
  assert.match(refreshBody, /m_lastKnownManagedAnnotationCount\s*>\s*0/);
  assert.match(refreshBody, /if\s*\(\s*liveManagedCount\s*==\s*0\s*\)[\s\S]*restoreManagedAnnotations\(\)[\s\S]*return\s*;/);
  ordered(
    refreshBody,
    'restoreManagedAnnotations()',
    'updateAreaChildBindingsAndCascadeDeletes()',
    'Unexpected all-zero loss must restore before any new state can be persisted',
  );
  ordered(
    refreshBody,
    'updateAreaChildBindingsAndCascadeDeletes()',
    'persistManagedAnnotations()',
    'Normal refresh must finish Area-child cascades before persistence',
  );

  const cascadeBody = bodyBetween(
    panelCpp,
    'void RedbeamScopePanel::updateAreaChildBindingsAndCascadeDeletes',
    'void RedbeamScopePanel::addScope',
  );
  assert.match(cascadeBody, /\(\s*m_suspendingManagedAnnotationRefresh\s*&&\s*!allowWhileSuspended\s*\)/);
  assert.match(cascadeBody, /m_document->removePageAnnotation\(ref\.page,\s*ref\.annotation\)/);

  const persistenceBody = bodyBetween(
    panelCpp,
    'void RedbeamScopePanel::persistManagedAnnotations',
    'void RedbeamScopePanel::restoreManagedAnnotations',
  );
  assert.match(
    persistenceBody,
    /annotationsArray\.isEmpty\(\)\s*&&\s*m_lastKnownManagedAnnotationCount\s*>\s*0[\s\S]*persist-managed skipped-zero[\s\S]*return\s*;/,
    'The accidental-loss zero-write guard must remain intact',
  );

  const deleteAnnotationStart = bridgeCpp.indexOf('QJsonObject RedbeamAutomationBridge::deleteAnnotation');
  assert(deleteAnnotationStart >= 0, 'Missing bridge deleteAnnotation implementation');
  const deleteAnnotationBody = bridgeCpp.slice(deleteAnnotationStart);
  assert.match(deleteAnnotationBody, /RedbeamScopePanel::isManagedAnnotationForPersistence\(annotation\)/);
  assert.match(deleteAnnotationBody, /m_redbeamScopePanel->removeManagedAnnotation\(pageIndex,\s*id\)/);
  assert.match(deleteAnnotationBody, /object\[QStringLiteral\("ok"\)\]\s*=\s*removed/);

  const deleteScopeBody = bodyBetween(
    bridgeCpp,
    'QJsonObject RedbeamAutomationBridge::deleteScope',
    'QJsonObject RedbeamAutomationBridge::createArea',
  );
  assert.match(deleteScopeBody, /m_redbeamScopePanel->removeManagedAnnotations\(managedTargets,\s*&removedManagedAnnotations\)/);
  ordered(
    deleteScopeBody,
    'removeManagedAnnotations(managedTargets, &removedManagedAnnotations)',
    'removeScope(scope.id)',
    'A scope must remain present if its requested managed-annotation batch cannot be verified as deleted',
  );

  assert.match(
    panelCpp,
    /uniqueName\.startsWith\(QStringLiteral\("redbeam-calibration"\)\)/,
    'Calibration annotations must use the managed explicit-deletion lifecycle',
  );

  process.stdout.write('Redbeam explicit deletion lifecycle regression checks passed.\n');
  process.exit(0);
}

main();
