#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
build="${1:-build/linux-x86-64/Debug}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
mkdir "$scratch/lv2"
cp -r tests/fixtures/lv2-effect.lv2 "$scratch/lv2/"
read -r -a lv2_cflags <<< "$(pkg-config --cflags lv2)"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fPIC -shared "${lv2_cflags[@]}" \
    tests/lv2-effect-fixture.c -o "$scratch/lv2/lv2-effect.lv2/fixture.so"
export ZEROACID_9W9_ASSETS="$PWD/third_party/schwung-9w9"
read -r -a lv2_libs <<< "$(pkg-config --libs lilv-0)"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -Isrc/model tests/track-fx.cpp \
    "$build/libzeroacid_model.a" "$build/libzeroacid_drums.a" "$build/libzeroacid_amy.a" \
    "$build/libschwung_6w6.a" "$build/libschwung_8w8.a" "$build/libschwung_9w9.a" \
    "$build/libminiacid_engine.a" "$build/libzeroacid_lv2.a" "${lv2_libs[@]}" -lm -pthread -o "$scratch/fx"
LV2_PATH="$scratch/lv2:${LV2_PATH:-$HOME/.lv2:/usr/local/lib/lv2}" "$scratch/fx" "$scratch"
