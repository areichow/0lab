#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$root"
build="${1:-build/linux-x86-64/Debug}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
read -r -a lv2_libs <<< "$(pkg-config --libs lilv-0)"
mkdir "$scratch/lv2"
cp -r tests/fixtures/lv2-effect.lv2 "$scratch/lv2/"
read -r -a lv2_cflags <<< "$(pkg-config --cflags lv2)"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fPIC -shared "${lv2_cflags[@]}" \
    tests/lv2-effect-fixture.c -o "$scratch/lv2/lv2-effect.lv2/fixture.so"
export LV2_PATH="$scratch/lv2${LV2_PATH:+:$LV2_PATH}"
export ZEROACID_9W9_ASSETS="$root/third_party/schwung-9w9"
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Isrc/model -Ithird_party/miniacid/src/dsp -Ithird_party/miniacid \
    -Ithird_party/schwung-6w6/src/dsp -Ithird_party/schwung-8w8/src/dsp -Ithird_party/schwung-9w9/src/dsp \
    tests/polyphonic-engine.cpp "$build/lib0lab_model.a" "$build/libzeroacid_drums.a" \
    "$build/libzeroacid_amy.a" "$build/libschwung_6w6.a" "$build/libschwung_8w8.a" \
    "$build/libschwung_9w9.a" "$build/libminiacid_engine.a" "$build/libzeroacid_lv2.a" "${lv2_libs[@]}" -lm -pthread -o "$scratch/engine"
"$scratch/engine" "$scratch"
"${CXX:-c++}" -std=c++17 -O2 -Wall -Wextra -Isrc/model -Ithird_party/miniacid/src/dsp -Ithird_party/miniacid \
    -Ithird_party/schwung-6w6/src/dsp -Ithird_party/schwung-8w8/src/dsp -Ithird_party/schwung-9w9/src/dsp \
    tests/polyphonic-parameters.cpp "$build/lib0lab_model.a" "$build/libzeroacid_drums.a" \
    "$build/libzeroacid_amy.a" "$build/libschwung_6w6.a" "$build/libschwung_8w8.a" \
    "$build/libschwung_9w9.a" "$build/libminiacid_engine.a" "$build/libzeroacid_lv2.a" "${lv2_libs[@]}" -lm -pthread -o "$scratch/parameters"
"$scratch/parameters" "$scratch" "${@:2}"
cmp "$scratch/PARAMS.zpoly" "$scratch/PARAMS_REOPEN.zpoly"
if (( $# == 3 )); then
    cp "$scratch/filter-sweep.zpoly" assets/projects/filter-sweep.zpoly
fi
