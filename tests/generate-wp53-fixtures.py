#!/usr/bin/env python3
"""Generate reproducible WP 5.3 owner acceptance fixtures for 0lab."""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path


def write_new(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as stream:
        stream.write(data)


def build_wp53_v12() -> bytes:
    """Build an 8-track v12 (.0tr) project covering ALL/DRM/SYN/PLG/MID, 2 pages,
    Pattern/Chain/Song start cues, nondestructive transpose, and out-of-range skip."""
    # Slots 0..7 in order 0..7, next_track = 9
    # Tracks:
    # 0 (id=1): Bass (AMY Juno patch 31, Mono, Ch 1, Chain A1->A2, tr=0, high note 120 in A2)
    # 1 (id=2): Chords (AMY Juno patch 14, Poly, Ch 2, Pat A1, tr=+3)
    # 2 (id=3): Drums (6W6, Ch 10, 15-step odd pattern, tr=0)
    # 3 (id=4): SynthV1 (LV2 synthv1, Poly, Ch 3, tr=0)
    # 4 (id=5): External (MIDI out, Ch 4, tr=0)
    # 5 (id=6): DX7Lead (AMY DX-7 patch 129, Poly, Ch 5, tr=-5)
    # 6 (id=7): Pad (AMY Juno patch 18, Poly, Ch 6, 32-step, tr=0) [Page 2]
    # 7 (id=8): Ext2 (MIDI out, Ch 7, tr=+7) [Page 2]
    lines: list[str] = [
        "ZEROACID TRACKS 12",
        "settings 120 50 1",
        "tracks 8 9",
        # Slot 0: Bass
        "slot 0 1 1 0 0 0",
        "track a melody amy 31 88 0 1 0 0 Bass",
        "part a amy",
        "endkit",
        "controls a amy 0",
        "endcontrols",
        # Slot 1: Chords
        "slot 1 2 2 0 0 0",
        "track b melody amy 14 78 0 2 0 0 Chords",
        "part b amy",
        "endkit",
        "controls b amy 0",
        "endcontrols",
        # Slot 2: Drums (kit_slot = 0)
        "slot 2 3 0 0 0 0",
        "track c drum 6w6 0 84 0 10 0 0 Drums",
    ]
    for kit in ("6w6", "8w8", "9w9"):
        lines += [f"part c {kit}", "endkit", f"controls c {kit} 0", "endcontrols"]
    lines += [
        # Slot 3: SynthV1 (LV2 stored as engine=midi with empty output port)
        "slot 3 4 0 0 0 0",
        "track d melody midi 0 82 0 3 0 0 SynthV1",
        "output - 3 0 0 1 7 10 74",
        "part d midi",
        "endkit",
        "controls d midi 0",
        "endcontrols",
        # Slot 4: External MIDI
        "slot 4 5 0 0 0 0",
        "track e melody midi 0 80 0 4 0 0 External",
        "output - 4 0 0 1 7 10 74",
        "part e midi",
        "endkit",
        "controls e midi 0",
        "endcontrols",
        # Slot 5: DX7Lead
        "slot 5 6 1 0 0 0",
        "track f melody amy 129 76 0 5 0 0 DX7Lead",
        "part f amy",
        "endkit",
        "controls f amy 0",
        "endcontrols",
        # Slot 6: Pad (Page 2)
        "slot 6 7 2 0 0 0",
        "track g melody amy 18 72 0 6 0 0 Pad",
        "part g amy",
        "endkit",
        "controls g amy 0",
        "endcontrols",
        # Slot 7: Ext2 (Page 2)
        "slot 7 8 0 0 0 0",
        "track h melody midi 0 75 0 7 0 0 Ext2",
        "output - 7 0 0 1 7 10 74",
        "part h midi",
        "endkit",
        "controls h midi 0",
        "endcontrols",
        "sync 0 -",
        # Pattern IDs: 1,2 (Bass), 3 (Chords), 4 (Drums), 5 (SynthV1), 6 (External), 7 (DX7Lead), 8 (Pad), 9 (Ext2) -> next=10
        "timeline 10 0 0",
    ]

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

    # Part 1: Bass (Mono=1, chain on, 2 patterns, 2 chain entries, tr=0)
    lines += [
        'part 1 0 1 1 1 1 2 2 ""',
        "capture 0",
        "transpose 0",
        *drum_io(),
        *empty_fx(),
        'pattern 1 16 4 0 "Main"',
        "timing 0 0",
        "note 0 24000 48 100",
        "note 96000 24000 52 95",
        "note 192000 24000 55 100",
        "note 288000 24000 60 95",
        'pattern 2 16 2 0 "HighTest"',
        "timing 0 0",
        "note 0 24000 48 100",
        "note 192000 24000 120 96",  # pitch 120 -> skips out of range at transpose >= +8!
        "chain 1 1",
        "chain 2 1",
    ]

    # Part 2: Chords (Poly=0, tr=+3)
    lines += [
        'part 2 0 0 3 3 0 1 0 ""',
        "capture 0",
        "transpose 3",
        *drum_io(),
        *empty_fx(),
        'pattern 3 16 6 0 "Triads"',
        "timing 0 0",
        "note 0 96000 60 88",
        "note 0 96000 64 84",
        "note 0 96000 67 84",
        "note 192000 96000 65 88",
        "note 192000 96000 69 84",
        "note 192000 96000 72 84",
    ]

    # Part 3: Drums (type=1, Poly=0, 15-step odd pattern, tr=0)
    lines += [
        'part 3 1 0 4 4 0 1 0 ""',
        "capture 0",
        "transpose 0",
        *drum_io(),
        *empty_fx(),
        'pattern 4 15 6 0 "Odd15"',
        "timing 0 0",
        "note 0 1 36 112",
        "note 96000 1 38 104",
        "note 144000 1 42 82",
        "note 192000 1 36 110",
        "note 288000 1 38 104",
        "note 336000 1 42 84",
    ]

    # Part 4: SynthV1 (type=3 Plugin, tr=0)
    lines += [
        'part 4 3 0 5 5 0 1 0 "http://synthv1.sourceforge.net/lv2"',
        "capture 0",
        "transpose 0",
        *drum_io(),
        "plugin 0 0 0 0",
        *empty_fx(),
        'pattern 5 16 4 0 "LV2Mel"',
        "timing 0 0",
        "note 0 48000 60 95",
        "note 96000 48000 64 95",
        "note 192000 48000 67 95",
        "note 288000 48000 72 95",
    ]

    # Part 5: External MIDI (type=2, tr=0)
    lines += [
        'part 5 2 0 6 6 0 1 0 ""',
        "capture 0",
        "transpose 0",
        *drum_io(),
        *empty_fx(),
        'pattern 6 16 3 0 "ExtSeq"',
        "timing 0 0",
        "note 0 48000 60 96",
        "note 144000 48000 64 96",
        "note 288000 48000 67 96",
    ]

    # Part 6: DX7Lead (type=0, tr=-5)
    lines += [
        'part 6 0 0 7 7 0 1 0 ""',
        "capture 0",
        "transpose -5",
        *drum_io(),
        *empty_fx(),
        'pattern 7 16 2 0 "Lead"',
        "timing 0 0",
        "note 48000 48000 67 92",
        "note 240000 48000 72 92",
    ]

    # Part 7: Pad (type=0, 32 steps, tr=0) -> Page 2
    lines += [
        'part 7 0 0 8 8 0 1 0 ""',
        "capture 0",
        "transpose 0",
        *drum_io(),
        *empty_fx(),
        'pattern 8 32 2 0 "Pad32"',
        "timing 0 0",
        "note 0 192000 55 80",
        "note 384000 192000 60 80",
    ]

    # Part 8: Ext2 (type=2, tr=+7) -> Page 2
    lines += [
        'part 8 2 0 9 9 0 1 0 ""',
        "capture 0",
        "transpose 7",
        *drum_io(),
        *empty_fx(),
        'pattern 9 16 1 0 "Ext2"',
        "timing 0 0",
        "note 0 48000 60 90",
    ]

    # Song sections so switching TIME -> 8 MODE to SNG demonstrates Song start-pattern cues:
    # Section 1: Bass=Pattern(2 -> S:A2), Chords=Stop(--), Drums=Pattern(4 -> S:A1), SynthV1=Pattern(5 -> S:A1)
    lines += [
        "sections 1",
        'section 32 1 3 "Intro"',
        "assign 1 1 2",
        "assign 3 1 4",
        "assign 4 1 5",
        "end",
    ]
    return ("\n".join(lines) + "\n").encode()


def build_legacy_v11(v12_bytes: bytes) -> bytes:
    """Downgrade v12 project to legacy v11 (.ztrack) by stripping transpose rows."""
    out: list[str] = []
    for line in v12_bytes.decode().splitlines():
        if line == "ZEROACID TRACKS 12":
            out.append("ZEROACID TRACKS 11")
        elif line.startswith("transpose "):
            continue
        else:
            out.append(line)
    return ("\n".join(out) + "\n").encode()


def make_fixtures(dest: Path) -> None:
    v12 = build_wp53_v12()
    v11 = build_legacy_v11(v12)

    dest.mkdir(parents=True, exist_ok=False)
    (dest / "home").mkdir(parents=True)
    (dest / "config").mkdir(parents=True)
    (dest / "cache").mkdir(parents=True)

    write_new(
        dest / "home/.0lab.conf",
        b"[application]\n"
        b"dark_mode=yes\n"
        b"[external]\n"
        b"midi_in=no\n"
        b"midi_out=no\n"
        b"usb_audio=no\n"
        b"encoder=no\n"
        b"source=\n"
        b"destination=\n"
        b"audio_sink=\n"
        b"encoder_bus=/dev/i2c-1\n",
    )
    write_new(dest / "data/0lab/tracks/WP53.0tr", v12)
    write_new(dest / "data/0lab/tracks/WP53_COPY.0tr", v12)
    write_new(dest / "data/0lab/tracks/LEGACY11.ztrack", v11)

    launch = dest / "launch.sh"
    write_new(
        launch,
        b"""#!/bin/sh
set -eu
fixture=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec env HOME="$fixture/home" XDG_CONFIG_HOME="$fixture/config" \\
    XDG_DATA_HOME="$fixture/data" XDG_CACHE_HOME="$fixture/cache" \\
    /usr/bin/0lab "$@"
""",
    )
    launch.chmod(0o755)

    write_new(
        dest / "README.txt",
        """WP 5.3 Owner Acceptance Fixtures (0lab rev44)
===============================================

Self-contained disposable HOME, XDG_CONFIG_HOME, XDG_DATA_HOME, and
XDG_CACHE_HOME so tests never touch your main user data or ~/.0lab.conf.

1. TRACKS [T] overview, filters, 6-row paging, start-pattern cues & PAT [P]:
   - Run: ./launch.sh
   - Open WP53 (Ctrl+O -> 4 -> WP53 -> Enter).
   - Press T to open TRACKS [T]:
     * Row 2 shows [ALL8] DRM SYN PLG MID, voice/LV2 summary, [PROP: TRN:0], and PG 1/2.
     * Rows 1..6 show Track #, active dot, Name, Type badge (MNO/SYN/DRM/PLG/MID),
       Engine/Ch, Start-pattern cue (CH:A1 on Bass, ▶A1 on Chords/Drums/SynthV1/External),
       Transpose badges (+3 on Chords, - on Drums, -5 on DX7Lead), progress bar, step count.
     * Press 9 to page to PG 2/2 (07 Pad, 08 Ext2 with +7), press 3 to return to PG 1/2.
     * Press Tab to move mint focus outline between Track Rows and Filter Strip;
       press Z/C to filter ALL -> DRM -> SYN -> PLG -> MID -> ALL.
     * Press W -> 8 MODE (switch to SNG) -> Esc -> observe Song start cues on TRACKS
       (S:A2 on Bass, -- on Chords, S:A1 on Drums/SynthV1). Switch back to PAT mode.
     * Select Bass (01), press Enter -> jumps directly into Bass SEQ [Q].
     * Press P -> verify PAT [P] cards show start-pattern cues while stopped (CH on A1).

2. Nondestructive track transpose (OD-5.6), drum exclusion, out-of-range skip & held notes:
   - Press T, select Chords (02, +3), press Space -> listen to transposed chord playback.
     Adjust transpose live with B/M (+-1 st) and K/N (+-12 st) -> pitch shifts live
     without modifying stored notes; press Ctrl+Z -> undoes cleanly in one step.
   - Select Bass (01, has high note C9=120 in A2), press K (+12 st):
     * Row badge shows +12! in yellow and [PROP: TRN+12!]; enter SEQ (Enter) on A2
       to see the skipped note outlined in yellow with [SKP:1] (stored note pitch stays 120).
   - Select Drums (03), press K or M -> notice "Drums cannot transpose", badge stays -,
     drum hits stay unshifted.
   - Select SynthV1 (04, LV2) and External (05, MIDI out if hardware connected):
     * Transpose with M/K -> verify audible pitch shift applied once on playback & PLAY [L].
     * Also verify ROUTE/FX Page 3 (R -> 9 -> 9) exposes the TRANSPOSE card on Synth/LV2.
   - Held-note release ownership & live capture (OD-5.6):
     * On Chords (02, +3), press L (PLAY), hold A (sounds D#), keep holding while
       changing transpose or releasing -> verify zero stuck notes!
     * Tap 0 (DUB) or hold 0 (TAKE) while playing on a transposed track -> press Space,
       play notes, stop -> verify replay matches what was heard during capture AND stored
       notes in SEQ [Q] retain the original untransposed input pitch!

3. Add / Duplicate / Mute / Solo / Reorder / Delete & legacy v11 compatibility:
   - Open WP53_COPY (Ctrl+O -> 4 -> WP53_COPY -> Enter), press T:
     * 4 +ADD opens ADD TRACK chooser (Synth / Drums / LV2 / MIDI).
     * 5 DUP duplicates selected track (preserving transpose, patterns, state).
     * 6 MUT / 7 SLO toggle mute/solo dots live.
     * 8 ORD enters reorder mode (4 UP / 5 DN / 6 REN / 7 DEL / 8 DONE):
       move a track up/down, press 7 DEL -> Esc CANCEL preserves track;
       7 DEL -> Enter DO IT deletes track; Ctrl+Z undoes cleanly.
     * Save (Ctrl+S) -> verify v12 .0tr persists transpose across reopen.
   - Open LEGACY11 (Ctrl+O -> 4 -> LEGACY11 -> Enter):
     * Legacy v11 .ztrack opens cleanly with transpose defaulting to 0.
     * Toggle Dark/Light theme via U -> 4 THM and verify TRACKS [T] in both palettes.
""".encode("utf-8"),
    )

    checksums = []
    for path in sorted(dest.rglob("*")):
        if path.is_file():
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            rel = path.relative_to(dest).as_posix()
            checksums.append(f"{digest}  {rel}\n")
    write_new(dest / "SHA256SUMS", "".join(checksums).encode())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dest", nargs="?", default=".local/owner-tests/wp-5.3")
    args = parser.parse_args()
    make_fixtures(Path(args.dest))
    print(f"Staged WP 5.3 fixtures in {args.dest}")


if __name__ == "__main__":
    main()
