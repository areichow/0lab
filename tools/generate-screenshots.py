#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Capture the 0lab desktop simulator at 320×170."""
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


def default_binary():
    candidates = [
        REPO / "build/linux-x86-64/Release/0lab",
        REPO / "build/linux-x86-64/Debug/0lab",
    ]
    existing = [path for path in candidates if path.is_file() and os.access(path, os.X_OK)]
    if existing:
        return max(existing, key=lambda path: path.stat().st_mtime)
    return candidates[0]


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

    monitor_fixture = runpy.run_path(str(TESTS / "generate-wp514-fixtures.py"))
    (projects / "MONITOR.0tr").write_text(monitor_fixture["project"]())

    midi = trial.root / "data/0lab/midi"
    midi.mkdir()
    patterns = runpy.run_path(str(TESTS / "generate-wp516-fixtures.py"))["midi_files"]()
    for name, content in patterns.items():
        (midi / name).write_bytes(content)

    with trial.launch("gallery"):
        keys("ctrl+shift+o", *"groove", "return")
        trial.wait(lambda: "Tracks Opened GROOVE" in trial.log.read_text(), "open Groove")
        shot("seq-mono")
        shot("pat", "p")
        shot("eng-synth", "e")
        shot("patch-manager", "ctrl+p")
        keys("escape")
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
        shot("files-projects", "ctrl+o")
        shot("files-templates", "c")
        shot("files-wav", "c")
        shot("files-midi", "c", "tab")
        shot("midi-import", "return", "return")
        keys("escape")
        shot("setup", "u")
        shot("setup-i2c-devices", *(["x"] * 7), "return")
        keys("escape")
        shot("setup-seq-settings", *(["x"] * 4), "return")
        keys("escape")
        shot("setup-midi-log", "x")
        shot("about", "x", "return")
        keys("escape")
        shot("map-manager", "ctrl+m")
        shot("map-manager-add", "7")
        keys("escape", "escape")
        shot("seq-poly", "g", "2", "q")
        shot("seq-parameters", "tab", "return")
        shot("seq-bar", "escape", "tab", "return")
        keys("escape", "tab")
        shot("seq-tools", "8")
        shot("seq-copy-settings", "end", "return")
        keys("escape")
        shot("play-keys", "l")
        shot("play-velocity", "tab", "c")
        shot("play-velocity-entry", "return", "4", "2")
        keys("escape", "tab")
        keys("escape")
        shot("time-transport", "w")
        keys("escape")
        shot("go", "g")
        keys("escape")
        with held(0x400000E1, 1):  # SDL left Shift
            shot("shift-keyboard")
            event(ord("7"), 1, 0)
            event(ord("7"), 1, 1)
            shot("shift-keyboard-compact")
            event(ord("7"), 1, 0)
            event(ord("7"), 1, 1)
        with held(0x400000E2, 0x100):  # SDL left Alt
            shot("alt-performance")
        keys("escape")
        shot("clear-step", "ctrl+backspace")
        keys("escape")
        shot("quantize", "v", "4")
        keys("escape", "escape")
        shot("seq-drums", "g", "3", "q")
        with held(0x400000E1, 1):  # SDL left Shift
            shot("shift-drums")
        shot("eng-drums", "e")
        shot("play-pads", "l")
        shot("play-pads-no-macros", "8")
        keys("escape", "ctrl+shift+o")
        shot("project-name")
        keys("escape", "t", "4")
        shot("track-type")
        keys("x", "x", "x", "x", "return", *"backing", "return")
        keys("e")
        shot("eng-audio")
        keys("ctrl+z", "ctrl+o", "tab")
        shot("confirm-delete", "backspace")
        keys("escape")
        event(0x4000003A, 0, 0)  # SDL F1
        event(0x4000003A, 0, 1)
        shot("help")
        keys("escape", "ctrl+shift+o", *"monitor", "return")
        trial.wait(lambda: "Tracks Opened MONITOR" in trial.log.read_text(), "open MIDI Log fixture")
        keys("space", "q", "ctrl+l")
        time.sleep(1)
        shot("midi-log", "4")
        keys("escape", "space", "ctrl+q")

    with trial.launch("pcm"):
        keys("t", "4", *(["x"] * 5), "return", *"kit", "return", "e", "5")
        keys("ctrl+p", "return", "escape", "tab", "return", *(["9"] * 12), *(["f"] * 4))
        screenshot(trial, "eng-sample-pages")
        keys("return", "tab")
        screenshot(trial, "eng-pcm")
        keys("9", "9", "9", "x", "x", "x", "c", "m")
        screenshot(trial, "eng-pcm-time")
        keys("9", "f", "f", "f", "z", "m", "c", "m", "m", "m", "x", "m", "x", "k", "x", "k", "k")
        screenshot(trial, "eng-pcm-lfo")
        keys("ctrl+q", "return")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", nargs="?", type=Path,
                        default=default_binary())
    parser.add_argument("--output", type=Path, default=REPO / "screenshot")
    args = parser.parse_args()
    binary = args.binary.resolve()
    if not binary.is_file() or not os.access(binary, os.X_OK):
        parser.error(f"Build the Linux desktop simulator first: {binary}")
    print(f"Using desktop simulator: {binary}")

    helpers = runpy.run_path(str(TESTS / "check-external-midi.py"))
    workflow = helpers["WORKFLOW"]
    os.environ.pop("DISPLAY", None)
    with tempfile.TemporaryDirectory(prefix="0lab-screenshots-") as directory:
        scratch = Path(directory)
        os.environ["XDG_CACHE_HOME"] = str(scratch / "cache")
        root = scratch / "gallery"
        root.mkdir()
        with workflow["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = workflow["Trial"](root, binary, keyboard, None, "")
            capture_gallery(trial, helpers["screenshot"])

        args.output.mkdir(parents=True, exist_ok=True)
        for image in sorted(root.glob("*.png")):
            shutil.copyfile(image, args.output / image.name)
    print(f"Captured screenshots in {args.output}")


if __name__ == "__main__":
    main()
