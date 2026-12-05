#!/usr/bin/env bash
set -euo pipefail
mode=${1:---interactive}
case "$mode" in --interactive|--smoke|--startup-test|--trial) ;; *) echo 'usage: run.sh [--interactive|--smoke|--startup-test|--trial]' >&2; exit 2 ;; esac
bin=build/amy-zero-live/amy-zero-live
[ -x "$bin" ] || { echo 'Build first: experiments/amy-zero-live/build.sh .local/amy' >&2; exit 1; }
(cd "$(dirname "$bin")" && sha256sum amy-zero-live > SHA256SUMS)
remote=$(cat <<'REMOTE'
set -eu
phase(){ printf '%s %s\n' "$(date -Ins)" "$*" >&2; }
phase 'preflight identity, tmpfs and active tests'
[ "$(uname -m)" = aarch64 ] && [ "$(findmnt -n -o FSTYPE -T /dev/shm)" = tmpfs ]
if ps -eo comm= | grep -Eq '^(amy-zero-live|amy-zero-bench|perf|stress|stress-ng|zeroacid-test)$'; then echo 'another test is active' >&2; exit 1; fi
systemctl --user is-active --quiet APPLaunch.service || { echo 'APPLaunch not active; no change made' >&2; exit 1; }
scratch=$(mktemp -d /dev/shm/amy-zero-live.XXXXXXXX)
phase "staging in $scratch"
tar -xf - -C "$scratch"
(cd "$scratch" && sha256sum -c SHA256SUMS) >&2
cursor=$(timeout 10 journalctl -k -n 0 -q --show-cursor --no-pager | sed -n 's/^-- cursor: //p')
[ -n "$cursor" ] || { echo 'kernel warning monitoring unavailable' >&2; exit 1; }
export XDG_RUNTIME_DIR="/run/user/$(id -u)" PULSE_SERVER="unix:/run/user/$(id -u)/pulse/native"
{ date -Ins; uname -a; cat /proc/sys/kernel/random/boot_id; printf 'default_sink='; pactl get-default-sink || true; } > "$scratch/result.txt" 2>&1
restore(){ phase 'restoring APPLaunch'; systemctl --user start APPLaunch.service || true; systemctl --user is-active APPLaunch.service >&2 || true; }
trap restore EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
phase 'stopping APPLaunch for framebuffer and input'
systemctl --user stop APPLaunch.service
case MODE_PLACEHOLDER in --trial) runs="--smoke --startup-test" ;; --smoke|--startup-test) runs=MODE_PLACEHOLDER ;; *) runs=--interactive ;; esac
for run in $runs; do
  phase "running prototype $run"
  case "$run" in --smoke|--startup-test) duration=20 ;; *) duration=900 ;; esac
  timeout -k 2 "$duration" "$scratch/amy-zero-live" "$run" >> "$scratch/result.txt" 2>&1 &
  runner=$!
  while kill -0 "$runner" 2>/dev/null; do
    sleep 1
    if ! timeout 10 journalctl -k --after-cursor "$cursor" -p warning -q --no-pager -o short-precise > "$scratch/warnings.txt"; then
      phase 'kernel warning check failed; stopping prototype'; kill "$runner" 2>/dev/null || true; wait "$runner" 2>/dev/null || true; exit 1
    fi
    if [ -s "$scratch/warnings.txt" ]; then
      phase 'new kernel warning; stopping prototype'; cat "$scratch/warnings.txt" >&2; kill "$runner" 2>/dev/null || true; wait "$runner" 2>/dev/null || true; exit 1
    fi
  done
  set +e
  wait "$runner"; rc=$?
  set -e
  phase "prototype $run exited status $rc; checking kernel warnings"
  timeout 10 journalctl -k --after-cursor "$cursor" -p warning -q --no-pager -o short-precise > "$scratch/warnings.txt"
  if [ -s "$scratch/warnings.txt" ]; then cat "$scratch/warnings.txt" >&2; exit 1; fi
  [ "$rc" -eq 0 ] || { cat "$scratch/result.txt"; exit "$rc"; }
done
cat "$scratch/result.txt"
[ "$rc" -eq 0 ] || exit "$rc"
REMOTE
)
remote=${remote//MODE_PLACEHOLDER/$mode}
echo "$(date -Ins) connecting once; no retry" >&2
tar -C "$(dirname "$bin")" -cf - amy-zero-live SHA256SUMS | timeout -k 2 960 ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=yes -o ConnectTimeout=5 rev@zero "$remote"
