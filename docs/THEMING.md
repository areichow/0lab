# 0lab themes and colors

0lab uses a single resolved set of 54 semantic RGB888 colors across the 320×170 track canvas, startup splash, LVGL widget surfaces, and toasts. **Default** is the built-in dark palette and the sole built-in theme. **User** loads a complete `[theme]` block from `~/.0lab.conf` (or `/etc/0lab.conf` if the user file has no `[theme]` block).

## Selecting and configuring a theme

Under `[application]` in `~/.0lab.conf` (seeded from `$XDG_CONFIG_HOME/0lab/0lab.conf` or `/etc/0lab.conf` on first run):

- `theme=default` (also used when omitted or invalid): built-in dark palette.
- `theme=user`: loads the `[theme]` block from `~/.0lab.conf` if present, otherwise from the factory config (`/etc/0lab.conf` on Zero, `config/0lab.conf` on desktop).

In **SETUP `[U]`**, the `THEME` row and softkey `4 THM` toggle between `Default` and `User` with immediate redraw across all surfaces. Selecting `User` reloads the current config files from disk. Press `7 SAV` or `Ctrl+S` to persist `theme=default` or `theme=user` atomically to `~/.0lab.conf`, or `8 RST` to discard unsaved edits and restore the saved palette.

- **Complete-block validation:** The selected file must contain exactly one `[theme]` section with one occurrence of each documented key, set to an RGB888 `#RRGGBB` hex color (optional trailing ` # comment` is allowed; spaces around `=` preserve the leading `#`). Existing 41- to 44-key themes may omit `filesScrollbar`, `tool`, `toolDim`, and `param*` roles and use their Default values.
- **Precedence without merging:** If `~/.0lab.conf` contains a `[theme]` block (even an incomplete or malformed one), it replaces the factory `[theme]` block as a whole; partial blocks are never combined.
- **Atomic fallback:** If `User` is requested and the `[theme]` block is absent, incomplete, malformed, duplicated, or contains unknown/invalid keys or values, 0lab falls back to the full **Default** palette, keeps the requested `User` selection (displayed as `User (Default)` in SETUP along with the failure reason), preserves the original `[theme]` text and all other valid preferences untouched on fallback or save, and re-applies the block once corrected and reloaded or re-selected.
- **Upgrade compatibility:** The obsolete `[application] dark_mode` setting is ignored. To restore the previous Light appearance, uncomment the **Legacy Light** `[theme]` example in `~/.0lab.conf` and select `User` (or set `theme=user`).

See [config/0lab.conf](../config/0lab.conf) for two ready-to-uncomment complete `[theme]` examples (Default dark and Legacy Light).

## Track canvas and splash roles (35 keys)

Used by [track_canvas.cpp](../src/view/screens/track_canvas.cpp) and [splash_canvas.cpp](../src/view/screens/splash_canvas.cpp), backed by [theme_palette.h](../src/model/theme_palette.h). [The screen layouts](0lab-screen-layouts.html) provide the design reference.

| `[theme]` key | Default (dark) | Legacy Light | Use |
|---|---|---|---|
| `bg` | `#0F131A` | `#FFFFFF` | Canvas and sub-header background |
| `panel` | `#171D27` | `#F1F5F9` | Header, softkeys, inspectors, chain, HUDs, modal bodies, disabled steps |
| `card` | `#1B2230` | `#F8FAFC` | Controls, pattern cards, badges, graph, and fields |
| `cellOff` | `#171E2B` | `#E2E8F0` | Empty drum cells and natural pitch rows |
| `border` | `#2E384B` | `#CBD5E1` | Band separators, card outlines, beat lines |
| `borderStrong` | `#64748B` | `#475569` | Stronger outlines, including the selected AUTO column |
| `text` | `#EEF2F7` | `#1F2225` | Primary text and selected outline |
| `muted` | `#8894A8` | `#64748B` | Secondary labels, inactive pips, stopped transport |
| `peach` | `#F4A27E` | `#C2410C` | Drum and mono synth stripes, edit focus, active ribbon, hits and accents, scope pill, dirty marker |
| `peachDim` | `#4A2E25` | `#FFEDD5` | Edit badge and selected cards, muted hits, AUTO bar fill |
| `cyan` | `#22D3EE` | `#0284C7` | Poly synth stripe, ordinary poly notes, mono slides, automation curve, property, TIME and quantize |
| `cyanDim` | `#163946` | `#E0F2FE` | Property, Follow, TIME, and quantize fills |
| `filesScrollbar` | `#22D3EE` | `#0284C7` | One-pixel FILES and picker scrollbar thumb |
| `mint` | `#35C99A` | `#18A058` | LV2 and global stripes, transport and playhead, chain enabled, Alt performance |
| `mintDim` | `#153B31` | `#DCFCE7` | Playing and performance badge fills |
| `purple` | `#C084FC` | `#9333EA` | External MIDI stripe and Shift keyboard mode |
| `purpleDim` | `#3B2454` | `#F3E8FF` | Shift mode fill |
| `yellow` | `#FACC15` | `#B45309` | Queued pattern, GO, loop-end wall, scope outline, timing, BASE and OVR, clear-range dialog |
| `yellowDim` | `#423813` | `#FEF3C7` | GO, BASE and OVR, and clear-range fills |
| `red` | `#EF4444` | `#D03050` | DUB and TAKE, automation write, muted markers, destructive confirmation |
| `redDim` | `#4A1B1F` | `#FFE4E6` | DUB, muted performance badges, and destructive confirmation fills |
| `tool` | `#60A5FA` | `#2563EB` | Global tool overlays (Map Manager, MIDI Log, I2C Devices) accent and scrollbar |
| `toolDim` | `#1E3A5F` | `#DBEAFE` | Global tool overlays active badge and selection fills |
| `paramGate` | `#A78BFA` | `#7C3AED` | SEQ live gate parameter text and highlight, Copy Settings, AUTO |
| `paramGateDim` | `#292149` | `#EDE9FE` | SEQ live gate parameter background fill |
| `paramVel` | `#FB923C` | `#EA580C` | SEQ live velocity parameter text and highlight, Copy Settings, AUTO |
| `paramVelDim` | `#4A2714` | `#FFEDD5` | SEQ live velocity parameter background fill |
| `paramMicro` | `#F472B6` | `#DB2777` | SEQ live micro-timing parameter text and highlight, Copy Settings, AUTO |
| `paramMicroDim` | `#461C34` | `#FCE7F3` | SEQ live micro-timing parameter background fill |
| `paramProb` | `#34D399` | `#059669` | SEQ live probability parameter text and highlight, Copy Settings, AUTO |
| `paramProbDim` | `#143B2E` | `#D1FAE5` | SEQ live probability parameter background fill |
| `paramPitch` | `#60A5FA` | `#2563EB` | SEQ live pitch/drum parameter text and highlight, Copy Settings, AUTO |
| `paramPitchDim` | `#1A2E4C` | `#DBEAFE` | SEQ live pitch/drum parameter background fill |
| `blackKey` | `#131822` | `#E2E8F0` | Sharp pitch rows |
| `white` | `#FFFFFF` | `#FFFFFF` | Foreground on solid red for TAKE and the critical-battery badge |
| `splashWaveInk` | `#000000` | `#000000` | Legacy compatibility key; unused |

The splash canvas shares `bg`, `panel`, `card`, `border`, `text`, `muted`, `mint`, `peach`, `cyan`, `yellow`, and `purple` with the track canvas. The edit-focus outline derives its 3/4 shade from the active accent color.

## LVGL surfaces and widgets (14 keys)

Converted in [theme.cpp](../src/view/theme.cpp) and bound via [bindings.cpp](../src/reactive/bindings.cpp), [base_screen.cpp](../src/view/screens/base_screen.cpp), and [help_popup.cpp](../src/view/widgets/help_popup.cpp).

| `[theme]` key | Default (dark) | Legacy Light | Use |
|---|---|---|---|
| `lvglBg` | `#101014` | `#FFFFFF` | Screen background beneath the canvas |
| `lvglSurface` | `#18181C` | `#FFFFFF` | Widget surface and help popup panel |
| `lvglBar` | `#0F0F0F` | `#FAFAFC` | Titlebar and navbar |
| `lvglButton` | `#141414` | `#F5F5F5` | Button surface |
| `lvglBorder` | `#3D3D3D` | `#E0E0E6` | Widget outlines |
| `lvglText` | `#E6E6E6` | `#1F2225` | Primary widget text |
| `lvglTextDisabled` | `#616161` | `#C2C2C2` | Disabled widget text and help footer |
| `lvglPrimary` | `#63E2B7` | `#18A058` | Primary accent and help key labels |
| `lvglSuccess` | `#63E2B7` | `#18A058` | Success accent |
| `lvglInfo` | `#70C0E8` | `#2080F0` | Information accent |
| `lvglWarning` | `#F2C97D` | `#F0A020` | Warning accent |
| `lvglError` | `#E88080` | `#D03050` | Error accent |

## Toasts (6 keys)

Used by [toast.cpp](../src/view/widgets/toast.cpp) and updated immediately on theme change or discard.

| `[theme]` key | Default (dark) | Legacy Light | Use |
|---|---|---|---|
| `toastPanel` | `#232632` | `#232632` | Body background |
| `toastText` | `#ECEAF0` | `#ECEAF0` | Body text |
| `toastSuccess` | `#9CDEC4` | `#9CDEC4` | Success highlight and outline |
| `toastWarning` | `#F2BC9F` | `#F2BC9F` | Warning highlight and outline |
| `toastError` | `#F3A6B8` | `#F3A6B8` | Error highlight and outline |
| `toastNeutral` | `#A9A9BB` | `#A9A9BB` | Neutral highlight and outline |

## Desktop simulator

[The simulator frame](../src/app/desktop_simulator_frame.cpp) selects dark or light shell artwork from the resolved `bg` luminance and clears its outer backdrop to `#202124`. The [virtual keypad](../src/app/desktop_virtual_keypad.cpp) uses fixed translucent overlays:

| Overlay | RGB | Opacity |
|---|---|---|
| Shift | `#A000A0` | 77/255 |
| Sym | `#3976A8` | 77/255 |
| Fn | `#FF6542` | 77/255 |
| Ctrl | `#F2C500` | 77/255 |
| Alt | `#35C99A` | 77/255 |
| Pressed key | `#FFFFFF` | 51/255 |

The desktop shell artwork, keyboard overlays, and image assets are outside the `[theme]` schema.

## Dark-background contrast notes

- **Recording and destructive actions.** White TAKE text on Default red measures **3.76:1**. Red on dark red tint measures **3.80:1**. Both fall below a 4.5:1 small-text benchmark and can be adjusted in a User theme if desired.
- **Grid and separators.** Default border vs background measures **1.58:1**, and natural vs sharp pitch rows measure **1.06:1**; rely on pitch labels, beat spacing, and selected outlines at low LCD brightness.
- **Disabled text.** Default LVGL disabled text on its surface measures **2.86:1**.
- **Shared colors need labels.** Peach represents edits/accents, mint represents playback/performance mode, and red represents recording, mute, and destructive actions; keep text and position cues alongside color.
