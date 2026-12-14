#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise ROUTE/FX page one using SDL input, screenshots and disk audio."""
import argparse
import array
import math
import os
from pathlib import Path
import re
import runpy
import shlex
import shutil
import struct
import subprocess
import tempfile
import time

TESTS = Path(__file__).resolve().parent
workflow = runpy.run_path(str(TESTS / "check-polyphonic.py"))
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
parser.add_argument("--results", type=Path)
parser.add_argument("--timing", action="store_true", help="measure individual operations with slow LV2 setup and save")
parser.add_argument("--require-continuity", action="store_true", help="fail on missed frames in timed edit windows")
args = parser.parse_args()
results = (args.results or Path(tempfile.mkdtemp(prefix="zeroacid-fx-"))).resolve()
results.mkdir(parents=True, exist_ok=True)
os.environ.pop("DISPLAY", None)

lv2 = results / "lv2"
bundle = lv2 / "lv2-effect.lv2"
shutil.copytree(TESTS / "fixtures/lv2-effect.lv2", bundle)
# The host adds system bundles to LV2_PATH, so sort the fixture names first.
metadata = bundle / "effect.ttl"
metadata.write_text(metadata.read_text().replace('doap:name "', 'doap:name "! ') + """
<urn:zeroacid:test:broken-effect> a lv2:Plugin ;
    doap:name "! Z Broken Effect Fixture" ;
    lv2:port
        [ a lv2:InputPort, lv2:AudioPort ; lv2:index 0 ; lv2:symbol "in" ; lv2:name "In" ],
        [ a lv2:OutputPort, lv2:AudioPort ; lv2:index 1 ; lv2:symbol "out" ; lv2:name "Out" ] .
""")
manifest = bundle / "manifest.ttl"
manifest.write_text(manifest.read_text() + """
<urn:zeroacid:test:broken-effect> a lv2:Plugin ; lv2:binary <fixture.so> ; rdfs:seeAlso <effect.ttl> .
""")
flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "lv2"], text=True))
subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared", *flags,
                str(TESTS / "lv2-effect-fixture.c"), "-o", str(bundle / "fixture.so")], check=True)
os.environ["LV2_PATH"] = str(lv2)


def screenshot(trial, label):
    folder = trial.home / "Pictures/Screenshots"
    previous = set(folder.glob("*.png"))
    trial.keys("printscreen")
    trial.wait(lambda: len(set(folder.glob("*.png")) - previous) == 1, label)
    shot = (set(folder.glob("*.png")) - previous).pop()
    trial.wait(lambda: shot.read_bytes().endswith(b"IEND\xaeB`\x82"), f"{label} complete PNG")
    image = shot.read_bytes()
    assert struct.unpack(">II", image[16:24]) == (320, 170)
    shot.rename(trial.root / f"{label}.png")
    return image


def project_data(path):
    saved = path.read_bytes().split(b"\n")
    chain = [shlex.split(row.decode()) for row in saved if row.startswith(b"fx ")][:4]
    points = [row for row in saved if row.startswith(b"point ")]
    notes = [row for row in saved if row.startswith(b"note ")]
    assert len(chain) == 4 and notes
    return chain, points, notes


def save(trial, path):
    saves = trial.log.read_text().count("Tracks Saved FXTEST")
    trial.keys("ctrl+s", *(list("fxtest") + ["return"] if not path.exists() else []))
    trial.wait(lambda: trial.log.read_text().count("Tracks Saved FXTEST") == saves + 1, "save FX project")
    return project_data(path)


def audio(trial, label, seconds=2.2):
    pcm = trial.root / (label + ".pcm")
    trial.wait(pcm.exists, "SDL disk PCM")
    start = pcm.stat().st_size
    time.sleep(seconds)
    chunk = pcm.read_bytes()[start:]
    stereo = array.array("h", chunk[:len(chunk) // 4 * 4])
    left, right = stereo[::2], stereo[1::2]
    energy = sum(l * l + r * r for l, r in zip(left, right))
    assert max(map(abs, stereo), default=0) > 100, "Sequence produced silent PCM"
    return 2 * sum(l * r for l, r in zip(left, right)) / energy


def timed_workflow():
    os.environ.update(ZEROACID_TRACE_AUDIO="1", ZEROACID_TEST_FX_SLOW="1")
    root = results / "timing"
    root.mkdir()
    windows = []
    monotonic_us = lambda: time.monotonic_ns() // 1000
    with workflow["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
        trial = workflow["Trial"](root, args.binary, keyboard, None, "")
        project = root / "data/zeroacid/tracks/FXTEST.ztrack"
        with trial.launch("fx-timing"):
            def time_operation(label, operation):
                start = monotonic_us()
                operation()
                time.sleep(.65)
                windows.append((label, start, monotonic_us()))

            def time_keys(label, *keys):
                time_operation(label, lambda: trial.keys(*keys))

            trial.keys("shift+f", "z")
            save(trial, project)
            trial.keys("r", "space")
            time.sleep(.4)
            time_keys("steady playback")
            time_keys("discovery", "5")
            time_keys("load Drive", "return")
            trial.keys("x", "5", *(["x"] * 10))
            time_keys("load LV2", "return")
            trial.keys("5", *(["x"] * 12), "return")
            time_keys("failed replacement", "return")
            # Two-stage move includes saving the live LV2 instance for history.
            trial.keys("6", "x")
            time_keys("move LV2", "return")
            time_operation("save moved rack", lambda: save(trial, project))
            rack, points, notes = project_data(project)
            assert rack[2][3] == "urn:zeroacid:test:stereo-effect", rack
            trial.keys("5", "return")
            time_keys("replace LV2 with Drive", "return")
            trial.keys("f", "5", *(["x"] * 10))
            time_keys("load LV2 again", "return")
            time_operation("save replaced rack", lambda: save(trial, project))
            rack, moved_points, moved_notes = project_data(project)
            assert rack[1][3] == "urn:zeroacid:test:stereo-effect" and rack[2][1:3] == ["1", "1"], rack
            assert moved_points == points and moved_notes == notes
            trial.keys("ctrl+o", "4", *"fxtest")
            time_keys("reopen", "return")
            trial.wait(lambda: "Tracks Opened FXTEST" in trial.log.read_text(), "reopen while playing")
            trial.keys("r", "space")
            assert audio(trial, "fx-timing", .8) < -.65
            trial.keys("ctrl+escape", "ctrl+q")

    trace_row = re.compile(
        r"Audio window start_us=(\d+) end_us=(\d+) renders=(\d+) busy=(\d+) peak_us=(\d+) missed=(\d+)")
    traces = []
    startup = []
    first_window = True
    for line in trial.log.read_text().splitlines():
        if line.startswith("Audio queue missed "):
            first_window = True
        match = trace_row.fullmatch(line)
        if not match:
            continue
        (startup if first_window else traces).append(tuple(map(int, match.groups())))
        first_window = False
    assert traces and startup, "Run the matching executable with audio window tracing enabled"
    print(f"audio stream startup misses={sum(row[5] for row in startup)} across {len(startup)} streams")
    failures = []
    for label, start, end in windows:
        rows = [row for row in traces if start <= row[1] < end]
        frames = sum(row[5] for row in rows)
        print(f"{label:25} missed={frames:5d} busy={sum(row[3] for row in rows):3d} "
              f"producer_peak_us={max((row[4] for row in rows), default=0):4d} "
              f"blocks={sum(row[2] for row in rows)}")
        if frames:
            failures.append(label)
    if args.require_continuity:
        assert not failures, failures


if args.timing:
    timed_workflow()
    raise SystemExit


for dark in (True, False):
    root = results / ("dark" if dark else "light")
    root.mkdir()
    with workflow["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
        trial = workflow["Trial"](root, args.binary, keyboard, None, "")
        if not dark:
            trial.config.write_text(trial.config.read_text().replace("dark_mode=1", "dark_mode=0"))
        project = root / "data/zeroacid/tracks/FXTEST.ztrack"
        with trial.launch("effects"):
            trial.wait(lambda: "ZeroAcid v2 boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
            trial.keys("shift+f", "z", "r")
            empty = screenshot(trial, "empty")
            trial.keys("9")
            macros = screenshot(trial, "hub-page-2")
            trial.keys("9")
            assert screenshot(trial, "hub-page-3") != macros
            trial.keys("3")
            assert screenshot(trial, "hub-back-to-page-2") == macros
            trial.keys("r")
            assert screenshot(trial, "r-starts-on-page-1") == empty

            trial.keys("5")
            screenshot(trial, "load-internal")
            trial.keys("return", "tab", "k", "x", "x", "x", "x", "m")
            screenshot(trial, "last-slider")
            trial.keys("tab", "x", "5", *(["x"] * 11))
            screenshot(trial, "unavailable-plugin")
            trial.keys("return", "x", "return")  # Unsupported metadata, then a failed probe.
            time.sleep(.4)
            screenshot(trial, "failed-probe")
            trial.keys("f", "f")
            screenshot(trial, "load-lv2")
            trial.keys("return")
            time.sleep(.4)
            loaded, points, notes = save(trial, project)
            assert not points
            assert loaded[0][1:6] == ["1", "1", "", "0", "5"]
            assert math.isclose(float(loaded[0][8]), 15.6, abs_tol=1e-5)
            assert math.isclose(float(loaded[0][12]), -2.64, abs_tol=1e-5)
            assert loaded[1][1:6] == ["2", "0", "urn:zeroacid:test:stereo-effect", "0", "0"]

            trial.keys("5", "return")  # Try replacing the LV2 insert with Drive.
            screenshot(trial, "replace-confirmation")
            trial.keys("8", "x", "space", "escape")
            assert save(trial, project) == (loaded, points, notes)
            trial.keys("5", *(["x"] * 12), "return", "return")
            time.sleep(.4)
            assert save(trial, project) == (loaded, points, notes)
            trial.keys("f", "a", "4", "x", "x", "return", "tab", "m", "r")
            _, points, _ = save(trial, project)
            assert len(points) == 1 and points[0].split()[:3] == [b"point", b"0", b"1144"], points
            assert math.isclose(float(points[0].split()[3]), 15.96, abs_tol=1e-5), points

            trial.keys("space")
            wet = audio(trial, "effects")
            assert wet < -.8, wet
            trial.keys("x", "4")
            dry = audio(trial, "effects")
            assert dry > .8, dry
            trial.keys("4", "f", "6", "x", "x")
            screenshot(trial, "move-preview")
            trial.keys("escape", "space")
            assert save(trial, project) == (loaded, points, notes)
            trial.keys("space", "6", "x", "x", "return")
            screenshot(trial, "moved-playing")
            moved_wet = audio(trial, "effects")
            assert moved_wet < -.65, moved_wet
            trial.keys("space")
            moved, moved_points, moved_notes = save(trial, project)
            assert moved == [loaded[1], loaded[2], loaded[0], loaded[3]]
            assert moved_points == [points[0].replace(b" 1144 ", b" 1176 ")] and moved_notes == notes
            trial.keys("ctrl+z")
            assert save(trial, project) == (loaded, points, notes)
            trial.keys("ctrl+y")
            assert save(trial, project) == (moved, moved_points, notes)

            trial.keys("7")
            screenshot(trial, "reset-confirmation")
            trial.keys("escape", "8")
            screenshot(trial, "remove-confirmation")
            trial.keys("escape")
            assert save(trial, project) == (moved, moved_points, notes)
            trial.keys("7", "return")
            reset, reset_points, _ = save(trial, project)
            assert float(reset[2][8]) == 12 and float(reset[2][12]) == -3
            assert reset_points == moved_points
            trial.keys("ctrl+z", "8", "return")
            removed, removed_points, _ = save(trial, project)
            assert removed[2] == loaded[2] and not removed_points
            trial.keys("ctrl+z")
            assert save(trial, project) == (moved, moved_points, notes)
            trial.keys("ctrl+q")

        # The fixture also exercises the routing-only page using a project MIDI track.
        source = project.read_bytes()
        midi = re.sub(rb"(?m)^track b melody amy \d+(.*)$", rb"track b melody midi 0\1\noutput - 2 0 0 1 7 10 74",
                      source, count=1)
        midi = re.sub(rb"(?m)^slot 1 2 \d+ ", b"slot 1 2 0 ", midi, count=1)
        midi = midi.replace(b"part b amy\n", b"part b midi\n").replace(b"controls b amy ", b"controls b midi ")
        midi = re.sub(rb"(?m)^part 2 0 ", b"part 2 2 ", midi, count=1)
        assert b"track b melody midi " in midi and b"part 2 2 " in midi
        project.with_name("FXMIDI.ztrack").write_bytes(midi)
        with trial.launch("fx-reopen"):
            trial.keys("ctrl+o", "4", *"fxtest", "return")
            trial.wait(lambda: "Tracks Opened FXTEST" in trial.log.read_text(), "reopen FX project")
            trial.keys("r", "space")
            assert audio(trial, "fx-reopen") < -.65
            trial.keys("ctrl+escape")
            screenshot(trial, "panic")
            assert save(trial, project) == (moved, moved_points, notes)
            # Pick an FX parameter on the macro page, then compare preview
            # and Alt through the saved Base. Cancel leaves the binding intact.
            def macro():
                return next(row.decode() for row in project.read_bytes().splitlines() if row.startswith(b"macro "))

            trial.keys("r", "9", "return", "x", "escape")
            save(trial, project)
            assert macro() == "macro 0 0 0"
            trial.keys("4", *(["c"] * 25), "f", "f", "f", "f")
            screenshot(trial, "macro-target-picker")
            trial.keys("return")
            screenshot(trial, "macro-bound")
            bound, _, _ = save(trial, project)
            assert macro() == "macro 2 2 0"
            drive = float(bound[2][8])
            trial.keys("m")
            preview, _, _ = save(trial, project)
            assert math.isclose(float(preview[2][8]), drive + .36, abs_tol=1e-5)
            trial.keys("alt+q")
            alt, _, _ = save(trial, project)
            assert math.isclose(float(alt[2][8]), drive + 1.08, abs_tol=1e-5)
            trial.keys("ctrl+z")
            assert save(trial, project)[0] == preview
            trial.keys("ctrl+y")
            assert save(trial, project)[0] == alt
            trial.keys("5")
            screenshot(trial, "macro-learn")
            trial.keys("5", "6", "escape", "8", "escape")
            assert save(trial, project)[0] == alt and macro() == "macro 2 2 0"
            trial.keys("6", "return")
            screenshot(trial, "macro-unmapped")
            assert save(trial, project)[0] == alt and macro() == "macro 3 0 0"
            trial.keys("m")
            assert save(trial, project)[0] == alt
            trial.keys("ctrl+z", "8", "return")
            assert save(trial, project)[0] == alt and macro() == "macro 0 0 0"
            trial.keys("ctrl+z")
            assert save(trial, project)[0] == alt and macro() == "macro 2 2 0"

            def controls():
                prefixes = (b"fx ", b"point ", b"note ", b"macro ", b"base ", b"track ")
                return [row for row in project.read_bytes().splitlines() if row.startswith(prefixes)]

            trial.keys("3", "x", "x", "8", "return", "9")
            save(trial, project)
            assert macro() == "macro 3 0 0"
            unmapped = controls()
            trial.keys("alt+q", "5")
            assert save(trial, project)[0][2][1] == "0" and controls() == unmapped
            trial.keys("ctrl+z")
            assert save(trial, project)[0] == alt and macro() == "macro 2 2 0"
            trial.keys("ctrl+y")
            save(trial, project)
            assert controls() == unmapped
            trial.keys("ctrl+o", "4", *"fxtest", "return")
            trial.wait(lambda: trial.log.read_text().count("Tracks Opened FXTEST") == 2, "reopen unmapped macro")
            trial.keys("r", "9", "alt+q")
            save(trial, project)
            assert controls() == unmapped

            trial.keys("ctrl+o", "4", *"fxmidi", "return")
            trial.wait(lambda: "Tracks Opened FXMIDI" in trial.log.read_text(), "open routing-only track fixture")
            trial.keys("2", "r")
            routing = screenshot(trial, "routing-only")
            trial.keys("5", "9", "9", "3", "3")
            assert screenshot(trial, "routing-only-return") == routing
            trial.keys("ctrl+q")
print(f"ROUTE/FX state, audio and 320x170 screenshots passed in {results}")
