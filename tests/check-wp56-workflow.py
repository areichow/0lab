#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise FILES with normal SDL keyboard and audio output."""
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
IMPORT_FIXTURES = runpy.run_path(str(HERE / "generate-wp516-fixtures.py"))


def exercise(root, binary):
    fixture = root / "fixture"
    FIXTURES["stage"](fixture)
    tracks = fixture / "data/0lab/tracks"
    wavs = fixture / "data/0lab/recordings"
    groove = (tracks / "01GROOVE.0tr").read_bytes()
    saved_groove = groove.replace(b"ZEROACID TRACKS 12\n", b"ZEROACID TRACKS 16\n", 1)
    timeline = b"timeline 5 1 0\n"
    assert saved_groove.count(timeline) == 1
    saved_groove = saved_groove.replace(timeline, timeline + b"keyboard 0 0 3\nmaster 0\ninput_quantize 0\n")
    saved_groove = b"\n".join(line for line in saved_groove.split(b"\n") if not line.startswith(b"fx_cc "))
    saved_groove = saved_groove.replace(b"drum_input ", b"part_quantize 0\ndrum_input ")
    saved_groove = saved_groove.replace(b"macro 0 0 0\npattern ", b"macro 0 0 0\ncc_routes 0\npattern ")
    legacy = (tracks / "02LEGACY.ztrack").read_bytes()
    overwrite = (tracks / "05OVERWRITE.0tr").read_bytes()

    with DRIVER["DesktopKeyboard"](fixture, HERE / "polyphonic-sdl-input.c") as keyboard:
        trial = DRIVER["Trial"](fixture, binary, keyboard, None, "")
        trial.config.write_text("[application]\ntheme=default\n")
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
            default_focus = (34, 211, 238)
            shot = render("projects")
            assert shot.size == (320, 170)
            assert default_focus == shot.getpixel((6, 19))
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
            keys(*(["f"] * 8), *(['x'] * 4), "6", *(['backspace'] * 8), *"06006", "return")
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
                keys("c", *(["x"] * i), "return")
                logged("Tracks Track project ready", i + 2)
                keys("ctrl+s", *f"tpl{i}", "return")
                logged(f"Tracks Saved TPL{i}")
                assert f"tracks {count} " in (tracks / f"TPL{i}.0tr").read_text()
            original = (tracks / "TPL3.0tr").read_bytes()
            browse()
            keys("c", "c", "tab")
            assert render("wav").size == (320, 170)
            with wave.open(str(wavs / "01TAKE.wav"), "rb") as source:
                source.setpos(4410)
                signature = source.readframes(100)
            pcm = fixture / "files.pcm"

            def output():
                return pcm.read_bytes()

            def audition_and_stop(*stop):
                start = pcm.stat().st_size
                keys("4")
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
            keys("x", "6", *(['backspace'] * 8), *"wavcopy", "return", "backspace", "escape")
            assert not (wavs / "02DELETE.wav").exists() and (wavs / "wavcopy.wav").exists()
            keys("backspace", "return")
            assert not (wavs / "wavcopy.wav").exists()
            # Renaming sorted the entry last. Move to invalid, then short mono EOF.
            keys("f", "4")
            time.sleep(.18)
            assert render("invalid-wav").size == (320, 170)
            keys("x")
            with wave.open(str(wavs / "04SHORT.wav"), "rb") as source:
                source.setpos(2205)
                mono = array("h", source.readframes(40))
            doubled = array("h", (sample for value in mono for sample in (value, value))).tobytes()
            start = pcm.stat().st_size
            keys("4")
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
            keys("4")
            trial.wait(lambda: signature in output()[start:], "audition during master recording")
            keys("4", "ctrl+r")
            take, = set(wavs.glob("*.wav")) - previous
            trial.wait(lambda: int.from_bytes(take.read_bytes()[40:44], "little") != 0, "recording finalized")
            with wave.open(str(take), "rb") as recording:
                assert not any(recording.readframes(recording.getnframes())), "Preview leaked into the take"
            keys("ctrl+q")


def exercise_import(root, binary):
    IMPORT_FIXTURES["stage"](root)
    data = root / "data/0lab"
    with DRIVER["DesktopKeyboard"](root, HERE / "polyphonic-sdl-input.c") as keyboard:
        trial = DRIVER["Trial"](root, binary, keyboard, None, "")
        keys = trial.keys

        def render(name):
            return Image.open(BytesIO(ROUTING["screenshot"](trial, name))).convert("RGB")

        def logged(message, count=1):
            trial.wait(lambda: trial.log.read_text().count(message) >= count, message)

        def midi_tab(row):
            keys("ctrl+o", "z", "tab", *(["x"] * row))

        def name(name):
            keys(*(["backspace"] * 16), *name, "return")

        def save_as(name_):
            keys("5")
            name(name_)
            logged("Tracks Saved " + name_.upper())
            return (data / "tracks" / (name_.upper() + ".0tr")).read_text()

        def imported(project):
            return [line for line in project.splitlines()
                    if (line.startswith("note ") and any(v in line for v in (" 60 96", " 64 96", " 67 96")))
                    or (line.startswith("pattern ") and '"Import ' in line)]

        with trial.launch("files-import"):
            keys("ctrl+o", "4")
            logged("Tracks Opened 01GROOVE")
            midi_tab(0)
            focus = render("midi-list")
            assert focus.getpixel((9, 40)) == (34, 211, 238)
            assert focus.getpixel((246, 19)) == (25, 158, 178)
            assert [focus.getpixel((176, y)) == (34, 211, 238) for y in range(40, 123)].count(True) == 69
            keys(*(["x"] * 5))
            scrolled = render("midi-scrolled")
            assert scrolled.getpixel((176, 40)) != (34, 211, 238)
            assert scrolled.getpixel((176, 122)) == (34, 211, 238)
            keys(*(["f"] * 5), "4", "return", "escape")
            base = save_as("before")
            assert '"Import ' not in base

            # The default creates a MIDI track. Explicitly picking track 1 adds a pattern there.
            midi_tab(0)
            keys("return", "return", "return", "return")
            assert "tracks 4 " in save_as("newmidi")
            keys("ctrl+z")
            assert "tracks 3 " in save_as("newundo")
            midi_tab(0)
            keys("return", "return", "c", "return", "return", "space", "ctrl+z")
            undone = save_as("undone")
            assert '"Import ' not in undone
            keys("ctrl+y")
            redone = save_as("redone")
            assert "tracks 3 " in redone and ' 12 2 0 "Import ' in redone
            assert "note 24200 48000 60 96" in redone and "note 156200 108000 64 96" in redone
            keys("space")

            # Multiple track mapping lets both sources land on the same destination.
            midi_tab(0)
            keys("return", "x", "return", "c", "x", "c", "return", "return")
            merged = save_as("merged")
            assert merged.count("note 24200 48000 60 96") == 2
            assert merged.count("note 156200 108000 64 96") == 2

            midi_tab(3)
            keys("return")
            after_error = save_as("bad")
            assert imported(after_error) == imported(merged)

            # Full import into a new three-track project; live undo removes six tracks and redo restores them.
            keys("ctrl+o", *("f" * 10), "return")
            logged("Tracks Opened 01GROOVE", 2)
            midi_tab(4)
            keys("return", "x", "x", "return", "return", "return", "space", "ctrl+z")
            full_undo = save_as("fullundo")
            assert "tracks 3 " in full_undo
            keys("ctrl+y")
            full = save_as("full")
            assert "tracks 9 " in full and full.count('"Import ') == 9
            assert full.count("output - ") >= 6
            keys("space")

            # RENAME and DUPE are on their new physical positions in every tab.
            copies = [
                (data / "tracks/01GROOVE.0tr", data / "tracks/COPYPROJ.0tr"),
                (HERE.parent / "assets/projects/templates/Groove.0tr", data / "midi/COPYTMPL.0tr"),
                (data / "recordings/01TAKE.wav", data / "recordings/COPYWAV.wav"),
                (data / "midi/01-SHORT.mid", data / "midi/COPYMIDI.mid"),
            ]
            labels = ("copyproj", "copytmpl", "copywav", "copymidi")
            for tab, ((source, destination), label) in enumerate(zip(copies, labels)):
                keys("ctrl+o", *("c" * tab))
                original = source.read_bytes()
                destination = destination.with_stem(label)
                keys("7", "escape")
                assert not destination.exists() and source.read_bytes() == original
                keys("7")
                name(label)
                assert destination.read_bytes() == original
                keys("7")
                name(label)
                keys("escape")
                assert destination.read_bytes() == original and source.read_bytes() == original

            keys("ctrl+o", "z", "tab", "8")
            home = render("picker-home")
            directories = sorted(entry.name for entry in trial.home.iterdir() if entry.is_dir())
            keys(*(["down"] * (2 + directories.index("BROWSE"))), "return")
            folder = render("picker-folder")
            assert folder.tobytes() != home.tobytes()
            keys("down", "down")
            before_toast = render("picker-unsupported-selection")
            keys("return")
            unsupported = render("picker-unsupported")
            assert unsupported.tobytes() != before_toast.tobytes()
            keys("down", "return", "escape", "escape", "8")
            time.sleep(1.6)  # The unsupported-file toast overlaps the displayed path.
            assert render("picker-resumed").crop((8, 20, 310, 51)).tobytes() == folder.crop((8, 20, 310, 51)).tobytes()
            keys("escape", "ctrl+q")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    root = args.results or Path(tempfile.mkdtemp(prefix="0lab-wp56-"))
    exercise(root / "default", args.binary)
    exercise_import(root / "import", args.binary)
    print(f"FILES keyboard, MIDI import, file integrity and monitor PCM verified: {root}")
