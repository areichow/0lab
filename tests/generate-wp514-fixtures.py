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
        "README.txt": """WP 5.14 MIDI LOG acceptance (rev72)

Connect a USB MIDI controller and a separate MIDI destination for OUT.
Run ./launch.sh on the Zero and open MONITOR with Ctrl+O, 4 LOD, type
MONITOR, Enter. For OUT, select track 2 (G, 2), R, 9, 9, 4 PRT, then
choose the USB output with Z/C. It sends on channel 4. If necessary,
choose the controller in SETUP [U] under SOURCE.

Press Space to start playback, then Ctrl+L to open MIDI LOG. Test opening
from other screens and via SETUP [U], 4 LOG, or MIDI MON and Enter. Send notes, CC, and
clock from USB. Check IN/EXT input, completed OUT/INT output, and internal
Sequencer note and Auto dispatches. The fixture sends MIDI CC 74 over OUT
and plays two stored cutoff points on track 1.

Press Tab to focus the filter strip. Z/C moves across fields, and F/X
cycles one option directly. Enter opens the options. F/X moves in the
menu. Confirm the filter labels are muted and values use primary text.
Enter checks multiple Endpoint and Channel options. Esc returns
to the log. Check the compact summaries for multiple selections.
7 cycles TYPE and 8 cycles DIR. Press 6 RESET, Ctrl+Z, and Ctrl+Y and
check the exact selections. 5 CLEAR clears rows, drops, and filters.

Tab back to the list. Generate several pages of notes and CC. F/X scrolls
by row, 3/9 by page. Check the dimmed arrows at the ends and the
numberless action buttons. While playing, check that MIDI LOG and
SETUP show a boxed CPU% label and four right-aligned core percentages.
In SETUP the CPU% box is at the foot of DIAGNOSTICS. Press 6 SCN MIDI
and watch the toast expire. Edit a setting to show the orange asterisk,
then press 8 RESET to restore the saved value and clear the asterisk.
The label and columns should stay in place as the values change.
Press 4 to freeze and resume. Space toggles transport and tap 0 toggles DUB while
the log is open. Tap Esc to close while playback continues. Hold Esc to
request app quit. Resolve the existing dirty-project prompt if shown.

On SEQ, move into a bar and check Fn+K/N jumps to its first/last step.
On POLY SEQ, verify Fn+L/M pages one octave each way and 3/9 still pages
time horizontally.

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
