# 0lab

0lab (formerly ZeroAcid) is a pocket music laboratory and keyboard groovebox for CardputerZero and Linux desktop. It opens directly into **SEQ `[Q]`** on an independent-track project (32 tracks for up to 16 internal AMY / Schwung / LV2 instruments and 16 external MIDI tracks), with a per-track 4-slot insert FX chain, pattern bank & chain arranging, parameter/CC automation, and stereo WAV recording.

- **Canonical Controls & Navigation:** [docs/zeroacid-navigation-map.html](docs/zeroacid-navigation-map.html) and [HOTKEYS.md](HOTKEYS.md)
- **Canonical 320×170 Screen Specs:** [docs/zeroacid-screen-layouts.html](docs/zeroacid-screen-layouts.html)
- **Workspace Architecture & Formats:** [docs/track-workspace.md](docs/track-workspace.md) and [docs/v2-implementation-plan.md](docs/v2-implementation-plan.md)

## Quick Control Overview (v2)

Every screen fits a fixed 320×170 layout (`18 px` Header with Ribbon Pips · `16 px` Context/Soft-Ribbon Bar · `120 px` Workspace · `16 px` `57 px`-aligned Softkeys `<3 [4..8] 9>`) driven by two thumb zones and non-overlapping modifier layers:

| Zone / Key | Role |
| --- | --- |
| `1 / 2` | Select previous / next track (`T-01..32`, preserves active ribbon screen) |
| `<3 / 9>` | Horizontal paging: bars, 8-track banks, or parameter pages |
| `4, 5, 6, 7, 8` | Five softkeys aligned directly above physical keys `4–8` (`6:PROP` cycles active `[PROP]` on `SEQ`) |
| `F / Z / X / C` | Left-thumb D-pad (`▲ ◀ ▼ ▶`) moves cursor without editing data |
| `K / B N M` | Right-thumb M8 value pad (`B/M` `±1` fine, `K/N` `±10`/oct/bar coarse) edits active `[PROP]` |
| `P Q A E R L` | 1-key Track Ribbon jumps: **PAT `[P]` ↔ SEQ `[Q]` ↔ AUTO `[A]` ↔ ENG `[E]` ↔ FX/ROUTE `[R]` ↔ PLAY `[L]`** |
| `T I S W O U` | 1-key Global / Overlay jumps: **TRACKS `[T]`**, **MIXER `[I]`**, **SONG `[S]`**, **TIME `[W]`**, **FILES `[O]`**, **SETUP `[U]`** |
| `G` | Go-To leader (`G 12`, `G 3p1`, `G 12r`, `G p4 ↵`, `G G` previous screen) |
| `V` + `F/Z/X/C` | Scope selection (`V` Beat → `VV` Bar → `VVV` Pattern) + plain arrows |
| `Shift` (Purple) | Music only (`[🎹 KEYB]`): `A..K` / `Q..I` 16 notes or drum pads, `Z/C` step, `X` accent, `V/B` oct, `N` chord, `M` tie |
| `Alt` (Mint) | Live console (`[🎛 PERF]`): `1–8` mutes, 8 vertical Macros (`Q/A..I/K`) or 16 Drum Mutes, BPM/Tap, Snap (`Alt+↵` / `Alt+⌫`) |
| `0` · `Space` | `0`: MPC Rec (`●DUB` tap / `●TAKE` hold) · `Space`: instant Play / Stop |
| `Esc` · `Ctrl+Esc` | `Esc`: back/cancel (**Hold ≥700 ms**: Quit to Home) · `Ctrl+Esc`: MIDI & Audio Panic |
| `Fn+A/S/D/U/I` | Reserved hardware audio mute, volume, and screen brightness |

## AMY Lab

[AMY Lab on the Zero](experiments/amy-zero-live/README.md) is a separate two-track polyphonic sequencer with a step editor, AMY instruments, USB MIDI recording, and named projects.

## Instrument Display

The 320×170 editor uses the official [Dina 2.93 BDF strikes](https://www.donationcoder.com/forum/topic/36049/) by Joergen Ibsen. The original assets and MIT notice are in `assets/fonts/dina`. Regenerate the compiled glyph rows with `python3 tests/generate-dina.py`. The desktop and device builds use the same glyph rows.

| Face | Advance | Ascent + descent | Uses |
| --- | ---: | ---: | --- |
| 6 pt regular | 6 px | 8 + 2 px | Ribbon pips, headers, softkeys, timeline ruler, labels |
| 8 pt regular | 7 px | 10 + 3 px | Track title, notes, control values, dialogs |
| 8 pt bold | 7 px | 10 + 3 px | Active screen title, focused `[PROP]` / faders |

Set `ZEROACID_DRAW_TIMING=1` to log mean and p95 canvas draw times while playing. The existing missing-frame log is printed when playback stops.

## Audio, Per-Track FX, and Editor Access

Track projects run at 44,100 Hz stereo in 256-frame render quanta (`5.805 ms`). Keyboard edits, drawing, and waveform/meter reads run on the UI thread under the engine lock while the audio producer renders stereo master blocks into a lock-free ring queue consumed by the device audio callback (SDL on desktop, miniaudio/PulseAudio on the Zero). Master WAV recording (`Ctrl+R`) captures the pre-conversion 44,100 Hz stereo S16 stream to `~/.local/share/0lab/recordings/0lab-<timestamp>.wav` (honoring `$XDG_DATA_HOME`).

Each track supports an AMY synth voice pool (Juno / DX7 patches within the shared 32-voice / 208-oscillator project budget), a Schwung/built-in drum kit (6W6, 8W8, 9W9, 808, 909, 606, 808 Early, CR-78), a hosted LV2 instrument, or external MIDI, followed by a 4-slot insert FX chain supporting zero-allocation built-in DSP effects and hosted LV2 audio effect plugins (`calf-plugins`, `dragonfly-reverb-lv2`, `dpf-plugins-lv2`). Bypassed slots are skipped with zero CPU cost, and idle effect tails auto-gate at `-84 dBFS`.

See [docs/track-workspace.md](docs/track-workspace.md) for pattern capacities, `.0tr` persistence (and legacy `.ztrack` read compatibility), undo history (32 states / 128 MiB budget), and embedded LV2 asset rules.

## Build and Package

On Linux, install CMake 3.31 or newer, Ninja, GCC, and the SDL2, FreeType, libpng, libjpeg, zlib, fmt, Lilv and LV2 development packages. Build and run the desktop simulator:

```sh
cmake --preset linux-x86-64
cmake --build --preset linux-x86-64-dbg
./build/linux-x86-64/Debug/0lab
```

Use `linux-x86-64-rel` for Release builds. See [BUILDING.md](BUILDING.md) for macOS/Windows presets, CardputerZero cross-compilation (`cmake --workflow --preset cp0-cross-package`), and `docs/rev12-build.md` for dependency version pins.

## Tests, WAV Export, and Profiling

```sh
bash tests/check-track-timeline.sh
bash tests/check-polyphonic-engine.sh
bash tests/check-external-core.sh
./build/linux-x86-64/Debug/0lab --export-wav pattern.wav
```

Additional regression scripts live under `tests/` (`check-ajr.sh`, `check-drum-recording-stress.sh`, `check-lv2-workflow.py`, `check-expressive-workflow.py`, `compare-rates.sh`, `check-scenes.sh`). See [docs/performance-baseline.md](docs/performance-baseline.md) for physical Zero profiling methodology.

## External MIDI, Audio, LV2, and Grove

Press **`U`** (`SETUP`) or **`R` → Pg 3** (`ROUTE / FX`) for device endpoints, MIDI channels, sync, and Grove Unit 8Encoder bindings. See:

- [docs/external-io.md](docs/external-io.md) — MIDI implementation, USB gadget/host tests, Grove 8Encoder (`0x41` on `/dev/i2c-1`)
- [docs/zero-lv2-inventory.md](docs/zero-lv2-inventory.md) — Installed LV2 instrument and FX bundles and host isolation rules
- [docs/drum-models.md](docs/drum-models.md) — Drum kit mappings, CR-78 lanes, and DSP calibration notes

## Attribution and Licenses

ZeroAcid uses CardputerZero Template and the miniacid editor, engine and default scene by Hector Urtubia. The vendored sources, revision and applicable license notices are included in the repository, with notices in the package. [miniacid source and notices](third_party/miniacid/README.md)

The combined executable includes GPL-3.0-only code and is distributed under GPL-3.0-only, with the additional attribution and modified-port terms in [the 6W6 notice](third_party/schwung-6w6/NOTICE), [the 8W8 notice](third_party/schwung-8w8/NOTICE), and [the 9W9 notice](third_party/schwung-9w9/NOTICE). Other components retain their own licenses.

6W6 by A Thousand Details — https://github.com/athousanddetails/schwung-6W6

ZeroAcid's 6W6 integration is a modified port and is not endorsed by A Thousand Details.

8W8 by A Thousand Details — https://github.com/athousanddetails/schwung-8W8

ZeroAcid's 8W8 integration is a modified port and is not endorsed by A Thousand Details.

9W9 by A Thousand Details — https://github.com/athousanddetails/schwung-9W9

ZeroAcid's 9W9 integration is a modified port and is not endorsed by A Thousand Details. Its sampled-metal voices use Aaron Reichow's original CC0 recordings, converted to 44.1 kHz for the upstream player; see the [9W9 sample provenance](third_party/schwung-9w9/samples/README.md). The samples intentionally change the sound of those voices from upstream 9W9.
