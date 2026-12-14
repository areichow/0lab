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
            shutil.copyfile(root / "fixtures/data/zeroacid/tracks/MIXED.ztrack", path)
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}"))
            keys = trial.keys

            def shot(label):
                return source["ROUTING"]["screenshot"](trial, label)

            def save():
                count = trial.log.read_text().count("Tracks Saved PANELS")
                keys("ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved PANELS") > count, "save panel edits")
                return path.read_bytes()

            with trial.launch("wp410-panels"):
                keys("ctrl+o", "4", *"panels", "return")
                trial.wait(lambda: "Tracks Opened PANELS" in trial.log.read_text(), "open mixed fixture")
                keys("e")
                shot("juno-dco")
                keys("c", "m", "tab", "c", "tab", "k")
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
                keys("tab", "c", "tab", "m", "c", "m")
                assert b"edit op1_ratio " not in save()
                keys("x", "z", "m")
                shot("dx-tone-fixed")
                keys("9", "m")
                shot("dx-eg")
                keys("9", "m")
                shot("dx-scaling")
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
                keys("space", "ctrl+q")
    print(f"Juno and DX-7 SDL panels, authored AUTO, persistence and live reset passed in both palettes. {root}")


if __name__ == "__main__":
    main()
