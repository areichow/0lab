# ZeroAcid v2 Keyboard & Navigation Reference

The canonical control scheme and screen layouts live in:

- [docs/zeroacid-navigation-map.html](docs/zeroacid-navigation-map.html) — Canonical Key-Layer Explorer, 6 Rules, Two-Axis Spatial Chains, and Physical Hardware Constraints
- [docs/zeroacid-screen-layouts.html](docs/zeroacid-screen-layouts.html) — Canonical 320×170 Screen Layout Studio (16 screens + 6 overlays)

All legacy MiniAcid, v5 Groovebox, and pre-v2 Track workspace shortcut tables have been retired. See [docs/v2-implementation-plan.md](docs/v2-implementation-plan.md) for the C++ input-router state machine, per-track 4-slot FX engine, and LVGL architecture.

## Physical Hardware Zones (Cardputer Zero `11×4` + Shoulders)

- **Shoulders:** `Esc` (upper-left: back/cancel; **long-press ≥700 ms** triggers platform Quit to Home with dirty confirmation; **`Ctrl+Esc`** fires immediate MIDI & Audio Panic) · `Tab` (upper-right: hop split panes / top ribbon).
- **Fixed Left Corners:** `1 / 2` (`Track − / +` across `T-01..32`, keeping the active ribbon screen).
- **Bottom 57 px Softkey Alignment Row:** `<3` (page/bar/bank `◀`) · `4 5 6 7 8` (5 contextual softkeys directly aligned over physical keys `4–8`) · `9>` (page/bar/bank `▶`).
- **Fixed Right Corner:** `0` (`MPC REC`: short tap `<450 ms` = toggle overdub `●DUB`; long-press `≥450 ms` = replace take `●TAKE` with optional count-in) · `⌫` (`Delete / Clear / Snapshot Back`).

## The Six Rules

1. **Left thumb steers (`F / Z / X / C`); right thumb shapes active `[PROP]` (`K / B N M`).**
   - Bare `F / Z / X / C` moves the 2D cursor without editing data.
   - `B / M` adjusts the active `[PROP]` pill by `±1` fine (`GATE`, `VEL`, `PITCH`, `MICRO`, `LEN`, `REP`, `VAL`, `PAN`, `LVL`); `K / N` adjusts coarse (`±10`, octave, or bar). On `SEQ`, softkey `6:PROP` cycles the active property pill.
2. **`1 / 2` picks track (`T-01..32`); `<3 / 9>` turns horizontal page/bar/bank; bare letters jump in 1 key.**
   - **Track Ribbon (frequency-ordered):** `P` (`PAT`) ↔ `Q` (`SEQ`, Boot Home) ↔ `A` (`AUTO`) ↔ `E` (`ENG`) ↔ `R` (`ROUTE/FX`). `L` opens the `PLAY` popover over the current screen.
   - **Global Views & Drawers:** `T` (`TRACKS`), `I` (`MIXER`), `S` (`SONG`), `W` (`TIME` drawer), `O` (`FILES`), `U` (`SETUP`)
   - **Local Edit Verbs:** `D` (Duplicate), `Y` (Yank/Copy), `J` (Paste), `⌫` (Delete/Clear)
3. **`Esc` climbs out (long-press = Quit); `Ctrl+Esc` = Panic; `↵ OK` commits (`DO IT`); `Tab` hops panes.**
   - All confirmation modals consistently map `Esc` → `CANCEL` and `Enter/Return` (`↵ OK`) → `DO IT`, blocking underlying sequencer commands while open.
   - `Space` starts transport or pre-roll and stops either immediately. TIME `6 CNT` sets the pre-roll for a stopped DUB or TAKE start. `5 MTR` cycles OFF, REC, ON, CNT IN and ALWAYS.
   - In PLAY, bare note keys play the selected instrument, `3/9` changes octave, `4 SCL` cycles the scale, and `5 ROT` cycles the key. `Esc` closes PLAY and restores the previous screen and focus. Key, scale and octave are stored in the project. DUB and TAKE use key-hold duration for melodic PLAY notes.
4. **`G` leader accepts strictly Numbers & Places (`GO:`):**
   - Examples: `G 12` (jump to track 12), `G 3p1` (track 3, pattern 1), `G 12r` (track 12 on `ROUTE/FX`), `G p4 ↵` (live-queue pattern 4 on current track).
   - `G G` swaps to your previous screen; `G + <3 / 9>` flips softkeys `4–8` between Ribbon (`P Q A E R`) and Global (`T I S W O`) destinations.
5. **`V` scope selection + plain `F/Z/X/C` arrows; `Ctrl` owns Project, Clipboard, WAV & Undo.**
   - In SEQ, Backspace clears the focused step with the remembered options. Ctrl+Backspace opens the options. Either opens scoped Clear when a range is active. Ctrl+3/9 pages pitch in the unscoped POLY grid.
   - In ENG, Tab switches between cards and the category strip. Enter on the strip opens its chooser. A opens the focused control in AUTO. AUTO 4 PRM or Enter on the selector opens the parameter chooser.
   - Tap `V` (`Beat`) → `VV` (`Bar`) → `VVV` (`Pattern`), then use plain `F/Z/X/C` to adjust the selection box (`Esc` clears scope).
   - `Ctrl+S` Save, `Ctrl+O` Files, `Ctrl+N` New Project, `Ctrl+Q` Quit, `Ctrl+R` Master WAV Record, `Ctrl+C / Ctrl+X / Ctrl+V` Clipboard, `Ctrl+Z / Ctrl+Y` Undo/Redo (including live macro moves, snapshots, and mutes).
   - In FILES, Tab switches between tabs and the list. Z/C switches tabs. F/X selects a file. Enter opens the file or toggles WAV audition. D renames projects or recordings, and Backspace asks before deleting.
   - FILES softkeys are 4 LOD, 5 SAV, 6 TMP, 7 WAV, and 8 DEV. LOD opens the selected project from the list or accepts a project name from the tabs. SAV opens Save As with the current name. Esc stops audition immediately. Space, project loading, leaving FILES, and Ctrl+Esc also stop it.
6. **Purple `Shift` = Music only (`[🎹 KEYB]`); Mint `Alt` = Live Console + Snapshots (`[🎛 PERF]`).**
   - **`Shift [🎹 KEYB]`** (hardware-latched by `tca8418c` driver on `code=42`; `Esc` clears until next `42 UP`): `A..K` lower oct / Drum Pads `1–8`, `Q..I` upper oct / Drum Pads `9–16`, `Z/C` step cursor, `X` toggle Accent, `V/B` Octave `-/+`, `N` Chord-Stack, `M` Tie `+1`, `↵ OK` Audition Step.
   - **`Alt [🎛 PERF]`** (software-latched on `code=56`: hold `≥350 ms` momentary, tap `<300 ms` one-shot, double-tap `<350 ms` lock; tap `Alt` or `Esc` to unlock):
     - `1–8` Track Mutes (`Z–V` selects Track Bank `1–4`, `9` Unmute All, `O` Momentary vs. Latched Mute Mode, `S` Solo Mute Mode, `P` 1–8 Live Pattern Queue Mode, `L` `IMM` vs. Quantized Launch).
     - **Synth / Melodic Tracks:** `Q/A` through `I/K` adjust the **8 vertical Macros**; `B/M` adjust BPM `-/+`; `N` Tap Tempo.
     - **Drum Tracks:** `A..K` and `Q..I` mute the exact **16 playable Drum Pads (`1–16`)**; `O` flips `Q/A..I/K` to Kit Macros.
     - `Alt+↵ OK` Capture Snapshot (`◈`) · `Alt+⌫` Instant Snap-Back (`↺`).

## Reserved Text & Hardware Keys

- **`Sym` (`code=383`):** Reserved strictly for punctuation and symbol entry inside text prompts (`tca8418c` has no symbol bindings on `F/Z/X/C`).
- **Hardware System Controls (`Fn`, active globally and in modals):**
  - `Fn+A`: Toggle system audio mute (once per press)
  - `Fn+S / Fn+D`: Lower / raise active system output volume (`5%` steps, `0–100%`)
  - `Fn+U / Fn+I`: Lower / raise physical screen brightness (`5%` steps, `10–100%`)
  - `Fn+H`: Context Help · `Fn+J` / `Print Screen`: Save PNG screenshot to `~/Pictures/Screenshots`
