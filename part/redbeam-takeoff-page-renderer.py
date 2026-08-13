#!/usr/bin/env python
"""Out-of-process takeoff page renderer.

Renders one PDF page's semantic image and boundary tile pyramid for the
takeoff-inference pipeline using pypdfium2, so the interactive REDBEAM
process never blocks on model-input rendering and a cancel can simply kill
this process (remediation plan WS4 / Round 3 defect #05: the in-process
render starved the UI, the automation bridge, and its own cancellation).

stdin (JSON):
  {"pdfPath": str, "pageIndex": int (0-based), "cacheRoot": str,
   "cacheKey": str, "profile": {"semanticDpi": int, "boundaryDpi": int,
   "tileSizePixels": int, "tileOverlapPixels": int}}

stdout: one JSON object per line.
  progress lines:  {"tilesDone": int, "totalTiles": int}
  final line:      {"ok": true, "artifact": {...}}  (shape matches the
                   C++ takeoffArtifactJson) or {"ok": false, "error": str}
"""
import json
import os
import sys


def fail(message):
    print(json.dumps({"ok": False, "error": str(message)}), flush=True)
    sys.exit(1)


def main():
    try:
        import pypdfium2 as pdfium
    except Exception as exc:  # noqa: BLE001
        fail(f"pypdfium2 unavailable: {exc}")

    try:
        args = json.load(sys.stdin)
        pdf_path = args["pdfPath"]
        page_index = int(args["pageIndex"])
        cache_root = args["cacheRoot"]
        cache_key = args["cacheKey"]
        profile = args.get("profile", {})
        semantic_dpi = int(profile.get("semanticDpi", 150))
        boundary_dpi = int(profile.get("boundaryDpi", 300))
        tile_size = int(profile.get("tileSizePixels", 1024))
        tile_overlap = int(profile.get("tileOverlapPixels", 128))
    except Exception as exc:  # noqa: BLE001
        fail(f"invalid renderer arguments: {exc}")

    try:
        document = pdfium.PdfDocument(pdf_path)
        page = document[page_index]
        width_points = page.get_width()
        height_points = page.get_height()
        rotation = page.get_rotation()
    except Exception as exc:  # noqa: BLE001
        fail(f"could not open page {page_index}: {exc}")

    page_dir = os.path.join(cache_root, cache_key, f"page-{page_index + 1:04d}")
    tile_dir = os.path.join(page_dir, "tiles")
    os.makedirs(tile_dir, exist_ok=True)

    semantic_scale = semantic_dpi / 72.0
    boundary_scale = boundary_dpi / 72.0
    semantic_width = max(1, round(width_points * semantic_scale))
    semantic_height = max(1, round(height_points * semantic_scale))
    boundary_width = max(1, round(width_points * boundary_scale))
    boundary_height = max(1, round(height_points * boundary_scale))

    def save_atomically(image, path):
        temporary = path + ".rendering"
        image.save(temporary, "PNG")
        os.replace(temporary, path)

    semantic_path = os.path.join(page_dir, "semantic.png")
    try:
        if not os.path.exists(semantic_path):
            semantic = page.render(scale=semantic_scale).to_pil().convert("RGB")
            save_atomically(semantic, semantic_path)
            del semantic
    except Exception as exc:  # noqa: BLE001
        fail(f"semantic render failed: {exc}")

    stride = max(1, tile_size - tile_overlap)
    rows = list(range(0, boundary_height, stride))
    columns = list(range(0, boundary_width, stride))
    total_tiles = len(rows) * len(columns)
    print(json.dumps({"tilesDone": 0, "totalTiles": total_tiles}), flush=True)

    tile_paths = []
    try:
        boundary = page.render(scale=boundary_scale).to_pil().convert("RGB")
    except Exception as exc:  # noqa: BLE001
        fail(f"boundary render failed: {exc}")

    done = 0
    try:
        for row, top in enumerate(rows):
            tile_height = min(tile_size, boundary_height - top)
            for column, left in enumerate(columns):
                tile_width = min(tile_size, boundary_width - left)
                tile_path = os.path.join(tile_dir, f"tile-{row:04d}-{column:04d}.png")
                if not os.path.exists(tile_path):
                    tile = boundary.crop((left, top, left + tile_width, top + tile_height))
                    save_atomically(tile, tile_path)
                tile_paths.append(tile_path)
                done += 1
                if done % 50 == 0:
                    print(json.dumps({"tilesDone": done, "totalTiles": total_tiles}), flush=True)
    except Exception as exc:  # noqa: BLE001
        fail(f"tile render failed: {exc}")
    finally:
        del boundary
    print(json.dumps({"tilesDone": done, "totalTiles": total_tiles}), flush=True)

    text = ""
    native_text = False
    try:
        textpage = page.get_textpage()
        text = textpage.get_text_range() or ""
        native_text = bool(text.strip())
    except Exception:  # noqa: BLE001
        pass

    metadata = {
        "schemaVersion": 2,
        "pageNumber": page_index + 1,
        "pageWidthPdfPoints": width_points,
        "pageHeightPdfPoints": height_points,
        "rotation": rotation,
        "semanticWidth": semantic_width,
        "semanticHeight": semantic_height,
        "boundaryWidth": boundary_width,
        "boundaryHeight": boundary_height,
        "nativeTextAvailable": native_text,
        "text": text,
        "words": [],
        "wordsUnavailable": True,
        "vectorPrimitivesAvailable": False,
        "vectorPrimitives": [],
        "coordinateConvention": "normalized top-left display space; PDF points round-trip through page dimensions and rotation",
        "renderProfile": profile,
        "renderer": "pdfium-1",
    }
    metadata_path = os.path.join(page_dir, "metadata.json")
    temporary = metadata_path + ".rendering"
    with open(temporary, "w", encoding="utf-8") as handle:
        json.dump(metadata, handle, indent=2)
    os.replace(temporary, metadata_path)

    artifact = {
        "pageNumber": page_index + 1,
        "cacheKey": cache_key,
        "semanticImagePath": semantic_path.replace("\\", "/"),
        "metadataPath": metadata_path.replace("\\", "/"),
        "boundaryTilePaths": [path.replace("\\", "/") for path in tile_paths],
        "semanticWidth": semantic_width,
        "semanticHeight": semantic_height,
        "boundaryWidth": boundary_width,
        "boundaryHeight": boundary_height,
        "coordinateTransform": {
            "pdfPointsToSemanticPixels": [semantic_width / width_points, semantic_height / height_points],
            "pdfPointsToBoundaryPixels": [boundary_width / width_points, boundary_height / height_points],
            "rotation": rotation,
        },
    }
    print(json.dumps({"ok": True, "artifact": artifact}), flush=True)


if __name__ == "__main__":
    main()
