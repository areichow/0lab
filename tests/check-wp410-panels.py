#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise both AMY families, lane jumps, and live scoped reset through SDL.

Panel navigation is driven end to end, but rendered output is not compared
pixel-for-pixel so typeface and layout experiments remain testable.
"""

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
            path = theme / "data/0lab/tracks/PANELS.0tr"
            path.parent.mkdir(parents=True, exist_ok=True)
            fixtures = root / "fixtures/data/0lab/tracks"
            shutil.copyfile(fixtures / "MIXED.0tr", path)
            kits = {"6w6": 11, "8w8": 18, "9w9": 21}
            for kit in kits:
                project = path.read_bytes().replace(b"track b drum 6w6 ", f"track b drum {kit} ".encode(), 1)
                path.with_name(f"KIT{kit[0]}.0tr").write_bytes(project)
            clear = path.with_name("CLEAR.0tr")
            shutil.copyfile(fixtures / clear.name, clear)
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}"))
            keys = trial.keys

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
                keys("3")
                for _ in range(5):
                    keys("9")
                keys(*(["3"] * 4))
                keys("c", "m", "9", "z", "k")
                juno = save()
                assert b"edit juno_range 1\n" in juno and b"base cutoff 0 60\n" in juno
                keys("a", "return", "k")
                assert b"point 0 1 70\n" in save()
                keys("4", *(["x"] * 16), "return", "m")
                assert b"point 0 1144 " in save()
                keys("8", "tab", "c", "tab", "k")
                assert b"point 0 1099 10\n" in save()
                keys("e", "tab", "return", "x", "escape", "tab")

                keys("g", "4", "return", "e", "m")
                keys("9", "m", "c", "m")
                assert b"edit op1_ratio " not in save()
                keys("x", "z", "m")
                keys("9", "m")
                keys("9", "m")
                keys("9")
                keys("3")
                keys("f")
                keys("tab", *(["9"] * 19))
                keys("9")
                keys("return")
                keys("escape", *(["3"] * 19), "tab")
                dx = save()
                assert b"edit dx_algorithm 20\n" in dx
                assert b"edit op1_mode 1\n" in dx and b"edit op1_hz 4401\n" in dx
                assert b"edit op1_t2 " in dx and b"edit op1_left_depth " in dx

                keys("tab", "return", "return", "tab")
                assert save() == dx
                keys("space", "7")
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
                keys("ctrl+3")
                keys("ctrl+9")
                keys(*(["ctrl+3"] * 7))
                keys("ctrl+3")
                keys(*(["ctrl+9"] * 12))
                keys("ctrl+9")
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
                    for _ in range(total):
                        keys("9")
                    keys("tab")
                    for _ in range(total - 1):
                        keys("3")
                    keys("3", "tab")
                keys("ctrl+q")
    print(f"Native ENG pager, AMY controls, AUTO, persistence and live reset passed in both palettes. {root}")


if __name__ == "__main__":
    main()
