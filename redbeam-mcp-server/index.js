#!/usr/bin/env node
/*
 * Redbeam local MCP server.
 * Implements MCP stdio JSON-RPC and proxies to Okular's local
 * RedbeamAutomationBridge over a Qt named pipe.
 *
 * redbeam_search_text now falls back to OCR when the PDF text layer does not
 * contain the requested drawing tag/callout text.
 */

const fs = require('fs');
const os = require('os');
const path = require('path');
const net = require('net');
const { spawnSync } = require('child_process');
const {
  PROJECT_COMMAND_NAMES,
  PROJECT_QUERY_NAMES,
  PROPOSAL_META_PROPERTIES,
  READ_ONLY_ANNOTATIONS,
  TARGET_PROPERTIES,
  projectCommandTools,
  projectQueryTools,
  projectRequestForTool,
} = require('./project-tools');

const SERVER_INFO = { name: 'redbeam-local', version: '0.6.0' };
const DISCOVERY_FILE = process.env.REDBEAM_BRIDGE_DISCOVERY || path.join(os.tmpdir(), 'redbeam-okular-bridge.json');
const OCR_PAGE_DELAY_MS = Number(process.env.REDBEAM_OCR_PAGE_DELAY_MS || 200);
const OCR_MAX_PAGES = Number(process.env.REDBEAM_OCR_MAX_PAGES || 80);
const OCR_PYTHON = process.env.REDBEAM_OCR_PYTHON || 'python';
const PDF_GEOMETRY_PYTHON = process.env.REDBEAM_PDF_GEOMETRY_PYTHON || OCR_PYTHON;
const PDF_GEOMETRY_TIMEOUT_MS = Number(process.env.REDBEAM_PDF_GEOMETRY_TIMEOUT_MS || 120000);
let nextBridgeId = 1;

function textContent(value) {
  return [{ type: 'text', text: typeof value === 'string' ? value : JSON.stringify(value, null, 2) }];
}

function okResult(result) {
  return { content: textContent(result), structuredContent: result };
}

function bridgeToolResult(result) {
  if (result && result.ok === false) {
    const normalized = {
      ...result,
      code: result.code || result.errorCode || 'bridge_request_rejected',
      error: result.error || result.errorMessage || result.message || 'Redbeam rejected the request.',
    };
    return {
      isError: true,
      content: textContent({
        status: normalized.status || 'rejected',
        code: normalized.code,
        error: normalized.error,
        details: normalized,
      }),
      structuredContent: normalized,
    };
  }
  return okResult(result);
}

function imageResult(result) {
  const state = { ...result };
  delete state.imageBase64;
  return {
    content: [
      { type: 'text', text: JSON.stringify(state, null, 2) },
      { type: 'image', data: result.imageBase64, mimeType: result.mimeType || 'image/png' },
    ],
    structuredContent: state,
  };
}

function bridgeImageResult(result) {
  return result && result.ok === false ? bridgeToolResult(result) : imageResult(result);
}

function readDiscovery() {
  if (!fs.existsSync(DISCOVERY_FILE)) {
    throw new Error(`Redbeam bridge discovery file not found: ${DISCOVERY_FILE}. Start/restart Redbeam Okular first.`);
  }
  const discovery = JSON.parse(fs.readFileSync(DISCOVERY_FILE, 'utf8'));
  if (!discovery.serverName || !discovery.token) {
    throw new Error(`Invalid Redbeam bridge discovery file: ${DISCOVERY_FILE}`);
  }
  return discovery;
}

function pipePath(serverName) {
  if (process.platform === 'win32') return `\\\\.\\pipe\\${serverName}`;
  return serverName;
}

function delay(ms) {
  return new Promise(resolve => setTimeout(resolve, ms));
}

function normalizeSearchText(value, caseSensitive = false) {
  const text = String(value || '');
  const normalized = text.replace(/[^0-9a-z]+/gi, '');
  return caseSensitive ? normalized : normalized.toLowerCase();
}

function uniqueInts(values) {
  return [...new Set(values.filter(v => Number.isInteger(v) && v >= 0))].sort((a, b) => a - b);
}

function clamp01(value) {
  return Math.max(0, Math.min(1, value));
}

function rectFromPageMeta(pageMeta) {
  const rect = pageMeta?.normalizedRect || {};
  return {
    left: Number(rect.left ?? 0),
    top: Number(rect.top ?? 0),
    right: Number(rect.right ?? 1),
    bottom: Number(rect.bottom ?? 1),
  };
}

function restoreTokenFromState(state) {
  const currentPage = Number(state?.currentPage);
  const visiblePages = Array.isArray(state?.viewport?.visiblePages) ? state.viewport.visiblePages : [];
  const currentPageMeta = visiblePages.find(page => Number(page?.page) === currentPage) || visiblePages[0] || null;
  return {
    page: Number.isInteger(currentPage) && currentPage >= 0 ? currentPage : null,
    zoomFactor: Number(state?.viewport?.zoomFactor || 0),
    rect: currentPageMeta ? rectFromPageMeta(currentPageMeta) : null,
  };
}

async function restoreState(token) {
  if (!token || token.page === null || token.page === undefined) {
    return;
  }
  try {
    if (token.rect) {
      await bridgeCall('center_on_rect', { page: token.page, rect: token.rect, zoomFactor: token.zoomFactor || 0 });
    } else {
      await bridgeCall('go_to_page', { page: token.page });
    }
  } catch (error) {
    process.stderr.write(`Redbeam OCR restore warning: ${error.message}\n`);
  }
}

function bridgeCall(method, params = {}) {
  const discovery = readDiscovery();
  const id = nextBridgeId++;
  const request = JSON.stringify({ id, method, token: discovery.token, params }) + '\n';
  return new Promise((resolve, reject) => {
    const socket = net.createConnection(pipePath(discovery.serverName));
    let buffer = '';
    const timer = setTimeout(() => {
      socket.destroy();
      reject(new Error(`Timed out waiting for Redbeam bridge method ${method}`));
    }, Number(process.env.REDBEAM_BRIDGE_TIMEOUT_MS || 30000));

    socket.on('connect', () => socket.write(request));
    socket.on('data', chunk => {
      buffer += chunk.toString('utf8');
      const newline = buffer.indexOf('\n');
      if (newline === -1) return;
      const line = buffer.slice(0, newline).trim();
      clearTimeout(timer);
      socket.end();
      try {
        const envelope = JSON.parse(line);
        const response = envelope.response || envelope;
        if (!response.ok) {
          reject(new Error(response.error || `Redbeam bridge method ${method} failed`));
          return;
        }
        resolve(response.result);
      } catch (error) {
        reject(error);
      }
    });
    socket.on('error', error => {
      clearTimeout(timer);
      reject(new Error(`Could not connect to Redbeam bridge (${discovery.serverName}): ${error.message}`));
    });
    socket.on('close', () => clearTimeout(timer));
  });
}

function rangePages(startPage, endPage, pageCount) {
  const first = Math.max(0, startPage ?? 0);
  const last = Math.min(pageCount - 1, endPage ?? (pageCount - 1));
  const pages = [];
  for (let page = first; page <= last; page += 1) pages.push(page);
  return pages;
}

async function reflectedCeilingCandidatePages(pageCount) {
  const pages = [];
  try {
    for (const query of ['REFLECTED', 'CEILING', 'RCP']) {
      const result = await bridgeCall('search_text', { query, maxResults: 400, caseSensitive: false });
      for (const hit of result.results || []) pages.push(Number(hit.page));
      if (pages.length >= 8 && query === 'REFLECTED') break;
    }
  } catch (error) {
    process.stderr.write(`Redbeam OCR candidate-page warning: ${error.message}\n`);
  }
  const unique = uniqueInts(pages).filter(page => page < pageCount);
  if (unique.length) return { pages: unique.slice(0, OCR_MAX_PAGES), strategy: 'reflected/ceiling text-layer candidates' };
  return { pages: [], strategy: 'no reflected ceiling text-layer candidates found' };
}

function pageMetaForBox(visiblePages, box) {
  if (!Array.isArray(visiblePages) || !visiblePages.length) return null;
  const cx = (box.x0 + box.x1) / 2;
  const cy = (box.y0 + box.y1) / 2;
  let best = null;
  let bestArea = -1;
  for (const page of visiblePages) {
    const vr = page?.viewportRect;
    if (!vr) continue;
    const left = Number(vr.x || 0);
    const top = Number(vr.y || 0);
    const right = left + Number(vr.width || 0);
    const bottom = top + Number(vr.height || 0);
    if (cx >= left && cx <= right && cy >= top && cy <= bottom) return page;
    const ix0 = Math.max(left, box.x0);
    const iy0 = Math.max(top, box.y0);
    const ix1 = Math.min(right, box.x1);
    const iy1 = Math.min(bottom, box.y1);
    const area = Math.max(0, ix1 - ix0) * Math.max(0, iy1 - iy0);
    if (area > bestArea) {
      bestArea = area;
      best = page;
    }
  }
  return best;
}

function boxToNormalizedRect(pageMeta, box) {
  const vr = pageMeta?.viewportRect;
  const nr = pageMeta?.normalizedRect;
  if (!vr || !nr || !vr.width || !vr.height) return null;
  const relLeft = clamp01((box.x0 - Number(vr.x || 0)) / Number(vr.width));
  const relRight = clamp01((box.x1 - Number(vr.x || 0)) / Number(vr.width));
  const relTop = clamp01((box.y0 - Number(vr.y || 0)) / Number(vr.height));
  const relBottom = clamp01((box.y1 - Number(vr.y || 0)) / Number(vr.height));
  return {
    left: Number(nr.left) + (Number(nr.right) - Number(nr.left)) * relLeft,
    right: Number(nr.left) + (Number(nr.right) - Number(nr.left)) * relRight,
    top: Number(nr.top) + (Number(nr.bottom) - Number(nr.top)) * relTop,
    bottom: Number(nr.top) + (Number(nr.bottom) - Number(nr.top)) * relBottom,
  };
}

function runPythonOcr(payload) {
  const pythonScript = String.raw`
import json, re, sys

def normalize(value, case_sensitive=False):
    text = str(value or '')
    text = re.sub(r'[^0-9A-Za-z]+', '', text)
    return text if case_sensitive else text.lower()

payload = json.load(sys.stdin)
query = payload.get('query', '')
case_sensitive = bool(payload.get('caseSensitive', False))
query_norm = normalize(query, case_sensitive)

try:
    import easyocr
except Exception as exc:
    print(json.dumps({'error': f'easyocr import failed: {exc}'}))
    raise SystemExit(0)

reader = easyocr.Reader(['en'], gpu=False, verbose=False)
results = []

for image in payload.get('images', []):
    detections = reader.readtext(image['path'], detail=1, paragraph=False)
    words = []
    for bbox, text, conf in detections:
        xs = [float(point[0]) for point in bbox]
        ys = [float(point[1]) for point in bbox]
        words.append({
            'text': text,
            'confidence': float(conf),
            'x0': min(xs),
            'y0': min(ys),
            'x1': max(xs),
            'y1': max(ys),
            'cx': (min(xs) + max(xs)) / 2.0,
            'cy': (min(ys) + max(ys)) / 2.0,
            'height': max(1.0, max(ys) - min(ys)),
        })

    words.sort(key=lambda word: (round(word['cy'] / 12.0), word['cx']))
    lines = []
    for word in words:
        placed = False
        for line in lines:
            tolerance = max(line['avgHeight'], word['height']) * 0.75
            if abs(word['cy'] - line['cy']) <= tolerance:
                line['words'].append(word)
                count = len(line['words'])
                line['cy'] = ((line['cy'] * (count - 1)) + word['cy']) / count
                line['avgHeight'] = ((line['avgHeight'] * (count - 1)) + word['height']) / count
                placed = True
                break
        if not placed:
            lines.append({'cy': word['cy'], 'avgHeight': word['height'], 'words': [word]})

    for line in lines:
        line['words'].sort(key=lambda word: word['x0'])
        line_text = ' '.join(word['text'] for word in line['words']).strip()
        if not line_text:
            continue
        if query_norm and query_norm not in normalize(line_text, case_sensitive):
            continue
        xs0 = [word['x0'] for word in line['words']]
        ys0 = [word['y0'] for word in line['words']]
        xs1 = [word['x1'] for word in line['words']]
        ys1 = [word['y1'] for word in line['words']]
        results.append({
            'page': int(image['page']),
            'text': line_text,
            'confidence': sum(word['confidence'] for word in line['words']) / max(1, len(line['words'])),
            'box': {
                'x0': min(xs0),
                'y0': min(ys0),
                'x1': max(xs1),
                'y1': max(ys1),
            },
        })

print(json.dumps({'results': results}))
`;

  const child = spawnSync(OCR_PYTHON, ['-c', pythonScript], {
    input: JSON.stringify(payload),
    encoding: 'utf8',
    maxBuffer: 20 * 1024 * 1024,
    timeout: Number(process.env.REDBEAM_OCR_TIMEOUT_MS || 600000),
  });

  if (child.error) throw child.error;
  if (child.status !== 0) {
    throw new Error((child.stderr || child.stdout || `OCR python exited with code ${child.status}`).trim());
  }

  const parsed = JSON.parse(child.stdout || '{}');
  if (parsed.error) throw new Error(parsed.error);
  return parsed;
}

async function ocrFallbackSearch(args, textResult) {
  const state = await bridgeCall('get_state');
  const pageCount = Number(state?.pages || 0);
  if (!state?.ready || pageCount <= 0) {
    return { ...textResult, searchMode: 'text-layer', ocrAttempted: false };
  }

  const restoreToken = restoreTokenFromState(state);
  const maxResults = Math.max(1, Number(args?.maxResults || 25));
  let candidatePages = [];
  let candidateStrategy = 'explicit page range';

  if (Number.isInteger(args?.startPage) || Number.isInteger(args?.endPage)) {
    candidatePages = rangePages(
      Number.isInteger(args?.startPage) ? Number(args.startPage) : 0,
      Number.isInteger(args?.endPage) ? Number(args.endPage) : pageCount - 1,
      pageCount,
    );
  } else {
    const candidates = await reflectedCeilingCandidatePages(pageCount);
    candidatePages = candidates.pages;
    candidateStrategy = candidates.strategy;
    if (!candidatePages.length) {
      candidateStrategy = 'current page fallback';
      if (Number.isInteger(state.currentPage) && state.currentPage >= 0) candidatePages = [Number(state.currentPage)];
    }
  }

  const candidatesBeforeBudget = uniqueInts(candidatePages).length;
  candidatePages = uniqueInts(candidatePages).slice(0, OCR_MAX_PAGES);
  const budgetExhausted = candidatesBeforeBudget > candidatePages.length;
  if (!candidatePages.length) {
    return {
      ...textResult,
      searchMode: 'ocr-fallback',
      ocrAttempted: true,
      ocrCandidateStrategy: candidateStrategy,
      ocrScannedPages: [],
      results: [],
    };
  }

  const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'redbeam-ocr-'));
  try {
    const screenshots = [];
    for (const page of candidatePages) {
      await bridgeCall('go_to_page', { page, fitPage: true });
      await delay(OCR_PAGE_DELAY_MS);
      const shot = await bridgeCall('screenshot_viewport');
      const imagePath = path.join(tempDir, `page-${String(page).padStart(4, '0')}.png`);
      fs.writeFileSync(imagePath, Buffer.from(shot.imageBase64, 'base64'));
      screenshots.push({ page, state: shot.state, imagePath });
    }

    const ocrPayload = {
      query: args.query,
      caseSensitive: Boolean(args.caseSensitive),
      images: screenshots.map(item => ({ page: item.page, path: item.imagePath })),
    };
    const ocr = runPythonOcr(ocrPayload);
    const results = [];

    for (const hit of ocr.results || []) {
      const screenshot = screenshots.find(item => item.page === Number(hit.page));
      if (!screenshot) continue;
      const visiblePages = screenshot.state?.viewport?.visiblePages || [];
      const pageMeta = pageMetaForBox(visiblePages, hit.box);
      if (!pageMeta) continue;
      const normalizedRect = boxToNormalizedRect(pageMeta, hit.box);
      if (!normalizedRect) continue;
      results.push({
        page: Number(pageMeta.page),
        text: hit.text,
        rect: normalizedRect,
        rects: [normalizedRect],
        source: 'ocr',
        confidence: hit.confidence,
      });
    }

    results.sort((a, b) => (Number(b.confidence || 0) - Number(a.confidence || 0)) || (a.page - b.page));

    return {
      query: args.query,
      results: results.slice(0, maxResults),
      searchMode: 'ocr-fallback',
      ocrAttempted: true,
      ocrCandidateStrategy: candidateStrategy,
      ocrScannedPages: candidatePages,
      ocrPageBudget: OCR_MAX_PAGES,
      ocrBudgetExhausted: budgetExhausted,
      textLayerResults: Array.isArray(textResult?.results) ? textResult.results.length : 0,
    };
  } finally {
    await restoreState(restoreToken);
    fs.rmSync(tempDir, { recursive: true, force: true });
  }
}

function normalizedRectFromInput(rect = {}) {
  const left = clamp01(Number(rect.left ?? rect.x1 ?? 0));
  const top = clamp01(Number(rect.top ?? rect.y1 ?? 0));
  const right = clamp01(Number(rect.right ?? rect.x2 ?? 1));
  const bottom = clamp01(Number(rect.bottom ?? rect.y2 ?? 1));
  return {
    left: Math.min(left, right),
    top: Math.min(top, bottom),
    right: Math.max(left, right),
    bottom: Math.max(top, bottom),
  };
}

function runPythonCropAndAnalyze(payload) {
  const pythonScript = String.raw`
import base64, json, math, sys
from pathlib import Path

payload = json.load(sys.stdin)
image_path = Path(payload['imagePath'])
out_path = Path(payload['outputPath'])
rect = payload.get('rect') or {}
analyze = bool(payload.get('analyzeLines', False))

try:
    from PIL import Image
except Exception as exc:
    print(json.dumps({'error': f'PIL import failed: {exc}'}))
    raise SystemExit(0)

image = Image.open(image_path).convert('RGB')
width, height = image.size
left = max(0.0, min(1.0, float(rect.get('left', 0.0))))
top = max(0.0, min(1.0, float(rect.get('top', 0.0))))
right = max(0.0, min(1.0, float(rect.get('right', 1.0))))
bottom = max(0.0, min(1.0, float(rect.get('bottom', 1.0))))
if right < left:
    left, right = right, left
if bottom < top:
    top, bottom = bottom, top
box = (int(round(left * width)), int(round(top * height)), int(round(right * width)), int(round(bottom * height)))
if box[2] <= box[0]:
    box = (box[0], box[1], min(width, box[0] + 1), box[3])
if box[3] <= box[1]:
    box = (box[0], box[1], box[2], min(height, box[1] + 1))
crop = image.crop(box)
crop.save(out_path)

result = {
    'pixelSize': {'width': crop.size[0], 'height': crop.size[1]},
    'sourcePixelSize': {'width': width, 'height': height},
    'cropBoxPixels': {'left': box[0], 'top': box[1], 'right': box[2], 'bottom': box[3]},
}

if analyze:
    try:
        import cv2
        import numpy as np
        gray = np.array(crop.convert('L'))
        edges = cv2.Canny(gray, 40, 120, apertureSize=3)
        min_len = max(12, int(min(crop.size) * 0.08))
        lines = cv2.HoughLinesP(edges, 1, np.pi / 180, threshold=25, minLineLength=min_len, maxLineGap=5)
        bins = {'horizontal': 0.0, 'vertical': 0.0, 'diag45': 0.0, 'diag135': 0.0, 'other': 0.0}
        segments = []
        if lines is not None:
            for line in lines[:, 0, :]:
                x1, y1, x2, y2 = [float(v) for v in line]
                dx = x2 - x1
                dy = y2 - y1
                length = math.hypot(dx, dy)
                if length <= 0:
                    continue
                angle = math.degrees(math.atan2(dy, dx)) % 180.0
                distances = [
                    ('horizontal', min(abs(angle), abs(180.0 - angle))),
                    ('vertical', abs(angle - 90.0)),
                    ('diag45', abs(angle - 45.0)),
                    ('diag135', abs(angle - 135.0)),
                ]
                key, distance = min(distances, key=lambda item: item[1])
                if distance > 10.0:
                    key = 'other'
                bins[key] += length
                mx_norm = left + (((x1 + x2) / 2.0) / max(1.0, crop.size[0])) * (right - left)
                my_norm = top + (((y1 + y2) / 2.0) / max(1.0, crop.size[1])) * (bottom - top)
                segments.append({
                    'angleDegrees': angle,
                    'lengthPixels': length,
                    'class': key,
                    'midpoint': {'x': mx_norm, 'y': my_norm},
                    'pointsPixels': [{'x': x1, 'y': y1}, {'x': x2, 'y': y2}],
                })
        total = sum(bins.values()) or 1.0
        result['lineAnalysis'] = {
            'weightedBins': {key: {'lengthPixels': value, 'share': value / total} for key, value in bins.items()},
            'topSegments': sorted(segments, key=lambda item: -item['lengthPixels'])[:40],
            'segmentCount': len(segments),
            'note': 'Hough line analysis is a visual aid only; inspect the returned raw crop before assigning Pattern Direction.',
        }
    except Exception as exc:
        result['lineAnalysis'] = {'error': str(exc)}

print(json.dumps(result))
`;

  const child = spawnSync(OCR_PYTHON, ['-c', pythonScript], {
    input: JSON.stringify(payload),
    encoding: 'utf8',
    maxBuffer: 20 * 1024 * 1024,
    timeout: Number(process.env.REDBEAM_RENDER_TIMEOUT_MS || 120000),
  });
  if (child.error) throw child.error;
  if (child.status !== 0) {
    throw new Error((child.stderr || child.stdout || `render python exited with code ${child.status}`).trim());
  }
  const parsed = JSON.parse(child.stdout || '{}');
  if (parsed.error) throw new Error(parsed.error);
  return parsed;
}

async function renderRawPageRegion(args = {}) {
  const state = await bridgeCall('get_state');
  const documentPath = state?.document;
  if (!documentPath) throw new Error('No active Redbeam document path is available.');
  const page = Number.isInteger(args.page) ? Number(args.page) : Number(state.currentPage || 0);
  const pages = Number(state.pages || 0);
  if (!Number.isInteger(page) || page < 0 || (pages > 0 && page >= pages)) throw new Error(`Invalid page: ${args.page}`);
  const rect = normalizedRectFromInput(args.rect || { left: 0, top: 0, right: 1, bottom: 1 });
  const dpi = Math.max(36, Math.min(600, Number(args.dpi || 200)));
  const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'redbeam-render-'));
  try {
    const pageImagePath = path.join(tempDir, `page_${page + 1}.png`);
    // Render with pypdfium2 (same optional stack as the geometry tools) instead of
    // an external pdf-tool binary. Very large sheets are capped to keep memory sane.
    const renderScript = [
      'import json,sys',
      'import pypdfium2 as pdfium',
      'args=json.load(sys.stdin)',
      'doc=pdfium.PdfDocument(args["path"])',
      'page=doc[args["page"]]',
      'width_pts=page.get_width()',
      'scale=args["dpi"]/72.0',
      'max_px=float(args.get("maxPixelsWide",6000))',
      'scale=min(scale,max_px/width_pts) if width_pts>0 else scale',
      'bitmap=page.render(scale=scale)',
      'img=bitmap.to_pil()',
      'img.save(args["out"])',
      'print(json.dumps({"ok":True,"width":img.width,"height":img.height,"scale":scale}))',
    ].join('\n');
    const render = spawnSync(PDF_GEOMETRY_PYTHON, ['-c', renderScript], {
      input: JSON.stringify({ path: documentPath, page, dpi, out: pageImagePath }),
      encoding: 'utf8',
      maxBuffer: 20 * 1024 * 1024,
      timeout: Number(process.env.REDBEAM_RENDER_TIMEOUT_MS || 120000),
    });
    if (render.error) throw render.error;
    if (render.status !== 0) throw new Error((render.stderr || render.stdout || `render python exited with code ${render.status}`).trim());
    if (!fs.existsSync(pageImagePath)) throw new Error(`Could not locate rendered page image in ${tempDir}`);
    const cropPath = path.join(tempDir, `page_${page + 1}_crop.png`);
    const crop = runPythonCropAndAnalyze({ imagePath: pageImagePath, outputPath: cropPath, rect, analyzeLines: args.analyzeLines !== false });
    const imageBase64 = fs.readFileSync(cropPath).toString('base64');
    return {
      imageBase64,
      mimeType: 'image/png',
      document: documentPath,
      page,
      rect,
      dpi,
      ...crop,
    };
  } finally {
    fs.rmSync(tempDir, { recursive: true, force: true });
  }
}

const PDF_GEOMETRY_PYTHON_SCRIPT = String.raw`import json
import math
import sys
import ctypes
from collections import Counter

import cv2
import numpy as np
import pypdfium2 as pdfium
from pypdfium2 import raw


def clamp01(value):
    return max(0.0, min(1.0, float(value)))


def normalized_rect(rect=None):
    rect = rect or {}
    left = clamp01(rect.get('left', rect.get('x1', 0.0)))
    top = clamp01(rect.get('top', rect.get('y1', 0.0)))
    right = clamp01(rect.get('right', rect.get('x2', 1.0)))
    bottom = clamp01(rect.get('bottom', rect.get('y2', 1.0)))
    return {
        'left': min(left, right),
        'top': min(top, bottom),
        'right': max(left, right),
        'bottom': max(top, bottom),
    }


def pdf_rect_from_normalized(rect, width, height):
    rect = normalized_rect(rect)
    return {
        'left': rect['left'] * width,
        'right': rect['right'] * width,
        'bottom': (1.0 - rect['bottom']) * height,
        'top': (1.0 - rect['top']) * height,
    }


def pdf_point_from_normalized(point, width, height):
    return (float(point['x']) * width, (1.0 - float(point['y'])) * height)


def normalized_point(x, y, width, height):
    return {'x': x / width, 'y': 1.0 - (y / height)}


def normalized_rect_from_pdf(left, bottom, right, top, width, height):
    return {
        'left': left / width,
        'right': right / width,
        'top': 1.0 - (top / height),
        'bottom': 1.0 - (bottom / height),
    }


def rects_intersect(a, b):
    return not (
        a['right'] < b['left'] or a['left'] > b['right'] or a['top'] < b['bottom'] or a['bottom'] > b['top']
    )


def bbox_from_points_pdf(points):
    xs = [p[0] for p in points]
    ys = [p[1] for p in points]
    return {'left': min(xs), 'right': max(xs), 'bottom': min(ys), 'top': max(ys)}


def bbox_from_points_normalized(points):
    xs = [p['x'] for p in points]
    ys = [p['y'] for p in points]
    return {'left': min(xs), 'right': max(xs), 'top': min(ys), 'bottom': max(ys)}


def transform_point(matrix, x, y):
    return (matrix.a * x + matrix.c * y + matrix.e, matrix.b * x + matrix.d * y + matrix.f)


def nearly_same_point(a, b, eps=1e-6):
    return abs(a[0] - b[0]) <= eps and abs(a[1] - b[1]) <= eps


def polyline_length(points):
    return sum(math.hypot(points[i + 1][0] - points[i][0], points[i + 1][1] - points[i][1]) for i in range(len(points) - 1))


def segment_angle(points):
    if len(points) < 2:
        return 0.0
    x1, y1 = points[0]
    x2, y2 = points[-1]
    angle = math.degrees(math.atan2(y2 - y1, x2 - x1)) % 180.0
    return angle


def midpoint(points):
    if not points:
        return (0.0, 0.0)
    if len(points) == 1:
        return points[0]
    total = polyline_length(points)
    if total <= 0:
        return points[0]
    remaining = total / 2.0
    for i in range(len(points) - 1):
        p1 = points[i]
        p2 = points[i + 1]
        length = math.hypot(p2[0] - p1[0], p2[1] - p1[1])
        if length <= 0:
            continue
        if remaining <= length:
            t = remaining / length
            return (p1[0] + (p2[0] - p1[0]) * t, p1[1] + (p2[1] - p1[1]) * t)
        remaining -= length
    return points[-1]


def bezier_points(p0, c1, c2, p3, steps=10):
    pts = []
    for i in range(steps + 1):
        t = i / float(steps)
        mt = 1.0 - t
        x = (mt ** 3) * p0[0] + 3 * (mt ** 2) * t * c1[0] + 3 * mt * (t ** 2) * c2[0] + (t ** 3) * p3[0]
        y = (mt ** 3) * p0[1] + 3 * (mt ** 2) * t * c1[1] + 3 * mt * (t ** 2) * c2[1] + (t ** 3) * p3[1]
        pts.append((x, y))
    return pts


def point_in_polygon(point, polygon):
    x, y = point
    inside = False
    j = len(polygon) - 1
    for i in range(len(polygon)):
        xi, yi = polygon[i]
        xj, yj = polygon[j]
        intersects = ((yi > y) != (yj > y)) and (x < (xj - xi) * (y - yi) / ((yj - yi) or 1e-12) + xi)
        if intersects:
            inside = not inside
        j = i
    return inside


def segment_intersection(a1, a2, b1, b2, eps=1e-9):
    def orient(p, q, r):
        return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])

    def on_segment(p, q, r):
        return min(p[0], r[0]) - eps <= q[0] <= max(p[0], r[0]) + eps and min(p[1], r[1]) - eps <= q[1] <= max(p[1], r[1]) + eps

    o1 = orient(a1, a2, b1)
    o2 = orient(a1, a2, b2)
    o3 = orient(b1, b2, a1)
    o4 = orient(b1, b2, a2)
    if abs(o1) <= eps and on_segment(a1, b1, a2):
        return True
    if abs(o2) <= eps and on_segment(a1, b2, a2):
        return True
    if abs(o3) <= eps and on_segment(b1, a1, b2):
        return True
    if abs(o4) <= eps and on_segment(b1, a2, b2):
        return True
    return (o1 > 0) != (o2 > 0) and (o3 > 0) != (o4 > 0)


def polyline_hits_polygon(points, polygon):
    if not polygon:
        return True
    if any(point_in_polygon(pt, polygon) for pt in points):
        return True
    for i in range(len(points) - 1):
        for j in range(len(polygon)):
            if segment_intersection(points[i], points[i + 1], polygon[j], polygon[(j + 1) % len(polygon)]):
                return True
    return False


def angle_distance(a, b):
    diff = abs(float(a) - float(b)) % 180.0
    return min(diff, 180.0 - diff)


def weighted_orientation_mean(angles, weights):
    if not angles:
        return 0.0
    sin_sum = 0.0
    cos_sum = 0.0
    for angle, weight in zip(angles, weights):
        radians = math.radians(angle * 2.0)
        sin_sum += math.sin(radians) * weight
        cos_sum += math.cos(radians) * weight
    mean = math.degrees(math.atan2(sin_sum, cos_sum)) / 2.0
    if mean < 0:
        mean += 180.0
    return mean


def stroke_width_for_object(obj):
    width = ctypes.c_float()
    ok = raw.FPDFPageObj_GetStrokeWidth(obj.raw, width)
    return width.value if ok else 0.0


def draw_mode_for_object(obj):
    fill = ctypes.c_long()
    stroke = ctypes.c_long()
    ok = raw.FPDFPath_GetDrawMode(obj.raw, fill, stroke)
    if not ok:
        return {'fillMode': None, 'stroke': None}
    return {'fillMode': int(fill.value), 'stroke': bool(stroke.value)}


def bbox_tuple(points_pdf):
    bbox = bbox_from_points_pdf(points_pdf)
    return bbox['left'], bbox['bottom'], bbox['right'], bbox['top']


def normalize_segment_record(kind, points_pdf, width, height, meta=None):
    meta = dict(meta or {})
    record = {
        'kind': kind,
        'points': [normalized_point(x, y, width, height) for x, y in points_pdf],
        'bbox': normalized_rect_from_pdf(*bbox_tuple(points_pdf), width, height),
        'midpoint': normalized_point(*midpoint(points_pdf), width, height),
        'angleDegrees': round(segment_angle(points_pdf), 3),
        'lengthPdfPoints': round(polyline_length(points_pdf), 3),
    }
    record.update(meta)
    return record


def is_axis_aligned_rect_subpath(segments):
    if len(segments) != 4:
        return False
    pts = []
    for seg in segments:
        if seg['kind'] != 'line':
            return False
        p1, p2 = seg['pointsPdf'][0], seg['pointsPdf'][-1]
        if not (abs(p1[0] - p2[0]) <= 1e-6 or abs(p1[1] - p2[1]) <= 1e-6):
            return False
        pts.append(p1)
    unique = []
    for p in pts:
        if not any(nearly_same_point(p, q, 1e-4) for q in unique):
            unique.append(p)
    return len(unique) == 4


def extract_path_segments(obj, width, height, pdf_rect, polygon_pdf, max_segments, min_segment_length, curve_steps):
    segments = []
    matrix = obj.get_matrix()
    segment_count = raw.FPDFPath_CountSegments(obj.raw)
    if segment_count <= 0:
        return segments
    path_entries = []
    for index in range(segment_count):
        seg = raw.FPDFPath_GetPathSegment(obj.raw, index)
        x = raw.FS_FLOAT()
        y = raw.FS_FLOAT()
        raw.FPDFPathSegment_GetPoint(seg, x, y)
        path_entries.append({
            'type': raw.FPDFPathSegment_GetType(seg),
            'close': bool(raw.FPDFPathSegment_GetClose(seg)),
            'point': transform_point(matrix, x.value, y.value),
        })
    style = draw_mode_for_object(obj)
    stroke_width = round(stroke_width_for_object(obj), 3)
    subpaths = []
    current = None
    start = None
    current_segments = []
    i = 0
    while i < len(path_entries):
        entry = path_entries[i]
        seg_type = entry['type']
        point = entry['point']
        if seg_type == raw.FPDF_SEGMENT_MOVETO:
            if current_segments:
                subpaths.append(current_segments)
                current_segments = []
            current = point
            start = point
            i += 1
            continue
        if current is None:
            current = point
            start = point
            i += 1
            continue
        if seg_type == raw.FPDF_SEGMENT_LINETO:
            current_segments.append({'kind': 'line', 'pointsPdf': [current, point]})
            current = point
            if entry['close'] and start and not nearly_same_point(current, start):
                current_segments.append({'kind': 'line', 'pointsPdf': [current, start]})
                current = start
            i += 1
            continue
        if seg_type == raw.FPDF_SEGMENT_BEZIERTO and i + 2 < len(path_entries):
            c1 = path_entries[i]['point']
            c2 = path_entries[i + 1]['point']
            end = path_entries[i + 2]['point']
            current_segments.append({
                'kind': 'curve',
                'pointsPdf': bezier_points(current, c1, c2, end, steps=curve_steps),
                'controlPointsPdf': [current, c1, c2, end],
            })
            current = end
            if path_entries[i + 2]['close'] and start and not nearly_same_point(current, start):
                current_segments.append({'kind': 'line', 'pointsPdf': [current, start]})
                current = start
            i += 3
            continue
        i += 1
    if current_segments:
        subpaths.append(current_segments)
    for subpath in subpaths:
        rect_like = is_axis_aligned_rect_subpath(subpath)
        for segment in subpath:
            points_pdf = segment['pointsPdf']
            length = polyline_length(points_pdf)
            if length < min_segment_length:
                continue
            bbox = bbox_from_points_pdf(points_pdf)
            if not rects_intersect(bbox, pdf_rect):
                continue
            if polygon_pdf and not polyline_hits_polygon(points_pdf, polygon_pdf):
                continue
            kind = 'rect-edge' if rect_like and segment['kind'] == 'line' else ('curve-segment' if segment['kind'] == 'curve' else 'line-segment')
            record = normalize_segment_record(kind, points_pdf, width, height, {
                'strokeWidth': stroke_width,
                'stroke': style['stroke'],
                'fillMode': style['fillMode'],
                'depth': int(getattr(obj, 'level', 0) or 0),
            })
            if 'controlPointsPdf' in segment:
                record['controlPoints'] = [normalized_point(x, y, width, height) for x, y in segment['controlPointsPdf']]
            segments.append(record)
            if len(segments) >= max_segments:
                return segments
    return segments


def collect_geometry(payload):
    pdf = pdfium.PdfDocument(payload['document'])
    page = pdf[int(payload['page'])]
    width, height = page.get_size()
    rect = normalized_rect(payload.get('rect'))
    pdf_rect = pdf_rect_from_normalized(rect, width, height)
    polygon_norm = payload.get('regionPoints') or payload.get('points') or None
    polygon_pdf = [pdf_point_from_normalized(point, width, height) for point in polygon_norm] if polygon_norm else None
    include_text = payload.get('includeText', True)
    include_vectors = payload.get('includeVectors', True)
    max_text_items = max(0, int(payload.get('maxTextItems', 60)))
    max_segments = max(0, int(payload.get('maxSegments', 400)))
    min_segment_length = float(payload.get('minSegmentLength', 0.0) or 0.0)
    curve_steps = max(4, min(32, int(payload.get('curveSteps', 10))))
    text_items = []
    vector_segments = []
    object_counts = Counter()
    textpage = page.get_textpage() if include_text else None
    for obj in page.get_objects(max_depth=15):
        object_counts[int(obj.type)] += 1
        try:
            left, bottom, right, top = obj.get_bounds()
        except Exception:
            continue
        if not rects_intersect({'left': left, 'bottom': bottom, 'right': right, 'top': top}, pdf_rect):
            continue
        if include_text and obj.type == raw.FPDF_PAGEOBJ_TEXT and len(text_items) < max_text_items:
            try:
                text_obj = pdfium.PdfTextObj(obj.raw, textpage=textpage)
                text = text_obj.extract().replace('\r\n', '\n').strip()
            except Exception:
                text = ''
            if text:
                if polygon_pdf:
                    center = ((left + right) / 2.0, (bottom + top) / 2.0)
                    bbox_points = [(left, bottom), (right, bottom), (right, top), (left, top)]
                    if point_in_polygon(center, polygon_pdf) or polyline_hits_polygon(bbox_points + [bbox_points[0]], polygon_pdf):
                        text_items.append({
                            'text': text,
                            'rect': normalized_rect_from_pdf(left, bottom, right, top, width, height),
                            'fontSize': round(text_obj.get_font_size(), 3),
                            'depth': int(getattr(obj, 'level', 0) or 0),
                        })
                else:
                    text_items.append({
                        'text': text,
                        'rect': normalized_rect_from_pdf(left, bottom, right, top, width, height),
                        'fontSize': round(text_obj.get_font_size(), 3),
                        'depth': int(getattr(obj, 'level', 0) or 0),
                    })
        if include_vectors and obj.type == raw.FPDF_PAGEOBJ_PATH and len(vector_segments) < max_segments:
            remaining = max_segments - len(vector_segments)
            vector_segments.extend(extract_path_segments(obj, width, height, pdf_rect, polygon_pdf, remaining, min_segment_length, curve_steps))
        if len(text_items) >= max_text_items and len(vector_segments) >= max_segments:
            break
    return {
        'page': int(payload['page']),
        'document': payload['document'],
        'rect': rect,
        'regionPoints': polygon_norm,
        'pageSizePdfPoints': {'width': width, 'height': height},
        'textBoxes': text_items,
        'vectorSegments': vector_segments,
        'counts': {
            'textBoxes': len(text_items),
            'vectorSegments': len(vector_segments),
            'pageObjectTypes': {str(key): value for key, value in object_counts.items()},
        },
        'truncated': {
            'textBoxes': len(text_items) >= max_text_items if max_text_items > 0 else False,
            'vectorSegments': len(vector_segments) >= max_segments if max_segments > 0 else False,
        },
    }


def unique_offsets(values, tolerance):
    if not values:
        return []
    values = sorted(values)
    groups = [[values[0]]]
    for value in values[1:]:
        if abs(value - groups[-1][-1]) <= tolerance:
            groups[-1].append(value)
        else:
            groups.append([value])
    return [sum(group) / len(group) for group in groups]


def dominant_spacing(offsets, tolerance):
    if len(offsets) < 2:
        return None
    diffs = [offsets[i + 1] - offsets[i] for i in range(len(offsets) - 1)]
    diffs = [diff for diff in diffs if diff > tolerance * 1.2]
    if not diffs:
        return None
    bin_size = max(tolerance, float(np.median(diffs)) * 0.06 if diffs else tolerance)
    bins = {}
    for diff in diffs:
        key = round(diff / bin_size) * bin_size
        bins.setdefault(key, []).append(diff)
    _, best_values = max(bins.items(), key=lambda item: (len(item[1]), sum(item[1])))
    return {
        'spacingPdfPoints': round(float(sum(best_values) / len(best_values)), 3),
        'supportCount': len(best_values),
        'candidateCount': len(diffs),
    }


def cluster_lengths(segments, max_clusters=4):
    lengths = sorted([segment['lengthPdfPoints'] for segment in segments if segment['lengthPdfPoints'] > 0])
    if not lengths:
        return []
    groups = []
    tolerance = max(2.0, float(np.median(lengths)) * 0.08)
    for length in lengths:
        if not groups or abs(length - groups[-1][-1]) > tolerance:
            groups.append([length])
        else:
            groups[-1].append(length)
    groups.sort(key=lambda group: (-len(group), -sum(group)))
    return [
        {
            'lengthPdfPoints': round(float(sum(group) / len(group)), 3),
            'count': len(group),
        }
        for group in groups[:max_clusters]
    ]


def analyze_patterns(payload):
    geometry = collect_geometry({**payload, 'includeText': False, 'includeVectors': True})
    min_length = float(payload.get('minSegmentLength', 4.0) or 4.0)
    segments = [segment for segment in geometry['vectorSegments'] if segment['lengthPdfPoints'] >= min_length]
    max_clusters = max(1, min(8, int(payload.get('maxClusters', 6))))
    bin_size = 5.0
    angle_bins = {}
    for index, segment in enumerate(segments):
        key = round(segment['angleDegrees'] / bin_size) * bin_size % 180.0
        angle_bins.setdefault(key, []).append(index)
    used = set()
    clusters = []
    for _, indices in sorted(angle_bins.items(), key=lambda item: -sum(segments[i]['lengthPdfPoints'] for i in item[1])):
        available = [i for i in indices if i not in used]
        if not available:
            continue
        center = weighted_orientation_mean([segments[i]['angleDegrees'] for i in available], [segments[i]['lengthPdfPoints'] for i in available])
        member_indices = [i for i, segment in enumerate(segments) if i not in used and angle_distance(segment['angleDegrees'], center) <= 8.0]
        if not member_indices:
            continue
        for index in member_indices:
            used.add(index)
        members = [segments[i] for i in member_indices]
        theta = math.radians(center)
        nx, ny = -math.sin(theta), math.cos(theta)
        offsets = []
        stroke_widths = [member['strokeWidth'] for member in members if member.get('strokeWidth')]
        tolerance = max(1.0, float(np.median(stroke_widths)) if stroke_widths else 1.0)
        for member in members:
            mid = member['midpoint']
            x = mid['x'] * geometry['pageSizePdfPoints']['width']
            y = (1.0 - mid['y']) * geometry['pageSizePdfPoints']['height']
            offsets.append(x * nx + y * ny)
        spacing = dominant_spacing(unique_offsets(offsets, tolerance), tolerance)
        cluster = {
            'angleDegrees': round(center, 3),
            'segmentCount': len(members),
            'totalLengthPdfPoints': round(sum(member['lengthPdfPoints'] for member in members), 3),
            'sampleSegments': members[: min(12, int(payload.get('maxSampleSegments', 12) or 12))],
        }
        feet_per_pdf_point = float(payload.get('feetPerPdfPoint') or 0.0)
        if spacing:
            if feet_per_pdf_point > 0:
                spacing['spacingFeet'] = round(spacing['spacingPdfPoints'] * feet_per_pdf_point, 4)
            cluster['spacing'] = spacing
        clusters.append(cluster)
        if len(clusters) >= max_clusters:
            break
    length_clusters = cluster_lengths(segments, max_clusters=4)
    feet_per_pdf_point = float(payload.get('feetPerPdfPoint') or 0.0)
    if feet_per_pdf_point > 0:
        for item in length_clusters:
            item['lengthFeet'] = round(item['lengthPdfPoints'] * feet_per_pdf_point, 4)
    expected_matches = []
    for dimension in payload.get('expectedDimensions') or []:
        spacing_matches = []
        for cluster in clusters:
            spacing = cluster.get('spacing')
            if not spacing:
                continue
            delta = abs(spacing['spacingPdfPoints'] - dimension['pdfPoints'])
            spacing_matches.append({
                'angleDegrees': cluster['angleDegrees'],
                'actualPdfPoints': spacing['spacingPdfPoints'],
                'actualFeet': spacing.get('spacingFeet'),
                'deltaPdfPoints': round(delta, 3),
                'deltaFeet': round(delta * feet_per_pdf_point, 4) if feet_per_pdf_point > 0 else None,
                'relativeError': round(delta / dimension['pdfPoints'], 4) if dimension['pdfPoints'] else None,
            })
        spacing_matches.sort(key=lambda item: item['deltaPdfPoints'])
        length_matches = []
        for cluster in length_clusters:
            delta = abs(cluster['lengthPdfPoints'] - dimension['pdfPoints'])
            length_matches.append({
                'actualPdfPoints': cluster['lengthPdfPoints'],
                'actualFeet': cluster.get('lengthFeet'),
                'deltaPdfPoints': round(delta, 3),
                'deltaFeet': round(delta * feet_per_pdf_point, 4) if feet_per_pdf_point > 0 else None,
                'relativeError': round(delta / dimension['pdfPoints'], 4) if dimension['pdfPoints'] else None,
            })
        length_matches.sort(key=lambda item: item['deltaPdfPoints'])
        expected_matches.append({
            'name': dimension['name'],
            'feet': dimension['feet'],
            'pdfPoints': dimension['pdfPoints'],
            'bestSpacingMatches': spacing_matches[:3],
            'bestLengthMatches': length_matches[:3],
        })
    return {
        'page': geometry['page'],
        'document': geometry['document'],
        'rect': geometry['rect'],
        'regionPoints': geometry['regionPoints'],
        'vectorSegmentCount': len(segments),
        'orientationClusters': clusters,
        'dominantLengthClusters': length_clusters,
        'expectedDimensionMatches': expected_matches,
        'feetPerPdfPoint': feet_per_pdf_point or None,
    }


def rect_polygon(rect):
    rect = normalized_rect(rect)
    return [
        {'x': rect['left'], 'y': rect['top']},
        {'x': rect['right'], 'y': rect['top']},
        {'x': rect['right'], 'y': rect['bottom']},
        {'x': rect['left'], 'y': rect['bottom']},
    ]


def normalized_bbox(points):
    xs = [point['x'] for point in points]
    ys = [point['y'] for point in points]
    return {'left': min(xs), 'right': max(xs), 'top': min(ys), 'bottom': max(ys)}


def trace_candidates(payload):
    geometry = collect_geometry({**payload, 'includeText': False, 'includeVectors': True})
    segments = geometry['vectorSegments']
    region_points = payload.get('regionPoints') or rect_polygon(payload.get('rect') or geometry['rect'])
    bbox = normalized_bbox(region_points)
    width = max(1e-6, bbox['right'] - bbox['left'])
    height = max(1e-6, bbox['bottom'] - bbox['top'])
    raster_size = max(256, min(2000, int(payload.get('rasterSize', 1200))))
    if width >= height:
        canvas_w = raster_size
        canvas_h = max(64, int(round(raster_size * (height / width))))
    else:
        canvas_h = raster_size
        canvas_w = max(64, int(round(raster_size * (width / height))))
    canvas = np.zeros((canvas_h, canvas_w), dtype=np.uint8)
    def to_pixel(point):
        x = int(round(((point['x'] - bbox['left']) / width) * (canvas_w - 1)))
        y = int(round(((point['y'] - bbox['top']) / height) * (canvas_h - 1)))
        return [x, y]
    for segment in segments:
        pts = np.array([to_pixel(point) for point in segment['points']], dtype=np.int32)
        if len(pts) >= 2:
            cv2.polylines(canvas, [pts.reshape((-1, 1, 2))], False, 255, thickness=2, lineType=cv2.LINE_AA)
    kernel_size = max(1, min(15, int(payload.get('closeKernelPixels', 5))))
    kernel = cv2.getStructuringElement(cv2.MORPH_RECT, (kernel_size, kernel_size))
    closed = cv2.morphologyEx(canvas, cv2.MORPH_CLOSE, kernel)
    contours, _ = cv2.findContours(closed, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_SIMPLE)
    region_mask = np.zeros_like(canvas)
    region_poly = np.array([to_pixel(point) for point in region_points], dtype=np.int32)
    cv2.fillPoly(region_mask, [region_poly.reshape((-1, 1, 2))], 255)
    min_area_share = float(payload.get('minCandidateAreaShare', 0.01) or 0.01)
    min_area = canvas.shape[0] * canvas.shape[1] * min_area_share
    candidates = []
    for contour in contours:
        area = cv2.contourArea(contour)
        if area < min_area:
            continue
        perimeter = cv2.arcLength(contour, True)
        approx = cv2.approxPolyDP(contour, max(2.0, perimeter * 0.01), True)
        if len(approx) < 3:
            continue
        candidate_mask = np.zeros_like(canvas)
        cv2.fillPoly(candidate_mask, [approx], 255)
        overlap = float(np.count_nonzero(cv2.bitwise_and(candidate_mask, region_mask)))
        candidate_area = float(np.count_nonzero(candidate_mask)) or 1.0
        overlap_share = overlap / candidate_area
        area_share = area / float(canvas.shape[0] * canvas.shape[1])
        score = area_share * 0.6 + overlap_share * 0.4
        points = []
        for point in approx[:, 0, :]:
            px, py = int(point[0]), int(point[1])
            nx = bbox['left'] + (px / max(1, canvas_w - 1)) * width
            ny = bbox['top'] + (py / max(1, canvas_h - 1)) * height
            points.append({'x': nx, 'y': ny})
        candidates.append({
            'score': round(score, 4),
            'areaShare': round(area_share, 4),
            'overlapShare': round(overlap_share, 4),
            'vertexCount': len(points),
            'points': points,
            'bbox': normalized_bbox(points),
        })
    candidates.sort(key=lambda item: (-item['score'], -item['areaShare'], item['vertexCount']))
    return {
        'page': geometry['page'],
        'document': geometry['document'],
        'rect': geometry['rect'],
        'regionPoints': region_points,
        'sourceVectorSegmentCount': len(segments),
        'candidatePolygons': candidates[: max(1, min(10, int(payload.get('maxCandidates', 5))))],
    }


def distance_point_to_segment(point, start, end):
    px, py = point
    x1, y1 = start
    x2, y2 = end
    dx = x2 - x1
    dy = y2 - y1
    if abs(dx) < 1e-9 and abs(dy) < 1e-9:
        return math.hypot(px - x1, py - y1)
    t = ((px - x1) * dx + (py - y1) * dy) / (dx * dx + dy * dy)
    t = max(0.0, min(1.0, t))
    proj = (x1 + t * dx, y1 + t * dy)
    return math.hypot(px - proj[0], py - proj[1])


def boundary_coverage(markup_points_norm, candidate_segments, page_width, page_height, tolerance_pdf_points):
    markup_pdf = [pdf_point_from_normalized(point, page_width, page_height) for point in markup_points_norm]
    edges = []
    total_samples = 0
    covered_samples = 0
    for index in range(len(markup_pdf)):
        start = markup_pdf[index]
        end = markup_pdf[(index + 1) % len(markup_pdf)]
        edge_length = math.hypot(end[0] - start[0], end[1] - start[1])
        sample_count = max(12, min(120, int(math.ceil(edge_length / max(1.0, tolerance_pdf_points)))))
        edge_angle = math.degrees(math.atan2(end[1] - start[1], end[0] - start[0])) % 180.0 if edge_length > 0 else 0.0
        edge_covered = 0
        best_distance = None
        for step in range(sample_count):
            t = step / float(max(1, sample_count - 1))
            point = (start[0] + (end[0] - start[0]) * t, start[1] + (end[1] - start[1]) * t)
            supported = False
            for segment in candidate_segments:
                points_pdf = [pdf_point_from_normalized(p, page_width, page_height) for p in segment['points']]
                if angle_distance(edge_angle, segment['angleDegrees']) > 10.0:
                    continue
                for j in range(len(points_pdf) - 1):
                    distance = distance_point_to_segment(point, points_pdf[j], points_pdf[j + 1])
                    if best_distance is None or distance < best_distance:
                        best_distance = distance
                    if distance <= tolerance_pdf_points:
                        supported = True
                        break
                if supported:
                    break
            if supported:
                edge_covered += 1
        total_samples += sample_count
        covered_samples += edge_covered
        edges.append({
            'edgeIndex': index,
            'lengthPdfPoints': round(edge_length, 3),
            'angleDegrees': round(edge_angle, 3),
            'coverageShare': round(edge_covered / float(sample_count), 4),
            'closestDistancePdfPoints': round(best_distance or 0.0, 3),
        })
    return {
        'perimeterCoverageShare': round(covered_samples / float(total_samples), 4) if total_samples else 0.0,
        'edgeComparisons': edges,
    }


def compare_markup(payload):
    geometry = collect_geometry({**payload, 'includeText': False, 'includeVectors': True})
    markup_points = payload.get('regionPoints') or payload.get('points') or rect_polygon(payload.get('rect') or geometry['rect'])
    page_width = geometry['pageSizePdfPoints']['width']
    page_height = geometry['pageSizePdfPoints']['height']
    tolerance = float(payload.get('edgeTolerancePdfPoints', 8.0) or 8.0)
    boundary = boundary_coverage(markup_points, geometry['vectorSegments'], page_width, page_height, tolerance)
    trace = trace_candidates({**payload, 'regionPoints': markup_points, 'maxCandidates': min(3, int(payload.get('maxCandidates', 3) or 3))})
    interior = analyze_patterns({**payload, 'regionPoints': markup_points})
    unsupported = [edge for edge in boundary['edgeComparisons'] if edge['coverageShare'] < 0.5]
    partial = [edge for edge in boundary['edgeComparisons'] if 0.5 <= edge['coverageShare'] < 0.95]
    return {
        'page': geometry['page'],
        'document': geometry['document'],
        'rect': geometry['rect'],
        'regionPoints': markup_points,
        'vectorSegmentCount': len(geometry['vectorSegments']),
        'boundaryCoverage': boundary,
        'unsupportedEdgeCount': len(unsupported),
        'partialEdgeCount': len(partial),
        'traceCandidates': trace['candidatePolygons'],
        'interiorPatternAnalysis': {
            'orientationClusters': interior['orientationClusters'],
            'dominantLengthClusters': interior['dominantLengthClusters'],
            'expectedDimensionMatches': interior['expectedDimensionMatches'],
        },
    }


def main():
    payload = json.load(sys.stdin)
    mode = payload.get('mode')
    if mode == 'extract':
        result = collect_geometry(payload)
    elif mode == 'analyze':
        result = analyze_patterns(payload)
    elif mode == 'trace':
        result = trace_candidates(payload)
    elif mode == 'compare':
        result = compare_markup(payload)
    else:
        result = {'error': 'unknown mode: %s' % mode}
    print(json.dumps(result))


if __name__ == '__main__':
    main()`;

function clampNumber(value, min, max, fallback) {
  const parsed = Number(value);
  if (!Number.isFinite(parsed)) return fallback;
  return Math.max(min, Math.min(max, parsed));
}

function normalizedPointFromInput(point = {}) {
  return {
    x: clamp01(Number(point.x ?? 0)),
    y: clamp01(Number(point.y ?? 0)),
  };
}

function normalizePointArray(points = []) {
  if (!Array.isArray(points)) return [];
  return points
    .map(point => normalizedPointFromInput(point))
    .filter(point => Number.isFinite(point.x) && Number.isFinite(point.y));
}

function rectToPolygon(rect = { left: 0, top: 0, right: 1, bottom: 1 }) {
  const normalized = normalizedRectFromInput(rect);
  return [
    { x: normalized.left, y: normalized.top },
    { x: normalized.right, y: normalized.top },
    { x: normalized.right, y: normalized.bottom },
    { x: normalized.left, y: normalized.bottom },
  ];
}

function polygonBoundingRect(points = []) {
  if (!Array.isArray(points) || !points.length) return normalizedRectFromInput();
  const xs = points.map(point => Number(point.x));
  const ys = points.map(point => Number(point.y));
  return normalizedRectFromInput({
    left: Math.min(...xs),
    top: Math.min(...ys),
    right: Math.max(...xs),
    bottom: Math.max(...ys),
  });
}

function parsePositiveNumber(value) {
  const parsed = Number(String(value ?? '').trim());
  return Number.isFinite(parsed) && parsed > 0 ? parsed : null;
}

function unitToFeet(value, unit) {
  const normalized = String(unit || '').trim().toLowerCase();
  if (!Number.isFinite(value) || value <= 0) return null;
  switch (normalized) {
    case 'ft':
    case 'foot':
    case 'feet':
    case "'":
      return value;
    case 'in':
    case 'inch':
    case 'inches':
    case '"':
      return value / 12;
    case 'mm':
      return value / 304.8;
    case 'cm':
      return value / 30.48;
    case 'm':
      return value * 3.280839895;
    default:
      return null;
  }
}

function scopeMeasureToFeet(parameters = {}, valueKey, unitKey) {
  const value = parsePositiveNumber(parameters?.[valueKey]);
  if (value === null) return null;
  return unitToFeet(value, parameters?.[unitKey]);
}

function pushExpectedDimension(dimensions, seen, name, feet) {
  if (!Number.isFinite(feet) || feet <= 0) return;
  const key = `${name}:${feet.toFixed(6)}`;
  if (seen.has(key)) return;
  seen.add(key);
  dimensions.push({ name, feet });
}

function scopeExpectedDimensions(scope) {
  const parameters = scope?.parameters || {};
  const dimensions = [];
  const seen = new Set();
  const panelWidth = scopeMeasureToFeet(parameters, 'panelWidth', 'panelWidthUnit');
  const panelLength = scopeMeasureToFeet(parameters, 'panelLength', 'panelLengthUnit');
  const perimeterTrimLength = scopeMeasureToFeet(parameters, 'perimeterTrimLength', 'perimeterTrimLengthUnit');
  const plankWidth = scopeMeasureToFeet(parameters, 'plankWidth', 'plankWidthUnit');
  const spacing = scopeMeasureToFeet(parameters, 'spacing', 'spacingUnit');
  const stockLength = scopeMeasureToFeet(parameters, 'stockLength', 'stockLengthUnit');
  const maxConnectorSpacing = scopeMeasureToFeet(parameters, 'maxConnectorSpacing', 'maxConnectorSpacingUnit');
  const railLength = scopeMeasureToFeet(parameters, 'railLength', 'railLengthUnit');
  const minRailSpacing = scopeMeasureToFeet(parameters, 'minRailSpacing', 'minRailSpacingUnit');
  const maxRailSpacing = scopeMeasureToFeet(parameters, 'maxRailSpacing', 'maxRailSpacingUnit');
  const revealSpacing = scopeMeasureToFeet(parameters, 'revealSpacing', 'revealSpacingUnit');

  pushExpectedDimension(dimensions, seen, 'panelWidth', panelWidth);
  pushExpectedDimension(dimensions, seen, 'panelLength', panelLength);
  pushExpectedDimension(dimensions, seen, 'perimeterTrimLength', perimeterTrimLength);
  pushExpectedDimension(dimensions, seen, 'plankWidth', plankWidth);
  pushExpectedDimension(dimensions, seen, 'spacing', spacing);
  if (plankWidth && revealSpacing) pushExpectedDimension(dimensions, seen, 'spacingWithReveal', plankWidth + revealSpacing);
  pushExpectedDimension(dimensions, seen, 'stockLength', stockLength);
  pushExpectedDimension(dimensions, seen, 'maxConnectorSpacing', maxConnectorSpacing);
  pushExpectedDimension(dimensions, seen, 'railLength', railLength);
  pushExpectedDimension(dimensions, seen, 'minRailSpacing', minRailSpacing);
  pushExpectedDimension(dimensions, seen, 'maxRailSpacing', maxRailSpacing);
  return dimensions;
}

function parseScopeSlugFromAnnotationName(uniqueName) {
  const match = String(uniqueName || '').match(/-scope-(.+)-[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i);
  return match ? match[1].toLowerCase() : '';
}

async function listAnnotationsForPage(page, redbeamOnly = false) {
  const result = await bridgeCall('list_annotations', { page, redbeamOnly });
  return Array.isArray(result?.annotations) ? result.annotations : [];
}

async function findAnnotationByArgs(page, args = {}) {
  const target = String(args.annotationId || args.uniqueName || '').trim();
  if (!target) return null;
  const annotations = await listAnnotationsForPage(page, false);
  return annotations.find(annotation => annotation?.id === target || annotation?.uniqueName === target) || null;
}

function pageFromState(state, args = {}) {
  const pages = Number(state?.pages || 0);
  const page = Number.isInteger(args.page) ? Number(args.page) : Number(state?.currentPage || 0);
  if (!Number.isInteger(page) || page < 0 || (pages > 0 && page >= pages)) {
    throw new Error(`Invalid page: ${args.page}`);
  }
  return page;
}

async function resolveRegionSelection(args = {}) {
  const state = await bridgeCall('get_state');
  if (!state?.document) throw new Error('No active Redbeam document path is available.');
  const page = pageFromState(state, args);
  const annotation = await findAnnotationByArgs(page, args);
  let regionPoints = normalizePointArray(args.points);
  let rect = args.rect ? normalizedRectFromInput(args.rect) : null;
  if (!regionPoints.length && Array.isArray(annotation?.points) && annotation.points.length >= 3) {
    regionPoints = normalizePointArray(annotation.points);
  }
  if (!rect) {
    if (regionPoints.length) rect = polygonBoundingRect(regionPoints);
    else if (annotation?.boundingRect) rect = normalizedRectFromInput(annotation.boundingRect);
    else rect = normalizedRectFromInput({ left: 0, top: 0, right: 1, bottom: 1 });
  }
  if (!regionPoints.length) regionPoints = rectToPolygon(rect);
  const calibration = state?.calibration?.isSet ? state.calibration : await bridgeCall('get_scale');
  return { state, document: state.document, page, rect, regionPoints, annotation, calibration };
}

async function resolveScopeContext(page, args = {}, annotation = null) {
  const scopeResult = await bridgeCall('list_scopes', {});
  const scopes = Array.isArray(scopeResult?.scopes) ? scopeResult.scopes : [];
  let scope = null;
  if (args.scopeId) {
    scope = scopes.find(item => String(item?.id || '').toLowerCase() === String(args.scopeId).toLowerCase()) || null;
    if (!scope) throw new Error(`Scope not found: ${args.scopeId}`);
  }
  if (!scope && annotation?.uniqueName) {
    const inferredSlug = parseScopeSlugFromAnnotationName(annotation.uniqueName);
    if (inferredSlug) scope = scopes.find(item => String(item?.id || '').toLowerCase() === inferredSlug) || null;
  }
  if (!scope) {
    const pageScopes = scopes.filter(item => Array.isArray(item?.pages) && item.pages.includes(page));
    if (pageScopes.length === 1) scope = pageScopes[0];
  }
  return { scope, scopes, expectedDimensions: scopeExpectedDimensions(scope) };
}

function addPdfPointsToExpectedDimensions(dimensions = [], feetPerPdfPoint = 0) {
  if (!(feetPerPdfPoint > 0)) return [];
  return dimensions
    .filter(item => Number.isFinite(item?.feet) && item.feet > 0)
    .map(item => ({ ...item, pdfPoints: item.feet / feetPerPdfPoint }));
}

function runPythonPdfGeometry(payload) {
  const child = spawnSync(PDF_GEOMETRY_PYTHON, ['-c', PDF_GEOMETRY_PYTHON_SCRIPT], {
    input: JSON.stringify(payload),
    encoding: 'utf8',
    maxBuffer: 20 * 1024 * 1024,
    timeout: PDF_GEOMETRY_TIMEOUT_MS,
  });
  if (child.error) throw child.error;
  if (child.status !== 0) {
    throw new Error((child.stderr || child.stdout || `PDF geometry python exited with code ${child.status}`).trim());
  }
  const parsed = JSON.parse(child.stdout || '{}');
  if (parsed.error) throw new Error(parsed.error);
  return parsed;
}

async function extractPageGeometry(args = {}) {
  const selection = await resolveRegionSelection(args);
  const result = runPythonPdfGeometry({
    mode: 'extract',
    document: selection.document,
    page: selection.page,
    rect: selection.rect,
    regionPoints: selection.regionPoints,
    includeText: args.includeText !== false,
    includeVectors: args.includeVectors !== false,
    maxTextItems: clampNumber(args.maxTextItems, 1, 500, 60),
    maxSegments: clampNumber(args.maxSegments, 1, 4000, 400),
    curveSteps: clampNumber(args.curveSteps, 4, 32, 10),
    minSegmentLength: Math.max(0, Number(args.minSegmentLength || 0)),
  });
  return {
    ...result,
    activeDocument: selection.document,
    activePage: selection.page,
    annotationSource: selection.annotation?.uniqueName || null,
  };
}

async function analyzeRegionPatterns(args = {}) {
  const selection = await resolveRegionSelection(args);
  const scopeContext = await resolveScopeContext(selection.page, args, selection.annotation);
  const feetPerPdfPoint = Number(selection.calibration?.feetPerPdfPoint || 0);
  const expectedDimensions = addPdfPointsToExpectedDimensions(scopeContext.expectedDimensions, feetPerPdfPoint);
  const result = runPythonPdfGeometry({
    mode: 'analyze',
    document: selection.document,
    page: selection.page,
    rect: selection.rect,
    regionPoints: selection.regionPoints,
    maxSegments: clampNumber(args.maxSegments, 1, 4000, 800),
    maxClusters: clampNumber(args.maxClusters, 1, 8, 6),
    maxSampleSegments: clampNumber(args.maxSampleSegments, 1, 30, 12),
    minSegmentLength: Math.max(0.5, Number(args.minSegmentLength || 4)),
    feetPerPdfPoint: feetPerPdfPoint > 0 ? feetPerPdfPoint : undefined,
    expectedDimensions,
  });
  return {
    ...result,
    calibration: selection.calibration,
    scope: scopeContext.scope
      ? {
          id: scopeContext.scope.id,
          label: scopeContext.scope.label,
          type: scopeContext.scope.type,
          parameters: scopeContext.scope.parameters,
        }
      : null,
    expectedDimensions,
    annotationSource: selection.annotation?.uniqueName || null,
  };
}

async function traceFinishRegion(args = {}) {
  const selection = await resolveRegionSelection(args);
  const result = runPythonPdfGeometry({
    mode: 'trace',
    document: selection.document,
    page: selection.page,
    rect: selection.rect,
    regionPoints: selection.regionPoints,
    maxSegments: clampNumber(args.maxSegments, 1, 5000, 1200),
    maxCandidates: clampNumber(args.maxCandidates, 1, 10, 5),
    rasterSize: clampNumber(args.rasterSize, 256, 2000, 1200),
    closeKernelPixels: clampNumber(args.closeKernelPixels, 1, 15, 5),
    minCandidateAreaShare: Math.max(0.001, Math.min(0.25, Number(args.minCandidateAreaShare || 0.01))),
  });
  if (!Array.isArray(result.candidatePolygons) || !result.candidatePolygons.length) {
    result.note = 'No closed preview candidate polygons were detected from native PDF geometry in the requested region.';
  }
  result.annotationSource = selection.annotation?.uniqueName || null;
  return result;
}

async function compareMarkupToPdfGeometry(args = {}) {
  const selection = await resolveRegionSelection(args);
  const scopeContext = await resolveScopeContext(selection.page, args, selection.annotation);
  const feetPerPdfPoint = Number(selection.calibration?.feetPerPdfPoint || 0);
  const expectedDimensions = addPdfPointsToExpectedDimensions(scopeContext.expectedDimensions, feetPerPdfPoint);
  const result = runPythonPdfGeometry({
    mode: 'compare',
    document: selection.document,
    page: selection.page,
    rect: selection.rect,
    regionPoints: selection.regionPoints,
    maxSegments: clampNumber(args.maxSegments, 1, 5000, 1000),
    maxCandidates: clampNumber(args.maxCandidates, 1, 10, 3),
    edgeTolerancePdfPoints: Math.max(1, Number(args.edgeTolerancePdfPoints || 8)),
    feetPerPdfPoint: feetPerPdfPoint > 0 ? feetPerPdfPoint : undefined,
    expectedDimensions,
  });
  return {
    ...result,
    calibration: selection.calibration,
    scope: scopeContext.scope
      ? {
          id: scopeContext.scope.id,
          label: scopeContext.scope.label,
          type: scopeContext.scope.type,
          parameters: scopeContext.scope.parameters,
        }
      : null,
    expectedDimensions,
    annotationSource: selection.annotation?.uniqueName || null,
  };
}

const pointSchema = {
  type: 'object',
  properties: { x: { type: 'number' }, y: { type: 'number' } },
  required: ['x', 'y'],
};

const rectSchema = {
  type: 'object',
  properties: {
    left: { type: 'number' }, top: { type: 'number' }, right: { type: 'number' }, bottom: { type: 'number' },
    x1: { type: 'number' }, y1: { type: 'number' }, x2: { type: 'number' }, y2: { type: 'number' },
  },
};

const pageSchema = { type: 'integer', description: 'Zero-based page number.' };

const tools = [
  {
    name: 'redbeam_get_capabilities',
    description: 'Get the REDBEAM MCP v2 project, document, window, command, query, review, background-job, targeting, and v1 compatibility contract.',
    inputSchema: { type: 'object', properties: {}, additionalProperties: false },
    annotations: READ_ONLY_ANNOTATIONS,
  },
  {
    name: 'redbeam_execute_query',
    description: 'Run an authoritative REDBEAM MCP v2 project query. Prefer the typed query tools when one exists; this generic entry point is retained for forward compatibility.',
    inputSchema: {
      type: 'object',
      required: ['query'],
      properties: {
        ...TARGET_PROPERTIES,
        query: { type: 'string', enum: PROJECT_QUERY_NAMES },
        parameters: { type: 'object' },
      },
      additionalProperties: false,
    },
    annotations: READ_ONLY_ANNOTATIONS,
  },
  {
    name: 'redbeam_propose_command',
    description: 'Propose a REDBEAM MCP v2 mutation for in-app review. Prefer the typed proposal tools when one exists. Success creates a proposal and never means it was accepted or exported.',
    inputSchema: {
      type: 'object',
      required: ['command', 'payload'],
      properties: {
        ...PROPOSAL_META_PROPERTIES,
        command: { type: 'string', enum: PROJECT_COMMAND_NAMES },
        payload: { type: 'object' },
      },
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: false, openWorldHint: false },
  },
  ...projectQueryTools,
  ...projectCommandTools,
  {
    name: 'redbeam_get_state',
    description: 'Get current Redbeam/Okular project, document, window, viewport, visible page, zoom, calibration, and negotiated capability state.',
    inputSchema: { type: 'object', properties: { ...TARGET_PROPERTIES }, additionalProperties: false },
    annotations: READ_ONLY_ANNOTATIONS,
  },
  {
    name: 'redbeam_screenshot_viewport',
    description: 'Capture the current Okular viewport as a PNG image, with visible-page coordinate metadata for visual AI reasoning.',
    inputSchema: { type: 'object', properties: {} },
    annotations: READ_ONLY_ANNOTATIONS,
  },
  {
    name: 'redbeam_get_ui_state',
    description: 'Inspect the focused REDBEAM window and its named controls without focusing, raising, resizing, or clicking the application.',
    inputSchema: { type: 'object', properties: { ...TARGET_PROPERTIES }, additionalProperties: false },
    annotations: READ_ONLY_ANNOTATIONS,
  },
  {
    name: 'redbeam_list_ui_actions',
    description: 'List stable REDBEAM QAction and named-control targets that can be used for deterministic in-process UI navigation.',
    inputSchema: { type: 'object', properties: { ...TARGET_PROPERTIES }, additionalProperties: false },
    annotations: READ_ONLY_ANNOTATIONS,
  },
  {
    name: 'redbeam_invoke_ui_action',
    description: 'Operate a stable, named control inside the focused REDBEAM window. This changes transient UI state only and never injects input into another application.',
    inputSchema: {
      type: 'object',
      required: ['target'],
      properties: {
        ...TARGET_PROPERTIES,
        target: { type: 'string', description: 'QAction or named-widget objectName returned by redbeam_list_ui_actions.' },
        operation: { type: 'string', enum: ['click', 'trigger', 'focus', 'hover', 'clear_hover', 'button_down', 'button_up', 'context_menu', 'set_index', 'set_text', 'set_value', 'activate_index', 'activate_text', 'activate_path', 'double_click_path', 'expand_all', 'collapse_all'], default: 'click' },
        index: { type: 'integer', description: 'Tab, stack, combo, list, or page value used by set_index/activate_index.' },
        text: { type: 'string', maxLength: 2000, description: 'Non-secret field text, an exact visible tree-row label, or a path inside the visible project tree root.' },
        value: { type: 'number', description: 'Numeric value used by set_value on sliders and spin boxes.' },
      },
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: false, openWorldHint: false },
  },
  {
    name: 'redbeam_send_ui_shortcut',
    description: 'Dispatch a REDBEAM shortcut in-process (for example Ctrl+K) without OS-level keyboard injection or stealing focus from the user.',
    inputSchema: {
      type: 'object',
      required: ['shortcut'],
      properties: {
        ...TARGET_PROPERTIES,
        shortcut: { type: 'string', description: 'Portable Qt shortcut text such as Ctrl+K, Ctrl+P, Esc, or F7.' },
      },
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: false, openWorldHint: false },
  },
  {
    name: 'redbeam_screenshot_window',
    description: 'Render the complete focused REDBEAM client window to PNG at 1x or 2x without focusing, raising, moving, or exposing pixels from other applications.',
    inputSchema: {
      type: 'object',
      properties: {
        ...TARGET_PROPERTIES,
        scale: { type: 'number', minimum: 1, maximum: 2, default: 1 },
      },
      additionalProperties: false,
    },
    annotations: READ_ONLY_ANNOTATIONS,
  },
  {
    name: 'redbeam_prepare_visual_test',
    description: 'Resize only a Qt offscreen/minimal REDBEAM instance to a deterministic visual-regression viewport. Visible desktop windows are rejected so the user is never disturbed.',
    inputSchema: {
      type: 'object',
      properties: {
        ...TARGET_PROPERTIES,
        width: { type: 'integer', minimum: 800, maximum: 3840, default: 1600 },
        height: { type: 'integer', minimum: 600, maximum: 2160, default: 1000 },
        scenario: { type: 'string', maxLength: 80, description: 'Optional deterministic UI scenario name used to configure responsive sidebar geometry.' },
      },
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: true, openWorldHint: false },
  },
  {
    name: 'redbeam_start_takeoff_inference',
    description: 'Start a local ML takeoff-inference job for a scope. The job renders candidate pages and proposes markups for review; automatic acceptance is never allowed. Poll with redbeam_get_job_status and resume with redbeam_resume_takeoff_inference.',
    inputSchema: {
      type: 'object',
      properties: {
        ...TARGET_PROPERTIES,
        scopeId: { type: 'string', minLength: 1 },
        estimateId: { type: 'string' },
        candidatePages: { type: 'array', items: { type: 'integer', minimum: 1 }, description: 'One-based page numbers to analyze.' },
        documentSha256: { type: 'string' },
        drawingEvidence: { type: 'object' },
        modelVersion: { type: 'string' },
        cacheRoot: { type: 'string' },
        shadowMode: { type: 'boolean', default: false },
      },
      required: ['scopeId'],
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: false, openWorldHint: false },
  },
  {
    name: 'redbeam_resume_takeoff_inference',
    description: 'Resume a previously started takeoff-inference job from its cache checkpoint.',
    inputSchema: {
      type: 'object',
      properties: {
        ...TARGET_PROPERTIES,
        jobId: { type: 'string', minLength: 1 },
        cacheRoot: { type: 'string' },
      },
      required: ['jobId'],
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: false, openWorldHint: false },
  },
  {
    name: 'redbeam_cancel_takeoff_inference',
    description: 'Request cancellation of a running takeoff-inference job.',
    inputSchema: {
      type: 'object',
      properties: {
        ...TARGET_PROPERTIES,
        jobId: { type: 'string', minLength: 1 },
      },
      required: ['jobId'],
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: true, idempotentHint: true, openWorldHint: false },
  },
  {
    name: 'redbeam_generate_takeoff_export',
    description: 'Generate the takeoff report PDF and TSV into the project-managed drafts area and propose the artifact record for review. Blocks with labeled blockers when any scope is incomplete in any project document. Save As delivery of the files remains a manual REDBEAM action.',
    inputSchema: {
      type: 'object',
      properties: {
        ...TARGET_PROPERTIES,
        idempotencyKey: { type: 'string', minLength: 1, description: 'Replay-safe key for the artifact proposal.' },
        actorId: { type: 'string', minLength: 1 },
      },
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: false, idempotentHint: false, openWorldHint: false },
  },
  {
    name: 'redbeam_search_text',
    description: 'Search document text and return page numbers, match text, and normalized bounding rectangles. Falls back to OCR on fit-page viewport screenshots when the PDF text layer does not contain the query.',
    inputSchema: {
      type: 'object',
      properties: {
        query: { type: 'string' },
        startPage: pageSchema,
        endPage: pageSchema,
        maxResults: { type: 'integer', default: 25 },
        caseSensitive: { type: 'boolean', default: false },
        useOcrFallback: { type: 'boolean', default: true },
      },
      required: ['query'],
    },
  },
  {
    name: 'redbeam_go_to_page',
    description: 'Navigate to a zero-based page number.',
    inputSchema: { type: 'object', properties: { page: pageSchema, oneBased: { type: 'boolean', default: false } }, required: ['page'] },
  },
  {
    name: 'redbeam_center_on_rect',
    description: 'Center the viewport on a normalized page rectangle. Optionally set a fixed zoom factor.',
    inputSchema: {
      type: 'object',
      properties: { page: pageSchema, rect: rectSchema, zoomFactor: { type: 'number' } },
      required: ['page', 'rect'],
    },
  },
  {
    name: 'redbeam_get_scale',
    description: 'Get the current Redbeam calibration scale.',
    inputSchema: { type: 'object', properties: {} },
  },
  {
    name: 'redbeam_list_scopes',
    description: 'Legacy v1 compatibility: list scope definitions embedded in the focused document. For project-owned v2 scopes use redbeam_list_project_scopes.',
    inputSchema: { type: 'object', properties: {} },
  },
  {
    name: 'redbeam_get_scope_calculation',
    description: 'Legacy v1 compatibility: get the focused-document shared all-page calculation status used by the classic desktop totals UI. For immutable v2 results use redbeam_get_calculation_result.',
    inputSchema: {
      type: 'object',
      properties: {
        scopeId: { type: 'string' },
        id: { type: 'string', description: 'Alias for scopeId.' },
      },
      required: ['scopeId'],
    },
  },
  {
    name: 'redbeam_create_scope',
    description: 'Legacy v1 direct mutation: create a scope definition in the focused document. For project-owned review-safe scopes use redbeam_propose_create_scope. Dimensional specifications are deliberately blank in the product defaults, so the new scope cannot calculate until they are supplied; the response reports readyToCalculate and requiredSpecifications.',
    inputSchema: {
      type: 'object',
      properties: {
        label: { type: 'string' },
        type: { type: 'string', description: 'Baffle, Baffle Cassette, Panels, or Planks.' },
        parameters: { type: 'object', description: 'Optional scope parameter overrides such as panelWidth, panelWidthUnit, scopeColor.' },
        scopeColor: { type: 'string', description: 'Optional color override, e.g. #f72585.' },
        color: { type: 'string', description: 'Alias for scopeColor.' },
      },
    },
  },
  {
    name: 'redbeam_update_scope',
    description: 'Legacy v1 direct mutation: update a focused-document scope. For project-owned scope specifications use redbeam_propose_update_scope_specifications. Parameter keys the scope\'s product type does not define are still stored but reported back in unrecognizedParameters; the response also reports readyToCalculate and requiredSpecifications.',
    inputSchema: {
      type: 'object',
      properties: {
        scopeId: { type: 'string' },
        id: { type: 'string', description: 'Alias for scopeId.' },
        label: { type: 'string' },
        type: { type: 'string', description: 'Baffle, Baffle Cassette, Panels, or Planks.' },
        parameters: { type: 'object' },
        replaceParameters: { type: 'boolean', default: false },
        scopeColor: { type: 'string' },
        color: { type: 'string', description: 'Alias for scopeColor.' },
      },
      required: ['scopeId'],
    },
  },
  {
    name: 'redbeam_delete_scope',
    description: 'Legacy v1 direct mutation: delete a focused-document scope. Requires confirm:true and an explicit managed-annotation decision. Project-owned v2 scopes are archived through redbeam_propose_archive_scope.',
    inputSchema: {
      type: 'object',
      properties: {
        scopeId: { type: 'string' },
        id: { type: 'string', description: 'Alias for scopeId.' },
        confirm: { type: 'boolean', default: false, description: 'Must be true to perform deletion.' },
        deleteManagedAnnotations: { type: 'boolean', default: false, description: 'If true, also deletes annotations whose ids belong to this scope.' },
        preserveManagedAnnotations: { type: 'boolean', default: false, description: 'If true, intentionally preserves matching annotations after deleting their scope definition. These annotations become orphaned.' },
      },
      required: ['scopeId'],
    },
  },
  {
    name: 'redbeam_render_page_region',
    description: 'Render a raw source-PDF page region as an image without Redbeam overlays and optionally return Hough line direction analysis. Use this before inferring Pattern Direction from an RCP.',
    inputSchema: {
      type: 'object',
      properties: {
        page: pageSchema,
        rect: rectSchema,
        dpi: { type: 'integer', default: 200 },
        analyzeLines: { type: 'boolean', default: true },
      },
      required: ['page', 'rect'],
    },
  },
  {
    name: 'redbeam_extract_page_geometry',
    description: 'Extract native PDF page geometry: text boxes plus vector line/rect/curve segments with normalized coordinates. Supports rect filtering and bounded output.',
    inputSchema: {
      type: 'object',
      properties: {
        page: pageSchema,
        rect: rectSchema,
        points: { type: 'array', minItems: 3, items: pointSchema },
        annotationId: { type: 'string', description: 'Existing annotation id/uniqueName whose polygon should constrain the region.' },
        uniqueName: { type: 'string', description: 'Alias for annotationId.' },
        includeText: { type: 'boolean', default: true },
        includeVectors: { type: 'boolean', default: true },
        maxTextItems: { type: 'integer', default: 60 },
        maxSegments: { type: 'integer', default: 400 },
        curveSteps: { type: 'integer', default: 10 },
        minSegmentLength: { type: 'number', default: 0 },
      },
      required: ['page'],
    },
  },
  {
    name: 'redbeam_analyze_region_patterns',
    description: 'Analyze native PDF linework in a region for dominant orientations, spacing clusters, and expected panel-dimension matches using the current Redbeam scale/scope when available.',
    inputSchema: {
      type: 'object',
      properties: {
        page: pageSchema,
        rect: rectSchema,
        points: { type: 'array', minItems: 3, items: pointSchema },
        annotationId: { type: 'string', description: 'Existing annotation id/uniqueName whose polygon should define the region.' },
        uniqueName: { type: 'string', description: 'Alias for annotationId.' },
        scopeId: { type: 'string' },
        maxSegments: { type: 'integer', default: 800 },
        maxClusters: { type: 'integer', default: 6 },
        maxSampleSegments: { type: 'integer', default: 12 },
        minSegmentLength: { type: 'number', default: 4 },
      },
      required: ['page'],
    },
  },
  {
    name: 'redbeam_trace_finish_region',
    description: 'Preview-only native geometry tracing. Returns candidate polygons inferred from PDF linework inside a region; does not create annotations.',
    inputSchema: {
      type: 'object',
      properties: {
        page: pageSchema,
        rect: rectSchema,
        points: { type: 'array', minItems: 3, items: pointSchema },
        annotationId: { type: 'string', description: 'Existing annotation id/uniqueName whose polygon should define the seed region.' },
        uniqueName: { type: 'string', description: 'Alias for annotationId.' },
        maxSegments: { type: 'integer', default: 1200 },
        maxCandidates: { type: 'integer', default: 5 },
        rasterSize: { type: 'integer', default: 1200 },
        closeKernelPixels: { type: 'integer', default: 5 },
        minCandidateAreaShare: { type: 'number', default: 0.01 },
      },
      required: ['page'],
    },
  },
  {
    name: 'redbeam_compare_markup_to_pdf_geometry',
    description: 'Compare an existing/user markup region against native PDF vector patterns inside the polygon and return boundary-support plus preview trace candidates. No annotations are created.',
    inputSchema: {
      type: 'object',
      properties: {
        page: pageSchema,
        rect: rectSchema,
        points: { type: 'array', minItems: 3, items: pointSchema },
        annotationId: { type: 'string', description: 'Existing annotation id/uniqueName to compare against native PDF geometry.' },
        uniqueName: { type: 'string', description: 'Alias for annotationId.' },
        scopeId: { type: 'string' },
        maxSegments: { type: 'integer', default: 1000 },
        maxCandidates: { type: 'integer', default: 3 },
        edgeTolerancePdfPoints: { type: 'number', default: 8 },
      },
      required: ['page'],
    },
  },
  {
    name: 'redbeam_set_scale',
    description: 'Legacy v1 direct mutation: set the focused-document scale from two normalized points and a real-world length, also creating a visible calibration dimension. Use redbeam_propose_set_page_calibration for project state.',
    inputSchema: {
      type: 'object',
      properties: {
        page: pageSchema,
        points: { type: 'array', minItems: 2, maxItems: 2, items: pointSchema },
        realLength: { type: 'string' },
        realFeet: { type: 'number' },
      },
      required: ['page', 'points'],
    },
  },
  {
    name: 'redbeam_create_area',
    description: 'Legacy v1 direct mutation: create an area annotation in the focused document. Use redbeam_propose_create_markup for project-owned review-safe markup.',
    inputSchema: {
      type: 'object',
      properties: { page: pageSchema, scopeId: { type: 'string' }, points: { type: 'array', minItems: 3, items: pointSchema }, rect: rectSchema },
      required: ['page'],
    },
  },
  {
    name: 'redbeam_create_cutout',
    description: 'Legacy v1 direct mutation: create a cutout annotation in the focused document. Use redbeam_propose_create_markup for project-owned review-safe markup.',
    inputSchema: {
      type: 'object',
      properties: { page: pageSchema, scopeId: { type: 'string' }, points: { type: 'array', minItems: 3, items: pointSchema }, rect: rectSchema },
      required: ['page'],
    },
  },
  {
    name: 'redbeam_create_pattern_direction',
    description: 'Create a scoped orientation line. Provide an existing scopeId plus shapeUniqueName/shapeId for an area override, pageDirection=true for a page override, or scopeDirection=true for the document-wide scope default. These targets are mutually exclusive. Existing orientation for the same target is replaced by default.',
    inputSchema: {
      type: 'object',
      properties: {
        page: pageSchema,
        scopeId: { type: 'string' },
        points: { type: 'array', minItems: 2, maxItems: 2, items: pointSchema },
        shapeId: { type: 'string' },
        shapeUniqueName: { type: 'string' },
        pageDirection: { type: 'boolean', default: false },
        scopeDirection: { type: 'boolean', default: false, description: 'Create the scope-wide fallback used on marked pages without a Page or Area override.' },
        duplicatePolicy: { type: 'string', enum: ['replace', 'reject'], default: 'replace', description: 'Replace the existing orientation for the same target, or reject the request with conflict details.' },
      },
      required: ['page', 'scopeId', 'points'],
    },
  },
  {
    name: 'redbeam_create_direction_zone',
    description: 'Create a scoped area polygon and its shape-only Pattern Direction in one operation. Useful for mitered direction-zone takeoffs: inspect the raw PDF first, then pass exact zone points and directionPoints.',
    inputSchema: {
      type: 'object',
      properties: {
        page: pageSchema,
        scopeId: { type: 'string' },
        points: { type: 'array', minItems: 3, items: pointSchema },
        rect: rectSchema,
        directionPoints: { type: 'array', minItems: 2, maxItems: 2, items: pointSchema },
        duplicatePolicy: { type: 'string', enum: ['replace', 'reject'], default: 'replace' },
      },
      required: ['page', 'scopeId', 'directionPoints'],
    },
  },
  {
    name: 'redbeam_create_polyline_measurement',
    description: 'Create a calibrated Redbeam polyline length measurement (LF label if scale is set).',
    inputSchema: {
      type: 'object',
      properties: { page: pageSchema, points: { type: 'array', minItems: 2, items: pointSchema } },
      required: ['page', 'points'],
    },
  },
  {
    name: 'redbeam_create_dimension',
    description: 'Create a calibrated Redbeam dimension line between two normalized points (feet/inches label if scale is set).',
    inputSchema: {
      type: 'object',
      properties: { page: pageSchema, points: { type: 'array', minItems: 2, maxItems: 2, items: pointSchema } },
      required: ['page', 'points'],
    },
  },
  {
    name: 'redbeam_list_annotations',
    description: 'List Redbeam annotations, optionally for one page. Returns ids, contents, geometry, points, and annotation type metadata.',
    inputSchema: { type: 'object', properties: { page: pageSchema, redbeamOnly: { type: 'boolean', default: true } } },
  },
  {
    name: 'redbeam_delete_annotation',
    description: 'Legacy v1 direct mutation: permanently delete a focused-document annotation by id/uniqueName. Requires confirm:true. Prefer redbeam_propose_delete_markup for restorable project markup.',
    inputSchema: {
      type: 'object',
      properties: {
        id: { type: 'string' },
        uniqueName: { type: 'string' },
        confirm: { type: 'boolean', description: 'Must be true to perform direct legacy deletion.' },
      },
      required: ['confirm'],
      anyOf: [{ required: ['id'] }, { required: ['uniqueName'] }],
      additionalProperties: false,
    },
    annotations: { readOnlyHint: false, destructiveHint: true, idempotentHint: false, openWorldHint: false },
  },
];

async function createDirectionZone(args, callBridge = bridgeCall) {
  let area = null;
  try {
    area = await callBridge('create_area', args);
    if (!area || area.ok === false) return bridgeToolResult(area);

    const areaUniqueName = area.annotation?.uniqueName || area.annotation?.id;
    if (!areaUniqueName) {
      return bridgeToolResult({
        ok: false,
        status: 'rejected',
        code: 'area_identity_missing',
        error: 'The new area did not return an annotation identity, so its orientation was not created.',
        area,
      });
    }

    const direction = await callBridge('create_pattern_direction', {
      page: args.page,
      scopeId: args.scopeId,
      points: args.directionPoints,
      shapeUniqueName: areaUniqueName,
      duplicatePolicy: args.duplicatePolicy || 'replace',
    });
    if (!direction || direction.ok === false) {
      const rollback = await callBridge('delete_annotation', { id: areaUniqueName });
      return bridgeToolResult({
        ...(direction || {}),
        ok: false,
        status: 'rolled_back',
        code: direction?.code || 'direction_creation_failed',
        error: direction?.error || 'The orientation could not be created; the newly created area was rolled back.',
        areaRolledBack: rollback?.ok === true,
        rollback,
      });
    }
    return okResult({ ok: true, status: 'created', area, direction });
  } catch (error) {
    const areaUniqueName = area?.annotation?.uniqueName || area?.annotation?.id;
    if (areaUniqueName) {
      try {
        error.rollback = await callBridge('delete_annotation', { id: areaUniqueName });
      } catch (rollbackError) {
        error.rollbackError = rollbackError.message;
      }
    }
    throw error;
  }
}

async function callTool(name, args) {
  const projectRequest = projectRequestForTool(name, args);
  if (projectRequest) {
    return bridgeToolResult(await bridgeCall(projectRequest.method, projectRequest.params));
  }

  switch (name) {
    case 'redbeam_get_capabilities': return bridgeToolResult(await bridgeCall('get_capabilities', args));
    case 'redbeam_execute_query': return bridgeToolResult(await bridgeCall('execute_query', args));
    case 'redbeam_propose_command': return bridgeToolResult(await bridgeCall('execute_command', args));
    case 'redbeam_get_state': return bridgeToolResult(await bridgeCall('get_state', args));
    case 'redbeam_screenshot_viewport': return bridgeImageResult(await bridgeCall('screenshot_viewport', args));
    case 'redbeam_get_ui_state': return bridgeToolResult(await bridgeCall('get_ui_state', args));
    case 'redbeam_list_ui_actions': return bridgeToolResult(await bridgeCall('list_ui_actions', args));
    case 'redbeam_invoke_ui_action': return bridgeToolResult(await bridgeCall('invoke_ui_action', args));
    case 'redbeam_send_ui_shortcut': return bridgeToolResult(await bridgeCall('send_ui_shortcut', args));
    case 'redbeam_screenshot_window': return bridgeImageResult(await bridgeCall('screenshot_window', args));
    case 'redbeam_prepare_visual_test': return bridgeToolResult(await bridgeCall('prepare_visual_test', args));
    case 'redbeam_start_takeoff_inference': return bridgeToolResult(await bridgeCall('start_takeoff_inference', args));
    case 'redbeam_resume_takeoff_inference': return bridgeToolResult(await bridgeCall('resume_takeoff_inference', args));
    case 'redbeam_cancel_takeoff_inference': return bridgeToolResult(await bridgeCall('cancel_takeoff_inference', args));
    case 'redbeam_generate_takeoff_export': return bridgeToolResult(await bridgeCall('generate_takeoff_export', args));
    case 'redbeam_search_text': {
      const textResult = await bridgeCall('search_text', args);
      const queryNorm = normalizeSearchText(args?.query, Boolean(args?.caseSensitive));
      const shouldUseOcr = args?.useOcrFallback !== false && queryNorm.length > 0 && (!Array.isArray(textResult.results) || textResult.results.length === 0);
      return okResult(shouldUseOcr ? await ocrFallbackSearch(args, textResult) : { ...textResult, searchMode: 'text-layer', ocrAttempted: false });
    }
    case 'redbeam_go_to_page': return bridgeToolResult(await bridgeCall('go_to_page', args));
    case 'redbeam_center_on_rect': return bridgeToolResult(await bridgeCall('center_on_rect', args));
    case 'redbeam_get_scale': return bridgeToolResult(await bridgeCall('get_scale', args));
    case 'redbeam_list_scopes': return bridgeToolResult(await bridgeCall('list_scopes', args));
    case 'redbeam_get_scope_calculation': return bridgeToolResult(await bridgeCall('get_scope_calculation', args));
    case 'redbeam_create_scope': return bridgeToolResult(await bridgeCall('create_scope', args));
    case 'redbeam_update_scope': return bridgeToolResult(await bridgeCall('update_scope', args));
    case 'redbeam_delete_scope': return bridgeToolResult(await bridgeCall('delete_scope', args));
    case 'redbeam_render_page_region': return imageResult(await renderRawPageRegion(args));
    case 'redbeam_extract_page_geometry': return okResult(await extractPageGeometry(args));
    case 'redbeam_analyze_region_patterns': return okResult(await analyzeRegionPatterns(args));
    case 'redbeam_trace_finish_region': return okResult(await traceFinishRegion(args));
    case 'redbeam_compare_markup_to_pdf_geometry': return okResult(await compareMarkupToPdfGeometry(args));
    case 'redbeam_set_scale': return bridgeToolResult(await bridgeCall('set_scale', args));
    case 'redbeam_create_area': return bridgeToolResult(await bridgeCall('create_area', args));
    case 'redbeam_create_cutout': return bridgeToolResult(await bridgeCall('create_cutout', args));
    case 'redbeam_create_pattern_direction': return bridgeToolResult(await bridgeCall('create_pattern_direction', args));
    case 'redbeam_create_direction_zone': return createDirectionZone(args);
    case 'redbeam_create_polyline_measurement': return bridgeToolResult(await bridgeCall('create_polyline_measurement', args));
    case 'redbeam_create_dimension': return bridgeToolResult(await bridgeCall('create_dimension', args));
    case 'redbeam_list_annotations': return bridgeToolResult(await bridgeCall('list_annotations', args));
    case 'redbeam_delete_annotation': {
      if (args?.confirm !== true) {
        return bridgeToolResult({
          ok: false,
          code: 'confirmation_required',
          error: 'Set confirm:true to delete this legacy document annotation directly.',
        });
      }
      const { confirm, ...params } = args;
      return bridgeToolResult(await bridgeCall('delete_annotation', params));
    }
    default: throw new Error(`Unknown Redbeam tool: ${name}`);
  }
}

function send(message) {
  process.stdout.write(JSON.stringify(message) + '\n');
}

function sendError(id, code, message) {
  send({ jsonrpc: '2.0', id, error: { code, message } });
}

async function handleRequest(request) {
  const { id, method, params } = request;
  try {
    if (method === 'initialize') {
      send({
        jsonrpc: '2.0',
        id,
        result: {
          protocolVersion: params?.protocolVersion || '2024-11-05',
          capabilities: { tools: {} },
          serverInfo: SERVER_INFO,
        },
      });
      return;
    }
    if (method === 'notifications/initialized') return;
    if (method === 'ping') {
      send({ jsonrpc: '2.0', id, result: {} });
      return;
    }
    if (method === 'tools/list') {
      send({ jsonrpc: '2.0', id, result: { tools } });
      return;
    }
    if (method === 'tools/call') {
      const result = await callTool(params?.name, params?.arguments || {});
      send({ jsonrpc: '2.0', id, result });
      return;
    }
    sendError(id, -32601, `Method not found: ${method}`);
  } catch (error) {
    send({
      jsonrpc: '2.0',
      id,
      result: {
        isError: true,
        content: textContent(error && error.stack ? error.stack : String(error)),
      },
    });
  }
}

function startServer() {
  let stdinBuffer = '';
  process.stdin.setEncoding('utf8');
  process.stdin.on('data', chunk => {
    stdinBuffer += chunk;
    while (true) {
      const newline = stdinBuffer.indexOf('\n');
      if (newline < 0) break;
      const line = stdinBuffer.slice(0, newline).trim();
      stdinBuffer = stdinBuffer.slice(newline + 1);
      if (!line) continue;
      try {
        const request = JSON.parse(line);
        handleRequest(request);
      } catch (error) {
        sendError(null, -32700, `Parse error: ${error.message}`);
      }
    }
  });

  process.stderr.write(`Redbeam MCP server started. Discovery: ${DISCOVERY_FILE}\n`);
}

if (require.main === module) {
  startServer();
}

module.exports = {
  bridgeToolResult,
  callTool,
  createDirectionZone,
  projectRequestForTool,
  startServer,
  tools,
};
