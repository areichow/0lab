Font mapping

- compact 6×10 → Greybeard-11px.ttf@11px
- regular 7×13 → Greybeard-13px.ttf@13px
- bold 7×13 → Greybeard-13px-Bold.ttf@13px

All 95 printable ASCII glyphs were rendered per role. Preserved cell geometry, advances, screen layout, navigation, colors, and separate Phosphor icon assets.

Visual findings

- Clipping (1 px top edge only):
  - compact: ', (, ), /, [, \, ], i, j, {, |, }
  - regular / bold: (, ), /, [, \, ], {, |, }
  - Cause: Greybeard ascender metrics are one pixel taller than the preserved Dina role cells at native sizes (9+2=11 vs 10-row compact, 11+2=13 vs baseline row 10 for 13-row roles).
  - Visible effect: brackets lose their top serif, and compact i/j dots are clipped. Other clipped glyphs are only marginally affected.
- Overflow/geometry: No text overflow, wrapping changes, or layout/baseline drift observed across all 33 dark and light screens.
- Readability: Good overall. Greybeard’s unslashed 0 reduces 0/O distinction compared with Dina, and the bold face is relatively subtle.

Dina restoration verification

./tools/generate-fonts.sh --restore rebuilt cleanly. Restored rendering matched the repository reference screenshots pixel-for-pixel on all non-host-dependent screens.

Usage

# Apply a TTF/OTF family (auto-discovers sibling variants and fits roles)
./tools/generate-fonts.sh /path/to/font.ttf

# Override individual roles
./tools/generate-fonts.sh --compact /path/to/small.ttf /path/to/regular.ttf

# Restore original Dina
./tools/generate-fonts.sh --restore

# Rebuild workstation app
cmake --build build/linux-x86-64 --target 0lab

Re-running the generator for Greybeard reproduces src/view/font_active.h byte-for-byte. Stopped at the experimental build inspection boundary.


---

User asks which specific TTF files to pass for small and regular to run 
generate-fonts.sh for Greybeard. Need answer with exact paths/options.  
They mention 11px height looks off and will try 10px small font. For
Greybeard:
- compact/small: Greybeard-11px.ttf
- regular: Greybeard-13px.ttf
- bold: Greybeard-13px-Bold.ttf

If passing single argument, base scans siblings and picks per role. Best
command:
./tools/generate-fonts.sh .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-13px.ttf

It auto-discovers 11px and 13px-Bold siblings. Or explicit:
./tools/generate-fonts.sh --compact .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-11px.ttf --regular .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-13px.ttf --bold .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-13px-Bold.ttf

But careful: script's explicit override uses base = args.font or first override; with --compact first override as base, family candidates all Greybeard; fine. Note explicit path with declared 11px etc. If user want try 10px small from other font: use --compact /path/to/font-10px.ttf -- regular Greybeard-13px.ttf --bold Greybeard-13px-Bold.ttf? But family discovery base from compact would be different family, and regular/bold overrides are explicit, so okay. However for mixing families, base famil candidates irrelevant because all roles overridden. If only --compact override and a font positional, regular/bold from base family. The question specifically "To run generate-fonts.sh for greybeard, which specific ttf files should I pass for small and regular?" Answer exact.

Also note filename naming: tool detects "11px"/"13px" and uses those native sizes. If they find a 10px file, pass it as --compact; but role cell remains 6x10 and baseline row 8; if 10px metrics ascent maybe 8+2=10, no clipping. For regular maybe a 12px font? But role cell regula is 7x13, 12px would leave extra row; not necessarily bad but glyphs smaller. They only asked Greybeard specific files.

We should keep concise. No tool needed. Could confirm paths exist. Maybe list with exact absolute path. Also mention single-arg command auto-pick those. They said "which specific ttf files should I pass for small and regular?" likely answer: small = Greybeard-11px.ttf, regular = Greybeard 13px.ttf. Bold = Greybeard-13px-Bold.ttf. Mention compact = small.

Maybe they want to test other fonts: To use a 10px small from another family plus Greybeard regular, command. But don't overreach. Provide both.

Also potential issue: If passing only one Greybeard file, family discovery picks 11px for compact and 13px for regular. So easiest. If explicit flags, note --compact is small role and --regular is regular.

Let's craft.


For Greybeard, the role-to-file mapping is:

 ┌────────────────────────────────┬────────────────────────────────────────┐
 │ Role                           │ Greybeard file                         │
 ├────────────────────────────────┼────────────────────────────────────────┤
 │ compact / small                │ Greybeard-11px.ttf                     │
 ├────────────────────────────────┼────────────────────────────────────────┤
 │ regular                        │ Greybeard-13px.ttf                     │
 ├────────────────────────────────┼────────────────────────────────────────┤
 │ bold                           │ Greybeard-13px-Bold.ttf                │
 └────────────────────────────────┴────────────────────────────────────────┘

From the repo root:

./tools/generate-fonts.sh .local/fonts/greybeard/Greybeard-v1.0.0-ttf/
Greybeard-13px.ttf

A single argument is enough: the script discovers sibling Greybeard-11px.
ttf and Greybeard-13px-Bold.ttf by family name and assigns them per role.

Explicit equivalent:

./tools/generate-fonts.sh \
 --compact .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-11px.ttf \
 --regular .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-13px.ttf \
 --bold    .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-13px-Bold.ttf

For trying a different 10 px face only for the small role while keeping
Greybeard elsewhere:

./tools/generate-fonts.sh \
 --compact /path/to/your-10px-font.ttf \
 --regular .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-13px.ttf \
 --bold    .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-13px-Bold.ttf

The role cell stays 6×10 for compact and 7×13 for regular/bold. The script
reports any remaining edge clipping after generation.

Rebuild so the generated src/view/font_active.h is compiled in, then capture all screens:

 cmake --build build/linux-x86-64 --target 0lab

 rm -rf /tmp/opencode/font-screenshots
 python3 scripts/generate-screenshots.py \
   build/linux-x86-64/Debug/0lab \
   --output /tmp/opencode/font-screenshots

 Screens land in:

 - /tmp/opencode/font-screenshots/dark/
 - /tmp/opencode/font-screenshots/light/

 For checking the compact role quickly, the screens with the most compact text are setup.png, help.png, files-projects.png, seq-mono.png, mixer.png, and pat.png.

 If you need to reconfigure first, use the existing local LVGL source:

 cmake --preset linux-x86-64 \
   -DFETCHCONTENT_SOURCE_DIR_LVGL=/home/rev/dev/0lab/.cache/linux-x86_64-deps/lvgl-src

 The generator prints any clipped compact glyphs when you run it; that output is also recorded in the header comments of src/view/font_active.h.

For Dina compact with Greybeard regular/bold:

./tools/generate-fonts.sh \
 --dina compact \
 .local/fonts/greybeard/Greybeard-v1.0.0-ttf/Greybeard-13px.ttf
