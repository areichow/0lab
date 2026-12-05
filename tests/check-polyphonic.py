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
            if modifiers == ["alt"]:
                os.write(self.fd, struct.pack("=IHH", 0x400000e2, mod, 0))
            for state in ((0, 2, 1) if modifiers == ["alt"] else (0, 1)):
                os.write(self.fd, struct.pack("=IHH", sym, mod, state))
            if modifiers == ["alt"]:
                os.write(self.fd, struct.pack("=IHH", 0x400000e2, 0, 1))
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
                if value == 1 and combo.lower().startswith("alt+"):
                    events.append(EVENT.pack(0, 0, 1, codes[-1], 2))
                events.append(EVENT.pack(0, 0, 0, 0, 0))
            os.write(self.fd, b"".join(events))
            time.sleep(.035)


class Trial:
    def __init__(self, root, binary, keyboard, user, midi_path, physical_midi=False):
        self.root, self.binary, self.keyboard, self.user = root, binary, keyboard, user
        self.physical_midi = physical_midi
        self.home = root / "home"
        self.home.mkdir(exist_ok=True)
        conf = self.home / ".zeroacid.conf"
        conf.write_text(f"""[application]
dark_mode=1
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
        if label == "reopen":
            values = self.config.read_text().replace("dark_mode=1", "dark_mode=0").splitlines()
            if self.physical_midi:
                values = ["source=" if row.startswith("source=") else row for row in values]
            self.config.write_text("\n".join(values) + "\nglobal.previous_subpage=Alt+Z\n")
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
            peak = max(map(abs, pcm))
            assert peak < 32767, "WAV contains clipped samples"
            print(f"WAV {len(pcm)} frames, peak {peak}", flush=True)


def inspect(project):
    text = project.read_text()
    assert text.startswith("ZEROACID POLYPHONIC 2\nsong 125 60 2 1 ")
    a, b, drums, kits = text.split("\nend\n")
    assert "track a melody amy 31 100 0 1 0 0 Bass" in a
    assert "track b melody amy 135 75 0 2 55 0 Chords" in b
    assert "track c drum 6w6 0 80 0 10 65 0 Drums" in drums
    def notes(track):
        return [list(map(int, line.split()[1:])) for line in track.splitlines()
                if line.startswith("note ")]
    assert {n[-1] for n in notes(a)} == {38, 81, 101}
    assert {n[-2] for n in notes(b)} == {60, 64, 67}
    assert len(notes(b)) == 6
    drum_notes = notes(drums)
    assert {(n[-2], n[-1]) for n in drum_notes} >= {(36, 73), (38, 41), (46, 113), (42, 100)}
    assert sum(n[-2] == 42 for n in drum_notes) >= 2
    assert "base bd_tune 36 41" in kits
    assert "auto bd_decay 36 16 34" in kits, kits
    assert "auto bd_decay 36 17 19" in kits, kits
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
        trial.keys("space", "Ctrl+e", "6", "5")
        midi(0x99, 36, 73, 0x89, 36, 0)
        time.sleep(.18)
        midi(0x99, 38, 41, 0x89, 38, 0)
        time.sleep(.18)
        midi(0x99, 46, 113, 0x89, 46, 0)
        time.sleep(.2)
        trial.keys("space", "Ctrl+e", "Right", "c", "8", "b", "backspace", "Alt+g", "Alt+g")
        trial.keys("h", "s", "j", "s", "a", "Escape", "8", "Escape")
        trial.card(3)
        trial.keys("8")  # Timing retains the selected track-swing field.
        trial.card(2)
        trial.keys("f", "8")  # Kit -> Kick tune.
        trial.card(1)
        trial.keys("g", "h", *("8" for _ in range(10)), "d", "h", "backspace", "h", *("7" for _ in range(5)))
        trial.keys("Ctrl+e", "space", "Ctrl+r")
        for engine in range(3):
            for i in range(32):
                midi(0x91, 72+i%4, 60+i%65, 0x99, (36, 38, 42, 46)[i%4], 70+i)
                if i % 15 == 0:
                    trial.keys("Ctrl+e", "6", "a", "g", "Right")
                time.sleep(.033)
                midi(0x81, 72+i%4, 0, 0x89, (36, 38, 42, 46)[i%4], 0)
                time.sleep(.025)
            trial.keys("Ctrl+e")
            trial.card(2)
            if engine == 0:
                trial.keys("f")
            trial.keys("8")
            trial.keys("Ctrl+e")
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
        if trial.physical_midi:
            trial.wait(lambda: "Polyphonic MIDI input opened: CH345:0" in trial.log.read_text(),
                       "physical MIDI adapter")
        # One previous card from Edit is Files.
        wrong = trial.project.with_name("OLD.zpoly")
        wrong.write_text("AMYLAB 1\n")
        trial.keys("Alt+z", "3", *"old", "Return", "Escape", "3", *"roundtrip", "Return")
        trial.wait(lambda: "Loaded ROUNDTRIP" in trial.log.read_text(), "reopened project")
        trial.keys("Ctrl+e", "6", "space")
        time.sleep(5)
        trial.keys("space", "Ctrl+s", "Ctrl+q")
    assert trial.project.read_text() == original


def run_dense(trial, master):
    for index, engine in enumerate(("6w6", "8w8", "9w9")):
        existing = set(trial.wavs.glob("*.wav"))
        with trial.launch("dense-" + engine):
            trial.enter()
            trial.keys("Alt+l", "4", "Ctrl+e", "6")
            trial.card(2)
            trial.keys(*(["8"] * index))
            trial.card(4)  # Mix -> Auto.
            trial.keys("f", "g", "h", "8", "8", "8", "d", "h", "7", "7", "7")
            trial.keys("Ctrl+e", "space", "Ctrl+r")
            for i in range(100):
                notes = (48+i%4, 60+i%4, (36, 38, 42, 46)[i%4])
                status = (0x90, 0x91, 0x99)
                for channel, note in zip(status, notes):
                    os.write(master, bytes((channel, note, 90+i%35)))
                if i % 25 == 0:
                    trial.keys("Right", "g", "a", "8", "7")
                time.sleep(.038)
                for channel, note in zip(status, notes):
                    os.write(master, bytes((channel-0x10, note, 0)))
                time.sleep(.028)
            trial.keys("Ctrl+r", "space")
            trial.wait(lambda: set(trial.wavs.glob("*.wav")) - existing, "dense master recording")
            trial.keys("Ctrl+q", "Ctrl+q")
        (new_recording,) = set(trial.wavs.glob("*.wav")) - existing
        trial.capture(new_recording)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=lambda value: str(Path(value).resolve()))
    parser.add_argument("--zero", action="store_true")
    parser.add_argument("--dense", action="store_true", help="Profile a bounded groove for each kit")
    parser.add_argument("--physical-midi", action="store_true",
                        help="Require the CH345 adapter after reopening on the Zero")
    options = parser.parse_args()
    if options.physical_midi and not options.zero:
        parser.error("--physical-midi requires --zero")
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
                trial = Trial(root, options.binary, keyboard, user, os.ttyname(slave), options.physical_midi)
                (run_dense if options.dense else run)(trial, master)
    finally:
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    main()
