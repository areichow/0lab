#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise both AMY families, lane jumps, and live scoped reset through SDL."""

import argparse
from io import BytesIO
import os
from pathlib import Path
import re
import runpy
import shutil
import tempfile

from PIL import Image


def assert_canvas_text(image, glyphs, x, width, expected, *, centered=False):
    # Match the 6×10 Dina glyphs rendered on the 320×170 ENG strip.
    if centered:
        x += (width - len(expected) * 6) // 2
    background = image.getpixel((x, 21))
    for i, char in enumerate(expected):
        start = (ord(char) - 32) * 10
        actual = [
            sum(0x80 >> col for col in range(6) if image.getpixel((x + i * 6 + col, 21 + row)) != background)
            for row in range(10)
        ]
        assert actual == glyphs[start:start + 10], (expected, char, i, actual)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    directory = Path(__file__).resolve().parent
    dina = (directory.parent / "src/view/dina_bitmap.h").read_text().split("compact_rows[] = {", 1)[1].split("};", 1)[0]
    glyphs = [int(value, 16) for value in re.findall(r"0x[0-9a-f]+", dina)]
    source = runpy.run_path(str(directory / "check-phase4-workflow.py"))
    generator = runpy.run_path(str(directory / "generate-wp410-fixtures.py"))
    root = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-wp410-panels-"))
    root.mkdir(parents=True, exist_ok=True)
    generator["make_fixtures"](root / "fixtures")
    os.environ.pop("DISPLAY", None)

    for dark in (True, False):
        theme = root / ("dark" if dark else "light")
        theme.mkdir()
        workflow = source["WORKFLOW"]
        with workflow["DesktopKeyboard"](theme, directory / "polyphonic-sdl-input.c") as keyboard:
            trial = workflow["Trial"](theme, args.binary, keyboard, None, "")
            path = theme / "data/zeroacid/tracks/PANELS.ztrack"
            path.parent.mkdir(parents=True, exist_ok=True)
            fixtures = root / "fixtures/data/zeroacid/tracks"
            shutil.copyfile(fixtures / "MIXED.ztrack", path)
            kits = {"6w6": 11, "8w8": 18, "9w9": 21}
            for kit in kits:
                project = path.read_bytes().replace(b"track b drum 6w6 ", f"track b drum {kit} ".encode(), 1)
                path.with_name(f"KIT{kit[0]}.ztrack").write_bytes(project)
            clear = path.with_name("CLEAR.ztrack")
            shutil.copyfile(fixtures / clear.name, clear)
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}"))
            keys = trial.keys

            def shot(label):
                return source["ROUTING"]["screenshot"](trial, label)

            def pager(label, page, total):
                image = Image.open(BytesIO(shot(label))).convert("RGB")
                assert_canvas_text(image, glyphs, 261, 54, f"PG {page}/{total}", centered=True)
                return image

            def save(project=path):
                message = "Tracks Saved " + project.stem
                count = trial.log.read_text().count(message)
                keys("ctrl+s")
                trial.wait(lambda: trial.log.read_text().count(message) > count, "save panel or SEQ edits")
                return project.read_bytes()

            with trial.launch("wp410-panels"):
                keys("ctrl+o", "4", *"panels", "return")
                trial.wait(lambda: "Tracks Opened PANELS" in trial.log.read_text(), "open mixed fixture")
                keys("e")
                dco = shot("juno-dco")
                keys("3")
                assert shot("juno-first-clamped") == dco
                for page in range(1, 6):
                    pager(f"juno-page-{page}", page, 5)
                    keys("9")
                pager("juno-last-clamped", 5, 5)
                keys(*(["3"] * 4))
                assert shot("juno-returned") == dco
                keys("c", "m", "9", "z", "k")
                vcf = pager("juno-vcf", 2, 5)
                assert_canvas_text(vcf, glyphs, 69, 54, "< DCO")
                assert_canvas_text(vcf, glyphs, 204, 54, "ENV >")
                juno = save()
                assert b"edit juno_range 1\n" in juno and b"base cutoff 0 60\n" in juno
                keys("a", "return", "k")
                assert b"point 0 1 70\n" in save()
                shot("juno-auto-curve")
                keys("4", *(["x"] * 16), "return", "m")
                assert b"point 0 1144 " in save()
                keys("8", "tab", "c", "tab", "k")
                assert b"point 0 1099 10\n" in save()
                keys("e", "tab", "return", "x", "escape", "tab")
                shot("juno-chooser-cancel")

                keys("g", "4", "return", "e", "m")
                pager("dx-algorithm", 1, 23)
                keys("9", "m", "c", "m")
                assert b"edit op1_ratio " not in save()
                keys("x", "z", "m")
                shot("dx-tone-fixed")
                keys("9", "m")
                shot("dx-eg")
                keys("9", "m")
                scaling = shot("dx-scaling")
                pager("dx-scaling-number", 4, 23)
                keys("9")
                assert shot("dx-op2-tone") != scaling
                keys("3")
                assert shot("dx-op1-scaling-restored") == scaling
                keys("f")
                scaling_first = shot("dx-scaling-first-card")
                keys("tab", *(["9"] * 19))
                output = shot("dx-output-strip")
                pager("dx-output-number", 23, 23)
                keys("9")
                assert shot("dx-last-clamped") == output
                keys("return")
                assert shot("dx-output-chooser") != output
                keys("escape", *(["3"] * 19), "tab")
                assert shot("dx-op1-scaling-returned") == scaling_first
                dx = save()
                assert b"edit dx_algorithm 20\n" in dx
                assert b"edit op1_mode 1\n" in dx and b"edit op1_hz 4401\n" in dx
                assert b"edit op1_t2 " in dx and b"edit op1_left_depth " in dx

                keys("tab", "return", "return", "tab")
                assert save() == dx
                keys("space", "7")
                shot("dx-reset-values")
                keys("escape")
                assert save() == dx
                keys("7", "return")
                reset = save()
                assert b"edit dx_algorithm " not in reset and b"edit op1_" not in reset
                assert b"edit juno_range 1\n" in reset
                keys("ctrl+z")
                assert save() == dx
                keys("ctrl+y")
                assert save() == reset
                keys("space", "ctrl+o", "4", *"clear", "return")
                trial.wait(lambda: "Tracks Opened CLEAR" in trial.log.read_text(), "open Clear fixture")
                keys("p")
                original_length = save(clear)
                keys("k")
                longer = save(clear)
                before = b'pattern 6 32 3 2 "Edit Bass"\n'
                after = b'pattern 6 48 3 2 "Edit Bass"\n'
                assert before in original_length and longer == original_length.replace(before, after, 1)
                keys("n")
                assert save(clear) == original_length
                keys("n")  # The last note would be lost at 16 steps.
                assert save(clear) == original_length
                keys("q")
                keys("k", "m")
                assert b"note 375 54000 60 90\n" in save(clear)
                keys("n", "b")
                assert b"note 375 24000 60 90\n" in save(clear)
                first_bar = shot("poly-pitch-page-origin")
                keys("ctrl+3")
                assert shot("poly-pitch-page-up") != first_bar
                keys("ctrl+9")
                assert shot("poly-pitch-page-restored") == first_bar
                keys(*(["ctrl+3"] * 7))
                endpoint = shot("poly-pitch-high")
                keys("ctrl+3")
                assert shot("poly-pitch-high-clamped") == endpoint
                keys(*(["ctrl+9"] * 12))
                endpoint = shot("poly-pitch-low")
                keys("ctrl+9")
                assert shot("poly-pitch-low-clamped") == endpoint
                keys(*(["ctrl+3"] * 5))
                keys("9", *(["c"] * 15), "k")
                assert b"note 744100 23900 60 90\n" in save(clear)
                keys("n")
                assert b"note 744100 1 60 90\n" in save(clear)
                keys("m", "6", "6", "6", "m")
                assert b"note 744101 6001 60 90\n" in save(clear)
                for kit, total in kits.items():
                    keys("ctrl+o", "4", *f"kit{kit[0]}", "return")
                    trial.wait(lambda: f"Tracks Opened KIT{kit[0]}" in trial.log.read_text(), f"open {kit}")
                    keys("g", "2", "return", "e")
                    for page in range(1, total + 1):
                        image = pager(f"{kit}-page-{page}", page, total)
                        if kit == "6w6" and page in (4, 5):
                            assert_canvas_text(image, glyphs, 58, 60, "< Kick")
                            assert_canvas_text(image, glyphs, 199, 60, "Closed H >")
                            assert_canvas_text(image, glyphs, 119, 78, "2 Snare", centered=True)
                        keys("9")
                    pager(f"{kit}-last-clamped", total, total)
                    keys("tab")
                    for page in range(total - 1, 0, -1):
                        keys("3")
                        pager(f"{kit}-strip-page-{page}", page, total)
                    keys("3", "tab")
                    assert shot(f"{kit}-returned") == (theme / f"{kit}-page-1.png").read_bytes()
                keys("ctrl+q")
    print(f"Native ENG pager, AMY controls, AUTO, persistence and live reset passed in both palettes. {root}")


if __name__ == "__main__":
    main()
