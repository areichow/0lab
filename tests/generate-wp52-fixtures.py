#!/usr/bin/env python3
"""Generate reproducible WP 5.2 owner acceptance fixtures for 0lab."""
from __future__ import annotations

import argparse
import hashlib
import runpy
from pathlib import Path
from tempfile import TemporaryDirectory


def write_new(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as stream:
        stream.write(data)


def make_wp52_project() -> bytes:
    routing = runpy.run_path(str(Path(__file__).with_name("check-external-midi.py")))
    with TemporaryDirectory() as scratch:
        tmp = Path(scratch) / "WP52.0tr"
        routing["old_project"](tmp)
        return tmp.read_bytes()


def make_fixtures(dest: Path) -> None:
    project = make_wp52_project()

    dest.mkdir(parents=True, exist_ok=False)
    (dest / "home").mkdir(parents=True)
    (dest / "rollback-home").mkdir(parents=True)
    (dest / "config").mkdir(parents=True)
    (dest / "cache").mkdir(parents=True)

    write_new(
        dest / "home/.0lab.conf",
        b"[application]\n"
        b"dark_mode=yes\n"
        b"[external]\n"
        b"midi_in=no\n"
        b"midi_out=no\n"
        b"usb_audio=no\n"
        b"encoder=no\n"
        b"source=\n"
        b"destination=\n"
        b"audio_sink=\n"
        b"encoder_bus=/dev/i2c-1\n",
    )
    write_new(
        dest / "rollback-home/.0lab.conf",
        b"[application]\n"
        b"dark_mode=yes\n"
        b"[external]\n"
        b"midi_in=no\n"
        b"midi_out=no\n"
        b"usb_audio=no\n"
        b"encoder=no\n"
        b"source=NONEXISTENT_MIDI_WP52:0\n"
        b"destination=NONEXISTENT_MIDI_OUT:0\n"
        b"audio_sink=alsa:hw:CARD=NONEXISTENT_WP52,DEV=0\n"
        b"encoder_bus=/dev/i2c-1\n",
    )
    write_new(dest / "data/0lab/tracks/WP52.0tr", project)
    write_new(dest / "data/0lab/tracks/WP52_COPY.0tr", project)

    launch = dest / "launch.sh"
    write_new(
        launch,
        b"""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
home_dir="$fixture/home"
extra_env=""
case "${1:-}" in
    --low-battery)
        export LAB_BATTERY_OVERRIDE="15,discharging"
        shift
        ;;
    --charging)
        export LAB_BATTERY_OVERRIDE="15,charging"
        shift
        ;;
    --unavailable)
        export LAB_BATTERY_OVERRIDE="none"
        shift
        ;;
    --rollback)
        home_dir="$fixture/rollback-home"
        shift
        ;;
esac
exec env HOME="$home_dir" XDG_CONFIG_HOME="$fixture/config" \\
    XDG_DATA_HOME="$fixture/data" XDG_CACHE_HOME="$fixture/cache" \\
    /usr/bin/0lab "$@"
""",
    )
    launch.chmod(0o755)

    write_new(
        dest / "README.txt",
        b"""WP 5.2 Owner Acceptance Fixtures (0lab rev43)
===============================================

Self-contained disposable HOME, XDG_CONFIG_HOME, XDG_DATA_HOME, and
XDG_CACHE_HOME so tests never touch your main user data or ~/.0lab.conf.

1. Live hardware battery readout & SETUP [U] persistence:
   - Run: ./launch.sh
   - Verify Row 1 top-right shows the real Zero battery % (or +XX% if charging)
     without clipping Track label, 6 pips, PAT/SNG BPM, or REC.
   - Open WP52 (Ctrl+O -> 4 -> WP52 -> Enter), press Space, Ctrl+R (REC), and
     verify Row 1 shows PAT, REC, and battery cleanly with no overlap.
   - Press U to open SETUP [U]. Verify the scrollable setting rows on the left and live
     DIAGNOSTICS (BAT, SYS temp/load, AUD, MID, ENC) on the right.
   - On the THEME row select User with Default fallback, then press 8 RESET.
   - Move with F/X, toggle/cycle with Z/C or B/M/K/N (e.g. Theme, 8ENC, I2C BUS),
     press 7 (SAV) or Ctrl+S -> verify "Saved ~/.0lab.conf".
   - Press Esc -> returns cleanly to SEQ with project intact.
   - Hold Esc (>=700ms) to quit and relaunch ./launch.sh -> verify saved Theme
     and SETUP values persisted.

2. Non-modal <=15% low-battery warning (OD-5.7):
   - Run: ./launch.sh --low-battery
   - Verify prominent red "15%!" badge in Row 1 and auto-expiring non-modal
     "LOW BATTERY 15%" toast without stealing keys or requiring dismissal.
   - Immediately play notes in PLAY [L] (press L, A/S/D), Esc back to SEQ,
     press Space, Ctrl+R, and hold 0 for TAK -> confirm simultaneous TAK, REC,
     and 15%! in Row 1 with zero input interruption.
   - Check charging suppression: ./launch.sh --charging (mint +15% badge, no red).
   - Check unavailable readout: ./launch.sh --unavailable (no badge, no false 0%).

3. Safe audio/MIDI reconfiguration rollback:
   - Run: ./launch.sh --rollback
   - Press U -> move to USB AUD (X) -> toggle On (C) or press 5 (AUD).
     Expected: "Audio sink unavailable - rolled back", USB AUD stays Off,
     audio stays alive.
   - Move to MIDI IN -> toggle On (C) or press 6 (MID).
     Expected: "MIDI source unavailable - rolled back", MIDI IN stays Off.
""",
    )

    checksums = []
    for path in sorted(dest.rglob("*")):
        if path.is_file():
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            rel = path.relative_to(dest).as_posix()
            checksums.append(f"{digest}  {rel}\n")
    write_new(dest / "SHA256SUMS", "".join(checksums).encode())


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate WP 5.2 owner acceptance fixtures.")
    parser.add_argument("destination", nargs="?", default=".local/owner-tests/wp-5.2")
    args = parser.parse_args()
    dest = Path(args.destination)
    make_fixtures(dest)
    print(f"Generated WP 5.2 fixtures in {dest}")


if __name__ == "__main__":
    main()
