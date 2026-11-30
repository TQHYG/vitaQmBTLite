#!/usr/bin/env python3
"""Render the Bluetooth icon used by the Quick Menu block.

Matches the PS Vita Quick Menu section-header icon specification (Sony's impose_plugin.rco icons
and GrapheneCt/PSVshellPlus's tex_icon_impose.png):

  - 80x80 RGBA PNG, drawn at 1:1 surface size (`scale_mode_x/y="1"`, `anchor="1, 4" pos="0, 0"`),
    with the visible glyph centered inside 43px vertically and ~4.45px stroke width matching the
    built-in Brightness, Master Volume, and Music icons;
  - satin silver-white body calibrated against the native Quick Menu icons (~188 median luminance
    over the dark menu background) with restrained top-edge bevel highlights, gentle inner-stroke
    shading, and a tight subtle drop shadow;
  - exact mitered Bluetooth rune geometry with 8x8 supersampled anti-aliasing.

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
OUTER_HALF_HEIGHT = 21.5  # Glyph spans y = 18.5..61.5 (43 px tall, between Brightness 39 and Music 44).
STROKE = 4.45             # Matches native Speaker arcs (~4.5 px) and Music stems (~4.7 px).
ARROW_RATIO = 1.24        # Horizontal/vertical slope ratio so interior triangles stay crisp and open.
ARM_REACH = 11.5          # Length of the two left-pointing diagonal tails from the stem center.

# Material parameters calibrated against Sony's Quick Menu icons (Brightness, Volume, Music):
# satin silver base (~188 composited on bg=36) with restrained top-facing specular bevel (~215..230).
BODY_ALPHA = 0.94
BASE_TOP_RGB = 207.0
BASE_BOTTOM_RGB = 189.0
RIM_HIGHLIGHT = 20.0
TOP_BEVEL_HIGHLIGHT = 26.0
BOTTOM_BEVEL_SHADE = 10.5
CORE_SATIN_DIP = 8.0
LIGHT_DIR_X = -0.25
LIGHT_DIR_Y = -0.97

# Subtle tight drop shadow for separation over brighter game backgrounds without a heavy halo.
SHADOW_ALPHA = 0.14
SHADOW_OFFSET_X = 0.5
SHADOW_OFFSET_Y = 1.1
SHADOW_SIGMA = 0.95

# Sub-samples per pixel and axis, for anti-aliasing.
SUPERSAMPLE = 8


def build_geometry(
    size: int,
) -> tuple[list[tuple[tuple[float, float], ...]], list[tuple[tuple[float, float], ...]], float]:
    """Return (additive polygons, cutout triangles, half_stroke) in pixel coordinates."""
    scale = size / DESIGN_SIZE
    d = (STROKE * 0.5) * scale
    cy = CENTER_Y * scale
    outer_half_h = OUTER_HALF_HEIGHT * scale
    r = ARROW_RATIO
    hypot_r = math.hypot(r, 1.0)

    # Exact centerline half-height so the top/bottom miter tips land on cy +/- outer_half_h.
    apex_extra_y = d * (1.0 + hypot_r) / r
    h = outer_half_h - apex_extra_y
    half_h = h * 0.5
    arrow_w = half_h * r

    right_outer = arrow_w + d * hypot_r
    waist_x_off = d * hypot_r

    # Left diagonal tails continue the same diagonal slope as the arrowheads.
    arm_len = ARM_REACH * scale
    arm_dx = arm_len * (r / hypot_r)
    arm_dy = arm_len * (1.0 / hypot_r)
    px_arm = d * (1.0 / hypot_r)
    py_arm = d * (r / hypot_r)

    # Optical horizontal centering between the right arrow tips and left diagonal tail tips.
    left_outer = arm_dx + px_arm
    x_stem = (DESIGN_SIZE * 0.5) * scale - (right_outer - left_outer) * 0.5

    # Outer silhouette of the stem + two right-hand arrowheads (single exact mitered polygon).
    outer_body = (
        (x_stem - d, cy - outer_half_h),
        (x_stem + right_outer, cy - half_h),
        (x_stem + waist_x_off, cy),
        (x_stem + right_outer, cy + half_h),
        (x_stem - d, cy + outer_half_h),
    )

    # Upper-left diagonal arm (from stem center up-left, butt-capped at its outer tip).
    ul_tip = (x_stem - arm_dx, cy - arm_dy)
    arm_upper_left = (
        (x_stem + px_arm, cy - py_arm),
        (ul_tip[0] + px_arm, ul_tip[1] - py_arm),
        (ul_tip[0] - px_arm, ul_tip[1] + py_arm),
        (x_stem - px_arm, cy + py_arm),
    )

    # Lower-left diagonal arm (from stem center down-left, butt-capped at its outer tip).
    ll_tip = (x_stem - arm_dx, cy + arm_dy)
    arm_lower_left = (
        (x_stem - px_arm, cy - py_arm),
        (ll_tip[0] - px_arm, ll_tip[1] - py_arm),
        (ll_tip[0] + px_arm, ll_tip[1] + py_arm),
        (x_stem + px_arm, cy + py_arm),
    )

    # Two interior triangular cutouts of the upper and lower arrowheads.
    cut_y_top = (cy - h) + apex_extra_y
    cut_y_mid = cy - apex_extra_y
    cut_x_peak = x_stem + arrow_w - d * hypot_r

    cutout_upper = (
        (x_stem + d, cut_y_top),
        (cut_x_peak, cy - half_h),
        (x_stem + d, cut_y_mid),
    )
    cutout_lower = (
        (x_stem + d, cy + (cy - cut_y_mid)),
        (cut_x_peak, cy + half_h),
        (x_stem + d, cy + (cy - cut_y_top)),
    )

    return [outer_body, arm_upper_left, arm_lower_left], [cutout_upper, cutout_lower], d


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


def distance_to_segment(px: float, py: float, ax: float, ay: float, bx: float, by: float) -> float:
    """Euclidean distance from point (px, py) to segment AB."""
    vx = bx - ax
    vy = by - ay
    length_sq = vx * vx + vy * vy
    if length_sq <= 0.0:
        return math.hypot(px - ax, py - ay)
    t = max(0.0, min(1.0, ((px - ax) * vx + (py - ay) * vy) / length_sq))
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def polygon_sdf(px: float, py: float, polygon: tuple[tuple[float, float], ...]) -> float:
    """Signed distance to a polygon (negative inside, positive outside)."""
    best = 1e9
    count = len(polygon)
    for index in range(count):
        ax, ay = polygon[index]
        bx, by = polygon[(index + 1) % count]
        dist = distance_to_segment(px, py, ax, ay, bx, by)
        if dist < best:
            best = dist
    return -best if in_polygon((px, py), polygon) else best


def shape_sdf(
    px: float,
    py: float,
    solids: list[tuple[tuple[float, float], ...]],
    cutouts: list[tuple[tuple[float, float], ...]],
) -> float:
    """Signed distance to the boolean rune shape (union of solids minus cutouts)."""
    dist = min(polygon_sdf(px, py, poly) for poly in solids)
    for hole in cutouts:
        dist = max(dist, -polygon_sdf(px, py, hole))
    return dist


def sample_coverage_and_sdf(
    size: int,
    solids: list[tuple[tuple[float, float], ...]],
    cutouts: list[tuple[tuple[float, float], ...]],
) -> tuple[list[float], list[float]]:
    """Supersampled anti-aliased glyph coverage in [0.0, 1.0] and pixel-center SDF."""
    coverage = [0.0] * (size * size)
    sdf_grid = [0.0] * (size * size)
    step = 1.0 / SUPERSAMPLE
    offset = step * 0.5
    inv_samples = 1.0 / (SUPERSAMPLE * SUPERSAMPLE)

    for row in range(size):
        row_base = row * size
        for column in range(size):
            center_sdf = shape_sdf(column + 0.5, row + 0.5, solids, cutouts)
            sdf_grid[row_base + column] = center_sdf
            if center_sdf > 1.5:
                continue
            if center_sdf < -1.5:
                coverage[row_base + column] = 1.0
                continue

            covered = 0
            for sy in range(SUPERSAMPLE):
                y = row + offset + sy * step
                for sx in range(SUPERSAMPLE):
                    x = column + offset + sx * step
                    if shape_sdf(x, y, solids, cutouts) <= 0.0:
                        covered += 1
            coverage[row_base + column] = covered * inv_samples

    return coverage, sdf_grid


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
    solids, cutouts, half_stroke = build_geometry(size)
    fg_cov, sdf_grid = sample_coverage_and_sdf(size, solids, cutouts)

    # Shift coverage down-right and blur to form a tight, subtle drop shadow.
    dx = SHADOW_OFFSET_X * scale
    dy = SHADOW_OFFSET_Y * scale
    shifted = [0.0] * (size * size)
    for y in range(size):
        for x in range(size):
            shifted[y * size + x] = sample_bilinear(fg_cov, size, x - dx, y - dy)
    shadow_cov = gaussian_blur(shifted, size, SHADOW_SIGMA * scale)

    top_y = (CENTER_Y - OUTER_HALF_HEIGHT) * scale
    span_y = max(1.0, (OUTER_HALF_HEIGHT * 2.0) * scale)
    bevel_center = 0.80 * scale
    bevel_width = max(0.25, 0.80 * scale)
    normal_eps = max(0.2, 0.45 * scale)

    pixels = bytearray(size * size * 4)
    for y in range(size):
        ty = min(1.0, max(0.0, (y - top_y) / span_y))
        base_val = BASE_TOP_RGB * (1.0 - ty) + BASE_BOTTOM_RGB * ty
        row_base = y * size
        for x in range(size):
            idx = row_base + x
            a_fg = fg_cov[idx] * BODY_ALPHA
            a_sh = shadow_cov[idx] * SHADOW_ALPHA

            # Porter-Duff "foreground over black shadow" in straight-alpha RGBA.
            a_out = a_fg + a_sh * (1.0 - a_fg)
            if a_out <= 1e-6:
                continue

            if a_fg > 1e-6:
                inward = max(0.0, -sdf_grid[idx])
                gx = shape_sdf(x + 0.5 + normal_eps, y + 0.5, solids, cutouts) - shape_sdf(
                    x + 0.5 - normal_eps, y + 0.5, solids, cutouts
                )
                gy = shape_sdf(x + 0.5, y + 0.5 + normal_eps, solids, cutouts) - shape_sdf(
                    x + 0.5, y + 0.5 - normal_eps, solids, cutouts
                )
                glen = math.hypot(gx, gy)
                nx, ny = (gx / glen, gy / glen) if glen > 1e-5 else (0.0, -1.0)

                edge_band = math.exp(-(((inward - bevel_center) / bevel_width) ** 2))
                stroke_depth = min(1.0, inward / max(0.5, half_stroke))
                light_dot = nx * LIGHT_DIR_X + ny * LIGHT_DIR_Y

                top_glint = (max(0.0, light_dot) ** 1.35) * edge_band * TOP_BEVEL_HIGHLIGHT
                rim_glint = edge_band * RIM_HIGHLIGHT * (0.40 + 0.60 * max(0.0, -ny))
                bot_shade = max(0.0, -light_dot) * edge_band * BOTTOM_BEVEL_SHADE
                core_dip = (stroke_depth**1.4) * CORE_SATIN_DIP

                fg_rgb = min(252.0, max(130.0, base_val + top_glint + rim_glint - bot_shade - core_dip))
            else:
                fg_rgb = 0.0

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
