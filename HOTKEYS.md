# 0lab Keyboard & Navigation Reference

The canonical control scheme and screen layouts live in:

- [docs/0lab-navigation-map.html](docs/0lab-navigation-map.html) — Canonical Key-Layer Explorer, 6 Rules, Two-Axis Spatial Chains, and Physical Hardware Constraints
- [docs/0lab-screen-layouts.html](docs/0lab-screen-layouts.html) — Canonical 320×170 Screen Layout Studio (16 screens + 6 overlays)

See [docs/v2-implementation-plan.md](docs/v2-implementation-plan.md) for the C++ input-router state machine, per-track 4-slot FX engine, and LVGL architecture.

## Physical Hardware Zones (Cardputer Zero `11×4` + Shoulders)

- **Shoulders:** `Esc` (upper-left: back/cancel; **long-press ≥700 ms** triggers platform Quit to Home with dirty confirmation; **`Ctrl+Esc`** fires immediate MIDI & Audio Panic) · `Tab` (upper-right: hop split panes / top strip / SEQ parameter).
- **Fixed Left Corners:** `1 / 2` (`Track − / +` across `T-01..32`, keeping the active ribbon screen).
- **Bottom 57 px Softkey Alignment Row:** `<3` (page/bar/bank `◀`) · `4 5 6 7 8` (5 contextual softkeys directly aligned over physical keys `4–8`) · `9>` (page/bar/bank `▶`).
- **Fixed Right Corner:** `0` (`MPC REC`: short tap `<450 ms` = toggle overdub `●DUB`; long-press `≥450 ms` = replace take `●TAKE` with optional count-in) · `⌫` (`Delete / Clear / Snapshot Back`).

## The Six Rules

1. **Left thumb steers (`F / Z / X / C`); right thumb shapes active `[PROP]` (`K / B N M`).**
   - Bare `F / Z / X / C` moves the 2D cursor without editing data.
   - `B / M` adjusts the active `[PROP]` pill by `±1` fine (`GATE`, `VEL`, `PITCH`, `MICRO`, `LEN`, `REP`, `VAL`, `PAN`, `LVL`); `K / N` adjusts coarse (`±10`, octave, or bar; `±12` semitones on semitone-valued `ENG` controls). On `SEQ`, softkey `6 PARAM` cycles the active property pill.
2. **`1 / 2` picks track (`T-01..32`); `<3 / 9>` turns horizontal page/bar/bank; bare letters jump in 1 key.**
   - **Track Ribbon (frequency-ordered):** `P` (`PAT`) ↔ `Q` (`SEQ`, Boot Home) ↔ `A` (`AUTO`) ↔ `E` (`ENG`) ↔ `R` (`ROUTE/FX`). `L` opens the cyan `PLAY` popover over the current screen.
   - **Global Views & Drawers:** `T` (`TRACKS`), `I` (`MIXER`), `S` (`SONG`), `W` (`TIME` drawer), `O` (`FILES`), `U` (`SETUP`).
   - **Local Edit Verbs:** `D` (Duplicate / Rename in `FILES`), `Y` (Yank/Copy), `J` (Paste), `⌫` (Delete/Clear).
3. **`Esc` climbs out (long-press = Quit); `Ctrl+Esc` = Panic; `↵ OK` commits (`DO IT`); `Tab` hops panes.**
   - Confirmation modals consistently map `Esc` → `CANCEL` and `Enter/Return` (`↵ OK`) → `DO IT`, blocking underlying sequencer commands while open.
   - `Space` starts transport or pre-roll and stops either immediately.
4. **`G` leader accepts strictly Numbers & Places (`GO:`):**
   - Examples: `G 12` (jump to track 12), `G 3p1` (track 3, pattern 1), `G 12r` (track 12 on `ROUTE/FX`), `G p4 ↵` (live-queue pattern 4 on current track).
   - `G G` swaps to your previous screen; `G + <3 / 9>` flips softkeys `4–8` between Ribbon (`P Q A E R`) and Global (`T I S W O`) destinations.
5. **`V` scope selection + plain `F/Z/X/C` arrows; `Ctrl` owns Project, Clipboard, WAV & Undo.**
   - Tap `V` (`Beat`) → `VV` (`Bar`) → `VVV` (`Pattern`), then use plain `F/Z/X/C` to adjust the selection box (`Esc` clears scope). Scope verbs: `Y` copy, `D` duplicate, `J` paste, `⌫` clear, `K/N` transpose/lane-shift, `B/M` rotate, `4` quantize, `O` double `2×`, `H` halve `½×`.
   - `Ctrl+S` Save, `Ctrl+O` Files, `Ctrl+P` Patch Manager, `Ctrl+L` MIDI LOG, `Ctrl+N` New Project, `Ctrl+Q` Quit, `Ctrl+R` Master WAV Record, `Ctrl+C / Ctrl+X / Ctrl+V` Clipboard, `Ctrl+Z / Ctrl+Y` Undo/Redo (including live macro moves, snapshots, mutes, and MIDI Learn edits).
   - On `SEQ` and `PAT`, `Ctrl+D` doubles the current full pattern (`2×`, immediate/undoable) and `Ctrl+H` halves it (`½×`, with `CANCEL / DO IT` confirmation and removed-content disclosure), matching the Tools chooser actions. Suppressed in overlays, modals, naming prompts, and while `G` leader or Alt performance mode owns input.
6. **Purple `Shift` = Music only (`[KEYB]`); Mint `Alt` = Live Console + Snapshots (`[PERF]`).**
   - **`Shift [KEYB]`** (hardware-latched by `tca8418c` driver on `code=42`; `Esc` suppresses until next `42 UP`): `A..L` / `Q..P` melodic notes (or `A..K` Pads `1–8` and `Q..I` Pads `9–16`), `Z/C` step cursor, `X` toggle Accent, `V/B` Octave `-/+`, `N` Chord-Stack, `M` Tie `+1`, `↵ OK` Audition Step, `⌫` Clear Step.
   - **`Alt [PERF]`** (software-latched on `code=56`: hold `≥350 ms` momentary, tap `<300 ms` one-shot, double-tap `<350 ms` lock; tap `Alt` or `Esc` to unlock):
     - `1–8` Track Mutes (`Z–V` selects Track Bank `1–4`, `9` Unmute All, `O` Momentary vs. Latched Mute Mode, `S` Solo Mute Mode, `P` 1–8 Live Pattern Queue Mode, `L` `IMM` vs. Quantized Launch).
     - **Synth / Melodic Tracks:** `Q/A` through `I/K` adjust the **8 vertical Macros**; `B/M` adjust BPM `-/+`; `N` Tap Tempo.
     - **Drum Tracks:** `A..K` and `Q..I` mute **Drum Pads `1–16`**; `O` flips `Q/A..I/K` to Kit Macros.
     - `Alt+↵ OK` Capture Snapshot (`◈`) · `Alt+⌫` Instant Snap-Back (`↺`).

## Per-Screen & Overlay Reference

- **Lists and settings.** `PgUp/PgDn` (`Fn+L/M`) move one visible page in the focused list. `Home/End` (`Fn+K/N`) jump to the first or last row. In browser columns this targets the active column. On two-column ENG cards paging targets the top or bottom of the current column and Home/End target the first or last card on that page. `3/9` retain their screen shortcuts.
- **`SEQ [Q]` (Boot Home):** Tab focuses the parameter. Enter lists parameters. C/Z switches between parameter and BAR. Enter on BAR accepts a bar number, then Enter jumps. X or Tab returns to the grid. Poly Enter places a note and advances. **4 MODE** switches poly/mono, **5 QUANT** opens Quantize and **6 PARAM** cycles parameters including **chance** on the selected note (B/M ±1, K/N ±10 percentage points); **7 FOLLOW** toggles Follow and **8 TOOLS** opens SEQ Tools (Zoom, destructive `ED:` Pattern Transpose `-36..+36 st`, Clear, Double, Halve, Rotate). `Ctrl+D` doubles the current full pattern (`2×`) and `Ctrl+H` halves it (`½×`, `CANCEL / DO IT` confirmation with removed-content disclosure), matching SEQ Tools > Double/Halve Pattern. On melodic tracks with `PITCH` selected, `K/N` shifts the focused note up/down one octave (12 semitones) and `M/B` shifts it up/down one semitone. `K/N` adjusts `GATE` by `±1/16`, `M/B` by `±1/64`. `⌫` clears the focused step using remembered options; `Ctrl+⌫` opens clear options (or scoped Clear when a `V` range is active). `Fn+K/N` jumps to the first/last step of the current bar. `Fn+L/M` moves one octave up/down in `POLY SEQ`. In unscoped base `POLY SEQ`, `Ctrl+3/9` pages pitch up/down and `Ctrl+J/K` zooms `0.25×..4×` (read-only).
- **`PAT [P]`:** `4 NEW`, `5 DUP`, `6 H/D` (`½/2×`), `7 CHN`, `8 TLS` (PAT Tools: Clear, destructive Pattern Transpose `-36..+36 st`, Double, Halve, Quantize, Rotate). `Ctrl+D` doubles and `Ctrl+H` halves the current full pattern with the same PAT Tools semantics (`Ctrl+H` confirms with removed-content disclosure). `Tab` switches Pattern Bank ↔ Chain; `↵ OK` launches/queues pattern; `K/N` adds/removes 16 steps and `M/B` adds/removes 1 step (or edits repeat counts in Chain).
- **`AUTO [A]`:** `4 PRM` (or `↵ OK` on selector) opens parameter chooser; `5 WRT`, `6 RSM`/`LRP`, `7 FLW`, `8 CC`. `Tab` toggles Param Strip ↔ Step Graph; `K/N` adjusts by 10 steps, `M/B` by 1. Pressing `A` from `ENG` opens `AUTO` for the focused automatable card.
- **`ENG [E]`:** `4 ENG` / `4 KIT` / `4 PLG` opens the hierarchical Miller-column ENG Browser (`AMY` 0–257 / `Drums` / `LV2` + `pset:Preset` / `Ext MIDI`): `F/X` selects, `3/9` pages, `Z/C` steps parent ↔ child, `Tab` toggles full-width Details Panel, `↵ OK` confirms (`CANCEL / DO IT`), `Esc` backs out, `Space` keeps transport active. On `ENG` cards: `Tab` toggles Scope Strip ↔ 2×4 Cards (`↵ OK` on strip opens category chooser; `6 MAP` on strip opens MIDI Learn Assignment Manager; on Ext MIDI `ENG`, `Tab` opens Learn Manager directly), `5 VCE`, `6 LRN` arms MIDI CC Learn (with Replace vs. Add collision prompt), `7 INT`/`SMP`, `8 RTE`, `<3/9>` pages categories, `A` opens `AUTO`.
- **`ROUTE/FX [R]`:** `<3/9>` switches 3 pages:
  - **Pg 1 (4-Slot FX):** `4 BYP`, `5 LOD`, `6 MOV`, `7 INT`, `8 REM`; `Tab` hops Slots ↔ Params.
  - **Pg 2 (8-Macro / 8Encoder Map):** `Tab` opens MIDI Learn Assignment Manager.
  - **Pg 3 (MIDI & 16-Pad Drum-Map I/O):** `4 PRT`, `5 CHN`, `6 MAP` (opens MIDI Learn Assignment Manager; `Tab` on Ext MIDI), `7 SNC`, `8 IN/OUT`.
- **Map Manager** (`Ctrl+M` globally, or from `R` Pg 2/3, `E` strip `6 MAP`, or `U` `MAP MGR`/`Tab`): full-screen cobalt tool managing MIDI CC routes, Unit 8Encoder internal bindings, and 8Encoder → outgoing MIDI CC routes. `F/X` selects row, `Z/C` selects field (`DEPTH [-2..+2]`, `OFFS [-1..+1]`, `CC#`, `CH`, `SRC`, `SCP [TRK/GLB]` or `PORT`, plus `LED` color on 8ENC rows), `K/B N M` edits (`Enter` on `LED` opens the 2-pane Presets / `Tab` RGB Color Picker with live LED preview; mapped LEDs scale brightness with MIDI value `0–127`, unmapped LEDs stay off), `Tab` toggles filter strip (`ALL` / `CH 1–16` / `I2C` / `OUT`; `Enter` toggles global `Track Ch` ↔ `All Ch` Learn scope in `~/.0lab.conf`), `4 FLT` cycles filter, `5 LRN` arms MIDI CC / 8Encoder Learn, `6 DEL` / `⌫` removes mapping (undoable), `7 +OUT` adds an 8Encoder → MIDI OUT CC route, `8 FLD` cycles field, `Ctrl+Z/Y` undoes/redoes, `Esc` or `Ctrl+M` returns.
- **I2C Devices Panel** (from `SETUP [U]` → `I2C DEV` `↵ OK`): displays Grove 5 V/I2C1 status, PaHUB2.1 (`0x70..0x77`) topology, connected Unit 8Encoder (`0x41`) and CardKB (`0x5F`) units, and saved offline units. `F/X` selects unit, `Z/C` / `↵ OK` / `7 STP` cycles 8Encoder sensitivity (`Fine ±1` / `Std ±2` / `Fast ±4`; clicking an 8Encoder dial button toggles per-dial Fine `±1`), `4 I2C` toggles I2C polling, `5 BUS` cycles `/dev/i2c-*`, `6 SCN` rescans bus/PaHUB, `8 MAP` opens Map Manager filtered to `I2C`, `Esc` returns.
- **`PLAY [L]`:** Play notes or drum pads on the letter keys. `3/9` changes melodic octaves. `4 SCALE` and `5 ROOT` cycle melodic settings. `6 HOLD` toggles latch and `8 MACROS` toggles the macro strip. Pad names stay above the grey keys in both views. `7 VELOCITY` cycles 16, 32, 48, 64, 80, 95, 112 and 127. `Tab` switches between keys and settings. `Z/C` selects root/scale or VEL. `Enter` opens the scale picker or a velocity field (1–127). On drums, Tab goes straight to VEL. `Enter` applies and `Esc` cancels. Tap or hold `0` for DUB or TAKE. `Esc` closes PLAY.
- **`TRACKS [T]`:** `F/X` selects track, `Z/C` switches filter (`ALL / DRM / SYN / PLG / MID`), `B/M` (`±1 st`) and `K/N` (`±12 st`) edit nondestructive track transpose (non-drum), `↵ OK` jumps to that track's `SEQ [Q]`, `4 +ADD`, `5 DUP`, `6 MUT`, `7 SLO`, `8 ORD` (reorder/rename/delete: `4 UP`, `5 DN`, `6 REN`, `7 DEL`, `8 DONE`).
- **`MIXER [I]`:** `<3/9>` switches 8-track banks (`01-08`..`25-32`), `Z/C` picks strip `1–8`, `F/X` hops top `PAN` bar ↔ `LEVEL` fader (`K/B N M` edits), `Tab` focuses Master strip (`B/M` `±1 dB`, `K/N` `±5 dB`, `↵ OK` clears clip counter), `4 MUT`, `5 SLO`, `6 PAN`, `7 ALL`, `8 WAV`.
- **`SONG [S]`:** `F/X` selects section rows, `Z/C` selects track column (or `LEN`/`REP` in Header focus), `<3/9>` switches 8-track banks (`TRK 1-8`..`25-32`), `Tab` toggles Section Header ↔ Matrix Cells, `↵ OK` cycles cell rule (`Stop → Pat → Chain → Continue`) or launches from section, `K/B N M` edits `LEN`/`REP` or pattern, `4 +SCT`, `5 ASN`, `6 MOD` (`PAT`/`SNG`), `7 LOP`, `8 WAV`.
- **`TIME [W]`:** `F/Z/X/C` or `Tab` selects field (`BPM`, `SWING`, `METRO`, `CNT`, `LNCH Q`, `PRJ IN Q`, `TRK IN Q` live input quantize `OFF/1/8/1/16/1/16T/1/32`, `MODE`), `B/M/K/N` adjusts, `4 TAP`, `5 MTR` (`OFF/REC/ON/CNT IN/ALWAYS`), `6 CNT`, `7 QNT`, `8 MODE`, `Esc` closes.
- **`FILES [O]`:** `Tab` switches tabs ↔ list, `Z/C` switches tabs (PROJECTS / TEMPLATES / WAV / MIDI), and `F/X` selects an entry. The ribbon positions are `4 LOAD`, `5 SAVE`, `6 RENAME`, `7 DUPE`, and `8 ALL`. Enter opens or imports the selected file, or toggles WAV audition. Backspace deletes user files after confirmation. Esc stops audition immediately. `Ctrl+Shift+O` opens by project name and `U` opens SETUP.
- **`ALL` and MIDI import:** Use arrows or `F/Z/X/C` to browse, Enter to open, and Esc to restore the FILES selection. In MIDI import, `F/X` selects mapping rows, `Z/C` changes destinations or source selection, and Enter reviews and applies the import. `Ctrl+Z/Y` undoes or redoes it during playback.
- **`SETUP [U]`:** `F/X` selects row (`THEME`, `USB AUD`, `SINK`, `MIDI IN`, `SOURCE`, `MIDI OUT`, `DEST`, `I2C DEV`, `I2C BUS`, `LRN CH`, `MAP MGR`, `MIDI LOG`, `ABOUT`), `Z/C` / `B/M/K/N` / `↵ OK` edits, `↵ OK` on `I2C DEV` opens the I2C Devices panel, `Tab` or `↵ OK` on `MAP MGR` (or global `Ctrl+M`) opens Map Manager, the THEME row switches Default ↔ User, `4 LOG` opens MIDI LOG, `5 AUDIO` tests/applies the audio sink with rollback, `6 SCN MIDI` rescans/applies MIDI ports with rollback, `7 SAVE` / `Ctrl+S` saves settings, and `8 RESET` restores saved settings, `Esc` returns.
- **MIDI Log** opens with `Ctrl+L` or `U` → `MIDI LOG` → `Enter`. `Tab` switches between event rows and the filter strip. In the list, `F/X` scrolls and `3/9` pages. On the strip, `Z/C` selects a field, `F/X` cycles values, and `Enter` opens the options. Check multiple Endpoint or Channel values with `Enter`, then close the options with `Esc`. `4` pauses or resumes, `5 CLEAR` clears the log and filters, `6 RESET` resets filters, and `7/8` cycles Type/Direction. `Ctrl+Z/Y` undoes or redoes filter resets. The five action buttons line up with keys `4–8`. `Space` and `0` retain Transport and DUB/TAKE. Tap `Esc` to return, or hold it to request app quit.

## Reserved Text & Hardware Keys

- **`Sym` (`code=383`):** Reserved strictly for punctuation and symbol entry inside text prompts (`tca8418c` has no symbol bindings on `F/Z/X/C`).
- **Hardware System Controls (`Fn`, active globally and in modals):**
  - `Fn+A`: Toggle system audio mute (once per press)
  - `Fn+S / Fn+D`: Lower / raise active system output volume (`5%` steps, `0–100%`)
  - `Fn+U / Fn+I`: Lower / raise physical screen brightness (`5%` steps, `10–100%`)
  - Optional alternate keyboard aliases can be configured under `[hotkeys]` in `~/.0lab.conf` (`global.system_mute`, `global.system_volume_down`, `global.system_volume_up`, `global.system_brightness_down`, `global.system_brightness_up`; `Ctrl+Esc` remains reserved for Panic).
  - `Fn+H` / `F1`: Help overlay · `Fn+J` / `Print Screen`: Save PNG screenshot to `~/Pictures/Screenshots`.
