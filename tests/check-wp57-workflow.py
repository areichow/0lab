#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.7: POLY SEQ zoom (0.25x..4x), destructive pattern transpose, and PLAY two-column scale picker."""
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


def seed_project(path: Path, port: str):
    ROUTING["old_project"](path)
    text = path.read_text()
    text = text.replace("output - 4 ", f"output {port} 4 ")
    text = text.replace("timeline 4 0 0\n", "timeline 5 0 0\n", 1)
    text = text.replace('part 1 0 0 1 1 0 1 0 ""\n', 'part 1 0 0 1 1 0 2 0 ""\n', 1)
    text = text.replace(
        'pattern 1 16 0 0 "A1"\ntiming 0 0\n',
        (
            'pattern 1 64 4 0 "Poly64"\n'
            "timing 0 0\n"
            "note 0 24000 6 95\n"
            "note 6000 24000 60 100\n"
            "note 384000 48000 64 90\n"
            "note 768000 24000 120 85\n"
            'pattern 4 16 1 0 "Keep"\n'
            "timing 0 0\n"
            "note 0 24000 48 95\n"
        ),
        1,
    )
    text = text.replace(
        'pattern 2 16 1 0 "A1"\ntiming 0 0\nnote 0 1 36 115\n',
        'pattern 2 16 2 0 "Drums16"\ntiming 0 0\nnote 0 1 36 110\nnote 96000 1 38 100\n',
        1,
    )
    path.write_text(text)


def pattern_block(text: str, name: str) -> list[str]:
    marker = f' "{name}"\n'
    assert marker in text, f"pattern {name!r} missing"
    rest = text.split(marker, 1)[1]
    notes = []
    for line in rest.splitlines():
        if line.startswith(("pattern ", "part ", "sections ", "chain ")):
            break
        if line.startswith("note "):
            notes.append(line)
    return notes


def exercise(root: Path, binary: str):
    palette_name = "default"
    sub = root / palette_name
    sub.mkdir(parents=True, exist_ok=True)
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        os.set_blocking(master, False)
        read_midi = ROUTING["read_midi"]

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
            seed_project(project, os.ttyname(slave))

            def event(key, state, modifiers=0):
                symbol = ord(key) if isinstance(key, str) else key
                os.write(trial.keyboard.fd, struct.pack("=IHH", symbol, modifiers, state))
                time.sleep(0.08)

            def wire(*message):
                seen = bytearray()

                def arrived():
                    seen.extend(read_midi(master))
                    return bytes(message) in seen

                try:
                    trial.wait(arrived, f"MIDI packet {bytes(message).hex()}", timeout=3)
                except RuntimeError as error:
                    raise AssertionError(f"{error}, received {seen.hex()}") from error
                return bytes(seen)

            def shot(label: str) -> bytes:
                raw = ROUTING["screenshot"](trial, f"{label}-{palette_name}")
                img = Image.open(BytesIO(raw)).convert("RGB")
                assert img.size == (320, 170), img.size
                return raw

            def save() -> str:
                count = trial.log.read_text().count("Tracks Saved WP57")
                trial.keys("ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP57") > count, "save WP57")
                return project.read_text()

            with trial.launch(f"wp57-{palette_name}"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
                trial.keys("ctrl+shift+o", *"wp57", "return")
                trial.wait(lambda: "Tracks Opened WP57" in trial.log.read_text(), "open WP57 fixture")
                baseline = save()
                assert baseline.startswith("ZEROACID TRACKS 16\n")
                orig_poly = pattern_block(baseline, "Poly64")
                orig_keep = pattern_block(baseline, "Keep")
                orig_drums = pattern_block(baseline, "Drums16")
                assert len(orig_poly) == 4 and len(orig_keep) == 1 and len(orig_drums) == 2

                # --- 1. POLY SEQ Zoom (0.25x, 0.5x, 1x, 2x, 4x) ---
                z1x = shot("zoom-1x")
                # Zoom Out via SEQ 8:TLS (row 0 = Zoom Out) -> 0.5x, then 0.25x, then bounded at 0.25x.
                trial.keys("8", "return")
                time.sleep(0.08)
                z05x = shot("zoom-05x")
                trial.keys("8", "return")
                time.sleep(0.08)
                z025x = shot("zoom-025x")
                trial.keys("8", "return")  # Already at min 0.25x
                time.sleep(0.08)
                assert z025x == shot("zoom-025x-clamped"), "0.25x zoom out should clamp cleanly"
                assert z025x != z05x and z05x != z1x, "Zoom out levels must render distinct grids"

                # Zoom In via Ctrl+M: 0.25x -> 0.5x -> 1x -> 2x -> 4x (and bounded at 4x).
                trial.keys("ctrl+m", "ctrl+m", "ctrl+m")
                time.sleep(0.08)
                z2x = shot("zoom-2x")
                trial.keys("ctrl+m")
                time.sleep(0.08)
                z4x = shot("zoom-4x")
                trial.keys("ctrl+m")  # Already at max 4x
                time.sleep(0.08)
                assert z4x == shot("zoom-4x-clamped"), "4x zoom in should clamp cleanly"
                assert z2x != z1x and z4x != z2x, "Zoom in levels must render distinct grids"

                # Test viewport paging (3/9), bar-boundary stepping (Z/C), and pitch paging (Ctrl+3/9) while zoomed.
                # At 4x (4 steps per page): press 9 three times -> step 12 (B1.4), step right 4 times -> step 16 (B2.1).
                trial.keys("9", "9", "9", "c", "c", "c", "c")
                time.sleep(0.08)
                z4x_b2 = shot("zoom-4x-bar2")
                assert z4x_b2 != z4x, "Stepping across bar boundary at 4x must update viewport"
                trial.keys("ctrl+3", "ctrl+9", "3", "3", "3", "3", "z", "z", "z", "z")
                # Step zoom back to 1x via Ctrl+B twice, then verify 8:TLS Reset Zoom (row 2).
                trial.keys("ctrl+b", "ctrl+b", "ctrl+b")  # -> 0.5x
                trial.keys("8", "x", "x", "return")       # -> Zoom 1x (Default)
                time.sleep(0.08)
                assert shot("zoom-1x-restored") == z1x, "Zoom reset and anchoring must restore exact 1x view"

                # Read-only invariant: zoom transitions/paging never mutated notes or dirtied project!
                assert save() == baseline, "POLY SEQ zoom mutated project data!"

                # --- 2. Destructive Pattern Transpose (independent of WP 5.3 track transpose) ---
                # First set nondestructive track transpose +3 st on Track 1 via TRACKS [T].
                trial.keys("t", "m", "m", "m", "q")
                time.sleep(0.1)
                with_track_tr = save()
                assert "\npart 1 0 0 1 1 0 2 0 \"\"\ncapture 0\ntranspose 3\n" in with_track_tr
                assert pattern_block(with_track_tr, "Poly64") == orig_poly

                # Open SEQ 8:TLS -> Transpose Pattern... (row 3 in POLY SEQ), adjust +12, then ESC CANCEL.
                trial.keys("8", "x", "x", "x", "return", "k", "escape")
                time.sleep(0.08)
                assert save() == with_track_tr, "Cancelled pattern transpose mutated project"

                # Open SEQ 8:TLS -> Transpose Pattern..., +12 st (Clamp 0..127), screenshot, ENTER DO IT.
                trial.keys("8", "x", "x", "x", "return", "k")
                time.sleep(0.08)
                shot("transpose-modal")
                trial.keys("return")
                time.sleep(0.1)
                transposed_clamp = save()
                assert "\npart 1 0 0 1 1 0 2 0 \"\"\ncapture 0\ntranspose 3\n" in transposed_clamp, "Track transpose must stay untouched"
                assert pattern_block(transposed_clamp, "Keep") == orig_keep, "Sibling pattern must stay untouched"
                assert pattern_block(transposed_clamp, "Poly64") == [
                    "note 0 24000 18 95",
                    "note 6000 24000 72 100",
                    "note 384000 48000 76 90",
                    "note 768000 24000 127 85",
                ], pattern_block(transposed_clamp, "Poly64")

                # Single undo restores all pre-transpose pitches identically; redo reapplies; undo restores again.
                trial.keys("ctrl+z")
                time.sleep(0.08)
                assert save() == with_track_tr, "Single Ctrl+Z must undo destructive pattern transpose"
                trial.keys("ctrl+y")
                time.sleep(0.08)
                assert save() == transposed_clamp, "Ctrl+Y must redo destructive pattern transpose"
                trial.keys("ctrl+z")
                time.sleep(0.08)
                assert save() == with_track_tr

                # From PAT [P] 8:TLS -> Transpose Pattern... (row 1): -12 st + Drop out-of-range.
                trial.keys("p", "8", "x", "return", "n", "x", "c", "return")
                time.sleep(0.1)
                transposed_drop = save()
                assert "\npart 1 0 0 1 1 0 2 0 \"\"\ncapture 0\ntranspose 3\n" in transposed_drop
                assert pattern_block(transposed_drop, "Keep") == orig_keep
                assert pattern_block(transposed_drop, "Poly64") == [
                    "note 6000 24000 48 100",
                    "note 384000 48000 52 90",
                    "note 768000 24000 108 85",
                ], pattern_block(transposed_drop, "Poly64")
                trial.keys("ctrl+z")
                time.sleep(0.08)
                assert save() == with_track_tr, "Ctrl+Z must restore dropped notes"

                # Drum track guard: from PAT 8:TLS (row 1) and SEQ 8:TLS (row 0) on Track 2 (Drums).
                trial.keys("2", "8", "x", "return")
                time.sleep(0.08)
                shot("drum-transpose-guard-pat")
                trial.keys("q", "8", "return")
                time.sleep(0.08)
                shot("drum-transpose-guard-seq")
                assert pattern_block(save(), "Drums16") == orig_drums, "Drum notes must never transpose"

                # --- 3. PLAY [L] Two-Column Scale Picker & Held-Note Release Ownership ---
                trial.keys("2")  # Track 3 (External MIDI on PTY channel 4 -> status 0x93 / 0x83)
                trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "PTY MIDI output")
                trial.keys("l")
                time.sleep(0.1)
                # Open Scale Picker via Tab -> Enter on 4 SCALE, cancel with Esc.
                trial.keys("tab", "return")
                time.sleep(0.08)
                sp_col1 = shot("scale-picker-scale-col")
                trial.keys("x", "x", "z")
                time.sleep(0.08)
                sp_col0 = shot("scale-picker-root-col")
                assert sp_col0 != sp_col1, "Z/C must visibly switch Scale Picker column"
                trial.keys("x", "x", "escape")
                time.sleep(0.08)
                assert "\nkeyboard 0 0 3\n" in save(), "Cancelled Scale Picker must not mutate keyboard"

                # Return to PLAY keys (Tab), physically hold 'a' (C3 = 48 in C Chromatic).
                trial.keys("tab")
                time.sleep(0.05)
                event("a", 0)
                wire(0x93, 48, 95)

                # While 'a' is held: open Scale Picker (Tab -> Enter), pick Scale = Dorian (index 4),
                # switch to Root (Z), pick Root = D (index 2), switch back to Scale (C), Enter to apply.
                trial.keys("tab", "return")
                trial.keys("x", "x", "x", "x")  # Chromatic (0) -> Dorian (4)
                trial.keys("z", "x", "x")       # Root C (0) -> D (2)
                trial.keys("c", "return")       # Apply D Dorian
                time.sleep(0.1)
                after_picker = save()
                assert "\nkeyboard 2 4 3\n" in after_picker, f"Expected D Dorian (2 4 3), got:\n{after_picker}"

                # Release originally held 'a' AFTER scale/root change -> MUST release original pitch 48 (C3)!
                event("a", 1)
                wire(0x83, 48, 0)

                # Return to PLAY keys (Tab) and press 'a' again -> MUST sound D3 (50) in D Dorian!
                trial.keys("tab")
                time.sleep(0.05)
                event("a", 0)
                wire(0x93, 50, 95)
                event("a", 1)
                wire(0x83, 50, 0)

                # Check the transmitted velocity, including wrap and typed values between presets.
                def strike(expected):
                    event("a", 0)
                    wire(0x93, 50, expected)
                    event("a", 1)
                    wire(0x83, 50, 0)

                for velocity in (112, 127, 16, 32, 48, 64, 80, 95):
                    trial.keys("7")
                    strike(velocity)
                trial.keys("tab", "c", "return", "4", "2", "escape")
                strike(95)
                trial.keys("return", "0", "return", "1", "2", "8", "return", "4", "2", "return")
                strike(42)
                trial.keys("7")
                strike(48)
                trial.keys("return", "1", "return")
                strike(1)
                trial.keys("return", "1", "2", "7", "return")
                strike(127)
                trial.keys("z", "return", "x", "return")
                assert "\nkeyboard 2 5 3\n" in save(), "Z must return to the scale/root picker"
                trial.keys("return", "f", "return", "tab")

                # Preserve direct 4 SCALE and 5 ROOT softkeys: 4 -> Phrygian (5), 5 -> D# (3).
                trial.keys("4", "5")
                time.sleep(0.08)
                assert "\nkeyboard 3 5 3\n" in save(), "4 SCALE and 5 ROOT softkeys must keep cycling scale/root"

                trial.keys("ctrl+q")
    finally:
        os.close(master)
        os.close(slave)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="0lab-wp57-"))
    results.mkdir(parents=True, exist_ok=True)
    exercise(results, args.binary)
    print(f"WP 5.7 zoom, destructive pattern transpose & PLAY scale picker passed: {results}")


if __name__ == "__main__":
    main()
