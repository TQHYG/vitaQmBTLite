#!/usr/bin/env python3
"""Render the Bluetooth glyph used by the Quick Menu block.

Drawn as white line art on a transparent background, matching the material of the built-in Quick Menu
icons: flat (butt) stroke ends, sharp mitered vertices, no background tile, anti-aliased coverage.
Pure standard library, no Pillow.

The proportions follow the system's own Bluetooth glyph: the two arrow vertices sit a quarter of the
glyph height either side of the stem, which puts the arms at exactly 45 degrees and the crossing in
the middle.

The plane that draws this texture uses `scale_mode_x/y="1"` (SCALE_SURFACE), so the texture is drawn
at its own pixel size -- the default output size is therefore the size the row wants.

Usage: make_bt_icon.py <output png> [size]
"""

from __future__ import annotations

import math
import struct
import sys
import zlib

SIZE = 48

# Glyph geometry, in a 96x96 design space (scaled to the requested size).
DESIGN_SIZE = 96.0
GLYPH_TOP = 8.0
GLYPH_BOTTOM = 88.0
STEM_X = 48.0

# Both ratios were measured off the console's own Bluetooth glyph: the arms sit 0.22 of the glyph
# height either side of the stem (45 degrees, crossing in the glyph centre) and the stroke is about
# 0.085 of the height, which leaves the two arrowheads a readable opening.
HEIGHT = GLYPH_BOTTOM - GLYPH_TOP
ARM = HEIGHT * 0.22
STROKE = HEIGHT * 0.085

# Sub-samples per pixel and axis, for anti-aliasing.
SUPERSAMPLE = 8


def polylines() -> list[list[tuple[float, float]]]:
    """The three strokes of the rune: stem, upper arrow, lower arrow."""
    vertex_high = (STEM_X + ARM, GLYPH_TOP + ARM)
    vertex_low = (STEM_X + ARM, GLYPH_BOTTOM - ARM)
    end_low = (STEM_X - ARM, GLYPH_BOTTOM - ARM)
    end_high = (STEM_X - ARM, GLYPH_TOP + ARM)
    return [
        [(STEM_X, GLYPH_TOP), vertex_high, end_low],
        [(STEM_X, GLYPH_BOTTOM), vertex_low, end_high],
        [(STEM_X, GLYPH_TOP), (STEM_X, GLYPH_BOTTOM)],
    ]



def unit(dx: float, dy: float) -> tuple[float, float]:
    length = math.hypot(dx, dy)
    if length < 1e-9:
        return (0.0, 0.0)
    return (dx / length, dy / length)


def outer_corner(
    vertex: tuple[float, float],
    direction: tuple[float, float],
    outward: tuple[float, float],
    half: float,
) -> tuple[float, float]:
    """Corner of the stroke on the outside of a joint."""
    ex, ey = direction
    for nx, ny in ((ey, -ex), (-ey, ex)):
        if nx * outward[0] + ny * outward[1] > 0.0:
            break
    return (vertex[0] + nx * half, vertex[1] + ny * half)


def miter_polygon(
    previous: tuple[float, float],
    vertex: tuple[float, float],
    following: tuple[float, float],
    half: float,
) -> tuple[tuple[float, float], ...] | None:
    """Wedge that turns two butt-ended strokes into a sharp mitered vertex.

    The polygon starts at the vertex itself so no sliver is left uncovered between the two stroke
    end faces and the tip.
    """
    ax, ay = unit(previous[0] - vertex[0], previous[1] - vertex[1])
    bx, by = unit(following[0] - vertex[0], following[1] - vertex[1])
    ux, uy = unit(ax + bx, ay + by)
    if ux == 0.0 and uy == 0.0:
        return None

    outward = (-ux, -uy)
    sin_half = math.sqrt(max(0.0, (1.0 - (ax * bx + ay * by)) / 2.0))
    if sin_half < 1e-6:
        return None

    tip = (vertex[0] + outward[0] * half / sin_half, vertex[1] + outward[1] * half / sin_half)
    return (
        vertex,
        outer_corner(vertex, (ax, ay), outward, half),
        tip,
        outer_corner(vertex, (bx, by), outward, half),
    )


def build(size: int) -> tuple[list[tuple], list[tuple]]:
    """Strokes (as thick segments) and miter wedges, in pixels."""
    scale = size / DESIGN_SIZE
    half = STROKE * scale / 2.0
    segments: list[tuple] = []
    miters: list[tuple] = []

    for line in polylines():
        points = [(x * scale, y * scale) for x, y in line]
        for start, end in zip(points, points[1:]):
            segments.append((start, end, half))
        for index in range(1, len(points) - 1):
            miter = miter_polygon(points[index - 1], points[index], points[index + 1], half)
            if miter is not None:
                miters.append(miter)

    return segments, miters


def in_segment(point: tuple[float, float], start, end, half: float) -> bool:
    """Inside a thick segment with butt ends."""
    ex, ey = end[0] - start[0], end[1] - start[1]
    length_squared = ex * ex + ey * ey
    px, py = point[0] - start[0], point[1] - start[1]
    if length_squared <= 0.0:
        return px * px + py * py <= half * half
    t = (px * ex + py * ey) / length_squared
    if t < 0.0 or t > 1.0:
        return False
    dx, dy = px - ex * t, py - ey * t
    return dx * dx + dy * dy <= half * half


def in_polygon(point: tuple[float, float], polygon) -> bool:
    """Even-odd point in polygon test."""
    px, py = point
    inside = False
    count = len(polygon)
    for index in range(count):
        ax, ay = polygon[index]
        bx, by = polygon[(index + 1) % count]
        if (ay > py) != (by > py):
            if px < ax + (py - ay) * (bx - ax) / (by - ay):
                inside = not inside
    return inside


def render(size: int) -> bytes:
    segments, miters = build(size)
    pixels = bytearray(size * size * 4)
    step = 1.0 / SUPERSAMPLE
    offset = step / 2.0
    samples = SUPERSAMPLE * SUPERSAMPLE

    for row in range(size):
        for column in range(size):
            covered = 0
            for sy in range(SUPERSAMPLE):
                y = row + offset + sy * step
                for sx in range(SUPERSAMPLE):
                    x = column + offset + sx * step
                    point = (x, y)
                    if any(in_segment(point, *segment) for segment in segments) or any(
                        in_polygon(point, miter) for miter in miters
                    ):
                        covered += 1
            if covered == 0:
                continue
            alpha = (255 * covered) // samples
            base = (row * size + column) * 4
            pixels[base + 0] = 255
            pixels[base + 1] = 255
            pixels[base + 2] = 255
            pixels[base + 3] = alpha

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
