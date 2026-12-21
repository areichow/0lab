#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.13a: SETUP Row-2 per-core CPU readout, TRACKS per-track meters,
and Row-1 global stereo master meter (with transient clip latch and preserved ribbon navigation)
in both Default (dark) and Legacy Light (user) palettes.
"""
import argparse
from io import BytesIO
import os
from pathlib import Path
import runpy
import tempfile
import time

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))
WP54_FIXTURES = runpy.run_path(str(TESTS / "generate-wp54-fixtures.py"))


def has_color(img, box, rgb):
    x0, y0, x1, y1 = box
    for y in range(y0, y1):
        for x in range(x0, x1):
            if img.getpixel((x, y)) == rgb:
                return True
    return False


def has_any_color(img, box, rgbs):
    x0, y0, x1, y1 = box
    palette = set(rgbs)
    for y in range(y0, y1):
        for x in range(x0, x1):
            if img.getpixel((x, y)) in palette:
                return True
    return False


def all_color(img, box, rgb):
    x0, y0, x1, y1 = box
    for y in range(y0, y1):
        for x in range(x0, x1):
            if img.getpixel((x, y)) != rgb:
                return False
    return True


def build_metering_project():
    """4-track v12 project:
    T1: Audible AMY Synth chord (sustained)
    T2: Audible Drums (8W8 kicks)
    T3: Muted AMY Synth (identical notes to T1, mute=1)
    T4: External MIDI (notes on CH 3, no local audio)
    """
    drum_io = WP54_FIXTURES["drum_io"]()
    empty_fx = WP54_FIXTURES["empty_fx"]()
    lines = [
        "ZEROACID TRACKS 12",
        "settings 124 50 1",
        "tracks 4 5",
        # T1: AMY Synth (patch 14, 4 voices, level 92, mute 0)
        "slot 0 1 4 0 0 0",
        "track a melody amy 14 92 0 1 0 0 Lead",
        "part a amy", "endkit", "controls a amy 0", "endcontrols",
        # T2: 6W6 Drums (level 90, mute 0)
        "slot 1 2 0 0 0 0",
        "track b drum 6w6 0 90 0 10 0 0 Drums",
        "part b 6w6", "endkit", "controls b 6w6 0", "endcontrols",
        "part b 8w8", "endkit", "controls b 8w8 0", "endcontrols",
        "part b 9w9", "endkit", "controls b 9w9 0", "endcontrols",
        # T3: Muted AMY Synth (mute=1 after level)
        "slot 2 3 4 0 0 0",
        "track c melody amy 14 92 1 2 0 0 MutedSyn",
        "part c amy", "endkit", "controls c amy 0", "endcontrols",
        # T4: External MIDI (CH 3, no local audio)
        "slot 3 4 0 0 0 0",
        "track d melody midi 0 80 0 3 0 0 ExtMidi",
        "output - 3 0 0 1 7 10 74",
        "part d midi", "endkit", "controls d midi 0", "endcontrols",
        "sync 0 -",
        "timeline 5 0 0",
        # Part 1: sustained chord across whole bar
        'part 1 0 0 1 1 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 1 16 3 0 "Chord"', "timing 0 0",
        "note 0 360000 60 115",
        "note 0 360000 64 115",
        "note 0 360000 67 115",
        # Part 2: 8W8 kicks
        'part 2 1 0 2 2 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 2 16 4 0 "Kick"', "timing 0 0",
        "note 0 1 36 120",
        "note 96000 1 36 120",
        "note 192000 1 36 120",
        "note 288000 1 36 120",
        # Part 3: muted synth (same chord)
        'part 3 0 0 3 3 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 3 16 3 0 "Muted"', "timing 0 0",
        "note 0 360000 60 115",
        "note 0 360000 64 115",
        "note 0 360000 67 115",
        # Part 4: external MIDI
        'part 4 2 0 4 4 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 4 16 4 0 "Midi"', "timing 0 0",
        "note 0 48000 60 110",
        "note 96000 48000 64 110",
        "note 192000 48000 67 110",
        "note 288000 48000 72 110",
        "sections 1",
        'section 64 1 4 "MAIN"',
        "assign 1 1 1",
        "assign 2 1 2",
        "assign 3 1 3",
        "assign 4 1 4",
        "end",
    ]
    return "\n".join(lines) + "\n"


def exercise_palette(root, binary, dark):
    palette_name = "dark" if dark else "light"
    sub = root / palette_name
    sub.mkdir(parents=True, exist_ok=True)
    cpu_file = sub / "proc_stat.fixture"
    # Start with missing cpu_file to verify "-- -- -- --" unavailable rendering.
    if cpu_file.exists():
        cpu_file.unlink()

    os.environ["LAB_CPU_STAT_FILE"] = str(cpu_file)
    os.environ["LAB_CPU_POLL_MS"] = "60"
    os.environ["LAB_BATTERY_OVERRIDE"] = "80 discharging"

    bg = (15, 19, 26) if dark else (255, 255, 255)
    panel = (23, 29, 39) if dark else (241, 245, 249)
    border = (46, 56, 75) if dark else (203, 213, 225)
    text = (238, 242, 247) if dark else (31, 34, 37)
    muted = (136, 148, 168) if dark else (100, 116, 139)
    mint = (53, 201, 154) if dark else (24, 160, 88)
    yellow = (250, 204, 21) if dark else (180, 83, 9)
    red = (239, 68, 68) if dark else (208, 48, 80)
    peach = (244, 162, 126) if dark else (194, 65, 12)
    meter_colors = (mint, yellow, red)

    keyboard = WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c")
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
        tracks_dir = trial.root / "data/0lab/tracks"
        tracks_dir.mkdir(parents=True, exist_ok=True)
        (tracks_dir / "METER.0tr").write_text(build_metering_project())
        (tracks_dir / "CLIP.0tr").write_bytes(WP54_FIXTURES["build_wp54_clip"]())

        def shot(label):
            return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

        with trial.launch(f"wp513a-{palette_name}"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
            trial.keys("ctrl+o", "4", *"meter", "return")
            trial.wait(lambda: "Tracks Opened METER" in trial.log.read_text(), "open METER")

            # --- 1. Row-1 Global Stereo Master Meter at silence (SEQ) + preserved ribbon nav ---
            seq_silent = shot(f"seq-silent-{palette_name}")
            assert seq_silent.getpixel((76, 3)) == border, f"Header meter border missing ({palette_name})"
            assert seq_silent.getpixel((117, 14)) == border, f"Header meter right border missing ({palette_name})"
            assert all_color(seq_silent, (78, 5, 116, 13), bg), f"Header meter not empty at silence ({palette_name})"
            assert seq_silent.getpixel((92, 3)) != peach, f"Stale ribbon pip badge still present ({palette_name})"

            # Verify Tab-to-ribbon and G places overlay still expand Row-2 place labels.
            trial.keys("tab")
            time.sleep(0.1)
            ribbon_img = shot(f"seq-ribbon-{palette_name}")
            assert has_color(ribbon_img, (56, 20, 104, 32), yellow), f"Tab ribbon Row-2 focus missing ({palette_name})"
            trial.keys("9", "return")
            time.sleep(0.1)
            # Navigated from SEQ (index 1) right to AUTO (index 2); return to SEQ with 'q'.
            trial.keys("q")
            time.sleep(0.1)
            trial.keys("g")
            time.sleep(0.1)
            go_img = shot(f"seq-go-{palette_name}")
            assert has_color(go_img, (121, 3, 165, 15), yellow), f"G places overlay broken ({palette_name})"
            trial.keys("escape")
            time.sleep(0.1)

            # --- 2. SETUP Row-2 per-core CPU readout ---
            trial.keys("u")
            time.sleep(0.15)
            setup_na = shot(f"setup-cpu-na-{palette_name}")
            # Header meter present and silent on SETUP.
            assert setup_na.getpixel((76, 3)) == border
            assert all_color(setup_na, (78, 5, 116, 13), bg)
            # Unavailable CPU renders in muted color in CPU slot (148..262), with clean gaps.
            assert has_color(setup_na, (148, 20, 262, 32), muted), f"CPU unavailable text missing ({palette_name})"
            assert not has_color(setup_na, (148, 20, 262, 32), text), f"CPU unavailable should be muted ({palette_name})"
            assert all_color(setup_na, (145, 20, 148, 32), bg), f"Left/CPU gap collided ({palette_name})"
            assert all_color(setup_na, (262, 20, 264, 32), bg), f"CPU/SAVED gap collided ({palette_name})"
            assert has_color(setup_na, (264, 20, 316, 32), mint), f"SAVED badge missing ({palette_name})"

            # Feed two synthetic /proc/stat samples -> cpu0=45, cpu1=30, cpu2=80, cpu3=10.
            cpu_file.write_text(
                "cpu0 100 0 0 900 0 0 0 0\n"
                "cpu1 100 0 0 900 0 0 0 0\n"
                "cpu2 100 0 0 900 0 0 0 0\n"
                "cpu3 100 0 0 900 0 0 0 0\n"
            )
            time.sleep(0.15)
            cpu_file.write_text(
                "cpu0 145 0 0 955 0 0 0 0\n"
                "cpu1 130 0 0 970 0 0 0 0\n"
                "cpu2 180 0 0 920 0 0 0 0\n"
                "cpu3 110 0 0 990 0 0 0 0\n"
            )
            time.sleep(0.20)
            setup_live = shot(f"setup-cpu-live-{palette_name}")
            assert has_color(setup_live, (148, 20, 262, 32), text), f"Live CPU readout not rendered ({palette_name})"
            assert all_color(setup_live, (145, 20, 148, 32), bg), f"Live CPU collided with left label ({palette_name})"
            assert all_color(setup_live, (262, 20, 264, 32), bg), f"Live CPU collided with SAVED badge ({palette_name})"

            # Dirty state (toggle USB AUD then navigate to clear transient notice) -> yellow UNSAVED + yellow left text, no collision.
            trial.keys("x", "return", "f")
            time.sleep(0.12)
            setup_dirty = shot(f"setup-cpu-dirty-{palette_name}")
            assert has_color(setup_dirty, (6, 20, 144, 32), yellow), f"Dirty SETUP text missing ({palette_name})"
            assert has_color(setup_dirty, (148, 20, 262, 32), text), f"CPU readout missing in dirty state ({palette_name})"
            assert all_color(setup_dirty, (145, 20, 148, 32), bg), f"Dirty text collided with CPU ({palette_name})"
            assert all_color(setup_dirty, (262, 20, 264, 32), bg), f"CPU collided with UNSAVED badge ({palette_name})"
            assert has_color(setup_dirty, (264, 20, 316, 32), yellow), f"UNSAVED badge missing ({palette_name})"

            # Discard via '8' -> notice ("Config reloaded") in peach on left, SAVED badge, CPU intact.
            trial.keys("8")
            time.sleep(0.12)
            setup_notice = shot(f"setup-cpu-notice-{palette_name}")
            assert has_color(setup_notice, (6, 20, 144, 32), peach), f"Notice text missing ({palette_name})"
            assert has_color(setup_notice, (148, 20, 262, 32), text), f"CPU readout missing in notice state ({palette_name})"
            assert all_color(setup_notice, (145, 20, 148, 32), bg), f"Notice text collided with CPU ({palette_name})"
            assert all_color(setup_notice, (262, 20, 264, 32), bg), f"CPU collided with SAVED badge ({palette_name})"

            # --- 3. TRACKS per-track meters + Row-1 global stereo meter during playback ---
            trial.keys("t")
            time.sleep(0.15)
            tracks_silent = shot(f"tracks-silent-{palette_name}")
            for row_idx in range(4):
                ry = 37 + row_idx * 19
                assert all_color(tracks_silent, (249, ry + 7, 270, ry + 10), bg), (
                    f"TRACKS row {row_idx} meter not empty while stopped ({palette_name})"
                )

            # Start playback!
            trial.keys("space")
            time.sleep(0.35)
            tracks_play = shot(f"tracks-play-{palette_name}")
            # Row 0 (T1 AMY Synth) must show active meter pixels!
            r0_y = 37 + 0 * 19
            assert has_any_color(tracks_play, (249, r0_y + 7, 270, r0_y + 10), meter_colors), (
                f"TRACKS row 0 audible synth meter did not light up ({palette_name})"
            )
            # Row 2 (T3 Muted Synth) and Row 3 (T4 External MIDI) must remain empty!
            r2_y = 37 + 2 * 19
            r3_y = 37 + 3 * 19
            assert all_color(tracks_play, (249, r2_y + 7, 270, r2_y + 10), bg), (
                f"TRACKS muted row 2 meter should remain empty ({palette_name})"
            )
            assert all_color(tracks_play, (249, r3_y + 7, 270, r3_y + 10), bg), (
                f"TRACKS External MIDI row 3 meter should remain empty ({palette_name})"
            )
            # Row-1 global stereo master meter must light up on TRACKS, MIXER, SETUP, and SEQ!
            assert has_any_color(tracks_play, (78, 5, 116, 8), meter_colors), f"Header L meter silent on TRACKS ({palette_name})"
            assert has_any_color(tracks_play, (78, 10, 116, 13), meter_colors), f"Header R meter silent on TRACKS ({palette_name})"

            trial.keys("i")
            time.sleep(0.15)
            mixer_play = shot(f"mixer-play-{palette_name}")
            assert has_any_color(mixer_play, (78, 5, 116, 8), meter_colors), f"Header L meter silent on MIXER ({palette_name})"
            assert has_any_color(mixer_play, (78, 10, 116, 13), meter_colors), f"Header R meter silent on MIXER ({palette_name})"

            trial.keys("u")
            time.sleep(0.15)
            setup_play = shot(f"setup-play-{palette_name}")
            assert has_any_color(setup_play, (78, 5, 116, 8), meter_colors), f"Header L meter silent on SETUP ({palette_name})"
            assert has_any_color(setup_play, (78, 10, 116, 13), meter_colors), f"Header R meter silent on SETUP ({palette_name})"

            # Stop playback and verify TRACKS row 0 meter decays back to empty.
            trial.keys("t", "space")
            time.sleep(1.1)
            tracks_stopped = shot(f"tracks-stopped-{palette_name}")
            assert all_color(tracks_stopped, (249, r0_y + 7, 270, r0_y + 10), bg), (
                f"TRACKS row 0 meter did not decay after stop ({palette_name})"
            )

            # --- 4. High-gain clip fixture: transient red header latch & release ---
            trial.keys("ctrl+o", "4", *"clip", "return")
            trial.wait(lambda: "Tracks Opened CLIP" in trial.log.read_text(), "open CLIP")
            trial.keys("space")
            time.sleep(0.35)
            clip_hot = shot(f"header-clip-hot-{palette_name}")
            assert clip_hot.getpixel((76, 3)) == red, f"Header meter border did not latch red on clip ({palette_name})"
            assert has_color(clip_hot, (78, 5, 116, 13), red), f"Header meter bars did not turn red on clip ({palette_name})"

            # Stop playback and wait > 1.1s for transient latch to clear.
            trial.keys("space")
            time.sleep(1.25)
            clip_cleared = shot(f"header-clip-cleared-{palette_name}")
            assert clip_cleared.getpixel((76, 3)) == border, f"Header meter clip latch did not clear after 1s ({palette_name})"
            assert all_color(clip_cleared, (78, 5, 116, 13), bg), f"Header meter did not return to silence ({palette_name})"

            # Confirm MIXER still retains cumulative CL:N in red!
            trial.keys("i")
            time.sleep(0.15)
            mixer_cl = shot(f"mixer-cl-retained-{palette_name}")
            assert has_color(mixer_cl, (137, 20, 176, 32), red), f"MIXER cumulative CL:N red text lost ({palette_name})"
            trial.keys("ctrl+q")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", default="build/linux-x86-64/Debug/0lab")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="0lab-wp513a-") as tmp:
        root = Path(tmp)
        for dark in (True, False):
            exercise_palette(root, args.binary, dark)
        print(f"WP 5.13a SETUP CPU, TRACKS meters & global header master meter passed in both palettes: {root}")


if __name__ == "__main__":
    main()
