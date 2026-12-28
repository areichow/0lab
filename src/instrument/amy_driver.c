// SPDX-License-Identifier: MIT
#ifdef __linux__
#define _GNU_SOURCE
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#include "amy_driver.h"
#include "../model/polyphonic/project.h"
#include "../model/polyphonic/musical_time.h"
#include <math.h>
#include "amy.h"
#include "amy_catalog.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* The pinned ROM uses oscillator 0 for the Juno chain head or DX7 algorithm,
   oscillators 2 and 3 for the Juno pulse and saw, and 2–7 for DX7 operators. */
extern uint16_t *voice_to_base_osc, *osc_to_voice;

/* Physical allocation includes room for gaps between four-, six-, eight- and
   25-oscillator ROM patches. The project admits at most LAB_OSCS occupied oscillators. */
enum { AMY_OSC_STORAGE = 1280 };
typedef struct {
    uint32_t time[5];
    float value[5];
    uint8_t type;
} EnvelopeRom;

typedef struct {
    float level, ratio, frequency, lfo;
    int32_t scaling;
    EnvelopeRom eg;
} OperatorRom;

typedef struct {
    uint16_t base;
    float cutoff, key_follow, filter_eg, filter_lfo, resonance;
    float gain, amp_eg, amp_gate, width, pwm, dco_gain[4], pitch[3], pitch_lfo[3];
    float lfo_rate, lfo_eg, head_pitch, head_pitch_eg, head_pitch_lfo, feedback;
    uint16_t lfo_wave;
    uint8_t algorithm;
    EnvelopeRom head_eg, gate_eg, lfo_env;
    OperatorRom op[6];
} VoiceDefaults;
static VoiceDefaults rom[LAB_TRACKS][LAB_MAX_TRACK_VOICES];
static SAMPLE rom_eq[LAB_TRACKS][3];
static int rom_display[LAB_TRACKS][AMY_PARAMS];
static int edits[LAB_TRACKS][AMY_PARAMS];
static unsigned dirty[LAB_TRACKS];
enum { DIRTY_DX_OPS = 63, DIRTY_DX_PITCH = 64, DIRTY_LFO = 128, DIRTY_DX_ALGORITHM = 256, DIRTY_JUNO = 512 };
static const uint16_t lfo_waves[] = {SINE, TRIANGLE, SAW_UP, SAW_DOWN, PULSE, NOISE};
static const float hpf_db[4][3] = {{7, -3, -3}, {0, 0, 0}, {-8, 0, 0}, {-15, 8, 8}};
static SAMPLE hpf_gain[4][3];

static int patch[LAB_TRACKS], voice_count[LAB_TRACKS];
static bool allocated[LAB_TRACKS];
static float pan[LAB_TRACKS], pan_target[LAB_TRACKS];
static float bus_peak[LAB_TRACKS];

static float finite_or(float value, float fallback)
{
    return isfinite(value) ? value : fallback;
}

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

float amy_driver_take_bus_peak(int track)
{
    if (track < 0 || track >= LAB_TRACKS) return 0.0f;
    const float peak = bus_peak[track];
    bus_peak[track] = 0.0f;
    return peak;
}

static float bus_sample(float sample)
{
    // AMY's fixed-point bus has eight signed integer bits.
    return isfinite(sample) ? fmaxf(-128.0f, fminf(127.99999f, sample)) : 0.0f;
}

static void balance_bus(uint16_t bus, SAMPLE *channel, uint16_t frames)
{
    if (!allocated[bus]) return;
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
    if (current != 50 || goal != 50) {
        const float step = (goal - current) / frames;
        for (int i = 0; i < frames; ++i) {
            current += step;
            if (current > 50) channel[i] = MUL8_SS(channel[i], F2S((100 - current) * .02f));
            else if (current < 50) channel[i + frames] = MUL8_SS(channel[i + frames], F2S(current * .02f));
        }
        pan[bus] = goal;
    }
    SAMPLE max_s = 0;
    const unsigned total = 2u * frames;
    for (unsigned i = 0; i < total; ++i) {
        const SAMPLE s = channel[i] < 0 ? -channel[i] : channel[i];
        if (s > max_s) max_s = s;
    }
    const float peak = S2F(max_s);
    if (peak > bus_peak[bus]) bus_peak[bus] = peak;
}
static float smooth[LAB_TRACKS][AMY_PARAMS], target[LAB_TRACKS][AMY_PARAMS];

#if defined(__linux__) && AMY_CORES > 1
typedef struct {
    pthread_t threads[AMY_MAX_CORES];
    int total_cores;
    bool started;
    _Atomic uint32_t epoch;
    _Atomic uint32_t stop;
    _Atomic uint32_t remaining;
    _Atomic uint32_t producer_waiting;
    uint8_t active_cores;
    uint16_t range_count[AMY_MAX_CORES];
    amy_osc_range_t ranges[AMY_MAX_CORES][LAB_MAX_VOICES];
} AmyWorkerPool;

static AmyWorkerPool workers;
static int configured_max_cores = 0;

void amy_driver_set_max_cores(int cores)
{
    configured_max_cores = cores;
}

int amy_driver_active_cores(void)
{
    return workers.started ? workers.total_cores : 1;
}

static inline void cpu_relax(void)
{
#if defined(__aarch64__) || defined(__arm__)
    __asm__ volatile("yield" ::: "memory");
#elif defined(__x86_64__) || defined(__i386__)
    __asm__ volatile("pause" ::: "memory");
#else
    sched_yield();
#endif
}

static inline void futex_wait(_Atomic uint32_t *addr, uint32_t expected)
{
    syscall(SYS_futex, (uint32_t *)addr, FUTEX_WAIT_PRIVATE, expected, NULL, NULL, 0);
}

static inline void futex_wake_one(_Atomic uint32_t *addr)
{
    syscall(SYS_futex, (uint32_t *)addr, FUTEX_WAKE_PRIVATE, 1, NULL, NULL, 0);
}

static inline void futex_wake_all(_Atomic uint32_t *addr)
{
    syscall(SYS_futex, (uint32_t *)addr, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
}

static void *amy_worker_main(void *arg)
{
    const uint8_t core = (uint8_t)(uintptr_t)arg;
    char name[16];
    snprintf(name, sizeof name, "0lab-amy-w%u", (unsigned)core);
    pthread_setname_np(pthread_self(), name);
    my_srand48(517730u + core);

    /* Match the audio producer's SCHED_RR priority when permitted by RLIMIT_RTPRIO. */
    struct sched_param sp = {.sched_priority = 6};
    (void)pthread_setschedparam(pthread_self(), SCHED_RR, &sp);

    uint32_t seen_epoch = 0;
    for (;;) {
        uint32_t cur = atomic_load_explicit(&workers.epoch, memory_order_acquire);
        if (cur == seen_epoch) {
            if (atomic_load_explicit(&workers.stop, memory_order_acquire)) break;
            unsigned spins = 0;
            while (cur == seen_epoch &&
                   !atomic_load_explicit(&workers.stop, memory_order_acquire) &&
                   spins < 32) {
                ++spins;
                cpu_relax();
                cur = atomic_load_explicit(&workers.epoch, memory_order_acquire);
            }
            if (cur == seen_epoch) {
                if (atomic_load_explicit(&workers.stop, memory_order_acquire)) break;
                futex_wait(&workers.epoch, seen_epoch);
                continue;
            }
        }
        seen_epoch = cur;
        if (atomic_load_explicit(&workers.stop, memory_order_acquire)) break;
        if (core < workers.active_cores) {
            amy_render_ranges(workers.ranges[core], workers.range_count[core], core);
            if (atomic_fetch_sub_explicit(&workers.remaining, 1, memory_order_acq_rel) == 1) {
                atomic_thread_fence(memory_order_seq_cst);
                if (atomic_load_explicit(&workers.producer_waiting, memory_order_seq_cst) != 0)
                    futex_wake_one(&workers.remaining);
            }
        }
    }
    return NULL;
}

static void amy_workers_stop(void)
{
    if (!workers.started) return;
    atomic_store_explicit(&workers.stop, 1, memory_order_release);
    workers.active_cores = 0;
    atomic_fetch_add_explicit(&workers.epoch, 1, memory_order_release);
    futex_wake_all(&workers.epoch);
    for (int c = 1; c < workers.total_cores; ++c)
        pthread_join(workers.threads[c], NULL);
    workers.total_cores = 1;
    workers.started = false;
}

static void amy_workers_start(void)
{
    if (workers.started) amy_workers_stop();
    long nproc = sysconf(_SC_NPROCESSORS_ONLN);
    /* Reserve one core on 4+-core devices for audio I/O, UI and OS services. */
    int desired = nproc >= 4 ? (int)nproc - 1 : (nproc > 1 ? (int)nproc : 1);
    if (desired > AMY_CORES) desired = AMY_CORES;
    if (configured_max_cores >= 1 && configured_max_cores <= AMY_CORES)
        desired = configured_max_cores;
    atomic_init(&workers.epoch, 0);
    atomic_init(&workers.stop, 0);
    atomic_init(&workers.remaining, 0);
    atomic_init(&workers.producer_waiting, 0);
    workers.active_cores = 0;
    workers.total_cores = 1;
    workers.started = true;
    for (int c = 1; c < desired; ++c) {
        if (pthread_create(&workers.threads[c], NULL, amy_worker_main, (void *)(uintptr_t)c) != 0)
            break;
        workers.total_cores = c + 1;
    }
}
#else
void amy_driver_set_max_cores(int cores) { (void)cores; }
int amy_driver_active_cores(void) { return 1; }
static void amy_workers_start(void) {}
static void amy_workers_stop(void) {}
#endif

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
    memset(allocated, 0, sizeof allocated);
    memset(voice_count, 0, sizeof voice_count);
    memset(bus_peak, 0, sizeof bus_peak);
    amy_start(config);
    for (int i = 0; i < 4; ++i)
        for (int b = 0; b < 3; ++b) hpf_gain[i][b] = F2S(powf(10, hpf_db[i][b] / 20));
    amy_workers_start();
}

void amy_driver_stop(void)
{
    amy_workers_stop();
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
        const int start = amy_global.config.platform.multicore ? (voices[v] % 2 ? 0 : AMY_OSC_STORAGE / 2) : 0;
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

static EnvelopeRom read_eg(const struct synthinfo *osc, unsigned set)
{
    EnvelopeRom eg = {.type = osc->eg_type[set]};
    for (int i = 0; i < 5; ++i) {
        AMY_UNSET(eg.time[i]);
        if (i < osc->max_num_breakpoints[set]) {
            eg.time[i] = osc->breakpoint_times[set][i];
            eg.value[i] = osc->breakpoint_values[set][i];
        }
    }
    return eg;
}

static void set_eg(struct synthinfo *osc, unsigned set, const EnvelopeRom *eg)
{
    osc->eg_type[set] = eg->type;
    for (unsigned i = 0; i < 5 && i < osc->max_num_breakpoints[set]; ++i) {
        osc->breakpoint_times[set][i] = eg->time[i];
        osc->breakpoint_values[set][i] = eg->value[i];
    }
}

static int milliseconds(uint32_t samples)
{
    return AMY_IS_UNSET(samples) ? 0 : (int)lround(samples * (1000.0 / AMY_SAMPLE_RATE));
}

static uint32_t samples(int milliseconds)
{
    return ((uint32_t)milliseconds * (AMY_SAMPLE_RATE / 100) + 5) / 10;
}

static int level_from_gain(float gain, float full)
{
    return gain <= 0.000188f ? 0 : (int)lroundf(99 + 8 * log2f(gain / full));
}

static float gain_from_level(int level, float full)
{
    return level == 0 ? 0 : full * exp2f((level - 99) * .125f);
}

static void read_dx_display(int *display, const VoiceDefaults *r)
{
    display[AMY_DX_ALGORITHM] = r->algorithm;
    for (int op = 0; op < 6; ++op) {
        const OperatorRom *o = &r->op[op];
        int *v = &display[AMY_DX_OP1 + op * AMY_OP_PARAMS];
        const bool ratio = AMY_IS_SET(o->ratio);
        v[AMY_OP_MODE] = ratio ? 0 : 1;
        v[AMY_OP_RATIO] = ratio ? lroundf(exp2f(o->ratio) * 1000) : 1000;
        v[AMY_OP_FIXED] = ratio ? 4400 : lroundf(freq_of_logfreq(o->frequency) * 10);
        v[AMY_OP_LEVEL] = level_from_gain(o->level, 2);
        v[AMY_OP_AMP_LFO] = lroundf(o->lfo * 100);
        int fields[DX7_SCALE_NUM_FIELDS];
        dx7_scale_unpack(o->scaling, fields);
        for (int i = 0; i < 5; ++i) v[AMY_OP_BREAKPOINT + i] = fields[i];
        v[AMY_OP_RATE] = fields[5];
        v[AMY_OP_VEL] = fields[6];
        v[AMY_OP_L0] = level_from_gain(o->eg.value[0], 1);
        for (int seg = 0; seg < 4; ++seg) {
            v[AMY_OP_T1 + 2 * seg] = milliseconds(o->eg.time[seg + 1]);
            v[AMY_OP_L1 + 2 * seg] = level_from_gain(o->eg.value[seg + 1], 1);
        }
    }
    for (int seg = 0; seg < 4; ++seg) {
        display[AMY_DX_PITCH_EG + 2 * seg] = milliseconds(r->head_eg.time[seg + 1]);
        display[AMY_DX_PITCH_EG + 2 * seg + 1] =
            lroundf((r->head_eg.value[seg + 1] - 1) * r->head_pitch_eg * 120);
    }
    display[AMY_DX_PITCH_EG + 8] = lroundf((r->head_eg.value[0] - 1) * r->head_pitch_eg * 120);
    for (int i = 0; i < 6; ++i) if (lfo_waves[i] == r->lfo_wave) display[AMY_DX_SHAPE] = i;
    display[AMY_DX_RATE] = lroundf(freq_of_logfreq(r->lfo_rate) * 100);
    display[AMY_DX_DELAY] = milliseconds(r->lfo_env.time[0]);
    display[AMY_DX_PITCH_LFO] = lroundf(r->head_pitch_lfo * 120);
}

static void read_rom_display(int track)
{
    int *display = rom_display[track];
    const VoiceDefaults *r = &rom[track][0];
    const AmyFamily family = amy_patch_family(patch[track]);
    for (int i = 0; i < AMY_PARAMS; ++i) display[i] = amy_parameter_default(patch[track], i);
    if (family == AMY_FAMILY_DX7) {
        read_dx_display(display, r);
        display[AMY_PARAM_FM_FEEDBACK] = MAX(0, MIN(50, (int)lroundf(finite_or(r->feedback, 0.16f) * 100)));
    } else if (family == AMY_FAMILY_JUNO || family == AMY_FAMILY_AMYBOARD) {
        const int oscs = family == AMY_FAMILY_AMYBOARD ? 2 : 4;
        display[AMY_PARAM_ATTACK] = milliseconds(r->head_eg.time[0]);
        display[AMY_PARAM_DECAY] = milliseconds(r->head_eg.time[1]);
        display[AMY_PARAM_SUSTAIN] = MAX(0, MIN(100, (int)lroundf(finite_or(r->head_eg.value[1], 0.5f) * 100)));
        display[AMY_PARAM_RELEASE] = milliseconds(r->head_eg.time[2]);
        const bool pulse_on = r->dco_gain[0] > 0.0f;
        const bool saw_on = r->dco_gain[1] > 0.0f;
        display[AMY_PARAM_WAVE] = pulse_on && saw_on ? 0 : pulse_on ? 1 : saw_on ? 2 : 3;
        display[AMY_JUNO_RANGE] = 1 + lroundf(r->pitch[0]);
        for (int i = 0; i < oscs; ++i) display[AMY_JUNO_PULSE + i] = lroundf(r->dco_gain[i] * 100);
        display[AMY_JUNO_WIDTH] = lroundf(r->width * 100);
        display[AMY_JUNO_PWM] = lroundf(r->pwm * 100);
        display[AMY_JUNO_KEY_FOLLOW] = lroundf(r->key_follow * 100);
        display[AMY_JUNO_FILTER_ENV] = lroundf(r->filter_eg * 10);
        display[AMY_JUNO_FILTER_LFO] = lroundf(r->filter_lfo * 10);
        for (int i = 0; i < 4; ++i)
            if (!memcmp(rom_eq[track], hpf_gain[i], sizeof rom_eq[track])) display[AMY_JUNO_HPF] = i;
        display[AMY_JUNO_RATE] = lroundf(freq_of_logfreq(r->lfo_rate) * 100);
        display[AMY_JUNO_DELAY] = milliseconds(r->lfo_env.time[0]);
        display[AMY_JUNO_PITCH_LFO] = lroundf(r->pitch_lfo[0] * 120);
        display[AMY_JUNO_AMP_MODE] = r->amp_eg == 0;
        display[AMY_JUNO_GAIN] = lroundf(r->gain * 100);
    }
    for (int i = 0; i < AMY_PARAMS; ++i) {
        if (!amy_parameter_wide(i)) continue;
        const InstrumentParameter *p = &amy_descriptor()->parameters[i];
        display[i] = MAX(p->minimum, MIN(p->maximum, display[i]));
    }
}

int amy_driver_rom_value(int track, int parameter)
{
    return allocated[track] ? rom_display[track][parameter] : amy_parameter_default(0, parameter);
}

bool amy_driver_patch(int track, int id, int count)
{
    if (!amy_driver_can_allocate(track, id, count)) return false;
    char message[48];
    /* DX7 and non-Juno ROMs have no EQ phrase. Clear this track's old EQ before load. */
    snprintf(message, sizeof message, "y%dx0,0,0Z", track);
    amy_add_message(message);
    snprintf(message, sizeof message, "i%div%dK%dy%dZ", track, count, id, track);
    amy_add_message(message);
    amy_settle_deltas();
    uint16_t voices[LAB_MAX_TRACK_VOICES];
    bool ok = instrument_get_num_voices(track, voices) == count;
    for (int i = 0; ok && i < count; ++i)
        if (AMY_IS_UNSET(voice_to_base_osc[voices[i]])) ok = false;
    if (!ok) {
        snprintf(message, sizeof message, "i%dv0Z", track);
        amy_add_message(message);
        amy_settle_deltas();
        patch[track] = voice_count[track] = 0;
        allocated[track] = false;
        bus_peak[track] = 0.0f;
        return false;
    }
    patch[track] = id;
    allocated[track] = true;
    voice_count[track] = count;
    pan[track] = pan_target[track] = 50;
    const AmyFamily family = amy_patch_family(id);
    for (int i = 0; i < count; ++i) {
        VoiceDefaults *r = &rom[track][i];
        memset(r, 0, sizeof *r);
        r->base = voice_to_base_osc[voices[i]];
        if (family == AMY_FAMILY_PIANO) continue;
        struct synthinfo *head = synth[r->base];
        const struct synthinfo *lfo = synth[r->base + 1];
        r->head_eg = read_eg(head, 0);
        r->lfo_env = read_eg(lfo, 0);
        r->lfo_rate = finite_or(lfo->logfreq_coefs[COEF_CONST], logfreq_of_freq(5.0f));
        r->lfo_wave = lfo->wave;
        r->lfo_eg = finite_or(lfo->amp_coefs[COEF_EG0], 0.0f);
        if (family == AMY_FAMILY_JUNO || family == AMY_FAMILY_AMYBOARD) {
            const int oscs = family == AMY_FAMILY_AMYBOARD ? 2 : 4;
            const int pitched = family == AMY_FAMILY_AMYBOARD ? 2 : 3;
            r->gate_eg = read_eg(head, 1);
            r->cutoff = finite_or(head->filter_logfreq_coefs[COEF_CONST], logfreq_of_freq(1000.0f));
            r->key_follow = finite_or(head->filter_logfreq_coefs[COEF_NOTE], 0.0f);
            r->filter_eg = finite_or(head->filter_logfreq_coefs[COEF_EG0], 0.0f);
            r->filter_lfo = finite_or(head->filter_logfreq_coefs[COEF_MOD0], 0.0f);
            r->resonance = finite_or(head->resonance, 0.7f);
            r->gain = finite_or(head->amp_coefs[COEF_CONST], 1.0f);
            r->amp_eg = finite_or(head->amp_coefs[COEF_EG0], 1.0f);
            r->amp_gate = finite_or(head->amp_coefs[COEF_EG1], 0.0f);
            r->width = finite_or(synth[r->base + 2]->duty_coefs[COEF_CONST], 0.5f);
            r->pwm = finite_or(synth[r->base + 2]->duty_coefs[COEF_MOD0], 0.0f);
            for (int osc = 0; osc < oscs; ++osc) {
                const struct synthinfo *dco = synth[r->base + 2 + osc];
                r->dco_gain[osc] = finite_or(dco->amp_coefs[COEF_CONST], 1.0f);
                if (osc < pitched) {
                    r->pitch[osc] = finite_or(dco->logfreq_coefs[COEF_CONST], 0.0f);
                    r->pitch_lfo[osc] = finite_or(dco->logfreq_coefs[COEF_MOD0], 0.0f);
                }
            }
        } else {
            r->algorithm = head->algorithm;
            r->feedback = finite_or(head->feedback, 0.16f);
            r->head_pitch = finite_or(head->logfreq_coefs[COEF_CONST], 0.0f);
            r->head_pitch_eg = finite_or(head->logfreq_coefs[COEF_EG0], 0.0f);
            r->head_pitch_lfo = finite_or(head->logfreq_coefs[COEF_MOD0], 0.0f);
            for (int op = 0; op < 6; ++op) {
                const struct synthinfo *osc = synth[head->algo_source[5 - op]];
                r->op[op] = (OperatorRom){finite_or(osc->amp_coefs[COEF_CONST], 0.0f), osc->logratio,
                    finite_or(osc->logfreq_coefs[COEF_CONST], 0.0f), finite_or(osc->amp_coefs[COEF_MOD0], 0.0f),
                    osc->dx7_scale, read_eg(osc, 0)};
            }
        }
    }
    memcpy(rom_eq[track], amy_global.bus[track]->eq.eq, sizeof rom_eq[track]);
    read_rom_display(track);
    dirty[track] = 0;
    for (int p = 0; p < AMY_PARAMS; ++p) {
        const bool rom_backed = (p == AMY_PARAM_FM_FEEDBACK && family == AMY_FAMILY_DX7) ||
            ((p == AMY_PARAM_SUSTAIN || p == AMY_PARAM_WAVE) &&
             (family == AMY_FAMILY_JUNO || family == AMY_FAMILY_AMYBOARD));
        smooth[track][p] = rom_backed ? rom_display[track][p] : amy_parameter_default(id, p);
        target[track][p] = -1;
        edits[track][p] = AMY_UNSET_EDIT;
    }
    return true;
}

void amy_driver_unallocate(int track)
{
    if (!allocated[track]) return;
    char message[24];
    snprintf(message, sizeof message, "i%dv0Z", track);
    amy_add_message(message);
    amy_settle_deltas();
    patch[track] = voice_count[track] = 0;
    allocated[track] = false;
    bus_peak[track] = 0.0f;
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
    if (!allocated[track] || !amy_parameter_available(patch[track], parameter)) return;
    if (parameter == AMY_PARAM_WAVE) {
        if (target[track][parameter] == value) return;
        target[track][parameter] = value;
        smooth[track][parameter] = value < 0 ? rom_display[track][AMY_PARAM_WAVE] : value;
        dirty[track] |= DIRTY_JUNO;
        return;
    }
    if (!amy_parameter_wide(parameter)) {
        target[track][parameter] = value;
        return;
    }
    if (value == edits[track][parameter]) return;
    edits[track][parameter] = value;
    unsigned group = DIRTY_JUNO;
    if (parameter == AMY_DX_ALGORITHM) group = DIRTY_DX_ALGORITHM;
    else if (parameter >= AMY_DX_OP1 && parameter < AMY_DX_PITCH_EG)
        group = 1u << ((parameter - AMY_DX_OP1) / AMY_OP_PARAMS);
    else if (parameter >= AMY_DX_PITCH_EG && parameter < AMY_DX_SHAPE) group = DIRTY_DX_PITCH;
    else if (parameter >= AMY_DX_SHAPE) group = DIRTY_LFO;
    dirty[track] |= group;
}

static float edited(int raw, float factory, float units)
{
    return raw == AMY_UNSET_EDIT ? factory : raw / units;
}

static void juno_cutoff(struct synthinfo *head, const VoiceDefaults *r, int follow, float cutoff)
{
    const float tracking = edited(follow, r->key_follow, 100);
    const float reference = logfreq_for_midi_note(60);
    head->filter_logfreq_coefs[COEF_NOTE] = tracking;
    head->filter_logfreq_coefs[COEF_CONST] = r->cutoff + (cutoff - 48) / 12 + (r->key_follow - tracking) * reference;
}

static void apply_lfo(struct synthinfo *lfo, const VoiceDefaults *r, int shape, int rate, int delay)
{
    const uint16_t wave = shape == AMY_UNSET_EDIT ? r->lfo_wave : lfo_waves[shape];
    lfo->logfreq_coefs[COEF_CONST] = rate == AMY_UNSET_EDIT ? r->lfo_rate : logfreq_of_freq(rate * .01f);
    if (lfo->wave != wave) {
        lfo->wave = wave;
        osc_note_on(lfo->osc, freq_of_logfreq(lfo->logfreq_coefs[COEF_CONST]));
    }
    EnvelopeRom eg = r->lfo_env;
    lfo->amp_coefs[COEF_EG0] = delay == AMY_UNSET_EDIT ? r->lfo_eg : 1;
    if (delay != AMY_UNSET_EDIT) {
        eg = (EnvelopeRom){{samples(delay), 0, 0, UINT32_MAX, UINT32_MAX}, {0, 1, 0}, ENVELOPE_LINEAR};
    }
    set_eg(lfo, 0, &eg);
}

static void apply_juno(int track, const VoiceDefaults *r)
{
    struct synthinfo *head = synth[r->base];
    const int *e = edits[track];
    const bool wave_edited = target[track][AMY_PARAM_WAVE] >= 0;
    const int wave = wave_edited ? (int)smooth[track][AMY_PARAM_WAVE] : -1;
    const int range = e[AMY_JUNO_RANGE];
    const bool amyboard = amy_patch_family(patch[track]) == AMY_FAMILY_AMYBOARD;
    const int oscs = amyboard ? 2 : 4;
    const int pitched = amyboard ? 2 : 3;
    for (int i = 0; i < oscs; ++i) {
        struct synthinfo *dco = synth[r->base + 2 + i];
        const int gain_setting = e[AMY_JUNO_PULSE + i];
        float gain = edited(gain_setting, r->dco_gain[i], 100);
        if (i < 2 && wave_edited) {
            const bool enabled = wave == 0 || wave == i + 1;
            gain = enabled ? edited(gain_setting, r->dco_gain[i] > 0.0f ? r->dco_gain[i] : 1.0f, 100) : 0;
        }
        dco->amp_coefs[COEF_CONST] = gain == 0 && (gain_setting != AMY_UNSET_EDIT || (i < 2 && wave_edited)) ? -1 : gain;
        if (i < pitched) {
            dco->logfreq_coefs[COEF_CONST] = range == AMY_UNSET_EDIT ? r->pitch[i] : range - 1 - (i == 2);
            dco->logfreq_coefs[COEF_MOD0] = edited(e[AMY_JUNO_PITCH_LFO], r->pitch_lfo[i], 120);
        }
    }
    struct synthinfo *pulse = synth[r->base + 2];
    pulse->duty_coefs[COEF_CONST] = edited(e[AMY_JUNO_WIDTH], r->width, 100);
    pulse->duty_coefs[COEF_MOD0] = edited(e[AMY_JUNO_PWM], r->pwm, 100);
    juno_cutoff(head, r, e[AMY_JUNO_KEY_FOLLOW], smooth[track][AMY_PARAM_CUTOFF]);
    head->filter_logfreq_coefs[COEF_EG0] = edited(e[AMY_JUNO_FILTER_ENV], r->filter_eg, 10);
    head->filter_logfreq_coefs[COEF_MOD0] = edited(e[AMY_JUNO_FILTER_LFO], r->filter_lfo, 10);
    head->breakpoint_times[0][0] = e[AMY_PARAM_ATTACK] == AMY_UNSET_EDIT ? r->head_eg.time[0] : samples(e[AMY_PARAM_ATTACK]);
    head->breakpoint_times[0][1] = e[AMY_PARAM_DECAY] == AMY_UNSET_EDIT ? r->head_eg.time[1] : samples(e[AMY_PARAM_DECAY]);
    head->breakpoint_times[0][2] = e[AMY_PARAM_RELEASE] == AMY_UNSET_EDIT ? r->head_eg.time[2] : samples(e[AMY_PARAM_RELEASE]);
    const float gain = edited(e[AMY_JUNO_GAIN], r->gain, 100);
    head->amp_coefs[COEF_CONST] = e[AMY_JUNO_GAIN] == 0 ? -1 : gain;
    const bool gate = e[AMY_JUNO_AMP_MODE] == 1;
    head->amp_coefs[COEF_EG0] = gate ? 0 : r->amp_eg;
    head->amp_coefs[COEF_EG1] = gate ? 1 : r->amp_gate;
    const EnvelopeRom key_gate = {{0, 0, 0, UINT32_MAX, UINT32_MAX}, {1, 1, 0}, ENVELOPE_LINEAR};
    set_eg(head, 1, gate ? &key_gate : &r->gate_eg);
    apply_lfo(synth[r->base + 1], r, AMY_UNSET_EDIT, e[AMY_JUNO_RATE], e[AMY_JUNO_DELAY]);
}

static void apply_operator(int track, struct synthinfo *osc, const OperatorRom *r, int op)
{
    const int *e = edits[track] + AMY_DX_OP1 + op * AMY_OP_PARAMS;
    const bool was_ratio = AMY_IS_SET(r->ratio);
    const bool ratio = e[AMY_OP_MODE] == AMY_UNSET_EDIT ? was_ratio : e[AMY_OP_MODE] == 0;
    if (ratio) {
        osc->logratio = e[AMY_OP_RATIO] == AMY_UNSET_EDIT ? (was_ratio ? r->ratio : 0) : log2f(e[AMY_OP_RATIO] * .001f);
        osc->logfreq_coefs[COEF_CONST] = r->frequency;
    } else {
        AMY_UNSET(osc->logratio);
        osc->logfreq_coefs[COEF_CONST] = e[AMY_OP_FIXED] == AMY_UNSET_EDIT ?
            (was_ratio ? logfreq_of_freq(440) : r->frequency) : logfreq_of_freq(e[AMY_OP_FIXED] * .1f);
    }
    const int level = e[AMY_OP_LEVEL];
    osc->amp_coefs[COEF_CONST] = level == AMY_UNSET_EDIT ? r->level : level ? gain_from_level(level, 2) : -1;
    osc->amp_coefs[COEF_MOD0] = level == 0 ? 0 : edited(e[AMY_OP_AMP_LFO], r->lfo, 100);
    int fields[DX7_SCALE_NUM_FIELDS];
    dx7_scale_unpack(r->scaling, fields);
    for (int i = 0; i < 5; ++i) if (e[AMY_OP_BREAKPOINT + i] != AMY_UNSET_EDIT) fields[i] = e[AMY_OP_BREAKPOINT + i];
    if (e[AMY_OP_RATE] != AMY_UNSET_EDIT) fields[5] = e[AMY_OP_RATE];
    if (e[AMY_OP_VEL] != AMY_UNSET_EDIT) fields[6] = e[AMY_OP_VEL];
    osc->dx7_scale = dx7_scale_pack(fields);

    EnvelopeRom eg = r->eg;
    const float trim = smooth[track][AMY_PARAM_FM_ENVELOPE] / 100.0f;
    if (e[AMY_OP_L0] != AMY_UNSET_EDIT) eg.value[0] = gain_from_level(e[AMY_OP_L0], 1);
    for (int seg = 0; seg < 4; ++seg) {
        const int t = e[AMY_OP_T1 + 2 * seg], l = e[AMY_OP_L1 + 2 * seg];
        if (t != AMY_UNSET_EDIT) eg.time[seg + 1] = samples(t);
        if (trim != 1 && AMY_IS_SET(eg.time[seg + 1])) eg.time[seg + 1] = eg.time[seg + 1] * trim;
        if (l != AMY_UNSET_EDIT) eg.value[seg + 1] = gain_from_level(l, 1);
    }
    // Slot zero is the ROM's initial level preceding the four timed segments.
    if (AMY_IS_SET(eg.time[0]) && trim != 1) eg.time[0] = eg.time[0] * trim;
    set_eg(osc, 0, &eg);
}

static void apply_pitch_eg(int track, struct synthinfo *head, const VoiceDefaults *r)
{
    const int *e = edits[track] + AMY_DX_PITCH_EG;
    EnvelopeRom eg = r->head_eg;
    bool explicit_level = e[8] != AMY_UNSET_EDIT;
    for (int seg = 0; seg < 4; ++seg) {
        if (e[2 * seg] != AMY_UNSET_EDIT) eg.time[seg + 1] = samples(e[2 * seg]);
        explicit_level |= e[2 * seg + 1] != AMY_UNSET_EDIT;
    }
    head->logfreq_coefs[COEF_CONST] = r->head_pitch;
    head->logfreq_coefs[COEF_EG0] = r->head_pitch_eg;
    if (explicit_level) {
        // Keep AMY's release state positive while representing signed pitch offsets.
        const float bias = 5;
        head->logfreq_coefs[COEF_CONST] += r->head_pitch_eg - bias;
        head->logfreq_coefs[COEF_EG0] = 1;
        eg.type = ENVELOPE_LINEAR;
        eg.value[0] = bias + edited(e[8], (eg.value[0] - 1) * r->head_pitch_eg, 120);
        for (int seg = 0; seg < 4; ++seg)
            eg.value[seg + 1] = bias + edited(e[2 * seg + 1], (eg.value[seg + 1] - 1) * r->head_pitch_eg, 120);
    }
    set_eg(head, 0, &eg);
}

static void apply_edits(int track)
{
    const unsigned groups = dirty[track];
    dirty[track] = 0;
    if (!groups) return;
    const int *e = edits[track];
    if (groups & DIRTY_JUNO) {
        const SAMPLE *eq = e[AMY_JUNO_HPF] == AMY_UNSET_EDIT ? rom_eq[track] : hpf_gain[e[AMY_JUNO_HPF]];
        SAMPLE *current = amy_global.bus[track]->eq.eq;
        if (memcmp(current, eq, sizeof rom_eq[track])) {
            memcpy(current, eq, sizeof rom_eq[track]);
            parametric_eq_update(track);
        }
    }
    for (int i = 0; i < voice_count[track]; ++i) {
        const VoiceDefaults *r = &rom[track][i];
        if (groups & DIRTY_JUNO) {
            apply_juno(track, r);
            continue;
        }
        struct synthinfo *head = synth[r->base];
        if (groups & DIRTY_DX_ALGORITHM)
            head->algorithm = e[AMY_DX_ALGORITHM] == AMY_UNSET_EDIT ? r->algorithm : e[AMY_DX_ALGORITHM];
        if (groups & DIRTY_DX_PITCH) apply_pitch_eg(track, head, r);
        if (groups & DIRTY_LFO) {
            apply_lfo(synth[r->base + 1], r, e[AMY_DX_SHAPE], e[AMY_DX_RATE], e[AMY_DX_DELAY]);
            head->logfreq_coefs[COEF_MOD0] = edited(e[AMY_DX_PITCH_LFO], r->head_pitch_lfo, 120);
        }
        for (unsigned op = 0; op < 6; ++op)
            if (groups & (1u << op)) apply_operator(track, synth[head->algo_source[5 - op]], &r->op[op], op);
    }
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
    if (parameter == AMY_PARAM_FM_ENVELOPE) {
        dirty[track] |= DIRTY_DX_OPS;
        return;
    }
    for (int i = 0; i < voice_count[track]; ++i) {
        const VoiceDefaults *r = &rom[track][i];
        struct synthinfo *head = synth[r->base];
        switch (parameter) {
            case AMY_PARAM_CUTOFF:
                juno_cutoff(head, r, edits[track][AMY_JUNO_KEY_FOLLOW], value);
                break;
            case AMY_PARAM_RESONANCE:
                head->resonance = r->resonance * (value / 50);
                break;
            case AMY_PARAM_SUSTAIN:
                head->breakpoint_values[0][1] = value / 100.0f;
                break;
            case AMY_PARAM_FM_FEEDBACK:
                head->feedback = value / 100;
                break;
        }
    }
}

static uint16_t collect_active_voices(amy_osc_range_t *out, uint16_t *weights)
{
    uint16_t count = 0;
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (!allocated[t]) continue;
        const uint16_t cost = (uint16_t)amy_patch_oscs(patch[t]);
        for (int v = 0; v < voice_count[t]; ++v) {
            const uint16_t base = rom[t][v].base;
            const uint16_t end = base + cost;
            bool active = false;
            for (uint16_t osc = base; osc < end; ++osc) {
                if (synth[osc] != NULL && synth[osc]->status == SYNTH_AUDIBLE) {
                    active = true;
                    break;
                }
            }
            if (active && count < LAB_MAX_VOICES) {
                out[count].start = base;
                out[count].end = end;
                weights[count] = cost;
                ++count;
            }
        }
    }
    return count;
}

const int16_t *amy_driver_render(void)
{
    for (int t = 0; t < LAB_TRACKS; ++t) {
        if (!allocated[t]) continue;
        const AmyFamily family = amy_patch_family(patch[t]);
        for (int p = 0; p < AMY_LEGACY_PARAMS; ++p) {
            if (amy_parameter_wide(p) || p == AMY_PARAM_WAVE || !amy_parameter_available(patch[t], p)) continue;
            const bool fm = p == AMY_PARAM_FM_FEEDBACK;
            const bool rom_backed = (fm && family == AMY_FAMILY_DX7) ||
                (p == AMY_PARAM_SUSTAIN && (family == AMY_FAMILY_JUNO || family == AMY_FAMILY_AMYBOARD));
            const float factory = rom_backed ? rom_display[t][p] : amy_parameter_default(patch[t], p);
            const float goal = target[t][p] < 0 ? factory : target[t][p];
            float *current = &smooth[t][p];
            if (*current == goal) continue;
            const bool ramp = p == AMY_PARAM_LEVEL || p == AMY_PARAM_CUTOFF ||
                              p == AMY_PARAM_RESONANCE || fm;
            const float diff = goal - *current;
            *current = !ramp || *current < 0 || (diff > -.05f && diff < .05f) ? goal : *current + diff * .42f;
            apply_parameter(t, p, *current);
        }
        apply_edits(t);
    }

    amy_grab_render_lock();
    amy_execute_deltas();

    amy_osc_range_t active[LAB_MAX_VOICES];
    uint16_t weights[LAB_MAX_VOICES];
    const uint16_t active_count = collect_active_voices(active, weights);

#if defined(__linux__) && AMY_CORES > 1
    if (workers.started && workers.total_cores > 1 && active_count >= 2) {
        uint32_t total_weight = 0;
        for (uint16_t i = 0; i < active_count; ++i) total_weight += weights[i];
        int target_cores = total_weight < 24 ? 1 : (total_weight < 48 ? 2 : workers.total_cores);
        if (target_cores > workers.total_cores) target_cores = workers.total_cores;
        if (target_cores > active_count) target_cores = active_count;
        if (target_cores >= 2) {
            const uint8_t use_cores = (uint8_t)target_cores;
            uint32_t core_load[AMY_MAX_CORES] = {0};
            for (uint8_t c = 0; c < use_cores; ++c) workers.range_count[c] = 0;
            for (uint16_t i = 0; i < active_count; ++i) {
                uint8_t best = 0;
                for (uint8_t c = 1; c < use_cores; ++c)
                    if (core_load[c] < core_load[best]) best = c;
                workers.ranges[best][workers.range_count[best]++] = active[i];
                core_load[best] += weights[i];
            }
            workers.active_cores = use_cores;
            atomic_store_explicit(&workers.remaining, (uint32_t)(use_cores - 1), memory_order_relaxed);
            atomic_store_explicit(&workers.producer_waiting, 0, memory_order_relaxed);
            atomic_fetch_add_explicit(&workers.epoch, 1, memory_order_release);
            futex_wake_all(&workers.epoch);

            amy_render_ranges(workers.ranges[0], workers.range_count[0], 0);

            unsigned spins = 0;
            while (atomic_load_explicit(&workers.remaining, memory_order_acquire) != 0) {
                if (spins < 64) {
                    ++spins;
                    cpu_relax();
                    continue;
                }
                atomic_store_explicit(&workers.producer_waiting, 1, memory_order_seq_cst);
                uint32_t rem = atomic_load_explicit(&workers.remaining, memory_order_seq_cst);
                if (rem == 0) {
                    atomic_store_explicit(&workers.producer_waiting, 0, memory_order_relaxed);
                    break;
                }
                futex_wait(&workers.remaining, rem);
                atomic_store_explicit(&workers.producer_waiting, 0, memory_order_relaxed);
            }

            int16_t *block = amy_fill_buffer_cores(use_cores);
            amy_release_render_lock();
            return block;
        }
    }
#endif

    amy_render_ranges(active, active_count, 0);
    int16_t *block = amy_fill_buffer_cores(1);
    amy_release_render_lock();
    return block;
}
