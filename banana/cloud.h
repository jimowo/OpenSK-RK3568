#pragma once
#include <math.h>
/* Project the box onto the four side planes. Do not test far/near
 * (different clip conventions). The model already has camera-relative translation. */
static inline int cloud_outside(const float planes[6][4], const float w[12], const float lo[3], const float hi[3]) {
    float c[3], d[3];
    for (int j = 0; j < 3; j++) {
        if (!(hi[j] >= lo[j]))
            return 0;
        c[j] = (lo[j] + hi[j]) * .5f;
        d[j] = (hi[j] - lo[j]) * .5f;
    }
    for (int i = 0; i < 4; i++) {
        const float *p = planes[i];
        float s = p[3] + p[0] * w[3] + p[1] * w[7] + p[2] * w[11];
        for (int j = 0; j < 3; j++) {
            float k = p[0] * w[j] + p[1] * w[4 + j] + p[2] * w[8 + j];
            s += k * c[j] + fabsf(k) * d[j];
        }
        if (s < -8.f)
            return 1;
    }
    return 0;
}
