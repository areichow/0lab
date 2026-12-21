#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable WP 5.8 owner-acceptance fixtures without replacing existing fixtures."""
import argparse
import hashlib
from pathlib import Path
import re

TEMPLATES = Path(__file__).resolve().parents[1] / "assets/projects/templates"


def make_quantize_project(groove_text: str, swing: int = 50, prj_iq: int = 2, trk0_iq: int = 0,
                          transpose: int = 0, name: str = "InputQ16") -> bytes:
    """Create a v15 project ready for live keyboard + MIDI DUB/TAKE input quantization tests."""
    text = groove_text.replace("ZEROACID TRACKS 12\n", "ZEROACID TRACKS 15\n", 1)
    text = re.sub(r"^settings \d+ \d+ (\d+)\n", f"settings 115 {swing} \\1\n", text, count=1, flags=re.M)
    text = re.sub(
        r"^(timeline [^\n]+\n)",
        f"\\1keyboard 0 0 3\nmaster 0\ninput_quantize {prj_iq}\n",
        text,
        count=1,
        flags=re.M,
    )
    text = text.replace("timeline 5 1 0\n", "timeline 5 0 0\n", 1)
    # Add part_quantize 0 after every transpose row, then override Track 1.
    text = re.sub(r"^(transpose [^\n]+\n)", r"\1part_quantize 0\n", text, flags=re.M)
    text = text.replace(
        'part 1 0 1 1 1 1 2 2 ""\ncapture 0\ntranspose 0\npart_quantize 0\n',
        f'part 1 0 0 1 1 0 2 2 ""\ncapture 0\ntranspose {transpose}\npart_quantize {trk0_iq}\n',
        1,
    )
    # Empty 16-step Track 1 pattern so recorded notes are immediately visible in SEQ.
    text = re.sub(
        r'^pattern 1 64 \d+ 0 "Bass 64"\ntiming 0 0\n(?:note [^\n]+\n)*',
        f'pattern 1 16 0 0 "{name}"\ntiming 0 0\n',
        text,
        count=1,
        flags=re.M,
    )
    return text.encode()


def make_legacy_v14(groove_text: str) -> bytes:
    """Create a v14 project (without input_quantize rows) to verify legacy OFF (FREE) default."""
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


def stage(root: Path):
    root.mkdir(parents=True, exist_ok=False)

    def write(relative: str, contents: bytes):
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as f:
            f.write(contents)

    groove = (TEMPLATES / "Groove.0tr").read_text()
    # 01INQ16: Straight 50% swing, PRJ IN Q = 1/16, TRK 1 = INH (disposable copy 04INQCPY)
    inq16 = make_quantize_project(groove, swing=50, prj_iq=2, trk0_iq=0, transpose=0, name="InQ16")
    # 02SWING: 62% song swing, PRJ IN Q = 1/16, Track 1 transpose +5 (tests swing > 50% + OD-5.6 transpose!)
    swing_trn = make_quantize_project(groove, swing=62, prj_iq=2, trk0_iq=0, transpose=5, name="SwingTrn")
    # 03LEG14: Legacy v14 project verifying OFF (FREE) default on load
    leg14 = make_legacy_v14(groove)

    write("data/0lab/tracks/01INQ16.0tr", inq16)
    write("data/0lab/tracks/02SWING.0tr", swing_trn)
    write("data/0lab/tracks/03LEG14.0tr", leg14)
    write("data/0lab/tracks/04INQCPY.0tr", inq16)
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
    parser.add_argument("--output", type=Path, default=Path(".local/owner-tests/wp-5.8"))
    stage(parser.parse_args().output)
