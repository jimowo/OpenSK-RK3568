#pragma once
#include "extent.h"
#include <float.h>
#include <osk/skin.h>
#include <stdlib.h>
typedef struct {
    Extent8 *bone;
    u32 n;
} Posed8;
static inline void release_pose8(Posed8 *p, u32 count) {
    if (p)
        for (u32 j = 0; j < count; j++)
            free(p[j].bone);
    free(p);
}
static inline int include_pose8(Posed8 *p, const OskMeshHeader *m, const OskSubmesh *s, u32 first, u32 count,
                                u32 bytes) {
    if ((u64)m->index_offset + ((u64)first + count) * 2 > bytes || m->vertex_stride != 32 || (m->index_offset & 1))
        return 0;
    const u16 *indices = (const void *)((const u8 *)m + m->index_offset + 2ull * first);
    for (u32 i = 0; i < count; i++) {
        u64 j = (u64)s->vertex_first + indices[i];
        if (j >= m->vertex_count || (u64)m->vertex_offset + (j + 1) * 32 > bytes)
            return 0;
        const u8 *v = (const u8 *)m + m->vertex_offset + 32 * j;
        s16 q[3];
        memcpy(q, v, sizeof q);
        unsigned total = 0;
        for (int k = 0; k < 4; k++)
            if (v[28 + k]) {
                total += v[28 + k];
                if (v[24 + k] >= p->n)
                    return 0;
                Extent8 *b = p->bone + v[24 + k];
                for (int a = 0; a < 3; a++) {
                    float x = q[a] * m->pos_scale[a] + m->pos_bias[a];
                    if (!isfinite(x))
                        return 0;
                    b->lo[a] = fminf(b->lo[a], x);
                    b->hi[a] = fmaxf(b->hi[a], x);
                }
            }
        if (total != 255)
            return 0;
    }
    return 1;
}
/* Each influenced position is inside its bone's transformed box.
 * Nonnegative normalized skin weights keep their sum inside the union's AABB. */
static inline int posed8(const Posed8 *p, const float *palette, Extent8 *out) {
    if (!p->bone || !palette)
        return 0;
    for (int j = 0; j < 3; j++) {
        out->lo[j] = FLT_MAX;
        out->hi[j] = -FLT_MAX;
    }
    for (u32 i = 0; i < p->n; i++) {
        const Extent8 *b = p->bone + i;
        if (b->lo[0] > b->hi[0])
            continue;
        for (int j = 0; j < 3; j++) {
            const float *r = palette + 12 * i + 4 * j;
            float lo = r[3] - 3, hi = r[3] + 3;
            for (int a = 0; a < 3; a++) {
                float x = r[a] * b->lo[a], y = r[a] * b->hi[a];
                lo += fminf(x, y);
                hi += fmaxf(x, y);
            }
            if (!isfinite(lo) || !isfinite(hi))
                return 0;
            out->lo[j] = fminf(out->lo[j], lo);
            out->hi[j] = fmaxf(out->hi[j], hi);
        }
    }
    return out->lo[0] <= out->hi[0];
}
