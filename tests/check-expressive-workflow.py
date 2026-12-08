#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive the production keyboard and raw-MIDI routes through the editing workflow."""
import argparse
import array
import importlib.util
import math
import os
from pathlib import Path
import pty
import pwd
import re
import sys
import tempfile
import time
import tty
import wave

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("workflow", Path(__file__).with_name("check-polyphonic.py"))
workflow = importlib.util.module_from_spec(spec)
spec.loader.exec_module(workflow)
workflow.KEY["="] = 13
STEP = 24000
GRID = re.compile(rb"pattern (\d+) (\d+) \d+ \d+ \"([^\"]+)\"\n((?:timing|note|point)[^\n]*\n(?:note [^\n]+\n|point [^\n]+\n)*)")


def patterns(data):
    return [(int(i), int(n), name, [tuple(map(int, row.split()[1:])) for row in rows.splitlines() if row.startswith(b"note ")],
             [tuple(row.split()[1:]) for row in rows.splitlines() if row.startswith(b"point ")])
            for i, n, name, rows in GRID.findall(data)]


def take(trial, midi, channel, alter_timing=False):
    on, off, cc = 0x90 | channel, 0x80 | channel, 0xb0 | channel
    trial.keys("ctrl+e", "5", "space")
    time.sleep(.055)
    os.write(midi, bytes((on, 60, 79, on, 64, 96, cc, 74, 37)))
    time.sleep(.07)
    os.write(midi, bytes((on, 60, 88)))
    time.sleep(.065)
    os.write(midi, bytes((off, 60, 0, cc, 74, 106)))
    if alter_timing:
        trial.keys("ctrl+shift+l", "ctrl+=")
    time.sleep(.09)
    os.write(midi, bytes((off, 60, 0, off, 64, 0)))
    time.sleep(.30)
    os.write(midi, bytes((on, 67, 104)))
    time.sleep(.15)
    os.write(midi, bytes((off, 67, 0)))
    time.sleep(1.45)
    trial.keys("space")


def save(trial, name, new=True):
    if new:
        trial.keys("ctrl+o", "2", *name.lower(), "return")
    else:
        trial.keys("ctrl+s")
    path = trial.root / "data/zeroacid/tracks" / (name + ".ztrack")
    trial.wait(path.exists, "save " + name)
    return path.read_bytes()


parser = argparse.ArgumentParser()
parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
parser.add_argument("--zero", action="store_true")
parser.add_argument("--no-lv2", action="store_true")
parser.add_argument("--results", type=Path)
opts = parser.parse_args()
root = (opts.results or Path(tempfile.mkdtemp(prefix="zeroacid-expressive-"))).resolve()
root.mkdir(parents=True, exist_ok=True)
user = pwd.getpwnam("rev") if opts.zero else None
master, slave = pty.openpty()
tty.setraw(slave)
if user:
    os.chown(os.ttyname(slave), user.pw_uid, user.pw_gid)
keyboard = workflow.DeviceKeyboard() if user else workflow.DesktopKeyboard(root, Path(__file__).with_name("polyphonic-sdl-input.c"))
keyboard.repeat_alt = False
with keyboard:
    trial = workflow.Trial(root, opts.binary, keyboard, user, os.ttyname(slave))
    with trial.config.open("a") as conf:
        conf.write("tracks.undo=Ctrl+Shift+Z\ntrack_patterns.double=Ctrl+Shift+O\n")
    os.chdir(root)
    sample_path = root / "sample"
    if not opts.no_lv2:
        with wave.open(str(sample_path), "wb") as sample:
            sample.setparams((1, 2, 44100, 0, "NONE", "not compressed"))
            sample.writeframes(array.array("h", (int(13000 * math.sin(i * .0373)) for i in range(22050))).tobytes())
    with trial.launch("expressive"):
        trial.enter()
        trial.wait(lambda: "Polyphonic MIDI input opened" in trial.log.read_text(), "raw MIDI endpoint")
        if opts.no_lv2:
            channel = 0
        else:
            # The stock inventory contains three SO synths, padthv1 and samplv1.
            trial.keys("ctrl+i", "p", "d", "d", "d", "d", "return")
            time.sleep(.7)
            trial.keys("u", *sample_path.name, "return")
            time.sleep(.7)
            channel = 2
        trial.keys("ctrl+l", "h")
        os.write(master, bytes((0xb0 | channel, 74, 64)))
        time.sleep(.14)
        take(trial, master, channel)
        straight = save(trial, "STRAIGHT")
        base_id, _, _, straight_notes, straight_points = patterns(straight)[-1 if not opts.no_lv2 else 0]
        assert len(straight_notes) == 4 and any(n[0] % STEP and n[1] % STEP for n in straight_notes)
        assert [n[2:] for n in straight_notes] == [(60, 79), (64, 96), (60, 88), (67, 104)]
        assert len(straight_points) >= 2
        block_ticks = 256 * 96000 * 120 / (44100 * 60)
        edges = [tick for start, length, _, _ in straight_notes for tick in (start, start + length)]
        assert all(abs(tick - round(tick / block_ticks) * block_ticks) <= 1 for tick in edges)
        print(f"Straight render resolution {256 / 44.1:.3f} ms; note edges {edges}", flush=True)
        if not opts.no_lv2:
            assert b'asset "sample-0.wav" 44144' in straight
        trial.keys("ctrl+b", "n", *"loose", "return")
        trial.keys(*(["ctrl+shift+l"] * 10))
        take(trial, master, channel, alter_timing=True)
        loose = save(trial, "LOOSE")
        source = patterns(loose)[-1 if not opts.no_lv2 else 1]
        assert source[0] != base_id and len(source[3]) == 4 and len(source[4]) >= 2
        assert b"settings 121 " in loose and re.search(rb"\b61 0 ", loose)
        assert [n[2:] for n in source[3]] == [n[2:] for n in straight_notes]
        assert any(n[0] % STEP for n in source[3])
        # Play the selected take, and exercise cancellation and input ownership.
        trial.keys("ctrl+b", "return", "space", "q", "space", "ctrl+v", "escape")
        trial.keys("q", "f", "f", "7", "return", "space")
        grid = save(trial, "GRID")
        quantized = next(p for p in patterns(grid) if p[0] == source[0])
        assert quantized[3] != source[3] and all(n[0] % STEP == 0 for n in quantized[3])
        assert all(int(p[0]) % STEP == 0 for p in quantized[4])
        trial.keys("ctrl+z", "ctrl+shift+z")
        restored = save(trial, "RESTORE")
        assert next(p for p in patterns(restored) if p[0] == source[0])[3:] == source[3:]
        trial.keys("ctrl+y")
        redone = save(trial, "REDONE")
        assert next(p for p in patterns(redone) if p[0] == source[0])[3:] == quantized[3:]
        trial.keys("ctrl+shift+z", "ctrl+b", "ctrl+c", "ctrl+v", "c", "f", "f", "f", "g", "g",
                   "7", "7", "7", "return", "o", "ctrl+shift+o")
        final = save(trial, "FINAL")
        original = next(p for p in patterns(final) if p[0] == source[0])
        duplicate = next(p for p in patterns(final) if p[0] != source[0] and p[2] == source[2])
        assert original[3:] == source[3:] and duplicate[1] == 32
        kept_notes = [n for n in source[3] if n[0] >= 4 * STEP]
        kept_points = [point for point in source[4] if int(point[0]) >= 4 * STEP]
        assert kept_notes and duplicate[3] == kept_notes + [(n[0] + 16 * STEP, *n[1:]) for n in kept_notes]
        assert duplicate[4] == kept_points + [(str(int(p[0]) + 16 * STEP).encode(), *p[1:]) for p in kept_points]
        if not opts.no_lv2:
            trial.keys("ctrl+t", "h", "b", "ctrl+e", "ctrl+c", "ctrl+i", "backspace", "return")
            trial.keys("ctrl+shift+z")
            restored_track = save(trial, "REFS")
            assert b"assign 4 1 " + str(duplicate[0]).encode() in restored_track
            assert b'asset "sample-0.wav" 44144' in restored_track
            trial.keys("6", "alt+2", "ctrl+i", "backspace", "return", "ctrl+e", "ctrl+v")
            duplicate_track = save(trial, "TRACKCOPY")
            assert b"assign 4 1 " not in duplicate_track
            assert re.search(rb"part 5 3 ", duplicate_track) and b'asset "sample-0.wav" 44144' in duplicate_track
            assert all(p[0] not in {base_id, source[0], duplicate[0]} for p in patterns(duplicate_track))
        trial.keys("ctrl+q")
    sample_path.unlink(missing_ok=True)
    trial.config.write_text(trial.config.read_text().replace("dark_mode=1", "dark_mode=0"))
    with trial.launch("expressive-reopen"):
        trial.enter()
        trial.keys("ctrl+o", "3", *"final", "return")
        trial.wait(lambda: "Tracks Opened FINAL" in trial.log.read_text(), "reopen edited project")
        trial.keys("ctrl+s")
        trial.wait(lambda: "Tracks Saved FINAL" in trial.log.read_text(), "resave reopened project")
        assert (root / "data/zeroacid/tracks/FINAL.ztrack").read_bytes() == final
        trial.keys("space", "ctrl+r")
        time.sleep(2.45)
        trial.keys("ctrl+r", "space", "ctrl+q")
    if not opts.no_lv2:
        trial.capture(next(trial.wavs.glob("*.wav")))
    print(f"Expressive workflow passed. Results: {root}", flush=True)
os.close(master)
os.close(slave)
