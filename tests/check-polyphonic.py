#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the normal ZeroAcid process through SDL or the installed Zero using uinput."""
import argparse
import array
import contextlib
import fcntl
import os
from pathlib import Path
import pty
import pwd
import resource
import shlex
import struct
import subprocess
import tempfile
import time
import tty
import wave

KEY = {
    **dict(zip("1234567890", range(2, 12))),
    **dict(zip("qwertyuiop", range(16, 26))),
    **dict(zip("asdfghjkl", range(30, 39))),
    **dict(zip("zxcvbnm", range(44, 51))),
    "escape": 1, "backspace": 14, "return": 28, "ctrl": 29, "space": 57, "alt": 56,
    "shift": 42, "right": 106,
}
EVENT = struct.Struct("@llHHi")


class DesktopKeyboard:
    def __init__(self, root, source):
        self.path = root / "sdl-input"
        self.library = root / "sdl-input.so"
        self.source = source

    def __enter__(self):
        flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "sdl2"], text=True))
        subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC", *flags,
                        str(self.source), "-ldl", "-o", str(self.library)], check=True)
        os.mkfifo(self.path, 0o600)
        self.fd = os.open(self.path, os.O_RDWR)
        return self

    def __exit__(self, *_):
        os.close(self.fd)

    def keys(self, *keys):
        special = {"right": 0x4000004f, "escape": 27, "backspace": 8, "return": 13, "space": 32}
        for combo in keys:
            *modifiers, key = combo.lower().split("+")
            mod = sum({"ctrl": 0x0040, "alt": 0x0100, "shift": 1}[item] for item in modifiers)
            sym = ord(key) if len(key) == 1 else special[key]
            for released in (0, 1):
                os.write(self.fd, struct.pack("=IHH", sym, mod, released))
            time.sleep(.022)


class DeviceKeyboard:
    def __enter__(self):
        self.fd = os.open("/dev/uinput", os.O_WRONLY | os.O_NONBLOCK)
        fcntl.ioctl(self.fd, 0x40045564, 1)
        for code in sorted(set(KEY.values())):
            fcntl.ioctl(self.fd, 0x40045565, code)
        packet = struct.pack("=80sHHHHi", b"ZeroAcid workflow keyboard", 3, 1, 1, 1, 0)
        os.write(self.fd, packet + bytes(64*16))
        fcntl.ioctl(self.fd, 0x5501)
        time.sleep(.4)
        return self

    def __exit__(self, *_):
        fcntl.ioctl(self.fd, 0x5502)
        os.close(self.fd)

    def keys(self, *keys):
        for combo in keys:
            codes = [KEY[key] for key in combo.lower().split("+")]
            events = []
            for value, order in ((1, codes), (0, reversed(codes))):
                events.extend(EVENT.pack(0, 0, 1, code, value) for code in order)
                events.append(EVENT.pack(0, 0, 0, 0, 0))
            os.write(self.fd, b"".join(events))
            time.sleep(.035)


class Trial:
    def __init__(self, root, binary, keyboard, user, midi_path):
        self.root, self.binary, self.keyboard, self.user = root, binary, keyboard, user
        self.home = root / "home"
        self.home.mkdir(exist_ok=True)
        conf = self.home / ".zeroacid.conf"
        conf.write_text(f"""[application]
dark_mode=yes
[external]
midi_in=no
source={midi_path}
[hotkeys]
poly_edit.step_right=Right
""")
        if user:
            os.chown(root, user.pw_uid, user.pw_gid)
            os.chown(self.home, user.pw_uid, user.pw_gid)
            os.chown(conf, user.pw_uid, user.pw_gid)
        self.config = conf
        self.project = root / "data/zeroacid/polyphonic/ROUNDTRIP.zpoly"
        self.wavs = root / "data/zeroacid/recordings"

    @contextlib.contextmanager
    def launch(self, label):
        if self.user and label == "reopen":
            values = self.config.read_text().splitlines()
            self.config.write_text("\n".join("source=" if row.startswith("source=") else row for row in values) + "\n")
        log = self.root / (label + ".log")
        env = dict(os.environ, HOME=str(self.home), XDG_CONFIG_HOME=str(self.home / ".config"),
                   XDG_DATA_HOME=str(self.root / "data"))
        options = {}
        if self.user:
            uid = self.user.pw_uid
            runtime = f"/run/user/{uid}"
            env.update(XDG_RUNTIME_DIR=runtime, PULSE_SERVER=f"unix:{runtime}/pulse/native")
            options = dict(user=uid, group=self.user.pw_gid,
                           extra_groups=os.getgrouplist(self.user.pw_name, self.user.pw_gid))
        else:
            env.update(SDL_VIDEODRIVER="x11" if os.getenv("DISPLAY") else "dummy",
                       SDL_RENDER_DRIVER="software", SDL_AUDIODRIVER="disk",
                       SDL_DISKAUDIOFILE=str(self.root / (label + ".pcm")),
                       LD_PRELOAD=str(self.keyboard.library),
                       ZEROACID_TEST_SDL_PIPE=str(self.keyboard.path))
        before = resource.getrusage(resource.RUSAGE_CHILDREN)
        start = time.monotonic()
        with log.open("w") as stream, subprocess.Popen(["stdbuf", "-oL", "-eL", self.binary], env=env, stdout=stream, stderr=stream, **options) as app:
            self.app = app
            self.log = log
            try:
                self.wait(lambda: "LVGL app started" in log.read_text(), "app startup")
                time.sleep(.4)
                yield
                app.wait(timeout=12)
                assert app.returncode == 0
            finally:
                if app.poll() is None:
                    app.terminate()
                    app.wait(timeout=8)
                print(f"--- {label} ---\n{log.read_text()}", flush=True)
                now = resource.getrusage(resource.RUSAGE_CHILDREN)
                print(f"wall={time.monotonic()-start:.3f}s CPU={now.ru_utime-before.ru_utime+now.ru_stime-before.ru_stime:.3f}s peak_child_rss={now.ru_maxrss}KiB", flush=True)

    def wait(self, predicate, what):
        deadline = time.monotonic() + 7
        while not predicate():
            if time.monotonic() > deadline or self.app.poll() is not None:
                raise RuntimeError(f"Waiting for {what}")
            time.sleep(.05)

    def keys(self, *keys):
        self.keyboard.keys(*keys)
        time.sleep(.06)

    def card(self, count):
        self.keys(*(["Alt+m"] * count))

    def enter(self):
        self.keys("Ctrl+j")
        self.wait(lambda: "Project mode: Polyphonic" in self.log.read_text(),
                  "enter Polyphonic")
        self.wait(lambda: "SDL " in self.log.read_text() or "ZeroAcid engine:" in self.log.read_text(),
                  "audio open")
        time.sleep(.15)

    def capture(self, path):
        with wave.open(str(path), "rb") as wav:
            assert wav.getframerate() == 44100 and wav.getnchannels() == 1 and wav.getsampwidth() == 2
            pcm = array.array("h", wav.readframes(wav.getnframes()))
            assert sum(sample != 0 for sample in pcm) > 10000, "WAV has insufficient audio"
            print(f"WAV {len(pcm)} frames, peak {max(map(abs, pcm))}", flush=True)


def inspect(project):
    text = project.read_text()
    assert text.startswith("ZEROACID POLYPHONIC 1\nsong 125 60 2 1 ")
    a, b = text.strip().split("\nend\n")
    assert "track 31 100 0 1 0 Bass" in a
    assert "track 135 75 0 2 55 Chords" in b
    notes = lambda track: [list(map(int, line.split()[1:])) for line in track.splitlines()
                           if line.startswith("note ")]
    assert {n[-1] for n in notes(a)} == {38, 81, 101}
    assert {n[-2] for n in notes(b)} == {60, 64, 67}
    assert len(notes(b)) == 6
    return text


def run(trial, master):
    midi = lambda *data: os.write(master, bytes(data))
    with trial.launch("create"):
        trial.enter()
        trial.keys("3", "z", "Right", "Right", "Right", "Right", "q", "h", "s", "j", "s")
        trial.keys("a", "a", "a", "a", "2", "4", "4", "z", "b", "q", "h", "s", "j")
        trial.card(2)  # Edit -> Live -> Mix.
        trial.keys("7", "7", "f", *("7" for _ in range(5)))
        trial.card(1)
        trial.keys("8", "f", "8", "8", "f", "7")
        trial.keys("Ctrl+e", "1", "5", "space")
        time.sleep(.35)
        midi(0x90, 36)
        time.sleep(.02)
        midi(0xf8, 38)
        time.sleep(.22)
        midi(36, 0, 43, 81)
        time.sleep(.26)
        midi(0xb0, 64, 127, 0x90, 43, 0)
        time.sleep(.23)
        midi(0xb0, 64, 0, 0x90, 39, 101)
        time.sleep(.25)
        midi(39, 0)
        time.sleep(2.65)
        trial.keys("Ctrl+r")
        for i in range(90):
            midi(0x91, 72+i%4, 60+i%65)
            if i % 15 == 0:
                trial.keys("Ctrl+e", "2", "a", "g", "Right")
            time.sleep(.025)
            midi(0x91, 72+i%4, 0)
            time.sleep(.022)
        trial.keys("Ctrl+r", "space", "Ctrl+s", *"roundtrip", "Return")
        trial.wait(trial.project.exists, "named project")
        trial.wait(lambda: list(trial.wavs.glob("*.wav")), "master recording")
        time.sleep(.4)
        if not trial.user:
            disk_pcm = (trial.root / "create.pcm").read_bytes()
        trial.keys("Ctrl+j", "Ctrl+j", "Ctrl+q")
    original = inspect(trial.project)
    recording = next(trial.wavs.glob("*.wav"))
    trial.capture(recording)
    if not trial.user:
        with wave.open(str(recording), "rb") as wav:
            payload = wav.readframes(wav.getnframes())
        samples = array.array("h", disk_pcm[:len(disk_pcm)//2*2])
        assert payload[12800:25600] in disk_pcm or payload[12800:25600] in samples[::2].tobytes()

    with trial.launch("reopen"):
        trial.enter()
        if trial.user:
            trial.wait(lambda: "Polyphonic MIDI input opened: CH345:0" in trial.log.read_text(),
                       "physical MIDI adapter")
        # One previous card from Edit is Files.
        wrong = trial.project.with_name("OLD.zpoly")
        wrong.write_text("AMYLAB 1\n")
        trial.keys("Alt+l", "3", *"old", "Return", "Escape", "3", *"roundtrip", "Return")
        trial.wait(lambda: "Loaded ROUNDTRIP" in trial.log.read_text(), "reopened project")
        trial.keys("Ctrl+e", "space")
        time.sleep(5)
        trial.keys("space", "Ctrl+s", "Ctrl+q")
    assert trial.project.read_text() == original


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=lambda value: str(Path(value).resolve()))
    parser.add_argument("--zero", action="store_true")
    options = parser.parse_args()
    user = pwd.getpwnam("rev") if options.zero else None
    master, slave = pty.openpty()
    tty.setraw(slave)
    if user:
        os.chown(os.ttyname(slave), user.pw_uid, user.pw_gid)
    try:
        with tempfile.TemporaryDirectory(prefix="zeroacid-poly-") as temp:
            root = Path(temp)
            source = Path(__file__).resolve().with_name("polyphonic-sdl-input.c")
            with (DeviceKeyboard() if user else DesktopKeyboard(root, source)) as keyboard:
                run(Trial(root, options.binary, keyboard, user, os.ttyname(slave)), master)
    finally:
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    main()
