#!/usr/bin/env python3
"""Render the Bluetooth glyph used by the Quick Menu block.

Drawn as white line art on a transparent background, matching the material of the built-in Quick Menu
icons (thin strokes, no background tile). Pure standard library, no Pillow.

Usage: make_bt_icon.py <output png> [size]
"""

from __future__ import annotations

import struct
import sys
import zlib

SIZE = 96
STROKE = 8.0  # Line thickness in pixels (at 96x96).


def line(points: list[tuple[float, float]], a: tuple[float, float], b: tuple[float, float], steps: int = 384) -> None:
    for step in range(steps + 1):
        t = step / steps
        points.append((a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t))


def glyph(size: int) -> list[tuple[float, float]]:
    """Bluetooth bind rune: a vertical stem crossed by two diagonals."""
    scale = size / 96.0

    def s(value: float) -> float:
        return value * scale

    points: list[tuple[float, float]] = []
    # Stem.
    line(points, (s(48), s(10)), (s(48), s(86)))
    # Upper half: top -> right vertex -> down-left across the stem.
    line(points, (s(48), s(10)), (s(74), s(31)))
    line(points, (s(74), s(31)), (s(22), s(65)))
    # Lower half: bottom -> right vertex -> up-left across the stem.
    line(points, (s(48), s(86)), (s(74), s(65)))
    line(points, (s(74), s(65)), (s(22), s(31)))
    return points


def render(size: int) -> bytes:
    pixels = bytearray(size * size * 4)
    points = glyph(size)
    half = STROKE * size / 96.0 / 2.0
    radius = int(half) + 1

    for px, py in points:
        cx = int(round(px))
        cy = int(round(py))
        for dy in range(-radius, radius + 1):
            for dx in range(-radius, radius + 1):
                x, y = cx + dx, cy + dy
                if x < 0 or y < 0 or x >= size or y >= size:
                    continue
                dist = ((x + 0.5 - px) ** 2 + (y + 0.5 - py) ** 2) ** 0.5
                if dist > half:
                    continue
                alpha = 255.0 if dist < half - 1.0 else 255.0 * (half - dist)
                offset = (y * size + x) * 4
                if alpha > pixels[offset + 3]:
                    pixels[offset + 0] = 255
                    pixels[offset + 1] = 255
                    pixels[offset + 2] = 255
                    pixels[offset + 3] = int(alpha)

    return bytes(pixels)


def png(size: int, rgba: bytes) -> bytes:
    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (
            struct.pack(">I", len(payload))
            + tag
            + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    header = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    raw = bytearray()
    stride = size * 4
    for row in range(size):
        raw.append(0)  # Filter type: none.
        raw += rgba[row * stride : (row + 1) * stride]

    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b"")
    )


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(f"usage: {argv[0]} <output png> [size]", file=sys.stderr)
        return 2

    size = int(argv[2]) if len(argv) > 2 else SIZE
    data = png(size, render(size))
    with open(argv[1], "wb") as handle:
        handle.write(data)
    print(f"wrote {argv[1]} ({len(data)} bytes, {size}x{size})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
