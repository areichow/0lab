# Zero keyboard groundwork

This directory contains a tested raw evdev key mapper, **not a playable Zero executable**. The shipping keyboard listener dispatches key-down events but does not deliver key-up events, so this mapper preserves the raw press/release route needed by the AMY phrase engine. On the inspected Zero, `/proc/bus/input/devices` identified `tca8418c` as `/dev/input/event3`; that event number can change. The proposed alphabetic mapping follows the Linux key codes used by the shipping app; physical key events and rollover have not yet been verified.

The proposed pitched order is `Z X C V B N M Q W E R T Y U I O P`, starting at C of the selected octave. `Z`, `B`, `Q` should request a C major chord. An owner must physically hold those three keys and verify all three press and release events on the actual keyboard before treating that voicing as qualified. Proposed number keys 1/2 select part, 3/4 change octave, 5 arms record, 6 toggles transport, 7 clears, 8 stops the part, 9 panics, and 0 panics and quits. These bindings are provisional until the actual event stream is checked.

The mapper preserves a key's original part and pitch across changes, suppresses repeats, and panics on `SYN_DROPPED`. Verify its host regression from the repository root:

```sh
cc -std=c11 -Wall -Wextra -Werror -Iexperiments/amy-live experiments/amy-zero-live/keys.c experiments/amy-live/input.c experiments/amy-zero-live/test_keys.c -o /tmp/amy-zero-keys-test
/tmp/amy-zero-keys-test
```

Device inspection was read-only. It found APPLaunch active and `/dev/shm` on tmpfs; no prototype or timed test was run. Display, audio backend, device lifecycle, build, full input-route verification and audition remain to be implemented.
