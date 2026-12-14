#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise WP 4.9 through real SDL input, chrome pixels and saved projects."""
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


def fixture(path, lv2_uri=None):
    if path.exists():
        raise FileExistsError(path)
    PHASE4["mixed_project"](path)
    original = path.read_bytes().replace(b'part 1 0 1 6 1', b'part 1 0 0 1 1').replace(
        b'pattern 1 16 2 0 "Live Bass"\ntiming 0 0\n',
        b'pattern 1 32 4 2 "Live Bass"\ntiming 0 0\n'
        b'note 0 24000 60 90\nnote 0 24000 64 90\n').replace(
            b'note 0 72000 36 95\nnote 192000 72000 43 90\n',
            b'note 24000 72000 36 95\nnote 192000 72000 43 90\npoint 0 1 58\npoint 5000 1025 72\n')
    if lv2_uri:
        original = original.replace(PHASE4["SAMPLER"].encode(), lv2_uri.encode(), 1)
        first = original.index(b"plugin 0 0 1 1\n")
        end = original.index(b"\nfx 2 0 ", first) + 1
        original = original[:first] + b"plugin 0 0 0 0\n" + original[end:]
    path.write_bytes(original)


def exercise(trial, dark, lv2_uri):
    path = trial.root / "data/zeroacid/tracks/REFINE.ztrack"
    fixture(path, lv2_uri)
    keys = trial.keys
    peach = (244, 162, 126) if dark else (194, 65, 12)
    mint = (53, 201, 154) if dark else (24, 160, 88)
    red = (239, 68, 68) if dark else (208, 48, 80)

    def shot(label):
        return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

    def peek(label):
        return shot(label).crop((0, 18, 320, 154)).tobytes()

    def pagers(label):
        frame = shot(label)
        return tuple(any(frame.getpixel((x, y)) == peach for x in columns for y in range(157, 167))
                     for columns in (range(2, 18), range(307, 318)))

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
        assert pagers("first-bar") == (False, True)
        keys("9")
        assert pagers("last-bar") == (True, False)
        keys("9", "3")
        assert pagers("returned-bar") == (False, True)

        keys("backspace")
        cleared = save()
        assert b"note 0 24000 60 90\n" not in cleared and b"note 0 24000 64 90\n" in cleared
        assert b"point 0 1 58\n" not in cleared and b"point 5000 1025 72\n" not in cleared
        keys("ctrl+z")
        assert save() == initial
        keys("v")
        beat = peek("beat-scope")
        keys("backspace")
        assert peek("beat-clear") != beat
        keys("escape", "v", "v", "v")
        assert save() == initial
        keys("ctrl+backspace", "x", "c", "escape", "backspace")
        notes_only = save()
        assert b"note 0 24000 60 90\n" not in notes_only and b"point 0 1 58\n" in notes_only
        keys("ctrl+z", "ctrl+backspace", "x", "c", "escape")
        assert save() == initial
        keys("ctrl+backspace")
        dialog = peek("clear-options")
        keys("space")
        assert peek("clear-owns-space") == dialog
        keys("c", "escape")  # Remember Notes Off, cancel the project edit.
        assert save() == initial
        keys("backspace")
        points_only = save()
        assert b"note 0 24000 60 90\n" in points_only and b"point 0 1 58\n" not in points_only
        keys("ctrl+z")
        assert save() == initial
        keys("space", "ctrl+backspace", "c", "return", "ctrl+s")
        trial.wait(lambda: path.read_bytes() == cleared, "one confirmed live clear")
        keys("ctrl+z")
        assert save() == initial
        keys("ctrl+y")
        assert save() == cleared
        keys("space")
        open_project()
        assert save() == cleared

        keys("e")
        first_eng = peek("native-card")
        keys("tab", "return")
        eng_options = peek("native-chooser")
        assert eng_options != first_eng
        keys("escape", "tab")
        assert peek("native-chooser-cancelled") == first_eng
        keys("a")
        curve = peek("eng-to-auto")
        keys("4")
        chooser = peek("auto-chooser")
        keys("x", "x")
        assert peek("auto-staged") != chooser
        keys("escape")
        assert peek("auto-chooser-cancelled") == curve
        assert save() == cleared
        keys("tab", "return", "x", "return")
        assert peek("auto-selected") != curve and save() == cleared
        keys("q", "l")
        assert shot("chromatic-c").getpixel((6, 108)) == mint
        keys("5")
        sharp = shot("chromatic-c-sharp")
        assert sharp.getpixel((6, 64)) == mint and sharp.getpixel((6, 108)) != mint
        keys("4")
        minor = shot("minor-roots")
        assert all(minor.getpixel(position) == mint for position in ((6, 108), (223, 108), (161, 64)))
        keys("escape", "g", "2", "return", "q")
        drums = shot("drum-grid")
        assert drums.getpixel((36 + 4 * 17 + 3, 53)) != drums.getpixel((36 + 5 * 17 + 3, 53))
        assert drums.getpixel((39, 53)) == peach
        keys("l")
        assert pagers("drum-play") == (False, False)

        keys("escape", "g", "5", "return", "e")
        first_frame = shot("lv2-first")
        first = first_frame.crop((0, 18, 320, 154)).tobytes()
        category = (125, 21, 255, 32)
        assert pagers("first-bank") == (False, True)
        keys("9", "9", "9", "9")
        assert shot("lv2-across-groups").crop(category).tobytes() != first_frame.crop(category).tobytes()
        keys("3", "3", "3", "3")
        assert peek("lv2-back-to-first") == first
        keys("tab", "return")
        stationary = peek("category-open")
        keys("x", "x")
        assert peek("category-moved") != stationary
        keys("escape", "tab")
        assert peek("category-cancel") == first
        keys("tab", "return", "x", "return", "tab")
        chosen = shot("category-chosen").crop(category).tobytes()
        assert chosen != first_frame.crop(category).tobytes()
        keys("tab", "z", "c", "tab")
        assert shot("category-z-c").crop(category).tobytes() == chosen
        keys(*(["9"] * 64))
        assert pagers("last-bank") == (True, False)
        assert save() == cleared

        keys("space", "ctrl+r")
        time.sleep(.25)
        assert shot("master-recording").getpixel((296, 3)) == red
        keys("ctrl+r")
        trial.wait(trial.recording_ready, "finalized master WAV")
        assert shot("master-stopped").getpixel((296, 3)) != red
        keys("space", "ctrl+q")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", nargs="?", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--fixture", type=Path, help="write the WP 4.9 hardware project and exit")
    parser.add_argument("--results", type=Path)
    parser.add_argument("--lv2-uri", help="Use an installed, grouped LV2 instrument instead of samplv1")
    args = parser.parse_args()
    if args.fixture:
        fixture(args.fixture, args.lv2_uri)
        return
    if not args.binary:
        parser.error("binary is required unless generating the fixture")
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-wp49-"))
    results.mkdir(parents=True, exist_ok=True)
    for dark in (True, False):
        root = results / ("dark" if dark else "light")
        root.mkdir()
        with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](root, args.binary, keyboard, None, "")
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}"))
            exercise(trial, dark, args.lv2_uri)
    print(f"WP 4.9 chrome, pagers, LV2 categories, musical highlights and undoable deletion passed: {results}")


if __name__ == "__main__":
    main()
