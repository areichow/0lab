#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the integrated v2 signal path and performance controls in both palettes."""
import argparse
import array
import contextlib
import io
import math
import os
from pathlib import Path
import pty
import re
import runpy
import shutil
import struct
import tempfile
import time
import tty
import wave

TESTS = Path(__file__).resolve().parent
ROUTING = runpy.run_path(str(TESTS / "check-external-midi.py"))
WORKFLOW = ROUTING["WORKFLOW"]
SAMPLER = "http://samplv1.sourceforge.net/lv2"
EFFECT = "http://distrho.sf.net/plugins/MaBitcrush"


def mixed_project(path, port="-", version=10):
    """Create the shared scene for a v10 migration or v9 timing comparison."""
    ROUTING["old_project"](path)
    project = path.read_text().replace("tracks 3 4", "tracks 5 6")
    project = project.replace("output - 4", f"output {port} 4")
    project = project.replace("sync 0 -", """slot 3 4 4 0 0 25
track d melody amy 18 45 0 2 0 0 Chords
part d amy
endkit
controls d amy 0
endcontrols
slot 4 5 0 0 0 -25
track e melody midi 0 44 0 5 0 0 Sampler
output - 5 0 0 1 7 10 74
part e midi
endkit
controls e midi 0
endcontrols
sync 0 -""")
    project = project.replace("timeline 4", "timeline 7").replace(
        'part 1 0 0 1 1 0 1 0 ""', 'part 1 0 1 6 1 0 2 0 ""'
    )
    project = project.replace('fx 0 0 "" 0 0 0 0\n',
                              'fx 1 1 "" 0 5 0 0 12 6500 0.1 70 -3\n', 1)
    project = project.replace("macro 0 0 0", "macro 2 0 0", 1)
    project = project.replace('pattern 1 16 0 0 "A1"\ntiming 0 0\n', """pattern 1 16 2 0 "Live Bass"
timing 0 0
note 0 72000 36 95
note 192000 72000 43 90
pattern 6 16 1 0 "Edit Bass"
timing 0 0
note 0 48000 76 80
""")
    project = project.replace('pattern 3 16 0 0 "A1"\ntiming 0 0\n',
                              'pattern 3 16 1 0 "Wire"\ntiming 0 0\nnote 0 24000 60 95\n')
    common = "capture 0\ndrum_input" + " 0" * 17 + "\n"
    rack = ('fx 0 0 "" 0 0 0 0\n' * 4 + ("fx_cc" + " 0" * 16 + "\n") * 4 + "macro 0 0 0\n" * 8)
    chords = f'part 4 0 0 4 4 0 1 0 ""\n{common}{rack}' + """pattern 4 16 3 0 "Triad"
timing 0 0
note 96000 96000 48 65
note 96000 96000 52 65
note 96000 96000 55 65
"""
    # samplv1 stores an atom:Path referencing the embedded WAV by name.
    sample_name = b"sample-0.wav\0"
    with io.BytesIO() as buffer:
        with wave.open(buffer, "wb") as wav:
            wav.setparams((1, 2, 44100, 0, "NONE", "not compressed"))
            samples = (int(16000 * math.sin(i * .0373)) for i in range(22050))
            wav.writeframes(struct.pack("<22050h", *samples))
        sample = buffer.getvalue()
    sampler = f'part 5 3 0 5 5 0 1 0 "{SAMPLER}"\n{common}plugin 0 0 1 1\n'.encode()
    sampler += (f'state "{SAMPLER}#P101_SAMPLE_FILE" "http://lv2plug.in/ns/ext/atom#Path" 3 {len(sample_name)}\n'
                .encode() + sample_name + f'\nasset "sample-0.wav" {len(sample)}\n'.encode() + sample + b"\n")
    sample_rack = rack.replace('fx 0 0 "" 0 0 0 0', f'fx 2 0 "{EFFECT}" 0 0 0 0', 1)
    sampler += (sample_rack + 'pattern 5 16 1 0 "Sample"\ntiming 0 0\nnote 288000 72000 60 95\n').encode()
    data, sections = project.split("sections ", 1)
    data = (data + chords).encode() + sampler + ("sections " + sections).encode()
    if version == 9:
        data = data.replace(b"ZEROACID TRACKS 10\n", b"ZEROACID TRACKS 9\n", 1)
        data = re.sub(rb"(?m)^fx_cc [^\n]*\n", b"", data)
    path.write_bytes(data)


def exercise(trial, source, destination, port):
    keys = trial.keys
    path = trial.root / "data/zeroacid/tracks/INTEGRATED.ztrack"
    mixed_project(path, port)

    def open_project(name="INTEGRATED"):
        keys("ctrl+o", "4", *name.lower(), "return")
        trial.wait(lambda: f"Tracks Opened {name}" in trial.log.read_text(), f"open {name}")

    def save(name="INTEGRATED"):
        message = f"Tracks Saved {name}"
        count = trial.log.read_text().count(message)
        keys("ctrl+s")
        trial.wait(lambda: trial.log.read_text().count(message) > count, f"save {name}")
        return path.with_name(f"{name}.ztrack").read_bytes()

    def shot(label):
        return ROUTING["screenshot"](trial, label)

    def midi_for(seconds):
        end = time.monotonic() + seconds
        stream = bytearray()
        while time.monotonic() < end:
            stream.extend(ROUTING["read_midi"](destination))
            time.sleep(.02)
        stream.extend(ROUTING["read_midi"](destination))
        return bytes(stream)

    def block(data, owner):
        return data.split(f"\npart {owner} ".encode(), 1)[1].split(b"\npart ", 1)[0]

    def rms(samples):
        assert samples
        return math.sqrt(sum(value * value for value in samples) / len(samples))

    def sampler_peak(label):
        # Stopped, only the sampler sounds. Compare the same key with its
        # project insert enabled and bypassed.
        pcm = trial.root / f"{label}.pcm"
        offset = pcm.stat().st_size // 4 * 4
        keys("l")
        os.write(trial.keyboard.fd, struct.pack("=IHH", ord("a"), 0, 0))
        time.sleep(.25)
        samples = array.array("h", pcm.read_bytes()[offset:])
        os.write(trial.keyboard.fd, struct.pack("=IHH", ord("a"), 0, 1))
        keys("escape")
        time.sleep(1)  # Let the sampler envelope finish before flipping the insert.
        return max(map(abs, samples), default=0), len(set(samples[::2]))

    def sampler_audio(label):
        keys("g", "5", "return", "r")
        shot(f"{label}-sampler-rack")
        keys("e")
        shot(f"{label}-sampler-eng")
        wet_peak, wet_levels = sampler_peak(label)
        keys("r", "4")
        dry_peak, dry_levels = sampler_peak(label)
        keys("r", "4")
        assert min(wet_peak, dry_peak) > 100
        # The active bitcrusher reduces the channel to two levels at this
        # input gain. In bypass the same voice produces a continuous waveform.
        assert 1 < wet_levels < 16 and dry_levels > 100, (wet_levels, dry_levels)
        return wet_peak, wet_levels, dry_levels

    def replay(label):
        pcm = trial.root / f"{label}.pcm"
        # Compare the same arrangement with each instrument entering in its own beat.
        ROUTING["read_midi"](destination)
        keys("space")
        stream = midi_for(4.2)
        keys("ctrl+escape")
        stream += midi_for(.1)
        (trial.root / f"{label}.midi").write_bytes(stream)
        for pitch in (50, 60):
            attacks = stream.count(bytes((0x93, pitch, 95)))
            releases = stream.count(bytes((0x83, pitch, 0)))
            assert attacks == releases >= 2, (pitch, stream.hex())
        samples = array.array("h", pcm.read_bytes())
        # The final complete two-second cycle is past launch, UI and rack warm-up.
        samples = samples[-(44100 * 2 * 2 + 13000):-13000]
        assert max(map(abs, samples), default=0) > 500, label
        assert samples[::2] != samples[1::2], f"{label}: expected stereo mix"
        positions = [rms(samples[i:i + 4410 * 2]) for i in range(0, len(samples), 4410 * 2)]
        assert sum(level > 100 for level in positions) >= 9, (label, positions)
        return rms(samples)

    with trial.launch("integrated"):
        open_project()
        initial = save()
        assert initial.startswith(b"ZEROACID TRACKS 11\n")
        assert b'part 1 0 1 6 1 0 2 0 ""' in initial
        assert b'part 4 0 0 4 4 ' in initial
        assert b'asset "sample-0.wav" 44144' in block(initial, 5)
        assert EFFECT.encode() in block(initial, 5)
        assert f"output {port} 4 ".encode() in initial
        shot("seq")
        sample = sampler_audio("integrated")
        keys("g", "1", "return", "q")
        keys("space", "e")
        shot("eng-playing")
        keys("r")
        slots = shot("fx-slots-playing")
        keys("9")
        macros = shot("fx-macros-playing")
        keys("4", "x", "return", "5")
        os.write(source, bytes((0xB0, 74, 72)))
        time.sleep(.15)
        bound = save()
        assert b"macro 2 0 1\n" in block(bound, 1)
        assert b"fx_cc 0 75 " in block(bound, 1)
        keys("9")
        routing = shot("fx-routing-playing")
        assert len({slots, macros, routing}) == 3
        keys("l", "a")
        shot("play-playing")
        keys("escape", "w")
        shot("time-playing")
        keys("g", "g")
        shot("time-underlay-restored")
        keys("e", "g", "g")
        shot("previous-screen")

        keys("alt+return", "alt+q", "alt+2")
        changed = save()
        drive_row = rb"(?m)^fx 1 1 .*"
        assert re.search(drive_row, changed)[0] != re.search(drive_row, bound)[0]
        assert re.search(rb"(?m)^track b .*", changed)[0].split()[6] == b"1"
        keys("alt+backspace")
        assert save() == bound
        keys("ctrl+z")
        assert save() == changed
        keys("ctrl+y")
        assert save() == bound

        # A live note and a recorded hit go to the external track and channel.
        keys("g", "3", "return", "e", "8")
        shot("external-routing-playing")
        keys("l", "0")
        ROUTING["read_midi"](destination)
        keys("s")
        os.write(source, bytes((0x93, 67, 100, 0x83, 67, 0)))
        time.sleep(.2)
        keys("0", "escape", "w")
        wire = midi_for(.3)
        assert bytes((0x93, 50, 95)) in wire and bytes((0x83, 50, 0)) in wire, wire.hex()
        final = save()
        assert block(final, 1) == block(bound, 1), "Capture changed the inactive Bass edit or playing pattern"
        assert re.search(rb"(?m)^note \d+ \d+ 50 95$", block(final, 3)), block(final, 3)
        assert re.search(rb"(?m)^note \d+ \d+ 67 100$", block(final, 3)), block(final, 3)
        keys("ctrl+z", "ctrl+z")
        assert block(save(), 3) == block(bound, 3)
        keys("ctrl+y", "ctrl+y")
        assert save() == final

        keys("w", "ctrl+r")
        time.sleep(2.3)
        keys("ctrl+r", "space")
        trial.wait(trial.recording_ready, "finalized 44.1 kHz WAV")
        recording = next(trial.wavs.glob("*.wav"))
        trial.capture(recording)
        with wave.open(str(recording), "rb") as wav:
            assert 2 * 44100 <= wav.getnframes() <= 3.2 * 44100
        before = replay("integrated")
        keys("ctrl+q")

    with trial.launch("integrated-reopen"):
        open_project()
        assert save() == final
        reopened_sample = sampler_audio("integrated-reopen")
        assert reopened_sample[:2] == sample[:2], (sample, reopened_sample)
        after = replay("integrated-reopen")
        assert .8 < after / before < 1.25, (before, after)
        assert save() == final
        keys("ctrl+q")

    absence = final.replace(SAMPLER.encode(), b"urn:zeroacid:missing-instrument", 1).replace(
        port.encode(), b"WP48-Missing:0"
    )
    path.with_name("MISSING.ztrack").write_bytes(absence)
    with trial.launch("integrated-unavailable"):
        open_project("MISSING")
        keys("g", "5", "return", "e")
        shot("missing-sampler")
        keys("g", "3", "return", "e")
        shot("missing-endpoint")
        assert save("MISSING") == absence
        assert "Groovebox MIDI output opened" not in trial.log.read_text()
        keys("ctrl+q")
    print(f"Mixed replay PCM RMS {before:.1f} and {after:.1f}, sampler wet peak and wet/dry level counts "
          f"{sample} and {reopened_sample} before and after reopen", flush=True)
    return final


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", nargs="?", type=lambda path: str(Path(path).resolve()))
    parser.add_argument("--results", type=Path)
    fixtures = parser.add_mutually_exclusive_group()
    fixtures.add_argument("--fixture", type=Path, help="write a disposable mixed project and exit")
    fixtures.add_argument("--owner-fixtures", type=Path, help="write the four owner projects and sample in a new directory")
    parser.add_argument("--fixture-version", type=int, choices=(9, 10), default=10)
    parser.add_argument("--midi-port", default="-", help="destination saved in the generated fixture")
    args = parser.parse_args()
    if args.owner_fixtures:
        root = args.owner_fixtures
        root.mkdir()
        ROUTING["old_project"](root / "MIDI.ztrack")
        runpy.run_path(str(TESTS / "check-time-workflow.py"))["timing_project"](root / "TIME.ztrack")
        mixed_project(root / "INTEGRATED.ztrack", args.midi_port)
        mixed_project(root / "MATCHED.ztrack", args.midi_port, version=9)
        shutil.copyfile(TESTS.parent / "docs/audio/filter-sweep.wav", root / "SAMPLE.wav")
        return
    if args.fixture:
        mixed_project(args.fixture, args.midi_port, args.fixture_version)
        return
    if args.binary is None:
        parser.error("binary is required unless generating a fixture")
    os.environ.pop("DISPLAY", None)
    results = args.results or Path(tempfile.mkdtemp(prefix="zeroacid-phase4-"))
    results.mkdir(parents=True, exist_ok=True)
    saved = []
    for dark in (True, False):
        root = results / ("dark" if dark else "light")
        root.mkdir()
        with contextlib.ExitStack() as endpoints:
            source, input_end = pty.openpty()
            destination, output_end = pty.openpty()
            for fd in (source, input_end, destination, output_end):
                endpoints.callback(os.close, fd)
            tty.setraw(input_end)
            tty.setraw(output_end)
            os.set_blocking(destination, False)
            port = os.ttyname(output_end)
            keyboard = endpoints.enter_context(WORKFLOW["DesktopKeyboard"](root, TESTS / "polyphonic-sdl-input.c"))
            trial = WORKFLOW["Trial"](root, args.binary, keyboard, None, os.ttyname(input_end))
            config = trial.config.read_text().replace("dark_mode=1", f"dark_mode={int(dark)}")
            trial.config.write_text(config.replace("[external]\n", f"[external]\ndestination={port}\n"))
            saved.append(exercise(trial, source, destination, port).replace(port.encode(), b"MIDI_PORT"))
    # A human-timed DUB differs in placement. All other saved rows match by palette.
    assert re.sub(rb"(?m)^note \d+ \d+ (50 95|67 100)$", b"DUB", saved[0]) == re.sub(
        rb"(?m)^note \d+ \d+ (50 95|67 100)$", b"DUB", saved[1]
    )
    print(f"Phase 4 mixed project, MIDI, audio, performance history and reload in both palettes: {results}")


if __name__ == "__main__":
    main()
