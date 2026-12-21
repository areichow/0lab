#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable Patch Manager owner fixtures."""
import argparse
import hashlib
from pathlib import Path
import runpy

TESTS = Path(__file__).resolve().parent
REPO = TESTS.parent


def stage(root):
    root.mkdir(parents=True, exist_ok=False)
    projects = root / "data/0lab/tracks"
    projects.mkdir(parents=True)
    groove = (REPO / "assets/projects/templates/Groove.0tr").read_bytes()
    dx7 = groove.replace(b"track a melody amy 31 ", b"track a melody amy 129 ", 1)
    dx7 = dx7.replace(b"timeline 5 1 0", b"timeline 5 0 0")
    (projects / "01DX7.0tr").write_bytes(dx7)
    (projects / "02DX7COPY.0tr").write_bytes(dx7)
    runpy.run_path(str(TESTS / "check-phase4-workflow.py"))["mixed_project"](projects / "03SAMPLER.0tr")
    runpy.run_path(str(TESTS / "check-phase4-workflow.py"))["mixed_project"](projects / "04SMPCOPY.0tr")
    bank = (REPO / "assets/patches/dx7/rom1a.syx").read_bytes()
    (root / "MIDI-BANK.syx").write_bytes(bank)
    damaged = bytearray(bank)
    damaged[30] ^= 1
    (root / "BAD-CHECKSUM.syx").write_bytes(damaged)
    (root / "home").mkdir()
    (root / "home/.0lab.conf").write_text("[application]\ntheme=default\n")
    launch = root / "launch.sh"
    launch.write_text("""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \\
    XDG_DATA_HOME="$fixture/data" XDG_CACHE_HOME="$fixture/cache" /usr/bin/0lab "$@"
""")
    launch.chmod(0o755)
    (root / "SHA256SUMS").write_text("".join(
        f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n"
        for path in sorted(root.rglob("*")) if path.is_file()
    ))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(".local/owner-tests/wp-5.11"))
    stage(parser.parse_args().output)
