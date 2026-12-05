#ifndef LIVE_ADAPTER_H
#define LIVE_ADAPTER_H
#include "input.h"
#include <stdint.h>
void adapter_start_engine(void);
void adapter_start(void);
void adapter_event(Event);
const int16_t *adapter_block(void);
void adapter_stop(void);
#endif
