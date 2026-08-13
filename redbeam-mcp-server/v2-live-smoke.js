#!/usr/bin/env node
const assert = require('assert');
const { spawn } = require('child_process');
const { tools } = require('./index');

function createClient() {
  const child = spawn(process.execPath, ['index.js'], {
    cwd: __dirname,
    stdio: ['pipe', 'pipe', 'pipe'],
    windowsHide: true,
  });
  let buffer = '';
  let stderr = '';
  let nextId = 1;
  const pending = new Map();

  child.stdout.setEncoding('utf8');
  child.stderr.setEncoding('utf8');
  child.stderr.on('data', chunk => { stderr += chunk; });
  child.stdout.on('data', chunk => {
    buffer += chunk;
    while (true) {
      const newline = buffer.indexOf('\n');
      if (newline < 0) break;
      const line = buffer.slice(0, newline).trim();
      buffer = buffer.slice(newline + 1);
      if (!line) continue;
      const message = JSON.parse(line);
      const waiter = pending.get(message.id);
      if (waiter) {
        pending.delete(message.id);
        waiter.resolve(message);
      }
    }
  });

  function request(method, params = {}) {
    const id = nextId++;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        pending.delete(id);
        reject(new Error(`Timed out waiting for MCP ${method}${stderr ? `: ${stderr.trim()}` : ''}`));
      }, Number(process.env.REDBEAM_BRIDGE_TIMEOUT_MS || 30000));
      pending.set(id, {
        resolve: message => {
          clearTimeout(timer);
          if (message.error) {
            reject(new Error(`MCP ${method} failed: ${JSON.stringify(message.error)}`));
            return;
          }
          resolve(message.result);
        },
      });
      child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', id, method, params })}\n`);
    });
  }

  return {
    request,
    close() {
      child.stdin.end();
      child.kill();
    },
  };
}

async function callTool(client, name, args = {}) {
  return client.request('tools/call', { name, arguments: args });
}

async function main() {
  const exerciseProposal = process.argv.includes('--proposal');
  const client = createClient();
  try {
    const initialized = await client.request('initialize', {
      protocolVersion: '2024-11-05',
      capabilities: {},
      clientInfo: { name: 'redbeam-v2-live-smoke', version: '1.0.0' },
    });
    assert.strictEqual(initialized.serverInfo.version, require('./package.json').version);

    const listed = await client.request('tools/list');
    assert.strictEqual(listed.tools.length, tools.length);

    const capabilities = await callTool(client, 'redbeam_get_capabilities');
    assert.notStrictEqual(capabilities.isError, true, JSON.stringify(capabilities.structuredContent));
    const cap = capabilities.structuredContent;
    assert.strictEqual(cap.protocolVersion, 2);
    assert.strictEqual(cap.mutationMode, 'propose_then_review');
    assert(Array.isArray(cap.queries) && cap.queries.length >= 17);
    assert(Array.isArray(cap.commands) && cap.commands.length >= 17);
    assert(cap.projectId, 'The running REDBEAM instance does not have an active project session.');

    const summary = await callTool(client, 'redbeam_get_project_summary', { projectId: cap.projectId });
    assert.notStrictEqual(summary.isError, true, JSON.stringify(summary.structuredContent));
    assert.strictEqual(summary.structuredContent.data?.projectId, cap.projectId);

    const estimates = await callTool(client, 'redbeam_list_estimates', { projectId: cap.projectId });
    assert.notStrictEqual(estimates.isError, true, JSON.stringify(estimates.structuredContent));

    const mismatch = await callTool(client, 'redbeam_get_project_summary', {
      projectId: '__redbeam-intentional-target-mismatch__',
    });
    assert.strictEqual(mismatch.isError, true, 'A mismatched project target was not rejected.');
    assert.strictEqual(mismatch.structuredContent.code, 'RB_PROJECT_TARGET_MISMATCH');

    let proposalSummary = null;
    if (exerciseProposal) {
      const proposalArgs = {
        projectId: cap.projectId,
        id: 'mcp-live-smoke-estimate',
        name: 'MCP live smoke estimate - unaccepted',
        idempotencyKey: 'mcp-live-smoke-create-estimate-v1',
        actorId: 'redbeam-v2-live-smoke',
      };
      const proposed = await callTool(client, 'redbeam_propose_create_estimate', proposalArgs);
      assert.notStrictEqual(proposed.isError, true, JSON.stringify(proposed.structuredContent));
      assert(proposed.structuredContent.changeSetId);
      assert.strictEqual(proposed.structuredContent.data?.state, 'proposed');

      const replayed = await callTool(client, 'redbeam_propose_create_estimate', proposalArgs);
      assert.notStrictEqual(replayed.isError, true, JSON.stringify(replayed.structuredContent));
      assert.strictEqual(replayed.structuredContent.changeSetId, proposed.structuredContent.changeSetId);
      assert.strictEqual(replayed.structuredContent.data?.idempotentReplay, true);

      const conflict = await callTool(client, 'redbeam_propose_create_estimate', {
        ...proposalArgs,
        name: 'Different input using the same idempotency key',
      });
      assert.strictEqual(conflict.isError, true, 'An idempotency-key conflict was not rejected.');
      assert.strictEqual(conflict.structuredContent.code, 'RB_IDEMPOTENCY_CONFLICT');

      const reviews = await callTool(client, 'redbeam_list_reviews', { projectId: cap.projectId });
      assert.notStrictEqual(reviews.isError, true, JSON.stringify(reviews.structuredContent));
      const review = reviews.structuredContent.data?.reviews?.find(item => item.id === proposed.structuredContent.changeSetId);
      assert(review, 'The MCP proposal was not visible in the project review queue.');
      assert.strictEqual(review.state, 'proposed');
      assert.strictEqual(review.origin, 'mcp');
      assert.strictEqual(review.items?.[0]?.commandType, 'create_estimate');
      proposalSummary = {
        changeSetId: review.id,
        state: review.state,
        origin: review.origin,
        commandType: review.items[0].commandType,
        idempotentReplay: true,
        conflictCode: conflict.structuredContent.code,
        accepted: false,
      };
    }

    process.stdout.write(`${JSON.stringify({
      ok: true,
      serverVersion: initialized.serverInfo.version,
      toolCount: listed.tools.length,
      protocolVersion: cap.protocolVersion,
      queryCount: cap.queries.length,
      proposalCommandCount: cap.commands.length,
      mutationMode: cap.mutationMode,
      projectId: cap.projectId,
      projectSummary: summary.structuredContent.data,
      estimateCount: Array.isArray(estimates.structuredContent.data)
        ? estimates.structuredContent.data.length
        : estimates.structuredContent.data?.estimates?.length ?? null,
      targetMismatchCode: mismatch.structuredContent.code,
      proposal: proposalSummary,
    }, null, 2)}\n`);
  } finally {
    client.close();
  }
}

main().catch(error => {
  process.stderr.write(`${error.stack || error}\n`);
  process.exit(1);
});
