#!/usr/bin/env node
const assert = require('assert');
const path = require('path');
const { spawn } = require('child_process');

const expectedDocument = process.argv[2] ? path.resolve(process.argv[2]) : '';
if (!expectedDocument) {
  process.stderr.write('Usage: node live-e2e.js <disposable-multipage.pdf>\n');
  process.exit(2);
}

const wait = ms => new Promise(resolve => setTimeout(resolve, ms));

class McpClient {
  constructor() {
    this.nextId = 1;
    this.pending = new Map();
    this.stderr = '';
    this.stdoutBuffer = '';
    this.process = spawn(process.execPath, [path.join(__dirname, 'index.js')], {
      cwd: __dirname,
      stdio: ['pipe', 'pipe', 'pipe'],
      windowsHide: true,
    });
    this.process.stdout.setEncoding('utf8');
    this.process.stderr.setEncoding('utf8');
    this.process.stdout.on('data', chunk => this.handleStdout(chunk));
    this.process.stderr.on('data', chunk => {
      this.stderr += chunk;
    });
    this.process.on('exit', code => {
      for (const { reject } of this.pending.values()) {
        reject(new Error(`MCP server exited with code ${code}: ${this.stderr}`));
      }
      this.pending.clear();
    });
  }

  handleStdout(chunk) {
    this.stdoutBuffer += chunk;
    while (true) {
      const newline = this.stdoutBuffer.indexOf('\n');
      if (newline < 0) return;
      const line = this.stdoutBuffer.slice(0, newline).trim();
      this.stdoutBuffer = this.stdoutBuffer.slice(newline + 1);
      if (!line) continue;
      const message = JSON.parse(line);
      if (!Object.prototype.hasOwnProperty.call(message, 'id')) continue;
      const pending = this.pending.get(message.id);
      if (!pending) continue;
      this.pending.delete(message.id);
      if (message.error) pending.reject(new Error(message.error.message || JSON.stringify(message.error)));
      else pending.resolve(message.result);
    }
  }

  request(method, params = {}) {
    const id = this.nextId++;
    const payload = `${JSON.stringify({ jsonrpc: '2.0', id, method, params })}\n`;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`Timed out waiting for MCP method ${method}`));
      }, 45000);
      this.pending.set(id, {
        resolve: value => {
          clearTimeout(timer);
          resolve(value);
        },
        reject: error => {
          clearTimeout(timer);
          reject(error);
        },
      });
      this.process.stdin.write(payload);
    });
  }

  async initialize() {
    await this.request('initialize', { protocolVersion: '2024-11-05', capabilities: {}, clientInfo: { name: 'redbeam-live-e2e', version: '1.0.0' } });
    this.process.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', method: 'notifications/initialized', params: {} })}\n`);
  }

  async callTool(name, args = {}) {
    const result = await this.request('tools/call', { name, arguments: args });
    if (result?.isError) {
      const details = result.structuredContent || {};
      const error = new Error(details.error || details.message || result.content?.[0]?.text || `${name} failed`);
      error.code = details.code;
      error.details = details;
      throw error;
    }
    return result?.structuredContent || {};
  }

  close() {
    if (!this.process.killed) this.process.kill();
  }
}

async function retryHydrated(operation, label, timeoutMs = 45000) {
  const deadline = Date.now() + timeoutMs;
  let lastError = null;
  while (Date.now() < deadline) {
    try {
      return await operation();
    } catch (error) {
      lastError = error;
      if (error.code !== 'document_context_not_hydrated') throw error;
      await wait(500);
    }
  }
  throw new Error(`${label} remained blocked: ${lastError?.message || 'unknown hydration error'}`);
}

async function main() {
  const client = new McpClient();
  const cleanup = { scopeId: null, calibrationIds: [], annotationIds: [] };
  const evidence = {
    expectedDocument,
    pagesMarked: [0, 1],
    scopeId: null,
    scopeDefaultOrientation: null,
    calculation: null,
    cleanup: null,
  };

  try {
    await client.initialize();
    const state = await client.callTool('redbeam_get_state');
    const actualDocument = path.resolve(state.documentPath || state.document || '');
    assert.strictEqual(actualDocument.toLowerCase(), expectedDocument.toLowerCase(), `Wrong live document: ${actualDocument}`);
    assert(Number(state.pages) >= 2, `Disposable PDF has only ${state.pages} page(s)`);

    await retryHydrated(() => client.callTool('redbeam_list_scopes'), 'scope list');

    const createdScope = await retryHydrated(
      () => client.callTool('redbeam_create_scope', {
        label: `MCP E2E ${Date.now()}`,
        type: 'Panels',
        parameters: {
          panelWidth: '2',
          panelWidthUnit: 'ft',
          panelLength: '4',
          panelLengthUnit: 'ft',
          perimeterTrimLength: '10',
          perimeterTrimLengthUnit: 'ft',
          panelGranularity: 'full',
        },
      }),
      'scope creation',
    );
    const scopeId = createdScope.scope?.id;
    assert(scopeId, 'create_scope did not return a scope id');
    cleanup.scopeId = scopeId;
    evidence.scopeId = scopeId;

    for (const page of [0, 1]) {
      const scale = await client.callTool('redbeam_set_scale', {
        page,
        points: [{ x: 0.1, y: 0.1 }, { x: 0.3, y: 0.1 }],
        realFeet: 20,
      });
      assert.strictEqual(scale.ok, true, `Scale failed on page ${page}`);
      assert(scale.calibration?.isSet, `Scale was not set on page ${page}`);
      const calibrationId = scale.annotation?.id || scale.annotation?.uniqueName;
      assert(calibrationId, `Calibration annotation missing on page ${page}`);
      cleanup.calibrationIds.push(calibrationId);
      cleanup.annotationIds.push(calibrationId);
    }

    const areaIds = [];
    for (const page of [0, 1]) {
      const area = await client.callTool('redbeam_create_area', {
        page,
        scopeId,
        rect: { left: 0.2, top: 0.2, right: 0.5, bottom: 0.5 },
      });
      assert.strictEqual(area.ok, true, `Area failed on page ${page}`);
      areaIds.push(area.annotation?.id || area.annotation?.uniqueName);
    }
    assert(areaIds.every(Boolean), 'One or more area annotations did not return an id');
    cleanup.annotationIds.push(...areaIds);

    const orientation = await client.callTool('redbeam_create_pattern_direction', {
      page: 0,
      scopeId,
      points: [{ x: 0.22, y: 0.24 }, { x: 0.42, y: 0.24 }],
      scopeDirection: true,
      duplicatePolicy: 'replace',
    });
    assert.strictEqual(orientation.ok, true);
    assert.strictEqual(orientation.scopeDirection, true);
    assert.strictEqual(orientation.target?.kind, 'scope');
    const orientationId = orientation.annotation?.id || orientation.annotation?.uniqueName;
    assert(orientationId, 'Scope-default orientation did not return an annotation id');
    cleanup.annotationIds.push(orientationId);
    evidence.scopeDefaultOrientation = {
      id: orientationId,
      sourcePage: orientation.sourcePage,
      target: orientation.target,
      replacedCount: orientation.replacedCount,
    };

    let calculation = null;
    const deadline = Date.now() + 45000;
    while (Date.now() < deadline) {
      calculation = await client.callTool('redbeam_get_scope_calculation', { scopeId });
      if (calculation.complete && calculation.readyPages === 2 && calculation.totalPages === 2) break;
      await wait(500);
    }
    assert(calculation, 'No calculation result was returned');
    assert.strictEqual(calculation.available, true);
    assert.strictEqual(calculation.complete, true, calculation.message);
    assert.strictEqual(calculation.readyPages, 2, calculation.message);
    assert.strictEqual(calculation.totalPages, 2, calculation.message);
    assert.deepStrictEqual(calculation.pages.map(page => page.status), ['ready', 'ready']);
    assert(calculation.quantities, 'Complete scope did not return shared quantities');
    assert.strictEqual(calculation.quantities.productType, 'Panels');
    assert(Number(calculation.quantities.totalSquareFeet) > 0, 'Total square feet was not positive');
    assert(Number(calculation.quantities.primaryStockCount) > 0, 'Primary stock count was not positive');
    evidence.calculation = calculation;
  } finally {
    const cleanupResults = {
      scopeDeleted: false,
      calibrationsDeleted: 0,
      scopeStillPresent: null,
      remainingTestAnnotationIds: [],
      errors: [],
    };
    if (cleanup.scopeId) {
      try {
        const deleted = await client.callTool('redbeam_delete_scope', {
          scopeId: cleanup.scopeId,
          confirm: true,
          deleteManagedAnnotations: true,
        });
        cleanupResults.scopeDeleted = deleted.ok === true;
        cleanupResults.deletedManagedAnnotations = deleted.deletedManagedAnnotations;
      } catch (error) {
        cleanupResults.errors.push(`scope: ${error.message}`);
      }
    }
    for (const id of cleanup.calibrationIds) {
      try {
        const deleted = await client.callTool('redbeam_delete_annotation', { id, confirm: true });
        if (deleted.ok) cleanupResults.calibrationsDeleted += 1;
      } catch (error) {
        cleanupResults.errors.push(`calibration ${id}: ${error.message}`);
      }
    }
    try {
      const scopesAfter = await client.callTool('redbeam_list_scopes');
      cleanupResults.scopeStillPresent = (scopesAfter.scopes || []).some(scope => scope.id === cleanup.scopeId);
    } catch (error) {
      cleanupResults.errors.push(`scope verification: ${error.message}`);
    }
    try {
      const annotationsAfter = await client.callTool('redbeam_list_annotations', { redbeamOnly: true });
      const remainingIds = new Set(
        (annotationsAfter.annotations || []).flatMap(annotation => [annotation.id, annotation.uniqueName].filter(Boolean)),
      );
      cleanupResults.remainingTestAnnotationIds = cleanup.annotationIds.filter(id => remainingIds.has(id));
    } catch (error) {
      cleanupResults.errors.push(`annotation verification: ${error.message}`);
    }
    evidence.cleanup = cleanupResults;
    client.close();
  }

  assert.strictEqual(evidence.cleanup.scopeDeleted, true, `Scope cleanup failed: ${evidence.cleanup.errors.join('; ')}`);
  assert.strictEqual(evidence.cleanup.calibrationsDeleted, 2, `Calibration cleanup failed: ${evidence.cleanup.errors.join('; ')}`);
  assert.strictEqual(evidence.cleanup.scopeStillPresent, false, `Scope remains after cleanup: ${evidence.cleanup.errors.join('; ')}`);
  assert.deepStrictEqual(evidence.cleanup.remainingTestAnnotationIds, [], `Test annotations remain after cleanup: ${evidence.cleanup.errors.join('; ')}`);
  process.stdout.write(`${JSON.stringify({ ok: true, ...evidence }, null, 2)}\n`);
}

main().catch(error => {
  process.stderr.write(`${error.stack || error}\n`);
  process.exit(1);
});
