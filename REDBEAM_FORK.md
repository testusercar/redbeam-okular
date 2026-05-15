# Redbeam Okular Fork

This repository is a local Redbeam fork of KDE Okular.

## Goal

Use Okular as the PDF/document viewing foundation for Redbeam, avoiding a custom PDF engine while adding construction-focused functionality:

- large architectural drawing viewing
- scale calibration
- measurement and quantity takeoff
- markup/mockup tools
- component/symbol layout
- assemblies and quantity schedules
- project sidecar storage

## Strategic direction

Redbeam should not reimplement PDF rendering. Okular remains responsible for:

- PDF loading and rendering
- zoom/pan/page navigation
- thumbnails and document structure
- existing PDF annotations where useful
- printing/export basics

Redbeam adds a domain layer above Okular:

- normalized page-coordinate overlay objects
- takeoff object model
- component layout tools
- quantity calculation engine
- project storage/export workflow
- Redbeam-specific panels/toolbars

## Initial implementation hypothesis

A simple Okular Generator plugin is probably not sufficient for full Redbeam functionality, because Generator plugins are mainly for document format backends. The likely path is an Okular-based application fork/custom shell that extends the desktop UI and page view.

Initial investigation targets:

- `shell/` — desktop application shell
- `part/` — Okular KPart/view integration
- `gui/` — widgets and page view UI
- `core/` — document/page/annotation model
- `interfaces/` — extension points

## First prototype objective

Open a PDF with Okular and render a persistent Redbeam overlay object on top of a page.

Minimum proof:

1. Draw one measurement line on a PDF page.
2. Store it in a sidecar file.
3. Reload it when reopening the document.
4. Keep it aligned during zoom, pan, resize, rotation, and page changes.

## Coordinate convention

Redbeam overlay geometry should be stored in normalized page coordinates, not pixels:

```json
{
  "page": 0,
  "type": "length",
  "points": [
    { "x": 0.125, "y": 0.250 },
    { "x": 0.675, "y": 0.250 }
  ],
  "scaleId": "default",
  "itemId": "wall-type-a"
}
```

This keeps Redbeam data independent of DPI, zoom level, tile size, and renderer internals.
