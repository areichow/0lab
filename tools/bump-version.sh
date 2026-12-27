#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Bump or set the canonical semantic version across CMakeLists.txt,
# app-builder.json, src/view/screens/splash_canvas.h, and README.md.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

die() {
  printf 'Error: %s\n' "$*" >&2
  exit 1
}

usage() {
  cat <<'EOF'
Usage: ./tools/bump-version.sh [patch|minor|major|point|point-point|<X.Y.Z>] [options]

Updates the canonical 0lab semantic version in:
  - CMakeLists.txt
  - app-builder.json
  - src/view/screens/splash_canvas.h
  - README.md

Arguments:
  patch, point-point   Increment Z in X.Y.Z (default, e.g. 0.3.1 -> 0.3.2)
  minor, point         Increment Y and reset Z (e.g. 0.3.1 -> 0.4.0)
  major                Increment X and reset Y.Z (e.g. 0.3.1 -> 1.0.0)
  <X.Y.Z>              Set an explicit semantic version (e.g. 0.3.1)

Options:
  --show               Print the current version and exit
  --dry-run            Print the computed version without modifying files
  -h, --help           Show this help text
EOF
}

ACTION="patch"
ACTION_SET=false
SHOW_ONLY=false
DRY_RUN=false

while (($# > 0)); do
  case "$1" in
    --show|--current)
      SHOW_ONLY=true
      shift
      ;;
    --dry-run)
      DRY_RUN=true
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    -*)
      die "Unknown option: $1 (try --help)"
      ;;
    *)
      if [[ "$ACTION_SET" == true ]]; then
        die "Unexpected extra argument: $1"
      fi
      ACTION="$1"
      ACTION_SET=true
      shift
      ;;
  esac
done

command -v python3 >/dev/null 2>&1 || die "Required command not found: python3"

python3 - "$ROOT" "$ACTION" "$SHOW_ONLY" "$DRY_RUN" <<'PY'
import re
import sys
from pathlib import Path

root = Path(sys.argv[1])
action = sys.argv[2]
show_only = sys.argv[3] == "true"
dry_run = sys.argv[4] == "true"

cmake_path = root / "CMakeLists.txt"
manifest_path = root / "app-builder.json"
splash_path = root / "src/view/screens/splash_canvas.h"
readme_path = root / "README.md"

cmake_text = cmake_path.read_text(encoding="utf-8")
m = re.search(r'(project\(\s*0lab\s+VERSION\s+)(\d+)\.(\d+)\.(\d+)(\b)', cmake_text)
if not m:
    sys.exit("Error: Could not parse project(0lab VERSION X.Y.Z ...) in CMakeLists.txt")

major, minor, patch = int(m.group(2)), int(m.group(3)), int(m.group(4))
current = f"{major}.{minor}.{patch}"

if show_only:
    print(current)
    sys.exit(0)

if action in ("patch", "point-point"):
    new_version = f"{major}.{minor}.{patch + 1}"
elif action in ("minor", "point"):
    new_version = f"{major}.{minor + 1}.0"
elif action == "major":
    new_version = f"{major + 1}.0.0"
elif re.fullmatch(r"\d+\.\d+\.\d+", action):
    new_version = action
else:
    sys.exit(f"Error: Invalid bump target '{action}'. Use patch, minor, major, or X.Y.Z.")

if dry_run:
    print(new_version)
    sys.exit(0)

def replace_exact(path: Path, pattern: str, repl: str, required: bool = True) -> None:
    text = path.read_text(encoding="utf-8")
    updated, count = re.subn(pattern, repl, text, count=1, flags=re.MULTILINE)
    if count == 0:
        if required:
            sys.exit(f"Error: Expected version pattern not found in {path}")
        return
    if updated != text:
        path.write_text(updated, encoding="utf-8")

replace_exact(
    cmake_path,
    r'(project\(\s*0lab\s+VERSION\s+)\d+\.\d+\.\d+(\b)',
    rf'\g<1>{new_version}\g<2>',
)
replace_exact(
    manifest_path,
    r'("version"\s*:\s*")\d+\.\d+\.\d+(")',
    rf'\g<1>{new_version}\g<2>',
)
replace_exact(
    splash_path,
    r'(#define\s+APP_VERSION\s+")\d+\.\d+\.\d+(")',
    rf'\g<1>{new_version}\g<2>',
    required=False,
)
replace_exact(
    readme_path,
    r'(The current (?:test )?build is \*\*)[^*]+(\*\*\.)',
    rf'\g<1>{new_version}\g<2>',
    required=False,
)

print(f"{current} -> {new_version}")
PY
