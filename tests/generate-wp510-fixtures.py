#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable WP 5.10 owner-acceptance fixtures without replacing existing fixtures."""
import argparse
import hashlib
from pathlib import Path
import re

TEMPLATES = Path(__file__).resolve().parents[1] / "assets/projects/templates"


def make_browse_project(groove_text: str) -> bytes:
    """Create a v14 project (AMY Juno, AMY DX-7, Schwung 6W6) in Pattern mode for ENG browsing."""
    text = groove_text.replace("ZEROACID TRACKS 12\n", "ZEROACID TRACKS 14\n", 1)
    text = re.sub(
        r"^(timeline [^\n]+\n)",
        r"\1keyboard 0 0 3\nmaster 0\n",
        text,
        count=1,
        flags=re.M,
    )
    text = text.replace("timeline 5 1 0\n", "timeline 5 0 0\n", 1)
    return text.encode()


def make_amy258_project(groove_text: str) -> bytes:
    """Create a v14 project exercising newly exposed AMY presets: 0 (Juno A11), 257 (AMYBoard Default), and 6W6."""
    text = make_browse_project(groove_text).decode()
    text = text.replace("track a melody amy 31 ", "track a melody amy 0 ", 1)
    text = text.replace("track b melody amy 18 ", "track b melody amy 257 ", 1)
    return text.encode()


def stage(root: Path):
    root.mkdir(parents=True, exist_ok=False)

    def write(relative: str, contents: bytes):
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as f:
            f.write(contents)

    groove = (TEMPLATES / "Groove.0tr").read_text()
    browse = make_browse_project(groove)
    amy258 = make_amy258_project(groove)

    write("data/0lab/tracks/01BROWSE.0tr", browse)
    write("data/0lab/tracks/02AMY258.0tr", amy258)
    write("data/0lab/tracks/03SWAP.0tr", browse)
    write("home/.0lab.conf", b"[application]\ndark_mode=yes\n")
    write("launch.sh", b"""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \\
    XDG_DATA_HOME="$fixture/data" XDG_CACHE_HOME="$fixture/cache" /usr/bin/0lab "$@"
""")
    (root / "launch.sh").chmod(0o755)
    manifest = "".join(
        f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n"
        for path in sorted(root.rglob("*")) if path.is_file()
    )
    write("SHA256SUMS", manifest.encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(".local/owner-tests/wp-5.10"))
    stage(parser.parse_args().output)
