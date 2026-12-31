#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.21b Sticky Parameters (New/Existing/Off) and Copy Settings selective Ctrl+C/Ctrl+V."""
import os
from pathlib import Path
import runpy
import sys
import tempfile

tests = Path(__file__).resolve().parent
workflow = runpy.run_path(str(tests / "check-polyphonic.py"))
old_project = runpy.run_path(str(tests / "check-external-midi.py"))["old_project"]
binary = str(Path(sys.argv[1]).resolve())
os.environ.pop("DISPLAY", None)

with tempfile.TemporaryDirectory(prefix="0lab-wp521b-seq-") as scratch:
    root = Path(scratch)
    with workflow["DesktopKeyboard"](root, tests / "polyphonic-sdl-input.c") as keyboard:
        trial = workflow["Trial"](root, binary, keyboard, None, "")
        folder = root / "data/0lab/tracks"
        path = folder / "SEQTOOLS.0tr"
        old_project(path)
        text = path.read_text()
        # Track 1 (owner 1, Poly): two notes with distinct pitch, gate, velocity, micro, probability.
        # LAB_STEP = 24000 ticks (PHRASE_BEAT / 4).
        # Note 0 at step 0 + micro 1200 ticks, gate 48000 (2 steps), pitch 60, vel 120.
        # Note 1 at step 4 (96000) + micro 2400 ticks (98400), gate 24000 (1 step), pitch 67, vel 60.
        text = text.replace(
            'pattern 1 16 0 0 "A1"\ntiming 0 0\n',
            'pattern 1 16 2 0 "A1"\ntiming 0 0\n'
            'note 1200 48000 60 120\n'
            'note 98400 24000 67 60\n',
        )
        path.write_text(text)

        def read_notes():
            t = path.read_text().split('pattern 1 16 ', 1)[1]
            t = t.split("part ", 1)[0].split("sections ", 1)[0]
            out = []
            for row in t.splitlines():
                if not row.startswith("note "):
                    continue
                parts = [int(x) for x in row.split()[1:]]
                # v20+ has: start duration pitch velocity ties probability
                out.append({
                    "start": parts[0],
                    "duration": parts[1],
                    "pitch": parts[2],
                    "velocity": parts[3],
                    "prob": parts[5] if len(parts) > 5 else 100,
                })
            return out

        def save_and_read(tag):
            saves = trial.log.read_text().count("Tracks Saved SEQTOOLS") + 1
            trial.keys("ctrl+s")
            trial.wait(lambda: trial.log.read_text().count("Tracks Saved SEQTOOLS") == saves, tag)
            return read_notes()

        with trial.launch("wp521b-seq-tools"):
            trial.keys("ctrl+shift+o", *"seqtools", "return")
            trial.wait(lambda: "Tracks Opened SEQTOOLS" in trial.log.read_text(), "open")

            # First set Note 0 probability to 80% and Note 1 probability to 50% so all 5 props are distinct.
            # On POLY SEQ default prop is Gate (index 0); cycle 6 PARAM: Gate -> Vel -> Micro -> Prob -> Pitch (3x '6').
            trial.keys("6", "6", "6", "n", "n")       # Note 0 (step 0, pitch 60): prob 100 -> 80
            trial.keys("c", "c", "c", "c")            # Move to step 4
            for _ in range(7):
                trial.keys("f")                        # Move pitch cursor 60 -> 67
            trial.keys("n", "n", "n", "n", "n")       # Note 1 (step 4, pitch 67): prob 100 -> 50
            notes = save_and_read("setup-probs")
            assert len(notes) == 2
            assert notes[0] == {"start": 1200, "duration": 48000, "pitch": 60, "velocity": 120, "prob": 80}, notes
            assert notes[1] == {"start": 98400, "duration": 24000, "pitch": 67, "velocity": 60, "prob": 50}, notes

            # --- 1. Copy Settings: uncheck Pitch, Probability, Micro-timing (keep Gate & Velocity only) ---
            # Move back to step 0, pitch 60
            trial.keys("z", "z", "z", "z")
            for _ in range(7):
                trial.keys("x")
            # Open SEQ TOOLS (8) -> End -> Copy Settings (row 10) -> Enter
            trial.keys("8", "end", "return")
            # Dialog rows: 0=Pitch, 1=Gate, 2=Velocity, 3=Probability, 4=Micro-timing, 5=All, 6=OK, 7=Cancel
            trial.keys("return")                      # Uncheck Pitch (0)
            trial.keys("x", "x", "x", "return")       # Uncheck Probability (3)
            trial.keys("x", "return")                 # Uncheck Micro-timing (4)
            trial.keys("x", "x", "return")            # Select OK (6)

            # Verify Cancel/Esc leaves chosen Copy Settings untouched
            trial.keys("8", "end", "return")
            trial.keys("return", "escape")            # Toggle Pitch in draft, then Esc cancels

            # Ctrl+C on Note 0 (step 0), VVV (full pattern scope), Ctrl+V -> applies ONLY Vel & Gate to all notes!
            trial.keys("ctrl+c", "v", "v", "v", "ctrl+v", "v")
            notes = save_and_read("selective-paste")
            assert len(notes) == 2, notes
            assert notes[0] == {"start": 1200, "duration": 48000, "pitch": 60, "velocity": 120, "prob": 80}, notes
            assert notes[1]["pitch"] == 67, notes      # Unchanged!
            assert notes[1]["prob"] == 50, notes       # Unchanged!
            assert notes[1]["start"] == 98400, notes   # Micro-timing unchanged!
            assert notes[1]["velocity"] == 120, notes  # Copied!
            assert notes[1]["duration"] == 48000, notes # Copied!

            # Undo selective paste via Ctrl+Z restores Note 1 cleanly
            trial.keys("ctrl+z")
            notes = save_and_read("undo-selective-paste")
            assert notes[1] == {"start": 98400, "duration": 24000, "pitch": 67, "velocity": 60, "prob": 50}, notes

            # Reset Copy Settings via All button (row 5)
            trial.keys("8", "end", "return", "x", "x", "x", "x", "x", "return")

            # --- 2. Sticky Parameters: New (default) -> Existing -> Off ---
            # After Ctrl+Z, prop_target_ resets to Gate (0); press 6 once -> Velocity.
            trial.keys("6")  # Now on Velocity
            # Mode = New: edit existing Note 0 velocity (120 -> 110); must NOT stick to new note at step 8!
            trial.keys("n")
            for _ in range(8):
                trial.keys("c")   # Move to empty step 8
            trial.keys("return")  # Place new note at step 8 (cursor advances to step 9)
            notes = save_and_read("sticky-new-existing-no-stick")
            n8 = [n for n in notes if n["start"] // 24000 == 8][0]
            assert n8["velocity"] == 95 and n8["prob"] == 100 and n8["duration"] == 24000, n8

            # Mode = New: edit Velocity on empty step 10 (95 -> 105) -> MUST stick to new note at step 10!
            trial.keys("c", "k", "return")
            notes = save_and_read("sticky-new-empty-sticks")
            n10 = [n for n in notes if n["start"] // 24000 == 10][0]
            assert n10["velocity"] == 105, n10

            # Switch Sticky Parameters: New -> Existing (SEQ TOOLS -> End -> f -> Enter -> Esc)
            trial.keys("8", "end", "f", "return", "escape")
            # Move back to step 0 (from step 11 -> 11x 'z'), edit Note 0 velocity (110 -> 120)
            for _ in range(11):
                trial.keys("z")
            trial.keys("k")  # Note 0 vel 110 -> 120 (sticks because mode == Existing!)
            for _ in range(12):
                trial.keys("c")  # Empty step 12
            trial.keys("return")
            notes = save_and_read("sticky-existing-sticks")
            n12 = [n for n in notes if n["start"] // 24000 == 12][0]
            assert n12["velocity"] == 120, n12

            # Switch Sticky Parameters: Existing -> Off (SEQ TOOLS -> End -> f -> Enter -> Esc)
            trial.keys("8", "end", "f", "return", "escape")
            trial.keys("c", "return")  # Empty step 14 (cursor was on 13 after placing 12)
            notes = save_and_read("sticky-off-defaults")
            n14 = [n for n in notes if n["start"] // 24000 == 14][0]
            assert n14["velocity"] == 95 and n14["duration"] == 24000 and n14["prob"] == 100 and (n14["start"] % 24000) == 0, n14

            # --- 3. Gate step scaling (1/8 normal, 1/32 fine) + Tab -> Z/C -> Enter direct value typing ---
            # Move back to step 14 (cursor is on 15 after placing note at 14), focus param strip via Tab
            trial.keys("z", "tab")
            # Currently on Velocity; press 'z' -> Gate!
            trial.keys("z", "k", "m")  # +1/8 step (+3000) + 1/32 step (+750) = 24000 + 3750 = 27750
            notes = save_and_read("gate-step-scaling")
            n14 = [n for n in notes if n["start"] // 24000 == 14][0]
            assert n14["duration"] == 27750, n14

            # Type exact Gate value via Enter (still in Tab Parameter focus on Gate): "1.5" -> 36000 ticks
            trial.keys("return", *"1.5", "return")
            # Press 'c' -> Velocity, type "88" -> Enter
            trial.keys("c", "return", *"88", "return")
            # Press 'c' -> Micro, 'c' -> Prob, 'c' -> Pitch, test Esc cancel first, then type "f#4" (66) -> Enter
            trial.keys("c", "c", "c", "return", *"c5", "escape", "return", *"f#4", "return", "escape")
            notes = save_and_read("direct-param-typing")
            n14 = [n for n in notes if n["start"] // 24000 == 14][0]
            assert n14["duration"] == 36000 and n14["velocity"] == 88 and n14["pitch"] == 66, n14

            # Undo typed pitch via Ctrl+Z restores pitch 60 cleanly
            trial.keys("ctrl+z")
            notes = save_and_read("undo-typed-param")
            n14 = [n for n in notes if n["start"] // 24000 == 14][0]
            assert n14["pitch"] == 60, n14

            # --- 4. Micro-timing default scaling (1200 normal / 240 fine) ---
            # After Ctrl+Z, step resets to 0 and prop_target_ resets to Gate (0); cursor_pitch_ is still 66 -> move down 6 to 60 (Note 0, start=1200).
            # Tab -> c (Vel) -> c (Micro) -> k (+1200) -> m (+240) -> start = 1200 + 1440 = 2640!
            for _ in range(6):
                trial.keys("x")
            trial.keys("tab", "c", "c", "k", "m", "escape")
            notes = save_and_read("micro-scaling")
            n0 = [n for n in notes if n["start"] // 24000 == 0][0]
            assert (n0["start"] % 24000) == 2640, n0

            # --- 5. SETUP > SEQ Settings (Gate Length step entry) + SHIFT Enter repeat ---
            # Switch Sticky Parameters back to New so gate=2.00 applies to new SHIFT entries!
            trial.keys("8", "end", "f", "return", "escape")
            # Open SETUP (U) -> navigate to SEQ SET (End -> f -> f) -> Enter -> row 4 Step Seq Entry -> Enter -> Esc -> Q
            trial.keys("u", "end", "f", "f", "return", "x", "x", "x", "x", "return", "escape", "q")
            # Move from step 0 to step 1 (empty), set next-note gate = 2.00 via Tab -> z -> z (Micro->Vel->Gate) -> Enter -> "2" -> Enter -> Esc
            trial.keys("c", "tab", "z", "z", "return", *"2", "return", "escape")
            # SHIFT+a enters C3 (pitch 48) with gate 2.00 at step 1 -> Gate Length advances cursor to step 3!
            # Then SHIFT+return repeats C3 at step 3!
            trial.keys("shift+a", "shift+return")
            notes = save_and_read("shift-gate-follow-and-repeat")
            n1 = [n for n in notes if n["start"] // 24000 == 1]
            n3 = [n for n in notes if n["start"] // 24000 == 3]
            assert len(n1) == 1 and n1[0]["duration"] == 48000, notes
            assert len(n3) == 1 and n3[0]["pitch"] == n1[0]["pitch"] and n3[0]["duration"] == 48000, notes

            trial.keys("ctrl+q")

print("WP 5.21b Sticky Parameters, Copy Settings, Gate/Micro scaling, Tab->Z/C->Enter typing, SEQ Settings & SHIFT repeat passed")
