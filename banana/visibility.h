#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
enum { VIS_SIZE = 4096 };
typedef struct {
    uintptr_t placement;
    uint64_t image[2];
    uint32_t mesh, part, offset, count;
    float model[12], uv[4];
    unsigned char tint[4];
} CloudKey;
typedef struct {
    CloudKey key;
    uint32_t epoch, last, asked, zeros;
    float at[3], dir[3];
} CloudHistory;
static inline int changed_view(const CloudHistory *h, const float *cam, const float *dir) {
    float pos = 0, rot = 0;
    for (int i = 0; i < 3; i++) {
        float x = h->at[i] - cam[i], y = h->dir[i] - dir[i];
        pos += x * x;
        rot += y * y;
    }
    return !(pos < 64.f * 64.f && rot < .0001f);
}
static inline int cloud_skip(const CloudHistory *h, uint32_t frame, int rest) {
    return h->zeros >= 2 && frame - h->asked < (rest && h->zeros >= 6 ? 16u : 4u);
}
static inline void cloud_answer(CloudHistory *h, uint32_t epoch, int hidden) {
    if (h->epoch != epoch)
        return;
    h->zeros = hidden ? (h->zeros < 6 ? h->zeros + 1 : 6) : 0;
}
