#!/usr/bin/env bash
# One SSH session, no retry. Do not run if another test is in progress.
set -euo pipefail
binary=${1:-build/amy-zero-bench/amy-zero-bench}
out=build/amy-zero-bench
[ -x "$binary" ] && [ "$(basename "$binary")" = amy-zero-bench ] || { echo 'Expected executable named amy-zero-bench' >&2; exit 1; }
mkdir -p "$out"
dir=$(dirname "$binary")
(cd "$dir" && sha256sum amy-zero-bench > SHA256SUMS)
remote=$(cat <<'REMOTE'
set -eu
phase() { printf '%s %s\n' "$(date -Ins)" "$*" >&2; }
phase 'preflight: identifying board and checking tmpfs and active tests'
[ "$(uname -m)" = aarch64 ] || { echo 'wrong architecture' >&2; exit 1; }
[ "$(findmnt -n -o FSTYPE -T /dev/shm)" = tmpfs ] || { echo '/dev/shm is not tmpfs' >&2; exit 1; }
if ps -eo comm= | grep -Eq '^(amy-zero-bench|perf|stress|stress-ng|zeroacid-test)$'; then echo 'active benchmark/test process found; aborting' >&2; exit 1; fi
phase 'checking APPLaunch remains active'
systemctl --user is-active --quiet APPLaunch.service || { echo 'APPLaunch is not active; aborting without changing it' >&2; exit 1; }
scratch=$(mktemp -d /dev/shm/zero-amy.XXXXXXXX)
phase "scratch=$scratch; collecting boot, process and launcher information"
{
 date -Ins; id; hostname; uname -a
 printf 'board: '; tr '\000' '\n' < /proc/device-tree/model || true
 printf 'boot_id: '; cat /proc/sys/kernel/random/boot_id
 findmnt -T "$scratch"; ps -eo pid,comm,args
 printf 'APPLaunch service: '; systemctl --user is-active APPLaunch.service || true
} > "$scratch/report.txt" 2>&1
phase 'saving previous-boot journal, boot list and MMC topology'
set +e
timeout 10 journalctl -k -b -1 -o short-precise --no-pager > "$scratch/previous-kernel.txt" 2> "$scratch/previous-kernel.err"; prior=$?
if [ "$prior" -eq 124 ]; then echo 'previous-boot journal timed out; aborting' >&2; exit 1; fi
timeout 10 journalctl --list-boots --no-pager > "$scratch/boots.txt" 2> "$scratch/boots.err"; boots=$?
if [ "$boots" -eq 124 ]; then echo 'boot-list operation timed out; aborting' >&2; exit 1; fi
set -e
printf 'previous_kernel_exit=%s boots_exit=%s\n' "$prior" "$boots" >> "$scratch/report.txt"
for path in /sys/class/mmc_host /sys/bus/mmc/devices; do ls -l "$path" >> "$scratch/mmc-topology.txt" 2>&1 || true; done
phase 'capturing kernel warning cursor'
cursor=$(timeout 10 journalctl -k -n 0 -q --show-cursor --no-pager | sed -n 's/^-- cursor: //p')
[ -n "$cursor" ] || { echo 'kernel warning monitoring unavailable; aborting' >&2; exit 1; }
phase 'receiving and hashing runner in tmpfs'
tar -xf - -C "$scratch"
(cd "$scratch" && sha256sum -c SHA256SUMS) >> "$scratch/report.txt"
snapshot() {
  printf '\n%s\n' "$1" >> "$scratch/report.txt"
  for f in /sys/class/thermal/thermal_zone*/temp /sys/class/thermal/thermal_zone*/type /sys/devices/system/cpu/cpufreq/policy*/scaling_cur_freq /sys/devices/system/cpu/cpufreq/policy*/scaling_governor /sys/devices/system/cpu/cpufreq/policy*/stats/time_in_state; do
    [ -r "$f" ] || continue; printf '%s: ' "$f" >> "$scratch/report.txt"; cat "$f" >> "$scratch/report.txt"
  done
  if command -v vcgencmd >/dev/null 2>&1; then vcgencmd get_throttled >> "$scratch/report.txt" 2>&1 || true; else echo 'vcgencmd unavailable' >> "$scratch/report.txt"; fi
}
check_warnings() {
  timeout 10 journalctl -k --after-cursor "$cursor" -p warning -q --no-pager -o short-precise > "$scratch/new-warnings.txt"
  [ ! -s "$scratch/new-warnings.txt" ] || { echo 'new kernel warnings; aborting' >&2; cat "$scratch/new-warnings.txt" >&2; exit 1; }
}
snapshot before
check_warnings
for workload in silence juno dx7 both; do
  phase "running $workload (offline, bounded by 25 seconds)"
  timeout -k 2 25 "$scratch/amy-zero-bench" "$workload" >> "$scratch/report.txt"
  phase "checking kernel warnings after $workload"
  check_warnings
done
snapshot after
phase 'returning one evidence archive'
tar -czf - -C "$scratch" report.txt previous-kernel.txt previous-kernel.err boots.txt boots.err mmc-topology.txt new-warnings.txt SHA256SUMS
phase 'done'
REMOTE
)
echo "$(date -Ins) connecting once; no automatic retry" >&2
tar -C "$dir" -cf - amy-zero-bench SHA256SUMS | timeout -k 2 120 ssh -F /dev/null -o BatchMode=yes -o StrictHostKeyChecking=yes -o ConnectTimeout=5 rev@zero "$remote" > "$out/zero-evidence.tar.gz.partial" 2> >(tee "$out/attempt.log" >&2)
mv "$out/zero-evidence.tar.gz.partial" "$out/zero-evidence.tar.gz"
echo "Saved $out/zero-evidence.tar.gz" >&2
