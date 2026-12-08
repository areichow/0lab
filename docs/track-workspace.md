# Track workspace

ZeroAcid launches directly into Steps with a blank independent-track project. **Ctrl+O, V** opens the mixed song, then **Space** auditions it. Use **Ctrl+O, G** for the 15-step 6W6, 64-step AMY bass and 128-step AMY chords example. The bass chain plays 64, 9 and 9 steps. Use **Ctrl+Shift+T** for v5 Groovebox projects and **Ctrl+J** for Legacy MiniAcid scenes.

| Task | Keys on the Zero |
| --- | --- |
| Select a track | **Alt+1 / Alt+2** select adjacent tracks. **Alt+3 / Alt+4** jump eight-track banks. **1, 2, 6** select the first three. |
| Open track pages | From Steps, **Ctrl+Fn+F** (Ctrl+Up) goes to Automation. **Ctrl+Fn+X** (Ctrl+Down) goes to Patterns, then Chain, Instrument or Routing, Controls, Mixer, Song and Files. The desktop uses Ctrl+Up/Down. The configurable default aliases are **Ctrl+K/N** and **Alt+L/M**. **Ctrl+E** returns to Steps. |
| Edit and audition | **A/D** move one step, **S/Shift+S** move a bar, and **Alt+A/D** jump 128 steps. The Z-through-P note layout toggles notes at the cursor. Hold chords by entering several pitches at the same step. **F, 7/8** set upcoming note velocity or gate length. **H/J** copy/paste a bar. **Alt+F/V** rotate. **Enter** switches between editing and live keys. **Ctrl+Enter** auditions from the cursor in stopped Pattern mode with MIDI sync off. Earlier automation is in effect. Other tracks launch from their own beginning. |
| Make patterns | On Patterns, **N** creates, **J** duplicates, **R** renames, and **K/L** reorder. **7/8** change length by one step, **Shift+7/8** by sixteen. **B** trims to the last cursor step. **A/D** select for editing. **Enter** launches or queues the selected pattern, and **X** cancels the queue without changing playback. |
| Make a chain | On Chain, **H** appends the Edit pattern and **G** replaces the current reference with it. **A/D** select entries, **7/8** change repeats, **K/L** reorder, and **Backspace** removes. **Enter** enables chain launch in Pattern mode. |
| Edit a song | **Ctrl+T** opens Song. **H** adds a section, **A/D** select it, **F** chooses duration or repeat count, **7/8** change the value. For the selected track, **G** cycles Stop, Restart pattern, Restart chain when available, and Continue. **B** assigns the Edit pattern directly. **Enter** starts from the selected section. **Y** toggles song loop. |
| Record | In Pattern mode, select the track and its Edit pattern, press **5**, confirm replacement if prompted, and start playback with **Space** if stopped. Capture runs for one pattern cycle. Notes still held at the end are closed at that boundary. The completed take starts sounding at the next launch boundary of that pattern after preparation. Other tracks keep playing. While the take is armed or queued, press **5** to cancel it. Stopping publishes a completed take immediately. **Ctrl+R** records the stereo master, including a one-second tail when started from a stopped, nonlooping song. |
| Change track settings | On Instrument/Routing use **N/D/M** to create synth, drum or MIDI tracks, **R** to rename, **K/L** to reorder, and **Backspace** to delete. **V** changes Mono/Poly on a melodic track. **X** proposes a type change. Confirm the replacement if it would discard incompatible content. **Ctrl+G/H** mute or solo the selected track. |
| Add or assign an LV2 instrument | **Ctrl+I, P** opens Add LV2. **Ctrl+I, B** opens the same browser for the selected track. Use **A/D** to browse by name, **F** to scroll requirements or the URI, and **Enter** to select. A replacement dialog shows whether incompatible automation and state will be removed. On the LV2 instrument page, **7/8** changes receive channel, **U** enters a sample path where supported, and **Z** resets the instrument state or retries an unavailable assignment. |
| Edit controls | **Ctrl+L** opens Controls. **A/D** select the control, **K/L** change the eight-control encoder bank, and **7/8** edit. **H** learns a MIDI CC on the receive channel, **Backspace** clears that binding, and **R** resets the stored base. **Ctrl+Shift+Y** opens the track mixer. **Ctrl+U** opens shared MIDI and device setup. |
| Automate | From Steps press **Ctrl+Fn+F** or **Ctrl+K**. Move the step cursor with **A/D**, cycle parameters with **G/Shift+G**, add with **H**, adjust with **7/8**, and remove with **Backspace**. For a live pass, start playback and use **Ctrl+W** to arm writing, then move a learned CC, encoder, or control on **Ctrl+L**. **Ctrl+W** ends writing and **Ctrl+X** clears temporary overrides. |
| Save and reopen | **Ctrl+S** saves. **Ctrl+O, 2** saves a new copy. **Ctrl+O, 3**, name, **Enter** reopens. The files are `.ztrack` under ZeroAcid's data directory. |
| Load the examples | **Ctrl+O, G** loads the odd-length song. **D** loads dense 1024-step patterns, **L** loads the sparse 1024-step fixture, and **I** loads the MC-101 receive setup. **N** starts a blank track project. **V** loads the mixed LV2 song. |

The examples have an explicit 64-step Opening followed by a 65-step Continue section. Continue carries a track's phase and held sequence events across the section boundary. Starting directly on a Continue section without prior material leaves that track silent. A restart or stop assignment cuts outgoing sequenced gates at the section boundary, including gates scheduled beyond the cut by swing. Independently held live notes remain held. Song length is independent of individual pattern lengths. The Song page displays the current section's length, repeat count and assignment for the selected track.

Mono uses last-held-note priority across the sequencer, keyboard and MIDI. Chord tones at the same musical tick arrive in ascending pitch order, leaving the highest pitch on top. Releasing a newer pitch restores the latest surviving pitch and its velocity. A shared pitch stays held while any source owns it. MIDI sustain holds the MIDI source until pedal up. Mono retriggers when the sounding pitch changes. The engine's allocation is separate, and switching voice mode preserves the stored polyphonic data. No current Track workspace engine advertises a native legato transition.

## Capture and pattern actions

Choose the track's default capture mode with **Tab** in the track name prompt or
**Ctrl+Shift+G** in Add LV2. **Ctrl+Shift+G** changes the default and all existing
patterns. **T** on Patterns changes only the selected pattern. These actions
change future capture. They leave existing notes, automation and CC positions
intact. Quantized capture snaps to sixteenths and gives melodic notes a minimum
one-step gate. Unquantized capture preserves each accepted note-on, note-off,
velocity, control write and MIDI CC 0–119. A recorded lane replaces points for
that lane only. A notes-only take preserves the existing point lanes. A take
containing only controls or CC preserves existing notes. Note-ons of the same
pitch pair with releases in arrival order. Playback shares a sounding gate for
overlapping instances of one pitch. Sustain is stored as CC 64 and the actual
note-off stays at the captured position.

The raw MIDI reader receives bytes with no driver-provided event timestamps.
The producer assigns the completed message to the start of the **256-frame
render block** where it consumes the bytes. The reader polls at roughly 2–5 ms
intervals, and multiple messages read together can share a timestamp. At
44.1 kHz, the block interval is **5.805 ms**. Capture follows the producer
clock, which leads speaker presentation by the buffered audio and device
latency. The file stores integer ticks at 96,000 per beat, about 5.2 µs per
tick at 120 BPM. This finer unit avoids additional musical-step rounding.
Tempo edits preserve the last frame/tick anchor. Swing changes take effect
at the next two-sixteenth boundary, and capture inverts the swing in force
for each event. Timing matches replay at the corresponding swing phase and
with the same tempo/swing changes. Global or track swing changes outside
that schedule reshape the positions of patterns that follow track swing.
An odd-length loop can start on alternating halves of the absolute swing pair.

Open **Patterns** with **Ctrl+B**.

- **Q** opens Quantize. **F** selects a field and **7/8** changes it. Choose
  quarter, eighth, sixteenth, thirty-second or their triplets, and a strength
  of 0–100%. The default moves starts and keeps audible gate lengths where
  they fit. Enable ends to quantize both edges. The command snaps automation
  and CC points as well. It compares target distances in audible time and
  moves each position by the selected fraction.
- **Current track swing** uses the track swing grid measured from a fresh
  pattern launch and plays through the track's swing. **Straight** or
  **Selected swing** converts the pattern to a fixed playback clock and
  bakes the chosen grid into the recorded ticks. Subsequent track swing
  changes leave those patterns alone. Apply Current track swing to return to
  track swing. Strength zero leaves the timing mode and data alone.
- A tie chooses the earlier grid position. Starts stay on a grid point before
  the endpoint. Ends can use the endpoint and keep a positive gate. An
  overhanging gate is clipped. Every colliding note and point is kept.
  At the same time and lane, points keep insertion order and the last value
  applies. A 100% quantize to the same grid is idempotent.
- **C**, **U**, and **W** open the same Clear dialog with both controls, Notes
  only, or Automation & CC only enabled. The initial range is the whole
  pattern. **F** selects a control or endpoint, **G** cycles bar, beat and
  thirty-second adjustment, and **7/8** adjusts it. Positions are bar, beat,
  and subdivision, starting at 1. Clear removes note starts and points at or
  after Start and before End. The preview counts both classes. In playback,
  parameter automation is recalculated from the last surviving point or base.
- **O** doubles the length and duplicates events at the old length offset,
  with gates clipped to the end of each copy. The command checks length and
  capacity before editing. **I** halves, rounding up to a whole step,
  removing later starts and points, and clipping crossing gates. **B** trims
  to the cursor. Backspace deletes the selected pattern and its references.
  Removing the only pattern is disallowed.
- **Esc CANCEL** closes a confirmation. **Enter DO IT** runs it. Clear and
  Quantize also work while playing. Stop for structural edits and history.
  While a confirmation is open, its keys do not launch or edit the sequencer.

## History and clipboard

**Ctrl+Z** undoes and **Ctrl+Y** redoes. Help shows both action names and the
clipboard type. A completed take is one operation. Repeated adjustments
to the same field and continuous controller changes group within a 450 ms
pause. Save records the current history position, so an undo or redo to
that position clears the dirty marker. A new edit discards the redo branch,
and opening a project starts a fresh history. The history retains up to
32 edits within a 128 MiB document snapshot budget. Large embedded samples
reduce the available depth. Playback event lists are rebuilt on restore
and excluded from the history budget. Track and pattern identity allocators
remain monotonic across history branches.

**Ctrl+C** on Steps or Mixer copies the full selected track. On Instrument,
Routing, Plugin, or Controls it copies configuration only. Paste either on
Steps or Mixer to make a new track. Configuration paste starts with an empty
pattern. Receive channel is assigned to a free channel when the copied one is
occupied. Plugin state and embedded samples are copied by value. Patterns and
chain references get fresh identities. Song sections keep their existing
assignments. On Patterns, **Ctrl+C** copies the selected pattern and
**Ctrl+V** pastes it onto the selected track after checking notes, automation,
and bank capacity. The clipboard owns its data and survives source deletion.
In a name or path prompt, Ctrl+C/Ctrl+V operate on text instead.

## Interfaces for the next UI

- `TrackProject`, `TrackPart`, `TrackPattern`, `ChainEntry`, and `SongSection` in `track_project.h` define the document. Stable track and pattern IDs own edits and references, including after list reordering. Track type and voice mode are separate from the built-in engine assignment in `LabTrack`. A plugin assignment carries an instrument URI.
- `TrackProject` supplies pattern creation, deletion, renaming, ordering, assignment validation and chain/section edits. `PolyphonicSession` supplies instrument-aware track creation, deletion, rename, reorder, voice-mode changes and validated engine changes. Structural edits in the current UI are stopped operations. Step, bar, pattern and track selection belong to the view model. `track_pages` supplies the track-dependent page list.
- `TrackTransport` owns active and queued IDs, the local step, loop/chain repeat cursor, live source gates, and recording. It reads prepared event lists, with absolute swing and one tempo anchor. At pattern end it releases sequence gates and resets automation to base values before processing incoming events. It does not walk every stored note on every audio block.
- `track_file.h` owns track-file validation and atomic save/reopen. Only actual notes and points allocate pattern content storage. Caps are 32 patterns per track, 64 chain entries per track, 64 song sections, 8,192 notes and 4,096 automation points per pattern and 262,144 combined notes/points per project. v7 adds stable LV2 symbols, float values and state. v8 stores timed automation and CC, capture modes, and the playback timing flag. v6 and v7 open directly, default to unquantized capture and upgrade on save. v5 opens in the compatibility workspace.
- The MC-101 example listens on channels 1–4 with 6W6 drums on channel 4. It maps the eight pitches observed on this device (63, 73, 68, 75, 72, 70, 82, 84) to the eight kit lanes in catalog order. The mixed LV2 example uses the same channel-4 mapping. Their output and forwarding are off. The mappings are saved in track projects.

## LV2 controls and project assets

A plugin track identifies the instrument by URI and each control by its LV2 port symbol. Saved values use 32-bit floating point. The runtime catalog supplies range, unit, group, logarithmic, integer, toggle and scale-point information. CC input and encoder turns use the same parameter operation as Controls. Automation holds its most recent point value until the next point, with updates at the same render-block resolution as notes. The producer applies each block's control values before delivering its ordered MIDI to the plugin. The block interval is 5.805 ms. Mono note policy belongs to the track and uses note release/retrigger.

For samplv1, use **Ctrl+I, U**, type the path to a readable sample, and press **Enter**. Once loading completes, save the named project. ZeroAcid embeds files provided through LV2 state path mapping in the .ztrack file, up to 8 MiB per instance and 32 MiB per project. On reopen, the host materializes them in a private temporary directory for that instance and removes the copies when it closes. Moving the .ztrack file carries those samples with it. Share only audio files that you have permission to redistribute. The host preserves a missing plugin or asset assignment, along with its notes, controls, routing, and saved state. The instrument page shows the reason and the other tracks remain playable.

Plugins that store proprietary file references inside opaque state can require separate assets. The host embeds files that plugins publish through standard state path mapping. Native plugin windows and a preset browser are outside this release. [Installed targets, host features and process boundaries](zero-lv2-inventory.md)
