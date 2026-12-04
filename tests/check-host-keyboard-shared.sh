#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run shared headless UI assertions against a configured source/build pair.
set -euo pipefail
fixture_root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
source_root="${1:?revision source directory required}"
build="${2:?revision build directory required}"
lvgl="${LVGL_SOURCE:-$fixture_root/.cache/linux-x86_64-deps/lvgl-src}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
"${CXX:-c++}" -std=c++17 -DLV_CONF_SKIP -I"$lvgl" -I"$source_root/src/app" -I"$source_root/src/platform" \
  -I"$source_root/third_party/miniacid" -I"$source_root/third_party/miniacid/src/ui" \
  -I"$source_root/third_party/miniacid/src/dsp" -I"$source_root/third_party/schwung-6w6/src/dsp" \
  -I"$source_root/third_party/schwung-8w8/src/dsp" -I"$source_root/third_party/schwung-9w9/src/dsp" \
  "$fixture_root/tests/host-keyboard-shared.cpp" "$build/Debug"/lib{zeroacid_view,miniacid_engine,schwung_6w6,schwung_8w8,schwung_9w9}.a \
  -o "$scratch/fixture"
export ZEROACID_9W9_ASSETS="$source_root/third_party/schwung-9w9"
for mode in stopped playing; do
  printf '%s\n' "mode: $mode"
  "$scratch/fixture" "$mode"
done
