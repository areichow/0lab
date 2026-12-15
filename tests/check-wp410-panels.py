#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise both AMY families, lane jumps, and live scoped reset through SDL."""

import argparse
import os
from pathlib import Path
import runpy
import shutil
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    directory = Path(__file__).resolve().parent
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
            clear = path.with_name("CLEAR.ztrack")
            shutil.copyfile(fixtures / clear.name, clear)
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}"))
            keys = trial.keys

            def shot(label):
                return source["ROUTING"]["screenshot"](trial, label)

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
                keys("c", "m", "9", "z", "k")
                shot("juno-vcf")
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
                shot("dx-algorithm")
                keys("9", "m", "c", "m")
                assert b"edit op1_ratio " not in save()
                keys("x", "z", "m")
                shot("dx-tone-fixed")
                keys("9", "m")
                shot("dx-eg")
                keys("9", "m")
                scaling = shot("dx-scaling")
                keys("9")
                assert shot("dx-op2-tone") != scaling
                keys("3")
                assert shot("dx-op1-scaling-restored") == scaling
                keys("f")
                scaling_first = shot("dx-scaling-first-card")
                keys("tab", *(["9"] * 19))
                output = shot("dx-output-strip")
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
                keys("ctrl+q")
    print(f"Juno and DX-7 SDL panels, authored AUTO, persistence and live reset passed in both palettes. {root}")


if __name__ == "__main__":
    main()
