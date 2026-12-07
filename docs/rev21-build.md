# ZeroAcid rev21 verification

ZeroAcid `0.2.1-rev21` is installed on the physical CardputerZero. The Debian package is arm64 and passed the manifest check and `dpkg -V`. The Zero keeps both the installed package and the rev19 rollback package in `/home/rev/zeroacid-releases/`.

- Package `zeroacid_0.2.1_rev21_arm64.deb`
- Package SHA-256 `af52eda949ff79c09d9cff6621de103e56ca3f4337e8d7c51f698ba17d79f113`
- Profiled and installed executable SHA-256 `ad0113c25f32f110b21813c93fd2759636c4b483be561afca99fff5f410c8f62`

## Controls and capacity

In Groovebox, Alt+1 and Alt+2 select the previous or next track. Alt+3 and Alt+4 jump backward or forward by one eight-track bank. Keys 1, 2, and 6 select tracks 1, 2, and 3. Ctrl+Y opens the mixer. H toggles between the scrolling overview and the selected track's settings. G and S toggle mute and solo. K and L reorder the selected track. Ctrl+O opens Files, where G loads the 16-track groove, E loads the 16-channel MIDI template, and X loads the 32-track mixed project. The external examples target CH345:0 and can be rerouted on the MIDI card.

Projects support 32 tracks, up to 16 internal and 16 external. AMY supports 1, 2, 4, or 8 voices per track within a shared 32-voice and 208-occupied-oscillator budget. The pinned AMY runtime uses 32 synth indices and stereo buses and 320 oscillator slots to provide room for contiguous six- and eight-oscillator allocations. These indices follow track slots. External tracks allocate no AMY voices or drum instances. Only configured drum engines instantiate DSP state. AMY's pinned per-synth limit is 32 voices and the bus count is a runtime setting. The application limits are lower where the project budget requires it.

The scheduler uses stable track IDs, 16 pattern slots, and a shared 6,144-note capacity per nonempty pattern. The profile did not qualify 16 simultaneous drum kits or every maximum-polyphony mix. Budget acceptance alone does not guarantee a given workload meets the audio deadline.

## Physical Zero profiles

All runs used the same installed binary, an eight-bar song at 160 BPM, stereo PulseAudio, UI navigation, high-track editing and reordering, save/reopen, and stereo WAV capture. The 256-frame render interval is 5.805 ms at 44.1 kHz. CPU percentages divide process CPU time by elapsed time and express a fraction of one core. RSS is process VmHWM. Render figures are for the playback session.

| Internal + external | AMY voices / oscillators | CPU / wall | RSS KiB | Render mean / max ms | Missing frames / Pulse underflows | MIDI bytes / peak queued packets |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 8 + 0 | 11 / 68 | 5.909 s / 15.062 s (39%) | 14,328 | 1.703 / 5.969 | 0 / 0 | 0 / — |
| 16 + 0 | 19 / 118 | 7.361 s / 15.012 s (49%) | 14,356 | 2.325 / 7.662 | 0 / 0 | 0 / — |
| 8 + 16 | 11 / 68 | 6.730 s / 15.039 s (45%) | 14,428 | 1.935 / 8.178 | 0 / 1 | 2,738 / 34 |
| 16 + 16 | 19 / 118 | 8.463 s / 15.135 s (56%) | 14,444 | 2.786 / 13.475 | 0 / 6 | 2,738 / 34 |

The eight-internal profile used patches 31×1, 14×4, and 4×2 for bass, chords, and lead, a 6W6 drum track, and patches 18, 135, 31, and 14 at one voice each. The sixteen-internal profile added eight mono parts with patches 31, 14, 4, 31, 18, 135, 31, and 14. All runs included panning or drum-level automation. Peaks exceeded one render interval in each run. The engine reported zero missing frames. The mixed profile logged one PulseAudio underflow, and the 32-track profile logged six. Each WAV contained 576,000 frames with distinct left and right PCM. Neither MIDI profile reported congestion, coalescing, scheduler overflow, or worker overflow. Software capture verified notes on channels 1–16 plus clock, Start, and Stop. The DIN worker budgets 3,125 bytes per second per destination.

Desktop Debug and Release builds, parameter cards, engine tests, and the 32-track desktop UI workflow passed. The engine regression additionally recorded a take on track 32, exercised bar copy and deletion above track 16, rendered a 32-voice configuration, and verified rejection above the oscillator budget. On the Zero, APPLaunch launched the installed executable twice. The first session played and saved the packaged 16-track example and returned to APPLaunch. The second reopened and re-saved byte-identical data, then quit.

A ten-second raw ALSA capture from the MC-101 through CH345 received 937 bytes, including 150 Note Ons on channel 1 and 37 active sensing bytes. No Note Ons appeared on channels 2–4 in that capture. A separate APPLaunch session recorded and saved an incoming channel-1 note (pitch 42, velocity 100) in `MC101REV21.zpoly`. Audible playback on the external instrument remains unverified.

Installed rev21 passed injected dedicated mute, volume, and brightness key tests in Edit, Help, the naming dialog, and Legacy. The test restored the original volume, mute and brightness settings. See [system-control verification](system-controls-verification.md) for the physical-keyboard trace status.

Run `tests/check-large-workflow.py /usr/bin/zeroacid --zero --mode MODE --results DIRECTORY` as root with APPLaunch stopped. The four modes are `eight`, `sixteen`, `mixed`, and `32`. The script runs ZeroAcid as rev, uses temporary project data and PTYs, and retains logs, project files, stereo captures, and MIDI bytes in the result directory.
