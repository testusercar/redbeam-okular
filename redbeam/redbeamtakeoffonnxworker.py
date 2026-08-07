"""Local JSONL ONNX worker for REDBEAM ceiling-area proposals.

The worker intentionally has no network code. It reads only model-input renders
and a versioned ONNX model from local paths supplied by REDBEAM.
"""

from __future__ import annotations

import json
import hashlib
import math
import os
import re
import struct
import sys
import uuid
import zlib
from collections import defaultdict, deque
from pathlib import Path
from typing import Any

try:
    import numpy as np
except ImportError as exc:  # pragma: no cover - packaging capability failure
    raise SystemExit(f"NumPy is required by the local REDBEAM worker: {exc}")

try:
    import onnxruntime as ort
except ImportError:  # pragma: no cover - reported through capabilities
    ort = None


PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
TILE_NAME = re.compile(r"tile-(\d+)-(\d+)\.png$", re.IGNORECASE)
SESSIONS: dict[str, Any] = {}
CANCELLED: set[str] = set()
SCOPE_TOKEN = re.compile(r"[a-z0-9]+", re.IGNORECASE)


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while block := stream.read(4 * 1024 * 1024):
            digest.update(block)
    return digest.hexdigest().upper()


def _active_registry_model(registry_path: Path) -> Path:
    payload = json.loads(registry_path.read_text(encoding="utf-8"))
    active = payload.get("active")
    entry = payload.get("versions", {}).get(active)
    if not active or not entry or not entry.get("production_eligible"):
        raise RuntimeError("no validated active model is registered")
    model = Path(entry["model_path"])
    if not model.is_file() or _sha256(model) != str(entry.get("model_sha256", "")).upper():
        raise RuntimeError("active model failed its SHA-256 integrity check")
    return model


def _paeth(left: int, above: int, upper_left: int) -> int:
    estimate = left + above - upper_left
    distances = (abs(estimate - left), abs(estimate - above), abs(estimate - upper_left))
    return (left, above, upper_left)[distances.index(min(distances))]


def read_png(path: str | os.PathLike[str]) -> np.ndarray:
    """Decode the 8-bit non-interlaced grayscale/RGB/RGBA PNGs written by Qt."""
    data = Path(path).read_bytes()
    if not data.startswith(PNG_SIGNATURE):
        raise ValueError(f"Not a PNG file: {path}")
    position = len(PNG_SIGNATURE)
    compressed = bytearray()
    width = height = bit_depth = color_type = interlace = 0
    while position + 12 <= len(data):
        length = struct.unpack(">I", data[position : position + 4])[0]
        kind = data[position + 4 : position + 8]
        chunk = data[position + 8 : position + 8 + length]
        position += length + 12
        if kind == b"IHDR":
            width, height, bit_depth, color_type, _, _, interlace = struct.unpack(">IIBBBBB", chunk)
        elif kind == b"IDAT":
            compressed.extend(chunk)
        elif kind == b"IEND":
            break
    channels = {0: 1, 2: 3, 4: 2, 6: 4}.get(color_type)
    if bit_depth != 8 or channels is None or interlace != 0:
        raise ValueError("The local worker supports Qt's 8-bit non-interlaced grayscale/RGB/RGBA PNG output")
    raw = zlib.decompress(bytes(compressed))
    stride = width * channels
    rows = np.empty((height, stride), dtype=np.uint8)
    previous = np.zeros(stride, dtype=np.uint8)
    offset = 0
    for row_index in range(height):
        filter_type = raw[offset]
        offset += 1
        source = np.frombuffer(raw, dtype=np.uint8, count=stride, offset=offset).astype(np.int16)
        offset += stride
        result = np.empty(stride, dtype=np.uint8)
        for index in range(stride):
            left = int(result[index - channels]) if index >= channels else 0
            above = int(previous[index])
            upper_left = int(previous[index - channels]) if index >= channels else 0
            if filter_type == 0:
                predictor = 0
            elif filter_type == 1:
                predictor = left
            elif filter_type == 2:
                predictor = above
            elif filter_type == 3:
                predictor = (left + above) // 2
            elif filter_type == 4:
                predictor = _paeth(left, above, upper_left)
            else:
                raise ValueError(f"Unsupported PNG filter {filter_type}")
            result[index] = (int(source[index]) + predictor) & 0xFF
        rows[row_index] = result
        previous = result
    pixels = rows.reshape(height, width, channels)
    if channels == 1:
        return np.repeat(pixels, 3, axis=2)
    if channels == 2:
        return np.repeat(pixels[:, :, :1], 3, axis=2)
    return pixels[:, :, :3]


def _sigmoid(values: np.ndarray) -> np.ndarray:
    return 1.0 / (1.0 + np.exp(-np.clip(values, -30.0, 30.0)))


def _resize_nearest(values: np.ndarray, height: int, width: int) -> np.ndarray:
    y = np.minimum(values.shape[0] - 1, np.linspace(0, values.shape[0] - 1, height).astype(np.int64))
    x = np.minimum(values.shape[1] - 1, np.linspace(0, values.shape[1] - 1, width).astype(np.int64))
    return values[np.ix_(y, x)]


def _line_evidence(image: np.ndarray) -> np.ndarray:
    gray = image.astype(np.float32).mean(axis=2) / 255.0
    horizontal = np.zeros_like(gray)
    vertical = np.zeros_like(gray)
    horizontal[:, 1:] = np.abs(gray[:, 1:] - gray[:, :-1])
    vertical[1:, :] = np.abs(gray[1:, :] - gray[:-1, :])
    darkness = np.clip((0.92 - gray) / 0.92, 0.0, 1.0)
    return np.clip(np.maximum(horizontal, vertical) * 3.0 + darkness * 0.15, 0.0, 1.0)


def _components(mask: np.ndarray, minimum_pixels: int) -> list[np.ndarray]:
    values = np.asarray(mask, dtype=bool)
    height, width = values.shape
    parents: list[int] = []
    sizes: list[int] = []
    runs: list[tuple[int, int, int, int]] = []
    previous: list[tuple[int, int, int]] = []

    def root(node: int) -> int:
        while parents[node] != node:
            parents[node] = parents[parents[node]]
            node = parents[node]
        return node

    def union(left: int, right: int) -> None:
        left_root, right_root = root(left), root(right)
        if left_root == right_root:
            return
        if sizes[left_root] < sizes[right_root]:
            left_root, right_root = right_root, left_root
        parents[right_root] = left_root
        sizes[left_root] += sizes[right_root]

    for y in range(height):
        padded = np.pad(values[y], (1, 1))
        changes = np.flatnonzero(padded[1:] != padded[:-1])
        current: list[tuple[int, int, int]] = []
        for start, end in zip(changes[::2], changes[1::2]):
            node = len(parents)
            parents.append(node)
            sizes.append(int(end - start))
            start, end = int(start), int(end)
            for previous_start, previous_end, previous_node in previous:
                if previous_end <= start:
                    continue
                if previous_start >= end:
                    break
                union(node, previous_node)
            current.append((start, end, node))
            runs.append((y, start, end, node))
        previous = current

    grouped: dict[int, list[tuple[int, int, int]]] = defaultdict(list)
    counts: dict[int, int] = defaultdict(int)
    for y, start, end, node in runs:
        identifier = root(node)
        grouped[identifier].append((y, start, end))
        counts[identifier] += end - start
    output: list[np.ndarray] = []
    for identifier in sorted(grouped):
        if counts[identifier] < minimum_pixels:
            continue
        component = np.zeros((height, width), dtype=bool)
        for y, start, end in grouped[identifier]:
            component[y, start:end] = True
        output.append(component)
    return output


def _boundary_edges(mask: np.ndarray) -> set[tuple[tuple[int, int], tuple[int, int]]]:
    values = np.asarray(mask, dtype=bool)
    height, width = values.shape
    edges: set[tuple[tuple[int, int], tuple[int, int]]] = set()
    above = np.zeros_like(values)
    above[1:] = values[:-1]
    right = np.zeros_like(values)
    right[:, :-1] = values[:, 1:]
    below = np.zeros_like(values)
    below[:-1] = values[1:]
    left = np.zeros_like(values)
    left[:, 1:] = values[:, :-1]
    for y, x in zip(*np.nonzero(values & ~above)):
        edges.add(((int(x), int(y)), (int(x) + 1, int(y))))
    for y, x in zip(*np.nonzero(values & ~right)):
        edges.add(((int(x) + 1, int(y)), (int(x) + 1, int(y) + 1)))
    for y, x in zip(*np.nonzero(values & ~below)):
        edges.add(((int(x) + 1, int(y) + 1), (int(x), int(y) + 1)))
    for y, x in zip(*np.nonzero(values & ~left)):
        edges.add(((int(x), int(y) + 1), (int(x), int(y))))
    return edges


def _signed_area(points: list[tuple[float, float]]) -> float:
    return 0.5 * sum(
        left[0] * right[1] - right[0] * left[1]
        for left, right in zip(points, points[1:] + points[:1])
    )


def _orientation(a: tuple[float, float], b: tuple[float, float], c: tuple[float, float]) -> float:
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


def _on_segment(point: tuple[float, float], start: tuple[float, float], end: tuple[float, float]) -> bool:
    return abs(_orientation(start, end, point)) <= 1e-6 and min(start[0], end[0]) - 1e-6 <= point[0] <= max(start[0], end[0]) + 1e-6 and min(start[1], end[1]) - 1e-6 <= point[1] <= max(start[1], end[1]) + 1e-6


def _segments_intersect(a: tuple[float, float], b: tuple[float, float], c: tuple[float, float], d: tuple[float, float]) -> bool:
    values = (_orientation(a, b, c), _orientation(a, b, d), _orientation(c, d, a), _orientation(c, d, b))
    if ((values[0] > 1e-6 and values[1] < -1e-6) or (values[0] < -1e-6 and values[1] > 1e-6)) and ((values[2] > 1e-6 and values[3] < -1e-6) or (values[2] < -1e-6 and values[3] > 1e-6)):
        return True
    return any(
        abs(value) <= 1e-6 and _on_segment(point, start, end)
        for value, point, start, end in (
            (values[0], c, a, b),
            (values[1], d, a, b),
            (values[2], a, c, d),
            (values[3], b, c, d),
        )
    )


def _valid_ring(points: list[tuple[float, float]], width: int, height: int) -> bool:
    if len(points) < 3 or abs(_signed_area(points)) <= 1e-6:
        return False
    if any(not (0.0 <= x <= width and 0.0 <= y <= height) for x, y in points):
        return False
    count = len(points)
    for first in range(count):
        a, b = points[first], points[(first + 1) % count]
        if math.dist(a, b) <= 1e-6:
            return False
        for second in range(first + 1, count):
            if second in {first, (first + 1) % count, (first - 1) % count} or (first == 0 and second == count - 1):
                continue
            if _segments_intersect(a, b, points[second], points[(second + 1) % count]):
                return False
    return True


def _point_in_ring(point: tuple[float, float], ring: list[tuple[float, float]]) -> bool:
    inside = False
    for start, end in zip(ring, ring[1:] + ring[:1]):
        if _on_segment(point, start, end):
            return True
        if (start[1] > point[1]) != (end[1] > point[1]):
            crossing_x = (end[0] - start[0]) * (point[1] - start[1]) / (end[1] - start[1]) + start[0]
            if point[0] < crossing_x:
                inside = not inside
    return inside


def _snap_ring(points: list[tuple[float, float]], evidence: np.ndarray, radius: int = 5) -> list[tuple[float, float]]:
    height, width = evidence.shape
    snapped: list[tuple[float, float]] = []
    for x, y in points:
        center_x, center_y = int(round(x)), int(round(y))
        left, right = max(0, center_x - radius), min(width, center_x + radius + 1)
        top, bottom = max(0, center_y - radius), min(height, center_y + radius + 1)
        window = evidence[top:bottom, left:right]
        if window.size and float(window.max()) >= 0.35:
            local_y, local_x = np.unravel_index(int(window.argmax()), window.shape)
            snapped.append((float(left + local_x), float(top + local_y)))
        else:
            snapped.append((x, y))
    candidate = _simplify(snapped)
    return candidate if _valid_ring(candidate, width, height) else points


def _simplify(points: list[tuple[float, float]], tolerance: float = 1.5) -> list[tuple[float, float]]:
    if len(points) <= 4:
        return points
    changed = True
    result = points
    while changed and len(result) > 4:
        changed = False
        kept: list[tuple[float, float]] = []
        for index, current in enumerate(result):
            previous = result[index - 1]
            following = result[(index + 1) % len(result)]
            length = math.dist(previous, following)
            distance = abs((following[0] - previous[0]) * (previous[1] - current[1]) - (previous[0] - current[0]) * (following[1] - previous[1])) / max(length, 1e-9)
            if distance > tolerance:
                kept.append(current)
            else:
                changed = True
        if len(kept) >= 3:
            result = kept
    return result


def _rings(component: np.ndarray) -> list[list[tuple[float, float]]]:
    remaining = _boundary_edges(component)
    outgoing: dict[tuple[int, int], list[tuple[int, int]]] = defaultdict(list)
    for start, end in remaining:
        outgoing[start].append(end)
    rings: list[list[tuple[float, float]]] = []
    while remaining:
        start, current = min(remaining)
        remaining.remove((start, current))
        points = [start, current]
        while current != start:
            choices = sorted(end for end in outgoing[current] if (current, end) in remaining)
            if not choices:
                break
            following = choices[0]
            remaining.remove((current, following))
            points.append(following)
            current = following
        if current == start and len(points) >= 5:
            rings.append(_simplify([(float(x), float(y)) for x, y in points[:-1]]))
    return rings


def _input_tensor(image: np.ndarray) -> np.ndarray:
    values = image.astype(np.float32) / 255.0
    values = (values - np.array([0.485, 0.456, 0.406], dtype=np.float32)) / np.array([0.229, 0.224, 0.225], dtype=np.float32)
    return np.moveaxis(values, -1, 0)[None, ...]


def _scope_prompt(value: str, features: int = 64) -> np.ndarray:
    output = np.zeros(features, dtype=np.float32)
    for token in SCOPE_TOKEN.findall(value.casefold()):
        digest = hashlib.blake2b(token.encode("utf-8"), digest_size=8).digest()
        index = int.from_bytes(digest[:4], "little") % features
        output[index] += 1.0 if digest[4] & 1 else -1.0
    length = float(np.linalg.norm(output))
    if length:
        output /= length
    return output[None, :]


def _drawing_evidence(request: dict[str, Any]) -> dict[str, Any]:
    evidence = request.get("drawingEvidence", request.get("scopeEvidence", {}))
    if not isinstance(evidence, dict):
        raise ValueError("drawingEvidence must be an object")
    forbidden = ("estimate", "proposal", "price", "pricing", "commercial", "quantity", "scopeTotal")
    matched = sorted(str(key) for key in evidence if any(term.casefold() in str(key).casefold() for term in forbidden))
    if matched:
        raise ValueError("Commercial evidence is not a takeoff model input: " + ", ".join(matched))
    return evidence


def _drawing_prompt(evidence: dict[str, Any]) -> str:
    """Return only prompt text explicitly recovered from the drawing."""
    allowed = ("drawingPrompt", "legendTag", "scheduleLabel", "pageLabel")
    return "\n".join(str(evidence[key]).strip() for key in allowed if str(evidence.get(key) or "").strip())


def _session(model_path: Path):
    key = str(model_path.resolve())
    if key not in SESSIONS:
        if ort is None:
            raise RuntimeError("ONNX Runtime is not installed")
        SESSIONS.clear()
        SESSIONS[key] = ort.InferenceSession(key, providers=["CPUExecutionProvider"])
    return SESSIONS[key]


def _fallback(request: dict[str, Any], page: int, warning: str) -> dict[str, Any]:
    page_id = _drawing_evidence(request).get("pageIds", {}).get(str(page), "")
    return {
        "schemaVersion": 2,
        "proposalId": str(uuid.uuid4()),
        "requestId": request.get("requestId", ""),
        "projectId": request.get("projectId", ""),
        "estimateId": request.get("estimateId", ""),
        "scopeId": request.get("scopeId", ""),
        "documentId": request.get("documentId", ""),
        "documentSha256": request.get("documentSha256", ""),
        "pageNumber": page,
        "pageId": page_id,
        "outer": [{"x": 0.02, "y": 0.02}, {"x": 0.98, "y": 0.02}, {"x": 0.98, "y": 0.98}, {"x": 0.02, "y": 0.98}],
        "holes": [],
        "confidence": 0.01,
        "evidenceRefs": [],
        "warnings": [warning, "review_required_never_auto_accept"],
        "modelVersion": request.get("modelVersion") or "unconfigured",
        "coordinateSpace": "normalized",
    }


def infer(request: dict[str, Any]) -> list[dict[str, Any]]:
    evidence = _drawing_evidence(request)
    artifacts = evidence.get("renderArtifacts", [])
    pages = request.get("candidatePages") or [1]
    model_value = evidence.get("modelPath") or os.environ.get("REDBEAM_TAKEOFF_MODEL", "")
    if not model_value:
        registry_value = evidence.get("modelRegistryPath") or os.environ.get("REDBEAM_TAKEOFF_MODEL_REGISTRY", "")
        if registry_value:
            try:
                model_value = str(_active_registry_model(Path(registry_value)))
            except Exception as exc:
                return [_fallback(request, int(page), f"model_registry_unavailable:{type(exc).__name__}") for page in pages]
    if not model_value or not Path(model_value).is_file() or not artifacts:
        return [_fallback(request, int(page), "model_unavailable_best_effort_full_page") for page in pages]
    session = _session(Path(model_value))
    input_names = {value.name for value in session.get_inputs()}
    scope_prompt = _scope_prompt(_drawing_prompt(evidence))
    proposals: list[dict[str, Any]] = []
    for artifact in artifacts:
        page = int(artifact["pageNumber"])
        boundary_width = int(artifact["boundaryWidth"])
        boundary_height = int(artifact["boundaryHeight"])
        maximum = max(boundary_width, boundary_height)
        scale = min(1.0, 6000.0 / max(1, maximum))
        canvas_width = max(1, round(boundary_width * scale))
        canvas_height = max(1, round(boundary_height * scale))
        totals = {name: np.zeros((canvas_height, canvas_width), dtype=np.float32) for name in ("region", "boundary", "junction", "hole", "line")}
        weights = np.zeros((canvas_height, canvas_width), dtype=np.uint16)
        profile = request.get("renderProfile", {})
        tile_size = int(profile.get("tileSizePixels", 1024))
        overlap = int(profile.get("tileOverlapPixels", 128))
        stride = max(1, tile_size - overlap)
        for tile_path in artifact.get("boundaryTilePaths", []):
            if request.get("requestId") in CANCELLED:
                raise RuntimeError("cancelled")
            match = TILE_NAME.search(Path(tile_path).name)
            if not match:
                continue
            row, column = int(match.group(1)), int(match.group(2))
            image = read_png(tile_path)
            feeds = {"image": _input_tensor(image)} if "image" in input_names else {session.get_inputs()[0].name: _input_tensor(image)}
            if "scope_prompt" in input_names:
                feeds["scope_prompt"] = scope_prompt
            outputs = session.run(None, feeds)
            maps = {
                "region": _sigmoid(np.asarray(outputs[0])[0, 0]),
                "boundary": _sigmoid(np.asarray(outputs[1])[0, 0]),
                "junction": _sigmoid(np.asarray(outputs[2])[0, 0]),
                "hole": _sigmoid(np.asarray(outputs[3])[0, 0]),
                "line": _line_evidence(image),
            }
            left = round(column * stride * scale)
            top = round(row * stride * scale)
            tile_width = max(1, round(maps["region"].shape[1] * scale))
            tile_height = max(1, round(maps["region"].shape[0] * scale))
            right = min(canvas_width, left + tile_width)
            bottom = min(canvas_height, top + tile_height)
            for name, values in maps.items():
                resized = _resize_nearest(values, tile_height, tile_width)
                totals[name][top:bottom, left:right] += resized[: bottom - top, : right - left]
            weights[top:bottom, left:right] += 1
        maps = {name: np.divide(values, weights, out=np.zeros_like(values), where=weights > 0) for name, values in totals.items()}
        probability = maps["region"]
        foreground = probability >= 0.5
        foreground[maps["hole"] >= 0.65] = False
        snap_evidence = np.clip(maps["boundary"] * 0.65 + maps["junction"] * 0.25 + maps["line"] * 0.30, 0.0, 1.0)
        components = _components(foreground, max(64, round(canvas_width * canvas_height * 0.00001)))
        for component in components:
            rings = _rings(component)
            if not rings:
                continue
            rings.sort(key=lambda ring: abs(_signed_area(ring)), reverse=True)
            outer = _snap_ring(rings[0], snap_evidence)
            if not _valid_ring(outer, canvas_width, canvas_height):
                continue
            holes = []
            for ring in rings[1:]:
                candidate = _snap_ring(ring, snap_evidence)
                if _signed_area(candidate) * _signed_area(outer) < 0 and _valid_ring(candidate, canvas_width, canvas_height) and _point_in_ring(candidate[0], outer):
                    holes.append(candidate)
            normalize = lambda ring: [{"x": x / canvas_width, "y": y / canvas_height} for x, y in ring]
            region_confidence = float(probability[component].mean()) if component.any() else 0.0
            boundary_samples = [snap_evidence[min(canvas_height - 1, max(0, round(y))), min(canvas_width - 1, max(0, round(x)))] for x, y in outer]
            confidence = 0.8 * region_confidence + 0.2 * float(np.mean(boundary_samples))
            proposals.append(
                {
                    "schemaVersion": 2,
                    "proposalId": str(uuid.uuid4()),
                    "requestId": request.get("requestId", ""),
                    "projectId": request.get("projectId", ""),
                    "estimateId": request.get("estimateId", ""),
                    "scopeId": request.get("scopeId", ""),
                    "documentId": request.get("documentId", ""),
                    "documentSha256": request.get("documentSha256", ""),
                    "pageNumber": page,
                    "pageId": evidence.get("pageIds", {}).get(str(page), ""),
                    "outer": normalize(outer),
                    "holes": [normalize(hole) for hole in holes],
                    "confidence": max(0.0, min(1.0, confidence)),
                    "evidenceRefs": [artifact.get("cacheKey", "")],
                    "warnings": (["low_confidence"] if confidence < 0.65 else []) + ["deterministic_topology_validated", "review_required_never_auto_accept"],
                    "modelVersion": request.get("modelVersion") or Path(model_value).stem,
                    "coordinateSpace": "normalized",
                }
            )
        if not any(item["pageNumber"] == page for item in proposals):
            proposals.append(_fallback(request, page, "model_returned_no_closed_region_best_effort_full_page"))
    return proposals


def response(message_id: Any, result: dict[str, Any]) -> dict[str, Any]:
    return {"id": message_id, "result": result}


def error(message_id: Any, code: str, message: str) -> dict[str, Any]:
    return {"id": message_id, "error": {"code": code, "message": message}}


def main() -> int:
    for line in sys.stdin:
        if not line.strip():
            continue
        message = json.loads(line)
        message_id = message.get("id")
        method = message.get("method")
        try:
            if method == "capabilities":
                result = response(
                    message_id,
                    {
                        "protocolVersion": 2,
                        "localOnly": True,
                        "alwaysPropose": True,
                        "automaticAcceptanceAllowed": False,
                        "onnxRuntimeAvailable": ort is not None,
                        "executionProviders": ort.get_available_providers() if ort is not None else [],
                        "defaultExecutionProvider": "CPUExecutionProvider",
                        "mode": "onnx_or_review_only_fallback",
                        "validatedModelRegistrySupported": True,
                    },
                )
            elif method == "cancel":
                CANCELLED.add(str(message.get("params", {}).get("requestId", "")))
                result = response(message_id, {"cancelled": True})
            elif method == "infer":
                request = message.get("params", {})
                request_id = str(request.get("requestId", ""))
                if request_id in CANCELLED:
                    CANCELLED.discard(request_id)
                    result = error(message_id, "RB_TAKEOFF_CANCELLED", "The takeoff request was cancelled.")
                else:
                    result = response(message_id, {"requestId": request_id, "proposals": infer(request)})
            else:
                result = error(message_id, "RB_TAKEOFF_METHOD_NOT_FOUND", "Unknown worker method.")
        except Exception as exc:
            code = "RB_TAKEOFF_CANCELLED" if str(exc) == "cancelled" else "RB_TAKEOFF_INFERENCE_FAILED"
            result = error(message_id, code, f"{type(exc).__name__}: {exc}")
        sys.stdout.write(json.dumps(result, separators=(",", ":")) + "\n")
        sys.stdout.flush()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
