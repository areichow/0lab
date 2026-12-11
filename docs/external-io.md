# ZeroAcid External I/O & MIDI Specification

Open **SETUP `[U]`** (or **`Ctrl+U`**) for shared audio/MIDI device and Grove configuration. Use `F/X` (`▲/▼`) to select a row, `Z/C` (`◀/▶`) or `K/B N M` to change values/endpoints, `↵ OK` to toggle or edit an endpoint name (`Sym` unlocks symbol input in text prompts), `Ctrl+S` to save & apply, and `Esc` to return. USB Audio Out replaces the app's local monitor; disabling it restores local playback at 44,100 Hz.

For per-track MIDI channels, output ports, Program Change, outgoing CC numbers, and 16-pad Drum Note Mapping, press **`R`** (**`ROUTE / FX`**) and page with **`9>`** to **Pg 3 (MIDI & Drum-Map I/O)** — or use **`E` (`ENG`)** on External MIDI tracks.

## Configuration and `[hotkeys]` Overrides

The factory file is `/etc/zeroacid.conf`. On first launch ZeroAcid copies `$XDG_CONFIG_HOME/zeroacid/zeroacid.conf` or `/etc/zeroacid.conf` to `~/.zeroacid.conf`. Existing home files override factory defaults, and Setup saves atomically while preserving comments and unrelated sections.

The canonical v2 key scheme is documented in [docs/zeroacid-navigation-map.html](zeroacid-navigation-map.html) and [HOTKEYS.md](HOTKEYS.md). Physical system control keys (`Fn+A/S/D/U/I`) remain reserved globally and honor `global.system_*` configuration aliases in `~/.zeroacid.conf`.

## External MIDI Behavior

- External tracks (`TrackType::Midi`) select a per-track output port, send channel (`1–16`), optional Program Change (`1–128` sends MIDI `PC 0–127`), receive channel (for recording & CC learn), **Input Thru** (`Off` still records MIDI in; self-port echo is suppressed), and **Sync** (`Off`, `Clock`, `Clock + Transport`).
- **External ENG and MIDI I/O.** On an external track, use **4 PRT** to select the output, **5 CHN** to focus and cycle Send, Receive and Thru, and **7 SNC** to cycle the project-wide sync mode. Select Program with F/Z/X/C and press Enter to resend it. On a CC card, **6 CC#** in ENG or **8 CC#** on MIDI I/O switches B/M and N/K to editing the CC number. Enter leaves number editing. On MIDI I/O, **6 THR** toggles monitoring directly. Switching Thru off releases monitored notes and still allows MIDI recording. A saved port stays selected when it is disconnected.
- Outgoing notes emit at the rendered 256-frame audio block (`5.805 ms` at 44.1 kHz). Sequence, live `[🎹 KEYB]` / `PLAY [L]`, MIDI monitoring, and sustain (`CC 64`) share note ownership per destination pitch so releasing one source never cuts another held owner.
- **24 PPQN Clock & SPP:** Clock tracks global BPM independently of track swing. Starting mid-song with `Clock + Transport` sends MIDI Song Position Pointer (`0xF2` in sixteenths, up to 14-bit `16,383` sixteenths) followed by `Continue` (`0xFB`).
- **Grove Unit 8Encoder & Macro Mapping:** Page 2 of **`ROUTE / FX [R]`** maps the 8 Grove encoders and `Alt` (`[🎛 PERF]`) vertical sliders `Q/A..I/K` to AMY/Schwung parameters, LV2 controls, or per-track FX slot parameters. MIDI CC learn binds any incoming non-reserved CC (`0–119`, excluding `CC 64` sustain and `CC 120–127` channel mode) on the track's receive channel.

- **Drum routing.** On a drum track, **E, 8 RTE** opens the pad map. **R, 9, 9** opens its routing cards. Tab switches between them and restores the focus in each pane. In the pad grid, **8 IN/OUT** chooses which note to edit, **F/Z/X/C** selects a kit lane, **B/M** changes its note by one and **N/K** by ten. Input pitches must be unique within the kit. **4 PRT** chooses an opt-in drum destination and **5 CHN** exposes its send and receive channels. With a destination set, sequenced hits, keyboard hits and monitored MIDI hits mirror to the mapped output notes. MIDI hits arriving from that same destination still trigger the local kit, with no outbound echo. Moving the output note while a pad is held preserves its original wire release. The project's authored drum pitches use kit notes. Older projects load with drum output disconnected and keep their input maps.

## MIDI Reference Chart

| Feature | Receive | Send |
| --- | --- | --- |
| Notes | Note On, Note Off, vel-0 Note On | Sequenced/live Note On & Note Off (Mono overlap sends new Note On before old Note Off for legato synths) |
| Velocity | `1–99` normal, `100–127` accent | `85` normal, `115` / `127` accent |
| Sustain | CC 64 (`>=64` hold) | Mirrors held sustain on external tracks |
| Panic (`Ctrl+Esc`) | CC 120 (All Sound Off) / CC 123 (All Notes Off) | Sends All Notes Off + tracked note releases across active channels/endpoints |

### Default GM-Style 8-Lane & Schwung Drum Note Map

| Note | Lane | Note | Lane |
| --- | --- | --- | --- |
| `36` | Kick | `49` | Cymbal (`6W6`/`8W8`) / Crash (`9W9`) |
| `38` | Snare | `51` | Ride (`9W9`) |
| `42` | Closed Hat | `64, 63, 62` | Low, Mid, High Conga (`8W8`) |
| `46` | Open Hat | `75, 70, 56` | Claves, Maracas, Cowbell (`8W8`) |
| `45 / 50` | Low Tom / High Tom | `47 / 37` | Mid Tom / Rim (`8W8`, `9W9`) |
| `39` | Clap | | *(Remappable per lane in `ROUTE / FX [R]` Pg 3)* |

## Cardputer Zero Connection Checks

The bundled BSP filesystem targets Debian 13 (trixie). Read-only hardware discovery runs via:

```sh
sh tests/probe-zero-io.sh
```

### A. Computer Recording the Zero over USB-C2 (Device / Slave Switch Up/Left)

- Configure the composite USB gadget for bidirectional USB Audio + USB MIDI 1.0 (alongside ADB if supported), select the gadget PCM in **SETUP `[U]`**, and monitor/record from a host DAW on the same USB-C2 cable.

### B. Zero Hosting Peripherals (Host Switch Down/Right)

- Connect USB MIDI controllers (`CH345` etc.) or USB audio interfaces via USB-A or USB-C1 hub. Choose the raw ALSA MIDI endpoint in **SETUP `[U]`** or **`ROUTE / FX [R]` Pg 3**. Unplugging an external audio interface falls back to local speakers safely.

### C. Grove Unit 8Encoder (`I2C1`, Address `0x41`)

- Enable **I2C1** and external 5 V Grove power on the Zero, attach Unit 8Encoder at `0x41`, and enable Grove in **SETUP `[U]`**. Encoders `1–8` mirror the active track's 8-Macro bank (shown on **`ROUTE / FX [R]` Pg 2** and **`Alt` `[🎛 PERF]`**) and stay synchronized with MIDI CC and UI edits.

Official hardware references: [Cardputer Zero usage](https://docs.m5stack.com/en/compute/cardputerzero/usage) and [ADB](https://docs.m5stack.com/en/compute/cardputerzero/adb).

## Host Checks

```sh
bash tests/check-external-core.sh
python3 tests/check-external-midi.py build/linux-x86-64/Debug/zeroacid
```
