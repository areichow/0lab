# ZeroAcid Groovebox

ZeroAcid opens the Groovebox directly from APPLaunch. The factory keys below use Ctrl and Alt on the Zero. Hold **Alt** while tapping **M/L** to move forward or backward through cards. **Ctrl+N/K** does the same. **Esc**, then **7/8**, pages through the current card’s shortcuts. The Groovebox inherits global card bindings in `~/.zeroacid.conf` and accepts `polyphonic.next_card` and `polyphonic.previous_card` overrides.

| Task | Physical keys |
| --- | --- |
| Load the demonstration | **Ctrl+O, F**, then **Space** to play Filter Sweep. |
| Shape the bass | **Ctrl+I, 1, G** selects A’s cutoff from Level. **7/8** lowers or raises it. **F** changes groups and **G/Shift+G** browses controls. |
| Shape the chords | **2**, then **G** for the DX7 feedback control. **G** again for operator envelope time. |
| Write while playing | **Ctrl+W**, move the selected control with **7/8** on Instrument or turn its MIDI/8Encoder controller, then **Ctrl+W** to finish. |
| Assign a MIDI CC | On Instrument select the track and parameter. Press **H** and move the controller on that track’s MIDI channel. **Ctrl+M** shows the assigned CC and channel. **Backspace** there clears it. The example already maps cutoff to CC74 on channel 1. |
| Review points | **Ctrl+A** opens Auto. **A/D** moves by step and **S/Shift+S** moves by bar. **H** adds, **7/8** changes, **C/V** copies and pastes, and **Backspace** removes a point. |
| Save and reopen | Press **Ctrl+S**, type a name and press **Enter**. After restarting, press **Ctrl+O, 3**, then use **Fn+F/Fn+X** to browse with Up/Down, or type the name. Press **Enter** to open. |
| Configure devices | Press **Ctrl+U**. **Fn+F/Fn+X** selects a row. **Fn+Z/Fn+C** changes it or browses detected devices. **Enter** edits a text field. **Ctrl+S** applies and **Esc** returns. |
| Switch to Legacy | Press **Ctrl+O, L**. **Ctrl+J** returns to the open Groovebox project, stopped. |

## Sound controls

| Family | Parameters | When changes are audible |
| --- | --- | --- |
| Both | Level, 0–100% | Current and subsequent voices, smoothed across render blocks |
| Juno | Cutoff offset, −48 to +48 semitones, and resonance, 30–250% of ROM | Current and subsequent voices, smoothed. Cutoff keeps ROM key tracking and filter modulation. |
| Juno | Attack, decay and release, 20–250% of ROM, and sustain trim, 0–100% | All four voices use the new segment values. Held voices use the revised contour at their elapsed position. A release-time edit also affects a release already in progress. Sustain trim 50 uses the ROM value. |
| Juno | Main waveform blend, ROM, Pulse or Saw | Discrete on the next render block, including held voices. The sub oscillator and noise retain the ROM mix. |
| DX7 | Feedback, 0–50%, and operator envelope time, 20–250% of ROM | Feedback is smoothed on held and new notes. Envelope time scales all six operators and can alter the current contour as well as newly triggered notes. |

**Backspace** on Instrument restores the selected synth’s ROM sound. Mix Level and pattern automation keep their values. Changing patches from Mix releases that synth’s voices and clears its sound overrides. Automation and CC assignments keep their stable parameter identities. Controls unavailable on the selected patch are parked until a compatible patch returns. The two synths have separate voice pools and separate AMY EQ buses.

## External parameter control

- The project owns track MIDI channels, CC assignments and encoder bank selections. Setup owns the device IDs, output sink, encoder enable and Grove bus for the application. MIDI input is enabled per project on MIDI with **M**. Use a USB MIDI interface with a raw ALSA port and set MIDI Source to **Auto** or pick that port. Legacy provides MiniAcid scene import, 303 controls and MIDI output.
- Learn uses the selected track’s receive channel. CC64 stays assigned to sustain. CC120–127 are reserved. A channel and CC pair can address one parameter. Moving a track to a conflicting channel leaves the previous channel selected.
- The Instrument card displays assignments with **B**. **J/K** changes the selected track’s bank. Synths have one bank. Drum banks follow the catalog order from kit processing through voice controls, and each drum engine remembers its own bank. Encoders act on the selected track from any card.
- While playing with Write off, a keyboard, MIDI or encoder edit stores the base value and temporarily controls that parameter for the current pattern pass. **Ctrl+X** resumes stored automation immediately. At the next loop or pattern boundary, step-one automation takes over where present. When stopped, a normal edit changes the base directly.
- With **WRITE** on, edits land at the current swung sixteenth of the sounding pattern. They replace the value at that step and skip redundant values. Write can stay armed across boundaries. When stopped, start playback before writing. A full lane reports **Automation full**. Turning Write off resumes the stored lane. Each AMY track and drum kit has 512 points per pattern shared by its parameters.

The eight-second [Filter Sweep WAV](audio/filter-sweep.wav) is an excerpt of the shipped song. The [comparison WAV](audio/synth-parameter-comparisons.wav) has paired ROM and edited chord renders for each control family. [Segment labels](audio/README.md)

## Audition, vary, arrange, and capture

1. From Edit press **Alt+L, D**. Files loads the four-pattern example in Song mode. Press **Ctrl+T, Space** to hear Intro, Main twice, Variation, and Ending. Listen for the staggered drums and AMY level changes in Variation. Both AMY tracks are active. The arrangement finishes on its own.
2. Press **Ctrl+B**. The example opens with Main selected for editing. Press **J**, type `CUSTOM`, and press **Enter** to duplicate it. Press **Ctrl+E, 6, Backspace, D, Ctrl+G** to move the first kick one step later. Press **1, Z** to add a bass note to that step. The source Main stays as it was.
3. Press **Ctrl+T, D, H**. The Song cursor moves from Intro to Main, then inserts CUSTOM after Main. **7/8** changes its repeats. **K/L** moves the highlighted entry up or down. **G** replaces its pattern reference with the current edit pattern. **Backspace** removes the highlighted entry. **Ctrl+L** toggles looping. Leave the card showing **Play once** for an automatic capture stop.
4. Press **Ctrl+S**, type `MYSONG`, then press **Enter**. Press **Ctrl+Q**. Relaunch from APPLaunch and press **Ctrl+O, 3**, type `MYSONG`, and press **Enter**.
5. With Song stopped, press **Ctrl+R** once. The recorder opens before the first attack and starts at the first entry. At the end of the arrangement it captures about one second of release and effect tails, then closes the WAV. The app displays the filename. A looping song keeps recording until **Ctrl+R** or **Space** stops capture. During playback **Ctrl+R** can also capture from the current position.

The packaged example is `/usr/share/zeroacid/projects/arrangement-demo.zpoly`. Files **4** still loads the original two-bar groove. Its open hats have a short decay at step 8 and a long decay at step 16. The original timing example is installed alongside it.

## Pattern Bank and transport

- **A/D** select the pattern to edit. **N** creates a one-bar pattern, **J** duplicates it, **F** renames it, and **K/L** move it through the bank. Stable IDs keep Song entries pointed at the same music after a rename or move.
- **7/8** halve or double the length across 1, 2, 4, and 8 bars. When shortening would change music, the card counts removed notes, removed automation points, and shortened note ends. Press the same key again to apply. Notes starting before the new endpoint are clipped there. **Backspace** displays how many arrangement entries will be removed with the pattern. Press it again to delete.
- **Ctrl+P** changes transport mode while stopped. In Pattern mode, **G** on Bank sets the playback pattern. During playback this queues the selection for the current pattern’s end. Press **G** on a different pattern to replace the queue, or **X** to cancel it. The Edit header names the pattern under the cursor. The footer shows **P** for playback and **Q** for the queue. The step underline appears when the viewed pattern is sounding.
- In Song mode, **A/D** move the arrangement cursor. **H** inserts the edited pattern after the cursor, or creates the first entry. **Enter** starts at the highlighted entry, while **Space** starts at the top. A star marks the sounding entry. The footer shows its position and the card displays the current repeat. Song structure can be changed while stopped.
- At each pattern boundary, ZeroAcid releases outgoing sequenced notes before it triggers incoming notes. Independently held MIDI and keyboard notes remain held. A note’s duration may extend past the pattern on paper, but its sequenced sound ends at the boundary. Automation begins at the project’s base values plus any points at step 1, including on repeats and when starting at a selected song entry. Tempo and swing continue on the shared musical clock.

## Program and edit

- **AMY.** From Edit use **A/D** to move the step and **S/Shift+S** to move between bars. **Z X C V B N M Q W E R T Y U I O P** enter chromatic notes, with **3/4** changing octave. Multiple pitches on the step form a chord. **G** selects the tone. **F** selects pitch, velocity, or duration, adjusted with **7/8**. **Backspace** deletes the tone. **K/L** transposes the bar by semitone, or by octave with Shift.
- **Drums.** Select C with **6**. **G/Shift+G** moves between named lanes and **Ctrl+G** places a hit in the selected lane. The chromatic keys also place hits directly in the displayed kit's lane order, beginning with **Z** for Kick, **X** for Snare, **C** for Closed Hat, and **V** for Open Hat. **7/8** adjusts hit velocity, **Backspace** deletes the selected hit, and **Alt+G** toggles lane mute. Several lanes can play on the same step. The outlined cell is the cursor and the underline is the playhead.
- **Copy and paste.** **H/J** copies and adds a bar's notes or hits. The clipboard accepts paste within its track kind. Neither lane mutes nor automation points travel with the clipboard. Paste reports when the destination has insufficient note space.
- **Kit controls.** On Instrument, **F** cycles the kit-wide processing and then the individual native voices in grid order. **G/Shift+G** selects the next or previous control within that scope. **7/8** edits its base value and **Backspace** restores its exact DSP factory value. The card identifies the voice, position in its parameter list, choices or pot units, and automation support. Tempo on the Time card also supplies each kit's delay clock.
- **Automation.** Auto shares the selected instrument scope and parameter with Instrument. **A/D, S** move the cursor, **H** inserts a point initialized from the base position, **7/8** edits it, and **Backspace** removes it. Synth and drum controls use the same step grid. The point at the current step overrides the base until the next point or the loop boundary. Each loop starts from base values plus any points on step 1. Stop restores base values, and live editing or deleting a point recalculates the active value on the next render quantum.
- **Swing.** In Time, **F** selects tempo, song swing, or track swing. **7/8** adjusts the field. **G** restores inheritance. The card shows the effective swing. Drum hits and their automation use the same mapping and a point takes effect before hits at its onset.

**Alt+F/Alt+V** rotate the selected track by one sixteenth in either direction. Note starts and automation points wrap within the pattern. Auto edits the selected descriptor parameter.

The project keeps a separate set of drum base values for each engine. Each pattern keeps a separate automation list for each kit. Engine changes park the old bank and discard its sounding voices and effect tails. A drum take must finish or be cancelled before switching. Hits and lane mutes keep their MIDI identities across engines. Lanes missing from a kit stay in the project and resume playing when a kit with the lane is selected.

| MIDI note | Lane | Kits |
| --- | --- | --- |
| 36, 38 | Kick, Snare | All |
| 42, 46 | Closed Hat, Open Hat | All |
| 45, 50 | Low Tom, High Tom | All |
| 47, 37 | Mid Tom, Rim | 8W8, 9W9 |
| 39 | Clap | All |
| 49 | Cymbal (6W6/8W8) or Crash (9W9) | All |
| 51 | Ride | 9W9 |
| 64, 63, 62 | Low, Mid, High Conga | 8W8 |
| 75, 70, 56 | Claves, Maracas, Cowbell | 8W8 |

These lanes use stable GM-style notes. 8W8 adds a separate Mid Conga on note 63. 6W6's low tom and cymbal retain their voices when switching. They never turn into a mid tom or rim. The kit's native MIDI-map selector is handled by ZeroAcid's routing.

## Record MIDI, save, reopen, and record audio

Connect the controller's DIN **MIDI OUT** to the USB adapter's **MIDI IN**. The MIDI card shows the open port. The default channels are **1** for A, **2** for B, and **10** for C. **7/8** changes the selected track's channel and **M** toggles input. MIDI works on every card and honors velocity. AMY honors sustain and releases a disconnected source's notes without releasing notes owned by another source. Drum note-on triggers a one-shot. Note-off and sustain leave the kit's native decay and choke behavior in control.

1. Select a track and press **5** to arm replacement. While playing, wait for **REC** at the next pattern boundary. The take holds the selected edit pattern for its full length, then returns to the selected playback pattern or resumes the interrupted Song entry. When stopped, an addressed note or **Space** starts the take. **Enter** toggles Edit and Live for keyboard monitoring.
2. Play the phrase. At the pattern’s end or on **Space**, the take replaces that track’s notes. **5** cancels and **9** cancels and releases all sound. An empty or over-capacity take retains the preceding notes. Drum recording keeps performed onset and velocity.
3. **Ctrl+S** saves. For an untitled project, type a name and press **Enter**. In Files, **2** is Save As and **3** opens another project. Names created on the device use uppercase letters, digits, hyphens, or underscores.
4. Quit with **Ctrl+Q**. After relaunch, press **Ctrl+O, 3**, type the saved name, then press **Enter, Ctrl+E, Space**.
5. During playback use **Ctrl+R** to start or finish master WAV capture. It writes the same mono 44.1 kHz S16 sample stream sent to the audio output.

The default directories are `~/.local/share/zeroacid/polyphonic/` and `~/.local/share/zeroacid/recordings/`. The app honors `XDG_DATA_HOME`. Projects with synth edits, extended automation, CC assignments or bank selections write `ZEROACID POLYPHONIC 4`. Rev16 v3 projects and rev15 v2 projects still open. Startup opens a fresh project. Invalid and unsupported files display an error and preserve the open project. Saves sync a temporary file and publish it atomically. Legacy scenes keep their existing format.

## Instrument and host contract

Each of the 16 pattern slots supports up to 768 notes per AMY track, 2,304 drum hits, 512 automation points per drum kit, and 512 automation points on each AMY track. An arrangement supports 64 entries with up to 32 repeats per entry. The scheduler uses musical ticks and dispatches at a 256-frame boundary. The session adapts quanta to audio host buffer sizes. AMY shares one runtime with independent four-voice pools. All three Schwung engines and 9W9 sample files are prepared when the Groovebox opens. Patch and instrument preparation run outside the render loop. Only the selected kit renders. Kit parameters use native controls and preserve the native factory values when no override is set.

The host combines the AMY downmix at 0.68 gain and drums at 0.24 times the drum track level before S16 conversion. Synth level is also available as the shared Level parameter. Drum track mute suppresses live and sequenced sound. AMY mute suppresses the sequence while allowing live monitoring. Attribution and licenses for the Schwung ports and the 9W9 samples are installed with the package.

## Verification commands

```sh
experiments/amy-live/build.sh
bash tests/check-external-core.sh
cmake --build build/linux-x86-64 --config Debug
bash tests/check-polyphonic-engine.sh
env -u DISPLAY python3 tests/check-polyphonic.py build/linux-x86-64/Debug/zeroacid
env -u DISPLAY python3 tests/check-polyphonic.py build/linux-x86-64/Debug/zeroacid --song
env -u DISPLAY python3 tests/check-polyphonic.py build/linux-x86-64/Debug/zeroacid --dense-song
cmake --workflow --preset cp0-cross-package
```

The desktop app check uses SDL keyboard events, SDL disk audio, and the MIDI service through a PTY. The same script drives the installed ZeroAcid with `--zero` as root through uinput, while the application runs as `rev`. Run it with APPLaunch stopped and restore the launcher afterward.

## Installed rev14 verification

The ARM64 package installed as `0.2.1-rev14`. The installed
`/usr/bin/zeroacid` SHA-256 was
`f8d564c0888a5067ddaedd312a834b35fb5186ba82697747a662a9f5684f7485`.
The installed APPLaunch entry invokes this executable. The test drove its
normal evdev route using uinput, recorded through the raw MIDI service using
a PTY, then quit and relaunched with the physical CH345:0 adapter open.
APPLaunch was active afterward.

| Zero workflow | Mean / max producer block | Max device callback | CPU / wall | Peak RSS |
| --- | ---: | ---: | ---: | ---: |
| Program, MIDI record, play, edit, WAV capture and save | 0.258 / 0.965 ms | 0.036 ms | 2.457 s / 14.254 s | 14,492 KiB |
| Reopen and play with CH345 input open | 0.160 / 0.699 ms | 0.013 ms | 0.942 s / 6.903 s | 14,532 KiB |

The Zero reported zero audio queue missing frames, zero MIDI input queue
overflows, and zero Pulse stream underflow notifications in both runs.
Driver-level ALSA underrun counts were unavailable. The physical WAV contained
254,464 frames at 44.1 kHz with a peak of 6,900. The desktop test matched WAV
samples to the SDL playback capture and re-saved identical project bytes
after reloading. The shared engine tests also compare the emitted events
and verify a failed save preserves the previous project.

AMY Lab 0.3.0 rendered inside its callback. Its combined test averaged about
16% of one core, used up to 5,016 KiB RSS, and reached a 4.51 ms callback maximum.
Rev14 averaged about 17% of one core in the combined run and also kept LVGL,
assets, and the suspended Groovebox model resident. AMY now renders on the
producer thread, so the callback maximum measures queue delivery and capture.
The producer maximum was under 1 ms against AMY's 5.80 ms block interval.

The rev13 rollback package on the Zero is
`~/.local/state/zeroacid/rollback/zeroacid_0.2.1-rev13_installed_arm64.deb`.
Its binary checksum matches the executable that was running before the
upgrade. Its archive SHA-256 is
`1de7f96f41091a22d5cc31d59716142c4953a5b8998ca12157284fff2ad7268f`.
Physical DIN keys, pedal gestures, and speaker listening remain available
for the owner's audition.
