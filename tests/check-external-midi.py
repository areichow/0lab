#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise v2 MIDI ENG and ROUTE page 3 with real SDL input and PTY MIDI."""
import argparse
import contextlib
import array
import math
import os
from pathlib import Path
import pty
import runpy
import struct
import tempfile
import time
import tty
import wave

TESTS = Path(__file__).resolve().parent
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))


def old_project(path):
    # A v10 project with distinct receive channels and an existing kit input map.
    tracks = """settings 120 50 1
tracks 3 4
slot 0 1 1 0 0 0
track a melody amy 31 100 0 1 0 0 Bass
part a amy
endkit
controls a amy 0
endcontrols
slot 1 2 0 0 0 0
track b drum 6w6 0 80 0 10 0 0 Drums
"""
    for kit in ("6w6", "8w8", "9w9"):
        tracks += f"part b {kit}\nendkit\ncontrols b {kit} 0\nendcontrols\n"
    tracks += """slot 2 3 0 0 0 0
track c melody midi 0 65 0 4 0 0 External
output - 4 0 0 1 7 10 74
part c midi
endkit
controls c midi 0
endcontrols
sync 0 -
timeline 4 0 0
"""
    for owner, kind in ((1, 0), (2, 1), (3, 2)):
        tracks += f'part {owner} {kind} 0 {owner} {owner} 0 1 0 ""\ncapture 0\n'
        inputs = [0] * 17
        if kind == 1:
            inputs[0] = 66
        tracks += "drum_input " + " ".join(map(str, inputs)) + "\n"
        tracks += ('fx 0 0 "" 0 0 0 0\n' * 4 +
                   ("fx_cc" + " 0" * 16 + "\n") * 4 + "macro 0 0 0\n" * 8)
        tracks += f'pattern {owner} 16 {int(kind == 1)} 0 "A1"\ntiming 0 0\n'
        if kind == 1:
            tracks += "note 0 1 36 115\n"
    tracks += 'sections 2\nsection 16 1 0 "First"\nsection 16 1 1 "Second"\nassign 2 1 2\nend\n'
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("ZEROACID TRACKS 10\n" + tracks)


def screenshot(trial, label):
    folder = trial.home / "Pictures/Screenshots"
    previous = set(folder.glob("*.png"))
    trial.keys("printscreen")
    trial.wait(lambda: len(set(folder.glob("*.png")) - previous) == 1, label)
    shot = (set(folder.glob("*.png")) - previous).pop()
    trial.wait(lambda: shot.read_bytes().endswith(b"IEND\xaeB`\x82"), "complete PNG")
    image = shot.read_bytes()
    assert struct.unpack(">II", image[16:24]) == (320, 170)
    shot.rename(trial.root / f"{label}.png")
    return image


def read_midi(fd):
    captured = bytearray()
    while True:
        try:
            captured.extend(os.read(fd, 4096))
        except BlockingIOError:
            return bytes(captured)


def run(trial, source, destination, output_end, port):
    path = trial.root / "data/zeroacid/tracks/MIDI.ztrack"
    old_project(path)
    pcm = trial.root / "routing.pcm"
    keys = trial.keys

    def send(*data):
        os.write(source, bytes(data))

    def expect(*packet):
        data = bytearray()
        def arrived():
            data.extend(read_midi(destination))
            return bytes(packet) in data
        try:
            trial.wait(arrived, "wire bytes " + bytes(packet).hex())
        except RuntimeError as error:
            raise AssertionError(f"{error}, received {data.hex()}") from error
        return bytes(data)

    def sound(*messages):
        offset = pcm.stat().st_size // 4 * 4
        for message in messages:
            send(*message)
        time.sleep(.32)
        samples = array.array("h", pcm.read_bytes()[offset:])
        assert samples
        return math.sqrt(sum(sample * sample for sample in samples) / len(samples))

    def save():
        count = trial.log.read_text().count("Tracks Saved MIDI")
        keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Tracks Saved MIDI") > count, "save routing")
        return path.read_text()

    def hold(symbol, down, shift=False):
        os.write(trial.keyboard.fd, struct.pack("=IHH", ord(symbol), int(shift), 0 if down else 1))
        time.sleep(.09)

    with trial.launch("routing"):
        keys("ctrl+o", "4", *"midi", "return")
        trial.wait(lambda: "Tracks Opened MIDI" in trial.log.read_text(), "legacy project")
        trial.wait(lambda: "MIDI input opened" in trial.log.read_text(), "PTY source")
        assert sound((0x92, 60, 100)) < 2
        assert sound((0x90, 60, 100)) > 40
        assert sound((0x90, 67, 100), (0x80, 60, 0)) > 40
        send(0x80, 67, 0)
        time.sleep(.35)
        assert sound((0x80, 67, 0)) < 12
        assert sound((0x99, 65, 120)) > 35
        send(0x89, 65, 0)
        assert not read_midi(destination)

        keys("2", "2", "e", "4")
        trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "PTY destination")
        screenshot(trial, "eng")
        keys("5", "m", "x", "z", "m")
        read_midi(destination)
        keys("return")
        expect(0xC4, 0)  # PC 1 on display, wire 0 on send channel 5.
        screenshot(trial, "program-queued")
        keys(*(["k"] * 13))
        read_midi(destination)
        keys("return")
        expect(0xC4, 127)

        keys("x", "6", "k")
        screenshot(trial, "assign-cc")
        keys("return", "k")
        expect(0xB4, 11, 10)
        keys("8")
        screenshot(trial, "hub")
        keys("3", "3")
        screenshot(trial, "midi-rack")
        keys("9", "9", "6")
        read_midi(destination)
        send(0x93, 70, 100, 0xB3, 64, 127, 0x83, 70, 0)
        expect(0x94, 70, 100)
        time.sleep(.12)
        assert bytes((0x84, 70, 0)) not in read_midi(destination)
        keys("6")  # Thru off releases a sustained incoming owner.
        expect(0x84, 70, 0)

        # An unmonitored source still records an external note into the empty pattern.
        hold("0", True)
        time.sleep(.55)
        hold("0", False)
        keys("space")
        time.sleep(.2)
        send(0x93, 71, 97)
        time.sleep(.18)
        send(0x83, 71, 0)
        time.sleep(.1)
        assert bytes((0x94, 71, 97)) not in read_midi(destination)
        trial.wait(lambda: b"\x94\x47\x61" in read_midi(destination), "playback of recorded unmonitored note", timeout=5)
        keys("space")
        saved = save()
        assert " 71 97\n" in saved and f"output {port} 5 0 128 11 7 10 74\n" in saved

        keys("6")
        send(0x93, 72, 100, 0xB3, 64, 127, 0x83, 72, 0)
        expect(0x94, 72, 100)
        keys("5", "5", "m")  # THRU -> SEND -> RECEIVE, then Ch 4 -> 5.
        expect(0x84, 72, 0)
        send(0x94, 73, 100, 0xB4, 64, 127, 0x84, 73, 0)
        expect(0x94, 73, 100)
        keys("5", "5", "m")  # RECEIVE -> THRU -> SEND, then Ch 5 -> 6.
        expect(0x84, 73, 0)
        send(0x94, 74, 87, 0x84, 74, 0)
        expect(0x95, 74, 87)

        keys("1", "e", "8")
        screenshot(trial, "drum-input-map")
        keys("f", "m")  # Empty upper row of a 6W6 stays disabled. Kick: 65 -> 66.
        keys("b", "b", *["n"] * 7)  # 66 -> 64 -> 0, avoiding assigned pitches.
        saved = save()
        assert "drum_input 1 " in saved
        keys("m", "ctrl+z")
        assert "drum_input 2 " not in save()
        keys("c", "m")  # Snare 38 -> 39 would conflict with Clap.
        assert "drum_input 1 0 " in save()
        assert sound((0x99, 0, 120)) > 35
        send(0x89, 0, 0)
        assert not any(byte == 0x90 for byte in read_midi(destination))

        keys("4", "5", "m")  # Drum output port and channel 2.
        keys("tab", "z", "8", *["k"] * 10)  # Kick output 127.
        screenshot(trial, "drum-output-map")
        send(0x99, 0, 96)
        expect(0x91, 127, 96)
        keys("b")  # Original 127 stays owned until release.
        send(0x89, 0, 0)
        expect(0x81, 127, 0)
        hold("a", True, shift=True)
        expect(0x91, 126, 95)
        hold("a", False, shift=True)
        expect(0x81, 126, 0)

        keys("3", "9")
        screenshot(trial, "page-return")
        keys("space", "ctrl+r")
        hit = expect(0x91, 126, 115)
        if bytes((0x81, 126, 0)) not in hit:
            expect(0x81, 126, 0)
        time.sleep(.65)
        keys("ctrl+r", "space")
        trial.wait(trial.recording_ready, "stereo recording")
        with wave.open(str(next(trial.wavs.glob("*.wav"))), "rb") as wav:
            assert (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) == (44100, 2, 2)
            assert wav.getnframes() > 22050

        keys("2", "e", "7", "7", "space")
        clock = expect(0xFA)
        time.sleep(.28)
        assert (clock + read_midi(destination)).count(b"\xf8") >= 8
        keys("space")
        expect(0xFC)
        keys("s", "6", "c", "return")
        expect(0xF2, 16, 0, 0xFB)
        keys("ctrl+escape")
        expect(0xFC)
        saved = save()
        assert saved.startswith("ZEROACID TRACKS 11\n")
        assert f'drum_port "{port}" 2\ndrum_output 127 ' in saved
        assert "note 0 1 36 115\n" in saved
        keys("ctrl+o", "4", *"midi", "return")
        trial.wait(lambda: trial.log.read_text().count("Tracks Opened MIDI") == 2, "reload routing")
        assert save() == saved
        send(0x99, 0, 98)
        expect(0x91, 126, 98)
        send(0x99, 0, 0)
        expect(0x81, 126, 0)
        keys("ctrl+q")

    # On a bidirectional PTY the receiver is also both tracks' destination.
    config = trial.config.read_text()
    trial.config.write_text("\n".join(f"source={port}" if line.startswith("source=") else line
                                     for line in config.splitlines()) + "\n")
    with trial.launch("self-port"):
        keys("ctrl+o", "4", *"midi", "return")
        trial.wait(lambda: "Tracks Opened MIDI" in trial.log.read_text(), "self-port project")
        trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "self-port endpoint")
        time.sleep(.18)
        read_midi(destination)
        os.write(destination, bytes((0x94, 77, 100, 0x99, 0, 99)))
        time.sleep(.22)
        wire = read_midi(destination)
        assert bytes((0x95, 77, 100)) not in wire and bytes((0x91, 126, 99)) not in wire, wire
        # Dropping the master removes both directions while the project is open.
        with open(os.devnull, "rb") as replacement:
            os.dup2(replacement.fileno(), destination)
            os.dup2(replacement.fileno(), output_end)
        time.sleep(.6)
        assert save() == saved
        keys("ctrl+q")

    # Saved names survive a reload with the endpoints absent from the device catalog.
    missing = "MissingMIDI:0"
    path.write_text(path.read_text().replace(port, missing))
    with trial.launch("missing-port"):
        keys("ctrl+o", "4", *"midi", "return")
        trial.wait(lambda: "Tracks Opened MIDI" in trial.log.read_text(), "missing-port project")
        keys("2", "2", "e")
        screenshot(trial, "missing-port")
        keys("x", "return")
        screenshot(trial, "program-output-unavailable")
        assert "Groovebox MIDI output opened" not in trial.log.read_text()
        assert f"output {missing} " in save()
        assert f'drum_port "{missing}"' in path.read_text()
        keys("ctrl+q")

    # Recreate the same PTY after opening the saved project with it absent.
    path.write_text(saved)
    assert not Path(port).exists()
    with trial.launch("reconnect-port"):
        keys("ctrl+o", "4", *"midi", "return")
        trial.wait(lambda: "Tracks Opened MIDI" in trial.log.read_text(), "reconnect project")
        keys("2", "2", "e", "x", "return")
        assert "Groovebox MIDI output opened" not in trial.log.read_text()
        with contextlib.ExitStack() as endpoints:
            # Hold any lower-numbered PTYs until the saved path is reallocated.
            for _ in range(32):
                master, slave = pty.openpty()
                endpoints.callback(os.close, master)
                endpoints.callback(os.close, slave)
                if os.ttyname(slave) == port:
                    break
            else:
                raise AssertionError(f"Could not recreate {port}")
            tty.setraw(slave)
            os.dup2(master, destination)
            os.set_blocking(destination, False)
            trial.wait(lambda: "Groovebox MIDI output opened" in trial.log.read_text(), "reconnected output")
            time.sleep(.2)
            read_midi(destination)
            keys("return")
            expect(0xC5, 127)
            screenshot(trial, "program-reconnected")
            assert save() == saved
            keys("ctrl+q")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-routing-"))
    results.mkdir(parents=True, exist_ok=True)
    for dark in (True, False):
        root = results / ("dark" if dark else "light")
        root.mkdir()
        source, input_end = pty.openpty()
        destination, output_end = pty.openpty()
        try:
            tty.setraw(input_end)
            tty.setraw(output_end)
            os.set_blocking(destination, False)
            port = os.ttyname(output_end)
            with WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c") as keyboard:
                trial = WORKFLOW["Trial"](root, args.binary, keyboard, None, os.ttyname(input_end))
                config = trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}")
                trial.config.write_text(config.replace("[external]\n", f"[external]\ndestination={port}\n"))
                run(trial, source, destination, output_end, port)
        finally:
            for fd in (source, input_end, destination, output_end):
                os.close(fd)
    print("Both palettes passed SDL routing, PTY capture, internal drums, clock/SPP and v10/v11 reload.")
    print(results)


if __name__ == "__main__":
    main()
