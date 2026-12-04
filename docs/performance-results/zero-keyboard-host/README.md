# Keyboard investigation: host checks and incident review

No device connection or device test was made for this milestone. The existing
[four physical cutoff captures](../zero-key-discrete-20261204/README.md) remain
unchanged.

## Incident evidence

Times are local CST on 2026-12-04. The journal listed boot
`1f769634a5ef4f78a3b31143ac1d8765` from 15:40:47 until the last recorded event
at 17:27:24. An earlier fixture verification in this same boot also
encountered an SSH banner timeout after four screenshots; its exact first-failure
time is not preserved. The launcher was subsequently restored. The later retry armed its user recovery timer at 17:23:52 and launched
the candidate test unit at 17:25:06. The first observed failure was an SSH
banner timeout when the runner tried to list its first screenshot; its exact
failure timestamp was not retained. The session transcript records the root
SSH session breaking at 17:26:19, but that is not necessarily the time of the
first failed SSH request.

At 17:27:24 the kernel reported `kworker/1:0` (PID 11194) blocked for more
than 120 seconds; this was also the last recorded event in that boot. The
preserved transcript includes the stack: `mmc_rescan` → `mmc_sd_detect` →
`mmc_get_card` → `__mmc_claim_host` → scheduling. It indicates a wait to claim
an MMC host; it does not identify which controller or card, or why the host
was unavailable. The incident README retained only the warning summary, not
the full stack. The next boot, `3c18963e04e043c7a367f48c22f716b0`, began at
17:28:49 according to `uptime -s`; the journal's first entry was 17:29:01.
The recorded timer was armed but its execution was not observed. The hardware
watchdog was configured on the next boot, but the reset cause is unknown. The
timing alone does not establish an SD-card fault, watchdog reset, or app defect.

When the owner later permits read-only device work, first save the complete
previous-boot kernel journal (`journalctl -k -b -1 -o short-precise`) and boot
list, plus the current MMC host/device topology under `/sys/class/mmc_host` and
`/sys/bus/mmc/devices`. Record missing journal data explicitly. Correlate any
controller/device identifiers actually present before drawing conclusions; do
not run a stress test as evidence collection.

## Host fixture results

Source archives were made with `git archive cb11cbe` and `git archive d2d9c9f`.
Both were configured as desktop Debug builds against the same local LVGL source
and built with the same workstation toolchain. The only source difference
between these revisions is the `!USE_DESKTOP` LVGL sleep callback, which is
excluded in these desktop builds. Thus this comparison tests shared behavior,
not the candidate's embedded sleep path.

| Shared UI check | Control stopped | Candidate stopped | Control started | Candidate started |
| --- | --- | --- | --- | --- |
| Alt+M UI event selects output card; plain Z UI event changes volume | Pass | Pass | Pass | Pass |
| One D event and four explicitly marked repeat events; each cutoff step, then 200 ms without events | Pass | Pass | Pass | Pass |
| Mute key and eight explicitly marked repeat events; state checked after every event | Pass | Pass | Pass | Pass |
| Help open and close; dialog context checked at both checkpoints | Pass | Pass | Pass | Pass |
| First kick cell Enter twice; engine state checked after each | Pass | Pass | Pass | Pass |

`tests/host-keyboard-shared.cpp` calls `MiniAcidDisplay::handleEvent` directly.
The started mode starts the default engine but does not render the busy scene
or run audio callbacks. It does not exercise the native keyboard route, actual
modifier release, repeat scheduling, or input after physical key release.
The one-shot check counts state after each synthetic repeat event, not physical
transitions under a timed hold. These are shared UI checks, not complete host
keyboard qualification.

Separately, `tests/check-host-keyboard-lifecycle.sh` starts each actual desktop
executable twice with SDL dummy video/audio, injects Ctrl+Q through SDL's event
polling route, and requires a started-app log, an injection marker and exit
status 0 on each launch. Both launches passed for both revisions. It tests the
desktop SDL → `ShortcutController` → quit path and process relaunch; it does
not test the evdev route or screen restoration beyond successful startup. The
host environment had no
`/dev/uinput` or `/dev/input`, and its configured X display was unavailable;
these are not evidence that native release or timed-hold handling passed.

Reproduce from the repository root (the archive directories must be empty):

```sh
mkdir -p /tmp/zero-host-cb /tmp/zero-host-d2
git archive cb11cbe | tar -x -C /tmp/zero-host-cb
git archive d2d9c9f | tar -x -C /tmp/zero-host-d2
for src in /tmp/zero-host-cb /tmp/zero-host-d2; do
  cmake -S "$src" -B "$src/build" -G 'Ninja Multi-Config' -DUSE_DESKTOP=ON \
    -DFETCHCONTENT_SOURCE_DIR_LVGL="$PWD/.cache/linux-x86_64-deps/lvgl-src" \
    -DFETCHCONTENT_FULLY_DISCONNECTED=ON
  cmake --build "$src/build" --config Debug --target zeroacid -j 4
  bash tests/check-host-keyboard-shared.sh "$src" "$src/build"
  bash tests/check-host-keyboard-lifecycle.sh "$src" "$src/build/Debug/zeroacid"
done
```

## Proposed later physical smoke (not authorized or run here)

Only after the owner decides the device is ready: precheck boot ID, kernel
warnings, active tests, installed hash, and launcher state. Verify the chosen
scratch directory is actually tmpfs with `findmnt -T` before using it; keep all
small temporary data and observations there. Start one persistent connection or
a device-local bounded schedule, use a disposable home and the fixed busy scene,
start the virtual evdev keyboard before the app, and stop the launcher once.
Use a narrow opt-in observer identically applied to both builds, or a validated
rendered checkpoint method, to record compact values and transition counts.

For each build in one short stopped/playing session: verify the transport state,
a navigation chord followed by an ordinary unmodified edit, a drum-cell toggle
and reversal, an adjustment hold with a stable post-release value, and a held
one-shot with every transition counted. Check help open/close and quit/relaunch.
Reset the scene between builds; save expected and observed checkpoints and the
binary hashes locally, then retrieve the small artifact bundle once. Restore the
launcher to its initial state once, on normal exit. Stop the schedule on any new
kernel warning or lost connection; do not automatically retry. A device-side
bounded cleanup timer can stop an abandoned process but cannot guarantee recovery
from a kernel stall. Preserve the existing cutoff evidence rather than taking a
screenshot after every key.

The missing real input-route modifier release and hold tests, the committed
physical runner verification, and evidence about the device hang remain open.
The host checks cannot establish the embedded sleep callback's keyboard
correctness; a release decision remains blocked on a safe physical qualification
and disposition of the unexplained device hang.
