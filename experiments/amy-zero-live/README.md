# AMY Lab on the Zero

AMY Lab 0.2.0 runs as a separate user app under `~/.local/opt/amy-lab/`. Build and install from the workstation using the pinned AMY checkout, cached miniaudio, CardputerZero BSP and cross compiler:

```sh
experiments/amy-zero-live/build.sh .local/amy
experiments/amy-zero-live/install.sh
```

Launch from Windows or the workstation with a terminal attached:

```sh
ssh -t rev@zero ~/.local/opt/amy-lab/start
```

Keep the SSH session open during the audition. The script uses the user’s PipeWire PulseAudio socket, stops APPLaunch if active, and restores it when AMY Lab exits. Press **0** on the Zero to quit. The SSH install provides the launch entry point and version and checksum files.

| Key | Play card | Timing card |
| --- | --- | --- |
| 1 / 2 | Select track A / B | Select track A / B |
| 3 / 4 | Octave down / up | Tempo down / up 5 BPM |
| 5 / 6 | Arm selected track / transport toggle | Song swing down / up 5 points |
| 7 / 8 | Clear selected track / stop selected track | Track swing down / up 5 points |
| 9 | Panic | Set selected track to Inherit |
| 0 | Quit | Quit |
| Enter | Timing card | Play card |

The pitched keys `Z X C V B N M Q W E R T Y U I O P` work on both cards. Press **1, 5**, then play and release **Z–B–Q** and add another chord before the first loop returns. Press **2, 5**, wait for B to show RECORD at the next downbeat, then play a B phrase. Press **Enter, 6, 6** to set song swing to 60% from its default. Select A with **1** and press **7** twice to set it explicitly to 50%. Switch to **2** and press **9** to keep B inheriting 60%, or adjust B independently with **7/8**. Press **4** during playback to raise tempo to 125 BPM. Press **Enter, 6** to stop, or **0** from either card to return to APPLaunch.

Arming clears only the selected track. The first played note on an armed empty song starts the clock. With transport running, a take begins at the next two-bar downbeat and captures attacks for two bars. An outstanding key release can extend past the wrap, up to a full loop measured from its attack. Part Stop cancels that track’s current take or arm and releases its voices until its next scheduled attack. Transport Stop finishes the take and releases sequence owners while live notes can continue. Panic releases both live and sequenced ownership, stops transport and retains the phrases. Key-up retains the originating track and pitch. The phrase is held in memory during the session.

Notes use 96,000 ticks per quarter note at 44.1 kHz with 256-frame audio blocks. Each eighth-note pair has fixed endpoints. Two linear segments place the midpoint at the effective swing percentage. Recording applies the inverse to presses and releases. At 120 BPM, swing 50% places the second sixteenth at 125 ms and swing 60% at 150 ms, with both reaching the pair endpoint at 250 ms before block rounding. The same map can be used for future track automation. A live tempo step anchors the current musical position at the current audio frame and changes the rate from there. Swing edits take effect at the next pair boundary, with the card showing the requested setting and current effective track percentage. A sounding note retains its musical end, whose dispatch follows the current tempo and the swing effective in its end pair. Separate sequence and live ownership prevent premature release when keys overlap. Deadlines use the absolute timeline and round up to a block. The steady-tempo 100-loop trace measured a worst delay of 254 frames.

## Timing demo

From the performance card with transport stopped, press **Enter** to open Timing, **Space** to arm replacement, then release and press **Space** again to load. **Enter** returns to the performance card and **6** starts playback. The loaded pattern stays in memory when stopping with performance **6**. Loading replaces both takes and selects the demo patches until the app restarts. Loading while transport plays leaves the take and patches alone.

1. While playing, open Timing with **Enter**. Press Timing **6** twice for song swing 60%. A inherits 60%, while B remains explicitly straight at 50%.
2. On Timing, press **2**, then **9** to make B inherit. Both parts now swing. Press Timing **5** twice to bring the song back to 50%.
3. With B selected on Timing, press **8** twice for a 60% override. A remains straight. Press Timing **4** to raise tempo. Track B keeps its long–short division. Both tracks use the same eighth-note boundaries and loop downbeat.
4. Press **0** on either card to quit to APPLaunch.

Track A uses AMY preset 31, Juno A48 Synth Bass I. In bar 1 the hits are C3, C3, G3, B♭2, C3, G2 on steps 1, 4, 7, 10, 12, 15. In bar 2 they are C3, E♭3, G3, C4, B♭2, G2 on steps 1, 4, 6, 9, 12, 16. The downbeats gate for three quarters of a sixteenth and the other hits for three eighths. Downbeats, bar 1 step 12 and bar 2 step 9 receive accents. Track B uses preset 18, Juno A33 Xylophone, on C6 for all 32 steps. Its gate is one third of a sixteenth and each beat gets a first-step accent. Both tracks use velocities 0.70 and 0.82. At 120 BPM straight, B's 125 ms attack spacing leaves about 83.3 ms after the programmed 41.7 ms gate. Under swing, events use the existing beat-relative timing map.

To reproduce the host render and save labeled WAVs under `build/amy-live/`:

```sh
experiments/amy-live/build.sh .local/amy
python3 experiments/amy-live/check_demo_pcm.py
```

The fixture renders the selected bass, reference, mix and two comparison patches in fresh AMY runtimes using identical effects and levels. It measures reference attacks over 20 ms and the final 18 ms before the next attack, including the loop seam. The dispatch regression checks ideal 125/150 ms midpoints and the shared 250 ms pair endpoint before frame rounding. It then checks actual part, pitch, accent, attack and release through the loop seam and restart, including song swing, inheritance, explicit overrides and a live tempo change.

The selected bass measured 724.6 RMS in the first 20 ms and 28.7 RMS late in the first programmed rest (340–370 ms). The previous preset 1 measured 97.5 and 34.8 RMS in the same windows. The xylophone's weakest attack measured 1,388.3 RMS. Its weakest, median and loop seam gaps were 40.8, 43.0 and 44.0 dB below their respective attacks. Preset 17 Steel Drums measured 13.9, 15.0 and 15.8 dB over those gaps. The mix peaked at 7,621 of 32,767.

The installed 0.2.0 arm64 build had SHA-256 `d40fc8888dc34feb44691260daf66445c0df1fb7c2708af680c629b8e51a9640`. The installed `start --demo-smoke` opened the real PulseAudio backend and drove the Timing card, confirmation, Play, song swing, inheritance and Quit through the key mapper. It delivered 221,440 frames in 865 callbacks, including 218,937 nonzero frames. There were zero queue overflows, the longest callback was 2.32 ms and APPLaunch was active after exit. Backend underrun counts were unavailable.

## Historical 0.1.0 installed verification

The installed ARM64 executable at `/home/rev/.local/opt/amy-lab/amy-lab` belongs to `rev` and has SHA-256 `04561a37f173596d9cf46286d9543d98cbe08b1aa3698b614be9ae4367c734a9`. Installation verified the binary and start script hashes. The installed smoke completed its second-track take and dual-track playback, changed tempo to 125 BPM and applied B swing at 55%, then followed the mapper’s **0** quit path. It delivered 602,112 frames in 2,352 callbacks, with zero input queue overflows and maximum render and callback times of 856.87 and 867.24 µs. Backend underruns were unavailable. Two subsequent interactive launches using the installed SSH entry point ended with Ctrl+C and restored APPLaunch. SSH remained connected during all three runs. The workstation uses `-F /dev/null` to bypass a local SSH configuration permissions error.

The host timing and ownership tests, desktop PCM comparison, Zero key mapper and host benchmark passed. Physical chord rollover and speaker listening remain for the owner.

## Historical physical trial, 2026-12-04 (6919dc9)

Binary SHA-256 `15d01e64a08f819359a0521188a4990180c4f51ffe21cf41b4a2743662225a6d`, boot `bb4d0f40-493b-49aa-8d97-dc9bd080a518`. One bounded session staged in verified tmpfs with no named competing test, stopped APPLaunch once and verified it active after restoration. No new kernel warnings were reported by the checks after each trial run. The smoke used the real framebuffer, discovered keyboard, phrase scheduler, AMY renderer and audio backend, but injected key events **directly into the mapper**; it did not test physical evdev delivery. It idled, recorded and released two four-note A chords, let the first return, layered two B notes, stopped B and quit. The separate startup test exercised the normal no-script path for two seconds.

The PulseAudio-compatible PipeWire default sink was `alsa_output.platform-sound.stereo-fallback`. The backend reported 44,100 Hz, two channels, internal period 256 frames and three internal periods; this is separate from the 256-frame AMY block. The negotiated backend buffer size and independent backend underrun count were not exposed by this prototype. It renders directly in the callback, so no application delivery queue or missing-frame counter exists. No input latency or physical key-to-speaker latency was measured.

The smoke reported 1,211 callbacks, 1,211 rendered blocks, 310,016 frames, 142,894 nonzero output frames, including 10,473 in the returning-loop window and 11,005 in the layer window. Maximum measured render-block interval was 793.13 µs; maximum entire callback interval was 804.22 µs, including mutex acquisition and rendering. There were zero input queue overflows. Process peak RSS was 4,776 KiB; user and system CPU time were 0.249 s and 0.631 s over about 7.35 s wall time (roughly 12% of one core). These are maxima and totals, not percentile measurements or proof of no backend underruns. Startup reported 348 callbacks, zero nonzero frames and 4,908 KiB peak RSS. The output callback PCM checks establish delivery to the backend callback, not audible speaker output.

Reproduce the scripted and startup device checks with `experiments/amy-zero-live/run.sh --trial`. Workstation key regressions can be built and run with:

```sh
cc -std=c11 -Wall -Wextra -Werror -Iexperiments/amy-live experiments/amy-zero-live/keys.c experiments/amy-live/input.c experiments/amy-zero-live/test_keys.c -o /tmp/amy-zero-keys-test && /tmp/amy-zero-keys-test
```

The existing `build/amy-live/test-input`, `test-phrase` and `probe` also passed. The 100-loop trace reported maximum dispatch error of 254 frames. Human listening, physical keyboard event delivery and chord rollover remain open.

A second `--trial` at 22:15 CST verified the final launcher with warning polling enabled. Smoke again passed with 1,211 callbacks, 10,473 returning-loop and 11,005 layer nonzero frames, maximum render 809.07 µs, maximum callback 819.85 µs, zero queue overflows, 4,896 KiB peak RSS and 0.808 s combined CPU time. Startup passed with 349 callbacks. No new warnings were reported and APPLaunch was active after restoration. This repeat was also scripted rather than physical-key or human-listening verification; its transcript is `build/amy-zero-live/final-trial.txt`.
