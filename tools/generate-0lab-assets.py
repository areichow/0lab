#!/usr/bin/env python3
"""Generate 0lab APPLaunch icon and 320x170 dark/light splash PNG assets."""
from __future__ import annotations

import math
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "images"

DARK = {
    "bg": (0x0F, 0x13, 0x1A, 255),
    "panel": (0x17, 0x1D, 0x27, 255),
    "border": (0x2E, 0x38, 0x4B, 255),
    "text": (0xEE, 0xF2, 0xF7, 255),
    "muted": (0x88, 0x94, 0xA8, 255),
    "mint": (0x35, 0xC9, 0x9A, 255),
    "peach": (0xF4, 0xA2, 0x7E, 255),
    "cyan": (0x22, 0xD3, 0xEE, 255),
    "yellow": (0xFA, 0xCC, 0x15, 255),
    "purple": (0xC0, 0x84, 0xFC, 255),
    "ink": (0x00, 0x00, 0x00, 255),
}

LIGHT = {
    "bg": (0xFF, 0xFF, 0xFF, 255),
    "panel": (0xF1, 0xF5, 0xF9, 255),
    "border": (0xCB, 0xD5, 0xE1, 255),
    "text": (0x1F, 0x22, 0x25, 255),
    "muted": (0x64, 0x74, 0x8B, 255),
    "mint": (0x18, 0xA0, 0x58, 255),
    "peach": (0xC2, 0x41, 0x0C, 255),
    "cyan": (0x02, 0x84, 0xC7, 255),
    "yellow": (0xB4, 0x53, 0x09, 255),
    "purple": (0x93, 0x33, 0xEA, 255),
    "ink": (0x00, 0x00, 0x00, 255),
}

# 5x7 pixel-art glyphs matching the 0lab wordmark (slashed 0, serif l, lowercase a, b)
WORDMARK_GLYPHS = {
    "0": [
        "01110",
        "10011",
        "10101",
        "10101",
        "11001",
        "10001",
        "01110",
    ],
    "l": [
        "01100",
        "00100",
        "00100",
        "00100",
        "00100",
        "00100",
        "01110",
    ],
    "a": [
        "00000",
        "00000",
        "01110",
        "00001",
        "01111",
        "10001",
        "01111",
    ],
    "b": [
        "10000",
        "10000",
        "11110",
        "10001",
        "10001",
        "10001",
        "11110",
    ],
}

STRIPE_A = 0.84
STRIPE_B = 0.44
STRIPE_NORM2 = STRIPE_A * STRIPE_A + STRIPE_B * STRIPE_B

BAND_GREEN_MAX = 0.50
BAND_ORANGE_MAX = 0.69
BAND_BLUE_MAX = 0.87
BAND_YELLOW_MAX = 1.06


def flask_signed_distance(u: float, v: float) -> float:
    """Signed distance to normalized Erlenmeyer flask inside [0, 1] x [0, 1]."""
    # Rim pill at top (interior top v=0.010, lower edge of rim/mouth v=0.120)
    rim_y = 0.065
    rim_r = 0.055
    rim_x = max(0.32, min(0.68, u))
    d_rim = math.hypot(u - rim_x, v - rim_y) - rim_r

    # Neck + flared body polygon approximated smoothly
    if v < 0.28:
        half_w = 0.145
    else:
        t = min(1.0, (v - 0.28) / 0.62)
        half_w = 0.145 + t * 0.305

    # Round bottom corners cleanly
    if v > 0.88:
        t_b = (v - 0.88) / 0.12
        half_w = max(0.0, half_w - 0.08 * (t_b * t_b))

    dx = abs(u - 0.5) - half_w
    dy_top = 0.07 - v
    dy_bot = v - 0.96
    dy = max(dy_top, dy_bot)
    if dx > 0 and dy > 0:
        d_body = math.hypot(dx, dy)
    else:
        d_body = max(dx, dy)

    return min(d_rim, d_body)


def sd_to_pixel(s: float, d: float, w: int, h: int) -> tuple[int, int]:
    u = (STRIPE_A * d + STRIPE_B * s) / STRIPE_NORM2
    v = (STRIPE_B * d - STRIPE_A * s) / STRIPE_NORM2
    return int(round(u * w - 0.5)), int(round(v * h - 0.5))


def draw_clipped_line(
    px,
    w: int,
    h: int,
    x0: int,
    y0: int,
    x1: int,
    y1: int,
    d_min: float,
    d_max: float,
    color: tuple[int, int, int, int],
) -> None:
    """1px Bresenham line strictly clipped to the flask interior and stripe band."""
    dx = abs(x1 - x0)
    dy = -abs(y1 - y0)
    sx = 1 if x0 < x1 else -1
    sy = 1 if y0 < y1 else -1
    err = dx + dy
    x, y = x0, y0
    while True:
        if 0 <= x < w and 0 <= y < h:
            u = (x + 0.5) / w
            v = (y + 0.5) / h
            sd = flask_signed_distance(u, v)
            d = STRIPE_A * u + STRIPE_B * v
            if sd < -0.014 and (d_min + 0.012) <= d <= (d_max - 0.012):
                px[x, y] = color
        if x == x1 and y == y1:
            break
        e2 = 2 * err
        if e2 >= dy:
            err += dy
            x += sx
        if e2 <= dx:
            err += dx
            y += sy


def draw_simple_zero(px, w: int, h: int, color: tuple[int, int, int, int]) -> None:
    """Draw a simple 1px black '0' in the top of the green stripe, bottom aligned to rim edge."""
    zw = max(5, int(round(w * 0.058)))
    zh = max(7, int(round(h * 0.072)))
    x0 = int(round(w * 0.408)) - zw // 2
    x1 = x0 + zw - 1
    y1 = int(round(h * 0.120)) - 1  # bottom pixel aligned to lower edge of rim (v=0.120)
    y0 = y1 - zh + 1
    r = 1 if zw <= 7 else 2

    def put(x: int, y: int) -> None:
        if 0 <= x < w and 0 <= y < h:
            u = (x + 0.5) / w
            v = (y + 0.5) / h
            d = STRIPE_A * u + STRIPE_B * v
            if flask_signed_distance(u, v) < -0.012 and d < BAND_GREEN_MAX - 0.010:
                px[x, y] = color

    # Top and bottom horizontal strokes
    for x in range(x0 + r, x1 - r + 1):
        put(x, y0)
        put(x, y1)
    # Left and right vertical strokes
    for y in range(y0 + r, y1 - r + 1):
        put(x0, y)
        put(x1, y)
    # Rounded corners when r == 2
    if r == 2:
        put(x0 + 1, y0 + 1)
        put(x1 - 1, y0 + 1)
        put(x0 + 1, y1 - 1)
        put(x1 - 1, y1 - 1)


def draw_flask(img: Image.Image, x0: int, y0: int, size_w: int, size_h: int, pal: dict[str, tuple[int, int, int, int]]) -> None:
    """Render supersampled flask silhouette/stripes, then draw crisp 1px waveforms and '0'."""
    scale = 4
    w = size_w * scale
    h = size_h * scale
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    px = layer.load()

    bands = [
        (BAND_GREEN_MAX, pal["mint"]),
        (BAND_ORANGE_MAX, pal["peach"]),
        (BAND_BLUE_MAX, pal["cyan"]),
        (BAND_YELLOW_MAX, pal["yellow"]),
        (9.99, pal["purple"]),
    ]

    border_px = 0.045
    for py in range(h):
        v = (py + 0.5) / h
        for px_i in range(w):
            u = (px_i + 0.5) / w
            sd = flask_signed_distance(u, v)
            if sd > border_px:
                continue
            if sd > 0.0:
                px[px_i, py] = pal["text"]
                continue

            d = STRIPE_A * u + STRIPE_B * v
            color = pal["purple"]
            for threshold, c in bands:
                if d < threshold:
                    color = c
                    break
            px[px_i, py] = color

    down = layer.resize((size_w, size_h), Image.Resampling.LANCZOS)
    dpx = down.load()
    ink = pal["ink"]

    # Green stripe: simple black '0' aligned to lower edge of rim/mouth, no waveform
    draw_simple_zero(dpx, size_w, size_h, ink)

    # Orange stripe: 1px saw wave
    saw_center = 0.585
    saw_amp = 0.036
    saw_period = 0.140
    s = -0.87
    while s < 0.28:
        ax, ay = sd_to_pixel(s, saw_center - saw_amp, size_w, size_h)
        bx, by = sd_to_pixel(s + saw_period, saw_center + saw_amp, size_w, size_h)
        cx, cy = sd_to_pixel(s + saw_period, saw_center - saw_amp, size_w, size_h)
        draw_clipped_line(dpx, size_w, size_h, ax, ay, bx, by, BAND_GREEN_MAX, BAND_ORANGE_MAX, ink)
        draw_clipped_line(dpx, size_w, size_h, bx, by, cx, cy, BAND_GREEN_MAX, BAND_ORANGE_MAX, ink)
        s += saw_period

    # Blue stripe: 1px sine wave
    sin_center = 0.780
    sin_amp = 0.042
    sin_period = 0.190
    ds = 0.005
    s = -0.85
    prev_x, prev_y = sd_to_pixel(s, sin_center + sin_amp * math.sin(2.0 * math.pi * s / sin_period), size_w, size_h)
    while s < 0.25:
        s_next = s + ds
        nx, ny = sd_to_pixel(
            s_next,
            sin_center + sin_amp * math.sin(2.0 * math.pi * s_next / sin_period),
            size_w,
            size_h,
        )
        draw_clipped_line(dpx, size_w, size_h, prev_x, prev_y, nx, ny, BAND_ORANGE_MAX, BAND_BLUE_MAX, ink)
        prev_x, prev_y = nx, ny
        s = s_next

    # Yellow stripe: 1px pulse/square wave
    sq_center = 0.965
    sq_amp = 0.040
    sq_period = 0.135
    s = -0.81
    while s < 0.10:
        s_mid = s + 0.5 * sq_period
        s_end = s + sq_period
        p0 = sd_to_pixel(s, sq_center - sq_amp, size_w, size_h)
        p1 = sd_to_pixel(s_mid, sq_center - sq_amp, size_w, size_h)
        p2 = sd_to_pixel(s_mid, sq_center + sq_amp, size_w, size_h)
        p3 = sd_to_pixel(s_end, sq_center + sq_amp, size_w, size_h)
        p4 = sd_to_pixel(s_end, sq_center - sq_amp, size_w, size_h)
        draw_clipped_line(dpx, size_w, size_h, p0[0], p0[1], p1[0], p1[1], BAND_BLUE_MAX, BAND_YELLOW_MAX, ink)
        draw_clipped_line(dpx, size_w, size_h, p1[0], p1[1], p2[0], p2[1], BAND_BLUE_MAX, BAND_YELLOW_MAX, ink)
        draw_clipped_line(dpx, size_w, size_h, p2[0], p2[1], p3[0], p3[1], BAND_BLUE_MAX, BAND_YELLOW_MAX, ink)
        draw_clipped_line(dpx, size_w, size_h, p3[0], p3[1], p4[0], p4[1], BAND_BLUE_MAX, BAND_YELLOW_MAX, ink)
        s = s_end

    img.alpha_composite(down, (x0, y0))


def draw_wordmark(img: Image.Image, x0: int, y0: int, cell: int, pal: dict[str, tuple[int, int, int, int]]) -> None:
    draw = ImageDraw.Draw(img)
    cx = x0
    for ch in "0lab":
        glyph = WORDMARK_GLYPHS[ch]
        for gy, row in enumerate(glyph):
            for gx, bit in enumerate(row):
                if bit == "1":
                    draw.rectangle(
                        [cx + gx * cell, y0 + gy * cell, cx + (gx + 1) * cell - 1, y0 + (gy + 1) * cell - 1],
                        fill=pal["text"],
                    )
        cx += 6 * cell + cell


def make_icon() -> None:
    pal = DARK
    img = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
    draw = ImageDraw.Draw(img)
    draw.rounded_rectangle([8, 8, 247, 247], radius=44, fill=pal["bg"], outline=pal["border"], width=4)
    draw_flask(img, 36, 26, 184, 204, pal)
    img.save(OUT / "0lab.png", "PNG")


def make_splash(name: str, pal: dict[str, tuple[int, int, int, int]]) -> None:
    img = Image.new("RGBA", (320, 170), pal["bg"])
    draw = ImageDraw.Draw(img)
    draw.rectangle([0, 138, 319, 169], fill=pal["panel"])
    draw.line([(0, 138), (319, 138)], fill=pal["border"], width=1)
    draw_flask(img, 20, 18, 88, 102, pal)
    draw_wordmark(img, 126, 26, 6, pal)
    font = ImageFont.load_default()
    draw.text((126, 76), "POCKET MUSIC LABORATORY", fill=pal["text"], font=font)
    draw.text((126, 94), "v0.3.0", fill=pal["muted"], font=font)
    img.convert("RGB").save(OUT / name, "PNG")


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    make_icon()
    make_splash("0lab-splash-dark.png", DARK)
    make_splash("0lab-splash-light.png", LIGHT)


if __name__ == "__main__":
    main()
