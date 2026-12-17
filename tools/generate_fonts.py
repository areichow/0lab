#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Convert TTF/OTF fonts into 0lab's fixed-cell C bitmap font asset.

The application has three fixed-width semantic roles in src/view/dina_bitmap.h:
compact (6x10), regular (7x13), and bold (7x13), covering printable ASCII.
This tool rasterises one source font per role from a TTF/OTF family into
src/view/font_active.h while preserving the existing role cell geometry.

A single font argument scans its directory for family variants (such as
Greybeard-11px.ttf / Greybeard-13px.ttf / Greybeard-13px-Bold.ttf) and picks
the best-fitting face and native pixel size for each role. Use --compact,
--regular or --bold to override a role explicitly, or --dina ROLE to keep a
role on the original Dina bitmap face while other roles use TTF/OTF sources.
"""

from __future__ import annotations

import argparse
import re
import sys
from dataclasses import dataclass
from pathlib import Path

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError as error:  # pragma: no cover - environment guard
    sys.exit(
        "generate-fonts.sh requires Python 3 with Pillow (python3-pil): "
        f"{error}"
    )

ROOT = Path(__file__).resolve().parent.parent
OUTPUT = ROOT / "src" / "view" / "font_active.h"
ASCII_FIRST = 32
ASCII_LAST = 126
PAD = 64

# Semantic role name -> preserved cell geometry (advance, ascent, descent).
ROLES = {
    "compact": (6, 8, 2),
    "regular": (7, 10, 3),
    "bold": (7, 10, 3),
}
ROLE_ORDER = ("compact", "regular", "bold")

STYLE_TOKENS = {
    "bolditalic",
    "boldoblique",
    "bold",
    "italic",
    "oblique",
    "regular",
    "medium",
    "normal",
    "semibold",
    "demibold",
    "extrabold",
    "ultrabold",
    "black",
    "heavy",
    "light",
    "thin",
    "condensed",
    "narrow",
    "expanded",
}


@dataclass(frozen=True)
class FontInfo:
    path: Path
    family: str
    declared_size: int | None
    bold: bool
    italic: bool


def parse_font_info(path: Path) -> FontInfo:
    stem = path.stem
    size_match = re.search(r"(?i)(\d+)\s*px", stem)
    declared_size = int(size_match.group(1)) if size_match else None
    lower = stem.lower()
    bold = any(word in lower for word in ("bold", "black", "heavy"))
    italic = "italic" in lower or "oblique" in lower

    tokens = [token for token in re.split(r"[-_ .()\[\]]+", stem) if token]
    family_tokens = []
    for token in tokens:
        token_lower = token.lower()
        if re.fullmatch(r"\d+\s*px", token_lower):
            continue
        if token_lower in STYLE_TOKENS:
            continue
        family_tokens.append(token_lower)
    family = "".join(family_tokens) or lower
    return FontInfo(path, family, declared_size, bold, italic)


def family_candidates(base: Path) -> list[FontInfo]:
    family = parse_font_info(base).family
    candidates = [parse_font_info(base)]
    try:
        siblings = sorted(base.parent.iterdir(), key=lambda item: item.name.lower())
    except OSError:
        siblings = []
    for sibling in siblings:
        if not sibling.is_file() or sibling == base:
            continue
        if sibling.suffix.lower() not in (".ttf", ".otf"):
            continue
        info = parse_font_info(sibling)
        if info.family == family:
            candidates.append(info)
    return candidates


def font_metrics(font: ImageFont.FreeTypeFont) -> tuple[float, int]:
    advances = [font.getlength(chr(code)) for code in range(ASCII_FIRST, ASCII_LAST + 1)]
    average_advance = sum(advances) / len(advances)
    ascent, descent = font.getmetrics()
    return average_advance, ascent + descent


def fit_score(font: ImageFont.FreeTypeFont, advance: int, height: int) -> float:
    average_advance, line_height = font_metrics(font)
    return abs(average_advance - advance) * 100.0 + abs(line_height - height) * 10.0


@dataclass(frozen=True)
class RoleSource:
    info: FontInfo
    size: int
    font: ImageFont.FreeTypeFont


def choose_size(info: FontInfo, advance: int, height: int) -> int:
    if info.declared_size is not None:
        return info.declared_size
    best_size = 6
    best_score = float("inf")
    for size in range(6, 25):
        try:
            font = ImageFont.truetype(str(info.path), size)
        except OSError:
            continue
        score = fit_score(font, advance, height)
        if score < best_score - 1e-6:
            best_score = score
            best_size = size
    return best_size


def choose_role_source(
    role: str, candidates: list[FontInfo], explicit_path: Path | None
) -> tuple[RoleSource, str | None]:
    advance, ascent, descent = ROLES[role]
    height = ascent + descent

    if explicit_path is not None:
        info = parse_font_info(explicit_path)
        size = choose_size(info, advance, height)
        font = ImageFont.truetype(str(info.path), size)
        return RoleSource(info, size, font), None

    non_italic = [info for info in candidates if not info.italic]
    if role == "bold":
        preferred = [info for info in non_italic if info.bold]
        warning = None
        if not preferred:
            preferred = non_italic
            warning = "no upright bold face in family; bold role reuses an upright face"
        if not preferred:
            preferred = candidates
            warning = "no upright face in family; bold role reuses an italic face"
    else:
        preferred = [info for info in non_italic if not info.bold]
        warning = None
        if not preferred:
            preferred = non_italic
            warning = f"no upright regular face in family; {role} role reuses an upright face"
        if not preferred:
            preferred = candidates
            warning = f"no upright face in family; {role} role reuses an italic face"

    best: tuple[float, FontInfo, int, ImageFont.FreeTypeFont] | None = None
    for info in preferred:
        size = choose_size(info, advance, height)
        font = ImageFont.truetype(str(info.path), size)
        score = fit_score(font, advance, height)
        if best is None or score < best[0] - 1e-6:
            best = (score, info, size, font)
    if best is None:
        raise RuntimeError(f"no usable font candidate for {role} role")
    _, info, size, font = best
    return RoleSource(info, size, font), warning


def render_glyph(
    font: ImageFont.FreeTypeFont,
    role_advance: int,
    role_ascent: int,
    role_height: int,
    code: int,
) -> tuple[list[int], tuple[int, int, int, int] | None]:
    """Render one glyph with its baseline at the preserved role ascent."""
    width = PAD * 2 + max(role_advance, 64)
    height = PAD * 2 + max(role_height, 64)
    canvas = Image.new("1", (width, height), 0)
    draw = ImageDraw.Draw(canvas)
    draw.text((PAD, PAD + role_ascent), chr(code), font=font, fill=1, anchor="ls")

    bbox = canvas.getbbox()
    relative = None
    if bbox is not None:
        relative = (
            bbox[0] - PAD,
            bbox[1] - PAD,
            bbox[2] - PAD,
            bbox[3] - PAD,
        )

    cell = canvas.crop((PAD, PAD, PAD + role_advance, PAD + role_height))
    rows: list[int] = []
    for y in range(role_height):
        bits = 0
        for x in range(role_advance):
            if cell.getpixel((x, y)):
                bits |= 0x80 >> x
        rows.append(bits)
    return rows, relative


def clip_description(relative: tuple[int, int, int, int] | None, advance: int, height: int) -> str | None:
    if relative is None:
        return None
    x0, y0, x1, y1 = relative
    edges = []
    if x0 < 0:
        edges.append(f"left {abs(x0)}px")
    if x1 > advance:
        edges.append(f"right {x1 - advance}px")
    if y0 < 0:
        edges.append(f"top {abs(y0)}px")
    if y1 > height:
        edges.append(f"bottom {y1 - height}px")
    return ", ".join(edges) if edges else None


def convert_role(
    role: str, source: RoleSource
) -> tuple[list[int], list[str], str, str]:
    advance, ascent, descent = ROLES[role]
    height = ascent + descent
    src_ascent, src_descent = source.font.getmetrics()
    src_height = src_ascent + src_descent

    missing: list[str] = []
    clipped: list[str] = []
    glyphs: list[int] = []

    notdef, _ = render_glyph(source.font, advance, ascent, height, 0xFFFF)
    notdef_nonblank = any(notdef)
    notdef_bytes = bytes(row & 0xFF for row in notdef)

    for code in range(ASCII_FIRST, ASCII_LAST + 1):
        rows, relative = render_glyph(source.font, advance, ascent, height, code)
        glyph_bytes = bytes(row & 0xFF for row in rows)
        if code == ASCII_FIRST:
            # Space has no ink; it is missing only if the font maps it to a visible .notdef.
            missing_glyph = notdef_nonblank and glyph_bytes == notdef_bytes
        else:
            missing_glyph = not any(rows) or (notdef_nonblank and glyph_bytes == notdef_bytes)
        if missing_glyph:
            label = "space" if code == ASCII_FIRST else repr(chr(code))
            missing.append(label)
            continue
        clipping = clip_description(relative, advance, height)
        if clipping:
            label = "space" if code == ASCII_FIRST else repr(chr(code))
            clipped.append(f"{label} ({clipping})")
        glyphs.extend(rows)

    if missing:
        raise ValueError(
            f"role {role}: source font lacks required ASCII glyphs: {', '.join(missing)}"
        )

    source_line = (
        f"{source.info.path.name}@{source.size}px "
        f"(metrics {src_ascent}+{src_descent}={src_height}, "
        f"role cell {advance}x{height}, baseline at row {ascent})"
    )
    clip_summary = "; ".join(clipped) if clipped else "none"
    return glyphs, clipped, clip_summary, source_line


def format_rows(rows: list[int], height: int) -> list[str]:
    lines = []
    for index, code in enumerate(range(ASCII_FIRST, ASCII_LAST + 1)):
        glyph = rows[index * height : (index + 1) * height]
        values = ", ".join(f"0x{value:02x}" for value in glyph)
        lines.append(f"    {values}, // {code}")
    return lines


def write_restore() -> None:
    text = """// Generated by tools/generate-fonts.sh --restore.
// Active roles point at the original Dina 2.93 bitmap faces in dina_bitmap.h.
#pragma once

#include "dina_bitmap.h"
#include "font_face.h"

namespace view::fonts::active {

inline constexpr Face compact{::view::dina::compact.advance,
                              ::view::dina::compact.ascent,
                              ::view::dina::compact.descent,
                              ::view::dina::compact.rows};
inline constexpr Face regular{::view::dina::regular.advance,
                              ::view::dina::regular.ascent,
                              ::view::dina::regular.descent,
                              ::view::dina::regular.rows};
inline constexpr Face bold{::view::dina::bold.advance,
                           ::view::dina::bold.ascent,
                           ::view::dina::bold.descent,
                           ::view::dina::bold.rows};

} // namespace view::fonts::active
"""
    OUTPUT.write_text(text)


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "Examples:\n"
            "  ./tools/generate-fonts.sh /path/to/font.ttf\n"
            "  ./tools/generate-fonts.sh --compact /path/to/small.ttf /path/to/regular.ttf\n"
            "  ./tools/generate-fonts.sh --dina compact /path/to/font.ttf\n"
            "  ./tools/generate-fonts.sh --restore\n"
        ),
    )
    parser.add_argument("font", nargs="?", type=Path, help="TTF/OTF font path")
    parser.add_argument("--compact", type=Path, help="override compact-role font")
    parser.add_argument("--regular", type=Path, help="override regular-role font")
    parser.add_argument("--bold", type=Path, help="override bold-role font")
    parser.add_argument(
        "--dina",
        action="append",
        choices=ROLE_ORDER,
        default=[],
        metavar="ROLE",
        help="keep ROLE on the original Dina bitmap face (repeatable)",
    )
    parser.add_argument(
        "--restore",
        action="store_true",
        help="restore active roles to the original Dina bitmap faces",
    )
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    overrides = {
        "compact": args.compact,
        "regular": args.regular,
        "bold": args.bold,
    }
    dina_roles = set(args.dina)
    if args.restore:
        if args.font or any(overrides.values()) or dina_roles:
            sys.exit("--restore cannot be combined with font paths or --dina")
        write_restore()
        print(f"restored Dina active font roles: {OUTPUT.relative_to(ROOT)}")
        return 0

    for role in dina_roles:
        if overrides[role] is not None:
            sys.exit(f"--dina {role} cannot be combined with --{role}")
    if not (set(ROLE_ORDER) - dina_roles):
        sys.exit("all roles are Dina; use --restore")

    if not args.font and not any(overrides.values()):
        sys.exit("provide a TTF/OTF font path for at least one non-Dina role (try --help)")

    base = args.font or next(path for path in overrides.values() if path)
    if not base.is_file():
        sys.exit(f"font not found: {base}")
    if base.suffix.lower() not in (".ttf", ".otf"):
        sys.exit(f"unsupported font type (expected .ttf or .otf): {base}")
    for role, path in overrides.items():
        if path is not None and not path.is_file():
            sys.exit(f"{role} font not found: {path}")
        if path is not None and path.suffix.lower() not in (".ttf", ".otf"):
            sys.exit(f"unsupported {role} font type (expected .ttf or .otf): {path}")

    candidates = family_candidates(base)
    role_results: dict[str, tuple[list[int], list[str], str] | None] = {}
    role_sources: dict[str, str] = {}
    warnings: list[str] = []

    for role in ROLE_ORDER:
        if role in dina_roles:
            role_results[role] = None
            role_sources[role] = "Dina 2.93 bitmap (dina_bitmap.h)"
            continue
        try:
            source, warning = choose_role_source(role, candidates, overrides[role])
            if warning:
                warnings.append(f"{role}: {warning}")
            rows, clipped, clip_summary, source_line = convert_role(role, source)
        except (OSError, ValueError, RuntimeError) as error:
            sys.exit(str(error))
        role_results[role] = (rows, clipped, clip_summary)
        role_sources[role] = source_line

    lines = [
        "// Generated by tools/generate-fonts.sh; do not edit by hand.",
        "// Preserved semantic role cells: compact 6x10, regular 7x13, bold 7x13 (ASCII 32..126).",
        "// Sources:",
    ]
    for role in ROLE_ORDER:
        lines.append(f"//   {role}: {role_sources[role]}")
    lines.append("// Clip checks (baseline aligned to preserved role ascent):")
    for role in ROLE_ORDER:
        result = role_results[role]
        lines.append(f"//   {role}: {'n/a (Dina bitmap)' if result is None else result[2]}")
    includes = ['#include "font_face.h"']
    if dina_roles:
        includes.insert(0, '#include "dina_bitmap.h"')
    lines.extend(["#pragma once", "", *includes, "", "namespace view::fonts::active {", ""])

    for role in ROLE_ORDER:
        result = role_results[role]
        if result is None:
            prefix = f"inline constexpr Face {role}{{"
            indent = " " * len(prefix)
            lines.extend(
                [
                    f"{prefix}::view::dina::{role}.advance,",
                    f"{indent}::view::dina::{role}.ascent,",
                    f"{indent}::view::dina::{role}.descent,",
                    f"{indent}::view::dina::{role}.rows}};",
                    "",
                ]
            )
            continue
        rows, _, _ = result
        advance, ascent, descent = ROLES[role]
        height = ascent + descent
        lines.append(f"inline constexpr uint8_t {role}_rows[] = {{")
        lines.extend(format_rows(rows, height))
        lines.append("};")
        lines.append(
            f"inline constexpr Face {role}{{{advance}, {ascent}, {descent}, {role}_rows}};"
        )
        lines.append("")

    lines.append("} // namespace view::fonts::active")
    OUTPUT.write_text("\n".join(lines) + "\n")

    if warnings:
        print("Warnings:")
        for warning in warnings:
            print(f"  {warning}")
    print("Font role mapping:")
    for role in ROLE_ORDER:
        result = role_results[role]
        print(f"  {role}: {role_sources[role]}")
        if result is None:
            print("    clipped: n/a (Dina bitmap)")
            continue
        rows, clipped, _ = result
        print(f"    glyph cells: {len(rows)} rows ({ASCII_LAST - ASCII_FIRST + 1} glyphs)")
        if clipped:
            print(f"    clipped: {'; '.join(clipped)}")
        else:
            print("    clipped: none")
    print(f"wrote {OUTPUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
