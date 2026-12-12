#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check saved pitch edits through the v2 physical key routes on all mono track types."""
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

with tempfile.TemporaryDirectory(prefix="zeroacid-mono-pitch-") as scratch:
    root = Path(scratch)
    with workflow["DesktopKeyboard"](root, tests / "polyphonic-sdl-input.c") as keyboard:
        trial = workflow["Trial"](root, binary, keyboard, None, "")
        folder = root / "data/zeroacid/tracks"
        path = folder / "MONOPITCH.ztrack"
        old_project(path)
        midi = path.read_text()
        for owner, kind in ((1, 0), (3, 2)):
            midi = midi.replace(f"part {owner} {kind} 0 ", f"part {owner} {kind} 1 ")
            midi = midi.replace(f'pattern {owner} 16 0 0 "A1"\ntiming 0 0\n',
                                f'pattern {owner} 16 3 0 "A1"\ntiming 0 0\n'
                                "note 0 2400 60 95\nnote 24000 2400 4 95\nnote 48000 2400 124 95\n")
        input_row = "capture 0\ndrum_input" + " 0" * 17 + "\n"
        plugin = midi.replace('part 3 2 1 3 3 0 1 0 ""\n' + input_row,
                              'part 3 3 1 3 3 0 1 0 "http://synthv1.sourceforge.net/lv2"\n'
                              + input_row + "plugin 0 0 0 0\n")

        for label, project, track, pattern in (
                ("AMY", midi, (), 1), ("MIDI", midi, ("2", "2"), 3),
                ("LV2", plugin, ("2", "2"), 3)):
            path.write_text(project)
            with trial.launch(label):
                trial.keys("ctrl+o", "4", *"monopitch", "return")
                trial.wait(lambda: "Tracks Opened MONOPITCH" in trial.log.read_text(), label)
                trial.keys(*track)
                pitch = [60, 4, 124]

                def edit(keys, index, expected, duration=2400):
                    saves = trial.log.read_text().count("Tracks Saved MONOPITCH") + 1
                    pitch[index] = expected
                    trial.keys(*keys, "ctrl+s")
                    trial.wait(lambda: trial.log.read_text().count("Tracks Saved MONOPITCH") == saves,
                               f"{label} {keys}")
                    text = path.read_text().split(f'pattern {pattern} 16 ', 1)[1]
                    text = text.split("part ", 1)[0].split("sections ", 1)[0]
                    notes = [row.split() for row in text.splitlines() if row.startswith("note ")]
                    assert [int(row[3]) for row in notes] == pitch, (label, keys, notes)
                    assert [int(row[2]) for row in notes] == [2400] * index + [duration] + [2400] * (2 - index)
                    assert all(int(row[4]) == 95 for row in notes), notes

                edit(("k",), 0, 60, duration=2390)  # Existing Gate behavior.
                edit(("n",), 0, 60)
                edit(("6", "k"), 0, 72)
                edit(("n",), 0, 60)
                edit(("b",), 0, 59)
                edit(("m",), 0, 60)
                edit(("c", "n"), 1, 0)
                edit(("c", "k"), 2, 127)
                edit(("6", "b"), 2, 126)  # Fine remains a semitone on OCT.
                trial.keys("ctrl+q")
print("Mono AMY, external MIDI and LV2 pitch direction, fine edits, bounds and Gate passed")
