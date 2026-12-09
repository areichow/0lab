#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
build="${1:-build/linux-x86-64/Debug}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
read -r -a lv2_libs <<< "$(pkg-config --libs lilv-0)"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror tests/track-fx.cpp \
    "$build/libzeroacid_model.a" "$build/libzeroacid_drums.a" "$build/libzeroacid_amy.a" \
    "$build/libschwung_6w6.a" "$build/libschwung_8w8.a" "$build/libschwung_9w9.a" \
    "$build/libminiacid_engine.a" "$build/libzeroacid_lv2.a" "${lv2_libs[@]}" -lm -pthread -o "$scratch/fx"
"$scratch/fx"
