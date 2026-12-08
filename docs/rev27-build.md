# Rev27 device verification

ZeroAcid **0.2.1-rev27** is installed on the ARM64 Zero. The package and installed executable matched the following checksums. The package passed the app-builder validator and the installed files passed `dpkg -V zeroacid`.

| File | SHA-256 |
| --- | --- |
| `dist/zeroacid_0.2.1_rev27_arm64.deb` | `c105fdc0fad6aa28022b7e8eff0a5a1011a9931b4efdb61f44121ddc6bf8ead4` |
| `/usr/bin/zeroacid` | `42a45cd2361fe82abcfb62da13eceaf5c8fe9df0d14756c0d8a88bf38aced553` |

The Zero retains the package in `/home/rev/zeroacid-releases/`. The package includes the APPLaunch entry, runtime assets, and the existing LV2 and audio dependencies.

## Editing and timing evidence

The desktop and Zero ran the production keyboard route with raw MIDI injected through a PTY. The Zero used a uinput keyboard recognized by the ordinary evdev path. The workflow recorded a chord with overlapping attacks on pitch 60, saved raw CC and mapped automation, and checked the serialized note edges. The loose take changed from 120 to 121 BPM and 60% to 61% swing. The test remapped Undo to Ctrl+Shift+Z and Double to Ctrl+Shift+O, then exercised cancellation, confirmation, undo and redo across saves, partial Clear, and independent pattern duplication. It restored a deleted LV2 track and its song assignment, then pasted a new independent track from the clipboard after deleting the source track.

At 120 BPM, the Zero's first straight-take note attack was at tick 24,520 and its release was at tick 51,270. The two pitches in the initial chord shared the first tick. Every tested attack and release agreed within one stored tick with an integer multiple of the 256-frame producer block. At 44.1 kHz this gives **5.805 ms** capture resolution. The raw device byte interface supplies no per-message timestamp. [Capture clock and swing behavior](track-workspace.md#capture-and-pattern-actions)

Samplv1 saved an embedded 44,144-byte WAV asset. Reopening after removing the original sample produced a byte-identical resave and 112,128 stereo frames at 44.1 kHz with a peak of 2,268 and no clipped samples. The full edit session reported 74,752 missing engine frames in aggregate, including stopped plugin setup and history operations. The reopen session reported 512 missing frames. Both sessions reported zero PulseAudio underflows and zero MIDI or LV2 queue overflows. The isolated live-edit audition verified Quantize and partial Clear while the transport ran, then saved and quit cleanly. It captured 182,272 stereo frames with no clipping. Its playback session reported 512 missing engine frames and zero PulseAudio underflows or MIDI or LV2 queue overflows.

The desktop timeline and engine regressions covered swing round-trip, swing-aware triplet targets, strength and idempotence, odd-length Halve and maximum-length Double rejection, stable references, clipboard independence, and save-state history tokens. The desktop independent-track, v5 compatibility and samplv1 workflows also passed. The Zero run artifacts are under `/tmp/zeroacid-expressive-y40h361o` and `/tmp/za-rev27-live-edit-u_h9kefn`.

## Physical-key audition

1. On a blank project's synth track, press **5**, then **Space**. Play a loose chord and release its notes at different times. After the cycle completes, stop and save with **Ctrl+S**.
2. Press **Ctrl+B**, **Q**, then **Enter**. Audition with **Space**. Stop, press **Ctrl+Z**, and audition the loose timing again.
3. Stop. On Patterns press **Ctrl+C**, **Ctrl+V**, then **C**. Press **F** to select the endpoints, **G** to choose the adjustment unit, and **7/8** to shorten the range. Check the counts and press **Enter**. Press **O** to double.
4. Press **Ctrl+S**, then **Ctrl+O, 3**, type the saved name and press **Enter**. Audition with **Space** and quit with **Ctrl+Q**.

For an LV2 audition, add the instrument with **Ctrl+I, P** before recording. With samplv1, use **U** to load a sample. Reproduce the automated device test on the Zero with APPLaunch paused and no other test running.

```sh
python3 tests/check-expressive-workflow.py /usr/bin/zeroacid --zero
```
