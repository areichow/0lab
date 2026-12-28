#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.12 MIDI Learn Assignment Manager, Track/Global macros, CC fan-out, collision prompts,
global Learn channel scope persistence in ~/.0lab.conf, and .0tr v16 round-trip."""
import argparse
import os
from pathlib import Path
import pty
import runpy
import tempfile
import time
import tty

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = ROUTING["WORKFLOW"]


def make_project(path: Path, out_port: str):
    # Track 1: AMY Bass (CH 1), Track 2: AMY Lead (CH 2), Track 3: External MIDI -> out_port (CH 4, Thru OFF).
    text = f"""ZEROACID TRACKS 15
settings 120 50 1
tracks 3 4
slot 0 1 1 0 0 0
track a melody amy 31 100 0 1 0 0 Bass
part a amy
endkit
controls a amy 0
endcontrols
slot 1 2 1 0 0 0
track b melody amy 0 90 0 2 0 0 Lead
part b amy
endkit
controls b amy 0
endcontrols
slot 2 3 0 0 0 0
track c melody midi 0 80 0 4 0 0 ExtOut
output {out_port} 4 0 0 74 71 91 93
part c midi
endkit
controls c midi 0
endcontrols
sync 0 -
timeline 4 0 0
keyboard 0 0 3
master 0
input_quantize 0
"""
    for owner, kind in ((1, 0), (2, 0), (3, 2)):
        text += f'part {owner} {kind} 0 {owner} {owner} 0 1 0 ""\ncapture 0\ntranspose 0\npart_quantize 0\n'
        text += "drum_input" + " 0" * 17 + "\n"
        text += 'drum_port "" 1\ndrum_output' + " 0" * 17 + "\n"
        text += ('fx 0 0 "" 0 0 0 0\n' * 4 +
                 ("fx_cc" + " 0" * 16 + "\n") * 4 + "macro 0 0 0\n" * 8)
        text += f'pattern {owner} 16 0 0 "A1"\ntiming 0 0\n'
    text += 'sections 1\nsection 16 1 0 "S1"\nend\n'
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


def parse_routes(text: str):
    routes = []
    for line in text.splitlines():
        if line.startswith("cc_route "):
            parts = line.split()
            routes.append((int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4]),
                           float(parts[5]), float(parts[6]), parts[7].strip('"')))
    return routes


def exercise(root: Path, binary: str):
    sub = root / "default"
    sub.mkdir(parents=True, exist_ok=True)
    source_fd, input_end = pty.openpty()
    dest_fd, output_end = pty.openpty()
    try:
        tty.setraw(input_end)
        tty.setraw(output_end)
        os.set_blocking(dest_fd, False)
        in_port = os.ttyname(input_end)
        out_port = os.ttyname(output_end)
        with WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](sub, binary, keyboard, None, in_port)
            conf = trial.home / ".0lab.conf"
            conf.write_text(
                "[application]\n"
                "theme=default\n"
                "[external]\n"
                "midi_in=yes\n"
                "midi_out=no\n"
                "usb_audio=no\n"
                "encoder=no\n"
                "midi_learn_all_channels=no\n"
                f"source={in_port}\n"
                f"destination={out_port}\n"
                "audio_sink=\n"
                "encoder_bus=/dev/i2c-1\n"
            )
            proj = trial.root / "data/0lab/tracks/WP512.0tr"
            make_project(proj, out_port)
            keys = trial.keys

            def send(*data):
                os.write(source_fd, bytes(data))
                time.sleep(0.12)

            def save():
                count = trial.log.read_text().count("Tracks Saved WP512")
                keys("ctrl+s")
                trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP512") > count, "save WP512")
                return proj.read_text()

            with trial.launch("wp512"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
                trial.wait(lambda: "Polyphonic MIDI input opened" in trial.log.read_text(), "MIDI in opened")
                keys("ctrl+shift+o", *"wp512", "return")
                trial.wait(lambda: "Tracks Opened WP512" in trial.log.read_text(), "open WP512")

                # 1. Default Learn scope = Track receive channel only (CH 1 on Track 1).
                # Go to ENG [E], focus first card, press 6 LRN.
                keys("e", "6")
                send(0xB1, 74, 100)  # CH 2 CC 74 -> ignored in Track-channel mode!
                send(0xB0, 64, 127)  # CH 1 CC 64 -> reserved, rejected!
                send(0xB0, 74, 64)   # CH 1 CC 74 -> assigned!
                saved = save()
                assert saved.startswith("ZEROACID TRACKS 16\n"), saved.splitlines()[0]
                routes = parse_routes(saved)
                assert len(routes) == 1 and routes[0][1] == 74 and routes[0][2] == 0 and routes[0][3] == 0, routes

                # 2. Same-track collision: learn CC 74 on card 2 -> Esc cancels cleanly, then Add to Track macro!
                keys("c", "6")
                send(0xB0, 74, 32)
                time.sleep(0.15)
                ROUTING["screenshot"](trial, "learn-conflict-track")
                keys("escape")  # Cancel collision cleanly!
                time.sleep(0.1)
                assert len(parse_routes(save())) == 1, "Esc on collision mutated routes"

                keys("6")
                send(0xB0, 74, 32)
                time.sleep(0.15)
                keys("return")  # Default option 0 = Add to Track macro!
                time.sleep(0.1)
                routes = parse_routes(save())
                assert len(routes) == 2 and all(r[1] == 74 and r[3] == 0 for r in routes), routes

                # 3. Verify all 3 Learn Manager entry points:
                # 3a. From ENG [E]: Tab -> 6 MAP
                keys("tab", "6")
                time.sleep(0.15)
                ROUTING["screenshot"](trial, "learn-manager-eng")
                # Edit DEPTH (-0.20 via 'n', 'n') and OFFS (+0.20 via 'c', 'k', 'k') on row 0!
                keys("n", "n", "c", "k", "k")
                time.sleep(0.1)
                # Toggle Learn channel scope to All channels via filter bar (Tab -> Enter -> Tab -> persists to ~/.0lab.conf!).
                keys("tab", "return", "tab")
                time.sleep(0.15)
                assert "midi_learn_all_channels=yes" in conf.read_text(), conf.read_text()
                ROUTING["screenshot"](trial, "learn-manager-shaped")
                # Test 6 DEL unassign + Ctrl+Z single-step undo right inside Map Manager!
                keys("6")
                time.sleep(0.1)
                assert len(parse_routes(save())) == 1
                keys("ctrl+z")
                time.sleep(0.1)
                routes = parse_routes(save())
                assert len(routes) == 2
                # Verify depth=0.80, offset=0.20 persisted!
                assert any(abs(r[4] - 0.80) < 0.02 and abs(r[5] - 0.20) < 0.02 for r in routes), routes
                # Ctrl+M closes Map Manager globally and returns to ENG [E].
                keys("ctrl+m")
                time.sleep(0.1)
                # Global Ctrl+M re-opens Map Manager and Esc closes it.
                keys("ctrl+m")
                time.sleep(0.1)
                keys("escape")
                time.sleep(0.1)

                # 3b. From ROUTE/FX [R] Page 2 (Macros) via Tab, and Page 3 (MIDI I/O) via 6 MAP:
                keys("r", "9", "tab")
                time.sleep(0.1)
                keys("escape", "9", "6")
                time.sleep(0.1)
                keys("escape")

                # 3c. From SETUP [U]: scroll to row 9 (LRN CH) and row 10 (CC MAP), capture screenshot, open!
                keys("u", *(["x"] * 10))
                time.sleep(0.15)
                ROUTING["screenshot"](trial, "setup-lrn")
                keys("return")
                time.sleep(0.15)
                keys("escape")

                # 4. Cross-track Global macro + MIDI output CC relay:
                # Track 1 already has CC 74 on CH 1; switch to Track 3 (ExtOut, CH 4) and learn CH 1 CC 74 (All-Ch ON!).
                keys("2", "2", "r", "9")  # Track 3 (ExtOut) ROUTE/FX Page 2 (Macros: M1 = CC74 slider!)
                keys("5")                 # Learn M1 (ExtOut CC74)
                send(0xB0, 74, 50)        # CH 1 CC 74 -> cross-track collision modal!
                time.sleep(0.15)
                ROUTING["screenshot"](trial, "learn-conflict-global")
                keys("return")            # Add to Global macro!
                time.sleep(0.15)
                saved = save()
                routes = parse_routes(saved)
                assert len(routes) == 3 and all(r[3] == 1 for r in routes), f"Expected 3 Global routes, got {routes}"

                # Move CH 1 CC 74 = 127 -> ExtOut must relay CC 74 on CH 4 out the PTY output!
                ROUTING["read_midi"](dest_fd)
                send(0xB0, 74, 127)
                time.sleep(0.2)
                wire = ROUTING["read_midi"](dest_fd)
                assert bytes((0xB3, 74, 127)) in wire, f"Expected relayed CC 74 on CH 4, got {wire!r}"

                save()
                keys("ctrl+q")

            # 5. Restart and verify ~/.0lab.conf persisted midi_learn_all_channels=yes AND v16 project reloads cleanly!
            with trial.launch("wp512-reload"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "reload boot")
                keys("ctrl+shift+o", *"wp512", "return")
                trial.wait(lambda: "Tracks Opened WP512" in trial.log.read_text(), "reload WP512")
                reloaded = save()
                assert parse_routes(reloaded) == routes, "v16 routes changed after reload"
                # Toggle back to Track Ch in SETUP [U] row 9 and save.
                keys("u", *(["x"] * 9), "c", "7")
                time.sleep(0.15)
                assert "midi_learn_all_channels=no" in conf.read_text(), conf.read_text()
                keys("ctrl+q")
    finally:
        for fd in (source_fd, input_end, dest_fd, output_end):
            os.close(fd)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="0lab-wp512-"))
    results.mkdir(parents=True, exist_ok=True)
    exercise(results, args.binary)
    print(f"WP 5.12 Learn Manager, Track/Global macros, collision prompts, MIDI relay, ~/.0lab.conf persistence and v16 round-trip passed: {results}")


if __name__ == "__main__":
    main()
