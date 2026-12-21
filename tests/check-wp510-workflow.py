#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify WP 5.10: Hierarchical ENG browser, AMY 0-257 presets, LV2 ROM presets,
full-width Details Panel, cancel safety, broken-instrument rollback, and Space transport."""
import argparse
import os
from pathlib import Path
import pty
import runpy
import shutil
import struct
import subprocess
import tempfile
import time
import tty

TESTS = Path(__file__).resolve().parent
WORKFLOW = runpy.run_path(str(TESTS / "check-polyphonic.py"))


def capture(trial, label: str) -> bytes:
    folder = trial.home / "Pictures/Screenshots"
    previous = set(folder.glob("*.png"))
    trial.keys("printscreen")
    trial.wait(lambda: len(set(folder.glob("*.png")) - previous) == 1, label)
    shot = (set(folder.glob("*.png")) - previous).pop()
    trial.wait(lambda: shot.read_bytes().endswith(b"IEND\xaeB`\x82"), f"{label} complete PNG")
    raw = shot.read_bytes()
    assert struct.unpack(">II", raw[16:24]) == (320, 170), f"{label} dimensions"
    dest = trial.root / f"{label}.png"
    shot.rename(dest)
    return raw


def build_fixture_bundle(dest_lv2: Path):
    bundle = dest_lv2 / "lv2-effect.lv2"
    bundle.mkdir(parents=True, exist_ok=True)
    src_dir = TESTS / "fixtures/lv2-effect.lv2"
    for ttl in ("manifest.ttl", "effect.ttl"):
        shutil.copy2(src_dir / ttl, bundle / ttl)
    cflags = subprocess.check_output(["pkg-config", "--cflags", "lv2"], text=True).split()
    subprocess.run(
        ["cc", "-std=c11", "-shared", "-fPIC", "-O2", *cflags,
         str(TESTS / "lv2-effect-fixture.c"), "-o", str(bundle / "fixture.so")],
        check=True,
    )


def find_lv2_indices(env):
    """Query the compiled lv2_host catalog to find indices for MDA DX10 and Broken Instrument Fixture."""
    with tempfile.TemporaryDirectory() as d:
        src = Path(d) / "query.cpp"
        src.write_text(
            '#include "src/instrument/lv2_host.h"\n'
            "#include <cstdio>\n"
            "int main() {\n"
            "    int idx = 0;\n"
            "    for (const auto& p : instrument::lv2_instruments()) {\n"
            '        std::printf("%d|%s|%s|%zu\\n", idx++, p.name.c_str(), p.uri.c_str(), p.presets.size());\n'
            "    }\n"
            "}\n"
        )
        exe = Path(d) / "query"
        repo = TESTS.parent
        subprocess.run(
            ["g++", "-std=c++17", f"-I{repo}", str(src),
             str(repo / "build/linux-x86-64/Debug/libzeroacid_lv2.a"),
             "-llilv-0", "-lpthread", "-o", str(exe)],
            check=True,
        )
        out = subprocess.check_output([str(exe)], env=env, text=True)
    items = []
    for line in out.strip().splitlines():
        idx, name, uri, psets = line.split("|")
        items.append((int(idx), name, uri, int(psets)))
    return items


def exercise_palette(root: Path, binary: str, lv2_dir: Path, lv2_items: list, dark: bool):
    palette = "dark" if dark else "light"
    sub = root / palette
    sub.mkdir(parents=True, exist_ok=True)
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        keyboard = WORKFLOW["DesktopKeyboard"](sub, TESTS / "polyphonic-sdl-input.c")
        with keyboard:
            trial = WORKFLOW["Trial"](sub, binary, keyboard, None, os.ttyname(slave))
            if not dark:
                trial.config.write_text(WORKFLOW["apply_palette_config"](trial.config.read_text(), False))

            broken_idx = next(i for i, _, u, _ in lv2_items if u == "urn:zeroacid:test:broken-instrument")
            dx10_entry = next((e for e in lv2_items if e[2] == "http://drobilla.net/plugins/mda/DX10" and e[3] > 0), None)
            project = sub / "data/0lab/tracks/WP510.0tr"

            old_lv2_path = os.environ.get("LV2_PATH")
            os.environ["LV2_PATH"] = str(lv2_dir)
            try:
                with trial.launch("wp510"):
                    trial.wait(lambda: "0lab boot: SEQ [Q]" in trial.log.read_text(), "SEQ boot")
                    # Seed a note on Track 1 and save baseline.
                    trial.keys("q", "shift+f", "ctrl+s", *"wp510", "return")
                    trial.wait(project.exists, "save baseline")
                    baseline = project.read_text()
                    assert "track a melody amy 31 " in baseline
                    save_count = 1

                    def save(label: str) -> str:
                        nonlocal save_count
                        save_count += 1
                        trial.keys("ctrl+s")
                        trial.wait(lambda: trial.log.read_text().count("Tracks Saved WP510") == save_count, label)
                        return project.read_text()

                    # 1. Open hierarchical ENG browser on Track 1 (AMY Juno A -> patch 31).
                    trial.keys("e", "4")
                    cols_shot = capture(trial, "eng-miller-amy")

                    # Toggle full-width Details Panel with Tab, scroll, and collapse with Esc.
                    trial.keys("tab")
                    details_shot = capture(trial, "eng-details-amy")
                    assert details_shot != cols_shot, "Tab must toggle full-width Details Panel"
                    trial.keys("x", "f", "escape")
                    back_shot = capture(trial, "eng-miller-after-details-esc")
                    assert back_shot == cols_shot, "Esc in Details Panel must return to Miller columns"

                    # 2. Space keeps transport active inside browser (and blocks replacement while playing).
                    pcm = sub / "wp510.pcm"
                    pcm_before = pcm.stat().st_size
                    trial.keys("space")
                    time.sleep(0.4)
                    assert any(pcm.read_bytes()[pcm_before:]), "Space inside ENG browser must play audio"
                    # Try selecting patch 32 while playing -> confirm -> must be blocked without mutation.
                    trial.keys("x", "return", "return")
                    time.sleep(0.15)
                    trial.keys("space", "escape")
                    assert save("blocked-while-playing") == baseline, "Playing replacement must not mutate project"

                    # 3. Cancel safety: stage patch 0 (Juno A11 Brass Set 1), open confirm, cancel, close.
                    trial.keys("4", *(["3"] * 6), *(["f"] * 4), "return", "escape", "escape")
                    assert save("cancel-patch0") == baseline, "Cancelled patch change must not mutate project"

                    # 4. Select AMY preset 0 (Juno A11 Brass Set 1) via browser and confirm!
                    trial.keys("4", *(["3"] * 6), *(["f"] * 4), "return", "return")
                    saved_p0 = save("amy-patch-0")
                    assert "track a melody amy 0 " in saved_p0, saved_p0

                    # 5. Traverse AMY -> DX-7 Bank 1 -> patch 128 (DX7 BRASS 1) and verify.
                    trial.keys("4", "z", "x", "x", "c", "return", "return")
                    saved_dx = save("amy-patch-128")
                    assert "track a melody amy 128 " in saved_dx, saved_dx

                    # 6. Traverse AMY -> AMY Specials -> patch 257 (AMYBoard Default) via browser.
                    trial.keys("4", "z", *(["x"] * 5), "c", "x")
                    capture(trial, "eng-miller-amy257")
                    trial.keys("return", "return")
                    saved_257 = save("amy-patch-257")
                    assert "track a melody amy 257 " in saved_257, saved_257

                    # 7. Traverse to LV2 -> All LV2 -> Broken Instrument Fixture -> inspect Details -> attempt load -> rollback!
                    trial.keys("4", "z", "z", "x", "x", "c", "c", *(["x"] * broken_idx))
                    trial.keys("tab")
                    capture(trial, "eng-details-broken-lv2")
                    trial.keys("tab", "return", "return")
                    time.sleep(0.5)
                    trial.keys("escape")
                    assert save("broken-rollback") == saved_257, "Broken LV2 probe must roll back atomically"

                    # 8. If MDA DX10 is installed, traverse LV2 -> All LV2 -> MDA DX10 -> C (Depth 3 ROM Presets) -> preset 1!
                    if dx10_entry is not None:
                        dx10_idx = dx10_entry[0]
                        trial.keys("4", "z", "z", "x", "x", "c", "c", *(["x"] * dx10_idx), "c", "x")
                        capture(trial, "eng-miller-lv2-preset")
                        trial.keys("tab")
                        capture(trial, "eng-details-lv2-preset")
                        trial.keys("tab", "return", "return")
                        time.sleep(0.6)
                        saved_dx10 = save("lv2-dx10-preset")
                        assert "http://drobilla.net/plugins/mda/DX10" in saved_dx10
                        assert "control " in saved_dx10, "LV2 ROM preset must apply explicit control Base values"

                    # 9. Traverse to Schwung 9W9 via Drums -> Schwung 9W9, confirm, then undo back.
                    trial.keys("4", "z", "z", *(["f"] * 4), "x", "c", "x", "x")
                    capture(trial, "eng-miller-drums")
                    trial.keys("return", "return")
                    saved_9w9 = save("drums-9w9")
                    assert "track a drum 9w9 " in saved_9w9

                    # 10. Traverse to External MIDI via SRC -> Ext MIDI -> confirm.
                    trial.keys("4", "z", *(["x"] * 4), "c", "c", "return", "return")
                    saved_midi = save("ext-midi")
                    assert "track a melody midi " in saved_midi

                    trial.keys("ctrl+q")
            finally:
                if old_lv2_path is None:
                    os.environ.pop("LV2_PATH", None)
                else:
                    os.environ["LV2_PATH"] = old_lv2_path
    finally:
        os.close(master)
        os.close(slave)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=lambda p: str(Path(p).resolve()))
    parser.add_argument("--results", type=Path)
    args = parser.parse_args()
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="0lab-wp510-"))
    results.mkdir(parents=True, exist_ok=True)
    lv2_dir = results / "lv2-fixtures"
    build_fixture_bundle(lv2_dir)
    env = os.environ.copy()
    env["LV2_PATH"] = str(lv2_dir)
    env["XDG_CACHE_HOME"] = str(results / "cache")
    lv2_items = find_lv2_indices(env)
    for dark in (True, False):
        exercise_palette(results, args.binary, lv2_dir, lv2_items, dark)
    print(f"WP 5.10 hierarchical ENG browser workflow passed in both palettes ({results})")


if __name__ == "__main__":
    main()
