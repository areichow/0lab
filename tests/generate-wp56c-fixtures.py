#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage WP 5.6c loudness, persistence and reference playback fixtures."""
import hashlib
import math
from pathlib import Path
import runpy
import struct
import wave

HERE = Path(__file__).resolve().parent
MIXER = runpy.run_path(str(HERE / "generate-wp54-fixtures.py"))
BARK_EP = "https://github.com/areichow/bark-ep#lv2"


def project(isolate):
    lines = ["ZEROACID TRACKS 14", "settings 120 50 1", "tracks 4 5"]
    channels = [
        ("melody", "amy", 31, 2, "AMY Bass", 0, "", 48),
        ("melody", "midi", 0, 0, "Bark EP", 3, BARK_EP, 60),
        ("drum", "6w6", 0, 0, "6W6 Kit", 1, "", 36),
        ("melody", "amy", 14, 2, "AMY Keys", 0, "", 67),
    ]
    for slot, (kind, engine, patch, voices, name, *_rest) in enumerate(channels):
        tag = chr(ord("a") + slot)
        channel = slot + 1
        level = 100 if isolate else (80, 84, 82, 72)[slot]
        pan = 0 if isolate else (0, -18, 0, 16)[slot]
        lines += [f"slot {slot} {channel} {voices} 0 0 {pan}",
                  f"track {tag} {kind} {engine} {patch} {level} 0 {channel} 0 0 {name}"]
        if engine == "midi":
            lines.append(f"output - {channel} 0 0 1 7 10 74")
        for variant in (("6w6", "8w8", "9w9") if kind == "drum" else (engine,)):
            lines += [f"part {tag} {variant}", "endkit", f"controls {tag} {variant} 0", "endcontrols"]
    lines += ["sync 0 -", "timeline 5 0 0", "keyboard 0 0 3", "master 0"]
    for slot, (*_, engine_type, uri, pitch) in enumerate(channels):
        identity = slot + 1
        onset = 96000 * slot if isolate else 0
        duration = 1 if engine_type == 1 else 72000
        lines += [f'part {identity} {engine_type} 0 {identity} {identity} 0 1 0 "{uri}"',
                  "capture 0", "transpose 0", *MIXER["drum_io"]()]
        if uri:
            lines.append("plugin 0 0 0 0")
        lines += [*MIXER["empty_fx"](),
                  f'pattern {identity} 16 1 0 "Level"', "timing 0 0",
                  f"note {onset} {duration} {pitch} 127"]
    return "\n".join([*lines, "sections 0", "end", ""])


def stage(root):
    root.mkdir(parents=True, exist_ok=False)
    tracks = root / "data/0lab/tracks"
    tracks.mkdir(parents=True)
    (tracks / "01SOURCES.0tr").write_text(project(isolate=True))
    for name in ("02MIX", "03SAVE"):
        (tracks / f"{name}.0tr").write_text(project(isolate=False))
    (tracks / "04OVERLOAD.0tr").write_bytes(MIXER["build_wp54_clip"]())
    (root / "home").mkdir()
    (root / "home/.0lab.conf").write_text("[application]\ndark_mode=yes\n")
    launch = root / "launch.sh"
    launch.write_text("""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \
    XDG_DATA_HOME="$fixture/data" XDG_CACHE_HOME="$fixture/cache" /usr/bin/0lab "$@"
""")
    launch.chmod(0o755)
    reference = root / "reference.wav"
    with wave.open(str(reference), "wb") as wav:
        wav.setparams((2, 2, 48000, 0, "NONE", "not compressed"))
        signal = bytearray()
        for i in range(48000):
            envelope = min(1.0, i / 480, (48000 - i) / 480)
            sample = round(32767 * envelope * math.sin(math.tau * 1000 * i / 48000))
            signal.extend(struct.pack("<hh", sample, sample))
        wav.writeframes(signal)
    manifest = "".join(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n"
                       for path in sorted(root.rglob("*")) if path.is_file())
    (root / "SHA256SUMS").write_text(manifest)


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(".local/owner-tests/wp-5.6c"))
    stage(parser.parse_args().output)
