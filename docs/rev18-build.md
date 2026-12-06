# ZeroAcid rev18 verification

ZeroAcid `0.2.1-rev18` is installed on the CardputerZero. The arm64 package contains the APPLaunch entry, shared device configuration, the older project examples, and Filter Sweep.

- Package `dist/zeroacid_0.2.1_rev18_arm64.deb`
- Package SHA-256 `c5a8736b2b294adcd615029a93d8f7785fd0839d4a27ada0c389dd315264dcfc`
- Installed executable SHA-256 `1b919eec6fe5caf295838cead947116d17f76a52912cb1628751ac48eb682411`
- Rev16 rollback `/home/rev/.local/state/zeroacid/rollback/zeroacid_0.2.1-rev16_installed_arm64.deb`, with SHA-256 `ebf74d624a5e6a9c903e8ebd6360c58e1bcba236e368db32bb9ac266334de932`. The original rev16 executable SHA-256 was `2fad4386f5b49aec0f9e46b0c5eb96d537651e044978551cfae9d393df4cf911`.
- Rev17 milestone rollback `/home/rev/.local/state/zeroacid/rollback/zeroacid_0.2.1-rev17_installed_arm64.deb`, with SHA-256 `abdcdfb5a6aa155493371979a06e1961adf9365a081fb84b7e3b57f3f3e19a4f`. Rev18 adjusts the primary Setup and card hints.

## Application and sound

Desktop Debug and Release, the arm64 package workflow, Debian metadata and file inspection, and the manifest validator passed. The desktop tests use SDL keyboard and audio events. The native tests use the installed binary and PulseAudio with evdev input. Both verified factory Alt+M/L, a configured previous-card binding, and the Ctrl+N/K aliases.

APPLaunch started the installed executable in its service cgroup on both launches. The first launch opened the Groovebox directly and loaded Filter Sweep, changed the bass cutoff, copied an automation point, saved, and went through Legacy and back. It exited to APPLaunch. The next launch reopened and re-saved `REV18AUDITION.zpoly` byte for byte and recorded 108,032 mono frames at 44.1 kHz. It also exited cleanly. ALSA reported RUNNING with hardware and application pointers during the take. The launcher initially needed to be woken and unlocked with Tab for the tile check.

The PCM fixture compares all supported Juno and DX7 ROM controls on held and retriggered chords. All exposed patch controls produced changes. With A silent, B’s isolated PCM matched sample for sample after both a parameter edit and a patch change on A. The fixture also checks reset, reserved CC and conflict handling, write coalescing, automation priority and boundaries, a raw simulated eight-counter encoder frame, MIDI and encoder project persistence, and sample-identical saved-project playback. The existing engine timing, MIDI ownership, drum, pattern, song and persistence checks passed. Legacy scene import and recovery passed with a compatibility fixture. The instrument, automation, MIDI and device cards were inspected at 320×170. Desktop and native application tests exercised the actual MIDI input service using a PTY. They stored a learned CC, wrote dense controller changes alongside notes and drums, stopped Write, saved, recorded, switched to Legacy, and reopened from the file browser.

[Physical keys and device setup](polyphonic.md) · [Labeled WAV comparisons](audio/README.md)

## Device performance

These were bounded runs with the installed packages, the same two eight-bar fixture patterns, the same onboard unit, and the native PulseAudio backend. The rev17 and rev18 runs also learned two CCs and wrote new synth automation while the MIDI notes and drums played.

| Package | Mean / max producer (ms) | Max callback (ms) | CPU / elapsed (s) | Peak RSS (KiB) | WAV frames / peak |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0.2.1-rev16 | 3.253 / 8.382 | 0.141 | 11.649 / 18.732 | 19,012 | 751,872 / 13,626 |
| 0.2.1-rev17 | 3.274 / 7.582 | 0.023 | 11.747 / 18.477 | 16,992 | 751,872 / 19,832 |
| 0.2.1-rev18, first | 3.289 / 10.650 | 0.219 | 11.797 / 18.481 | 17,180 | 751,872 / 15,877 |
| 0.2.1-rev18, repeat | 3.231 / 7.432 | 0.030 | 11.681 / 18.521 | 17,180 | 751,872 / 17,095 |

All dense runs recorded zero missing engine frames and zero input queue overflows. Rev16, rev17 and the rev18 repeat recorded zero PulseAudio underflows. The first rev18 run recorded three PulseAudio underflow notifications with a 10.650 ms producer maximum. The same fixture on the same installed binary ran clean on repeat. The audio-period settings matched rev16, the audio-service journal had no corresponding errors, and firmware reported `get_throttled=0x0` before and after the repeat. No direct ALSA driver underrun count was available.

The rev18 repeat finished 0.211 s sooner than rev16, used 0.032 s more CPU time, and used 1,832 KiB less RSS. The producer queue covered spikes above the 5.80 ms engine quantum. A rev17 navigation run and a desktop run also logged a 512-frame engine shortage around an audio restart. The Zero measured 55.8°C after the repeat.

## Physical controllers

The Zero’s `lsusb` output showed its root hub, external hub and USB Ethernet. `amidi -l` listed no ports and `/dev/snd/midi*` did not exist. The remaining DIN check is to connect the USB MIDI interface so it exposes a raw ALSA port, select it in Setup, and send notes, CC64 and a learned CC from the physical controller while Filter Sweep plays.

The configured Grove bus was `/dev/i2c-1`. On that bus, `/usr/sbin/i2ctransfer -y 1 w1@0x41 0xff r1` returned `Error: Sending messages failed: Remote I/O error`. Simulated counter register data passed through the same decoder and parameter commands used by the production Grove poller. The remaining physical check is detection of a powered 8Encoder at address 0x41, turning an assigned encoder during playback and Write, and switching to another drum bank with J/K.
