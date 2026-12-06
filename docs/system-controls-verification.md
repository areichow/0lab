# System control checkpoint

Tested December 6, 2026 against the physical Zero's PipeWire PulseAudio session and `/sys/class/backlight/backlight`. Installed application remained `0.2.1-rev19`; the standalone test used the new system-control worker compiled with the cp0-cross toolchain. This is backend verification, not verification of the installed application's Fn routing.

The keyboard `tca8418c` at `/dev/input/event3` advertises Linux codes 113, 114, 115, 224 and 225. A nonexclusive live capture was requested for Fn+A/S/D/U/I; those presses have not yet been captured. The handler maps the dedicated Linux codes and consumes system actions before all modal/editor routes. Final physical Fn verification remains outstanding.

Hardware results: default sink `alsa_output.platform-sound.stereo-fallback`; volume 90→95→90%, mute no→yes→no; brightness 80→75→80%. Original settings were restored. Desktop Debug and arm64 Release builds, system-control worker regression, parameter-card/help regression, and shared stopped/playing keyboard regression passed.

Controls use a bounded worker queue with a two-second subprocess timeout, explicit active-sink lookup, current-value reads, 5% adjustment steps, 0–100% volume and 10–100% brightness limits. Mute ignores repeats; adjustments accept repeats. `pulseaudio-utils` is a runtime package dependency. Alternate global bindings are configurable while physical dedicated keys remain reserved.

Dedicated-key UI injection on the physical Zero passed Edit, Help, naming dialog, and Legacy checks. The first run exposed duplicate handling by labwc (`wfpanelctl volumepulse`); ZeroAcid now acquires an evdev keyboard grab for its fullscreen lifetime, released when the input descriptor closes. This prevents double volume steps and double mute toggles. `tests/check-system-controls-zero.py` reproduces the isolated test and restores volume, mute, brightness, and APPLaunch. This still does not substitute for capturing the five physical Fn presses.
