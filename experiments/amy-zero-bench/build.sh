#!/bin/sh
set -eu
amy=${1:?usage: build.sh /path/to/amy [compiler] [output]}
compiler=${2:-cc}
output=${3:-build/amy-zero-bench/bench-host}
link=${4:-dynamic}
case "$link" in static) linkflag=-static ;; dynamic) linkflag= ;; *) echo "link mode must be static or dynamic" >&2; exit 1 ;; esac
[ "$(git -C "$amy" rev-parse HEAD)" = d91a2b53ed25c3e56b4845a3a135067d3a0f45f1 ] || { echo 'Unexpected AMY revision' >&2; exit 1; }
[ -z "$(git -C "$amy" status --porcelain -- src)" ] || { echo 'AMY src has local changes' >&2; exit 1; }
mkdir -p "$(dirname "$output")"
sources='algorithms amy envelope examples parse filters oscillators pcm interp_partials custom delay log2_exp2 patches transfer sequencer instrument amy_midi api midi_mappings cv_trigger note_output i2s'
set --
for source in $sources; do set -- "$@" "$amy/src/$source.c"; done
"$compiler" $linkflag -O3 -DNDEBUG -DAMY_NO_MINIAUDIO -DAMY_WAVETABLE -I"$amy/src" -Iexperiments/amy-live experiments/amy-zero-bench/bench.c experiments/amy-live/phrase.c experiments/amy-live/adapter.c "$@" -lm -pthread -o "$output"
