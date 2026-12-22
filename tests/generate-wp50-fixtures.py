#!/usr/bin/env python3
"""Generate reproducible WP 5.0 owner acceptance fixtures for 0lab."""
from __future__ import annotations

import argparse
import hashlib
import re
import runpy
import shutil
from pathlib import Path
from tempfile import TemporaryDirectory


def write_new(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as stream:
        stream.write(data)


def make_track_project(source: dict, name: str, bpm_bump: int = 0) -> bytes:
    with TemporaryDirectory() as scratch:
        tmp = Path(scratch) / f"{name}.0tr"
        source["mixed_project"](tmp)
        data = tmp.read_bytes()
    data = data.replace(b"ZEROACID TRACKS 10\n", b"ZEROACID TRACKS 11\n", 1)
    data = re.sub(
        rb"(?m)^drum_input [^\n]*\n",
        lambda row: row[0] + b'drum_port "" 1\ndrum_output' + b" 0" * 17 + b"\n",
        data,
    )
    if bpm_bump:
        data = data.replace(b"bpm 1200", f"bpm {1200 + bpm_bump}".encode(), 1)
    return data


def make_launch(dir_path: Path) -> None:
    launch = dir_path / "launch.sh"
    write_new(
        launch,
        b"""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \\
    XDG_DATA_HOME="$fixture/data" /usr/bin/0lab
""",
    )
    launch.chmod(0o755)


def populate_legacy_migrate(root: Path, project_bytes: bytes) -> None:
    (root / "home").mkdir(parents=True)
    (root / "config").mkdir(parents=True)
    write_new(root / "home/.zeroacid.conf", b"[application]\ndark_mode=yes\n")
    write_new(root / "config/zeroacid/zeroacid.conf", b"[application]\ndark_mode=yes\n")
    write_new(root / "data/zeroacid/tracks/LEGACY.ztrack", project_bytes)
    write_new(root / "data/zeroacid/recordings/zeroacid-demo.wav", b"RIFF\x24\x00\x00\x00WAVEfmt ")
    make_launch(root)


def populate_collision(root: Path, new_bytes: bytes, old_bytes: bytes) -> None:
    (root / "home").mkdir(parents=True)
    (root / "config").mkdir(parents=True)
    write_new(root / "home/.0lab.conf", b"[application]\ndark_mode=no\n")
    write_new(root / "home/.zeroacid.conf", b"[application]\ndark_mode=yes\n")
    write_new(root / "data/0lab/tracks/SHARED.0tr", new_bytes)
    write_new(root / "data/zeroacid/tracks/SHARED.ztrack", old_bytes)
    write_new(root / "data/0lab/recordings/take.wav", b"NEW0LABWAV")
    write_new(root / "data/zeroacid/recordings/take.wav", b"OLDZACIDWAV")
    make_launch(root)


def make_fixtures(dest: Path) -> None:
    source = runpy.run_path(str(Path(__file__).with_name("check-phase4-workflow.py")))
    proj_a = make_track_project(source, "LEGACY", bpm_bump=0)
    proj_b = make_track_project(source, "SHARED", bpm_bump=50)

    dest.mkdir(parents=True, exist_ok=False)

    # 1. Fresh user startup
    fresh = dest / "fresh"
    (fresh / "home").mkdir(parents=True)
    (fresh / "config").mkdir(parents=True)
    (fresh / "data").mkdir(parents=True)
    make_launch(fresh)

    # 2. Legacy permanent one-way migration (+ independent copy)
    for name in ("legacy-migrate", "legacy-migrate-copy"):
        populate_legacy_migrate(dest / name, proj_a)

    # 3. Collision protection & non-overwrite (+ independent copy)
    for name in ("collision", "collision-copy"):
        populate_collision(dest / name, proj_a, proj_b)

    # 4. Direct .ztrack read compatibility + .0tr save
    legacy_read = dest / "legacy-read"
    (legacy_read / "home").mkdir(parents=True)
    (legacy_read / "config").mkdir(parents=True)
    write_new(legacy_read / "home/.0lab.conf", b"[application]\ndark_mode=yes\n")
    write_new(legacy_read / "data/0lab/tracks/OLDFMT.ztrack", proj_a)
    write_new(legacy_read / "data/0lab/tracks/NEWFMT.0tr", proj_b)
    make_launch(legacy_read)

    write_new(
        dest / "README.txt",
        b"""WP 5.0 Owner Acceptance Fixtures (0lab rev41)
===============================================

Each directory is self-contained with its own HOME, XDG_CONFIG_HOME,
XDG_DATA_HOME, and launch.sh so tests never touch your main user data.

1. fresh/launch.sh
   - Fresh user boot: observe 0lab splash (POCKET MUSIC LABORATORY),
     audio startup, SEQ [Q] home, and Ctrl+S saving a new .0tr project.

2. legacy-migrate/launch.sh (spare copy: legacy-migrate-copy/)
   - Permanent one-way migration: observe splash migration status, then
     verify ~/.0lab.conf created, ~/.zeroacid.conf & data/zeroacid removed,
     data/0lab/tracks/LEGACY.0tr opens with Ctrl+O (4 -> LEGACY).

3. collision/launch.sh (spare copy: collision-copy/)
   - Non-overwrite & collision protection: verify ~/.0lab.conf stays
     the obsolete dark_mode=no setting, data/0lab/tracks/SHARED.0tr is unchanged,
     and legacy SHARED.ztrack becomes SHARED_MIG1.0tr.

4. legacy-read/launch.sh
   - Compatibility: verify Ctrl+O opens both NEWFMT (.0tr) and OLDFMT
     (.ztrack), and Ctrl+S on OLDFMT saves OLDFMT.0tr.
""",
    )

    files = sorted(p for p in dest.rglob("*") if p.is_file())
    write_new(
        dest / "SHA256SUMS",
        "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(dest)}\n" for p in files).encode(),
    )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    make_fixtures(parser.parse_args().destination)


if __name__ == "__main__":
    main()
