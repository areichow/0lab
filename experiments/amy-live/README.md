# AMY live desktop prototype

From the repository root, with SDL2 and FreeType development packages, a C compiler, and the pinned AMY checkout:

```sh
experiments/amy-live/build.sh .local/amy
build/amy-live/amy-live
```

The build verifies AMY revision `d91a2b53ed25c3e56b4845a3a135067d3a0f45f1` and a clean AMY `src`, then builds the separate executable and runs input and AMY edge-case regressions. It does not modify the shipping build. The UI uses `/usr/share/fonts/noto/NotoSansMono-Regular.ttf`; set `AMY_LIVE_FONT` to another monospaced TrueType font if unavailable. SDL selects the normal desktop audio output. Live monitoring starts immediately; transport controls the in-memory phrase.

The screen displays the current MIDI note for each chromatic binding. From the selected octave's C, the physical key positions are `Z X C V B N M , . /` followed by `Q W E R T Y U I O P`. Use **1/2** for part A/B, **up/down** for octave, **Space** to stop the selected part, **Escape** for global panic, and close the window to quit. A is Juno patch 1 with four voices; B is DX7 patch 129 with two voices. The same physical key cannot start another note until released. Desktop keyboard hardware can have its own key rollover limits.

**F1** arms the selected track and replaces its take. **Backspace** clears the selected track. **Enter** controls transport. The first note starts an empty song. With a phrase already playing, a newly armed track records from the next two-bar downbeat. Arm one track at a time. Tracks A and B retain their phrases independently until cleared, replaced, or the app exits. The desktop UI uses the default 120 BPM and straight timing. The Zero UI exposes tempo and swing edits.

The shared clock stores notes in musical ticks at 96,000 ticks per quarter note. Each ideal event dispatches at the first 256-frame boundary at or after its deadline. Loop positions use the absolute musical timeline. Each note has separate live and sequenced ownership and a sequenced release retains its musical endpoint through tempo and swing edits. Same-pitch overlap sounds legato until the last owner releases. Transport stop releases sequence owners, part stop releases the selected part until its next scheduled attack, and panic stops transport and releases both parts while keeping their phrases. See the Zero guide for the timing map and controls.

## Verification

`build.sh` runs the input regressions, AMY stealing and timestamp probes, and a deterministic 100-loop phrase trace. The trace checks simultaneous chord starts, lengths, a held note crossing the wrap through swing and tempo edits, same-pitch live/sequence ownership, a second-track take, inverse-mapped recording, transport cleanup and panic. Its maximum dispatch error was 254 frames (the bound is 255); ideal loop boundaries are calculated afresh rather than accumulated.

To exercise the actual SDL callback and compare a phrase-only capture with one containing live B:

```sh
python3 experiments/amy-live/check_pcm.py
ffplay -f s16le -ar 44100 -ac 2 build/amy-live/phrase.raw
```

The two dummy-driver runs render identical recorded A phrases, with B added in one. A representative check measured zero RMS after the initial keys were released, 1359 RMS for A on the next loop, and 2714 RMS difference when B was added. This is PCM evidence for playback and layering, not a human listening test. The test prints callback deadline, queue overflow and capture error counts. PCM is buffered in memory during callbacks and written only after closing the device. The workstation audio server was inaccessible from the sandbox; the owner has already confirmed audible polyphony in the prior prototype, but this new phrase has not been auditioned by the agent. The original offline fixture remains `experiments/amy-host/run.sh .local/amy`.

## Edge cases

The build's `probe` initializes the two-voice FM part and queries AMY's allocator. Notes 72, 76 and 79 receive voices 4, 5 and 4: 79 steals the oldest, 72. The stolen note's release returns no voice; releasing 79 returns voice 4. A separate PCM comparison renders the three notes twice with and without the release of 72: samples in the replacement window are identical and have nonzero energy (89051634090 in the recorded run). This confirms the replacement continues audibly after release of the displaced key.

The timestamp probe runs each patch in a fresh runtime, submits a C `amy_event` at the current AMY clock and at offsets of 1, 2, 3, 4 and 5 ms, and compares first nonzero samples against that patch's own block-start event. At the tested block boundary, Juno patch 1's baseline was sample 16 and DX7 patch 129's was sample 0. Every offset produced an onset 256 samples later than its respective baseline. The timestamp field is in integer milliseconds, and the tested synth events are executed at block boundaries: one block is approximately 5.805 ms. The live host deliberately uses that resolution. This result does not claim anything about PCM-specific sample offsets or other block sizes.
