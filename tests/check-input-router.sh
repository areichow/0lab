#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic -Isrc/app \
    tests/input-router.cpp src/app/input_router.cpp -o "$scratch/input-router"
"$scratch/input-router"
