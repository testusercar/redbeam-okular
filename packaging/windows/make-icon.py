#!/usr/bin/env python
"""REDBEAM brand icon generator.

A dark drafting tile with a faint blueprint grid and one strong red beam --
the calibration/takeoff line that is the product's core gesture -- with
measurement endpoints. Rendered at high resolution and downscaled per size,
with a simplified variant for 16/24 px so the mark stays legible in the
taskbar.
"""
from PIL import Image, ImageDraw
import os

OUT = os.path.dirname(os.path.abspath(__file__))
S = 1024  # master canvas

SLATE = (30, 33, 38, 255)         # tile ground
SLATE_EDGE = (52, 56, 63, 255)    # tile border
GRID = (78, 96, 112, 90)          # faint blueprint grid
GRID_MAJOR = (96, 118, 136, 120)
BEAM = (226, 68, 32, 255)         # the red beam
BEAM_GLOW = (226, 68, 32, 70)
TICK = (240, 238, 232, 255)       # measurement ticks (paper white)


def tile_layer():
    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    draw.rounded_rectangle([0, 0, S - 1, S - 1], radius=int(S * 0.18), fill=SLATE, outline=SLATE_EDGE, width=int(S * 0.016))
    return layer


def grid_layer(detailed=True):
    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    step = S // 8
    inset = int(S * 0.14)
    for i in range(1, 8):
        p = i * step
        if inset < p < S - inset:
            draw.line([(p, inset), (p, S - inset)], fill=GRID, width=int(S * 0.0045))
            draw.line([(inset, p), (S - inset, p)], fill=GRID, width=int(S * 0.0045))
    # Mask the grid to the rounded tile so nothing clips the corners.
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([int(S * 0.05)] * 2 + [S - int(S * 0.05)] * 2, radius=int(S * 0.14), fill=255)
    layer.putalpha(Image.composite(layer.split()[3], Image.new("L", (S, S), 0), mask))
    return layer


def beam_layer():
    import math
    layer = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    x1, y1 = int(S * 0.24), int(S * 0.74)
    x2, y2 = int(S * 0.76), int(S * 0.27)
    # Soft glow: several widening translucent passes blend into a halo.
    for width, alpha in ((0.150, 26), (0.115, 36), (0.088, 48)):
        glow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
        gdraw = ImageDraw.Draw(glow)
        w = int(S * width)
        gdraw.line([(x1, y1), (x2, y2)], fill=(226, 68, 32, alpha), width=w)
        for (cx, cy) in ((x1, y1), (x2, y2)):
            gdraw.ellipse([cx - w // 2, cy - w // 2, cx + w // 2, cy + w // 2], fill=(226, 68, 32, alpha))
        layer = Image.alpha_composite(layer, glow)
    # Crisp beam with rounded caps: line + end circles, then a brighter core.
    solid = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    sdraw = ImageDraw.Draw(solid)
    for width, colour in ((0.062, BEAM), (0.026, (255, 118, 74, 255))):
        w = int(S * width)
        sdraw.line([(x1, y1), (x2, y2)], fill=colour, width=w)
        for (cx, cy) in ((x1, y1), (x2, y2)):
            sdraw.ellipse([cx - w // 2, cy - w // 2, cx + w // 2, cy + w // 2], fill=colour)
    layer = Image.alpha_composite(layer, solid)
    # Calibration endpoints: paper-white dots with a slate keyline.
    dots = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ddraw = ImageDraw.Draw(dots)
    r = int(S * 0.042)
    for (cx, cy) in ((x1, y1), (x2, y2)):
        ddraw.ellipse([cx - r, cy - r, cx + r, cy + r], fill=TICK, outline=SLATE, width=int(S * 0.012))
    return Image.alpha_composite(layer, dots)


def render(detailed=True):
    image = tile_layer()
    image = Image.alpha_composite(image, grid_layer(detailed=detailed))
    image = Image.alpha_composite(image, beam_layer())
    return image


master = render(detailed=True)
simple = render(detailed=False)
master.save(os.path.join(OUT, "redbeam-icon-1024.png"))

sizes = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
frames = []
for size in sizes:
    source = simple if size <= 24 else master
    frames.append(source.resize((size, size), Image.LANCZOS))
frames[-1].save(os.path.join(OUT, "redbeam.ico"), format="ICO",
                sizes=[(s, s) for s in sizes], append_images=frames[:-1])
frames[sizes.index(256)].save(os.path.join(OUT, "redbeam-icon-256.png"))
print("icon written:", os.path.join(OUT, "redbeam.ico"))
