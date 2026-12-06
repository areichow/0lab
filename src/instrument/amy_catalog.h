// SPDX-License-Identifier: MIT
#pragma once
#include "catalog.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
    AMY_PARAM_LEVEL, AMY_PARAM_CUTOFF, AMY_PARAM_RESONANCE, AMY_PARAM_ATTACK,
    AMY_PARAM_DECAY, AMY_PARAM_SUSTAIN, AMY_PARAM_RELEASE, AMY_PARAM_WAVE,
    AMY_PARAM_FM_FEEDBACK, AMY_PARAM_FM_ENVELOPE, AMY_PARAM_PAN, AMY_PARAMS
} AmyParameter;
const InstrumentDescriptor *amy_descriptor(void);
int amy_parameter_default(int patch, int parameter);
bool amy_parameter_available(int patch, int parameter);
const char *amy_parameter_group(int parameter);
int amy_patch_oscs(int id);
#ifdef __cplusplus
}
#endif
