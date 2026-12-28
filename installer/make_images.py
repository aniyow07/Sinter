"""Draws the installer's pictures into installer/images: the tall one on the first and last page,
and the small one in the corner of the others. Same sampler as the app icon.

    uv run --no-project --with pillow python installer/make_images.py
"""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT = Path(__file__).resolve().parent / "images"
PLATE, SHELL, LCD, LCD_INK = "#5e6362", "#141518", "#9fb37f", "#15200e"
PAD, PAD_EDGE, LIT, LIT_EDGE = "#34383a", "#1f2223", "#ff6a2b", "#c23f0c"
OVER = 3  # drawn larger, then scaled down: smooth edges


def pads(d, x, y, cols, rows, size, gap, lit, r):
    for row in range(rows):
        for col in range(cols):
            on = (row, col) in lit
            x0, y0 = x + col * (size + gap), y + row * (size + gap)
            d.rounded_rectangle((x0, y0, x0 + size, y0 + size), r, LIT_EDGE if on else PAD_EDGE)
            d.rounded_rectangle((x0, y0, x0 + size, y0 + size - r * 0.5), r, LIT if on else PAD)


def tall():  # 164 x 314 at 100%, drawn for 250%
    k = 2.5 * OVER
    im = Image.new("RGB", (round(164 * k), round(314 * k)), PLATE)
    d = ImageDraw.Draw(im)
    font = lambda name, s: ImageFont.truetype(str(ROOT / "assets" / "fonts" / name), round(s * k))
    d.text((16 * k, 14 * k), "sinter", "#ecebe7", font("BarlowSemiCondensed-SemiBold.ttf", 26))
    d.rounded_rectangle((16 * k, 56 * k, 148 * k, 96 * k), 5 * k, SHELL)
    d.rounded_rectangle((21 * k, 61 * k, 143 * k, 91 * k), 2 * k, LCD)
    d.text((28 * k, 68 * k), "120 BPM  F#m", LCD_INK, font("ShareTechMono-Regular.ttf", 15))
    lit = {(0, 1), (1, 0), (2, 3), (3, 2), (4, 1)}
    pads(d, 16 * k, 116 * k, 4, 5, 27 * k, 8 * k, lit, 4 * k)
    return im.resize((410, 785), Image.LANCZOS)


def small():  # 58 x 58 at 100%, drawn for 250%
    k = 2.5 * OVER
    im = Image.new("RGBA", (round(58 * k), round(58 * k)), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((3 * k, 3 * k, 55 * k, 55 * k), 9 * k, PLATE)
    pads(d, 10 * k, 10 * k, 2, 2, 17 * k, 4 * k, {(0, 0), (1, 1)}, 3 * k)
    return im.resize((145, 145), Image.LANCZOS)


OUT.mkdir(exist_ok=True)
tall().save(OUT / "side.png", optimize=True)
small().save(OUT / "corner.png", optimize=True)
