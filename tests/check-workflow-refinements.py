#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise fast SEQ deletion through real SDL input and saved projects."""
import argparse
from io import BytesIO
import os
from pathlib import Path
import runpy
import tempfile
import time

from PIL import Image

TESTS = Path(__file__).resolve().parent
PHASE4 = runpy.run_path(str(TESTS / "check-phase4-workflow.py"))
ROUTING = PHASE4["ROUTING"]
WORKFLOW = PHASE4["WORKFLOW"]


def exercise(trial):
    path = trial.root / "data/zeroacid/tracks/REFINE.ztrack"
    PHASE4["mixed_project"](path)
    original = path.read_bytes().replace(b'part 1 0 1 6 1', b'part 1 0 0 1 1').replace(
        b'pattern 1 16 2 0 "Live Bass"\ntiming 0 0\n',
        b'pattern 1 32 4 2 "Live Bass"\ntiming 0 0\n'
        b'note 0 24000 60 90\nnote 0 24000 64 90\n').replace(
            b'note 0 72000 36 95\nnote 192000 72000 43 90\n',
            b'note 24000 72000 36 95\nnote 192000 72000 43 90\npoint 0 1 58\npoint 5000 1025 72\n')
    path.write_bytes(original)
    keys = trial.keys
    def shot(label):
        return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

    def peek(label):
        return shot(label).crop((0, 18, 320, 154)).tobytes()

    def open_project():
        count = trial.log.read_text().count("Tracks Opened REFINE")
        keys("ctrl+o", "4", *"refine", "return")
        trial.wait(lambda: trial.log.read_text().count("Tracks Opened REFINE") > count, "open fixture")

    def save():
        count = trial.log.read_text().count("Tracks Saved REFINE")
        keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved REFINE") > count, "save fixture")
        return path.read_bytes()

    with trial.launch("refinements"):
        open_project()
        initial = save()
        assert b"point 0 1 58\n" in initial and b"point 5000 1025 72\n" in initial
        keys("backspace")
        time.sleep(.32)
        cleared = save()
        assert b"note 0 24000 60 90\n" not in cleared and b"note 0 24000 64 90\n" in cleared
        assert b"point 0 1 58\n" not in cleared and b"point 5000 1025 72\n" not in cleared
        keys("ctrl+z")
        assert save() == initial
        keys("backspace", "backspace")
        dialog = peek("clear-options")
        keys("space")
        assert peek("clear-owns-space") == dialog
        keys("c", "escape")  # Remember Notes Off, cancel the project edit.
        assert save() == initial
        keys("backspace")
        time.sleep(.32)
        points_only = save()
        assert b"note 0 24000 60 90\n" in points_only and b"point 0 1 58\n" not in points_only
        keys("ctrl+z")
        assert save() == initial
        keys("space", "backspace", "backspace", "c", "return", "ctrl+s")
        trial.wait(lambda: path.read_bytes() == cleared, "one confirmed live clear")
        keys("ctrl+z")
        assert save() == initial
        keys("ctrl+y")
        assert save() == cleared
        keys("space")
        open_project()
        assert save() == cleared

        keys("ctrl+q")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-wp49-"))
    results.mkdir(parents=True, exist_ok=True)
    for dark in (True, False):
        root = results / ("dark" if dark else "light")
        root.mkdir()
        with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](root, args.binary, keyboard, None, "")
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}"))
            exercise(trial)
    print(f"WP 4.9 undoable deletion passed: {results}")


if __name__ == "__main__":
    main()
