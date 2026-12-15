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
   - Mapping (shared with PLAY):
     - Chromatic keeps naturals below sharps and moves the gaps with the selected root. For C, `A S D F G H J K L` plays `C D E F G A B C′ D′` and `Q W E R T Y U I O P` plays `— C♯ D♯ — F♯ G♯ A♯ — C♯′ D♯′`. A natural root starts on A. A sharp root starts on Q and A plays the next natural. Align each sharp with the following natural.
     - In scale modes `A–L` ascends from the root and `Q–P` continues at the next scale degree. Drum pads `1–8` use `A–K`, and `9–16` use `Q–I` when the kit supplies those voices. `F` has the physical bump at pad 4.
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
   - **Rule 3 (`Space` & `Ctrl`):** `Space` toggles instant Play/Stop; `Ctrl+S/O/N/Q/R/C/X/V/Z/Y` execute Project, Recording, Clipboard, and Undo/Redo commands. WP 4.10 adds SEQ Ctrl+Backspace (Clear options) and base POLY SEQ grid Ctrl+3/9 (pitch page up/down).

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
- **`ENG [E]` Scope Strip + 2×4 Cards:** Top strip selects category or scope (AMY family sections, `KIT / 01:KCK..` for 72–101 Schwung controls, or LV2 port groups). `Tab` toggles focus between the strip and 2×4 Card Grid. Enter on the strip opens the chooser. `<3/9>` pages continuously across AMY, native drum and LV2 categories, `F/Z/X/C` focuses card, `K/B N M` adjusts, `6:LRN` MIDI-learns, `7:SMP`/asset card enters sample path on sample-capable LV2 instruments like `samplv1`.
- **`ROUTE / FX [R]` 3-Page Hub (`fx_page = 0..2`):**
  - Page 1 (`<3 1/3 9>`): 4 vertical FX slot cards (`S1..S4`) on the left (`F/X` picks slot, `4:BYP` toggles bypass, `5:LOD` opens unified `[INT]` + `[LV2]` effect picker, `6:MOV` reorders slots, `8:REM` removes) + `Tab` jumps into the scrolling parameter sliders on the right (`K/B N M` edits, `7:INT` resets to factory).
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

### Phase 4 implementation and acceptance status

**Current owner-tested baseline:** rev36 (`5f81ad0`), 2026-12-14.

This table is the authoritative record of current implementation and acceptance status. The package procedures support regression checks. Current retest obligations are listed in the table. Do not reopen accepted owner checks without new evidence or an affected contract. Owner acceptance, independent review and automated physical profiling are separate gates.

**Accepted comparison baseline:** Phase 3 source `dcb150149a40009392fab4c63064f23bbde13d7a` (owner hardware pass; installed binary hash not recorded). Use rev31 `12bf05e` for the Phase 4 rack/sample comparison in WP 4.8; preserve the earlier slow-rack baseline `dff68b4` for the operation-level rack regression.

| WP | Scope | Implementation | Owner acceptance | Outstanding work |
|---|---|---|---|---|
| 4.1 | Native ENG | Complete | ACCEPTED — rev36 | None |
| 4.2 | LV2 ENG and assets | Complete | ACCEPTED — rev36 | Independent verification of recent LV2 host corrections |
| 4.3 | FX rack | Complete | ACCEPTED — rev36 | Independent verification of recent LV2 host corrections; known plug-in compatibility findings below |
| 4.4 | Macros and Grove | Complete | Prior hardware pass recorded; Grove deferred | Physical Grove verification, non-blocking |
| 4.5 | External MIDI routing | Complete | Prior hardware pass recorded | Confirm formal owner acceptance |
| 4.6 | PLAY and live capture | Count-in correction complete in rev37 | Retest pending on rev38 (rev36 rejected on count-in) | Physical DUB and TAKE count-in with keyboard and MIDI |
| 4.7 | TIME and performance overlays | Count-in correction complete in rev37 | Retest pending on rev38 (rev36 rejected on count-in) | Physical count-in and five monitor click modes |
| 4.8 | Integrated acceptance | Replacement rev38 installed | Integrated sign-off pending on rev38 (rev36 rejected on count-in) | Count-in retest and remaining Phase 3 / rev31 matched Zero workloads |
| 4.9 | Musical workflow refinements | Complete | ACCEPTED — rev36 | None for accepted scope; subsequent refinements are specified in WP 4.10 |
| 4.10 | Editing, performance and native engine panels | Replacement rev38 desktop verified and installed with fixtures staged | Physical owner acceptance pending | Run the staged WP 4.10 checks, including native ENG paging, and include affected contracts in AR4-C |
| AR4-A | Instrument architecture | Review pending | — | Targeted review of recent LV2 corrections |
| AR4-B | Signal path and routing architecture | Review pending | — | Targeted review of affected LV2 rack contracts |
| AR4-C | Integrated architecture | Review pending | — | Cumulative independent review and performance evidence |

**Rev36 count-in findings — corrected in rev37, awaiting owner retest:**

- When count-in is enabled, starting transport with DUB armed must initiate the configured count-in, just as TAKE does.
- During count-in, both the physical Zero keyboard and external MIDI must permit audible live playing without recording those notes. Capture begins only when the count-in completes.

Retest the affected recording and transport paths with the WP 4.10 fixtures. Carry forward the remaining accepted rev36 checks.

Phase 5 remains gated on physical retest of the count-in corrections, outstanding mandatory verification, independent review and owner sign-off. Include WP 4.10’s affected contracts in the cumulative AR4-C review and hardware handoff. The physical Grove encoder check remains explicitly deferred and does not block progression.

**Known limitations and outstanding compatibility findings (not new owner rejections):** Rev36 LSP A/B Tester x2 Mono failed outgoing State capture during same-slot replacement; retain the failure-atomicity guard and investigate save/recall compatibility for the affected LSP effects. Calf Vinyl probe timeout and the owner-reported loud output and unresponsive controls in SO-404 Bass (WP 4.2) remain separate compatibility findings. A persistent sampler “Sample ready” notice may hide focused-port Learn/override feedback; the earlier finding was non-blocking and has no recorded closure. Control-list caching remains deferred unless profiling demonstrates a cost. Preserve these findings until explicitly dispositioned; owner acceptance of 4.2/4.3 does not prove that every plug-in works. The AR4-C matched Zero timing workload, including the operation-level rack comparison, remains pending.

#### Standing owner decisions

- **ENG coarse pitch.** K/N gives +12/−12 semitones with clamping on explicitly semitone-valued controls, including LV2 ports that declare semitone units. B/M retains one descriptor step, and coarse movement retains ten descriptor steps for other units. Mono SEQ pitch editing uses octaves.
- **Physical key redesign.** The proposed L/M fine pair remains deferred to a separate review of navigation, Shift/PLAY, help and layouts. Retain B decrement, M increment, K increment and N decrement unless a later approved context-specific contract states otherwise.
- **Design priority.** Favor rapid musical editing, predictable focus and reliable undo. Favor immediate, undoable unscoped step deletion. WP 4.9 records the accepted rev36 gesture and WP 4.10 specifies its replacement. Retain explicit loss disclosure and confirmation for larger or structural destructive operations unless separately approved.

#### Current build and comparison evidence

The replacement rev38 (`bd427bc`), Debian `0.2.1-rev38`, arm64, retains the Debian revision at the owner’s request. It was built with `cp0-cross-package`, passed the app-builder/package validator and was installed on the Zero. The packaged and installed executables match the cross-build. Installation preserved the device configuration (SHA-256 `f8f9d2c5ad0e799f27618f5211ba92105019ae14607085ec254cb64a5dc91751`).

| Verified artifact | SHA-256 |
| --- | --- |
| `dist/zeroacid_0.2.1_rev38_arm64.deb` | `f6475c1a106f1ecb076ee6b5f7dcccc8ad8edd922a83460eb67e395d7e85a4eb` |
| `build/cp0-cross/Release/zeroacid` and Zero `/usr/bin/zeroacid` | `6babbee7953ed166d8309e8d06ab43c4021498acb163db212afe26e36bc72ad0` |
| `build/linux-x86-64/Debug/zeroacid` | `e7c5791ead2acdc7c8120d1b9b17090e9509c87caf6f54b2af6b3470e2873e60` |

Rev36 (`5f81ad0`) remains the owner-tested baseline and rollback package. Its executable hash is `a754e907af68ca7481b1fdd07bf0f3030e39051bde499eeb4c6eea052142ae5c`. Rev36 deployment, package identity and targeted LV2 results are recorded in `8157ef3`. Rev31 comparison hashes are `ca7ecdfcba1b6ad00fd0b47db2b63cc51daa7102caa7d6666d9c911bc6996195` (Linux Debug) and `64c179dacc3619e14cc10b0b5459de5e4ad29d553d7ef047f854a1f58d593d2b` (AArch64 Release). The rev31 and earlier integrated candidate SDL disk runs recorded zero missed frames in the measured windows and producer maxima of 846 µs and 1,038 µs (`0da72e7`).

The prior rev38 (`244eda7`) is preserved as `dist/zeroacid_0.2.1_rev38_244eda7_arm64.deb` (SHA-256 `26c9d3604ba4ccfdb7e5b917a53c52755fccbc56742cfe51ddb3d9843bff58de`). Rev37 (`e0e9db2`) remains available at `dist/zeroacid_0.2.1_rev37_arm64.deb`. See `2616459` for its artifact and installation hashes.

**WP 4.10 matched Zero smoke test.** In an idle Zero session, synthetic evdev input opened disposable copies of `MATCHED.ztrack` (SHA-256 `85b9a07a2e03f544a8bf05d64c0517032dafd6f662cc9efdf67e17f2e58e925b`), waited 1.5 s after Space and recorded about eight seconds over the same 44.1 kHz stereo PulseAudio route. Rev36 rendered 1,422 blocks in the measured windows, with 3 busy attempts, zero missed frames and a 1,807 µs producer maximum. Rev37 rendered 1,414 blocks, with 7 busy attempts, zero missed frames and a 4,660 µs producer maximum against the 5,805 µs block period. Both recordings contained non-silent stereo PCM and 356,864 frames. Startup and audio-stream transitions were outside the comparison. This comparison covers steady mixed playback and master WAV capture. The full Phase 3 / rev31 workloads, physical input, MIDI equipment and owner sign-off remain in WP 4.8.

### Phase 4 implementation and verification references

| Scope | Implementation and evidence |
| --- | --- |
| Native and LV2 ENG, AR4-A | `d0aa7c1`, `4e4943b` implement the surfaces. `ccc6403`, `6f5e6a8`, `295d1d9` correct paging and held/queued audition ownership. `88a122b`, `7007d4b`, `c6fad20`, `b7d4d40` cover live native editing, Learn, picker transport, pitch and replacement disclosure. See `7500e75`, `d6e7675`, `42140ee` and `f68633b` for owner results and review. |
| Rack, macros and external MIDI, AR4-B | `82cde1f`, `7ca6d8b`, `32a9da5`, `7990102`, `09058dc` implement rack, macro and routing paths. `535c11c`, `4fc123d`, `12bf05e`, `9584bfe` correct invalidation, render-lock scope and Program Change status. See `c9cea69` and `42140ee` for rev31 verification and re-review. |
| PLAY, TIME and Phase 4 integration | `a8b3bca`, `6cfb489`, `c3d7d33` implement and exercise the integrated paths. `758305b`, `0e6856e`, `6ac5183`, `308e54c` cover capture, transport, Shift, monitor audio and live history. See `92ea7c9`, `d0339c5`, `0da72e7` and `397ba60` for verification. |
| WP 4.9 and cumulative rev35 | `e203c9f`, `31f7ae9` implement editing and display refinements. See `c514afa` for desktop and package evidence. |
| Rev36 LV2 loading and sequence storage | `5f81ad0` supersedes the sequence limits from `006b5fd` and scopes helper discovery to the selected bundle. See `8157ef3` for desktop, targeted Zero and deployment evidence and `49d8b43` for the rev36 owner verdicts. |
| WP 4.10 | `ea4110b` adds count-in and monitor modes, `1a92705` adds the SEQ and pane changes, `32d88d7` adds the ENG and AUTO choosers, and `e0e9db2` adds the native AMY panels and rev37 packaging revision. Router, canvas, host keyboard lifecycle, timeline, audio model, track workflow and rack checks passed. SDL covered both palettes for TIME, PLAY, external MIDI, native ENG and grouped LV2 ENG using amsynth, plus the repository FX fixtures. The WP 4.10 SDL sequence verified exact GATE deltas and clamping, MICRO independence, pitch-page endpoints, engine/FX/CC values and live native reset. The timed desktop rack operations had zero missed frames. Untouched ROM PCM matched rev36 byte-for-byte across all six patches. The physical Zero has samplv1 and MaBitcrush for the owner sequence. Rev38 (`244eda7`, corrected in `bd427bc`) adds continuous native ENG paging. Both SDL palettes passed engine-wide pager and neighboring-category assertions, with full forward and reverse traversal of 6W6, 8W8 and 9W9 and boundary and focus checks for Juno and DX-7. The native ENG saved-state regression and the canonical preview checks passed. |

### Phase 4 execution gates

**Starting from a package ID.** Read AGENTS.md, the status above, these shared gates and the numbered package. Together they are the implementation specification. Use the two canonical HTML files linked at the head of this plan: look up the named screen object for controls and softkeys, its draw routine for coordinates, and the navigation map’s physical-key tiles for modifier dispatch. Use the current checkout including verified predecessor commits. Implement the named package only. If a prerequisite or owner decision is outstanding, record its ID and impact here and complete any independent work within the package.

**Hardware handoff and approval.** At the end of the named package, update the implementation status above in the same roadmap. Record the package ID, implementation commit(s), automated and desktop results, ARM64 executable SHA-256, known regressions and the next package ID. Increment and build/deploy the matching Debian candidate per AGENTS.md using the cross-build procedure in 4.8; generate and stage all required project/WAV fixtures in the work-package folder per AGENTS.md. Give the owner a short reproducible device check using the package gate: starting project/track, physical key sequence, expected display and sound or MIDI result, and any equipment required. Record owner hardware verification and any failing step in the acceptance status section. A fresh session can then resume by ID. Stop at that boundary. Phase 4 sign-off requires the integrated 4.8 run as well as the individual results.

**Independent review by checkpoint ID.** Follow AGENTS.md and the assigned checkpoint's scope, acceptance criteria and verification gates. Review the applicable implementation changes and relevant architectural contracts. Use existing committed verification evidence to avoid duplicating investigations.

For integrated checkpoints, examine cross-subsystem behavior and independently execute the specified integrated regression checks. Reopen previously verified findings only when subsequent changes or new evidence invalidate them.

Distinguish missing evidence from demonstrated defects. Respect explicitly authorized owner deferrals without representing deferred checks as passed.

Update the authoritative status table and retain outstanding findings with their owning package. Reviewers must not implement corrections or expand requirements.

Corrective re-reviews are limited to outstanding findings, corrective diffs and affected regression coverage.

**Running the fixtures.** From repository root run named shell checks as `bash tests/check-NAME.sh`. For Python workflow checks pass `build/linux-x86-64/Debug/zeroacid` as the binary argument. Some older workflow drivers send pre-v2 shortcuts. If a driver fails at navigation, reproduce the same assertion through the canonical v2 bindings and update the driver for the affected path, preserving its data/audio assertions. The current SDL event injection example is `tests/host-sdl-quit-inject.c`; its two-theme runner is `bash tests/check-host-keyboard-lifecycle.sh "$PWD" build/linux-x86-64/Debug/zeroacid` (use an absolute executable path when running from another checkout). Use disposable projects, config and data directories for these checks.

Apply these contracts to **each** package in sequence. Start with `git status --short --branch`. Use `InputRouter::route/tick` for key ownership, semantic commands in `TrackViewModel::input`, and read-only display snapshots in the shared canvas. Keep scope, page, focus, picker and transient HUD state in the VM. Resolve selected stable track ID at command execution and validate the target after a modal, project change or undo. Handle missing/empty/partial pages without editing a different field. Discrete repeats must never reopen a picker or execute a destructive command twice. Use existing session mutation, revision and history paths exactly once per edit or continuous gesture. Opening, inspecting, cancelling or failing a picker must preserve sound and saved data. For destructive actions show operation, target, scope and losses with Esc CANCEL and Enter DO IT. Modal input stays exclusive except platform/emergency controls. For destructive actions, show operation, target, scope and losses with Esc CANCEL and Enter DO IT, except where an explicitly approved interaction contract permits immediate undoable editing.

For each package build the desktop simulator (`cmake --preset linux-x86-64`, `cmake --build --preset linux-x86-64-dbg`), exercise the named path through real app input, inspect both themes at native 320×170 and run the specified fixtures in addition to `bash tests/check-input-router.sh` and `bash tests/check-track-canvas.sh`. Add focused command-to-state and drawing assertions for the behavior being added. Repeat the named hands-on sequence on a matching ARM64 build using the physical letter, modifier and number rows. A gate passes when controls, audible/model results, undo/reload where applicable and render agree, and SEQ boot, ED/playing separation, instant Space and panic still work. Record build identity, input source, results and unavailable external equipment explicitly. Verify each coherent change, stage its changed paths with `git add --`, review staged diff/list and `git diff --cached --check`, commit with `git ci -m "<brief change comment>"` and report hashes. No publishing.

**Implementation landmarks.** The shared renderer actually shipped as `src/view/screens/track_canvas.cpp::draw_tracks` inside the editor screen. Inputs flow through `src/app/input_router.cpp` → `src/viewmodel/track_input.cpp`; snapshots come from `track_viewmodel.cpp` and `track_snapshot.cpp` into `track_view.h`. Extend that path. The filenames suggested in Parts 3–4 are organizational examples. Hardware Shift suppression, software Alt timing, Sym for text and long Esc to Home are established device decisions. There is no approved change of signal topology or key-layer ownership. Historical V1 performance fixtures are measurement references only.

**Interaction reconciliation.** Where the architecture summary differs, use the screen-specific JS records, drawing functions and physical key tiles. Both HTML sources identify ENG Learn as 6 (macro Learn is 5). The legacy ENG path sent 6 to FX. Package 4.1 corrected this for AMY and drums. FX page 1 uses a left list and right sliders. Page 3 has a navigation contract but no canvas drawing or dedicated softkey record; 4.5 supplies a proposed layout. PLAY has 19 melodic positions and at most 16 drum lanes. The Chromatic positions depend on the selected root as specified in §1.3 and 4.6. Static canvas examples are illustrative values; derive live labels, pitches and meter positions from state.

**Reusable physical setup.** Follow the SSH preflight and fixture staging procedures in AGENTS.md. Before a timed or hands-on run, verify the package and executable hashes, check for an active test or owner session, and use disposable HOME, XDG_CONFIG_HOME and XDG_DATA_HOME with installed assets. Put projects under the disposable `$XDG_DATA_HOME/zeroacid/tracks`. Record the build, audio route, MIDI endpoints, peripherals and first failure with expected and observed behavior. Restore the launcher and user session after profiling.

Generate fresh fixture copies in the assigned work-package directory. Use `MIDI.ztrack` for routing and PLAY, `TIME.ztrack` for the silence-first timing checks, `INTEGRATED.ztrack` for the mixed workflow, `MATCHED.ztrack` (v9) and `SAMPLE.wav` for comparisons, and `REFINE.ztrack` for WP 4.9. Use independent copies for replacement and destructive checks. Configure input and output endpoints for the test equipment. For comparisons with a fixed output, use the same `--midi-port` device ID on both runs.

```sh
python3 tests/check-phase4-workflow.py --owner-fixtures PATH
python3 tests/check-workflow-refinements.py --fixture PATH/REFINE.ztrack
```

See `397ba60` and `c514afa` for earlier staging and fixture hashes.

#### 4.1 ENG control surface for AMY and drums

From the accepted baseline implement a vertical slice through input, model and pixels. First enumerate engine controls using session descriptor/banks and actual kit voice metadata (including kit-wide controls); exclude insert addresses. Keep selected scope, in-scope page and focused parameter distinct from the encoder bank. Derive an eight-entry snapshot of real control indices, names, formatted values, normalized Base and effective positions using `control_base/value/normal/text`. Reuse the AUTO control mutation path (`PolyphonicSession::set_control`) and `control_adjust` for native ranges. Editing a stored Base must start at Base, never bake the playback tick into the project. Respect write-enable, override and resume semantics.

E opens cards, Tab alternates row-2 scope and cards. Z/C chooses adjacent scope, resetting page and card; in grid F/X moves one row, Z/C one column, clamped to real entries. 3/9 page across AMY and native drum scopes per WP 4.10. K/N coarse +/−10 (±12 for semitone controls per the standing owner decision) and M/B fine +/−1 descriptor steps. Use `eng_synth`, `eng_drum` and `drawSliderGrid`: x=6/162, y=round(37+28.5r), 152×26, two columns, four rows. Draw Base bar and separate live tick, patch/voice budget or selected kit/voice in context. Bind 4 ENG/KIT to engine/patch selection, 5 VCE to voice/capture or drum voice selection, 6 LRN to `learn_cc` for focused available control, 7 INT to confirmed scope factory reset, 8 RTE to FX (drum map destination once 4.5 lands). Use existing replacement/voice restrictions and release gates before engine replacement. Clear stale Learn on target loss. Shift auditions through the existing held-key path.

**AR4-A correction.** Restore native parameter identity across partial-page round trips and keep ENG snapshots read-only. Use E, C, 9, 3, B on default Bass: Cutoff changes 48→47 while Level stays 100 and Pan remains unchanged. Repeat in both palettes and save/reopen.

**Owner correction and retest.** On blank Bass, arm **6 LRN**, exit ENG with Q or Esc, send an unused CC on Bass's receive channel, then save. Neither the old target nor a newly selected track may acquire it. Repeat the exit via RTE and track change; preserve previously learned assignments. The owner called this key 5; the ENG screen records specify 6 and the macro page specifies 5. Exercise successful Learn on Bass, Chord and Drums before and after cancellation.

During a repeating pattern on each of 6W6, 8W8 and 9W9, change a clearly audible voice control mid-bar by keyboard and learned CC. Compare PCM on the next eligible render block or next hit for a trigger-latched parameter. Trace both sources through `set_control`, override evaluation and the kit setter. Confirm Base, live tick, automation resume and saved Base independently. Repeat one AMY and one LV2 control as comparisons.

While the pattern plays, edit Kick and Snare, cancel then confirm the Kick factory reset. Ctrl+Z must restore Kick while Snare, transport position, editing/playing pattern identities, held notes and automation continue. Test redo and a single Base edit. Use a scoped live history operation for supported control edits. Keep structural rebuilds and unfinished takes under existing guards. In 4 ENG/PLG and 5 VCE, allow Space to stop or restart playback without selecting a row. Keep confirmations exclusive. In mono SEQ select PITCH and verify K/N moves ±12 semitones and B/M moves −1/+1, including MIDI bounds. Save/reopen and repeat the existing 4.1 gates.

Gate: AMY mono/poly and small plus large Schwung kits. Reach first/last real parameter, verify unused cells inert, page without changing values, alter cutoff while automation plays and compare Base/tick before/after resume. Learn CC, reset/cancel/undo and save/reopen. Test all five physical labels and hold/release F under Shift. Run parameter-card and polyphonic-engine checks alongside the shared gates.

Use `InstrumentDescriptor` in `src/instrument/catalog.h`. A kit-wide parameter has voice 0; a voice-specific parameter identifies its voice by MIDI note. Join to `InstrumentVoice::note`, retain descriptor ordering and filter with `control_available`. Reconcile scope and selection in `TrackViewModel::select`, after replacement and after history restore. In `track_input.cpp` handle native ENG before the generic property/page fallbacks. Preserve other track types until their own packages. For 4 ENG/KIT offer the installed native choices using `change_track_patch/change_track_type`; the current `Browser::Assign` lists LV2 only. For 5 VCE reuse `set_voice_mode`, `lab_change_voices` and `capture_mode`; show the actual resource counts from `lab_voices/lab_oscillators`. Use `ask` and `reset_parameters` for 7 INT: reset the selected scope’s available Base controls in a single history operation and preserve authored automation and CC assignments. Verify an adjacent voice’s Base is unchanged.


**Reusable 4.1 owner procedure (retained for regressions, not an outstanding retest).** Use a disposable default project, installed kits, physical keyboard, MIDI controller and usual audio route. On Bass, verify 5 VCE mono/poly and voice count, partial Pan page and return to Cutoff, Shift+F note release, Base/effective automation override and resume, 6 LRN with CC assignment/cancellation, cancelled patch replacement, then save/reopen. On Drums, edit Kick and Snare separately, cancel/confirm scoped reset and undo; select 9W9, browse voice/Kit scopes and audition. Check both palettes and instant Space/panic. Use the explicit correction checks above for Learn, live history, mid-bar edits and mono pitch direction. Verify only the intended stored controls change.

#### 4.2 ENG LV2 instruments and assets

After 4.1 adapt the same cards and focus to `eng_lv2`. Enumerate instrument catalog only, group real input ports by metadata, stable ungrouped fallback in descriptor order. Preserve symbol identity across paging; format enum, toggle, integer and logarithmic controls from metadata. Row 2 displays plugin name, health, group and actual page count. 4 PLG selects by URI (F/X browse, Enter choose, Esc return); confirm replacement before mutating. 5 VCE sets voice/capture, 6 LRN learns selected port, 7 SMP and Enter on the asset card open the sample path prompt for supported plugins; expose every port even when an asset card occupies a cell. 8 INT confirms reset/retry. Unsupported sample selection shows reason.

**AR4-A correction verified in `295d1d9`.** The following regression requirements cover the external MIDI path at LV2 replacement, reset/retry and staged sample publication. Retest through `PolyphonicSession::midi` with a complete note-on queued before handoff, an unrelated track sharing the input, and a fresh same-pitch attack/release afterward. Preserve input ordering and parser continuity. Retain the passing queued-key and registered-source checks. The focused-port notice finding remains deferred as non-blocking. For both ENG correction packages, verify each coherent change, stage its changed paths with `git add --`, commit with `git ci -m "<brief change comment>"` and report the commit hashes.

**Owner follow-up and retest.** From an installed LV2 synth, expose a route back to the existing internal engine/kit picker. Exercise LV2 → AMY and LV2 → drums, cancellation before mutation, selected patch/kit, preserved compatible notes and identity, explicit loss disclosure, undo and reopen. Use the stopped transport path permitted by the owner; recheck Space within PLG/VCE and the three held-note handoffs. Retain the original sequence for regression checks.

For SO-404 Bass (`urn:50m30n3:plugins:SO-404`), prior desktop evidence in `42140ee` showed matching direct-host and ZeroAcid PCM. MIDI Commands mode responded to CC7 and Control Ports mode responded to the Volume port. Relative loudness on the physical bundle remains unresolved. If revisiting this finding, reproduce the reported loud output and inert controls at low monitoring level. Inventory the actual bundle, advertised writable ports, ranges and defaults. Compare a repeatable note and CC/ENG edits in another LV2 host on the same version against ZeroAcid PCM peak, clipping and parameter response. If the host misroutes a port or applies wrong gain, correct 4.2 and retest another synth and sampler. If the plugin exposes no applicable input or exhibits the same behavior in the reference host, record the limitation and truthful UI presentation. Plugin-specific gain policy requires owner approval before changing host defaults.

Reuse `PolyphonicSession::replace_plugin/reset_plugin_state/plugin_sample/save_plugin_states`, `Prompt::Sample`, LV2 probe, worker and state:path handling. Show pending until completion; prevent overlapping mutations; preserve recoverable stored state on missing plugin, invalid WAV, failed probe or oversized asset. Keep 8 MiB/instance and 32 MiB/project bounds and existing temporary-directory ownership. Gate: run check-lv2-workflow.py against the simulator, select an installed synth, edit/learn a port, load a WAV into samplv1, save and reopen without the source WAV; compare playback, failed load and missing-plugin recovery. Repeat picker, audition and reload on Zero against its installed inventory.

Start with `TrackViewModel::browser_action` and `snapshot` in `src/viewmodel/track_viewmodel.cpp` and the session methods in `src/model/polyphonic/session.cpp`. Keep only selection and display text in the view; the existing host in `src/instrument/lv2_host.cpp` owns instances, state mapping and worker processing. On replacement/cancel, assert project owner ID and pattern IDs survive. Run the sampler case explicitly with `python3 tests/check-lv2-workflow.py build/linux-x86-64/Debug/zeroacid --sampler`; inspect the reopened project and audition the embedded sample.


**Reusable 4.2 owner procedure (retained for regressions, not an outstanding retest).** On disposable Bass, author a note, open E, 4 PLG, browse LV2 synths and cancel/confirm replacement. Verify the compatible note and pattern identity, grouped ports, voice/capture control, Learn and cancelled/confirmed reset with undo. Select samplv1, use 7 SMP or ASSET to embed a valid WAV under 8 MiB, audition, try invalid input, save and reopen after moving the source aside. Verify unavailable-plugin retry preserves state, both palettes, and separate ED/playing patterns. Repeat native replacement with an authored automation point for AMY and drums: show automation loss (and incompatible note loss for drum conversion), Esc preserves data, DO IT applies only advertised loss, undo restores and save/reopen is consistent. Exercise held keyboard/MIDI notes across replacement, reset and sample publication; unrelated tracks retain their attacks/releases. Recheck SO-404 Control Ports behavior at low monitoring level if affected.

**Rev36 LV2 host contract.** The parent retains full discovery and passes the resolved bundle URI to the isolated host and probe. Helpers describe only the selected plugin, preserving process isolation and the 3 s startup deadline. Failed confirmed assignments show the preparation error and preserve the original track. Each event sequence uses its own declared capacity with a 32 KiB floor and 8-byte alignment. Input forging and output headers use the corresponding capacity. The host preallocates during instance preparation, with 64 MiB combined sequence storage per plugin and 96 MiB across live and staged instances, including isolated DSP reservations. Re-review asymmetric capacities, over-limit rejection and failure atomicity in ENG and the rack.

#### AR4-A · Instrument editing before insert controls

- **Entry evidence.** Review the 4.1 and 4.2 commits, native/LV2 package results and owner checks for the identified ARM64 builds. This is the point where FX begins reusing the ENG control surface.
- **Scope.** Trace a native drum control and a grouped LV2 port through router, VM, descriptor lookup, session edit, history and canvas. Follow samplv1 replacement, failure and reload through the host and project reader.
- **Acceptance.** The focused parameter survives paging by identity. Automation can move the effective tick independently of Base; an edit, reset or undo touches precisely its advertised scope. Learn and held-note releases follow their owning track. Renderer snapshots are read-only. Sample loading and plugin discovery introduce no allocation or blocking in audio callbacks.
- **Regression coverage.** Run the router, track-canvas, parameter-card and polyphonic-engine checks and the 4.2 sampler workflow. During playback inspect a different editing pattern, change an ENG Base, resume automation and reopen the project with the source WAV absent. Check notes, assignments and embedded sample playback.
- **Proceed.** Targeted independent review of the latest affected LV2 contracts remains pending. Record any failed identity, undo or asset round trip against its owning ENG package.

#### 4.3 ROUTE/FX page 1

After 4.1–2 wire R to page 1, 3/9 to adjacent hub page, Tab left/right. Use `fx_slots/drawFxSlots`: slots at (6,38+28i), 124×25, pane (134,38) 180×109, three visible sliders at (139,57+29i), 170×25. Row 2 follows IN → four slots → MIX. F/X selects slot or scrolls through all available parameters; B/M and N/K edit selected slider using session native adjustment. 4 BYP toggles selected occupied slot. 5 LOD lists seven internal effects and discovered effect URIs with INT/LV2 labels and unavailable reasons. Enter loads, Esc restores focus. 6 MOV previews F/X destination, Enter commits, Esc cancels. 7 INT confirms factory parameter reset; 8 REM confirms removal including affected bindings/automation. External MIDI shows routing-only explanation and retains paging.

Call `session_fx.cpp` methods `set_fx_slot/bypass_fx_slot/move_fx_slot/fx_slot_parameter/capture_fx_state`; retain address remapping, state and history across move and undo. Prepare/probe outside rendering; failed load leaves prior slot intact. Keep AMY pre-pan, drum/plugin pre-mix and lazy/tail bypass as shipped. Gate: run check-track-fx.sh and check-lv2-effects.sh, load internal + LV2, bind automation, move during playback, reset/remove/cancel/undo, compare heard sequence and saved/reopened order. Repeat on device with installed supported FX, empty slots and MIDI track.

Bind the left selection to a physical slot 0–3. Recompute the right-side display indices after every load, removal, reorder and history restore using `PolyphonicSession::control_index/control_address` in `src/model/polyphonic/session_fx.cpp`. Use `src/instrument/track_fx.h` descriptors and `lv2_effects()` for browser entries. Losing or cancelling a destination restores the original slot focus. In `tests/track-fx.cpp` cover the same bound parameter before and after moving its slot, including the undo round trip. A bypassed slot retains its stored values.

**Rack staging and timing contract.** Stage rack loads and capture LV2 State for live edits and project saves outside the render lock. Validate project identity and revision before publishing, and retire the old rack outside the lock. Preserve the active rack on failure. Attribute render misses to individual rack operations during sustained playback. Compare idle, load, replace, move and reopen on the same build. Bound render exclusion during slow discovery, state capture and instance setup, and repeat the existing owner playback check.

**Reusable 4.3 device procedure.** Use Bass, a repeating pattern, an empty rack, installed LV2 effects and an external MIDI track. Use the shared physical setup.

1. Confirm SEQ boot. Press R, then 5, and browse with F/X. Check the INT/LV2 labels and any unavailable reason. Enter to load Drive in slot 1, then use X and 5 to load a supported LV2 effect in slot 2. Open and cancel the picker in the occupied slot. Check that focus, sound and values are preserved. Use Tab, F/X and B/M or N/K to scroll and adjust the right pane. During playback, toggle 4 and listen for bypass while checking that Base values are preserved.
2. Stop with Space. In AUTO on Bass, cycle with F/X or 4 PRM to `S1 Drive` and press M at step 1 to author a value different from Base. Return with R and start playback. With left-pane focus on slot 1, press 6, X, X, then Esc. Check that slot 1 stays selected and the signal order and sound stay the same. Repeat and press Enter. Check that Drive is in slot 3, the automation still changes Drive, and the sequence continues. Stop, undo with Ctrl+Z and redo with Ctrl+Y. Replay after each history action to check rack order, Base and automation.
3. Stop playback. Try 7 INT and 8 REM with Esc, then execute each separately with Enter on slot 3. Check factory Base after reset, and check that removal identifies the slot and the affected bindings and automation. Verify that confirmation keys affect only the dialog. Undo the removal, save with Ctrl+S, reopen with Ctrl+O and 4, and replay to compare order, values and sound. Check an empty slot and the external MIDI routing-only display, then use 9/3 to page the hub and Ctrl+Esc to check panic.

#### 4.4 ROUTE/FX page 2

After 4.3 use `fx_macros/drawFxMacros` and 4.1 grid geometry, M1..M8 row-major, label Q/A through I/K, resolved target/value and CC; show receive channel/thru. F/Z/X/C focus, B/M or N/K preview by editing the resolved control. 4 TGT or Enter opens engine/FX target list with stable slot and parameter, 5 LRN arms receive-channel Learn, 6 CLR removes selected binding/CC, 7 8EN steps the existing encoder bank, 8 DEF restores engine defaults with confirmation. Esc leaves target unchanged. Display unmapped/missing distinctly; learning with no target is inert.

Use `MacroBinding`, `set_macro_binding/macro_control`, Alt Macro dispatch, `select_encoder_track/encoder_frame` and session Learn. Auto resolves a default; implement explicit Unmapped if required for CLR, preserving old Auto values when reading v6–9. Keep device enable/port in Setup. CC learning targets the resolved control; disambiguate shared targets and disclose affected CC on clear. Respect reserved CC64 and 120–127. Test encoder seeded first frame, track switch, eight independent bindings, empty target, undo/defaults, FX move/remove and round trip. Gate on simulator with synthetic MIDI/encoder frames then real Zero Grove I2C1 0x41 and MIDI CC changing the same audible target as Alt; verify one undo per continuous gesture.

Implement in order: resolve target, bind/clear/default, route Learn, then compare Alt and encoder edits. The baseline `PolyphonicSession::learn_cc/control_cc/midi_cc` in `session.cpp` resolves engine controls only. Extend binding storage and incoming dispatch for FX targets, using slot plus parameter identity; test CC after move, replacement and reload. Update validation and serialization together in `track_project.cpp/track_file.cpp` for new binding values. Drive Alt through `TrackViewModel::performance`, encoder changes through `encoder_frame`; compare the resolved target’s Base, effective value and history after both inputs.

**Binding and file compatibility.** TRACKS 10 introduced explicit Unmapped and per-control FX CC assignments. Defaults restore the engine bank’s automatic bindings and retain per-control CC assignments. On insert removal or replacement, leave affected macros Unmapped and retain Learn on surviving targets. Exercise Alt and encoder input immediately afterward, after undo and after reload. Verify unrelated CC and automation survive.

**Reusable 4.4 device procedure.** In SETUP enable a connected MIDI input and, for the deferred Grove check, the Unit 8Encoder on I2C1 at `0x41` with external Grove power and `/dev/i2c-1`. Save and apply with Ctrl+S.

1. From SEQ, start with a repeating Bass pattern and an empty rack. Press **R, 5, Enter** to load Drive Saturator into slot 1, then **9** for the macro page. Confirm PG 2/3, the receive channel and thru, and M1–M8 with their physical key pairs. With M1 focused, press **4**, use **F/X** to browse or **Z/C** to page to **S1 Drive**, and press Enter. Reopen with Enter and cancel with Esc. Check that the binding and sound survive cancellation.
2. Press **5**, send an unused CC such as 74 on the displayed receive channel and check the CC badge. During playback, use **B/M**, hold **Alt+Q/A**, turn Grove knob 1, and send the learned CC again. All four inputs should change Drive's value and sound. Switch tracks with **1/2** and check that Grove follows the selected track with no initial jump. On a drum kit with multiple banks, press **7** and check that Auto targets update to the displayed bank. Stop and use one Ctrl+Z after an isolated continuous Alt or encoder gesture, then Ctrl+Y, checking that the value and sound return on replay.
3. With Bass selected, press **3, 6, X, X, Enter** from the macro page to move slot 1 to slot 3. Return with **9**. Check **S3 Drive** and CC 74, then save with Ctrl+S and reopen with Ctrl+O and **4**. Replay and turn the CC to verify the same audible target. Stop, press **R, 9, C, 4**, and select **S3 Drive** for M2. Focus M1 with **Z** and press **6**. Check the confirmation identifies the shared CC, cancel once, then confirm and check **Unmapped** on M1 and the removed CC on M2. Try **5** on the unmapped card. Undo and check both bindings and the original CC. Press **8**, cancel once, then confirm and undo. Check the defaults and custom bindings respectively. On page 1, select slot 3 with **F/X** and verify **8 REM** names the affected CC and that undo restores it. Check instant Space and Ctrl+Esc. Report the candidate hash, endpoint, Grove and audio equipment, and any failing step.

#### 4.5 External MIDI ENG and ROUTE/FX page 3

After 4.4 share one field implementation across `eng_midi` and the hub. ENG cards in canonical order: port/send channel/program/sync over four configurable CC sliders. 4 PRT cycles endpoint, 5 CHN selects receive/send/thru, 6 CC# assigns focused CC number, 7 SNC cycles Off/Clock/Clock+Transport, 8 RTE opens page 3. Enter cycles discrete setting or sends displayed program. Use `change_channel/change_output/change_program/change_output_cc` and existing global sync/device ownership. PC display 1–128 maps to wire 0–127; receive/send 1–16. Preserve disconnected endpoint selection and suppress self-echo.

Proposed page 3 uses row 2 for route summary, routing cards in the same grid, Tab switches to pad map on drums. Display 16 cells in two physical rows of eight (x=4+39c, y=40/94, 37×48), Q..I above A..K, lane name, input/output notes. F/X vertical, Z/C horizontal, B/M fine and N/K coarse bounded to 0–127. Proposed softkeys 4 PRT, 5 CHN, 6 THR, 7 SNC, 8 IN/OUT in pad focus or CC# in routing focus. Missing kit lanes stay disabled. 3/9 always page the hub. Restore focus on Tab. Enforce kit mapping validity; reject ambiguous input duplicates without partial changes.

`TrackPart::drum_input` stores zero=kit default, otherwise pitch+1. Add independent output mapping at MIDI emission only, with matching note-off ownership across edits; keep authored pitches and internal kit playback intact. Extend versioned reader/writer and history for new project data, default existing projects to original routing; agree outbound port policy before enabling this path. Test old fixtures and both mapping directions including pitch 0/127, monitor off still recording, channel changes during held/sustained notes, clock/SPP and disconnect. Gate: check-external-core.sh, check-external-midi.py, MIDI capture loop with external track plus drum pad input/output, reload and verify on physical Zero.

**4.5 owner routing decision, 2026-12-11.** Each drum track can opt into a destination and send channel, with the destination disconnected by default. Both sequenced and live hits mirror to that output. Live includes the keyboard and incoming MIDI from a different endpoint. A hit received on the same endpoint still plays the local kit and is excluded from the mirror.

Implement shared routing fields first, then inbound pad mapping, then outbound mapping. Use `src/model/polyphonic/midi_route.{h,c}`, `session.cpp` and `docs/external-io.md` for packet ordering, endpoint lifetime and sustain. Use the pseudo-terminal MIDI fixture on desktop. Verify the selected destination receives the mapped Note On and matching Note Off when the mapping changes between press and release. Repeat with a real endpoint at the owner gate.

**Routing compatibility.** TRACKS 11 stores the drum destination, send channel and independent output map. Earlier files retain their original input maps and start with drum output disconnected. Changing the output port or channel releases held notes to the original destination. Program Change reports OUTPUT UNAVAILABLE for a missing endpoint and PROGRAM QUEUED after enqueue. Retest Enter on Program with the saved endpoint absent and then connected. For all checkpoint corrections, verify each coherent change, stage its changed paths with `git add --`, commit with `git ci -m "<brief change comment>"`, and report the commit hashes.

**Reusable 4.5 device procedure.** Open the shared MIDI fixture with a USB MIDI source and separate output monitor or synth.

1. In **U SETUP**, choose the connected MIDI input and save with Ctrl+S. Open **MIDI** using Ctrl+O, **4**, MIDI, Enter. From Bass, press **2, 2, E** for External. With **4 PRT** pick the MIDI monitor. Press **5 CHN, M** to set Send CH5, then **X, Z, M, Enter** to send Program 1. The monitor should see `C4 00`. Press **X, 6, K, Enter, K** to assign CC11 and send its value on channel 5. Press **8 RTE** to see the same values on PG 3/3. Use **3, 3, 9, 9** to check both other pages and return.
2. Use **6 THR** to turn monitoring on. From the controller send and sustain a note on receive channel 4, then release its key. Toggle **6 THR** off and check the original send-channel Note Off. Repeat while changing the receive and then send channel with **5 CHN** and **M**. With Thru off, hold **0** to arm a take, use Space and play a note on the displayed receive channel. It should be silent during capture and appear in the pattern and on MIDI output on the following cycle. Stop with Space and save.
3. From External press **1, E, 8** for the 6W6 pad map. Check Q–I disabled and Kick focused on **A**, with I65 and O36. **M** changes I65 to I66. Send MIDI pitch 66 on channel 10 and listen for the local kick. **4 PRT** enables an output destination. Use **5 CHN, M** to set drum Send CH2. Press **Tab, 8** to edit output while keeping Kick selected. Hold Shift+A or a MIDI note on channel 10 at pitch 66. Press **M** while it sounds, then release. The monitor should see the original Note Off for pitch 36 on channel 2. The next hit and the sequenced kick should use pitch 37 on the wire and still sound as Kick locally. Check Tab restores each pane's focus. Save, reopen and repeat the input and output checks.
4. On External ENG press **7 SNC** twice from Off, then Space. Check Start and regular clock, then Stop when Space stops playback. In Song, use **S, 6, C, Enter** from section 1 to start section 2. Expect SPP 16 and Continue. Press Ctrl+Esc and check releases and Stop. Unplug the destination while stopped, check it remains selected with **PORT MISSING**, and reconnect it. If testing with one bidirectional endpoint, select it as both input and output and verify incoming hits do not echo. Report the candidate SHA-256, endpoint names and any failing step.

#### AR4-B · Signal path and control routing

- **Entry evidence.** Use the WP 4.3–4.5 commits and verification references, the WP 4.5 routing decision and the AR4-A disposition in the status table.
- **Scope.** Trace one insert from slot configuration to AMY pre-pan and drum/LV2 pre-mix rendering. Trace one FX parameter through automation, macro resolution, Alt, Grove, learned CC, slot move, undo and file reload. Trace a remapped pad from input to its approved output and matching release.
- **Acceptance.** All control sources address the intended parameter after reorder; removal and replacement invalidate exactly the documented bindings. Bypass preserves state, failure preserves the previous rack, and callback changes preserve real-time constraints. External MIDI stays outside audio inserts. Older projects retain their routing defaults, and remapping a sounding pad releases the original destination.
- **Regression coverage.** Run track-FX, LV2-effects, external-core, external-MIDI and track-timeline checks. Exercise a bound slot move with active automation, undo and save/reopen. Load a pre-extension project and compare its notes, routing and bindings. Compare emitted MIDI bytes before and after a channel or pad-map change with a note held. Verify the owner exercised a physical encoder and MIDI endpoint when the owner-deferred Grove check resumes.
- **Proceed.** Retain verified findings; review the affected rev36 LV2 rack contracts, honor the Grove deferral and resolve any remaining mandatory evidence in the current status table. A wrong control destination or missing Note Off blocks checkpoint closure.

#### 4.6 PLAY and shared musical key map

After 4.4–5 introduce one physical-key-to-note/pad lookup used by router dispatch, VM and labels. Keep token separate from pitch and lane, size both router and VM held collections for all keys. In PLAY consume O/P/L even for kits lacking these pads. Use descriptor voices for drums with A–K = 1–8 and Q–I = 9–16. Chromatic uses the same starting register on both rows with silent gaps between sharps, as specified in §1.3. In scale modes, advance to the next scale degree on every key from A through L, then Q through P. Display the resulting pitches with the selected root and octave. Reject out-of-MIDI-range notes and preserve release ownership when pitches coincide.

Use `drawPlay` with aligned ortholinear key columns. Draw eight 36×20 meters from (6,37), step 39, 29×39 upper keys from (6,64) and 29×41 lower keys from (6,108), both with step 31. Drums use eight 37×39 pads per row at x=4+39c, y=64/108 below the meters. Row 2 shows scale/root/velocity/sounding chord. 3/9 adjusts octave. 4 SCL cycles Chromatic, all seven diatonic modes, both pentatonic and blues scales, harmonic minor and ascending melodic minor. 5 ROT cycles 12 roots, 6 HLD toggles latch (retain released gates until unlatch/exit/reset), 7 VEL adjusts velocity and 8 MCR toggles meters/full labels. Tab targets controls/keys and Esc returns to SEQ. Separate latch from SEQ chord-stack. Reuse `TrackViewModel::note/release`, live DUB/TAKE and panic. Shift thumb controls remain those in §1.3. Pitch changes must never redirect a release. Keep preview out of ED unless existing record/step-entry rules apply.

Gate: table-test every physical key for melodic and drums in PLAY and Shift, scale/root/octave boundaries, duplicate pitches, latch and panic, modifier-up before key-up, track change and focus loss. On simulator and Zero hear real AMY, LV2, MIDI and kit playback; verify captured pitch/velocity/duration, inactive ED silence, Esc exit and 0 short/hold during performance.

Start at `src/app/input_router.cpp::music_key` and the physical token arrays in `input_router.h` and `track_viewmodel.h`; implement lookup and release tests first. Then update `TrackViewModel::note/release/release_all` and snapshot/renderer together. Use `PolyphonicSession::keys_for_track` to keep the stable track owner. Check one sustained note across octave, root and track changes, and two different physical keys sounding the same pitch with independent releases.

**Established capture and PLAY behavior.** PLAY settings are session-local. C Chromatic starts at octave 3. 7 VEL cycles 64, 80, 95, 112 and 127 from the effective value. On the focused strip, Z/C selects and Enter invokes. HLD releases on unlatch, exit, focus reset or panic. Pressing a latched key again releases its old gate before starting the newly mapped note. Keyboard and MIDI share capture. DUB uses fixed gates and requires the editing pattern to be sounding. TAKE retains held duration, previews captured notes and publishes the replacement for its first replay. If staging is still pending at the loop boundary, the scheduler waits there. Continuous automatable ENG edits during capture interpolate nearby values and round native values to stored resolution. Learned MIDI CC and discrete controls retain their event behavior. TAKE pre-roll preserves Base values.

**Reusable 4.6 device procedure.** Use the shared MIDI fixture with physical keys, a USB output monitor and installed synthv1.

1. From Bass, press **L**. At C Chromatic, play **A S D F G H J** for C–B and **W E T Y U** for the five sharps. **Q R I** should stay silent and blank on screen. Press **5** for C♯ and check **Q** plays the root and **A** plays D. Press **5** again for D and check **E** is silent and **R** plays F♯. Press **4** for Minor, then play **K L Q W** in order. The labels and sound should ascend through the row boundary. Cycle through the two pentatonic and blues choices, try **3/9**, and check the shared map with Shift after **Esc** returns to SEQ. Compare both palettes.
2. Restart to restore C Chromatic at octave 3 and reopen the fixture. Select External with **2 2** from Bass and choose the connected MIDI destination in **E, 4**. Press **L** and hold **S**. Press **5** once and hold **A**. Both keys own pitch 50. The monitor should see the final Note Off only after both keys release. Hold another key while changing the octave, root and track. Release it and verify the original channel and pitch. Check Shift-up before note-up, **6 HLD** on/off, Esc and Ctrl+Esc. On the 6W6 track only **A–K** should sound. **Q–I** and **O/P/L** stay silent, and **8 MCR** shows the kit voice names.
3. While stopped on External A1, the empty launch pattern, hold **0** to arm TAKE. Press Space and hold then release a note. After the loop publishes, stop and save. Check the played pitch, velocity and duration in the saved pattern. Tap **0** during playback and play another note to verify DUB. Select a different editing pattern with PAT while the existing one plays, return to PLAY and verify the inactive pattern remains silent and unchanged. On Bass, test AMY, then use **E, 4** to assign an installed synthv1 instance to the disposable track and repeat PLAY. Report the executable hash, plugins, MIDI equipment, and any first failing action with its expected and observed result.

#### 4.7 TIME drawer and performance/navigation overlays

After 4.6 complete existing `track_canvas.cpp::hud`, `TrackView::time_fields`, VM `time_underlay_`, `performance` and router states. TIME opens over current body, Esc/W restores underlay and focus. Use `drawTimeDrawer` geometry and six selectable fields, F/X rows, Z/C columns, B/M fine and N/K coarse. Bind song BPM/swing, track swing including inherit, actual metro, count-in and launch quantize; display selected field instead of a fixed first highlight. 4 TAP, 5 MTR, 6 CNT, 7 QNT, 8 MODE. Drive audible click and actual arm delay from displayed mode, preserve transport guard and immediate Space. Verify off/record/on click, off/1/2-bar count-in, IMM/BEAT/BAR launches.

**Owner regression cases for 4.7.** On W from mono SEQ and ENG, move the focus through all six fields and compare the visible footer to the action actually executed. K/N increase/decrease by the documented coarse step. Edit song swing and track swing, including Inherit, and verify resulting event timing. Toggle MTR and capture an audible click at beat boundaries in each enabled mode; verify silence when off. Exercise CNT and QNT independently, immediate Space and underlay restoration. Use `time.softkeys` in the navigation map and `drawTimeDrawer` in the layout studio as the two references.

Use `drawShiftHud/drawAltHud/drawGoOverlay` above the same softkey bar (x=2, width=316, y=120/114/118 respectively); modal always wins. Route Shift number events as follows: 1/2 track, 3/9 page, 4 scale, 5 root, 6 chord-stack, 7 step+, 8 velocity, 0 DUB/TAKE, including shifted evdev symbols. Alt number row has conflicting illustrative footer actions: retain the physical key map 1–8 banked mutes or pattern queues, 9 unmute; show matching track/queue targets. Keep §1.3 Alt+Enter/Backspace, B/N/M, Z–V, O/P/L and timed momentary restoration. Ignore held mute repeats (must not enqueue patterns); verify Shift-solo on pads. G expands row 2, shows live buffer and destination, G G last screen; retain router disambiguation of track digits 3/9 versus place-bank prefixes. Direct G+4..8 collides with numeric track entry; preserve track entry and advertise the place-bank prefix. Exercise scope aliases in navigation tiles (A select all, Q quantize, R rotate, digits select beat) alongside existing verbs; scope must never steal musical notes. Changes to accepted home workflows require a reproducer and targeted regression check.

Gate: timestamped router tests at Alt tap/lock/momentary, 450 ms record and 700 ms quit boundaries; test real physical Shift latch/lock/Esc, Fn system controls and Ctrl+Esc inside every overlay. Capture snapshot, change mutes/macros, snap back then undo once during playback. Compare effective state, not just HUD strings. Recheck underlay restore from ENG, FX and each home screen.

First reconcile displayed fields with commands in `track_input.cpp::softkey/property/input`, then supply live values through `TrackViewModel::snapshot`, then update HUD and footer together. Test `InputRouter::route/tick` in `tests/input-router.cpp` for each changed event and its release. In `track_input.cpp::performance`, compare full capture/recall/undo state after a macro and mute gesture. Use the count-in actually passed to the take arming path in `track_viewmodel.cpp` and verify click and first recorded onset against the transport clock. A displayed count or click toggle alone cannot pass this gate.

**Count-in retest.** Use the WP 4.10 DUB and TAKE procedure for the rev37 corrections to the owner-reported issues.

**Established timing and history behavior.** BPM and swing use 1-unit fine and 10-unit coarse steps. Track swing reaches INH below explicit 50%. The unswung monitor click accents bar starts. REC clicks while capture is armed and transport runs, including counted TAKE. ON clicks throughout playback. Ctrl+R uses the pre-click master. A stopped counted TAKE keeps cursors stationary and scheduled notes silent until step 1 at the boundary. A counted TAKE armed while playing counts from the next beat. OFF retains the existing uncounted TAKE boundary. Space works in non-confirming overlays and restarts a finished arrangement during its tail. Esc suppresses Shift until the hardware releases it. The driver owns the Shift LED. Snap-Back and live undo/redo preserve playback position, active patterns and valid queues, with stopped boundaries for structural replacement and guards for unfinished takes.

**Reusable 4.7 device procedure.** Open the shared TIME fixture with the physical keyboard and usual audio route. Use the count-in checks under WP 4.10 for the rev37 DUB and TAKE retest.

1. From Bass mono SEQ open **W**. Move focus with **F/X** and **Z/C** through every field. Check **4 TAP**, **5 MTR**, **6 CNT**, **7 QNT** and **8 MODE**. Check **K/N** raises and lowers BPM by 10 and **B/M** changes it by one. Adjust both swing fields and return track swing to **INH** with **B** below 50%. Use a note on the second sixteenth of a beat to hear the difference. Close with **W** and reopen from **E** with a parameter focused, then from **R** on another page. **Esc** should restore each body and focus. Repeat in both palettes.
2. On the empty Bass pattern, press Space with MTR OFF and hear silence. Cycle to REC, tap **0** on and off during playback, then cycle to ON. Hear a beat click in REC while armed and in ON during all playback, with a higher click at each bar start. Check that 8 MODE refuses a change while running and Space stops immediately. From stop, set CNT to OFF, 1 BAR and 2 BARS in separate takes. Hold **0** to arm and press Space. In counted takes, play one pitch during the count and a different pitch just after the first or second bar. Stop after the recording cycle and save. The saved take should contain the second pitch with its held duration. For replacement, try Esc CANCEL once and Enter DO IT once.
3. In **P**, use **4 NEW** to make a second Bass pattern. Put distinguishable notes on the first beat of each. During playback set **7 QNT** to IMM, BEAT and BAR in turn, and queue with **G P 2 Enter**. Check the start against the beat clicks and verify ED stays put. On a playing pattern, **Alt+Enter** captures, **Alt+Q** raises the fixture's cutoff macro and **Alt+2** mutes track 2. **Alt+Backspace** restores them and one **Ctrl+Z** brings back both changes while playback continues. Compare the effective cutoff and the mute.
4. Use actual Shift hold, latch and lock with **1/2**, **3/9**, **4–8** and short/held **0**. Esc suppresses locked Shift until the hardware release. On Drums, try Alt mute taps and a held **Alt+Shift+F** solo, then release and verify the prior mask. Hold an Alt number in queue mode and verify one launch. Check **G 2 Enter**, **G 3 5** and **G G**, then **V, 1/2, A, Q/R** with Shift notes still playable. Exercise Fn brightness or volume and Ctrl+Esc in TIME, Shift, Alt, GO and a confirmation. Check Space in non-confirming overlays and immediately after a one-shot song. On the blank TIME arrangement, record with MTR ON and verify the audible monitor click is absent from the finalized WAV. Record the candidate hash, audio route, equipment and the first mismatch if any.

#### 4.8 Integrated Phase 4 acceptance

Depends on 4.1–7. Use a disposable mixed project with mono/poly AMY, Schwung, samplv1, external MIDI, internal and LV2 inserts, macros and two distinct playing/editing patterns. Run the preceding gates together plus check-track-timeline.sh, check-polyphonic-engine.sh, check-track-workflow.py and host keyboard lifecycle checks. Exercise SEQ → ENG → FX pages 1–3 → PLAY → TIME → previous screen during playback, assign/learn, record, undo/redo, snapshot/snap-back, save/reload and replay. Compare data, emitted MIDI, audio and both theme captures; include missing plugin/endpoint and older file versions. Review render callbacks for new locks, allocations, filesystem or plugin discovery work.

Build `cmake --preset cp0-cross` and `cmake --build --preset cp0-cross-rel` using docs/rev12-build.md. Check ELF aarch64, hash candidate, probe per AGENTS.md, check active tests and run under rev with disposable project/config. Compare accepted and candidate builds on the same scene/device/route at 44.1 kHz/256 frames: idle, busy playback, held chords, continuous FX edits, sample load and recording. Capture producer times against 5.805 ms quantum, underruns, CPU, memory, lost releases and recording continuity using docs/performance-baseline.md procedures. Identify startup separately from steady playback; investigate newly reproducible regressions against baseline. Restore user session. Phase 4 closes only with mandatory paths verified on desktop and hardware and blocking regressions resolved. Phase 5 then owns global screens, packaging and final sign-off. Defer cosmetic polish and unrelated tuning.

**Matched rack-operation regression (Imp).** Preserve the slow fixture comparison from `dff68b4` and the rev31 `12bf05e` reference. Measure steady playback, first discovery, built-in and LV2 load, successful/failed replacement, move, save and reopen with matched scene, effect URI, cadence and audio route. Compare missed frames, busy attempts and producer block times against 5.805 ms; separate startup and intentional stream transitions. The accepted desktop continuity evidence is not physical timing proof. Run `python3 tests/check-fx-workflow.py build/linux-x86-64/Debug/zeroacid --timing --require-continuity` for the desktop comparison. Delegate physical measurement to Imp.

Run from the accumulated package commits. Record exact desktop and Zero candidate hashes, scene, routing and peripheral inventory alongside the results in the status section. For every failure, record package ID, input sequence, expected versus observed result and the revision on which it last passed. Recheck the affected package and integrated sequence after fixing it. The owner approves the combined input, sound and timing results before the roadmap advances to Phase 5.

**Recording regressions.** On MIDI External A1, start playback, arm DUB and enter distinct pitches using Shift+S and incoming MIDI on receive channel 4. Check both notes and releases on replay and reload. On disposable INTEGRATED Bass A1, verify counted replacement TAKE previews the captured note and plays it in the first replacement loop. During DUB and TAKE, edit Cutoff with M/K and compare the automation lane, Base and replayed sound.

**Integrated device procedure.** Open the shared INTEGRATED fixture with a USB MIDI source and separate output monitor or synth. Use the shared physical setup and a fresh MATCHED copy for each comparison run.

1. From Bass, press **Space, E, R, 9, 9**. Check that the sequence keeps playing A1 and that ED still shows A2 on SEQ. Press **3** to return to FX page 2, then **4, X, Enter, 5** and send CC74 on receive channel 1. M1 should change from S1 Drive to S1 Tone and show CC74. Compare learned CC, Grove knob 1 if the deferred check is requested, and **Alt+Q/A** against the same Base and audible filter change. Select **L**, play a note, then **Esc, W**. Check BPM, metronome and both swing values are live. Close TIME with **G G**, then use **E, G G** to return to SEQ. Repeat the display sequence in both palettes.
2. While playing Bass, press **Alt+Enter**, adjust M1 with **Alt+Q**, mute Drums with **Alt+2**, then use **Alt+Backspace**. Listen for restored Tone and Drums, use **Ctrl+Z** once to restore both edits without interrupting playback, and **Ctrl+Y** to recall again. Hold **Alt+2** past 350 ms and release to check momentary restoration. Repeat the 4.7 physical Shift hold, latch, lock and Esc sequence. On Sampler, listen to the embedded tone with MaBitcrush active and bypassed, then restore the insert.
3. Use **G 3 Enter, E** on External. If the project was generated without a port, use **4 PRT** to select the monitor. Check repeating pitch 60 on channel 4. Use **L, 0**, play **S** for pitch 50, tap **0** again, and release. Check pitch 50 attacks and releases on the output and on the next loop. Change octave or track with a note still held, then verify release reaches its original channel and pitch. Exercise **Ctrl+Esc** inside PLAY, TIME and a confirmation. Check no stuck note or mute. Use **Space, Ctrl+R** for a master WAV and **Ctrl+R** to finalize. Stop, save, reopen and compare the two Bass patterns, the DUB note, macro/Learn, routing, sample and live playback.
4. Run the matched timing procedure in [the performance baseline](performance-baseline.md#reproduction) with a fresh `MATCHED` copy on each executable. Use the accepted Phase 3 source `dcb1501` for the common workload of idle, busy playback, held chords and recording. Send the same pitches 48, 52 and 55 over MIDI receive channel 2 for the held chord window. Use rev31 `12bf05e` for Phase 4 FX and sample operations. On rev31 and the candidate, use the same FX parameter and **B/M** edit cadence during playback. Stop, use **G 5 Enter, E, 7**, and load the copied WAV from the same path. Match the 44.1 kHz route, warm-up, key count and window durations, and measure 256-frame producer blocks against 5.805 ms. Record executable and scene hashes, per-thread CPU and PSS/RSS, producer p50/p95/p99/max, underruns by window, MIDI releases, and inspected WAV continuity. Use matched instrumented binaries for tracing percentiles and retain the uninstrumented run for audibility and continuity. Keep startup and intentional stream replacement separate. Restore the launcher and previous user session when finished.

#### 4.9 Musical workflow and interface refinement

The owner authorized this package before Phase 4 acceptance. The accepted WP 4.9 scope is specified below. WP 4.10 and the remaining roadmap specify subsequent changes.

The objective is to improve musical workflow sufficiently to support meaningful exploratory use of the instrument before planning the remaining roadmap.

Implement in coherent groups:

- Shared chrome: show REC in the global header during Ctrl+R recording; remove ornamental TAB text. Dim unavailable first/last paging controls everywhere, including drum PLAY where neither applies.
- ENG: continuous LV2 paging through categories, updating the category label; Enter from the focused category opens a chooser with F/X navigation, Enter selection and Esc cancellation. Preserve Z/C direct category changes. The accepted chooser applies to LV2 only; WP 4.10 extends it to native AMY and drums.
- PLAY: highlight all displayed occurrences of the selected root pitch class. SEQ: distinguish empty beat-start cells on drum patterns divisible by four; keep existing hits visually intact.
- SEQ: undoable unscoped step deletion of the focused note/lane plus selected Automation & CC data; both toggles initially on and remembered for the session. Accepted implementation uses a single Backspace with a 250 ms double-tap window and a double-tap to open Clear; scoped ranges open Clear immediately.

Update the canonical navigation and screen-layout specifications where interaction contracts change. Preserve established architecture, project compatibility and real-time audio constraints.

Verify affected behavior in both palettes and the integrated workflow. Use REFINE to check first/last paging, and verify Backspace removes the focused C4 and its Cutoff and CC1 points while preserving E4. Check that cancelling Clear preserves project data and remembers toggle changes for the next delete. Check confirmation, exclusive modal input, live undo/redo and reload. Check root marks across octaves, empty drum beat highlights, and category chooser navigation/cancellation and Z/C on samplv1. Verify REC appears during master capture alongside the DUB/TAKE indicator and clears after WAV finalization.

#### AR4-C · Performance and full-system integration before Phase 5

- **Entry evidence.** AR4-A and AR4-B must be closed for final acceptance, including targeted review of affected rev36 LV2 contracts. Review 4.6–4.9, count-in corrections and WP 4.10, the recorded keyboard-register decision, mixed-project and workflow-refinement results, desktop and ARM64 hashes, and matched Zero timing and hardware observations. Retain earlier verified findings unless invalidated; combine the targeted re-reviews and integrated checkpoint in one bounded reviewer assignment where practical.
- **Scope.** Follow physical key down/up through Shift, Alt, PLAY, modal ownership and panic; follow DUB/TAKE into transport and ED/playing pattern selection. Trace snapshot recall and its undo across engine, rack and MIDI state. Inspect the complete playback path for callback work introduced since the accepted baseline.
- **Acceptance.** Each physical key has one active interpretation; layer, octave or track changes leave no held voices or mutes. TIME settings affect actual playback and capture. Snap-back and its single undo restore the expected state. The integrated project reopens with equivalent notes, controls, routing and audio behavior. The candidate satisfies the 4.8 comparison against the same scene and device route, with every reproducible new underrun, recording discontinuity or input loss resolved.
- **Regression coverage.** Rerun the router, canvas, timeline and host-keyboard lifecycle suites and the 4.8 desktop mixed-project sequence. Compare both themes, emitted MIDI and saved state. Review owner results for physical latch/lock, momentary mute, capture, panic, busy playback and recording, including steady-state block measurements against the 5.805 ms quantum.
- **Proceed.** Record AR4-C Pass and the owner’s integrated 4.8 sign-off before marking Phase 4 complete and opening Phase 5. If a correction changes the rack, parameter or persistence contract, revisit the corresponding earlier checkpoint before closure.

### Remaining roadmap and owner backlog

WP 4.10 defines the remaining Phase 4 implementation. Later items remain at roadmap level and retain the Phase 5 boundary above.

#### WP 4.10 — Editing, performance and native engine panels

Implement the changes below in order as separately reviewable commits. The count-in correction closes the outstanding defects in 4.6–4.8. Review and package the accumulated work together at the existing Phase 4 boundary. The groups below have no separate acceptance or release gates.

##### 1. Count-in and monitor click

- Starting from stop with DUB or TAKE armed applies TIME's OFF, 1 BAR or 2 BARS setting. A counted start leaves the song/pattern cursors stationary and scheduled notes silent through pre-roll. Show the active DUB or TAKE and remaining beats in the shared record/transport chrome. Step 1 and eligible capture begin on the actual boundary. DUB retains fixed gates and the requirement that ED is the sounding pattern. TAKE retains held durations, replacement confirmation, first-replay publication and the next-beat count start when armed during playback. Arming DUB during playback remains immediate. OFF keeps the rev36 uncounted behavior.
- During pre-roll, play Zero keys and external MIDI normally using the existing monitoring and Thru settings. Pre-boundary attacks remain audible while held and keep their original release owners. Capture starts with fresh eligible attacks at or after the boundary. A release from a pre-boundary attack creates no event, including across track or layer changes. Preserve TAKE Base and exclude pre-roll control edits from capture. Space stops immediately during the count and cancels the pending start. A later counted start uses a fresh count. Disarming DUB during its stopped-start pre-roll leaves that count running as a playback lead-in with no DUB capture. Preserve existing TAKE cancellation and panic paths.
- TIME **5 MTR** advances OFF → REC → ON → CNT IN → ALWAYS → OFF. The focused METRO field steps one mode per value key. M/K advances and B/N reverses. REC and ON retain their rev36 meanings, including REC during armed DUB or TAKE pre-roll. CNT IN clicks only while a count is active. ALWAYS clicks on the transport/count beat grid while running and uses a monitor-only clock at the current BPM while stopped. Start the stopped clock with a downbeat when entering ALWAYS while stopped or stopping in ALWAYS. Switch to transport phase on start, replacing any pending stopped click. Keep unswung beats and bar accents in all enabled modes. The monitor clock leaves position, queues, MIDI clock, capture and master recording alone. Keep click audio out of the Ctrl+R WAV in every mode.

##### 2. SEQ edits, PLAY labels and shared focus

- In base SEQ, **Backspace** applies the remembered Notes and Automation & CC choices immediately to the current step as one undoable edit. Preserve the existing mono fallback to the note at the step when the cursor pitch has no match. **Ctrl+Backspace** opens the existing Clear options directly. Notes limits deletion to the focused pitch or drum lane and preserves other notes in the step. Automation & CC removes the step's points in the existing step interval. Both start On and remain session preferences, including toggle changes made before Esc. A cancelled dialog leaves project/history untouched. With a range active, either gesture opens scoped Clear with its existing selection and loss disclosure. F/X chooses the toggle, Z/C changes it, Enter is DO IT and Esc is CANCEL. Ignore repeat presses and underlying commands while the dialog owns input. Keep the existing empty/no-op and busy-pattern guards.
- When SEQ's GATE property owns the edit, K/N lengthens/shortens by a sixteenth (LAB_STEP or PHRASE_BEAT/4, 24,000 ticks), M/B by a sixty-fourth (LAB_STEP/4, 6,000 ticks). Add the delta to the stored duration without quantizing its onset, then clamp to one tick through pattern end minus onset. Preserve note ownership, the existing default-gate coupling, and independent MICRO editing. K/N on the other properties and Shift+M keep their existing meanings.
- **Ctrl+3** moves up 12 semitones and **Ctrl+9** moves down 12 in the unscoped base POLY SEQ grid. Clamp MIDI pitch at 0/127 and use the existing 12-row cursor-following viewport. Keep ED pattern, step, horizontal bar, Follow and note values. F/X still moves a single row. The bindings apply only when the grid owns input and are inert in other views, modes, scopes and layers. Plain 3/9 and PageUp/PageDown retain horizontal navigation. Show the pitch-page shortcut in POLY SEQ help and keep the horizontal pager labels.
- In melodic PLAY, put the actual sounding pitch and octave at the top in the larger bold face. Put the physical letter below in the smaller face. Leave inactive Chromatic positions blank. Retain the accepted root marks, held-key indication, ortholinear spacing and pad mappings. Drum PLAY retains its pad/voice labels.
- Wherever an existing screen offers multiple focusable regions, use the palette's high-contrast focus accent on the owning pane's local outline and its focused item. Show retained selection in the inactive pane with subdued styling. Keep playback, root and override colors distinct from focus. In AUTO, Tab alternates selector and curve. Outline the selector when active and use a bright outline and cap on the selected automation step when the curve is active, including on an empty step. Apply the convention to existing controls and shared chrome without adding screens or changing their input owners.

##### 3. ENG category navigation and automation selection

- **E** opens ENG on the appropriate family, with card focus. Tab alternates between the row-2 category/scope selector and the cards. On the strip Z/C selects the adjacent category, clamped at the ends, in the order below (or KIT then existing drum voices); Enter opens the existing single-column scrolling chooser. F/X moves a staged highlight, Enter picks, Esc restores the exact prior category, page and focus. Selecting a different category starts page 1 with the first available card remembered for the next Tab. Selecting the current category preserves its page/card. Keep focus on the strip after selection. 3/9 pages continuously across all AMY, drum and LV2 categories in both directions, keeping the owning pane and clamping at the engine ends. Native ENG shows the engine-wide PG current/total and the neighboring category names. Reverse paging across a category boundary lands on the previous category’s last page. F/X and Z/C in the card pane move a row or column among real controls. Retain a focused control only when the destination still contains that identity; otherwise focus the nearest occupied cell on the destination page, using row order to break ties. Missing/blank cells are inert. Preserve the existing ENG softkeys, Learn lifecycle, Space and Shift audition. Space operates with either chooser open. Esc closes only the chooser and Ctrl+Esc remains panic. Choosers consume navigation and selection keys and close on input reset or context invalidation.
- Bare **A** in base ENG jumps to AUTO's curve for the focused automatable card, retaining the same track, ED pattern and time cursor. Resolve the card afresh by stable address when dispatching. If the strip owns focus, the card is an asset or routing action, or the target cannot be automated or is no longer present, open AUTO on the last still-valid lane for this track, or with no active lane if there is none. Show “No automatable ENG control” and keep 4 PRM available. A from other screens keeps the ordinary screen jump. Return to ENG using its ordinary entry rules and retained category/page/card where valid.
- In AUTO, **4 PRM** or Enter on the focused selector opens the same scrolling list layout, titled AUTO PARAMETER. Present eligible engine controls first by ENG category and descriptor order, then FX by slot and port/descriptor order, then existing MIDI/CC lanes in numeric order (CC0–119). Qualify repeated names by group, operator, voice or slot and keep the target kind and identity distinct from the label. Use the current track's actual availability and automatable flags and the existing CC lane/routing rules. Include lanes with no points yet. Start on the current lane, or first eligible row if none. F/X scrolls, Enter selects and retains the bar/step and owning pane, Esc restores selection and focus. Revalidate on selection; if a destination disappeared, keep the prior valid selection or show no active lane. Opening, browsing, cancelling and selecting never create points. Preserve direct Z/C lane stepping on the selector, 5 WRT, 6 resume, 7 FLW, 8 CC and curve Enter editing. In the curve, K/N increases/decreases by 10 descriptor steps and M/B by one, with the existing range, rounding, write and history behavior.

##### 4. Native AMY parameter panels

Use the vendored [AMY patch ROM](../third_party/amy/src/patches.h), [oscillator fields](../third_party/amy/src/amy.h), [algorithm table](../third_party/amy/src/algorithms.c), and ZeroAcid's [catalog](../src/instrument/amy_catalog.c) and [driver](../src/instrument/amy_driver.c) as the capability and compatibility baseline. [AMY's Juno notes](https://github.com/shorepine/amy/blob/main/docs/juno_patches.md) and [Dexed's parameter organization](https://github.com/asb2m10/dexed) are layout references. Edit the loaded ROM family and existing voice allocation. Factory names, browser and project patch-selection semantics are those of rev36.

Use the native ENG 320×170 layout in the [screen layouts](zeroacid-screen-layouts.html#wp410-eng) and the [navigation map](zeroacid-navigation-map.html#wp410-keys). Row 1 is shared chrome. Row 2 shows the family/patch, the focusable current category between its neighbors, and the engine-wide PG count. Include the operator or Pitch EG page name in the current category badge. Show the voice/oscillator budget in the shared status row when transport and control notices leave room. Use 2 columns × 4 rows of 152×26 cards at x=6/162 and y=37, 66, 94, 123 in row-major order. Each card has label, formatted Base and, for an automatable value, a separate effective marker. Show enums by name, native times in ms, and units for percentages, ratios, Hz and semitones. Leave unused cells empty. Use the existing 4 ENG, 5 VCE, 6 LRN, 7 INT, 8 RTE footer. The chooser has up to seven visible rows with scrolling position, staged highlight and explicit controls, within y=35..152.

**AMY Juno** (six oscillators per voice). Each category is one page. The order below is also card order.

| Category | Cards | AMY mapping and constraints |
| --- | --- | --- |
| DCO | Wave, Range, Pulse, Saw, Sub, Noise, Pulse Width, PWM Depth | Preserve Wave's ROM Blend/Pulse/Saw switch. Add 16′/8′/4′ octave range for the pitched oscillators with Sub one octave down. Independent pulse/saw/sub/noise gains are 0–100% of full oscillator gain. Width sets steady pulse duty (5–95%) and PWM Depth sets LFO excursion (0–50 percentage points), with legal duty clamping. Apply Wave to the main pair only: ROM Blend uses independent pulse/saw settings with ROM defaults; Pulse or Saw applies the existing single-wave selection, with the selected voice's explicit gain or unity if unset. |
| VCF | Cutoff Offset, Resonance, Key Follow, Env Depth, LFO Depth, HPF | Keep legacy cutoff offset and resonance. Key Follow is 0–100% note tracking. Signed Env Depth (±12 octaves) includes polarity. LFO Depth is 0–2 octaves. Use the ROM head coefficients and account for the ROM key-follow reference when changing tracking. HPF selects the Juno ROM EQ approximation on that track's AMY bus. In low/mid/high dB, Bass Boost is +7/−3/−3, Flat is 0/0/0, Low Cut is −8/0/0, and Strong Cut is −15/+8/+8. |
| ENV | Attack, Decay, Sustain, Release | Preserve legacy ROM-relative time scales and sustain trim. Apply ADSR to the envelope feeding the VCF and to the VCA in ENV mode. Use the ROM time/level reference and keep the shaped filter envelope when the VCA uses Gate. |
| LFO | Rate, Delay, DCO Depth | Triangle ROM LFO, 0.05–20 Hz and 0–5,000 ms delay. DCO depth is 0–12 semitones across the pitched DCO voices. PWM and filter depth remain in the DCO/VCF categories. |
| VCA / Output | Amp Mode, Voice Gain, Level, Pan | ENV/Gate selects shaped amplitude or key-gated amplitude while preserving the filter envelope. Voice Gain is 0–100% pre-mix amplitude. Level and Pan retain their existing mix identities and placement in the signal path. |

AMY's native chorus is disabled in ZeroAcid. The existing Juno Chorus remains available through **8 RTE** and the per-track FX rack. The ROM oscillator topology and filter family remain fixed.

**AMY DX-7** (eight oscillators per voice). Scope order is Algorithm → OP1 → OP2 → OP3 → OP4 → OP5 → OP6 → Pitch EG → LFO → Output. Number operators in DX-7 convention. AMY's algorithm sources are ordered OP6 to OP1, independently of display order and current algorithm. On Algorithm, show the editable algorithm number plus a compact read-only carrier and feedback-operator summary below the cards, derived from the active AMY algorithm. Use AMY's 1–32 numbering.

| Category / page | Cards in order | AMY mapping and constraints |
| --- | --- | --- |
| Algorithm · 1 | Algorithm, Feedback, Op EG Time | Routing 1–32 uses the pinned table and the same six sources. Feedback and global operator time trim keep their legacy descriptors and addresses. |
| OP1–OP6 · 1 Tone | Freq Mode, Ratio, Fixed Hz, Op Level, Amp LFO, Vel Sens, Rate Scale | Ratio/Fixed uses AMY's ratio and fixed-frequency paths. Only the active tuning card can be edited at a time. Ratio 0.25–64×, fixed 1–20,000 Hz. Fine tuning uses decimal steps in the active unit including detuned ratios. Operator level uses the DX-7 0–99 scale with zero silent and the AMY gain conversion. Amp LFO edits the effective operator modulation depth (0–100%), Vel Sens and Rate Scale use the pinned 0–7 scalers. |
| OP1–OP6 · 2 EG | T1, L1, T2, L2, T3, L3, T4, L4 | Edit AMY's four timed segments. T4/L4 is release. Times are 0–60,000 ms and levels use the DX-7 0–99 display scale. Op EG Time multiplies the edited or ROM times once, with its existing neutral value and clamping. |
| OP1–OP6 · 3 Scaling | L0, Breakpoint, Left Depth, Right Depth, Left Curve, Right Curve | L0 is the initial EG level. AMY keyboard scaling uses a 0–99 breakpoint (show note name), 0–99 depths, and −LIN, −EXP, +EXP, +LIN curves. Key/velocity scaling takes effect on the next attack. |
| Pitch EG · 1 | T1, L1, T2, L2, T3, L3, T4, L4 | Pitch envelope on the algorithm head. Times are 0–60,000 ms. Level is pitch offset (±48 semitones) with 0 neutral. |
| Pitch EG · 2 | L0 | Initial pitch level with the same units/range. |
| LFO · 1 | Shape, Rate, Delay, Pitch Depth | Use ROM-supported sine, triangle, saw up/down, pulse and sample & hold (AMY noise LFO). Rate 0.05–50 Hz, delay 0–5,000 ms, pitch depth 0–12 semitones on the algorithm head. Per-operator amp depth lives in each Tone page. |
| Output · 1 | Level, Pan | Existing mix controls, same as for Juno. |

DX-7 envelopes edit the AMY breakpoint representation. Original Yamaha rate bytes, oscillator/key-sync switches, independent global pitch-sensitivity/amp-depth bytes, cartridge storage and SysEx exchanges are outside this editor's parameter coverage. No control changes note routing or global MIDI state.

**Control and engine contract.** Keep legacy parameter IDs, value ranges, neutral values and playback math. Assign new persistent addresses within the existing engine namespace, independent of card position, scope, mode, patch and physical voice. Keep all existing engine, FX and CC addresses interpretable on reload. Store new Base edits with sufficient precision for the displayed unit and derive unset values from the specific loaded ROM, preserving exact untouched coefficients even when the display rounds them. Use 0.001× ratio, 0.1 Hz fixed pitch, 0.01 Hz LFO rate, 1 ms time, 0.1 semitone or octave for modulation and 1 unit for percent/integer controls. Use 0.1 octave for filter modulation depth and one percentage point for PWM Depth and Width. Enum steps skip to the next state for both increments. Follow the standing K/N octave rule for explicitly semitone-valued controls. Rebuild effective parameters from the ROM plus overrides in a deterministic order so Wave and gain, Gate/ENV and ADSR, and per-operator EG and global time trim compose consistently. A newly selected tuning mode starts with its own saved value or a usable neutral value (1×/440 Hz) when absent. Returning to the earlier mode restores its saved tuning and identity. Keep an inactive tuning card visible and subdued. Stale automation or bindings must never target its counterpart.

Use the existing parameter/session edit APIs, scoped history, factory reset, Base/override and persistence contracts. All signal controls in the tables are automatable and Learn-eligible except Freq Mode and Amp Mode, which are manual-only paired-field edits. Keep enum automation discrete. Use the existing native rounding/interpolation and next-attack semantics where AMY latches a setting. Preserve macro/Grove and performance snapshot identity, and keep missing targets inactive under existing replacement rules. Prepare any configuration that would allocate before publishing it to the renderer. Apply bounded updates to the existing allocated voices, without patch reload, voice reallocation or background file work for a knob gesture. Keep AMY and mixer signal paths per track. Keep 7 INT scoped to the full AMY patch as in rev36, regardless of its displayed category. Drums retain the selected kit/voice reset scope. Show the stored Base values being replaced and verify cancel, confirm and undo through the existing history path.

##### Integrated verification and delivery

- Count-in: from stop, try OFF, 1 BAR and 2 BARS for DUB and TAKE with physical Zero keys and external MIDI. Use distinct pre-count, held-across-boundary and post-count pitches. Check audible monitoring, release ownership, stationary pre-roll position, first scheduled onset and saved events. Include stop during count, TAKE armed during playback, and DUB on a different ED pattern. Exercise all five click modes including stop/start and switching during pre-roll. Confirm recorded WAV excludes the click even with ALWAYS on during stopped recording.
- Editing and navigation: verify actual stored GATE deltas, boundaries, independent MICRO and undo. Exercise both pitch-page directions, endpoints, scope/layer exclusions and unchanged bar stepping. Clear a focused note plus automation/CC with immediate Backspace and via options; verify cancellation/preferences, sibling notes, range disclosure, input ownership, undo/redo during playback and reload. Check AUTO increases/decreases stored values, focus cues, direct ENG → AUTO, missing target fallback and chooser select/cancel across engine, FX and CC.
- ENG: use the full descriptor inventory for coverage, bounds, stable addresses and saved-state round trips (including rev36 projects and unset ROM defaults). Exercise the first/last real cards and every category of both families, native drums and the accepted LV2 chooser. Compare Base and effective value, representative audible edits across both families, per-operator identity, discrete automation and overrides, Learn cancellation and application, reset/cancel, live undo/redo and reload. Verify ROM baseline sound on both families with untouched new fields. Check real rendering, unchanged voice/oscillator budget and bounded work using the existing mixed workload. Check 320×170 chrome, focus, choosers and PLAY labels in both palettes.
**Staged owner sequence.** On the Zero, start the installed build as `rev` with `/home/rev/owner-tests/wp-4.10/launch.sh`. This uses the staged data directory and disposable settings. The workstation mirror is `.local/owner-tests/wp-4.10/`. All entries in `SHA256SUMS` matched after transfer and after the replacement rev38 installation. To recreate the fixtures in a new directory, run `python3 tests/generate-wp410-fixtures.py <new-directory>`. Projects are ready in `data/zeroacid/tracks/`. Use the physical keyboard, usual audio output and a USB MIDI source. For External, choose the output using ENG **4 PRT** and use a separate monitor or synth. Bass receives on channel 1, DX7 Piano on 2 and External on 4.

1. Open **TIME** for the silent click check, then use **W, 5 MTR** to cycle all five modes. Check the stopped ALWAYS downbeat and toggle **Ctrl+R** while stopped. The monitored click should be audible and the WAV silent. Open **MIXED** on Bass and check that DUB skips capture with **ED A2 / playing A1**. Select A1 as ED before testing eligible DUB notes. Set CNT to OFF, 1 BAR and 2 BARS in separate trials. Tap **0** for DUB and use **Space** from stop. Check the count badge, stationary cursors and step 1 at the boundary. Use distinct pitches before, across and after the boundary on both input sources. Stop once during count and disarm DUB once while a count continues. Open the independent **TAKE** copy and hold **0**. Check CANCEL and DO IT, fresh attacks, held durations, first replay and the next-beat count when armed during playback. Confirm unchanged Base before capture and save/reopen the result.
2. Open **CLEAR** on Bass A2. At C4 on step 1, use **K/N** and **M/B** on GATE and verify changes of 24,000 and 6,000 ticks without changing onset 375. Use the final step to check end clamping and switch PROP to MICRO for independent onset editing. Try **Ctrl+3/9** in the POLY grid and plain **3/9** across its two bars. At step 1, **Ctrl+Backspace** opens options. Cancel once after changing a toggle, then use Backspace and verify it remembers the choice. With both toggles on, C4 and both points disappear while E4 remains. With **V** active, verify scoped disclosure, exclusive input, undo/redo during playback and reopen.
3. Open **MIXED**. On Bass use **9** from DCO to visit all five Juno categories and check PG 1/5 through PG 5/5, then **3** to return. Compare Base and effective cutoff while A1 runs. On **G 4 Enter, E**, use **9** through Algorithm, all six OP groups, Pitch EG, LFO and Output and check PG 1/23 through PG 23/23. Use **3** across an operator boundary. Check clamping at both family ends, pager arrows at category boundaries and focus retention in both panes. Check the three OP pages, stored Ratio and Fixed Hz when changing modes, and the carrier/feedback summary. Use **A** on an eligible card and on the strip to check both lane paths. Use **4 PRM** to select engine, insert and MIDI CC lanes without creating points. Compare scoped kit reset and full AMY patch reset, including stored Base, Esc, Enter, live undo and reload. On track 5, check the samplv1 chooser across groups and the embedded sample with MaBitcrush. Use **SAMPLE.wav** for the separate load check. Check **PLAY** pitch-first labels and focus ownership at 320×170 in both palettes. Open **REV36** to verify old defaults. Use **MATCHED** for the 4.8 comparisons.

4. On **G 2 Enter, E** in the staged **MIXED** project, use **9** from **KIT** through every 6W6 voice, then **3** to return. Repeat after choosing 8W8 and 9W9 with **4 KIT**, confirming the replacement on this disposable project. Check PG 1/11 through PG 11/11 for 6W6, 1/18 through 18/18 for 8W8 and 1/21 through 21/21 for 9W9. Check page order within KIT and multi-page voices, the changing category and neighbors, endpoints and focus retention. Reopen the fixture to discard the kit switches.

The combined Phase 4 handoff uses these cases with the existing 4.8 procedure and AR4-C review. Record physical results in the acceptance table above. The physical Grove deferral and Phase 5 boundary remain in force.

**Phase 5 workflow backlog:**

- **POLY SEQ zoom:** Treat current view as 1×. Add a small number of zoom levels: zoom out for multiple bars and pitch-range/outlier inspection; zoom in for microtiming edits. Define horizontal time scale versus vertical pitch range, cursor anchoring, grid labels, navigation and behavior across bar boundaries. Zoom must not mutate notes or change musical duration merely by changing display scale. Coordinate with pitch-page navigation above.
- **Cold LV2 project loading:** Owner observes approximately 30 s for the first LV2 project, followed by nearly instant loads even with other plugins. Rev36 measured first full discovery at 24.2 s for 23 instruments and 299 effects; selected-bundle probes completed in under 1 s. Full discovery is a plausible cause, not yet a demonstrated explanation for the entire project-open delay. Measure cold versus warm project load and discovery/instance/restore phases, then improve the dominant cost without compromising catalog correctness, isolation, state recovery or audio continuity. If a lengthy operation remains, show clear, truthful loading/progress feedback and preserve the old project on failure. Do not introduce unbounded work in audio callbacks. Coordinate with the engine browser and splash/loading work in Phase 5. A bounded measurement/feedback improvement can be pulled forward if it is impeding exploration.

### Phase 5 — Global views, instrument editing and release preparation (proposed grouping)

The original Phase 5 roadmap row remains the minimum scope. The following grouped requirements incorporate additional owner requests. Apart from proposed WP 5.0, these are not numbered implementation-ready packages; assign IDs, dependencies and acceptance criteria during Phase 5 planning.

#### Proposed WP 5.0 — Application identity and startup

Rename ZeroAcid to **0lab** following Phase 4 acceptance and before other Phase 5 feature implementation. Use the owner's logo at `~/dev/zeroacid/.local/0lab-logo.jpg` and the actual semantic mode/layer palette rather than approximate colors in the reference. Show a startup/loading screen with the logo; provide truthful status during significant initialization or loading. Reconcile branding, executable and Debian package identity, configuration/user data paths, launcher integration, documentation and build/test infrastructure. Preserve existing project compatibility and migrate installed/user data where necessary. Avoid unrelated architectural changes or wholesale internal symbol renaming. Coordinate loading status with the LV2 cold-load item above.

#### Global views and project/track management

- **FILES [O]:** Replace the basic placeholder with the canonical full project/file workflow. Preserve load/save behavior, error handling and user data.
- **TRACKS [T]:** Replace the placeholder with the full canonical track view and track management. Add nondestructive, track-wide semitone transposition; define the effect on playback, live capture/audition, MIDI routing, out-of-range notes and persistence without rewriting authored notes.
- **MIXER [I], SONG [S], SETUP [U]:** Complete the original Phase 5 global-view requirements using the canonical navigation and layout specifications; reconcile with the implemented behavior rather than assuming any current stub is complete.

#### Engine browsing and presets

- **ENG browser:** Replace the basic engine browser with a fully featured hierarchical browser. Consider Miller columns for navigating levels, but allow the selected instrument's details panel most or all of the 320×170 workspace width when needed. Preserve engine-selection safety, explicit loss disclosure, failure atomicity, stable focus and transport controls.
- **Presets:** Provide preset selection and management for all internal and LV2 synth engines. Include engine-provided presets where available and app-managed custom presets with create, delete, rename and duplicate. Define stable engine/preset identity, storage and migration, plugin state/assets, scope of recall, failure handling and undo before implementation. Keep project patterns/routing distinct from instrument presets unless explicitly included. Do not assume LV2-provided presets are writable.

#### MIDI management, diagnostics and system chrome

- **Learn assignment manager:** Inspect mappings by receive channel, delete/unassign a mapping without clearing its macro, and reassign a used CC. On collision allow replacing the existing assignment or adding another destination. The owner previously approved multiple destinations per learned CC with independent depth (coefficient) and offset. Define scaling, clipping, undo, shared-target deletion, reserved CC behavior and migration before enabling fan-out. Provide a toggle to allow learning of CCs on all channels or only the channel associated with a track.
- **MIDI Monitor:** Real-time monitor with filters for IN/OUT/All, MIDI interface/endpoint, internal/external/all source, selected channels/all, and event types (notes, CC/automation, other including clock, or all). Define whether internally generated automation appears separately from MIDI CC; use a bounded event stream and avoid logging/allocation in audio callbacks.
- **Battery status:** Show Zero battery percentage in shared top chrome and warn at 15%. Verify the actual device battery readout, both palettes, header space and a sensible low-battery repeat/dismiss policy. Define behavior when the readout is unavailable or on desktop.

#### Sequencing, recording and musical workflow extensions

- Add optional **input quantization** for recording to the grid while preserving existing unquantized recording and destructive quantize. Define grid, held durations, swing and boundary behavior before implementing.
- Add an undoable, destructive **current-pattern transpose** by user-selected semitones. Keep distinct from nondestructive track-wide transpose above.
- Add **MP3 master recording** in addition to WAV; preserve WAV, recording continuity, monitor-click exclusion and truthful recording state. Determine encoding/storage strategy within real-time constraints.
- Complete the POLY SEQ zoom and cold LV2 project loading work above. Preserve accepted 4.9 controls; carry forward only unresolved or newly approved refinements.

#### Packaging and final physical Zero sign-off

Complete the original Phase 5 configuration, package validation, launcher and physical latency/CPU/evdev verification after the approved remaining features. Use AGENTS.md for incremental package revision, deployment and fixture staging throughout; package generation is not deferred until final sign-off.

### Post-Phase-5 proposals

- Euclidean drum pattern generator.
- A small TidalCycles-inspired language for entering sequences, initially drums and potentially arpeggiated mono/poly melodic notes. Requires separate language, input/editor and interaction design before implementation.
