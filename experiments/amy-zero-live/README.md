# AMY on the physical Zero

Build the standalone arm64 executable from the repository root using the pinned `.local/amy` checkout, `.cache/miniaudio-src`, BSP sysroot and cross compiler already used by the project:

```sh
experiments/amy-zero-live/build.sh .local/amy
```

It verifies AMY revision `d91a2b53ed25c3e56b4845a3a135067d3a0f45f1`. The executable uses the existing AMY adapter, phrase clock and ownership, with a separate fbdev screen, raw evdev keyboard reader and miniaudio PulseAudio output. It does not modify the shipping build or installed package. The ARM ELF is dynamically linked to libc and libm and loads the PulseAudio backend at runtime.

From the workstation, stage and start the interactive instrument with this command (it re-stages after tmpfs is cleared):

```sh
experiments/amy-zero-live/run.sh --interactive
```

The single SSH session verifies `/dev/shm` is tmpfs, checks for named tests, confirms APPLaunch is active, stages and verifies the binary, stops APPLaunch, and restores it after quit. It polls for kernel warnings during and after the run, uses a 15-minute interactive bound and does not retry on failure. Process-name screening cannot find every possible test; coordinate before starting. Connection loss or a kernel stall can prevent restoration; the owner may need to restore APPLaunch with `ssh rev@zero 'systemctl --user start APPLaunch.service'`. The script records phase times and returns a small report after the run.

The screen shows part, octave, state, bar and beat. The pitched order is `Z X C V B N M Q W E R T Y U I O P`, starting at C of the selected octave. Number keys **1/2** select part, **3/4** change octave, **5** arms record, **6** toggles transport, **7** clears, **8** stops the part, **9** panics, and **0** panics and quits back to APPLaunch. On the inspected device the keyboard was `tca8418c` at `/dev/input/event3`; it is discovered by name because the event number can change. Physical key events and rollover are not yet verified.

For a 30-second audition: press 1, then 5; hold **Z–B–Q** for the proposed C-major chord and release it. Play additional A notes, wait for the two-bar loop to return, press 2, and play B over A. Press 8 to stop B, 6 to stop the loop, and 0 to quit. Verify that all three Z–B–Q presses and releases register and that all chord tones sound: keyboard rollover requires physical fingers and ears. A note held through the recording boundary retains live ownership; sequenced and live notes sharing a pitch release only when both owners are done. The fixed 120 BPM phrase is unchanged; the future musical-time, tempo and per-track swing requirements are preserved in the [benchmark handoff](../amy-zero-bench/README.md).

## Physical trial, 2026-12-04

Binary SHA-256 `15d01e64a08f819359a0521188a4990180c4f51ffe21cf41b4a2743662225a6d`, boot `bb4d0f40-493b-49aa-8d97-dc9bd080a518`. One bounded session staged in verified tmpfs with no named competing test, stopped APPLaunch once and verified it active after restoration. No new kernel warnings were reported by the checks after each trial run. The smoke used the real framebuffer, discovered keyboard, phrase scheduler, AMY renderer and audio backend, but injected key events **directly into the mapper**; it did not test physical evdev delivery. It idled, recorded and released two four-note A chords, let the first return, layered two B notes, stopped B and quit. The separate startup test exercised the normal no-script path for two seconds.

The PulseAudio-compatible PipeWire default sink was `alsa_output.platform-sound.stereo-fallback`. The backend reported 44,100 Hz, two channels, internal period 256 frames and three internal periods; this is separate from the 256-frame AMY block. The negotiated backend buffer size and independent backend underrun count were not exposed by this prototype. It renders directly in the callback, so no application delivery queue or missing-frame counter exists. No input latency or physical key-to-speaker latency was measured.

The smoke reported 1,211 callbacks, 1,211 rendered blocks, 310,016 frames, 142,894 nonzero output frames, including 10,473 in the returning-loop window and 11,005 in the layer window. Maximum measured render-block interval was 793.13 µs; maximum entire callback interval was 804.22 µs, including mutex acquisition and rendering. There were zero input queue overflows. Process peak RSS was 4,776 KiB; user and system CPU time were 0.249 s and 0.631 s over about 7.35 s wall time (roughly 12% of one core). These are maxima and totals, not percentile measurements or proof of no backend underruns. Startup reported 348 callbacks, zero nonzero frames and 4,908 KiB peak RSS. The output callback PCM checks establish delivery to the backend callback, not audible speaker output.

Reproduce the scripted and startup device checks with `experiments/amy-zero-live/run.sh --trial`. Workstation key regressions can be built and run with:

```sh
cc -std=c11 -Wall -Wextra -Werror -Iexperiments/amy-live experiments/amy-zero-live/keys.c experiments/amy-live/input.c experiments/amy-zero-live/test_keys.c -o /tmp/amy-zero-keys-test && /tmp/amy-zero-keys-test
```

The existing `build/amy-live/test-input`, `test-phrase` and `probe` also passed. The 100-loop trace reported maximum dispatch error of 254 frames. Human listening, physical keyboard event delivery and chord rollover remain open.

A second `--trial` at 22:15 CST verified the final launcher with warning polling enabled. Smoke again passed with 1,211 callbacks, 10,473 returning-loop and 11,005 layer nonzero frames, maximum render 809.07 µs, maximum callback 819.85 µs, zero queue overflows, 4,896 KiB peak RSS and 0.808 s combined CPU time. Startup passed with 349 callbacks. No new warnings were reported and APPLaunch was active after restoration. This repeat was also scripted rather than physical-key or human-listening verification; its transcript is `build/amy-zero-live/final-trial.txt`.
