# Installed LV2 Instruments & Effects on the Zero

ZeroAcid hosts LV2 **Instruments** (`lv2:InstrumentPlugin` or MIDI+Audio plugins in `TRACK [E]`) and LV2 **Audio Effects** (`lv2:EffectPlugin` and audio-in/audio-out processors in `ROUTE / FX [R]`), discovered via Lilv from `LV2_PATH` and `/usr/lib/lv2`.

## Instrument Bundles (Verified Dec 7, 2026 on AArch64 Zero)

| Bundle & Name | Plugin URI | Binary & Ports | Required Features |
| --- | --- | --- | --- |
| padthv1 | `http://padthv1.sourceforge.net/lv2` | `padthv1.lv2/padthv1.so` · Atom MIDI in 0, stereo audio in 2/3, out 4/5 | `urid:map`, `worker:schedule` (process-isolated per instance) |
| samplv1 | `http://samplv1.sourceforge.net/lv2` | `samplv1.lv2/samplv1.so` · Atom MIDI in 0, stereo audio in 2/3, out 4/5 | `urid:map`, `worker:schedule` (state `mapPath` sample embed) |
| SO-404 Bass | `urn:50m30n3:plugins:SO-404` | `so-synth.lv2/libsosynth.so` · Atom MIDI in 1, mono out 0 | `urid:map` |
| SO-kl5 Piano | `urn:50m30n3:plugins:SO-kl5` | `so-synth.lv2/libsosynth.so` · Atom MIDI in 1, mono out 0 | `urid:map` |
| SO-666 Feedback | `urn:50m30n3:plugins:SO-666` | `so-synth.lv2/libsosynth.so` · Atom MIDI in 1, mono out 0 | `urid:map` |

Both v1 instruments accept MIDI, LV2 `time:Position`, and `patch:Message` events and declare a 5,120-byte Atom Sequence output port. `padthv1` runs in one spawned subprocess per instance (`run_lv2_isolated`) because upstream `1.3.1` shares a global wavetable scheduler across in-process instances.

## Installed LV2 Effect Packages (`calf-plugins`, `dragonfly-reverb-lv2`, `dpf-plugins-lv2`)

The owner installed three LV2 effect suites for ZeroAcid's per-track 4-slot insert FX chain (`ROUTE / FX [R]` Page 1):

- **`calf-plugins`** (`calf.lv2`) — Studio insert effects (EQs, compressors, limiters, saturator, chorus, phaser, flanger, delays, reverb). *Host note:* some Calf modules require optional `urid`, `options`, or `instance-access`/custom extensions or expose many control ports (>30 controls); `lv2_host` validates port counts, required features, and first-time 3-second load probes so unsupported plugins are cleanly flagged `unavailable` in the FX browser without crashing the audio thread.
- **`dragonfly-reverb-lv2`** — Hall, Room, Plate, and Early Reflections stereo algorithmic reverbs (`AudioIn` L/R → `AudioOut` L/R, small control count, ideal for dedicated reverb slots; runs with `-84 dBFS` 64-block tail gating when idle).
- **`dpf-plugins-lv2`** — DISTRHO Plugin Framework FX collection (e.g., MVerb, Nekobi/etc., Kars, 3BandEQ, PingPongPan, GlBars, and time/modulation effects).

*(Note: After extending `lv2_catalog()` in `src/instrument/lv2_host.cpp` to classify both `Lv2Plugin` instruments and audio-in/audio-out effects, run a live inventory inspection on the Zero via `ssh rev@zero 'lv2ls'` or the catalog browser to record exact verified URIs and measured CPU/quantum margins per plugin.)*

## Host Execution Contract (`src/instrument/lv2_host.*`)

1. **Discovery & Safety Probe:** Reads bundles with `LILV_OPTION_DYN_MANIFEST = false`. Classifies a plugin as an **Instrument** (`requires MIDI input + 1..2 audio outputs`) or an **Effect** (`1..2 audio inputs + 1..2 audio outputs`, optional Atom time/MIDI/patch ports). A 3-second subprocess probe (`--lv2-probe`) verifies safe in-process loading before any `.so` enters ZeroAcid's address space.
2. **Real-Time Audio Processing:**
   - Fixed **44,100 Hz** sample rate and **256-frame** blocks (`PHRASE_BLOCK`), declared via `LV2_BUF_SIZE__fixedBlockLength`, `boundedBlockLength`, and `powerOf2BlockLength`.
   - **`Lv2Instance::run(float* left, float* right, const Lv2Position&)`** renders instruments from queued MIDI + Atom `time:Position` (zeroes unused input buffers).
   - **`Lv2Instance::run_effect(float* left, float* right, const Lv2Position&)`** (Phase 2 addition) copies the track's stereo `left[256]` / `right[256]` bus into connected `AudioIn` ports (summing stereo→mono cleanly for 1-in/1-out effects, and duplicating mono output to stereo when `AudioOut == 1`), calls `lilv_instance_run`, and writes wet stereo back to `left` / `right` with non-finite sample guarding.
3. **Worker, State & Assets:** `LV2_WORKER__schedule` runs off the producer thread and flushes responses in `end_run`. `LV2_STATE__interface` saves/restores POD/portable properties and embeds `state:mapPath` assets up to `8 MiB` per instance (`32 MiB` project total). Native plugin X11/GTK/Qt windows remain outside this host (`QT_QPA_PLATFORM=offscreen` is set prior to instantiation).

Plugs retain their upstream distribution packaging, licenses, and attribution. See the [LV2 worker specification](https://lv2plug.in/ns/ext/worker), [state specification](https://lv2plug.in/ns/ext/state), and [buffer-size specification](https://lv2plug.in/ns/ext/buf-size).
