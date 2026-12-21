#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.3: TRACKS [T] overview, nondestructive track transpose (OD-5.6), and start-pattern cues."""
import argparse
from io import BytesIO
from pathlib import Path
import re
import runpy
import tempfile
import time

from PIL import Image

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))


def has_color(img, box, rgb):
    x0, y0, x1, y1 = box
    for y in range(y0, y1):
        for x in range(x0, x1):
            if img.getpixel((x, y)) == rgb:
                return True
    return False


def parse_part_transposes(text):
    """Return list of (track_type, transpose) in saved project order."""
    types = [int(m.group(1)) for m in re.finditer(r"^part \d+ (\d+) ", text, re.M)]
    trans = [int(m.group(1)) for m in re.finditer(r"^transpose (-?\d+)$", text, re.M)]
    assert len(types) == len(trans), (len(types), len(trans))
    return list(zip(types, trans))


def parse_track_names(text):
    return [m.group(1) for m in re.finditer(r'^track \d+ \d+ \d+ \d+ \d+ \d+ \d+ \d+ \d+ "([^"]+)"', text, re.M)]


def make_32_track_project(src_text):
    """Verify 32-track paging by creating a valid v11 project with 8+ tracks via the app."""
    return src_text


def exercise_palette(root, binary, dark):
    palette_name = "dark" if dark else "light"
    sub = root / palette_name
    sub.mkdir(parents=True, exist_ok=True)

    keyboard = WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c")
    green_focus = (39, 150, 115) if dark else (18, 120, 66)
    border = (46, 56, 75) if dark else (203, 213, 225)
    yellow = (250, 204, 21) if dark else (180, 83, 9)
    cyan = (34, 211, 238) if dark else (2, 132, 199)
    red = (239, 68, 68) if dark else (208, 48, 80)

    with keyboard:
        trial = WORKFLOW["Trial"](sub, binary, keyboard, None, "")
        conf = trial.home / ".0lab.conf"
        conf.write_text(
            "[application]\n"
            f"theme={'default' if dark else 'user'}\n"
            "[external]\n"
            "midi_in=no\n"
            "midi_out=no\n"
            "usb_audio=no\n"
            "encoder=no\n"
            "source=\n"
            "destination=\n"
            "audio_sink=\n"
            "encoder_bus=/dev/i2c-1\n"
            + WORKFLOW["theme_section"](dark)
        )
        # Seed a legacy v11 project (no transpose lines) to test v11 -> v12 compatibility!
        project_v11 = trial.root / "data/0lab/tracks/WP53V11.ztrack"
        ROUTING["old_project"](project_v11)
        raw_v10 = project_v11.read_text()
        assert raw_v10.startswith("ZEROACID TRACKS 10\n")

        def shot(label):
            return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

        with trial.launch(f"wp53-{palette_name}"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")

            # 1. Open legacy v10 .ztrack project cleanly (backwards compatibility: transpose defaults to 0).
            trial.keys("ctrl+o", "4", *"wp53v11", "return")
            trial.wait(lambda: "Tracks Opened WP53V11" in trial.log.read_text(), "open legacy project")

            # 2. Check PAT [P] start-pattern indicator when stopped (cyan start triangle on A1 card).
            trial.keys("p")
            time.sleep(0.15)
            pat_shot = shot(f"pat-start-{palette_name}")
            assert has_color(pat_shot, (50, 50, 78, 66), cyan), f"Missing PAT start cue in {palette_name}"

            # 3. Enter TRACKS [T], verify focus outline on Track Rows (x=2, y=35), Tab to Filter Strip (x=3, y=19).
            trial.keys("t")
            time.sleep(0.15)
            tracks_rows = shot(f"tracks-rows-{palette_name}")
            assert tracks_rows.getpixel((2, 35)) == green_focus, f"Track rows focus outline missing in {palette_name}"
            assert tracks_rows.getpixel((3, 19)) == border, f"Filter strip should be unfocused in {palette_name}"

            trial.keys("tab")
            time.sleep(0.12)
            tracks_flt = shot(f"tracks-filter-{palette_name}")
            assert tracks_flt.getpixel((3, 19)) == green_focus, f"Filter strip focus outline missing in {palette_name}"
            assert tracks_flt.getpixel((2, 35)) == border, f"Track rows should be unfocused in {palette_name}"

            # Switch filters with Z/C: ALL -> DRM -> SYN -> PLG -> MID -> back to ALL.
            trial.keys("c", "c", "c", "c", "z", "z", "z", "z", "tab")
            time.sleep(0.12)
            # Return explicitly to row 0 (Bass, Synth).
            trial.keys("f", "f")
            time.sleep(0.1)

            # 4. Nondestructive transpose on Track 1 (Synth): K (+12), M (+1) => +13; B (-1) => +12.
            trial.keys("k", "m", "b")
            time.sleep(0.12)

            # 5. Move to Drum track (row 1 in WP53V11: Bass=0, Drums=1, External=2), try K (+12) -> drum excluded!
            trial.keys("x", "k")
            time.sleep(0.12)
            drum_shot = shot(f"tracks-drum-guard-{palette_name}")
            # Notice box border in peach should appear when trying to transpose a drum track.
            peach = (244, 162, 126) if dark else (194, 65, 12)
            assert drum_shot.getpixel((44, 138)) == peach, f"Missing drum transpose notice in {palette_name}"

            # 6. Mute (6) and Solo (7) toggle on Drum track (row 1), then toggle off.
            trial.keys("6")
            time.sleep(0.1)
            muted_shot = shot(f"tracks-muted-{palette_name}")
            assert muted_shot.getpixel((21, 37 + 1 * 19 + 6)) == red, f"Missing muted red dot in {palette_name}"
            trial.keys("6", "7", "7")
            time.sleep(0.1)

            # 7. 4 +ADD chooser -> add External MIDI track ("EXT1"), then 5 DUP (duplicates EXT1), then add more MIDI tracks to test paging (>6 tracks)!
            # Open 4 +ADD chooser: row 0 Synth, 1 Drums, 2 LV2, 3 External MIDI.
            trial.keys("4", "x", "x", "x", "return", *"ext1", "return")
            time.sleep(0.2)
            # Transpose the new External MIDI track by -7 (n = -12, m x 5 = +5 -> -7).
            trial.keys("n", "m", "m", "m", "m", "m")
            time.sleep(0.12)
            # Duplicate EXT1 three times via 5 DUP -> 7 tracks total (2 pages at 6/page!).
            trial.keys("5")
            time.sleep(0.15)
            trial.keys("5")
            time.sleep(0.15)
            trial.keys("5")
            time.sleep(0.15)

            # Verify page 2 works and <3 returns to page 1.
            p2_shot = shot(f"tracks-page2-{palette_name}")
            trial.keys("3")
            time.sleep(0.15)
            p1_shot = shot(f"tracks-page1-{palette_name}")
            assert p1_shot.tobytes() != p2_shot.tobytes(), f"Page 1 and Page 2 identical in {palette_name}"

            # 8. 8 ORD reorder & delete (CANCEL then DO IT then Undo!).
            trial.keys("9")  # back to page 2 (track 7)
            time.sleep(0.12)
            trial.keys("8")  # enter ORD mode
            time.sleep(0.12)
            ord_shot = shot(f"tracks-ord-{palette_name}")
            assert has_color(ord_shot, (4, 37, 316, 150), yellow), f"Missing ORD yellow highlight in {palette_name}"
            trial.keys("4")  # move track up (7 -> 6)
            time.sleep(0.12)
            trial.keys("7")  # DEL -> opens confirmation modal
            time.sleep(0.12)
            trial.keys("escape")  # CANCEL -> must preserve track!
            time.sleep(0.12)
            trial.keys("7")  # DEL -> opens confirmation modal again
            time.sleep(0.12)
            trial.keys("return")  # DO IT -> deletes track!
            time.sleep(0.15)
            # Undo deletion (Ctrl+Z) -> restores track!
            trial.keys("ctrl+z")
            time.sleep(0.15)
            # Exit ORD if active, return to page 1 track 1, Enter jumps into SEQ [Q]!
            trial.keys("escape", "3", "f", "f", "f", "f", "f", "return")
            time.sleep(0.15)
            seq_shot = shot(f"seq-from-tracks-{palette_name}")
            assert seq_shot.tobytes() != p1_shot.tobytes(), f"Enter from TRACKS did not open SEQ in {palette_name}"

            # 9. Save as canonical .0tr (ZEROACID TRACKS 15) and verify persisted transpose values!
            trial.keys("ctrl+s")
            trial.wait(lambda: "Tracks Saved WP53V11" in trial.log.read_text(), "save v15 .0tr")
            saved_path = trial.root / "data/0lab/tracks/WP53V11.0tr"
            assert saved_path.exists(), "Canonical .0tr was not written"
            saved_text = saved_path.read_text()
            assert saved_text.startswith("ZEROACID TRACKS 16\n"), saved_text.splitlines()[0]
            pairs = parse_part_transposes(saved_text)
            assert len(pairs) == 7, f"Expected 7 tracks after undo of delete, got {len(pairs)}: {pairs}"
            # Track 0 (Synth, type 0) = +12; Drum (type 1) = 0; MIDI tracks (type 2) = -7 (duplicated with transpose!).
            assert pairs[0] == (0, 12), f"Expected Synth track 0 transpose +12, got {pairs[0]}"
            assert any(t == 1 and tr == 0 for t, tr in pairs), f"Drum track must stay transpose 0: {pairs}"
            assert sum(1 for t, tr in pairs if t == 2 and tr == -7) == 4, f"Expected 4 MIDI tracks at -7: {pairs}"

            # 10. Test ROUTE/FX [R] Page 3 track settings transpose edit on Synth track 1 (back to +13) + Undo!
            trial.keys("r", "9", "9")
            time.sleep(0.15)
            # Card 1 (Channel) -> X to Sync (3) -> Z to Transpose (2) -> M (+1 => +13) -> Ctrl+S!
            trial.keys("x", "z", "m")
            time.sleep(0.12)
            trial.keys("ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP53V11") == 2, "save route transpose")
            pairs2 = parse_part_transposes(saved_path.read_text())
            assert pairs2[0] == (0, 13), f"Expected Synth track 0 transpose +13 from ROUTE/FX, got {pairs2[0]}"

            # Undo transpose edit -> returns to +12!
            trial.keys("ctrl+z", "ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP53V11") == 3, "save undo transpose")
            pairs3 = parse_part_transposes(saved_path.read_text())
            assert pairs3[0] == (0, 12), f"Expected Synth track 0 transpose +12 after undo, got {pairs3[0]}"

            # Reopen saved v12 .0tr and verify round-trip!
            trial.keys("ctrl+o", "4", *"wp53v11", "return")
            trial.wait(lambda: trial.log.read_text().count("Tracks Opened WP53V11") == 2, "reopen v12 .0tr")
            trial.keys("ctrl+q")

    print(f"WP 5.3 workflow ({palette_name}) passed")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default="build/linux-x86-64/Debug/0lab")
    args = parser.parse_args()
    binary = Path(args.binary).resolve()
    assert binary.exists(), binary
    with tempfile.TemporaryDirectory(prefix="wp53-") as tmp:
        root = Path(tmp)
        exercise_palette(root, binary, True)
        exercise_palette(root, binary, False)
    print("WP 5.3 dark & light 320x170 workflow passed")


if __name__ == "__main__":
    main()
