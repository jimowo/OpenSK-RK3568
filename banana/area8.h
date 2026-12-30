#pragma once
/* Diagnostic only. Sample projected triangle coverage on a 1/8 resolution
 * grid before depth or alpha tests. Ignore near-plane crossings and count them. */
static float vp8[16];
static u32 coverage8[80 * 60], touch8, over8, cross8;
static inline float side8(const float *a, const float *b, float x, float y) {
    return (x - a[0]) * (b[1] - a[1]) - (y - a[1]) * (b[0] - a[0]);
}
static void area8(const OskMeshHeader *m, const u8 *vertices, const u16 *indices, u32 count, const float *model) {
    for (u32 i = 0; i + 2 < count; i += 3) {
        float t[3][2], lo[2] = {80, 60}, hi[2] = {0, 0};
        int good = 1;
        for (int j = 0; j < 3; j++) {
            s16 xyz[3];
            memcpy(xyz, vertices + (size_t)indices[i + j] * m->vertex_stride, sizeof xyz);
            float a[3], p[3], q[4];
            for (int k = 0; k < 3; k++)
                a[k] = xyz[k] * m->pos_scale[k] + m->pos_bias[k];
            for (int k = 0; k < 3; k++) {
                const float *r = model + 4 * k;
                p[k] = r[0] * a[0] + r[1] * a[1] + r[2] * a[2] + r[3];
            }
            for (int k = 0; k < 4; k++) {
                const float *r = vp8 + 4 * k;
                q[k] = r[0] * p[0] + r[1] * p[1] + r[2] * p[2] + r[3];
            }
            if (!(q[3] > 0.1f)) {
                good = 0;
                break;
            }
            for (int k = 0; k < 2; k++) {
                float f = (1.f + q[k] / q[3]) * (k ? 30.f : 40.f);
                t[j][k] = f;
                lo[k] = fminf(lo[k], f);
                hi[k] = fmaxf(hi[k], f);
            }
        }
        if (!good) {
            cross8++;
            continue;
        }
        if (fabsf(side8(t[0], t[1], t[2][0], t[2][1])) < 1e-6f)
            continue;
        for (int y = (int)fmaxf(0, lo[1]); y < 60 && y < hi[1]; y++)
            for (int x = (int)fmaxf(0, lo[0]); x < 80 && x < hi[0]; x++) {
                float a = side8(t[0], t[1], x + .5f, y + .5f), b = side8(t[1], t[2], x + .5f, y + .5f),
                      c = side8(t[2], t[0], x + .5f, y + .5f);
                if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0)) {
                    touch8++;
                    over8 += coverage8[y * 80 + x]++ != 0;
                }
            }
    }
}
