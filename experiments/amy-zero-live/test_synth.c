#include "synth.h"
#include "adapter.h"
#include "amy.h"
#include "../../src/instrument/amy_catalog.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    adapter_start_engine();
    LabSequencer s = {0};
    lab_init(&s, lab_synth, NULL);
    adapter_block();
    uint16_t a[LAB_DEFAULT_BASS_VOICES], current[LAB_DEFAULT_BASS_VOICES], b[LAB_VOICES];
    assert(instrument_get_num_voices(0, a) == LAB_DEFAULT_BASS_VOICES);
    lab_live(&s, 0, LAB_KEYBOARD, 48, 96);
    adapter_block();
    const InstrumentDescriptor *amy = amy_descriptor();
    for (unsigned i = 0; i < amy->patch_count; ++i) {
        int id = amy->patches[i].id;
        lab_live(&s, 1, LAB_KEYBOARD, 60, 96);
        adapter_block();
        lab_change_patch(&s, 1, id);
        const int16_t *pcm = adapter_block();
        assert(instrument_get_num_voices(0, current) == LAB_DEFAULT_BASS_VOICES);
        assert(instrument_get_num_voices(1, b) == LAB_VOICES);
        assert(!memcmp(a, current, sizeof a));
        assert(instrument_get_patch_number(0) == 31 && instrument_get_patch_number(1) == id);
        assert(instrument_get_oscs_per_voice(1) == amy_patch_oscs(id));
        for (int j = 0; j < LAB_DEFAULT_BASS_VOICES; ++j)
            for (int k = 0; k < LAB_VOICES; ++k) assert(a[j] != b[k]);
        int nonzero = 0;
        for (unsigned j = 0; j < 2 * PHRASE_BLOCK; ++j) nonzero += pcm[j] != 0;
        assert(nonzero);
    }
    adapter_stop();
    puts("Pinned AMY patches, oscillator counts, and isolated synth allocation passed");
}
