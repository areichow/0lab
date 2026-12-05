# AMY Lab on the Zero

AMY Lab 0.3.0 is a two-track, two-bar polyphonic sequencer installed under `~/.local/opt/amy-lab/`. Build and install from the workstation with the pinned AMY checkout, cached miniaudio, CardputerZero BSP and cross compiler.

```sh
experiments/amy-live/build.sh .local/amy
experiments/amy-zero-live/build.sh .local/amy
experiments/amy-zero-live/install.sh
ssh -t rev@zero ~/.local/opt/amy-lab/start
```

Keep the SSH session open while playing. The launcher uses the user's PulseAudio-compatible PipeWire socket, stops APPLaunch if active, and restores it when AMY Lab exits. Press **0** on the Zero to quit. If there are unsaved edits or an armed take, press **0** again to discard them and quit.

## Play the audition

From a fresh launch, press **Space** three times to reach Files. Press **3**, type `AUDITION`, press **Enter**, then **Esc, 6**. The audition has a MIDI-recorded bass line on A and programmed DX7 Piano 1 chords on B. It runs at 125 BPM with 60% song swing and a 55% override on B. **6** stops playback. To hear the original timing demo, open Files and press **4**. If prompted, confirm replacing the current project with **Enter**. **Esc, 6** plays it.

## Program your own pattern

Start from a fresh launch in Edit. The chromatic keys in order are `Z X C V B N M Q W E R T Y U I O P`. Z is C, B is E and Q is G. The initial octave is 3. **Space** cycles Mix, Timing, Files, Help, and back to Edit. **Esc** returns to Edit. **Enter** switches between Edit and Live. Help has five pages selected with **1–5**.

1. On A, press **3** once to use octave 2. Put a C on step 1 with **Z**, press **D** four times, and use **Q** for G on step 5. Press **H, S, J** to copy the bar, switch to bar 2, and paste. **S** returns to bar 1. **A/D** moves the 16-step cursor.
2. Press **2** for B, **A** until step 1, then **4** twice for octave 4. Press **Z, B, Q** at the same step to enter C–E–G. **G** selects a chord tone. **F** cycles pitch, velocity and duration. **7/8** adjusts the current field, and **Backspace** deletes the selected tone. Copy the bar to B's second bar with **H, S, J**. Press **6** to play.
3. Press **Space** for Mix. **1/2** selects the track. With Patch selected, **7/8** cycles patches. A starts at Synth Bass I and B at Xylophone. From B's default, press **7** twice for DX7 Piano 1. **F** cycles Patch, Level, and Receive Channel. **G** mutes or unmutes the sequence on the selected track. **M** toggles MIDI input.
4. Press **Space** from Mix for Timing. **3/4** changes tempo by 5 BPM. **7/8** changes song swing by 5 points. **K/L** changes the selected track's override by 5 points. **G** restores inheritance.

A plus sign in the first grid row marks a step with notes. The second row shows the cursor (^), playback (*) or both (+). The note list shows MIDI pitches, with **>** marking the selected tone. Shift with **7/8** adjusts pitch by octaves or velocity by ten. Duration changes in quarter-step increments of 6,000 ticks. **K/L** in Edit transposes the bar by semitone, or by octave with Shift. Paste adds the copied notes to the destination bar, including between tracks, and refuses if the complete bar will not fit.

## Play and record MIDI

Connect the controller's **MIDI OUT** to the USB adapter's **MIDI IN**. The Mix and Live cards show the opened input, such as `CH345:0`. Set the controller to **channel 1 for A** or **channel 2 for B**. The controller can play either track while any card or editor track is selected. The physical chromatic keys program notes in Edit and play live in Live. Muted tracks still monitor keyboard and MIDI at their track level. Four voices are allocated per track. AMY steals voices within that track when all four are in use.

To replace A's bass phrase while keeping B's chords, choose **1** and press **5**. The card switches to Live and shows **Arm A**. While playing, wait for **Rec A** at the next loop downbeat, then play. While stopped, the first addressed keyboard or MIDI note starts the take. Press **6** while armed to start recording with the transport downbeat. The take replaces the old notes at the end of two bars, or when you stop with **6**. Press **5** again to cancel. An empty take or a take exceeding 128 notes preserves the original track. **9** stops and releases live and sequenced notes and cancels an unfinished take. The other track plays during recording.

Sustain extends MIDI note ownership and recorded durations. MIDI note-on with velocity zero releases the note. A repeated MIDI note-on replaces that source's held press and splits the captured notes. When sources share a pitch, a single sounding voice is shared until all owners release it. CC 123 releases key ownership through sustain. CC 120 drops MIDI ownership immediately, leaving keyboard and sequence owners in place. Disconnection, changing channels, or switching MIDI off clears affected MIDI ownership. Input queue overflow resets live ownership and aborts an unfinished take.

The engine takes edits at 256-frame audio block boundaries (about 5.8 ms at 44.1 kHz). Deleting or transposing a sounding note releases its sequence ownership at that boundary. Shortening it past the current playhead does the same. New or retuned notes whose onset has passed wait for the following loop. Patch changes release the selected track's notes and reload only its instrument. The approved ROM patches are Juno Synth Bass I (31), Xylophone (18), Moving Strings (4), Elect. Piano I (14), and DX7 Brass 2 (129) and Piano 1 (135). The pinned patch table uses 6 oscillators per Juno voice and 8 per DX7 voice. Two four-voice tracks use at most 64 of the configured 128 oscillators.

Notes use 96,000 ticks per quarter note. Recording inverse-maps the swing at the audio block that receives each event, so captured onsets reproduce to within one block of scheduler rounding under the same timing settings. USB transport and OS scheduling add input latency before capture. At 120 BPM the second sixteenth moves from 125 ms at 50% swing to 150 ms at 60%, with the next eighth still at 250 ms. Swing changes at the next eighth-note boundary. Tempo changes anchor at the current musical position.

## Save and reopen

From Edit, press **Space** three times for Files. Press **2**, type a name of up to 20 letters, digits or hyphens, then press **Enter** to Save As. **1** saves under the current name, or prompts for a first name. Save As protects existing names. Press **0** to quit after saving. Relaunch, go to Files, press **3**, type the same name and press **Enter**. If the current project is dirty, confirm the replacement with a second **Enter**. Loading validated data stops playback. Press **Esc, 6** to start it from the beginning.

Files live in `~/.amy-lab/NAME.amy`. The line-based `AMYLAB 1` format has a song row (BPM, swing, bars, MIDI enabled, next note ID), then two track sections. A track row stores patch ID, level, mute, receive channel, swing override (zero for inherit), and name. Each note row holds slot, stable ID, onset, duration, pitch and velocity. Each track ends with `end`. Saving snapshots committed notes outside the callback and installs a synced temporary file atomically. Invalid or unsupported files leave the current project intact.

## Verification

`experiments/amy-live/build.sh .local/amy` runs the original timing, swing, ownership and demo dispatch tests plus the sequencer project round trip and pinned-AMY patch allocation checks. The round trip uses the production nonblocking reader on a raw PTY. It checks fragmented/running-status MIDI, real-time bytes, sustain and source cleanup, and compares playback events after destroying and reopening the runtime.

On Zero, `device-test.py` exercises the installed launcher with evdev-format keyboard events through a FIFO and MIDI through a raw PTY. It builds bass and chords, records a replacement bass phrase, edits during playback with MIDI traffic, saves, quits, launches again with the CH345 adapter, checks malformed-load handling, loads the saved project and plays it. Both runs use the actual framebuffer and PulseAudio-compatible backend. The controller-to-adapter DIN input and physical key presses can be checked by following the instructions above on the device.

### Installed 0.3.0 verification

Verified on the aarch64 Zero with build SHA-256
`f1acf005b4ed0eeb0df102d89979dc6e45eedb14782fbe7a913ea129bb2e4b06`.
The CH345 USB MIDI adapter (USB ID `1a86:752d`, ALSA `CH345:0`) opened at
`/dev/snd/midiC2D0`. The installed launcher verified its checksums and restored
APPLaunch after scripted **0** quits and a terminal-backed startup check.
A 320×170 framebuffer capture showed the editor grid, note fields and playhead.
The PulseAudio-compatible PipeWire sink
was `alsa_output.platform-sound.stereo-fallback` at 44.1 kHz stereo.

| Device run | Mean / max callback | Peak RSS | CPU user + system | Input overflows | Pulse stream underflows |
| --- | ---: | ---: | ---: | ---: | ---: |
| Editor, playback and PTY MIDI, first run | 347 / 2,757 µs | 5,016 KiB | 2.270 s / 14.314 s wall | 0 | 0 |
| Editor, playback and PTY MIDI, repeat | 354 / 4,513 µs | 4,908 KiB | 2.344 s / 14.317 s wall | 0 | 0 |
| Reload and play, final launcher | 151 / 2,908 µs | 4,908 KiB | 0.540 s / 5.192 s wall | 0 | 0 |

The combined runs each processed 1,103 MIDI bytes and stayed below the 5.8 ms
AMY block budget. The reopened arrangement delivered 126,745 nonzero output
frames with the physical adapter open. The captured kernel warning interval
from the first full trial contained no new warnings.

The original timing audition rebuilt from `5bdfb6c` matched the installed
0.2.0 binary checksum. A back-to-back Zero comparison reached 2,190 µs maximum
callback time on 0.2.0 and 686 µs on 0.3.0. The launchers use different smoke
durations and 0.2.0 includes live swing commands. The 0.3.0 comparison run
received one PulseAudio underflow notification despite its sub-millisecond
maximum callback. Four subsequent timing runs peaked at 984 µs or less and
received zero notifications. These counts come from the Pulse stream.
ALSA hardware underruns were unavailable.

The host checks include a process interrupted while writing a replacement
save. The preceding project reopened with its original tempo and musical data.
The physical DIN controller keys, pedal, and speaker audition still require a
person at the Zero.

## Historical 0.2.0 timing verification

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
