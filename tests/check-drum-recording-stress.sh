#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")/.." && pwd)"
engine="$root/third_party/miniacid"
six="$root/third_party/schwung-6w6/src"
eight="$root/third_party/schwung-8w8/src/dsp"
nine="$root/third_party/schwung-9w9"
scratch="$(mktemp -d)"
trap 'rm -rf -- "$scratch"' EXIT
export ZEROACID_9W9_ASSETS="$nine"
export XDG_DATA_HOME="$scratch/data"
"${CC:-cc}" -std=c11 -O2 -I"$nine/src/dsp" -c "$nine/src/dsp/9w9_engine.c" -o "$scratch/w9.o"
"${CXX:-c++}" -std=c++17 -O2 -pthread -I"$engine" -I"$engine/src/dsp" -I"$six/dsp" \
  -I"$six/vendor/606" -I"$eight" -I"$nine/src/dsp" -I"$root/src/platform" -I"$root/src/model" \
  "$root/tests/drum-recording-stress.cpp" "$root/src/platform/master_recording.cpp" \
  "$engine"/src/dsp/*.cpp "$engine"/{scenes,json_evented}.cpp \
  "$six/dsp/sd606_engine.cpp" "$eight/w8_engine.cpp" "$scratch/w9.o" -o "$scratch/stress"
"$scratch/stress"

python3 - "$XDG_DATA_HOME" <<'PY_WAV'
from pathlib import Path
import struct
import sys
import wave

takes = {}
for path in Path(sys.argv[1]).rglob("*.wav"):
    with wave.open(str(path), "rb") as wav:
        assert wav.getframerate() == 44100 and wav.getsampwidth() == 2
        takes[wav.getnchannels()] = (wav.getnframes(), wav.readframes(2))
assert takes[1][0] == 1400 * 256
assert takes[2] == (2, struct.pack("<hhhh", 12, -34, 2048, -4096))
PY_WAV
