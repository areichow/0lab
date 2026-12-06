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
    "shift": 42, "right": 106, "up": 103, "down": 108,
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
        special = {"right": 0x4000004f, "up": 0x40000052, "down": 0x40000051, "escape": 27, "backspace": 8, "return": 13, "space": 32}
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
        packet = struct.pack("=80sHHHHi", b"tca8418 ZeroAcid workflow keyboard", 3, 1, 1, 1, 0)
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

    def wait(self, predicate, what, timeout=7):
        deadline = time.monotonic() + timeout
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
        self.wait(lambda: "Project mode: Groovebox" in self.log.read_text(),
                  "launch into Groovebox")
        self.wait(lambda: "SDL " in self.log.read_text() or "ZeroAcid engine:" in self.log.read_text(),
                  "audio open")
        time.sleep(.15)

    def recording_ready(self):
        for path in self.wavs.glob("*.wav"):
            with path.open("rb") as stream:
                header = stream.read(44)
            if len(header) == 44 and int.from_bytes(header[40:44], "little"):
                return True
        return False

    def asset_project(self, name):
        assets = Path(__file__).resolve().parents[1] / "assets/projects"
        if self.user and not assets.is_dir():
            assets = Path("/usr/share/zeroacid/projects")
        return assets / f"{name}.zpoly"

    def capture(self, path):
        with wave.open(str(path), "rb") as wav:
            assert wav.getframerate() == 44100 and wav.getnchannels() == 2 and wav.getsampwidth() == 2
            pcm = array.array("h", wav.readframes(wav.getnframes()))
            assert sum(sample != 0 for sample in pcm) > 10000, "WAV has insufficient audio"
            peak = max(map(abs, pcm))
            assert peak < 32767, "WAV contains clipped samples"
            print(f"Stereo WAV {len(pcm) // 2} frames, peak {peak}", flush=True)


def inspect(project):
    text = project.read_text()
    assert text.startswith("ZEROACID POLYPHONIC 3\nsong 125 60 1 ")
    a, b, drums = (text.split(f"notes {t}\n")[1].split("end\n")[0] for t in "abc")
    assert "track a melody amy 31 100 0 1 0 0 Bass" in text
    assert "track b melody amy 135 75 0 2 55 0 Chords" in text
    assert "track c drum 6w6 0 80 0 10 65 0 Drums" in text
    def notes(track):
        return [list(map(int, line.split()[1:])) for line in track.splitlines()
                if line.startswith("note ")]
    assert {n[-1] for n in notes(a)} == {38, 81, 101}
    assert {n[-2] for n in notes(b)} == {60, 64, 67}
    assert len(notes(b)) == 6
    drum_notes = notes(drums)
    assert {(n[-2], n[-1]) for n in drum_notes} >= {(36, 73), (38, 41), (46, 113), (42, 100)}
    assert sum(n[-2] == 42 for n in drum_notes) >= 2
    assert "base bd_tune 36 41" in text
    assert "auto bd_decay 36 16 34" in text, text
    assert "auto bd_decay 36 17 19" in text, text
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


def navigation(trial):
    shipped = trial.asset_project("groove-demo")
    for label, next_card, previous in (("factory-keys", "Alt+m", "Alt+l"),
                                        ("remapped-keys", "Alt+m", "Alt+z"),
                                        ("alternate-keys", "Ctrl+n", "Ctrl+k")):
        if label == "remapped-keys":
            with trial.config.open("a") as config:
                config.write("global.previous_subpage=Alt+Z\n")
        with trial.launch(label):
            trial.enter()
            trial.keys(next_card, previous, previous, "4")
            trial.wait(lambda: "Groove demo loaded" in trial.log.read_text(), f"{label} previous card")
            trial.keys(next_card, next_card, previous, "x",
                       "Ctrl+s", *label.replace("-", ""), "Return")
            saved = trial.project.with_name(label.replace("-", "").upper() + ".zpoly")
            trial.wait(saved.exists, f"{label} keyboard edit")
            data = saved.read_text()
            def pitch_velocity(notes):
                return [tuple(map(int, line.split()[-2:])) for line in notes.splitlines()
                        if line.startswith("note ")]
            old = shipped.read_text().split("track a ", 1)[1].split("end\n", 1)[0]
            after = (data.split("notes a\n", 1)[1] if "notes a\n" in data else
                     data.split("track a ", 1)[1]).split("end\n", 1)[0]
            assert pitch_velocity(after) == pitch_velocity(old) + [(49, 96)], label
            trial.keys("Ctrl+q")


def profile_rss(trial):
    status = Path(f"/proc/{trial.app.pid}/status").read_text()
    print(next(line for line in status.splitlines() if line.startswith("VmHWM:")), flush=True)


def song_variation(trial):
    with trial.launch("arrange"):
        trial.enter()
        trial.keys("Alt+l", "d")
        trial.wait(lambda: "Example song loaded" in trial.log.read_text(), "example song")
        trial.keys("Ctrl+b", "j", *"custom", "Return")
        trial.keys("Ctrl+e", "6", "Backspace", "Right", "Ctrl+g", "1", "z")
        trial.keys("Ctrl+t", "d", "h", "8", "l", "k")
        trial.keys("Ctrl+e")
        trial.card(3)
        trial.keys(*(["8"] * 24), "Ctrl+s", *"roundtrip", "Return")
        trial.wait(trial.project.exists, "saved arrangement")
        trial.keys("Ctrl+q")
    text = trial.project.read_text()
    assert text.splitlines()[1].startswith("song 240 ")
    assert "pattern 4 5 2 CUSTOM\n" in text
    assert [line for line in text.splitlines() if line.startswith("entry ")] == [
        "entry 2 1", "entry 1 2", "entry 5 2", "entry 3 1", "entry 4 1",
    ]
    main = text.split("pattern 0 1 2 Main\n")[1].split("endpattern\n")[0]
    custom = text.split("pattern 4 5 2 CUSTOM\n")[1].split("endpattern\n")[0]
    for track in ("a", "c"):
        assert main.split(f"notes {track}\n")[1].split("end\n")[0] != custom.split(f"notes {track}\n")[1].split("end\n")[0]
    with trial.launch("reopen"):
        trial.enter()
        trial.keys("Alt+z", "3", *"roundtrip", "Return")
        trial.wait(lambda: "Loaded ROUNDTRIP" in trial.log.read_text(), "reopened arrangement")
        trial.keys("Ctrl+s", "Ctrl+r")
        trial.wait(trial.recording_ready, "complete song WAV", timeout=22)
        profile_rss(trial)
        trial.keys("Ctrl+q")
    assert text == trial.project.read_text()
    (recording,) = trial.wavs.glob("*.wav")
    trial.capture(recording)
    with wave.open(str(recording), "rb") as wav:
        # 14 bars at 240 BPM plus a one-second tail and the output queue lead.
        assert 15.0 <= wav.getnframes() / 44100 <= 15.3, wav.getnframes()
        if not trial.user:
            pcm = wav.readframes(wav.getnframes())
            disk = (trial.root / "reopen.pcm").read_bytes()
            samples = array.array("h", disk)
            assert pcm in disk or pcm in samples[::2].tobytes()


def dense_song(trial, master):
    example = trial.asset_project("arrangement-demo").read_text()
    tracks = example.split("pattern ", 1)[0].splitlines()[2:]
    dense = ["ZEROACID POLYPHONIC 3", "song 240 55 1 3841 3 0 1 1 0 2 2", *tracks]
    for slot in range(2):
        dense.append(f"pattern {slot} {slot+1} 8 DENSE{slot+1}")
        note_id = slot * 1920 + 1
        for t, pitches in zip("abc", ((48, 52, 55, 59), (60, 64, 67, 71), (36, 38, 42, 46, 45, 50, 49))):
            dense.append(f"notes {t}")
            for i, (step, pitch) in enumerate((step, pitch) for step in range(128) for pitch in pitches):
                dense.append(f"note {i} {note_id} {step*24000} {1 if t == 'c' else 12000} {pitch+slot if t != 'c' else pitch} 64")
                note_id += 1
            dense.append("end")
        dense.extend(["kit c 6w6", "auto oh_decay 46 0 22", "auto oh_decay 46 63 127",
                      "endkit", "kit c 8w8", "endkit", "kit c 9w9", "endkit",
                      "level a", "point 31 52", "end", "level b", "point 127 44", "end", "endpattern"])
    dense.extend(["entry 1 1", "entry 2 1"])
    trial.project.parent.mkdir(parents=True)
    trial.project.write_text("\n".join(dense) + "\n")
    if trial.user:
        for path in (trial.root / "data", trial.root / "data/zeroacid", trial.project.parent, trial.project):
            os.chown(path, trial.user.pw_uid, trial.user.pw_gid)
    with trial.launch("dense-song"):
        trial.enter()
        trial.keys("Alt+l", "3", *"roundtrip", "Return", "Ctrl+e", "Ctrl+r")
        trial.wait(lambda: "Loaded ROUNDTRIP" in trial.log.read_text(), "dense song")
        trial.keys("Ctrl+i", "g", "h")
        os.write(master, bytes((0xb0, 74, 64)))
        time.sleep(.07)
        trial.keys("2", "g", "h")
        os.write(master, bytes((0xb1, 75, 64)))
        time.sleep(.07)
        trial.keys("Ctrl+w", "Ctrl+e")
        started = time.monotonic()
        for i in range(160):
            os.write(master, bytes((0xb0, 74, i % 128, 0xb1, 75, (i * 3) % 128,
                                    0x90, 48+i%4, 90, 0x91, 60+i%4, 91, 0x99, 36, 88)))
            if i % 25 == 0:
                trial.keys("6", "Right", "g", "8", "7")
            time.sleep(.045)
            os.write(master, bytes((0x80, 48+i%4, 0, 0x81, 60+i%4, 0, 0x89, 36, 0)))
            time.sleep(.037)
        trial.wait(trial.recording_ready, "dense song WAV", timeout=12)
        print(f"Dense capture elapsed {time.monotonic()-started:.3f}s", flush=True)
        profile_rss(trial)
        trial.keys("Ctrl+q", "Ctrl+q")
    (recording,) = trial.wavs.glob("*.wav")
    trial.capture(recording)
    with wave.open(str(recording), "rb") as wav:
        assert 17.0 <= wav.getnframes() / 44100 <= 17.3, wav.getnframes()


def parameters(trial, master):
    with trial.launch("parameters"):
        trial.enter()
        trial.keys("Ctrl+u", "Ctrl+s", "Escape", "Ctrl+o", "f")
        trial.wait(lambda: "Filter Sweep loaded" in trial.log.read_text(), "open Filter Sweep")
        trial.keys("Ctrl+i", "g", "8", "h")
        os.write(master, bytes((0xb0, 64, 127, 0xb0, 71, 63, 0xb0, 64, 0)))
        time.sleep(.1)
        trial.keys("Space", "Ctrl+r", "Ctrl+w")
        for value in range(120):
            os.write(master, bytes((0xb0, 71, value, 0x90, 48, 82, 0x91, 64, 80,
                                    0x99, 36, 92, 0x80, 48, 0, 0x81, 64, 0)))
            time.sleep(.012)
        trial.keys("Ctrl+w", "Ctrl+x", "Ctrl+r", "Space", "Ctrl+s", *"roundtrip", "Return")
        trial.wait(trial.project.exists, "save automation write")
        text = trial.project.read_text()
        assert text.startswith("ZEROACID POLYPHONIC 4\n")
        assert "base cutoff 0 49" in text and "cc cutoff 0 71" in text, text[:1500]
        def cutoff_points(data):
            return [line for line in data.splitlines() if line.startswith("auto cutoff ")]
        assert cutoff_points(text) != cutoff_points(trial.asset_project("filter-sweep").read_text())
        trial.keys("Ctrl+o", "l")
        trial.wait(lambda: "Project mode: Legacy" in trial.log.read_text(), "open Legacy")
        trial.keys("Ctrl+j", "Ctrl+s")
        trial.wait(lambda: trial.log.read_text().count("Project mode: Groovebox") == 2, "return to Groovebox")
        trial.keys("Ctrl+q")
    (recording,) = trial.wavs.glob("*.wav")
    trial.capture(recording)
    with trial.launch("reopen"):
        trial.enter()
        trial.keys("Ctrl+o", "3", "Down", "Return", "Ctrl+s")
        trial.wait(lambda: "Saved ROUNDTRIP" in trial.log.read_text(), "browse and reopen the saved project")
        assert trial.project.read_text() == text
        trial.keys("Ctrl+q")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", type=lambda value: str(Path(value).resolve()))
    parser.add_argument("--zero", action="store_true")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--dense", action="store_true", help="Profile a bounded groove for each kit")
    mode.add_argument("--song", action="store_true", help="Arrange a variation and capture the reopened song")
    mode.add_argument("--dense-song", action="store_true", help="Profile two dense eight-bar patterns")
    mode.add_argument("--parameters", action="store_true", help="Exercise sound controls, dense CC write and Legacy")
    mode.add_argument("--keys-only", action="store_true", help="Check the default and remapped card navigation")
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
                if options.parameters:
                    parameters(trial, master)
                elif options.keys_only:
                    navigation(trial)
                elif options.song:
                    song_variation(trial)
                else:
                    check = dense_song if options.dense_song else run_dense if options.dense else run
                    check(trial, master)
    finally:
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    main()
