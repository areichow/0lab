#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$root"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -Isrc/app -Isrc/model -Isrc/view -Isrc/view/screens -Isrc/viewmodel -Ithird_party/miniacid \
    tests/wp513-theme.cpp \
    src/model/theme_palette.cpp \
    src/app/application_config.cpp \
    src/view/screens/track_canvas.cpp \
    src/view/screens/splash_canvas.cpp \
    -o "$scratch/wp513-theme"

"$scratch/wp513-theme" "$root/config/0lab.conf" "$scratch/work"
