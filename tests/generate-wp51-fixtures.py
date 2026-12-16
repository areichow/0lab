#!/usr/bin/env python3
"""Generate reproducible WP 5.1 owner acceptance fixtures for 0lab."""
from __future__ import annotations

import argparse
import hashlib
import math
import re
import runpy
import struct
from pathlib import Path
from tempfile import TemporaryDirectory


def write_new(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as stream:
        stream.write(data)


def make_matched_v11(source: dict) -> bytes:
    with TemporaryDirectory() as scratch:
        tmp = Path(scratch) / "MATCHED.0tr"
        source["mixed_project"](tmp)
        data = tmp.read_bytes()
    data = data.replace(b"ZEROACID TRACKS 10\n", b"ZEROACID TRACKS 11\n", 1)
    data = re.sub(
        rb"(?m)^drum_input [^\n]*\n",
        lambda row: row[0] + b'drum_port "" 1\ndrum_output' + b" 0" * 17 + b"\n",
        data,
    )
    return data


def make_missing_lv2(matched: bytes) -> bytes:
    # Replace the LV2 effect URI with a nonexistent URI and keep a valid playable project
    # to exercise graceful unavailable handling and failure atomicity.
    return matched.replace(
        b"http://distrho.sf.net/plugins/MaBitcrush",
        b"urn:0lab:test:missing-effect",
    )


def make_sample_wav(seconds: float = 8.0, rate: int = 44100) -> bytes:
    frames = int(round(seconds * rate))
    pcm = bytearray()
    for i in range(frames):
        env = min(1.0, i / 400.0) * min(1.0, (frames - i) / 400.0)
        sample = int(round(14000.0 * env * math.sin(2.0 * math.pi * 220.0 * i / rate)))
        pcm += struct.pack("<h", max(-32767, min(32767, sample)))
    data_bytes = len(pcm)
    header = struct.pack(
        "<4sI4s4sIHHIIHH4sI",
        b"RIFF",
        36 + data_bytes,
        b"WAVE",
        b"fmt ",
        16,
        1,
        1,
        rate,
        rate * 2,
        2,
        16,
        b"data",
        data_bytes,
    )
    return header + bytes(pcm)


def make_fixtures(dest: Path) -> None:
    source = runpy.run_path(str(Path(__file__).with_name("check-phase4-workflow.py")))
    matched = make_matched_v11(source)
    missing = make_missing_lv2(matched)
    sample_wav = make_sample_wav(8.0, 44100)

    dest.mkdir(parents=True, exist_ok=False)
    (dest / "home").mkdir(parents=True)
    (dest / "config").mkdir(parents=True)
    (dest / "cache").mkdir(parents=True)

    write_new(dest / "home/.0lab.conf", b"[application]\ndark_mode=yes\n")
    write_new(dest / "data/0lab/tracks/MATCHED.0tr", matched)
    write_new(dest / "data/0lab/tracks/MATCHED_COPY.0tr", matched)
    write_new(dest / "data/0lab/tracks/LEGACY.ztrack", matched)
    write_new(dest / "data/0lab/tracks/MISSING.0tr", missing)
    write_new(dest / "SAMPLE.wav", sample_wav)
    write_new(dest / "INVALID.wav", b"NOT_A_WAV_FILE_FOR_WP51_VALIDATION_CHECK_0123456789")

    launch = dest / "launch.sh"
    write_new(
        launch,
        b"""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ "${1:-}" = "--cold" ]; then
    rm -f "$fixture/cache/0lab/lv2-catalog-v1.dat"
    shift
fi
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \\
    XDG_DATA_HOME="$fixture/data" XDG_CACHE_HOME="$fixture/cache" \\
    /usr/bin/0lab "$@"
""",
    )
    launch.chmod(0o755)

    write_new(
        dest / "README.txt",
        b"""WP 5.1 Owner Acceptance Fixtures (0lab rev42)
===============================================

Self-contained disposable HOME, XDG_CONFIG_HOME, XDG_DATA_HOME, and
XDG_CACHE_HOME so tests never touch your main user data or cache.

1. Cold LV2 project open + loading feedback:
   - Run: ./launch.sh --cold
   - Immediately press Ctrl+O -> 4 -> MATCHED -> Enter.
   - Expected: loading modal displays live progress ("Scanning LV2...",
     "Loading samplv1...", "Restoring state...") and opens cleanly in
     a few seconds (no ~30s stall). Press Space to verify playback.
   - Hold Esc (>=700ms) to quit.

2. Warm LV2 project open + instant LV2 browser:
   - Run: ./launch.sh (uses cached lv2-catalog-v1.dat from step 1)
   - Press Ctrl+O -> 4 -> MATCHED -> Enter (should open rapidly).
   - Press R -> 5 LOD to open FX browser, and G 5 Enter -> E -> 4 ENG
     -> LV2 to open Instrument browser (both should open immediately
     without rescanning the full catalog).

3. Off-lock stopped-monitor samplv1 WAV load:
   - With transport stopped on track 5 (Sampler, G 5 Enter -> E):
   - Press 7 SMP, enter path to INVALID.wav -> Enter (rejected cleanly
     with "Invalid WAV file", existing sample intact).
   - Enter path to SAMPLE.wav -> Enter.
   - Expected: "Sample load queued" -> "Sample ready" with clean
     stopped-monitor audio and zero glitches; Shift+A plays the new WAV.
   - Test save/reopen on MATCHED_COPY.0tr if saving.

4. Legacy .ztrack + missing LV2 atomicity:
   - Open LEGACY (from LEGACY.ztrack) and MISSING (missing MaBitcrush
     URI displays unavailable cleanly while playback remains intact).
""",
    )

    checksums = []
    for path in sorted(p for p in dest.rglob("*") if p.is_file() and p.name != "SHA256SUMS"):
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        checksums.append(f"{digest}  {path.relative_to(dest).as_posix()}\n")
    write_new(dest / "SHA256SUMS", "".join(checksums).encode())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="Output directory (must not exist)")
    args = parser.parse_args()
    make_fixtures(args.directory)
    print(f"Generated WP 5.1 owner fixtures in {args.directory}")


if __name__ == "__main__":
    main()
