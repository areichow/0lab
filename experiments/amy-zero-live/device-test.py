#!/usr/bin/env python3
"""Run the installed launcher twice with scripted evdev input and raw MIDI via a PTY."""
import os
import pathlib
import pty
import re
import select
import struct
import subprocess
import tempfile
import time
import tty

KEYS = {
    **dict(zip("1234567890", range(2, 12))),
    **dict(zip("qwertyuiop", range(16, 26))),
    **dict(zip("asdfghjkl", range(30, 39))),
    **dict(zip("zxcvbnm", range(44, 51))),
    "esc": 1, "enter": 28, "space": 57, "backspace": 14,
}
EVENT = struct.Struct("@llHHi")


def launcher_active():
    subprocess.run(["systemctl", "--user", "is-active", "--quiet", "APPLaunch.service"],
                   check=True)


class Trial:
    def __init__(self, launcher, home, test_midi):
        self.keys = home / "keys"
        if not self.keys.exists():
            os.mkfifo(self.keys, 0o600)
        self.keyboard = os.open(self.keys, os.O_RDWR | os.O_NONBLOCK)
        env = dict(os.environ, HOME=str(home), AMY_LAB_TEST_KEYS=str(self.keys))
        self.master = self.slave = None
        if test_midi:
            self.master, self.slave = pty.openpty()
            tty.setraw(self.slave)
            env["AMY_LAB_TEST_MIDI"] = os.ttyname(self.slave)
        self.process = subprocess.Popen([launcher], env=env, stderr=subprocess.PIPE)
        self.log = ""
        self.wait_for("MIDI input opened:")

    def wait_for(self, marker, seconds=5):
        deadline = time.monotonic() + seconds
        while marker not in self.log:
            remain = deadline - time.monotonic()
            if remain <= 0 or not select.select([self.process.stderr], [], [], remain)[0]:
                raise RuntimeError(f"Waiting for {marker!r}: {self.log}")
            data = os.read(self.process.stderr.fileno(), 4096)
            if not data:
                raise RuntimeError(f"Exited before {marker!r}: {self.log}")
            self.log += data.decode(errors="replace")

    def press(self, *keys):
        events = bytearray()
        for key in keys:
            events += EVENT.pack(0, 0, 1, KEYS[key], 1)
            events += EVENT.pack(0, 0, 1, KEYS[key], 0)
        assert os.write(self.keyboard, events) == len(events)
        time.sleep(.06)

    def midi(self, *data):
        assert os.write(self.master, bytes(data)) == len(data)

    def finish(self):
        self.press("0")
        _, tail = self.process.communicate(timeout=8)
        self.log += tail.decode(errors="replace")
        print(self.log, end="", flush=True)
        assert self.process.returncode == 0
        launcher_active()
        stats = dict(re.findall(r"(\w+)=([0-9.]+)", self.log.split("callbacks=")[-1]))
        assert int(stats["nonzero_frames"]) > 0
        assert stats["queue_overflows"] == "0"
        return stats

    def close(self):
        if self.process.poll() is None:
            self.process.terminate()
            self.process.communicate(timeout=8)
        for fd in (self.keyboard, self.master, self.slave):
            if fd is not None:
                os.close(fd)


def check_project(path):
    project = path.read_text().splitlines()
    assert project[0] == "AMYLAB 1"
    assert project[1].split()[1:5] == ["125", "60", "2", "1"]
    a, b = (block.splitlines() for block in "\n".join(project[2:]).split("\nend\n", 1))
    assert a[0].split()[1:6] == ["31", "100", "0", "1", "0"]
    assert b[0].split()[1:6] == ["135", "75", "0", "2", "55"]
    assert {int(note.split()[-1]) for note in a[1:]} == {38, 81, 101}
    chord_notes = [line.split() for line in b[1:] if line.startswith("note ")]
    assert len(chord_notes) == 6
    assert {int(n[5]) for n in chord_notes} == {60, 64, 67}
    assert {int(n[3]) for n in chord_notes} == {0, 384000}


def create(launcher, home):
    trial = Trial(launcher, home, True)
    try:
        trial.press("3", "z", "d", "d", "d", "d", "q", "h", "s", "j")
        trial.press("s", "a", "a", "a", "a", "2", "4", "4", "z", "b", "q", "h", "s", "j")
        # B keeps both chord bars. Select DX7 Piano 1, level 75, override 55.
        trial.press("space", "7", "7", "f", "7", "7", "7", "7", "7")
        trial.press("space", "4", "8", "8", "k")
        trial.press("esc", "1", "5", "6")
        time.sleep(.2)
        trial.midi(0x90, 36)
        time.sleep(.02)
        trial.midi(0xf8, 38)
        time.sleep(.2)
        trial.midi(36, 0)
        time.sleep(.25)
        trial.midi(0x90, 43, 81)
        time.sleep(.25)
        trial.midi(0xb0, 64, 127, 0x90, 43, 0)
        time.sleep(.2)
        trial.midi(0xb0, 64, 0)
        time.sleep(.4)
        trial.midi(0x90, 39, 101)
        time.sleep(.3)
        trial.midi(39, 0)
        time.sleep(2.15)

        # Keep the sequence playing through real MIDI reads and editor input.
        for i in range(180):
            trial.midi(0x91, 72 + i % 4, 47 + i % 80)
            if i % 12 == 0:
                trial.press("esc", "2", "a", "g", "d")
            time.sleep(.03)
            trial.midi(0x91, 72 + i % 4, 0)
            time.sleep(.02)
        trial.press("6", "space", "space", "space", "2", *"audition", "enter")
        trial.wait_for("project action=2 name=AUDITION result=ok")
        stats = trial.finish()
        assert int(stats["midi_bytes"]) > 1000
    finally:
        trial.close()


def reopen(launcher, home):
    trial = Trial(launcher, home, False)
    try:
        assert "CH345:0" in trial.log
        project = home / ".amy-lab" / "AUDITION.amy"
        (project.parent / "BROKEN.amy").write_text("AMYLAB 2\n")
        trial.press("space", "space", "space", "3", *"broken", "enter")
        trial.wait_for("result=Invalid project format")
        trial.press("3", *"audition", "enter")
        trial.wait_for("project action=3 name=AUDITION result=ok")
        trial.press("esc", "6")
        time.sleep(5)
        trial.finish()
    finally:
        trial.close()


def main():
    owner = pathlib.Path.home()
    installed = owner / ".local/opt/amy-lab"
    subprocess.run(["sha256sum", "-c", "SHA256SUMS"], cwd=installed, check=True)
    launcher_active()
    with tempfile.TemporaryDirectory(prefix="amy-lab-verify-") as temp:
        home = pathlib.Path(temp)
        launcher = installed / "start"
        create(launcher, home)
        project = home / ".amy-lab/AUDITION.amy"
        check_project(project)
        reopen(launcher, home)
        # Keep a loadable audition without replacing any owner project.
        target = owner / ".amy-lab/AUDITION.amy"
        target.parent.mkdir(mode=0o700, exist_ok=True)
        try:
            with target.open("xb") as out:
                out.write(project.read_bytes())
        except FileExistsError:
            print(f"Existing audition kept at {target}")
        else:
            print(f"Audition saved at {target}")


if __name__ == "__main__":
    main()
