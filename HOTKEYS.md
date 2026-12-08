# Keyboard commands

[Track workspace and physical-key walkthrough](docs/track-workspace.md) · [v5 Groovebox shortcuts](docs/polyphonic.md)

## Legacy MiniAcid

This is an inventory of the current source behavior, for editing during the Zero keyboard redesign. Keys are factory defaults, not a proposed layout. `+` means held modifiers; Up/Down/Left/Right are logical arrow events. Commands depend on focus, active card and modal state. Configuration can override the actions listed in `app::Hotkeys::bindings_` in `src/app/hotkeys.h`; many other commands below are hard-coded and are not covered by that registry. The desktop virtual keypad and Linux evdev paths translate physical events before dispatch; see `src/platform/linux_input.cpp`, `src/app/desktop_virtual_keypad.cpp`, and `ShortcutController::handle_key` in `src/app/app.cpp`.

## Global, outside modal input

| Key | Action |
| --- | --- |
| Ctrl+U | Open/close external setup |
| Ctrl+Q | Quit |
| Ctrl+R | Start/stop master WAV recording (start requires playback) |
| Ctrl+S | Save current scene |
| Ctrl+P | Toggle song mode |
| Space | Play/stop |
| Esc | Open context help |
| Alt+L / Alt+M; Ctrl+Up / Ctrl+Down | Previous / next card |
| [ / ]; Ctrl+Left / Ctrl+Right | Previous / next page |
| K / L | Tempo down / up by 5 BPM |
| - / = | Master volume down / up |
| 1, 2 | Toggle mute 303 A, 303 B |
| 3, 4, 5, 6, 7, 8, 9, 0 | Toggle mute kick, snare, closed hat, open hat, mid tom, high tom, rim, clap (lane names depend on kit) |
| Alt+I / Alt+O / Alt+P | Randomize 303 A / 303 B / drums pattern |
| Ctrl+C / Ctrl+V | Copy / paste in pages that support it |
| Print Screen | Save a screenshot to `~/Pictures/Screenshots` |
| Enter | Dismiss splash; also passed to active page |

`MiniAcidDisplay::translateToApplicationEvent`, `_handleGlobalKeyEvent`, and `handleEvent` in `third_party/miniacid/src/ui/miniacid_display.cpp` define dispatch and precedence. Meta is also accepted for several Ctrl shortcuts in the underlying display. Ctrl+J is translated there to legacy recorder events; the application uses Ctrl+R for master recording. Ctrl+X/Z are translated to cut/undo events, principally used by Song. Help and modal input intercept keys before normal global dispatch. Some global shortcuts consume keys before page handlers, so a raw page mapping is not necessarily reachable in every context.

## Common focus and controls

`Container::handleEvent` in `third_party/miniacid/src/ui/ui_core.h`: Tab / Shift+Tab moves focus forward / backward. Focused bank and pattern bars use Left/Right to move the cursor, Enter to select (`bank_selection_bar.cpp`, `pattern_selection_bar.cpp`); Up/Down can move focus between bars and editor. Focused knobs use Up/Down to increase/decrease; combo boxes use Up/Down to change selection. The page may handle arrows before its children. Repeat behavior is filtered by `MiniAcidDisplay::canRepeat` and by individual handlers; Linux input provides software repeat when the device does not provide kernel repeat.

## 303 A and 303 B: Params card

`Synth303ParamsPage::handleEvent`, `third_party/miniacid/src/ui/pages/tb303_params_page.cpp`; pairs are increase/decrease.

| Key | Action |
| --- | --- |
| Left / Right | Previous / next focused control |
| Up / Down | Increase / decrease focused control |
| D or A / Z | Cutoff |
| F or S / X | Resonance |
| G / C | Envelope amount |
| H / V | Decay |
| T / Shift+T | Oscillator next / previous |
| M / N | Toggle delay / distortion |

A and S are extra increase aliases in `zero_keys.h`, not separate registered override actions. Shift handling follows translated characters and is not uniform across all controls.

## 303 A and B: Output card

A / Z increases / decreases synth output volume. `SynthOutputPage::handleEvent`, `tb303_params_page.cpp`.

## 303 pattern editor

`NotesPatternEditPage::handleEvent`, `third_party/miniacid/src/ui/pages/pattern_edit_page.cpp`, and `zero_keys::patternEdit` in `third_party/miniacid/src/ui/zero_keys.h`.

| Key | Action |
| --- | --- |
| Arrow keys | Move step cursor, or navigate focused bank/pattern bar |
| Q / W | Toggle slide / accent at current step, except on the pattern row where they select patterns 1 / 2 |
| E R T Y U I | Select patterns 3–8 (Q/W select 1–2 when pattern row focused); disabled in song mode |
| D or A / Z | Step semitone up / down; initializes a blank note from remembered note |
| F or S / X | Step octave up / down |
| Backspace | Clear step note |
| Alt+D / Alt+C | Transpose pattern up / down |
| Alt+F / Alt+V | Rotate pattern right / left |
| Alt+R or apostrophe | Repeat first half into second half |
| Ctrl+C / Ctrl+V | Copy / paste pattern and automation |

## Drum sequencer: pattern card

`DrumSequencerMainPage::handleEvent`, `third_party/miniacid/src/ui/pages/drum_sequencer_page.cpp`. Arrows move the step/voice cursor or navigate the focused bank and pattern bars; Enter toggles a hit when the grid is focused. W toggles accent except when the pattern row is focused, where it selects pattern 2. Q/E/R/T/Y/U/I select patterns 1/3–8; pattern selection is disabled in song mode. Alt+D/C move rows up/down, Alt+F/V rotate right/left, Alt+R or apostrophe repeats half; Ctrl+C/V copy/paste. The number-key bank shortcuts in the source are commented out, while global number keys mute lanes.

## Drum settings card

`DrumSettingsPage::handleEvent`, `drum_sequencer_page.cpp`: Left/Right focus previous/next control; A/Z drive, S/X compression, D/C sustain, F/V reverb mix, G/B reverb tail, each increase/decrease. Focused controls also have their own arrow handling.

## Automation cards: bass and drums

`PatternAutomationPage::handleEvent`, `DrumPatternAutomationPage::handleEvent`, and `AutomationLaneEditor::handleEvent` in `third_party/miniacid/src/ui/pages/` and `components/automation_lane_editor.cpp`. Pattern and bank bars use the common navigation above. Q/W are reserved except when the pattern row is focused; E/R/T/Y/U/I select patterns 3–8. With the lane editor focused: Left/Right move the time cursor, Up/Down change value, Alt+Left/Right jump to previous/next point, Enter toggles a point and Backspace deletes it. On the drum automation parameter selector, Enter toggles the selected lane when applicable. Review the lane editor's modifier branches when changing coarse/fine adjustment.

## Song page

`SongPage::handleEvent`, `third_party/miniacid/src/ui/pages/song_page.cpp`: arrows move the cursor; Shift+arrows extend selection; Alt+Up/Down adjusts the pattern or playhead at the cursor. Q/W/E/R/T/Y/U/I assign patterns 1–8, Backspace clears a pattern, M toggles song mode, and Enter toggles it when the mode button is focused. Ctrl+L toggles looping; Ctrl+C/X/V/Z copy/cut/paste/undo selections. Global Ctrl+P also toggles song mode.

## Project page and dialogs

`ProjectPage::handleEvent`, `third_party/miniacid/src/ui/pages/project_page.cpp`: Left/Right select Load, Save As, New; Enter activates. In Load, Up/Down selects a scene, Left/Right selects list/cancel, Enter loads or cancels, Backspace closes. In Save As, arrows move among name, randomize, save and cancel; printable characters edit the name when focused, Backspace deletes or closes depending on focus, Enter activates the focused action. Modal input is routed directly to the page before global commands except Esc; check `MiniAcidDisplay::handleEvent` when changing escape behavior.

## Waveform and help

`WaveformPage::handleEvent`: Up or Down cycles waveform color. Context help (`MultiPageHelpDialog::handleEvent`, `pages/help_dialog.h`) uses Left/Up for previous help frame, Right/Down for next, Esc to close. Help text is generated from both the hotkey registry and page-specific drawing, so changing a command requires updating both where applicable.

## External setup overlay

`ExternalSetup::handle`, `src/app/external_setup.cpp`: Ctrl+U opens/closes setup, Ctrl+S saves, Esc closes or cancels a text edit, Up/Down selects a row, Left/Right changes a value or cycles a discovered port, Enter toggles a boolean or starts/finishes text editing. In text editing, printable characters insert and Backspace deletes. Ctrl+Q remains available. Setup uses dialog remapping rules in `Hotkeys::resolve`.

## Remapping notes

The configurable registry rewrites matched input to factory events before page dispatch, and rejects conflicting overrides; see `Hotkeys::parse`, constructor, and `resolve`. Its collision check does not cover every hard-coded page key or alias. Global and dialog actions also restrict unmodified printable overrides. Some bindings are represented in multiple places: registry, `zero_keys.h`, page event handlers, help frames, and input translation. A redesign should audit all of those together, including Ctrl/Meta aliases, modifier-sensitive scancodes, repeat, modal precedence, and physical Zero key availability. This inventory is a source review; physical key availability and every focus path have not been independently tested.

System controls work on every card, in Legacy, and while help or a dialog is open:

| Physical keys | Action |
| --- | --- |
| Fn+A | Toggle system audio mute (once per press) |
| Fn+S / Fn+D | Lower / raise active system output volume |
| Fn+U / Fn+I | Lower / raise physical screen brightness |

Hold an adjustment key to repeat. Steps are 5 percentage points; volume is bounded to 0–100% and brightness to 10–100%. Each change reads the system value again. A brief indicator confirms the result. The `global.system_*` actions in `zeroacid.conf` accept alternate bindings; physical system keys remain reserved.

In the v5 Groovebox, **Alt+1 / Alt+2** select the previous or next track and **Alt+3 / Alt+4** jump by one bank of eight. **1 / 2 / 6** select tracks 1, 2, and 3. **Ctrl+Y** opens the mixer and **H** switches between the scrolling overview and track settings. In the mixer, **G / S** toggle mute and solo, and **K / L** move the selected track without changing its identity. Open Files with **Ctrl+O** and use **G** for the 16-track groove, **E** for the 16-channel MIDI template, or **X** for the 32-track mixed project. The templates target `CH345:0`; choose a different destination on the MIDI card if needed.


## Independent-track editing

| Keys | Action |
| --- | --- |
| Ctrl+Z / Ctrl+Y | Undo / redo a project edit while stopped |
| Ctrl+C / Ctrl+V | Copy / paste a track, track configuration, or pattern in context |
| Ctrl+B | Patterns |
| Q / C / U / W on Patterns | Quantize / Clear / Clear Notes / Clear Automation and CC |
| O / I on Patterns | Double / Halve |
| T on Patterns / Ctrl+Shift+G | Change capture mode for the pattern / all patterns on the track |
| Ctrl+Shift+Y | Mixer |
| Ctrl+Shift+K / Ctrl+Shift+L | Decrease / increase track swing |
| Esc / Enter in confirmations | CANCEL / DO IT |

Set capture mode before creating a track with **Tab** in the name prompt or
**Ctrl+Shift+G** in Add LV2. The [track workspace guide](docs/track-workspace.md)
describes the timing grid, clear ranges, memory limits and copy destinations.
