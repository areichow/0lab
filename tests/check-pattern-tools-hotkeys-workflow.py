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


def exercise(root: Path, binary: str):
    sub = root / "default"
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
                "theme=default\n"
                "[external]\n"
                "midi_in=no\n"
                "midi_out=yes\n"
                "usb_audio=no\n"
                "encoder=no\n"
                "source=\n"
                f"destination={os.ttyname(slave)}\n"
                "audio_sink=\n"
                "encoder_bus=/dev/i2c-1\n"
            )
            project = trial.root / "data/0lab/tracks/WP57.0tr"
            WP57["seed_project"](project, os.ttyname(slave))

            def shot(label: str) -> bytes:
                raw = ROUTING["screenshot"](trial, label)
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

            with trial.launch("pattern-hotkeys"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
                trial.keys("ctrl+shift+o", *"wp57", "return")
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
                seq_doubled = shot("seq-doubled")
                assert seq_doubled != seq_before

                trial.keys("ctrl+h")
                time.sleep(0.08)
                halve_dialog = shot("seq-halve-dialog")
                assert halve_dialog != seq_doubled, "Ctrl+H must open the Halve confirmation dialog"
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
                pat_doubled = shot("pat-doubled")
                assert pat_doubled != pat_before

                trial.keys("ctrl+h")
                time.sleep(0.08)
                assert shot("pat-halve-dialog") != pat_doubled, "PAT Ctrl+H must open confirmation"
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

            with trial.launch("seq-editing"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
                trial.keys("ctrl+shift+o", *"wp57", "return")
                trial.wait(lambda: "Tracks Opened WP57" in trial.log.read_text(), "open WP57 fixture")
                baseline = save()
                # SEQ header edits and bar jumps must reach the model through normal input.
                keys = trial.keys
                keys("tab", "return", "x", "return", "k")
                assert "note 6000 24000 60 110" in save()
                keys("n", "6", "k")
                # Coarse pitch moves only the focused chord tone, even after it changes rows.
                original = "note 6000 24000 60 100"
                assert save() == baseline.replace(original, "note 6000 24000 72 100")
                keys("n")
                assert save() == baseline, "K then N must restore the original poly pitch"
                keys("n")
                assert save() == baseline.replace(original, "note 6000 24000 48 100")
                keys("k", "m")
                assert save() == baseline.replace(original, "note 6000 24000 61 100")
                keys("b", "c", "return")
                seq_before = shot("bar-dialog")
                keys("5", "return")
                assert shot("invalid-bar") == seq_before, "Bar 5 is outside this four-bar pattern"
                keys("2", "return", "c", "tab", "return", "f", "f", "return", "k", "m", "x",
                     "return", "return")
                inserted = WP57["pattern_block"](save(), "Poly64")
                assert "note 408000 54000 60 100" in inserted, inserted
                assert "note 432000 54000 60 100" in inserted, inserted
                keys("ctrl+z", "ctrl+z")
                assert save() == baseline
                keys("2", "k")
                assert "note 0 1 36 120" in save()
                keys("n", "1", "4", "6", "6", "6", "6", "6", "6", "k")
                assert "note 6000 24000 60 110" in save()
                keys("n", "4")
                assert save() == baseline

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
        exercise(root, binary)
    print("Pattern Double/Halve hotkeys (SEQ/PAT) passed")


if __name__ == "__main__":
    main()
