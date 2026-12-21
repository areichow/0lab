#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$root"
build="${1:-build/linux-x86-64/Debug}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT

read -r -a lv2_libs <<< "$(pkg-config --libs lilv-0)"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -Isrc/app -Isrc/model -Isrc/view/screens -Ithird_party/miniacid \
    tests/wp50-identity.cpp \
    src/app/user_migration.cpp \
    src/view/screens/splash_canvas.cpp \
    "$build/lib0lab_model.a" "$build/libzeroacid_drums.a" "$build/libzeroacid_amy.a" \
    "$build/libschwung_6w6.a" "$build/libschwung_8w8.a" "$build/libschwung_9w9.a" \
    "$build/libminiacid_engine.a" "$build/libzeroacid_lv2.a" \
    "${lv2_libs[@]}" -lm -pthread -o "$scratch/wp50"

"$scratch/wp50" "$scratch/unit"

python3 - "$build/0lab" "$scratch" <<'PY'
import importlib.util
import os
import subprocess
import sys
import time
from pathlib import Path

binary = Path(sys.argv[1]).resolve()
scratch = Path(sys.argv[2]).resolve()
root = Path.cwd()
spec = importlib.util.spec_from_file_location("workflow", root / "tests/check-polyphonic.py")
workflow = importlib.util.module_from_spec(spec)
spec.loader.exec_module(workflow)

def run_session(label, trial_root, fn):
    with workflow.DesktopKeyboard(trial_root, root / "tests/polyphonic-sdl-input.c") as kb:
        trial = workflow.Trial(trial_root, str(binary), kb, None, "")
        with trial.launch(label):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
            fn(trial, trial_root)
            trial.keys("ctrl+q")

# 1. Fresh user startup + .0tr save
fresh = scratch / "int-fresh"
fresh.mkdir()
def fresh_check(trial, r):
    trial.keys("ctrl+s", *"fresh", "return")
    p = r / "data/0lab/tracks/FRESH.0tr"
    trial.wait(p.exists, "FRESH.0tr saved")
    assert p.read_text().startswith("ZEROACID TRACKS 16\n")
run_session("fresh", fresh, fresh_check)
assert (fresh / "home/.0lab.conf").is_file()

# 2. Legacy user migration + .0tr open + source removal
mig = scratch / "int-mig"
(mig / "home").mkdir(parents=True)
(mig / "home/.zeroacid.conf").write_text("[application]\ndark_mode=0\n")
(mig / "data/zeroacid/tracks").mkdir(parents=True)
(mig / "data/zeroacid/recordings").mkdir(parents=True)
(mig / "data/zeroacid/recordings/take.wav").write_bytes(b"RIFFdemo")
sample_0tr = (fresh / "data/0lab/tracks/FRESH.0tr").read_bytes()
(mig / "data/zeroacid/tracks/LEGACY.ztrack").write_bytes(sample_0tr)

def mig_check(trial, r):
    assert (r / "home/.0lab.conf").is_file()
    assert not (r / "home/.zeroacid.conf").exists()
    assert not (r / "data/zeroacid").exists()
    assert (r / "data/0lab/tracks/LEGACY.0tr").read_bytes() == sample_0tr
    assert (r / "data/0lab/recordings/take.wav").read_bytes() == b"RIFFdemo"
    trial.keys("ctrl+o", "4", *"legacy", "return")
    trial.wait(lambda: "Tracks Opened LEGACY" in trial.log.read_text(), "open migrated LEGACY")

# Use a fresh Trial setup without overwriting pre-seeded .zeroacid.conf:
with workflow.DesktopKeyboard(mig, root / "tests/polyphonic-sdl-input.c") as kb:
    log = mig / "mig.log"
    env = dict(
        os.environ,
        HOME=str(mig / "home"),
        XDG_CONFIG_HOME=str(mig / "home/.config"),
        XDG_DATA_HOME=str(mig / "data"),
        SDL_VIDEODRIVER="dummy",
        SDL_RENDER_DRIVER="software",
        SDL_AUDIODRIVER="disk",
        SDL_DISKAUDIOFILE=str(mig / "mig.pcm"),
        LD_PRELOAD=str(kb.library),
        ZEROACID_TEST_SDL_PIPE=str(kb.path),
    )
    with log.open("w") as stream, subprocess.Popen(["stdbuf", "-oL", "-eL", str(binary)], env=env, stdout=stream, stderr=stream) as proc:
        deadline = time.monotonic() + 7
        while "0lab boot: SEQ [Q]" not in log.read_text():
            assert time.monotonic() < deadline and proc.poll() is None, log.read_text()
            time.sleep(0.05)
        assert not (mig / "home/.zeroacid.conf").exists()
        assert not (mig / "data/zeroacid").exists()
        assert (mig / "data/0lab/tracks/LEGACY.0tr").read_bytes() == sample_0tr
        kb.keys("ctrl+o", "4", *"legacy", "return")
        deadline = time.monotonic() + 5
        while "Tracks Opened LEGACY" not in log.read_text():
            assert time.monotonic() < deadline and proc.poll() is None, log.read_text()
            time.sleep(0.05)
        kb.keys("ctrl+q")
        proc.wait(timeout=10)
        assert proc.returncode == 0

# 3. Direct legacy .ztrack fallback read + .0tr save
fb = scratch / "int-fallback"
fb.mkdir()
(fb / "data/0lab/tracks").mkdir(parents=True)
(fb / "data/0lab/tracks/OLDFMT.ztrack").write_bytes(sample_0tr)
def fb_check(trial, r):
    trial.keys("ctrl+o", "4", *"oldfmt", "return")
    trial.wait(lambda: "Tracks Opened OLDFMT" in trial.log.read_text(), "open fallback .ztrack")
    trial.keys("ctrl+s")
    p = r / "data/0lab/tracks/OLDFMT.0tr"
    trial.wait(p.exists, "resave as .0tr")
run_session("fallback", fb, fb_check)
print("WP 5.0 desktop integration checks passed")
PY
