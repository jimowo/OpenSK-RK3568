#pragma once
#include <osk/mesh.h>
#include <math.h>
#include <string.h>
typedef struct {
    float lo[3], hi[3];
} Extent8;
/* The caller validates the submesh vertex range first. Include every vertex
 * so the same bounds enclose the original list and all static LOD rows. */
static inline int extent8(Extent8 *b, const u8 *data, u32 stride, u32 n, const float *scale, const float *bias) {
    if (!n || stride < 6)
        return 0;
    s16 lo[3], hi[3];
    memcpy(lo, data, 6);
    memcpy(hi, data, 6);
    for (u32 i = 1; i < n; i++) {
        s16 p[3];
        memcpy(p, data + (size_t)i * stride, 6);
        for (int j = 0; j < 3; j++) {
            if (p[j] < lo[j])
                lo[j] = p[j];
            if (p[j] > hi[j])
                hi[j] = p[j];
        }
    }
    for (int j = 0; j < 3; j++) {
        float a = lo[j] * scale[j] + bias[j], z = hi[j] * scale[j] + bias[j];
        if (!isfinite(a) || !isfinite(z))
            return 0;
        b->lo[j] = fminf(a, z) - 4.f;
        b->hi[j] = fmaxf(a, z) + 4.f;
    }
    return 1;
}
