#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check MIDI Monitor filters, pause/clear, and playback through the existing SDL/PTY driver."""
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
FIXTURE = runpy.run_path(str(TESTS / "generate-wp514-fixtures.py"))
PTY = runpy.run_path(str(TESTS / "check-wp512-input.py"))


def exercise(binary, root):
    source, source_slave = PTY["raw_pair"]()
    output, output_slave = PTY["raw_pair"]()
    os.set_blocking(output, False)
    try:
        with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            in_port, out_port = os.ttyname(source_slave), os.ttyname(output_slave)
            trial = WORKFLOW["Trial"](root, binary, keyboard, None, in_port)
            trial.config.write_text(f"[application]\ntheme=default\n[external]\nmidi_in=yes\nsource={in_port}\n")
            project = root / "data/0lab/tracks/MONITOR.0tr"
            project.parent.mkdir(parents=True)
            original = FIXTURE["project"](out_port)
            project.write_text(original)

            def shot(label):
                return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

            text = (238, 242, 247)

            def rows(image, x0=57, x1=315):
                # Strip timestamps and alternating row fills for exact comparisons across filters.
                masks = []
                for y in range(78, 150, 12):
                    mask = tuple(image.getpixel((x, yy)) == text for yy in range(y, y + 10) for x in range(x0, x1))
                    if any(mask):
                        masks.append(mask)
                return masks

            def send(*messages):
                os.write(source, bytes(messages))
                time.sleep(.12)

            def change(*keys):
                trial.keys(*keys)

            with trial.launch("midi-monitor"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
                change("ctrl+shift+o", *"monitor", "return")
                trial.wait(lambda: "Tracks Opened MONITOR" in trial.log.read_text(), "open fixture")
                trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "PTY output")
                trial.wait(lambda: "Polyphonic MIDI input opened" in trial.log.read_text(), "PTY input")
                def nav(symbol):
                    for state in (0, 1):
                        os.write(keyboard.fd, struct.pack("=IHH", symbol, 0, state))
                    time.sleep(.08)

                def grid(label):
                    return shot(label).crop((0, 35, 320, 153)).tobytes()

                change("q")
                nav(0x4000004a)  # Home
                start = grid("bar-start")
                nav(0x4000004d)  # End
                assert grid("bar-end") != start
                nav(0x4000004a)
                assert grid("bar-return") == start
                nav(0x4000004b)  # Page Up
                assert grid("octave-up") != start
                nav(0x4000004e)  # Page Down
                assert grid("octave-return") == start

                # ABOUT follows MIDI MON. Its body stays open while the live header changes.
                change("u")
                nav(0x4000004d)  # End
                focused = shot("about-row")
                change("return")
                about = shot("about")
                panel = (10, 21, 310, 151)
                assert about.crop(panel).tobytes() != focused.crop(panel).tobytes()
                change("f", "5", "space", "0")
                playing = shot("about-playing")
                assert playing.crop(panel).tobytes() == about.crop(panel).tobytes()
                for indicator in ((227, 4, 235, 14), (166, 3, 204, 15)):  # Play and DUB
                    assert playing.crop(indicator).tobytes() != about.crop(indicator).tobytes()
                change("0", "space", "escape")
                settings = (4, 20, 198, 151)
                assert shot("about-closed").crop(settings).tobytes() == focused.crop(settings).tobytes()
                change("f", "return", "5")
                empty = shot("empty")
                assert empty.getpixel((0, 0)) == (23, 29, 39)
                assert not rows(empty)
                change("escape", "q", "ctrl+l")

                send(0x92, 60, 96)  # IN EXT CH 3, OUT INT CH 4
                send(0xb5, 74, 100, 0xf8)  # IN EXT CH 6 and channel-less clock
                change("4")
                all_events = shot("all-paused")
                all_rows = rows(all_events)
                assert len(all_rows) == 4 and len(set(all_rows)) == 4
                send(0x82, 60, 0)
                assert rows(shot("frozen")) == all_rows

                change("8")  # IN
                assert rows(shot("in")) == [all_rows[i] for i in (0, 2, 3)]
                change("8")  # OUT
                assert rows(shot("out")) == [all_rows[1]]
                change("6", "ctrl+z")
                assert rows(shot("undo-reset")) == [all_rows[1]]
                change("ctrl+y")
                assert rows(shot("redo-reset")) == all_rows

                change("tab", "return", "x", "return", "escape")  # Sequencer only
                assert not rows(shot("sequencer-empty"))
                change("return", "x", "return", "x", "return", "x", "return", "escape")
                assert rows(shot("multi-port")) == all_rows
                change("6", "c", "x")  # SOURCE EXT
                assert rows(shot("ext-source")) == [all_rows[i] for i in (0, 2, 3)]
                change("x")  # INT
                assert rows(shot("int-source")) == [all_rows[1]]
                change("6", "c", "return", *["x"] * 3, "return", "x", "return", "escape")
                assert rows(shot("multi-channel")) == all_rows[:2]
                change("6", "7")
                assert rows(shot("notes")) == all_rows[:2]
                change("7", "7")
                assert rows(shot("cc")) == [all_rows[2]]
                change("7")
                assert not rows(shot("auto-empty"))
                change("7")
                assert rows(shot("other")) == [all_rows[3]]

                change("5", "ctrl+z")
                assert not rows(shot("cleared-frozen"))
                change("4", "6", "tab")
                for value in range(10):
                    send(0xb5, 76, value)
                newest = rows(shot("newest"))
                change("3")
                older = rows(shot("older"))
                assert len(newest) == len(older) == 6 and newest != older
                change("9")
                assert rows(shot("page-forward")) == newest
                change("f")
                assert rows(shot("scroll-up")) != newest
                change("x")
                assert rows(shot("scroll-down")) == newest

                change("5", "space", "0")
                time.sleep(.6)
                running = shot("playing-dub")
                change("0")
                assert shot("playing-no-dub").crop((118, 0, 263, 18)).tobytes() != running.crop((118, 0, 263, 18)).tobytes()
                change("4", "7", "7", "7", "7")
                auto = rows(shot("automation"))
                assert auto
                change(*(["7"] * 5))  # CC-only
                cc = rows(shot("midi-cc"))
                assert cc and set(cc).isdisjoint(auto)
                change("escape")
                assert not rows(shot("return-to-seq")) == cc
                assert project.read_text() == original
                assert (0xB3, 74, 50) in PTY["Wire"](output).poll()
                change("space", "ctrl+l")
                os.write(keyboard.fd, struct.pack("=IHH", 27, 0, 0))
                trial.app.wait(timeout=5)

    finally:
        for fd in (source, source_slave, output, output_slave):
            os.close(fd)


if __name__ == "__main__":
    os.environ.pop("DISPLAY", None)
    binary = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory(prefix="0lab-wp514-") as directory:
        exercise(binary, Path(directory))
    print("WP 5.14 MIDI Monitor workflow passed in Default.")
