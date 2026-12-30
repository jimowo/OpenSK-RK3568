#pragma once
#include <math.h>
#include <osk/types.h>
typedef struct Params {
    float model[12], scale[4], bias[4], uv[4], extra[4];
    u32 flags[4];
} Params;
_Static_assert(sizeof(Params) == 128, "push constant layout");

static inline int draw_block(Params *p, const float *sun) {
    /* Fold the decoder into the affine transform. Rotate sun into the
     * object's basis only if the transform preserves angles. */
    float *m = p->model;
    float len = m[0] * m[0] + m[1] * m[1] + m[2] * m[2];
    if (!(len > 1e-8f))
        return 0;
    for (int i = 0; i < 3; i++)
        for (int j = i; j < 3; j++) {
            float *a = m + 4 * i, *b = m + 4 * j;
            if (fabsf(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] - (i == j ? len : 0)) > len * .0001f)
                return 0;
        }
    float inv = 1.f / sqrtf(len);
    for (int j = 0; j < 3; j++)
        p->extra[j] = (sun[0] * m[j] + sun[1] * m[j + 4] + sun[2] * m[j + 8]) * inv;
    for (int i = 0; i < 3; i++) {
        float *r = m + i * 4;
        for (int j = 0; j < 3; j++) {
            r[3] += r[j] * p->bias[j];
            r[j] *= p->scale[j];
        }
    }
    return 1;
}

static inline int lamp_mask(const float c[3], float r, const float lamps[][9], u32 count) {
    int mask = 0;
    for (u32 i = 0; i < 4 && i < count; i++) {
        const float *l = lamps[i];
        float dx = c[0] - l[0], dy = c[1] - l[1], dz = c[2] - l[2], range = r + fmaxf(1, fabsf(l[3]));
        if (dx * dx + dy * dy + dz * dz <= range * range)
            mask |= 1 << i;
    }

    return mask;
}
static inline u64 cutout_bands(u64 key, unsigned bits) {
    const unsigned shift = 24 - bits;
    return (key & (15ull << 60)) | (((key >> shift) & ((1ull << bits) - 1)) << (60 - bits)) |
           (((key >> 24) & 0xfffffffffull) << shift) | (key & ((1ull << shift) - 1));
}
static inline u64 cutout_key(u64 key) {
    return (key & (15ull << 60)) | (((key >> 18) & 63ull) << 54) | (((key >> 24) & 0xfffffffffull) << 18) |
           (key & 0x3ffffull);
}
