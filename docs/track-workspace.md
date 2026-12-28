# ZeroAcid Track Workspace Architecture & Persistence

ZeroAcid launches directly into **SEQ `[Q]`** with an independent 32-track project. All physical controls, modifier layers, and 320×170 screen layouts follow the canonical specs:

- [Navigation & Control Map](0lab-navigation-map.html)
- [320×170 Screen Layout Studio](0lab-screen-layouts.html)
- [v2 Architecture & Phased Implementation Spec](v2-implementation-plan.md)

0lab (formerly ZeroAcid v2) is a clean-slate replacement of V1: it boots exclusively into the Track Workspace (`SEQ [Q]`), with no Legacy MiniAcid or v5 card-ring compatibility mode. Project saves use `.0tr` under `$XDG_DATA_HOME/0lab/tracks/` (default `~/.local/share/0lab/tracks/`), while retaining read compatibility with legacy `.ztrack` files and existing `ZEROACID TRACKS <N>` format headers.

FILES imports Standard MIDI Files in format 0 or 1 with PPQN timing. Pattern editing and MIDI import use a common limit of 4096 steps per pattern. Import adds straight-time patterns from a common origin and leaves existing launch choices and SONG assignments in place. One Track defaults to a new External MIDI track. With an existing destination, import adds patterns to that track’s bank. Overlapping notes of the same pitch keep their lengths and share one playback gate. Split windows use reciprocal pattern IDs and note ties. Version 18 stores these links and ties and continues to read earlier project versions. Consecutive linked windows in a PAT chain or SONG sustain held notes across their boundary. An isolated window remains playable on its own.

---

## Navigation & Core Editing Model

- **Track Ribbon (`P Q A E R L`):**
  - `PAT [P]` — 8 pattern banks (`A–H`, up to 32 patterns/track) and ordered track chain with repeat counts.
  - `SEQ [Q]` — Track sequencer (Home). Supports three track-appropriate views: **`POLY SEQ`** (piano roll + chord stacks + micro-timing), **`MONO SEQ`** (16-step Pitch, Octave, Slide, Accent for any mono synth, LV2, or MIDI track), and **`DRUM SEQ`** (16-lane named drum matrix + accent + odd-length loop wall `║`).
  - `AUTO [A]` — Parameter & MIDI CC 0–119 automation step bars and timed point list.
  - `ENG [E]` — Track sound engine controls, top Voice/Port-Group Scope Strip (`Tab` toggles Scope Strip ↔ 2×4 parameter grid; `<3/9>` pages within group), LV2 asset loading, or external MIDI output summary.
  - `ROUTE / FX [R]` — 3-page signal-path hub (`<3/9>` switches pages): Pg 1 **4-Slot Insert FX Chain**, Pg 2 **8-Macro / Grove 8Encoder Map**, Pg 3 **MIDI & 16-Pad Drum Note Map I/O**.
  - `PLAY [L]` — Fullscreen live chromatic/scale keyboard (`A..K` / `Q..I`) or 16-pad drum matrix.
- **Global Screens (`T I S W O U`):** `TRACKS [T]` (32-track overview + type/name/order), `MIXER [I]` (8-channel console across banks `01-08`..`25-32`, `F/X` hops Pan ↔ Level fader per strip), `SONG [S]` (64-section arrangement), `TIME [W]` (overlay drawer for BPM, Swing, Metro, Count-In, Launch Quantize), `FILES [O]`, and `SETUP [U]`.
- **Decoupled Play vs. Edit Pattern (`▶` vs. `ED:`):** Selecting a pattern on `PAT [P]` moves the `ED:` cursor independently of `▶` playback, allowing silent editing of `ED:A2` while `▶A1` loops cleanly; launching `ED:A2` respects Launch Quantize (`IMM` / `BEAT` / `BAR`).

---

## Musical Timing, Mono Policy, and Capture

- **Ticks & Render Quantum:** Stored event positions use integer ticks at **`96,000` ticks per beat** (`LAB_STEP = 24,000` ticks per sixteenth, `PHRASE_BEAT = 96,000`). The audio producer renders in **`256`-frame blocks** at **44,100 Hz** (`5.805 ms` per block).
- **Mono Policy & Universal `MONO SEQ`:**
  - `MONO SEQ` uses ZeroAcid's universal `TrackNote` model: **Accent** = `velocity >= 100`, **Slide** = overlapping gate past the next step onset.
  - Across sequencer, `[🎹 KEYB]`, and MIDI input, Mono tracks use last-held-note priority (chord tones arriving on the same tick sort ascending, leaving the highest pitch on top; releasing a newer pitch restores the newest surviving held pitch and velocity; MIDI CC 64 sustain holds MIDI ownership until pedal up).
- **SEQ editing.** Tab focuses the parameter. Enter opens its list. Right focuses BAR, Enter accepts a bar number, Left returns to the parameter, and Down or Tab returns to the grid. In poly SEQ, Enter inserts the selected pitch at the displayed gate and advances a step. Edit gate even on an empty step. K/N raise/lower it one step and M/B raise/lower it a quarter step. K/N raise/lower velocity by ten and melodic pitch by one octave (12 semitones). Gate sets length in sixteenth-note steps. Velocity sets strike strength. Pitch selects a note or drum lane. Micro timing delays the trigger within its step. Chance sets probability on each pass. Mono also offers octave, slide (overlap) and accent (velocity ≥100). Gate is the length in sixteenth-note steps. Velocity sets strike strength. Pitch selects a note or drum lane. Micro timing delays the trigger within its step. Chance sets per-pass probability. Mono also offers octave, slide (overlap) and accent (velocity ≥100).
- **Swing & Song Sections:**
  - Track swing overrides global swing; changes take effect at the next two-sixteenth boundary, and unquantized capture inverts the active swing phase so replay matches the performance. Odd-length loops preserve continuous phase across swing pairs.
  - Song sections (`64` max) specify per-track `Stop`, `Restart pattern`, `Restart chain`, or `Continue` (preserving phase and held sequence events across arbitrary section lengths; independent live keys stay held). Restart/Stop cuts sequenced gates cleanly at the section boundary.
- **Recording (`0` MPC Rec & MIDI Clock):**
  - Tap `0` for `●DUB` live overdub or long-press `0` for `●TAKE` cycle replacement (respecting Count-In from `TIME [W]`).
  - Notes held across the cycle boundary close cleanly on completion. Quantized capture snaps to sixteenths (minimum 1-step gate); unquantized capture preserves exact block-aligned note-on, note-off, velocity, control writes, and CC 0–119. A recorded lane replaces only points on that lane.
  - Master WAV recording (`Ctrl+R`) writes 44,100 Hz S16 stereo PCM (`~/.local/share/0lab/recordings/`), capturing a ~1 s reverb/release tail when started from a stopped non-looping song.

---

## Quantize, Clear, and Confirmation Rules

- **Quantize:** Supports `1/4`, `1/8`, `1/16`, `1/32` and triplets (`1/4T..1/32T`), `0–100%` strength, start-only or start+end movement, and timing conversion between **Current track swing**, **Straight grid**, or **Selected swing (50–75%)**. Zero strength preserves existing ticks and timing mode; `100%` quantize on the same grid is idempotent.
- **Clear & Scoped Edits (`V / VV / VVV`):** Clear dialogs target Notes only, Automation & CC only, or both across Bar/Beat/`1/32` bounds (`[First, End)` exclusive), previewing exact affected note and automation counts before execution.
- **Standard Confirmation Contract:** Every destructive operation, project discard, and Quit with unsaved changes opens the modal using `Esc` → **`CANCEL`** and `Enter/Return` (`↵ OK`) → **`DO IT`**, displaying operation, target, scope, and consequential data loss while blocking underlying sequencer keys.

---

## History, Clipboard, and Capacities

- **Undo / Redo (`Ctrl+Z` / `Ctrl+Y`):** Retains up to **32 edits** within a **128 MiB** snapshot budget (large embedded LV2 assets reduce available snapshot depth). Continuous encoder/macro adjustments within a `450 ms` pause coalesce into one step; live macro moves, snapshots, and track/lane mutes are undoable. Saving records the clean history token so undoing back to that token clears the dirty indicator.
- **Clipboard (`Ctrl+C / Ctrl+X / Ctrl+V` & Local `Y / J`):** Local `Y`/`J` operates on the active step/bar/scope (`V` box). `Ctrl+C` copies full track, configuration/FX chain, or pattern data depending on context; clipboard owns its payload by value across source deletion, auto-assigning free receive MIDI channels on configuration paste. Text prompts reserve `Ctrl+C/V` for string editing.
- **Model Capacities (`src/model/polyphonic/track_project.h`):**
  - `32` tracks max (`16` internal instruments, `16` external MIDI), `32` AMY voices / `208` occupied oscillators.
  - `32` patterns/track, `1..1024` steps/pattern, `64` chain entries/track, `64` song sections.
  - `8,192` notes/pattern, `4,096` automation points/pattern, `262,144` combined notes/points/project.
  - **`4` insert FX slots per track** (`FxKind::None | Internal | Lv2Effect`, plus per-slot parameters, bypass flag, and optional `Lv2State`), addressable as automation targets and `Alt` 8-Macros.
- **`.0tr` Persistence & LV2 Assets:**
  - Empty patterns allocate zero heap note storage.
  - Embedded LV2 sample assets (e.g., `samplv1`) are captured through LV2 `state:mapPath`, bounded at **8 MiB per instance** and **32 MiB per project**, materialized into private temp directories on load and cleaned up on close. Missing plugins or assets preserve stored notes, controls, FX slots, and routing intact.
