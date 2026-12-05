# ZeroAcid Polyphonic

Launch **ZeroAcid** from APPLaunch and press **Ctrl+J** to open a new Polyphonic project. Press it again to return to Groovebox. Groovebox scene edits are retained in memory while Polyphonic is open. Save a scene before quitting if you want to keep its edits. Polyphonic asks before abandoning an edited project or unfinished take.

## Play the example

1. Press **Alt+L** from Edit to open Files, then **4** for the timing demo.
2. Press **Ctrl+E** for Edit and **Space** to play. Press **Space** again to stop.
3. Press **Alt+M** or **Alt+L** to move between Edit, Live, Mix, Timing, MIDI, and Files. **Esc** opens help for the current card. **7/8** changes help page.

The same two-bar timing demo is installed at `/usr/share/zeroacid/projects/timing-demo.zpoly`.

## Program and perform

These steps start from a fresh Polyphonic project.

- **Bass A.** Press **1, 3, Z**, **D** four times, then **Q**. **H, S, J, S** copies the bar to bar 2 and returns to bar 1.
- **Chords B.** Press **2**, **A** four times, and **4** twice. Press **Z, B, Q** on the same step. **G** selects a chord tone. **F** cycles pitch, velocity, and duration, adjusted by **7/8**. **Backspace** deletes that tone. **H/J** copies and adds a bar across tracks or bars. **K/L** transposes by semitone, or by octave with Shift.
- **Patches and mix.** From Edit, press **Alt+M** twice to reach Mix. Select A/B with **1/2**. **7/8** cycles patches. From B's Xylophone, two presses of **7** select DX7 Piano 1. **F** selects level and **G** mutes the selected track's sequence. Live monitoring continues at the track level.
- **Timing.** Press **Alt+M** from Mix. **F** selects tempo, song swing, or the selected track's override. **7/8** adjusts the field and **G** restores swing inheritance. The card shows both the setting and effective swing.

**Enter** toggles Edit and Live. The same chromatic keys enter notes in Edit and monitor the selected track in Live. The renderer processes edits at AMY's 256-frame boundary. Deleting a sounding note or shortening it past the playhead releases its sequence ownership. New or transposed notes with an onset behind the playhead wait for the next loop. The existing output queue adds delivery latency after scheduling.

## Record MIDI, save, reopen, and record audio

Connect the controller's DIN **MIDI OUT** to the USB adapter's **MIDI IN**. The MIDI card shows the open port. The project defaults to **channel 1 for A**, **channel 2 for B**. **7/8** changes the selected track's channel and **M** toggles input. MIDI works on every card and honors velocity and sustain.

1. Select A/B and press **5** to arm replacement. If the transport is running, wait for **REC** at the next loop downbeat. If stopped, the first addressed note starts the take, or press **Space** to start on the downbeat.
2. Play the phrase. The take commits after two bars or when you stop with **Space**. **5** cancels, and **9** cancels and releases all notes. An empty or over-capacity take retains the preceding notes.
3. Press **Ctrl+S**, type a name, and press **Enter**. Subsequent **Ctrl+S** saves under that name. In Files, **2** is Save As and **3** opens another project. Names created on the device use uppercase letters, digits, hyphens, or underscores.
4. Press **Ctrl+Q** to quit. After relaunch, **Ctrl+J, Alt+L, 3**, type the saved name, press **Enter, Ctrl+E, Space**.
5. While playing, press **Ctrl+R** to start master WAV capture. **Ctrl+R** again finishes it. The toast shows the result. The mono 44.1 kHz S16 WAV is stored in `~/.local/share/zeroacid/recordings/` by default and uses the same sample stream as playback.

Projects use the `ZEROACID POLYPHONIC 1` header and the `.zpoly` extension under `~/.local/share/zeroacid/polyphonic/` by default. The application honors `XDG_DATA_HOME`. Saves snapshot the committed musical state and publish a synced temporary file atomically. Invalid files leave the current project open. MiniAcid scenes keep their existing format.

Keyboard action overrides use the **[hotkeys]** section of `~/.zeroacid.conf`. The installed `/etc/zeroacid.conf` lists the defaults and the card help displays the effective bindings.

## Instrument and host contract

`src/model/polyphonic` contains the project, editor operations, musical scheduler, MIDI routing, and codec shared with AMY Lab. The two tracks and two bars are explicit model limits. Notes retain stable IDs, start/duration in musical ticks, and velocities 1–127. The realtime producer renders a 256-frame quantum. The session can carry a partial quantum across host buffer requests. AMY's stereo renderer is downmixed into the existing mono producer queue, and the device callback sends that same queue to output and master capture.

`src/instrument/instrument.h` exposes the engine descriptor, patch selection, track-level release, note-on/off, parameter access, and fixed-size render. AMY exports its ROM patch descriptors and level in percent. Its implementation owns four voices per track and checks the oscillator budget. A future sampler can prepare sample banks outside rendering, map patch IDs to prepared banks or kits, map note-on to a bounded track-local voice pool, implement track-local release and expose its supported parameter descriptors. A drum instrument can use the same pitched trigger and velocity calls with note IDs mapped to kit pieces. File identity and descriptor selection would need an engine selection when more than one instrument is shipped.

The existing device service opens the configured MIDI endpoint. Polyphonic selects the first adapter when no source is configured. With Polyphonic active, incoming bytes are owned by its recorder/monitor and legacy MIDI output and encoder polling are suspended. The playback sink selection set in Groovebox Setup also applies to Polyphonic.

Polyphonic omits the Groovebox 303 and drum editors, automation, song arrangement, scene import/export, MIDI output, and Grove encoder mapping. Use **Ctrl+J** to return to those features. Polyphonic keeps a two-bar loop, one replacement take at a time, and mono output through the shared audio host.

## Tests

```sh
experiments/amy-live/build.sh
bash tests/check-external-core.sh
cmake --build build/linux-x86-64 --config Debug
c++ -std=c++17 -Isrc/model tests/polyphonic-engine.cpp \
    build/linux-x86-64/Debug/libzeroacid_model.a \
    build/linux-x86-64/Debug/libzeroacid_amy.a -lm -pthread -o /tmp/zeroacid-polyphonic-engine
/tmp/zeroacid-polyphonic-engine
python3 tests/check-polyphonic.py build/linux-x86-64/Debug/zeroacid
cmake --workflow --preset cp0-cross-package
```

The desktop application check uses deterministic SDL events, SDL disk audio, and a MIDI PTY. The same script can drive the installed ZeroAcid with `--zero` as root via uinput, while the application itself runs as `rev`. Run it with APPLaunch stopped and restore APPLaunch after the run.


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
