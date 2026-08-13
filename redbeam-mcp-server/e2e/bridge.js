// Shared bridge client for live e2e suites: connects to the Redbeam
// automation bridge advertised in %TEMP%/redbeam-okular-bridge.json.
const fs = require('fs');
const os = require('os');
const path = require('path');
const net = require('net');

const DISCOVERY_FILE = process.env.REDBEAM_BRIDGE_DISCOVERY || path.join(os.tmpdir(), 'redbeam-okular-bridge.json');
let nextId = 1;

function readDiscovery() {
  if (!fs.existsSync(DISCOVERY_FILE)) throw new Error(`discovery file missing: ${DISCOVERY_FILE} — start REDBEAM first`);
  return JSON.parse(fs.readFileSync(DISCOVERY_FILE, 'utf8'));
}

function pipePath(serverName) {
  return process.platform === 'win32' ? `\\\\.\\pipe\\${serverName}` : serverName;
}

function call(method, params = {}) {
  const discovery = readDiscovery();
  const id = nextId++;
  const request = JSON.stringify({ id, method, token: discovery.token, params }) + '\n';
  return new Promise((resolve, reject) => {
    const socket = net.createConnection(pipePath(discovery.serverName));
    let buffer = '';
    const timer = setTimeout(() => { socket.destroy(); reject(new Error(`timeout: ${method}`)); },
      Number(process.env.REDBEAM_BRIDGE_TIMEOUT_MS || 60000));
    socket.on('connect', () => socket.write(request));
    socket.on('data', chunk => {
      buffer += chunk.toString('utf8');
      const nl = buffer.indexOf('\n');
      if (nl === -1) return;
      clearTimeout(timer);
      socket.end();
      try {
        const envelope = JSON.parse(buffer.slice(0, nl).trim());
        resolve(envelope.response || envelope);
      } catch (e) { reject(e); }
    });
    socket.on('error', e => { clearTimeout(timer); reject(new Error(`connect failed (${discovery.serverName}): ${e.message}`)); });
    socket.on('close', () => clearTimeout(timer));
  });
}

// Unwraps the envelope; throws on transport errors only. Callers inspect
// result.ok/result.code themselves so rejection contracts stay assertable.
async function raw(method, params = {}) {
  const res = await call(method, params);
  return res.result !== undefined ? res.result : res;
}

async function query(name, parameters = {}) {
  const r = await raw('execute_query', { query: name, parameters });
  return r.data !== undefined ? r.data : r;
}

const wait = ms => new Promise(resolve => setTimeout(resolve, ms));

async function hydrated(fn, timeoutMs = 45000) {
  const deadline = Date.now() + timeoutMs;
  let last;
  while (Date.now() < deadline) {
    last = await fn();
    if (!last || last.ok !== false || !/not_hydrated|not ready|restore-pending/i.test(String(last.code || last.error || ''))) return last;
    await wait(1000);
  }
  return last;
}

module.exports = { call, raw, query, wait, hydrated };
