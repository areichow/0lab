// SPDX-License-Identifier: MIT
#include "amy_driver.h"
#include "../model/polyphonic/project.h"
#include "../model/polyphonic/musical_time.h"
#include <math.h>
#include "amy.h"
#include "amy_catalog.h"
#include <string.h>
#include <stdio.h>

/* The pinned ROM uses oscillator 0 for the Juno chain head or DX7 algorithm,
   oscillators 2 and 3 for the Juno pulse and saw, and 2–7 for DX7 operators. */
extern uint16_t *voice_to_base_osc, *osc_to_voice;

/* Physical allocation includes room for gaps between the six- and eight-oscillator
   ROM patches. The project admits at most LAB_OSCS occupied oscillators. */
enum { AMY_OSC_STORAGE = 320 };
typedef struct {
    uint16_t base;
    float cutoff, resonance, sustain, pulse, saw, feedback;
    uint32_t adsr[3];
    uint32_t operators[6][5];
} VoiceDefaults;
static VoiceDefaults rom[LAB_TRACKS][LAB_MAX_TRACK_VOICES];
static int patch[LAB_TRACKS], voice_count[LAB_TRACKS];
static float pan[LAB_TRACKS], pan_target[LAB_TRACKS];

static amy_bus_fx_cb bus_fx;
static void *bus_fx_user;
static uint32_t bus_fx_mask;

void amy_driver_set_bus_fx_hook(amy_bus_fx_cb cb, void *user)
{
    bus_fx = cb;
    bus_fx_user = user;
    bus_fx_mask = UINT32_MAX;
}

void amy_driver_set_bus_fx_mask(uint32_t mask) { bus_fx_mask = mask; }

static float bus_sample(float sample)
{
    // AMY's fixed-point bus has eight signed integer bits.
    return isfinite(sample) ? fmaxf(-128.0f, fminf(127.99999f, sample)) : 0.0f;
}

static void balance_bus(uint16_t bus, SAMPLE *channel, uint16_t frames)
{
    if (!patch[bus]) return;
    if (bus_fx && (bus_fx_mask & (UINT32_C(1) << bus)) && frames <= PHRASE_BLOCK) {
        float left[PHRASE_BLOCK], right[PHRASE_BLOCK];
        for (unsigned i = 0; i < frames; ++i) {
            left[i] = S2F(channel[i]);
            right[i] = S2F(channel[i + frames]);
        }
        bus_fx(bus, left, right, frames, bus_fx_user);
        for (unsigned i = 0; i < frames; ++i) {
            channel[i] = F2S(bus_sample(left[i]));
            channel[i + frames] = F2S(bus_sample(right[i]));
        }
    }
    float current = pan[bus], goal = pan_target[bus];
    if (current == 50 && goal == 50) return;
    const float step = (goal - current) / frames;
    for (int i = 0; i < frames; ++i) {
        current += step;
        if (current > 50) channel[i] = MUL8_SS(channel[i], F2S((100 - current) * .02f));
        else if (current < 50) channel[i + frames] = MUL8_SS(channel[i + frames], F2S(current * .02f));
    }
    pan[bus] = goal;
}
static float smooth[LAB_TRACKS][AMY_PARAMS], target[LAB_TRACKS][AMY_PARAMS];

void amy_driver_start(void)
{
    amy_config_t config = amy_default_config();
    config.features.reverb = config.features.chorus = config.features.echo = 0;
    config.platform.multithread = config.platform.multicore = 0;
    config.max_oscs = AMY_OSC_STORAGE;
    config.max_voices = LAB_MAX_VOICES;
    config.max_synths = LAB_TRACKS;
    config.max_buses = LAB_TRACKS;
    config.amy_external_bus_postprocess_hook = balance_bus;
    memset(patch, 0, sizeof patch);
    memset(voice_count, 0, sizeof voice_count);
    amy_start(config);
}

void amy_driver_stop(void)
{
    amy_driver_set_bus_fx_hook(NULL, NULL);
    amy_stop();
}

/* Mirror the pinned allocator's alternating first-fit search, leaving the
   current instrument untouched until every replacement voice fits. */
bool amy_driver_can_allocate(int track, int id, int count)
{
    const int cost = amy_patch_oscs(id);
    if (!cost || !lab_voice_count_valid(count) || track < 0 || track >= LAB_TRACKS) return false;
    uint16_t old[LAB_MAX_TRACK_VOICES], voices[LAB_MAX_TRACK_VOICES];
    const int old_count = instrument_get_num_voices(track, old);
    bool freed[LAB_MAX_VOICES] = {0}, occupied[AMY_OSC_STORAGE];
    for (int i = 0; i < old_count; ++i) freed[old[i]] = true;
    for (int i = 0; i < AMY_OSC_STORAGE; ++i)
        occupied[i] = AMY_IS_SET(osc_to_voice[i]) && !freed[osc_to_voice[i]];
    if (count == old_count) {
        memcpy(voices, old, count * sizeof *voices);
    } else {
        int assigned = 0;
        for (int i = 0; i < LAB_MAX_VOICES && assigned < count; ++i)
            if (freed[i] || AMY_IS_UNSET(voice_to_base_osc[i])) voices[assigned++] = i;
        if (assigned < count) return false;
    }
    for (int v = 0; v < count; ++v) {
        bool found = false;
        const int start = voices[v] % 2 ? 0 : AMY_OSC_STORAGE / 2;
        for (int i = 0; i < AMY_OSC_STORAGE && !found; ++i) {
            const int base = (start + i) % AMY_OSC_STORAGE;
            if (base + cost > AMY_OSC_STORAGE) continue;
            int free = 0;
            while (free < cost && !occupied[base + free]) ++free;
            if (free != cost) continue;
            for (int n = 0; n < cost; ++n) occupied[base + n] = true;
            found = true;
        }
        if (!found) return false;
    }
    return true;
}

bool amy_driver_patch(int track, int id, int count)
{
    if (!amy_driver_can_allocate(track, id, count)) return false;
    char message[48];
    /* DX7 ROM has no EQ phrase. Clear this track's old Juno EQ before load. */
    snprintf(message, sizeof message, "y%dx0,0,0Z", track);
    amy_add_message(message);
    snprintf(message, sizeof message, "i%div%dK%dy%dZ", track, count, id, track);
    amy_add_message(message);
    amy_settle_deltas();
    uint16_t voices[LAB_MAX_TRACK_VOICES];
    if (instrument_get_num_voices(track, voices) != count) return false;
    patch[track] = id;
    voice_count[track] = count;
    pan[track] = pan_target[track] = 50;
    for (int i = 0; i < count; ++i) {
        VoiceDefaults *r = &rom[track][i];
        r->base = voice_to_base_osc[voices[i]];
        struct synthinfo *head = synth[r->base];
        if (id < 128) {
            r->pulse = synth[r->base + 2]->amp_coefs[COEF_CONST];
            r->saw = synth[r->base + 3]->amp_coefs[COEF_CONST];
            r->cutoff = head->filter_logfreq_coefs[COEF_CONST];
            r->resonance = head->resonance;
            r->sustain = head->breakpoint_values[0][1];
            memcpy(r->adsr, head->breakpoint_times[0], sizeof r->adsr);
        } else {
            r->feedback = head->feedback;
            for (int op = 0; op < 6; ++op)
                memcpy(r->operators[op], synth[r->base + 2 + op]->breakpoint_times[0],
                       sizeof r->operators[op]);
        }
    }
    for (int p = 0; p < AMY_PARAMS; ++p) {
        smooth[track][p] = amy_parameter_default(id, p);
        target[track][p] = -1;
    }
    return true;
}

void amy_driver_unallocate(int track)
{
    if (!patch[track]) return;
    char message[24];
    snprintf(message, sizeof message, "i%dv0Z", track);
    amy_add_message(message);
    amy_settle_deltas();
    patch[track] = voice_count[track] = 0;
}

void amy_driver_note(int track, int pitch, int velocity)
{
    char message[48];
    snprintf(message, sizeof message, "i%dn%dl%.5fZ", track, pitch, velocity / 127.);
    amy_add_message(message);
}

void amy_driver_release(int track)
{
    char message[24];
    snprintf(message, sizeof message, "i%dl0Z", track);
    amy_add_message(message);
}

void amy_driver_level(int track, int level)
{
    amy_driver_parameter(track, AMY_PARAM_LEVEL, level);
}

void amy_driver_parameter(int track, int parameter, int value)
{
    if (patch[track] && amy_parameter_available(patch[track], parameter))
        target[track][parameter] = value;
}

static void apply_parameter(int track, int parameter, float value)
{
    if (parameter == AMY_PARAM_LEVEL) {
        instrument_set_level(track, value / 100);
        return;
    }
    if (parameter == AMY_PARAM_PAN) {
        pan_target[track] = value;
        return;
    }
    for (int i = 0; i < voice_count[track]; ++i) {
        const VoiceDefaults *r = &rom[track][i];
        struct synthinfo *head = synth[r->base];
        switch (parameter) {
            case AMY_PARAM_CUTOFF:
                head->filter_logfreq_coefs[COEF_CONST] = r->cutoff + (value - 48) / 12;
                break;
            case AMY_PARAM_RESONANCE:
                head->resonance = r->resonance * (value / 50);
                break;
            case AMY_PARAM_ATTACK:
            case AMY_PARAM_DECAY:
            case AMY_PARAM_RELEASE: {
                int stage = parameter == AMY_PARAM_RELEASE ? 2 : parameter - AMY_PARAM_ATTACK;
                head->breakpoint_times[0][stage] = r->adsr[stage] * (value / 50);
                break;
            }
            case AMY_PARAM_SUSTAIN:
                head->breakpoint_values[0][1] = value <= 50 ? r->sustain * (value / 50) :
                    r->sustain + (1 - r->sustain) * ((value - 50) / 50);
                break;
            case AMY_PARAM_WAVE:
                synth[r->base + 2]->amp_coefs[COEF_CONST] = value == 0 ? r->pulse : value == 1;
                synth[r->base + 3]->amp_coefs[COEF_CONST] = value == 0 ? r->saw : value == 2;
                break;
            case AMY_PARAM_FM_FEEDBACK:
                head->feedback = value / 100;
                break;
            case AMY_PARAM_FM_ENVELOPE:
                for (int op = 0; op < 6; ++op)
                    for (int stage = 0; stage < 5; ++stage)
                        synth[r->base + 2 + op]->breakpoint_times[0][stage] =
                            r->operators[op][stage] * (value / 50);
                break;
        }
    }
}

const int16_t *amy_driver_render(void)
{
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (!patch[t]) continue;
        for (int p = 0; p < AMY_PARAMS; ++p) {
            if (!amy_parameter_available(patch[t], p)) continue;
            const bool fm = p == AMY_PARAM_FM_FEEDBACK;
            const float factory = amy_parameter_default(patch[t], p);
            const float goal = target[t][p] < 0 ? factory : target[t][p];
            float *current = &smooth[t][p];
            if (*current == goal) continue;
            const bool ramp = p == AMY_PARAM_LEVEL || p == AMY_PARAM_CUTOFF ||
                              p == AMY_PARAM_RESONANCE || fm;
            const float diff = goal - *current;
            *current = !ramp || *current < 0 || (diff > -.05f && diff < .05f) ? goal : *current + diff * .42f;
            apply_parameter(t, p, *current);
        }
    }
    return amy_simple_fill_buffer();
}
