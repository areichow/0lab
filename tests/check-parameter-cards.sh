#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
build="${1:-$root/build/linux-x86-64}"
lvgl="${LVGL_SOURCE:-$root/.cache/linux-x86_64-deps/lvgl-src}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
cmake --build "$build" --config Debug
export ZEROACID_9W9_ASSETS="$root/third_party/schwung-9w9"
"${CXX:-c++}" -std=c++17 -DLV_CONF_SKIP -I"$lvgl" -I"$root/src/app" -I"$root/src/platform" \
  -I"$root/third_party/miniacid" -I"$root/third_party/miniacid/src/ui" \
  -I"$root/third_party/miniacid/src/dsp" -I"$root/third_party/schwung-6w6/src/dsp" \
  -I"$root/third_party/schwung-8w8/src/dsp" -I"$root/third_party/schwung-9w9/src/dsp" \
  "$root/tests/parameter-cards.cpp" "$build/Debug"/lib{0lab_view,miniacid_engine,schwung_6w6,schwung_8w8,schwung_9w9}.a \
  -o "$scratch/test"
"$scratch/test"
