#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate isolated projects and the sample for WP 4.10 physical acceptance."""

import argparse
import hashlib
from pathlib import Path
import re
import runpy


def write_new(path, contents):
    with path.open("xb") as stream:
        stream.write(contents)


def make_fixtures(root):
    from tempfile import TemporaryDirectory

    source = runpy.run_path(str(Path(__file__).with_name("check-phase4-workflow.py")))
    root.mkdir(parents=True, exist_ok=False)
    projects = root / "data/zeroacid/tracks"
    projects.mkdir(parents=True)
    (root / "config").mkdir()
    (root / "home").mkdir()
    with TemporaryDirectory() as scratch:
        mixed = Path(scratch) / "mixed.ztrack"
        source["mixed_project"](mixed)
        rev36 = mixed.read_bytes()

    # The rev36 writer uses TRACKS 11, extending TRACKS 10 with a drum route per part.
    rev36 = rev36.replace(b"ZEROACID TRACKS 10\n", b"ZEROACID TRACKS 11\n", 1)
    rev36 = re.sub(rb"(?m)^drum_input [^\n]*\n", lambda row: row[0] +
        b'drum_port "" 1\ndrum_output' + b" 0" * 17 + b"\n", rev36)
    rev36 = rev36.replace(b"track d melody amy 18 45 0 2 0 0 Chords",
                          b"track d melody amy 135 45 0 2 0 0 DX7 Piano")
    rev36 = rev36.replace(b'pattern 1 16 2 0 "Live Bass"\n', b'pattern 1 16 2 2 "Live Bass"\n')
    rev36 = rev36.replace(b'note 192000 72000 43 90\n',
                          b'note 192000 72000 43 90\npoint 0 1 48\npoint 192000 1144 12\n')
    rev36 = rev36.replace(b'pattern 4 16 3 0 "Triad"\n', b'pattern 4 16 3 2 "Triad"\n')
    rev36 = rev36.replace(b'note 96000 96000 55 65\n', b'note 96000 96000 55 65\npoint 0 8 8\npoint 192000 8 15\n')

    # Derive independent copies for destructive checks. Mixed opens with ED on A2 and launch on A1.
    clear = rev36.replace(b'pattern 6 16 1 0 "Edit Bass"\ntiming 0 0\nnote 0 48000 76 80\n',
        b'pattern 6 32 3 2 "Edit Bass"\ntiming 0 0\nnote 375 24000 60 90\n'
        b'note 0 24000 64 90\nnote 744100 23900 60 90\npoint 0 1 58\npoint 5000 1025 72\n')
    take = rev36.replace(b'part 1 0 1 6 1 0 2 0 ""', b'part 1 0 1 1 1 0 2 0 ""')
    # DUB and POLY Clear start with a Poly track and a stationary editing cursor.
    clear = clear.replace(b'part 1 0 1 6 1 0 2 0 ""', b'part 1 0 0 6 1 0 2 0 ""')
    with TemporaryDirectory() as scratch:
        path = Path(scratch) / "time.ztrack"
        source["ROUTING"]["old_project"](path)
        silent = path.read_bytes().replace(b'note 0 1 36 115\n', b'').replace(
            b'pattern 2 16 1 0', b'pattern 2 16 0 0')
    mixed = rev36.replace(b"part a amy\nendkit", b"part a amy\nedit juno_width 55\nendkit", 1)
    for name, data in (("MIXED", mixed), ("REV36", rev36), ("MATCHED", rev36),
                       ("TAKE", take), ("CLEAR", clear), ("TIME", silent)):
        write_new(projects / f"{name}.ztrack", data)

    asset = re.search(rb'(?m)^asset "sample-0.wav" (\d+)\n', rev36)
    assert asset
    write_new(root / "SAMPLE.wav", rev36[asset.end():asset.end() + int(asset[1])])
    launch = root / "launch.sh"
    write_new(launch, b"""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \
    XDG_DATA_HOME="$fixture/data" /usr/bin/zeroacid
""")
    launch.chmod(0o755)
    files = sorted(p for p in root.rglob("*") if p.is_file())
    write_new(root / "SHA256SUMS", "".join(
        f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(root)}\n" for p in files).encode())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    make_fixtures(parser.parse_args().destination)


if __name__ == "__main__":
    main()
