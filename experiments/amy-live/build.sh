#!/bin/sh
set -eu
amy=${1:?usage: build.sh /path/to/amy}
[ "$(git -C "$amy" rev-parse HEAD)" = d91a2b53ed25c3e56b4845a3a135067d3a0f45f1 ] || { echo 'Unexpected AMY revision' >&2; exit 1; }
[ -z "$(git -C "$amy" status --porcelain -- src)" ] || { echo 'AMY src has local changes' >&2; exit 1; }
mkdir -p build/amy-live
sources='algorithms amy envelope examples parse filters oscillators pcm interp_partials custom delay log2_exp2 patches transfer sequencer instrument amy_midi api midi_mappings cv_trigger note_output i2s'
set --
for source in $sources; do set -- "$@" "$amy/src/$source.c"; done
cc -O3 -DNDEBUG -DAMY_NO_MINIAUDIO -DAMY_WAVETABLE -I"$amy/src" $(pkg-config --cflags sdl2 freetype2) experiments/amy-live/live.c experiments/amy-live/input.c experiments/amy-live/phrase.c experiments/amy-live/adapter.c "$@" $(pkg-config --libs sdl2 freetype2) -lm -pthread -o build/amy-live/amy-live
cc -O3 -DNDEBUG -DAMY_NO_MINIAUDIO -DAMY_WAVETABLE -I"$amy/src" experiments/amy-live/probe.c experiments/amy-live/adapter.c "$@" -lm -pthread -o build/amy-live/probe
cc -O3 -DAMY_NO_MINIAUDIO -DAMY_WAVETABLE -I"$amy/src" experiments/amy-live/render_demo.c experiments/amy-live/phrase.c experiments/amy-live/adapter.c "$@" -lm -pthread -o build/amy-live/render-demo
cc -std=c11 -Wall -Wextra experiments/amy-live/input.c experiments/amy-live/test_input.c -o build/amy-live/test-input
cc -std=c11 -Wall -Wextra -Werror experiments/amy-live/phrase.c experiments/amy-live/test_phrase.c -o build/amy-live/test-phrase
cc -std=c11 -Wall -Wextra -Werror experiments/amy-live/phrase.c experiments/amy-live/test_demo.c -o build/amy-live/test-demo
cc -std=c11 -Wall -Wextra -Werror -Iexperiments/amy-live experiments/amy-zero-live/keys.c experiments/amy-zero-live/test_keys.c experiments/amy-live/input.c -o build/amy-live/test-zero-keys
build/amy-live/test-demo
build/amy-live/test-zero-keys
build/amy-live/test-input
build/amy-live/test-phrase
build/amy-live/probe
cc -std=c11 -Wall -Wextra -Werror -Isrc/model -Iexperiments/amy-zero-live \
    experiments/amy-live/test_lab.c experiments/amy-live/project.c experiments/amy-live/project_file.c \
    experiments/amy-live/phrase.c experiments/amy-live/sequencer.c experiments/amy-live/editor.c \
    experiments/amy-live/midi_route.c experiments/amy-zero-live/midi_port.c -lm -lutil -o build/amy-live/test-lab
build/amy-live/test-lab
cc -O3 -DAMY_NO_MINIAUDIO -DAMY_WAVETABLE -I"$amy/src" -Iexperiments/amy-live \
    experiments/amy-zero-live/test_synth.c experiments/amy-zero-live/synth.c \
    experiments/amy-live/adapter.c experiments/amy-live/phrase.c experiments/amy-live/project.c \
    experiments/amy-live/sequencer.c "$@" -lm -pthread -o build/amy-live/test-lab-synth
build/amy-live/test-lab-synth
