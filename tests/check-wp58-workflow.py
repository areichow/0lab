#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.8 optional live input quantization via SDL in both palettes."""
import argparse
from io import BytesIO
import os
from pathlib import Path
import runpy
import struct
import tempfile
import time

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = ROUTING["WORKFLOW"]


def make_project(path: Path):
    ROUTING["old_project"](path)
    text = path.read_text()
    text = text.replace("note 0 1 36 115\n", "").replace("pattern 2 16 1 0", "pattern 2 16 0 0")
    path.write_text(text)


def parse_notes(text: str):
    return [tuple(map(int, row.split()[1:])) for row in text.splitlines() if row.startswith("note ")]


def exercise(trial, dark: bool):
    keys = trial.keys
    path = trial.root / "data/0lab/tracks/WP58.0tr"
    make_project(path)

    def shot(label: str):
        return ROUTING["screenshot"](trial, label)

    def save():
        count = trial.log.read_text().count("Tracks Saved WP58")
        keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP58") > count, "save WP58")
        return path.read_text()

    def time_focus(field: int, label: str):
        img = Image.open(BytesIO(shot(label))).convert("RGB")
        ink = (25, 158, 178) if dark else (1, 99, 149)
        border = (46, 56, 75) if dark else (203, 213, 225)
        assert [img.getpixel((8 + i % 3 * 102, 66 + i // 3 * 28)) for i in range(9)] == [
            ink if i == field else border for i in range(9)
        ], f"TIME focus mismatch for field {field}"

    def event(value: int, state: int, mod: int = 0):
        os.write(trial.keyboard.fd, struct.pack("=IHH", value, mod, state))
        time.sleep(0.08)

    with trial.launch("wp58"):
        # 1. Open legacy v10 fixture -> defaults to input_quantize 0 (OFF) and part_quantize 0 (INH).
        keys("ctrl+o", "4", *"wp58", "return")
        trial.wait(lambda: "Tracks Opened WP58" in trial.log.read_text(), "open WP58")
        initial = save()
        assert initial.startswith("ZEROACID TRACKS 15\n")
        assert "\ninput_quantize 0\n" in initial
        assert "\npart_quantize 0\n" in initial

        # 2. Open TIME [W], navigate to PRJ IN Q (field 6) & TRK IN Q (field 7) via Tab/steer.
        keys("w")
        time_focus(0, "time-bpm")
        keys("tab")
        time_focus(3, "time-metro")
        keys("tab")
        time_focus(6, "time-prj-in-q")
        # Cycle PRJ IN Q: OFF -> 1/8 -> 1/16 -> 1/16T -> 1/32
        keys("m", "m")  # 1/16 (value 2)
        saved_prj = save()
        assert "\ninput_quantize 2\n" in saved_prj, "PRJ IN Q should be 1/16 (2)"
        keys("c")
        time_focus(7, "time-trk-in-q")
        # Cycle TRK IN Q: INH -> OFF -> 1/8 -> 1/16 -> 1/16T -> 1/32
        keys("m", "m", "m", "m", "m")  # 1/32 (value 5)
        saved_trk = save()
        assert "\npart_quantize 5\n" in saved_trk, "TRK IN Q should be 1/32 (5)"
        keys("c")
        time_focus(8, "time-mode")
        keys("escape")

        # Undo/redo of track input quantize works cleanly.
        keys("ctrl+z")
        assert "\npart_quantize 0\n" in save(), "Undo should restore TRK IN Q to INH"
        keys("ctrl+y")
        assert "\npart_quantize 5\n" in save(), "Redo should restore TRK IN Q to 1/32"

        # Reset TRK IN Q back to INH so track inherits PRJ IN Q = 1/16 (24000 ticks).
        keys("w", "tab", "tab", "c", "m", "escape")
        saved_inh = save()
        assert "\ninput_quantize 2\n" in saved_inh and "\npart_quantize 0\n" in saved_inh

        if dark:
            # 3. Live PLAY [L] TAKE recording with 1/16 input quantize:
            #    Captured note start must snap to an exact multiple of LAB_STEP (24000),
            #    and duration must be >= LAB_STEP/8 (3000).
            keys("l")
            event(ord("0"), 0)
            time.sleep(0.35)
            event(ord("0"), 1)
            started = time.monotonic()
            keys("space")
            time.sleep(max(0.0, started + 0.30 - time.monotonic()))
            event(ord("s"), 0)
            time.sleep(0.18)
            event(ord("s"), 1)
            time.sleep(max(0.0, started + 2.20 - time.monotonic()))
            keys("space", "escape")
            take_text = save()
            notes = parse_notes(take_text)
            assert len(notes) >= 1, f"Expected captured TAKE note, got {notes}"
            start_tick, dur_tick, pitch, vel = notes[0]
            assert start_tick % 24000 == 0, f"Expected 1/16 quantized start tick, got {start_tick}"
            assert dur_tick >= 3000, f"Expected min gate >= 3000, got {dur_tick}"
            assert pitch == 50 and vel == 95, f"Unexpected pitch/vel: {notes[0]}"

            # 4. Switch PRJ IN Q to 1/16T (16000) and verify DUB snaps to 1/16T!
            keys("w", "tab", "tab", "m", "escape")
            assert "\ninput_quantize 3\n" in save()
            keys("q", "0", "space")
            time.sleep(0.25)
            keys("shift+a")  # live DUB note
            time.sleep(0.25)
            keys("space", "0")
            dub_text = save()
            dub_notes = parse_notes(dub_text)
            assert len(dub_notes) > len(notes), f"Expected DUB note added: {dub_notes}"
            new_note = dub_notes[-1]
            assert new_note[0] % 16000 == 0, f"Expected 1/16T (16000) snapped DUB start, got {new_note}"
            assert new_note[1] == 24000, f"Expected fixed step gate (24000) in DUB, got {new_note}"

        keys("ctrl+q")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-wp58-"))
    results.mkdir(parents=True, exist_ok=True)
    for dark in (True, False):
        root = results / ("dark" if dark else "light")
        root.mkdir()
        with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](root, args.binary, keyboard, None, "")
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}"))
            exercise(trial, dark)
    print(f"WP 5.8 live input quantization SDL workflow passed in both palettes: {results}")


if __name__ == "__main__":
    main()
