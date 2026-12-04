# AMY host feasibility

From the repository root, on a Linux workstation with a C compiler and the local AMY checkout:

```sh
experiments/amy-host/run.sh .local/amy
```

This verifies AMY HEAD is `d91a2b53ed25c3e56b4845a3a135067d3a0f45f1` and that its `src` has no tracked or untracked modifications, builds `build/amy-host/amy-host`, runs audio checks and measurements, and writes `build/amy-host/reel.wav`. The normal ZeroAcid build has no dependency on AMY. AMY is compiled from its C sources with `-O3`, `AMY_WAVETABLE`, and `AMY_NO_MINIAUDIO`. The host supplies platform stubs and pulls PCM with `amy_simple_fill_buffer`; it opens no audio device or MIDI input, and does not use the AMY sequencer.

The stereo WAV has embedded cue labels: A alone at 0:00, B alone at 0:08.00, and both at 0:16.00 (each section is 1,378 blocks, about 8.00 s). A is built-in Juno patch 1, four voices, with notes 48/52/55 held. B starts with DX7 patch 129, two voices: overlapping 72, 76 and 79 exceed that limit, followed by release, synth-wide stop, patch 130, another note and stop. In the combined section a global all-notes reset occurs while A is held. Sections are separate fresh runtimes and all effects are disabled. Cue-aware editors show the labels; this timeline also labels ordinary players.

## Observations

On Linux 6.12.117 x86-64, Intel Core i7-8650U, the run produced the following. RMS values are in 16-bit sample units. Results and timings are printed each run and the executable fails if its audio checks fail.

- A's held RMS after B's patch change was 1669.7, and the combined output exactly matched the isolated A reference in that window (difference RMS 0). After B's synth-wide stop, B's residual was zero and combined again matched A exactly. The comparison establishes that A survived those operations and the earlier B overload, not merely that calls succeeded.
- With B's third overlapping note, the combined output differs from a two-note reference by RMS 1902.1. B was configured for two voices, so the third request exercises the allocation limit. This test does **not** independently identify which note was stolen or isolate the instant of stealing; the difference alone does not prove the victim. A remains audible in the subsequent isolated comparison.
- `S131072` is AMY's global `RESET_ALL_NOTES`. During the corresponding window A alone measured RMS 1763.2, but the combined render measured zero: global panic affects both parts. Use per-synth note-off for an isolated stop; do not treat global panic as part-local.
- The host submits events immediately before a block. For A, the requested frame was 5120 and the first nonzero PCM was frame 5145 (25 samples later); for B, requested and first nonzero frame were both 30720. This measures onset, including patch envelope and quantization to integer PCM, not AMY's internal event execution time. This prototype schedules only at block boundaries; it does not establish whether AMY's timestamped events can land within a block. At 44.1 kHz a 256-frame block is 5.805 ms.

For the render-only baseline, 128 oscillators are configured, with four voices per part and one bus; chorus, echo and reverb are disabled. The note counts 0/1/4/8 are requests distributed alternately to patches 1 and 129 (one note is A only; eight is four per part). After 16 setup blocks and 256 warm-up blocks, 2,000 consecutive blocks are timed with a monotonic clock; the FM patch can decay during this measurement. A representative run measured 4.92, 17.83, 41.90 and 74.80 microseconds per block respectively, versus a 5805 microsecond block duration. This is not a worst-case deadline measurement. Process peak RSS was 8524 KiB, including the executable, AMY allocations and four full comparison buffers; it is not AMY-only memory. Results vary with machine load and compiler.

Recommendation: **adopt AMY for further evaluation with constraints**: retain separate synth voice pools, budget oscillators and voices explicitly, use part-local stops, and reserve global panic for both parts. This workstation result supports two simultaneous parts but is not a device performance result. Before choosing it as the shipping first engine, measure on the physical Zero and separately verify steal victim and timestamped within-block behavior. The editor, project format, sampling UI, packaging, and AJR comparison are outside this prototype.
