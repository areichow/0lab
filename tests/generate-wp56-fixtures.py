#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable FILES projects and PCM takes without replacing existing fixtures."""
import argparse
import hashlib
import io
import math
from pathlib import Path
import struct
import wave

TEMPLATES = Path(__file__).resolve().parents[1] / "assets/projects/templates"


def tone(seconds, channels=2):
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as wav:
        wav.setparams((channels, 2, 44100, 0, "NONE", "not compressed"))
        frames = int(44100 * seconds)
        samples = bytearray()
        for i in range(frames):
            envelope = min(1, i / 441, (frames - i) / 441)
            samples += struct.pack("<h", round(10000 * envelope * math.sin(2 * math.pi * i / 100)))
            if channels == 2:
                samples += struct.pack("<h", round(7000 * envelope * math.sin(2 * math.pi * i / 75)))
        wav.writeframes(samples)
    return buffer.getvalue()


def stage(root):
    root.mkdir(parents=True, exist_ok=False)

    def write(relative, contents):
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as f:
            f.write(contents)

    groove = (TEMPLATES / "Groove.0tr").read_bytes()
    legacy = groove.replace(b"ZEROACID TRACKS 12\n", b"ZEROACID TRACKS 11\n", 1)
    legacy = b"\n".join(line for line in legacy.split(b"\n") if not line.startswith(b"transpose "))
    write("data/0lab/tracks/01GROOVE.0tr", groove)
    write("data/0lab/tracks/02LEGACY.ztrack", legacy)
    write("data/0lab/tracks/03CORRUPT.0tr", b"ZEROACID TRACKS 12\nsettings corrupted\n")
    write("data/0lab/tracks/04DELETE.0tr", groove)
    write("data/0lab/tracks/05OVERWRITE.0tr", (TEMPLATES / "Blank.0tr").read_bytes())
    write("data/0lab/recordings/01TAKE.wav", tone(8))
    write("data/0lab/recordings/02DELETE.wav", tone(2))
    write("data/0lab/recordings/03INVALID.wav", b"RIFF\xff\xff\xff\xffWAVE")
    write("data/0lab/recordings/04SHORT.wav", tone(.12, 1))
    write("home/.0lab.conf", b"[application]\ndark_mode=yes\n")
    write("launch.sh", b"""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \
    XDG_DATA_HOME="$fixture/data" XDG_CACHE_HOME="$fixture/cache" /usr/bin/0lab "$@"
""")
    (root / "launch.sh").chmod(0o755)
    manifest = "".join(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n"
                       for path in sorted(root.rglob("*")) if path.is_file())
    write("SHA256SUMS", manifest.encode())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(".local/owner-tests/wp-5.6"))
    stage(parser.parse_args().output)
