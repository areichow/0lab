# Drum Models and Calibration

The 44.1 kHz drum family includes three synthesis engines (6W6, 8W8 and 9W9), the legacy modeled kits and the new Sample Drums engine. It loads stereo WAVs and includes the two factory kits below. Legacy calibration references remain outside the package.

Kit selection lives on **`ENG [E]`** (top Scope Strip `KIT` + 2×4 parameter cards across Kit Master, returns, and individual native voices — `75` parameters for `6W6`, `72` for `8W8`, `101` for `9W9`). Drum track pattern editing lives on **`SEQ [Q]`** (`DRUM SEQ` 16-lane matrix), and per-lane MIDI input/output note remapping lives on **`ROUTE / FX [R]` Pg 3**. Switching kits preserves pattern hits, accents (`vel >= 100`), lane mutes, and per-track 4-slot insert FX while parking kit-specific parameter banks safely for later return.

## Sample Drums

Each installed factory folder holds a plaintext `kit.patch` and unchanged WAVs in `samples/`. Both kits start on pad 1 with kick, snare, closed hat and open hat on pads 1–4. On CR-78, pads 5–8 are low tom, high toms 1 and 2 and güiro 1. Pads 9–16 are snare 2, cymbal, tambourine, kick 2, güiro 2 and three retuned hits. DR-110 adds a clap on pad 9 and a cymbal on pad 10. Its remaining pads use tuned variations, including a low closed hat on pad 8.

The factory selector offers **CR-78**, **DR-110** and **Empty kit**. The owner supplied the recordings under the matching model names. CR-78 uses both kicks, snares, hats and güiros, two high toms, a low tom, cymbal and tambourine. DR-110 uses kick, snare, closed and open hats, clap and cymbal. Variations share source WAVs and keep separate settings. Factory recall selects all 16 pads at once. Press 4 SAVE in Ctrl+P to keep an edited copy in User.

Add Sample Drums in TRACKS or select **ENG → 4 KIT → Drums → Sample Drums**. Tab then Enter lists KIT and each pad’s SAMPLE, ENV, TONE, TIME and LFO pages with their controls. Enter jumps to the selected page. Each lane has its own WAV and note. From left to right, the two rows use `36 38 42 46 45 47 50 37` and `39 49 51 64 63 62 75 70`. The existing seventeenth lane remains in the shared catalog. Remapping MIDI keeps the lane’s sound and automation attached to its original pitch.

On **LFO**, the left and right columns control two independent oscillators for the selected pad. Both destinations default to Off. Set Dest to Pitch, Level, Pan, Cutoff or Resonance. Cutoff and resonance need a filter enabled on TONE. Wave selects sine, triangle, rising or falling saw, square, or sample and hold (S&H). With S&H one random value lasts a cycle. Each hit restarts both phases. Freq sets 0.1–20.0 Hz in 0.1 Hz steps (K/N for 1 Hz). Depth sets the modulation amount from 0 to 100%. Try a pitch sine at 4 Hz and a pan triangle at 2 Hz.

At full depth pitch varies by an octave in either direction, level spans silence to twice the pad level, pan and resonance move by 50 points and cutoff moves by four octaves. Two LFOs on the same destination add within the target range. Pitch changes sample speed, including after STRETCH preparation. The LFOs leave the WAV, envelopes and stored destination values intact. The eight controls support automation, CC Learn and macros. They travel with linked and embedded kits, projects and shared ZIPs.

Start is inclusive and End exclusive. In ONE-SHOT the amp and filter each use their own timed Hold and release. In GATED, key-up starts both releases from their current levels. Each stereo pad runs through its own filter, amplitude envelope, drive and bit reduction before level, pan and the shared rack. At neutral settings the filter and effects are bypassed.

With duration fraction `d` and tune ratio `p`, REPITCH plays at `p/d`. STRETCH prepares the selected range at duration `d` before applying `p`. Sounding hits retain their original buffers. Preparation failures leave the last committed pad playable. Current software guards admit WAVs up to 64 MiB and 256 MiB of prepared stereo buffers shared across active voices, pending edits and retained versions. Physical memory and timing measurements are pending.

Select a Sample Drums User preset in Ctrl+P and press 8 EXPORT. Share the single ZIP file under `exports/NAME.0lab` in the app data directory. The archive contains one folder with its matching patch and sibling WAVs. References are relative, repeated sources share one copy and distinct files with matching basenames receive unique names. FILES → 8 ALL → Enter validates the archive and installs the kit under Sample Drums → User without replacing an existing folder or editing the project.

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
