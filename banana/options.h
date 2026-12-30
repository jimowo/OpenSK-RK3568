#pragma once
#include <stdlib.h>

/* The launcher uses the same 0/1 convention. */
static inline int option_on(const char *name) {
    const char *v = getenv(name);
    return v && v[0] == '1' && v[1] == 0;
}

static inline int optimization_stage(void) {
    const char *v = getenv("OSK_STAGE");
    return v && v[0] >= '0' && v[0] <= '5' && !v[1] ? v[0] - '0' : 5;
}
