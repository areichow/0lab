#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable WP 5.12 owner-acceptance fixtures without replacing existing fixtures."""
import argparse
import hashlib
from pathlib import Path


def make_track_macro_v16() -> bytes:
    """Track 1 AMY Bass (CH 1) with a 3-destination Per-Track macro on CC 74 (Cutoff +0.80/+0.15,
    Resonance -0.80/+0.90, FX Slot 1 Drive +1.00/+0.00), Track 2 AMY Lead (CH 2), Track 3 Drums."""
    text = """ZEROACID TRACKS 16
settings 120 50 1
tracks 3 4
slot 0 1 1 0 0 0
track a melody amy 31 100 0 1 0 0 Bass
part a amy
endkit
controls a amy 0
endcontrols
slot 1 2 1 0 0 0
track b melody amy 0 90 0 2 0 0 Lead
part b amy
endkit
controls b amy 0
endcontrols
slot 2 3 0 0 0 0
track c drum 6w6 0 85 0 10 0 0 Drums
part c 6w6
endkit
controls c 6w6 0
endcontrols
part c 8w8
endkit
controls c 8w8 0
endcontrols
part c 9w9
endkit
controls c 9w9 0
endcontrols
sync 0 -
timeline 4 0 0
keyboard 0 0 3
master 0
input_quantize 0
part 1 0 0 1 1 0 1 0 ""
capture 0
transpose 0
part_quantize 0
drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
drum_port "" 1
drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx 1 1 "" 0 4 0 0 6 80 0.75 0.5
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
macro 0 0 0
macro 0 0 0
macro 2 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
cc_routes 3
cc_route 1 74 0 0 0.8 0.15 ""
cc_route 2 74 0 0 -0.8 0.9 ""
cc_route 1144 74 0 0 1 0 ""
pattern 1 16 4 0 "Bass16"
timing 0 0
note 0 120 36 105
note 480 120 36 95
note 960 120 43 105
note 1440 120 48 100
part 2 0 0 2 2 0 1 0 ""
capture 0
transpose 0
part_quantize 0
drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
drum_port "" 1
drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
cc_routes 0
pattern 2 16 2 0 "Lead16"
timing 0 0
note 0 240 60 95
note 960 240 67 95
part 3 1 0 3 3 0 1 0 ""
capture 0
transpose 0
part_quantize 0
drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
drum_port "" 1
drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
cc_routes 0
pattern 3 16 4 0 "Kit16"
timing 0 0
note 0 120 36 115
note 480 120 42 95
note 960 120 38 110
note 1440 120 42 95
sections 1
section 64 1 0 "Main"
end
"""
    return text.encode()


def make_global_macro_v16() -> bytes:
    """Global multi-track macro on CH 10 CC 20 fanning out across Track 1 Bass Cutoff (+1.00/0.00),
    Track 2 Lead Cutoff (-1.00/+1.00 inverted), and Track 3 External MIDI CC 74 (+0.50/+0.25)."""
    text = """ZEROACID TRACKS 16
settings 120 50 1
tracks 3 4
slot 0 1 1 0 0 0
track a melody amy 31 100 0 1 0 0 Bass
part a amy
endkit
controls a amy 0
endcontrols
slot 1 2 1 0 0 0
track b melody amy 0 90 0 2 0 0 Lead
part b amy
endkit
controls b amy 0
endcontrols
slot 2 3 0 0 0 0
track c melody midi 0 80 0 4 0 0 ExtOut
output - 4 0 0 74 71 91 93
part c midi
endkit
controls c midi 0
endcontrols
sync 0 -
timeline 4 0 0
keyboard 0 0 3
master 0
input_quantize 0
part 1 0 0 1 1 0 1 0 ""
capture 0
transpose 0
part_quantize 0
drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
drum_port "" 1
drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
cc_routes 1
cc_route 1 20 10 1 1 0 ""
pattern 1 16 2 0 "BassG"
timing 0 0
note 0 240 36 105
note 960 240 43 105
part 2 0 0 2 2 0 1 0 ""
capture 0
transpose 0
part_quantize 0
drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
drum_port "" 1
drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
cc_routes 1
cc_route 1 20 10 1 -1 1 ""
pattern 2 16 2 0 "LeadG"
timing 0 0
note 0 240 60 95
note 960 240 67 95
part 3 2 0 3 3 0 1 0 ""
capture 0
transpose 0
part_quantize 0
drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
drum_port "" 1
drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
cc_routes 1
cc_route 0 20 10 1 0.5 0.25 ""
pattern 3 16 0 0 "ExtG"
timing 0 0
sections 1
section 64 1 0 "Global"
end
"""
    return text.encode()


def make_legacy_v15() -> bytes:
    """Legacy v15 project with native Cutoff CC 74 and FX Slot 1 Drive CC 71 to verify lossless
    v15 -> v16 migration to depth=+1.00, offset=+0.00, scope=TRK."""
    text = """ZEROACID TRACKS 15
settings 120 50 1
tracks 2 3
slot 0 1 1 0 0 0
track a melody amy 31 100 0 1 0 0 Bass
part a amy
endkit
controls a amy 0
cc cutoff 0 74
endcontrols
slot 1 2 1 0 0 0
track b melody amy 0 90 0 2 0 0 Lead
part b amy
endkit
controls b amy 0
endcontrols
sync 0 -
timeline 3 0 0
keyboard 0 0 3
master 0
input_quantize 0
part 1 0 0 1 1 0 1 0 ""
capture 0
transpose 0
part_quantize 0
drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
drum_port "" 1
drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx 1 1 "" 0 4 0 0 6 80 0.75 0.5
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx_cc 72 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
macro 0 0 0
macro 0 0 0
macro 2 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
pattern 1 16 2 0 "Leg15"
timing 0 0
note 0 240 36 100
note 960 240 43 100
part 2 0 0 2 2 0 1 0 ""
capture 0
transpose 0
part_quantize 0
drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
drum_port "" 1
drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx 0 0 "" 0 0 0 0
fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
fx_cc 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
macro 0 0 0
pattern 2 16 0 0 "Lead15"
timing 0 0
sections 1
section 64 1 0 "Legacy"
end
"""
    return text.encode()


def stage(root: Path):
    root.mkdir(parents=True, exist_ok=False)

    def write(relative: str, contents: bytes):
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as f:
            f.write(contents)

    trk = make_track_macro_v16()
    glb = make_global_macro_v16()
    leg = make_legacy_v15()

    write("data/0lab/tracks/01TRKMAC.0tr", trk)
    write("data/0lab/tracks/02GLBMAC.0tr", glb)
    write("data/0lab/tracks/03LEG15.0tr", leg)
    write("data/0lab/tracks/04CPY512.0tr", trk)
    write("home/.0lab.conf", b"[application]\ndark_mode=yes\n[external]\nmidi_in=yes\nmidi_learn_all_channels=no\n")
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
    parser.add_argument("--output", type=Path, default=Path(".local/owner-tests/wp-5.12"))
    stage(parser.parse_args().output)
