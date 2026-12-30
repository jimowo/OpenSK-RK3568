#pragma once
#include <stdlib.h>

/* The launcher uses the same 0/1 convention. */
static inline int option_on(const char *name) {
    const char *v = getenv(name);
    return v && v[0] == '1' && v[1] == 0;
}

static inline int optimization_stage(void) {
    const char *v = getenv("OSK_STAGE");
    return v && v[0] >= '0' && v[0] <= '7' && !v[1] ? v[0] - '0' : 7;
}

static inline int cloud_depth_enabled(void) {
    return optimization_stage() >= 7 && !option_on("OSK_NO_DEPTH7") && !option_on("OSK_FEEDBACK") &&
           !option_on("OSK_HEADLESS");
}
