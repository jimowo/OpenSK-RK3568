/* Handles are published and removed by the main thread. render_drop queues
 * in-flight GPU storage for retirement when the corresponding fence signals. */
#include "assets.h"
#include "asset/mesh_runs.h"
#include "options.h"
static int build_sections, build_bounds, build_pose;
static size_t section_bytes, section_peak;
#include "ranges.h"
#include "gfx/gfx_meshlod.h"
#include "asset/resource.h"
#include <osk/mesh_cells.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define SLOTS 32768u
static Payload *slots[SLOTS];
static u32 generation[SLOTS], next = 1;
static void (*release_gpu)(Payload *);
AssetStats assets;

Payload *payload(u32 h) {
    u32 i = h % SLOTS;
    return h && generation[i] == h ? slots[i] : NULL;
}
static void *allocate(void *u, u32 size, void **cookie) {
    if (!size || size > (128u << 20))
        return NULL;
    Payload *p = malloc(sizeof *p + size);
    if (!p)
        return NULL;
    *p = (Payload){.bytes = size};
    assets.bytes += size;
    if (assets.bytes > assets.peak)
        assets.peak = assets.bytes;
    *cookie = p;
    return p->data;
}
static void cancel(void *u, void *cookie) {
    Payload *p = cookie;
    if (!p)
        return;
    if (p->resident && release_gpu)
        release_gpu(p);
    assets.bytes -= p->bytes;
    if (p->sections) {
        section_bytes -= p->sections->bytes;
        free(p->sections);
    }
    if (p->posed)
        release_pose8(p->posed, ((const OskMeshHeader *)p->data)->submesh_count);
    free(p->bounds);
    free(p->materials);
    free(p->cells);
    free(p->layers);
    free(p);
}
static u32 publish(Payload *p, u32 *counter) {
    for (u32 n = 0; n < SLOTS; ++n) {
        u32 h = next++;
        if (!h)
            h = next++;
        u32 i = h % SLOTS;
        if (!slots[i]) {
            generation[i] = h;
            slots[i] = p;
            ++*counter;
            ++assets.live;
            return h;
        }
    }
    return 0;
}
static void destroy(void *u, u32 h) {
    Payload *p = payload(h);
    if (p) {
        slots[h % SLOTS] = NULL;
        --assets.live;
        cancel(u, p);
    }
}
static u32 invalid(const char *kind) {
    if (++assets.invalid < 6)
        fprintf(stderr, "bad %s payload\n", kind);
    return 0;
}
static u32 mesh(void *u, void *cookie, const OskMaterialTextures *bindings) {
    Payload *p = cookie;
    const OskMeshHeader *m = (void *)p->data;
    if (p->bytes < sizeof *m || m->magic != OSK_MESH_MAGIC || m->vertex_stride != osk_vertex_stride(m->vertex_format) ||
        !fits(p, m->vertex_offset, m->vertex_count, m->vertex_stride) || !fits(p, m->index_offset, m->index_count, 2) ||
        !fits(p, m->material_offset, m->material_count, sizeof(OskMaterial)) ||
        !fits(p, m->submesh_offset, m->submesh_count, sizeof(OskSubmesh)))
        return invalid("mesh");
    const OskSubmesh *s = (void *)(p->data + m->submesh_offset);
    for (u32 i = 0; i < m->submesh_count; ++i) {
        if ((u64)s[i].index_first + s[i].index_count > m->index_count ||
            (u64)s[i].vertex_first + s[i].vertex_count > m->vertex_count || s[i].material >= m->material_count)
            return invalid("submesh");
    }
    if (m->material_count) {
        size_t size = sizeof(*bindings) * m->material_count;
        p->materials = calloc(1, size);
        if (!p->materials)
            return 0;
        if (bindings)
            memcpy(p->materials, bindings, size);
    }
    /* L4 object blocks store their cell ranges in the archive. Terrain blocks
     * can instead be split by the streaming worker; its hint expires on return. */
    const OskMeshCellRange *cells = osk_mesh_cell_table(m, p->bytes);
    const OskResMeshIoHint *hint = osk_res_mesh_io_hint();
    const OskMeshLodTable *lt = osk_meshlod_table(m, p->bytes);
    u32 levels = 1 + (lt ? lt->level_count : 0);
    p->valid_rows = 0;
    if (lt && m->vertex_format == OSK_VF_SKINNED && m->reserved[1] >= sizeof(OskActorLodHeader)) {
        u32 off = m->reserved[1] - sizeof(OskActorLodHeader);
        const OskActorLodHeader *a = (const void *)(p->data + off);
        u64 begin = (u64)off + a->index_offset;
        if (a->magic == OSK_ACTORLOD_MAGIC && begin >= m->index_offset && begin + 2ull * a->index_count <= p->bytes)
            for (u32 j = 0; j < lt->level_count; j++)
                if (actor_row(osk_meshlod_ranges(lt) + j * m->submesh_count, s, m->submesh_count,
                              (begin - m->index_offset) / 2, a->index_count))
                    p->valid_rows |= 1u << j;
    }
    if (!cells && hint && hint->btr_cell_count == levels * m->submesh_count)
        cells = hint->btr_cells;
    if (cells && m->submesh_count) {
        size_t bytes = levels * m->submesh_count * sizeof *cells;
        p->cells = malloc(bytes);
        if (!p->cells)
            return 0;
        memcpy(p->cells, cells, bytes);
    }
    if (build_pose && m->vertex_format == OSK_VF_SKINNED && fits(p, m->reserved[0], 1, sizeof(OskSkinHeader))) {
        const OskSkinHeader *sk = (const void *)(p->data + m->reserved[0]);
        if (sk->magic == OSK_SKIN_MAGIC && fits(p, sk->palette_offset, m->submesh_count, sizeof(OskSkinSubmesh))) {
            const OskSkinSubmesh *ss = (const void *)(p->data + sk->palette_offset);
            p->posed = calloc(m->submesh_count, sizeof *p->posed);
            if (p->posed)
                for (u32 i = 0; i < m->submesh_count; i++) {
                    Posed8 *a = p->posed + i;
                    a->n = ss[i].palette_count;
                    if (!a->n || a->n > OSK_SKIN_MAX_PALETTE)
                        continue;
                    a->bone = malloc(a->n * sizeof *a->bone);
                    if (!a->bone)
                        continue;
                    for (u32 j = 0; j < a->n; j++)
                        for (int k = 0; k < 3; k++) {
                            a->bone[j].lo[k] = FLT_MAX;
                            a->bone[j].hi[k] = -FLT_MAX;
                        }
                    int ok = include_pose8(a, m, s + i, s[i].index_first, s[i].index_count, p->bytes);
                    for (u32 lv = 1; ok && lv < levels; lv++) {
                        OskMeshLodRange r = osk_meshlod_ranges(lt)[(lv - 1) * m->submesh_count + i];
                        ok = include_pose8(a, m, s + i, r.index_first, r.index_count, p->bytes);
                    }
                    if (!ok) {
                        free(a->bone);
                        a->bone = NULL;
                    }
                }
        }
    }
    if (build_bounds && (m->vertex_format == OSK_VF_STATIC || m->vertex_format == OSK_VF_STATIC_NM)) {
        p->bounds = calloc(m->submesh_count, sizeof *p->bounds);
        if (p->bounds)
            for (u32 i = 0; i < m->submesh_count; i++) {
                if (!extent8(p->bounds + i, p->data + m->vertex_offset + (size_t)s[i].vertex_first * m->vertex_stride,
                             m->vertex_stride, s[i].vertex_count, m->pos_scale, m->pos_bias)) {
                    free(p->bounds);
                    p->bounds = NULL;
                    break;
                }
            }
    }
    if (build_sections && !cells && m->index_count >= 3 * OSK_RUN_MIN_TRIS && m->vertex_format != OSK_VF_SKINNED) {
        p->sections = osk_mesh_runs_build(p->data, p->bytes, NULL);
        if (p->sections) {
            section_bytes += p->sections->bytes;
            if (section_bytes > section_peak)
                section_peak = section_bytes;
        }
    }
    return publish(p, &assets.meshes);
}
static void rebind(void *u, u32 handle, const OskMaterialTextures *bindings) {
    Payload *p = payload(handle);
    if (p && p->materials && bindings)
        memcpy(p->materials, bindings, sizeof(*bindings) * ((OskMeshHeader *)p->data)->material_count);
}
static u32 terrain(void *u, void *cookie, const OskGpuTexture layers[4][5]) {
    Payload *p = cookie;
    const OskTerrainHeader *h = (void *)p->data;
    if (p->bytes < sizeof *h || h->magic != OSK_TERRAIN_MAGIC || !osk_terrain_sound(h, p->bytes))
        return invalid("terrain");
    p->layers = calloc(4, sizeof(*p->layers));
    if (!p->layers)
        return 0;
    if (layers)
        memcpy(p->layers, layers, 4 * sizeof(*p->layers));
    return publish(p, &assets.terrain);
}
static void terrain_bind(void *u, u32 handle, const OskGpuTexture layers[4][5]) {
    Payload *p = payload(handle);
    if (p && p->layers && layers)
        memcpy(p->layers, layers, 4 * sizeof(*p->layers));
}
static u32 texture(void *u, void *cookie, u32 first) {
    Payload *p = cookie;
    const OskTextureHeader *t = (void *)p->data;
    if (p->bytes < sizeof *t || t->magic != OSK_TEXTURE_MAGIC || !t->width || !t->height ||
        t->mip_count > OSK_TEXTURE_MAX_MIPS || first >= t->mip_count || t->data_offset >= p->bytes)
        return invalid("texture");
    p->first_mip = first;
    return publish(p, &assets.textures);
}
const OskGpuApi *assets_open(void (*release)(Payload *)) {
    build_pose = option_on("OSK_POSED");
    build_bounds = option_on("OSK_EXTENTS") || (optimization_stage() >= 8 && !option_on("OSK_NO_EXTENT8"));
    build_sections = option_on("OSK_SECTIONS");
    release_gpu = release;
    static const OskGpuApi api = {.mesh_alloc = allocate,
                                  .mesh_alloc_cancel = cancel,
                                  .mesh_create = mesh,
                                  .mesh_destroy = destroy,
                                  .texture_alloc = allocate,
                                  .texture_alloc_cancel = cancel,
                                  .texture_create = texture,
                                  .texture_destroy = destroy,
                                  .terrain_alloc = allocate,
                                  .terrain_alloc_cancel = cancel,
                                  .terrain_create = terrain,
                                  .terrain_destroy = destroy,
                                  .mesh_set_textures = rebind,
                                  .terrain_set_textures = terrain_bind};
    return &api;
}
void assets_close(void) {
    if (build_sections)
        fprintf(stderr, "section peak=%zu bytes\n", section_peak);
    for (u32 i = 0; i < SLOTS; ++i)
        if (slots[i])
            destroy(NULL, generation[i]);
    fprintf(stderr, "assets: meshes=%u terrain=%u textures=%u peak=%zu KiB invalid=%u unclaimed=%zu\n", assets.meshes,
            assets.terrain, assets.textures, assets.peak / 1024, assets.invalid, assets.bytes);
}
