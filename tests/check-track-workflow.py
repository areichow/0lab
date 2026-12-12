#!/usr/bin/env python3
"""Verify track projects from the normal keyboard route and profile playback on the Zero."""
import argparse
import importlib.util
import os
from pathlib import Path
import pty
import pwd
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import tty

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("workflow", Path(__file__).with_name("check-polyphonic.py"))
workflow = importlib.util.module_from_spec(spec)
spec.loader.exec_module(workflow)
workflow.KEY["tab"] = 15


def prepare(path, options):
    build = Path(options.binary).parent
    with tempfile.TemporaryDirectory(prefix="zeroacid-track-fixture-") as scratch:
        generator = Path(scratch) / "generate"
        subprocess.run([
            "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Isrc/model",
            str(Path(__file__).with_name("track-workflow-fixture.cpp")),
            str(build / "libzeroacid_model.a"), str(build / "libzeroacid_amy.a"),
            "-pthread", "-o", str(generator),
        ], check=True)
        size = "dense" if options.dense else "sparse" if options.sparse else "normal"
        subprocess.run([generator, path, size, "physical" if options.physical_midi else "pty",
                        "midi" if options.midi_output else "audio"], check=True)


def hold_take(keyboard, user):
    for down in (True, False):
        if user:
            event = workflow.EVENT.pack(0, 0, 1, workflow.KEY["0"], int(down))
            event += workflow.EVENT.pack(0, 0, 0, 0, 0)
        else:
            event = struct.pack("=IHH", ord("0"), 0, 0 if down else 1)
        os.write(keyboard.fd, event)
        time.sleep(.55 if down else .08)

parser = argparse.ArgumentParser()
parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
parser.add_argument("--zero", action="store_true")
parser.add_argument("--dense", action="store_true")
parser.add_argument("--sparse", action="store_true")
parser.add_argument("--physical-midi", action="store_true")
parser.add_argument("--midi-output", action="store_true")
parser.add_argument("--results", type=Path)
parser.add_argument("--prepare", type=Path, help="generate a reusable starting project from a desktop build")
parser.add_argument("--fixture", type=Path, help="use a starting project generated with --prepare")
options = parser.parse_args()
if options.prepare:
    prepare(options.prepare, options)
    sys.exit(0)
if options.zero and not options.fixture:
    parser.error("--zero requires a starting project generated on the workstation with --prepare")
os.environ.pop("DISPLAY", None)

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
    project.parent.mkdir(parents=True, exist_ok=True)
    if options.fixture:
        shutil.copyfile(options.fixture, project)
    else:
        prepare(project, options)
    if options.midi_output:
        project.write_bytes(project.read_bytes().replace(b"WORKFLOW:0", os.ttyname(endpoint).encode()))
        config = trial.config.read_text().replace("[external]\n", f"[external]\ndestination={os.ttyname(endpoint)}\n")
        trial.config.write_text(config)
    if user:
        for entry in (project, *project.parents):
            os.chown(entry, user.pw_uid, user.pw_gid)
            if entry == root:
                break

    def reopen():
        trial.keys("ctrl+o", "4", *"oddtrack", "return")
        trial.wait(lambda: "Tracks Opened ODDTRACK" in trial.log.read_text(), "open track project")

    def save(number=1):
        trial.keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved ODDTRACK") == number, "save track project")
        return project.read_bytes()

    with trial.launch("tracks"):
        reopen()
        trial.keys("p", "5", *"break", "return", "7", "7", "m")
        if options.dense or options.sparse:
            trial.keys("2", "a", *(["9"] * 16), "m")
        if options.midi_output:
            trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "MIDI output port")
        snapshot = save()
        assert snapshot.startswith(b"ZEROACID TRACKS 11\n")
        assert b'"Bass 64"' in snapshot and b'"Chords 128"' in snapshot and b'"Drums 15"' in snapshot
        created = re.search(rb'(?im)^pattern (\d+) .* "break"$', snapshot)
        assert created, "Expected the edited Break pattern"
        assert b"\nchain 4 2\n" in snapshot and b"\nchain " + created[1] + b" 2\n" in snapshot
        if options.dense or options.sparse:
            assert b"point 21600000 " in snapshot and any(b"point %d " % (step * 24000) in snapshot for step in (256, 512))
        started = time.monotonic()
        trial.keys("ctrl+r")  # From stop in Song mode, record the arrangement and its engine tail.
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
            print(f"Song MIDI: {len(midi)} bytes, {midi.count(0xf8)} clocks, note on/off and start/stop", flush=True)
        else:
            trial.wait(trial.recording_ready, "song WAV tail", timeout=24)
        print(f"Song and tail elapsed {time.monotonic() - started:.3f}s", flush=True)
        workflow.profile_rss(trial)
        trial.keys("ctrl+q")
    trial.capture(next(trial.wavs.glob("*.wav")))
    with trial.launch("track-reopen"):
        reopen()
        assert save() == snapshot
        if not options.dense and not options.sparse and not options.midi_output:
            trial.keys("w", "8", "w", "g", "3", "return")
            hold_take(keyboard, user)
            trial.keys("escape")
            assert save(2).split(b"\npart 3 ", 1)[1] == snapshot.split(b"\npart 3 ", 1)[1]
            hold_take(keyboard, user)
            trial.keys("return", "space")
            if not options.physical_midi:
                time.sleep(.25)
                os.write(master, bytes((0x93, 36, 100, 0x83, 36, 0, 0x90, 55, 90, 0x80, 55, 0)))
            time.sleep(2.2)
            trial.keys("space")
            save(3)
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
