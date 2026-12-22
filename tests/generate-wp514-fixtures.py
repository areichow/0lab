#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage an isolated MIDI Monitor project and its owner acceptance instructions."""
import argparse
import hashlib
from pathlib import Path
import runpy

WP54 = runpy.run_path(str(Path(__file__).with_name("generate-wp54-fixtures.py")))


def project(output_port="-"):
    # AMY notes plus stored cutoff points. External MIDI Thru receives CH 3 and sends CH 4.
    lines = [
        "ZEROACID TRACKS 16", "settings 120 50 1", "tracks 2 3",
        "slot 0 1 1 0 0 0", "track a melody amy 31 80 0 1 0 0 Bass",
        "part a amy", "endkit", "controls a amy 0", "endcontrols",
        "slot 1 2 0 0 0 0", "track b melody midi 0 80 0 3 0 0 ExtThru",
        f"output {output_port} 4 1 0 74 71 91 93",
        "part b midi", "endkit", "controls b midi 0", "endcontrols",
        "sync 0 -", "timeline 4 0 0", "keyboard 0 0 3", "master 0", "input_quantize 0",
    ]
    empty_fx = [row for row in WP54["empty_fx"]() if not row.startswith("fx_cc ")]
    for owner, engine in ((1, 0), (2, 2)):
        lines.extend([
            f'part {owner} {engine} 0 {owner} {owner} 0 1 0 ""',
            "capture 0", "transpose 0", "part_quantize 0", *WP54["drum_io"](), *empty_fx,
            "cc_routes 0",
        ])
        if engine == 0:
            lines.extend([
                'pattern 1 16 4 2 "Bass"', "timing 0 0",
                "note 0 36000 36 96", "note 96000 36000 36 96",
                "note 192000 36000 43 96", "note 288000 36000 48 96",
                "point 0 1 47", "point 192000 1 64",
            ])
        else:
            lines.extend(['pattern 2 16 1 1 "Out"', "timing 0 0", "note 96000 36000 60 90",
                          "point 0 1098 50"])  # Recorded MIDI CC 74, distinct from engine automation.
    lines.extend(["sections 1", 'section 16 1 0 "Main"', "end", ""])
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    files = {
        "data/0lab/tracks/MONITOR.0tr": project(),
        "home/.0lab.conf": "[application]\ntheme=default\n[external]\nmidi_in=yes\nsource=\n",
        "launch.sh": """#!/bin/sh
set -eu
dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
export HOME="$dir/home"
export XDG_CONFIG_HOME="$dir/home/.config"
export XDG_DATA_HOME="$dir/data"
export ZEROACID_DATA_DIR="$dir/data"
export ZEROACID_TRACE_AUDIO=1
exec "${OLAB_BIN:-/usr/bin/0lab}" "$@"
""",
        "README.txt": """WP 5.14 MIDI Monitor acceptance (installed rev68)

Connect a USB MIDI controller and, for OUT verification, a separate MIDI
destination. Run ./launch.sh from the Zero. It uses the isolated fixture
home and project. Open MONITOR with Ctrl+O, 4 LOD, type MONITOR, Enter.

For OUT, go to track 2 (G, 2), R, 9, 9, 4 PRT and select your USB output
using Z/C. The fixture sends on channel 4. If Auto chose the wrong MIDI
input, use SETUP [U], SOURCE, and select the controller. The primary input
defaults to Auto; dedicated ports assigned in CC MAP are also monitored.

Press Space to start the loop. Open U, use X to select MIDI MON at the
bottom, then press Enter. Play a USB note and move a CC control, ideally
on channel 3. With a clock source, send clock while the loop plays.
Check IN/EXT messages, the OUT/INT USB port, and internal Sequencer
Note+/Note- and Auto events. The OUT track sends a recorded MIDI CC 74
and a note to the selected device. The internal automation changes Bass
cutoff on track 1 twice per loop and is displayed as P1 47 T1 / P1 64 T1.

Use F/X to choose DIR, ENDPOINT, SOURCE, CH, or TYPE and Z/C to change the
value. Try IN + EXT + channel 3 + Notes, OUT + the output port + CC,
and OUT + Sequencer + INT + channel 1 + Auto. TYPE offers CC+Auto,
CC-only, Auto-only, and Other (includes clock).
Press 4 PAUSE and continue sending MIDI. The rows freeze and the loop
keeps playing. Press 4 LIVE and see the latest events. Press 5 CLEAR
while frozen to inspect an empty log and reset DROPPED. Esc returns to
SETUP while the loop keeps playing. Verify continuous sound throughout.
The launch trace reports engine missing_frames and the device PCM xrun
counter. Evaluate steady playback after the opening transition.
""",
    }
    for name, data in files.items():
        path = args.output / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(data, encoding="utf-8")
    (args.output / "launch.sh").chmod(0o755)
    (args.output / "SHA256SUMS").write_text("".join(
        f"{hashlib.sha256((args.output / name).read_bytes()).hexdigest()}  {name}\n" for name in files
    ), encoding="utf-8")


if __name__ == "__main__":
    main()
