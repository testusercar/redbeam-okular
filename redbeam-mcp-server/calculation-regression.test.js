#!/usr/bin/env node

const assert = require('assert');
const fs = require('fs');
const path = require('path');
const { tools } = require('./index');

const root = path.resolve(__dirname, '..');
const panelCpp = fs.readFileSync(path.join(root, 'part', 'redbeamscopepanel.cpp'), 'utf8');
const panelHeader = fs.readFileSync(path.join(root, 'part', 'redbeamscopepanel.h'), 'utf8');
const bridgeCpp = fs.readFileSync(path.join(root, 'part', 'redbeamautomationbridge.cpp'), 'utf8');

function tool(name) {
  const match = tools.find(candidate => candidate.name === name);
  assert(match, `Missing MCP tool: ${name}`);
  return match;
}

function assertCalculationStatus(status, expected) {
  assert.strictEqual(status.available, true);
  assert.strictEqual(status.complete, expected.complete);
  assert.strictEqual(status.hasMarkedPages, expected.totalPages > 0);
  assert.strictEqual(status.readyPages, expected.readyPages);
  assert.strictEqual(status.totalPages, expected.totalPages);
  assert.strictEqual(status.pages.length, expected.totalPages);

  const ready = status.pages.filter(page => page.status === 'ready');
  const blocked = status.pages.filter(page => page.status === 'blocked');
  assert.strictEqual(ready.length, expected.readyPages);
  assert.strictEqual(blocked.length, expected.totalPages - expected.readyPages);
  for (const page of blocked) {
    assert(page.blocker, `Blocked page ${page.pageNumber} must explain why it is blocked`);
  }
  if (expected.complete) {
    assert(status.quantities, 'Complete calculations must expose the shared quantity summary');
  } else {
    assert.strictEqual(status.quantities, undefined, 'Partial calculations must not expose misleading totals');
  }
}

function bodyBetween(source, start, end) {
  const startIndex = source.indexOf(start);
  assert(startIndex >= 0, `Missing source marker: ${start}`);
  const endIndex = source.indexOf(end, startIndex + start.length);
  assert(endIndex > startIndex, `Missing source marker after ${start}: ${end}`);
  return source.slice(startIndex, endIndex);
}

function main() {
  const calculationTool = tool('redbeam_get_scope_calculation');
  assert(calculationTool.inputSchema.required.includes('scopeId'));
  assert.match(calculationTool.description, /shared all-page calculation status/i);

  assert.match(panelHeader, /QJsonObject\s+scopeCalculationStatus\s*\(\s*const QString &scopeId\s*\)\s*const\s*;/);
  assert.match(bridgeCpp, /m_redbeamScopePanel->scopeCalculationStatus\(scope\.id\)/);

  // Cutouts must be removed from material area, never added to it. QPainterPath::toFillPolygons()
  // drops the reverse winding that subtracted() gives an opening, so a signed sum over its output
  // adds every cutout: an area with one opening reported gross + opening instead of gross - opening,
  // while the panel layout deducted it. Pin the nesting-depth classification that replaced it.
  const pathArea = bodyBetween(panelCpp, 'static double redbeamPathAreaPdfPointsSquared', 'static double redbeamPathPerimeterPdfPoints');
  assert.doesNotMatch(
    pathArea,
    /\.toFillPolygons\(\)/,
    'Material area must not be summed over toFillPolygons(); it does not preserve cutout winding and openings get added',
  );
  assert.match(
    pathArea,
    /redbeamPathBoundaryPolygons\(path\)/,
    'Material area must classify real subpath boundaries, not fill polygons',
  );
  assert.match(
    pathArea,
    /depth\s*%\s*2\s*==\s*0\s*\)\s*\?\s*magnitude\s*:\s*-magnitude/,
    'Even nesting depth is material and odd nesting depth is an opening',
  );
  assert.match(
    pathArea,
    /const QPointF probe = polygon\.first\(\);/,
    'Nesting must be probed with a vertex: an outer ring\'s interior point can fall inside its own hole',
  );

  // A self-intersecting outline encloses an ambiguous area, and when its lobes are unequal the
  // shoelace sum is non-zero, so it would otherwise be accepted with a wrong quantity.
  assert.match(bridgeCpp, /static bool polygonSelfIntersects\s*\(/);
  assert.match(bridgeCpp, /self_intersecting_geometry/);
  const areaCreate = bodyBetween(bridgeCpp, 'const double areaPdf = polygonAreaPdfPointsSquared', 'const double scale = feetPerPdfPoint');
  assert(
    areaCreate.indexOf('polygonSelfIntersects') < areaCreate.indexOf('degenerate_geometry'),
    'The crossing check must run before the zero-area check so unequal lobes cannot pass silently',
  );

  // The project row's colour column is authoritative; seeding from type defaults always populates
  // scopeColor, so an emptiness test never falls through and the real colour is discarded.
  const loadProjectScopes = bodyBetween(panelCpp, 'void RedbeamScopeStore::loadProjectScopes', 'QString RedbeamScopeStore::projectScopeType');
  assert.match(loadProjectScopes, /const QString projectColor = object\.value\(QStringLiteral\("color"\)\)/);
  assert.doesNotMatch(
    loadProjectScopes,
    /if \(scope\.parameters\.value\(QStringLiteral\("scopeColor"\)\)\.toString\(\)\.isEmpty\(\)\)/,
    'Scope colour must not be resolved by testing an always-populated default for emptiness',
  );

  const resultStruct = bodyBetween(panelCpp, 'struct RedbeamScopeLayoutResult', 'static bool redbeamShouldShowOverflowSegment');
  assert.match(resultStruct, /!areaPages\.isEmpty\(\)/);
  assert.match(resultStruct, /layouts\.size\(\)\s*==\s*areaPages\.size\(\)/);
  assert.match(resultStruct, /pageBlockers\.isEmpty\(\)/);

  assertCalculationStatus(
    {
      available: true,
      complete: true,
      hasMarkedPages: true,
      readyPages: 2,
      totalPages: 2,
      pages: [
        { pageIndex: 0, pageNumber: 1, pageLabel: 'CP-01', status: 'ready', blocker: '' },
        { pageIndex: 1, pageNumber: 2, pageLabel: 'CP-02', status: 'ready', blocker: '' },
      ],
      quantities: { productType: 'Panels', totalSquareFeet: 200, primaryStockCount: 25 },
    },
    { complete: true, readyPages: 2, totalPages: 2 },
  );

  assertCalculationStatus(
    {
      available: true,
      complete: false,
      hasMarkedPages: true,
      readyPages: 1,
      totalPages: 2,
      pages: [
        { pageIndex: 0, pageNumber: 1, pageLabel: 'CP-01', status: 'ready', blocker: '' },
        { pageIndex: 1, pageNumber: 2, pageLabel: 'CP-02', status: 'blocked', blocker: 'set scale/calibration' },
      ],
    },
    { complete: false, readyPages: 1, totalPages: 2 },
  );

  // A ready page after a blocked middle page must not make the scope look
  // complete or expose a partial rollup.
  assertCalculationStatus(
    {
      available: true,
      complete: false,
      hasMarkedPages: true,
      readyPages: 2,
      totalPages: 3,
      pages: [
        { pageIndex: 0, pageNumber: 1, pageLabel: 'CP-01', status: 'ready', blocker: '' },
        { pageIndex: 1, pageNumber: 2, pageLabel: 'CP-02', status: 'blocked', blocker: 'add an Orientation' },
        { pageIndex: 2, pageNumber: 3, pageLabel: 'CP-03', status: 'ready', blocker: '' },
      ],
    },
    { complete: false, readyPages: 2, totalPages: 3 },
  );

  const statusBody = bodyBetween(
    panelCpp,
    'QJsonObject RedbeamScopePanel::scopeCalculationStatus',
    'bool RedbeamScopePanel::isAreaTakeoffConversionCandidate',
  );
  assert.match(statusBody, /if\s*\(\s*calculation\.isComplete\(\)\s*\)/);
  assert.match(statusBody, /redbeamQuantitySummaryForLayouts\(calculation\.layouts\)/);
  assert.match(statusBody, /quantities\[QStringLiteral\("primaryStockCount"\)\]/);
  assert(
    statusBody.indexOf('if (calculation.isComplete())') < statusBody.indexOf('redbeamQuantitySummaryForLayouts(calculation.layouts)'),
    'MCP quantities must remain behind the complete-scope guard',
  );

  const productFieldContract = {
    Panels: {
      primaryStockCount: 11,
      panelCount: 11,
      baffleStockCount: 0,
      plankCount: 0,
      trimPieces: 44,
      connectors: 0,
      endCaps: 0,
      joiners: 0,
    },
    Baffle: {
      primaryStockCount: 22,
      panelCount: 0,
      baffleStockCount: 22,
      plankCount: 0,
      trimPieces: 0,
      connectors: 55,
      endCaps: 66,
      joiners: 77,
    },
    Planks: {
      primaryStockCount: 33,
      panelCount: 0,
      baffleStockCount: 0,
      plankCount: 33,
      trimPieces: 44,
      connectors: 0,
      endCaps: 0,
      joiners: 0,
    },
    'Baffle Cassette': {
      primaryStockCount: 22,
      panelCount: 0,
      baffleStockCount: 22,
      plankCount: 0,
      trimPieces: 0,
      connectors: 55,
      endCaps: 0,
      joiners: 77,
    },
  };
  assert.strictEqual(productFieldContract.Baffle.plankCount, 0);
  assert.strictEqual(productFieldContract.Panels.baffleStockCount, 0);
  assert.strictEqual(productFieldContract.Planks.panelCount, 0);
  assert.strictEqual(productFieldContract['Baffle Cassette'].endCaps, 0);
  assert.match(statusBody, /const bool isPanels = productType == QStringLiteral\("Panels"\)/);
  assert.match(statusBody, /const bool isBaffle = productType == QStringLiteral\("Baffle"\)/);
  assert.match(statusBody, /const bool isPlanks = productType == QStringLiteral\("Planks"\)/);
  assert.match(statusBody, /const bool isBaffleCassette = productType == QStringLiteral\("Baffle Cassette"\)/);
  assert.match(statusBody, /"panelCount"\)\] = isPanels \? summary\.panelCount : 0/);
  assert.match(statusBody, /"baffleStockCount"\)\] = \(isBaffle \|\| isBaffleCassette\) \? summary\.fullLengthEquivalentBaffles : 0/);
  assert.match(statusBody, /"plankCount"\)\] = isPlanks \? summary\.plankCount : 0/);
  assert.match(statusBody, /"trimPieces"\)\] = \(isPanels \|\| isPlanks\) \? summary\.perimeterTrimPieces : 0/);
  assert.match(statusBody, /"connectors"\)\] = \(isBaffle \|\| isBaffleCassette\) \? redbeamRoundUpQuantity\(summary\.uniqueConnectorCount\) : 0/);
  assert.match(statusBody, /"endCaps"\)\] = isBaffle \? redbeamRoundUpQuantity\(summary\.endCapCount\) : 0/);
  assert.match(statusBody, /"joiners"\)\] = \(isBaffle \|\| isBaffleCassette\) \? redbeamRoundUpQuantity\(summary\.joinerCount\) : 0/);

  const exportBody = bodyBetween(
    panelCpp,
    'static RedbeamTakeoffExport::Package redbeamBuildTakeoffExportPackage',
    'void RedbeamScopePanel::exportTakeoffPackage',
  );
  assert.match(exportBody, /redbeamQuantitySummaryForLayouts\(calculation\.layouts\)/);
  assert.match(exportBody, /No total is shown because this scope is incomplete/);
  assert.match(exportBody, /calculation\.hasAreaPages\(\)\s*&&\s*!calculation\.isComplete\(\)/);
  assert.match(exportBody, /Withheld: scope incomplete/);
  assert(
    exportBody.indexOf('calculation.hasAreaPages() && !calculation.isComplete()') < exportBody.indexOf('} else if (computed)'),
    'Even internal export-package construction must withhold every numeric page row while a scope is incomplete',
  );

  const quantityTableBody = bodyBetween(
    panelCpp,
    'void RedbeamScopePanel::refreshQuantityTable',
    'QString RedbeamScopePanel::quantityClipboardText',
  );
  assert.match(quantityTableBody, /if\s*\(\s*!calculation\.isComplete\(\)\s*\)/);
  assert.match(quantityTableBody, /redbeamQuantitySummaryForLayouts\(layouts\)/);
  assert(
    quantityTableBody.indexOf('if (!calculation.isComplete())') < quantityTableBody.indexOf('redbeamQuantitySummaryForLayouts(layouts)'),
    'The sidebar must return before calculating any visible partial quantity',
  );

  const clipboardBody = bodyBetween(
    panelCpp,
    'QString RedbeamScopePanel::quantityClipboardText',
    'struct RedbeamExportColumnPlan',
  );
  assert.match(clipboardBody, /if\s*\(\s*!calculation\.isComplete\(\)\s*\)/);
  assert(
    clipboardBody.indexOf('if (!calculation.isComplete())') < clipboardBody.indexOf('redbeamQuantitySummaryForLayouts(layouts)'),
    'Clipboard quantities must return before calculating any partial quantity',
  );

  const duplicatePolicy = tool('redbeam_create_pattern_direction').inputSchema.properties.duplicatePolicy;
  assert.deepStrictEqual(duplicatePolicy.enum, ['replace', 'reject']);
  assert.match(panelCpp, /pageDefaultDirectionCount\s*>\s*1/);
  assert.match(panelCpp, /multiple Page Orientations are present/);
  assert.match(panelCpp, /scopeDefaultDirectionCount\s*>\s*1/);
  assert.match(panelCpp, /multiple Scope Default Orientations are present/);
  assert.match(panelCpp, /areaDirectionCount\s*>\s*1/);
  assert.match(panelCpp, /multiple Area Orientations target the same Area/);

  assert.match(
    panelCpp,
    /return QStringLiteral\("page:%1:area:%2"\)\.arg\(directionName,\s*areaName\)/,
    'Page-default orientation grouping must remain area-specific for disconnected rooms',
  );
  assert.match(
    panelCpp,
    /return QStringLiteral\("scope:%1:area:%2"\)\.arg\(directionName,\s*areaName\)/,
    'Scope-default orientation grouping must remain area-specific for disconnected rooms and pages',
  );

  const aggregateBody = bodyBetween(
    panelCpp,
    'static RedbeamQuantitySummary redbeamQuantitySummaryForLayouts',
    'static QString redbeamPanelQuantityDetail',
  );
  const perLayoutBody = bodyBetween(
    panelCpp,
    'static RedbeamQuantitySummary redbeamQuantitySummaryForLayout',
    'static RedbeamQuantitySummary redbeamQuantitySummaryForLayouts',
  );
  assert.match(
    perLayoutBody,
    /const int primaryStockCount = redbeamOrderStockPieceCount\(stockFractions\);[\s\S]*if \(layout\.productType == QStringLiteral\("Planks"\)\)[\s\S]*summary\.plankCount = primaryStockCount;[\s\S]*else[\s\S]*summary\.fullLengthEquivalentBaffles = primaryStockCount;/,
    'Per-page summaries must assign stock to the product-specific field instead of aliasing baffles and planks',
  );
  assert.match(
    aggregateBody,
    /const int primaryStockCount = redbeamOrderStockPieceCount\(stockFractions\);[\s\S]*if \(productType == QStringLiteral\("Planks"\)\)[\s\S]*summary\.plankCount = primaryStockCount;[\s\S]*else[\s\S]*summary\.fullLengthEquivalentBaffles = primaryStockCount;/,
    'All-page summaries must assign stock to the product-specific field instead of aliasing baffles and planks',
  );
  assert.doesNotMatch(panelCpp, /summary\.plankCount\s*=\s*summary\.fullLengthEquivalentBaffles/);
  const aggregateLoopEnd = aggregateBody.indexOf('if (summary.perimeterTrimPieces < 0)');
  assert(aggregateLoopEnd > 0, 'Shared aggregation loop must retain an identifiable end');
  assert(
    aggregateBody.indexOf('QList<double> stockFractions;') < aggregateBody.indexOf('for (const RedbeamComputedLayout &layout : layouts)'),
    'Stock fractions must be pooled once outside the per-page loop',
  );
  assert(
    !aggregateBody.slice(0, aggregateLoopEnd).includes('redbeamOrderStockPieceCount(stockFractions)'),
    'Stock must not be rounded independently inside the per-page loop',
  );
  assert(
    aggregateBody.slice(aggregateLoopEnd).includes('redbeamOrderStockPieceCount(stockFractions)'),
    'Pooled stock must be rounded only after every page has contributed',
  );
  assert.match(
    aggregateBody,
    /uniqueConnectorPoints\.insert\(QStringLiteral\("%1:%2"\)\.arg\(layout\.page\)/,
    'Identical connector coordinates on different pages must remain distinct',
  );

  const publicExportBody = bodyBetween(
    panelCpp,
    'void RedbeamScopePanel::exportTakeoffPackage',
    'void RedbeamScopePanel::refreshMarkupTable',
  );
  assert.match(publicExportBody, /calculation\.hasAreaPages\(\)\s*&&\s*!calculation\.isComplete\(\)/);
  assert(
    publicExportBody.indexOf('if (!incompleteScopes.isEmpty())') < publicExportBody.indexOf('redbeamBuildTakeoffExportPackage'),
    'The public export path must stop before package construction when any source scope is incomplete',
  );

  process.stdout.write('Redbeam calculation regression contract tests passed.\n');
  process.exit(0);
}

main();
