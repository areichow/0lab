#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Capture and reopen the mixed LV2 song through the shipped keyboard routes."""
import argparse
import array
import contextlib
import math
import importlib.util
import os
from pathlib import Path
import pty
import pwd
import struct
import subprocess
import sys
import tempfile
import time
import tty
import wave

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("workflow", Path(__file__).with_name("check-polyphonic.py"))
workflow = importlib.util.module_from_spec(spec)
spec.loader.exec_module(workflow)

def enter_v2(trial):
    trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")


def enter_lv2(trial, index):
    # Open hierarchical ENG browser on melodic AMY track -> SRC -> LV2 -> All LV2 -> instrument index.
    trial.keys("e", "4", "z", "z", "x", "x", "c", "c")
    trial.keys(*(["x"] * index), "return")


def screenshot(trial, name):
    folder = trial.home / "Pictures/Screenshots"
    before = set(folder.glob("*.png"))
    trial.keys("printscreen")
    trial.wait(lambda: bool(set(folder.glob("*.png")) - before), name)
    image = (set(folder.glob("*.png")) - before).pop()
    trial.wait(lambda: image.read_bytes().endswith(b"IEND\xaeB`\x82"), f"{name} complete")
    assert struct.unpack(">II", image.read_bytes()[16:24]) == (320, 170)
    return image.rename(trial.root / f"{name}.png")


def check_replacement_disclosure(path, palette, language):
    from PIL import Image, ImageOps

    with Image.open(path) as image:
        # Isolate the two LOSS lines so other UI labels cannot satisfy the check.
        loss = ImageOps.autocontrast(image.convert("L").crop((30, 84, 290, 112)))
        if palette == "dark":
            loss = ImageOps.invert(loss)
        scaled = loss.resize((1560, 168), Image.Resampling.NEAREST)
        crop = path.with_name(f"{path.stem}-loss.png")
        scaled.save(crop)
    text = subprocess.check_output(["tesseract", str(crop), "stdout", "-l", language, "--psm", "6"], text=True)
    assert "automation" in text.casefold(), f"Missing automation loss in {path}: {text!r}"


def instrument_workflow(trial, root, midi, index, uri, ocr_language):
    project = root / "data/0lab/tracks/LV2ENG.0tr"
    with trial.launch("lv2-eng"):
        enter_v2(trial)
        trial.keys("q", "shift+f", "ctrl+s", *"lv2eng", "return")
        trial.wait(project.exists, "native source project")
        original = project.read_bytes()
        enter_lv2(trial, index)
        screenshot(trial, "replace-confirm")
        trial.keys("escape", "escape", "ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved LV2ENG") == 2, "cancelled replacement save")
        assert project.read_bytes() == original
        enter_lv2(trial, index)
        trial.keys("return")
        time.sleep(1)
        trial.keys("5", "f", "return", "k", "6")
        os.write(midi, bytes((0xb0, 74, 64)))
        time.sleep(.25)
        trial.keys("u", "4", "e", "9", "3", "tab", "c", "z", "tab")
        screenshot(trial, "lv2-light")
        trial.keys("u", "4", "e")
        screenshot(trial, "lv2-dark")
        trial.keys("7")
        screenshot(trial, "unsupported-sample")
        trial.keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved LV2ENG") == 3, "LV2 edit save")
        saved = project.read_bytes()
        assert uri.encode() in saved
        control = next(line for line in saved.splitlines() if line.startswith(b"control ") and line.endswith(b" 75"))
        assert control.split()[-3] == b"1", control  # Explicit Base.
        for prefix in (b"pattern ", b"note "):
            assert [row for row in saved.splitlines() if row.startswith(prefix)] == [
                row for row in original.splitlines() if row.startswith(prefix)]
        assert b"part 1 " in saved and b"\nnote " in saved
        trial.keys("8", "escape", "ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved LV2ENG") == 4, "cancelled reset save")
        assert project.read_bytes() == saved
        trial.keys("8", "return", "ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved LV2ENG") == 5, "confirmed reset save")
        reset_control = next(line for line in project.read_bytes().splitlines()
                             if line.startswith(b"control ") and line.endswith(b" 75"))
        assert reset_control.split()[-3] == b"0", reset_control
        trial.keys("ctrl+z", "ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved LV2ENG") == 6, "undo LV2 reset")
        assert project.read_bytes() == saved
        pcm = root / "lv2-eng.pcm"
        offset = 0 if trial.user else pcm.stat().st_size
        trial.keys("space")
        time.sleep(.6)
        trial.keys("ctrl+escape", "ctrl+q")
    if not trial.user:
        assert any(pcm.read_bytes()[offset:]), "LV2 note playback was silent"
    with trial.launch("lv2-eng-reopen"):
        enter_v2(trial)
        trial.keys("ctrl+o", "4", *"lv2eng", "return")
        trial.wait(lambda: "Tracks Opened LV2ENG" in trial.log.read_text(), "LV2 reopen")
        trial.keys("ctrl+s")
        trial.wait(lambda: "Tracks Saved LV2ENG" in trial.log.read_text(), "LV2 resave")
        assert project.read_bytes() == saved
        # Both ENG pickers own input while Space still controls playback.
        trial.keys("e", "space", "5", "x", "return", "space", "escape")
        # From LV2 track, 4 opens hierarchical ENG browser at LV2 -> All LV2 -> plugin; step to SRC -> AMY -> patch 0.
        trial.keys("space", "4", "z", "z", "f", "f", "c", "c", "return", "return")
        screenshot(trial, "native-replacement-blocked-while-playing")
        trial.keys("space", "escape", "ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved LV2ENG") == 2, "blocked engine and voice save")
        assert project.read_bytes() == saved
        save_count = 2
        open_count = 1

        def save(label):
            nonlocal save_count
            save_count += 1
            trial.keys("ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved LV2ENG") == save_count, label)
            return project.read_bytes()

        def reopen(label):
            nonlocal open_count
            open_count += 1
            trial.keys("ctrl+o", "4", *"lv2eng", "return")
            trial.wait(lambda: trial.log.read_text().count("Tracks Opened LV2ENG") == open_count, label)

        def rows(data, prefix):
            return [row for row in data.splitlines() if row.startswith(prefix)]

        trial.keys("a", "4", "return", "m", "e")
        automated = save("author step-one LV2 automation")
        assert b"\npoint 0 " in automated, "Missing authored step-one LV2 automation"

        # From LV2 track: 4 opens at depth 2 (LV2 -> All LV2 -> plugin).
        # Step to Drums -> Schwung 6W6: z, z, f, c, return
        # Step to AMY -> Juno A -> patch 18: z, z, f, f, c, c, (x * 18), return
        for target, select, engine in (
            ("6w6", ("4", "z", "z", "f", "c", "return"), b"track a drum 6w6 "),
            ("amy", ("4", "z", "z", "f", "f", "c", "c", *(["x"] * 18), "return"), b"track a melody amy 18 "),
        ):
            for palette in ("dark", "light"):
                trial.keys(*select)
                image = screenshot(trial, f"replace-with-{target}-{palette}")
                if ocr_language:
                    check_replacement_disclosure(image, palette, ocr_language)
                trial.keys("space", "escape", "escape")
                assert save(f"cancel {target} replacement in {palette}") == automated
                trial.keys("u", "4", "e")

            trial.keys(*select, "return")
            native = save(f"replace LV2 with {target}")
            assert uri.encode() not in native and engine in native
            assert not rows(native, b"point "), "Outgoing LV2 automation survived replacement"
            assert [row.split()[1] for row in rows(native, b"pattern ")] == [
                row.split()[1] for row in rows(saved, b"pattern ")
            ]
            if target == "amy":
                assert rows(native, b"pattern ") == rows(saved, b"pattern ")
                assert rows(native, b"note ") == rows(saved, b"note ")
            else:
                assert not rows(native, b"note ")

            trial.keys("ctrl+z")
            assert save(f"undo replacement with {target}") == automated
            trial.keys("ctrl+y")
            assert save(f"redo replacement with {target}") == native
            reopen(f"reopen {target} project")
            assert save(f"resave {target} project") == native

            if target == "6w6":
                # Restore the exact outgoing fixture after checking drum persistence.
                project.write_bytes(automated)
                reopen("restore LV2 replacement fixture")
                trial.keys("e")
        trial.keys("ctrl+q")
    print(f"LV2 ENG picker, Base, Learn and persistence passed in {root}", flush=True)


def sampler_workflow(trial, root, midi, index):
    wave_path = root / "sample"
    with wave.open(str(wave_path), "wb") as sample:
        sample.setparams((1, 2, 44100, 0, "NONE", "not compressed"))
        pcm = array.array("h", (int(16000 * math.sin(i * .0373)) for i in range(22050)))
        sample.writeframes(pcm.tobytes())
    (root / "invalid").write_bytes(b"Invalid WAV" * 8)
    with (root / "large").open("wb") as sample:
        sample.truncate(8 * 1024 * 1024 + 1)
    project = root / "data/0lab/tracks/SAMPLER.0tr"
    with contextlib.chdir(root), trial.launch("sampler"):
        enter_v2(trial)
        enter_lv2(trial, index)
        trial.keys("return")
        time.sleep(1)
        trial.keys("7")
        time.sleep(.15)
        trial.keys(*wave_path.name, "return")
        time.sleep(1.1)
        screenshot(trial, "embedded")
        trial.keys("6")
        os.write(midi, bytes((0xb0, 74, 64)))
        time.sleep(.2)
        trial.keys("q", "shift+f", "a", "tab", "n", "c", "n", "ctrl+s", *"sampler", "return")
        trial.wait(project.exists, "portable sample save")
        saved = project.read_bytes()
        assert b'"http://samplv1.sourceforge.net/lv2"' in saved and b'asset "sample-0.wav" 44144' in saved
        assert any(line.startswith(b"control ") and line.endswith(b" 75") for line in saved.splitlines())
        assert len([line for line in saved.splitlines() if line.startswith(b"point ")]) >= 2
        assert b"\nnote " in saved
        trial.keys("e", "x", "x", "x", "x", "return", *"invalid", "return")
        screenshot(trial, "invalid-wave")
        trial.keys("escape", "7", *"large", "return")
        screenshot(trial, "oversized-wave")
        trial.keys("escape", "ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved SAMPLER") == 2, "save after rejected WAV")
        assert project.read_bytes() == saved
        trial.keys("space")
        time.sleep(.8)
        trial.keys("space", "ctrl+q")
    wave_path.unlink()
    with trial.launch("sampler-reopen"):
        enter_v2(trial)
        trial.keys("ctrl+o", "4", *"sampler", "return")
        trial.wait(lambda: "Tracks Opened SAMPLER" in trial.log.read_text(), "sampler reopen")
        trial.keys("space")
        time.sleep(.8)
        trial.keys("space", "ctrl+s")
        trial.wait(lambda: "Tracks Saved SAMPLER" in trial.log.read_text(), "sampler resave")
        assert project.read_bytes() == saved
        trial.keys("ctrl+q")
    if not trial.user:
        for label in ("sampler", "sampler-reopen"):
            assert any((root / (label + ".pcm")).read_bytes()), f"{label} playback was silent"
    with trial.launch("sampler-unavailable"):
        enter_v2(trial)
        uri = b'"http://samplv1.sourceforge.net/lv2"'
        unavailable = {
            "ABSENT": saved.replace(uri, b'"urn:zeroacid:missing-sampler"', 1),
            "NOASSET": saved.replace(b"sample-0.wav\0", b"sample-1.wav\0", 1),
        }
        for name, data in unavailable.items():
            path = project.with_name(name + ".0tr")
            path.write_bytes(data)
            trial.keys("ctrl+o", "4", *name.lower(), "return")
            trial.wait(lambda: f"Tracks Opened {name}" in trial.log.read_text(), f"open unavailable track {name}")
            trial.keys("e", "8", "return", "ctrl+s")
            trial.wait(lambda: f"Tracks Saved {name}" in trial.log.read_text(), f"save unavailable track {name}")
            assert path.read_bytes() == data
        trial.keys("ctrl+q")
    print(f"Portable sample and unavailable-track recovery passed. Results in {root}", flush=True)


parser = argparse.ArgumentParser()
parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
parser.add_argument("--zero", action="store_true")
parser.add_argument("--physical-midi", action="store_true")
parser.add_argument("--sampler", action="store_true")
parser.add_argument("--instrument", help="URI of a synth to exercise through ENG")
parser.add_argument("--confirmation-ocr-language",
                    help="Check visible replacement loss with Pillow and Tesseract using this language (e.g. eng)")
parser.add_argument("--index", type=int, help="Zero-based instrument picker position")
parser.add_argument("--results", type=Path)
options = parser.parse_args()
root = (options.results or Path(tempfile.mkdtemp(prefix="zeroacid-mixed-"))).resolve()
root.mkdir(exist_ok=True, parents=True)
user = pwd.getpwnam("rev") if options.zero else None
master, slave = pty.openpty()
tty.setraw(slave)
if user:
    os.chown(os.ttyname(slave), user.pw_uid, user.pw_gid)
keyboard = workflow.DeviceKeyboard() if user else workflow.DesktopKeyboard(root, Path(__file__).with_name("polyphonic-sdl-input.c"))
if user:
    keyboard.repeat_alt = False
with keyboard:
    trial = workflow.Trial(root, options.binary, keyboard, user, "" if options.physical_midi else os.ttyname(slave))
    if options.sampler:
        sampler_workflow(trial, root, master, 4 if options.index is None else options.index)
        sys.exit(0)
    if options.instrument:
        instrument_workflow(trial, root, master, options.index or 0, options.instrument,
                            options.confirmation_ocr_language)
        sys.exit(0)
    project = root / "data/0lab/tracks/MIXEDLV2.0tr"
    with trial.launch("mixed"):
        trial.enter()
        trial.keys("ctrl+o", "v")
        trial.wait(lambda: trial.log.read_text().count("Tracks Track project ready") == 2, "mixed-project open")
        if options.physical_midi:
            # The continuous hardware stream drives more voices than the
            # composed part. Trim the track levels for the live-input profile.
            for select, steps in ((("1",), 6), (("2",), 4), (("6",), 5), (("6", "alt+2"), 3)):
                trial.keys(*select, "ctrl+shift+y", *(["7"] * steps))
            trial.keys("ctrl+e")
        trial.keys("ctrl+s", *"mixedlv2", "return")
        trial.wait(lambda: project.exists(), "mixed song save")
        saved = project.read_bytes()
        for marker in (b"ZEROACID TRACKS 14", b"SO-404", b"SO-kl5", b"amy", b"6w6",
                       b"chain 4 2", b"pattern 5 21", b"point 21600000"):
            assert marker in saved, marker
        assert any(line.startswith(b"point 768000 0 ") and abs(float(line.split()[-1]) - .58) < 1e-6
                   for line in saved.splitlines())
        trial.keys("ctrl+r")
        started = time.monotonic()
        trial.wait(trial.recording_ready, "continuous stereo recording", timeout=25)
        print(f"Mixed song and tail {time.monotonic() - started:.3f}s", flush=True)
        workflow.profile_rss(trial)
        trial.keys("ctrl+q")
    main_capture = next(trial.wavs.glob("*.wav"))
    trial.capture(main_capture, allow_clipping=options.physical_midi)
    with wave.open(str(main_capture), "rb") as wav:
        assert 680000 <= wav.getnframes() <= 720000, wav.getnframes()
        data = wav.readframes(wav.getnframes())
        assert any(data[i:i+2] != data[i+2:i+4] for i in range(0, len(data), 4))

    with trial.launch("mixed-reopen"):
        trial.enter()
        trial.keys("ctrl+o", "3", *"mixedlv2", "return")
        trial.wait(lambda: "Tracks Opened MIXEDLV2" in trial.log.read_text(), "mixed reopen")
        trial.keys("ctrl+s")
        trial.wait(lambda: "Tracks Saved MIXEDLV2" in trial.log.read_text(), "mixed resave")
        assert project.read_bytes() == saved

        # Jump to step 901 (zero-based point 21600000). The other tracks start
        # from their own beginning and the AMY track starts at its late region.
        trial.keys("ctrl+t", "p", "2", "ctrl+e", *(["s"] * 56), "d", "d", "d", "d",
                   "ctrl+return", "ctrl+r")
        trial.wait(lambda: "Audition track 2 at step 901" in trial.log.read_text(), "late-region start")
        time.sleep(2.2)
        trial.keys("ctrl+r", "space")
        time.sleep(1.1)

        # While the bass chain is running, record the independent 15-step drum
        # replacement. Wait for publication without sending a transport stop.
        trial.keys("6", "ctrl+e", "space", "5", "return")
        if not options.physical_midi:
            time.sleep(2.15)
            os.write(master, bytes((0x93, 63, 101, 0x83, 63, 0)))
        time.sleep(6.2)
        trial.keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved MIXEDLV2") == 2, "publication without stop")
        edited = project.read_bytes().split(b'"Drums 15"\n', 1)[1].split(b"part ", 1)[0]
        old = saved.split(b'"Drums 15"\n', 1)[1].split(b"part ", 1)[0]
        assert edited != old and b"note " in edited, "No replacement take"
        print("Published drum take:", edited.decode().strip(), flush=True)
        trial.keys("space")
        if options.physical_midi:
            for channel, selection in ((1, ("1",)), (2, ("2",)), (3, ("6", "alt+2"))):
                name = f"rx{channel}"
                trial.keys(*selection, "ctrl+b", "n", *name, "return", "ctrl+e", "5", "space")
                time.sleep(4.35)
                trial.keys("ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved MIXEDLV2") == channel + 2,
                           f"save recorded channel {channel}")
                part = project.read_bytes().split(f' "{name}"\n'.encode(), 1)[1]
                notes = [row for row in part.splitlines() if row.startswith(b"note ")]
                assert notes and part.startswith(b"timing "), f"No input recorded on channel {channel}"
                print(f"Recorded RX {channel}, first note {notes[0].decode()}", flush=True)
                trial.keys("space")
        trial.keys("ctrl+q", "return")
    late_capture = next(p for p in trial.wavs.glob("*.wav") if p != main_capture)
    trial.capture(late_capture, allow_clipping=options.physical_midi)
print(f"Mixed track workflow passed. Results in {root}", flush=True)
