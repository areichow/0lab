# ZeroAcid rev15 verification

The arm64 Debian package `zeroacid_0.2.1_rev15_arm64.deb` installed on the Zero as `0.2.1-rev15`.

- Package SHA-256 `1d23a60fa8bcc5f1531d19915260fb68938e01b8492aa8ff96a50d59041930e9`
- Installed executable SHA-256 `0be884dae0cdb4fed4432e21dd3b91f9f207f01f98821e77fbf5db46e63c494c`
- Rev14 rollback `/home/rev/.local/state/zeroacid/rollback/zeroacid_0.2.1-rev14_installed_arm64.deb`, SHA-256 `b9a3d6b1b9d70a73f2378d8f9568431a6eead773360c9bb5478b4a2ba202a54a`. Its executable checksum matched the device before installation.

The desktop Debug build, arm64 Release packaging workflow, and package manifest validation passed. Package inspection confirmed the APPLaunch entry, executable, configuration, both v2 projects, and the Schwung notices, licenses, and sample assets.

APPLaunch started the installed executable under its service cgroup twice through its built-in evdev route. ZeroAcid played the example, switched kits while playing, saved `REV15GROOVE`, and returned to APPLaunch with exit code 0. Relaunching, reopening, playing, and saving produced the same project bytes. The saved project remains in `/home/rev/.local/share/zeroacid/polyphonic/REV15GROOVE.zpoly`. The grid and Open Hat automation card were checked at 320×170. The master WAV made while playing that project through APPLaunch is `/home/rev/.local/share/zeroacid/recordings/zeroacid-1796492347.wav`. It contains 374,784 frames at 44.1 kHz with a peak of 6,825.

## Desktop checks

- Existing AMY Lab timing, MIDI, ownership, and project tests, including save interruption, and the external MIDI parser tests passed.
- The application test used SDL keyboard input and a MIDI PTY to program both AMY parts and drums, record channel 10 velocities, edit a voice, enter and delete automation, change swing and kits, capture the mix, and quit. It reopened and re-saved identical project bytes. WAV samples matched the SDL playback stream.
- Each adapter matched all eight corresponding Groovebox voices in isolated hits at 44.1 and 48 kHz, with maximum sample error at or below `1e-6`. Every exposed control accepted its declared bounds and factory reset. The long example open hat produced 32.9 times the short hit's tail energy from 46 to 93 ms in the isolated adapter test.
- The eight-AMY-voice and all-native-drum-lane stress fixture stayed below clipping with every kit. Peaks were 16,504 for 6W6, 21,033 for 8W8, and 18,106 for 9W9.

## Device measurements

The application ran as `rev` via the normal LVGL, audio, and MIDI services. The bounded test used evdev/uinput for editing and a raw MIDI PTY for live traffic and channel-10 recording. The dense runs loaded the groove demo, automated a kick parameter, and exercised all three MIDI channels and the editor with WAV capture active.

| Workflow | Mean / max producer (ms) | Max callback (ms) | CPU / elapsed (s) | Peak RSS (KiB) | WAV frames / peak |
| --- | ---: | ---: | ---: | ---: | ---: |
| Rev14 program, record, play, edit, capture and save | 0.258 / 0.965 | 0.036 | 2.457 / 14.254 | 14,492 | 254,464 / 6,900 |
| Rev15 program, record, play, edit, switch kits, capture and save | 0.950 / 4.475 | 0.036 | 5.817 / 20.389 | 16,516 | 404,992 / 8,062 |
| Rev14 reopen and play | 0.160 / 0.699 | 0.013 | 0.942 / 6.903 | 14,532 | |
| Rev15 reopen and play | 0.792 / 4.426 | 0.018 | 1.619 / 6.889 | 16,516 | |
| Rev15 dense 6W6 | 1.561 / 5.313 | 2.558 | 3.531 / 9.975 | 16,292 | 338,944 / 10,332 |
| Rev15 dense 8W8 | 1.380 / 3.356 | 0.029 | 3.429 / 10.073 | 16,384 | 339,456 / 12,200 |
| Rev15 dense 9W9 | 1.489 / 5.686 | 0.050 | 3.580 / 10.052 | 16,384 | 339,456 / 13,644 |

All rev15 runs in the table reported zero missing engine frames, MIDI queue overflows, and PulseAudio underflow notifications. The ALSA PCM status had no driver underrun counter. The test ended at 49.4°C with `get_throttled=0x0`. The first rev15 workflow pass briefly reached 6.299 ms on the producer with zero reported missing frames or underflows. The block interval is 5.805 ms. The queue absorbed that excursion. The 6W6 dense run also had a callback maximum of 2.558 ms on the device.

The rev15 mixed workflow used about 29% of one core and 2 MiB more peak RSS, compared with about 17% for rev14's two-synth workflow. The workloads differ in note density, drum processing, duration, and MIDI traffic. A separate bounded on-device render probe used the same release libraries and retriggered four voices on each AMY track plus three drum voices every 16 blocks. Mean per-block times were 0.64–0.67 ms for AMY, 1.45 ms for 6W6, 0.53 ms for 8W8, 0.62 ms for 9W9, and 0.008 ms for the float mix and PCM conversion. The added DSP dominates the measured mix cost. The 6W6 renderer repeatedly evaluates its partial bank while hats are ringing. Rev15 retains the native DSP and preloads all three kits, which contributes to the larger resident footprint.

The CH345 was absent during this run. `amidi -l` listed no MIDI devices and printed `cannot determine device number: Inappropriate ioctl for device` for the onboard audio cards. The PTY tests passed through ZeroAcid's actual MIDI service. Physical DIN input, pedal gestures, rollover, and speaker listening remain for the owner's audition.

The Polyphonic workflow documents the checks and the physical-key audition. To run the same device load, use `python3 tests/check-polyphonic.py /usr/bin/zeroacid --zero --dense` as root with APPLaunch stopped. Use `--physical-midi` with `--zero` on the workflow test when a CH345 is attached. [Polyphonic workflow](polyphonic.md)
