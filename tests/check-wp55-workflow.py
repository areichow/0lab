#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.5: SONG [S] polyrhythmic arrangement matrix, OD-5.5 32-track bank paging,
silent-Continue warning (>>!), Tab header editing, section add/delete/cancel/undo, WAV capture,
and .0tr save/reload in both dark and light palettes."""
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


def track_tag(slot: int) -> str:
    return chr(ord("a") + slot) if slot < 26 else f"t{slot}"


def build_wp55_project() -> str:
    """Build a valid 26-track, 6-section polyrhythmic v12 project spanning all 4 banks."""
    count = 26
    lines = [
        "ZEROACID TRACKS 12",
        "settings 132 50 1",
        f"tracks {count} {count + 1}",
    ]
    for i in range(count):
        tag = track_tag(i)
        tid = i + 1
        if i == 0:
            lines += [
                f"slot {i} {tid} 1 0 0 0",
                f"track {tag} melody amy 31 80 0 1 0 0 Bass",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        elif i == 1:
            lines += [
                f"slot {i} {tid} 0 0 0 0",
                f"track {tag} drum 6w6 0 85 0 10 0 0 Drums",
            ]
            for kit in ("6w6", "8w8", "9w9"):
                lines += [f"part {tag} {kit}", "endkit", f"controls {tag} {kit} 0", "endcontrols"]
        elif i == 2:
            lines += [
                f"slot {i} {tid} 2 0 0 -10",
                f"track {tag} melody amy 14 76 0 2 0 0 Chords",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        elif i < 10:
            ch = (i % 16) + 1
            lines += [
                f"slot {i} {tid} 1 0 0 0",
                f"track {tag} melody amy 31 70 0 {ch} 0 0 S{tid:02d}",
                f"part {tag} amy",
                "endkit",
                f"controls {tag} amy 0",
                "endcontrols",
            ]
        else:
            ch = (i % 16) + 1
            lines += [
                f"slot {i} {tid} 0 0 0 0",
                f"track {tag} melody midi 0 70 0 {ch} 0 0 M{tid:02d}",
                f"output - {ch} 0 0 1 7 10 74",
                f"part {tag} midi",
                "endkit",
                f"controls {tag} midi 0",
                "endcontrols",
            ]

    # Pattern IDs:
    # Track 1 (Bass): pid 1 (A1, 7 steps), pid 2 (A2, 8 steps); chain: (1 x1, 2 x1)
    # Track 2 (Drums): pid 3 (A1, 15 steps)
    # Track 3 (Chords): pid 4 (A1, 16 steps), pid 5 (A2, 16 steps)
    # Track 4..26: pid 6..28 (16 steps each)
    next_pat = 29
    lines += [
        "sync 0 -",
        f"timeline {next_pat} 1 0",
    ]
    empty_fx = (
        ['fx 0 0 "" 0 0 0 0'] * 4
        + ["fx_cc" + " 0" * 16] * 4
        + ["macro 0 0 0"] * 8
    )
    drum_io = [
        "drum_input" + " 0" * 17,
        'drum_port "" 1',
        "drum_output" + " 0" * 17,
    ]
    for i in range(count):
        tid = i + 1
        if i == 0:
            lines += [
                'part 1 0 1 1 1 1 2 2 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                'pattern 1 7 2 0 "Bass 7"',
                "timing 0 0",
                "note 0 24000 36 105",
                "note 72000 24000 43 100",
                'pattern 2 8 2 0 "Bass 8"',
                "timing 0 0",
                "note 0 24000 41 105",
                "note 96000 24000 43 100",
                "chain 1 1",
                "chain 2 1",
            ]
        elif i == 1:
            lines += [
                'part 2 1 0 3 3 0 1 0 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                'pattern 3 15 4 0 "Drums 15"',
                "timing 0 0",
                "note 0 1 36 112",
                "note 96000 1 38 100",
                "note 192000 1 36 108",
                "note 288000 1 42 84",
            ]
        elif i == 2:
            lines += [
                'part 3 0 0 4 4 0 2 0 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                'pattern 4 16 2 0 "Chords A"',
                "timing 0 0",
                "note 0 96000 48 80",
                "note 0 96000 55 80",
                'pattern 5 16 2 0 "Chords B"',
                "timing 0 0",
                "note 0 96000 53 80",
                "note 0 96000 60 80",
            ]
        else:
            pid = i + 3
            et = 0 if i < 10 else 2
            lines += [
                f'part {tid} {et} 0 {pid} {pid} 0 1 0 ""',
                "capture 0",
                "transpose 0",
                *drum_io,
                *empty_fx,
                f'pattern {pid} 16 0 0 "Pattern 1"',
                "timing 0 0",
            ]

    # 6 Sections (> 5 visible rows to exercise vertical scroll):
    # Sec 1 Intro (16x1): T1=A1(1), T2=A1(3), T3=Stop
    # Sec 2 Main  (16x1): T1=Continue(active!), T2=Continue(active!), T3=A1(4), T4=Continue(SILENT WARN!)
    # Sec 3 Break (15x1): T1=Chain, T2=Continue(active!), T3=Continue(active!)
    # Sec 4 Build (16x1): T1=A2(2), T2=A1(3), T3=A2(5)
    # Sec 5 Bridge(16x1): T1=Continue, T2=Stop, T3=Continue
    # Sec 6 Outro (8x1):  T1=A1(1), T2=Continue(SILENT WARN after Sec 5 Stop!), T26=A1(28)
    lines += [
        "sections 6",
        'section 16 1 2 "Intro"',
        "assign 1 1 1",
        "assign 2 1 3",
        'section 16 1 4 "Main"',
        "assign 1 3 0",
        "assign 2 3 0",
        "assign 3 1 4",
        "assign 4 3 0",
        'section 15 1 3 "Break"',
        "assign 1 2 0",
        "assign 2 3 0",
        "assign 3 3 0",
        'section 16 1 3 "Build"',
        "assign 1 1 2",
        "assign 2 1 3",
        "assign 3 1 5",
        'section 16 1 2 "Bridge"',
        "assign 1 3 0",
        "assign 3 3 0",
        'section 8 1 3 "Outro"',
        "assign 1 1 1",
        "assign 2 3 0",
        "assign 26 1 28",
        "end",
    ]
    return "\n".join(lines) + "\n"


def parse_sections(text: str):
    """Parse timeline mode/loop and sections from .0tr file."""
    tl = re.search(r"^timeline (\d+) (\d+) (\d+)$", text, re.M)
    assert tl, "timeline line missing"
    song_mode = int(tl.group(2))
    song_loop = int(tl.group(3))
    sec_block = text.split("\nsections ", 1)[1]
    lines = sec_block.splitlines()
    count = int(lines[0].strip())
    secs = []
    idx = 1
    for _ in range(count):
        m = re.match(r'^section (\d+) (\d+) (\d+) "([^"]*)"$', lines[idx])
        assert m, f"bad section line: {lines[idx]}"
        steps, reps, acount, name = int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4)
        idx += 1
        assigns = {}
        for _ in range(acount):
            am = re.match(r"^assign (\d+) (\d+) (\d+)$", lines[idx])
            assert am, f"bad assign line: {lines[idx]}"
            assigns[int(am.group(1))] = (int(am.group(2)), int(am.group(3)))
            idx += 1
        secs.append({"name": name, "steps": steps, "repeats": reps, "assigns": assigns})
    return song_mode, song_loop, secs


def exercise_palette(root: Path, binary: Path, dark: bool):
    palette_name = "dark" if dark else "light"
    sub = root / palette_name
    sub.mkdir(parents=True, exist_ok=True)
    keyboard = WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c")

    cyan_focus = (25, 158, 178) if dark else (1, 99, 149)
    peach_focus = (183, 121, 94) if dark else (145, 48, 9)
    mint = (53, 201, 154) if dark else (24, 160, 88)
    yellow = (250, 204, 21) if dark else (180, 83, 9)
    yellow_dim = (66, 56, 19) if dark else (254, 243, 199)
    peach = (244, 162, 126) if dark else (194, 65, 12)
    muted = (136, 148, 168) if dark else (100, 116, 139)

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
        proj = trial.root / "data/0lab/tracks/WP55SONG.0tr"
        proj.parent.mkdir(parents=True, exist_ok=True)
        proj.write_text(build_wp55_project())

        def shot(label):
            return Image.open(BytesIO(ROUTING["screenshot"](trial, label))).convert("RGB")

        with trial.launch(f"wp55-{palette_name}"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")

            # Open 26-track 6-section polyrhythmic project.
            trial.keys("ctrl+o", "4", *"wp55song", "return")
            trial.wait(lambda: "Tracks Opened WP55SONG" in trial.log.read_text(), "open WP55SONG")

            # Jump to SONG [S].
            trial.keys("s")
            time.sleep(0.15)
            s0 = shot(f"song-b1-{palette_name}")
            # Bank 1: <3 dimmed, 9> active; vertical scrollbar at x=2 lit in mint (>5 sections).
            assert has_color(s0, (2, 156, 18, 168), muted), f"<3 should be dimmed on Bank 1 ({palette_name})"
            assert has_color(s0, (306, 156, 319, 168), peach), f"9> should be active on Bank 1 ({palette_name})"
            assert s0.getpixel((2, 54)) == mint, f"Scrollbar should be lit for 6 sections ({palette_name})"
            # Row 0 Col 0 (cx=112, y=52) focused with cyan_focus outline.
            assert s0.getpixel((112, 52)) == cyan_focus, f"Cell (0,0) focus border missing ({palette_name})"
            # Row 1 Col 0 (cx=112, y=71): active Continue (>>) in mint!
            assert has_color(s0, (116, 75, 130, 85), mint), f"Active Continue (>>) missing mint ({palette_name})"
            # Row 1 Col 3 (cx=112+75=187, y=71): silent-Continue warning (>>!) in yellow + yellowDim!
            assert s0.getpixel((187, 71)) == yellow, f"Silent-Continue border should be yellow ({palette_name})"
            assert s0.getpixel((188, 72)) == yellow_dim, f"Silent-Continue fill should be yellowDim ({palette_name})"

            # 1. OD-5.5 <3 / 9> 32-track bank paging: 9 -> Bank 2 -> Bank 3 -> Bank 4 (TRK 25-32).
            trial.keys("9", "9", "9")
            time.sleep(0.15)
            sb4 = shot(f"song-b4-{palette_name}")
            assert has_color(sb4, (2, 156, 18, 168), peach), f"<3 should be active on Bank 4 ({palette_name})"
            assert has_color(sb4, (306, 156, 319, 168), muted), f"9> should be dimmed on Bank 4 ({palette_name})"
            # On Bank 4 (Track 25 col 0, Track 26 col 1), move C to Track 26 and press 5 ASN on Sec 1 (Intro).
            trial.keys("c", "5")
            time.sleep(0.1)
            # Return to Bank 1 (<3 x3), Z back to Track 1.
            trial.keys("3", "3", "3", "z")
            time.sleep(0.12)

            # 2. Vertical scrolling with F / X across all 6 sections (down to Sec 6 Outro).
            trial.keys("x", "x", "x", "x", "x")
            time.sleep(0.12)
            s_bot = shot(f"song-scroll-bot-{palette_name}")
            # On Sec 6 (visible row 4: y=52+4*19=128), Col 1 (Track 2, cx=137) is silent-Continue after Sec 5 Stop!
            assert s_bot.getpixel((137, 128)) == yellow, f"Sec 6 T2 silent-Continue warning missing ({palette_name})"
            # Scroll back up to Sec 1 (Intro).
            trial.keys("f", "f", "f", "f", "f")
            time.sleep(0.12)

            # 3. Matrix cell editing on Sec 1 (Intro), Col 2 (Track 3 Chords):
            # Initial: Stop -> Enter cycles to Pat (pid 4 = A1) -> M cycles to A2 (pid 5) -> B back to A1 (pid 4)
            # -> Enter cycles to Continue (Track 3 has no chain!) -> Enter cycles to Stop -> 5 ASN assigns ED: (pid 4)!
            trial.keys("c", "c")  # Col 2 (Track 3)
            time.sleep(0.08)
            trial.keys("return", "m", "b", "return", "return", "5")
            time.sleep(0.1)
            # Move to Col 0 (Track 1 Bass, has chain) on Sec 1: currently A1(1).
            # K cycles to A2(2).
            trial.keys("z", "z", "k")
            time.sleep(0.08)

            # 4. Tab to Section Header focus:
            # Edit LEN (+16 via K -> 32, -1 via B -> 31), Z/C to REP (+1 via M -> 2).
            trial.keys("tab")
            time.sleep(0.1)
            s_hdr = shot(f"song-hdr-{palette_name}")
            assert s_hdr.getpixel((6, 52)) == peach_focus, f"Section Header peach focus outline missing ({palette_name})"
            trial.keys("k", "b", "c", "m")
            time.sleep(0.1)

            # 5. Rename section via 5 REN (cancel first, then commit "verse").
            trial.keys("5", *"nope", "escape")
            time.sleep(0.1)
            trial.keys("5", *(["backspace"] * 12), *"verse", "return")
            time.sleep(0.1)

            # 6. Insert new section AFTER cursor via 4 +SCT (inserts at index 1, after "Verse"!).
            trial.keys("4")
            time.sleep(0.1)

            # 7. Delete newly inserted section via 8 DEL:
            # First test Esc cancel (plus verify underlying '4' key is blocked while modal is open!).
            trial.keys("8", "4", "escape")
            time.sleep(0.1)
            # Now confirm delete with Enter, then Undo (Ctrl+Z restores it!), then Redo (Ctrl+Y deletes it again!).
            trial.keys("8", "return")
            time.sleep(0.1)
            trial.keys("ctrl+z")
            time.sleep(0.1)
            trial.keys("ctrl+y")
            time.sleep(0.1)

            # 8. Softkeys 6 MOD (SNG->PAT->SNG) and 7 LOP (OFF->ON->OFF).
            trial.keys("6", "6", "7", "7")
            time.sleep(0.1)

            # 9. Launch playback from focused section via Enter in Section Header focus (SNG mode).
            # After deleting inserted index 1, cursor is at index 1 ("Main"); press X to move to index 2 ("Break", row 2, y=90) and Enter to launch!
            trial.keys("x", "return")
            time.sleep(0.35)
            s_play = shot(f"song-play-sec3-{palette_name}")
            # Row 2 header (y=90..107) should have mint active playback indicator!
            assert has_color(s_play, (6, 90, 108, 107), mint), (
                f"Active playing section 3 mint highlight missing ({palette_name})"
            )
            assert not has_color(s_play, (6, 71, 108, 88), mint), (
                f"Non-playing section 2 should not have mint highlight ({palette_name})"
            )
            # Stop playback with Space, exit Header focus with Esc.
            trial.keys("space", "escape")
            time.sleep(0.15)

            # 10. Save .0tr in-place and verify exact persisted sections!
            trial.keys("ctrl+s")
            trial.wait(lambda: "Tracks Saved WP55SONG" in trial.log.read_text(), "save WP55SONG")
            saved_text = proj.read_text()
            assert saved_text.startswith("ZEROACID TRACKS 16\n")
            song_mode, song_loop, secs = parse_sections(saved_text)
            assert song_mode == 1 and song_loop == 0, f"Expected song=1 loop=0, got {(song_mode, song_loop)}"
            assert len(secs) == 6, f"Expected 6 sections after add+delete+undo+redo, got {len(secs)}"
            assert secs[0]["name"] == "verse", f"Expected renamed sec 0 'verse', got {secs[0]['name']}"
            assert secs[0]["steps"] == 31 and secs[0]["repeats"] == 2, f"Expected 31x2, got {secs[0]}"
            assert secs[0]["assigns"][1] == (1, 2), f"Expected T1=Pat(2), got {secs[0]['assigns'].get(1)}"
            assert secs[0]["assigns"][3] == (1, 4), f"Expected T3=Pat(4), got {secs[0]['assigns'].get(3)}"
            assert secs[0]["assigns"][26] == (1, 28), f"Expected T26=Pat(28), got {secs[0]['assigns'].get(26)}"

            # 11. 8 WAV from stopped in SNG mode (Play Once): shrink arrangement to 1 short 8-step section?
            # Or just capture the current ~6-second arrangement cleanly on dark palette only so test stays fast!
            if dark:
                # Toggle 8 WAV from Matrix focus (Play Once captures full arrangement + 1s tail!).
                started = time.monotonic()
                trial.keys("8")
                trial.wait(trial.recording_ready, "song WAV capture + 1s tail", timeout=20)
                elapsed = time.monotonic() - started
                wavs = list((trial.root / "data/0lab/recordings").glob("0lab-*.wav"))
                assert wavs and wavs[0].stat().st_size > 44100 * 4, (
                    f"Expected non-empty song WAV >1s, got {wavs[0].stat().st_size if wavs else 0}"
                )
                print(f"WP 5.5 8 WAV song capture + tail passed ({elapsed:.2f}s, {wavs[0].stat().st_size} bytes)")

            trial.keys("ctrl+q")

        # 12. Relaunch & reopen saved .0tr to verify lossless reload!
        with trial.launch(f"wp55-reopen-{palette_name}"):
            trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot reopen")
            trial.keys("ctrl+o", "4", *"wp55song", "return")
            trial.wait(lambda: "Tracks Opened WP55SONG" in trial.log.read_text(), "reopen WP55SONG")
            trial.keys("ctrl+s")
            trial.wait(lambda: "Tracks Saved WP55SONG" in trial.log.read_text(), "resave WP55SONG")
            assert proj.read_text() == saved_text, "Reopened .0tr did not round-trip identically"
            trial.keys("ctrl+q")

    print(f"WP 5.5 SONG workflow ({palette_name}) passed")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", nargs="?", default="build/linux-x86-64/Debug/0lab")
    args = parser.parse_args()
    binary = Path(args.binary).resolve()
    assert binary.exists(), f"Missing binary {binary}"
    with tempfile.TemporaryDirectory(prefix="0lab-wp55-") as tmp:
        root = Path(tmp)
        exercise_palette(root, binary, True)
        exercise_palette(root, binary, False)
    print("WP 5.5 SONG workflow passed in both palettes")


if __name__ == "__main__":
    main()
