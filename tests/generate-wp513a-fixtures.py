#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate reproducible isolated hardware acceptance fixtures for WP 5.13a."""
import argparse
import hashlib
import os
from pathlib import Path
import runpy

REPO = Path(__file__).resolve().parents[1]
WP54_FIXTURES = runpy.run_path(str(REPO / "tests/generate-wp54-fixtures.py"))


def write_file(path: Path, data: bytes, executable: bool = False) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    if executable:
        os.chmod(path, 0o755)


def build_meter_project() -> bytes:
    """6-track v12 project covering AMY, Drums, LV2, Muted, Silent, and External MIDI."""
    drum_io = WP54_FIXTURES["drum_io"]()
    empty_fx = WP54_FIXTURES["empty_fx"]()
    lines = [
        "ZEROACID TRACKS 12",
        "settings 124 50 1",
        "tracks 6 7",
        # T1: Audible AMY Synth
        "slot 0 1 4 0 0 0",
        "track a melody amy 14 92 0 1 0 0 Lead",
        "part a amy", "endkit", "controls a amy 0", "endcontrols",
        # T2: Audible Drums (6W6)
        "slot 1 2 0 0 0 0",
        "track b drum 6w6 0 90 0 10 0 0 Drums",
        "part b 6w6", "endkit", "controls b 6w6 0", "endcontrols",
        "part b 8w8", "endkit", "controls b 8w8 0", "endcontrols",
        "part b 9w9", "endkit", "controls b 9w9 0", "endcontrols",
        # T3: Audible LV2 Plugin (synthv1)
        "slot 2 3 0 0 0 0",
        "track c melody midi 0 84 0 2 0 0 SynthV1",
        "output - 2 0 0 1 7 10 74",
        "part c midi", "endkit", "controls c midi 0", "endcontrols",
        # T4: Muted AMY Synth (mute=1)
        "slot 3 4 4 0 0 0",
        "track d melody amy 14 92 1 3 0 0 MutedSyn",
        "part d amy", "endkit", "controls d amy 0", "endcontrols",
        # T5: Silent AMY Synth (unmuted, empty pattern)
        "slot 4 5 2 0 0 0",
        "track e melody amy 31 85 0 4 0 0 SilentSy",
        "part e amy", "endkit", "controls e amy 0", "endcontrols",
        # T6: External MIDI (CH 5, no local engine audio)
        "slot 5 6 0 0 0 0",
        "track f melody midi 0 80 0 5 0 0 ExtMidi",
        "output - 5 0 0 1 7 10 74",
        "part f midi", "endkit", "controls f midi 0", "endcontrols",
        "sync 0 -",
        "timeline 7 0 0",
        # Part 1: AMY sustained chord
        'part 1 0 0 1 1 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 1 16 3 0 "Chord"', "timing 0 0",
        "note 0 360000 60 115",
        "note 0 360000 64 115",
        "note 0 360000 67 115",
        # Part 2: Drums
        'part 2 1 0 2 2 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 2 16 6 0 "Kit"', "timing 0 0",
        "note 0 1 36 120",
        "note 96000 1 38 112",
        "note 144000 1 42 96",
        "note 192000 1 36 120",
        "note 288000 1 38 112",
        "note 336000 1 42 96",
        # Part 3: LV2 synthv1 arp
        'part 3 3 0 3 3 0 1 0 "http://synthv1.sourceforge.net/lv2"',
        "capture 0", "transpose 0", *drum_io,
        "plugin 0 0 0 0", *empty_fx,
        'pattern 3 16 4 0 "LV2Arp"', "timing 0 0",
        "note 0 48000 60 104",
        "note 96000 48000 67 104",
        "note 192000 48000 63 104",
        "note 288000 48000 70 104",
        # Part 4: Muted synth
        'part 4 0 0 4 4 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 4 16 3 0 "Muted"', "timing 0 0",
        "note 0 360000 60 115",
        "note 0 360000 64 115",
        "note 0 360000 67 115",
        # Part 5: Silent synth (empty)
        'part 5 0 0 5 5 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 5 16 0 0 "Empty"', "timing 0 0",
        # Part 6: External MIDI
        'part 6 2 0 6 6 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io, *empty_fx,
        'pattern 6 16 4 0 "Midi"', "timing 0 0",
        "note 0 48000 60 110",
        "note 96000 48000 64 110",
        "note 192000 48000 67 110",
        "note 288000 48000 72 110",
        "sections 1",
        'section 64 1 6 "MAIN"',
        "assign 1 1 1",
        "assign 2 1 2",
        "assign 3 1 3",
        "assign 4 1 4",
        "assign 5 1 5",
        "assign 6 1 6",
        "end",
    ]
    return ("\n".join(lines) + "\n").encode("utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="Target fixture directory")
    args = parser.parse_args()
    dest = args.output.resolve()
    dest.mkdir(parents=True, exist_ok=True)

    factory_conf = (REPO / "config/0lab.conf").read_bytes()
    write_file(dest / "home/.0lab.conf", factory_conf)
    write_file(dest / "data/0lab/tracks/01METER.0tr", build_meter_project())
    write_file(dest / "data/0lab/tracks/02CLIP.0tr", WP54_FIXTURES["build_wp54_clip"]())

    launch_sh = """#!/usr/bin/env bash
set -euo pipefail
DIR="$(cd "$(dirname "$0")" && pwd)"
BIN="${OLAB_BIN:-/usr/bin/0lab}"

mkdir -p "$DIR/home" "$DIR/data/0lab/tracks"
export HOME="$DIR/home"
export ZEROACID_DATA_DIR="$DIR/data"

echo "Launching $BIN with isolated WP 5.13a fixtures ($DIR)"
exec "$BIN" "$@"
"""
    write_file(dest / "launch.sh", launch_sh.encode("utf-8"), executable=True)

    readme = """WP 5.13a Owner Physical Zero Acceptance Fixtures
================================================

Isolated fixture directory (does not touch /home/rev/.0lab.conf or owner projects).

Included projects:
  - 01METER.0tr : 6-track mix — T1 AMY Synth (audible), T2 6W6 Drums (audible),
                  T3 LV2 SynthV1 (audible), T4 Muted AMY (muted), T5 Silent AMY
                  (empty pattern), T6 External MIDI (no local engine audio).
  - 02CLIP.0tr  : High-gain 4-track project for triggering the transient red
                  Row-1 global master meter clip latch and MIXER CL:N counter.

Quick acceptance procedure on the Zero:
  1. Launch: ./launch.sh
  2. SETUP Row-2 live per-core CPU readout:
     - Press U (SETUP).
     - Verify Row 2 displays `CPU c0 c1 c2 c3` (4 live per-core percentages,
       updating at ~1 s cadence) to the left of the SAVED/UNSAVED badge without
       overlapping `HARDWARE & SYSTEM SETUP`, dirty text, or notices.
     - Toggle a setting (e.g. 5 AUD), verify UNSAVED badge + left text + CPU
       numbers do not collide, then press 8 RST to discard cleanly.
  3. TRACKS per-track meters:
     - Open 01METER.0tr (O -> select 01METER.0tr -> Enter).
     - Press T (TRACKS) and press Space to start playback.
     - Confirm horizontal 3 px peak bars appear immediately to the right of
       each track's progress bar and before the step count (00/16):
       * T1 Lead, T2 Drums, T3 SynthV1 animate with audio level.
       * T4 MutedSyn (muted), T5 SilentSy (silent), and T6 ExtMidi remain empty.
     - Press Space to stop and confirm active bars decay back to empty.
  4. Global stereo master meter (Row 1) & clip latch:
     - Observe Row 1 (former 6-pip ribbon footprint, x=76..117) on SEQ, TRACKS,
       MIXER, and SETUP: empty at silence, stacked L/R bars responding during
       01METER playback.
     - Open 02CLIP.0tr (O -> 02CLIP.0tr -> Enter) and press Space.
     - Verify the Row-1 global stereo meter latches red (border + bars) on
       overload, then returns to normal border/color ~1 s after stopping
       playback, while MIXER [I] retains its cumulative red `CL:N` count.
  5. Preserved ribbon navigation:
     - On SEQ [Q], press Tab (focus ribbon) and verify Row 2 expands
       `P:PAT Q:SEQ A:AUT E:ENG R:FX L:PLY` and 3/9 + Enter switches screens.
     - Press G and verify GO places overlay works as before (Esc cancels).
     - Hold Esc to quit cleanly.
"""
    write_file(dest / "README.txt", readme.encode("utf-8"))

    # Write deterministic SHA256SUMS for all generated files.
    files = sorted(
        p for p in dest.rglob("*")
        if p.is_file() and p.name != "SHA256SUMS"
    )
    sums = []
    for f in files:
        digest = hashlib.sha256(f.read_bytes()).hexdigest()
        rel = f.relative_to(dest).as_posix()
        sums.append(f"{digest}  {rel}\n")
    write_file(dest / "SHA256SUMS", "".join(sums).encode("utf-8"))
    print(f"Generated WP 5.13a owner fixtures in {dest} ({len(files)} files)")


if __name__ == "__main__":
    main()
