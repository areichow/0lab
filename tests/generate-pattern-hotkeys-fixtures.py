#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate reproducible owner fixtures for SEQ/PAT Ctrl+D/Ctrl+H pattern hotkeys."""
import argparse
import hashlib
import os
from pathlib import Path
import re

REPO = Path(__file__).resolve().parents[1]
TEMPLATES = REPO / "assets/projects/templates"


def make_hotkey_project(groove_text: str) -> bytes:
    """Create a v14 polyphonic project with a 32-step pattern and sibling pattern."""
    text = groove_text.replace("ZEROACID TRACKS 12\n", "ZEROACID TRACKS 14\n", 1)
    text = re.sub(
        r"^(timeline [^\n]+\n)",
        r"\1keyboard 0 0 3\nmaster 0\n",
        text,
        count=1,
        flags=re.M,
    )
    text = text.replace("timeline 5 1 0\n", "timeline 5 0 0\n", 1)
    text = text.replace(
        'part 1 0 1 1 1 1 2 2 ""\n',
        'part 1 0 0 1 1 0 2 2 ""\n',
        1,
    )
    text = re.sub(
        r'^pattern 1 64 \d+ 0 "Bass 64"\ntiming 0 0\n(?:note [^\n]+\n)*',
        (
            'pattern 1 32 6 0 "Hotkey32"\n'
            "timing 0 0\n"
            "note 0 24000 43 95\n"
            "note 96000 48000 55 95\n"
            "note 192000 48000 60 100\n"
            "note 384000 48000 67 90\n"
            "note 480000 48000 72 90\n"
            "note 576000 48000 76 88\n"
        ),
        text,
        count=1,
        flags=re.M,
    )
    return text.encode("utf-8")


def write_file(path: Path, data: bytes, executable: bool = False) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    if executable:
        os.chmod(path, 0o755)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--output",
        type=Path,
        default=Path(".local/owner-tests/wp-5.7-hotkeys"),
        help="Target fixture directory",
    )
    args = parser.parse_args()
    dest = args.output.resolve()
    dest.mkdir(parents=True, exist_ok=True)

    groove = (TEMPLATES / "Groove.0tr").read_text()
    project = make_hotkey_project(groove)
    write_file(dest / "data/0lab/tracks/01HOTKEY.0tr", project)
    write_file(dest / "data/0lab/tracks/02HOTKEY.0tr", project)
    write_file(dest / "home/.0lab.conf", (REPO / "config/0lab.conf").read_bytes())

    launch_sh = """#!/usr/bin/env bash
set -euo pipefail
DIR="$(cd "$(dirname "$0")" && pwd)"
BIN="${OLAB_BIN:-/usr/bin/0lab}"

mkdir -p "$DIR/home" "$DIR/data/0lab/tracks"
export HOME="$DIR/home"
export ZEROACID_DATA_DIR="$DIR/data"

echo "Launching $BIN with isolated pattern-hotkey fixtures ($DIR)"
exec "$BIN" "$@"
"""
    write_file(dest / "launch.sh", launch_sh.encode("utf-8"), executable=True)

    readme = """WP 5.7 Pattern Hotkey Follow-up Owner Acceptance Fixtures
=========================================================

Isolated fixture directory (does not touch /home/rev/.0lab.conf or owner projects).

Included projects:
  - 01HOTKEY.0tr : v14 polyphonic project, Track 1 Bass opens PAT/SEQ pattern
                   `Hotkey32` (32 steps, 6 notes: 3 in the first half, 3 removed
                   by Halve). Sibling pattern `Turn 9` remains untouched.
  - 02HOTKEY.0tr : independent disposable copy for destructive testing.

Quick acceptance procedure on the Zero:
  1. Launch: ./launch.sh
  2. Open 01HOTKEY.0tr (O -> select 01HOTKEY.0tr -> Enter).
  3. SEQ [Q] Ctrl+D / Ctrl+H:
     - Press Ctrl+D: Hotkey32 becomes 64 steps with its notes duplicated in the
       second half, matching SEQ Tools > Double Pattern (2x). Press Ctrl+Z to
       undo and confirm the 32-step pattern returns.
     - Press Ctrl+H: verify the CANCEL / DO IT confirmation dialog shows target
       `Hotkey32 to 16 steps` and `3 notes, 0 points removed`; press Esc to
       cancel and confirm nothing changed. Press Ctrl+H then Enter to confirm,
       verify 16 steps, press Ctrl+Z to undo, then Ctrl+Y to redo and undo again.
     - Press V to enter scope, press Ctrl+D, and confirm the full 32-step pattern
       doubles to 64 steps (same full-pattern semantics as SEQ Tools), then
       press Esc and Ctrl+Z.
  4. PAT [P] Ctrl+D / Ctrl+H:
     - Press P, then Ctrl+D / Ctrl+H / Esc / Ctrl+H + Enter / Ctrl+Z / Ctrl+Y and
       confirm the same results and confirmation disclosure as SEQ Tools.
  5. Isolation:
     - Open SEQ Tools (8), verify Ctrl+D/Ctrl+H are ignored; Esc closes.
     - Press T (TRACKS) and verify Ctrl+D/Ctrl+H are ignored.
     - Open 02HOTKEY.0tr as a disposable copy for destructive checks.
"""
    write_file(dest / "README.txt", readme.encode("utf-8"))

    files = sorted(p for p in dest.rglob("*") if p.is_file() and p.name != "SHA256SUMS")
    sums = [
        f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(dest).as_posix()}\n"
        for path in files
    ]
    write_file(dest / "SHA256SUMS", "".join(sums).encode("utf-8"))
    print(f"Generated pattern-hotkey owner fixtures in {dest} ({len(files)} files)")


if __name__ == "__main__":
    main()
