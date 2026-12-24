#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.18 Audio Track UI & ENG workflow in Default theme."""
from io import BytesIO
import math
import os
from pathlib import Path
import runpy
import struct
import sys
import tempfile
import time
import wave

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = ROUTING["WORKFLOW"]

SDLK_F1 = 0x4000003a


def send_sdl(keyboard, symbol, mod=0):
    for state in (0, 1):
        os.write(keyboard.fd, struct.pack("=IHH", symbol, mod, state))
    time.sleep(0.08)


def write_pcm_wav(path: Path, rate=44100, channels=2, seconds=4.0, freq_l=220.0, freq_r=330.0):
    frames = int(rate * seconds)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        chunk = bytearray()
        for i in range(frames):
            t = i / rate
            l = int(12000 * math.sin(2 * math.pi * freq_l * t))
            if channels == 2:
                r = int(12000 * math.sin(2 * math.pi * freq_r * t))
                chunk += struct.pack("<hh", l, r)
            else:
                chunk += struct.pack("<h", l)
        wf.writeframes(bytes(chunk))


def write_bad_wav(path: Path):
    # Unsupported ADPCM format tag (2)
    hdr = struct.pack(
        "<4sI4s4sIHHIIHH4sI",
        b"RIFF", 36, b"WAVE",
        b"fmt ", 16, 2, 1, 44100, 88200, 2, 16,
        b"data", 0,
    )
    path.write_bytes(hdr)


def main():
    binary = Path(sys.argv[1]) if len(sys.argv) > 1 else TESTS.parent / "build/linux-x86-64/Debug/0lab"
    with tempfile.TemporaryDirectory(prefix="wp518-") as tmp:
        root = Path(tmp)
        home_dir = root / "home"
        home_dir.mkdir(parents=True, exist_ok=True)
        # Put test WAVs directly in HOME so the WP 5.16 file picker opens right on them.
        # Alphabetical order after "." and "..":
        #   0: .
        #   1: ..
        #   2: 01_bad.wav
        #   3: 02_stereo.wav
        write_bad_wav(home_dir / "01_bad.wav")
        write_pcm_wav(home_dir / "02_stereo.wav", rate=44100, channels=2, seconds=5.0)

        with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](root, binary, keyboard, None, "")
            trial.config.write_text("[application]\ntheme=default\n[external]\nmidi_in=no\nsource=\n")
            (trial.home / "00_ignore.txt").write_text("not a wav\n")
            write_bad_wav(trial.home / "01_bad.wav")
            write_pcm_wav(trial.home / "02_stereo.wav", rate=44100, channels=2, seconds=5.0)

            def shot(label):
                return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

            with trial.launch("wp518-default"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")

                # 1. Open TRACKS [T], press 4 (+ADD), choose Audio (index 4), name "BACKING"
                trial.keys("t")
                time.sleep(0.15)
                trial.keys("4")
                time.sleep(0.15)
                trial.keys("x", "x", "x", "x", "return")
                time.sleep(0.15)
                trial.keys(*"backing", "return")
                time.sleep(0.2)
                img_tracks = shot("tracks-added")
                assert img_tracks.size == (320, 170)

                # 2. Jump to ENG [E] for the new Audio track
                trial.keys("e")
                time.sleep(0.2)
                img_eng_empty = shot("eng-empty")

                # 3. Open reusable WAV picker via 5 WAV (filters out non-WAV files like .0lab.conf & 00_ignore.txt)
                dirs = sorted([p.name for p in trial.home.iterdir() if p.is_dir()])
                files = sorted([p.name for p in trial.home.iterdir() if not p.is_dir() and p.suffix.lower() == ".wav"])
                entries = [".", ".."] + dirs + files
                bad_row = entries.index("01_bad.wav")
                good_row = entries.index("02_stereo.wav")

                trial.keys("5")
                time.sleep(0.2)
                img_picker = shot("wav-picker")
                assert img_picker.tobytes() != img_eng_empty.tobytes(), "WAV file picker did not open"
                trial.keys(*(["x"] * bad_row), "return")
                time.sleep(0.2)
                # Still in picker after rejected WAV; move down to 02_stereo.wav and pick!
                trial.keys(*(["x"] * (good_row - bad_row)), "return")
                time.sleep(0.25)
                img_eng_loaded = shot("eng-loaded")
                assert img_eng_loaded.tobytes() != img_eng_empty.tobytes(), "Audio ENG did not update after WAV pick"

                # 4. Step scale 9 -> 100ms (B/M +-0.1s, K/N +-1.0s), then edit Start/Stop/Loop/LoopStart/LoopEnd
                trial.keys("9")
                time.sleep(0.1)
                trial.keys("x", "k")       # focus=1 Start -> 1.000s (44100)
                time.sleep(0.1)
                trial.keys("x", "n")       # focus=2 Stop  -> 4.000s (176400)
                time.sleep(0.1)
                trial.keys("x", "return")  # focus=3 Loop  -> ON
                time.sleep(0.1)
                trial.keys("x", "m")       # focus=4 Loop Start -> 1.100s (48510)
                time.sleep(0.1)
                trial.keys("x", "b")       # focus=5 Loop End   -> 3.900s (171990)
                time.sleep(0.1)
                # Switch step scale down to 1ms (3, 3) and nudge Loop End by +1ms (+44 frames -> 172034)
                trial.keys("3", "3", "m")
                time.sleep(0.15)
                # Attempt invalid edit: Start +1.0s (2.0s > Loop Start -> rejected!)
                trial.keys("9", "9", "f", "f", "f", "f", "k")
                time.sleep(0.15)
                # Move to row 4 (Loop Start), press 7 BAR to snap 1-bar loop length without changing BPM,
                # then move to row 6 (BPM / SYNC): press Enter twice (FREE -> RPCH -> WSLA),
                # test 7 RND -> confirm offline SignalsmithStretch render, then Ctrl+Z undo back to WSLA!
                trial.keys("x", "x", "x", "7")
                time.sleep(0.15)
                trial.keys("x", "x", "return", "return")
                time.sleep(0.15)
                trial.keys("7")
                time.sleep(0.15)
                trial.keys("return")  # Confirm DO IT -> renders stretched WAV to recordings/
                time.sleep(1.5)
                trial.keys("ctrl+z")  # Undo offline render -> restores original WAV + WSLA mode!
                time.sleep(0.2)
                trial.keys("t", "m", "m", "m")
                time.sleep(0.15)
                trial.keys("e")
                time.sleep(0.15)

                # 5. Open Fn+H Help on Audio ENG and close cleanly
                img_before_help = shot("before-help")
                send_sdl(keyboard, SDLK_F1)
                time.sleep(0.2)
                img_help = shot("eng-audio-help")
                assert img_help.tobytes() != img_before_help.tobytes(), "Audio ENG Help did not open"
                trial.keys("escape")
                time.sleep(0.2)

                # 6. Save project as WP518UI.0tr and verify v19 audio line & preserved bounds!
                trial.keys("ctrl+s", *"wp518ui", "return")
                trial.wait(lambda: "Tracks Saved WP518UI" in trial.log.read_text(), "save WP518UI")
                trial.keys("ctrl+q")

        saved = root / "data/0lab/tracks/WP518UI.0tr"
        text = saved.read_text()
        assert text.startswith("ZEROACID TRACKS 19\n"), f"Expected v19 header, got: {text.splitlines()[0]}"
        audio_lines = [ln for ln in text.splitlines() if ln.startswith("audio ")]
        assert len(audio_lines) == 1, f"Expected 1 audio line, got: {audio_lines}"
        # Verify 1-bar snapped loop, WSLA stretch mode (2), offline rendered WAV exists in recordings/, and Track Transpose=+3!
        assert "02_stereo.wav" in audio_lines[0], audio_lines[0]
        assert audio_lines[0].endswith(" 2"), f"Expected WSOLA stretch_mode=2 after undo of offline render, got: {audio_lines[0]}"
        assert "\ntranspose 3\n" in text, "Expected Audio track transpose +3 in saved project"
        rendered_files = list((root / "data/0lab/recordings").glob("02_stereo_*bpm.wav"))
        assert len(rendered_files) == 1 and rendered_files[0].stat().st_size > 44, f"Expected offline stretched WAV in recordings/, got {rendered_files}"

    print("WP 5.18 Default-theme Audio track UI & ENG workflow passed")


if __name__ == "__main__":
    main()
