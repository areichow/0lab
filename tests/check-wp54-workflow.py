#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.4: MIXER [I] 8-channel console, 4-bank paging, live metering, softkeys, and WAV capture."""
import argparse
from array import array
from io import BytesIO
from pathlib import Path
import re
import runpy
import tempfile
import time
import wave

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))


def has_color(img, box, rgb):
    x0, y0, x1, y1 = box
    for y in range(y0, y1):
        for x in range(x0, x1):
            if img.getpixel((x, y)) == rgb:
                return True
    return False


def track_tag(slot: int) -> str:
    return chr(ord("a") + slot) if slot < 26 else f"t{slot}"


def build_26_track_v12() -> str:
    """Build a valid 26-track ZEROACID TRACKS 12 project spanning all 4 mixer banks (01-08 .. 25-32)."""
    count = 26
    lines = [
        "ZEROACID TRACKS 12",
        "settings 124 50 1",
        f"tracks {count} {count + 1}",
    ]
    for i in range(count):
        tag = track_tag(i)
        tid = i + 1
        if i == 0:
            lines += [
                f"slot {i} {tid} 1 0 0 0",
                f"track {tag} melody amy 31 80 0 1 0 0 Bass",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        elif i == 1:
            lines += [
                f"slot {i} {tid} 0 0 0 0",
                f"track {tag} drum 6w6 0 85 0 10 0 0 Drums",
            ]
            for kit in ("6w6", "8w8", "9w9"):
                lines += [f"part {tag} {kit}", "endkit", f"controls {tag} {kit} 0", "endcontrols"]
        elif i == 2:
            lines += [
                f"slot {i} {tid} 2 0 0 -15",
                f"track {tag} melody amy 14 76 0 2 0 0 Chords",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        elif i < 11:
            ch = (i % 16) + 1
            lines += [
                f"slot {i} {tid} 1 0 0 0",
                f"track {tag} melody amy 31 72 0 {ch} 0 0 S{tid:02d}",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        else:
            ch = (i % 16) + 1
            lines += [
                f"slot {i} {tid} 0 0 0 0",
                f"track {tag} melody midi 0 70 0 {ch} 0 0 M{tid:02d}",
                f"output - {ch} 0 0 1 7 10 74",
                f"part {tag} midi",
                "endkit",
                f"controls {tag} midi 0",
                "endcontrols",
            ]
    lines += [
        "sync 0 -",
        f"timeline {count + 1} 0 0",
    ]
    empty_fx = (
        ['fx 0 0 "" 0 0 0 0'] * 4
        + ["fx_cc" + " 0" * 16] * 4
        + ["macro 0 0 0"] * 8
    )
    drum_io = [
        "drum_input" + " 0" * 17,
        'drum_port "" 1',
        "drum_output" + " 0" * 17,
    ]
    for i in range(count):
        tid = i + 1
        pid = i + 1
        if i == 0:
            lines += [
                f'part {tid} 0 1 {pid} {pid} 0 1 0 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                f'pattern {pid} 16 4 0 "Bass"',
                "timing 0 0",
                "note 0 24000 48 110",
                "note 96000 24000 55 110",
                "note 192000 24000 51 110",
                "note 288000 24000 53 110",
            ]
        elif i == 1:
            lines += [
                f'part {tid} 1 0 {pid} {pid} 0 1 0 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                f'pattern {pid} 16 4 0 "Kit"',
                "timing 0 0",
                "note 0 1 36 120",
                "note 96000 1 38 115",
                "note 192000 1 36 120",
                "note 288000 1 42 110",
            ]
        elif i == 2:
            lines += [
                f'part {tid} 0 0 {pid} {pid} 0 1 0 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                f'pattern {pid} 16 3 0 "Pad"',
                "timing 0 0",
                "note 0 96000 60 95",
                "note 0 96000 64 95",
                "note 0 96000 67 95",
            ]
        elif i < 11:
            lines += [
                f'part {tid} 0 1 {pid} {pid} 0 1 0 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                f'pattern {pid} 16 0 0 "Empty"',
                "timing 0 0",
            ]
        else:
            lines += [
                f'part {tid} 2 0 {pid} {pid} 0 1 0 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                f'pattern {pid} 16 0 0 "Empty"',
                "timing 0 0",
            ]
    lines += [
        "sections 1",
        'section 64 1 3 "MAIN"',
        "assign 1 1 1",
        "assign 2 1 2",
        "assign 3 1 3",
        "end",
    ]
    return "\n".join(lines) + "\n"


def parse_track_level_pan(text: str, name: str):
    lines = text.splitlines()
    last_pan = 0
    for line in lines:
        sm = re.match(r"^slot \d+ \d+ \d+ \d+ \d+ (-?\d+)$", line)
        if sm:
            last_pan = int(sm.group(1))
            continue
        tm = re.match(rf"^track \S+ \S+ \S+ \d+ (\d+) \d+ \d+ \d+ \d+ {re.escape(name)}$", line)
        if tm:
            return int(tm.group(1)), last_pan
    raise AssertionError(f"Track {name} not found in saved project")


def exercise_palette(root, binary, dark):
    palette_name = "dark" if dark else "light"
    sub = root / palette_name
    sub.mkdir(parents=True, exist_ok=True)

    keyboard = WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c")
    green_focus = (39, 150, 115) if dark else (18, 120, 66)
    cyan_focus = (25, 158, 178) if dark else (1, 99, 149)
    peach_focus = (183, 121, 94) if dark else (145, 48, 9)
    border = (46, 56, 75) if dark else (203, 213, 225)
    mint = (53, 201, 154) if dark else (24, 160, 88)
    cyan = (34, 211, 238) if dark else (2, 132, 199)
    yellow = (250, 204, 21) if dark else (180, 83, 9)
    red = (239, 68, 68) if dark else (208, 48, 80)
    peach = (244, 162, 126) if dark else (194, 65, 12)
    muted = (136, 148, 168) if dark else (100, 116, 139)

    with keyboard:
        trial = WORKFLOW["Trial"](sub, binary, keyboard, None, "")
        conf = trial.home / ".0lab.conf"
        conf.write_text(
            "[application]\n"
            f"theme={'default' if dark else 'user'}\n"
            "[external]\n"
            "midi_in=no\n"
            "midi_out=no\n"
            "usb_audio=no\n"
            "encoder=no\n"
            "source=\n"
            "destination=\n"
            "audio_sink=\n"
            "encoder_bus=/dev/i2c-1\n"
            + WORKFLOW["theme_section"](dark)
        )
        proj = trial.root / "data/0lab/tracks/WP54BANK.0tr"
        proj.parent.mkdir(parents=True, exist_ok=True)
        proj.write_text(build_26_track_v12())
        clip_fixture = runpy.run_path(str(TESTS / "generate-wp54-fixtures.py"))["build_wp54_clip"]
        (proj.parent / "WP54CLIP.0tr").write_bytes(clip_fixture())

        def shot(label):
            return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

        with trial.launch(f"wp54-{palette_name}"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")

            # Open 26-track 4-bank project cleanly.
            trial.keys("ctrl+o", "4", *"wp54bank", "return")
            trial.wait(lambda: "Tracks Opened WP54BANK" in trial.log.read_text(), "open 26-track project")

            # Enter MIXER [I].
            trial.keys("i")
            time.sleep(0.15)
            mx0 = shot(f"mixer-b1-{palette_name}")
            # Bank 1: <3 dimmed (muted), 9> active (peach), strip 0 LVL focused, Master unfocused.
            assert has_color(mx0, (2, 156, 18, 168), muted), f"<3 should be dimmed on Bank 1 ({palette_name})"
            assert has_color(mx0, (306, 156, 319, 168), peach), f"9> should be active on Bank 1 ({palette_name})"
            assert mx0.getpixel((15, 60)) == peach_focus, f"Strip 0 LVL focus missing ({palette_name})"
            assert mx0.getpixel((50, 19)) == border, f"Master should be unfocused ({palette_name})"

            # 1. 4-bank paging: 9 -> Bank 2, 9 -> Bank 3, 9 -> Bank 4 (25-32: 26 occupied, 27..32 empty, 9> dimmed).
            trial.keys("9")
            time.sleep(0.1)
            mx_b2 = shot(f"mixer-b2-{palette_name}")
            assert has_color(mx_b2, (2, 156, 18, 168), peach), f"<3 should be active on Bank 2 ({palette_name})"
            assert has_color(mx_b2, (306, 156, 319, 168), peach), f"9> should be active on Bank 2 ({palette_name})"

            trial.keys("9", "9")
            time.sleep(0.12)
            mx_b4 = shot(f"mixer-b4-{palette_name}")
            assert has_color(mx_b4, (2, 156, 18, 168), peach), f"<3 should be active on Bank 4 ({palette_name})"
            assert has_color(mx_b4, (306, 156, 319, 168), muted), f"9> should be dimmed on Bank 4 ({palette_name})"
            # Return to Bank 1.
            trial.keys("3", "3", "3")
            time.sleep(0.12)

            # 2. Z/C strip selection: C -> strip 1 (x=43, fader outline at 54,60), Z -> strip 0.
            trial.keys("c")
            time.sleep(0.1)
            mx_s1 = shot(f"mixer-strip1-{palette_name}")
            assert mx_s1.getpixel((54, 60)) == peach_focus, f"Strip 1 LVL focus missing ({palette_name})"
            trial.keys("z")
            time.sleep(0.1)

            # 3. F/X Pan <-> Level hop + 6 PAN flip.
            trial.keys("f")
            time.sleep(0.1)
            mx_pan = shot(f"mixer-pan-{palette_name}")
            assert mx_pan.getpixel((7, 49)) == cyan_focus, f"Strip 0 PAN focus missing after F ({palette_name})"
            trial.keys("x")
            time.sleep(0.1)
            mx_lvl = shot(f"mixer-lvl-{palette_name}")
            assert mx_lvl.getpixel((15, 60)) == peach_focus, f"Strip 0 LVL focus missing after X ({palette_name})"
            trial.keys("6")
            time.sleep(0.1)
            assert shot(f"mixer-6pan-{palette_name}").getpixel((7, 49)) == cyan_focus
            trial.keys("6")
            time.sleep(0.1)
            assert shot(f"mixer-6lvl-{palette_name}").getpixel((15, 60)) == peach_focus

            # 4. Undoable Level & Pan edits on Bass (initial level=80, pan=0):
            # Level: N (-10), B (-1) => 69; M (+1) => 70.
            # Pan: F -> K (+10), M (+1) => +11.
            # Undo Pan (Ctrl+Z -> 0), Redo Pan (Ctrl+Y -> +11).
            trial.keys("n", "b", "m")
            time.sleep(0.1)
            trial.keys("f", "k", "m")
            time.sleep(0.1)
            trial.keys("ctrl+z")
            time.sleep(0.1)
            trial.keys("ctrl+y")
            time.sleep(0.1)

            # 5. Softkeys 4 MUT, 5 SLO, 7 ALL, and Alt+2 banked mute.
            trial.keys("4")
            time.sleep(0.1)
            assert has_color(shot(f"mixer-mut-{palette_name}"), (8, 134, 37, 146), red)
            trial.keys("c", "5")
            time.sleep(0.1)
            assert has_color(shot(f"mixer-slo-{palette_name}"), (47, 134, 76, 146), cyan)
            trial.keys("7")
            time.sleep(0.1)
            mx_all = shot(f"mixer-all-{palette_name}")
            assert has_color(mx_all, (8, 134, 37, 146), mint)
            assert has_color(mx_all, (47, 134, 76, 146), mint)

            trial.keys("alt+2")
            time.sleep(0.12)
            assert has_color(shot(f"mixer-alt2-{palette_name}"), (47, 134, 76, 146), red)
            trial.keys("7")
            time.sleep(0.1)

            # 6. Tab Strip Grid <-> Master/Clip-reset strip; Enter resets clip counter; Esc returns.
            trial.keys("tab")
            time.sleep(0.1)
            assert shot(f"mixer-master-{palette_name}").getpixel((50, 19)) == green_focus
            trial.keys("n", "m", "b", "k", "k", "m", "m")
            edited = shot(f"mixer-master-edited-{palette_name}").crop((52, 21, 124, 31))
            trial.keys("ctrl+z")
            undone = shot(f"mixer-master-undo-{palette_name}").crop((52, 21, 124, 31))
            assert edited.tobytes() != undone.tobytes()
            trial.keys("ctrl+y", "return")
            time.sleep(0.1)
            trial.keys("escape")
            time.sleep(0.1)
            assert shot(f"mixer-back-{palette_name}").getpixel((50, 19)) == border

            # 7. Playback (Space), verify live peak meter pixels, and 8 WAV master capture toggle.
            trial.keys("space")
            time.sleep(0.45)
            mx_play = shot(f"mixer-play-{palette_name}")
            meter_lit = (
                has_color(mx_play, (31, 61, 35, 119), mint)
                or has_color(mx_play, (31, 61, 35, 119), yellow)
                or has_color(mx_play, (70, 61, 74, 119), mint)
                or has_color(mx_play, (70, 61, 74, 119), yellow)
                or has_color(mx_play, (108, 22, 132, 30), mint)
            )
            assert meter_lit, f"Live meters did not light up during playback ({palette_name})"

            trial.keys("8")
            time.sleep(0.6)
            assert has_color(shot(f"mixer-wav-{palette_name}"), (178, 20, 228, 32), red)
            trial.keys("8")
            time.sleep(0.35)
            trial.keys("space")
            time.sleep(0.15)
            wavs = list((trial.root / "data/0lab/recordings").glob("0lab-*.wav"))
            assert wavs and wavs[0].stat().st_size > 44, f"Expected non-empty WAV recording ({palette_name})"

            # 8. Save in-place and verify exact persisted Bass level=70, pan=+11.
            trial.keys("ctrl+s")
            trial.wait(lambda: "Tracks Saved WP54BANK" in trial.log.read_text(), "save WP54BANK.0tr")
            lvl, pan = parse_track_level_pan(proj.read_text(), "Bass")
            assert (lvl, pan) == (70, 11), f"Expected Bass (70, 11), got {(lvl, pan)}"
            assert "\nmaster 6\n" in proj.read_text()
            trial.keys("ctrl+o", "4", *"wp54clip", "return")
            trial.wait(lambda: "Tracks Opened WP54CLIP" in trial.log.read_text(), "open overload fixture")
            trial.keys("i", "space", "8")
            time.sleep(1.2)
            assert has_color(shot(f"mixer-overload-{palette_name}"), (137, 21, 175, 31), red)
            trial.keys("8", "space", "tab", "return")
            assert not has_color(shot(f"mixer-reset-{palette_name}"), (137, 21, 175, 31), red)
            (overload_wav,) = set(wavs[0].parent.glob("0lab-*.wav")) - set(wavs)
            with wave.open(str(overload_wav), "rb") as take:
                assert take.getsampwidth() == 2
                assert 0 < max(map(abs, array("h", take.readframes(take.getnframes())))) <= 29205
            trial.keys("ctrl+q")

    print(f"WP 5.4 mixer workflow ({palette_name}) passed")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", nargs="?", default="build/linux-x86-64/Debug/0lab")
    args = parser.parse_args()
    binary = Path(args.binary).resolve()
    assert binary.exists(), f"Missing binary {binary}"
    with tempfile.TemporaryDirectory(prefix="0lab-wp54-") as tmp:
        root = Path(tmp)
        exercise_palette(root, binary, True)
        exercise_palette(root, binary, False)
    print("WP 5.4 MIXER workflow passed in both palettes")


if __name__ == "__main__":
    main()
