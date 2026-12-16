#!/usr/bin/env python3
"""Generate reproducible WP 5.5 owner acceptance fixtures for 0lab (SONG [S])."""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path


def write_new(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as stream:
        stream.write(data)


def track_tag(slot: int) -> str:
    symbols = "abcdefghijklmnopqrstuvwxyzABCDEF"
    return symbols[slot]


def empty_fx() -> list[str]:
    return (
        ['fx 0 0 "" 0 0 0 0'] * 4
        + ["fx_cc" + " 0" * 16] * 4
        + ["macro 0 0 0"] * 8
    )


def drum_io() -> list[str]:
    return [
        "drum_input" + " 0" * 17,
        'drum_port "" 1',
        "drum_output" + " 0" * 17,
    ]


def build_wp55_song() -> bytes:
    """Build a 26-track, 6-section polyrhythmic v12 (.0tr) arrangement spanning all 4 track banks."""
    count = 26
    lines: list[str] = [
        "ZEROACID TRACKS 12",
        "settings 128 50 1",
        f"tracks {count} {count + 1}",
    ]
    for i in range(count):
        tag = track_tag(i)
        tid = i + 1
        if i == 0:
            lines += [
                f"slot {i} {tid} 1 0 0 0",
                f"track {tag} melody amy 31 82 0 1 0 0 Bass",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        elif i == 1:
            lines += [
                f"slot {i} {tid} 0 0 0 0",
                f"track {tag} drum 6w6 0 86 0 10 0 0 Drums",
            ]
            for kit in ("6w6", "8w8", "9w9"):
                lines += [f"part {tag} {kit}", "endkit", f"controls {tag} {kit} 0", "endcontrols"]
        elif i == 2:
            lines += [
                f"slot {i} {tid} 2 0 0 -14",
                f"track {tag} melody amy 14 76 0 2 0 0 Chords",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        elif i == 3:
            lines += [
                f"slot {i} {tid} 2 0 0 16",
                f"track {tag} melody amy 129 72 0 3 0 0 DXLead",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        elif i < 10:
            ch = (i % 16) + 1
            lines += [
                f"slot {i} {tid} 1 0 0 0",
                f"track {tag} melody amy 31 70 0 {ch} 0 0 S{tid:02d}",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        else:
            ch = (i % 16) + 1
            lines += [
                f"slot {i} {tid} 0 0 0 0",
                f"track {tag} melody midi 0 70 0 {ch} 0 0 M{tid:02d}",
                f"output - {ch} 0 0 1 7 10 74",
                f"part {tag} midi",
                "endkit",
                f"controls {tag} midi 0",
                "endcontrols",
            ]

    # Pattern IDs:
    # T1 Bass: pid 1 (A1, 7 steps), pid 2 (A2, 8 steps); chain: (1 x1, 2 x1)
    # T2 Drums: pid 3 (A1, 15 steps)
    # T3 Chords: pid 4 (A1, 16 steps), pid 5 (A2, 16 steps)
    # T4 DXLead: pid 6 (A1, 16 steps)
    # T5..26: pid 7..28
    next_pat = 29
    lines += ["sync 0 -", f"timeline {next_pat} 1 0"]
    for i in range(count):
        tid = i + 1
        if i == 0:
            lines += [
                'part 1 0 1 1 1 1 2 2 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                'pattern 1 7 3 0 "Bass 7"', "timing 0 0",
                "note 0 24000 36 110",
                "note 48000 24000 43 102",
                "note 120000 24000 41 106",
                'pattern 2 8 3 0 "Bass 8"', "timing 0 0",
                "note 0 24000 41 108",
                "note 72000 24000 43 102",
                "note 144000 24000 48 112",
                "chain 1 1",
                "chain 2 1",
            ]
        elif i == 1:
            lines += [
                'part 2 1 0 3 3 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                'pattern 3 15 6 0 "Drums 15"', "timing 0 0",
                "note 0 1 36 118",
                "note 48000 1 42 86",
                "note 96000 1 38 108",
                "note 144000 1 42 84",
                "note 192000 1 36 114",
                "note 288000 1 38 106",
            ]
        elif i == 2:
            lines += [
                'part 3 0 0 4 4 0 2 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                'pattern 4 16 4 0 "Chords A"', "timing 0 0",
                "note 0 96000 48 84",
                "note 0 96000 55 82",
                "note 192000 96000 51 84",
                "note 192000 96000 58 82",
                'pattern 5 16 4 0 "Chords B"', "timing 0 0",
                "note 0 96000 53 84",
                "note 0 96000 60 82",
                "note 192000 96000 55 84",
                "note 192000 96000 62 82",
            ]
        elif i == 3:
            lines += [
                'part 4 0 0 6 6 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                'pattern 6 16 4 0 "DXArp"', "timing 0 0",
                "note 0 36000 67 96",
                "note 96000 36000 72 92",
                "note 192000 36000 70 94",
                "note 288000 36000 74 96",
            ]
        else:
            pid = i + 3
            et = 0 if i < 10 else 2
            lines += [
                f'part {tid} {et} 0 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 0 0 "Pattern 1"', "timing 0 0",
            ]

    lines += [
        "sections 6",
        'section 32 1 2 "Intro"',
        "assign 1 1 1",
        "assign 2 1 3",
        'section 32 1 4 "Main"',
        "assign 1 3 0",
        "assign 2 3 0",
        "assign 3 1 4",
        "assign 4 3 0",
        'section 30 1 4 "Break"',
        "assign 1 2 0",
        "assign 2 3 0",
        "assign 3 3 0",
        "assign 4 1 6",
        'section 32 1 4 "Build"',
        "assign 1 1 2",
        "assign 2 1 3",
        "assign 3 1 5",
        "assign 4 3 0",
        'section 32 1 2 "Bridge"',
        "assign 1 3 0",
        "assign 3 3 0",
        'section 16 1 3 "Outro"',
        "assign 1 1 1",
        "assign 2 3 0",
        "assign 26 1 28",
        "end",
    ]
    return ("\n".join(lines) + "\n").encode()


def build_wp55_short() -> bytes:
    """Build a short 3-section (~6s) polyrhythmic arrangement for quick 8 WAV + 1s tail capture."""
    lines: list[str] = [
        "ZEROACID TRACKS 12",
        "settings 132 50 1",
        "tracks 3 4",
        "slot 0 1 1 0 0 0",
        "track a melody amy 31 82 0 1 0 0 Bass",
        "part a amy", "endkit", "controls a amy 0", "endcontrols",
        "slot 1 2 0 0 0 0",
        "track b drum 6w6 0 86 0 10 0 0 Drums",
        "part b 6w6", "endkit", "controls b 6w6 0", "endcontrols",
        "part b 8w8", "endkit", "controls b 8w8 0", "endcontrols",
        "part b 9w9", "endkit", "controls b 9w9 0", "endcontrols",
        "slot 2 3 2 0 0 12",
        "track c melody amy 14 78 0 2 0 0 Chords",
        "part c amy", "endkit", "controls c amy 0", "endcontrols",
        "sync 0 -",
        "timeline 5 1 0",
        'part 1 0 1 1 1 1 2 2 ""',
        "capture 0", "transpose 0", *drum_io(), *empty_fx(),
        'pattern 1 7 2 0 "Bass 7"', "timing 0 0",
        "note 0 24000 36 110",
        "note 72000 24000 43 104",
        'pattern 2 8 2 0 "Bass 8"', "timing 0 0",
        "note 0 24000 41 108",
        "note 96000 24000 48 110",
        "chain 1 1",
        "chain 2 1",
        'part 2 1 0 3 3 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io(), *empty_fx(),
        'pattern 3 15 4 0 "Drums 15"', "timing 0 0",
        "note 0 1 36 118",
        "note 96000 1 38 108",
        "note 192000 1 36 114",
        "note 288000 1 42 88",
        'part 3 0 0 4 4 0 1 0 ""',
        "capture 0", "transpose 0", *drum_io(), *empty_fx(),
        'pattern 4 16 2 0 "Chords"', "timing 0 0",
        "note 0 96000 48 84",
        "note 0 96000 55 82",
        "sections 3",
        'section 16 1 2 "Intro"',
        "assign 1 1 1",
        "assign 2 1 3",
        'section 16 1 3 "Main"',
        "assign 1 3 0",
        "assign 2 3 0",
        "assign 3 1 4",
        'section 16 1 3 "Outro"',
        "assign 1 2 0",
        "assign 2 3 0",
        "assign 3 3 0",
        "end",
    ]
    return ("\n".join(lines) + "\n").encode()


def make_fixtures(dest: Path) -> None:
    song = build_wp55_song()
    short = build_wp55_short()

    dest.mkdir(parents=True, exist_ok=False)
    (dest / "home").mkdir(parents=True)
    (dest / "config/0lab").mkdir(parents=True)
    (dest / "cache/0lab").mkdir(parents=True)
    (dest / "data/0lab/tracks").mkdir(parents=True)
    (dest / "data/0lab/recordings").mkdir(parents=True)

    conf = (
        "[application]\n"
        "dark_mode=yes\n"
        "[external]\n"
        "midi_in=no\n"
        "midi_out=no\n"
        "usb_audio=no\n"
        "encoder=no\n"
        "source=\n"
        "destination=\n"
        "audio_sink=\n"
        "encoder_bus=/dev/i2c-1\n"
    ).encode()
    write_new(dest / "home/.0lab.conf", conf)
    write_new(dest / "data/0lab/tracks/WP55SONG.0tr", song)
    write_new(dest / "data/0lab/tracks/WP55SONG_COPY.0tr", song)
    write_new(dest / "data/0lab/tracks/WP55SHORT.0tr", short)

    launch = """#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
HOME_DIR="$ROOT/home"
if [[ "${1:-}" == "--light" ]]; then
    mkdir -p "$ROOT/home-light"
    sed 's/dark_mode=yes/dark_mode=no/' "$ROOT/home/.0lab.conf" > "$ROOT/home-light/.0lab.conf"
    HOME_DIR="$ROOT/home-light"
    shift
fi
export HOME="$HOME_DIR"
export XDG_CONFIG_HOME="$ROOT/config"
export XDG_DATA_HOME="$ROOT/data"
export XDG_CACHE_HOME="$ROOT/cache"
exec /usr/bin/0lab "$@"
"""
    launch_path = dest / "launch.sh"
    write_new(launch_path, launch.encode())
    launch_path.chmod(0o755)

    readme = """WP 5.5 Owner Hardware Acceptance Fixtures (0lab 0.3.0-rev46)
=============================================================

Launch (Dark palette):
  /home/rev/owner-tests/wp-5.5/launch.sh

Launch (Light palette):
  /home/rev/owner-tests/wp-5.5/launch.sh --light

Staged projects (open with Ctrl+O -> 4 -> <name> -> Enter):
  WP55SONG       26-track, 6-section polyrhythmic arrangement across 4 banks (TRK 1-8 .. 25-32)
                 with 7-step Bass + Chain, 15-step 6W6 Drums, Chords, DXLead, valid >> and
                 amber/yellow silent-Continue warnings (>>!)
  WP55SONG_COPY  Disposable copy for destructive section add/rename/delete/save/reopen tests
  WP55SHORT      Compact 3-section (~6s) polyrhythmic arrangement for quick 8 WAV + 1s tail capture

Acceptance procedure:
1. Open WP55SONG, press S for SONG [S]. Verify Row 2 shows MOD:SNG, LOP:OFF, SEC 1/6,
   [PTN:A1], and TRK 1-8. Verify left vertical scrollbar is visible (>5 sections).
   Verify Main T1/T2 show mint Continue (>>) while Main T4 shows amber/yellow silent-Continue
   warning (>>!).
2. Press 9 three times to page 8-track banks (OD-5.5): TRK 9-16 -> TRK 17-24 -> TRK 25-32
   (T25..T32, T26 occupied, 9> dimmed). Press 3 three times to return to TRK 1-8.
3. Press X five times to scroll down to Sec 6 (Outro); verify Outro T2 shows amber >>! after
   Bridge Stop, and Outro T26 is visible on Bank 4. Press F back up to Sec 1.
4. Press Space to play the polyrhythmic arrangement from Sec 1; hear 15-step Drums & 7-step Bass
   hold phase seamlessly across Intro -> Main (>>), Bass launch Chain (CH) at Break, and the
   green ▶ active section indicator advance across rows. Press Space to stop.
5. Open WP55SONG_COPY, press S. Test Matrix Cell edits: Z/C across tracks, Enter cycles rule
   (Stop -> Pat -> Chain -> Continue), 5 ASN assigns ED: pattern, K/B N M cycles pattern.
6. Press Tab to focus Section Header (peach outline, softkeys switch to 5 REN / 8 DEL):
   - Z/C toggles LEN <-> REP; K/B N M edits steps/repeats.
   - 5 REN renames section (test Esc cancel, then Enter commit).
   - 4 +SCT inserts a new section after cursor.
   - 8 DEL (or Backspace) opens ESC CANCEL / ↵ OK DO IT modal; verify Esc cancels and Enter
     deletes, then Ctrl+Z restores the deleted section cleanly.
   - Press Enter in Section Header focus (SNG mode) to launch playback directly from that section.
   - Press 6 MOD (PAT <-> SNG) and 7 LOP (ON <-> OFF). Save with Ctrl+S and reopen to verify.
7. Open WP55SHORT, press S, press 8 WAV while stopped in SNG mode (Play Once): verify playback
   starts automatically, records the full polyrhythmic arrangement + 1s tail, and finalizes a
   clean stereo WAV in data/0lab/recordings/.
8. Repeat visual inspection with launch.sh --light for Light palette legibility.
"""
    write_new(dest / "README.txt", readme.encode())

    sums = []
    for p in sorted(dest.rglob("*")):
        if p.is_file():
            rel = p.relative_to(dest).as_posix()
            digest = hashlib.sha256(p.read_bytes()).hexdigest()
            sums.append(f"{digest}  {rel}")
    write_new(dest / "SHA256SUMS", ("\n".join(sums) + "\n").encode())


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("dest", nargs="?", default=".local/owner-tests/wp-5.5")
    args = parser.parse_args()
    make_fixtures(Path(args.dest))
    print(f"Generated WP 5.5 owner fixtures at {args.dest}")


if __name__ == "__main__":
    main()
