#!/usr/bin/env python3
"""Generate reproducible WP 5.4 owner acceptance fixtures for 0lab (MIXER [I])."""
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


def build_wp54_mix() -> bytes:
    """Build a 26-track v12 (.0tr) project spanning all 4 mixer banks (01-08 .. 25-32)."""
    count = 26
    lines: list[str] = [
        "ZEROACID TRACKS 12",
        "settings 124 50 1",
        f"tracks {count} {count + 1}",
    ]
    # Bank 1 (01-08): 6 AMY + 1 Drum + 1 LV2/MIDI mix (total 11 internal <= 16, 15 external <= 16).
    # Wait: LV2 synthv1 uses engine=midi with empty output port, so it counts toward external in lab_project_valid!
    # Let's keep 11 internal (10 AMY + 1 Drum) and 15 external (1 LV2 + 14 MIDI) = 26 tracks total.
    bank1 = [
        # (slot, kind, engine, patch, voices, level, pan, ch, name)
        (0, "melody", "amy", 31, 1, 80, 0, 1, "Bass"),
        (1, "drum", "6w6", 0, 0, 86, 0, 10, "Drums"),
        (2, "melody", "amy", 14, 2, 76, -18, 2, "Chords"),
        (3, "melody", "amy", 129, 2, 72, 22, 3, "DXLead"),
        (4, "melody", "midi", 0, 0, 78, 0, 4, "SynthV1"),
        (5, "melody", "amy", 18, 2, 68, -10, 5, "SubPad"),
        (6, "melody", "amy", 31, 1, 74, 15, 6, "Acid"),
        (7, "melody", "midi", 0, 0, 70, 0, 7, "Ext1"),
    ]
    for i in range(count):
        tag = track_tag(i)
        tid = i + 1
        if i < len(bank1):
            _, kind, eng, patch, voices, level, pan, ch, name = bank1[i]
            lines.append(f"slot {i} {tid} {voices} 0 0 {pan}")
            lines.append(f"track {tag} {kind} {eng} {patch} {level} 0 {ch} 0 0 {name}")
            if eng == "midi":
                lines.append(f"output - {ch} 0 0 1 7 10 74")
                lines += [f"part {tag} midi", "endkit", f"controls {tag} midi 0", "endcontrols"]
            elif kind == "drum":
                for kit in ("6w6", "8w8", "9w9"):
                    lines += [f"part {tag} {kit}", "endkit", f"controls {tag} {kit} 0", "endcontrols"]
            else:
                lines += [f"part {tag} amy", "endkit", f"controls {tag} amy 0", "endcontrols"]
        elif i < 13:
            # 5 more 1-voice AMY synths (total 11 internal tracks: 10 AMY + 1 Drum)
            ch = (i % 16) + 1
            lines += [
                f"slot {i} {tid} 1 0 0 0",
                f"track {tag} melody amy 31 72 0 {ch} 0 0 S{tid:02d}",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        else:
            # 13 more External MIDI tracks (total 15 external tracks: SynthV1 + Ext1 + M14..M26)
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

    lines += ["sync 0 -", f"timeline {count + 1} 0 0"]

    for i in range(count):
        tid = i + 1
        pid = i + 1
        if i == 0:
            lines += [
                f'part {tid} 0 1 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 4 0 "Bass"', "timing 0 0",
                "note 0 24000 48 110",
                "note 96000 24000 55 108",
                "note 192000 24000 51 110",
                "note 288000 24000 53 108",
            ]
        elif i == 1:
            lines += [
                f'part {tid} 1 0 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 6 0 "Kit"', "timing 0 0",
                "note 0 1 36 120",
                "note 96000 1 38 112",
                "note 144000 1 42 90",
                "note 192000 1 36 118",
                "note 288000 1 38 112",
                "note 336000 1 42 92",
            ]
        elif i == 2:
            lines += [
                f'part {tid} 0 0 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 6 0 "Chords"', "timing 0 0",
                "note 0 96000 60 92",
                "note 0 96000 64 88",
                "note 0 96000 67 88",
                "note 192000 96000 65 92",
                "note 192000 96000 69 88",
                "note 192000 96000 72 88",
            ]
        elif i == 3:
            lines += [
                f'part {tid} 0 0 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 4 0 "Lead"', "timing 0 0",
                "note 48000 36000 72 96",
                "note 144000 36000 75 94",
                "note 240000 36000 79 98",
                "note 336000 36000 74 92",
            ]
        elif i == 4:
            lines += [
                f'part {tid} 3 0 {pid} {pid} 0 1 0 "http://synthv1.sourceforge.net/lv2"',
                "capture 0", "transpose 0", *drum_io(),
                "plugin 0 0 0 0", *empty_fx(),
                f'pattern {pid} 16 4 0 "LV2Arp"', "timing 0 0",
                "note 0 36000 60 96",
                "note 96000 36000 67 96",
                "note 192000 36000 63 96",
                "note 288000 36000 70 96",
            ]
        elif i == 5:
            lines += [
                f'part {tid} 0 0 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 2 0 "SubPad"', "timing 0 0",
                "note 0 192000 48 84",
                "note 192000 192000 53 84",
            ]
        elif i == 6:
            lines += [
                f'part {tid} 0 1 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 4 0 "Acid"', "timing 0 0",
                "note 24000 18000 48 104",
                "note 72000 18000 60 112",
                "note 168000 18000 51 104",
                "note 264000 18000 55 110",
            ]
        elif i < 13:
            ttype = 2 if i == 7 else 0
            voice = 0 if i == 7 else 1
            lines += [
                f'part {tid} {ttype} {voice} {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 0 0 "Empty"', "timing 0 0",
            ]
        else:
            lines += [
                f'part {tid} 2 0 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *empty_fx(),
                f'pattern {pid} 16 0 0 "Empty"', "timing 0 0",
            ]

    lines += [
        "sections 1",
        'section 64 1 5 "MAIN"',
        "assign 1 1 1",
        "assign 2 1 2",
        "assign 3 1 3",
        "assign 4 1 4",
        "assign 5 1 5",
        "end",
    ]
    return ("\n".join(lines) + "\n").encode()


def build_wp54_clip() -> bytes:
    """Build a 4-track high-gain project that reliably exercises master clipping & CL:N reset."""
    lines = [
        "ZEROACID TRACKS 12",
        "settings 128 50 1",
        "tracks 4 5",
        "slot 0 1 2 0 0 0",
        "track a melody amy 31 100 0 1 0 0 Hot1",
        "part a amy", "endkit", "controls a amy 0", "endcontrols",
        "slot 1 2 2 0 0 0",
        "track b melody amy 14 100 0 2 0 0 Hot2",
        "part b amy", "endkit", "controls b amy 0", "endcontrols",
        "slot 2 3 2 0 0 0",
        "track c melody amy 18 100 0 3 0 0 Hot3",
        "part c amy", "endkit", "controls c amy 0", "endcontrols",
        "slot 3 4 0 0 0 0",
        "track d drum 6w6 0 100 0 10 0 0 HotDrm",
    ]
    for kit in ("6w6", "8w8", "9w9"):
        lines += [f"part d {kit}", "endkit", f"controls d {kit} 0", "endcontrols"]
    lines += ["sync 0 -", "timeline 5 0 0"]

    hot_fx = [
        'fx 1 1 "" 0 5 0 0 1 1 0.5 1 1',
        'fx 1 1 "" 0 5 0 0 1 1 0.5 1 1',
        'fx 0 0 "" 0 0 0 0',
        'fx 0 0 "" 0 0 0 0',
        *["fx_cc" + " 0" * 16] * 4,
        *["macro 0 0 0"] * 8,
    ]
    for i in range(4):
        tid = i + 1
        pid = i + 1
        if i < 3:
            lines += [
                f'part {tid} 0 0 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *hot_fx,
                f'pattern {pid} 16 4 0 "Hot"', "timing 0 0",
                "note 0 48000 48 127",
                "note 0 48000 55 127",
                "note 192000 48000 48 127",
                "note 192000 48000 55 127",
            ]
        else:
            lines += [
                f'part {tid} 1 0 {pid} {pid} 0 1 0 ""',
                "capture 0", "transpose 0", *drum_io(), *hot_fx,
                f'pattern {pid} 16 4 0 "Kick"', "timing 0 0",
                "note 0 1 36 127",
                "note 96000 1 36 127",
                "note 192000 1 36 127",
                "note 288000 1 36 127",
            ]
    lines += ["sections 1", 'section 32 1 4 "HOT"', "assign 1 1 1", "assign 2 1 2", "assign 3 1 3", "assign 4 1 4", "end"]
    return ("\n".join(lines) + "\n").encode()


def make_fixtures(dest: Path) -> None:
    mix = build_wp54_mix()
    clip = build_wp54_clip()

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
    write_new(dest / "data/0lab/tracks/WP54MIX.0tr", mix)
    write_new(dest / "data/0lab/tracks/WP54MIX_COPY.0tr", mix)
    write_new(dest / "data/0lab/tracks/WP54CLIP.0tr", clip)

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

    readme = """WP 5.4 Owner Hardware Acceptance Fixtures (0lab 0.3.0-rev45)
=============================================================

Launch (Dark palette):
  /home/rev/owner-tests/wp-5.4/launch.sh

Launch (Light palette):
  /home/rev/owner-tests/wp-5.4/launch.sh --light

Staged projects (open with Ctrl+O -> 4 -> <name> -> Enter):
  WP54MIX       26-track 4-bank console fixture (01-08 .. 25-32) with AMY, 6W6, synthv1, MIDI
  WP54MIX_COPY  Disposable copy for save/reopen tests
  WP54CLIP      High-gain 4-track fixture to exercise master clip counter (CL:N) and reset

Acceptance procedure:
1. Open WP54MIX, press I for MIXER. Verify Row 2 shows [01-08], MST dB + L/R meters, CL:0,
   WAV --, [LVL:80] pill, B1/4, and 8 vertical strips with Pan bar, fader, live meter, level,
   and 1 ON..8 ON buttons. Verify <3 is dimmed and 9> is active.
2. Press 9 three times to inspect banks [09-16], [17-24], [25-32] (tracks 25-26 occupied,
   27-32 empty, 9> dimmed). Press 3 three times to return to [01-08].
3. Press Space to start playback. Observe smooth live peak meters on active strips (Bass,
   Drums, Chords, DXLead, SynthV1, SubPad, Acid) and master L/R bars with zero audio glitches.
4. Use Z/C to select strips 1..8. Press F/X to hop between Pan bar (cyan outline, PAN:..)
   and Level fader (peach outline, LVL:..). Adjust Level/Pan with B/M (±1) and K/N (±10) and
   hear audible volume & stereo pan changes. Verify Ctrl+Z / Ctrl+Y undo/redo.
5. Test softkeys: 4 MUT (red MT), 5 SLO (cyan SL), 6 PAN (flips LVL <-> PAN), 7 ALL (unmutes
   & unsolos all), and Alt+1..8 banked mutes.
6. Press 8 WAV during playback: verify red recording dot + elapsed timer W00:ss in Row 2 and
   REC badge in Row 1. Press 8 WAV again to finalize WAV into data/0lab/recordings/.
7. Open WP54CLIP, press I, press Space to trigger CL:N > 0 in red. Press Tab to focus the
   Master/Clip box (mint outline), press Enter to reset CL:0, and Esc to return to Strip Grid.
8. Repeat visual check with launch.sh --light for Light palette legibility.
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
    parser.add_argument("dest", nargs="?", default=".local/owner-tests/wp-5.4")
    args = parser.parse_args()
    make_fixtures(Path(args.dest))
    print(f"Generated WP 5.4 owner fixtures at {args.dest}")


if __name__ == "__main__":
    main()
