"""Draws the README's pictures into this folder: the banner, the three keys and the picture of how
parts come together. Same colours and fonts as the app's Silver and orange theme. The waveforms are
real ones, from the website's demo clips. Needs ffmpeg.

    uv run --no-project --with pillow --with numpy python docs/images/make_images.py
"""
import os
import subprocess
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

OUT = Path(__file__).resolve().parent
ROOT = Path(os.environ.get("SINTER_ROOT", OUT.parent.parent))
PLATE, SHELL, WELL, INK = "#a9adac", "#141518", "#17191a", "#17191a"
LCD, LCD_INK = "#a8b88d", "#1d2616"
PAD, PAD_EDGE, PAD_WAVE = "#3a3e40", "#232627", "#7b8082"
LIT, LIT_EDGE = "#ff6a2b", "#c23f0c"
KEY, KEY_EDGE = "#dfe1df", "#868b8a"
TAPE, LABEL = "#e9e3cf", "#d5d8d9"
OUTPUT, OVER = 2, 2  # twice the size for sharp screens; drawn larger still, for smooth edges
K = OUTPUT * OVER


class Canvas:
    def __init__(self, w, h):
        self.size = (w, h)
        self.im = Image.new("RGBA", (w * K, h * K), (0, 0, 0, 0))
        self.d = ImageDraw.Draw(self.im)

    def box(self, x, y, w, h, r, fill):
        self.d.rounded_rectangle((x * K, y * K, (x + w) * K - 1, (y + h) * K - 1), r * K, fill)

    def raised(self, x, y, w, h, r, face, edge, depth=4):
        self.box(x, y, w, h, r, edge)
        self.box(x, y, w, h - depth, r, face)

    def text(self, x, y, s, size, fill, font="BarlowSemiCondensed-SemiBold", anchor="lm"):
        f = ImageFont.truetype(str(ROOT / "assets" / "fonts" / f"{font}.ttf"), round(size * K))
        self.d.text((x * K, y * K), s, fill, f, anchor=anchor)

    def line(self, points, fill, width):
        self.d.line([(x * K, y * K) for x, y in points], fill, round(width * K), joint="curve")

    def dot(self, x, y, r, fill):
        self.d.ellipse(((x - r) * K, (y - r) * K, (x + r) * K, (y + r) * K), fill)

    def wave(self, x, y, w, h, peaks, fill):
        step = w / len(peaks)
        for i, p in enumerate(peaks):
            half = max(1, p * h / 2)
            self.box(x + i * step, y + h / 2 - half, step * 0.64, half * 2, 0.8, fill)

    def save(self, name):
        w, h = self.size
        im = self.im.resize((w * OUTPUT, h * OUTPUT), Image.LANCZOS)
        im.quantize(256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.NONE).save(
            OUT / name, optimize=True)


def peaks(song, stem, bars, seconds=8):  # 8 seconds is 4 bars at the clips' 120 BPM
    path = ROOT / "site" / "public" / "audio" / song / f"{stem}.mp3"
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-t", str(seconds), "-ac", "1",
                          "-ar", "8000", "-f", "f32le", "-"], capture_output=True, check=True).stdout
    parts = np.array_split(np.abs(np.frombuffer(raw, np.float32)), bars)
    level = np.array([np.sqrt(np.mean(p**2)) for p in parts])
    return level / max(level.max(), 1e-6)


def banner():
    w, h = 1280, 220
    c = Canvas(w, h)
    c.box(0, 0, w, h, 12, "#868b8a")
    c.box(0, 0, w, h - 5, 12, PLATE)
    for x, y, slot in ((24, 24, 0.4), (w - 24, 24, -0.6), (24, h - 29, 1.2), (w - 24, h - 29, 0.1)):
        c.dot(x, y, 9, "#6d7271")
        c.dot(x, y, 7.5, "#8d9291")
        dx, dy = 6 * np.cos(slot), 6 * np.sin(slot)
        c.line([(x - dx, y - dy), (x + dx, y + dy)], "#4c5150", 2)
    c.text(62, 92, "sinter", 124, INK)
    for i in range(4):
        c.dot(76 + i * 34, 176, 9, SHELL)
        c.dot(76 + i * 34, 176, 7, "#ff3d1c" if i == 2 else "#5c1a14")
    c.box(420, 40, 800, 136, 5, SHELL)
    c.box(430, 50, 780, 116, 2, LCD)
    c.text(456, 86, "Play parts of different songs together,", 34, LCD_INK, "ShareTechMono-Regular")
    c.text(456, 130, "in time and in key.", 34, LCD_INK, "ShareTechMono-Regular")
    c.save("banner.png")


def key(name, label, w, lit=False):
    c = Canvas(w, 52)
    c.raised(0, 0, w, 52, 4, LIT if lit else KEY, LIT_EDGE if lit else KEY_EDGE)
    c.text(w / 2, 23, label, 22, INK, anchor="mm")
    c.save(name)


def parts():
    w, h = 1280, 400
    c = Canvas(w, h)
    c.box(0, 0, w, h, 12, WELL)
    stems = ("vocals", "drums", "bass", "other")
    songs = (("Song A", "get-lucky", (0, 1)), ("Song B", "voyager", (2, 3)))
    wx, ww, row, gap = 262, 330, 32, 6          # the stems on the left
    tx, tw, th, tgap = 760, 480, 54, 8          # the mix on the right
    top, tracks = 40, 40 + 74
    for s, (label, song, used) in enumerate(songs):
        y0 = top + s * (4 * (row + gap) + 16)
        c.box(40, y0 + 52, 116, 42, 1, TAPE)
        c.text(98, y0 + 72, label, 25, "#1b1c22", "PermanentMarker-Regular", "mm")
        for i, stem in enumerate(stems):
            y, on = y0 + i * (row + gap), i in used
            c.text(wx - 14, y + row / 2, stem.capitalize(), 21, LABEL if on else "#8d9294", anchor="rm")
            c.raised(wx, y, ww, row, 3, LIT if on else PAD, LIT_EDGE if on else PAD_EDGE, 3)
            c.wave(wx + 10, y + 3, ww - 20, row - 9, peaks(song, stem, 64), INK if on else PAD_WAVE)
            if on:
                ty = tracks + i * (th + tgap)
                my, end = y + row / 2, ty + th / 2
                bend = 676 if i in (0, 3) else 652
                c.line([(wx + ww, my), (bend, my), (bend, end), (tx, end)], LIT, 3)
                c.raised(tx, ty, tw, th, 3, LIT, LIT_EDGE)
                c.wave(tx + 2, ty + 5, tw - 4, th - 14, peaks(song, stem, 96), INK)
    c.box(tx, top, tw, 58, 4, "#050606")
    c.box(tx + 6, top + 6, tw - 12, 46, 2, LCD)
    c.text(tx + 20, top + 29, "120 BPM", 26, LCD_INK, "ShareTechMono-Regular")
    c.text(tx + tw - 20, top + 29, "F# minor", 26, LCD_INK, "ShareTechMono-Regular", "rm")
    for bar in range(1, 4):
        x = tx + tw * bar / 4
        c.line([(x, tracks - 4), (x, tracks + 4 * (th + tgap) - 2)], "#f1f1ef", 1.5)
    c.save("parts.png")


banner()
key("key-download.png", "Download for Windows", 236, lit=True)
key("key-demo.png", "Play the demo", 172)
key("key-video.png", "Watch the video", 178)
parts()
