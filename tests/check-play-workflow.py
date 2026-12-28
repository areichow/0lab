#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive PLAY through SDL and check PCM, MIDI, and saved notes."""
import argparse
from io import BytesIO
import os
from pathlib import Path
import pty
import runpy
import struct
import tempfile
import time
import tty

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))


def play(trial, midi, port, lv2_index):
    read_midi = ROUTING["read_midi"]
    keys = trial.keys
    project = trial.root / "data/0lab/tracks/PLAYTEST.0tr"
    ROUTING["old_project"](project)
    fixture = project.read_text().replace("output - 4 ", f"output {port} 4 ")
    fixture = fixture.replace('timeline 4 ', 'timeline 5 ')
    fixture = fixture.replace('part 3 2 0 3 3 0 1', 'part 3 2 0 4 3 0 2')
    fixture = fixture.replace('sections 2\n', 'pattern 4 16 1 0 "A2"\ntiming 0 0\nnote 0 24000 103 99\nsections 2\n')
    project.write_text(fixture)

    def event(key, state, modifiers=0):
        symbol = ord(key) if isinstance(key, str) else key
        os.write(trial.keyboard.fd, struct.pack("=IHH", symbol, modifiers, state))
        time.sleep(.1)

    def wire(*message):
        seen = bytearray()

        def arrived():
            seen.extend(read_midi(midi))
            return bytes(message) in seen

        try:
            trial.wait(arrived, f"MIDI packet {bytes(message).hex()}", timeout=3)
        except RuntimeError as error:
            raise AssertionError(f"{error}, received {seen.hex()}") from error
        return bytes(seen)

    def shot(label):
        return ROUTING["screenshot"](trial, label)

    def save():
        count = trial.log.read_text().count("Tracks Saved PLAYTEST")
        keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved PLAYTEST") > count, "save PLAYTEST")
        return project.read_text()

    def sound(key):
        pcm = trial.root / "play.pcm"
        offset = pcm.stat().st_size
        event(key, 0)
        time.sleep(.14)
        event(key, 1)
        assert any(pcm.read_bytes()[offset:]), f"{key} produced silent PCM"

    with trial.launch("play"):
        assert "0lab boot: SEQ [Q]" in trial.log.read_text()
        keys("ctrl+shift+o", *"playtest", "return")
        trial.wait(lambda: "Tracks Opened PLAYTEST" in trial.log.read_text(), "open PLAY fixture")
        keys("e", "tab")
        engine = shot("engine-before-play")
        keys("l", "q", "r", "i", "escape")
        assert engine == shot("engine-after-play")
        keys("l")
        chromatic = shot("chromatic")
        keys("q", "r", "i")
        assert chromatic == shot("silent-gaps")
        sound("a")
        keys("2")
        def kit_view(label):
            # The live master meter in the header can still decay after the previous note.
            with Image.open(BytesIO(shot(label))) as frame:
                return frame.crop((0, 34, 320, 170))

        kit = kit_view("kit")
        keys("e", "u", "i", "o", "p", "l")
        assert kit == kit_view("absent-pads")
        keys("8")
        no_macros = kit_view("kit-no-macros")
        pads = (4, 41, 316, 117)
        assert kit.crop(pads) == no_macros.crop(pads)
        keys("tab", "z", "return", "3", "2", "return", "tab")
        velocity = (142, 3, 190, 15)
        assert kit_view("kit-velocity").crop(velocity) != no_macros.crop(velocity)
        keys("tab", "return", "9", "5", "return", "tab")
        assert kit_view("kit-velocity-restored") == no_macros
        sound("a")
        keys("8", "2")
        trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "PTY output")
        keys("q", "r", "i")
        assert not read_midi(midi)

        event("s", 0)
        wire(0x93, 50, 95)
        keys("5")
        shot("sharp-root")
        event("q", 0)
        wire(0x93, 49, 95)  # The C# root is on the upper row.
        event("q", 1)
        wire(0x83, 49, 0)
        event("a", 0)  # New root makes A resolve to D, still owned by S.
        assert not read_midi(midi)
        event("s", 1)
        assert not read_midi(midi)
        event("a", 1)
        wire(0x83, 50, 0)

        event("a", 0)
        wire(0x93, 50, 95)
        keys("9", "5")
        shot("natural-root")
        keys("e")
        assert not read_midi(midi)
        event("r", 0)
        wire(0x93, 66, 95)  # R becomes an F# key on the D layout.
        event("r", 1)
        wire(0x83, 66, 0)
        keys("1")
        assert not read_midi(midi)
        event("a", 1)
        wire(0x83, 50, 0)
        keys("2", "4", "7")
        event("e", 0)
        wire(0x93, 81, 112)
        shot("scale-sounding")
        event("e", 1)
        wire(0x83, 81, 0)
        keys("tab", "z")
        shot("scale-strip-focus")
        keys("tab", "6")
        event("a", 0)
        wire(0x93, 62, 112)
        event("a", 1)
        assert not read_midi(midi)
        shot("latch")
        keys("6")
        wire(0x83, 62, 0)
        keys("6", "a")
        wire(0x93, 62, 112)
        event(0, 3)  # SDL_WINDOWEVENT_FOCUS_LOST
        wire(0x83, 62, 0)
        keys("6", "a")
        wire(0x93, 62, 112)
        keys("escape")
        wire(0x83, 62, 0)
        shot("esc-engine")
        keys("e")
        event(0x400000e1, 0, 1)
        event("e", 0, 1)
        wire(0x93, 81, 112)
        event(0x400000e1, 1)
        event("e", 1)
        wire(0x83, 81, 0)
        keys("l", "a")
        wire(0x93, 62, 112)
        keys("6", "a")
        wire(0x93, 62, 112)
        keys("ctrl+escape")
        wire(0x83, 62, 0)
        before_dub = save()
        assert [row for row in before_dub.splitlines() if row.startswith("note ")] == [
            "note 0 1 36 115", "note 0 24000 103 99",
        ]

        keys("space", "0", "a", "space")  # Inactive A2 can be previewed, never overdubbed.
        assert bytes((0x93, 103, 99)) not in wire(0x93, 62, 112)
        unchanged = save()
        assert unchanged == before_dub and 'part 3 2 0 4 3 ' in unchanged
        keys("escape", "p", "z", "l")
        event("0", 0)
        time.sleep(.48)
        event("0", 1)
        keys("space")
        keys("6")  # Latch sustains audition after keyup, but the take ends the note on keyup.
        event("e", 0)
        time.sleep(.22)
        event("e", 1)
        time.sleep(.3)
        keys("6")
        time.sleep(4.2)
        keys("space")
        take = save()
        notes = [tuple(map(int, row.split()[1:])) for row in take.splitlines() if row.endswith("81 112")]
        assert len(notes) == 1 and 24000 < notes[0][1] < 120000, notes
        keys("space")
        event("a", 0)
        time.sleep(.15)
        event("a", 1)
        event("s", 0)
        time.sleep(.40)
        event("s", 1)
        keys("space")
        overdub = save()
        recorded = {}
        for line in overdub.splitlines():
            if line.startswith("note "):
                _, _, duration, pitch, _ = line.split()
                recorded[int(pitch)] = int(duration)
        assert 30000 < recorded[62] < 75000, recorded
        assert 75000 < recorded[64] < 145000, recorded
        keys("9")
        saved = save()
        assert saved.startswith("ZEROACID TRACKS 16\n") and "\nkeyboard 2 1 5\nmaster 0\ninput_quantize 0\n" in saved
        count = trial.log.read_text().count("Tracks Opened PLAYTEST")
        keys("ctrl+shift+o", *"playtest", "return")
        trial.wait(lambda: trial.log.read_text().count("Tracks Opened PLAYTEST") > count, "reopen PLAYTEST")
        keys("2", "2", "l")
        event("a", 0)
        wire(0x93, 74, 112)
        event("a", 1)
        wire(0x83, 74, 0)
        event("e", 0)
        wire(0x93, 93, 112)  # E is a chromatic gap in D and a note in D Minor.
        event("e", 1)
        wire(0x83, 93, 0)
        keys("1", "1", "escape", "e", "4", "z", "z", "x", "x", "c", "c")
        keys(*(["x"] * lv2_index), "return", "return")
        time.sleep(.6)
        keys("l")
        shot("lv2")
        sound("a")
        assert "http://synthv1.sourceforge.net/lv2" in save()
        keys("ctrl+q")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--lv2-index", type=int, default=14, help="Zero-based synthv1 picker position")
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-play-"))
    results.mkdir(parents=True, exist_ok=True)
    workflow = ROUTING["WORKFLOW"]
    root = results / "default"
    root.mkdir(exist_ok=True)
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        os.set_blocking(master, False)
        with workflow["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = workflow["Trial"](root, args.binary, keyboard, None, "")
            play(trial, master, os.ttyname(slave), args.lv2_index)
    finally:
        os.close(master)
        os.close(slave)
    print(f"PLAY SDL, MIDI, PCM and capture checks passed: {results}")


if __name__ == "__main__":
    main()
