#!/usr/bin/env python3
"""Verify track projects from the normal keyboard route and profile playback on the Zero."""
import argparse
import importlib.util
import os
from pathlib import Path
import pty
import pwd
import sys
import tempfile
import time
import tty

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("workflow", Path(__file__).with_name("check-polyphonic.py"))
workflow = importlib.util.module_from_spec(spec)
spec.loader.exec_module(workflow)
workflow.KEY["="] = 13

parser = argparse.ArgumentParser()
parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
parser.add_argument("--zero", action="store_true")
parser.add_argument("--dense", action="store_true")
parser.add_argument("--sparse", action="store_true")
parser.add_argument("--physical-midi", action="store_true")
parser.add_argument("--midi-output", action="store_true")
parser.add_argument("--results", type=Path)
options = parser.parse_args()

root = options.results or Path(tempfile.mkdtemp(prefix="zeroacid-track-"))
root.mkdir(exist_ok=True, parents=True)
user = pwd.getpwnam("rev") if options.zero else None
master, slave = pty.openpty()
tty.setraw(slave)
if user:
    os.chown(os.ttyname(slave), user.pw_uid, user.pw_gid)
if options.midi_output:
    out, endpoint = pty.openpty()
    tty.setraw(endpoint)
    os.set_blocking(out, False)
    if user:
        os.chown(os.ttyname(endpoint), user.pw_uid, user.pw_gid)
keyboard = workflow.DeviceKeyboard() if user else workflow.DesktopKeyboard(root, Path(__file__).with_name("polyphonic-sdl-input.c"))
with keyboard:
    trial = workflow.Trial(root, options.binary, keyboard, user, "" if options.physical_midi else os.ttyname(slave))
    project = root / "data/zeroacid/tracks/ODDTRACK.ztrack"
    if options.midi_output:
        config = trial.config.read_text().replace("[external]\n", f"[external]\ndestination={os.ttyname(endpoint)}\n")
        trial.config.write_text(config)
    with trial.launch("tracks"):
        trial.enter()
        trial.keys("ctrl+o", "g")
        trial.wait(lambda: trial.log.read_text().count("Tracks Track project ready") == 2, "track workspace")
        if options.dense or options.sparse or options.physical_midi:
            trial.keys("ctrl+o", "d" if options.dense else "l" if options.sparse else "i")
            trial.wait(lambda: trial.log.read_text().count("Tracks Track project ready") == 3, "example preset")
        trial.keys("ctrl+e", "6", "ctrl+k", "h", "8", "ctrl+e", "ctrl+n", "n", *"break", "return")
        trial.keys("8", "8", "ctrl+e", "z", "d", "x", "ctrl+e", "ctrl+n", "ctrl+n", "h", "8")
        if options.dense or options.sparse:
            trial.keys("2", "ctrl+e", "alt+d", "alt+d", "ctrl+k", "h")
        if options.midi_output:
            trial.keys("ctrl+e", "ctrl+n", "ctrl+n", "ctrl+n", "m", *"out", "return")
            trial.keys("f", "f", "8", "f", "f", "8", "8", "ctrl+e", "z", "ctrl+t", "b")
            trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "v6 MIDI output port")
        trial.keys("ctrl+t", "a", "ctrl+s", *"oddtrack", "return")
        trial.wait(lambda: "Tracks Saved ODDTRACK" in trial.log.read_text(), "v6 save")
        snapshot = project.read_bytes()
        assert snapshot.startswith(b"ZEROACID TRACKS 10\n")
        assert b'"Bass 64"' in snapshot and b'"Chords 128"' in snapshot and b'"Drums 15"' in snapshot
        assert b'"BREAK"' in snapshot or b'"break"' in snapshot
        assert b"chain 4 2" in snapshot
        if options.dense or options.sparse:
            assert b"point 21600000 " in snapshot and any(b"point %d " % (step * 24000) in snapshot for step in (256, 512))
        trial.keys("ctrl+r")
        started = time.monotonic()
        time.sleep(.7)
        trial.keys("ctrl+=")
        if options.midi_output:
            midi = bytearray()
            while not trial.recording_ready():
                assert time.monotonic() - started < 24, "song WAV tail timeout"
                midi.extend(workflow.drain_output(out))
                time.sleep(.05)
            midi.extend(workflow.drain_output(out))
            (root / "track-midi.bin").write_bytes(midi)
            assert 0xfa in midi and 0xfc in midi and midi.count(0xf8) >= 700, len(midi)
            assert bytes((0x90, 48, 95)) in midi and bytes((0x80, 48, 0)) in midi
            print(f"v6 MIDI: {len(midi)} bytes, {midi.count(0xf8)} clocks, note on/off and start/stop", flush=True)
        else:
            trial.wait(trial.recording_ready, "song WAV tail", timeout=24)
        print(f"Song and tail elapsed {time.monotonic() - started:.3f}s", flush=True)
        workflow.profile_rss(trial)
        trial.keys("ctrl+q", "return")
    trial.capture(next(trial.wavs.glob("*.wav")))
    with trial.launch("track-reopen"):
        trial.enter()
        trial.keys("ctrl+o", "3", *"oddtrack", "return")
        trial.wait(lambda: "Tracks Opened ODDTRACK" in trial.log.read_text(), "v6 reopen")
        trial.keys("ctrl+s")
        trial.wait(lambda: "Tracks Saved ODDTRACK" in trial.log.read_text(), "v6 resave")
        assert project.read_bytes() == snapshot
        if not options.dense and not options.sparse and not options.midi_output:
            trial.keys("ctrl+t", "p", "6", "ctrl+e", "ctrl+n", "a", "ctrl+e", "5", "return", "space")
            if not options.physical_midi:
                time.sleep(.25)
                os.write(master, bytes((0x93, 36, 100, 0x83, 36, 0, 0x90, 55, 90, 0x80, 55, 0)))
            time.sleep(2.2)
            trial.keys("space", "ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved ODDTRACK") == 2, "recorded save")
            drums = project.read_text().split('"Drums 15"\n', 1)[1].split("pattern ", 1)[0]
            assert "note " in drums
            before = snapshot.decode().split('"Drums 15"\n', 1)[1].split("pattern ", 1)[0]
            assert drums != before, "The preceding take was not replaced"
            print("Recorded drum note rows:", [line for line in drums.splitlines() if line.startswith("note ")])
            if not options.physical_midi:
                assert " 36 100\n" in drums and " 55 90\n" not in drums, drums
        trial.keys("ctrl+q")
    print(f"Track workflow passed. Results: {root}", flush=True)
os.close(master)
os.close(slave)
if options.midi_output:
    os.close(out)
    os.close(endpoint)
