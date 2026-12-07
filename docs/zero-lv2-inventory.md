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

Start the hosting milestone with **SO-404 Bass Synthesizer**. Its single output and URID-map requirement let the host exercise MIDI timing, control input, and mono-to-stereo routing before adding worker scheduling or sample state. Its manifest exposes a portamento control. Test native mono and legato behavior before advertising either capability. SO-kl5 gives a second instrument for checking that the same host interface handles a different envelope and note policy.

Track projects can persist an instrument URI. The engine boundary in this revision does not instantiate an LV2 plugin or claim native note behavior. A future host should resolve the URI to capabilities, prepare isolated instances outside rendering, and consume the same track-owned pattern and transport events as the built-in engines.
