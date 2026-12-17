#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Capture the 0lab desktop simulator at 320×170 in both palettes."""
import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import runpy
import shutil
import struct
import tempfile
import time

REPO = Path(__file__).resolve().parents[1]
TESTS = REPO / "tests"


def capture_gallery(trial, screenshot):
    keys = trial.keys

    def shot(name, *sequence):
        if sequence:
            keys(*sequence)
        screenshot(trial, name)

    def event(symbol, modifiers, state):
        os.write(trial.keyboard.fd, struct.pack("=IHH", symbol, modifiers, state))
        time.sleep(.1)

    @contextmanager
    def held(symbol, modifiers):
        event(symbol, modifiers, 0)
        try:
            yield
        finally:
            event(symbol, 0, 1)

    projects = trial.root / "data/0lab/tracks"
    projects.mkdir(parents=True)
    shutil.copyfile(REPO / "assets/projects/templates/Groove.0tr", projects / "GROOVE.0tr")
    trial.wavs.mkdir()
    shutil.copyfile(REPO / "docs/audio/filter-sweep.wav", trial.wavs / "Filter Sweep.wav")

    with trial.launch("gallery"):
        keys("ctrl+o", "4", *"groove", "return")
        trial.wait(lambda: "Tracks Opened GROOVE" in trial.log.read_text(), "open Groove")
        shot("seq-mono")
        shot("pat", "p")
        shot("eng-synth", "e")
        shot("eng-category", "tab", "return")
        keys("escape", "tab")
        shot("eng-instrument", "4")
        keys("escape")
        shot("auto", "a")
        shot("auto-parameter", "4")
        keys("escape")
        shot("fx-slots", "r")
        shot("fx-browser", "5")
        keys("escape")
        shot("fx-macros", "9")
        shot("fx-midi", "9")
        shot("tracks", "t")
        shot("mixer", "i")
        shot("song", "s")
        shot("files-projects", "o")
        shot("files-templates", "6")
        shot("files-wav", "7")
        shot("setup", "u")
        shot("seq-poly", "g", "2", "q")
        shot("play-keys", "l")
        keys("escape")
        shot("time-transport", "w")
        keys("escape")
        shot("go", "g")
        keys("escape")
        with held(0x400000E1, 1):  # SDL left Shift
            shot("shift-keyboard")
        with held(0x400000E2, 0x100):  # SDL left Alt
            shot("alt-performance")
        keys("escape")
        shot("clear-step", "ctrl+backspace")
        keys("escape")
        shot("quantize", "v", "4")
        keys("escape", "escape")
        shot("seq-drums", "g", "3", "q")
        shot("eng-drums", "e")
        shot("play-pads", "l", "8")
        keys("escape", "o", "4")
        shot("project-name")
        keys("escape", "t", "4")
        shot("track-type")
        keys("escape", "o", "tab")
        shot("confirm-delete", "backspace")
        keys("escape")
        event(0x4000003A, 0, 0)  # SDL F1
        event(0x4000003A, 0, 1)
        shot("help")
        keys("escape", "ctrl+q")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", nargs="?", type=Path,
                        default=REPO / "build/linux-x86-64/Debug/0lab")
    parser.add_argument("--output", type=Path, default=REPO / "screenshot/current")
    args = parser.parse_args()
    binary = args.binary.resolve()
    if not binary.is_file() or not os.access(binary, os.X_OK):
        parser.error(f"Build the Linux desktop simulator first: {binary}")

    helpers = runpy.run_path(str(TESTS / "check-external-midi.py"))
    workflow = helpers["WORKFLOW"]
    os.environ.pop("DISPLAY", None)
    with tempfile.TemporaryDirectory(prefix="0lab-screenshots-") as directory:
        scratch = Path(directory)
        os.environ["XDG_CACHE_HOME"] = str(scratch / "cache")
        for palette in ("dark", "light"):
            root = scratch / palette
            root.mkdir()
            with workflow["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
                trial = workflow["Trial"](root, binary, keyboard, None, "")
                config = trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(palette == 'dark')}")
                trial.config.write_text(config)
                capture_gallery(trial, helpers["screenshot"])

        for palette in ("dark", "light"):
            destination = args.output / palette
            destination.mkdir(parents=True, exist_ok=True)
            for image in sorted((scratch / palette).glob("*.png")):
                shutil.copyfile(image, destination / image.name)
    print(f"Captured both palettes in {args.output}")


if __name__ == "__main__":
    main()
