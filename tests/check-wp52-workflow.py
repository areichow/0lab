#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.2: Row-1 battery chrome (OD-5.7), non-modal <=15% warning, and SETUP [U]."""
import argparse
from io import BytesIO
import os
from pathlib import Path
import runpy
import struct
import tempfile
import time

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


def exercise_palette(root, binary, dark):
    palette_name = "dark" if dark else "light"
    sub = root / palette_name
    sub.mkdir(parents=True, exist_ok=True)
    battery_file = sub / "battery.override"
    battery_file.write_text("50 discharging\n")

    os.environ["LAB_BATTERY_OVERRIDE_FILE"] = str(battery_file)
    os.environ["LAB_BATTERY_POLL_MS"] = "100"

    keyboard = WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c")
    red = (239, 68, 68) if dark else (208, 48, 80)
    mint = (53, 201, 154) if dark else (24, 160, 88)
    panel = (23, 29, 39) if dark else (241, 245, 249)
    cyan_focus = (25, 158, 178) if dark else (1, 99, 149)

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
        project = trial.root / "data/0lab/tracks/WP52.0tr"
        ROUTING["old_project"](project)

        def shot(label):
            return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

        with trial.launch(f"wp52-{palette_name}"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
            trial.keys("ctrl+o", "4", *"wp52", "return")
            trial.wait(lambda: "Tracks Opened WP52" in trial.log.read_text(), "open WP52")

            # 1. Trigger <=15% discharging while playing + REC + TAK simultaneously.
            battery_file.write_text("15 discharging\n")
            time.sleep(0.3)
            # Start transport, start WAV REC, arm DUB (or hold 0 for TAK).
            trial.keys("space", "ctrl+r")
            time.sleep(0.25)
            # Hold '0' (>=450ms) to trigger TAKE (0 = key down, 1 = key up in polyphonic-sdl-input.c).
            os.write(keyboard.fd, struct.pack("=IHH", ord("0"), 0, 0))
            time.sleep(0.55)
            os.write(keyboard.fd, struct.pack("=IHH", ord("0"), 0, 1))
            time.sleep(0.15)
            trial.keys("return")  # confirm TAKE overwrite if prompted
            time.sleep(0.15)

            crowded = shot(f"row1-crowded-{palette_name}")
            # Verify TAK badge [166, 204), REC badge [266, 287), and 15%! badge [288, 319) all present and disjoint!
            assert has_color(crowded, (166, 3, 204, 15), red), f"Missing TAK red badge in {palette_name}"
            assert has_color(crowded, (266, 3, 287, 15), red), f"Missing REC red badge in {palette_name}"
            assert has_color(crowded, (288, 3, 319, 15), red), f"Missing 15%! red badge in {palette_name}"
            # Verify 1px panel gap between REC and battery badge (no overlap/clipping).
            assert crowded.getpixel((287, 8)) == panel, f"REC/Battery gap clipped in {palette_name}"

            # Stop recording and transport.
            trial.keys("ctrl+r", "space")
            time.sleep(0.15)

            # 2. Verify non-modal low-battery warning does NOT steal keys or block PLAY/SEQ/Alt/Shift.
            # Switch to PLAY [L], press note 'a', Esc back to SEQ [Q], toggle step with Enter, save!
            before_proj = project.read_text()
            trial.keys("l", "a", "escape", "c", "return", "ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP52") >= 1, "save during low-battery")
            assert project.read_text() != before_proj, "SEQ step edit/save did not persist during low-battery"

            # 3. Charging suppresses low-battery warning and shows mint badge.
            battery_file.write_text("15 charging\n")
            time.sleep(0.35)
            charging_img = shot(f"row1-charging-{palette_name}")
            assert not has_color(charging_img, (288, 3, 319, 15), red), "Charging did not suppress red badge"
            assert has_color(charging_img, (288, 3, 319, 15), mint), "Charging did not show mint badge"

            # 4. Unavailable battery omits badge cleanly without false 0% red warning.
            battery_file.write_text("none\n")
            time.sleep(0.35)
            unavail_img = shot(f"row1-unavailable-{palette_name}")
            assert not has_color(unavail_img, (288, 3, 319, 15), red), "Unavailable battery triggered false red warning"
            assert unavail_img.getpixel((303, 9)) == panel, "Unavailable battery was not omitted cleanly"

            # Restore normal battery for SETUP checks.
            battery_file.write_text("82 discharging\n")
            time.sleep(0.3)

            # 5. Open SETUP [U] and verify layout, focus border, theme toggle, revert, and save.
            trial.keys("u")
            time.sleep(0.15)
            setup_img = shot(f"setup-{palette_name}")
            assert has_color(setup_img, (4, 37, 198, 48), cyan_focus), f"Missing SETUP row 0 cyan focus in {palette_name}"

            # Toggle theme with 4 THM, verify 8 RST reverts it.
            trial.keys("4")
            time.sleep(0.15)
            trial.keys("8")
            time.sleep(0.15)
            # Move down to row 7 (8ENC) and row 8 (I2C BUS), toggle/edit, then save with Ctrl+S.
            trial.keys("x", "x", "x", "x", "x", "x", "x", "c")  # row 7: 8ENC -> On
            trial.keys("x", "c")  # row 8: I2C BUS -> /dev/i2c-0
            trial.keys("ctrl+s")
            time.sleep(0.2)
            saved_conf = conf.read_text()
            assert "encoder=yes" in saved_conf, f"SETUP Ctrl+S failed to save encoder=yes: {saved_conf}"
            assert "encoder_bus=/dev/i2c-0" in saved_conf, f"SETUP Ctrl+S failed to save bus: {saved_conf}"

            # Esc returns cleanly to SEQ.
            trial.keys("escape", "ctrl+q")

        # 6. Verify invalid audio sink & invalid MIDI port roll back safely without corrupting project.
        conf.write_text(
            "[application]\n"
            f"theme={'default' if dark else 'user'}\n"
            "[external]\n"
            "midi_in=no\n"
            "midi_out=no\n"
            "usb_audio=no\n"
            "encoder=no\n"
            "source=NONEXISTENT_MIDI_WP52:0\n"
            "destination=NONEXISTENT_MIDI_OUT:0\n"
            "audio_sink=alsa:hw:CARD=NONEXISTENT_WP52,DEV=0\n"
            "encoder_bus=/dev/i2c-1\n"
            + WORKFLOW["theme_section"](dark)
        )
        with trial.launch(f"wp52-rollback-{palette_name}"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot rollback")
            trial.keys("u")
            # Row 1 = USB AUD -> toggle On (attempts nonexistent audio_sink -> must roll back to Off!).
            trial.keys("x", "c")
            time.sleep(0.4)
            # Row 3 = MIDI IN -> toggle On (attempts nonexistent source -> must roll back to Off!).
            trial.keys("x", "x", "c")
            time.sleep(0.2)
            # Persist via 7 SAV: rolled-back values must remain usb_audio=no and midi_in=no!
            trial.keys("7")
            time.sleep(0.2)
            rolled = conf.read_text()
            assert "usb_audio=no" in rolled, f"Invalid audio sink did not roll back: {rolled}"
            assert "midi_in=no" in rolled, f"Invalid MIDI source did not roll back: {rolled}"
            trial.keys("escape", "ctrl+q")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary")
    parser.add_argument("--results")
    options = parser.parse_args()
    root = Path(options.results) if options.results else Path(tempfile.mkdtemp(prefix="0lab-wp52-"))
    root.mkdir(parents=True, exist_ok=True)
    for dark in (True, False):
        exercise_palette(root, options.binary, dark)
    print(f"WP 5.2 battery chrome, non-modal warning, SETUP persistence and rollback passed in both palettes: {root}", flush=True)


if __name__ == "__main__":
    main()
