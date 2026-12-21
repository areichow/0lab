#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise Patch Manager from the normal keyboard and raw MIDI input routes."""
import argparse
import os
from pathlib import Path
import pty
import runpy
import shutil
import tempfile
import time
import tty

TESTS = Path(__file__).resolve().parent
REPO = TESTS.parent
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))
SCREENSHOT = runpy.run_path(str(TESTS / "check-wp510-workflow.py"))["capture"]


def exercise(root, binary, light_capture):
    data = root / "data/0lab"
    tracks = data / "tracks"
    tracks.mkdir(parents=True)
    source = (REPO / "assets/projects/templates/Groove.0tr").read_bytes()
    source = source.replace(b"track a melody amy 31 ", b"track a melody amy 129 ", 1)
    project = tracks / "WP511.0tr"
    project.write_bytes(source)
    working = data / "patches/amy-dx7"
    rom = (REPO / "assets/patches/dx7/rom1a.syx").read_bytes()
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](root, str(binary), keyboard, None, os.ttyname(slave))
            keys = trial.keys
            with trial.launch("wp511"):
                keys("ctrl+o", "4", *"wp511", "return")
                trial.wait(lambda: "Tracks Opened WP511" in trial.log.read_text(), "DX7 project")
                keys("ctrl+s")
                trial.wait(lambda: "Tracks Saved WP511" in trial.log.read_text(), "normalize project")
                baseline = project.read_bytes()

                keys("q")
                seq = SCREENSHOT(trial, "seq-before-patches")
                keys("t")
                tracks_view = SCREENSHOT(trial, "tracks-before-patches")
                keys("ctrl+p", "q")
                assert SCREENSHOT(trial, "seq-after-patches") == seq
                keys("ctrl+p", "t")
                assert SCREENSHOT(trial, "tracks-after-patches") == tracks_view
                keys("ctrl+p", "ctrl+o", "4", *"wp511", "return")
                trial.wait(lambda: trial.log.read_text().count("Tracks Opened WP511") == 2, "open Files from Patch Manager")
                keys("w")
                time_view = SCREENSHOT(trial, "time-before-patches")
                keys("ctrl+p", "w")
                assert SCREENSHOT(trial, "time-after-patches") == time_view
                keys("w")

                keys("e", "ctrl+p")
                SCREENSHOT(trial, "patch-factory")
                keys("7", "5", "6")
                assert not working.exists(), "Factory operations must never create or delete user presets"
                keys("4", *"current", "return")
                current = working / "1.patch"
                trial.wait(current.is_file, "save current sound")
                assert b'name "current"' in current.read_bytes()
                keys("5", *("backspace",) * 7, *"renamed", "return")
                trial.wait(lambda: b'name "renamed"' in current.read_bytes(), "rename in place")
                keys("6", "return")
                duplicate = working / "2.patch"
                trial.wait(duplicate.is_file, "duplicate user preset")
                assert b'name "renamed Copy"' in duplicate.read_bytes()
                keys("7", "q", "t", "ctrl+p", "escape")
                assert duplicate.exists(), "Esc must cancel deletion"
                keys("7", "return")
                trial.wait(lambda: not duplicate.exists(), "confirm deletion")

                keys("4", *"renamed", "return")
                SCREENSHOT(trial, "patch-overwrite")
                stamp = current.stat().st_mtime_ns
                keys("escape")
                assert current.stat().st_mtime_ns == stamp, "Esc must cancel overwrite"
                keys("4", *"renamed", "return", "return")
                trial.wait(lambda: current.stat().st_mtime_ns != stamp, "confirm overwrite")

                keys("c", "c", "return", "return")
                SCREENSHOT(trial, "patch-import")
                keys("ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP511") == 2, "saved imported sound")
                imported = project.read_bytes()
                assert imported.startswith(b"ZEROACID TRACKS 17\n")
                for tag in (b"note ", b"pattern ", b"fx ", b"drum_port ", b"cc_route "):
                    select = lambda content: [line for line in content.split(b"\n") if line.startswith(tag)]
                    assert select(baseline) == select(imported), tag
                keys("ctrl+z", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP511") == 3, "single-step undo")
                assert project.read_bytes() == baseline
                keys("ctrl+y", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP511") == 4, "redo")
                assert project.read_bytes() == imported

                # MIDI bank with interleaved realtime status and a fragmented input.
                keys("c")
                for start in range(0, len(rom), 192):
                    os.write(master, rom[start:start + 192] + (b"\xf8" if start < 3900 else b""))
                    time.sleep(.006)
                time.sleep(.15)
                keys("return", "4", "return")
                trial.wait(duplicate.is_file, "save received MIDI voice")
                assert b'name "BRASS   1"' in duplicate.read_bytes()
                keys("8", "5", "return")
                single = data / "patches/dx7/voice.syx"
                trial.wait(single.is_file, "export single voice")
                assert len(single.read_bytes()) == 163 and sum(single.read_bytes()[6:-1]) % 128 == 0
                keys("8", "7", "return")
                bank = data / "patches/dx7/bank.syx"
                trial.wait(bank.is_file, "export bank")
                assert bank.read_bytes() == rom
                keys("ctrl+q")

            with trial.launch("reopen"):
                keys("ctrl+o", "4", *"wp511", "return")
                trial.wait(lambda: "Tracks Opened WP511" in trial.log.read_text(), "reopen v17")
                keys("ctrl+p", "ctrl+s")
                trial.wait(lambda: "Tracks Saved WP511" in trial.log.read_text(), "save reopened")
                assert project.read_bytes() == imported
                keys("ctrl+q")

            if light_capture:
                light = (REPO / "config/0lab.conf").read_text().split("# --- Example 2: Legacy Light theme ---", 1)[1]
                theme_lines = [row for row in light.splitlines() if row.startswith(("[theme]", "# [theme]")) or "=#" in row]
                trial.config.write_text("[application]\ntheme=user\n" + "\n".join(
                    row.removeprefix("# ") for row in theme_lines) + "\n")
                with trial.launch("light"):
                    keys("ctrl+o", "4", *"wp511", "return", "ctrl+p")
                    trial.wait(lambda: "Tracks Opened WP511" in trial.log.read_text(), "light palette project")
                    SCREENSHOT(trial, "patch-light")
                    keys("ctrl+q")
    finally:
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", nargs="?", type=Path, default=REPO / "build/linux-x86-64/Debug/0lab")
    parser.add_argument("--captures", type=Path)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wp511-") as directory:
        root = Path(directory)
        exercise(root, options.binary.resolve(), bool(options.captures))
        if options.captures:
            options.captures.mkdir(parents=True, exist_ok=True)
            for path in root.glob("patch-*.png"):
                shutil.copyfile(path, options.captures / path.name)
