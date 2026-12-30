# ZeroAcid External I/O & MIDI Specification

Open **SETUP `[U]`** (or **`Ctrl+U`**) for shared audio/MIDI device and Grove configuration. Use `F/X` (`▲/▼`) to select a row, `Z/C` (`◀/▶`) or `K/B N M` to change values/endpoints, `↵ OK` to toggle or edit an endpoint name (`Sym` unlocks symbol input in text prompts), `Ctrl+S` to save & apply, and `Esc` to return. USB Audio Out replaces the app's local monitor; disabling it restores local playback at 44,100 Hz.

For per-track MIDI channels, output ports, Program Change, outgoing CC numbers, and 16-pad Drum Note Mapping, press **`R`** (**`ROUTE / FX`**) and page with **`9>`** to **Pg 3 (MIDI & Drum-Map I/O)** — or use **`E` (`ENG`)** on External MIDI tracks.

## Configuration and `[hotkeys]` Overrides

The factory file is `/etc/zeroacid.conf`. On first launch ZeroAcid copies `$XDG_CONFIG_HOME/zeroacid/zeroacid.conf` or `/etc/zeroacid.conf` to `~/.zeroacid.conf`. Existing home files override factory defaults, and Setup saves atomically while preserving comments and unrelated sections.

The canonical v2 key scheme is documented in [docs/0lab-navigation-map.html](0lab-navigation-map.html) and [HOTKEYS.md](HOTKEYS.md). Physical system control keys (`Fn+A/S/D/U/I`) remain reserved globally and honor `global.system_*` configuration aliases in `~/.0lab.conf`.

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

### C. Grove I2C: PaHUB2.1 (`0x70..0x77`), Unit 8Encoder (`0x41`) & CardKB (`0x5F`)

- On CardputerZero, enabling I2C in **SETUP `[U]`** → **`I2C DEV`** (default `/dev/i2c-1`) automatically enables Grove 5 V power (`/sys/class/leds/grove_5v_out/brightness`) and the I2C1 mux (`/sys/class/leds/grove_fun/brightness`).
- **Plug-and-play topology discovery:** 0lab scans `/dev/i2c-1` for direct Unit 8Encoder (`0x41`), direct M5Stack CardKB (`0x5F`), and M5Stack PaHUB2.1 I2C hubs (`0x70..0x77`, channels `0–5`) with downstream 8Encoders and CardKBs. Inspect live topology and configure per-unit step sensitivity (`Fine ±1` / `Std ±2` / `Fast ±4`) in **SETUP `[U]` → `I2C DEV` (`↵ OK`)**.
- **Explicit 1..N routing & unified Control Registry (`Ctrl+M` Map Manager):** 8Encoder dials/buttons and CardKB keys use explicit mappings only (unmapped dials stay off and unmapped CardKB keys do nothing; `Alt` `[🎛 PERF]` `M1–M8` remain independent). Arm Learn (`6 LRN` on ENG or `5 LEARN` in FX / Map Manager) on any synth or LV2/FX parameter to bind MIDI CC or 8Encoder dials with full `1..N` fan-out, Add/Replace collision handling, `DEPTH`, `OFFS`, and Track/Global scope. Press **`7 ADD`** in **`Ctrl+M` Map Manager** to open the 2-column **`ADD MAPPING`** browser (`MIXER`, `SEQ`, `FX BYP`, `TRNSP`, `PAT/PAD`, `SONG`, `NAV`, `MIDI OUT`, `SCRIPT`) — covering Master Volume, Track Level/Pan/Mute/Solo/Transpose (both continuous `track.<id>.transpose` and discrete `±1`/`±12`/`0` semitone triggers), SEQ step Pitch/Velocity/Gate/µ-timing/Probability/Scope, per-slot FX bypass, Pattern queuing, Pad mute, Song section launch, Transport (`Play/Stop`, `DUB`, `TAKE`, `WAV`, `BPM`, `Swing`, `Tap Tempo`, `PANIC`, Snapshots), screen/patch/track/cursor navigation (`nav.cursor.x/y`, `nav.up/down/left/right/ok/back`), script-ready `script.*` hooks, and `1..N` outgoing MIDI CC routes — and arm Learn immediately. 8Encoder dials bound to Track Transpose, `seq.*`, or `nav.cursor.*` send signed relative ticks (nudging from the selected note's current value without jumping, respecting per-dial Fine `±1`), while MIDI CC maps `0–127` directly. Learn enforces strict input-to-target type gating: discrete inputs (8Encoder push-buttons, CardKB keys, MIDI notes) bind **only** `Toggle` or `Trigger` actions, while continuous inputs (8Encoder dials, MIDI CC) bind **only** `Range` controls. Unmapped 8Encoder push-buttons keep toggling per-dial Fine (`±1`), while mapped push-buttons fire their bound action without toggling Fine. Unmapped dial LEDs stay off (`RGB 0,0,0`); mapped dials scale brightness smoothly with their `0–127` MIDI value and support per-dial custom colors (`Auto`, 9 presets, or custom `RGB`) via the `LED` field (`Enter` for the 2-pane Presets / `Tab` RGB picker) in Map Manager. All routing, LED colors, and typed `ControlBinding`s support live-transport `Ctrl+Z`/`Ctrl+Y` undo/redo and persist in `.0tr` v23 projects.

Official hardware references: [Cardputer Zero usage](https://docs.m5stack.com/en/compute/cardputerzero/usage) and [ADB](https://docs.m5stack.com/en/compute/cardputerzero/adb).

## Host Checks

```sh
bash tests/check-external-core.sh
python3 tests/check-external-midi.py build/linux-x86-64/Debug/zeroacid
```
