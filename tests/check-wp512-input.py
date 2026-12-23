#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.12 dedicated controller input ownership with the real input worker and raw PTYs.

A primary PTY feeds an External MIDI Thru track while dedicated controller PTYs, bound by saved
v16 cc_routes, drive CC destinations. The test covers descriptor ownership across insertion,
reallocation, and removal; idle and playback stability; reliable CC delivery; source-independent
parsers (split messages, running status); primary sustain and note release; CC-only dedicated
input; blank and legacy v15 project loading; and actual disconnect/reconnect isolation."""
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
RELAY_CC = 74  # External MIDI send_cc[0]; driven by CC 20 on channel 10.
RELAY_CC_2 = 71  # External MIDI send_cc[1]; driven by CC 21 on channel 11.
RELAY_CC_3 = 91  # External MIDI send_cc[2]; driven by CC 22 on channel 12.
CONTROL_CC, CONTROL_CH = 20, 10


def make_project(path: Path, out_port: str, routes, version: int = 16):
    # Track 1: AMY (CH 1) with a looping pattern. Track 2: External MIDI Thru, receive CH 3 -> output CH 4.
    text = f"ZEROACID TRACKS {version}\nsettings 120 50 1\ntracks 2 3\n"
    text += "slot 0 1 1 0 0 0\ntrack a melody amy 31 100 0 1 0 0 Bass\npart a amy\nendkit\ncontrols a amy 0\nendcontrols\n"
    text += "slot 1 2 0 0 0 0\ntrack b melody midi 0 80 0 3 0 0 ExtThru\n"
    text += f"output {out_port} 4 1 0 {RELAY_CC} {RELAY_CC_2} {RELAY_CC_3} 93\n"
    text += "part b midi\nendkit\ncontrols b midi 0\nendcontrols\n"
    text += "sync 0 -\ntimeline 4 0 0\nkeyboard 0 0 3\nmaster 0\ninput_quantize 0\n"
    for owner, kind in ((1, 0), (2, 2)):
        text += f'part {owner} {kind} 0 {owner} {owner} 0 1 0 ""\ncapture 0\ntranspose 0\npart_quantize 0\n'
        text += "drum_input" + " 0" * 17 + "\n" + 'drum_port "" 1\ndrum_output' + " 0" * 17 + "\n"
        text += 'fx 0 0 "" 0 0 0 0\n' * 4
        if version < 16:
            text += ("fx_cc" + " 0" * 16 + "\n") * 4
        text += "macro 0 0 0\n" * 8
        if version >= 16:
            if kind == 2 and routes:
                text += f"cc_routes {len(routes)}\n"
                for address, cc, ch, source in routes:
                    text += f'cc_route {address} {cc} {ch} 0 1 0 "{source}"\n'
            else:
                text += "cc_routes 0\n"
        text += f'pattern {owner} 16 {4 if owner == 1 else 0} 0 "A1"\ntiming 0 0\n'
        if owner == 1:
            text += "".join(f"note {tick} 120 {pitch} 100\n" for tick, pitch in ((0, 36), (480, 36), (960, 43), (1440, 48)))
    text += 'sections 1\nsection 16 1 0 "S1"\nend\n'
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)


class Wire:
    """Accumulates the External MIDI output PTY and splits it into complete channel messages."""

    def __init__(self, fd):
        self.fd, self.raw, self.messages = fd, bytearray(), []

    def poll(self):
        while True:
            try:
                chunk = os.read(self.fd, 4096)
            except (BlockingIOError, OSError):
                break
            if not chunk:
                break
            self.raw.extend(chunk)
        data, index = bytes(self.raw), 0
        self.messages = []
        while index < len(data):
            status = data[index]
            if status < 0x80 or status >= 0xf0:
                index += 1
                continue
            size = 2 if status & 0xf0 in (0xc0, 0xd0) else 3
            if index + size > len(data):
                break
            self.messages.append(tuple(data[index:index + size]))
            index += size
        return self.messages

    def count(self, *message):
        self.poll()
        return self.messages.count(tuple(message))

    def mark(self):
        self.poll()
        return len(self.messages)

    def since(self, mark):
        self.poll()
        return self.messages[mark:]


def raw_pair():
    master, slave = pty.openpty()
    tty.setraw(slave)
    return master, slave


def exercise(root: Path, binary: str):
    sub = root / "default"
    sub.mkdir(parents=True, exist_ok=True)
    primary, primary_slave = raw_pair()
    controller, controller_slave = raw_pair()
    controller2, controller2_slave = raw_pair()
    controller3, controller3_slave = raw_pair()
    dest_fd, output_end = raw_pair()
    spare = []
    try:
        os.set_blocking(dest_fd, False)
        primary_port = os.ttyname(primary_slave)
        controller_port = os.ttyname(controller_slave)
        controller2_port = os.ttyname(controller2_slave)
        controller3_port = os.ttyname(controller3_slave)
        out_port = os.ttyname(output_end)
        wire = Wire(dest_fd)
        with WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c") as keyboard:
            trial = WORKFLOW["Trial"](sub, binary, keyboard, None, primary_port)
            trial.config.write_text(
                "[application]\ntheme=default\n[external]\nmidi_in=yes\nmidi_out=no\nusb_audio=no\nencoder=no\n"
                "midi_learn_all_channels=no\n"
                f"source={primary_port}\ndestination={out_port}\naudio_sink=\nencoder_bus=/dev/i2c-1\n")
            tracks_dir = trial.root / "data/0lab/tracks"
            make_project(tracks_dir / "WP512IN.0tr", out_port, [(0, CONTROL_CC, CONTROL_CH, controller_port)], 16)
            make_project(tracks_dir / "WP512MU.0tr", out_port, [
                (0, CONTROL_CC, CONTROL_CH, controller_port),
                (1, 21, 11, controller2_port),
                (2, 22, 12, controller3_port),
            ], 16)
            make_project(tracks_dir / "WP512LG.0tr", out_port, [], 15)
            ctl = {"fd": controller}

            def send(fd, *data, wait=0.06):
                os.write(fd, bytes(data))
                time.sleep(wait)

            def log():
                return trial.log.read_text()

            def expect(message, what, since=0, timeout=4):
                def arrived():
                    wire.poll()
                    return tuple(message) in wire.messages[since:]
                try:
                    trial.wait(arrived, what, timeout=timeout)
                except RuntimeError as error:
                    raise AssertionError(f"{error}: wire {wire.messages[since:]}") from error

            def open_project(name):
                count = log().count(f"Tracks Opened {name}")
                trial.keys("ctrl+shift+o", *name.lower(), "return")
                trial.wait(lambda: log().count(f"Tracks Opened {name}") > count, f"open {name}")

            opened = f"Polyphonic CC controller input opened: {controller_port}"
            opened2 = f"Polyphonic CC controller input opened: {controller2_port}"
            opened3 = f"Polyphonic CC controller input opened: {controller3_port}"
            with trial.launch("wp512-input"):
                trial.wait(lambda: "0lab boot: SEQ [Q]" in log(), "SEQ boot")
                trial.wait(lambda: "Polyphonic MIDI input opened" in log(), "primary input opened")
                open_project("WP512IN")
                trial.wait(lambda: opened in log(), "dedicated input opened")

                # 1. Descriptor ownership: an idle project holds both ports open without churn.
                time.sleep(3.5)
                assert log().count(opened) == 1, f"dedicated port reopened {log().count(opened)} times while idle"

                # 2. Reliable CC delivery during sustained playback.
                trial.keys("space")
                time.sleep(0.4)
                mark = wire.mark()
                values = [(index * 3 + 1) % 128 for index in range(40)]
                for value in values:
                    send(ctl["fd"], 0xb0 | (CONTROL_CH - 1), CONTROL_CC, value, wait=0.05)
                time.sleep(0.4)
                delivered = [m[2] for m in wire.since(mark) if m[:2] == (0xb3, RELAY_CC)]
                assert delivered == values, f"CC loss during playback: sent {values}, got {delivered}"
                assert log().count(opened) == 1, "dedicated port reopened during playback"
                trial.keys("space")

                # 3. Secondary CC leaves primary notes and sustain intact; release happens at the primary.
                send(primary, 0x92, 0x3c, 0x64)
                expect((0x93, 0x3c, 0x64), "primary note-on thru")
                mark = wire.mark()
                send(ctl["fd"], 0xb9, CONTROL_CC, 0x40)
                expect((0xb3, RELAY_CC, 0x40), "secondary CC relay", mark)
                time.sleep(0.3)
                assert wire.count(0x83, 0x3c, 0x00) == 0, "secondary CC released the primary note"
                send(primary, 0xb2, 0x40, 0x7f, 0x82, 0x3c, 0x00)  # sustain holds note 0x3c
                time.sleep(0.2)
                assert wire.count(0x83, 0x3c, 0x00) == 0, "primary sustain did not hold note"
                mark = wire.mark()
                send(ctl["fd"], 0xb9, CONTROL_CC, 0x48, 0xb2, 0x40, 0x00, 0xb2, 123, 0)
                expect((0xb3, RELAY_CC, 0x48), "secondary CC while sustained", mark)
                time.sleep(0.2)
                assert wire.count(0x83, 0x3c, 0x00) == 0, "secondary traffic dropped primary sustain"
                send(primary, 0xb2, 0x40, 0x00)
                expect((0x83, 0x3c, 0x00), "primary sustain release")

                # 4. Split messages and running status across both sources.
                mark = wire.mark()
                send(primary, 0x92, 0x3e)
                send(ctl["fd"], 0xb9, CONTROL_CC)
                send(primary, 0x64)
                send(ctl["fd"], 0x10)
                expect((0x93, 0x3e, 0x64), "split primary note-on", mark)
                expect((0xb3, RELAY_CC, 0x10), "split controller CC", mark)
                mark = wire.mark()
                send(primary, 0x92, 0x40, 0x64)
                send(ctl["fd"], 0xb9, CONTROL_CC, 0x7f)
                send(primary, 0x41, 0x64)                      # primary running status
                send(ctl["fd"], CONTROL_CC, 0x22)              # controller running status
                expect((0x93, 0x40, 0x64), "running-status note 1", mark)
                expect((0x93, 0x41, 0x64), "running-status note 2", mark)
                expect((0xb3, RELAY_CC, 0x7f), "controller CC after note", mark)
                expect((0xb3, RELAY_CC, 0x22), "controller running-status CC", mark)
                time.sleep(0.2)
                assert wire.count(0x83, 0x3e, 0x00) == 0
                send(primary, 0x82, 0x3e, 0x00, 0x40, 0x00, 0x41, 0x00)
                for note in (0x3e, 0x40, 0x41):
                    expect((0x83, note, 0x00), f"release {note:#x}")

                # 5. Dedicated input is CC-only for musical routing, including CC64 and CC123.
                mark = wire.mark()
                send(ctl["fd"], 0x92, 0x30, 0x64, 0x82, 0x30, 0x00, 0xb2, 0x40, 0x7f, 0xb2, 123, 0)
                time.sleep(0.3)
                assert not [m for m in wire.since(mark) if m[0] in (0x93, 0x83)], wire.since(mark)

                # 6. Disconnect isolation and reconnect: the controller leaving never releases primary notes.
                send(primary, 0x92, 0x45, 0x64)
                expect((0x93, 0x45, 0x64), "held note before disconnect")
                send(ctl["fd"], 0xb9, CONTROL_CC)             # partial controller message
                os.close(controller)
                os.close(controller_slave)
                time.sleep(1.5)
                assert wire.count(0x83, 0x45, 0x00) == 0, "controller disconnect released a primary note"
                # Re-attach the same node, as a replugged USB controller would be.
                for _ in range(64):
                    master, slave = raw_pair()
                    if os.ttyname(slave) == controller_port:
                        ctl["fd"] = master
                        controller, controller_slave = master, slave
                        break
                    spare.append((master, slave))
                else:
                    raise AssertionError(f"could not recreate {controller_port}")
                for item in spare:
                    for fd in item:
                        os.close(fd)
                spare.clear()
                trial.wait(lambda: log().count(opened) == 2, "controller reopened", timeout=5)
                mark = wire.mark()
                send(ctl["fd"], 0x7f)                          # stale data byte must not complete a CC
                send(ctl["fd"], 0xb9, CONTROL_CC, 0x55)
                expect((0xb3, RELAY_CC, 0x55), "CC after reconnect", mark)
                assert (0xb3, RELAY_CC, 0x7f) not in wire.since(mark)
                send(primary, 0x82, 0x45, 0x00)
                expect((0x83, 0x45, 0x00), "primary release after controller reconnect")
                assert log().count(opened) == 2, "dedicated port churn after reconnect"

                # 7. Insertion, vector reallocation (1 -> 3 dedicated ports), and removal (3 -> 1).
                trial.keys("ctrl+s")
                trial.wait(lambda: "Tracks Saved WP512IN" in log(), "save before multi-port open")
                open_project("WP512MU")
                trial.wait(lambda: opened2 in log() and opened3 in log(), "extra controllers opened")
                mark = wire.mark()
                send(ctl["fd"], 0xb9, CONTROL_CC, 0x33)
                send(controller2, 0xba, 21, 0x44)
                send(controller3, 0xbb, 22, 0x55)
                expect((0xb3, RELAY_CC, 0x33), "ctl1 after reallocation", mark)
                expect((0xb3, RELAY_CC_2, 0x44), "ctl2 after reallocation", mark)
                expect((0xb3, RELAY_CC_3, 0x55), "ctl3 after reallocation", mark)
                assert log().count(opened) == 2 and log().count(opened2) == 1 and log().count(opened3) == 1
                # Switch back to single-controller project: ctl2 and ctl3 are removed while ctl1 stays open.
                trial.keys("ctrl+s")
                trial.wait(lambda: "Tracks Saved WP512MU" in log(), "save multi-port project")
                open_project("WP512IN")
                mark = wire.mark()
                send(ctl["fd"], 0xb9, CONTROL_CC, 0x66)
                expect((0xb3, RELAY_CC, 0x66), "ctl1 after removal of ctl2/ctl3", mark)
                assert log().count(opened) == 2, "ctl1 reopened after removing peer ports"

                # 8. Legacy v15 project and blank project loading close dedicated inputs cleanly.
                trial.keys("ctrl+s")
                trial.wait(lambda: log().count("Tracks Saved WP512IN") == 2, "save WP512IN")
                open_project("WP512LG")
                mark = wire.mark()
                send(primary, 0x92, 0x48, 0x64, 0x82, 0x48, 0x00)
                expect((0x93, 0x48, 0x64), "primary note on legacy v15", mark)
                expect((0x83, 0x48, 0x00), "primary release on legacy v15", mark)
                ready_count = log().count("Tracks Track project ready")
                trial.keys("ctrl+n")
                trial.wait(lambda: log().count("Tracks Track project ready") > ready_count, "blank project")
                time.sleep(0.3)
                assert log().count(opened) == 2, "dedicated port churn after legacy/blank load"
                trial.keys("ctrl+q")
    finally:
        for fd in (primary, primary_slave, controller, controller_slave,
                   controller2, controller2_slave, controller3, controller3_slave, dest_fd, output_end):
            try:
                os.close(fd)
            except OSError:
                pass
        for item in spare:
            for fd in item:
                try:
                    os.close(fd)
                except OSError:
                    pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="0lab-wp512-input-"))
    results.mkdir(parents=True, exist_ok=True)
    exercise(results, args.binary)
    print(f"WP 5.12 dedicated input descriptor stability, CC delivery, interleaved parser/note ownership, "
          f"multi-port reallocation/removal, legacy/blank loading and disconnect isolation passed: {results}")


if __name__ == "__main__":
    main()
