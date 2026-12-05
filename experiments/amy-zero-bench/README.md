# AMY headless Zero benchmark

**Physical result, 2026-12-04:** the combined Juno and DX7 workload measured 555.46 µs at p99, 9.57% of the 5,804.99 µs block budget. The maximum was 1,438.89 µs; no blocks exceeded budget. This supports an interactive prototype, subject to audio-device and full-app scheduling verification. The complete physical results appear below.

Earlier on 2026-12-04, the identity probe could not connect. The exact AGENTS.md command failed locally with `Bad owner or permissions on /etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf`. With `-F /dev/null`, the sandbox could not resolve `zero`; an authorized network-sandbox escalation resolved it but returned `ssh: connect to host zero port 22: No route to host`. That earlier routing error did not establish a board hang. The subsequent physical session succeeded as documented below.

## Workload and measurement

The historical result used the original fixed-tempo scheduler from the benchmark milestone (runner source at `d8a05d7`, measured in `5312025`). The current benchmark caller uses musical ticks at the same default 120 BPM and 50% swing. Rebuilding at current HEAD uses the newer scheduler and produces a different binary.

The executable uses the actual `experiments/amy-live/adapter.c` and `phrase.c`, pinned AMY revision `d91a2b53ed25c3e56b4845a3a135067d3a0f45f1`, and the same configuration: 44,100 Hz, 256 stereo frames, 128 oscillators, one bus, Juno patch 1 with four voices and DX7 patch 129 with two voices; chorus, echo and reverb are disabled. Each workload begins in a fresh forked process. A is an eight-beat, two-bar progression of four-note chords, and B receives deterministic overlapping two-note live events. Chords and FM pairs each last three quarters of a beat and are retriggered every beat. Silence, A only, B only and both use the same scheduling path. Each case warms up for 512 blocks and measures 2,048 blocks (about 11.89 seconds of audio per case), unpaced/offline.

Each per-block `CLOCK_MONOTONIC` interval includes the synthetic B event scheduling, phrase event dispatch, ownership and phrase tick, AMY C message processing, and `amy_simple_fill_buffer` rendering. It includes the timestamp-call overhead. It excludes PCM inspection, statistics sorting, process startup, patch loading, warm-up and reporting. The output reports median (upper middle), nearest-rank p95 and p99, maximum, blocks over the 5,804.99 µs budget, and process peak RSS. Each child starts its own AMY runtime; RSS includes the whole child process, libraries and runtime, not just AMY. A/B event counts include warm-up. `A_max`/`B_max` and `*_full_blocks` measure host phrase ownership, not AMY's internal oscillator states. Nonzero PCM and repeat counts are checked, but they do not replace an audible assessment. The benchmark is compute headroom only; backend underruns, audio latency and full-app scheduling require a later audio-device trial.

## Workstation verification and build

From the repository root:

```sh
experiments/amy-zero-bench/build.sh .local/amy
build/amy-zero-bench/bench-host
experiments/amy-zero-bench/build.sh .local/amy \
  .cache/arm-gnu-toolchain-14.3.rel1-x86_64-aarch64-none-linux-gnu/bin/aarch64-none-linux-gnu-gcc \
  build/amy-zero-bench/amy-zero-bench static
sha256sum build/amy-zero-bench/amy-zero-bench
file build/amy-zero-bench/amy-zero-bench
```

Both builds use `-O3 -DNDEBUG -DAMY_NO_MINIAUDIO -DAMY_WAVETABLE`; the arm64 binary is statically linked with Arm GNU Toolchain 14.3.Rel1 GCC 14.3.1 (20250623), default AArch64 architecture settings. The artifact produced in this workstation session had SHA-256 `bceaef60513b229314e8f5773db5b21ce3f85ee3fa23248c9df53fc9a819c5b7` and `file` identified a statically linked AArch64 ELF for Linux 3.7.0. This binary was not executed on the Zero; byte identity must be rechecked when reproducing.

On the x86-64 workstation (Core i7-8650U, GCC 16.2.1), one local offline run gave these **host-only** results, in microseconds per block:

| Workload | median | p95 | p99 | max | over budget | peak RSS KiB | PCM RMS |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Silence | 4.58 | 4.65 | 4.67 | 10.02 | 0 | 2064 | 0.0 |
| Juno | 33.09 | 51.79 | 73.41 | 115.53 | 0 | 2372 | 2164.6 |
| DX7 | 19.02 | 19.83 | 25.08 | 49.21 | 0 | 2500 | 2834.5 |
| Both | 48.45 | 52.20 | 67.30 | 129.46 | 0 | 2500 | 3559.9 |

Each active part reached its configured four or two simultaneously owned notes for 1,548 measured blocks; in the combined run there were 120 A note-ons and 60 B note-ons including warm-up. The local waveform and ownership checks passed. These values are a functional check on the runner, not a CardputerZero benchmark.

## Once the board is reachable

Follow the incident guidance in [the earlier procedure](../../docs/performance-results/zero-keyboard-host/README.md): do not retry automatically after a lost connection or suspected stall, and record the first failing time and operation. Check that no other test is active. With the owner-authorized network access, run once:

```sh
experiments/amy-zero-bench/run-zero.sh build/amy-zero-bench/amy-zero-bench
```

The script has been syntax-checked locally, but **has not been tested on the board**. It uses one SSH connection, verifies `/dev/shm` is tmpfs, checks for named benchmark/test processes, requires APPLaunch to be active and records the complete process list and launcher status, boot ID, board model, previous-boot kernel journal and MMC topology, verifies the runner hash in tmpfs, and runs the four workloads sequentially with 25-second per-workload limits. It checks for new kernel warnings between workloads, records available CPU frequency, governor, thermal and throttling evidence before and after, and returns a single evidence archive. Named-process screening cannot prove that no differently named test is active; inspect the process list and coordinate before running. Missing kernel warning monitoring aborts the run. It leaves APPLaunch and the installed package alone, uses no keyboard injection or audio device, and has no retry. Phase markers include timestamps; save the first marker/error if anything hangs. A timeout cannot guarantee recovery from a kernel stall. The archive is written to `build/amy-zero-bench/zero-evidence.tar.gz` only after successful completion; an incomplete transfer remains `.partial` and the SSH diagnostics are in `attempt.log`.

For the combined workload calculate p99 budget use as `p99_us / 5804.99 * 100` and remaining headroom as `100 - use`; report maximum and over-budget blocks separately. Preserve the exact boot ID, binary hash, flags, workload output and throttling evidence with the result. Do not infer audio-device behavior from this offline run.

## Future sequencer design constraint

This benchmark intentionally retains the fixed-tempo phrase. A later sequencer must support editable tempo, a song-level swing default and a per-track override, where an explicit 50% means straight timing even if the song swings. Swing belongs to the sequencer track and survives instrument changes. Store note starts, note ends and track automation in musical time and derive deadlines from tempo and effective track swing; preserve chord simultaneity and exact bar and loop boundaries. Apply swing changes prospectively at the next swing-pair boundary without restarting transport. Track sounding notes explicitly so tempo or swing changes cannot lose releases, duplicate attacks or leave notes hanging. Live recording must invert the effective swing mapping so playback preserves performed timing.

Its deterministic tests must include two tracks playing sixteenths at 120 BPM: at 50% and 60%, the second sixteenth falls at 125 ms and 150 ms respectively, and both reunite at 250 ms before block rounding. Test changing the song default with one track inheriting and another overriding, and changing swing while a note crosses the loop boundary. These are future requirements, not claims about the fixed-tempo benchmark.

## Physical result: 2026-12-04

One session completed at 21:59 CST on Raspberry Pi Compute Module 0 Rev 1.0, boot `bb4d0f40-493b-49aa-8d97-dc9bd080a518`. The runner hash matched the SHA-256 above; `/dev/shm` was verified tmpfs and APPLaunch was active. No named test process was found and the recorded process list showed no other apparent benchmark. No new kernel warnings appeared between workloads. CPU temperature went from 44.546 to 45.084 °C, governor was `ondemand`, reported frequency was 1 GHz at both snapshots, and `vcgencmd` reported `throttled=0x0` at both snapshots. Frequency snapshots do not rule out transient changes.

| Workload | blocks | median µs | p95 µs | p99 µs | max µs | over budget | peak RSS KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Silence | 2048 | 30.10 | 33.33 | 39.43 | 58.18 | 0 | 896 |
| Juno | 2048 | 273.19 | 288.97 | 358.17 | 402.95 | 0 | 896 |
| DX7 | 2048 | 165.42 | 181.66 | 215.92 | 245.29 | 0 | 896 |
| Both | 2048 | 411.44 | 428.31 | 555.46 | 1438.89 | 0 | 896 |

Combined p99 is 9.57% of the 5804.99 µs budget, leaving 90.43% compute headroom; the maximum was 24.79% of budget. Both parts reached full configured ownership for 1548 measured blocks and output RMS was 3559.9. This supports proceeding to an interactive Zero prototype, subject to a later audio-device and full-app scheduling trial. The benchmark was offline and does not measure underruns or end-to-end latency. Evidence archive: `build/amy-zero-bench/zero-evidence.tar.gz`.
