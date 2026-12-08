# Rev26 device verification

ZeroAcid `0.2.1-rev26` is installed on the AArch64 Zero. The package is `dist/zeroacid_0.2.1_rev26_arm64.deb`. The Zero retains the checked rev22 rollback package and the subsequent release candidates in `/home/rev/zeroacid-releases/`.

- Package SHA-256 `94eedcd35baa833e4aa88428c2c47d151f3b1fe11c33f02bc2173e41ab1287e5`
- Installed executable SHA-256 `eb2e03a89b83548441b25f3f008b07f4140c3291eecf4823e75d7fbec4ead758`
- The Debian package includes the APPLaunch entry and preserves the existing audio, font and image dependencies. It adds `liblilv-0-0`. The Zero resolves `liblilv-0.so.0` from Debian `0.24.26-1`. The installed package passed `dpkg -V zeroacid` and the local package passed `validate_app_builder.cmake`.

## Instrument coverage

| Instrument | Installed package on Zero | Evidence |
| --- | --- | --- |
| SO-404 Bass Synthesizer | `so-synth-lv2 1.5-1+b1` | Mono DSP output through the stereo mixer. Independent instances, note release, fractional cutoff automation and mixed song. |
| SO-kl5 Piano Synthesizer | `so-synth-lv2 1.5-1+b1` | Mono DSP output through the stereo mixer. Independent instances, note release and mixed song. |
| padthv1 | `padthv1-lv2 1.3.1-2` | Stereo DSP, independent isolated instances, release, saved waveform state and recreation. |
| samplv1 | `samplv1-lv2 1.3.1-2` | Worker completion after loading a generated 22,050-frame 44.1 kHz sine WAV. Embedded 44,144-byte sample restores after destruction and removal of the source file. Unloaded sampler projects can be saved. |
| SO-666 Feedback Synthesizer | `so-synth-lv2 1.5-1+b1` | Catalog and instantiation probe. Musical behavior and track budgets remain unqualified. |

The tested SO and v1 instruments used their LV2 factory settings except for the mixed song's SO-404 cutoff. The base is 0.38, with points 0.28 and 0.58 at zero-based steps 0 and 32. The other engines are AMY ROM patch 18 and the built-in 6W6 kit. The song plays a 64/9/9 bass chain, a sparse 1,024-step AMY part, a 15-step drum pattern, and a 21-step piano pattern across 64-step and 65-step sections. [Exact keys and asset policy](track-workspace.md)

## Verification

Linux desktop Debug and Release and arm64 Release were built. The timeline and v5 engine regressions, desktop 32-track v5 compatibility, desktop LV2 mixed-song and sampler workflows, and host regression with the four installed targets passed. The desktop SO-synth fixture uses the 1.5 distribution source rebuilt against the workstation's libc. The isolated host test required access to local Unix socket sends on the desktop.

APPLaunch started the installed executable twice from its ZeroAcid tile. The first session saved `/home/rev/.local/share/zeroacid/tracks/LV2R26CHECK.ztrack` and quit. The second reopened the same project, played it, re-saved it byte for byte, and returned to APPLaunch through Ctrl+Q. The saved project SHA-256 is `a7ba9f48be90fe6114f3440fb182ad1024dbc383883d442aaa3fe5c5408688c0`.

The controlled Zero run recorded 692,992 stereo frames at 44.1 kHz and peak 8,042 without clipping. It reopened and re-saved the project byte for byte. It used the normal keyboard route to start the AMY track on step 901 of a 1,024-step pattern and captured a further 101,888 stereo frames. Another take replaced the 15-step drum pattern without stopping the bass chain. One reopen and edit session reported 1,024 missing engine frames. Its separate continuous song reported zero. No PulseAudio underflow notifications or MIDI/LV2 queue overflows were reported.

The physical sampler workflow learned CC 74, wrote automation while playing, saved the sample, quit, deleted the original file, reopened, and captured 142,848 audible stereo frames with no clipping. It re-saved identical project bytes. Alias projects with a missing plugin or unresolved sample reference opened and saved with their unavailable track data intact. Initial sampler assignment in an idle audio session left 19,968 engine frames unfilled. The reopened sampler capture session reported zero missing frames and zero PulseAudio underflows.

The MC-101 workflow used the CH345 receive port without outgoing routes or forwarding. It recorded the 15-step drum take while the bass chain continued, then recorded separate short patterns on channels 1, 2 and 3. The WAV captures and saved projects are in `/tmp/za-rev26-final-1796678166` on the Zero. The controlled run is in `/tmp/za-rev26-check-1796677658/pty`. A local copy of its full song capture is `dist/zeroacid-rev26-mixed.wav`.

| Continuous mixed song | Process CPU / wall | VmHWM | Producer mean / max | Callback max | Missing frames / Pulse underflows | Clipped PCM samples |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Programmed mix, PTY input idle | 11.515 / 17.539 s (66% of one CPU) | 16,276 KiB | 3.399 / 7.058 ms | 75.15 µs | 0 / 0 | 0 |
| Live MC-101, trimmed mixer | 15.899 / 18.887 s (84% of one CPU) | 16,320 KiB | 4.628 / 11.550 ms | 23.91 µs | 0 / 1 | 4 |

The live run reduced bass, chords, drums and piano levels to 25, 20, 45 and 9. It completed 693,504 stereo frames. The subsequent live edit and record session reported 1,792 missing engine frames and zero PulseAudio underflows. Both profiles had zero MIDI and LV2 queue overflows. ALSA reported a running PCM with advancing hardware and application positions during capture. Driver status exposed no independent underrun count.

## Limits

The host uses 256-frame DSP blocks, and track automation uses one value per sixteenth with no interpolation. The per-instance worker and isolated DSP queues are bounded. Plugin-native windows and a preset browser are outside this release. The testing qualifies the named targets and the measured mixes. Installed bundles can have different timing, CPU, and state requirements. Reopen ZeroAcid after installing a missing bundle so it can refresh its catalog. [Runtime boundaries and discovery](zero-lv2-inventory.md)

Reproduce the audio and keyboard checks on the Zero with APPLaunch stopped and no other test running.

```sh
python3 tests/check-lv2-workflow.py /usr/bin/zeroacid --zero
python3 tests/check-lv2-workflow.py /usr/bin/zeroacid --zero --physical-midi
python3 tests/check-lv2-workflow.py /usr/bin/zeroacid --zero --sampler
```
