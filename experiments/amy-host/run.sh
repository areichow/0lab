#!/bin/sh
set -eu
amy=${1:?usage: run.sh /path/to/amy}
revision=$(git -C "$amy" rev-parse HEAD)
[ "$revision" = d91a2b53ed25c3e56b4845a3a135067d3a0f45f1 ] || { echo "Unexpected AMY revision: $revision" >&2; exit 1; }
[ -z "$(git -C "$amy" status --porcelain -- src)" ] || { echo 'AMY src has local changes' >&2; exit 1; }
mkdir -p build/amy-host
sources='algorithms amy envelope examples parse filters oscillators pcm interp_partials custom delay log2_exp2 patches transfer sequencer instrument amy_midi api midi_mappings cv_trigger note_output i2s'
set --
for source in $sources; do set -- "$@" "$amy/src/$source.c"; done
cc -O3 -DNDEBUG -DAMY_NO_MINIAUDIO -DAMY_WAVETABLE -I"$amy/src" experiments/amy-host/main.c "$@" -lm -pthread -o build/amy-host/amy-host
build/amy-host/amy-host build/amy-host/reel.wav
