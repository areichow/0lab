#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Convert a TTF/OTF font family into the C bitmap asset used by 0lab's canvas
# and LVGL notice text. Run from anywhere in the repository:
#   ./tools/generate-fonts.sh /path/to/font.ttf
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
exec python3 "$root/tools/generate_fonts.py" "$@"
