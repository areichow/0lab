#!/usr/bin/env python3
"""Generate 0lab APPLaunch icon and 320x170 dark/light splash PNG assets."""
from __future__ import annotations

import argparse
import math
import re
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets" / "images"


def read_cmake_version() -> str:
    cmake_text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"project\(\s*0lab\s+VERSION\s+([0-9]+(?:\.[0-9]+)+)", cmake_text)
    if not match:
        raise RuntimeError("Could not parse project VERSION from CMakeLists.txt")
    return match.group(1)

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


def draw_flask(img: Image.Image, x0: int, y0: int, size_w: int, size_h: int, pal: dict[str, tuple[int, int, int, int]]) -> None:
    """Render the supersampled flask silhouette and stripes."""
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


def make_splash(name: str, pal: dict[str, tuple[int, int, int, int]], version: str) -> None:
    img = Image.new("RGBA", (320, 170), pal["bg"])
    draw = ImageDraw.Draw(img)
    draw.rectangle([0, 138, 319, 169], fill=pal["panel"])
    draw.line([(0, 138), (319, 138)], fill=pal["border"], width=1)
    draw_flask(img, 20, 18, 88, 102, pal)
    draw_wordmark(img, 126, 26, 6, pal)
    font = ImageFont.load_default()
    draw.text((126, 76), "POCKET MUSIC LABORATORY", fill=pal["text"], font=font)
    draw.text((126, 94), f"v{version.lstrip('v')}", fill=pal["muted"], font=font)
    img.convert("RGB").save(OUT / name, "PNG")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", default=None, help="Version label (defaults to CMakeLists.txt)")
    args = parser.parse_args()
    version = args.version or read_cmake_version()
    OUT.mkdir(parents=True, exist_ok=True)
    make_icon()
    make_splash("0lab-splash-dark.png", DARK, version)
    make_splash("0lab-splash-light.png", LIGHT, version)


if __name__ == "__main__":
    main()
