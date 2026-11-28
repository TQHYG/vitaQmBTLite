#!/usr/bin/env python3
"""Render the Bluetooth icon used by the Quick Menu block.

Matches the PS Vita Quick Menu section-header icon specification (Sony's impose_plugin.rco icons
and GrapheneCt/PSVshellPlus's tex_icon_impose.png):

  - 80x80 RGBA PNG, drawn at 1:1 surface size (`scale_mode_x/y="1"`, `anchor="1, 4" pos="0, 0"`),
    with the visible glyph centered inside ~42px vertically so it lines up with the system rows;
  - frosted white body (subtle top-to-bottom highlight, ~89% opacity) over a soft dark drop shadow,
    matching the translucent material of the built-in Quick Menu icons;
  - exact mitered Bluetooth rune geometry (no overlapping flat-capped rectangles at the peaks) with
    8x8 supersampled anti-aliasing.

Pure standard library, no Pillow.

Usage: make_bt_icon.py <output png> [size]
"""

from __future__ import annotations

import math
import struct
import sys
import zlib

SIZE = 80

# Design space matches the native 80x80 Quick Menu section icon canvas.
DESIGN_SIZE = 80.0
CENTER_Y = 40.0
OUTER_HALF_HEIGHT = 21.0  # Glyph spans y = 19..61 (42 px tall, matching tex_icon_impose.png).
STROKE = 3.5
ARM_REACH = 9.2  # Horizontal/vertical reach of the two left-pointing tails from the stem center.

# Material parameters calibrated against PSVshellPlus's tex_icon_impose.png (alpha ~227, soft shadow).
BODY_ALPHA = 230.0 / 255.0
SHADOW_ALPHA = 0.34
SHADOW_OFFSET_X = 1.0
SHADOW_OFFSET_Y = 1.8
SHADOW_SIGMA = 1.25

# Sub-samples per pixel and axis, for anti-aliasing.
SUPERSAMPLE = 8


def build_geometry(size: int) -> tuple[list[tuple[tuple[float, float], ...]], list[tuple[tuple[float, float], ...]]]:
    """Return (additive polygons, cutout triangles) in pixel coordinates."""
    scale = size / DESIGN_SIZE
    d = (STROKE * 0.5) * scale
    k = d * math.sqrt(2.0)
    cy = CENTER_Y * scale
    outer_half_h = OUTER_HALF_HEIGHT * scale

    # Exact centerline half-height so the sharp top/bottom miter tips land on cy +/- outer_half_h.
    h = outer_half_h - d * (1.0 + math.sqrt(2.0))
    half_h = h * 0.5
    arm = ARM_REACH * scale

    # Optical horizontal centering between the right arrow tips and the left diagonal tail tips.
    right_extent = half_h + k
    left_extent = arm + d / math.sqrt(2.0)
    x_stem = (DESIGN_SIZE * 0.5) * scale - (right_extent - left_extent) * 0.5

    # Outer silhouette of the stem + two right-hand arrowheads (single exact mitered polygon).
    outer_body = (
        (x_stem - d, cy - outer_half_h),
        (x_stem + half_h + k, cy - half_h),
        (x_stem + k, cy),
        (x_stem + half_h + k, cy + half_h),
        (x_stem - d, cy + outer_half_h),
    )

    # Perpendicular half-vector for 45-degree arms.
    p = d / math.sqrt(2.0)

    # Upper-left diagonal arm (from stem center up-left, butt-capped at its outer tip).
    ul_tip = (x_stem - arm, cy - arm)
    arm_upper_left = (
        (x_stem + p, cy - p),
        (ul_tip[0] + p, ul_tip[1] - p),
        (ul_tip[0] - p, ul_tip[1] + p),
        (x_stem - p, cy + p),
    )

    # Lower-left diagonal arm (from stem center down-left, butt-capped at its outer tip).
    ll_tip = (x_stem - arm, cy + arm)
    arm_lower_left = (
        (x_stem - p, cy - p),
        (ll_tip[0] - p, ll_tip[1] - p),
        (ll_tip[0] + p, ll_tip[1] + p),
        (x_stem + p, cy + p),
    )

    # Two interior triangular cutouts of the upper and lower arrowheads.
    cutout_upper = (
        (x_stem + d, cy - h + d + k),
        (x_stem + half_h - k, cy - half_h),
        (x_stem + d, cy - d - k),
    )
    cutout_lower = (
        (x_stem + d, cy + d + k),
        (x_stem + half_h - k, cy + half_h),
        (x_stem + d, cy + h - d - k),
    )

    return [outer_body, arm_upper_left, arm_lower_left], [cutout_upper, cutout_lower]


def in_polygon(point: tuple[float, float], polygon: tuple[tuple[float, float], ...]) -> bool:
    """Even-odd point-in-polygon test."""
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


def sample_coverage(size: int) -> list[float]:
    """Supersampled anti-aliased glyph coverage in [0.0, 1.0]."""
    solids, cutouts = build_geometry(size)
    coverage = [0.0] * (size * size)
    step = 1.0 / SUPERSAMPLE
    offset = step * 0.5
    inv_samples = 1.0 / (SUPERSAMPLE * SUPERSAMPLE)

    for row in range(size):
        for column in range(size):
            covered = 0
            for sy in range(SUPERSAMPLE):
                y = row + offset + sy * step
                for sx in range(SUPERSAMPLE):
                    x = column + offset + sx * step
                    point = (x, y)
                    if any(in_polygon(point, poly) for poly in solids) and not any(
                        in_polygon(point, hole) for hole in cutouts
                    ):
                        covered += 1
            coverage[row * size + column] = covered * inv_samples

    return coverage


def sample_bilinear(grid: list[float], size: int, x: float, y: float) -> float:
    """Bilinear lookup into a size x size float grid with zero outside."""
    x0 = math.floor(x)
    y0 = math.floor(y)
    fx = x - x0
    fy = y - y0

    def at(ix: int, iy: int) -> float:
        if 0 <= ix < size and 0 <= iy < size:
            return grid[iy * size + ix]
        return 0.0

    top = at(x0, y0) * (1.0 - fx) + at(x0 + 1, y0) * fx
    bottom = at(x0, y0 + 1) * (1.0 - fx) + at(x0 + 1, y0 + 1) * fx
    return top * (1.0 - fy) + bottom * fy


def gaussian_blur(grid: list[float], size: int, sigma: float) -> list[float]:
    """Separable 2D Gaussian blur."""
    if sigma <= 0.0:
        return list(grid)
    radius = max(1, int(math.ceil(sigma * 3.0)))
    kernel = [math.exp(-(i * i) / (2.0 * sigma * sigma)) for i in range(-radius, radius + 1)]
    norm = 1.0 / sum(kernel)
    kernel = [w * norm for w in kernel]

    temp = [0.0] * (size * size)
    for y in range(size):
        row_base = y * size
        for x in range(size):
            acc = 0.0
            for k_idx, weight in enumerate(kernel):
                sx = x + k_idx - radius
                if 0 <= sx < size:
                    acc += grid[row_base + sx] * weight
            temp[row_base + x] = acc

    out = [0.0] * (size * size)
    for y in range(size):
        row_base = y * size
        for x in range(size):
            acc = 0.0
            for k_idx, weight in enumerate(kernel):
                sy = y + k_idx - radius
                if 0 <= sy < size:
                    acc += temp[sy * size + x] * weight
            out[row_base + x] = acc

    return out


def render(size: int) -> bytes:
    scale = size / DESIGN_SIZE
    fg_cov = sample_coverage(size)

    # Shift coverage down-right and blur to form the subtle PS Vita Quick Menu drop shadow.
    dx = SHADOW_OFFSET_X * scale
    dy = SHADOW_OFFSET_Y * scale
    shifted = [0.0] * (size * size)
    for y in range(size):
        for x in range(size):
            shifted[y * size + x] = sample_bilinear(fg_cov, size, x - dx, y - dy)
    shadow_cov = gaussian_blur(shifted, size, SHADOW_SIGMA * scale)

    top_y = (CENTER_Y - OUTER_HALF_HEIGHT) * scale
    span_y = max(1.0, (OUTER_HALF_HEIGHT * 2.0) * scale)

    pixels = bytearray(size * size * 4)
    for y in range(size):
        # Gentle top-to-bottom frosted white highlight (255 -> 246).
        t = min(1.0, max(0.0, (y - top_y) / span_y))
        fg_rgb = 255.0 - 9.0 * t
        row_base = y * size
        for x in range(size):
            idx = row_base + x
            a_fg = fg_cov[idx] * BODY_ALPHA
            a_sh = shadow_cov[idx] * SHADOW_ALPHA

            # Porter-Duff "foreground over black shadow" in straight-alpha RGBA.
            a_out = a_fg + a_sh * (1.0 - a_fg)
            if a_out <= 1e-6:
                continue

            rgb_out = (fg_rgb * a_fg) / a_out
            base = idx * 4
            val = int(round(min(255.0, max(0.0, rgb_out))))
            alpha = int(round(min(255.0, max(0.0, a_out * 255.0))))
            pixels[base + 0] = val
            pixels[base + 1] = val
            pixels[base + 2] = val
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
