#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable WP 5.7 owner-acceptance fixtures without replacing existing fixtures."""
import argparse
import hashlib
from pathlib import Path
import re

TEMPLATES = Path(__file__).resolve().parents[1] / "assets/projects/templates"


def make_zoom_project(groove_text: str) -> bytes:
    """Create a v14 polyphonic 4-bar project showcasing wide pitch span & 1/32-1/64 microtiming."""
    text = groove_text.replace("ZEROACID TRACKS 12\n", "ZEROACID TRACKS 14\n", 1)
    text = re.sub(
        r"^(timeline [^\n]+\n)",
        r"\1keyboard 0 0 3\nmaster 0\n",
        text,
        count=1,
        flags=re.M,
    )
    # Switch Track 1 (Bass) from mono (voice=1) to poly (voice=0) with 4-bar wide-range + micro-timed notes.
    text = text.replace('part 1 0 1 1 1 1 2 2 ""\n', 'part 1 0 0 1 1 0 2 2 ""\n', 1)
    text = re.sub(
        r'^pattern 1 64 \d+ 0 "Bass 64"\ntiming 0 0\n(?:note [^\n]+\n)*',
        (
            'pattern 1 64 10 0 "PolyZoom64"\n'
            "timing 0 0\n"
            "note 0 24000 36 95\n"
            "note 6000 18000 48 100\n"
            "note 12000 24000 60 95\n"
            "note 48000 48000 64 90\n"
            "note 96000 48000 67 90\n"
            "note 192000 24000 72 105\n"
            "note 384000 48000 43 92\n"
            "note 576000 48000 55 95\n"
            "note 768000 48000 62 96\n"
            "note 1152000 48000 79 102\n"
        ),
        text,
        count=1,
        flags=re.M,
    )
    # Disable Song mode so PAT/SEQ opens directly in Pattern mode on Track 1.
    text = text.replace("timeline 5 1 0\n", "timeline 5 0 0\n", 1)
    return text.encode()


def make_transpose_project(groove_text: str) -> bytes:
    """Create a v14 project with pitch outliers (6, 120), sibling pattern, track transpose +3, and drums."""
    text = groove_text.replace("ZEROACID TRACKS 12\n", "ZEROACID TRACKS 14\n", 1)
    text = re.sub(
        r"^(timeline [^\n]+\n)",
        r"\1keyboard 0 0 3\nmaster 0\n",
        text,
        count=1,
        flags=re.M,
    )
    text = text.replace("timeline 5 1 0\n", "timeline 5 0 0\n", 1)
    text = text.replace('part 1 0 1 1 1 1 2 2 ""\ncapture 0\ntranspose 0\n',
                        'part 1 0 0 1 1 0 2 2 ""\ncapture 0\ntranspose 3\n', 1)
    text = re.sub(
        r'^pattern 1 64 \d+ 0 "Bass 64"\ntiming 0 0\n(?:note [^\n]+\n)*',
        (
            'pattern 1 32 5 0 "TrnTarget"\n'
            "timing 0 0\n"
            "note 0 24000 6 95\n"
            "note 24000 24000 48 95\n"
            "note 96000 48000 60 100\n"
            "note 192000 48000 67 90\n"
            "note 384000 24000 120 88\n"
        ),
        text,
        count=1,
        flags=re.M,
    )
    return text.encode()


def stage(root: Path):
    root.mkdir(parents=True, exist_ok=False)

    def write(relative: str, contents: bytes):
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as f:
            f.write(contents)

    groove = (TEMPLATES / "Groove.0tr").read_text()
    zoom = make_zoom_project(groove)
    transpose = make_transpose_project(groove)

    write("data/0lab/tracks/01ZOOM.0tr", zoom)
    write("data/0lab/tracks/02TRANS.0tr", transpose)
    write("data/0lab/tracks/03TRANS2.0tr", transpose)
    write("home/.0lab.conf", b"[application]\ndark_mode=yes\n")
    write("launch.sh", b"""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \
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
    parser.add_argument("--output", type=Path, default=Path(".local/owner-tests/wp-5.7"))
    stage(parser.parse_args().output)
