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

#include "asset/mesh_runs.h"
static OskRunView sides8;
static int section8;
static u32 inside8, out8, partial8, edge8;
static int split8(const OskMeshRuns *r, u32 level, u32 part, const float *model, const OskMeshHeader *m, u32 count,
                  OskMeshLodRange *runs, u32 *nr) {
    if (level >= r->levels || part >= r->submeshes || count < OSK_RUN_MIN_TRIS * 3)
        return 0;
    const u32 *f = osk_mesh_runs_first(r) + level * r->submeshes + part;
    u32 n = f[1] - f[0];
    if (n != (count + OSK_RUN_TRIS * 3 - 1) / (OSK_RUN_TRIS * 3))
        return 0;
    OskRunView view;
    osk_run_view(&view, &sides8, model, m->pos_scale, m->pos_bias);
    OskRunSpan span[3];
    u32 ns = osk_mesh_runs_visible(&view, osk_mesh_runs_run(r) + f[0], n, count, span, section8 == 5 ? 3 : 2);
    if (!ns) {
        out8++;
        return section8 != 6;
    }
    u32 keep = 0;
    for (u32 i = 0; i < ns; i++) {
        if (span[i].first >= count || span[i].count > count - span[i].first)
            return 0;
        keep += span[i].count;
    }
    if (keep >= count) {
        inside8++;
        return 0;
    }
    partial8++;
    edge8 += (count - keep) / 3;
    u32 threshold = section8 == 3 ? 512 : section8 == 4 ? 1024 : 256;
    if (section8 == 1 || section8 == 6 || count - keep < 3 * threshold)
        return 0;
    for (u32 i = 0; i < ns; i++)
        runs[i] = (OskMeshLodRange){span[i].first, span[i].count};
    *nr = ns;
    return 0;
}
