#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive TIME and the performance overlays through SDL in both palettes."""
import argparse
import array
from io import BytesIO
import os
from pathlib import Path
import runpy
import struct
import tempfile
import time
import wave

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))


def timing_project(path):
    ROUTING["old_project"](path)
    project = path.read_text().replace("note 0 1 36 115\n", "").replace("pattern 2 16 1 0", "pattern 2 16 0 0")
    project = project.replace("macro 0 0 0", "macro 1 0 1", 1)
    path.write_text(project)


def exercise(trial, dark):
    keys = trial.keys
    path = trial.root / "data/zeroacid/tracks/TIME.ztrack"
    timing_project(path)

    def shot(label):
        return ROUTING["screenshot"](trial, label)

    def save():
        count = trial.log.read_text().count("Tracks Saved TIME")
        keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved TIME") > count, "save TIME")
        return path.read_text()

    def focus(field):
        img = Image.open(BytesIO(shot(f"time-field-{field}"))).convert("RGB")
        ink = (238, 242, 247) if dark else (31, 34, 37)
        border = (46, 56, 75) if dark else (203, 213, 225)
        assert [img.getpixel((8 + i % 3 * 102, 94 + i // 3 * 28)) for i in range(6)] == [
            ink if i == field else border for i in range(6)
        ]

    def track(snapshot, letter):
        return next(row.split() for row in snapshot.splitlines() if row.startswith(f"track {letter} "))

    def sound_window():
        pcm = trial.root / "time.pcm"
        first = pcm.stat().st_size
        time.sleep(1.15)
        samples = array.array("h", pcm.read_bytes()[first:])
        return max(map(abs, samples))

    def event(value, state, mod=0):
        os.write(trial.keyboard.fd, struct.pack("=IHH", value, mod, state))
        time.sleep(.1)

    with trial.launch("time"):
        keys("ctrl+o", "4", *"time", "return")
        trial.wait(lambda: "Tracks Opened TIME" in trial.log.read_text(), "open timing fixture")
        keys("c", "tab")
        seq = shot("seq-before")
        keys("w")
        focus(0)
        keys("k")
        assert "settings 130 50 1\n" in save()
        keys("n", "c")
        focus(1)
        keys("k", "n", "m", "m")
        assert "settings 120 52 1\n" in save()
        keys("c")
        focus(2)
        keys("k", "m")
        assert track(save(), "a")[8] == "60"
        keys("n", "b")
        assert track(save(), "a")[8] == "0"
        keys("x")
        focus(5)
        keys("z")
        focus(4)
        keys("6", "6", "7")
        shot("two-bars-and-immediate")
        keys("6", "7")
        shot("count-off-and-beat")
        keys("7", "z")
        focus(3)
        keys("w")
        restored = Image.open(BytesIO(shot("seq-after")))
        initial = Image.open(BytesIO(seq))
        # The expanded ribbon and sequence focus are restored. Timing edits are above the body.
        assert restored.crop((0, 18, 320, 170)).tobytes() == initial.crop((0, 18, 320, 170)).tobytes()
        keys("tab")

        for place in "erpat isou".replace(" ", ""):
            keys(place)
            if place == "e":
                keys("c", "tab")
            if place == "r":
                keys("9", "9", "c")
            before = shot(f"{place}-before")
            keys("w")
            shot(f"{place}-drawer")
            keys("escape")
            assert shot(f"{place}-restored") == before, f"{place} lost its underlay"

        keys("q", "w", "8")
        assert "timeline 4 1 0" in save()
        keys("8")
        assert "timeline 4 0 0" in save()
        keys("space", "8")
        assert "timeline 4 0 0" in save()
        assert sound_window() == 0
        keys("5")  # REC waits for DUB or TAKE.
        assert sound_window() == 0
        keys("0")
        assert sound_window() > 5000
        keys("0", "5")  # ON sounds without a capture armed.
        assert sound_window() > 5000
        keys("ctrl+r")
        assert sound_window() > 5000
        keys("ctrl+r")
        trial.wait(trial.recording_ready, "WAV recorded with click monitored")
        with wave.open(str(next(trial.wavs.glob("*.wav"))), "rb") as wav:
            assert wav.getnframes() > 44100
            assert not any(wav.readframes(wav.getnframes()))
        keys("5", "5", "space")  # ALWAYS continues through a stopped master capture.
        assert sound_window() > 5000
        previous = set(trial.wavs.glob("*.wav"))
        keys("ctrl+r")
        assert sound_window() > 5000
        keys("ctrl+r")
        trial.wait(lambda: bool(set(trial.wavs.glob("*.wav")) - previous), "stopped WAV")
        trial.wait(trial.recording_ready, "stopped WAV committed")
        stopped = next(iter(set(trial.wavs.glob("*.wav")) - previous))
        with wave.open(str(stopped), "rb") as wav:
            assert wav.getnframes() > 44100
            assert not any(wav.readframes(wav.getnframes()))
        keys("5", "escape")
        assert sound_window() == 0

        if dark:
            keys("w", "5", "6", "w", "l")
            event(ord("0"), 0)
            time.sleep(.4)
            event(ord("0"), 1)
            started = time.monotonic()
            keys("space", "a")  # Audible pre-roll, excluded from the take.
            time.sleep(max(0, started + 2.07 - time.monotonic()))
            keys("s")
            time.sleep(max(0, started + 4.15 - time.monotonic()))
            keys("space", "escape")
            take = save()
            notes = [tuple(map(int, row.split()[1:])) for row in take.splitlines() if row.startswith("note ")]
            assert len(notes) == 1 and notes[0][2:] == (50, 95), notes
            assert 0 <= notes[0][0] < 48000 and notes[0][1] > 0, notes
            keys("w", "5", "5", "5", "5", "w")  # REC through the remaining modes to OFF.

        keys("space", "alt+return", "alt+q", "alt+2")
        altered = save()
        assert track(altered, "b")[6] == "1" and "base cutoff" in altered
        keys("alt+backspace")
        recalled = save()
        assert track(recalled, "b")[6] == "0" and "base cutoff" not in recalled
        keys("ctrl+z")
        assert save() == altered
        keys("ctrl+y")
        assert save() == recalled
        keys("ctrl+escape")

        keys("2")
        event(0x400000e2, 0, 0x100)
        event(ord("f"), 0, 0x101)
        soloed = save()
        assert int(track(soloed, "b")[9]) != 0
        time.sleep(.36)
        event(0x400000e2, 1)
        event(ord("f"), 1)
        assert track(save(), "b")[9] == "0"
        keys("g", "3")
        shot("go-places")
        keys("5", "g", "g")
        shot("go-last")
        keys("v", "a", "q")
        shot("scope-quantize")
        keys("ctrl+escape", "w", "4")
        time.sleep(.33)
        keys("4")
        tempo = int(next(row.split()[1] for row in save().splitlines() if row.startswith("settings ")))
        assert 130 <= tempo <= 190, tempo
        keys("ctrl+q")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-time-"))
    results.mkdir(parents=True, exist_ok=True)
    workflow = ROUTING["WORKFLOW"]
    for dark in (True, False):
        root = results / ("dark" if dark else "light")
        root.mkdir()
        with workflow["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = workflow["Trial"](root, args.binary, keyboard, None, "")
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}"))
            exercise(trial, dark)
    print(f"TIME SDL controls, stereo PCM, underlays and live performance history passed in both palettes: {results}")


if __name__ == "__main__":
    main()
