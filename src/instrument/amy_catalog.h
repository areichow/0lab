// SPDX-License-Identifier: MIT
#pragma once
#include "catalog.h"
#ifdef __cplusplus
extern "C" {
#endif
const InstrumentDescriptor *amy_descriptor(void);
int amy_patch_oscs(int id);
#ifdef __cplusplus
}
#endif
