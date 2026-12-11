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
- **`ENG [E]` Scope Strip + 2×4 Cards:** Top strip selects scope (`SYNTH`, `KIT / 01:KCK..` for 72–101 Schwung controls, LV2 port groups `OSC/FILT/ENV/LFO`, or `EXT MIDI`), `Tab` toggles focus between Scope Strip and 2×4 Card Grid, `<3/9>` pages within group, `F/Z/X/C` focuses card, `K/B N M` adjusts, `6:LRN` MIDI-learns, `7:SMP`/asset card enters sample path on sample-capable LV2 instruments like `samplv1`.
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

### Implementation status at Phase 4 entry

Accepted source baseline on master is `dcb150149a40009392fab4c63064f23bbde13d7a` (dark default). The owner passed Phase 3 on the physical Cardputer Zero. This identifies the repository baseline; the installed test binary hash was not supplied. Phase 1 delivered the input pipeline and independent editing cursor through `7e66945`. Phase 2 delivered the rack, hosting, automation addresses and v9 storage through `e0b01ee`. Phase 3 delivered chrome, SEQ/PAT/AUTO and HUD rendering, then drum-hit accents and theme updates. No demonstrated regression from the accepted build is open. Remaining stub actions and specification gaps below are Phase 4 work. Baseline checks rerun during reconciliation: check-input-router.sh, check-track-canvas.sh and check-track-timeline.sh passed. Full mixed-engine, external-I/O and timing gates have not been repeated in this planning session. AR4-A re-review closed the 4.1 blocker. The 4.2 MIDI handoff correction is ready for independent re-review. Package 4.3 follows owner verification of 4.1 and 4.2 and AR4-A Pass. Phase 5 retains the entire global-view and release row above.

**4.1 · Architectural correction verified. Owner hardware acceptance pending.** Implementation commit `d0aa7c16fa563a623466b686baaf104e73a677fd` adds AMY and Schwung ENG cards, native engine and voice selection, MIDI Learn, and confirmed scope Base reset. Correction `ccc6403ff80f918ce18edb497b3383a6534b5c45` preserves Cutoff focus across the partial Pan page and makes ENG focus snapshots read-only.

- Desktop Debug SHA-256 `78bdd97915631f4c75576483ac7faa5d640e85b82e0a5acdc1a7def58e3e2ee4`. The Linux configure and Debug build passed. `check-input-router.sh`, `check-track-canvas.sh`, `check-parameter-cards.sh`, `check-polyphonic-engine.sh`, `check-track-timeline.sh` and `check-host-keyboard-lifecycle.sh` passed.
- `python3 tests/check-native-eng.py build/linux-x86-64/Debug/zeroacid` passed with SDL key events, a PTY MIDI source and disk PCM. Both native 320×170 palettes were inspected. The cutoff showed Base 48 with an authored value of 58 during playback. M set Base and override to 49. Resuming automation retained Base 49 and restored the tick to 58. The saved fixture verified CC 71, a Kick-only reset with the edited Snare preserved, undo, 6W6 to 9W9 replacement and byte-identical reload and resave. Shift+F produced audio, and the engine test verified note release and stale Learn cancellation on patch replacement. No functional regression was reproduced. The SDL disk runs logged intermittent 512-frame queue misses. Physical audio timing remains unverified.
- `cmake --preset cp0-cross` and `cmake --build --preset cp0-cross-rel` passed. Candidate `build/cp0-cross/Release/zeroacid` is AArch64 ELF with SHA-256 `3f0f53ef35e437a92eaf28cd3014d551fa861bd16c90fd6a9e1029ed59e4ec67`. The SSH probe reported bad ownership or permissions on `/etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf`. Retrying without that config reported temporary DNS resolution failure for `zero`. Physical keyboard, MIDI and audio observations are pending.

**Owner check for 4.1.** Copy the candidate to a temporary path on the Zero, verify its SHA-256 there, and check that no other ZeroAcid test is active. Run as `rev` with a disposable `HOME` and `XDG_DATA_HOME` and the existing device assets, including the installed 9W9 samples. Use the built-in keyboard and speaker or headphones. Connect a MIDI controller through the configured input for Learn. On a blank project with the default Bass and 6W6 Drums tracks:

1. Confirm SEQ boot. On Bass press E, then 5, F/X, Enter to select Mono. Repeat for Poly and try a different allocated voice count in the same picker. Check the actual voice and oscillator totals. Press 9 to reach Pan on the partial page, try C/X against the empty cells, then press 3 to return. Hold and release Shift+F. The note should sound and release while the card grid stays visible.
2. From Bass, choose cutoff in AUTO with A, 4 and N to author a step-one value above Base. Press E and focus Cutoff with F/Z/X/C. Press Space and compare the bar and tick. Press M once. The bar should move one step from stored Base and the effective tick should follow the override. Press A, 6, E. The tick should return to the authored value while Base stays edited. Check that Space stops immediately and that the playing and editing indicators remain independent when selecting a different editing pattern.
3. With Cutoff focused, press 6 and send an unused CC on Bass's receive channel. Check that the learned CC appears and a second move changes Cutoff. Press 4 and browse with F/X. Select a different AMY patch, cancel the confirmation with Esc, then exit the picker. Verify the patch and CC assignment are intact.
4. Select Drums with the physical track row (2 twice from Bass). In ENG press 5 for Kick, K to edit Tune, 5 for Snare, K to edit its Tune. Use Tab, Z, Tab to return to Kick. Press 7, Esc and check both edits. Press 7, Enter and confirm only Kick returns to its factory Base. Ctrl+Z should restore the Kick edit. Press 4, choose 9W9 with F/X, and use Enter to select and confirm. Verify Kit and voice scopes with Tab and Z/C, page through Kick with 3/9, and audition with Shift+F. Press 8 to reach FX and Ctrl+Esc to stop all sound.
5. Save with Ctrl+S and reopen with Ctrl+O, 4 and the same name. Check the learned CC, cutoff Base and automation, and selected kit. Switch themes with U, 4 and revisit ENG on both tracks. Report the candidate SHA-256, the first failing step if any, and whether the MIDI and audio checks used the controller, onboard speaker or headphones.

**4.2 · Queued external MIDI corrected for re-review. Owner hardware acceptance pending.** Implementation commit `4e4943bfc6ea3647285009a41b7581ecd7c5c2f8` adds grouped LV2 ENG cards, instrument replacement, voice and capture selection, Learn, reset or retry, and transactional WAV embedding. The track and pattern IDs survive replacement. The sample asset occupies the bottom-right card with seven real ports per bank on sampler tracks. Sample loading publishes the staged instance only after it captures the requested WAV and passes the project asset limit. Correction `6f5e6a8f2a50d8b5cbc686f337986d9d38814690` retires queued keyboard auditions for the outgoing instrument at replacement, reset/retry and sample publication. Correction `295d1d9c83529dca9a51dfcfd2cf5fe442054232` extends that ownership boundary to queued and partially parsed external MIDI.

- Desktop Debug SHA-256 `f4742a15a1bca1491b9da55e88f565a2714a9c645def0d871afdc278233d97c5`. The Linux configure and build passed. The router, track-canvas, parameter-cards, polyphonic-engine, track-timeline, host-keyboard lifecycle and native ENG regressions passed. Both ENG palettes were inspected at 320×170 using SDL keyboard events and virtual MIDI.
- `check-lv2-workflow.py --instrument http://synthv1.sourceforge.net/lv2 --index 14` passed with the workstation catalog. It verified separate Base and MIDI Learn persistence, replacement cancellation, note and pattern identity, reset preserving the CC assignment, undo, audible sequence playback, and byte-identical reopen and resave.
- `check-lv2-workflow.py --sampler --index 14` passed with the locally extracted Debian samplv1 1.3.1 LV2 bundle added to `LV2_PATH`. It verified the embedded 44,144-byte WAV, rejected an invalid WAV and a file over 8 MiB, and preserved the project through failed retries with a missing plugin or missing asset mapping. The project replayed audibly after source deletion, matched the original peak of 1598 in SDL 16-bit PCM and resaved byte-identically. The historical mixed-song invocation stalled at its pre-v2 Groovebox startup assertion, leaving mixed playback unverified. SDL disk output reported queue misses during stopped sample setup and occasional 512-frame misses during workflow runs. Device audio timing remains pending.
- The `cp0-cross` configure and `cp0-cross-rel` build passed. Candidate `build/cp0-cross/Release/zeroacid` is AArch64 ELF with SHA-256 `298107cad837f56d1e2125053ed665cb9a8c350eb26bc90176627ad32f398432`. The required SSH probe reported bad ownership or permissions on `/etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf`. With that config bypassed, hostname `zero` failed DNS resolution.

**Owner check for 4.2.** When the Zero is available, copy the candidate to a temporary path, verify the SHA-256, and check that no other ZeroAcid test is active. Run it as `rev` with disposable home, config and data directories and the device's installed assets and LV2 inventory. Use the physical keyboard, onboard speaker or headphones, a MIDI controller on Bass's receive channel, a disposable PCM WAV under 8 MiB and an invalid file.

1. Confirm SEQ boot and enter a Bass note with Shift+F. Press E, 4, then X to **LV2 instruments** and Enter. Browse a synth with F/X. Enter and Esc to cancel replacement, then Esc to return. Verify the old patch and note. Repeat and confirm with Enter. The note and pattern should remain and the new instrument should sound with Shift+F.
2. Verify the plugin name, OK status, group and bank count. Use Tab and Z/C to choose groups, 3/9 to page within a group, and F/Z/X/C to reach first and last real cards. Edit a port with M and use 6 to learn an unused CC. Use 5 to change voice or capture mode. Use 7 on a synth without a sample input and check the reason. Use 8, Esc, then 8, Enter and Ctrl+Z to verify cancellation, reset and recovery of Base. Toggle the palette with U, 4 and return to E.
3. Use 4 PLG to select samplv1. Confirm the replacement, open the sample prompt with 7 SMP or Enter on ASSET, and type the WAV path. Check pending feedback followed by the embedded size. Hold and release Shift+F. Try an invalid path or WAV and verify that the existing sample still sounds. Play with Space, switch editing patterns with P and F/X while it plays, then stop with Space and verify Ctrl+Esc panic.
4. Save with Ctrl+S, move the source WAV aside, then reopen with Ctrl+O, 4 and the project name. Verify that the embedded sample still plays and that notes and assignments survived. On a disposable unavailable-plugin fixture, confirm 8 INT retry and check that failed retry preserves saved state. Report the candidate SHA-256, installed plugins and equipment used, and the first failing step if any.

| Astra checkpoint | Reviewed source range | Verdict / outstanding evidence | Gates entry to |
| --- | --- | --- | --- |
| AR4-A · Instrument editing | Original review through `260b36f`. Re-review through `6f5e6a8`. Corrected candidate `295d1d9`. | **Changes required** on the reviewed source. 4.1 closed architecturally. The MIDI correction awaits independent re-review and both owner checks. | 4.3 held |
| AR4-B · Signal path and control routing | Pending | Not started | 4.6 |
| AR4-C · Performance and full-system integration | Pending | Not started | Phase 5 |

**AR4-A independent review, 2026-12-11. FAIL on continuing to 4.3.** The reviewed range begins at the owner-accepted Phase 3 source and includes native ENG at `d0aa7c1` and LV2 ENG at `4e4943b`. The reviewer matched the desktop and ARM64 candidate hashes to the 4.2 record above. The existing Phase 3 hardware acceptance applies to the baseline only.

**Blocking defects**

- **4.1, parameter identity.** On default Bass the reviewer pressed E, C (Cutoff), 9 (partial Pan page), 3, B, then saved. Returning should restore Cutoff and B should lower its Base. The saved Bass track instead had level 99 and no cutoff Base record. In `src/viewmodel/track_engine.cpp`, `native_eng_input` overwrites the original card with the partial-page clamp. Independently, `engine_view` writes scope, page and card back into VM focus while preparing the snapshot. Restore the focused control on return and move reconciliation to selection/input/history transitions. Retest both directions, repeated snapshots without input and a scope change. Assert the saved control identity and the unchanged adjacent values.
- **4.2, queued note ownership (source trace).** In `src/model/polyphonic/session.cpp`, queue a positive `keys_for_track` event on LV2 A, replace A with LV2 B before the next render, then render. `replace_plugin` releases registered keyboard/MIDI sources but leaves the pending key in `events_`. The drain resolves its track ID to B. The browser also clears the VM held-key entry after assignment, so the original release can no longer pair with that attack. The new instrument should stay silent. Compare the explicit queued-key invalidation in the native `LAB_PATCH` branch and its passing engine fixture. Cover pending and already sounding auditions at LV2 replacement, reset/retry and sample-instance publication. Verify that another track's queued notes still sound and release.

**Non-blocking defect.** After a successful sampler load, `plugin_engine_view` fills the notice with the persistent “Sample ready” before considering the focused port's learned CC, override or write status. Once Learn completes, the assignment can be saved correctly while the header continues to show the sample message. Retest 7 SMP, 6 LRN, a matching CC and a subsequent port edit after dismissing transient feedback.

**Optional improvement.** Native and LV2 ENG rebuild control lists on snapshot and input. LV2 also linearly rejoins port symbols on each snapshot under the session lock. Defer caching until matched profiling shows a cost. Keep group identity and descriptor order intact.

**Architecture and regression evidence.** The navigation map's ENG key tiles and the layout studio's `eng_synth`, `eng_drum`, `eng_lv2` and `drawSliderGrid` agree with the implemented five softkey labels, the 152×26 row-major cards at x=6/162 and separate Base bar/effective tick. Drum voice note and LV2 port symbol lead to session control indices, Base/history and the shared canvas. The sampler reserves cell eight and pages seven real ports. The file reader, format version and asset bounds remain intact. Candidate state is staged before publication. File reads, plugin preparation and state capture occur on the control side. They can still hold the mutex needed by the try-lock DSP producer. The sampler run logged 65,536 missing SDL disk frames in its initial session. This is a host observation without a matched device timing result.

The reviewer ran `bash tests/check-{input-router,track-canvas,parameter-cards,polyphonic-engine}.sh` individually, plus `python3 tests/check-native-eng.py build/linux-x86-64/Debug/zeroacid` and the 4.2 sampler command with `--sampler --index 14`, DISPLAY unset and the locally extracted samplv1 bundle on LV2_PATH. All passed. Native coverage included both palettes, scope reset/undo, CC persistence and automation resume. An additional SDL run selected editing pattern 4 while launch remained pattern 1, edited Bass cutoff and resumed automation. The save retained Base 49, the original note and point 58 in pattern 1, and the empty editing pattern. The sampler embedded 44,144 bytes, rejected the fixture's invalid and oversized inputs, reopened and played after source deletion, and resaved byte-identically. The earlier mixed-song fixture still lacks a completed run.

**Hardware and disposition.** The prescribed SSH probe failed on permissions for `/etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf`. A config-bypassed probe outside the sandbox returned `Could not resolve hostname zero: Name or service not known`. Neither Phase 4 owner acceptance nor physical keyboard, MIDI, audio and timing evidence was available. The next eligible work is correction and re-review of 4.1–4.2. Repeat both owner sequences on the corrected, hash-identified ARM64 build before opening 4.3.

**Imp correction handoff, 2026-12-11.** The corrected candidate is `6f5e6a8f2a50d8b5cbc686f337986d9d38814690`. Review `3ed9f84..6f5e6a8` for the two blocking corrections and `dcb1501..6f5e6a8` for the accumulated source. The sample completion notice and control-list caching remain deferred.

- Linux Debug configure and build passed. Candidate SHA-256 is `0e908f4dfe16df43066637cdcd39dbbda6fed9b105bbcbdd6e337a3590e79825`. The router, track-canvas, parameter-cards, track-timeline and two-theme host keyboard lifecycle checks passed.
- `check-native-eng.py` passed with SDL keyboard and virtual MIDI. In both 320×170 palettes, Cutoff and Pan retained their focus across page round trips and repeated paints. The saved Bass track retained level 100 and pan 0, with Cutoff Base 47 as the sole stored Base edit. The playback fixture kept A1 playing while editing A2, saved Cutoff Base 49 and CC 71, preserved A1's note and automation value 58 after resume, and kept A2 empty. Drum scope reset, undo and reload also passed.
- `LV2_PATH=/tmp/za42-lv2-sampler ZEROACID_TEST_LV2_AUDITIONS=1 bash tests/check-polyphonic-engine.sh` passed with Nekobi, synthv1 and samplv1 1.3.1. The new regression failed at replacement on the old model. On the correction it verified silent incoming instances at replacement, reset and sample publication, fresh keyboard and MIDI attacks and releases on the old pitches, and preservation of the other track's queued attack and release.
- `check-lv2-workflow.py` passed serially with `--instrument http://synthv1.sourceforge.net/lv2 --index 14` and with `--sampler --index 14` using the temporary samplv1 bundle. The synth workflow preserved notes and assignments through replacement cancellation, reset, undo and reopen. The sampler workflow rejected invalid and oversized inputs, preserved missing-plugin and missing-asset projects after failed retry, and produced audio and byte-identical resaves after source deletion. Concurrent attempts timed out waiting for saves. SDL disk logs still show queue misses during instrument setup and occasional 512-frame misses. The historical mixed-song result remains outstanding.
- The `cp0-cross` and `cp0-cross-rel` presets passed. The AArch64 executable at `build/cp0-cross/Release/zeroacid` has SHA-256 `c945b1f9cf85a8153ad4966afcb885bba8180930455bace8a22d6e48cd08bef7`. The prescribed SSH probe again reported bad ownership or permissions on `/etc/ssh/ssh_config.d/20-systemd-ssh-proxy.conf`. A config-bypassed workstation probe returned `Could not resolve hostname zero: Name or service not known`. Physical keyboard, MIDI, audio and timing evidence remains pending.

**Owner checks for the corrected candidate.** Use the executable and hash above for both owner sequences. Check for another active ZeroAcid test, then run the candidate as `rev` with disposable data and the installed LV2 inventory. Use the physical keyboard and headphones or the onboard speaker. Connect a MIDI controller to Bass's receive channel.

1. In a fresh default project on Bass, press **E, C, 9, 3, B**. Cutoff should change from 48 to 47 and Level should stay at 100. Repeat the page round trip in the other palette and verify that Pan still reads 50. Save and reopen. On Drums, use 5 to step from Kick to Snare and use Tab with Z/C to return. Check that steering and editing affect only the displayed voice.
2. On a Bass track with an audible LV2 synth, hold a MIDI note while using **4 PLG**, F/X and Enter to choose and confirm a different synth. The new synth should stay silent until a fresh attack. Release the old key and play and release the same pitch again. Repeat with **8 INT** and with a second valid WAV on a samplv1 track. For the WAV check, hold the MIDI note through publication and verify `Sample ready` before retriggering. Test Shift+F and Ctrl+Esc after each handoff. The engine fixture covers the specific queue ordering at the render boundary.
3. Complete the original 4.1 and 4.2 owner sequences above, including the separate editing pattern during playback and sampler reopen after moving the source WAV aside. Report the candidate hash, installed plugins, MIDI and audio equipment, and the first failing step if any. Owner acceptance and Astra re-review are the remaining AR4-A gates.

**AR4-A independent re-review, 2026-12-11. FAIL on proceeding to WP 4.3.** Reviewed the corrective diff against the original findings and verified the corrected desktop and ARM64 SHA-256 values in the handoff above.

- **4.1 blocker closed.** In `ccc6403`, paging preserves the preferred card and derives the usable partial-page cell locally. Both ENG snapshot methods are const. The original E, C, 9, 3, B reproducer now saves Cutoff 47 with Level 100 and unchanged Pan. The native fixture passed in both palettes, including repeated paints, drum scope reset/undo and editing A2 while A1 plays with automation.
- **4.2 blocker partially resolved.** In `6f5e6a8`, all three LV2 handoffs release registered sources and invalidate queued keyboard events by owner. The committed engine regression passed for replacement, reset and sample publication, including same-pitch retrigger and the other track's paired release. Its MIDI input goes directly to `TrackTransport::live`, after parsing. The workstation's real external-input path in `src/platform/external_io.cpp` calls `PolyphonicSession::midi`, which queues unowned `Event::Byte` records. The handoff leaves those bytes queued for routing to the incoming instance on the next render.
- **Independent reproducer.** Using a temporary variant of the committed audition fixture linked to the candidate libraries, enable MIDI, establish the input source, and queue a complete three-byte note-on (target receive channel, pitch 62, velocity 95) through `session.midi` in place of the target keyboard event. Keep the other track's queued key. Publish the replacement before rendering eight blocks. The silence assertion failed. Repeating the probe for reset and WAV publication also produced nonzero incoming PCM in each case, with the other track's attack preserved. A new instance must stay silent until a fresh attack. This leaves the original ownership finding open within 4.2.
- **Automated verification.** Independently passed the router, track-canvas, parameter-card, track-timeline and two-theme host keyboard lifecycle scripts, the opt-in polyphonic-engine command in the handoff, and the native ENG, synthv1 and samplv1 workflows with the recorded indices. The sampler replayed after source deletion and resaved byte-identically. The canonical ENG key assignments and grid geometry are unaffected by the corrective diff.
- **Physical hardware verification.** The prescribed SSH probe hit the system SSH config permission error. Bypassing that config reached `rev@zero` on aarch64. With no active ZeroAcid test, the reviewer copied the candidate to a temporary directory, verified SHA-256 `c945b1f9cf85a8153ad4966afcb885bba8180930455bace8a22d6e48cd08bef7` on the Zero, and ran it as rev with disposable data. Startup reached “Track project ready” and opened the 44.1 kHz stereo PulseAudio stream. This was a startup check. Physical keyboard, controller, audible playback and sustained timing remain unverified.
- **Owner acceptance.** Neither package has owner sign-off on the corrected candidate. WP 4.3 remains held for the 4.2 correction, independent re-review and both owner sequences. The prior non-blocking notice finding and deferred optimization retain their previous dispositions.

**Imp MIDI correction handoff, 2026-12-11.** Candidate source is `295d1d9c83529dca9a51dfcfd2cf5fe442054232`. Review `8c9dafc..295d1d9` for the correction. The three LV2 handoffs mark pre-handoff MIDI bytes and any message already in the parser for exclusion from the outgoing track's slot. Parsing order, running status and delivery to other tracks continue across the handoff. A fresh attack reaches the incoming instrument.

- Desktop Debug SHA-256 `87e82805c27e0ab61a4a082f78ccd0eba452c91c8ab2db30448f44c5a45e9e8f`. Linux configure and build, router, canvas, parameter-card, timeline, external-core and two-theme keyboard lifecycle checks passed. The native ENG and synthv1 workflows passed with both palettes inspected. The samplv1 desktop workflow passed with the temporary samplv1 bundle, including replay and byte-identical resave after source deletion.
- `LV2_PATH=/tmp/za42-lv2-sampler ZEROACID_TEST_LV2_AUDITIONS=1 bash tests/check-polyphonic-engine.sh` passed. The strengthened regression failed before the correction with a queued note-on through `PolyphonicSession::midi`. On the candidate it covered complete and split messages, a partially parsed message, interleaved real-time bytes, fresh same-pitch running-status attacks and releases, and another track's MIDI and keyboard events across replacement, reset and sample publication.
- AArch64 candidate `build/cp0-cross/Release/zeroacid`, SHA-256 `3377a91c718ca2044d21226976178c071a75c8f8ab4404d6eb715ff477fca922`. The cross configure and release build passed. The specified SSH probe again hit the system config permission error. The config-bypassed probe reached `rev@zero` on aarch64. The candidate matched the hash on device at `/tmp/zeroacid-ar4m.AJt5uB/zeroacid`. Checks ran as rev with disposable data after confirming the Zero was idle.
- The Zero's automated uinput and PTY workflow passed after allowing extra time for sample setup before MIDI Learn. It verified embedding, CC assignment, invalid and oversized input rejection, byte-identical reopen and resave after deleting the source WAV, and failed retry on missing-plugin and missing-asset projects. Earlier attempts encountered one sampler assignment failure and one missed Learn. On-device uinput also saved Cutoff 47 with Level 100 and unchanged Pan. Recording from the reopened sampler produced non-silent 44.1 kHz stereo PCM with peak 1598. Logs included 86,528 missed engine frames during initial sampler setup and 512 in the replay capture. The app opened the physical endpoint `CH345:0`. A five-second raw-input check saw zero bytes, so live USB MIDI handoff and listening checks remain pending.

**Owner check on the MIDI correction.** Verify the candidate SHA-256 above and run the [4.1 and 4.2 owner sequences](#implementation-status-at-phase-4-entry) on that build. With USB MIDI sending to the Zero, select `CH345:0` in the disposable configuration and route notes to Bass's receive channel. Hold a note through **4 PLG** replacement, **8 INT** reset, and publication of a second WAV in samplv1. Release it and play the same pitch again. Each fresh note should sound and release cleanly. Send notes on another track's receive channel during the handoffs and check that its attacks and releases continue. Use the physical keyboard for the Cutoff page round trip and audition, and the onboard speaker or headphones for playback. Report the candidate hash, input and output equipment, and the first failing step if any. The independent AR4-A re-review and owner acceptance still gate 4.3.

**Implementation landmarks.** The shared renderer actually shipped as `src/view/screens/track_canvas.cpp::draw_tracks` inside the editor screen. Inputs flow through `src/app/input_router.cpp` → `src/viewmodel/track_input.cpp`; snapshots come from `track_viewmodel.cpp` and `track_snapshot.cpp` into `track_view.h`. Extend that path. The filenames suggested in Parts 3–4 are organizational examples. Hardware Shift suppression, software Alt timing, Sym for text and long Esc to Home are established device decisions. There is no approved change of signal topology or key-layer ownership. Historical V1 performance fixtures are measurement references only.

**Interaction reconciliation.** Where the architecture summary differs, use the screen-specific JS records, drawing functions and physical key tiles. Both HTML sources identify ENG Learn as 6 (macro Learn is 5). The legacy ENG path sent 6 to FX. Package 4.1 corrected this for AMY and drums. FX page 1 uses a left list and right sliders. Page 3 has a navigation contract but no canvas drawing or dedicated softkey record; 4.5 supplies a proposed layout. PLAY has 19 melodic keys and at most 16 drum lanes. Today the router recognizes 16 tokens and the VM uses offsets 0–7 and 12–19. O/P/L can escape PLAY. Resolve pitch classes from the individual key tiles; octave placement conflicts with the two-octave prose (decision below). Static canvas examples are illustrative values; derive all live labels, pitches and meter positions from state.

### Phase 4 execution gates

**Starting from a package ID.** Read AGENTS.md, the status above, these shared gates and the numbered package. Together they are the implementation specification. Use the two canonical HTML files linked at the head of this plan: look up the named screen object for controls and softkeys, its draw routine for coordinates, and the navigation map’s physical-key tiles for modifier dispatch. Use the current checkout including verified predecessor commits. Implement the named package only. If a prerequisite or owner decision is outstanding, record its ID and impact here and complete any independent work within the package.

**Hardware handoff and approval.** At the end of the named package, update the implementation status above in the same roadmap. Record the package ID, implementation commit(s), automated and desktop results, ARM64 executable SHA-256, known regressions and the next package ID. Build the matching candidate using the cross-build procedure in 4.8. Give the owner a short reproducible device check using the package gate: starting project/track, physical key sequence, expected display and sound or MIDI result, and any equipment required. Record “awaiting owner hardware verification” until the owner reports results for that build. Record acceptance or the specific failing step here when the result arrives. A fresh session can then resume by ID. Stop at that boundary. Phase 4 sign-off requires the integrated 4.8 run as well as the individual results.

**Fresh Astra review by checkpoint ID.** Start with `git status --short --branch`, AGENTS.md, this status table and the checkpoint below. Read the covered packages, Parts 1–3, the relevant key tiles and screen drawings in the canonical HTML, and owner decisions recorded here. Identify the candidate commit from package results. Inspect the cumulative diff from the preceding accepted checkpoint (from `dcb1501` for AR4-A), including callers, tests and saved-file readers. Trace the named interactions end to end and independently rerun the specified regressions against the candidate. Use the committed hardware results and matching binary hashes for physical observations. Distinguish reviewer observations from owner reports.

Update the checkpoint row and add a dated finding beneath it with the source SHAs, commands and outcomes, hardware evidence, unresolved issues and next eligible package. Use **Pass** when all criteria and required evidence are satisfied, **Pending evidence** when a check or owner result is missing, or **Changes required** for a reproduced defect or breached invariant. For each blocker record a path/symbol, reproducer, expected/observed outcome, responsible package and retest. Keep optional improvements deferred. Commit the review record locally per AGENTS.md and report its hash. Imp addresses blocking findings in their owning packages; Astra reviews the fix diff and reruns affected checks before changing the verdict. Later changes invalidating a reviewed contract reopen the affected check. Owner hardware acceptance and Astra’s architectural verdict are both required at the boundary.

**Running the fixtures.** From repository root run named shell checks as `bash tests/check-NAME.sh`. For Python workflow checks pass `build/linux-x86-64/Debug/zeroacid` as the binary argument. Some older workflow drivers send pre-v2 shortcuts. If a driver fails at navigation, reproduce the same assertion through the canonical v2 bindings and update the driver for the affected path, preserving its data/audio assertions. The current SDL event injection example is `tests/host-sdl-quit-inject.c`; its two-theme runner is `bash tests/check-host-keyboard-lifecycle.sh "$PWD" build/linux-x86-64/Debug/zeroacid` (use an absolute executable path when running from another checkout). Use disposable projects, config and data directories for these checks.

Apply these contracts to **each** package in sequence. Start with `git status --short --branch`. Use `InputRouter::route/tick` for key ownership, semantic commands in `TrackViewModel::input`, and read-only display snapshots in the shared canvas. Keep scope, page, focus, picker and transient HUD state in the VM. Resolve selected stable track ID at command execution and validate the target after a modal, project change or undo. Handle missing/empty/partial pages without editing a different field. Discrete repeats must never reopen a picker or execute a destructive command twice. Use existing session mutation, revision and history paths exactly once per edit or continuous gesture. Opening, inspecting, cancelling or failing a picker must preserve sound and saved data. For destructive actions show operation, target, scope and losses with Esc CANCEL and Enter DO IT. Modal input stays exclusive except platform/emergency controls.

For each package build the desktop simulator (`cmake --preset linux-x86-64`, `cmake --build --preset linux-x86-64-dbg`), exercise the named path through real app input, inspect both themes at native 320×170 and run the specified fixtures in addition to `bash tests/check-input-router.sh` and `bash tests/check-track-canvas.sh`. Add focused command-to-state and drawing assertions for the behavior being added. Repeat the named hands-on sequence on a matching ARM64 build using the physical letter, modifier and number rows. A gate passes when controls, audible/model results, undo/reload where applicable and render agree, and SEQ boot, ED/playing separation, instant Space and panic still work. Record build identity, input source, results and unavailable external equipment explicitly. Verify each coherent change, stage its changed paths with `git add --`, review staged diff/list and `git diff --cached --check`, commit with `git ci -m "<brief change comment>"` and report hashes. No publishing.

#### 4.1 ENG control surface for AMY and drums

From the accepted baseline implement a vertical slice through input, model and pixels. First enumerate engine controls using session descriptor/banks and actual kit voice metadata (including kit-wide controls); exclude insert addresses. Keep selected scope, in-scope page and focused parameter distinct from the encoder bank. Derive an eight-entry snapshot of real control indices, names, formatted values, normalized Base and effective positions using `control_base/value/normal/text`. Reuse the AUTO control mutation path (`PolyphonicSession::set_control`) and `control_adjust` for native ranges. Editing a stored Base must start at Base, never bake the playback tick into the project. Respect write-enable, override and resume semantics.

E opens cards, Tab alternates row-2 scope and cards. Z/C chooses adjacent scope, resetting page and card; in grid F/X moves one row, Z/C one column, clamped to real entries. 3/9 page within scope, K/N coarse +/−10 and M/B fine +/−1 descriptor steps. Use `eng_synth`, `eng_drum` and `drawSliderGrid`: x=6/162, y=round(37+28.5r), 152×26, two columns, four rows. Draw Base bar and separate live tick, patch/voice budget or selected kit/voice in context. Bind 4 ENG/KIT to engine/patch selection, 5 VCE to voice/capture or drum voice selection, 6 LRN to `learn_cc` for focused available control, 7 INT to confirmed scope factory reset, 8 RTE to FX (drum map destination once 4.5 lands). Use existing replacement/voice restrictions and release gates before engine replacement. Clear stale Learn on target loss. Shift auditions through the existing held-key path.

**AR4-A correction.** Restore native parameter identity across partial-page round trips and keep ENG snapshots read-only. Use the saved-value reproducer in the checkpoint record.

Gate: AMY mono/poly and small plus large Schwung kits. Reach first/last real parameter, verify unused cells inert, page without changing values, alter cutoff while automation plays and compare Base/tick before/after resume. Learn CC, reset/cancel/undo and save/reopen. Test all five physical labels and hold/release F under Shift. Run parameter-card and polyphonic-engine checks alongside the shared gates.

Use `InstrumentDescriptor` in `src/instrument/catalog.h`. A kit-wide parameter has voice 0; a voice-specific parameter identifies its voice by MIDI note. Join to `InstrumentVoice::note`, retain descriptor ordering and filter with `control_available`. Reconcile scope and selection in `TrackViewModel::select`, after replacement and after history restore. In `track_input.cpp` handle native ENG before the generic property/page fallbacks. Preserve other track types until their own packages. For 4 ENG/KIT offer the installed native choices using `change_track_patch/change_track_type`; the current `Browser::Assign` lists LV2 only. For 5 VCE reuse `set_voice_mode`, `lab_change_voices` and `capture_mode`; show the actual resource counts from `lab_voices/lab_oscillators`. Use `ask` and `reset_parameters` for 7 INT: reset the selected scope’s available Base controls in a single history operation and preserve authored automation and CC assignments. Verify an adjacent voice’s Base is unchanged.

#### 4.2 ENG LV2 instruments and assets

After 4.1 adapt the same cards and focus to `eng_lv2`. Enumerate instrument catalog only, group real input ports by metadata, stable ungrouped fallback in descriptor order. Preserve symbol identity across paging; format enum, toggle, integer and logarithmic controls from metadata. Row 2 displays plugin name, health, group and actual page count. 4 PLG selects by URI (F/X browse, Enter choose, Esc return); confirm replacement before mutating. 5 VCE sets voice/capture, 6 LRN learns selected port, 7 SMP and Enter on the asset card open the sample path prompt for supported plugins; expose every port even when an asset card occupies a cell. 8 INT confirms reset/retry. Unsupported sample selection shows reason.

**AR4-A correction.** Complete the external MIDI path at LV2 replacement, reset/retry and staged sample publication. Retest through `PolyphonicSession::midi` with a complete note-on queued before handoff, an unrelated track sharing the input, and a fresh same-pitch attack/release afterward. Preserve input ordering and parser continuity. Retain the passing queued-key and registered-source checks. The focused-port notice finding remains deferred as non-blocking. For both ENG correction packages, verify each coherent change, stage its changed paths with `git add --`, commit with `git ci -m "<brief change comment>"` and report the commit hashes.

Reuse `PolyphonicSession::replace_plugin/reset_plugin_state/plugin_sample/save_plugin_states`, `Prompt::Sample`, LV2 probe, worker and state:path handling. Show pending until completion; prevent overlapping mutations; preserve recoverable stored state on missing plugin, invalid WAV, failed probe or oversized asset. Keep 8 MiB/instance and 32 MiB/project bounds and existing temporary-directory ownership. Gate: run check-lv2-workflow.py against the simulator, select an installed synth, edit/learn a port, load a WAV into samplv1, save and reopen without the source WAV; compare playback, failed load and missing-plugin recovery. Repeat picker, audition and reload on Zero against its installed inventory.

Start with `TrackViewModel::browser_action` and `snapshot` in `src/viewmodel/track_viewmodel.cpp` and the session methods in `src/model/polyphonic/session.cpp`. Keep only selection and display text in the view; the existing host in `src/instrument/lv2_host.cpp` owns instances, state mapping and worker processing. On replacement/cancel, assert project owner ID and pattern IDs survive. Run the sampler case explicitly with `python3 tests/check-lv2-workflow.py build/linux-x86-64/Debug/zeroacid --sampler`; inspect the reopened project and audition the embedded sample.

#### AR4-A · Instrument editing before insert controls

- **Entry evidence.** Review the 4.1 and 4.2 commits, native/LV2 package results and owner checks for the identified ARM64 builds. This is the point where FX begins reusing the ENG control surface.
- **Scope.** Trace a native drum control and a grouped LV2 port through router, VM, descriptor lookup, session edit, history and canvas. Follow samplv1 replacement, failure and reload through the host and project reader.
- **Acceptance.** The focused parameter survives paging by identity. Automation can move the effective tick independently of Base; an edit, reset or undo touches precisely its advertised scope. Learn and held-note releases follow their owning track. Renderer snapshots are read-only. Sample loading and plugin discovery introduce no allocation or blocking in audio callbacks.
- **Regression coverage.** Run the router, track-canvas, parameter-card and polyphonic-engine checks and the 4.2 sampler workflow. During playback inspect a different editing pattern, change an ENG Base, resume automation and reopen the project with the source WAV absent. Check notes, assignments and embedded sample playback.
- **Proceed.** Start 4.3 after AR4-A passes and both instrument packages have owner acceptance. Record a failed identity, undo or asset round trip against its owning ENG package before extending the same controls to inserts.

#### 4.3 ROUTE/FX page 1

After 4.1–2 wire R to page 1, 3/9 to adjacent hub page, Tab left/right. Use `fx_slots/drawFxSlots`: slots at (6,38+28i), 124×25, pane (134,38) 180×109, three visible sliders at (139,57+29i), 170×25. Row 2 follows IN → four slots → MIX. F/X selects slot or scrolls through all available parameters; B/M and N/K edit selected slider using session native adjustment. 4 BYP toggles selected occupied slot. 5 LOD lists seven internal effects and discovered effect URIs with INT/LV2 labels and unavailable reasons. Enter loads, Esc restores focus. 6 MOV previews F/X destination, Enter commits, Esc cancels. 7 INT confirms factory parameter reset; 8 REM confirms removal including affected bindings/automation. External MIDI shows routing-only explanation and retains paging.

Call `session_fx.cpp` methods `set_fx_slot/bypass_fx_slot/move_fx_slot/fx_slot_parameter/capture_fx_state`; retain address remapping, state and history across move and undo. Prepare/probe outside rendering; failed load leaves prior slot intact. Keep AMY pre-pan, drum/plugin pre-mix and lazy/tail bypass as shipped. Gate: run check-track-fx.sh and check-lv2-effects.sh, load internal + LV2, bind automation, move during playback, reset/remove/cancel/undo, compare heard sequence and saved/reopened order. Repeat on device with installed supported FX, empty slots and MIDI track.

Bind the left selection to a physical slot 0–3. Recompute the right-side display indices after every load, removal, reorder and history restore using `PolyphonicSession::control_index/control_address` in `src/model/polyphonic/session_fx.cpp`. Use `src/instrument/track_fx.h` descriptors and `lv2_effects()` for browser entries. Losing or cancelling a destination restores the original slot focus. In `tests/track-fx.cpp` cover the same bound parameter before and after moving its slot, including the undo round trip. A bypassed slot retains its stored values.

#### 4.4 ROUTE/FX page 2

After 4.3 use `fx_macros/drawFxMacros` and 4.1 grid geometry, M1..M8 row-major, label Q/A through I/K, resolved target/value and CC; show receive channel/thru. F/Z/X/C focus, B/M or N/K preview by editing the resolved control. 4 TGT or Enter opens engine/FX target list with stable slot and parameter, 5 LRN arms receive-channel Learn, 6 CLR removes selected binding/CC, 7 8EN steps the existing encoder bank, 8 DEF restores engine defaults with confirmation. Esc leaves target unchanged. Display unmapped/missing distinctly; learning with no target is inert.

Use `MacroBinding`, `set_macro_binding/macro_control`, Alt Macro dispatch, `select_encoder_track/encoder_frame` and session Learn. Auto resolves a default; implement explicit Unmapped if required for CLR, preserving old Auto values when reading v6–9. Keep device enable/port in Setup. CC learning targets the resolved control; disambiguate shared targets and disclose affected CC on clear. Respect reserved CC64 and 120–127. Test encoder seeded first frame, track switch, eight independent bindings, empty target, undo/defaults, FX move/remove and round trip. Gate on simulator with synthetic MIDI/encoder frames then real Zero Grove I2C1 0x41 and MIDI CC changing the same audible target as Alt; verify one undo per continuous gesture.

Implement in order: resolve target, bind/clear/default, route Learn, then compare Alt and encoder edits. The baseline `PolyphonicSession::learn_cc/control_cc/midi_cc` in `session.cpp` resolves engine controls only. Extend binding storage and incoming dispatch for FX targets, using slot plus parameter identity; test CC after move, replacement and reload. Update validation and serialization together in `track_project.cpp/track_file.cpp` for new binding values. Drive Alt through `TrackViewModel::performance`, encoder changes through `encoder_frame`; compare the resolved target’s Base, effective value and history after both inputs.

#### 4.5 External MIDI ENG and ROUTE/FX page 3

After 4.4 share one field implementation across `eng_midi` and the hub. ENG cards in canonical order: port/send channel/program/sync over four configurable CC sliders. 4 PRT cycles endpoint, 5 CHN selects receive/send/thru, 6 CC# assigns focused CC number, 7 SNC cycles Off/Clock/Clock+Transport, 8 RTE opens page 3. Enter cycles discrete setting or sends displayed program. Use `change_channel/change_output/change_program/change_output_cc` and existing global sync/device ownership. PC display 1–128 maps to wire 0–127; receive/send 1–16. Preserve disconnected endpoint selection and suppress self-echo.

Proposed page 3 uses row 2 for route summary, routing cards in the same grid, Tab switches to pad map on drums. Display 16 cells in two physical rows of eight (x=4+39c, y=40/94, 37×48), Q..I above A..K, lane name, input/output notes. F/X vertical, Z/C horizontal, B/M fine and N/K coarse bounded to 0–127. Proposed softkeys 4 PRT, 5 CHN, 6 THR, 7 SNC, 8 IN/OUT in pad focus or CC# in routing focus. Missing kit lanes stay disabled. 3/9 always page the hub. Restore focus on Tab. Enforce kit mapping validity; reject ambiguous input duplicates without partial changes.

`TrackPart::drum_input` stores zero=kit default, otherwise pitch+1. Add independent output mapping at MIDI emission only, with matching note-off ownership across edits; keep authored pitches and internal kit playback intact. Extend versioned reader/writer and history for new project data, default existing projects to original routing; agree outbound port policy before enabling this path. Test old fixtures and both mapping directions including pitch 0/127, monitor off still recording, channel changes during held/sustained notes, clock/SPP and disconnect. Gate: check-external-core.sh, check-external-midi.py, MIDI capture loop with external track plus drum pad input/output, reload and verify on physical Zero.

Before implementing outbound drum routing, resolve the 4.5 decision below with the owner and put the answer here. Implement shared routing fields first, then inbound pad mapping, then outbound mapping. Use `src/model/polyphonic/midi_route.{h,c}`, `session.cpp` and `docs/external-io.md` for packet ordering, endpoint lifetime and sustain. Use the pseudo-terminal MIDI fixture on desktop. Verify the selected destination receives the mapped Note On and matching Note Off when the mapping changes between press and release. Repeat with a real endpoint at the owner gate.

#### AR4-B · Signal path and control routing before PLAY

- **Entry evidence.** AR4-A passed; 4.3–4.5 commits, the owner’s outbound drum routing decision, and their FX, encoder and external MIDI results are in the status record.
- **Scope.** Trace one insert from slot configuration to AMY pre-pan and drum/LV2 pre-mix rendering. Trace one FX parameter through automation, macro resolution, Alt, Grove, learned CC, slot move, undo and file reload. Trace a remapped pad from input to its approved output and matching release.
- **Acceptance.** All control sources address the intended parameter after reorder; removal and replacement invalidate exactly the documented bindings. Bypass preserves state, failure preserves the previous rack, and callback changes preserve real-time constraints. External MIDI stays outside audio inserts. Older projects retain their routing defaults, and remapping a sounding pad releases the original destination.
- **Regression coverage.** Run track-FX, LV2-effects, external-core, external-MIDI and track-timeline checks. Exercise a bound slot move with active automation, undo and save/reopen. Load a pre-extension project and compare its notes, routing and bindings. Compare emitted MIDI bytes before and after a channel or pad-map change with a note held. Verify the owner exercised a physical encoder and MIDI endpoint.
- **Proceed.** Start 4.6 after AR4-B passes and the covered hardware gates pass. Apply the separate owner octave decision in 4.6 before finalizing its mapping. A wrong control destination or missing Note Off blocks the dependent performance work.

#### 4.6 PLAY and shared musical key map

After 4.4–5 introduce one physical-key-to-note/pad lookup used by router dispatch, VM and labels. Keep token separate from pitch and lane, size both router and VM held collections for all keys. In PLAY consume O/P/L even for kits lacking these pads. For drums use descriptor voices, A..K = 1–8, Q..I = 9–16; no phantom lane or navigation. For melodic Chromatic use the navigation tiles: ASDFGHJKL = C D E F G A B C′ D′; QWERTYUIOP = C♯ D♯ E F♯ G♯ A♯ B C′ C♯′ D♯′ (octave decision below). Proposed scale behavior: transpose by root, snap upwards to nearest scale degree for Minor/Major/Pentatonic/Dorian and display resulting pitches. Reject out-of-MIDI-range notes, preserve release ownership when pitches coincide.

Use `drawPlay`: eight 36×20 meters from (6,37), step 39; 29×39 top keys from (6,64), step 31; 29×41 lower keys from (21,108). Drums use eight 37×39 pads per row at x=4+39c, y=64/108 below the meters. Row 2 shows scale/root/velocity/sounding chord. 3/9 octave; 4 SCL cycles the five scales, 5 ROT cycles 12 roots, 6 HLD toggles latch (retain released gates until unlatch/exit/reset), 7 VEL adjusts velocity, 8 MCR toggles meters/full labels; Tab targets controls/keys, Esc returns SEQ. Separate latch from SEQ chord-stack. Reuse `TrackViewModel::note/release`, live DUB/TAKE and panic. Shift thumb controls remain those in §1.3; pitch changes must never redirect a release. Keep preview out of ED unless existing record/step-entry rules apply.

Gate: table-test every physical key for melodic and drums in PLAY and Shift, scale/root/octave boundaries, duplicate pitches, latch and panic, modifier-up before key-up, track change and focus loss. On simulator and Zero hear real AMY, LV2, MIDI and kit playback; verify captured pitch/velocity/duration, inactive ED silence, Esc exit and 0 short/hold during performance.

Resolve the octave decision below in this plan before finalizing the note table. Start at `src/app/input_router.cpp::music_key` and the physical token arrays in `input_router.h` and `track_viewmodel.h`; implement lookup and release tests first. Then update `TrackViewModel::note/release/release_all` and snapshot/renderer together. Use `PolyphonicSession::keys_for_track` to keep the stable track owner. Check one sustained note across octave, root and track changes, and two different physical keys sounding the same pitch with independent releases.

#### 4.7 TIME drawer and performance/navigation overlays

After 4.6 complete existing `track_canvas.cpp::hud`, `TrackView::time_fields`, VM `time_underlay_`, `performance` and router states. TIME opens over current body, Esc/W restores underlay and focus. Use `drawTimeDrawer` geometry and six selectable fields, F/X rows, Z/C columns, B/M fine and N/K coarse. Bind song BPM/swing, track swing including inherit, actual metro, count-in and launch quantize; display selected field instead of a fixed first highlight. 4 TAP, 5 MTR, 6 CNT, 7 QNT, 8 MODE. Drive audible click and actual arm delay from displayed mode, preserve transport guard and immediate Space. Verify off/record/on click, off/1/2-bar count-in, IMM/BEAT/BAR launches.

Use `drawShiftHud/drawAltHud/drawGoOverlay` above the same softkey bar (x=2, width=316, y=120/114/118 respectively); modal always wins. Shift numeric events currently disappear in `music_key`; route 1/2 track, 3/9 page, 4 scale, 5 root, 6 chord-stack, 7 step+, 8 velocity, 0 DUB/TAKE, including shifted evdev symbols. Alt number row has conflicting illustrative footer actions: retain the physical key map 1–8 banked mutes or pattern queues, 9 unmute; show matching track/queue targets. Keep §1.3 Alt+Enter/Backspace, B/N/M, Z–V, O/P/L and timed momentary restoration. Ignore held mute repeats (must not enqueue patterns); verify Shift-solo on pads. G expands row 2, shows live buffer and destination, G G last screen; retain router disambiguation of track digits 3/9 versus place-bank prefixes. Direct G+4..8 collides with numeric track entry; preserve track entry and advertise the place-bank prefix. Exercise scope aliases in navigation tiles (A select all, Q quantize, R rotate, digits select beat) alongside existing verbs; scope must never steal musical notes. Changes to accepted home workflows require a reproducer and targeted regression check.

Gate: timestamped router tests at Alt tap/lock/momentary, 450 ms record and 700 ms quit boundaries; test real physical Shift latch/lock/Esc, Fn system controls and Ctrl+Esc inside every overlay. Capture snapshot, change mutes/macros, snap back then undo once during playback. Compare effective state, not just HUD strings. Recheck underlay restore from ENG, FX and each home screen.

First reconcile displayed fields with commands in `track_input.cpp::softkey/property/input`, then supply live values through `TrackViewModel::snapshot`, then update HUD and footer together. Test `InputRouter::route/tick` in `tests/input-router.cpp` for each changed event and its release. In `track_input.cpp::performance`, compare full capture/recall/undo state after a macro and mute gesture. Use the count-in actually passed to the take arming path in `track_viewmodel.cpp` and verify click and first recorded onset against the transport clock. A displayed count or click toggle alone cannot pass this gate.

#### 4.8 Integrated Phase 4 acceptance

Depends on 4.1–7. Use a disposable mixed project with mono/poly AMY, Schwung, samplv1, external MIDI, internal and LV2 inserts, macros and two distinct playing/editing patterns. Run the preceding gates together plus check-track-timeline.sh, check-polyphonic-engine.sh, check-track-workflow.py and host keyboard lifecycle checks. Exercise SEQ → ENG → FX pages 1–3 → PLAY → TIME → previous screen during playback, assign/learn, record, undo/redo, snapshot/snap-back, save/reload and replay. Compare data, emitted MIDI, audio and both theme captures; include missing plugin/endpoint and older file versions. Review render callbacks for new locks, allocations, filesystem or plugin discovery work.

Build `cmake --preset cp0-cross` and `cmake --build --preset cp0-cross-rel` using docs/rev12-build.md. Check ELF aarch64, hash candidate, probe per AGENTS.md, check active tests and run under rev with disposable project/config. Compare accepted and candidate builds on the same scene/device/route at 44.1 kHz/256 frames: idle, busy playback, held chords, continuous FX edits, sample load and recording. Capture producer times against 5.805 ms quantum, underruns, CPU, memory, lost releases and recording continuity using docs/performance-baseline.md procedures. Identify startup separately from steady playback; investigate newly reproducible regressions against baseline. Restore user session. Phase 4 closes only with mandatory paths verified on desktop and hardware and blocking regressions resolved. Phase 5 then owns global screens, packaging and final sign-off. Defer cosmetic polish and unrelated tuning.

Run from the accumulated package commits. Record exact desktop and Zero candidate hashes, scene, routing and peripheral inventory alongside the results in the status section. For every failure, record package ID, input sequence, expected versus observed result and the revision on which it last passed. Recheck the affected package and integrated sequence after fixing it. The owner approves the combined input, sound and timing results before the roadmap advances to Phase 5.

#### AR4-C · Performance and full-system integration before Phase 5

- **Entry evidence.** AR4-A and AR4-B passed. Review 4.6–4.8, the recorded keyboard-register decision, the mixed-project results, desktop and ARM64 hashes, and matched Zero timing and hardware observations.
- **Scope.** Follow physical key down/up through Shift, Alt, PLAY, modal ownership and panic; follow DUB/TAKE into transport and ED/playing pattern selection. Trace snapshot recall and its undo across engine, rack and MIDI state. Inspect the complete playback path for callback work introduced since the accepted baseline.
- **Acceptance.** Each physical key has one active interpretation; layer, octave or track changes leave no held voices or mutes. TIME settings affect actual playback and capture. Snap-back and its single undo restore the expected state. The integrated project reopens with equivalent notes, controls, routing and audio behavior. The candidate satisfies the 4.8 comparison against the same scene and device route, with every reproducible new underrun, recording discontinuity or input loss resolved.
- **Regression coverage.** Rerun the router, canvas, timeline and host-keyboard lifecycle suites and the 4.8 desktop mixed-project sequence. Compare both themes, emitted MIDI and saved state. Review owner results for physical latch/lock, momentary mute, capture, panic, busy playback and recording, including steady-state block measurements against the 5.805 ms quantum.
- **Proceed.** Record AR4-C Pass and the owner’s integrated 4.8 sign-off before marking Phase 4 complete and opening Phase 5. If a correction changes the rack, parameter or persistence contract, revisit the corresponding earlier checkpoint before closure.

**Owner decisions before the affected packages.** (4.5) External-I/O docs define outbound endpoints for external MIDI tracks, while the hub requests outbound mapping on internal drum tracks. Proposed opt-in per-drum-track destination/channel, default disconnected; confirm whether sequenced and live hits should both mirror there. (4.6) The key tiles and PLAY drawing repeat several melodic pitches across rows while the ribbon describes an upper octave. Proposed same-register rows as drawn (duplicates have independent key ownership); confirm if Q should instead start an octave above A's C♯. Neither decision blocks ENG.
