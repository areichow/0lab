# ZeroAcid Polyphonic

Launch **ZeroAcid** from APPLaunch and press **Ctrl+J** to open Polyphonic. Press it again to return to Groovebox. Polyphonic asks before abandoning an edited project or unfinished take. **1**, **2**, and **6** select AMY Bass A, AMY Chords B, and Drums C. **Alt+M/L** moves through Edit, Live, Mix, Time, MIDI, Kit, Auto, and Files. **Esc** opens contextual help and **7/8** pages through it. Help shows the effective bindings from `~/.zeroacid.conf`.

## Audition the example on the Zero

1. From Edit press **Alt+L, 4, Ctrl+E, 6, Space**. The example plays bass and chords over 6W6. The song swing is 55%, with track overrides of 60%, 50%, and 65%.
2. Listen to the open hats on steps 8 and 16 of each bar. Decay is short on step 8 and long on step 16. From Edit press **Alt+L** twice for Auto, then **F** four times to select Open Hat and **G** once to select Decay. Press **D** seven times from step 1 to view the short point. Press **D** eight more times to view the long point. **8/7** changes a point's value, **Backspace** removes it, and **H** adds a point at the cursor.
3. From Auto press **Alt+L** for Kit. With Open Hat / Decay selected, press **G** three times to reach Level, then **7** several times to lower that voice. The Kit card edits the base value. Press **Backspace** to restore the factory value.
4. While playing, press **Ctrl+E**, then **Alt+M** twice for Mix. With Engine selected, press **8** for 8W8, **8** for 9W9, and **8** for 6W6. The AMY tracks keep playing. Returning to 6W6 restores its automation. **F** selects track level, **7/8** adjusts it, and **G** toggles track mute.
5. Press **Ctrl+R** to start master WAV capture, then **Ctrl+R** again to finish. Use **Space** to stop.

The editable example is installed at `/usr/share/zeroacid/projects/groove-demo.zpoly`. Files **4** loads the same groove from the application. The original two-part timing fixture is also installed as `timing-demo.zpoly`.

## Program and edit

- **AMY.** From Edit use **A/D** to move the step and **S** to switch bars. **Z X C V B N M Q W E R T Y U I O P** enter chromatic notes, with **3/4** changing octave. Multiple pitches on the step form a chord. **G** selects the tone. **F** selects pitch, velocity, or duration, adjusted with **7/8**. **Backspace** deletes the tone. **K/L** transposes the bar by semitone, or by octave with Shift.
- **Drums.** Select C with **6**. **G/Shift+G** moves between named lanes and **Ctrl+G** places a hit in the selected lane. The chromatic keys also place hits directly in the displayed kit's lane order, beginning with **Z** for Kick, **X** for Snare, **C** for Closed Hat, and **V** for Open Hat. **7/8** adjusts hit velocity, **Backspace** deletes the selected hit, and **Alt+G** toggles lane mute. Several lanes can play on the same step. The outlined cell is the cursor and the underline is the playhead.
- **Copy and paste.** **H/J** copies and adds a bar's notes or hits. The clipboard accepts paste within its track kind. Neither lane mutes nor automation points travel with the clipboard. Paste reports when the destination has insufficient note space.
- **Kit controls.** On Kit, **F** cycles the kit-wide processing and then the individual native voices in grid order. **G/Shift+G** selects the next or previous control within that scope. **7/8** edits its base value and **Backspace** restores its exact DSP factory value. The card identifies the voice, position in its parameter list, choices or pot units, and automation support. Tempo on the Time card also supplies each kit's delay clock.
- **Automation.** Auto shares the selected kit scope and parameter with Kit. **A/D, S** move the cursor, **H** inserts a point initialized from the base position, **7/8** edits it, and **Backspace** removes it. All Kit controls shown at launch support step automation. The point at the current step overrides the base until the next point or the loop boundary. Each loop starts from base values plus any points on step 1. Stop restores base values, and live editing or deleting a point recalculates the active value on the next render quantum.
- **Swing.** In Time, **F** selects tempo, song swing, or track swing. **7/8** adjusts the field. **G** restores inheritance. The card shows the effective swing. Drum hits and their automation use the same mapping and a point takes effect before hits at its onset.

The drum track keeps a separate base and automation bank for each engine. Engine changes park the old bank and discard its sounding voices and effect tails. A drum take must finish or be cancelled before switching. Hits and lane mutes keep their MIDI identities across engines. Lanes missing from a kit stay in the project and resume playing when a kit with the lane is selected.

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

1. Select a track and press **5** to arm replacement. While playing, wait for **REC** at the next loop downbeat. When stopped, an addressed note or **Space** starts the take. **Enter** toggles Edit and Live for keyboard monitoring.
2. Play the phrase. After two bars or a stop with **Space**, the take replaces that track's notes. **5** cancels and **9** cancels and releases all sound. An empty or over-capacity take retains the preceding notes. Drum recording keeps performed onset and velocity.
3. **Ctrl+S** saves. For an untitled project, type a name and press **Enter**. In Files, **2** is Save As and **3** opens another project. Names created on the device use uppercase letters, digits, hyphens, or underscores.
4. Quit with **Ctrl+Q**. After relaunch, press **Ctrl+J, Alt+L, 3**, type the saved name, then press **Enter, Ctrl+E, Space**.
5. During playback use **Ctrl+R** to start or finish master WAV capture. It writes the same mono 44.1 kHz S16 sample stream sent to the audio output.

The default directories are `~/.local/share/zeroacid/polyphonic/` and `~/.local/share/zeroacid/recordings/`. The app honors `XDG_DATA_HOME`. Revision 15 saves `ZEROACID POLYPHONIC 2` files. The file carries explicit track IDs and kinds, engine IDs, parameter keys and voice identities. It stores base overrides separately from automation. The loader validates the complete file before applying it. Rev14 and earlier formats show “Incompatible project version” and leave the current project open. Saves use a synced temporary file and an atomic publish. Groovebox scenes retain their existing format.

## Instrument and host contract

The project has two bars, 128 note or hit slots per track, and 128 automation points per drum engine. The scheduler uses musical ticks and dispatches at a 256-frame boundary. The session adapts quanta to audio host buffer sizes. AMY shares one runtime with independent four-voice pools. All three Schwung engines and 9W9 sample files are prepared on Polyphonic entry. Rendering and switching allocate no resources. Only the selected kit renders. Kit parameters use native controls and preserve the native factory values when no override is set.

The host combines the AMY downmix at 0.68 gain and drums at 0.24 times the drum track level before S16 conversion. Mix level controls are independent of engine parameter identities. Drum track mute suppresses live and sequenced sound. AMY mute suppresses the sequence while allowing live monitoring. Attribution and licenses for the Schwung ports and the 9W9 samples are installed with the package.

## Verification commands

```sh
experiments/amy-live/build.sh
bash tests/check-external-core.sh
cmake --build build/linux-x86-64 --config Debug
bash tests/check-polyphonic-engine.sh
env -u DISPLAY python3 tests/check-polyphonic.py build/linux-x86-64/Debug/zeroacid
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
