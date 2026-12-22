#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
build="${1:-build/linux-x86-64/Debug}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
export ZEROACID_9W9_ASSETS="$PWD/third_party/schwung-9w9"
read -r -a lv2_libs <<< "$(pkg-config --libs lilv-0)"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -Isrc/model -Isrc/platform \
    tests/external-io-midi.cpp "$build/lib0lab_platform.a" \
    "$build/lib0lab_model.a" "$build/libzeroacid_drums.a" "$build/libzeroacid_amy.a" \
    "$build/libschwung_6w6.a" "$build/libschwung_8w8.a" "$build/libschwung_9w9.a" \
    "$build/libzeroacid_lv2.a" "${lv2_libs[@]}" -lutil -lm -pthread -o "$scratch/extio"
"$scratch/extio"
