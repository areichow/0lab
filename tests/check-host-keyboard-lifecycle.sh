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
write_theme_conf() {
  local mode="$1" dest="$2"
  if [ "$mode" = "1" ]; then
    printf '[application]\ntheme=default\n' >"$dest"
  else
    python3 -c 'import runpy, sys; m = runpy.run_path(sys.argv[1]); open(sys.argv[2], "w").write("[application]\ntheme=user\n\n" + m["extract_theme_example"]("light"))' \
      "$root/tests/check-polyphonic.py" "$dest"
  fi
}
for run in 1 2; do
  write_theme_conf "$((run - 1))" "$scratch/home/.0lab.conf"
  (cd "$source_root" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    HOME="$scratch/home" XDG_CONFIG_HOME="$scratch/config" XDG_DATA_HOME="$scratch/data" \
    ZEROACID_9W9_ASSETS="$source_root/third_party/schwung-9w9" \
    LD_PRELOAD="$scratch/inject.so" timeout 20 "$executable" >"$scratch/$run.log" 2>&1)
  rg -q 'fixture: ctrl-q injected' "$scratch/$run.log"
  rg -Fq '0lab boot: SEQ [Q]' "$scratch/$run.log"
  rg -q 'LVGL app started at 320x170' "$scratch/$run.log"
  printf 'launch %s: SDL Ctrl+Q and exit status 0: pass\n' "$run"
done
(cd "$source_root" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy   HOME="$scratch/home" XDG_CONFIG_HOME="$scratch/config" XDG_DATA_HOME="$scratch/data"   ZEROACID_9W9_ASSETS="$source_root/third_party/schwung-9w9" ZEROACID_TEST_DIRTY_QUIT=1   LD_PRELOAD="$scratch/inject.so" timeout 20 "$executable" >"$scratch/dirty.log" 2>&1)
rg -Fq '0lab boot: SEQ [Q]' "$scratch/dirty.log"
rg -Fq 'fixture: dirty quit cancelled and retried; enter injected' "$scratch/dirty.log"
printf 'dirty session: held Esc, CANCEL, Ctrl+Q, DO IT and exit status 0: pass\n'

for mode in 0 1; do
  data="$scratch/home-flow-$mode"
  mkdir -p "$data"
  write_theme_conf "$mode" "$scratch/home/.0lab.conf"
  (cd "$source_root" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    HOME="$scratch/home" XDG_CONFIG_HOME="$scratch/config" XDG_DATA_HOME="$data" \
    ZEROACID_9W9_ASSETS="$source_root/third_party/schwung-9w9" ZEROACID_TEST_HOME=1 \
    LD_PRELOAD="$scratch/inject.so" timeout 20 "$executable" >"$scratch/home-flow-$mode.log" 2>&1)
  project="$data/0lab/tracks/PHASE3.0tr"
  rg -q '^pattern [0-9]+ 32 [0-9]+ [0-9]+ "Fill"$' "$project"
  rg -q '^note 0 48000 48 100$' "$project"
  rg -q '^point 0 ' "$project"
  rg -q '^chain [0-9]+ 2$' "$project"
  test "$(rg -c '^note 0 1 ' "$project")" -eq 2
  printf 'theme %s: keyboard edits saved mono slide/accent, automation, pattern bank, chain and drum hits: pass\n' "$mode"
done
