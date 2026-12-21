#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -Isrc/view -Isrc/view/screens -Isrc/viewmodel -Isrc/model \
    -Ithird_party/miniacid tests/track-canvas.cpp src/view/screens/track_canvas.cpp src/model/theme_palette.cpp -o "$scratch/canvas"
"$scratch/canvas"
