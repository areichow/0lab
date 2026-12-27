#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive native ENG over SDL and a disposable MIDI input."""
import argparse
import wave
import zipfile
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


root = results / "default"
root.mkdir(exist_ok=True)
with workflow["DesktopKeyboard"](root, Path(__file__).with_name("polyphonic-sdl-input.c")) as keyboard:
    trial = workflow["Trial"](root, args.binary, keyboard, None, os.ttyname(slave))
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
        assert "slot 0 1 6 0 0 0" in saved
        trial.keys("5", "x", "x", "return", "ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved ENGFOCUS") == 8, "save two voices")
        assert "slot 0 1 2 0 0 0" in focus_project.read_text()
        trial.keys("5", "x", "x", "x", "x")
        capture(trial, "six-voice-allocation")
        trial.keys("return", "ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved ENGFOCUS") == 9, "save six voices")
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
        trial.keys("ctrl+shift+o", *"engtest", "return")
        trial.wait(lambda: "Tracks Opened ENGTEST" in trial.log.read_text(), "reload native sound")
        trial.keys("ctrl+s")
        trial.wait(lambda: "Tracks Saved ENGTEST" in trial.log.read_text(), "resave native sound")
        assert project.read_bytes() == saved
        trial.keys("ctrl+q")
    # Create PCM through TRACKS and exercise the WAV chooser and patch library.
    with trial.launch("pcm-pads"):
        trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "PCM boot")
        trial.keys("t", "4", *(["x"] * 5), "return", *"kit", "return", "e", "5")
        for filename, data in (("01_hit.wav", b"\x11\x22"),):
            with wave.open(str(trial.home / filename), "wb") as file:
                file.setparams((1, 2, 44100, 0, "NONE", ""))
                file.writeframes(data * 4096)
        (trial.home / "00_bad.wav").write_bytes(b"RIFF")
        trial.keys("return")
        # Start from the last WAV and move up once to the malformed file.
        trial.keys(*(["x"] * 10), "f", "return")
        picker = capture(trial, "pcm-invalid")
        trial.keys("x", "return")
        time.sleep(.35)
        pad = capture(trial, "pcm-loaded")
        assert pad != picker
        trial.keys("backspace")
        time.sleep(.25)
        empty = capture(trial, "pcm-clear")
        assert pad != empty
        trial.keys("ctrl+z")
        capture(trial, "pcm-undo")
        trial.keys("ctrl+y")
        capture(trial, "pcm-redo")
        trial.keys("ctrl+z", "tab", "return", *(["9"] * 12), *(["f"] * 4))
        capture(trial, "sample-drum-pages")
        trial.keys("return", "tab")
        capture(trial, "pcm-16")
        trial.keys("tab", "return", *(["3"] * 12), *(["x"] * 4), "return", "tab")
        trial.keys("x", "x", "x", "return")
        capture(trial, "pcm-name-prompt")
        trial.keys(*"long", "space", *"hat", "return", "c", "k", "m")
        capture(trial, "pcm-name-choke")
        trial.keys("ctrl+z")
        capture(trial, "pcm-group-undo")
        trial.keys("ctrl+y")
        # The new page follows TIME. Preserve the group and both modulator columns.
        trial.keys("9", "f", "f", "f", "z")
        neutral = capture(trial, "pcm-lfo-default")
        trial.keys("m", "c", "m", "m", "m", "x", "m", "x", "k", "x", "m")
        edited = capture(trial, "pcm-lfo-pair")
        assert edited != neutral
        trial.keys("ctrl+z")
        assert capture(trial, "pcm-lfo-undo") != edited
        trial.keys("ctrl+y")
        assert capture(trial, "pcm-lfo-redo") == edited
        trial.keys("ctrl+p", "4", *"exporttest", "return")
        user = root / "data/0lab/patches/pcm"
        trial.wait(lambda: any(user.glob("*.patch")), "save linked kit")
        trial.keys("8", "2", "return")
        exports = root / "data/0lab/exports"
        trial.wait(lambda: any(exports.glob("*.0lab")), "export kit ZIP")
        package = next(exports.glob("*.0lab"))
        name = package.stem
        assert list(exports.iterdir()) == [package]
        with zipfile.ZipFile(package) as archive:
            assert set(archive.namelist()) == {f"{name}/{name}.patch", f"{name}/01_hit.wav"}
            definition = archive.read(f"{name}/{name}.patch")
            assert b'"01_hit.wav"' in definition and bytes(trial.home) not in definition
            assert b'5 "long hat"' in definition
            for param in (b'lfo1_dest/36" 1', b'lfo2_dest/36" 3', b'lfo2_wave/36" 1',
                          b'lfo2_depth/36" 35', b'lfo2_freq/36" 51'):
                assert param in definition, (param, definition)
            assert archive.read(f"{name}/01_hit.wav") == (trial.home / "01_hit.wav").read_bytes()
        incoming = trial.home / "zz.0lab"
        with zipfile.ZipFile(incoming, "w") as bad:
            bad.writestr(f"{name}/{name}.patch", definition)
            bad.writestr(f"{name}/../escape.wav", b"outside")
        trial.keys("escape", "ctrl+s", *"pcmpad", "return")
        snapshot = root / "data/0lab/tracks/PCMPAD.0tr"
        trial.wait(snapshot.exists, "save project with PCM kit")
        original = snapshot.read_bytes()
        assert original.count(b'01_hit.wav') == 1 and b'00_bad.wav' not in original
        assert b'5 "long hat"' in original
        trial.keys("q")
        capture(trial, "pcm-named-seq")
        trial.keys("e", "4", "return", "x")
        capture(trial, "pcm-browser-second")
        trial.keys("return", "ctrl+s")
        trial.wait(lambda: b"kick.wav" in snapshot.read_bytes(), "select DR-110 from ENG browser")
        assert b"long hat" not in snapshot.read_bytes()
        trial.keys("ctrl+p", "z", "x", "c")
        capture(trial, "pcm-factory-group")
        trial.keys("return")
        capture(trial, "pcm-factory-loaded")
        trial.keys("escape", "ctrl+s")
        trial.wait(lambda: b"kd1.wav" in snapshot.read_bytes(), "recall CR-78")
        trial.keys("ctrl+p", "z", "x", "c", "x", "return", "escape")
        capture(trial, "pcm-factory-pad")
        trial.keys("ctrl+s")
        trial.wait(lambda: b"kick.wav" in snapshot.read_bytes(), "recall DR-110")
        assert b"kd1.wav" not in snapshot.read_bytes()
        trial.keys("ctrl+p", "z", "x", "c", "8", *"cartridge", "return")
        trial.wait(lambda: len(list(user.glob("*.patch"))) == 2, "save portable kit")
        assert any(file.read_bytes().count(b"RIFF") == 6 for file in user.glob("*.patch"))
        trial.keys("escape", "o", "8", *(["x"] * 16), "return")
        installed = user / name / (name + ".patch")
        time.sleep(.25)
        assert not installed.parent.exists() and not (user.parent / "escape.wav").exists()
        incoming.write_bytes(package.read_bytes())
        trial.keys("escape", "8", *(["x"] * 16), "return")
        trial.wait(installed.exists, "import shared Sample Drums kit through FILES")
        assert installed.read_bytes() == definition
        assert (installed.parent / "01_hit.wav").read_bytes() == (trial.home / "01_hit.wav").read_bytes()
        assert b"kick.wav" in snapshot.read_bytes()
        trial.keys("e", "ctrl+p", "9", "return", "escape", "ctrl+s")
        trial.wait(lambda: b'5 "long hat"' in snapshot.read_bytes(), "recall imported User kit")
        assert bytes(installed.parent) in snapshot.read_bytes()
        assert b"base lfo1_dest 36 1" in snapshot.read_bytes()
        assert b"base lfo2_freq 36 51" in snapshot.read_bytes()
        trial.keys("ctrl+q")

print(f"Native ENG saved-state checks and 320x170 screenshots passed in {results}")
