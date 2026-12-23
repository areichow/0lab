#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.15 Context-Sensitive Navigable Online Help (Fn+H) end-to-end."""
from io import BytesIO
import os
from pathlib import Path
import runpy
import struct
import sys
import tempfile
import time

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = ROUTING["WORKFLOW"]
FIXTURE = runpy.run_path(str(TESTS / "generate-wp515-fixtures.py"))

SDLK_F1 = 0x4000003a
SDLK_ESCAPE = 0x1b
KMOD_CTRL = 0x0040


def send_sdl(keyboard, symbol, mod=0):
    for state in (0, 1):
        os.write(keyboard.fd, struct.pack("=IHH", symbol, mod, state))
    time.sleep(0.08)


def legacy_light_theme_block():
    text = (TESTS.parent / "config/0lab.conf").read_text()
    marker = "# --- Example 2: Legacy Light theme ---"
    start = text.index(marker)
    lines = []
    for line in text[start:].splitlines()[1:]:
        s = line.strip()
        if s.startswith("# [theme]") or (lines and s.startswith("# ") and "=" in s):
            lines.append(s[2:])
    return "\n".join(lines) + "\n"


def exercise(binary, root, theme="default"):
    with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
        trial = WORKFLOW["Trial"](root, binary, keyboard, None, "")
        if theme == "default":
            trial.config.write_text("[application]\ntheme=default\n[external]\nmidi_in=no\nsource=\n")
        else:
            trial.config.write_text("[application]\ntheme=user\n[external]\nmidi_in=no\nsource=\n\n" + legacy_light_theme_block())
        project = root / "data/0lab/tracks/HELPTOUR.0tr"
        project.parent.mkdir(parents=True, exist_ok=True)
        project.write_text(FIXTURE["project"]())

        def shot(label):
            return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

        def help_key():
            send_sdl(keyboard, SDLK_F1)

        def panic_key():
            send_sdl(keyboard, SDLK_ESCAPE, KMOD_CTRL)

        def body_crop(img):
            return img.crop((2, 20, 318, 153)).tobytes()

        def title_crop(img):
            return img.crop((37, 22, 189, 35)).tobytes()

        def content_crop(img):
            return img.crop((6, 38, 314, 149)).tobytes()

        def screen_crop(img, mask_cpu=None):
            c = img.crop((0, 18, 320, 170)).copy()
            if mask_cpu:
                x0, y0, x1, y1 = mask_cpu
                for yy in range(y0 - 18, y1 - 18):
                    for xx in range(x0, x1):
                        c.putpixel((xx, yy), (0, 0, 0))
            return c.tobytes()

        cyan_border = (34, 211, 238) if theme == "default" else (2, 132, 199)

        with trial.launch(f"wp515-{theme}"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
            trial.keys("ctrl+shift+o", *"helptour", "return")
            trial.wait(lambda: "Tracks Opened HELPTOUR" in trial.log.read_text(), "open HELPTOUR")

            # Helper: open Help on current screen, verify Help border, capture title, close with Esc or Fn+H, verify exact restore.
            captured_topics = {}

            def check_context(name, close_with_help=False, mask_cpu=None):
                before = screen_crop(shot(f"{name}-before"), mask_cpu=mask_cpu)
                help_key()
                opened = shot(f"{name}-help")
                assert opened.getpixel((2, 20)) == cyan_border, f"{name}: Help border not visible"
                t = title_crop(opened)
                captured_topics[name] = t
                if close_with_help:
                    help_key()
                else:
                    trial.keys("escape")
                after = screen_crop(shot(f"{name}-after"), mask_cpu=mask_cpu)
                assert after == before, f"{name}: screen/focus did not restore identically after closing Help"
                return opened

            # 1. SEQ Poly (Track 1)
            trial.keys("q")
            check_context("seq_poly", close_with_help=True)

            # 2. Modal isolation on SEQ Poly: send editing/transport/nav keys while Help is open, verify zero mutation!
            seq_before = screen_crop(shot("iso-before"))
            help_key()
            trial.keys("return", " ", "0", "k", "b", "n", "m", "d", "backspace", "4", "5", "6", "7", "8", "p", "t", "i")
            still_help = shot("iso-still-help")
            assert still_help.getpixel((2, 20)) == cyan_border, "Help closed unexpectedly on blocked keys"
            trial.keys("escape")
            seq_after = screen_crop(shot("iso-after"))
            assert seq_after == seq_before, "Underlying SEQ mutated while Help was open!"

            # 3. TOC navigation, scrolling, section jump (Z/C), paging (3/9), and Enter open
            help_key()
            body_p1 = content_crop(shot("nav-body-p1"))
            trial.keys("9")
            body_p2 = content_crop(shot("nav-body-p2"))
            assert body_p2 != body_p1, "9 did not page Help body forward"
            trial.keys("3")
            assert content_crop(shot("nav-body-back")) == body_p1, "3 did not page Help body back"
            trial.keys("x")
            body_s1 = content_crop(shot("nav-body-s1"))
            assert body_s1 != body_p1, "X did not scroll Help body down"
            trial.keys("f")
            assert content_crop(shot("nav-body-s0")) == body_p1, "F did not scroll Help body up"
            sec_before = title_crop(shot("nav-sec-before"))
            trial.keys("c")
            sec_next = title_crop(shot("nav-sec-next"))
            assert sec_next != sec_before, "C did not jump to next section"
            trial.keys("z")
            sec_prev = title_crop(shot("nav-sec-prev"))
            assert sec_prev != sec_next, "Z did not jump to previous section"
            # Toggle to TOC with Tab
            trial.keys("tab")
            toc_view = shot("nav-toc")
            assert toc_view.getpixel((2, 20)) == cyan_border
            toc_c1 = content_crop(toc_view)
            assert toc_c1 != body_p1, "Tab did not switch to TOC"
            trial.keys("x")
            toc_c2 = content_crop(shot("nav-toc-down"))
            assert toc_c2 != toc_c1, "X did not move TOC selection"
            trial.keys("c")
            toc_c3 = content_crop(shot("nav-toc-nextsec"))
            assert toc_c3 != toc_c2, "C did not jump section in TOC"
            trial.keys("return")
            opened_from_toc = shot("nav-toc-opened")
            assert content_crop(opened_from_toc) != toc_c3, "Enter did not open selected TOC topic"
            trial.keys("escape")

            if theme != "default":
                # For light theme we already verified rendering, border contrast, isolation, and navigation.
                send_sdl(keyboard, ord("q"), KMOD_CTRL)
                time.sleep(0.2)
                if trial.app.poll() is None:
                    trial.keys("return")
                trial.app.wait(timeout=5)
                return

            # 4. Walk all remaining 16+ screens, sub-modes, panes, and overlays in Default theme!
            # SEQ Mono (Track 2)
            trial.keys("2")
            check_context("seq_mono")
            # SEQ Drum (Track 4)
            trial.keys("2", "2")
            check_context("seq_drum")
            # Back to Track 1
            trial.keys("1", "1", "1")
            # PAT Bank & PAT Chain (second pane)
            trial.keys("p")
            check_context("pat_bank")
            trial.keys("tab")
            check_context("pat_chain", close_with_help=True)
            trial.keys("tab")
            # AUTO
            trial.keys("a")
            check_context("auto")
            # ENG Juno (Track 1)
            trial.keys("e")
            check_context("eng_juno")
            # ENG Browser overlay (4 ENG)
            trial.keys("4")
            check_context("eng_browser")
            trial.keys("escape")
            # ENG DX-7 (Track 3)
            trial.keys("2", "2")
            check_context("eng_dx7")
            # ENG Drum (Track 4)
            trial.keys("2")
            check_context("eng_drum")
            # ENG LV2 (Track 5)
            trial.keys("2")
            check_context("eng_lv2")
            # ENG External MIDI (Track 6)
            trial.keys("2")
            check_context("eng_midi")
            # Back to Track 1 -> FX Slots, Macros, Routing
            trial.keys("1", "1", "1", "1", "1", "r")
            check_context("fx_slots")
            trial.keys("9")
            check_context("fx_macros")
            trial.keys("9")
            check_context("fx_routing")
            # PLAY & Scale Picker overlay
            trial.keys("l")
            check_context("play")
            trial.keys("4")
            check_context("scale_picker")
            trial.keys("escape", "escape")
            # TRACKS, MIXER, SONG, TIME, FILES, SETUP
            trial.keys("t")
            check_context("tracks")
            trial.keys("i")
            check_context("mixer")
            trial.keys("s")
            check_context("song")
            trial.keys("w")
            check_context("time")
            trial.keys("escape")
            trial.keys("o")
            check_context("files")
            trial.keys("u")
            check_context("setup", mask_cpu=(202, 136, 316, 151))
            # Patch Manager (Ctrl+P)
            trial.keys("q", "ctrl+p")
            check_context("patch_manager")
            trial.keys("escape")
            # Learn Manager (ENG -> Tab to scope bar -> 6 MAP)
            trial.keys("e", "tab", "6")
            check_context("learn_manager")
            trial.keys("escape", "tab")
            # MIDI LOG (Ctrl+L)
            trial.keys("ctrl+l")
            check_context("midi_monitor", close_with_help=True, mask_cpu=(87, 35, 203, 49))
            trial.keys("escape")
            # Tools Chooser overlay on SEQ (6)
            trial.keys("q", "6")
            check_context("tools_chooser")
            trial.keys("escape")

            # Verify distinctness of resolved topics across all screens/sub-modes!
            unique_titles = set(captured_topics.values())
            assert len(captured_topics) >= 25, f"Expected >=25 contexts, got {len(captured_topics)}"
            assert len(unique_titles) >= 23, f"Expected >=23 distinct Help topics, got {len(unique_titles)}"

            # 5. Ctrl+Esc panic safety while Help is open during active playback
            trial.keys("q", " ")
            time.sleep(0.15)
            help_key()
            assert shot("panic-help").getpixel((2, 20)) == cyan_border
            panic_key()
            time.sleep(0.15)
            after_panic = shot("after-panic")
            assert after_panic.getpixel((2, 20)) != cyan_border, "Ctrl+Esc panic did not dismiss Help"
            send_sdl(keyboard, ord("q"), KMOD_CTRL)
            time.sleep(0.2)
            if trial.app.poll() is None:
                trial.keys("return")
            trial.app.wait(timeout=5)


def main():
    os.environ.pop("DISPLAY", None)
    binary = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("build/linux-x86-64/Debug/0lab")
    for theme in ("default", "light"):
        with tempfile.TemporaryDirectory(prefix=f"0lab-wp515-{theme}-") as tmp:
            exercise(binary, Path(tmp), theme=theme)
    print("WP 5.15 context-sensitive Help workflow passed (Default + Legacy Light, 24+ contexts)")


if __name__ == "__main__":
    main()
