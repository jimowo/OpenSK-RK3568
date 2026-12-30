#pragma once
enum {
    E_BASE,
    E_STATIC,
    E_ACTOR,
    E_LOD,
    E_FX,
    E_CUT,
    E_COLOR,
    E_DISCARD,
    E_HALF,
    E_16,
    E_32,
    E_128,
    E_FIRST,
    E_SECOND,
    E_THIRD,
    E_REPEAT,
    E_COUNT
};
static int eight, trace8;
static u32 pose8;
typedef struct {
    u32 texture, indices;
} Hot8;
static Hot8 hot8[4096];
static u32 nhot8;
static int compare8(const void *a, const void *b) {
    const Hot8 *x = a, *y = b;
    return (x->indices < y->indices) - (x->indices > y->indices);
}
static void record8(u32 tex, u32 indices) {
    u32 i = 0;
    while (i < nhot8 && hot8[i].texture != tex)
        i++;
    if (i >= 4096)
        return;
    if (i == nhot8)
        hot8[nhot8++] = (Hot8){tex, 0};
    hot8[i].indices += indices;
}
