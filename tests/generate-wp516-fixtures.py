#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable FILES assets and Standard MIDI Files for WP 5.16."""
import argparse
import hashlib
from pathlib import Path
import runpy
import struct

WP56 = runpy.run_path(str(Path(__file__).with_name("generate-wp56-fixtures.py")))
DIVISION = 480


def vlq(value):
    out = [value & 127]
    while value > 127:
        value >>= 7
        out.append(128 | (value & 127))
    return bytes(reversed(out))


def track(name, notes, end, extra=()):
    title = name.encode("ascii")
    events = [(0, b"\xff\x03" + vlq(len(title)) + title), *extra]
    for start, stop, pitch in notes:
        events += [(start, bytes((0x90, pitch, 96))), (stop, bytes((0x80, pitch, 0)))]
    previous = 0
    data = bytearray()
    for tick, event in sorted(events, key=lambda pair: pair[0]):
        data += vlq(tick - previous) + event
        previous = tick
    data += vlq(end - previous) + b"\xff\x2f\x00"
    return b"MTrk" + struct.pack(">I", len(data)) + data


def midi(*tracks):
    return b"MThd" + struct.pack(">IHHH", 6, int(len(tracks) > 1), len(tracks), DIVISION) + b"".join(tracks)


def midi_files(pattern_steps=4096):
    split = pattern_steps * (DIVISION // 4)
    return {
        "01-SHORT.mid": midi(track("Lead", [(121, 361, 60)], 1440),
                             track("Answer", [(781, 1321, 64)], 1440)),
        "02-ODD.midi": midi(track("Seven eighths", [(360, 720, 67), (1560, 1920, 69)], 3120, [
            (0, b"\xff\x58\x04\x03\x02\x18\x08"),
            (0, b"\xff\x51\x03\x09\x27\xc0"),
            (1440, b"\xff\x58\x04\x07\x03\x18\x08"),
            (1440, b"\xff\x51\x03\x07\xa1\x20"),
            (1560, b"\xb0\x40\x7f"),
            (2100, b"\xb0\x40\x00"),
        ])),
        "03-LONG.mid": midi(track("Held and late", [
            (split - 60, split + 30, 60),
            (split * 2 + 60, split * 2 + 150, 64),
        ], split * 2 + 360), track("Early only", [(120, 360, 67)], split * 2 + 360)),
        "04-BROKEN.mid": midi(track("Truncated", [(0, 120, 60)], 240))[:-2],
        "05-NINE.mid": midi(*[
            track("Conductor" if i == 0 else f"Source {i + 1}", [] if i == 0 else
                  [(i * 30, i * 30 + 180, 36 if i == 2 else 60 + i)], 960)
            for i in range(9)
        ]),
        "06-EMPTY.mid": midi(track("Silence", [], 960)),
    }


def stage(root, pattern_steps=4096):
    WP56["stage"](root)
    folder = root / "data/0lab/midi"
    folder.mkdir()
    for name, content in midi_files(pattern_steps).items():
        (folder / name).write_bytes(content)
    browse = root / "home/BROWSE"
    browse.mkdir()
    (browse / "00unsupported.txt").write_text("Test unsupported-file handling.\n")
    (browse / "01-ODD.mid").write_bytes((folder / "02-ODD.midi").read_bytes())
    (browse / "02-OVERLAP.mid").write_bytes(midi(track("Overlapping D4", [
        (120, 720, 62), (600, 960, 62),
    ], 1200)))
    (root / "home/.0lab.conf").write_text("[application]\ntheme=default\n[external]\nmidi_in=no\n")
    (root / "launch.sh").write_text("""#!/bin/sh
set -eu
fixture=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
export HOME="$fixture/home" XDG_DATA_HOME="$fixture/data" XDG_CONFIG_HOME="$fixture/config"
export ZEROACID_DATA_DIR="$fixture/data"
exec "${OLAB_BIN:-/usr/bin/0lab}" "$@"
""")
    (root / "README.txt").write_text(f"""WP 5.16 owner acceptance for 0lab 0.3.0-rev79

Run ./launch.sh. It uses disposable projects, recordings, MIDI files and the
built-in Default theme. Press Ctrl+O and Enter to load 01GROOVE. Confirm the
PROJECTS selection outline is bright, Tab makes the list selection bright,
and MIDI's scrollbar moves as you scroll past five files. Press U for SETUP.

1. Open BROWSE/02-OVERLAP.mid with ALL and select One Track. Verify the default
   is New MIDI track. Import, then check TRACKS for one additional MIDI
   track and PAT for its new pattern with both overlapping notes. Undo once.
   O, focus the tabs and select MIDI. Load 01-SHORT. Select One Track, choose
   existing track 1 with C, and leave both sources checked. Enter to review, then
   Esc back to the mapping and Esc again to cancel. Confirm PAT is unchanged.
   Repeat and commit. Inspect the new pattern in PAT and the two separately
   timed notes in SEQ. The first begins just after step 2 and the second
   between steps 7 and 8. Undo and redo during playback with Ctrl+Z and Ctrl+Y.
2. Load 02-ODD using MIDI or ALL. Review the 100→120 BPM and 3/4→7/8 markers
   and the omitted CC messages. Check that project tempo and SONG are intact.
3. Load 03-LONG in Multiple Tracks mode. Set the first source to track 1 and
   the second to track 2 with Z/C. The import adds three aligned windows
   ({pattern_steps}, {pattern_steps}, 3 steps) to each track. Use consecutive
   PAT chain entries or SONG sections and listen through the first split:
   the held note continues without a fresh attack and releases in window 2.
   Track 2's last two windows are silent. Save As LONG and reopen it.
4. Try 04-BROKEN and check for a readable parse error. Reopen the original
   three-track 01GROOVE without saving edits to it. Full Import 05-NINE.
   TRACKS now has nine tracks, six new External MIDI tracks with no output
   port. The metadata-only first source occupies track 1. Save As NINE,
   reopen and inspect the pattern banks and untouched arrangement.
5. Duplicate 04DELETE, any template, 02DELETE.wav and 04-BROKEN.mid with key
   7. Confirm Esc, same-name collisions and successful copies leave source
   bytes intact. Template copies are in data/0lab/midi and open via ALL.
   Use RENAME (6) on a disposable user file and verify D has no effect.
   Backspace on a disposable copy opens CANCEL / DO IT. Check both outcomes.
6. ALL (8) starts at home. Open BROWSE with the navigation keys and Enter.
   Select 00unsupported.txt and verify the toast keeps you in BROWSE. Select
   01-ODD.mid and cancel the import. Esc restores FILES selection and pane.
   Reopen ALL and check it remembers BROWSE. Check . and .. navigation.
7. In WAV, LOAD and Enter toggle audition. Check Esc, switching rows/tabs,
   leaving FILES and starting transport also stop it.
""")
    manifest = root / "SHA256SUMS"
    manifest.write_text("".join(
        f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n"
        for path in sorted(root.rglob("*")) if path.is_file() and path != manifest
    ))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pattern-steps", type=int, default=4096)
    args = parser.parse_args()
    stage(args.output, args.pattern_steps)
