#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable projects and launch script for WP 5.17 owner acceptance."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil


def make_stress_project(tracks_spec, bpm=126):
    n = len(tracks_spec)
    lines = [
        "ZEROACID TRACKS 16",
        f"settings {bpm} 50 1",
        f"tracks {n} {n + 1}",
    ]
    for idx, (name, patch, voices, _root) in enumerate(tracks_spec):
        letter = chr(ord("a") + idx)
        ch = (idx % 16) + 1
        pan = -20 if idx % 3 == 0 else (20 if idx % 3 == 1 else 0)
        lines += [
            f"slot {idx} {idx + 1} {voices} 0 0 0",
            f"track {letter} melody amy {patch} 54 {pan} {ch} 0 0 {name}",
            f"part {letter} amy",
            "endkit",
            f"controls {letter} amy 0",
            "endcontrols",
        ]
    lines += [
        "sync 0 -",
        f"timeline {n + 1} 1 1",
        "keyboard 9 1 3",
        "master -6",
        "input_quantize 0",
    ]
    intervals = [0, 4, 7, 11, 14, 17, 19, 23]
    for idx, (_name, _patch, voices, root_note) in enumerate(tracks_spec):
        t_id = idx + 1
        lines += [
            f'part {t_id} 0 1 {t_id} {t_id} 0 1 0 ""',
            "capture 0",
            "transpose 0",
            "part_quantize 0",
            "drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
            'drum_port "" 1',
            "drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
            'fx 0 0 "" 0 0 0 0',
            'fx 0 0 "" 0 0 0 0',
            'fx 0 0 "" 0 0 0 0',
            'fx 0 0 "" 0 0 0 0',
            "macro 0 0 0",
            "macro 0 0 0",
            "macro 0 0 0",
            "macro 0 0 0",
            "macro 0 0 0",
            "macro 0 0 0",
            "macro 0 0 0",
            "macro 0 0 0",
            "cc_routes 0",
        ]
        notes = []
        for bar_pair in (0, 1):
            start = bar_pair * 32 * 24000
            shift = 0 if bar_pair == 0 else 5
            for v in range(voices):
                pitch = max(24, min(96, root_note + intervals[v % len(intervals)] + shift))
                st = start + v * 6000
                dur = 30 * 24000
                notes.append((st, dur, pitch, 96))
        lines.append(f'pattern {t_id} 64 {len(notes)} 0 "P{t_id}"')
        lines.append("timing 0 0")
        for st, dur, pitch, vel in notes:
            lines.append(f"note {st} {dur} {pitch} {vel}")
    lines.append("sections 1")
    lines.append(f'section 64 1 {n} "Stress"')
    for idx in range(n):
        lines.append(f"assign {idx + 1} 1 {idx + 1}")
    lines.append("end")
    return "\n".join(lines) + "\n"


def move_section_first(src_text: str, section_name: str) -> str:
    lines = src_text.splitlines()
    head = []
    sections = []
    i = 0
    while i < len(lines):
        if lines[i].startswith("sections "):
            i += 1
            while i < len(lines) and lines[i] != "end":
                if lines[i].startswith("section "):
                    sec = [lines[i]]
                    i += 1
                    while i < len(lines) and lines[i].startswith("assign "):
                        sec.append(lines[i])
                        i += 1
                    sections.append(sec)
                else:
                    i += 1
            break
        head.append(lines[i])
        i += 1
    promoted = [s for s in sections if f'"{section_name}"' in s[0]]
    rest = [s for s in sections if f'"{section_name}"' not in s[0]]
    ordered = promoted + rest
    out = head + [f"sections {len(ordered)}"]
    for sec in ordered:
        out.extend(sec)
    out.append("end")
    return "\n".join(out) + "\n"


def stage(root: Path):
    repo_root = Path(__file__).resolve().parents[1]
    templates = repo_root / "assets/projects/templates"
    if root.exists():
        shutil.rmtree(root)
    tracks = root / "data/0lab/tracks"
    tracks.mkdir(parents=True)
    (root / "home").mkdir(parents=True)
    (root / "config").mkdir(parents=True)

    # 1. Reproducible busy mixed-AMY arrangement (Solar-Crescendo with Crescendo peak first).
    solar = (templates / "Solar-Crescendo.0tr").read_text()
    (tracks / "01-BUSY-AMY.0tr").write_text(move_section_first(solar, "Crescendo"))

    # 2. Voice-capacity stress project: 16 AMY tracks (10 Juno x 8v + 6 DX-7 x 8v = 128V / 864O).
    spec_128v = [
        ("JunoPad1", 47, 8, 48),
        ("JunoStr1", 23, 8, 55),
        ("JunoBrs1", 1, 8, 45),
        ("JunoOrg1", 8, 8, 52),
        ("JunoChr1", 6, 8, 60),
        ("JunoLow1", 120, 8, 43),
        ("JunoStr2", 64, 8, 50),
        ("JunoPad2", 74, 8, 57),
        ("JunoOrg2", 9, 8, 46),
        ("JunoBrs2", 5, 8, 53),
        ("DX7Str1", 131, 8, 48),
        ("DX7Str2", 132, 8, 55),
        ("DX7Brs1", 128, 8, 45),
        ("DX7Org1", 144, 8, 52),
        ("DX7Pip1", 145, 8, 60),
        ("DX7Vox1", 157, 8, 43),
    ]
    (tracks / "02-STRESS-128V.0tr").write_text(make_stress_project(spec_128v))

    # 3. Maximum oscillator ceiling project: 16 DX-7 tracks x 8v = 128V / 1024O.
    dx_patches = [128, 129, 130, 131, 132, 133, 134, 144, 145, 157, 172, 173, 174, 175, 198, 199]
    spec_1024o = [(f"DX7_{i + 1:02d}", dx_patches[i], 8, 42 + (i % 6) * 4) for i in range(16)]
    (tracks / "03-STRESS-1024O.0tr").write_text(make_stress_project(spec_1024o))

    # 4. Mixed AMY + LV2 + Drums arrangement (Acid-Cathedral with PeakAcid first).
    acid = (templates / "Acid-Cathedral.0tr").read_text()
    (tracks / "04-ACID-MIXED.0tr").write_text(move_section_first(acid, "PeakAcid"))

    (root / "home/.0lab.conf").write_text("[application]\ntheme=default\n[external]\nmidi_in=no\n")
    launch = root / "launch.sh"
    launch.write_text("""#!/bin/sh
set -eu
fixture=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
export HOME="$fixture/home" XDG_DATA_HOME="$fixture/data" XDG_CONFIG_HOME="$fixture/config"
export ZEROACID_DATA_DIR="$fixture/data"
exec "${OLAB_BIN:-/usr/bin/0lab}" "$@"
""")
    os.chmod(launch, 0o755)
    (root / "README.txt").write_text("""WP 5.17 owner acceptance for 0lab 0.3.0-rev78

Run ./launch.sh. It uses disposable projects and the built-in Default theme.
Open FILES with Ctrl+O to load each staged project.

1. Load 01-BUSY-AMY (13 AMY Juno/DX-7 tracks, 37/128V, 230/1024O + 3 drums +
   16 active FX inserts, starting on Crescendo). Press Space to play.
   - Listen for uninterrupted playback with no dropouts or clicks (rev77
     dropped frames continuously on this workload).
   - Press U (SETUP) during playback and verify the live per-core CPU bars
     show load spread across multiple cores rather than pinning a single core.
   - Switch between SEQ, TRACKS (T), MIXER (I), ENG (E) and SETUP (U) while
     playing and verify responsive navigation and clean audio.
2. Load 02-STRESS-128V (16 AMY tracks: 10 Juno x 8v + 6 DX-7 x 8v = 128/128V,
   864/1024O). Press Space to play.
   - Confirm TRACKS shows 128/128V and ENG shows 128/128V 864O.
   - Confirm smooth playback across all 128 voices, clean multicore load in
     SETUP, live Juno/DX-7 parameter edits in ENG, and instant silence on
     Ctrl+Esc panic.
3. Load 03-STRESS-1024O (16 DX-7 tracks x 8v = 128/128V, 1024/1024O).
   - Press E then 4 ENG and inspect DPWE Piano (25 osc/v): confirm the browser
     reports BUDGET / [EXCEEDS] and trying to commit rejects cleanly without
     losing the current track's patch, voices or audio.
   - Play with Space, trigger Ctrl+Esc panic, reload 01-BUSY-AMY and quit
     normally to verify clean lifecycle transitions.
4. Load 04-ACID-MIXED (6 AMY + 2 LV2 + 2 drums + 13 FX, PeakAcid first).
   - Play with Space and confirm clean mixed AMY + LV2 + drum playback and
     per-track FX isolation in MIXER (I) / FX.
""")
    manifest = root / "SHA256SUMS"
    manifest.write_text("".join(
        f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n"
        for path in sorted(root.rglob("*")) if path.is_file() and path != manifest
    ))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    stage(args.output)
