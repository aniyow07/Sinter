"""Draws the app icon (a sampler: a screen, and pads with two lit) into assets/icon/sinter.ico.

    uv run --project tools tools/make_icon.py
"""
import struct
import zlib
from pathlib import Path

BODY, SHELL, LCD, PAD, LIT = (0xA9, 0xAD, 0xAC), (0x17, 0x19, 0x1A), (0xA8, 0xB8, 0x8D), (0x57, 0x5C, 0x5E), (0xFF, 0x6A, 0x2B)
OVER = 4  # drawn larger, then averaged: smooth edges


def draw(size):
    n = size * OVER
    px = [[(0, 0, 0, 0)] * n for _ in range(n)]

    def rect(x, y, w, h, r, c):  # in 64ths of the icon
        k = n / 64
        x0, y0, x1, y1, r = x * k, y * k, (x + w) * k, (y + h) * k, r * k
        for j in range(max(0, int(y0)), min(n, int(y1 + 1))):
            for i in range(max(0, int(x0)), min(n, int(x1 + 1))):
                cx, cy = i + 0.5, j + 0.5
                if not (x0 <= cx <= x1 and y0 <= cy <= y1):
                    continue
                dx, dy = max(x0 + r - cx, cx - x1 + r, 0), max(y0 + r - cy, cy - y1 + r, 0)
                if dx * dx + dy * dy <= r * r:
                    px[j][i] = (*c, 255)

    rect(2, 2, 60, 60, 10, BODY)
    rect(9, 8, 46, 14, 3, SHELL)
    rect(12, 11, 40, 8, 1, LCD)
    for row in range(2):
        for col in range(3):
            rect(9 + col * 16, 27 + row * 15, 14, 13, 3, LIT if (row, col) in ((0, 1), (1, 2)) else PAD)
    out = bytearray()
    for j in range(size):
        out.append(0)
        for i in range(size):
            cells = [px[j * OVER + b][i * OVER + a] for a in range(OVER) for b in range(OVER)]
            alpha = sum(c[3] for c in cells)
            out += bytes(sum(c[k] * c[3] for c in cells) // alpha if alpha else 0 for k in range(3)) + bytes([alpha // len(cells)])
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(out), 9)) + chunk(b"IEND", b""))


sizes = [16, 24, 32, 48, 64, 256]
images = [draw(s) for s in sizes]
data = struct.pack("<HHH", 0, 1, len(sizes))
at = 6 + 16 * len(sizes)
for s, image in zip(sizes, images):
    data += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(image), at)
    at += len(image)
target = Path(__file__).resolve().parent.parent / "assets" / "icon" / "sinter.ico"
target.write_bytes(data + b"".join(images))
print(target)
