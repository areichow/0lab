# 0lab Online Help

> Context-sensitive reference bundled at `/usr/share/0lab/help.md`.
> Press `Fn+H` anywhere in 0lab to open the topic for the active screen or overlay.
> `Tab` switches between Section Index (TOC) and Topic Body. `F/X` scrolls, `<3/9>` pages, `Z/C` jumps sections, `Enter` opens a TOC topic, `Esc` or `Fn+H` closes Help.

---

## CORE RULES

### Navigation
<!-- id: core_rules -->

#### NAVIGATION
- `F Z X C` - Steer cursor, row, lane or control
- `K B N M` - Adjust focused value (coarse / fine)
- `Tab` - Switch pane or focus group
- `<3 / 9>` - Page bars, banks, octaves or screens
- `PgUp / PgDn` - Move one page in the focused list
- `Home / End` - First / last item in the focused list
- `Fn+L/M` - PgUp / PgDn on Zero
- `Fn+K/N` - Home / End on Zero
- `4..8` - Context action softkeys on bottom bar
- `Backspace` - Delete or clear the focused item
- `1 / 2` - Previous / next track anywhere
- `Esc` - Unwind overlay, pane or return screen
- `Fn+H` - Open or close context-sensitive Help

#### SCREEN SHORTCUTS
- `P Q A E R L` - Track: PAT SEQ AUTO ENG FX PLAY
- `T I S W O U` - Global: TRK MIX SONG TIME FILES SETUP

### Transport, Rec & System
<!-- id: core_transport -->

#### TRANSPORT & RECORDING
- `Space` - Start or stop playback transport
- `0 (tap)` - Toggle live DUB overdub recording
- `0 (hold)` - Arm TAKE recording into pattern
- `Ctrl+R` - Start/stop master WAV recording

#### GLOBAL TOOLS & SAFETY
- `Ctrl+M` - Open / close full-screen Map Manager
- `Ctrl+L` - Open / close full-screen MIDI LOG
- `Ctrl+P` - Open / close Patch Manager
- `Ctrl+S` - Save current .0tr project
- `Ctrl+O` - Open FILES project tab
- `Ctrl+Shift+O` - Open project by name
- `Ctrl+N` - Create new project (confirm if dirty)
- `Ctrl+Z/Y` - Undo / Redo last project change
- `Ctrl+Esc` - PANIC: silence all sound & stop
- `Hold Esc` - Quit 0lab (prompts if unsaved)
- `Fn+A/S/D` - System mute / volume down / up
- `Fn+U/I` - Display brightness down / up
- `Fn+J` - Capture 320x170 PNG screenshot

---

## MODIFIERS

### Shift KEYB & Alt PERF
<!-- id: mod_shift_alt -->

#### SHIFT LAYER (LIVE KEYB / PADS)
- `Shift+Key` - Play live synth notes or drum pads (external MIDI also enters steps)
- `Shift+1/2` - Step previous / next track
- `Shift+3/9` - Shift live keyboard octave down / up
- `Shift+4/5` - Cycle scale / root note (synth)
- `Shift+6` - Toggle chord stack mode
- `Shift+7` - Toggle FULL / COMPACT popover
- `Shift+8` - Cycle note velocity
- `Shift+Enter` - Repeat last entered note at cursor

#### ALT LAYER (PERFORMANCE)
- `Alt (hold)` - Momentary mute/solo or drum pad mute
- `Alt (tap)` - One-shot Alt layer; double-tap locks
- `Alt+4..8` - Toggle track mutes or pattern queue
- `Alt+K/B/N/M` - Live macro or quick performance tweak
- `Esc` - Release Shift / Alt performance lock

### GO [G] & Scope [V]
<!-- id: mod_go_scope -->

#### GO LEADER [G]
- `G` - Open GO prompt (Esc cancels, BS edits)
- `G G` - Return to previous screen / underlay
- `G 1..32` - Jump to track 1..32 (Enter or 0.6s)
- `G <scr>` - Jump screen: p q a e r l t i s w o u
- `G <t><scr>` - Jump to track <t> on screen <scr>
- `G <t>p<n>` - Switch to track <t>, edit pattern <n>
- `G p<n> Ent` - Queue/launch pat <n> on current track
- `G 3/9 4..8` - Flip Track/Global places & jump (4..8)
- `PgUp/PgDn` - Toggle place softkeys (or < / >)

#### GO EXAMPLES
- `G 4` - Switch to Track 4 (current screen)
- `G 12` - Switch to Track 12 (auto after 0.6s)
- `G 3e` - Jump to Track 3 ENG screen at once
- `G 12r` - Jump to Track 12 FX screen at once
- `G 2q` - Jump to Track 2 SEQ screen at once
- `G 3p1` - Switch to Track 3, edit Pattern 1
- `G 12p4 Ent` - Switch to Track 12, edit Pattern 4
- `G p4 Ent` - Queue Pattern 4 on current track
- `G p Ent` - Open PAT screen (p waits for Enter)
- `G i` - Jump straight to MIXER (t i s w o u)
- `G 9 4` - Flip Track/Global -> TRACKS or PAT
- `G 3 Ent` - Jump to Track 3 (3/9 + Enter = track)
- `G G` - Toggle back to previous screen

#### SCOPE SELECTION [V]
- `V` - Cycle scope: Off -> Beat -> Bar -> Pat
- `F Z X C` - Move or extend scoped range
- `4 / Q` - Quantize scoped notes
- `5 / Y` - Copy scoped range to clipboard
- `6 / D` - Duplicate scoped range
- `7 / R` - Rotate scoped events left/right
- `8 / BS` - Clear scoped notes or automation
- `Ctrl+C/X/V` - Copy / cut / paste scoped range

### Choosers & Popovers
<!-- id: mod_overlays -->

- `F / X` - Move selection up / down in list
- `Z / C` - Switch column (Scale picker root/type)
- `3 / 9` - Page list backward / forward
- `Enter` - Confirm highlighted choice
- `Esc` - Cancel and restore prior screen

#### ACTIVE CHOOSER TYPES
- `Tools` - SEQ/PAT zoom, transpose, double, halve
- `Scale` - PLAY root note & scale picker
- `Auto` - AUTO parameter destination chooser
- `Add Track` - TRACKS new Synth / Drum / MIDI track
- `FX Load` - FX category & plugin slot browser

---

## TRACK SCREENS

### SEQ [Q] Poly Piano Roll
<!-- id: seq_poly -->

- `F / X` - Move pitch cursor up / down
- `Z / C` - Move step cursor left / right
- `Enter` - Add note with gate, then advance
- `K B N M` - Edit the cyan value on this pitch
- `Ctrl+J/K` - Zoom piano roll out / in
- `Ctrl+3/9` - Page pitch by an octave
- `Fn+L/M` - Page pitch up / down by 1 octave
- `Fn+K/N` - Jump to current bar start / end
- `Ctrl+D/H` - Double (2x) / Halve (1/2x) pattern
- `Ctrl+BS` - Open Clear options (notes / auto)

#### HEADER AND SOFT BUTTONS
- `Tab` - Focus param strip -> BAR -> Grid.
- `Z/C` - Cycle parameters while focused.
- `Enter` - Type exact value (or bar number).
- `F/X / Esc` - Return to the grid.
- `4 MODE` - Melody tracks switch poly/mono.
- `5 QUANT` - Quantize pattern or V selection.
- `6 PARAM` - Cycle available parameters.
- `7 FOLLOW` - Track playback until a bar jump.
- `8 TOOLS` - Pattern edits, Zoom, Sticky Params & Copy Settings.
- Sticky Parameters (in 8 TOOLS): cycles New / Existing / Off.
  New: empty-step edits stick to new notes. Existing: edits on existing notes stick too.
  Off: no stickiness (clean defaults for new notes). Live PLAY/MIDI/REC always keep real data.
- Copy Settings (in 8 TOOLS): checkbox filter for Ctrl+C / Ctrl+V (Pitch, Gate, Velocity,
  Probability, Micro-timing; All / OK / Cancel). Applies globally across all tracks & SEQ types.

#### PARAMETERS
- `K/N` - Raise/lower. M/B for fine edits.
- Gate is length. K/N & M/B steps are configurable in SETUP > SEQ Settings (default 1/8, 1/32).
- Set gate on a blank step for new notes.
- Velocity is strike strength (1-127). K/N: 10.
- Pitch sets note or lane. B/M move one.
- Chance is trigger probability per pass.
- Chance: K/N change 10%, M/B 1% (0-100%).
- Poly pitch: K up an octave, N down one.
- Micro timing delays by ticks (configurable in SETUP > SEQ Settings; default 1200 / 240 ticks).

### SEQ [Q] Mono Acid
<!-- id: seq_mono -->

- `Z / C` - Select step left / right
- `F / X` - Move the pitch cursor up or down
- `Enter` - Audition from this step
- `K B N M` - Edit the highlighted live parameter (gate, vel, u, prob, pitch, slide)
- `Fn+K/N` - Jump to current bar start / end
- `Ctrl+D/H` - Double (2x) / Halve (1/2x) pattern
- `Ctrl+BS` - Open Clear options (notes / auto)
- `V` - Cycle Beat / Bar / Pattern scope

#### HEADER AND SOFT BUTTONS
- `Tab` - Focus param strip -> BAR -> Grid.
- `Z/C` - Cycle parameters while focused.
- `Enter` - Type exact value (or bar number).
- `F/X / Esc` - Return to the grid.
- `4 MODE` - Switch back to poly.
- `5 QUANT` - Quantize pattern or V selection.
- `6 PARAM` - Cycle available parameters.
- `7 FOLLOW` - Track playback until a bar jump.
- `8 TOOLS` - Pattern edits, Zoom, Sticky Params & Copy Settings.
- Sticky Parameters (in 8 TOOLS): cycles New / Existing / Off.
  New: empty-step edits stick to new notes. Existing: edits on existing notes stick too.
  Off: no stickiness (clean defaults for new notes). Live PLAY/MIDI/REC always keep real data.
- Copy Settings (in 8 TOOLS): checkbox filter for Ctrl+C / Ctrl+V (Pitch, Gate, Velocity,
  Probability, Micro-timing; All / OK / Cancel). Applies globally across all tracks & SEQ types.

#### PARAMETERS
- `K/N` - Raise/lower. M/B for fine edits.
- Gate is length. K/N & M/B steps are configurable in SETUP > SEQ Settings (default 1/8, 1/32).
- Set gate on a blank step for new notes.
- Velocity is strike strength (1-127). K/N: 10.
- Pitch sets note or lane. B/M move one.
- Chance is trigger probability per pass.
- Chance: K/N change 10%, M/B 1% (0-100%).
- Pitch K/N: one octave; M/B: one semitone.
- Slide (above grid) extends gate across steps. Accent triggers at velocity >=100.

### SEQ [Q] Drum Grid
<!-- id: seq_drum -->

- `F / X` - Select a drum lane
- `Z / C` - Move step cursor left / right
- `Enter` - Toggle drum hit at lane & step
- `K B N M` - Edit the highlighted live parameter on this lane
- `Fn+K/N` - Jump to current bar start / end
- `Alt+Pads` - Mute or solo individual drum lanes
- `Ctrl+D/H` - Double (2x) / Halve (1/2x) pattern
- `Ctrl+BS` - Open Clear options (notes / auto)

#### HEADER AND SOFT BUTTONS
- `Tab` - Focus param strip -> BAR -> Grid.
- `Z/C` - Cycle parameters while focused.
- `Enter` - Type exact value (or bar number).
- `F/X / Esc` - Return to the grid.
- `4 MODE` - Drums stay in grid mode.
- `5 QUANT` - Quantize pattern or V selection.
- `6 PARAM` - Cycle available parameters.
- `7 FOLLOW` - Track playback until a bar jump.
- `8 TOOLS` - Pattern edits, Zoom, Sticky Params & Copy Settings.
- Sticky Parameters (in 8 TOOLS): cycles New / Existing / Off.
  New: empty-step edits stick to new notes. Existing: edits on existing notes stick too.
  Off: no stickiness (clean defaults for new notes). Live PLAY/MIDI/REC always keep real data.
- Copy Settings (in 8 TOOLS): checkbox filter for Ctrl+C / Ctrl+V (Pitch, Gate, Velocity,
  Probability, Micro-timing; All / OK / Cancel). Applies globally across all tracks & SEQ types.

#### PARAMETERS
- `K/N` - Raise/lower. M/B for fine edits.
- Gate is length. K/N & M/B steps are configurable in SETUP > SEQ Settings (default 1/8, 1/32).
- Set gate on a blank step for new notes.
- Velocity is strike strength (1-127). K/N: 10.
- Pitch sets note or lane. B/M move one.
- Chance is trigger probability per pass.
- Chance: K/N change 10%, M/B 1% (0-100%).
- Pitch picks lane. Accent sets velocity >=100.
- Micro timing delays a hit by ticks.
- Gated samples release at gate end.

### PAT [P] Pattern Bank
<!-- id: pat_bank -->

- `F Z X C` - Select pattern slot in bank grid
- `Enter` - Queue selected pattern for playback
- `3 / 9` - Page pattern banks
- `Tab` - Switch focus to Pattern Chain pane
- `Ctrl+D/H` - Double (2x) / Halve (1/2x) pattern
- `D` - Duplicate selected pattern
- `BS` - Clear or delete selected pattern
- `4..8` - Softkeys: New, Dup, Tools, Chain, Clr

### PAT [P] Pattern Chain
<!-- id: pat_chain -->

- `F / X` - Select chain slot up / down
- `K B N M` - Change slot pattern or repeat count
- `3 / 9` - Scroll chain list
- `Enter` - Jump playback to selected chain slot
- `J` - Insert pattern into chain
- `BS` - Remove highlighted chain slot
- `Tab` - Return focus to Pattern Bank grid
- `Esc` - Unwind to Pattern Bank pane

### AUTO [A] Automation
<!-- id: auto_screen -->

- `Tab` - Toggle parameter lane vs step graph
- `Enter` - Open parameter destination chooser
- `Z / C` - Move step cursor left / right
- `F / X` - Select parameter or nudge point value
- `K B N M` - Set automation value (coarse / fine)
- `3 / 9` - Page bars backward / forward
- `V` - Scope copy / duplicate / clear points
- `BS` - Delete automation point at step
- `4..8` - Softkeys: Lane, Smooth, Clear, Flw

### ENG [E] Browser
<!-- id: eng_browser -->

- `Z / C` - Move to parent / child column
- `F / X` - Select source, category, patch, preset
- `Tab` - Expand / collapse detail inspector
- `Space` - Audition highlighted instrument
- `Enter` - Load selected engine / preset
- `Esc` - Cancel and return to ENG
- Sources: AMY, Drums, LV2, MIDI, User

### ENG [E] AMY Juno Synth
<!-- id: eng_juno -->

- `F Z X C` - Select parameter card on page
- `K B N M` - Adjust focused synth parameter
- `3 / 9` - Page through Juno parameter banks
- `Ctrl+P` - Open local Patch Manager
- `4 ENG` - Open hierarchical ENG browser
- `5 VCE` - Toggle Poly / Mono voice mode
- `6 LRN` - Learn MIDI CC or 8ENC dial (Tab: MAP)
- `7 INT` - Reset parameter or init patch
- `8 RTE` - Jump to track MIDI routing
- `A` - Jump to AUTO for focused parameter
- `Ctrl+M` - Open global Map Manager
- Envelopes show resolved ms & Sustain %; Wave shows active oscillators (Pulse/Saw).

### ENG [E] AMY DX-7 FM
<!-- id: eng_dx7 -->

- `F Z X C` - Select DX-7 parameter card
- `K B N M` - Adjust focused FM parameter
- `3 / 9` - Page through DX-7 control banks
- `Ctrl+P` - Patch Manager & DX-7 .syx import/exp
- `4 ENG` - Browse DX-7 Banks 1-4 & user .syx
- `5 VCE` - Toggle Poly / Mono voice mode
- `6 LRN` - Learn MIDI CC or 8ENC dial (Tab: MAP)
- `7 INT` - Reset parameter or init DX-7 voice
- `8 RTE` - Jump to track MIDI routing
- `A` - Jump to AUTO for focused parameter
- `Ctrl+M` - Open global Map Manager
- Op EG Time scales operator envelopes 20-250% (100% = patch default).

### ENG [E] Drum Engine
<!-- id: eng_drum -->

- `F Z X C` - Select pad or voice parameter card
- `K B N M` - Adjust pitch, decay, tone or level
- `3 / 9` - Page drum voice controls
- `Shift+Key` - Audition drum pads live
- `Ctrl+P` - Save / load drum kit patches
- Sample Drums: Ctrl+P > Factory > CR-78 or DR-110
- Sample Drums: ENG > 4 > Drums > Sample Drums > Enter. F/X picks a kit, Enter loads
- TIME: Enter on Name edits. Blank uses the WAV filename without .wav
- TIME: Choke group Off or 1-16 (B/M). A hit cuts other pads in its group
- Tab then Enter lists all 81 pages and what each edits. F/X, Enter selects
- Sample Drums: 5 selects a pad. 3/9 pages through SAMPLE, ENV, TONE, TIME, LFO
- Enter on WAV assigns or relinks. Backspace clears. Ctrl+Z/Y undo/redo
#### TWO LFOS PER PAD
- On LFO use Z/C to pick LFO1 or LFO2.
- F/X moves between Dest, Wave, Depth and Freq.
- Dest: Off, Pitch, Level, Pan, Cutoff, Resonance
- Cutoff and resonance need Filter on TONE.
- Wave: sine, triangle, saw up/down, square,
- or S&H (hold a random value each cycle).
- Depth: 0-100%. Both can use the same target.
- Freq: 0.1-20 Hz. M/B: +/-0.1, K/N: +/-1 Hz.
- Each hit starts both waves again.
- Try Pitch at 4 Hz and Pan at 2 Hz.

#### PLAYBACK AND SHARING
- TIME: ONE-SHOT uses Hold. GATED releases both envelopes on key-up
- REPITCH links speed and pitch. STRETCH prepares in background. Esc cancels
- FILES: 1 Save Portable. Ctrl+P: 4 SAVE, 8 PORT in Factory
- Ctrl+P: 8 EXPORT writes exports/NAME.0lab
- Exports: Enter imports ZIP. 4 PATH reads kits.
- `4 KIT` - Open ENG drum kit browser
- `5 VCE` - Voice / polyphony settings
- `6 LRN` - Learn MIDI CC or 8ENC dial (Tab: MAP)
- `7 INT` - Reset pad parameters
- `8 RTE` - Jump to drum MIDI map & routing

### ENG [E] LV2 Plugin
<!-- id: eng_lv2 -->

- `F Z X C` - Select LV2 parameter card
- `K B N M` - Adjust LV2 port value (coarse/fine)
- `3 / 9` - Page through plugin parameter banks
- `Ctrl+P` - Save / load LV2 user patches
- `4 PLG` - Open ENG LV2 plugin & preset browser
- `5 VCE` - Toggle Poly / Mono voice mode
- `6 LRN` - Learn MIDI CC or 8ENC dial for port
- `7 SMP` - Load WAV sample (for samplv1)
- `8 INT` - Reset plugin defaults
- `A` - Jump to AUTO for focused LV2 port
- `Ctrl+M` - Open global Map Manager

### ENG [E] External MIDI
<!-- id: eng_midi -->

- `F Z X C` - Select MIDI CC / channel card
- `K B N M` - Adjust port, channel or CC value
- `3 / 9` - Page external MIDI CC banks
- `4 PRT` - Select MIDI output port
- `5 CHN` - Cycle Send / Receive / Thru channel
- `6 CC#` - Assign CC number for focused card
- `7 SNC` - Toggle MIDI Clock sync output
- `8 RTE` - Open full FX/Routing MIDI I/O page

### ENG [E] Audio Track
<!-- id: eng_audio -->

- `F / X` - Select WAV File, Start, Stop, Loop, Loop Start, Loop End or BPM / Sync
- `Enter` / `5 WAV` - Open `.wav`-filtered file picker to assign WAV (auto-detects BPM)
- `B / M` - Fine adjust time (±1ms / ±10ms / ±0.1s / ±1s) or BPM (±0.1 BPM)
- `K / N` - Coarse adjust time (±10ms / ±100ms / ±1s / ±10s) or BPM (±1.0 BPM)
- `3 / 9` - Time step scale (1ms / 10ms / 100ms / 1s), or `÷2 / ×2` BPM on BPM / Sync row
- `Enter` (on BPM / Sync) - Cycle stretch mode: `FREE` / `RPCH` (varispeed) / `WSLA` (real-time WSOLA)
- `Backspace` - Clear WAV assignment on WAV File row (undoable via Ctrl+Z)
- `4 ENG` - Open ENG browser to switch track type
- `6 LOP` - Toggle loop playback ON / OFF (stays within Start..Stop range)
- `7 RST / BAR / RND` - Reset WAV (row 0), snap Loop End to 1/2/4/8 bars (rows 1–5), or offline SignalsmithStretch render to `recordings/` (row 6, Ctrl+Z undoes)
- `8 FX` - Jump to Track FX insert rack (use TRACKS `K/B N M` transpose for varispeed pitch)

### FX [R] Insert Slots
<!-- id: fx_slots -->

- `F / X` - Select FX slot or parameter
- `Tab` - Toggle slot list vs parameter editor
- `K B N M` - Adjust focused FX parameter
- `3 / 9` - Switch FX page: Slots / Macros / MIDI
- `4 BYP` - Bypass or enable focused FX slot
- `5 LOD` - Load LV2 effect into slot
- `6 MOV` - Reorder FX slot in insert chain
- `7 INT` - Reset effect parameters
- `8 REM` - Remove effect from slot

### FX [R] Macro Controls
<!-- id: fx_macros -->

- `F Z X C` - Select macro card M1..M8
- `K B N M` - Adjust macro value (multi-dest fanout)
- `3 / 9` - Switch FX page: Slots / Macros / MIDI
- `4 TGT` - Add or pick macro destination target
- `5 LRN` - Learn MIDI CC or 8ENC dial to macro
- `6 CLR` - Clear macro bindings
- `Tab / Ctrl+M` - Open full-screen Map Manager
- `8 DEF` - Reset macro to default value
- Internal M1..M8 stay driven by Alt [PERF]; 8ENC dials use explicit Map Manager routes.

### FX [R] MIDI Routing
<!-- id: fx_routing -->

- `F Z X C` - Select routing card or drum pad map
- `K B N M` - Change port, channel or note mapping
- `3 / 9` - Switch FX page: Slots / Macros / MIDI
- `4 PRT` - Select MIDI port
- `5 CHN` - Cycle Send / Receive / Thru channel
- `6 THR/MAP` - Toggle MIDI Thru or open Drum Map
- `7 SNC` - Toggle MIDI Clock sync
- `8 CC#` - Edit CC routing or In/Out drum map

### PLAY [L] Live Keyboard
<!-- id: play_screen -->

- `Keys` - Play notes or drum pads
- `3 / 9` - Melodic octave down / up
- `1 / 2` - Change the active track
- `Tab` - Switch between keys and settings
- `Z / C` - Select root/scale or VEL
- `Enter` - Open the focused setting
- `Picker` - Z/C column, F/X row
- `VEL` - Type 1-127. Tab goes here on drums
- `Enter / Esc` - Apply or cancel the edit
- `4 SCALE` - Cycle scales (melodic only)
- `5 ROOT` - Cycle roots (melodic only)
- `6 HOLD` - Toggle note latch
- `7 VELOCITY` - Cycle velocity presets
- 16, 32, 48, 64, 80, 95, 112, 127, repeat
- `8 MACROS` - Show or hide macro meters
- Drum names stay above grey key letters
- `Esc` - Return to the previous screen

---

## TOOLS

### TRACKS [T] Overview
<!-- id: tracks_screen -->

- `F / X` - Select track row (live level meters)
- `Z / C` - Adjust filter or track transpose
- `K B N M` - Nondestructive track transpose (+/-)
- `3 / 9` - Page track banks
- `Enter` - Jump to SEQ for highlighted track
- `Tab` - Toggle track filter bar vs list
- `4..8` - Add, Reorder, Mute/Solo, Delete
- Start-pattern badge shows queued pat

### MIXER [I] Console
<!-- id: mixer_screen -->

- `Z / C` - Select channel strip 1..8
- `F / X` - Switch Level vs Pan parameter
- `K B N M` - Adjust strip Level, Pan or Master
- `3 / 9` - Page 8-channel mixer banks
- `Tab` - Toggle channel strips vs Master strip
- `4..8` - Mute, Solo, Pan, Clear clip, WAV Rec
- `Header` - Stereo master meter latches red clip

### SONG [S] Arrangement
<!-- id: song_screen -->

- `F / X` - Select song section row
- `Z / C` - Select track column across bank
- `K B N M` - Assign pattern, >> or >>0 stop
- `3 / 9` - Page track columns
- `Tab` - Toggle section header vs cell grid
- `4 +SCT` - Add new song section
- `5 REN` - Rename section (in header focus)
- `6 MOD` - Toggle Pattern vs Song playback mode
- `7 LOP` - Toggle song loop
- `8 DEL` - Delete section or WAV capture

### TIME [W] Clock & Quant
<!-- id: time_drawer -->

- `F Z X C` - Select field across timing groups
- `K B N M` - Adjust BPM, Swing, Metronome, Quant
- `Tab` - Jump between the 3 field groups
- `4..8` - Tap tempo, Metronome, Count-in, Mode

#### LIVE INPUT QUANTIZE
- `Quant` - Off, 1/16, 1/8, 1/8T, 1/4 + Strength
- `Launch Q` - Bar, Beat or Immediate pattern launch
- `Esc / W` - Close TIME drawer to prior screen

### FILES [O] Projects, WAV & MIDI
<!-- id: files_screen -->

- `Tab` - Toggle focus between tabs and list
- `Z / C` - PROJECTS, TEMPLATES, WAV, MIDI
- `F / X` - Select a file
- `4 LOAD / Enter` - Open, audition or import
- `5 SAVE` - Save project as .0tr
- `6 RENAME` - Rename selected user file
- `7 DUPE` - Copy file under a new name
- `8 ALL` - Browse filesystem from home
- `Backspace` - Confirm deletion of user file
- `Esc` - Stop WAV audition or close picker
- `U` - Open SETUP directly

#### ALL FILES
- Enter installs a .0lab kit in Sample Drums User.
- Ctrl+P recalls it. Your project stays open.
- `Arrows / F Z X C` - Move selection
- `Enter` - Open directory or supported file
- `.` - Refresh directory
- `..` - Go to parent directory
- `Esc` - Restore FILES pane and selection
- `DUPE template` - Copy to 0lab/midi. Open via ALL.

#### MIDI IMPORT
- `.mid / .midi` - Put files in 0lab/midi or use ALL
- `One Track` - New MIDI track by default
- `Z / C` on destination - Choose an existing track
- `Sources` - Tick the source rows to merge
- `Patterns` - Import adds new patterns to each destination
- `Multiple Tracks` - Set destination or Skip per source
- `Full Import` - Map in order and add MIDI tracks
- `F / X` - Select mode or mapping row
- `Z / C` - Change destination or source selection
- `Enter` - Review import, then DO IT
- `Esc` - Cancel review or return to FILES
- `Timing` - Keep offsets and lengths on the project grid
- `Review` - Source tempo, meter and omitted MIDI data
- `PAT / SONG` - Play split windows in order to sustain ties
- `Ctrl+Z / Y` - Undo or redo the import

### SETUP [U] System & Theme
<!-- id: setup_screen -->

- `F / X` - Select setting row (Audio/MIDI/I2C/Theme)
- `K B N M` - Change focused setting value
- `I2C DEV` - Enter opens I2C Devices (PaHUB/8ENC/CKB)
- `LRN CH` - Track Ch or All Ch global Learn scope
- `MAP MGR` - Enter or Ctrl+M opens Map Manager
- `Diag` - Live Battery, Audio, MIDI, 8Enc, CPU%
- `Asterisk` - Orange * marks unsaved config edits
- `4 LOG` - Open full-screen MIDI Log (Ctrl+L)
- `5 AUDIO` - Test or restart audio device
- `6 SCN` - Rescan external MIDI & I2C devices
- `7 SAVE` - Persist ~/.0lab.conf settings
- `8 RST` - Revert unsaved draft edits
- `Enter` on ABOUT (last row) - Version & URL
- `Esc` - Close About and keep row focus
- Space, 0 and Ctrl+R work in About

### Patch Manager (Ctrl+P)
<!-- id: patch_manager -->

- `F / X` - Select local patch or DX-7 .syx bank
- `Z / C` - Navigate source / category columns
- `Shift+Key` - Audition patch live while browsing
- `Enter` - Load highlighted patch to track
- `4..8` - Save, Load, Rename, Export .syx, Del
- `Ctrl+Z/Y` - Undo / redo patch recall
- `Esc` - Close Patch Manager

### Map Manager (Ctrl+M)
<!-- id: learn_manager -->

- `Ctrl+M` - Toggle full-screen Map Manager globally
- `F / X` - Select MIDI CC, 8ENC, Control, or MIDI OUT row
- `Z / C` - Move field (SCP/SRC/CTL/PORT/LED/D/O)
- `K B N M` - Edit focused field (coarse / fine)
- `Enter (SRC)` - Open 2-column I2C / MIDI Source Picker
- `Tab` - Toggle filter bar vs table
- `Enter (bar)` - Toggle Track Ch / All Ch Learn scope
- `4 FILTER` - Cycle filter: ALL / CH1-16 / I2C / OUT / BTN
- `5 LEARN` - Arm type-safe Learn on selected row
- `6 DELETE / BS` - Delete mapping (undoable via Ctrl+Z)
- `7 ADD` - Open 2-column Add Mapping target browser
- `8 FIELD` - Cycle editable field on selected row
- `Ctrl+Z/Y` - Undo / redo any mapping edit (live too)
- `P Q..U / G` - Jump directly to screen or GO leader
- `Esc / Ctrl+M` - Close Map Manager

#### MAPPING SYSTEM, 8ENCODER & CARDKB ROUTING
- 8ENC dials & CardKB use explicit mappings only; unmapped controls do nothing.
- Arm 6 LRN (ENG) or 5 LEARN (FX/Map) and move CC or 8ENC dial for synth/FX params.
- Press 7 ADD to bind Mixer/Track Transpose (+/-1, +/-12, 0), SEQ step params (Pitch/Vel/Gate/Micro/Prob/Scope), FX Bypass, Patterns, Song, Transport, Nav (cursor X/Y, Up/Dn/Lt/Rt/OK/Back, Screens/Patches), Script hooks, or 8ENC -> MIDI OUT routes, then Learn immediately.
- 8ENC dials bound to Track Transpose, SEQ step params, or Cursor X/Y use relative ticks (no jumping between steps); MIDI CC maps 0-127 directly.
- Strict input gating: buttons, CardKB keys & MIDI notes bind ONLY Toggle/Trigger actions (rejected on ranged params); dials & MIDI CC bind ONLY ranged params.
- Unmapped 8ENC dial push-button toggles Fine (+/-1); once bound to a Toggle/Trigger, clicking fires the bound action instead of toggling Fine.
- Enter on SRC/I2C/CKB/DST opens the 2-column Source Picker (remembers last pick).
- Re-learning or moving an 8ENC mapping carries its custom LED color forward.
- Routes, LED colors & typed ControlBindings persist in .0tr v23 projects.

#### LED COLOR PICKER (ENTER ON LED)
- Select LED field on an 8ENC row: B/M or K/N cycles Auto + 9 preset colors.
- `Enter` - Open 2-pane Presets / RGB Color Picker
- `Tab / 5 PANE` - Switch Left Presets <-> Right RGB pane
- `F / X` - Select preset or R / G / B channel
- `B/M Z/C K/N` - Adjust RGB by +/-1, +/-8, +/-16
- `4 AUTO` - Reset dial to Auto route-type color
- `Enter / 8` - Apply color (undoable; live LED preview)
- `Esc / 7` - Cancel without changing project data
- Mapped LED brightness scales with MIDI value (0-127); unmapped LEDs stay off.

### I2C Devices (SETUP -> I2C DEV)
<!-- id: i2c_devices -->

- `F / X` - Select PaHUB, 8Encoder, or CardKB row
- `Z/C / Enter` - Cycle 8ENC step: Fine(1) / Std(2) / Fast(4)
- `4 I2C` - Toggle I2C polling & Grove 5V/I2C1 mux
- `5 BUS` - Cycle Linux I2C bus (/dev/i2c-1 etc.)
- `6 SCN` - Rescan I2C bus, PaHUB2.1 & downstream
- `7 STP` - Cycle selected 8ENC step sensitivity
- `8 MAP` - Open Map Manager filtered to I2C routes
- `Dial Click` - Toggle Fine (+/-1) on that 8ENC dial
- `Esc` - Return to SETUP
- Auto-detects PaHUB2.1 (0x70-0x77, ch 0-5), Unit 8Encoder (0x41) & CardKB (0x5F).
- Topology IDs: DIR (direct Grove) and P0..P5 (PaHUB channels); offline units show MISS.

### MIDI LOG (Ctrl+L)
<!-- id: midi_log -->

- Full-screen Cobalt tool view (7 event rows, live per-core CPU% & dropped count).
- `Tab` - Toggle event rows vs filter strip
- `F / X` - Scroll rows or open filter menu
- `Z / C` - Move across ENDPOINT / SRC / CH
- `SRC` - ALL / EXT / INT / I2C (Grove 8ENC & CardKB)
- `CH` - MIDI Ch 1-16 plus specific I2C controllers
- `3 / 9` - Page older / newer event rows
- `4` - Pause / resume live event scroll
- `5 CLEAR` - Clear log history and reset filters
- `6 RESET` - Reset all 5 filter axes (undoable)
- `7 T:...` - Cycle Event Type (Notes/CC/Auto/Oth)
- `8 DIR` - Cycle Direction (ALL / IN / OUT)
- `Space / 0` - Transport & DUB/TAKE stay live
- `Esc / Ctrl+L` - Close MIDI LOG (hold Esc to quit)
