# 0lab colors

0lab (formerly ZeroAcid v2) has separate palettes for the track canvas, LVGL widgets, and the desktop simulator. The 320×170 track canvas paints its own background every frame. Changing the LVGL screen background alone leaves SEQ, PAT, AUTO, and the track overlays unchanged.

## Current support and WP 5.13

The current release ships `[application] dark_mode=yes`, supports Dark and Light in SETUP, and uses Light when both configuration files omit `dark_mode`. The colors below come from the renderer. WP 5.13 will make its semantic colors configurable under `[theme]`. See the [implementation plan](v2-implementation-plan.md#wp-513--theme-configuration-and-factory-config-cleanup).

## Track canvas

The live palette is defined in [track_canvas.cpp](../src/view/screens/track_canvas.cpp). [The screen layouts](zeroacid-screen-layouts.html) provide the design reference. Colors are RGB888 hex values.

| WP 5.13 key | Default (dark) | Legacy Light | Use |
|---|---|---|---|
| `bg` | `#0F131A` | `#FFFFFF` | Canvas and sub-header |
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
| `mint` | `#35C99A` | `#18A058` | LV2 and global stripes, transport and playhead, chain enabled, Alt performance |
| `mintDim` | `#153B31` | `#DCFCE7` | Playing and performance badge fills |
| `purple` | `#C084FC` | `#9333EA` | External MIDI stripe and Shift keyboard mode |
| `purpleDim` | `#3B2454` | `#F3E8FF` | Shift mode fill |
| `yellow` | `#FACC15` | `#B45309` | Queued pattern, GO, loop-end wall, scope outline, timing, BASE and OVR, clear-range dialog |
| `yellowDim` | `#423813` | `#FEF3C7` | GO, BASE and OVR, and clear-range fills |
| `red` | `#EF4444` | `#D03050` | DUB and TAKE, automation write, muted markers, destructive confirmation |
| `redDim` | `#4A1B1F` | `#FFE4E6` | DUB, muted performance badges, and destructive confirmation fills |
| `blackKey` | `#131822` | `#E2E8F0` | Sharp pitch rows |
| `white` | `#FFFFFF` | `#FFFFFF` | Foreground on solid red for TAKE and the critical-battery badge (currently fixed) |

The splash canvas shares the corresponding track-canvas colors. Its waveform and zero glyph use the planned `splashWaveInk` role (`#000000` in both examples). The edit-focus outline derives its shade from the active accent.

## LVGL surfaces and widgets

[UI color constants](../src/view/ui_const.h) feed [the LVGL palette](../src/view/theme.cpp) and [reactive theme bindings](../src/reactive/bindings.cpp). These colors cover the screen beneath the canvas and LVGL surfaces such as the help popup, titlebar, and navbar where present.

| WP 5.13 key | Default (dark) | Legacy Light | Use |
|---|---|---|---|
| `lvglBg` | `#101014` | `#FFFFFF` | Screen background beneath the canvas |
| `lvglSurface` | `#18181C` | `#FFFFFF` | Widget surface and help popup |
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
| `helpScrim` | `#000000` | `#000000` | Help overlay behind the popup |
| `helpShadow` | `#000000` | `#000000` | Help popup shadow |

[Toasts](../src/view/widgets/toast.cpp) currently use fixed [MiniAcid colors](../third_party/miniacid/src/ui/ui_colors.h). Their planned keys use the same starting values in both examples.

| WP 5.13 key | Default (dark) and Legacy Light | Use |
|---|---|---|
| `toastPanel` | `#232632` | Body |
| `toastText` | `#ECEAF0` | Body text |
| `toastSuccess` | `#9CDEC4` | Success highlight and outline |
| `toastWarning` | `#F2BC9F` | Warning highlight and outline |
| `toastError` | `#F3A6B8` | Error highlight and outline |
| `toastNeutral` | `#A9A9BB` | Neutral highlight and outline |

The older [polyphonic card renderer](../src/view/screens/polyphonic_card.cpp) imports the MiniAcid palette. The current workspace uses the track canvas.

## Desktop simulator

[The simulator frame](../src/app/desktop_simulator_frame.cpp) switches between light and dark shell artwork and clears its outer backdrop to `#202124`. The [virtual keypad](../src/app/desktop_virtual_keypad.cpp) uses fixed translucent overlays.

| Overlay | RGB | Opacity |
|---|---|---|
| Shift | `#A000A0` | 77/255 |
| Sym | `#3976A8` | 77/255 |
| Fn | `#FF6542` | 77/255 |
| Ctrl | `#F2C500` | 77/255 |
| Alt | `#35C99A` | 77/255 |
| Pressed key | `#FFFFFF` | 51/255 |

These overlays blend with the shell artwork, so their final pixel colors vary with the shell. WP 5.13 covers the 320×170 app framebuffer. The desktop shell artwork, keyboard overlays, and image assets are outside the `[theme]` schema.

## Dark-background review

The app already has coordinated dark surfaces and dark-theme accents. Use the existing dark palette as a unit. Several light-theme fills are near-white, and several light-theme accents were chosen for those light fills.

- **Recording and destructive actions.** White TAKE text on dark-theme red measures **3.76:1**. Red on the dark red tint measures **3.80:1**. Both fall below a 4.5:1 small-text benchmark. The red hue carries meaning. A future adjustment can preserve it and improve contrast by choosing a different foreground or fill.
- **Grid and separators.** The dark border and background measure **1.58:1**, while the natural and sharp pitch row fills measure **1.06:1**. Those distinctions rely on the pitch labels, beat spacing, and selected outlines. Check the physical LCD at low brightness before relying on the fills alone.
- **Disabled text.** Dark LVGL disabled text on its surface measures **2.86:1**. Keep important instructions and status messages in normal or secondary text roles.
- **Shared colors need labels.** Peach represents edits and accents, mint represents playback and performance mode, and red represents recording, mute, and destructive actions. Keep the existing labels, icons, and position cues so color alone does not have to distinguish these states.

Ratios use opaque sRGB source values and relative luminance. They do not measure panel output or translucent SDL overlays.

## Startup and preferences

[Startup](../src/app/app.cpp) loads the factory configuration first, then the per-user configuration. The [configuration loader](../src/app/application_config.cpp) uses `~/.0lab.conf` and seeds it from `$XDG_CONFIG_HOME/0lab/0lab.conf` or the factory settings on first run (after one-way migration of any legacy ZeroAcid config). The shipped configuration is [config/0lab.conf](../config/0lab.conf). SETUP key 4 currently toggles the session's theme.

After WP 5.13, use `theme=default` or `theme=user` under `[application]`. **Default** is the built-in dark palette and applies when the setting is omitted. To configure **User**, uncomment one complete `[theme]` example in the config and set `theme=user` or choose **User** in SETUP. Each role takes one `#RRGGBB` value. The per-user block takes precedence over the factory block as a whole. A missing, incomplete, or invalid selected block falls back to Default and SETUP reports the fallback. The saved preference can still be User, so correcting the block takes effect the next time the config is loaded or User is selected. Use the legacy Light example under User to restore the former Light app colors.
