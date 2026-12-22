#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise Patch Manager from the normal keyboard and raw MIDI input routes."""
import argparse
import os
from pathlib import Path
import pty
import runpy
import shutil
import tempfile
import time
import tty

TESTS = Path(__file__).resolve().parent
REPO = TESTS.parent
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))
SCREENSHOT = runpy.run_path(str(TESTS / "check-wp510-workflow.py"))["capture"]


def exercise(root, binary, light_capture):
    data = root / "data/0lab"
    tracks = data / "tracks"
    tracks.mkdir(parents=True)
    source = (REPO / "assets/projects/templates/Groove.0tr").read_bytes()
    source = source.replace(b"track a melody amy 31 ", b"track a melody amy 129 ", 1)
    project = tracks / "WP511.0tr"
    project.write_bytes(source)
    sampler = tracks / "SAMPLER.0tr"
    runpy.run_path(str(TESTS / "check-phase4-workflow.py"))["mixed_project"](sampler)
    working = data / "patches/amy-dx7"
    rom = (REPO / "assets/patches/dx7/rom1a.syx").read_bytes()
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](root, str(binary), keyboard, None, os.ttyname(slave))
            keys = trial.keys
            with trial.launch("wp511"):
                keys("ctrl+o", "4", *"wp511", "return")
                trial.wait(lambda: "Tracks Opened WP511" in trial.log.read_text(), "DX7 project")
                keys("ctrl+s")
                trial.wait(lambda: "Tracks Saved WP511" in trial.log.read_text(), "normalize project")
                baseline = project.read_bytes()

                keys("q")
                seq = SCREENSHOT(trial, "seq-before-patches")
                keys("t")
                tracks_view = SCREENSHOT(trial, "tracks-before-patches")
                keys("ctrl+p", "q")
                assert SCREENSHOT(trial, "seq-after-patches") == seq
                keys("ctrl+p", "t")
                assert SCREENSHOT(trial, "tracks-after-patches") == tracks_view
                keys("ctrl+p", "ctrl+o", "4", *"wp511", "return")
                trial.wait(lambda: trial.log.read_text().count("Tracks Opened WP511") == 2, "open Files from Patch Manager")
                keys("w")
                time_view = SCREENSHOT(trial, "time-before-patches")
                keys("ctrl+p", "w")
                assert SCREENSHOT(trial, "time-after-patches") == time_view
                keys("w")

                keys("e", "ctrl+p")
                SCREENSHOT(trial, "patch-factory")
                keys("7", "5", "6")
                assert not working.exists(), "Factory operations must never create or delete user presets"
                keys("4", *"current", "return")
                current = working / "1.patch"
                trial.wait(current.is_file, "save current sound")
                assert b'name "current"' in current.read_bytes()
                keys("5", *("backspace",) * 7, *"renamed", "return")
                trial.wait(lambda: b'name "renamed"' in current.read_bytes(), "rename in place")
                keys("6", "return")
                duplicate = working / "2.patch"
                trial.wait(duplicate.is_file, "duplicate user preset")
                assert b'name "renamed Copy"' in duplicate.read_bytes()
                keys("7", "q", "t", "ctrl+p", "escape")
                assert duplicate.exists(), "Esc must cancel deletion"
                keys("7", "return")
                trial.wait(lambda: not duplicate.exists(), "confirm deletion")

                keys("4", *"renamed", "return")
                SCREENSHOT(trial, "patch-overwrite")
                stamp = current.stat().st_mtime_ns
                keys("escape")
                assert current.stat().st_mtime_ns == stamp, "Esc must cancel overwrite"
                keys("4", *"renamed", "return", "return")
                trial.wait(lambda: current.stat().st_mtime_ns != stamp, "confirm overwrite")

                keys("z", "x", "x", "c", "return", "return")
                SCREENSHOT(trial, "patch-import")
                keys("ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP511") == 2, "saved imported sound")
                imported = project.read_bytes()
                assert imported.startswith(b"ZEROACID TRACKS 17\n")
                for tag in (b"note ", b"pattern ", b"fx ", b"drum_port ", b"cc_route "):
                    select = lambda content: [line for line in content.split(b"\n") if line.startswith(tag)]
                    assert select(baseline) == select(imported), tag
                keys("ctrl+z", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP511") == 3, "single-step undo")
                assert project.read_bytes() == baseline
                keys("ctrl+y", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP511") == 4, "redo")
                assert project.read_bytes() == imported

                # MIDI bank with interleaved realtime status and a fragmented input.
                keys("escape", "z", "x", "c")
                for start in range(0, len(rom), 192):
                    os.write(master, rom[start:start + 192] + (b"\xf8" if start < 3900 else b""))
                    time.sleep(.006)
                time.sleep(.15)
                keys("return", "4", "return")
                trial.wait(duplicate.is_file, "save received MIDI voice")
                assert b'name "BRASS   1"' in duplicate.read_bytes()
                keys("8", "5", "return")
                single = data / "patches/dx7/voice.syx"
                trial.wait(single.is_file, "export single voice")
                assert len(single.read_bytes()) == 163 and sum(single.read_bytes()[6:-1]) % 128 == 0
                keys("8", "7", "return")
                bank = data / "patches/dx7/bank.syx"
                trial.wait(bank.is_file, "export bank")
                assert bank.read_bytes() == rom
                keys("ctrl+q")

            with trial.launch("reopen"):
                keys("ctrl+o", "4", *"wp511", "return")
                trial.wait(lambda: "Tracks Opened WP511" in trial.log.read_text(), "reopen v17")
                keys("ctrl+p", "ctrl+s")
                trial.wait(lambda: "Tracks Saved WP511" in trial.log.read_text(), "save reopened")
                assert project.read_bytes() == imported
                keys("ctrl+q")

            with trial.launch("lv2-library"):
                keys("ctrl+o", "4", *"sampler", "return")
                trial.wait(lambda: "Tracks Opened SAMPLER" in trial.log.read_text(), "open embedded sampler fixture")
                keys("2", "2", "2", "2", "e")
                # Change a Base parameter in the instrument panel before saving the sound.
                keys("m", "ctrl+s")
                trial.wait(lambda: "Tracks Saved SAMPLER" in trial.log.read_text(), "save sampler ENG edits")
                keys("ctrl+p", "4", *"designed sampler", "return")
                def sampler_preset():
                    return next((data / "patches/lv2").rglob("*.patch"), None)
                trial.wait(lambda: sampler_preset() is not None, "capture sampler patch from ENG")
                saved = sampler_preset().read_bytes()
                assert b'name "designed sampler"' in saved
                assert b'asset "sample-0.wav"' in saved
                assert b'\nbase "GEN1_SAMPLE" 61\n' in saved

                # Confirm the patch is also underneath samplv1 in the LV2 branch.
                keys("e", "4", "c", "x")
                SCREENSHOT(trial, "patch-lv2-eng")
                keys("return", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved SAMPLER") == 2, "recall from samplv1 preset column")
                designed = sampler.read_bytes()
                # Apply the same saved sound to a different engine through ENG > User.
                keys("q", "1", "1", "1", "1", "e", "4", "z", "z", "x", "x", "x", "x", "c")
                # The only earlier saved patch is AMY DX-7, so samplv1 is second.
                keys("x", "c", "return")
                SCREENSHOT(trial, "patch-replace-lv2")
                keys("escape", "escape", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved SAMPLER") == 3, "cancel assignment")
                assert sampler.read_bytes() == designed
                keys("4", "z", "z", "x", "x", "x", "x", "c", "x", "c", "return", "return", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved SAMPLER") == 4, "assign saved LV2 patch")
                assigned = sampler.read_bytes()
                uri = b"http://samplv1.sourceforge.net/lv2"
                assert assigned.count(b'asset "sample-0.wav"') == designed.count(b'asset "sample-0.wav"') + 1
                first = assigned.split(b"\npart 2 ", 1)[0]
                assert uri in first
                for row in saved.splitlines():
                    if row.startswith(b"base "):
                        _, symbol, value = row.split()
                        assert b"control " + symbol + b" 1 " + value + b" 0\n" in first
                keys("ctrl+z", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved SAMPLER") == 5, "undo saved LV2 assignment")
                assert sampler.read_bytes() == designed

                keys("2", "e", "m", "ctrl+p", "4", *"drum design", "return")
                kit = data / "patches/6w6/1.patch"
                trial.wait(kit.is_file, "save Schwung patch from ENG")
                assert b'name "drum design"' in kit.read_bytes()
                keys("q", "1", "ctrl+p", "z", "z", "x", "x", "x", "x", "c", "c", "return", "return", "ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved SAMPLER") == 6, "recall Schwung patch from AMY track")
                assert b"track a drum 6w6 " in sampler.read_bytes()
                keys("ctrl+q")

            if light_capture:
                light = (REPO / "config/0lab.conf").read_text().split("# --- Example 2: Legacy Light theme ---", 1)[1]
                theme_lines = [row for row in light.splitlines() if row.startswith(("[theme]", "# [theme]")) or "=#" in row]
                trial.config.write_text("[application]\ntheme=user\n" + "\n".join(
                    row.removeprefix("# ") for row in theme_lines) + "\n")
                with trial.launch("light"):
                    keys("ctrl+o", "4", *"wp511", "return", "ctrl+p")
                    trial.wait(lambda: "Tracks Opened WP511" in trial.log.read_text(), "light palette project")
                    SCREENSHOT(trial, "patch-light")
                    keys("ctrl+q")
    finally:
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", nargs="?", type=Path, default=REPO / "build/linux-x86-64/Debug/0lab")
    parser.add_argument("--captures", type=Path)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="wp511-") as directory:
        root = Path(directory)
        exercise(root, options.binary.resolve(), bool(options.captures))
        if options.captures:
            options.captures.mkdir(parents=True, exist_ok=True)
            for path in root.glob("patch-*.png"):
                shutil.copyfile(path, options.captures / path.name)
