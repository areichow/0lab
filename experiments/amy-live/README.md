# AMY live desktop prototype

From the repository root, with SDL2 and FreeType development packages, a C compiler, and the pinned AMY checkout:

```sh
experiments/amy-live/build.sh .local/amy
build/amy-live/amy-live
```

The build verifies AMY revision `d91a2b53ed25c3e56b4845a3a135067d3a0f45f1` and a clean AMY `src`, then builds the separate executable and runs input and AMY edge-case regressions. It does not modify the shipping build. The UI uses `/usr/share/fonts/noto/NotoSansMono-Regular.ttf`; set `AMY_LIVE_FONT` to another monospaced TrueType font if unavailable. SDL selects the normal desktop audio output. Start playing immediately; there is no transport.

The screen displays the current MIDI note for each chromatic binding. From the selected octave's C, the physical key positions are `Z X C V B N M , . /` followed by `Q W E R T Y U I O P`. Use **1/2** for part A/B, **up/down** for octave, **Space** to stop the selected part, **Escape** for global panic, and close the window to quit. A is Juno patch 1 with four voices; B is DX7 patch 129 with two voices. The same physical key cannot start another note until released. Desktop keyboard hardware can have its own key rollover limits.

A 30-second audition: hold Z, B and comma on A to form a C major chord; keep them held, select B with 2, play and release Q and E, press Space to stop B, then release the original A keys. Select A again, play another chord, and press Escape for global panic. Switch parts and octaves while keys are down to verify their releases still address their original notes. Focus loss sends panic and clears the held-key display.

The UI owns physical key bindings and records part and MIDI note on each initial key-down; repeats are ignored. The SDL callback owns runtime mutations and renders 256-frame stereo PCM blocks at 44.1 kHz through the host adapter. UI events enter a 128-entry queue protected by the SDL device lock. If full, queued input is discarded, the UI clears all held keys, and a global panic is queued; this sacrifices pending notes rather than losing a release and leaving it ringing. The display shows physically held keys, which can include a note already stolen by AMY. Effects are disabled. Note events are dispatched at render block boundaries, not sample-accurately. SDL callback counters are printed at shutdown. The callback renders directly, so there is no separate host PCM queue whose starvation can be counted; deadline overruns are measured, but SDL/backend underruns are not exposed by this prototype.

## Edge cases

The build's `probe` initializes the two-voice FM part and queries AMY's allocator. Notes 72, 76 and 79 receive voices 4, 5 and 4: 79 steals the oldest, 72. The stolen note's release returns no voice; releasing 79 returns voice 4. A separate PCM comparison renders the three notes twice with and without the release of 72: samples in the replacement window are identical and have nonzero energy (89051634090 in the recorded run). This confirms the replacement continues audibly after release of the displaced key.

The timestamp probe runs each patch in a fresh runtime, submits a C `amy_event` at the current AMY clock and at offsets of 1, 2, 3, 4 and 5 ms, and compares first nonzero samples against that patch's own block-start event. At the tested block boundary, Juno patch 1's baseline was sample 16 and DX7 patch 129's was sample 0. Every offset produced an onset 256 samples later than its respective baseline. The timestamp field is in integer milliseconds, and the tested synth events are executed at block boundaries: one block is approximately 5.805 ms. The live host deliberately uses that resolution. This result does not claim anything about PCM-specific sample offsets or other block sizes.

## Workstation verification

On the workstation (Linux x86-64, Core i7-8650U), the PulseAudio connection was unavailable in the sandbox. The actual SDL callback was exercised with SDL's dummy backend for approximately 11 seconds of retriggered A and B notes, capturing its output:

```sh
SDL_AUDIODRIVER=dummy build/amy-live/amy-live --capture-test build/amy-live/capture.raw
ffplay -f s16le -ar 44100 -ac 2 build/amy-live/capture.raw
```

The run reported 1,924 callbacks, zero callback deadline overruns, and zero input queue overflows. The capture contained nonzero PCM (peak 5695, RMS about 1570 in 16-bit units). These counters do not prove a hardware sink had no underruns. The UI was also opened with SDL's dummy video and audio drivers. The original offline checks remain available through `experiments/amy-host/run.sh .local/amy`. No physical Zero was used.
