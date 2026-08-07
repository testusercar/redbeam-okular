#!/usr/bin/env node
const assert = require('assert');
const path = require('path');
const { spawn } = require('child_process');
const { tools } = require('./index');

async function main() {
  const child = spawn(process.execPath, ['index.js'], {
    cwd: __dirname,
    stdio: ['pipe', 'pipe', 'pipe'],
    windowsHide: true,
  });
  let buffer = '';
  let nextId = 1;
  const pending = new Map();

  child.stdout.setEncoding('utf8');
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
        reject(new Error(`Timed out waiting for MCP ${method}`));
      }, 5000);
      pending.set(id, {
        resolve: message => {
          clearTimeout(timer);
          resolve(message);
        },
      });
      child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', id, method, params })}\n`);
    });
  }

  try {
    const initialized = await request('initialize', {
      protocolVersion: '2024-11-05',
      capabilities: {},
      clientInfo: { name: 'redbeam-protocol-test', version: '1.0.0' },
    });
    assert.strictEqual(initialized.result.serverInfo.version, '0.6.0');
    assert.deepStrictEqual(initialized.result.capabilities, { tools: {} });

    const listed = await request('tools/list');
    assert.strictEqual(listed.result.tools.length, tools.length);
    const names = listed.result.tools.map(tool => tool.name);
    assert.strictEqual(new Set(names).size, names.length, 'MCP tools/list contains duplicate tool names');
    assert(names.includes('redbeam_get_project_summary'));
    assert(names.includes('redbeam_propose_change_set'));
    assert(names.includes('redbeam_delete_annotation'));
    assert(names.includes('redbeam_get_ui_state'));
    assert(names.includes('redbeam_list_ui_actions'));
    assert(names.includes('redbeam_invoke_ui_action'));
    const invokeUi = tools.find(tool => tool.name === 'redbeam_invoke_ui_action');
    for (const operation of ['hover', 'clear_hover', 'button_down', 'button_up']) {
      assert(invokeUi.inputSchema.properties.operation.enum.includes(operation));
    }
    assert(names.includes('redbeam_send_ui_shortcut'));
    assert(names.includes('redbeam_screenshot_window'));
    assert(names.includes('redbeam_prepare_visual_test'));

    const rejected = await request('tools/call', {
      name: 'redbeam_delete_annotation',
      arguments: { id: 'unconfirmed-legacy-delete' },
    });
    assert.strictEqual(rejected.result.isError, true);
    assert.strictEqual(rejected.result.structuredContent.code, 'confirmation_required');
  } finally {
    child.stdin.end();
    child.kill();
  }

  process.stdout.write(`Redbeam MCP stdio protocol test passed (${tools.length} tools).\n`);
}

main().catch(error => {
  process.stderr.write(`${error.stack || error}\n`);
  process.exit(1);
});
