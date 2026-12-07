# Rev22 device verification

`zeroacid 0.2.1-rev22` is installed on the AArch64 Zero and passed `dpkg -V` and package validation. The package and rev21 rollback archive are retained in `/home/rev/zeroacid-releases/`. The local artifact is `dist/zeroacid_0.2.1_rev22_arm64.deb`.

- Package SHA-256 `5368fd89ec6ba85bc1128dfde0b680f8f8826829aeff52eace9636ea3fb22c58`
- Installed executable SHA-256 `56b62f8ac80ae4504ea66cd4b22f92a33b73957bba1ad38c1d4b669ffd855c10`

Open the APPLaunch ZeroAcid tile, then **Ctrl+O, T, Space** to hear the independent parts as a song. Stop with **Space**. From Steps, **Ctrl+Fn+F** opens Automation and **Ctrl+Fn+X** opens Patterns. **Ctrl+K/N** are alternatives. For the unarranged cycles, use **Ctrl+T, P, Space**. For WAV capture, select stopped Song mode and press **Ctrl+R**. See the [workspace and interface reference](track-workspace.md) and [Zero LV2 inventory](zero-lv2-inventory.md).

## Verification

Desktop Debug and Release builds, arm64 build and packaging, v6 engine regression, v5 engine regression, and desktop keyboard workflows passed. Tests cover odd-length swing, different-length chains, queue replacement and cancellation, held-note restoration and sustain, Song start/continue, playback automation at step 900, replacement take/cancel, and atomic rejection before persistence. The UI hardware runs edited a long-step automation point, changed tempo during capture, and reopened byte-identical saved projects.

The installed package launched twice from its actual APPLaunch tile. The first session saved `REV22TRACKS.ztrack`, recorded the example song and tail, and quit. The second reopened and re-saved that project byte for byte and also quit. The physical-device WAV contained 692,992 frames at 44.1 kHz with distinct left and right audio. The scripted launcher test injected Linux key events through the Zero keyboard device.

The five-second ALSA input trace received 1,156 bytes through CH345. It contained 75, 40, 39, and 35 Note Ons on MC-101 channels 1, 2, 3, and 4 respectively. The installed track workspace recorded 14 mapped channel-4 drum hits during a full 15-step replacement take. The saved notes included simultaneous hits. The test verified that the incoming take differed from the preceding programmed part. No MIDI output destination or thru was enabled.

## Hardware measurements

The named fixtures run a 129-step arrangement at 132 BPM, with a one-BPM live tempo increase and a WAV tail. Both long fixtures store and prepare 1024-step content. Only the first 129 transport steps run in these timed captures. The engine regression separately runs the cursor through step 900.

| Project | Content | App CPU / wall time | Peak RSS | Producer mean / max | Missing engine frames / PulseAudio underflows |
| --- | --- | ---: | ---: | ---: | ---: |
| Sparse long | 15-step 6W6, 64/9/9 mono AMY chain, 1,024-step AMY chords every 64 steps | 6.644 / 18.491 s (36%) | 14,428 KiB | 1.330 / 5.502 ms | 0 / 0 |
| Dense long | 1,024-step 6W6 with 5,504 stored hits, same bass, 1,024-step chords every eight steps | 11.261 / 18.503 s (61%) | 14,872 KiB | 3.066 / 8.604 ms | 0 / 0 |
| MC-101 input | 15/64/128-step song, extra receive synth, live channels 1–4 | 9.134 / 18.281 s (50%) | 14,452 KiB | 2.371 / 8.933 ms | 0 / 0 |

CPU percentage is process time divided by elapsed time, as a share of one core. RSS is process VmHWM. Producer figures exclude short startup or reopen sessions. The block interval is 5.805 ms. Buffering absorbed the observed dense and live MIDI peaks during these runs. Each timed song produced 688,384 stereo frames. All three reported zero MIDI input and scheduler output overflows. Their forwarding was disabled, so there were no outgoing packets or DIN worker traffic. A separate v6 external-route run captured 800 bytes through the Zero MIDI worker, including 774 clocks, note on/off, Start and Stop. It peaked at three queued packets with zero congestion or overflows. The destination was a software PTY.

The same existing 32-track Groovebox fixture passed with both the extracted rev21 binary and installed rev22. Rev21 used 8.121 CPU seconds over 15.073 seconds, 14,348 KiB peak RSS, and 2.569/7.657 ms mean/max renders. Rev22 used 8.157 CPU seconds over 15.024 seconds, 14,572 KiB peak RSS, and 2.564/7.450 ms renders. Both reported zero missing frames, zero PulseAudio underflows, and zero MIDI overflows or congestion. The peak DIN worker queue was 34 packets on both. An initial rev21 run ended its capture early and was excluded from the comparison. The complete repeat showed no material render-time regression, with about 224 KiB higher peak RSS.

Run `tests/check-track-workflow.py /usr/bin/zeroacid --zero --sparse`, `--dense`, `--physical-midi`, or `--midi-output` as root with APPLaunch stopped. The script runs the app as rev and keeps test projects and WAVs in its result directory. Run `bash tests/check-track-timeline.sh` for the model and transport regression.
