#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate reproducible isolated hardware acceptance fixtures for WP 5.13."""
import argparse
import hashlib
import os
from pathlib import Path
import runpy
import shutil

REPO = Path(__file__).resolve().parents[1]
WORKFLOW = runpy.run_path(str(REPO / "tests/check-polyphonic.py"))


def write_file(path: Path, data: bytes, executable: bool = False) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    if executable:
        os.chmod(path, 0o755)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="Target fixture directory")
    args = parser.parse_args()
    dest = args.output.resolve()
    dest.mkdir(parents=True, exist_ok=True)

    factory_conf = (REPO / "config/0lab.conf").read_text()
    dark_block = WORKFLOW["extract_theme_example"]("dark")
    light_block = WORKFLOW["extract_theme_example"]("light")

    custom_block = (
        dark_block
        .replace("bg=#0F131A", "bg = #101A28")
        .replace("panel=#171D27", "panel = #18263A")
        .replace("peach=#F4A27E", "peach = #FF8844")
        .replace("cyan=#22D3EE", "cyan = #44E5FF")
        .replace("white=#FFFFFF", "white = #FFF0A0")
        .replace("splashWaveInk=#000000", "splashWaveInk = #112233")
        .replace("toastPanel=#232632", "toastPanel = #2A1E3D")
    )

    configs = {
        "default.conf": factory_conf,
        "user-dark.conf": (
            "# WP 5.13 parity profile: copied Default (dark) [theme] block\n"
            "[application]\n"
            "theme=user\n\n"
            + dark_block
        ),
        "user-light.conf": (
            "# WP 5.13 Legacy Light User theme profile\n"
            "[application]\n"
            "theme=user\n\n"
            + light_block
        ),
        "user-custom.conf": (
            "# WP 5.13 visibly customized User theme profile (includes spaces around '=')\n"
            "[application]\n"
            "theme=user\n\n"
            + custom_block
        ),
        "user-invalid.conf": (
            "# WP 5.13 invalid/partial [theme] fallback profile\n"
            "[application]\n"
            "theme=user\n"
            "[external]\n"
            "midi_learn_all_channels=yes\n"
            "[hotkeys]\n"
            "global.system_mute=Ctrl+Alt+M\n\n"
            "[theme]\n"
            "bg = #123456\n"
            "panel=#654321\n"
            "# Remaining 41 keys intentionally omitted to verify atomic fallback to Default\n"
        ),
        "legacy-dark-mode.conf": (
            "# WP 5.13 upgrade compatibility profile: obsolete dark_mode=no ignored\n"
            "[application]\n"
            "dark_mode=no\n"
        ),
    }

    for name, content in configs.items():
        write_file(dest / "configs" / name, content.encode("utf-8"))

    # Seed initial isolated home/.0lab.conf with Legacy Light User theme (ready for toggle/discard/save tests).
    write_file(dest / "home/.0lab.conf", configs["user-light.conf"].encode("utf-8"))

    # Representative project for canvas, SEQ/PAT/AUTO/MIXER/SONG, and overlay comparisons.
    groove = (REPO / "assets/projects/templates/Groove.0tr").read_bytes()
    write_file(dest / "data/0lab/tracks/01THEME.0tr", groove)

    launch_sh = """#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Isolated WP 5.13 hardware acceptance launcher (never touches ~/.0lab.conf or user projects).
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")" && pwd)"
BIN="${OLAB_BIN:-/usr/bin/0lab}"

usage() {
    cat <<'EOF'
Usage: ./launch.sh [--profile NAME | --list]

Profiles (copy into isolated home/.0lab.conf before launching):
  default          Factory defaults (commented # theme=default -> built-in dark)
  user-dark        Copied Example 1 Default (dark) [theme] block (parity check)
  user-light       Copied Example 2 Legacy Light [theme] block (default initial profile)
  user-custom      Visibly customized [theme] block (spaces around '=', custom toast/bg)
  user-invalid     Incomplete [theme] block + valid external/hotkey settings (fallback check)
  legacy           Obsolete [application] dark_mode=no (ignored -> Default dark)

Run without --profile to relaunch using the current isolated home/.0lab.conf
(preserving saved SETUP changes across restarts).
EOF
}

profile=""
while [ $# -gt 0 ]; do
    case "$1" in
        --list|-h|--help)
            usage
            exit 0
            ;;
        --profile)
            shift
            profile="${1:?missing profile name}"
            ;;
        *)
            profile="$1"
            ;;
    esac
    shift
done

mkdir -p "$ROOT/home" "$ROOT/config" "$ROOT/data" "$ROOT/cache"
if [ -n "$profile" ]; then
    case "$profile" in
        legacy) src="$ROOT/configs/legacy-dark-mode.conf" ;;
        *) src="$ROOT/configs/${profile}.conf" ;;
    esac
    if [ ! -f "$src" ]; then
        echo "Unknown profile: $profile" >&2
        usage >&2
        exit 2
    fi
    cp "$src" "$ROOT/home/.0lab.conf"
    echo "Loaded WP 5.13 profile: $profile -> $ROOT/home/.0lab.conf"
elif [ ! -f "$ROOT/home/.0lab.conf" ]; then
    cp "$ROOT/configs/user-light.conf" "$ROOT/home/.0lab.conf"
fi

exec env \
    HOME="$ROOT/home" \
    XDG_CONFIG_HOME="$ROOT/config" \
    XDG_DATA_HOME="$ROOT/data" \
    XDG_CACHE_HOME="$ROOT/cache" \
    "$BIN"
"""
    write_file(dest / "launch.sh", launch_sh.encode("utf-8"), executable=True)

    readme = """WP 5.13 Hardware Acceptance Fixtures (Isolated)
===============================================

All runs isolate HOME, XDG_CONFIG_HOME, XDG_DATA_HOME, and XDG_CACHE_HOME
inside this directory so your main ~/.0lab.conf and projects are never touched.

Suggested Zero acceptance walkthrough:
1. Immediate redraw, discard, and save/restart (Legacy Light User):
   ./launch.sh --profile user-light
   - Open 01THEME (Ctrl+O) and inspect SEQ/MIXER/PLAY/TIME/Help (Fn+H / F1) in Legacy Light.
   - Press U (SETUP): verify row 0 shows "THEME  User".
   - Press 4 (THM) or Z/C/Enter -> immediate redraw to Default (dark) with UNSAVED badge.
   - Press 8 (RST) -> immediate redraw back to Legacy Light (SAVED badge).
   - Press 4 (THM) to switch to Default, press 7 (SAV) or Ctrl+S -> verify "Saved ~/.0lab.conf".
   - Hold Esc (>=700ms) to quit, then relaunch with ./launch.sh (no --profile) -> verify Default persists,
     and verify the [theme] block inside home/.0lab.conf was preserved intact.
   - Press U -> 4 (THM) back to User -> 7 (SAV) -> quit and relaunch ./launch.sh -> verify Legacy Light persists.

2. Visual parity for copied Default (dark) example:
   ./launch.sh --profile default
   - Inspect splash, 01THEME SEQ/MIXER/HELP, and volume/mute toast (Fn+A).
   ./launch.sh --profile user-dark
   - Confirm identical appearance to built-in Default across splash, track canvas, overlays, and toasts
     (only SETUP row 0 reads "User" instead of "Default").

3. Visibly customized theme:
   ./launch.sh --profile user-custom
   - Confirm custom navy canvas/splash, orange/bright-cyan accents, and purple toast background (Fn+A).

4. Fallback and preservation on invalid [theme]:
   ./launch.sh --profile user-invalid
   - Confirm full Default dark palette (no partial merge), SETUP Row 0 reads "User (Default)",
     SETUP Row 2 surfaces the fallback reason ("Theme fallback: missing card (+40)"),
     LRN CH shows "All Ch" (other valid settings still active), and Ctrl+Alt+M triggers Mute toast.
   - Press 7 (SAV) in SETUP and verify home/.0lab.conf retains theme=user and the original broken [theme] text.

5. Obsolete dark_mode ignored:
   ./launch.sh --profile legacy
   - Confirm dark_mode=no is ignored and 0lab launches in Default dark.
"""
    write_file(dest / "README.txt", readme.encode("utf-8"))

    # Generate SHA256SUMS deterministically for all fixture files.
    files = sorted(p for p in dest.rglob("*") if p.is_file() and p.name != "SHA256SUMS")
    sums = []
    for p in files:
        digest = hashlib.sha256(p.read_bytes()).hexdigest()
        rel = p.relative_to(dest).as_posix()
        sums.append(f"{digest}  {rel}\n")
    write_file(dest / "SHA256SUMS", "".join(sums).encode("utf-8"))
    print(f"Generated WP 5.13 fixtures ({len(files)} files) in {dest}")


if __name__ == "__main__":
    main()
