#include "render.h"
#include "cloud.h"
#include "eight.h"
#include "area8.h"
#include "query.h"
#include "asset/resource.h"
#include "terrain.h"
#include <arm_neon.h>
#include "options.h"
#include "gfx/gfx_cpuskin.h"
#include "gfx/gfx_meshlod.h"
#include "world/cull.h"
#include "world/world.h"
#include "world/world_clouds.h"
#include "world/occ_neon.h"
#include "pipeline.h"
#include "texture.h"
#include "gfx/gfx_alloc.h"
#include "gfx/gfx_sort.h"
#include "world/synth_mesh.h"
#include <osk/mesh_cells.h>
#include <math.h>
#include <time.h>

typedef struct Geometry {
    u32 node, base;
} Geometry;
typedef struct Resident {
    struct Resident *next;
    int texture, compressed, sampled;
    u32 tail_alpha;
    union {
        Geometry mesh;
        Image image;
    };
} Resident;
static Resident *retired[FRAME_SLOTS];
static u32 dim(u32 x, u32 mip);
#include "astc_cache.h"
static int stage;
static int bounds8, skin8;
static u32 min8;
static int depth7, rigid7;
static int audit, seven, omit, inspect, box, solid_hint, queries;
static u32 rejected_cloud, accepted_hint, seen_hint, compressed_hint, last_alpha;

static u32 bins[6][3], hints, emitted_cloud;

static int shader_mask, actor_fix, reorder, reuse, short_skin;
static float distant_px = 18;
static struct {
    u32 empty, equal, large, original, smaller, weights[5], bone_bytes, duplicate, n, rejected[3];
    struct {
        u32 draws, instances, indices, peak, mesh, material;
    } bucket[7];
    struct {
        const float *ptr;
        u32 n;
        float model[12];
    } bones[1024];
} ga;
static float pressure;
static int ordering, predictive;
static float correction, predicted, avg_prediction;
static unsigned predictions;
void render_predict(u32 count) {
    if (!predictive || !stats.draws || !count)
        return;
    /* Previous submitted geometry plus current list size. Use bounded
     * feedback because the cart regression is only a prior for other areas. */
    float estimate =
        6.276f + .00632f * count + .00142f * stats.draws + .01143f * stats.skinned + .00001077f * stats.triangles;
    predicted = estimate + correction;
    avg_prediction += estimate;
    predictions++;
    float target = fminf(1.f, fmaxf(0.f, (predicted - 14.f) / 4.f));
    pressure += fminf(.08f, fmaxf(-.012f, target - pressure));
}
float render_budget(double work_ms) {
    /* Revise the allowed error once per reporting interval. Presentation
     * may wait for vblank even with headroom, so exclude that delay. */
    if (stage < 3)
        return 0;
    if (predictive && predictions) {
        float err = (float)work_ms - avg_prediction / predictions;
        correction = .65f * correction + .35f * fminf(4, fmaxf(-4, err));
        predictions = 0;
        avg_prediction = 0;
        fprintf(stderr, "cost predicted=%.2f offset=%.2f blocks=%u subsets=%u ordered=%u\n", predicted, correction,
                stats.blocks, stats.subsets, stats.ordered);
        fprintf(stderr, "mixed cut=%u synth=%u glow=%u lod=%u palette=%u merged=%u fast=%u\n", stats.mixed_cut,
                stats.mixed_synth, stats.mixed_glow, stats.mixed_lod, stats.mixed_palette, stats.mixed_batch,
                stats.fast_palette);
        fprintf(stderr, "blends plain=%u effect=%u water=%u other=%u\n", stats.blends[0], stats.blends[1],
                stats.blends[2], stats.blends[3]);
        return pressure;
    }
    if (work_ms > 17.2)
        pressure = fminf(1, pressure + fminf(.32f, (work_ms - 16.67) * .07));
    if (work_ms < 15.7)
        pressure = fmaxf(0, pressure - .12f);
    return pressure;
}
static OskMeshLodCache history;
static int recording, reference, narrow;
static OskFrustum frustum;
static u32 submitted;
static Buffer distant;
static Buffer geometry, scene[FRAME_SLOTS], bones[FRAME_SLOTS];
static GfxRange arena;
static GfxRangeNode nodes[32768];
static u32 bone_tail, fx_tail;
static Buffer dynamic[FRAME_SLOTS];
static Image white;
RenderStats stats;
void overlay_open(void);
void overlay_close(void);
void overlay_collect(void);
void overlay_begin(void);
void overlay_end(void);
VkImageView blank(void) {
    return white.view;
}

void render_open(void) {
    inspect = option_on("OSK_INSPECT");
    seven = option_on("OSK_SEVEN");
    reference = option_on("OSK_REFERENCE");
    stage = optimization_stage();
    bounds8 = stage >= 8 && !option_on("OSK_NO_EXTENT8") ? 3 : 0;
    shader_mask = option_on("OSK_MASK_SHADER");
    depth7 = cloud_depth_enabled();
    rigid7 = stage >= 7 && option_on("OSK_RIGID7");
    feedback = stage >= 7 && option_on("OSK_FEEDBACK");
    rest7 = option_on("OSK_REST7");
    queries = feedback;
    box = stage >= 7 && !option_on("OSK_NO_BOX");
    solid_hint = option_on("OSK_SOLID_HINT");
    actor_fix = stage >= 6 && !option_on("OSK_KEEP_RANGES");
    reorder = option_on("OSK_SORT_RIGID");
    reuse = option_on("OSK_REUSE_BONES");
    short_skin = option_on("OSK_SHORT_SKIN");
    if (option_on("OSK_LOD21"))
        distant_px = 21;
    if (option_on("OSK_LOD24"))
        distant_px = 24;
    predictive = stage >= 4 && !option_on("OSK_FIXED_COST");
    ordering = stage >= 4 && !option_on("OSK_MATERIAL_ORDER");
    fprintf(stderr, "render stage=%d\n", stage);
    vk_open();
    if (stage >= 3 && vk.astc && !option_on("OSK_NO_ASTC"))
        cache_open();
    distant = vk_buffer(480 * 2, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    if (terrain_indices((u16 *)distant.map) != 480)
        exit(4);
    for (int i = 0; i < FRAME_SLOTS; i++) {
        dynamic[i] = vk_buffer(2 << 20, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        scene[i] = vk_buffer(sizeof(Scene), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        bones[i] = vk_buffer(4 << 20, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    }
    geometry = vk_buffer(128 << 20, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    gfx_range_init(&arena, geometry.size, nodes, OSK_ARRAY_COUNT(nodes));
    pipes_open(scene, bones);
    overlay_open();
}
static void release(Resident *r) {
    if (r->texture)
        vk_drop_image(&r->image);
    else
        gfx_range_free(&arena, r->mesh.node);
    free(r);
}
void render_drop(Payload *p) {
    Resident *r = p->resident;
    if (!r)
        return;
    p->resident = NULL;
    if (!vk.pending && !recording) {
        release(r);
        return;
    }
    /* Between frames the current slot is the one still executing. The engine
     * may retire CPU handles immediately, but their storage lives to the fence. */
    r->next = retired[vk.slot];
    retired[vk.slot] = r;
}
static u32 geom(Payload *p) {
    Resident *r = p->resident;
    if (!r) {
        r = calloc(1, sizeof *r);
        if (!r)
            return GFX_NONE;
        r->mesh.node = gfx_range_alloc(&arena, p->bytes, 16, &r->mesh.base);
        if (r->mesh.node == GFX_NONE) {
            free(r);
            return GFX_NONE;
        }
        memcpy(geometry.map + r->mesh.base, p->data, p->bytes);
        p->resident = r;
    }
    return r->mesh.base;
}
static u32 dim(u32 x, u32 mip) {
    return x >> mip ? x >> mip : 1;
}
static VkImageView tex(u32 h) {
    Payload *p = payload(h);
    if (!p)
        return white.view;
    const OskTextureHeader *t = (void *)p->data;
    if (t->magic != OSK_TEXTURE_MAGIC || (t->flags & OSK_TEXF_CUBE))
        return white.view;
    if (p->resident)
        return ((Resident *)p->resident)->image.view;
    u32 first = p->first_mip;
    while (first + 1 < t->mip_count && (dim(t->width, first) > 512 || dim(t->height, first) > 512))
        first++;
    const u32 w = dim(t->width, first), height = dim(t->height, first);
    u32 start = OSK_ALIGN_UP(vk.written, 16u), end = start, levels = 0;
    levels = cached_levels(p, t, first, start);
    int compressed = levels != 0;
    if (!compressed)
        for (u32 i = first; i < t->mip_count; i++) {
            u32 width = dim(t->width, i), rows = dim(t->height, i);
            u64 offset = (u64)t->data_offset + t->mip_offset[i] - t->mip_offset[p->first_mip];
            if (offset >= p->bytes || (u64)width * rows * 4 + end > vk.staging.size ||
                t->layout == OSK_TEX_LAYOUT_TILED)
                break;
            if (!pixels_decode((u32 *)(vk.staging.map + end), p->data + offset, p->bytes - offset, width, rows,
                               t->format, t->layout == OSK_TEX_LAYOUT_SWIZZLED))
                break;
            end += width * rows * 4;
            levels++;
            if (width == 1 && rows == 1)
                break;
        }
    if (levels) {
        Resident *im = calloc(1, sizeof *im);
        if (im && vk_upload_format(&im->image, w, height, levels, start,
                                   compressed ? VK_FORMAT_ASTC_4x4_UNORM_BLOCK : VK_FORMAT_R8G8B8A8_UNORM)) {
            if (compressed) {
                astc.hits++;
                astc.bytes += vk.written - start;
            }
            im->texture = 1;
            im->compressed = compressed;
            if (inspect && dim(w, levels - 1) == 1 && dim(height, levels - 1) == 1) {
                if (compressed) {
                    const u8 *block = vk.staging.map + vk.written - 16;
                    if ((block[0] == 0xfc) && (block[1] & 3) == 1)
                        im->tail_alpha = block[15];
                } else
                    im->tail_alpha = vk.staging.map[end - 1];
            }
            p->resident = im;
            stats.textures++;
            return im->image.view;
        }
        free(im);
    }
    stats.misses++;
    return white.view;
}
static void copy3(float d[4], const float *v, float w) {
    memcpy(d, v, 3 * sizeof(float));
    d[3] = w;
}
static void camera(const OskFrameView *v) {
    Scene s = {0};
    for (int j = 0; j < 4; ++j) {
        const float *a = v->view_proj + j * 4;
        copy3(s.vp + j * 4, a,
              a[3] + (double)a[0] * v->cam_pos[0] + (double)a[1] * v->cam_pos[1] + (double)a[2] * v->cam_pos[2]);
    }
    /* Narrow the original horizontal field on the 4:3 panel. Culling remains conservative. */
    float aspect = fabsf(v->proj[5] / v->proj[0]);
    narrow = 0;
    if (v->world_map && !v->local_map) {
        /* The map markers are projected by the 960 x 544 movie. */
        for (int j = 4; j < 8; j++)
            s.vp[j] *= 544.f / 720.f;
    } else if (!v->local_map && aspect > 1.33f && aspect < 2.5f) {
        for (int j = 0; j < 4; ++j)
            s.vp[j] *= aspect * .75f;
        narrow = aspect > 1.34f;
        if (narrow)
            osk_frustum_from_matrix(&frustum, s.vp);
    }
    if (trace8) {
        memcpy(vp8, s.vp, sizeof vp8);
        memset(coverage8, 0, sizeof coverage8);
        touch8 = over8 = cross8 = 0;
    }
    if (section8)
        osk_run_sides(&sides8, s.vp);
    copy3(s.eye, v->cam_pos, v->time_seconds);
    copy3(s.sun_dir, v->sun_dir, stage >= 2 && !reference ? fminf(4, v->point_light_count) : 4);
    copy3(s.sun, v->sun_color, 0);
    copy3(s.ambient, v->ambient_color, 0);
    copy3(s.fog, v->fog_color, v->fog_near);
    copy3(s.sky, v->env_valid ? v->sky_color[0] : v->fog_color, fmaxf(v->fog_near + 1, v->fog_far));
    copy3(s.horizon, v->env_valid ? v->sky_color[1] : v->fog_color, v->fog_max);
    copy3(s.right, v->view, 1.33333f / fmaxf(.1f, v->proj[5]));
    copy3(s.up, v->view + 4, 1.f / fmaxf(.1f, v->proj[5]));
    for (int j = 0; j < 3; ++j) {
        s.forward[j] = -v->view[8 + j];
        s.ambient[j] = fmaxf(s.ambient[j], v->interior ? .16f : .22f);
    }
    for (u32 i = 0; i < 4 && i < v->point_light_count; i++) {
        const float *l = v->point_lights[i];
        for (int j = 0; j < 3; j++)
            s.lamps[i * 2][j] = l[j] - v->cam_pos[j];
        s.lamps[i * 2][3] = 1.f / fmaxf(1.f, l[3] * l[3]);
        copy3(s.lamps[i * 2 + 1], l + 4, 0);
    }
    memcpy(scene[vk.slot].map, &s, sizeof s);
}
static struct CachedBones {
    const float *source;
    float model[12];
    u32 n, slot;
} prior_bones[512];
static u32 reused, uploaded;
static u32 palette(const Payload *p, const OskMeshHeader *m, const OskDrawItem *it, const float *model) {
    if (!it->bones || !(m->flags & OSK_MESH_F_SKINNED) || !fits(p, m->reserved[0], 1, sizeof(OskSkinHeader)))
        return 0;
    const OskSkinHeader *sk = (void *)(p->data + m->reserved[0]);
    if (sk->magic != OSK_SKIN_MAGIC || !fits(p, sk->palette_offset, m->submesh_count, sizeof(OskSkinSubmesh)))
        return 0;
    const OskSkinSubmesh *ss = (void *)(p->data + sk->palette_offset);
    u32 n = ss[it->submesh].palette_count;
    if (n > OSK_SKIN_MAX_PALETTE || !n || bone_tail + n * 48 > bones[vk.slot].size)
        return 0;
    if (audit) {
        ga.bone_bytes += n * 48;
        for (u32 i = 0; i < ga.n; i++)
            if (ga.bones[i].n == n && !memcmp(ga.bones[i].model, model, 48) &&
                !memcmp(it->bones, ga.bones[i].ptr, n * 48)) {
                ga.duplicate++;
                break;
            }
        if (ga.n < 1024) {
            ga.bones[ga.n].ptr = it->bones;
            ga.bones[ga.n].n = n;
            memcpy(ga.bones[ga.n++].model, model, 48);
        }
    }
    u32 slot = bone_tail / 16 + 1;
    if (reuse) {
        /* The palette is already gathered in submesh order. Only reuse
         * byte-identical ordered transforms during the same world pass. */
        u32 key;
        memcpy(&key, it->bones + 3, 4);
        struct CachedBones *entry = &prior_bones[((key >> 5) ^ n) % 512];
        if (entry->n == n && !memcmp(entry->model, model, 48) && !memcmp(entry->source, it->bones, n * 48)) {
            reused++;
            stats.skinned++;
            return entry->slot;
        }
        entry->source = it->bones;
        entry->n = n;
        entry->slot = slot;
        memcpy(entry->model, model, 48);
    }
    uploaded += n * 48;
    float *dst = (float *)(bones[vk.slot].map + bone_tail);
    if (stage >= 3) {
        /* Compose the linear part only. Add camera-relative translation
         * after blending so that quantized weights cannot move the root. */
        for (u32 i = 0; i < n; i++) {
            const float *b = it->bones + 12 * i;
            float32x4_t x = vld1q_f32(b), y = vld1q_f32(b + 4), z = vld1q_f32(b + 8);
            for (int row = 0; row < 3; row++) {
                const float *r = model + row * 4;
                float32x4_t q = vfmaq_n_f32(vmulq_n_f32(x, r[0]), y, r[1]);
                vst1q_f32(dst + 12 * i + row * 4, vfmaq_n_f32(q, z, r[2]));
            }
        }
    } else
        memcpy(dst, it->bones, n * 48);
    bone_tail += n * 48;
    stats.skinned++;
    return slot;
}

static u32 unorm8(float x) {
    return (u32)(255.f * fminf(fmaxf(x, 0), 1) + 0.5f);
}
/* The engine culls for a wide Vita display. Recheck the two narrower side
 * planes for rigid geometry only. The projection already uses camera-relative
 * coordinates. Animated and procedural bounds are not suitable for this test.
 *
 * Reuse the Vita renderer's per-draw light test: outside the lamp radius the
 * quadratic falloff is zero, so we can omit the four-light vertex shader. */
enum { FULL_SHADER = 15, NO_LAMPS = 0, OFFSCREEN = -1 };
static int light_set(int mask) {
    return stage >= 4 ? mask & 15 : mask ? FULL_SHADER : NO_LAMPS;
}
static int classify(const OskFrameView *v, const OskDrawItem *it, const OskMeshHeader *m, const OskSubmesh *sub,
                    const OskMaterial *mat, u32 synth) {
    if (reference || synth || mat->flags & (OSK_MAT_EFFECT | OSK_MAT_WATER))
        return FULL_SHADER;
    if (m->vertex_format == OSK_VF_SKINNED) {
        return light_set(osk_actor_pl_sphere_mask(m->sphere, it->world, v->point_lights, v->point_light_count));
    }
    if (bounds8 && sub->index_count >= min8 && narrow && !v->interior && !v->local_map && !v->world_map &&
        osk_world_occ_neon_active() && it->pass <= OSK_PASS_ALPHA_TEST && !(mat->flags & OSK_MAT_ALPHA_BLEND) &&
        !(sub->flags & (OSK_SUBMESH_ANIMATED | OSK_SUBMESH_BILLBOARD))) {
        int cut = (mat->flags & OSK_MAT_ALPHA_TEST) || it->pass == OSK_PASS_ALPHA_TEST;
        int selected = it->lod ? (bounds8 == 4 && cut) || bounds8 == 5
                               : (bounds8 == 1 && mat->shader_class == OSK_SHADER_FOLIAGE) || (bounds8 == 2 && cut) ||
                                     bounds8 == 3;
        if (selected || bounds8 == 6) {
            Payload *a = payload(it->mesh);
            if (a && a->bounds) {
                const Extent8 *b = a->bounds + it->submesh;
                /* Keep clipped rectangles and expand by two depth-buffer pixels. */
                if (osk_occ_neon_test_obb_pad(it->world, b->lo, b->hi, 2.f) == 1)
                    return OFFSCREEN;
            }
        }
    }
    if (!(sub->sphere[3] > 0) || (sub->flags & (OSK_SUBMESH_ANIMATED | OSK_SUBMESH_BILLBOARD)))
        return stage >= 4 && !v->point_light_count ? NO_LAMPS : FULL_SHADER;
    float c[3];
    float r = osk_draw_world_sphere(it->world, sub->sphere, c) + 2.f;
    if (narrow) {
        float x = c[0] - v->cam_pos[0], y = c[1] - v->cam_pos[1], z = c[2] - v->cam_pos[2];
        /* Tiny distant rigid objects only. Test the entire mesh, not a
         * small part of a large building. Keep moving objects and FX. */
        if (stage >= 3 && pressure > 0 && !it->lod && it->world && !v->world_map && !v->local_map &&
            !(mat->flags & (OSK_MAT_GLOW | OSK_MAT_TREE_ANIM)) && m->sphere[3] > 0 && r < 320 &&
            x * x + y * y + z * z > 3200.f * 3200.f) {
            float proj = HEIGHT * .5f * fabsf(v->proj[5]);
            float size = m->sphere[3] * osk_meshlod_k(it->world, m->sphere, v->cam_pos, proj);
            if (size < pressure * (predictive ? 18.f : 10.f))
                return OFFSCREEN;
        }
        for (int i = 0; i < 2; ++i) {
            const float *p = frustum.p[i];
            if (x * p[0] + y * p[1] + z * p[2] + p[3] < -r)
                return OFFSCREEN;
        }
    }
    return light_set(lamp_mask(c, r, v->point_lights, v->point_light_count));
}
static int mirrored(const float *w) {
    return w && w[0] * (w[5] * w[10] - w[6] * w[9]) - w[1] * (w[4] * w[10] - w[6] * w[8]) +
                        w[2] * (w[4] * w[9] - w[5] * w[8]) <=
                    0;
}
static u32 reduce_mesh(const OskFrameView *v, const OskDrawItem *it, const Payload *p, const OskMeshHeader *m,
                       const OskMaterial *mat, u32 *io, u32 *count) {
    const OskMeshLodTable *t = osk_meshlod_table(m, p->bytes);
    if (!t || (it->lod && (it->lod_cell_mask || it->lod_cut) &&
               (stage < 3 || shader_mask || !p->cells || !it->lod_cell_mask)))
        return 0;
    float proj = HEIGHT * .5f * fabsf(v->proj[5]);
    float k = it->lod ? osk_meshlod_k_block(it->world, m->sphere, m->bounds_min, m->bounds_max, v->cam_pos, proj)
                      : osk_meshlod_k(it->world, m->sphere, v->cam_pos, proj);
    int actor = m->vertex_format == OSK_VF_SKINNED;
    float h = 128.f * k;
    /* Merged actor ranges share a material. Protect only that material group. */
    if (actor && (h > 200 || (h > 45 && (mat->shader_class == OSK_SHADER_SKIN || mat->shader_class == OSK_SHADER_EYE))))
        return 0;
    float threshold = actor ? 2.f : it->lod ? 3.f : 2.f;
    if (stage >= 3) {
        float radius = m->sphere[3] * k;
        if (actor && h < 90.f)
            threshold += 1.4f * pressure;
        /* Like the Vita renderer, keep mountain silhouettes independent of
         * the frame governor. Stay below its 24 px block error limit. */
        if (it->lod && !v->world_map && !v->local_map)
            threshold = distant_px;
        else if (!it->lod && !actor && radius < 120.f)
            threshold += (predictive ? 8.f : 6.f) * pressure * fminf(1.f, (120.f - radius) / 65.f);
    }
    u32 lv = osk_meshlod_select_cached(actor && actor_fix ? NULL : &history, it->world, it->mesh, t->error,
                                       t->level_count, k, threshold);
    if (actor && h >= 110 && lv > 1)
        lv = 1;
    if (!lv)
        return 0;
    OskMeshLodRange r = osk_meshlod_ranges(t)[(lv - 1) * m->submesh_count + it->submesh];
    if (audit && actor) {
        const OskSubmesh *sm = (const void *)(p->data + m->submesh_offset);
        if (!r.index_count)
            ga.empty++;
        else if (r.index_count > *count)
            ga.large++;
        else if (r.index_count < *count)
            ga.smaller++;
        else if (r.index_first != sm[it->submesh].index_first)
            ga.equal++;
        else
            ga.original++;
    }
    if (actor && actor_fix) {
        if (!(p->valid_rows & (1u << (lv - 1))))
            return 0;
        if (r.index_count < *count)
            stats.saved += (*count - r.index_count) / 3;
        *io += 2 * r.index_first;
        *count = r.index_count;
        stats.actor_lod++;
        return lv;
    }
    if (!r.index_count || r.index_count >= *count || r.index_count % 3 ||
        (u64)m->index_offset + 2ull * ((u64)r.index_first + r.index_count) > p->bytes)
        return 0;
    stats.saved += (*count - r.index_count) / 3;
    *io += 2 * r.index_first;
    *count = r.index_count;
    if (actor)
        stats.actor_lod++;
    else
        stats.lod++;
    return lv;
}
static int draw(const OskFrameView *v, const OskDrawItem *it, const OskDrawItem *items, const u16 *order, u32 *at,
                u32 n) {
    Payload *p = payload(it->mesh);
    if (!p)
        return 0;
    const OskMeshHeader *m = (void *)p->data;
    if (m->magic != OSK_TERRAIN_MAGIC && m->magic != OSK_MESH_MAGIC)
        return 0;
    Params pc = {.model = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}};
    if (it->world)
        memcpy(pc.model, it->world, 48);
    for (int j = 0; j < 3; j++)
        pc.model[4 * j + 3] -= v->cam_pos[j];
    u32 base = geom(p);
    if (base == GFX_NONE)
        return 0;
    VkDeviceSize offsets[2] = {0};
    VkImageView views[5] = {white.view, white.view, white.view, white.view, white.view};
    VkBuffer streams_buf[2] = {geometry.buffer, geometry.buffer}, index_buf = geometry.buffer;
    u32 source = 5;
    u32 group = 6, material = 0;
    u32 io, count, streams = 1, clamp = 0, instances = 1;
    OskMeshLodRange runs[16];
    u32 nr = 0;
    if (m->magic == OSK_TERRAIN_MAGIC) {
        const OskTerrainHeader *t = (void *)p->data;
        if (it->submesh >= 4)
            return 0;
        const OskTerrainQuad *q = &t->quad[it->submesh];
        copy3(pc.scale, t->pos_scale, 0);
        copy3(pc.bias, t->pos_bias, 1);
        offsets[0] = base + q->vertex_offset;
        offsets[1] = base + q->weight_offset;
        streams = 2;
        io = base + t->index_offset;
        count = t->index_count;
        int dx = t->grid_x - (int)floorf(v->cam_pos[0] / 4096.f);
        int dy = t->grid_y - (int)floorf(v->cam_pos[1] / 4096.f);
        if (stage >= 2 && !v->world_map && !v->local_map && count == 1536 && (abs(dx) >= 2 || abs(dy) >= 2)) {
            index_buf = distant.buffer;
            io = 0;
            count = 480;
            stats.terrain_lod++;
            stats.saved += 352;
        }
        for (u32 i = 0; i < 5; i++)
            views[i] = tex(p->layers[it->submesh][i]);
        if (matrix_mode == NO_TERRAIN)
            return 1;
        pipes_bind(OSK_VF_TERRAIN, SOLID);
        stats.land++;
    } else {
        if (it->submesh >= m->submesh_count || m->vertex_format < 1 || m->vertex_format > 3)
            return 0;
        const OskSubmesh *sub = (const OskSubmesh *)(p->data + m->submesh_offset) + it->submesh;
        const OskMaterial *mat = (const OskMaterial *)(p->data + m->material_offset) + sub->material;
        u32 synth = m->vertex_format == OSK_VF_STATIC ? osk_synth_kind(m) : 0;
        if (mat->flags & (OSK_MAT_REFRACTION | OSK_MAT_SKY) || mat->shader_class == OSK_SHADER_SKY ||
            (!(mat->flags & OSK_MAT_EFFECT) && mat->diffuse_key && mat->diffuse_key == mat->normal_key))
            return 0;
        if ((box || rigid7 || depth7) && narrow && !synth && !it->lod && !it->bones && it->world &&
            (m->vertex_format == OSK_VF_STATIC || m->vertex_format == OSK_VF_STATIC_NM)) {
            int bank = w_cloud_matrix(it->world);
            int rigid = rigid7 && !(sub->flags & (OSK_SUBMESH_ANIMATED | OSK_SUBMESH_BILLBOARD)) &&
                        !(mat->flags & (OSK_MAT_TREE_ANIM | OSK_MAT_WATER | OSK_MAT_EFFECT));
            if (((bank ? box : rigid) && cloud_outside(frustum.p, pc.model, m->bounds_min, m->bounds_max)) ||
                (bank && depth7 && !v->interior && !v->world_map && !v->local_map && osk_world_occ_neon_active() &&
                 osk_occ_neon_test_obb_pad(it->world, m->bounds_min, m->bounds_max, 1.f))) {
                rejected_cloud += bank;
                return 1;
            }
        }
        int lighting = classify(v, it, m, sub, mat, synth);
        if (lighting == OFFSCREEN) {
            stats.culled++;
            return 1;
        }
        offsets[0] = base + m->vertex_offset + sub->vertex_first * m->vertex_stride;
        io = base + m->index_offset + sub->index_first * 2;
        count = sub->index_count;
        u32 lodlevel = 0;
        if (stage && !synth && !v->world_map && !v->local_map) {
            u32 offset = base + m->index_offset;
            lodlevel = reduce_mesh(v, it, p, m, mat, &offset, &count);
            if (!count && lodlevel)
                return 1;
            if (lodlevel)
                io = offset;
        }
        if (skin8 && p->posed && it->bones && it->world && !it->lod && !synth && count >= 300 && !v->interior &&
            narrow && !v->local_map && !v->world_map && mat->shader_class != OSK_SHADER_EYE &&
            mat->shader_class != OSK_SHADER_SKIN && at && it->pass <= OSK_PASS_ALPHA_TEST) {
            Extent8 b;
            if (posed8(p->posed + it->submesh, it->bones, &b)) {
                if (cloud_outside(frustum.p, pc.model, b.lo, b.hi) ||
                    (skin8 >= 2 && osk_world_occ_neon_active() &&
                     osk_occ_neon_test_obb_pad(it->world, b.lo, b.hi, 1.f)))
                    return 1;
            }
        }
        int type = m->vertex_format;
        if (synth == OSK_SYNTH_PARTICLE || synth == OSK_SYNTH_RIBBON) {
            const OskParticleDraw *d = it->particles;
            if (!d)
                return 0;
            Buffer *buf = &dynamic[vk.slot];
            u32 at = OSK_ALIGN_UP(fx_tail, 16u);
            if (synth == OSK_SYNTH_PARTICLE) {
                if (!d->inst || !d->count || at + 32ull * d->count > buf->size)
                    return 0;
                type = PARTICLE;
                instances = d->count;
                streams = 2;
                streams_buf[1] = buf->buffer;
                offsets[1] = at;
                fx_tail = at + 32 * instances;
                memcpy(buf->map + at, d->inst, 32 * instances);
                stats.particles += instances;
            } else {
                size_t vb = (size_t)d->nverts * sizeof(OskSynthVert), ib = 2ull * d->nidx;
                if (!d->verts || !d->idx || !vb || !ib || at + vb + ib > buf->size)
                    return 0;
                offsets[0] = at;
                io = at + vb;
                streams_buf[0] = index_buf = buf->buffer;
                count = d->nidx;
                memcpy(buf->map + at, d->verts, vb);
                memcpy(buf->map + io, d->idx, ib);
                fx_tail = io + ib;
            }
        }
        int cut = (mat->flags & OSK_MAT_ALPHA_TEST) || it->pass == OSK_PASS_ALPHA_TEST;
        int blend = (mat->flags & OSK_MAT_ALPHA_BLEND) || it->pass >= OSK_PASS_WATER;
        if (seven) {
            int pal = mat->flags & (OSK_MAT_PALETTE_ALPHA | OSK_MAT_PALETTE_COLOR);
            source = w_cloud_matrix(it->world) ? 0 : blend ? (pal ? 1 : 2) : cut ? 3 : 4;
            if (audit && cut && (mat->flags & OSK_MAT_AT_SOLID))
                hints++;
        }
        copy3(pc.scale, m->pos_scale, cut ? mat->alpha_ref / 255.f : -1.f);
        copy3(pc.bias, m->pos_bias, mat->alpha);
        memcpy(pc.uv, mat->uv_scale, 8);
        memcpy(pc.uv + 2, mat->uv_offset, 8);
        /* The scene shader uses the lower 27 material bits. Pack a
         * conservative per-item skip mask in the remaining push space. */
        pc.flags[0] = (mat->flags & 0x07ffffffu) | (stage >= 4 ? (u32)(15 ^ lighting) << 27 : 0);
        if (lighting > 0 && lighting < 15)
            stats.subsets++;
        if (m->vertex_format == OSK_VF_SKINNED)
            pc.flags[1] = palette(p, m, it, pc.model);
        pc.flags[2] = stage >= 3 && type == OSK_VF_SKINNED && pc.flags[1] ? (short_skin ? 66 : 65) : synth;
        if (mat->shader_class == OSK_SHADER_SKIN || mat->shader_class == OSK_SHADER_HAIR)
            memcpy(&pc.flags[3], it->actor_tint, 4);
        pc.extra[3] = mat->env_scale;
        if (mat->flags & OSK_MAT_EFFECT) {
            float influence = (v->env_valid && (mat->flags & OSK_MAT_EFFECT_LIT)) ? mat->effect_lighting / 255.f : 0.f;
            pc.extra[3] = mat->emissive[3] > 0 ? mat->emissive[3] : 1.f;
            for (int j = 0; j < 3; j++)
                pc.extra[j] = mat->emissive[j] * (1.f + influence * (v->effect_light[j] - 1.f));
            if (mat->flags & OSK_MAT_EFFECT_FALLOFF) {
                const float *s = mat->specular;
                pc.flags[3] =
                    unorm8(.5f + .5f * s[0]) | unorm8(.5f + .5f * s[1]) << 8 | unorm8(s[2]) << 16 | unorm8(s[3]) << 24;
            }
        } else if (mat->flags & OSK_MAT_GLOW)
            for (int j = 0; j < 3; ++j)
                pc.extra[j] = mat->emissive[j] * mat->emissive[3];
        const OskMaterialTextures *bind = &p->materials[sub->material];
        if (it->tint[3] && (mat->flags & (OSK_MAT_EFFECT | OSK_MAT_GLOW))) {
            for (int j = 0; j < 3; j++)
                pc.extra[j] *= it->tint[j] / 255.f;
            pc.bias[3] *= it->tint[3] / 255.f;
        }
        if (type == PARTICLE && (mat->flags & OSK_MAT_PALETTE_COLOR))
            pc.extra[3] *= pc.model[0];
        views[0] = tex(bind->diffuse);
        if (mat->flags & OSK_MAT_GLOW)
            views[2] = tex(bind->glow);
        if (mat->flags & (OSK_MAT_PALETTE_COLOR | OSK_MAT_PALETTE_ALPHA)) {
            if (!bind->env)
                return 0;
            views[1] = tex(bind->env);
        }
        if (inspect && (w_cloud_matrix(it->world) || (mat->flags & OSK_MAT_AT_SOLID))) {
            Payload *d = payload(bind->diffuse), *e = bind->env ? payload(bind->env) : NULL;
            Resident *dr = d ? d->resident : NULL, *er = e ? e->resident : NULL;
            if (er && w_cloud_matrix(it->world))
                last_alpha = er->tail_alpha;
            if (dr && !dr->sampled) {
                dr->sampled = 1;
                const OskTextureHeader *a = (const void *)d->data, *b = er ? (const void *)e->data : a;
                fprintf(stderr,
                        "inspect cloud=%d flags=%x alpha=%g uv=%g,%g,%g,%g clamp=%u tex=%ux%u/%u/%u/%d "
                        "pal=%ux%u/%u/%u/%d\n",
                        w_cloud_matrix(it->world), mat->flags, pc.bias[3], pc.uv[0], pc.uv[1], pc.uv[2], pc.uv[3],
                        mat->clamp_mode, a->width, a->height, a->format, a->mip_count, dr->compressed, b->width,
                        b->height, b->format, b->mip_count, er ? er->compressed : -1);
            }
        }
        if (it->lod && it->lod_cell_mask && p->cells && !shader_mask) {
            u32 skipped = 0;
            nr = osk_mesh_cell_runs(p->cells + lodlevel * m->submesh_count + it->submesh, it->lod_cell_mask, runs,
                                    &skipped);
            if (!nr)
                return 1;
            io = base + m->index_offset;
        } else if (it->lod && (it->lod_cut || it->lod_cell_mask)) {
            const OskLodCut *c = it->lod_cut;
            u32 mask = it->lod_cell_mask;
            if (c)
                for (u32 r = 0; r < 4; r++)
                    mask |= (u32)c->rows[r] << (r * 4);
            pc.flags[3] = mask;
            pc.flags[2] = 64;
            pc.extra[0] = c ? c->origin[0] : (it->world ? it->world[3] : 0);
            pc.extra[1] = c ? c->origin[1] : (it->world ? it->world[7] : 0);
            pc.extra[2] = c ? c->inv_cell : 1.f / 4096.f;
        }
        clamp = !!mat->clamp_mode;
        group = it->lod                  ? 5
                : type == OSK_VF_SKINNED ? 4
                : blend                  ? (mat->flags & (OSK_MAT_PALETTE_ALPHA | OSK_MAT_PALETTE_COLOR) ? 2 : 3)
                : cut                    ? 1
                                         : 0;
        material = sub->material;
        int mode = blend ? (mat->blend_dst == 0 ? ADD : ALPHA) : SOLID;
        if (!blend && lighting == NO_LAMPS) {
            mode = (cut || pc.flags[2] == 64 || (mat->flags & OSK_MAT_GLOW)) ? SUN_CUT : SUN;
            stats.sun_only++;
        }
        /* Plain opaque lighting needs neither a discard instruction nor the
         * effect shader's world position, even with nearby point lights. */
        if (stage >= 3 && !reference && !synth && !blend && pc.flags[2] != 64 &&
            !(mat->flags & (OSK_MAT_EFFECT | OSK_MAT_WATER | OSK_MAT_GLOW)) &&
            (type == OSK_VF_STATIC || type == OSK_VF_STATIC_NM || type == OSK_VF_SKINNED)) {
            if (lighting != NO_LAMPS)
                mode = cut ? LIT_ALPHA_TEST : LIT_PLAIN;
            else if (cut)
                mode = SUN_ALPHA_TEST;
        }
        if (solid_hint && cut && (mat->flags & OSK_MAT_AT_SOLID)) {
            seen_hint++;
            Payload *d = payload(bind->diffuse);
            Resident *im = d ? d->resident : NULL;
            if (im && im->compressed)
                compressed_hint++;
            else if (im && !it->lod && !it->dither_fade && !it->tint[3] && !synth && !blend && !it->bones &&
                     !(mat->flags & (OSK_MAT_TWO_SIDED | OSK_MAT_SHADER_ANIM | OSK_MAT_VERTEX_ALPHA |
                                     OSK_MAT_TREE_ANIM | OSK_MAT_EFFECT_FALLOFF)) &&
                     (mode == SUN_ALPHA_TEST || mode == LIT_ALPHA_TEST)) {
                mode = mode == SUN_ALPHA_TEST ? SUN : LIT_PLAIN;
                pc.scale[3] = -1.f;
                accepted_hint++;
            }
        }
        if (blend) {
            int kind = 3;
            if ((!cut || !(mat->flags & OSK_MAT_WATER)) && pc.flags[2] != 64 && type != PARTICLE &&
                !(mat->flags & (OSK_MAT_PALETTE_ALPHA | OSK_MAT_PALETTE_COLOR | OSK_MAT_GLOW))) {
                kind = mat->flags & OSK_MAT_WATER ? 2 : mat->flags & OSK_MAT_EFFECT ? 1 : 0;
                if (stage >= 5 && !reference)
                    mode = (cut ? BLEND_CUT : BLEND_PLAIN) + 2 * kind + (mode == ADD);
            }
            /* Unlit static effects use greyscale palette lookups. Keep the
             * original blend factors and alpha falloff in all three variants. */
            u32 pal = (mat->flags >> 21) & 3;
            if (stage >= 5 && !reference && pal && !cut && !synth && pc.flags[2] != 64 &&
                (type == OSK_VF_STATIC || type == OSK_VF_STATIC_NM) && (mat->flags & OSK_MAT_EFFECT) &&
                !(mat->flags & OSK_MAT_WATER)) {
                mode = BLEND_PALETTE + 2 * (pal - 1) + (mode == ADD);
                stats.fast_palette++;
            }
            stats.blends[kind]++;
            stats.mixed_cut += cut != 0;
            stats.mixed_synth += synth != 0;
            stats.mixed_glow += !!(mat->flags & OSK_MAT_GLOW);
            stats.mixed_lod += it->lod != 0;
            stats.mixed_palette += !!(mat->flags & (OSK_MAT_PALETTE_ALPHA | OSK_MAT_PALETTE_COLOR));
        }
        int back = stage && !reference && type != OSK_VF_SKINNED && !synth && !blend && !cut && !it->lod &&
                   !(mat->flags & (OSK_MAT_TWO_SIDED | OSK_MAT_EFFECT | OSK_MAT_WATER)) && !mirrored(it->world);
        /* Consecutive identical ranges can share a draw. Keep instance
         * order for plain blended meshes in the sorted translucent pass. Matrices
         * live in this frame's palette buffer. Skinned, masked LOD and effects
         * retain their respective draw order and parameters. */
        if (stage >= 2 && !reference && at && !synth && (!blend || (stage >= 5 && mode >= BLEND_PLAIN)) && !it->lod &&
            it->world && (type == OSK_VF_STATIC || type == OSK_VF_STATIC_NM) &&
            (mode >= BLEND_PALETTE || !(mat->flags & (OSK_MAT_EFFECT | OSK_MAT_GLOW | OSK_MAT_WATER))) &&
            mat->shader_class != OSK_SHADER_SKIN && mat->shader_class != OSK_SHADER_HAIR && !v->world_map &&
            !v->local_map) {
            Buffer *buf = &bones[vk.slot];
            while (*at + 1 < n && bone_tail + 96 <= buf->size) {
                const OskDrawItem *next = items + order[*at + 1];
                if (audit)
                    ga.rejected[0]++;
                if ((solid_hint && cut && pc.scale[3] < 0 && (next->dither_fade || next->tint[3] || next->bones)) ||
                    (seven && (source == 0) != w_cloud_matrix(next->world)) || next->mesh != it->mesh ||
                    next->submesh != it->submesh || next->pass != it->pass || next->lod ||
                    (mode >= BLEND_PALETTE && memcmp(next->tint, it->tint, sizeof it->tint)) || !next->world ||
                    mirrored(it->world) != mirrored(next->world) || classify(v, next, m, sub, mat, synth) != lighting)
                    break;
                if (audit) {
                    ga.rejected[0]--;
                    ga.rejected[1]++;
                }
                u32 off = base + m->index_offset, num = sub->index_count;
                RenderStats prev = stats;
                reduce_mesh(v, next, p, m, mat, &off, &num);
                if (num == sub->index_count)
                    off += sub->index_first * 2;
                if (off != io || num != count) {
                    stats = prev;
                    break;
                }
                if (audit) {
                    ga.rejected[1]--;
                    ga.rejected[2]++;
                }
                if (instances == 1) {
                    pc.flags[1] = bone_tail / 16 + 1;
                    memcpy(buf->map + bone_tail, pc.model, 48);
                    bone_tail += 48;
                }
                float *dst = (float *)(buf->map + bone_tail);
                memcpy(dst, next->world, 48);
                for (int k = 0; k < 3; k++)
                    dst[4 * k + 3] -= v->cam_pos[k];
                bone_tail += 48;
                instances++;
                stats.batched++;
                if (blend)
                    stats.mixed_batch++;
                (*at)++;
            }
        }
        if (trace8 && cut && !blend && !synth && !it->lod && !it->bones && !nr && type != OSK_VF_SKINNED &&
            (u64)(io - base) + count * 2ull <= p->bytes) {
            const u16 *idx = (const void *)(p->data + (io - base));
            int valid = !(io & 1);
            for (u32 i = 0; i < count; i++)
                if (idx[i] >= sub->vertex_count)
                    valid = 0;
            u32 before = touch8;
            if (valid)
                for (u32 j = 0; j < instances; j++) {
                    const float *w = instances == 1
                                         ? pc.model
                                         : (const float *)(bones[vk.slot].map + 16 * (pc.flags[1] - 1) + 48 * j);
                    area8(m, p->data + (offsets[0] - base), idx, count, w);
                }
            Payload *tex8 = payload(bind->diffuse);
            Resident *im = tex8 ? tex8->resident : NULL;
            fprintf(stderr, "area8 pose=%u tex=%u samples=%u tail=%u ref=%u alpha=%.4f flags=%x tris=%u\n", pose8,
                    bind->diffuse, touch8 - before, im ? im->tail_alpha : 0, mat->alpha_ref, pc.bias[3], mat->flags,
                    count * instances / 3);
        }
        /* draw_block folds scale and bias into pc.model. Test the original
         * camera-relative transform before that fold, exactly once. */
        if (section8 && p->sections && !nr && instances == 1 && it->world && !it->lod && !it->bones && !synth &&
            !blend && !v->local_map && !v->world_map && at && narrow &&
            !(sub->flags & (OSK_SUBMESH_BILLBOARD | OSK_SUBMESH_ANIMATED)) &&
            !(mat->flags & (OSK_MAT_TREE_ANIM | OSK_MAT_WATER | OSK_MAT_EFFECT | OSK_MAT_SHADER_ANIM)) &&
            split8(p->sections, lodlevel, it->submesh, pc.model, m, count, runs, &nr))
            return 1;
        if (stage >= 4 && !reference && !synth && instances == 1 && type != OSK_VF_SKINNED &&
            (mode == SUN || mode == SUN_ALPHA_TEST) && !(mat->flags & OSK_MAT_EFFECT_FALLOFF) &&
            draw_block(&pc, v->sun_dir)) {
            mode = mode == SUN ? BLOCK : BLOCK_CUT;
            stats.blocks++;
        }
        if (omit && (u32)omit == source + 1)
            return 1;
        if ((matrix_mode == NO_BLEND && blend) || (matrix_mode == NO_ACTORS && type == OSK_VF_SKINNED) ||
            (matrix_mode == NO_STATICS && !synth && !it->lod && (type == OSK_VF_STATIC || type == OSK_VF_STATIC_NM)) ||
            (matrix_mode == NO_LOD && it->lod))
            return 1;
        if (trace8 || eight) {
            int kind = it->lod                                  ? E_LOD
                       : type == OSK_VF_SKINNED                 ? E_ACTOR
                       : synth || (mat->flags & OSK_MAT_EFFECT) ? E_FX
                                                                : E_STATIC;
            int target = cut && !blend;
            if (trace8) {
                u32 indices = count;
                if (nr) {
                    indices = 0;
                    for (u32 k = 0; k < nr; k++)
                        indices += runs[k].index_count;
                }
                if (target)
                    record8(bind->diffuse, indices * instances);
                fprintf(stderr,
                        "item8 pose=%u kind=%d pass=%d tex=%u mesh=%u sub=%u mat=%u class=%u flags=%x level=%u "
                        "light=%d mode=%d calls=%u inst=%u indices=%u\n",
                        pose8, kind,
                        blend ? 2
                        : cut ? 1
                              : 0,
                        bind->diffuse, it->mesh, it->submesh, sub->material, mat->shader_class, mat->flags, lodlevel,
                        lighting, mode, nr ? nr : 1, instances, indices * instances);
            }
            if (target) {
                if (eight == kind || eight == E_CUT ||
                    (eight >= E_FIRST && eight <= E_THIRD && (u32)(eight - E_FIRST) < nhot8 &&
                     hot8[eight - E_FIRST].texture == bind->diffuse))
                    return 1;
                if (eight == E_COLOR)
                    matrix_mode = NO_TEXTURE;
                if (eight == E_DISCARD)
                    matrix_mode = NO_DISCARD;
            }
        }
        stats.back += back;
        pipes_geometry(type, mode, back);
        if (eight)
            matrix_mode = BASELINE;
    }
    CloudSlot *q = qs + vk.slot;
    int ask = queries && q->pool && q->count < CLOUD_MAX && w_cloud_matrix(it->world);
    if (feedback) {
        ask = ask && instances == 1 && !nr && !v->interior && !v->world_map && !v->local_map && !it->lod &&
              !it->bones && views[0] != white.view && views[1] != white.view;
        if (ask) {
            CloudKey key = {0};
            key.placement = (uintptr_t)it->world;
            key.image[0] = (uintptr_t)views[0];
            key.image[1] = (uintptr_t)views[1];
            key.mesh = it->mesh;
            key.part = it->submesh;
            key.offset = io;
            key.count = count;
            memcpy(key.model, it->world, sizeof key.model);
            memcpy(key.tint, it->tint, 4);
            memcpy(key.uv, pc.uv, sizeof key.uv);
            if (skip7(&key, v->cam_pos, v->view + 8, q))
                return 1;
        }
    }
    pipes_textures(views, clamp);
    pipes_push(&pc);
    vkCmdBindVertexBuffers(vk.cmd[1], 0, streams, streams_buf, offsets);
    vkCmdBindIndexBuffer(vk.cmd[1], index_buf, io, VK_INDEX_TYPE_UINT16);
    if (!nr) {
        runs[0] = (OskMeshLodRange){0, count};
        nr = 1;
    }
    for (u32 i = 0; i < nr; ++i) {
        if (audit) {
            u32 indices = runs[i].index_count * instances;
            bins[source][0]++;
            bins[source][1] += instances;
            bins[source][2] += indices;
            ga.bucket[group].draws++;
            ga.bucket[group].instances += instances;
            ga.bucket[group].indices += indices;
            if (indices > ga.bucket[group].peak) {
                ga.bucket[group].peak = indices;
                ga.bucket[group].mesh = it->mesh;
                ga.bucket[group].material = material;
            }
            if (group == 4) {
                const u16 *idx = (const void *)(p->data + (io - base));
                for (u32 z = 0; z < indices; z++) {
                    u64 at = offsets[0] - base + (u64)idx[z] * m->vertex_stride + 28;
                    if (at + 4 <= p->bytes) {
                        const u8 *w = p->data + at;
                        ga.weights[(w[0] != 0) + (w[1] != 0) + (w[2] != 0) + (w[3] != 0)]++;
                    }
                }
            }
        }

        if (ask && !checking)
            vkCmdBeginQuery(vk.cmd[1], q->pool, q->count, 0);
        vkCmdDrawIndexed(vk.cmd[1], runs[i].index_count, instances, runs[i].index_first, 0, 0);
        if (ask && !checking)
            vkCmdEndQuery(vk.cmd[1], q->pool, q->count++);
        u32 category = m->magic == OSK_TERRAIN_MAGIC ? 0 : it->lod ? 1 : m->vertex_format == OSK_VF_SKINNED ? 2 : 3;
        stats.category[category] += instances * runs[i].index_count / 3;
        stats.draws++;
        stats.triangles += instances * (runs[i].index_count / 3);
    }
    return 1;
}
void render_start(void) {
    stats = (RenderStats){0};
    bone_tail = fx_tail = 0;
    vk_begin();
    if (queries && !checking)
        query_begin_frame();
    rejected_cloud = accepted_hint = seen_hint = compressed_hint = last_alpha = 0;
    recording = 1;
    pipes_begin();
    if (!white.image) {
        memset(vk.staging.map, 255, 4);
        if (!vk_upload(&white, 1, 1, 1, 0))
            exit(4);
    }
    overlay_begin();
}
static const u8 *probe_hidden;
void render_world(const OskFrameView *v, const OskDrawList *list, u32 fp, u32 fp_count) {

    if (reuse)
        memset(prior_bones, 0, sizeof prior_bones);
    reused = uploaded = 0;
    if (feedback && !checking && (v->interior || v->world_map || v->local_map))
        invalidate7();
    camera(v);
    if ((!v->interior && v->sky_mode != OSK_SKY_NONE) || v->sky_mode == OSK_SKY_INDOORS) {
        pipes_bind(SKY, SOLID);
        vkCmdDraw(vk.cmd[1], 3, 1, 0, 0);
    }
    static u64 keys[2][OSK_SORT_MAX];
    static u16 order[2][OSK_SORT_MAX];
    u32 n = 0;
    for (u32 j = 0; j < list->count && j < OSK_SORT_MAX; j++) {
        if (j >= fp && j - fp < fp_count)
            continue;
        if (probe_hidden && probe_hidden[j])
            continue;
        if (audit && seven && w_cloud_matrix(list->items[j].world))
            emitted_cloud++;
        order[0][n] = j;
        u64 key = list->items[j].sort_key;
        /* Coarse front-to-back depth bins for cutouts. Preserve shader,
         * material and full depth order within each bin. Never move blends. */
        if (ordering && !reference && list->items[j].pass == OSK_PASS_ALPHA_TEST &&
            (key >> 60) == OSK_PASS_ALPHA_TEST) {
            key = eight == E_16    ? cutout_bands(key, 4)
                  : eight == E_32  ? cutout_bands(key, 5)
                  : eight == E_128 ? cutout_bands(key, 7)
                                   : cutout_key(key);
            stats.ordered++;
        }
        if (reorder && !reference && list->items[j].pass == OSK_PASS_OPAQUE && !list->items[j].lod &&
            !list->items[j].bones && (key >> 60) == 0) {
            const OskDrawItem *d = list->items + j;
            key = ((key & 0xfc0000000000000ull) | ((key & 0xfc0000ull) << 30) | ((u64)d->mesh << 16) | d->submesh);
        }
        keys[0][n++] = key;
    }
    int side = n ? osk_sort_keys(keys[0], keys[1], order[0], order[1], n) : 0;
    for (u32 j = 0; j < n; j++)
        if (!draw(v, &list->items[order[side][j]], list->items, order[side], &j, n))
            stats.skipped++;
    if (feedback && !checking && !(tick7 % 120))
        fprintf(stderr, "cloud7 frame=%u asked=%u hidden=%u skipped=%u\n", tick7, answered, hidden, skipped7);
    if (fp_count && fp < list->count) {
        VkClearAttachment clear = {.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .clearValue.depthStencil = {1, 0}};
        VkClearRect rect = {.rect = {{0, 0}, {WIDTH, HEIGHT}}, .layerCount = 1};
        vkCmdClearAttachments(vk.cmd[1], 1, &clear, 1, &rect);
        for (u32 j = fp; j < list->count && j - fp < fp_count; j++)
            if (!draw(v, &list->items[j], NULL, NULL, NULL, 0))
                stats.skipped++;
    }
}
/* The map movie embeds a second camera between its background and pins.
 * Flush earlier 2D commands, draw the actual world inside the movie bounds,
 * then restore the whole panel for the foreground and controls. */
void render_map_inset(const OskAppFrame *frame, const SwfQuad *q) {
    const float k = WIDTH / 960.f;
    int x = (int)fmaxf(0, roundf(q->x[0] * k));
    int y = (int)fmaxf(0, roundf((q->y[0] + 88) * k));
    int right = (int)fminf(WIDTH, roundf(q->x[2] * k));
    int bottom = (int)fminf(HEIGHT, roundf((q->y[2] + 88) * k));
    if (right <= x || bottom <= y)
        return;
    overlay_end();
    pipes_viewport(x, y, right - x, bottom - y);
    render_world(&frame->view, &frame->draws, 0, 0);
    pipes_viewport(0, 0, WIDTH, HEIGHT);
}
static void retire_slot(u32 slot) {
    while (retired[slot]) {
        Resident *r = retired[slot];
        retired[slot] = r->next;
        release(r);
    }
}
const u32 *render_wait(void) {
    const u32 *out = vk_finish();
    if (out) {
        retire_slot(submitted);
        overlay_collect();
    }
    return out;
}
void render_submit(void) {
    overlay_end();
    submitted = vk.slot;
    vk_submit();
    recording = 0;
}
void render_invalidate_clouds(void) {
    if (feedback)
        invalidate7();
}
void render_close(void) {
    overlay_close();
    pipes_close();
    vk_drop_image(&white);
    vk_drop_buffer(&distant);
    vk_drop_buffer(&geometry);
    for (int i = 0; i < FRAME_SLOTS; i++) {
        retire_slot(i);
        vk_drop_buffer(dynamic + i);
        vk_drop_buffer(scene + i);
        vk_drop_buffer(bones + i);
    }
    cache_close();
    query_close();
    vk_close();
}

static double clock_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000. + ts.tv_nsec * 1e-6;
}
static void geometry_trials(const OskAppFrame *f, u32 pose) {
    static const char *label[] = {"base", "ranges", "order", "bones", "short", "lod21", "lod24", "combo"};
    static OskMeshLodCache saved;
    static u32 pixels[WIDTH * HEIGHT];
    saved = history;
    const int old_actor = actor_fix, old_order = reorder, old_reuse = reuse, old_skin = short_skin;
    const float old_px = distant_px;
    int probe = option_on("OSK_OCC_PROBE");
    u8 hidden[OSK_SORT_MAX] = {0};
    if (probe) {
        const f32 *const *world;
        const u32 *mesh;
        u32 n = osk_world_occ_debug(&world, &mesh), matched = 0;
        for (u32 j = 0; j < f->draws.count && j < OSK_SORT_MAX; j++) {
            const OskDrawItem *item = f->draws.items + j;
            for (u32 i = 0; i < n; i++)
                if (world[i] == item->world && mesh[i] == item->mesh && !item->bones && !item->lod) {
                    hidden[j] = 1;
                    matched++;
                    break;
                }
        }
        fprintf(stderr, "probe pose=%u candidates=%u matched=%u\n", pose, n, matched);
    }
    fprintf(stderr, "trial-view pose=%u pos=%.1f,%.1f,%.1f dir=%.5f,%.5f,%.5f pressure=%.3f\n", pose, f->player_pos[0],
            f->player_pos[1], f->player_pos[2], f->view.view[8], f->view.view[9], f->view.view[10], pressure);
    for (int r = -2; r < 16; r++)
        for (int j = 0; j < 8; j++) {
            int k = (r + j * 3 + 8) % 8;
            probe_hidden = probe && k == 7 ? hidden : NULL;
            actor_fix = k == 1 || (!probe && k == 7);
            reorder = k == 2 || (!probe && k == 7);
            reuse = k == 3 || (!probe && k == 7);
            short_skin = k == 4 || (!probe && k == 7);
            distant_px = k == 5 ? 21 : k == 6 ? 24 : 18;
            history = saved;
            double start = clock_ms();
            render_start();
            render_world(&f->view, &f->draws, f->fp_first, f->fp_count);
            double cpu = clock_ms() - start;
            render_submit();
            const u32 *out = render_wait();
            if (!out || !(vk.pass_ms > 0))
                exit(4);
            if (r < 0) {
                if (!k)
                    memcpy(pixels, out, sizeof pixels);
                continue;
            }
            u32 changed = 0;
            for (u32 i = 0; i < WIDTH * HEIGHT; i++)
                changed += !!((out[i] ^ pixels[i]) & 0xffffffu);
            fprintf(stderr,
                    "trial pose=%u round=%d mode=%s gpu=%.5f cpu=%.5f draws=%u tris=%u skin=%u bytes=%u reuse=%u "
                    "miss=%u pixels=%u\n",
                    pose, r, probe_hidden ? "occ" : label[k], vk.pass_ms, cpu, stats.draws, stats.triangles,
                    stats.skinned, uploaded, reused, stats.misses, changed);
        }
    history = saved;
    probe_hidden = NULL;
    actor_fix = old_actor;
    reorder = old_order;
    reuse = old_reuse;
    short_skin = old_skin;
    distant_px = old_px;
}
/* Repeat the same immutable draw list without presenting diagnostic frames.
 * Rotate order to distribute thermal and scheduling drift across variants. */
void render_matrix(const OskAppFrame *f, u32 pose) {
    if (option_on("OSK_EIGHT")) {
        const int section_test = option_on("OSK_SECTIONS");
        static const char *cuts[] = {"base", "whole", "s256", "s512", "s1024", "extra", "measure", "repeat"};
        const int pose_test = option_on("OSK_POSED");
        static const char *skin_modes[] = {"base", "side", "posed", "large", "medium", "joint", "all", "repeat"};
        const int ext_test = option_on("OSK_EXTENTS");
        static const char *ranges[] = {"base", "trees", "cutnear", "near", "cutfar", "far", "combo", "repeat"};
        const int modes8 = section_test || ext_test ? 8 : E_COUNT;
        static const char *labels[E_COUNT] = {"base", "static", "actor", "lod",  "fx",   "cut",  "color", "discard",
                                              "half", "b16",    "b32",   "b128", "hot1", "hot2", "hot3",  "repeat"};
        static OskMeshLodCache snap;
        static u32 rgb[WIDTH * HEIGHT];
        snap = history;
        pose8 = pose;
        nhot8 = 0;
        fprintf(stderr, "view8 pose=%u pos=%.1f,%.1f,%.1f dir=%.5f,%.5f,%.5f pressure=%.3f depth=%d live=%u\n", pose,
                f->player_pos[0], f->player_pos[1], f->player_pos[2], f->view.view[8], f->view.view[9],
                f->view.view[10], pressure, osk_world_occ_neon_active(), assets.live);
        for (int r = -3; r < 16; r++)
            for (int j = 0; j < (r == -3 ? 1 : modes8); j++) {
                trace8 = r == -3;
                int k = trace8 ? 0 : (r + j * 5 + modes8) % modes8;
                eight = section_test || ext_test ? 0 : k;
                bounds8 = ext_test && k != 7 ? k : 0;
                if (pose_test) {
                    skin8 = k == 1 ? 1 : (k == 2 || k == 5 || k == 6) ? 2 : 0;
                    bounds8 = (k >= 3 && k <= 6) ? 3 : 0;
                    min8 = k == 3 ? 1500 : k == 6 ? 0 : 450;
                }
                section8 = section_test && k != 7 ? k : 0;
                inside8 = partial8 = out8 = edge8 = 0;
                history = snap;
                double start8 = clock_ms();
                render_start();
                if (eight == E_HALF)
                    pipes_viewport(0, 0, WIDTH / 2, HEIGHT / 2);
                render_world(&f->view, &f->draws, f->fp_first, f->fp_count);
                double cpu = clock_ms() - start8;
                render_submit();
                const u32 *out = render_wait();
                if (!out || !(vk.pass_ms > 0))
                    exit(4);
                if (trace8) {
                    fprintf(stderr, "areaSum8 pose=%u samples=%u overlap=%u crossed=%u\n", pose, touch8, over8, cross8);
                    qsort(hot8, nhot8, sizeof *hot8, compare8);
                    for (u32 i = 0; i < nhot8 && i < 3; i++)
                        fprintf(stderr, "hot8 pose=%u rank=%u tex=%u indices=%u\n", pose, i + 1, hot8[i].texture,
                                hot8[i].indices);
                }
                if (r < 0) {
                    if (!k)
                        memcpy(rgb, out, sizeof rgb);
                    continue;
                }
                if (section_test && r == 0 && k == 6)
                    fprintf(stderr, "segments pose=%u full=%u partial=%u out=%u edgeTris=%u\n", pose, inside8, partial8,
                            out8, edge8);
                u32 diff = 0;
                for (u32 i = 0; i < WIDTH * HEIGHT; i++)
                    diff += !!((out[i] ^ rgb[i]) & 0xffffffu);
                fprintf(stderr, "eight pose=%u round=%d mode=%s gpu=%.5f cpu=%.5f draws=%u tris=%u pixels=%u miss=%u\n",
                        pose, r,
                        pose_test      ? skin_modes[k]
                        : ext_test     ? ranges[k]
                        : section_test ? cuts[k]
                                       : labels[eight],
                        vk.pass_ms, cpu, stats.draws, stats.triangles, diff, stats.misses);
            }
        min8 = 0;
        skin8 = bounds8 = section8 = eight = trace8 = 0;
        history = snap;
        return;
    }
    if (option_on("OSK_TRIAL7")) {
        int depth_trial = option_on("OSK_DEPTH_TRIAL");
        static const char *cuts[] = {"base", "box", "rigid", "depth", "combo", "repeat"};
        static const char *labels[] = {"base", "box", "hint", "query", "both", "repeat"};
        static OskMeshLodCache prior;
        static u32 rgb[WIDTH * HEIGHT];
        prior = history;
        const OskResStats *rs = osk_res_stats();
        fprintf(stderr, "audit7 pose=%u matches=%u materials=%u stale=%u dir=%.4f,%.4f,%.4f pressure=%.3f\n", pose,
                rs->at_solid_meshes, rs->at_solid_materials, rs->at_solid_stale, f->view.view[8], f->view.view[9],
                f->view.view[10], pressure);
        for (int r = -2; r < 12; r++)
            for (int j = 0; j < 6; j++) {
                int k = (j * 5 + r + 6) % 6;
                box = k == 1 || k == 3 || k == 4;
                solid_hint = !depth_trial && (k == 2 || k == 4);
                queries = !depth_trial && k == 3;
                depth7 = depth_trial && (k == 3 || k == 4);
                rigid7 = depth_trial && (k == 2 || k == 4);
                history = prior;
                double t = clock_ms();
                render_start();
                render_world(&f->view, &f->draws, f->fp_first, f->fp_count);
                double cpu = clock_ms() - t;
                render_submit();
                const u32 *out = render_wait();
                if (!out || !(vk.pass_ms > 0))
                    exit(4);
                if (r < 0) {
                    if (k == 0)
                        memcpy(rgb, out, sizeof rgb);
                    continue;
                }
                u32 diff = 0;
                for (u32 i = 0; i < WIDTH * HEIGHT; i++)
                    diff += !!((rgb[i] ^ out[i]) & 0xffffffu);
                fprintf(stderr,
                        "test7 pose=%u round=%d mode=%s gpu=%.5f cpu=%.5f draws=%u tris=%u miss=%u pixels=%u "
                        "rejected=%u hints=%u compressed=%u used=%u tail=%u answered=%u hidden=%u\n",
                        pose, r, depth_trial ? cuts[k] : labels[k], vk.pass_ms, cpu, stats.draws, stats.triangles,
                        stats.misses, diff, rejected_cloud, seen_hint, compressed_hint, accepted_hint, last_alpha,
                        queries ? answered : 0, queries ? hidden : 0);
            }
        history = prior;
        rigid7 = depth7 = box = solid_hint = queries = 0;
        return;
    }
    if (option_on("OSK_TRIAL6")) {
        geometry_trials(f, pose);
        return;
    }
    static const char *names[MATRIX_COUNT] = {"base",    "flat", "discard", "texture", "lights", "actors",
                                              "statics", "lod",  "terrain", "blend",   "half"};
    static OskMeshLodCache frozen;
    frozen = history;
    fprintf(stderr, "pose=%u list=%u pressure=%.3f pos=%.1f,%.1f,%.1f\n", pose, f->draws.count, pressure,
            f->player_pos[0], f->player_pos[1], f->player_pos[2]);
    static const char *classes[] = {"base", "cloud", "palette", "blend", "cut", "solid", "repeat"};
    int modes = seven ? 7 : MATRIX_COUNT;
    for (int round = -2; round < MATRIX_COUNT; round++) {
        for (int j = 0; j < modes; j++) {
            matrix_mode = (j * 7 + round + MATRIX_COUNT) % MATRIX_COUNT;
            if (seven) {
                omit = (j * 3 + round + modes) % modes;
                matrix_mode = BASELINE;
            }
            audit = !omit && matrix_mode == BASELINE && round == 0;
            if (audit) {
                memset(bins, 0, sizeof bins);
                hints = emitted_cloud = 0;
            }
            double begin = clock_ms();
            if (audit)
                memset(&ga, 0, sizeof ga);
            history = frozen;
            render_start();
            if (matrix_mode == HALF_VIEW)
                pipes_viewport(0, 0, WIDTH / 2, HEIGHT / 2);
            render_world(&f->view, &f->draws, f->fp_first, f->fp_count);
            double recorded = clock_ms() - begin;
            render_submit();
            if (!render_wait() || !(vk.pass_ms > 0)) {
                fprintf(stderr, "matrix missing GPU timestamp\n");
                exit(4);
            }
            if (audit) {
                fprintf(stderr,
                        "geometry pose=%u view=%.5f,%.5f,%.5f empty=%u equal=%u large=%u base=%u smaller=%u bytes=%u "
                        "duplicate=%u palettes=%u weights=%u,%u,%u,%u,%u breaks=%u,%u merged=%u\n",
                        pose, f->view.view[8], f->view.view[9], f->view.view[10], ga.empty, ga.equal, ga.large,
                        ga.original, ga.smaller, ga.bone_bytes, ga.duplicate, ga.n, ga.weights[0], ga.weights[1],
                        ga.weights[2], ga.weights[3], ga.weights[4], ga.rejected[0], ga.rejected[1], ga.rejected[2]);
                for (int g = 0; g < 7; g++)
                    fprintf(stderr, "bucket pose=%u group=%d draws=%u instances=%u indices=%u peak=%u id=%u/%u\n", pose,
                            g, ga.bucket[g].draws, ga.bucket[g].instances, ga.bucket[g].indices, ga.bucket[g].peak,
                            ga.bucket[g].mesh, ga.bucket[g].material);
                if (seven)
                    for (int b = 0; b < 5; b++)
                        fprintf(stderr, "source pose=%u kind=%s calls=%u instances=%u indices=%u hints=%u clouds=%u\n",
                                pose, classes[b + 1], bins[b][0], bins[b][1], bins[b][2], hints, emitted_cloud);
                audit = 0;
            }
            if (seven && round >= 0)
                fprintf(stderr, "seven pose=%u round=%d mode=%s gpu=%.5f cpu=%.5f draws=%u tris=%u miss=%u\n", pose,
                        round, classes[omit], vk.pass_ms, recorded, stats.draws, stats.triangles, stats.misses);
            else if (round >= 0)
                fprintf(stderr, "matrix pose=%u round=%d mode=%s gpu=%.5f draws=%u tris=%u misses=%u\n", pose, round,
                        names[matrix_mode], vk.pass_ms, stats.draws, stats.triangles, stats.misses);
        }
    }
    omit = 0;
    matrix_mode = BASELINE;
    history = frozen;
}

/* Diagnostic only. Reuse a single simulation step for two world passes, with
 * no HUD, present or capture between them. The caller drains the GPU before
 * this test. Neither image leaves memory. */
void render_verify(const OskAppFrame *f, u32 frame) {
    static u32 first[WIDTH * HEIGHT], second[WIDTH * HEIGHT];
    int saved = reference, saved_stage = stage, saved_reuse = reuse;
    static OskMeshLodCache prior;
    prior = history;
    int was_bounds = bounds8, was_skin = skin8;
    int was_depth = depth7, was_rigid = rigid7;
    int was_feedback = feedback, was_queries = queries;
    checking = 1;
    u32 original_draws = 0;
    for (int i = 0; i < 2; i++) {
        /* check5 isolates the blend shaders. Keep earlier culling, ordering
         * and LOD decisions identical in both passes. */
        history = prior;
        if (saved_stage == 8) {
            bounds8 = i ? was_bounds : 0;
            skin8 = i ? was_skin : 0;
        } else if (saved_stage == 7) {
            box = i;
            depth7 = i && was_depth;
            rigid7 = i && was_rigid;
            feedback = i && was_feedback;
            queries = i && was_queries;
        } else if (saved_stage == 6)
            reuse = i;
        else if (saved_stage == 5)
            stage = 4 + i;
        else
            reference = !i;
        render_start();
        render_world(&f->view, &f->draws, f->fp_first, f->fp_count);
        render_submit();
        const u32 *pixels = render_wait();
        if (!pixels)
            exit(4);
        memcpy(i ? second : first, pixels, sizeof first);
        if (!i)
            original_draws = stats.draws;
    }
    if (saved_stage == 5)
        fprintf(stderr, "palette fast=%u merged=%u\n", stats.fast_palette, stats.mixed_batch);
    bounds8 = was_bounds;
    skin8 = was_skin;
    stage = saved_stage;
    reuse = saved_reuse;
    checking = 0;
    feedback = was_feedback;
    queries = was_queries;
    history = prior;
    reference = saved;
    u32 changed = 0, above_one = 0;
    int largest = 0;
    for (u32 i = 0; i < WIDTH * HEIGHT; i++) {
        if (!((first[i] ^ second[i]) & 0xffffffu))
            continue;
        int worst = 0;
        for (int j = 0; j < 24; j += 8) {
            int a = (first[i] >> j) & 255, b = (second[i] >> j) & 255;
            if (abs(a - b) > worst)
                worst = abs(a - b);
        }
        changed++;
        above_one += worst > 1;
        if (worst > largest)
            largest = worst;
    }
    fprintf(stderr, "verify f=%u draws=%u->%u sun=%u changed=%u above_one=%u max_delta=%d\n", frame, original_draws,
            stats.draws, stats.sun_only, changed, above_one, largest);
}
