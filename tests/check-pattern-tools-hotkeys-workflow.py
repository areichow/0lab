#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify SEQ/PAT Ctrl+D Double Pattern and Ctrl+H Halve Pattern hotkeys."""
import argparse
from io import BytesIO
import os
from pathlib import Path
import pty
import re
import runpy
import struct
import tempfile
import time
import tty

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))
WP57 = runpy.run_path(str(TESTS / "check-wp57-workflow.py"))


def pattern_header(text: str, name: str):
    match = re.search(rf'^pattern (\d+) (\d+) (\d+) (\d+) "{re.escape(name)}"$', text, re.M)
    assert match, f"pattern {name!r} missing"
    return tuple(int(value) for value in match.groups())


def exercise_palette(root: Path, binary: str, dark: bool):
    palette_name = "dark" if dark else "light"
    sub = root / palette_name
    sub.mkdir(parents=True, exist_ok=True)
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        os.set_blocking(master, False)
        keyboard = WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c")
        with keyboard:
            trial = WORKFLOW["Trial"](sub, binary, keyboard, None, "")
            conf = trial.home / ".0lab.conf"
            conf.write_text(
                "[application]\n"
                f"theme={'default' if dark else 'user'}\n"
                "[external]\n"
                "midi_in=no\n"
                "midi_out=yes\n"
                "usb_audio=no\n"
                "encoder=no\n"
                "source=\n"
                f"destination={os.ttyname(slave)}\n"
                "audio_sink=\n"
                "encoder_bus=/dev/i2c-1\n"
                + WORKFLOW["theme_section"](dark)
            )
            project = trial.root / "data/0lab/tracks/WP57.0tr"
            WP57["seed_project"](project, os.ttyname(slave))

            def shot(label: str) -> bytes:
                raw = ROUTING["screenshot"](trial, f"{label}-{palette_name}")
                assert Image.open(BytesIO(raw)).size == (320, 170)
                return raw

            def save() -> str:
                count = trial.log.read_text().count("Tracks Saved WP57")
                trial.keys("ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP57") > count, "save WP57")
                return project.read_text()

            def doubled_notes(notes: list[str], steps: int) -> list[str]:
                end = steps * 24000
                result = list(notes)
                for row in notes:
                    _, start, duration, pitch, velocity = row.split()
                    result.append(
                        f"note {int(start) + end} {duration} {pitch} {velocity}"
                    )
                return result

            with trial.launch(f"pattern-hotkeys-{palette_name}"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
                trial.keys("ctrl+o", "4", *"wp57", "return")
                trial.wait(lambda: "Tracks Opened WP57" in trial.log.read_text(), "open WP57 fixture")
                baseline = save()
                orig_poly = WP57["pattern_block"](baseline, "Poly64")
                orig_keep = WP57["pattern_block"](baseline, "Keep")
                assert len(orig_poly) == 4
                assert pattern_header(baseline, "Poly64")[:2] == (1, 64)
                expected_doubled = doubled_notes(orig_poly, 64)

                # --- SEQ Ctrl+D / Ctrl+H with confirmation cancel, confirm, undo/redo ---
                seq_before = shot("seq-before")
                trial.keys("ctrl+d")
                doubled = save()
                assert pattern_header(doubled, "Poly64")[:2] == (1, 128), pattern_header(doubled, "Poly64")
                assert WP57["pattern_block"](doubled, "Poly64") == expected_doubled
                assert WP57["pattern_block"](doubled, "Keep") == orig_keep, "Sibling pattern changed on SEQ Double"
                assert shot("seq-doubled") != seq_before

                trial.keys("ctrl+h")
                time.sleep(0.08)
                halve_dialog = shot("seq-halve-dialog")
                assert halve_dialog != shot("seq-doubled"), "Ctrl+H must open the Halve confirmation dialog"
                # Underlying modal blocks Ctrl+D/H: cancellation leaves the doubled pattern unchanged.
                trial.keys("ctrl+d", "ctrl+h")
                time.sleep(0.08)
                trial.keys("escape")
                time.sleep(0.08)
                assert save() == doubled, "Cancelled SEQ Halve or modal Ctrl+D mutated the pattern"

                trial.keys("ctrl+h")
                time.sleep(0.08)
                trial.keys("return")
                time.sleep(0.08)
                assert save() == baseline, "Confirmed SEQ Halve must restore the original 64-step pattern"

                trial.keys("ctrl+z")
                time.sleep(0.08)
                assert save() == doubled, "Ctrl+Z must undo SEQ Halve"
                trial.keys("ctrl+y")
                time.sleep(0.08)
                assert save() == baseline, "Ctrl+Y must redo SEQ Halve"

                # Full-pattern semantics match SEQ Tools even while a V scope is active.
                trial.keys("v")
                trial.keys("ctrl+d")
                assert pattern_header(save(), "Poly64")[:2] == (1, 128)
                trial.keys("escape")
                trial.keys("ctrl+z")
                assert save() == baseline, "Ctrl+Z must undo scoped SEQ Double"

                # --- PAT Ctrl+D / Ctrl+H ---
                trial.keys("p")
                time.sleep(0.08)
                pat_before = shot("pat-before")
                trial.keys("ctrl+d")
                doubled_pat = save()
                assert pattern_header(doubled_pat, "Poly64")[:2] == (1, 128)
                assert WP57["pattern_block"](doubled_pat, "Poly64") == expected_doubled
                assert WP57["pattern_block"](doubled_pat, "Keep") == orig_keep, "Sibling pattern changed on PAT Double"
                assert shot("pat-doubled") != pat_before

                trial.keys("ctrl+h")
                time.sleep(0.08)
                assert shot("pat-halve-dialog") != shot("pat-doubled"), "PAT Ctrl+H must open confirmation"
                trial.keys("escape")
                time.sleep(0.08)
                assert save() == doubled_pat, "Cancelled PAT Halve mutated the pattern"

                trial.keys("ctrl+h")
                time.sleep(0.08)
                trial.keys("return")
                time.sleep(0.08)
                assert save() == baseline, "Confirmed PAT Halve must restore the original pattern"
                trial.keys("ctrl+z")
                time.sleep(0.08)
                assert save() == doubled_pat, "Ctrl+Z must undo PAT Halve"
                trial.keys("ctrl+y")
                time.sleep(0.08)
                assert save() == baseline, "Ctrl+Y must redo PAT Halve"

                # --- No leak into SEQ Tools overlay or other screens ---
                trial.keys("q", "8")
                time.sleep(0.08)
                trial.keys("ctrl+d", "ctrl+h")
                time.sleep(0.08)
                trial.keys("escape")
                time.sleep(0.08)
                assert save() == baseline, "SEQ Tools overlay must ignore Ctrl+D/H"

                trial.keys("t")
                trial.keys("ctrl+d", "ctrl+h")
                time.sleep(0.08)
                assert save() == baseline, "TRACKS must ignore Ctrl+D/H"

                trial.keys("ctrl+q")
    finally:
        os.close(master)
        os.close(slave)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default="build/linux-x86-64/Debug/0lab")
    args = parser.parse_args()
    binary = Path(args.binary).resolve()
    assert binary.exists(), binary
    with tempfile.TemporaryDirectory(prefix="pattern-hotkeys-") as tmp:
        root = Path(tmp)
        exercise_palette(root, binary, True)
        exercise_palette(root, binary, False)
    print("Pattern Double/Halve hotkeys (SEQ/PAT, both palettes) passed")


if __name__ == "__main__":
    main()
