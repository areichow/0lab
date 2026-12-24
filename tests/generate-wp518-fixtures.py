#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stage disposable projects, long mono/stereo WAVs, missing-file case, and launch script for WP 5.18 owner acceptance."""
import argparse
import hashlib
import math
import os
from pathlib import Path
import struct
import wave


def write_long_wav(path: Path, rate: int, channels: int, seconds: int, stereo_split: bool = False):
    """Generate a multi-passage WAV with clearly audible, distinct sections (no huge RAM spike)."""
    total_frames = rate * seconds
    chunk_frames = 4410
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(2)
        wf.setframerate(rate)
        frame = 0
        while frame < total_frames:
            n = min(chunk_frames, total_frames - frame)
            buf = bytearray()
            for i in range(n):
                idx = frame + i
                t = idx / rate
                # Distinct musical passages every 8 seconds so start/stop/loop ranges are immediately audible
                passage = int(t // 8) % 4
                freqs = (220.0, 277.18, 329.63, 440.0)
                f_l = freqs[passage]
                env = 0.55 + 0.35 * math.sin(2.0 * math.pi * 1.0 * t)
                s_l = int(12000 * env * math.sin(2.0 * math.pi * f_l * t))
                if channels == 2:
                    f_r = freqs[(passage + 1) % 4] if stereo_split else f_l
                    env_r = 0.55 + 0.35 * math.cos(2.0 * math.pi * 1.5 * t)
                    s_r = int(12000 * env_r * math.sin(2.0 * math.pi * f_r * t))
                    buf += struct.pack("<hh", s_l, s_r)
                else:
                    buf += struct.pack("<h", s_l)
            wf.writeframes(bytes(buf))
            frame += n


def write_unsupported_wav(path: Path):
    """Write an ADPCM (format tag 2) WAV to verify clear unsupported-encoding reporting."""
    hdr = struct.pack(
        "<4sI4s4sIHHIIHH4sI",
        b"RIFF", 36, b"WAVE",
        b"fmt ", 16, 2, 1, 44100, 88200, 2, 16,
        b"data", 0,
    )
    path.write_bytes(hdr)


def make_multisection_project(wav_stereo: str, wav_mono: str, wav_missing: str) -> str:
    """Build a v19 .0tr project with 2 Audio tracks + 1 AMY synth + 1 Drum track across 4 SONG sections."""
    lines = [
        "ZEROACID TRACKS 19",
        "settings 120 50 1",
        "tracks 4 5",
        # Track 0 (id=1): Audio Stereo Backing
        "slot 0 1 0 0 0 0",
        "track a melody midi 0 90 0 1 0 0 AudStereo",
        "output - 1 0 0 1 7 10 74",
        "part a midi",
        "endkit",
        "controls a midi 0",
        "endcontrols",
        # Track 1 (id=2): Audio Mono Lead/Vocal Stem
        "slot 1 2 0 0 0 0",
        "track b melody midi 0 85 0 2 0 0 AudMono",
        "output - 2 0 0 1 7 10 74",
        "part b midi",
        "endkit",
        "controls b midi 0",
        "endcontrols",
        # Track 2 (id=3): AMY Juno Synth
        "slot 2 3 6 0 0 -15",
        "track c melody amy 31 75 0 3 0 0 JunoBass",
        "part c amy",
        "endkit",
        "controls c amy 0",
        "endcontrols",
        # Track 3 (id=4): Schwung 8W8 Drums
        "slot 3 4 0 0 0 0",
        "track d drum 8w8 0 85 0 10 0 0 Drums8W8",
        "part d 6w6",
        "endkit",
        "controls d 6w6 0",
        "endcontrols",
        "part d 8w8",
        "endkit",
        "controls d 8w8 0",
        "endcontrols",
        "part d 9w9",
        "endkit",
        "controls d 9w9 0",
        "endcontrols",
        "sync 0 -",
        "timeline 10 1 1",
        "keyboard 0 0 3",
        "master 0",
        "input_quantize 0",
    ]

    def fx_block(slot0='fx 0 0 "" 0 0 0 0'):
        return [
            slot0,
            'fx 0 0 "" 0 0 0 0',
            'fx 0 0 "" 0 0 0 0',
            'fx 0 0 "" 0 0 0 0',
            "macro 0 0 0", "macro 0 0 0", "macro 0 0 0", "macro 0 0 0",
            "macro 0 0 0", "macro 0 0 0", "macro 0 0 0", "macro 0 0 0",
            "cc_routes 0",
        ]

    # Part 0: Audio Stereo (type=4), 3 patterns: P1 (full/looped), P2 (passage 2 slice), P3 (missing WAV)
    lines += [
        'part 1 4 0 1 1 0 3 0 ""',
        "capture 0", "transpose 0", "part_quantize 0", "dx7_voice 0",
        "drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
        'drum_port "" 1',
        "drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
    ] + fx_block('fx 1 2 "" 0 4 0 0 0.5 0.5 0.5 0.4') + [
        'pattern 1 16 0 0 "IntroLoop"',
        "timing 0 0", "ties 0 0",
        f'audio "{wav_stereo}" 0 1411200 352800 705600 1',
        'pattern 2 16 0 0 "BridgeSlc"',
        "timing 0 0", "ties 0 0",
        f'audio "{wav_stereo}" 705600 1058400 705600 1058400 0',
        'pattern 3 16 0 0 "MissingWav"',
        "timing 0 0", "ties 0 0",
        f'audio "{wav_missing}" 0 441000 0 441000 0',
    ]

    # Part 1: Audio Mono (type=4), 2 patterns
    lines += [
        'part 2 4 0 4 4 0 2 0 ""',
        "capture 0", "transpose 0", "part_quantize 0", "dx7_voice 0",
        "drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
        'drum_port "" 1',
        "drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
    ] + fx_block() + [
        'pattern 4 16 0 0 "MonoFull"',
        "timing 0 0", "ties 0 0",
        f'audio "{wav_mono}" 0 1411200 0 1411200 0',
        'pattern 5 16 0 0 "MonoLoop"',
        "timing 0 0", "ties 0 0",
        f'audio "{wav_mono}" 352800 705600 352800 529200 1',
    ]

    # Part 2: AMY Synth (type=0)
    lines += [
        'part 3 0 0 6 6 0 1 0 ""',
        "capture 0", "transpose 0", "part_quantize 0", "dx7_voice 0",
        "drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
        'drum_port "" 1',
        "drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
    ] + fx_block() + [
        'pattern 6 16 4 0 "Bass1"',
        "timing 0 0", "ties 0 0",
        "note 0 48000 36 96 0",
        "note 96000 48000 39 92 0",
        "note 192000 48000 41 96 0",
        "note 288000 48000 43 92 0",
    ]

    # Part 3: Drums 8W8 (type=1)
    lines += [
        'part 4 1 0 7 7 0 1 0 ""',
        "capture 0", "transpose 0", "part_quantize 0", "dx7_voice 0",
        "drum_input 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
        'drum_port "" 1',
        "drum_output 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0",
    ] + fx_block() + [
        'pattern 7 16 6 0 "Beat1"',
        "timing 0 0", "ties 0 0",
        "note 0 1 36 110 0",
        "note 96000 1 38 100 0",
        "note 192000 1 36 108 0",
        "note 288000 1 38 100 0",
        "note 48000 1 42 84 0",
        "note 240000 1 42 84 0",
    ]

    # 4 SONG sections exercising Pattern launch, Continue, section switch, and missing-file silence
    lines += [
        "sections 4",
        'section 32 1 4 "Intro"',
        "assign 1 1 1",
        "assign 2 0 0",
        "assign 3 1 6",
        "assign 4 1 7",
        'section 32 1 4 "Main"',
        "assign 1 3 0",
        "assign 2 1 4",
        "assign 3 3 0",
        "assign 4 3 0",
        'section 32 1 4 "Bridge"',
        "assign 1 1 2",
        "assign 2 1 5",
        "assign 3 1 6",
        "assign 4 1 7",
        'section 16 1 4 "Missing"',
        "assign 1 1 3",
        "assign 2 0 0",
        "assign 3 0 0",
        "assign 4 1 7",
        "end",
    ]
    return "\n".join(lines) + "\n"


def stage(output: Path, wav_root: str):
    output.mkdir(parents=True, exist_ok=True)
    home = output / "home"
    tracks_dir = output / "data/0lab/tracks"
    wavs_dir = output / "wavs"
    home.mkdir(parents=True, exist_ok=True)
    tracks_dir.mkdir(parents=True, exist_ok=True)
    wavs_dir.mkdir(parents=True, exist_ok=True)

    (home / ".0lab.conf").write_text("[application]\ntheme=default\n[external]\nmidi_in=no\nsource=\n")

    stereo_wav = wavs_dir / "long_stereo_32s.wav"
    mono_wav = wavs_dir / "long_mono_32s.wav"
    bad_wav = wavs_dir / "unsupported_adpcm.wav"
    write_long_wav(stereo_wav, rate=44100, channels=2, seconds=32, stereo_split=True)
    write_long_wav(mono_wav, rate=44100, channels=1, seconds=32, stereo_split=False)
    write_unsupported_wav(bad_wav)

    # Project paths use wav_root so the staged fixture works directly at /home/rev/owner-tests/wp-5.18 on Zero
    p_stereo = f"{wav_root}/wavs/long_stereo_32s.wav"
    p_mono = f"{wav_root}/wavs/long_mono_32s.wav"
    p_missing = f"{wav_root}/wavs/DOES_NOT_EXIST.wav"

    proj_text = make_multisection_project(p_stereo, p_mono, p_missing)
    (tracks_dir / "WP518-SONG.0tr").write_text(proj_text)
    (tracks_dir / "WP518-COPY.0tr").write_text(proj_text)

    launch = output / "launch.sh"
    launch.write_text(
        "#!/usr/bin/env bash\n"
        "set -euo pipefail\n"
        'DIR="$(cd -- "$(dirname -- "$0")" && pwd)"\n'
        'export HOME="$DIR/home"\n'
        'export XDG_CONFIG_HOME="$DIR/home/.config"\n'
        'export XDG_DATA_HOME="$DIR/data"\n'
        'exec /usr/bin/0lab "$@"\n'
    )
    os.chmod(launch, 0o755)

    (output / "README.txt").write_text(
        "WP 5.18 Owner Acceptance Fixtures (Streamed WAV Audio Tracks)\n"
        "=============================================================\n\n"
        "Launch:\n"
        "  /home/rev/owner-tests/wp-5.18/launch.sh\n\n"
        "Included fixtures:\n"
        "  - data/0lab/tracks/WP518-SONG.0tr : Multi-section SONG (2 Audio + AMY Juno + 8W8 Drums)\n"
        "  - data/0lab/tracks/WP518-COPY.0tr : Disposable copy for destructive/relink edits\n"
        "  - wavs/long_stereo_32s.wav        : 32 s stereo 44.1 kHz WAV with 4 distinct 8 s passages\n"
        "  - wavs/long_mono_32s.wav          : 32 s mono 44.1 kHz WAV with 4 distinct 8 s passages\n"
        "  - wavs/unsupported_adpcm.wav      : Unsupported ADPCM WAV for error-reporting check\n\n"
        "Walkthrough:\n"
        "  1. Open WP518-SONG (Ctrl+O -> Enter). Press Space to hear streamed stereo & mono Audio\n"
        "     tracks alongside live AMY Juno and 8W8 drums through SONG sections (Intro -> Main\n"
        "     [Continue] -> Bridge [slice switch] -> Missing [silent + notice]).\n"
        "  2. Select T-01 (AudStereo), press E (ENG) to inspect Start/Stop/Loop bounds, press 5 WAV\n"
        "     to open the picker, test unsupported_adpcm.wav rejection, relink P03 (MissingWav),\n"
        "     and edit/undo bounds with Ctrl+Z / Ctrl+Y.\n"
        "  3. Press R (FX) and I (MIXER) to test Track FX, pan, mute, solo, and Ctrl+R master WAV.\n"
        "  4. Press T (TRACKS) -> 4 +ADD -> Audio (Streamed WAV) to create a new Audio track.\n"
    )

    sums = []
    for p in sorted(output.rglob("*")):
        if p.is_file() and p.name != "SHA256SUMS":
            rel = p.relative_to(output)
            h = hashlib.sha256(p.read_bytes()).hexdigest()
            sums.append(f"{h}  {rel}")
    (output / "SHA256SUMS").write_text("\n".join(sums) + "\n")
    print(f"Staged WP 5.18 fixtures in {output} ({len(sums)} files)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--output", required=True, type=Path)
    ap.add_argument("--wav-root", default="/home/rev/owner-tests/wp-5.18")
    args = ap.parse_args()
    stage(args.output, args.wav_root)


if __name__ == "__main__":
    main()
