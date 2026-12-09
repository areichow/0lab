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
read -r -a lv2_libs <<< "$(pkg-config --libs lilv-0)"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -fPIC -shared "${lv2_cflags[@]}" \
    tests/lv2-effect-fixture.c -o "$scratch/lv2/lv2-effect.lv2/fixture.so"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror tests/lv2-host.cpp \
    "$build/libzeroacid_lv2.a" "${lv2_libs[@]}" -pthread -o "$scratch/host"
LV2_PATH="$scratch/lv2:${LV2_PATH:-$HOME/.lv2:/usr/local/lib/lv2}" "$scratch/host" --effects
