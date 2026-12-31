# 0lab

0lab is a pocket music laboratory and keyboard-operated groovebox for CardputerZero, with a Linux desktop simulator. It combines a multitrack sequencer, instruments, effects, MIDI routing, and stereo WAV recording in a 320×170 interface. The current test build is **0.5.7**. [Implementation and verification status](docs/v2-implementation-plan.md)

## What you can do

- **Sequence and arrange.** Use polyphonic (with `0.25×`–`4×` zoom and destructive pattern transpose under `8 TOOLS`), monophonic, or drum editing in SEQ. On a note, cycle **6 PARAM** to **chance** and use B/M (±1) or K/N (±10) to set its chance of triggering on each pass, including MIDI output. New notes default to 100%. Build independent patterns and chains in PAT, and arrange them into polyrhythmic sections in SONG. On SEQ and PAT, `Ctrl+D` doubles and `Ctrl+H` halves the current pattern (`Ctrl+H` asks for confirmation). TRACKS shows track order, nondestructive transpose, and start patterns. MIXER gives you level, pan, mutes, solos, and stereo metering. Press Tab in MIXER to adjust the saved master level. The stereo limiter protects playback and master WAV captures.
- **Build sounds.** Use AMY Juno and DX-7 instruments, Schwung and built-in drum kits, installed LV2 instruments, external MIDI, and streamed WAV Audio tracks across up to 32 tracks. AMY shares a pool of 128 voices and 1024 oscillators rendered across multiple CPU cores on CardputerZero. New AMY tracks default to six voices. Audio tracks stream mono or stereo PCM/float WAVs off-callback per pattern with editable start, stop, loop bounds, 1/2/4/8-bar loop snap, automatic BPM detection, real-time varispeed (`RPCH`) or pitch-preserving `WSOLA` tempo sync, offline `SignalsmithStretch` rendering to `recordings/`, and semitone pitch/varispeed via TRACKS transpose. Each audio track has four insert slots for built-in effects or installed LV2 effects. AUTO edits parameter and MIDI CC automation. ROUTE/FX also handles macros and MIDI routing; press `Ctrl+M` anywhere for the full-screen Map Manager covering multi-destination Track/Global MIDI CC Learn, Grove Unit 8Encoder dials & push-buttons, M5Stack CardKB keys, unified script-ready Control/Action bindings (Mixer, Master Volume, FX Bypass, Patterns, Song, Transport, Navigation, and `script.*` hooks) via the 2-column `ADD MAPPING` browser, and 8Encoder → outgoing MIDI CC routes, and configure PaHUB2.1 / 8Encoder / CardKB devices under `SETUP → I2C DEV`.
- **Manage presets.** Press `Ctrl+P` to browse your AMY, drum and LV2 patch libraries by engine or save the active track's sound. Saved patches also appear in the ENG browser under User and, for LV2, under the instrument's presets. DX-7 tracks can import Yamaha single voices and banks from files or MIDI and export `.syx` files.
- **Build a Sample Drums kit.** In TRACKS choose **4 ADD → Sample Drums**, or choose **Drums → Sample Drums** in ENG. Choose **CR-78** or **DR-110** from Factory in Ctrl+P, or press Enter on a pad’s WAV card to assign your own sample. Each pad has two independent LFOs. On **LFO**, set **Dest**, **Wave**, **Depth** and **Freq** in the left and right columns. For a moving hat, try a slow pan sweep on one and a faster pitch wobble on the other. On a pad’s **TIME** page press Enter on **Name** to rename its lane. Leave it blank to use the sample filename without the extension. Set **Choke group** to 1–16 so a hit cuts off the other pads in that group. Ctrl+P saves whole kits. Select a User preset and press **8 EXPORT** to create a ZIP in `exports/NAME.0lab`. Send that single file. In **FILES → 8 ALL**, press Enter on it to install the kit in **Sample Drums → User**. [Pad controls](docs/0lab-navigation-map.html#pcm-keys) · [ENG layout](docs/0lab-screen-layouts.html#pcm-eng)
- **Play and record.** Press `L` for the cyan PLAY keyboard or drum pads. Press `7` to cycle velocity presets or use `Tab`, `C`, `Enter` to type any velocity from 1 to 127. On drums, `Tab` focuses VEL directly. On melodic tracks, `Tab` then `Enter` opens the scale and root picker. Drum pads show their names above the grey key letters with macros on or off. Melodic PLAY captures held-note lengths in DUB and TAKE. The project remembers the keyboard key, scale, and octave. Shift opens the step-entry keyboard, Alt opens performance controls, and `W` opens the tempo, metronome, and count-in panel.
- **Manage projects and audio.** FILES opens and saves `.0tr` projects, reads legacy `.ztrack` files, loads templates, and auditions WAV recordings. Import MIDI as new patterns from the MIDI tab or ALL. One Track starts with a new MIDI track, and you can choose an existing track as the destination for the new pattern. Record the stereo master with `Ctrl+R`. SETUP manages audio, MIDI, and the configurable display theme (`Default` built-in dark or `User` `[theme]` block in `~/.0lab.conf`, including a ready-to-uncomment Legacy Light example — see [Theming](docs/THEMING.md)). Open the MIDI Log with `Ctrl+L` or through SETUP to watch and filter MIDI input, output, and sequencer automation during playback.

In a scrolling list, **Page Up / Page Down** move by one screen and **Home / End** jump to the first or last item. On Zero use **Fn+L / Fn+M** and **Fn+K / Fn+N**. A one-pixel bar shows the visible portion of each list.

## Getting started

On **CardputerZero**, install the ARM64 Debian package and launch **0lab** from APPLaunch. The project build and packaging commands are documented in [BUILDING.md](BUILDING.md).

On a **Linux desktop**, install the dependencies listed in the build guide, then run:

```sh
cmake --preset linux-x86-64
cmake --build --preset linux-x86-64-dbg
./build/linux-x86-64/Debug/0lab
```

0lab opens in **SEQ**. Press `Ctrl+O`, then `C` to select TEMPLATES and Enter to load **Groove**. Press Space to play or stop, `1/2` to change tracks, and `3/9` to page. Use **F/Z/X/C** to move around the grid. In poly SEQ, Enter adds a note at the current gate and advances. **Tab → Enter** lists parameters. Press **C** from the parameter to focus **BAR**, then Enter, type a bar number and press Enter to jump. **X** or Tab returns to the grid. Press `L` to play the selected instrument, then Esc to return to the same screen. Press `Ctrl+S` to save your project.

A user manual will be available soon. For controls and screen layouts, open or download the canonical HTML guides and view them in a browser. [Navigation map](docs/0lab-navigation-map.html) · [Screen layouts](docs/0lab-screen-layouts.html) · [Hotkey reference](HOTKEYS.md)

Upcoming Phase 5 work includes online patch sync, pending owner approval, followed by integrated Phase 5 sign-off. [Phase 5 roadmap](docs/v2-implementation-plan.md#phase-5--0lab-identity-global-views-workflow-extensions-and-release-sign-off)

## Screenshots

| <!-- --> | <!-- --> |
| --- | --- |
| **Polyphonic SEQ**                                                               | **Monophonic Acid SEQ**                                                                                         |
| ![Polyphonic sequencer with live color-coded parameter strip](screenshot/seq-poly.png)  | ![Monophonic acid sequencer with slide and live parameter strip](screenshot/seq-mono.png)                |
| **Direct SEQ parameter entry** | **Jump to bar** |
| ![Direct SEQ parameter value entry](screenshot/seq-parameters.png) | ![Jump to a numbered bar](screenshot/seq-bar.png) |
| **SHIFT keyboard (FULL)** | **SHIFT keyboard (COMPACT)** |
| ![SHIFT FULL ortholinear keyboard overlay](screenshot/shift-keyboard.png) | ![SHIFT COMPACT single-bar header](screenshot/shift-keyboard-compact.png) |
| **SEQ Copy Settings** | **ENG Synth Parameters** |
| ![Selective Copy Settings checkboxes](screenshot/seq-copy-settings.png) | ![AMY synth engine showing oscillator controls](screenshot/eng-synth.png) |
| ![Sample Drums page chooser](screenshot/eng-sample-pages.png) | ![Sample Drums lanes](screenshot/seq-drums.png) |
| ![Sample Drums sample and tuning](screenshot/eng-pcm.png) | ![Sample Drums trigger, duration and pitch](screenshot/eng-pcm-time.png) |
| ![Sample Drums dual LFOs](screenshot/eng-pcm-lfo.png) | Each LFO restarts on the hit. [Modulation controls](docs/0lab-screen-layouts.html#pcm-eng) |
| **SONG matrix**                                                                  | **MIXER**                                                                                                       |
| ![Song arrangement with two sections and track assignments](screenshot/song.png) | ![Mixer with track and master strips](screenshot/mixer.png)                                                     |
| **Patch Manager**                                                                | **TIME & TRANSPORT**                                                                                            |
| ![Patch Manager](screenshot/patch-manager.png)                                   | ![Time and Transport popover with tempo, swing, metronome and count-in controls](screenshot/time-transport.png) |
| **Map Manager (`Ctrl+M`)** | **Map Manager — Add Target** |
| ![Full-screen Map Manager](screenshot/map-manager.png) | ![Two-column unified target browser](screenshot/map-manager-add.png) |
| **PLAY keyboard** | **Velocity entry** |
| ![PLAY keyboard](screenshot/play-keys.png) | ![Enter a velocity from 1 to 127](screenshot/play-velocity-entry.png) |
| **Drum pads with macros** | **Drum pads without macros** |
| ![Drum names above grey key letters](screenshot/play-pads.png) | ![The same drum labels with macros hidden](screenshot/play-pads-no-macros.png) |
| **I2C Devices (`SETUP > I2C DEV`)** | **SEQ Settings (`SETUP > SEQ SET`)** |
| ![Full-screen I2C Devices panel](screenshot/setup-i2c-devices.png) | ![SEQ Settings submenu](screenshot/setup-seq-settings.png) |
| **MIDI LOG in SETUP** | **MIDI Log** |
| ![MIDI LOG selected in SETUP](screenshot/setup-midi-log.png) | ![MIDI Log](screenshot/midi-log.png) |
| **FILES MIDI tab** | **Audio Track ENG** |
| ![MIDI file list](screenshot/files-midi.png) | ![Audio track ENG with WAV path, start/stop and loop bounds](screenshot/eng-audio.png) |
| **SETUP** | **About** |
| ![SETUP devices and diagnostics](screenshot/setup.png) | ![About 0lab](screenshot/about.png) |

Browse the [screenshot gallery](screenshot) for the other screens!


## Development

- [Build and packaging](BUILDING.md), [track workspace and project formats](docs/track-workspace.md), [theming and configuration](docs/THEMING.md), and [performance verification](docs/performance-baseline.md)
- [External audio, MIDI and Grove](docs/external-io.md), [LV2 inventory](docs/zero-lv2-inventory.md), and [drum models](docs/drum-models.md)
- The display uses the [Dina 2.93 BDF fonts](https://www.donationcoder.com/forum/topic/36049/) by Joergen Ibsen. Sources and license are in [assets/fonts/dina](assets/fonts/dina).

After building the desktop simulator, run these checks from the repository root:

```sh
bash tests/check-track-timeline.sh
bash tests/check-polyphonic-engine.sh
bash tests/check-input-router.sh
bash tests/check-track-canvas.sh
```

## Attribution and Licenses

0lab uses CardputerZero Template, AMY, LVGL, and the Schwung drum models. The vendored sources and applicable license notices are included in the repository and installed in the package documentation directory.

The combined executable includes GPL-3.0-only code and is distributed under GPL-3.0-only, with the additional attribution and modified-port terms in [the 6W6 notice](third_party/schwung-6w6/NOTICE), [the 8W8 notice](third_party/schwung-8w8/NOTICE), and [the 9W9 notice](third_party/schwung-9w9/NOTICE). Other components retain their own licenses.

6W6 by A Thousand Details — https://github.com/athousanddetails/schwung-6W6

0lab's 6W6 integration is a modified port and is not endorsed by A Thousand Details.

8W8 by A Thousand Details — https://github.com/athousanddetails/schwung-8W8

0lab's 8W8 integration is a modified port and is not endorsed by A Thousand Details.

9W9 by A Thousand Details — https://github.com/athousanddetails/schwung-9W9

0lab's 9W9 integration is a modified port and is not endorsed by A Thousand Details. Its sampled-metal voices use Aaron Reichow's original CC0 recordings, converted to 44.1 kHz for the upstream player; see the [9W9 sample provenance](third_party/schwung-9w9/samples/README.md). The samples intentionally change the sound of those voices from upstream 9W9.
