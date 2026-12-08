# Drum Models and Calibration

ZeroAcid synthesizes drum kits at 44,100 Hz across eight selectable engines: **6W6, 8W8, 9W9, 808, 909, 606, 808 Early, CR-78**. Private reference recordings are absent from the repository and package; `9W9` uses Aaron Reichow's CC0 hi-hat, ride, and crash recordings (`third_party/schwung-9w9/samples/`).

Kit selection lives on **`ENG [E]`** (top Scope Strip `KIT` + 2×4 parameter cards across Kit Master, returns, and individual native voices — `75` parameters for `6W6`, `72` for `8W8`, `101` for `9W9`). Drum track pattern editing lives on **`SEQ [Q]`** (`DRUM SEQ` 16-lane matrix), and per-lane MIDI input/output note remapping lives on **`ROUTE / FX [R]` Pg 3**. Switching kits preserves pattern hits, accents (`vel >= 100`), lane mutes, and per-track 4-slot insert FX while parking kit-specific parameter banks safely for later return.

## CR-78 Legacy 8-Lane Order

| CR-78 Lane | Grid Label | Factory MIDI Note | Notes |
| ---: | --- | ---: | --- |
| 1 | `KICK` | 36 | Kick |
| 2 | `SNARE` | 38 | Snare |
| 3 | `CH` | 42 | Closed Hat |
| 4 | `CYM` | 46 | Cymbal |
| 5 | `LB` | 47 | Low Bongo |
| 6 | `HB` | 50 | High Bongo |
| 7 | `GUI` | 37 | Güiro (accent extends scrape) |
| 8 | `TAM` | 39 | Tambourine |

Note that `606`'s historical clap lane stays silent and its Rim lane plays cymbal; `808 Early` preserves all seven revision-10 `808` voices with the earlier clap.

## DSP Calibration & Integration Summary

| Kit | Design / Measurement Notes |
| --- | --- |
| `606` & `808` | Restored MiniAcid DSP carried to 44,100 Hz (bypassing later drum-bus soft knee to preserve original gain staging). |
| `909` | Lower descending snare body + longer noise envelope (~60/90/100 ms snap window calibration); ~118 Hz attack / 56 Hz kick body; swept toms; soft drum-bus knee. |
| `CR-78` | Damped pitched modes + shaped noise; multi-impulse güiro scrape (`~170 ms` short, extended accent) and 3-impact inharmonic tambourine. |
| `6W6` | Modified port of `schwung-6W6` (A Thousand Details; unendorsed). 75 exposed controls; ~398 KiB preallocated state. |
| `8W8` | Modified port of `schwung-8W8` (A Thousand Details; unendorsed). 72 exposed controls; ~385 KiB preallocated state; extra congas/claves/maracas/cowbell reachable on 16-pad grid / MIDI map. |
| `9W9` | Modified port of `schwung-9W9` (A Thousand Details; unendorsed). 101 exposed controls; ~384 KiB core + ~458 KiB decoded CC0 metal samples. |

Kit switches use preallocated placement storage and a short decaying handoff; muted lanes still advance phase to avoid stale tail restarts.

## DSP Verification & Parity Commands

```sh
bash tests/check-schwung-6w6-engine.sh
bash tests/check-schwung-8w8-engine.sh
bash tests/check-schwung-9w9-engine.sh
bash tests/check-drum-frame-boundary.sh
bash tests/check-drum-recording-stress.sh
bash tests/render-w-reel.sh /tmp/zeroacid-reel
```

When pinned upstream checkouts are present in `.local/`, dry sample-level parity checks (`compare-schwung-6w6.sh`, `compare-schwung-8w8.sh`, `compare-schwung-9w9.sh`, `compare-miniacid-voices.sh`, `compare-restored-drums.sh`) can also be run.
