#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.13: Theme selection, fallback, persistence, discard, config consumers, and 320x170 rendering."""
import argparse
from io import BytesIO
import os
from pathlib import Path
import runpy
import stat
import tempfile
import time

from PIL import Image

TESTS = Path(__file__).resolve().parent
REPO = TESTS.parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))


def has_color(img, box, rgb):
    x0, y0, x1, y1 = box
    for y in range(y0, y1):
        for x in range(x0, x1):
            if img.getpixel((x, y)) == rgb:
                return True
    return False


def shot_img(trial, label):
    return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")


def capture_theme(root, binary, name, conf_text, *, capture_splash=False, capture_toast=False):
    sub = root / name
    sub.mkdir(parents=True, exist_ok=True)
    battery_file = sub / "battery.override"
    battery_file.write_text("80 discharging\n")

    old_bat = os.environ.get("LAB_BATTERY_OVERRIDE_FILE")
    old_poll = os.environ.get("LAB_BATTERY_POLL_MS")
    old_cpu = os.environ.get("LAB_CPU_STAT_FILE")
    old_splash = os.environ.get("OLAB_CAPTURE_SPLASH")
    os.environ["LAB_BATTERY_OVERRIDE_FILE"] = str(battery_file)
    os.environ["LAB_BATTERY_POLL_MS"] = "100"
    os.environ["LAB_CPU_STAT_FILE"] = str(sub / "nonexistent_proc_stat")
    if capture_splash:
        os.environ["OLAB_CAPTURE_SPLASH"] = "1"
    else:
        os.environ.pop("OLAB_CAPTURE_SPLASH", None)

    try:
        with WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](sub, binary, keyboard, None, "")
            if conf_text is None:
                trial.config.unlink(missing_ok=True)
            else:
                trial.config.write_text(conf_text)
            proj = trial.root / "data/0lab/tracks/WP513.0tr"
            ROUTING["old_project"](proj)
            out = {}
            with trial.launch(name):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), f"{name} boot")
                if capture_splash:
                    shots_dir = trial.home / "Pictures/Screenshots"
                    splash_files = sorted(shots_dir.glob("*.png")) if shots_dir.exists() else []
                    assert splash_files, f"Expected splash capture in {shots_dir}"
                    out["splash"] = Image.open(splash_files[0]).convert("RGB")
                trial.keys("ctrl+o", "4", *"wp513", "return")
                trial.wait(lambda: "Tracks Opened WP513" in trial.log.read_text(), f"{name} open")
                out["seq"] = shot_img(trial, f"{name}-seq")
                if capture_toast:
                    battery_file.write_text("14 discharging\n")
                    time.sleep(0.35)
                    out["toast"] = shot_img(trial, f"{name}-toast")
                trial.keys("ctrl+q")
            return out, trial.log.read_text(), trial.config.read_text() if trial.config.exists() else ""
    finally:
        for k, v in (("LAB_BATTERY_OVERRIDE_FILE", old_bat),
                     ("LAB_BATTERY_POLL_MS", old_poll),
                     ("LAB_CPU_STAT_FILE", old_cpu),
                     ("OLAB_CAPTURE_SPLASH", old_splash)):
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary")
    parser.add_argument("--results")
    args = parser.parse_args()
    binary = str(Path(args.binary).resolve())
    root = Path(args.results) if args.results else Path(tempfile.mkdtemp(prefix="0lab-wp513-"))
    root.mkdir(parents=True, exist_ok=True)

    default_block = WORKFLOW["extract_default_theme_example"]()
    default_panel = (23, 29, 39)
    custom_panel = (24, 38, 58)

    # First-run seeding and obsolete settings both select Default.
    default, _, seeded_text = capture_theme(root, binary, "missing", None, capture_splash=True)
    assert default["seq"].getpixel((0, 0)) == default_panel
    assert default["splash"].getpixel((0, 0)) == (15, 19, 26)
    assert "# theme=default" in seeded_text and "[routing]" not in seeded_text

    legacy, _, legacy_after = capture_theme(
        root, binary, "legacy-dark-mode-no", "[application]\ndark_mode=no\n"
    )
    assert legacy["seq"].tobytes() == default["seq"].tobytes(), "Legacy dark_mode=no was not ignored"
    assert legacy_after == "[application]\ndark_mode=no\n", "Load unexpectedly modified existing config"

    # Exercise the theme feature by replacing a few roles in the Default example.
    custom_block = (
        default_block
        .replace("bg=#0F131A", "bg = #123456")
        .replace("panel=#171D27", "panel = #18263A")
        .replace("splashWaveInk=#000000", "splashWaveInk=#FF00AA")
        .replace("toastPanel=#232632", "toastPanel=#442266")
        .replace("white=#FFFFFF", "white=#FFE066")
    )
    custom_bundle, _, _ = capture_theme(
        root, binary, "custom-roles", "[application]\ntheme=user\n\n" + custom_block,
        capture_splash=True, capture_toast=True
    )
    assert custom_bundle["splash"].getpixel((0, 0)) == (0x12, 0x34, 0x56), "Custom bg not applied to splash"
    assert has_color(custom_bundle["splash"], (20, 18, 108, 120), (0xFF, 0x00, 0xAA)), "Custom splashWaveInk missing"
    assert has_color(custom_bundle["toast"], (10, 24, 310, 50), (0x44, 0x22, 0x66)), "Custom toastPanel missing"
    assert has_color(custom_bundle["toast"], (288, 3, 319, 15), (0xFF, 0xE0, 0x66)), "Custom white on critical battery missing"

    # Live SETUP selection, immediate redraw, no-write during preview, discard (8 RST), save + restart,
    #    invalid fallback + continued valid settings (midi_learn_all_channels & system_mute alias), and failed save!
    sub = root / "interactive"
    sub.mkdir(parents=True, exist_ok=True)
    with WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c") as keyboard:
        trial = WORKFLOW["Trial"](sub, binary, keyboard, None, "")
        initial_conf = (
            "# user comment preserved\n"
            "[application]\n"
            "dark_mode=no\n"
            "theme=default\n"
            "[external]\n"
            "midi_learn_all_channels=yes\n"
            "[hotkeys]\n"
            "global.system_mute=Ctrl+Alt+M\n\n"
            + custom_block
        )
        trial.config.write_text(initial_conf)
        mtime_before = trial.config.stat().st_mtime_ns

        with trial.launch("interactive-1"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "interactive boot")
            # Exercise real supported hotkey alias (Ctrl+Alt+M -> mute toast) & toggle theme in SETUP!
            trial.keys("ctrl+alt+m")
            time.sleep(0.25)
            # Open SETUP [U], verify Default dark panel initially
            trial.keys("u")
            time.sleep(0.15)
            s_def = shot_img(trial, "setup-default")
            assert s_def.getpixel((0, 0)) == default_panel, "Expected dark panel in Default"
            # Toggle to User (4 THM) to verify immediate redraw with the custom panel role.
            trial.keys("4")
            time.sleep(0.15)
            s_usr = shot_img(trial, "setup-user-preview")
            assert s_usr.getpixel((0, 0)) == custom_panel, "4 THM did not immediately redraw User palette"
            # Preview MUST NOT write config!
            assert trial.config.read_text() == initial_conf, "Theme preview modified config file"
            assert trial.config.stat().st_mtime_ns == mtime_before, "Theme preview touched config mtime"
            # Discard (8 RST) -> immediately restores Default dark!
            trial.keys("8")
            time.sleep(0.15)
            s_rst = shot_img(trial, "setup-after-rst")
            assert s_rst.getpixel((0, 0)) == default_panel, "8 RST did not restore saved Default palette"
            # Toggle to User again via row 0 Enter, then save (7 SAV)!
            trial.keys("return")
            time.sleep(0.15)
            assert shot_img(trial, "setup-user-enter").getpixel((0, 0)) == custom_panel
            trial.keys("7")
            time.sleep(0.2)
            saved_conf = trial.config.read_text()
            assert "theme=user\n" in saved_conf, f"7 SAV did not persist theme=user: {saved_conf}"
            assert "# user comment preserved\n" in saved_conf
            assert "dark_mode=no\n" in saved_conf
            assert "global.system_mute=Ctrl+Alt+M\n" in saved_conf
            assert "midi_learn_all_channels=yes\n" in saved_conf
            assert custom_block in saved_conf, "7 SAV altered [theme] block text"
            assert "[routing]" not in saved_conf, "7 SAV wrote obsolete [routing] section"
            trial.keys("escape", "ctrl+q")

        # Restart and verify saved User theme persists immediately!
        with trial.launch("interactive-restart"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "restart boot")
            restarted = shot_img(trial, "restarted-user")
            assert restarted.getpixel((0, 0)) == custom_panel, "Saved User theme did not persist across restart"
            trial.keys("ctrl+q")

        # Fallback test: partial [theme] block with theme=user -> full Default palette, reason in log & SETUP,
        # original invalid block & requested theme=user preserved on save, and other valid settings remain active!
        broken_conf = (
            "[application]\n"
            "theme=user\n"
            "[external]\n"
            "midi_learn_all_channels=yes\n"
            "encoder_bus=/dev/i2c-2\n"
            "[theme]\n"
            "bg = #123456\n"
            "panel=#654321\n"
        )
        trial.config.write_text(broken_conf)
        with trial.launch("interactive-fallback"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "fallback boot")
            log_text = trial.log.read_text()
            assert "Theme fallback to Default:" in log_text, f"Missing fallback warning in log: {log_text}"
            fb_seq = shot_img(trial, "fallback-seq")
            assert fb_seq.getpixel((0, 0)) == default_panel, "Fallback did not render full Default dark palette"
            trial.keys("u")
            time.sleep(0.15)
            fb_setup = shot_img(trial, "fallback-setup")
            # Peach fallback notice should be rendered in Row 2 (x=6..254, y=20..31)
            assert has_color(fb_setup, (6, 20, 254, 32), (244, 162, 126)), "Fallback reason not surfaced in SETUP Row 2"
            # Save in fallback state -> preserves requested theme=user AND broken [theme] text!
            trial.keys("7")
            time.sleep(0.2)
            fb_saved = trial.config.read_text()
            assert "theme=user\n" in fb_saved
            assert "bg = #123456\npanel=#654321\n" in fb_saved
            assert "midi_learn_all_channels=yes\n" in fb_saved
            assert "encoder_bus=/dev/i2c-2\n" in fb_saved
            trial.keys("escape", "ctrl+q")

        # Failed save test: make home dir read-only so atomic temp file creation fails cleanly.
        trial.config.write_text("[application]\ntheme=default\n\n" + custom_block)
        before_ro = trial.config.read_text()
        os.chmod(trial.home, stat.S_IRUSR | stat.S_IXUSR)
        try:
            with trial.launch("interactive-save-fail"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "save-fail boot")
                trial.keys("u", "4")
                time.sleep(0.15)
                trial.keys("7")
                time.sleep(0.2)
                ro_shot = shot_img(trial, "save-fail-setup")
                # UNSAVED yellow badge at (258..316, 20..32) must remain after failed save!
                assert has_color(ro_shot, (258, 20, 316, 32), (250, 204, 21)), "UNSAVED badge lost after failed save"
                trial.keys("escape", "ctrl+q")
        finally:
            os.chmod(trial.home, stat.S_IRWXU)
        assert trial.config.read_text() == before_ro, "Failed save mutated config file"

    print(f"WP 5.13 theme selection, fallback, persistence, discard, config consumers and 320x170 rendering passed: {root}", flush=True)


if __name__ == "__main__":
    main()
