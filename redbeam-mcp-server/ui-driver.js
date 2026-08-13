#!/usr/bin/env node
const fs = require('fs');
const path = require('path');
const { spawn } = require('child_process');

class McpClient {
  constructor() {
    this.child = spawn(process.execPath, ['index.js'], {
      cwd: __dirname,
      stdio: ['pipe', 'pipe', 'pipe'],
      windowsHide: true,
    });
    this.buffer = '';
    this.stderr = '';
    this.nextId = 1;
    this.pending = new Map();
    this.child.stdout.setEncoding('utf8');
    this.child.stderr.setEncoding('utf8');
    this.child.stdout.on('data', chunk => this.onData(chunk));
    this.child.stderr.on('data', chunk => { this.stderr += chunk; });
  }

  onData(chunk) {
    this.buffer += chunk;
    while (true) {
      const newline = this.buffer.indexOf('\n');
      if (newline < 0) return;
      const line = this.buffer.slice(0, newline).trim();
      this.buffer = this.buffer.slice(newline + 1);
      if (!line) continue;
      const message = JSON.parse(line);
      const waiter = this.pending.get(message.id);
      if (!waiter) continue;
      this.pending.delete(message.id);
      clearTimeout(waiter.timer);
      if (message.error) waiter.reject(new Error(JSON.stringify(message.error)));
      else waiter.resolve(message.result);
    }
  }

  request(method, params = {}, timeoutMs = 30000) {
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`Timed out waiting for ${method}${this.stderr ? `: ${this.stderr.trim()}` : ''}`));
      }, timeoutMs);
      this.pending.set(id, { resolve, reject, timer });
      this.child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', id, method, params })}\n`);
    });
  }

  async start() {
    await this.request('initialize', {
      protocolVersion: '2024-11-05',
      capabilities: {},
      clientInfo: { name: 'redbeam-ui-driver', version: '1.0.0' },
    });
    this.child.stdin.write(`${JSON.stringify({ jsonrpc: '2.0', method: 'notifications/initialized', params: {} })}\n`);
  }

  async tool(name, args = {}) {
    const result = await this.request('tools/call', { name, arguments: args });
    if (result?.isError) throw new Error(JSON.stringify(result.structuredContent || result.content));
    return result;
  }

  close() {
    this.child.stdin.end();
    this.child.kill();
  }
}

function structured(result) {
  return result?.structuredContent || {};
}

function imageData(result) {
  const image = result?.content?.find(item => item.type === 'image');
  if (!image?.data) throw new Error('MCP screenshot did not return image data.');
  return Buffer.from(image.data, 'base64');
}

function print(value) {
  process.stdout.write(`${JSON.stringify(value, null, 2)}\n`);
}

const SCENARIOS = {
  'project-collapsed': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 0 }, { target: 'redbeamProjectTree', operation: 'collapse_all' }],
  'project-expanded': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 0 }, { target: 'redbeamProjectTree', operation: 'expand_all' }],
  'project-filtered': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 0 }, { target: 'redbeamProjectSearchButton', operation: 'click' }, { target: 'redbeamProjectSearch', operation: 'set_text', text: 'drawing' }],
  'project-hovered': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 0 }, { target: 'redbeamProjectSearchButton', operation: 'hover' }],
  'project-selected': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 0 }, { target: 'redbeamProjectTree', operation: 'focus' }],
  'pages-one-column': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 1 }, { target: 'redbeamPagesThumbnailMode', operation: 'click' }],
  'pages-two-columns': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 1 }, { target: 'redbeamPagesThumbnailMode', operation: 'click' }],
  'pages-three-columns': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 1 }, { target: 'redbeamPagesThumbnailMode', operation: 'click' }],
  'pages-list': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 1 }, { target: 'redbeamPagesListMode', operation: 'click' }],
  contents: [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 2 }, { target: 'redbeamOutlineTabs', operation: 'set_index', index: 0 }],
  bookmarks: [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 2 }, { target: 'redbeamOutlineTabs', operation: 'set_index', index: 1 }],
  'search-loading': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 3 }, { target: 'redbeamPdfSearchLineEdit', operation: 'set_text', text: 'ceiling', wait: 0 }],
  'search-results': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 3 }, { target: 'redbeamPdfSearchLineEdit', operation: 'set_text', text: 'ceiling', wait: 450 }],
  'search-selection': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 3 }, { target: 'redbeamPdfSearchLineEdit', operation: 'set_text', text: 'ceiling', wait: 450 }, { target: 'redbeamPdfSearchResults', operation: 'activate_index', index: 0 }],
  'estimate-list': [{ target: 'redbeamRightTabs', operation: 'set_index', index: 1 }, { target: 'redbeamEstimateStack', operation: 'set_index', index: 0 }],
  'estimate-inline-create': [{ target: 'redbeamRightTabs', operation: 'set_index', index: 1 }, { target: 'redbeamEstimateStack', operation: 'set_index', index: 0 }, { target: 'redbeamNewEstimateButton', operation: 'click', wait: 100 }],
  'estimate-detail': [{ target: 'redbeamRightTabs', operation: 'set_index', index: 1 }, { target: 'redbeamEstimateStack', operation: 'set_index', index: 0 }, { target: 'redbeamEstimateList', operation: 'activate_index', index: 0, wait: 120 }],
  'scope-inline-create': [{ target: 'redbeamRightTabs', operation: 'set_index', index: 1 }, { target: 'redbeamEstimateStack', operation: 'set_index', index: 0 }, { target: 'redbeamEstimateList', operation: 'activate_index', index: 0, wait: 120 }, { target: 'redbeamNewScopeButton', operation: 'click', wait: 100 }],
  'scope-by-page': [{ target: 'redbeamRightTabs', operation: 'set_index', index: 1 }, { target: 'redbeamEstimateStack', operation: 'set_index', index: 0 }, { target: 'redbeamEstimateList', operation: 'activate_index', index: 0, wait: 120 }, { target: 'redbeamEstimateScopeList', operation: 'activate_index', index: 0, wait: 120 }, { target: 'redbeamScopeMarkupGrouping', operation: 'set_index', index: 0 }],
  'scope-by-type': [{ target: 'redbeamRightTabs', operation: 'set_index', index: 1 }, { target: 'redbeamEstimateStack', operation: 'set_index', index: 0 }, { target: 'redbeamEstimateList', operation: 'activate_index', index: 0, wait: 120 }, { target: 'redbeamEstimateScopeList', operation: 'activate_index', index: 0, wait: 120 }, { target: 'redbeamScopeMarkupGrouping', operation: 'set_index', index: 1 }],
  'scope-inline-editor': [{ target: 'redbeamRightTabs', operation: 'set_index', index: 1 }, { target: 'redbeamEstimateStack', operation: 'set_index', index: 0 }, { target: 'redbeamEstimateList', operation: 'activate_index', index: 0, wait: 120 }, { target: 'redbeamEstimateScopeList', operation: 'activate_index', index: 0, wait: 180 }, { target: 'redbeamScopeNameInput', operation: 'focus' }],
  'workbench-active': [{ target: 'redbeamScopeTool_area', operation: 'focus' }],
  'workbench-hover': [{ target: 'redbeamScopeTool_area', operation: 'hover' }],
  'workbench-selected': [{ target: 'redbeamScopeTool_area', operation: 'click' }],
  'workbench-disabled': [{ target: 'redbeamScopeTool_area', operation: 'focus' }],
  settings: [{ target: 'redbeam_settings', operation: 'trigger', wait: 250 }],
  'command-palette': [{ shortcut: 'Ctrl+K', wait: 100 }],
  'context-menu': [{ target: 'redbeamNavigationRail', operation: 'set_index', index: 0 }, { target: 'redbeamProjectTree', operation: 'context_menu', wait: 100 }],
  'tab-overflow': [],
};

const SCENARIO_WIDTHS = {
  'pages-one-column': 1280,
  'pages-two-columns': 1600,
  'pages-three-columns': 1920,
  'tab-overflow': 1280,
};

const delay = ms => new Promise(resolve => setTimeout(resolve, ms));

async function runScenario(client, name, outputPath, width = 1600, height = 1000, scale = 2) {
  const steps = SCENARIOS[name];
  if (!steps) throw new Error(`Unknown scenario ${name}. Use "scenarios" to list available names.`);
  await client.tool('redbeam_prepare_visual_test', { width: SCENARIO_WIDTHS[name] || width, height, scenario: name });
  // Deterministic suites must never inherit a modal/menu/palette from the
  // previous capture. Escape is intentionally idempotent for normal views.
  for (let index = 0; index < 2; index += 1) {
    try {
      await client.tool('redbeam_send_ui_shortcut', { shortcut: 'Esc' });
    } catch (error) {
      if (!String(error).includes('RB_UI_SHORTCUT_NOT_BOUND')) throw error;
    }
  }
  await client.tool('redbeam_invoke_ui_action', { operation: 'clear_hover', target: '' });
  for (const step of steps) {
    if (step.shortcut) await client.tool('redbeam_send_ui_shortcut', { shortcut: step.shortcut });
    else await client.tool('redbeam_invoke_ui_action', step);
    await delay(step.wait === undefined ? 60 : step.wait);
  }
  // Re-activate layout after the scenario's panel is visible. Hidden Qt
  // scroll areas do not always receive the resize event that established the
  // requested breakpoint before the navigation step exposed them.
  await client.tool('redbeam_prepare_visual_test', { width: SCENARIO_WIDTHS[name] || width, height, scenario: name });
  await delay(name.startsWith('pages-') ? 900 : 180);
  const captureResult = await capture(client, outputPath, scale);
  print({ ok: true, scenario: name, outputPath: captureResult.outputPath });
}

async function capture(client, outputPath, scale = 1) {
  const absolute = path.resolve(outputPath);
  fs.mkdirSync(path.dirname(absolute), { recursive: true });
  const result = await client.tool('redbeam_screenshot_window', { scale });
  fs.writeFileSync(absolute, imageData(result));
  const metadata = structured(result);
  const visibleControls = (metadata.ui?.controls || [])
    .filter(control => control.visible)
    .map(control => control.objectName);
  print({
    ok: true,
    outputPath: absolute,
    captureMode: metadata.captureMode,
    width: metadata.width,
    height: metadata.height,
    logicalWidth: metadata.logicalWidth,
    logicalHeight: metadata.logicalHeight,
    scale: metadata.scale,
    visibleControls,
  });
  return { outputPath: absolute, metadata };
}

async function main() {
  const [command = 'state', ...args] = process.argv.slice(2);
  const client = new McpClient();
  try {
    await client.start();
    if (command === 'state') {
      print(structured(await client.tool('redbeam_get_ui_state')));
    } else if (command === 'actions') {
      print(structured(await client.tool('redbeam_list_ui_actions')));
    } else if (command === 'shortcut') {
      const shortcut = args.join(' ').trim();
      if (!shortcut) throw new Error('Usage: ui-driver.js shortcut Ctrl+K');
      print(structured(await client.tool('redbeam_send_ui_shortcut', { shortcut })));
    } else if (command === 'invoke') {
      const [target, operation = 'click', value] = args;
      if (!target && operation !== 'clear_hover') throw new Error('Usage: ui-driver.js invoke <target> [operation] [value]');
      const payload = { target, operation };
      if (operation === 'set_index' || operation === 'activate_index') payload.index = Number(value);
      if (operation === 'set_value') payload.value = Number(value);
      if (operation === 'set_text' || operation === 'activate_text' || operation === 'activate_path' || operation === 'double_click_path') payload.text = value || '';
      print(structured(await client.tool('redbeam_invoke_ui_action', payload)));
    } else if (command === 'scenarios') {
      print({ scenarios: Object.keys(SCENARIOS).sort() });
    } else if (command === 'scenario') {
      const [name, outputPath, widthText = '1600', heightText = '1000', scaleText = '2'] = args;
      if (!name || !outputPath) throw new Error('Usage: ui-driver.js scenario <name> <output.png> [width] [height] [scale]');
      await runScenario(client, name, outputPath, Number(widthText), Number(heightText), Number(scaleText));
    } else if (command === 'suite') {
      const [outputDirText, scenarioText = '', widthText = '1600', heightText = '1000', scaleText = '2'] = args;
      if (!outputDirText) throw new Error('Usage: ui-driver.js suite <output-dir> [scenario-a,scenario-b] [width] [height] [scale]');
      const outputDir = path.resolve(outputDirText);
      const names = scenarioText
        ? scenarioText.split(',').map(name => name.trim()).filter(Boolean)
        : Object.keys(SCENARIOS);
      for (let index = 0; index < names.length; index += 1) {
        const name = names[index];
        const prefix = String(index + 1).padStart(2, '0');
        await runScenario(
          client,
          name,
          path.join(outputDir, `${prefix}-${name}.png`),
          Number(widthText),
          Number(heightText),
          Number(scaleText),
        );
      }
      print({ ok: true, outputDir, scenarios: names });
    } else if (command === 'capture') {
      const [outputPath, scaleText = '1'] = args;
      if (!outputPath) throw new Error('Usage: ui-driver.js capture <output.png> [scale]');
      await capture(client, outputPath, Number(scaleText));
    } else if (command === 'hover-capture') {
      const [target, outputPath, scaleText = '1'] = args;
      if (!target || !outputPath) throw new Error('Usage: ui-driver.js hover-capture <target> <output.png> [scale]');
      await client.tool('redbeam_invoke_ui_action', { target, operation: 'hover' });
      await capture(client, outputPath, Number(scaleText));
    } else if (command === 'tool') {
      const [name, json = '{}'] = args;
      if (!name) throw new Error('Usage: ui-driver.js tool <mcp-tool-name> [json-arguments]');
      const decodedJson = json.startsWith('base64:')
        ? Buffer.from(json.slice('base64:'.length), 'base64').toString('utf8')
        : json;
      print(structured(await client.tool(name, JSON.parse(decodedJson))));
    } else if (command === 'cycle') {
      const outputDir = path.resolve(args[0] || path.join('..', 'release-artifacts', 'ui-parity', 'live'));
      const width = Number(args[1] || 1600);
      const height = Number(args[2] || 1000);
      fs.mkdirSync(outputDir, { recursive: true });
      await client.tool('redbeam_prepare_visual_test', { width, height });
      const state = structured(await client.tool('redbeam_get_ui_state'));
      await capture(client, path.join(outputDir, '01-window.png'), 1);
      await client.tool('redbeam_send_ui_shortcut', { shortcut: 'Ctrl+K' });
      const palette = await capture(client, path.join(outputDir, '02-command-palette.png'), 1);
      const paletteVisible = palette.metadata.ui?.controls?.some(control => control.objectName === 'okularCommandPalette' && control.visible === true);
      if (!paletteVisible) throw new Error('Command palette did not become visible after Ctrl+K.');
      await client.tool('redbeam_send_ui_shortcut', { shortcut: 'Esc' });
      print({ ok: true, outputDir, initialControlCount: state.controlCount, commandPaletteValidated: true });
    } else {
      throw new Error('Commands: state, actions, shortcut, invoke, capture, hover-capture, tool, scenarios, scenario, suite, cycle');
    }
  } finally {
    client.close();
  }
}

main().catch(error => {
  process.stderr.write(`${error.stack || error}\n`);
  process.exit(1);
});
