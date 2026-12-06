# ZeroAcid rev19 verification

ZeroAcid `0.2.1-rev19` is installed on the CardputerZero. Desktop Debug and Release builds passed. The arm64 workflow produced and validated the Debian package with the APPLaunch entry, config, five v5 project examples, and Schwung licenses and samples. The install passed `dpkg -V zeroacid`.

| Artifact | SHA-256 |
| --- | --- |
| `dist/zeroacid_0.2.1_rev19_arm64.deb` | `6714882810c06488e380562347286933524dd88946f91d28b6bb794470875ccb` |
| Installed `/usr/bin/zeroacid` | `549ab56eef152f3f0b9eb972d85f921e2d994116abd2ba3584468588dd51d4fd` |
| Rev18 rollback archive | `0b25e29bb35d4a45f27def5f75f3eefab197f6726081572af5b8e09560593ca3` |

The rollback archive is `/home/rev/.local/state/zeroacid/rollback/zeroacid_0.2.1-rev18_installed_arm64.deb`. Its packaged executable matched the rev18 executable that was installed before the upgrade.

## Native playback

Both timed runs used installed rev19, the Zero’s ordinary PulseAudio route, eight bars at 200 BPM, UI navigation, MIDI input and output through PTYs, automation write, and stereo WAV capture. The producer renders 256 frames at 44.1 kHz, or 5.805 ms of audio per block. CPU and wall time cover the full app launch, profile, and quit. Peak RSS is the application’s `VmHWM`.

| Configuration | AMY voices / oscillators | Mean / max producer (ms) | Max callback (ms) | CPU / wall (s) | Peak RSS (KiB) | WAV frames / peak |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Bass 2, DX7 chords 4, lead 2, 6W6, MIDI | 8 / 56 | 2.548 / 6.899 | 0.051 | 6.507 / 12.328 | 18,516 | 469,504 / 13,475 |
| Bass 8, DX7 chords 4, lead 2, keys 2, 6W6, 9W9, MIDI | 16 / 104 | 4.627 / 9.740 | 0.043 | 10.122 / 12.279 | 18,604 | 469,504 / 10,556 |

Each profile sent 2,438 MIDI bytes and completed with zero missing engine frames, zero PulseAudio underflow notifications, and zero MIDI input, scheduler output, and worker queue overflows. WAV capture completed in both runs. During the APPLaunch capture, `/proc/asound/card1/pcm0p/sub0/status` reported RUNNING and advancing stream pointers. A driver-level underrun counter was unavailable.

The heavier fixture used 80% of the producer’s render interval on average. The queue absorbed the measured spikes. The release admits up to 16 AMY voices, 104 occupied oscillators, and two drum instances based on these two profiles and the candidate repeat. New bass and lead tracks use two voices, and the initial chord track uses four. The measured profiles cover the listed patches, kits, note density, and route.

The packed project model uses 1,922,860 bytes including 16 pattern slots of 119,872 bytes each. The note pool is bounded at 6,144 slots per pattern. The pinned AMY runtime sizes its synth and bus tables from configuration, admits up to 32 voices per individual instrument internally, and looks for contiguous oscillator runs per voice. ZeroAcid configures eight synth and bus slots, a 16-voice table, and 160 oscillator slots to absorb fragmentation around the 104 occupied-oscillator cap. Juno and DX7 patch costs are six and eight oscillators per voice. Schwung DSP state and sample buffers are allocated for selected instances.

## Application and MIDI

APPLaunch launched `/usr/bin/zeroacid` in its own service cgroup twice. The session opened the packaged Multitrack Demo, edited the lead allocation and automation, saved `REV19AUDITION.zpoly`, and returned to APPLaunch on Quit. The relaunch reopened and re-saved identical project bytes. It captured `/home/rev/.local/share/zeroacid/recordings/zeroacid-1796574488.wav` with 928,256 stereo frames at 44.1 kHz and a peak of 5,443. The channels contained different PCM. Legacy also recorded a 76,288-frame mono WAV through the shared host on the Zero.

The attached USB adapter enumerated as CH345 `1a86:752d`. ALSA exposed both directions at `hw:2,0,0` and the Groovebox opened `/dev/snd/midiC2D0` for writing through its MIDI card. A separate `amidi` Note Off write succeeded. The desktop and native PTY tests exercised MIDI input and output while adding a lead and MIDI track, moving the lead, editing automation, recording with another track selected, arranging, saving, quitting, reopening, and recording the complete song. Both verified note velocity and release plus 192 MIDI clocks through the live service. The desktop stereo WAV also matched the captured playback PCM byte for byte. A separate Legacy take matched the mono callback stream. The desktop keyboard navigation, arrangement, and Legacy scene recovery checks passed. A desktop edit run logged a 512-frame shortage during an audio restart.

The engine regression covers stable track IDs through reorder and slot reuse, copied note and parameter state, simultaneous kits, oscillator-budget rejection, voice stealing, stereo placement, sequence solo and live ownership, MIDI note cleanup, SPP byte order, clock scheduling, and v5 round trips. The next physical check is to observe notes, CC and sync at the connected DIN instrument. The attached adapter verified the Zero’s output endpoint, and the byte stream was verified over software loopback.

Reproduce the installed-build profiles with the checked-in `tests/check-polyphonic.py` as root with APPLaunch stopped. The test runs the application as `rev` with a temporary home and input and output PTYs. Use `--zero --profile-multitrack four` or `--zero --profile-multitrack heavy` with `/usr/bin/zeroacid`. The interactive native regression uses `--zero --multitrack`.

[Physical keys, routing, and recording](polyphonic.md)
