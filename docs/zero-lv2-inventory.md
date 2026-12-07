# Installed LV2 instruments on the Zero

Inspected `/usr/lib/lv2` on the owner’s AArch64 Zero on December 7, 2026. Classification and ports come from the installed manifests and their referenced Turtle files. Architecture comes from ELF headers. The inspection used read-only SSH operations and did not load the binaries.

| Bundle and display name | Plugin URI | Class and binary | MIDI and audio ports | Required host features |
| --- | --- | --- | --- | --- |
| padthv1 | `http://padthv1.sourceforge.net/lv2` | Instrument, `padthv1.lv2/padthv1.so` | MIDI Atom Sequence input 0 `in`. Stereo audio inputs 2/3 `in_L` and `in_R`, stereo outputs 4/5 `Out_L` and `Out_R`. | `urid:map`, `worker:schedule` |
| samplv1 | `http://samplv1.sourceforge.net/lv2` | Instrument, `samplv1.lv2/samplv1.so` | MIDI Atom Sequence input 0 `in`. Stereo audio inputs 2/3 `in_L` and `in_R`, stereo outputs 4/5 `Out_L` and `Out_R`. | `urid:map`, `worker:schedule` |
| SO-404 Bass Synthesizer | `urn:50m30n3:plugins:SO-404` | Instrument, `so-synth.lv2/libsosynth.so` | MIDI Atom Sequence input 1 `midi`, mono audio output 0 `output`. | `urid:map` |
| SO-kl5 Piano Synthesizer | `urn:50m30n3:plugins:SO-kl5` | Instrument, `so-synth.lv2/libsosynth.so` | MIDI Atom Sequence input 1 `midi`, mono audio output 0 `output`. | `urid:map` |
| SO-666 Feedback Synthesizer | `urn:50m30n3:plugins:SO-666` | Instrument, `so-synth.lv2/libsosynth.so` | MIDI Atom Sequence input 1 `midi`, mono audio output 0 `output`. | `urid:map` |

All three binaries are little-endian ELF64 AArch64 shared objects. There are no effect-only plugin URIs in these bundles. Both v1 instruments accept MIDI, time position, and patch messages on their input, expose state and worker interfaces, and declare an Atom Sequence patch notification output on port 1 with a 5,120-byte minimum. Their UI declarations are separate from the DSP ports.

## Host behavior

The Linux host uses Lilv to read bundle metadata with dynamic manifests disabled. An explicit LV2_PATH also includes `/usr/lib/lv2`. A three-second subprocess probe checks first-time in-process loading by URI. Successful probes are cached until ZeroAcid exits. SO-synth and samplv1 run in the application process after the probe. Plugin DSP and state callbacks in that process share ZeroAcid's address space, so crashes or hangs after the probe can affect the application.

padthv1 uses one subprocess per instance. The installed 1.3.1 implementation shares its wavetable scheduler between instances within one process, including during teardown. Keeping each padthv1 instance in its own process isolates that scheduler. Audio requests have a 20 ms deadline on the producer thread. An unresponsive instance returns silence and can be retried from the instrument page. The audio device callback continues to consume the existing audio queue.

LV2 instances run at 44.1 kHz in 256-frame blocks. Events assigned to the same block keep scheduler order and have Atom frame offset zero. Atom time objects supply absolute audio frame, song beat and bar, BPM and transport speed. The host supplies fixed, bounded, power-of-two block length and the matching block/sequence options. It supports mono or stereo output, zeroes unused input channels, and uses ZeroAcid's track mixer. Worker calls run off the producer. The producer delivers responses and calls end_run after DSP, then instance cleanup drains and joins outstanding host work. Plugin-native UI features are outside the DSP feature set.

The plug-ins are installed separately. They retain their distribution packaging, upstream attribution and licenses. See the [LV2 worker specification](https://lv2plug.in/ns/ext/worker), [state specification](https://lv2plug.in/ns/ext/state) and [buffer-size specification](https://lv2plug.in/ns/ext/buf-size).
