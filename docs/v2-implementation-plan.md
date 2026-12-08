# ZeroAcid v2 Architecture & Phased Implementation Specification

Canonical UI & control design sources:
- [docs/zeroacid-navigation-map.html](zeroacid-navigation-map.html) — Canonical Key-Layer Explorer, 6 Rules, Two-Axis Chains, Hardware Alignment
- [docs/zeroacid-screen-layouts.html](zeroacid-screen-layouts.html) — Canonical 320×170 Pixel Layout Studio (16 screens + 6 overlays)

ZeroAcid v2 is a **clean-slate re-architecture** of both the audio engine and GUI. Nothing from V1 Legacy MiniAcid (`MiniAcidDisplay`, `open_legacy()`, `.adv`/`.json` scenes) or the superseded v5 `PolyphonicViewModel` card-ring mode is preserved; the application boots exclusively into the v2 Track Workspace (`SEQ [Q]`) and wires `InputRouter` directly to `TrackViewModel` without compatibility shims.

This specification translates the canonical v2 design into concrete C++ / C interfaces, state machines, DSP budgets, and LVGL views across three core subsystems:
1. **C++ Input-Router State Machine** (`src/app/input_router.*`, `src/platform/linux_input.*`, `src/app/desktop_virtual_keypad.*`, `src/app/app.cpp`)
2. **Per-Track 4-Slot FX Engine & LV2 Effect Hosting** (`src/instrument/track_fx.*`, `src/instrument/lv2_host.*`, `src/instrument/amy_driver.*`, `src/model/polyphonic/*`)
3. **Shared 320×170 LVGL Chrome, Decoupled Pattern Model, and 16 Screens** (`src/view/*`, `src/viewmodel/track_viewmodel.*`)

---

## Part 1: C++ Input-Router State Machine (`src/app/input_router.*`)

### 1.1 Hardware Input Findings (`tca8418c` evdev Captures)

Real `/dev/input/event3` (`tca8418c`) captures on the physical Zero established these constraints that the input router **must** obey:
- **`Shift` (`KEY_LEFTSHIFT`, code `42`):** The `tca8418c` kernel driver natively implements hold, one-shot latch, and double-tap lock by keeping `code=42` `DOWN` across subsequent key presses (`KEY_CAPSLOCK` is never emitted; no intermediate `UP` occurs on double-tap). Software must track a boolean `shift_suppressed_until_release_` flag: if the user presses `Esc` while driver `Shift` is locked (`key.shift == true`), suppress Shift interpretation in software until the next `KEY_LEFTSHIFT` release (`released == true`).
- **`Alt` (`KEY_LEFTALT`, code `56`):** The kernel driver does **not** latch `Alt` — every tap produces a raw `56 DOWN` + `56 UP`. Therefore `InputRouter` implements `Alt` state (`Off`, `Held`, `OneShot`, `Locked`) in software from raw modifier key transitions + press timestamps.
- **`Sym` (code `383`):** Kernel keymap has **no symbol entries on `F`, `Z`, `X`, `C`** (`F` drops silently when `Sym` is locked). Therefore `Sym` is strictly allowed in text prompts (`naming()`) and never used as a sequencer/music modifier.
- **`Esc` (code `1`):** Long-press `Esc` (`>= 700 ms`) is the platform-standard Quit-to-Home gesture. **Panic is moved to `Ctrl+Esc`** (`key.ctrl && key.key == LV_KEY_ESC`).

### 1.2 Input Event Pipeline & Modifier Transition Plumbing

Currently `src/platform/linux_input.cpp` (`evdev_read_cb`) and `src/app/desktop_simulator_frame.cpp` only attach modifier booleans (`shift`, `ctrl`, `alt`, `meta`) on non-modifier key events, while `DesktopVirtualKeypad` clears `alt_active_` as a single-shot flag inside `clear_one_shot_modifiers()`.

Extend `platform::KeyboardEvent` in [src/platform/linux_input.h](../src/platform/linux_input.h) with optional modifier-key identity and millisecond timestamp:
```cpp
enum class ModKey : uint8_t { None, Shift, Ctrl, Alt, Sym, Fn };

struct KeyboardEvent {
    uint32_t key = 0;
    uint32_t timestamp_ms = 0;
    ModKey mod_key = ModKey::None; // Non-None when Shift/Alt/Ctrl key itself pressed/released
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool meta = false;
    bool repeat = false;
    bool released = false;
    bool reset = false;
};
```
- Update `evdev_read_cb` in [src/platform/linux_input.cpp](../src/platform/linux_input.cpp) and `DesktopSimulatorFrame::handle_event` / `DesktopVirtualKeypad` so presses/releases of `KEY_LEFTSHIFT`/`KEY_RIGHTSHIFT` and `KEY_LEFTALT`/`KEY_RIGHTALT` (or SDL `SDLK_LALT`/`SDLK_RALT`, `SDLK_LSHIFT`/`SDLK_RSHIFT`, and virtual keypad `Alt` / `Shift` tiles) dispatch `KeyboardEvent` with `mod_key = ModKey::Shift | ModKey::Alt` and monotonic `lv_tick_get()`.

### 1.3 Precedence & Pure State Machine (`app::InputRouter`)

Implement `InputRouter` as a pure, UI-framework-independent C++ state machine testable with synthetic `KeyboardEvent` streams without SDL/LVGL windows:

1. **Tier 0 — Hardware System Keys (Always Global):**
   - `Fn+A/S/D/U/I` (`kKeyMute`, `kKeyVolumeDown`, `kKeyVolumeUp`, `kKeyBrightnessDown`, `kKeyBrightnessUp`) and configured `global.system_*` aliases execute via `platform::SystemControls` even during text prompts, confirmations, `PLAY`, `Alt`, or `Shift`.
2. **Tier 1 — Reset & Emergency Panic (`Ctrl+Esc`):**
   - `event.reset` → release all live keyboard notes, clear `Alt` state, `V`-scope, and `G` buffer.
   - `key.ctrl && key.key == LV_KEY_ESC && !key.released && !key.repeat` → **Immediate Panic**: stop transport, cut all synth/drum/LV2/MIDI gates, cancel pending takes, send MIDI `CC 123` / `CC 120`, release all held sources (`PolyphonicSession::panic()`), clear locks/popups, toast `"PANIC · ALL SOUND OFF"`.
3. **Tier 2 — Long-Press `Esc` Quit-to-Home (`>= 700 ms`):**
   - Track `esc_down_ms_`, `esc_quit_fired_`. While `Esc` is held without `Ctrl`/`Alt`/`Shift`, a lightweight timer (`40 ms` or `tick(now_ms)`) checks `now_ms - esc_down_ms_ >= 700`. When reached, set `esc_quit_fired_ = true` and trigger `request_quit()` (opens standard `ESC CANCEL / ↵ OK DO IT` confirmation if project/scene is dirty; quits immediately if clean). Releasing `Esc` after `esc_quit_fired_ == true` is a no-op.
4. **Tier 3 — Modal Confirmation Lock (`confirming()`):**
   - While any confirmation modal is open (Quit, Delete Pattern, Halve/Trim/Clear, Quantize, Replace Engine/Track), **underlying sequencer, navigation, and note keys are strictly blocked**:
   - `Esc` (short press release or down `!repeat`) → `CANCEL` (`confirm(false)`).
   - `Enter / Return` (`↵ OK`, `!repeat`) → `DO IT` (`confirm(true)`).
   - Inside structured dialogs (Quantize / Clear), `F/X` selects dialog field, `Z/C` & `K/B N M` (and compatibility `7/8`) adjust field values, and `G` cycles clear range units (`bar / beat / 1/32`).
5. **Tier 4 — Text Entry (`naming()`):**
   - Bypass `Shift [🎹 KEYB]`, `Alt [🎛 PERF]`, `G`, `V`, and 1-key screen jumps.
   - Allow `Sym`, `Shift`, `Backspace`, `Left/Right` cursor, `Tab` (capture-mode toggle during New Track prompt), `Ctrl+C`/`Ctrl+V`, `Enter` commit, `Esc` cancel.
6. **Tier 5 — Software `Alt` State Machine (`[🎛 PERF]`):**
   - Inputs: `mod_key == ModKey::Alt` (`pressed`/`released`), any non-modifier key while `alt_active()`, `Esc`.
   - Timing constants:
     - `kAltOneShotMaxMs = 300`: bare `Alt` press+release `< 300 ms` with no chord key pressed transitions `Held → OneShot`.
     - `kAltDoubleTapWindowMs = 350`: second `Alt` press within `350 ms` of the first `Alt` down transitions `OneShot/Held → Locked` (persistent `[🎛 PERF LOCK]` HUD).
     - `kAltMomentaryHoldMs = 350`: holding `Alt` and holding a track mute `1..8` or pad mute `A..K/Q..I` for `>= 350 ms` makes it **momentary** (reverts mute state on `Alt` up or mute key up); `< 350 ms` **toggles** cleanly.
   - When `alt_mode == OneShot`, executing a discrete command (`1–8`, `9`, `Alt+↵ OK` snapshot, `Alt+⌫` snap-back, `Z–V` bank) consumes `OneShot` back to `Off`. Continuous macro adjusts (`Q/A..I/K`) or BPM taps (`B/N/M`) in `Held` stay active until `Alt` release; in `Locked`, stay active until `Alt` tap or short `Esc` unlock.
   - Track-aware mapping:
     - Common: `1–8` Track Mutes (in active bank; or Live Pattern Queue when `P` is toggled), `9` Unmute All, `Z/X/C/V` Mute Banks `1–4`, `L` Toggle Queue `IMM` vs. Beat/Bar, `B/M` BPM `-/+`, `N` Tap Tempo, `Alt+↵ OK` Capture Performance Snapshot (`◈`), `Alt+⌫` Instant Snap-Back (`↺`) undoable as one step (`Ctrl+Z`).
     - Melodic/Synth/LV2 tracks: `Q/A`, `W/S`, `E/D`, `R/F`, `T/G`, `Y/H`, `U/J`, `I/K` increment/decrement **Macros 1..8** (with `Shift` or `S` = Solo track mute).
     - Drum tracks: `A..K` (`Pads 1–8`) and `Q..I` (`Pads 9–16`) toggle mutes on the exact 16 playable drum lanes; pressing `Alt+O` flips `Q/A..I/K` temporarily to **Kit Macros 1..8** (`Ctrl+Z` records continuous macro/mute gestures with a `450 ms` coalesce window).
7. **Tier 6 — Purple `Shift` (`[🎹 KEYB]` — Music Only):**
   - Effective when `((key.shift && !shift_suppressed_until_release_) || page == PLAY)`.
   - `Esc` while driver `Shift` is active sets `shift_suppressed_until_release_ = true` (or exits `PLAY` back to previous/SEQ screen).
   - Mapping (unified 16-pad / 2-oct layout):
     - Row 3 `A S D F G H J K` = Lower Oct `C4..C5` (or Drum Pads `1..8`). Note visual bump on `F` (`F / Pad 4`).
     - Row 2 `Q W E R T Y U I` = Upper Oct `C#5..C6` (or Drum Pads `9..16`).
     - Bottom thumb controls: `Z / C` = Step `◀ / ▶`, `X` = Toggle Accent (`vel >= 100`), `V / B` = Octave `-/+`, `N` = Chord-Stack toggle (stacks pitches on same step instead of advancing cursor), `M` = Tie `+1` step, `↵ OK` = Audition current step, `⌫` = Clear step.
   - Release events (`event.released == true`) always route cleanly by held hardware key token (`Held[key]`) so releasing a note after releasing `Shift` or moving octave never sticks a MIDI/synth voice.
8. **Tier 7 — `G` Leader (`[GO:]` Parser) & `V` Scope Selection:**
   - **`G` Leader (`go_active_`):**
     - `G` followed immediately by `G` (`G G`) → **Swap to previous screen** (`history_prev_screen_`).
     - `G + <3/9>` (`<3` or `9>`) → flips bottom softkeys `4–8` between **Ribbon** (`4:PAT 5:SEQ 6:AUT 7:ENG 8:FX`) and **Global** (`4:TRK 5:MXR 6:SNG 7:TIM 8:FIL`).
     - Grammar buffer (`max 8 chars`): accepts digits `0–9`, ribbon/global letter (`p q a e r l t i s w o u`), and `↵ OK`:
       - `<trk>` (e.g. `12` + `↵ OK` or pause) → select track `T-12`
       - `<trk><screen>` (e.g. `12r`) → jump track `T-12` + `ROUTE/FX [R]`
       - `<trk>p<pat>` (e.g. `3p1`) → track `3`, pattern `1` (`ED:`)
       - `p<pat> ↵ OK` → live-queue pattern `<pat>` on active track (respecting launch quantize)
     - `Esc` or `⌫` cancels/edits `GO:` buffer cleanly.
   - **`V` Scope Selection (`scope_level_: 0=None, 1=Beat, 2=Bar, 3=Pattern`):**
     - Pressing `V` cycles `0 → 1 (Beat) → 2 (Bar) → 3 (Pattern) → 0`.
     - While `scope_level_ > 0`, **plain `F/Z/X/C` arrows** adjust `[scope_start_, scope_end_)` and lane range (keeping `Shift` 100% music-only!).
     - Scope verbs apply immediately to selection: `Y` copy, `D` duplicate, `J` paste, `⌫` Clear (opens `CANCEL/DO IT` if >0 items), `K/N` Transpose/Lane-Shift `±1/oct`, `B/M` Rotate `◀/▶`, `4:QNT` Quantize dialog, `O` Double `2×`, `H` Halve `½×`. `Esc` clears scope.
9. **Tier 8 — `0` MPC Record & Global / Ribbon Base Layer:**
   - **`0` MPC Record:** Track press start `rec_down_ms_`. Release `< 450 ms` → toggle `●DUB` live overdub capture; holding `>= 450 ms` (or firing at `450 ms` threshold timer) → trigger `●TAKE` replace-take (arms count-in if enabled in `TIME [W]`, asks `ESC CANCEL / ↵ OK DO IT` confirmation before overwriting a non-empty pattern).
   - **Rule 1 (`F/Z/X/C` & `K/B N M`):** `F/Z/X/C` steers cursor/focus; `B/M` (`±1`) and `K/N` (`±10`/oct/bar) shape the active `[PROP]` pill (on `SEQ`: softkey `6:PRP` cycles `[GATE] → [VEL] → [PITCH] → [MICRO]`; on `MIXER`: `F/X` switches `[PAN]` ↔ `[LVL]`).
   - **Rule 2 (`1/2`, `<3/9>`, `4–8`, Bare Jumps):** `1/2` selects track (`T-01..32`); `<3/9>` pages bar/bank/page; `4–8` dispatches current screen's softkey actions; `Tab` hops split panes / focuses Row-2 expanded ribbon; bare letters jump in 1 key (`P Q A E R L` · `T I S W O U`), while `D/Y/J/⌫` run local Duplicate/Yank/Paste/Clear. Note that on `PLAY [L]`, bare letter keys trigger musical notes/pads directly (and `Esc` returns out of `PLAY`).
   - **Rule 3 (`Space` & `Ctrl`):** `Space` toggles instant Play/Stop; `Ctrl+S/O/N/Q/R/C/X/V/Z/Y` execute Project, Recording, Clipboard, and Undo/Redo commands.

---

## Part 2: Per-Track 4-Slot FX Engine & LV2 Effect Hosting

### 2.1 Cardputer Zero CPU & Memory Budget Assessment

Verified hardware metrics in [docs/performance-baseline.md](performance-baseline.md) and the retired rev21/rev22/rev26 checkpoints establish the Zero's Cortex-A53 (`1.0 GHz` max, 4 cores, `44.1 kHz / 256-frame = 5.805 ms` quantum) headroom:
- With LVGL sleep callback active (`std::this_thread::sleep_for`), the idle UI thread drops to **`~3.5–4.1%` of one core**.
- During heavy mixed playback (e.g., 19 AMY voices + 6W6 drums + SO-synth/sampler LV2 instruments), producer block mean is `2.3–3.4 ms` inside the `5.805 ms` budget (`~49–66%` of one core), leaving **`~2.4–3.5 ms` per block** on average.
- To host **up to 4 insert FX slots per track across up to 16 active audio tracks** without blowing the `5.805 ms` deadline or bloating RAM:
  1. **Zero-cost Bypass:** `FxKind::None` and `bypassed == true` skip processing immediately (0 CPU).
  2. **Lazy Buffer Allocation:** Delay lines, chorus modulation buffers, and FDN reverb tanks (`~32–96 KiB` total per active effect instance) are allocated **only** when a time-based internal FX slot is configured onto a track and freed when removed.
  3. **Auto Silence / Tail Gating (`-84 dBFS`):** Each FX slot tracks peak signal magnitude (`abs_peak = max(|L|, |R|)`). When input Peak + wet tail energy stays below `6.3e-5f` (`-84 dBFS`) for `64` consecutive blocks (`~371 ms`), DSP state is skipped until the next non-silent block arrives.

### 2.2 Per-Track FX Data Model (`src/instrument/track_fx.h` & `src/model/polyphonic/track_project.h`)

Define in `src/instrument/track_fx.h`:
```cpp
namespace instrument {

constexpr int kTrackFxSlots = 4;
constexpr int kFxMaxParams = 16;

enum class FxKind : uint8_t { None, Internal, Lv2Effect };

enum class InternalFxId : uint8_t {
    None = 0,
    DriveSaturator, // Drive, Tone LP, Asymmetric/Tape Bias, Mix, Output
    JunoChorus,     // Mode (I / II / I+II), Rate, Depth, Mix
    TapeDelay,      // Sync Div (1/16..1/1 + Free ms), Feedback, HighCut, Mod/Wow, PingPong, Mix
    PlateReverb,    // Decay/Size, PreDelay, Damping LP, Width, Mix
    SvfFilter,      // Type (LP12/HP12/BP12/Notch), Cutoff Hz, Reso Q, Drive, Mix
    Compressor,     // Threshold dB, Ratio, Attack ms, Release ms, Makeup dB, Mix (or Sidechain Duck amt)
    BitcrushEq,     // Bits (4..16), Rate Div, Tilt EQ dB, Mix
};

struct FxSlotConfig {
    FxKind kind = FxKind::None;
    InternalFxId internal_id = InternalFxId::None;
    std::string lv2_uri;
    bool bypassed = false;
    std::vector<float> params; // Base normalized/native parameter values in UI slot order
    Lv2State lv2_state;        // Opaque POD state when kind == FxKind::Lv2Effect
};
```
In `model::TrackPart` ([src/model/polyphonic/track_project.h](../src/model/polyphonic/track_project.h)):
- Add `std::array<instrument::FxSlotConfig, instrument::kTrackFxSlots> fx_slots{};`
- Add `MacroBinding` array (`std::array<MacroBinding, LAB_ENCODERS> macros{};`) binding `Alt` vertical controls `Q/A..I/K` and Grove 8Encoder channels `1..8` to either an Engine parameter (`source = Engine`), an FX slot parameter (`source = FxSlot, slot = 0..3, param_idx`), or unmapped.
- Extend `model::track_pages()` so **every track type (`Synth`, `Drums`, `Plugin`, `Midi`)** includes `TrackPage::RouteFx` (`[R]`): Audio tracks (`Synth`/`Drums`/`Plugin`) use Page 1 (`4-Slot FX Chain`), Page 2 (`8-Macro / 8Enc`), Page 3 (`MIDI & Pad I/O`); External MIDI tracks show Page 1/2/3 gracefully (showing MIDI Out / Sync / PC / CCs + Macro map, noting audio insert FX apply only to internal audio-producing tracks).
- Increment `.ztrack` format header in [src/model/polyphonic/track_file.cpp](../src/model/polyphonic/track_file.cpp) cleanly (`ZEROACID TRACKS 9`, keeping backwards-compatible read support for `TRACKS 6/7/8`), serializing non-empty `fx` slot records (`slot_index`, `kind`, `internal_id` or `lv2_uri`, `bypassed`, parameter values, and any `Lv2Property` state) plus `macro` bindings.

### 2.3 Extending `lv2_host` for `EffectPlugin` Bundles (`src/instrument/lv2_host.*`)

Extend `Lv2Plugin` and `World::describe()` in [src/instrument/lv2_host.h](../src/instrument/lv2_host.h) and [src/instrument/lv2_host.cpp](../src/instrument/lv2_host.cpp):
1. Add `bool is_instrument = false;` and `bool is_effect = false;`, plus `unsigned audio_inputs = 0, audio_outputs = 0;`.
2. In `World::describe(const LilvPlugin* p)`:
   - Recognize `LV2_CORE__InstrumentPlugin` OR `(midi > 0 && outputs >= 1)` as **Instruments**.
   - Recognize `(inputs == 1 || inputs == 2) && (outputs == 1 || outputs == 2) && !is_instrument` (preferring `LV2_CORE__EffectPlugin` / Utility/Reverb/EQ/Delay/Dynamics subclasses, and filtering out analysis-only / CV-required plugins with unsupported required features) as **Effects**.
   - Expose filtered helpers `lv2_instruments()` and `lv2_effects()`.
3. Preserve all `calf-plugins`, `dragonfly-reverb-lv2`, and `dpf-plugins-lv2` port properties (`integer`, `toggled`, `logarithmic`, `enumeration`, `scalePoints`, `port-groups`), Worker scheduling, State save/restore, and first-time 3-second `--lv2-probe` safety verification.
4. Add `void Lv2Instance::run_effect(float* left, float* right, const Lv2Position& time)`:
   - Feed `left[0..PHRASE_BLOCK-1]` / `right[0..PHRASE_BLOCK-1]` into connected `AudioIn` port buffers:
     - 2 AudioIn → L into `inputs[0]`, R into `inputs[1]`.
     - 1 AudioIn → mono sum `0.5f * (left[i] + right[i])` into `inputs[0]`.
   - Run any connected `SequenceIn` `time:Position` atom events (for tempo-synced LV2 delays/mods!), invoke `lilv_instance_run(instance, PHRASE_BLOCK)`, flush `worker->end_run()`.
   - Read `AudioOut` back into `left` / `right` (duplicating `outputs[0]` to both if mono out), clamping/zeroing non-finite (`!std::isfinite`) samples.

### 2.4 Real-Time Audio Render Pipeline Integration (`amy_driver.c` & `session.cpp`)

1. **Dedicated Built-in `[INT]` DSP Suite (`src/instrument/track_fx.cpp`):**
   - Implement lightweight single-precision C++17 processors (compiled `-O2`/`-O3` NEON/SSE friendly, zero allocations on audio thread) for `DriveSaturator`, `JunoChorus`, `TapeDelay` (with tempo BPM sync), `PlateReverb` (4-line Schroeder/FDN + damping), `SvfFilter` (zero-delay feedback TPT SVF), `Compressor`, and `BitcrushEq`.
   - Create `TrackFxRack` owning runtime states (`InternalFx` DSP structs or `std::unique_ptr<Lv2Instance>`) for one track's 4 slots, with block-rate parameter smoothing (`z += 0.35f * (target - z)`), `set_tempo(float bpm)`, `process(float* left, float* right, uint64_t frame, double beat, bool playing)`, and `-84 dBFS` 64-block idle tail bypass.
2. **AMY Per-Track Stereo Postprocess Hook (`src/instrument/amy_driver.c`):**
   - In `amy_driver.c`, extend `balance_bus(uint16_t bus, SAMPLE *channel, uint16_t frames)` (already registered on `config.amy_external_bus_postprocess_hook`):
     - Register an optional C callback `typedef void (*amy_bus_fx_cb)(int track, float *left, float *right, uint16_t frames, void *user);` via `amy_driver_set_bus_fx_hook(amy_bus_fx_cb cb, void *user)`.
     - Inside `balance_bus` **before** pan attenuation (so stereo delays/reverbs respond cleanly to pre-pan audio or pan feeds cleanly post-insert — running insert FX **before** `balance_bus` pan step matches hardware channel-strip topology!): convert `channel[0..frames-1]` & `channel[frames..2*frames-1]` via `S2F(...)` into stack scratch `float left[frames], right[frames]`, call `cb(bus, left, right, frames, user)` if active, and write back with `F2S(...)`, then apply `balance_bus` pan ramping.
3. **Drum & LV2 Synth Per-Track Postprocess (`src/model/polyphonic/session.cpp`):**
   - In `PolyphonicSession::render()` ([lines 1470–1495](../src/model/polyphonic/session.cpp#L1470-L1495)), after `active_drum(t).render(drum_, PHRASE_BLOCK)` (duplicating `drum_` into `plugin_right_` for stereo wet FX output!) or `plugin->run(drum_, plugin_right_, pos)`, run `fx_racks_[t].process(drum_, plugin_right_, frame_, seq.position / PHRASE_BEAT, playing())` **before** applying `mix.left` / `mix.right` channel gain & pan into `synth_left_` / `synth_right_`.
   - Automation parameters in `TrackPattern` map FX slot parameters cleanly (e.g. allocating deterministic ranges inside `[0, track_parameters_max)`: Engine params first, followed by up to `4 * 16` active FX slot parameter indices so `AUTO [A]` can automate any FX knob directly).

---

## Part 3: Shared 320×170 LVGL Chrome & 16-Screen Architecture

### 3.1 Exact 320×170 Vertical Geometry & Softkey Hardware Alignment

All 16 screens and overlays share a single layout frame helper (`screen::ChromeLayout` in `src/view/screens/v2_chrome.h/.cpp` rendering through `view::CanvasGfx` + Dina `6pt`/`8pt`/`8pt-bold` fonts from [src/view/canvas_gfx.h](../src/view/canvas_gfx.h) for crisp pixel-exact zero-allocation drawing, wrapped inside [src/view/screens/editor_screen.cpp](../src/view/screens/editor_screen.cpp)):

| Band | Y Range | Height | Contents |
| --- | --- | --- | --- |
| **Row 1: Header** | `0..17` | `18 px` | Track badge (`T-03 JUNO-Z` / `T-01 6W6 DRM`), **Compact Row-1 Ribbon Pips** (`· [Q] · · · ·` or `[E]`), Active badge (`[🎹KEYB]` / `[🎛PERF]` / `[GO:]` / `[●DUB]` / `[V:BAR]`), Transport state + BPM (`▶ 124.0`). |
| **Row 2: Context / Ribbon** | `18..33` | `16 px` | Screen mode subtitle & decoupled edit indicator (`ED:A2` in amber while `▶A1` plays), active **`[PROP]` pill** (`[PROP: GATE]`, `[PROP: VEL]`, `[PROP: CUTOFF]`, `[PROP: PAN/LVL]`), and pager (`<3 2/8 9>`). **On `G` or `Tab`-to-ribbon focus**, expands into full labeled track ribbon (`P:PAT · Q:SEQ · A:AUT · E:ENG · R:FX · L:PLAY`). |
| **Row 3: Workspace** | `34..153` | `120 px` | Active screen canvas (grid, pattern banks, automation bars, 2×4 parameter cards, FX slots, mixer strips, song matrix, keyboard pads, setup/files list). |
| **Row 4: Softkey Bar** | `154..169` | `16 px` | Physically aligned to hardware keys `3..9` (`x=0..19` `<3`, `x=21..76` `[4]`, `x=78..133` `[5]`, `x=135..190` `[6]`, `x=192..247` `[7]`, `x=249..304` `[8]`, `x=306..319` `9>` — exact `57 px` center pitch matching `desktop_virtual_keypad.cpp`). Dynamically swaps labels when `Shift`, `Alt`, `G`, or `V` is active! |

### 3.2 ViewModel Extensions (`src/viewmodel/track_viewmodel.*`) & 16 Screens

Replace the old `TrackPage` card ring with the **Two-Axis Screen Architecture** in `TrackViewModel` and `src/view/screens/`:
- **Track Ribbon (`Axis A`):** `Pat (P)`, `Seq (Q, Home)`, `Auto (A)`, `Eng (E)`, `RouteFx (R)`, `Play (L)`.
- **Global Views (`Axis B`):** `Tracks (T)`, `Mixer (I)`, `Song (S)`, `TimeDrawer (W overlay)`, `Files (O)`, `Setup (U)`.
- **Decoupled Play/Edit Cursor:** Store separate `playing_pattern` (owned by `TrackTransport`) and `editing_pattern` (`TrackPart::selected` edited in `TrackViewModel`). `SEQ [Q]` and `AUTO [A]` always inspect and modify `ED:`; if `ED != ▶`, Row 2 displays amber `▶A1  ED:A2` and an optional launch affordance (`PAT [P] ↵ OK` or `G p4 ↵ OK`) queued via `IMM / BEAT / BAR` Launch Quantize.
- **Universal `SEQ [Q]` Modes (`SeqMode`):**
  - `Poly`: 16-step polyphonic piano roll (`<3/9>` bar paging, `[PROP]` cycles `GATE / VEL / PTCH / MIC`).
  - `Mono`: Universal 16-step `MONO SEQ` step view usable on **any** mono Synth, LV2, or MIDI track (`Note`, `Oct`, `Slide` = overlapping gate past next step onset in `TrackNote::duration`, `Accent` = `velocity >= 100`, `[PROP]` cycles `PITCH / OCT / SLID / ACC / GATE`).
  - `Drum`: 16-lane named drum matrix (`A..K`/`Q..I` under `Shift`) with visible odd-length `║` End-of-Pattern loop wall for uneven step counts (e.g., 15 steps) and accent indicator.
  - `4:MOD` softkey toggles `POLY SEQ ↔ MONO SEQ` cleanly on melodic tracks (syncing `VoiceMode::Poly / Mono` cleanly with existing stored chord/poly data preserved!).
- **`ENG [E]` Scope Strip + 2×4 Cards:** Top strip selects scope (`SYNTH`, `KIT / 01:KCK..` for 72–101 Schwung controls, LV2 port groups `OSC/FILT/ENV/LFO`, or `EXT MIDI`), `Tab` toggles focus between Scope Strip and 2×4 Card Grid, `<3/9>` pages within group, `F/Z/X/C` focuses card, `K/B N M` adjusts, `5:Lrn` MIDI-learns, `U`/card enters sample path on sample-capable LV2 instruments like `samplv1`.
- **`ROUTE / FX [R]` 3-Page Hub (`fx_page = 0..2`):**
  - Page 1 (`<3 1/3 9>`): 4 vertical FX slot cards (`S1..S4`) on top/left (`Z/C` picks slot, `4:BYP` toggles bypass, `5:LOD` opens unified `[INT]` + `[LV2]` effect picker, `6:MOV` reorders slots, `8:REM` removes) + `Tab` jumps into the 2×4 FX Parameter Cards below (`K/B N M` edits, `7:INT` resets to factory).
  - Page 2 (`2/3`): **8-Macro / Grove 8Encoder Map** (`M1..M8` bound to `Alt` `Q/A..I/K` & I2C1 `0x41` encoders; shows bound track engine / LV2 / FX parameter & live value).
  - Page 3 (`3/3`): **MIDI & 16-Pad Drum-Map I/O** (Recv Ch, Out Port, Send Ch, Thru, PC, 4 CCs, and Drum Pad `1..16` incoming/outgoing MIDI note map).
- **`MIXER [I]`:** 8 channel strips visible (`<3/9>` banks `01-08`..`25-32`). `Z/C` selects strip `1..8`; **`F/X` (`▲/▼`) hops focus between top Pan bar and main Level fader** (auto-switching `[PROP: PAN]` ↔ `[PROP: LVL]` for `K/B N M`); `4:MUT`, `5:SLO`, `6:PAN`, `7:ALL` (unmute), `8:WAV`.
- **Overlays & Modals:** `TIME [W]` compact clock/swing/metro/count-in/launch-Q drawer; `Alt [🎛 PERF]` & `Shift [🎹 KEYB]` live overlays; `G [GO:]` ribbon-expanded overlay; `Quantize` / `Clear` scoped dialogs; universal `ESC CANCEL / ↵ OK DO IT` confirmation modal blocking underlying sequencer keys.

---

## Part 4: Phased Implementation Roadmap

Execute and commit each phase sequentially per [AGENTS.md](../AGENTS.md):

| Phase | Scope | Primary Files | Verification |
| --- | --- | --- | --- |
| **1. Input Router & Core ViewModel State** | `ModKey` / timestamps in `linux_input.*`, `desktop_simulator_frame.cpp`, `desktop_virtual_keypad.cpp`; pure `app::InputRouter` state machine (`Shift` suppression, `Alt` OneShot/Lock/Momentary, `Ctrl+Esc` Panic, long-press `Esc` Quit, `V` scope, `G` parser, `0` MPC DUB/TAKE, `K/B N M` M8 pad); wire `InputRouter` directly to `TrackViewModel` in `src/app/app.cpp` (retiring V1 `MiniAcidDisplay` / `PolyphonicViewModel` / legacy `Hotkeys` dispatch); decoupled `ED:`/`▶` tracking + two-axis navigation enums in `TrackViewModel`. | `src/platform/linux_input.{h,cpp}`, `src/app/desktop_*`, `src/app/input_router.{h,cpp}`, `src/app/app.cpp`, `src/viewmodel/track_viewmodel.{h,cpp}`, `tests/` | Unit tests for `InputRouter` state transitions + `bash tests/check-track-timeline.sh` + desktop build. |
| **2. Per-Track 4-Slot FX & LV2 Effects** | `FxSlotConfig`, `InternalFx` DSP suite (`track_fx.{h,cpp}`), `Lv2Plugin` effect classification & `run_effect` (`lv2_host.{h,cpp}`), `amy_driver_set_bus_fx_hook` (`amy_driver.{h,c}`), `PolyphonicSession::render` integration + macro mappings + `.ztrack` v9 serialization (`track_project.*`, `track_file.*`, `session.*`). | `src/instrument/track_fx.{h,cpp}`, `src/instrument/lv2_host.{h,cpp}`, `src/instrument/amy_driver.{h,c}`, `src/model/polyphonic/*`, `tests/` | Offline DSP render tests, bypass/tail-gate benchmark, LV2 effect probe/render tests (`calf`/`dragonfly`/`dpf`), `check-polyphonic-engine.sh`. |
| **3. Shared 320×170 Chrome + Home Screens (`SEQ`, `PAT`, `AUTO`)** | Universal 4-band renderer (Row-1 pips, Row-2 context/expanded ribbon, `57 px` softkeys, `[PROP]` pill, `ESC CANCEL / ↵ OK DO IT` modal) + `SEQ [Q]` (`POLY`, `MONO`, `DRUM` with `║` loop wall & `ED:/▶` indicator), `PAT [P]`, `AUTO [A]`. | `src/view/screens/v2_chrome.*`, `src/view/screens/v2_seq.*`, `src/view/screens/v2_pat.*`, `src/view/screens/v2_auto.*`, `src/app/app.cpp` | Desktop simulator pixel/smoke tests at `320×170` (dark & light) + scripted input workflow tests. |
| **4. Sound, Signal Path & Performance Screens (`ENG`, `ROUTE/FX`, `PLAY`)** | `ENG [E]` Scope Strip + 2×4 cards + `samplv1` asset loader; `ROUTE/FX [R]` 3 pages (4-Slot FX chain + browser, 8-Macro/8Encoder map, MIDI & Drum-Map I/O); `PLAY [L]` live keys/16-pad grid; `TIME [W]`, `Shift [🎹 KEYB]`, `Alt [🎛 PERF]`, `G [GO:]` live overlays. | `src/view/screens/v2_eng.*`, `src/view/screens/v2_fx.*`, `src/view/screens/v2_play.*`, `src/view/screens/v2_overlays.*` | LV2 synth/FX interactive desktop & ARM64 cross tests, snapshot undo/snap-back tests. |
| **5. Global Views, Packaging & Physical Zero Sign-Off** | `TRACKS [T]`, `MIXER [I]` (`F/X` Pan↔Level hop), `SONG [S]`, `FILES [O]`, `SETUP [U]`, config updates (`/etc/zeroacid.conf` defaults), `cp0-cross-package` `.deb` build, and physical Zero latency / CPU / evdev verification. | `src/view/screens/v2_globals.*`, `cmake/`, `tests/check-*` | `cmake --workflow --preset cp0-cross-package`, `validate_app_builder.cmake`, physical Zero `ssh rev@zero` DSP & input trace verification. |
