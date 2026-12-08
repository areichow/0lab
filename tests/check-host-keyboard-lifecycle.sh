#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the real desktop SDL Ctrl+Q path twice in isolated data directories.
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
source_root="${1:?revision source directory required}"
executable="${2:?desktop executable required}"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
"${CC:-cc}" -shared -fPIC "$root/tests/host-sdl-quit-inject.c" -o "$scratch/inject.so" -ldl
mkdir -p "$scratch/home" "$scratch/config" "$scratch/data"
for run in 1 2; do
  printf '[application]\ndark_mode=%s\n' "$((run - 1))" >"$scratch/home/.zeroacid.conf"
  (cd "$source_root" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    HOME="$scratch/home" XDG_CONFIG_HOME="$scratch/config" XDG_DATA_HOME="$scratch/data" \
    ZEROACID_9W9_ASSETS="$source_root/third_party/schwung-9w9" \
    LD_PRELOAD="$scratch/inject.so" timeout 20 "$executable" >"$scratch/$run.log" 2>&1)
  rg -q 'fixture: ctrl-q injected' "$scratch/$run.log"
  rg -Fq 'ZeroAcid v2 boot: SEQ [Q]' "$scratch/$run.log"
  rg -q 'LVGL app started at 320x170' "$scratch/$run.log"
  printf 'launch %s: SDL Ctrl+Q and exit status 0: pass\n' "$run"
done
(cd "$source_root" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy   HOME="$scratch/home" XDG_CONFIG_HOME="$scratch/config" XDG_DATA_HOME="$scratch/data"   ZEROACID_9W9_ASSETS="$source_root/third_party/schwung-9w9" ZEROACID_TEST_DIRTY_QUIT=1   LD_PRELOAD="$scratch/inject.so" timeout 20 "$executable" >"$scratch/dirty.log" 2>&1)
rg -Fq 'ZeroAcid v2 boot: SEQ [Q]' "$scratch/dirty.log"
rg -Fq 'fixture: dirty quit cancelled and retried; enter injected' "$scratch/dirty.log"
printf 'dirty session: held Esc, CANCEL, Ctrl+Q, DO IT and exit status 0: pass\n'
