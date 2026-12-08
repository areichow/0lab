# ZeroAcid

ZeroAcid is a keyboard groovebox for CardputerZero and desktop. It opens a blank track project with AMY bass, AMY chords, and Schwung drums. Add installed LV2 instruments or external MIDI, arrange independent patterns and chains into songs, automate controls, and record the stereo master to WAV.

Press **Ctrl+O, V, Space** for the mixed LV2 song, or **Ctrl+O, G, Space** for the built-in-engine example. **Alt+1/Alt+2** select tracks. **Ctrl+I** opens Instrument or Routing, **Ctrl+L** opens Controls, **Ctrl+Shift+Y** opens Mixer, and **Ctrl+U** opens device setup. **Esc** shows the shortcuts. [Track workspace and physical keys](docs/track-workspace.md)

Use **Ctrl+Shift+T** for v5 Groovebox projects and **Ctrl+J** for Legacy MiniAcid scenes. Press the workspace shortcut again to return to the track workspace. [v5 Groovebox reference](docs/polyphonic.md)

## AMY Lab

[AMY Lab on the Zero](experiments/amy-zero-live/README.md) is a separate two-track polyphonic sequencer with a step editor, AMY instruments, USB MIDI recording, and named projects.

## Legacy keyboard

| Key | Action |
| --- | --- |
| Space | Play or stop |
| Fn+L / Fn+M | Previous / next main page |
| Alt+L / Alt+M | Previous / next card, including automation |
| Fn+F / Z / X / C | Move up / left / down / right |
| Tab / Shift+Tab | Move focus forward / backward |
| Esc or Fn+H | Contextual help |
| 1–0 | Mute 303A, 303B, kick, snare, closed hat, open hat, mid tom, high tom, rim, clap |
| Ctrl+R | Start or finish recording the master mix while playing |
| Ctrl+S | Save the current scene |
| Ctrl+Q | Exit to the launcher |
| Fn+J | Take a screenshot |

```text
               D          F          G          H
               ↑          ↑          ↑          ↑
303 knobs    Cutoff    Resonance   Envelope    Decay
Bass step      Note      Octave
               ↓          ↓          ↓          ↓
               Z          X          C          V
```

Desktop aliases include arrow keys, Page Up/Down, brackets and Ctrl+Left/Right for main pages, Ctrl+Up/Down for cards, F1 for help, and Print Screen for screenshots. Sym+U/I gives brackets on the Zero. A/S remain aliases for D/F on the 303 knobs and bass steps. Use T / Shift+T to advance or go back through oscillator choices.

- On a bass step, Q toggles slide and W toggles accent. On the pattern row, Q/W select pattern slots.
- On a drum step, Enter toggles a hit. W toggles accent. Backspace clears a bass note or song cell.
- On automation, press Tab to reach the graph. Arrow keys move the cursor, Enter toggles a node, Backspace removes it, and Alt+Left/Right jumps between nodes.
- On Song, Q–I assign a pattern to the focused cell. Alt+Up/Down changes the bank and slot, or moves the playhead with PLAYHD focused. Shift+arrows selects cells for copy, cut or paste. M toggles Song mode and Ctrl+L toggles the selected loop.

### Whole-pattern edits

These commands work on either main 303 pattern grid or the main drum grid. They apply to the displayed pattern during playback and keep the edit cursor in place.

| Shortcut | Bass | Drums |
| --- | --- | --- |
| Alt+D / Alt+C | Transpose one semitone up / down | Shift hits one lane up / down, with wraparound. Shared accents stay put. |
| Alt+F / Alt+V | Rotate all steps right / left | Rotate hits and shared accents right / left |
| Alt+R or apostrophe | Copy steps 1–8 over 9–16 | Copy steps 1–8 over 9–16 |

Repeat copies rests, hits, accents and slides as applicable, overwrites the destination, and leaves the clipboard intact. On the Zero, **Sym+D** types apostrophe. Hold Alt+D/C or Alt+F/V to repeat a transform. The half-copy runs once per press. Bass transposition skips rests. B4 stays at the upper limit and transposing C1 down creates a rest.

Open **Esc** or **Fn+H** for contextual Help. Use the arrows to see the page’s other commands, including the pattern transforms and shared shortcuts. See the [engine parameter guide](docs/engine-parameters.md) for the card ring, kit controls, automation, and Zero keyboard sequence.

## Instrument display

The 320×170 editor uses the official [Dina 2.93 BDF strikes](https://www.donationcoder.com/forum/topic/36049/) by Joergen Ibsen. The original assets and MIT notice are in `assets/fonts/dina`. Regenerate the compiled glyph rows with `python3 tests/generate-dina.py`. The desktop and device builds use the same glyph rows.

| Face | Advance | Ascent + descent | Uses |
| --- | ---: | ---: | --- |
| 6 pt regular | 6 px | 8 + 2 px | Lane labels, tempo, hints and help |
| 8 pt regular | 7 px | 10 + 3 px | Notes, control values and notifications |
| 8 pt bold | 7 px | 10 + 3 px | Page titles and focused values |

Mint means playback, rose marks recording, and lavender, blue, and peach identify 303A, 303B, and drums. A pale outline marks edit focus. A bass tile uses a rising stroke for slide and a square for accent. An X marks a muted part or lane.

Set `ZEROACID_DRAW_TIMING=1` to log mean and p95 canvas draw times while playing. The existing missing-frame log is printed when playback stops.

## ajrAcid sounds

- On **303A Params**, from **saw**, press **T** three times for **juno**. Press **T** again for **analog** and once more for **pwm**. **Shift+T** steps back. Press **Fn+M** twice for **303B Params** and choose a different oscillator there.
- From the default knob focus on a 303 Params page, press **Fn+C** five times to focus **FLT**. From **lp**, press **Fn+F** three times to select **AJR LP**. The other voice keeps its own filter. On desktop use Right and Up for those Fn arrows.
- From **303A Params**, press **Fn+M** four times to reach drums, then **Alt+M** for the drum settings. From the initial setting, press **Fn+C** five times to focus **KIT** and **Fn+X** five times to wrap from 808 through 9W9, 8W8, 6W6 and CR-78 to 808 Early. **808 Early** preserves the seven revision-10 808 voices and the earlier clap.
- Use **Ctrl+S** to keep the sound choices. Oscillator, filter, and kit lanes on the automation pages include the new choices. An older scene with no stored filter selector defaults to LP.

From the built-in scene, isolate the filter with **2, 3, 4, 5, 6, 7, 8, 9, 0**. Start playback, focus FLT, then use **Fn+F** three times for AJR LP and **Fn+X** three times to return to LP. For the clap A/B, leave only **CP** unmuted and switch between 808 and 808 Early on **KIT** with five **Fn+X** or three **Fn+F** presses.

Run the AJR scene and editor regressions and regenerate the labeled audition from a clean checkout with a C++17 compiler and Python 3.

```sh
bash tests/check-ajr.sh
```

The command keeps scene files in temporary storage and writes the WAV and labels to `dist/ajr-audition/`. For the native-rate ADV A/B, add an output directory and an ajrAcid checkout containing `ajracid-20260116`. This optional comparison also uses FFmpeg.

```sh
bash tests/check-ajr.sh dist/ajr-audition .local/ajrAcid
```

## Legacy scene saves

Use **Ctrl+S** to save the current scene or **Project → Save As** to name a copy. **Project → Load** lists scenes by basename. Names accept letters, digits, hyphens and underscores. On Linux the app data directory is `$XDG_DATA_HOME/zeroacid` or `~/.local/share/zeroacid`.

To import an original MiniAcid ADV JSON scene, copy it into that directory as `name.json` and relaunch ZeroAcid. Existing rev3 `name.adv` saves work in place. If both files exist, **Load** uses `name.adv`. Discovery leaves both files intact. Saving an imported scene writes `name.adv` and keeps the original `name.json`. Rename a copy of the JSON file to give it an independent entry.

Save notifications report success or failure. After resolving a write problem, press **Ctrl+S** to retry. A failed load keeps the open scene, and the dialog shows “Load failed.” If the remembered scene cannot be parsed at startup, the built-in scene opens under an unused recovery name so auto-save on transport stop leaves the damaged file intact.

## Live recording

Start playback with **Space** and press **Ctrl+R**. The red square in the title indicates capture. Press **Ctrl+R** again, stop transport with **Space**, or exit with **Ctrl+Q** to finalize. Recordings go in the `recordings/` subdirectory of the app data directory as `zeroacid-<timestamp>[-<suffix>].wav`.

Each Legacy take is a 44,100 Hz, signed 16-bit mono PCM WAV of the master mix sent to playback, including edits, mutes and effects. A disk or recording-queue error rejects the take and shows an error. CLI export remains available below.

## Audio and editor access

In Legacy, the editor and sound producer share one MiniAcid instance. Keyboard edits, drawing and waveform reads run on the UI thread under the same engine lock. The producer tries the lock between 256-frame blocks and leaves queued audio available while the UI holds it. The device callback drains a preallocated single-producer queue with no engine access, allocation or file I/O. It fills any shortage with silence and reports missing engine frames after playback closes.

The Legacy master format is 44,100 Hz signed 16-bit mono. Groovebox uses stereo at the same rate. SDL handles desktop output conversion. On the Zero, miniaudio streams to the default PulseAudio sink. The audio queue holds up to 2,048 rendered frames before output. The backend separately requests three 512-frame periods and logs the negotiated stream and buffer attributes.

## Build and package

On Linux, install CMake 3.31 or newer, Ninja, GCC, and the SDL2, FreeType, libpng, libjpeg, zlib, fmt, Lilv and LV2 development packages. Build and run the simulator.

```sh
cmake --preset linux-x86-64
cmake --build --preset linux-x86-64-dbg
./build/linux-x86-64/Debug/zeroacid
```

The existing macOS and Windows presets are listed by `cmake --list-presets`. For a CardputerZero package, put `aarch64-linux-gnu-gcc` and `aarch64-linux-gnu-g++` on `PATH`. The cross toolchain downloads the Zero BSP sysroot on first configure. Build the release and Debian package with the existing workflow.

```sh
cmake --workflow --preset cp0-cross-package
```

Use `--editor-240` with the simulator to use the compact 240×135 viewport with the legacy text face. The workflow writes `dist/zeroacid_0.2.1_rev8_arm64.deb`. The release candidate and checksum are in `dist/direct-download/`. It installs `/usr/bin/zeroacid`, the ZeroAcid APPLaunch entry and icon, and the default theme configuration in `/etc/zeroacid.conf`. The systemd service is disabled by default.

## Upgrade and physical Zero checkpoint

1. Keep the existing rev3 scene in the app data directory. Copy the rev8 package from `dist/direct-download/` to the Zero and run `sudo apt install ./zeroacid_0.2.1_rev8_arm64.deb`.
2. Launch **ZeroAcid** from Home. Open the rev3 scene with **Project → Load**, edit a filled bass step with **D** or **F**, and press **Space**.
3. Press **Ctrl+R**, then mute the drum parts with **3–0** while recording. Check input response and listen for continuity and for the drums to drop out.
4. Press **Space** to stop and finalize, **Ctrl+S** to save, then **Ctrl+Q** to return to Home. Relaunch and check the edited step. Play the new WAV from the data directory's `recordings/` folder and check that it contains the mute transition.
5. Record the OS image version and the “Audio queue missed … engine frames” line from stderr after playback stops.

## WAV export and timing checks

Use the executable to render one loop of the default scene to a PCM WAV. The export uses the engine's master format and lasts 2.4 seconds.

```sh
./build/linux-x86-64/Debug/zeroacid --export-wav pattern.wav
```

The comparison probe builds the pinned upstream reference and ZeroAcid's engine, then loads the same serialized ADV scene at both rates. Pass a checkout of miniacid holding the pinned revision. The checkout is only needed for the comparison.

```sh
bash tests/compare-rates.sh /path/to/miniacid
```

With an original scene and a rev3 save, run `bash tests/check-scenes.sh original.json rev3.adv` to exercise scene compatibility, failed loads and recovery.

## Attribution

ZeroAcid uses CardputerZero Template and the miniacid editor, engine and default scene by Hector Urtubia. The vendored sources, revision and applicable license notices are included in the repository, with notices in the package. [miniacid source and notices](third_party/miniacid/README.md)

## External MIDI, audio, and Grove

Press **Ctrl+U** for Setup. See the [external I/O guide](docs/external-io.md)
for MIDI CCs, editable hotkeys, endpoint selection, USB host and device-mode
checks, and the Grove encoder assignments.

## Drum models

The drum selector includes 808, 909, 606, 808 Early, CR-78, 6W6, 8W8, and 9W9. See the
[drum audition guide](docs/drum-models.md) for the CR-78 lanes, tuning
notes, and the keyboard sequence for comparing kits.


The combined executable includes GPL-3.0-only code and is distributed under
GPL-3.0-only, with the additional attribution and modified-port terms in
[the 6W6 notice](third_party/schwung-6w6/NOTICE) and [the 8W8 notice](third_party/schwung-8w8/NOTICE), and [the 9W9 notice](third_party/schwung-9w9/NOTICE). Other components retain
their own licenses.

6W6 by A Thousand Details - https://github.com/athousanddetails/schwung-6W6

ZeroAcid's 6W6 integration is a modified port and is not endorsed by A Thousand
Details.

8W8 by A Thousand Details - https://github.com/athousanddetails/schwung-8W8

ZeroAcid's 8W8 integration is a modified port and is not endorsed by A Thousand
Details.

9W9 by A Thousand Details - https://github.com/athousanddetails/schwung-9W9

ZeroAcid's 9W9 integration is a modified port and is not endorsed by A Thousand
Details. Its sampled-metal voices use Aaron Reichow's original CC0 recordings,
converted to 44.1 kHz for the upstream player; see the
[9W9 sample provenance](third_party/schwung-9w9/samples/README.md). The samples
intentionally change the sound of those voices from upstream 9W9.
