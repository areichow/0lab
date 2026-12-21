#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise FILES with normal SDL keyboard and audio output in both palettes."""
import argparse
from io import BytesIO
from array import array
from pathlib import Path
import runpy
import tempfile
import time
import wave

from PIL import Image

HERE = Path(__file__).resolve().parent
DRIVER = runpy.run_path(str(HERE / "check-polyphonic.py"))
ROUTING = runpy.run_path(str(HERE / "check-external-midi.py"))
FIXTURES = runpy.run_path(str(HERE / "generate-wp56-fixtures.py"))


def exercise(root, binary, dark):
    fixture = root / "fixture"
    FIXTURES["stage"](fixture)
    tracks = fixture / "data/0lab/tracks"
    wavs = fixture / "data/0lab/recordings"
    groove = (tracks / "01GROOVE.0tr").read_bytes()
    saved_groove = groove.replace(b"ZEROACID TRACKS 12\n", b"ZEROACID TRACKS 14\n", 1)
    timeline = b"timeline 5 1 0\n"
    assert saved_groove.count(timeline) == 1
    saved_groove = saved_groove.replace(timeline, timeline + b"keyboard 0 0 3\nmaster 0\n")
    legacy = (tracks / "02LEGACY.ztrack").read_bytes()
    overwrite = (tracks / "05OVERWRITE.0tr").read_bytes()

    with DRIVER["DesktopKeyboard"](fixture, HERE / "polyphonic-sdl-input.c") as keyboard:
        trial = DRIVER["Trial"](fixture, binary, keyboard, None, "")
        trial.config.write_text(
            f"[application]\ntheme={'default' if dark else 'user'}\n"
            + DRIVER["theme_section"](dark)
        )
        keys = trial.keys
        with trial.launch("files"):
            def logged(message, count=1):
                trial.wait(lambda: trial.log.read_text().count(message) >= count, message)

            def render(name):
                return Image.open(BytesIO(ROUTING["screenshot"](trial, name))).convert("RGB")

            def browse():
                keys("ctrl+o")

            def save_as(name):
                # 5 starts with the current project name. Erase it using normal text keys.
                keys("5", *(["backspace"] * 20), *name.lower(), "return")

            browse()
            dark_focus = (25, 158, 178)
            light_focus = (1, 99, 149)
            shot = render("projects")
            assert shot.size == (320, 170)
            assert (dark_focus if dark else light_focus) == shot.getpixel((6, 19))
            keys("return")
            logged("Tracks Opened 01GROOVE")
            keys("ctrl+s")
            logged("Tracks Saved 01GROOVE")
            assert (tracks / "01GROOVE.0tr").read_bytes() == saved_groove

            # Dirty cancel keeps the modified pattern and leaves the target alone.
            keys("i", "b")
            browse()
            keys("x", "return")
            assert render("discard").tobytes() != shot.tobytes()
            keys("escape", "ctrl+s")
            logged("Tracks Saved 01GROOVE", 2)
            edited = (tracks / "01GROOVE.0tr").read_bytes()
            assert edited != saved_groove
            keys("i", "b", "o", "return", "return")
            logged("Tracks Opened 02LEGACY")
            keys("ctrl+s")
            logged("Tracks Saved 02LEGACY")
            assert (tracks / "02LEGACY.0tr").read_bytes() == saved_groove
            assert (tracks / "02LEGACY.ztrack").read_bytes() == legacy

            # Corrupt candidate during playback preserves the previous project and transport.
            keys("space")
            browse()
            keys("f", "f", "f", "x", "x", "x", "return")
            assert render("corrupt").size == (320, 170)
            keys("space", "ctrl+s")
            logged("Tracks Saved 02LEGACY", 2)
            assert (tracks / "02LEGACY.0tr").read_bytes() == saved_groove
            assert trial.log.read_text().count("Tracks Opened ") == 2

            save_as("05OVERWRITE")
            keys("escape")
            assert (tracks / "05OVERWRITE.0tr").read_bytes() == overwrite
            save_as("05OVERWRITE")
            keys("return")
            logged("Tracks Saved 05OVERWRITE")
            assert (tracks / "05OVERWRITE.0tr").read_bytes() == saved_groove
            save_as("06006")
            logged("Tracks Saved 06006")
            assert (tracks / "06006.0tr").read_bytes() == saved_groove

            # Rename and delete a disposable project, checking cancel and collision.
            keys(*(["f"] * 8), *(['x'] * 4), "d", *(['backspace'] * 8), *"06006", "return")
            assert (tracks / "04DELETE.0tr").exists()
            assert (tracks / "06006.0tr").read_bytes() == saved_groove
            keys(*(['backspace'] * 5), *"renamed", "return")
            assert not (tracks / "04DELETE.0tr").exists()
            assert (tracks / "renamed.0tr").read_bytes() == groove
            keys("backspace", "escape")
            assert (tracks / "renamed.0tr").exists()
            keys("backspace", "return")
            assert not (tracks / "renamed.0tr").exists()

            # Every installed template starts an untitled project with expected resources.
            for i, count in enumerate((3, 16, 32, 3)):
                browse()
                keys("6", *(["x"] * i), "return")
                logged("Tracks Track project ready", i + 2)
                keys("ctrl+s", *f"tpl{i}", "return")
                logged(f"Tracks Saved TPL{i}")
                assert f"tracks {count} " in (tracks / f"TPL{i}.0tr").read_text()
            original = (tracks / "TPL3.0tr").read_bytes()
            browse()
            keys("tab", "tab", "c", "c", "tab")
            assert render("wav").size == (320, 170)
            with wave.open(str(wavs / "01TAKE.wav"), "rb") as source:
                source.setpos(4410)
                signature = source.readframes(100)
            pcm = fixture / "files.pcm"

            def output():
                return pcm.read_bytes()

            def audition_and_stop(*stop):
                start = pcm.stat().st_size
                keys("7")
                trial.wait(lambda: signature in output()[start:], "audible stereo take")
                begin = pcm.stat().st_size
                keys(*stop)
                time.sleep(.25)
                # Playback file is consumed in SDL periods. The last 50 ms must be silent.
                assert set(array("h", output()[-8820:])) == {0}, f"audition persisted after {stop}"
                assert pcm.stat().st_size > begin

            audition_and_stop("escape")
            audition_and_stop("e")
            keys("o")
            audition_and_stop("space")
            keys("space")
            audition_and_stop("ctrl+escape")
            keys("x", "d", *(['backspace'] * 8), *"wavcopy", "return", "backspace", "escape")
            assert not (wavs / "02DELETE.wav").exists() and (wavs / "wavcopy.wav").exists()
            keys("backspace", "return")
            assert not (wavs / "wavcopy.wav").exists()
            # Renaming sorted the entry last. Move to invalid, then short mono EOF.
            keys("f", "7")
            time.sleep(.18)
            assert render("invalid-wav").size == (320, 170)
            keys("x")
            with wave.open(str(wavs / "04SHORT.wav"), "rb") as source:
                source.setpos(2205)
                mono = array("h", source.readframes(40))
            doubled = array("h", (sample for value in mono for sample in (value, value))).tobytes()
            start = pcm.stat().st_size
            keys("7")
            trial.wait(lambda: doubled in output()[start:], "audible mono take")
            time.sleep(.25)
            assert set(array("h", output()[-8820:])) == {0}
            keys("ctrl+s")
            logged("Tracks Saved TPL3", 2)
            assert (tracks / "TPL3.0tr").read_bytes() == original
            assert (wavs / "01TAKE.wav").read_bytes() == FIXTURES["tone"](8)

            # ALWAYS metronome enables master recording with transport stopped.
            # Both the click and the audition are audible only at monitor output.
            keys("w", "5", "5", "5", "5", "w", "f", "f")
            previous = set(wavs.glob("*.wav"))
            keys("ctrl+r")
            trial.wait(lambda: set(wavs.glob("*.wav")) - previous, "stopped master recording")
            start = pcm.stat().st_size
            keys("7")
            trial.wait(lambda: signature in output()[start:], "audition during master recording")
            keys("7", "ctrl+r")
            take, = set(wavs.glob("*.wav")) - previous
            trial.wait(lambda: int.from_bytes(take.read_bytes()[40:44], "little") != 0, "recording finalized")
            with wave.open(str(take), "rb") as recording:
                assert not any(recording.readframes(recording.getnframes())), "Preview leaked into the take"
            keys("ctrl+q")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    root = args.results or Path(tempfile.mkdtemp(prefix="0lab-wp56-"))
    for dark in (True, False):
        exercise(root / ("dark" if dark else "light"), args.binary, dark)
    print(f"WP 5.6 keyboard, file integrity and monitor PCM verified in both palettes: {root}")
