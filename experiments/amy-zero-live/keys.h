#ifndef AMY_ZERO_KEYS_H
#define AMY_ZERO_KEYS_H
#include "input.h"
#include <stdbool.h>
typedef struct { Input input; bool quit, timing; bool syncing; } ZeroKeys;
void zero_keys_init(ZeroKeys *, Emit, void *);
void zero_keys_event(ZeroKeys *, unsigned type, unsigned code, int value);
#endif
