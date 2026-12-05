# ZeroAcid rev16 verification

The Zero ran Debian package `zeroacid 0.2.1-rev16` for the checks below. The arm64 package includes the normal APPLaunch entry, effective shortcut configuration, two legacy example files, and the new `arrangement-demo.zpoly`.

- Package SHA-256 `ebf74d624a5e6a9c903e8ebd6360c58e1bcba236e368db32bb9ac266334de932`
- Installed executable SHA-256 `2fad4386f5b49aec0f9e46b0c5eb96d537651e044978551cfae9d393df4cf911`
- Verified rev15 rollback `/home/rev/.local/state/zeroacid/rollback/zeroacid_0.2.1-rev15_installed_arm64.deb`. Archive SHA-256 `1d23a60fa8bcc5f1531d19915260fb68938e01b8492aa8ff96a50d59041930e9`. The executable inside the archive matched the executable installed immediately before the upgrade.

## Keyboard

The device’s effective `~/.zeroacid.conf` had no active shortcut overrides. The onboard TCA8418 key map uses evdev keycodes 56 for Left Alt, 50 for M, and 38 for L. The owner’s onboard capture showed one Alt press and release with no M event, followed later by a complete Alt+M and two complete Alt+L sequences. Plain Z arrived after Alt was released. The missing letter was already absent from evdev, before ZeroAcid could dispatch a shortcut.

The installed rev15 test passed complete factory chords through the production evdev route. Its remapped previous-card chord failed because Polyphonic ignored the global setting. Rev16 uses the global card bindings by default, honors explicit Polyphonic overrides, and offers Ctrl+N/K for navigation on the keypad. Desktop SDL and rev16’s installed input path passed the factory, inherited remap, and alternate-key scenarios. The Alt fixture sends a press, repeat, and release between separate modifier events. It verifies the expected card sequence by loading the demo from Files and then adding exactly one ordinary note from Edit.

## Composition and audio

The desktop and installed application tests loaded the four-pattern example, duplicated Main, edited its drums and bass, inserted the duplicate in the arrangement, changed its repeat count, moved it in the arrangement, and saved. Relaunch and reopen restored the same project bytes. Starting capture from a stopped Song captured all 14 bars of the edited test arrangement at 240 BPM and its release tail. The device WAV contained 663,552 mono S16 frames at 44.1 kHz with a peak of 7,704. The desktop WAV matched the SDL playback stream after accounting for channel duplication.

A separate smoke test selected the ZeroAcid tile in APPLaunch, started `/usr/bin/zeroacid` in the APPLaunch service cgroup, and ran the variation workflow through the onboard evdev node. Both launches exited through Ctrl+Q and returned to the launcher. The second launch opened and re-saved `/home/rev/.local/share/zeroacid/polyphonic/REV16AUDITION.zpoly` byte for byte. Its full arrangement and release tail are in `/home/rev/.local/share/zeroacid/recordings/zeroacid-1796511800.wav` (1,104,640 frames, 25.05 seconds, peak 7,215). The live ALSA playback status exposed pointer and buffer data without an underrun counter.

The shared model/engine tests covered a full eight-bar bank slot with six notes per sixteenth on both AMY tracks and all 17 drum lanes, independent copies, stable entry references, length and trim behavior, rotation, queue replacement and cancellation, repeats, song stop and loop, held MIDI ownership across a boundary, automation reset, tempo and swing deadlines, and recording and cancelling a take in an eight-bar pattern. The existing project interruption/recovery, MIDI parser, instrument adapter, Groovebox keyboard, and SDL lifecycle checks also passed. The Bank, Song, duplicate dialog, drum grid, and help were inspected at 320×170 in the desktop simulator’s light and dark themes.

The arm64 and desktop LP64 footprint is 69,156 bytes per pattern, 1,107,668 bytes for the project, and 1,197,288 bytes for the project, scheduler, and take storage in `LabSequencer`. Classic WAV capture has the existing RIFF size limit of just under 4 GiB.

## Zero measurements

The bounded runs used the installed packages, the normal LVGL and PulseAudio paths, an evdev keyboard, and MIDI traffic through a PTY. A fresh same-fixture rev15 run preceded rev16 on the same Zero. The denser song ran two eight-bar patterns with four notes per step on each AMY track, seven drum hits per step, per-pattern automation, live MIDI traffic, and concurrent editing and WAV capture.

| Build and run | Mean / max producer (ms) | Max callback (ms) | CPU / wall (s) | Peak RSS (KiB) | WAV frames / peak |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rev15 6W6 groove | 1.675 / 6.537 | 0.016 | 3.707 / 9.922 | 16,420 | 338,432 / 10,749 |
| Rev16 6W6 groove | 1.668 / 5.924 | 0.024 | 3.720 / 9.981 | 18,328 | 339,456 / 9,489 |
| Rev15 8W8 groove | 1.413 / 5.673 | 0.018 | 3.487 / 10.023 | 16,420 | 339,456 / 13,018 |
| Rev16 8W8 groove | 1.339 / 5.307 | 0.053 | 3.417 / 10.020 | 18,556 | 339,456 / 12,368 |
| Rev15 9W9 groove | 1.519 / 5.635 | 0.023 | 3.600 / 10.078 | 16,420 | 338,944 / 11,426 |
| Rev16 9W9 groove | 1.496 / 5.796 | 0.018 | 3.614 / 10.068 | 18,556 | 338,944 / 12,173 |
| Rev16 reopen and capture variation | 1.486 / 6.212 | 0.050 | 6.022 / 16.669 | 19,068 | 663,552 / 7,704 |
| Rev16 dense eight-bar song | 3.225 / 8.850 | 0.053 | 11.600 / 18.725 | 19,256 | 751,872 / 15,989 |

All rows reported zero missing engine frames, zero input queue overflows, and zero PulseAudio underflow notifications. The recordings completed without a recorder queue overflow. A driver-level ALSA underrun count was unavailable. The Zero finished the batch at 51.0°C with `get_throttled=0x0`. The comparable groove cases used 1.9–2.1 MiB additional RSS and nearly the same CPU time. The dense song used 62% of one core across its entire run, and the queue absorbed the producer’s 8.85 ms maximum against a 5.80 ms quantum.

No external DIN adapter was available in `amidi -l`. Physical DIN input, pedal feel, and speaker audition remain owner observations. The [key walkthrough](polyphonic.md) covers loading the example, creating and arranging a variation, reopening it, and recording the complete song.
