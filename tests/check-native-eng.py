#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive native ENG over SDL and a disposable MIDI input, capturing both palettes."""
import argparse
import os
from pathlib import Path
import pty
import runpy
import struct
import tempfile
import time
import tty

workflow = runpy.run_path(str(Path(__file__).with_name("check-polyphonic.py")))
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
parser.add_argument("--results", type=Path)
args = parser.parse_args()
results = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-eng-"))
results.mkdir(parents=True, exist_ok=True)
os.environ.pop("DISPLAY", None)
master, slave = pty.openpty()
tty.setraw(slave)


def capture(trial, label):
    folder = trial.home / "Pictures/Screenshots"
    previous = set(folder.glob("*.png"))
    trial.keys("printscreen")
    trial.wait(lambda: len(set(folder.glob("*.png")) - previous) == 1, label)
    shot = (set(folder.glob("*.png")) - previous).pop()
    trial.wait(lambda: shot.read_bytes().endswith(b"IEND\xaeB`\x82"), f"{label} complete PNG")
    assert struct.unpack(">II", shot.read_bytes()[16:24]) == (320, 170)
    shot.rename(trial.root / f"{label}.png")
    return (trial.root / f"{label}.png").read_bytes()


def hold_f(trial):
    # The SDL modifier transitions and F release use the real input router.
    pcm = trial.root / "native-eng.pcm"
    start = pcm.stat().st_size
    for symbol, modifiers, state in [(0x400000E1, 1, 0), (ord("f"), 1, 0),
                                     (ord("f"), 1, 1), (0x400000E1, 0, 1)]:
        os.write(trial.keyboard.fd, struct.pack("=IHH", symbol, modifiers, state))
        time.sleep(.25)
    assert any(pcm.read_bytes()[start:]), "Shift+F produced silent audio"


for dark in (True, False):
    root = results / ("dark" if dark else "light")
    root.mkdir()
    with workflow["DesktopKeyboard"](root, Path(__file__).with_name("polyphonic-sdl-input.c")) as keyboard:
        trial = workflow["Trial"](root, args.binary, keyboard, None, os.ttyname(slave))
        if not dark:
            trial.config.write_text(workflow["apply_palette_config"](trial.config.read_text(), False))
        focus_project = root / "data/0lab/tracks/ENGFOCUS.0tr"
        with trial.launch("native-focus"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
            trial.keys("e", "tab", "c", "tab")
            cutoff = capture(trial, "cutoff-before-paging")
            trial.keys("tab", "c", "c", "c", "tab", "x", "c")
            pan = capture(trial, "pan-before-paging")
            assert capture(trial, "pan-after-repaint") == pan
            trial.keys("tab", "z", "z", "z", "tab")
            assert capture(trial, "cutoff-after-category-change") == cutoff
            trial.keys("tab", "c", "c", "c", "tab", "x", "c")
            assert capture(trial, "pan-after-category-change") == pan
            trial.keys("tab", "z", "z", "z", "tab", "b", "ctrl+s", *"engfocus", "return")
            trial.wait(focus_project.exists, "save the restored Cutoff edit")
            saved = focus_project.read_text()
            assert "base cutoff 0 47\n" in saved
            assert [line for line in saved.splitlines() if line.startswith("base ")] == ["base cutoff 0 47"]
            assert "track a melody amy 31 100 0 " in saved
            trial.wait(lambda: "MIDI input opened" in trial.log.read_text(), "virtual CC input")
            for count, exit_key in enumerate(("q", "escape", "8", "2"), 2):
                cc = 70 + count
                trial.keys("6", exit_key)
                os.write(master, bytes((0xB0, cc, 90)))
                time.sleep(.25)
                if exit_key == "2":
                    trial.keys("1")
                trial.keys("e", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved ENGFOCUS") == count, "save after ENG exit")
                assert focus_project.read_text() == saved
            trial.keys("tab", "c", "tab", "k", "ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved ENGFOCUS") == 6, "save octave cutoff")
            assert "base cutoff 0 59\n" in focus_project.read_text()
            trial.keys("n", "ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved ENGFOCUS") == 7, "save octave return")
            assert focus_project.read_text() == saved
            trial.keys("ctrl+q")
        project = root / "data/0lab/tracks/ENGTEST.0tr"
        with trial.launch("native-eng"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
            trial.keys("e", "5", "f", "return")
            capture(trial, "mono")
            trial.keys("9", "c", "x")
            capture(trial, "partial-page")
            trial.keys("3")
            trial.keys("q", "shift+f", "z", "e", "tab", "c", "tab", "a", "k")
            trial.keys("p", "4", *"other", "return", "z", "space", "c")
            capture(trial, "different-editing-pattern")
            trial.keys("e")
            capture(trial, "automated")
            trial.keys("m")
            capture(trial, "override")
            trial.keys("a", "6", "e")
            capture(trial, "resumed")
            trial.keys("space")
            trial.wait(lambda: "MIDI input opened" in trial.log.read_text(), "virtual CC input")
            trial.keys("6")
            os.write(master, bytes((0xB0, 71, 90)))
            time.sleep(.25)
            hold_f(trial)
            trial.keys("5", "x", "return")
            capture(trial, "poly")
            trial.keys("4", "x", "return", "escape", "escape")
            trial.keys("2", "2")
            capture(trial, "6w6-kit")
            trial.keys("5", "k", "5", "k", "tab", "z", "tab", "7", "escape")
            capture(trial, "cancel-reset")
            trial.keys("space", "7", "return")
            capture(trial, "reset")
            trial.keys("ctrl+s", *"engtest", "return")
            trial.wait(project.exists, "save the scoped reset")
            reset = project.read_text()
            assert "base bd_tune 36 " not in reset and "base sd_tune 38 80\n" in reset
            trial.keys("ctrl+z", "ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved ENGTEST") == 2, "save undone reset")
            small = project.read_text()
            trial.keys("ctrl+y", "ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved ENGTEST") == 3, "live redo")
            assert "base bd_tune 36 " not in project.read_text()
            trial.keys("ctrl+z", "space")
            assert "part 1 0 0 " in small  # AMY is now in Poly mode.
            assert "base cutoff 0 49\n" in small
            assert 'cc_route 1 71 0 0 1 0 ""\n' in small
            playing, editing = small.split('pattern 4 16 0 0 "other"\n', 1)
            assert "point 0 1 58\n" in playing and "\nnote 0 " in playing
            assert "part 1 0 0 4 1 " in playing  # EDIT=4, launch=1.
            assert editing.startswith("timing ")
            assert "base bd_tune 36 50\n" in small and "base sd_tune 38 80\n" in small
            # On 6W6 drum track, 4 opens hierarchical ENG browser focused on Drums -> Schwung 6W6 (depth 1).
            trial.keys("4", "x", "x", "return")
            capture(trial, "replace-kit-confirm")
            trial.keys("return", "tab", "c", "tab", "9")
            capture(trial, "9w9-voice")
            trial.keys("8")
            capture(trial, "routing")
            trial.keys("e", "space", "ctrl+escape")
            capture(trial, "panic")
            trial.keys("ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved ENGTEST") == 4, "save replacement")
            saved = project.read_bytes()
            assert b"9w9" in saved and b'cc_route 1 71 0 0 1 0 ""\n' in saved
            trial.keys("ctrl+q")
        with trial.launch("native-eng-reopen"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
            trial.keys("ctrl+o", "4", *"engtest", "return")
            trial.wait(lambda: "Tracks Opened ENGTEST" in trial.log.read_text(), "reload native sound")
            trial.keys("ctrl+s")
            trial.wait(lambda: "Tracks Saved ENGTEST" in trial.log.read_text(), "resave native sound")
            assert project.read_bytes() == saved
            trial.keys("ctrl+q")
print(f"Native ENG saved-state checks and 320x170 screenshots passed in {results}")
