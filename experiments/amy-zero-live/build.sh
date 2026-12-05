#!/bin/sh
set -eu
amy=${1:?usage: build.sh /path/to/amy}
[ "$(git -C "$amy" rev-parse HEAD)" = d91a2b53ed25c3e56b4845a3a135067d3a0f45f1 ]
[ -z "$(git -C "$amy" status --porcelain -- src)" ]
cc=${CC:-.cache/cross-bin/aarch64-linux-gnu-gcc}
sysroot=$(realpath .cache/sdk_bsp-src)
lib="$sysroot/usr/lib/aarch64-linux-gnu"
gccdir="$sysroot/usr/lib/gcc/aarch64-linux-gnu/14"
mkdir -p build/amy-zero-live
sources='algorithms amy envelope examples parse filters oscillators pcm interp_partials custom delay log2_exp2 patches transfer sequencer instrument amy_midi api midi_mappings cv_trigger note_output i2s'
set --
for source in $sources; do set -- "$@" "$amy/src/$source.c"; done
"$cc" --sysroot="$sysroot" -B"$lib/" -B"$gccdir/" -Wl,-rpath-link,"$lib" -L"$lib" -isystem "$sysroot/usr/include/aarch64-linux-gnu" -O3 -DNDEBUG -DAMY_NO_MINIAUDIO -DAMY_WAVETABLE -I.cache/miniaudio-src -I"$amy/src" -Iexperiments/amy-live -Iexperiments/amy-zero-live -Isrc/model \
    experiments/amy-zero-live/main.c experiments/amy-zero-live/controls.c experiments/amy-zero-live/midi_port.c \
    experiments/amy-zero-live/synth.c experiments/amy-live/phrase.c experiments/amy-live/adapter.c \
    experiments/amy-live/project.c experiments/amy-live/project_file.c experiments/amy-live/sequencer.c \
    experiments/amy-live/editor.c experiments/amy-live/midi_route.c "$@" -lm -ldl -pthread -o build/amy-zero-live/amy-zero-live
