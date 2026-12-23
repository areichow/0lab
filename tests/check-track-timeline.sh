#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
build=build/linux-x86-64/Debug
if (( $# )); then build=$1; fi
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
c++ -std=c++17 -Wall -Wextra -Isrc/model tests/track-timeline.cpp \
    "$build/lib0lab_model.a" "$build/libzeroacid_amy.a" -pthread -o "$scratch/test"
python3 tests/generate-wp516-fixtures.py --output "$scratch/fixtures"
"$scratch/test" "$scratch"
