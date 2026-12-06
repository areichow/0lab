# ZeroAcid external I/O

Press **Ctrl+U** to open Setup. Up and Down select a row. Left and Right
change a value or cycle known endpoints. Enter toggles a switch or opens an
endpoint name for text entry. **Ctrl+S** applies and saves. Esc cancels an
edit or returns to the instrument. USB Audio Out replaces the app's local
monitor. Disable it to restore local playback. The engine and WAV recorder
stay at 44,100 Hz signed 16-bit mono.

## Configuration and keys

The factory file is `/etc/zeroacid.conf`. On first launch the app copies the
launcher's `$XDG_CONFIG_HOME/zeroacid/zeroacid.conf` (normally under
`~/.config`) or the factory file to `~/.zeroacid.conf`. Existing home files
are loaded as overrides to current factory defaults. Setup saves by atomic
replacement and keeps comments and unrelated sections. Invalid recognized
settings are named in the startup log, and other settings continue to load.

Edit `[hotkeys]` in your home file and relaunch. For example,
`bass.rotate_right=Alt+Y` changes the bass-grid action while leaving drums
on Alt+F. The factory file lists the remappable names by context. The same
resolver handles SDL keys, the clickable Zero keypad and device keys.
Explicitly mapped keys take precedence and otherwise retain the original
action's repeat rules. Entries with conflicts among mapped actions retain
their defaults and are reported at startup. Scene-name typing keeps its own
context. The app still has fixed compatibility aliases and some fixed
page controls. The new map is incremental.

## Groovebox MIDI

External tracks use a per-track output port and channel, configurable CCs, and optional program output. The MIDI card configures input thru and shared transport sync. [Groovebox routing and sync](polyphonic.md#route-an-external-track)

## Legacy MIDI implementation chart

| Feature | Receive | Send |
|---|---|---|
| Channel | 303A 1, 303B 2, drums 10 by default | Same defaults, independently configurable |
| Notes | Note On, Note Off, velocity-zero Note On | Sequenced notes and drum hits, Note Off |
| Velocity | 1–99 normal, 100–127 accent | 85 normal, 115 accent |
| Controls | CCs below on the receiving 303 channel | Changes from local UI and encoder on the configured voice channel |
| Panic | CC 120 immediately releases the held synth, CC 123 releases its gate. Either clears received drum hits on routed drum channels. | Releases tracked notes on stop, mute, routing changes and normal exit. Attempts panic on an output error while the endpoint can still accept data. |
| Clock, Thru, SysEx, program change, pitch bend | — | — |

A synth uses the newest held key. Releasing an older key leaves the current
key playing. Releasing the newest key falls back to the next newest held
key. An externally held key owns that voice until released. The sequence
rejoins at the next step. Pattern data and the stopped transport stay put.
Incoming notes and CCs do not echo. During playback an active automation
lane can reapply its value after a manual or MIDI adjustment.

| CC | 303 parameter | Value |
|---:|---|---|
| 74 | Cutoff | Full parameter range, linear |
| 71 | Resonance | Full parameter range, linear |
| 79 | Envelope amount | Full parameter range, linear |
| 75 | Envelope decay | Full parameter range, linear |
| 70 | Oscillator | 0–12 saw, 13–38 sqr, 39–63 supr, 64–88 juno, 89–114 analog, 115–127 pwm |
| 72 | Filter | 0–21 LP, 22–63 BP, 64–105 HP, 106–127 AJR LP |
| 7 | Voice level | Full parameter range, linear |
| 91 | Voice delay | 0–63 off, 64–127 on |
| 92 | Voice drive | 0–63 off, 64–127 on |

The selector decoder rounds `value × (option count − 1) / 127` to the nearest
option. For exact oscillator recall send 0, 25, 51, 76, 102, or 127. For
filters send 0, 42, 85, or 127.

| Drum lane | Default note |
|---|---:|
| Kick | 36 |
| Snare | 38 |
| Closed hat | 42 |
| Open hat | 46 |
| Mid tom | 47 |
| High tom | 50 |
| Rim | 37 |
| Clap | 39 |

For CR-78, these numbers follow the [CR-78 lane order](drum-models.md) even when the displayed names change.
Each lane can override both channels and note numbers. The lane's
`Kit default` channel inherits the shared drum channel in that direction.
Endpoint IDs use the ALSA card ID plus raw MIDI device index. Use an explicit
endpoint when more than one is available. Identical USB devices can share
card naming and still need manual selection. Setup's MIDI list covers
kernel raw MIDI endpoints.

Outgoing notes use the step events actually rendered, including song
changes, rests and mutes. They become due when the audio callback consumes
their engine frames. MIDI wire, worker and downstream sound-card buffering
still affect measured alignment. Normal gates end at the next step. For a
slide to a different note, ZeroAcid sends the new Note On before the old Note
Off so an external mono synth can use legato glide. Repeated slid notes stay
held. Drum Note Off is sent by the following step. Test the convention with
your destination synth.

## Cardputer Zero connection checks

The bundled BSP filesystem identifies Debian 13 (trixie), version 13.4.
The live image and kernel on your device are recorded by the read-only
probe. Run it once in each USB role. It inventories the UDC, gadget
functions, ADB/gadget services, ALSA and Grove device nodes without
changing USB roles, power, or system audio. Elevated read permissions may
be needed to see the existing configfs entries.

```sh
sh tests/probe-zero-io.sh
```

### A. Computer recording the Zero over USB-C2 · awaiting hardware

```text
DAW MIDI out ───► USB-C2 ───► ZeroAcid instruments
DAW MIDI in  ◄─── same cable ◄─── ZeroAcid sequencer
DAW audio in ◄─── same cable ◄─── ZeroAcid master via a gadget playback PCM
```

Set the device/slave switch position (up/left) and connect USB-C2, to the
right of USB-C1. Inspect the existing gadget setup and its ADB ownership.
This candidate consumes existing gadget ALSA endpoints. It does not
provision the USB composite gadget. The required image configuration is
a USB Audio source visible as a recording input on the computer plus
bidirectional USB MIDI 1.0, alongside ADB if the image's gadget manager
supports the composite. If the probe shows only ADB or no UDC, capture that
output before changing the image. No image changes are needed to restore
normal operation after trying this package.

When the composite is available, select its MIDI port for both directions
and its Zero-side playback PCM in USB Audio Out. Use the stable ALSA
sink offered by Setup or enter a PulseAudio sink name. For direct ALSA PCM
use a name such as `alsa:hw:CARD=<card-id>,DEV=0`. On the computer, select
the Zero's audio input and arm a DAW audio track and a MIDI input track.
With transport stopped, send a held note on channel 1 and sweep CC 74.
Release the note, start a pattern with Space, then capture the master
along with ZeroAcid's outgoing MIDI. Check the identified phrase and the
sweep, MIDI timing relative to audio, and ADB availability if supported.

### B. Zero hosting peripherals · awaiting hardware

```text
MIDI controller/synth ⇄ USB hub ⇄ Zero USB-A or USB-C1 in host mode
Audio interface       ◄ USB hub ◄ ZeroAcid selected playback sink
```

Set host mode (down/right). Check that the interface and controller
enumerate separately with the probe. Enable MIDI In or Out as appropriate.
In Setup, select the MIDI card and USB audio destination, then apply.
Play a held note with transport stopped and try the running pattern.
Unplug the audio interface and check that local output resumes. Replug
and reapply Setup if the backend has not reopened the selected sink.
Measure the audio/MIDI offset and any missing frames on the actual Zero.

### C. Grove Unit 8Encoder · awaiting hardware

```text
Unit 8Encoder ─── Grove ───► Zero I2C1 with external port power enabled
```

Select **I2C1** in the Zero external-port settings and enable the
documented external 5 V supply. Confirm the adapter node on the image.
Attach the Unit 8Encoder, enable it in Setup, and confirm its status
before turning controls. The worker checks firmware and address registers
for the unit at 0x41 before LED writes. Encoders 1–4 control 303A cutoff,
resonance, envelope amount and decay. Encoders 5–8 mirror those controls
for 303B. Verify that MIDI CC 74 and the keyboard update the corresponding
LED, and that unplugging and reattaching the unit leaves playback running.

Official references [Cardputer Zero usage](https://docs.m5stack.com/en/compute/cardputerzero/usage)
and [ADB](https://docs.m5stack.com/en/compute/cardputerzero/adb).

## Host checks

```sh
bash tests/check-external-core.sh
python3 tests/check-external-midi.py build/linux-x86-64/Debug/zeroacid
```

The second check needs X11 and xdotool. It uses pseudoterminals to exercise
the actual MIDI worker and SDL disk audio, plus the clickable Zero keypad.
These checks do not establish USB enumeration, kernel MIDI permissions,
USB transport latency, or physical Grove behavior.
