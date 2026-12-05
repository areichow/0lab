# AMY live desktop prototype

From the repository root, with SDL2 and FreeType development packages, a C compiler, and the pinned AMY checkout:

```sh
experiments/amy-live/build.sh .local/amy
build/amy-live/amy-live
```

The build verifies AMY revision `d91a2b53ed25c3e56b4845a3a135067d3a0f45f1` and a clean AMY `src`, then builds the separate executable and runs input and AMY edge-case regressions. It does not modify the shipping build. The UI uses `/usr/share/fonts/noto/NotoSansMono-Regular.ttf`; set `AMY_LIVE_FONT` to another monospaced TrueType font if unavailable. SDL selects the normal desktop audio output. Live monitoring starts immediately; transport controls the in-memory phrase.

The screen displays the current MIDI note for each chromatic binding. From the selected octave's C, the physical key positions are `Z X C V B N M , . /` followed by `Q W E R T Y U I O P`. Use **1/2** for part A/B, **up/down** for octave, **Space** to stop the selected part, **Escape** for global panic, and close the window to quit. A is Juno patch 1 with four voices; B is DX7 patch 129 with two voices. The same physical key cannot start another note until released. Desktop keyboard hardware can have its own key rollover limits.

Use **F1** to arm a new take, **Enter** to start or stop playback, and **Backspace** to clear the take. Arming clears the previous take; the first A note starts recording immediately at bar 1 beat 1. The screen shows armed, recording, playing or stopped, plus bar and beat. A take is fixed at two bars of 4/4 at 120 BPM. After four seconds it starts looping automatically. There is no overdub or persistence. Notes on B are monitored live and are not recorded. Up to 128 notes are retained; the screen reports any dropped notes.

A 30-second audition: select A, press F1, then hold Z, B and comma for a C major chord. Release them, play a few more notes, and let the take complete its two bars. When the chord returns, select B with 2 and play a melody over it. Press Space to stop B while A continues. Press Enter to stop the loop, Enter to restart it, then Escape for panic. Backspace clears the take.

The phrase and clock are independent of SDL and AMY. They store part, pitch, start and duration in frames relative to beat one; one beat is 22,050 frames. Events are rendered at the first block boundary **at or after** their ideal frame. Each loop uses `origin + cycle * 176400`, so the non-multiple-of-256 loop length cannot accumulate drift. The audio callback scans a bounded maximum of 128 notes twice per block. Recorded durations are clamped to at least one block and at most one loop; a note held longer is recorded as a full-loop note. If a key remains held at the first wrap, its live ownership continues while the next pass acquires sequencer ownership, so the sound continues without an extra attack; releasing that key cannot cut off the loop. A later note held across the wrap retains its measured duration, capped at one loop.

Live and sequenced notes sharing a part and pitch have shared ownership: an attack goes to AMY when the first owner starts, and a release only when the last owner ends. Thus overlapping same-pitch notes are legato rather than individually retriggered. At a boundary, sequenced releases are processed before new attacks. If multiple physical keys record the same pitch, releases close pending recorded notes in first-in, first-out order. Part stop releases both live and sequenced ownership for that part; later phrase events may play it again. Transport stop releases sequencer ownership but leaves live keys alone. Panic and focus loss release everything and stop transport while retaining the take; Enter can restart it. Clear also stops the phrase and removes it.

The UI owns physical keys and remembers part and MIDI note on each initial key-down; repeats are ignored. The SDL callback owns AMY mutation and the clock. UI events enter a 128-entry queue protected by the SDL device lock. If full, queued input is discarded, held keys are cleared, and global panic is queued so a lost release cannot leave a note ringing. The held display shows physical keys, which may include a note already stolen by AMY. Effects are disabled. The callback renders directly; there is no host PCM queue whose starvation can be counted. Callback deadline overruns are reported, but SDL/backend underruns are not exposed.

## Verification

`build.sh` runs the input regressions, AMY stealing and timestamp probes, and a deterministic 100-loop phrase trace. The trace checks simultaneous chord starts, lengths, a note crossing the wrap, release/retrigger at the same boundary, same-pitch live/sequence ownership, recording through a wrap, transport cleanup and panic recovery. Its maximum dispatch error was 254 frames (the bound is 255); ideal loop boundaries are calculated afresh rather than accumulated.

To exercise the actual SDL callback and compare a phrase-only capture with one containing live B:

```sh
python3 experiments/amy-live/check_pcm.py
ffplay -f s16le -ar 44100 -ac 2 build/amy-live/phrase.raw
```

The two dummy-driver runs render identical recorded A phrases, with B added in one. A representative check measured zero RMS after the initial keys were released, 1359 RMS for A on the next loop, and 2714 RMS difference when B was added. This is PCM evidence for playback and layering, not a human listening test. The test prints callback deadline, queue overflow and capture error counts. PCM is buffered in memory during callbacks and written only after closing the device. The workstation audio server was inaccessible from the sandbox; the owner has already confirmed audible polyphony in the prior prototype, but this new phrase has not been auditioned by the agent. The original offline fixture remains `experiments/amy-host/run.sh .local/amy`.

## Edge cases

The build's `probe` initializes the two-voice FM part and queries AMY's allocator. Notes 72, 76 and 79 receive voices 4, 5 and 4: 79 steals the oldest, 72. The stolen note's release returns no voice; releasing 79 returns voice 4. A separate PCM comparison renders the three notes twice with and without the release of 72: samples in the replacement window are identical and have nonzero energy (89051634090 in the recorded run). This confirms the replacement continues audibly after release of the displaced key.

The timestamp probe runs each patch in a fresh runtime, submits a C `amy_event` at the current AMY clock and at offsets of 1, 2, 3, 4 and 5 ms, and compares first nonzero samples against that patch's own block-start event. At the tested block boundary, Juno patch 1's baseline was sample 16 and DX7 patch 129's was sample 0. Every offset produced an onset 256 samples later than its respective baseline. The timestamp field is in integer milliseconds, and the tested synth events are executed at block boundaries: one block is approximately 5.805 ms. The live host deliberately uses that resolution. This result does not claim anything about PCM-specific sample offsets or other block sizes.
