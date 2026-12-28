#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate reproducible WP 5.15 owner acceptance fixtures for 0lab Context-Sensitive Help (Fn+H)."""
import argparse
import hashlib
from pathlib import Path
import runpy

WP54 = runpy.run_path(str(Path(__file__).with_name("generate-wp54-fixtures.py")))


def project():
    # 6-track project covering every track/engine family:
    # 1: Poly AMY Juno, 2: Mono AMY Acid, 3: Poly AMY DX-7, 4: 6w6 Drums, 5: LV2 SynthV1, 6: External MIDI
    lines = [
        "ZEROACID TRACKS 16",
        "settings 120 50 1",
        "tracks 6 7",
        # Slot 0: Poly Juno
        "slot 0 1 2 0 0 0",
        "track a melody amy 14 78 0 1 0 0 JunoPoly",
        "part a amy", "endkit", "controls a amy 0", "endcontrols",
        # Slot 1: Mono Acid
        "slot 1 2 1 0 0 0",
        "track b melody amy 31 82 0 2 0 0 AcidMono",
        "part b amy", "endkit", "controls b amy 0", "endcontrols",
        # Slot 2: DX-7 FM
        "slot 2 3 2 0 0 0",
        "track c melody amy 129 76 0 3 0 0 DX7Lead",
        "part c amy", "endkit", "controls c amy 0", "endcontrols",
        # Slot 3: Drums
        "slot 3 4 0 0 0 0",
        "track d drum 6w6 0 84 0 10 0 0 Drums",
        "part d 6w6", "endkit", "controls d 6w6 0", "endcontrols",
        "part d 8w8", "endkit", "controls d 8w8 0", "endcontrols",
        "part d 9w9", "endkit", "controls d 9w9 0", "endcontrols",
        # Slot 4: LV2 SynthV1
        "slot 4 5 0 0 0 0",
        "track e melody midi 0 76 0 4 0 0 LV2Synth",
        "output - 4 0 0 1 7 10 74",
        "part e midi", "endkit", "controls e midi 0", "endcontrols",
        # Slot 5: External MIDI
        "slot 5 6 0 0 0 0",
        "track f melody midi 0 76 0 5 0 0 ExtMidi",
        "output - 5 0 0 1 7 10 74",
        "part f midi", "endkit", "controls f midi 0", "endcontrols",
        "sync 0 -",
        "timeline 7 0 0",
        "keyboard 0 0 3",
        "master 0",
        "input_quantize 0",
    ]
    empty_fx = [row for row in WP54["empty_fx"]() if not row.startswith("fx_cc ")]
    tracks_meta = [
        (1, 0, 0, "", "Poly", [(0, 48000, 60, 96), (96000, 48000, 64, 92), (192000, 48000, 67, 92)]),
        (2, 0, 1, "", "Mono", [(0, 24000, 36, 108), (96000, 24000, 43, 104), (192000, 24000, 48, 108)]),
        (3, 0, 0, "", "DX7",  [(0, 48000, 62, 92), (192000, 48000, 69, 96)]),
        (4, 1, 0, "", "Kit",  [(0, 1, 36, 118), (96000, 1, 38, 110), (192000, 1, 36, 116), (288000, 1, 42, 90)]),
        (5, 3, 0, "http://synthv1.sourceforge.net/lv2", "LV2", [(0, 48000, 60, 94)]),
        (6, 2, 0, "", "MIDI", [(0, 36000, 60, 90)]),
    ]
    for tid, eng, voice, uri, pname, notes in tracks_meta:
        lines.extend([
            f'part {tid} {eng} {voice} {tid} {tid} 0 1 0 "{uri}"',
            "capture 0",
            "transpose 0",
            "part_quantize 0",
            *WP54["drum_io"](),
            *(["plugin 0 0 0 0"] if eng == 3 else []),
            *empty_fx,
            "cc_routes 0",
            f'pattern {tid} 16 {len(notes)} 0 "{pname}"',
            "timing 0 0",
            *[f"note {s} {d} {p} {v}" for s, d, p, v in notes],
        ])
    lines.extend(["sections 1", 'section 16 1 0 "Main"', "end", ""])
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    files = {
        "data/0lab/tracks/HELPTOUR.0tr": project(),
        "home/.0lab.conf": "[application]\ntheme=default\n[external]\nmidi_in=no\nsource=\n",
        "launch.sh": """#!/bin/sh
set -eu
dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
export HOME="$dir/home"
export XDG_CONFIG_HOME="$dir/home/.config"
export XDG_DATA_HOME="$dir/data"
export ZEROACID_DATA_DIR="$dir/data"
exec "${OLAB_BIN:-/usr/bin/0lab}" "$@"
""",
        "README.txt": """WP 5.15 Context-Sensitive Navigable Online Help (Fn+H) acceptance (rev73)

Run ./launch.sh on the physical Zero and open HELPTOUR (Ctrl+O, 4 LOD,
type HELPTOUR, Enter). It has 6 tracks:
  1 JunoPoly (SEQ Poly / ENG Juno)
  2 AcidMono (SEQ Mono)
  3 DX7Lead  (ENG DX-7)
  4 Drums    (SEQ Drum / ENG Drum)
  5 LV2Synth (ENG LV2)
  6 ExtMidi  (ENG MIDI)

Walkthrough:
1. Context detection: Press Fn+H on SEQ Poly, switch tracks with 2 to test
   SEQ Mono and SEQ Drum, press P (PAT Bank) and Tab (PAT Chain), A (AUTO),
   E on Juno / DX-7 / Drum / LV2 / MIDI, R (FX Slots, 9 -> Macros, 9 -> MIDI),
   L (PLAY) and Tab, Enter (Scale Picker), T (TRACKS), I (MIXER), S (SONG),
   W (TIME), O (FILES), U (SETUP), 4 ENG (ENG Browser), Ctrl+P (Patch Manager),
   6 MAP (Learn Manager), and Ctrl+L (MIDI LOG). Verify Fn+H jumps directly
   to the matching topic each time.
2. Navigation: Inside Help, press Tab to toggle Section Index (TOC) and
   Topic Body. Use F/X to scroll lines or TOC entries, <3/9> to page,
   Z/C to jump previous/next section, and Enter in TOC to open a topic.
3. Modal isolation & restoration: On SEQ, open Fn+H, press Space, Enter,
   K/B/N/M, 4..8, and 0 — confirm playback and sequence do not change.
   Close with Esc and again with Fn+H; confirm exact screen, overlay, and
   pane focus return unchanged.
4. Safety: Start playback with Space, open Fn+H, press Ctrl+Esc and confirm
   PANIC silences audio and stops playback. Confirm Fn+A/S/D/U/I/J still work.
5. Themes: Switch theme in SETUP [U] between Default (dark) and Legacy Light
   and confirm Fn+H legibility in both palettes.
""",
    }
    digest = []
    for rel, content in files.items():
        path = args.output / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content)
        if rel == "launch.sh":
            path.chmod(0o755)
        digest.append(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {rel}\n")
    (args.output / "SHA256SUMS").write_text("".join(digest))


if __name__ == "__main__":
    main()
