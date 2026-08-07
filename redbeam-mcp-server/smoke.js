#!/usr/bin/env node
const fs = require('fs');
const os = require('os');
const path = require('path');
const net = require('net');

const discoveryPath = process.env.REDBEAM_BRIDGE_DISCOVERY || path.join(os.tmpdir(), 'redbeam-okular-bridge.json');
let nextRequestId = 1;

function localPipePath(serverName) {
  return process.platform === 'win32' ? `\\\\.\\pipe\\${serverName}` : serverName;
}

function bridgeCall(discovery, method, params = {}) {
  return new Promise((resolve, reject) => {
    const socket = net.createConnection(localPipePath(discovery.serverName));
    const requestId = nextRequestId++;
    let buffer = '';
    const timer = setTimeout(() => {
      socket.destroy();
      reject(new Error(`Timed out waiting for ${method}`));
    }, Number(process.env.REDBEAM_BRIDGE_TIMEOUT_MS || 30000));

    socket.on('connect', () => {
      socket.write(JSON.stringify({ id: requestId, method, token: discovery.token, params }) + '\n');
    });
    socket.on('data', chunk => {
      buffer += chunk.toString('utf8');
      const newline = buffer.indexOf('\n');
      if (newline < 0) return;
      clearTimeout(timer);
      socket.end();
      try {
        const envelope = JSON.parse(buffer.slice(0, newline));
        const response = envelope.response || envelope;
        if (!response.ok) {
          reject(new Error(response.error || `Bridge request failed: ${method}`));
          return;
        }
        const result = response.result || {};
        if (result.error && !result.code && !Object.prototype.hasOwnProperty.call(result, 'ok')) {
          reject(new Error(`${method}: ${result.error}`));
          return;
        }
        resolve(result);
      } catch (error) {
        reject(error);
      }
    });
    socket.on('error', error => {
      clearTimeout(timer);
      reject(error);
    });
    socket.on('close', () => clearTimeout(timer));
  });
}

function validateScopeCalculation(result, scopeId) {
  if (!result || result.ok === false) {
    throw new Error(`Scope calculation rejected for ${scopeId}: ${result?.code || result?.error || 'unknown error'}`);
  }
  if (result.scopeId !== scopeId) throw new Error(`Scope calculation returned the wrong scopeId for ${scopeId}`);
  if (typeof result.available !== 'boolean') throw new Error(`Scope calculation is missing available for ${scopeId}`);
  if (typeof result.complete !== 'boolean') throw new Error(`Scope calculation is missing complete for ${scopeId}`);
  if (!Number.isInteger(result.readyPages) || !Number.isInteger(result.totalPages)) {
    throw new Error(`Scope calculation has invalid page counts for ${scopeId}`);
  }
  if (!Array.isArray(result.pages)) throw new Error(`Scope calculation is missing page details for ${scopeId}`);
  return {
    scopeId,
    available: result.available,
    complete: result.complete,
    readyPages: result.readyPages,
    totalPages: result.totalPages,
    blockedPages: result.pages.filter(page => page.status === 'blocked').length,
  };
}

function validateCapabilities(result) {
  if (!result || result.protocolVersion !== 2) throw new Error('Bridge does not advertise REDBEAM MCP protocol v2');
  if (!Array.isArray(result.queries) || result.queries.length < 17) throw new Error('Bridge is missing the MCP v2 project query catalog');
  if (!Array.isArray(result.commands) || result.commands.length < 17) throw new Error('Bridge is missing the MCP v2 proposal command catalog');
  if (result.mutationMode !== 'propose_then_review') throw new Error('Bridge does not enforce propose-then-review mutation mode');
  return {
    protocolVersion: result.protocolVersion,
    queryCount: result.queries.length,
    commandCount: result.commands.length,
    mutationMode: result.mutationMode,
    projectId: result.projectId || null,
    documentId: result.documentId || null,
    windowId: result.windowId || null,
  };
}

function delay(milliseconds) {
  return new Promise(resolve => setTimeout(resolve, milliseconds));
}

async function waitForScopeListing(discovery) {
  const timeoutMs = Number(process.env.REDBEAM_SMOKE_READY_TIMEOUT_MS || 30000);
  const deadline = Date.now() + timeoutMs;
  let listedScopes = null;

  do {
    listedScopes = await bridgeCall(discovery, 'list_scopes');
    const blocker = listedScopes?.code || listedScopes?.reason || listedScopes?.error;
    if (listedScopes?.ok !== false || blocker !== 'document_context_not_hydrated') {
      return listedScopes;
    }
    await delay(250);
  } while (Date.now() < deadline);

  return listedScopes;
}

async function main() {
  if (!fs.existsSync(discoveryPath)) {
    throw new Error(`Redbeam bridge discovery file not found: ${discoveryPath}`);
  }
  const discovery = JSON.parse(fs.readFileSync(discoveryPath, 'utf8'));
  if (!discovery.serverName || !discovery.token) throw new Error(`Invalid bridge discovery file: ${discoveryPath}`);

  const capabilitySummary = validateCapabilities(await bridgeCall(discovery, 'get_capabilities'));
  const target = {
    ...(capabilitySummary.projectId ? { projectId: capabilitySummary.projectId } : {}),
    ...(capabilitySummary.documentId ? { documentId: capabilitySummary.documentId } : {}),
    ...(capabilitySummary.windowId ? { windowId: capabilitySummary.windowId } : {}),
  };
  const state = await bridgeCall(discovery, 'get_state', target);
  let projectSummary = null;
  if (capabilitySummary.projectId) {
    const queried = await bridgeCall(discovery, 'execute_query', { query: 'project_summary', parameters: {}, ...target });
    if (queried.ok === false || queried.data?.projectId !== capabilitySummary.projectId) {
      throw new Error(`MCP v2 project_summary query failed: ${queried.errorCode || queried.errorMessage || 'project target mismatch'}`);
    }
    projectSummary = {
      projectId: queried.data.projectId,
      activeEstimateId: queried.data.activeEstimateId || null,
      documentCount: queried.data.documentCount,
      scopeCount: queried.data.scopeCount,
    };
  }
  const listedScopes = await waitForScopeListing(discovery);
  if (listedScopes.ok === false) {
    throw new Error(`Scope listing blocked: ${listedScopes.code || listedScopes.reason || listedScopes.error}`);
  }

  const scopes = Array.isArray(listedScopes.scopes) ? listedScopes.scopes : [];
  const calculations = [];
  for (const scope of scopes) {
    const calculation = await bridgeCall(discovery, 'get_scope_calculation', { scopeId: scope.id });
    calculations.push(validateScopeCalculation(calculation, scope.id));
  }

  let missingScopeValidation = null;
  if (scopes.length === 0) {
    const missing = await bridgeCall(discovery, 'get_scope_calculation', { scopeId: '__redbeam-read-only-smoke__' });
    if (missing.ok !== false || missing.code !== 'scope_not_found') {
      throw new Error('get_scope_calculation did not return the expected structured scope_not_found result');
    }
    missingScopeValidation = { ok: true, code: missing.code };
  }

  process.stdout.write(`${JSON.stringify({
    ok: true,
    capabilities: capabilitySummary,
    projectSummary,
    document: state.document || state.documentPath || null,
    currentPage: state.currentPage,
    scopeCount: scopes.length,
    calculations,
    missingScopeValidation,
  }, null, 2)}\n`);
}

if (require.main === module) {
  main().catch(error => {
    process.stderr.write(`${error.stack || error}\n`);
    process.exit(1);
  });
}

module.exports = { bridgeCall, validateCapabilities, validateScopeCalculation, waitForScopeListing };
