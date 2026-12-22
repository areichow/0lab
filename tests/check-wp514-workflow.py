#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check MIDI Monitor filters, pause/clear, and playback through the existing SDL/PTY driver."""
from io import BytesIO
import os
from pathlib import Path
import runpy
import sys
import tempfile
import time

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = ROUTING["WORKFLOW"]
FIXTURE = runpy.run_path(str(TESTS / "generate-wp514-fixtures.py"))
PTY = runpy.run_path(str(TESTS / "check-wp512-input.py"))


def exercise(binary, root, light):
    source, source_slave = PTY["raw_pair"]()
    output, output_slave = PTY["raw_pair"]()
    os.set_blocking(output, False)
    try:
        with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
            in_port, out_port = os.ttyname(source_slave), os.ttyname(output_slave)
            trial = WORKFLOW["Trial"](root, binary, keyboard, None, in_port)
            theme = "user" if light else "default"
            trial.config.write_text(
                f"[application]\ntheme={theme}\n[external]\nmidi_in=yes\nsource={in_port}\n" +
                (WORKFLOW["extract_theme_example"]("light") if light else "")
            )
            project = root / "data/0lab/tracks/MONITOR.0tr"
            project.parent.mkdir(parents=True)
            original = FIXTURE["project"](out_port)
            project.write_text(original)

            def shot(label):
                return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

            text = (31, 34, 37) if light else (238, 242, 247)

            def rows(image, x0=55, x1=316):
                # Strip timestamps and alternating row fills for exact comparisons across filters.
                masks = []
                for y in range(88, 154, 11):
                    mask = tuple(px == text for px in image.crop((x0, y, x1, y + 10)).getdata())
                    if any(mask):
                        masks.append(mask)
                return masks

            def send(*messages):
                os.write(source, bytes(messages))
                time.sleep(.12)

            def change(*keys):
                trial.keys(*keys)

            with trial.launch(f"midi-monitor-{theme}"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
                change("ctrl+o", "4", *"monitor", "return")
                trial.wait(lambda: "Tracks Opened MONITOR" in trial.log.read_text(), "open fixture")
                trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "PTY output")
                trial.wait(lambda: "Polyphonic MIDI input opened" in trial.log.read_text(), "PTY input")
                change("u", *(["x"] * 11), "return", "5")
                empty = shot("empty")
                assert empty.getpixel((0, 0)) == ((241, 245, 249) if light else (23, 29, 39))
                assert not rows(empty)

                send(0x92, 60, 96)  # IN EXT CH 3 note and OUT INT CH 4 thru
                send(0xb5, 74, 100, 0xf8)  # CC on CH 6 and channel-less clock
                change("4")
                all_events = shot("all-paused")
                all_rows = rows(all_events)
                assert len(all_rows) == 4 and len(set(all_rows)) == 4
                send(0x82, 60, 0)
                assert rows(shot("frozen")) == all_rows

                change("c")  # IN
                assert rows(shot("in")) == [all_rows[i] for i in (0, 2, 3)]
                change("c")  # OUT
                assert rows(shot("out")) == [all_rows[1]]
                change("c", "x", "c")  # ALL direction, Sequencer endpoint
                assert not rows(shot("sequencer-empty"))
                # Port order is ALL, Sequencer, then full PTY IDs sorted lexically.
                change(*(["c"] * (1 if in_port < out_port else 2)))
                assert rows(shot("usb-input-port")) == [all_rows[i] for i in (0, 2, 3)]
                change(*(["z"] * (2 if in_port < out_port else 3)), "x", "c")  # ALL port, EXT
                assert rows(shot("ext-source")) == [all_rows[i] for i in (0, 2, 3)]
                change("c")  # INT
                assert rows(shot("int-source")) == [all_rows[1]]
                change("c", "x", "c", "c", "c")  # ALL source, CH 3
                assert rows(shot("channel-three")) == [all_rows[0]]
                change("z", "z", "z", "x", "c")  # ALL channel, Notes
                assert rows(shot("notes")) == all_rows[:2]
                change("c")  # CC+Auto
                assert rows(shot("cc-auto")) == [all_rows[2]]
                change("c")  # CC only
                assert rows(shot("cc")) == [all_rows[2]]
                change("c")  # Auto only
                assert not rows(shot("auto-empty"))
                change("c")  # Other
                assert rows(shot("other")) == [all_rows[3]]

                change("5")
                assert not rows(shot("cleared-frozen"))
                change("4")
                assert not rows(shot("cleared-live"))
                change("escape", "space", "return", "z", "4")  # Reopen during playback and freeze Auto
                auto = rows(shot("automation"))
                assert auto
                change("z")  # CC-only while still frozen shows the MIDI CC OUT on a different port.
                cc = rows(shot("midi-cc"))
                assert cc and set(cc).isdisjoint(auto)
                change("z")  # CC+Auto includes both kinds.
                mixed = rows(shot("midi-cc-and-automation"))
                assert set(mixed) == set(cc + auto)
                change("escape")
                end = shot("return-to-setup")
                assert end.crop((4, 20, 316, 61)).tobytes() != all_events.crop((4, 20, 316, 61)).tobytes()
                assert project.read_text() == original
                assert (0xB3, 74, 50) in PTY["Wire"](output).poll()
                change("space", "ctrl+q")
    finally:
        for fd in (source, source_slave, output, output_slave):
            os.close(fd)


if __name__ == "__main__":
    os.environ.pop("DISPLAY", None)
    binary = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory(prefix="0lab-wp514-") as directory:
        for light in (False, True):
            root = Path(directory) / ("light" if light else "dark")
            root.mkdir()
            exercise(binary, root, light)
    print("WP 5.14 MIDI Monitor workflow passed in Default and Legacy Light.")
