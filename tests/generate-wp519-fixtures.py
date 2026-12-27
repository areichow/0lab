#!/usr/bin/env python3
"""Stage WP 5.19 Default projects, pads and presets in a fresh directory."""
import argparse
import hashlib
import math
from pathlib import Path
import random
import runpy
import shutil
import struct
import wave

audio = runpy.run_path(str(Path(__file__).with_name("generate-wp518-fixtures.py")))
notes = (36, 38, 42, 46, 45, 47, 50, 37, 39, 49, 51, 64, 63, 62, 75, 70)


def generate(root, target):
    projects = root / "data/0lab/tracks"
    library = root / "data/0lab/patches/pcm"
    wav = root / "home/wavs"
    for path in (projects, library, wav):
        path.mkdir(parents=True, exist_ok=False)
    rng = random.Random(519)
    samples = []
    for i in range(16):
        rate = 48000 if i == 15 else 44100
        channels = 1 if i % 2 == 0 else 2
        name = ("tone", "marker", "noise", "attack")[i] if i < 4 else f"pad{i+1:02}"
        path = wav / (name + ".wav")
        frames = bytearray()
        for n in range(rate):
            t = n / rate
            hit = math.sin(2*math.pi*(440 if i < 2 else 80+37*i)*t)
            if i == 2:
                hit = rng.uniform(-1, 1)
            if i == 3:
                hit = 1 if n < 16 else 0
            dry = int(9000 * hit * (math.exp(-9*t) if i > 3 else 1))
            frames.extend(struct.pack("<h", 0 if i == 1 else dry))
            if channels == 2:
                frames.extend(struct.pack("<h", dry))
        with wave.open(str(path), "wb") as f:
            f.setparams((channels, 2, rate, 0, "NONE", ""))
            f.writeframes(frames)
        samples.append((path, rate))
    shutil.copyfile(samples[15][0], wav / "relink.wav")
    (wav / "bad.wav").write_bytes(b"RIFFbad")
    # Sparse file with a valid header; the source guard must reject it before staging.
    with (wav / "oversize.wav").open("wb") as f:
        count = 68 << 20
        f.write(struct.pack("<4sI8sIHHIIHH4sI", b"RIFF", 36+count, b"WAVEfmt ", 16, 1, 2,
                            44100, 176400, 4, 16, b"data", count))
        f.truncate(44+count)

    def kit(portable=False, missing=False):
        body = bytearray(f"pcm {int(portable)}\n".encode())
        for i, (path, rate) in enumerate(samples):
            name = "lost.wav" if missing and i == 15 else path.name
            original = path.read_bytes() if portable else b""
            body.extend(f'pad "{target}/home/wavs/{name}" 0 {rate} {rate} {int(i==1)} 0 100 {i} {len(original)}\n'.encode())
            if original:
                body.extend(original + b"\n")
        return bytes(body)

    for n, embed in enumerate((False, True)):
        (library / f"{n+1}.patch").write_bytes(
            (f'0LAB PATCH 2\nengine "pcm"\nname "PCM {"Portable" if embed else "Linked"}"\n'
             'author "0lab"\ntags "WP519"\nrom 0\ndata 0 0 0 0\n').encode() + kit(embed))

    def project(mixed=False, portable=False, missing=False, modulated=False):
        if mixed:
            backing = target / "home/wavs/backing.wav"
            audio["write_long_wav"](wav / "backing.wav", 44100, 2, 16, True)
            lines = audio["make_multisection_project"](*([str(backing)]*3)).splitlines()
            lines = [s + " 0 0" if s.startswith("audio ") else
                     s + " 100" if s.startswith("note ") else s for s in lines]
            symbol, pid = "d", 7
        else:
            template = Path(__file__).resolve().parents[1] / "assets/projects/templates/Blank.0tr"
            lines = []
            for line in template.read_text().splitlines():
                if line.startswith("fx_cc "):
                    continue
                if line.startswith("pattern "):
                    lines.append("cc_routes 0")
                lines.append(line)
                if line.startswith("timeline "):
                    lines += ["keyboard 0 0 3", "master 0", "input_quantize 0"]
                if line.startswith("transpose "):
                    lines += ["part_quantize 0", "dx7_voice 0"]
                if line.startswith("timing "):
                    lines.append("ties 0 0")
            symbol, pid = "c", 3
        lines[0] = "ZEROACID TRACKS 21"
        row = next(i for i,s in enumerate(lines) if s.startswith(f"track {symbol} drum "))
        lines[row] = f"track {symbol} drum pcm 0 60 0 10 0 0 PCM"
        first = lines.index(f"part {symbol} 9w9") + 4
        lines[first:first] = [f"part {symbol} pcm", "endkit", f"controls {symbol} pcm 0", "endcontrols"]
        if modulated:
            # Same MIDI pattern and WAVs as PCM16, with both LFOs active on all lanes.
            controls = []
            for note in notes:
                for label, value in [("lfo1_dest", 1), ("lfo1_freq", 40), ("lfo1_depth", 50),
                                     ("lfo2_dest", 3), ("lfo2_wave", 1), ("lfo2_depth", 100),
                                     ("lfo2_freq", 20)]:
                    controls.append(f"base {label} {note} {value}")
            lines[first + 1:first + 1] = controls
        pos = next(i for i,s in enumerate(lines) if s.startswith(f"pattern {pid} "))
        end = lines.index("sections 4" if mixed else "sections 0", pos)
        hits = [f"note {i*24000} {12000 if i%2 else 36000} {note} 90 0 100" for i,note in enumerate(notes)]
        hits += [f"note 384000 24000 {note} 64 0 100" for note in notes]
        hits += [f"note {480000+i*6000} 4000 38 100 0 100" for i in range(16)]
        lines[pos:end] = [f'pattern {pid} 32 {len(hits)} 0 "PCM roll"', "timing 0 0", "ties 0 0"] + hits
        if mixed:
            rack = lines.index('fx 0 0 "" 0 0 0 0', lines.index('part 4 1 0 7 7 0 1 0 ""'))
            lines[rack] = 'fx 1 2 "" 0 4 0 0 0.5 0.5 0.5 0.4'
        before, after = ("\n".join(lines)+"\n").split("timeline ", 1)
        return before.encode() + kit(portable, missing) + ("timeline "+after).encode()

    for name, options in [("PCM16", {}), ("LFO16", {"modulated": True}), ("PCM-COPY", {"missing": True}),
                          ("PCM-PORTABLE", {"portable": True}), ("PCM-MIX", {"mixed": True})]:
        (projects / (name+".0tr")).write_bytes(project(**options))
    launch = root / "launch.sh"
    launch.write_text("""#!/bin/sh
set -eu
cd "$(dirname "$0")"
export HOME="$PWD/home" XDG_CONFIG_HOME="$PWD/home/.config" XDG_DATA_HOME="$PWD/data"
exec "${PCM_APP:-/usr/bin/0lab}" "$@"
""")
    launch.chmod(0o755)
    (root / "README.txt").write_text("""Run ./launch.sh with Default. Open PCM16, select track 3, ENG, 5.
LFO16 uses the same notes with 4 Hz pitch and 2 Hz pan on all 16 pads.
Select pad 1 and page right four times to LFO. Listen for vibrato and
a triangle pan sweep. Use PCM16 for the dry comparison.
Play both rows. TIME compares gated pad 2 and one-shot pad 1. Start PAT for
the 16-pad chord and rolls. Switch WAVs on pad 16 and undo. In PCM-COPY,
relink pad 16 to home/wavs/relink.wav, undo and redo. Open PCM-PORTABLE
with home/wavs renamed. Ctrl+P selects linked and embedded presets. Export
one with 8 as testpatch1. Copy data/0lab/exports/testpatch1.0lab to home/.
FILES > 8 ALL > Enter imports it. Recall testpatch1 from Sample Drums / User.
Use PCM-MIX for SONG + Audio + AMY +
internal FX. Add an installed LV2 insert, then record with Ctrl+R.
""")
    with (root / "SHA256SUMS").open("w") as f:
        for path in sorted(root.rglob("*")):
            if path.is_file() and path.name != "SHA256SUMS":
                f.write(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path(".local/owner-tests/wp-5.19"))
    parser.add_argument("--target", type=Path)
    args = parser.parse_args()
    generate(args.output.resolve(), args.target or args.output.resolve())
