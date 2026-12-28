// SPDX-License-Identifier: MIT
#pragma once
#include "catalog.h"
#include <limits.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
    AMY_PARAM_LEVEL, AMY_PARAM_CUTOFF, AMY_PARAM_RESONANCE, AMY_PARAM_ATTACK,
    AMY_PARAM_DECAY, AMY_PARAM_SUSTAIN, AMY_PARAM_RELEASE, AMY_PARAM_WAVE,
    AMY_PARAM_FM_FEEDBACK, AMY_PARAM_FM_ENVELOPE, AMY_PARAM_PAN,
    AMY_LEGACY_PARAMS,
    AMY_JUNO_RANGE = AMY_LEGACY_PARAMS, AMY_JUNO_PULSE, AMY_JUNO_SAW, AMY_JUNO_SUB, AMY_JUNO_NOISE,
    AMY_JUNO_WIDTH, AMY_JUNO_PWM, AMY_JUNO_KEY_FOLLOW, AMY_JUNO_FILTER_ENV, AMY_JUNO_FILTER_LFO,
    AMY_JUNO_HPF, AMY_JUNO_RATE, AMY_JUNO_DELAY, AMY_JUNO_PITCH_LFO, AMY_JUNO_AMP_MODE, AMY_JUNO_GAIN,
    AMY_DX_ALGORITHM, AMY_DX_OP1,
    AMY_DX_PITCH_EG = AMY_DX_OP1 + 6 * 21,
    AMY_DX_SHAPE = AMY_DX_PITCH_EG + 9, AMY_DX_RATE, AMY_DX_DELAY, AMY_DX_PITCH_LFO,
    AMY_PARAMS
} AmyParameter;
enum AmyOperatorField {
    AMY_OP_MODE, AMY_OP_RATIO, AMY_OP_FIXED, AMY_OP_LEVEL, AMY_OP_AMP_LFO, AMY_OP_VEL, AMY_OP_RATE,
    AMY_OP_T1, AMY_OP_L1, AMY_OP_T2, AMY_OP_L2, AMY_OP_T3, AMY_OP_L3, AMY_OP_T4, AMY_OP_L4,
    AMY_OP_L0, AMY_OP_BREAKPOINT, AMY_OP_LEFT_DEPTH, AMY_OP_RIGHT_DEPTH, AMY_OP_LEFT_CURVE,
    AMY_OP_RIGHT_CURVE, AMY_OP_PARAMS
};
enum { AMY_EDIT_PARAMS = AMY_PARAMS - AMY_LEGACY_PARAMS, AMY_UNSET_EDIT = INT_MIN, AMY_PATCH_COUNT = 258 };
static inline bool amy_parameter_wide(int parameter) {
    return parameter >= AMY_LEGACY_PARAMS ||
           parameter == AMY_PARAM_ATTACK ||
           parameter == AMY_PARAM_DECAY ||
           parameter == AMY_PARAM_RELEASE;
}
typedef enum {
    AMY_FAMILY_JUNO = 0,
    AMY_FAMILY_DX7 = 1,
    AMY_FAMILY_PIANO = 2,
    AMY_FAMILY_AMYBOARD = 3
} AmyFamily;
typedef struct {
    const char *name;
    unsigned pages;
    const char *page_name[3];
    int cards[3][8]; /* Parameter addresses + 1, zero denotes an empty cell. */
} AmyPanel;
AmyFamily amy_patch_family(int patch);
const AmyPanel *amy_panels(int patch, unsigned *count);
int amy_parameter_precision(int parameter);
void amy_algorithm_operators(int algorithm, unsigned *carriers, unsigned *feedback);
const InstrumentDescriptor *amy_descriptor(void);
int amy_parameter_default(int patch, int parameter);
bool amy_parameter_available(int patch, int parameter);
const char *amy_parameter_group(int parameter);
int amy_patch_oscs(int id);
#ifdef __cplusplus
}
#endif
