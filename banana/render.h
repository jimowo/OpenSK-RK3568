#pragma once
#include "assets.h"
#include "app/app.h"
#include "swf/swf.h"

void render_open(void);
void render_drop(Payload *p);
void render_start(void);
void render_predict(u32 count);
float render_budget(double work_ms);
void render_world(const OskFrameView *v, const OskDrawList *list, u32 first_person, u32 fp_count);
void render_map_inset(const OskAppFrame *frame, const SwfQuad *q);
void render_matrix(const OskAppFrame *f, u32 pose);
void render_verify(const OskAppFrame *f, u32 frame);
void render_submit(void);
const u32 *render_wait(void);
void render_invalidate_clouds(void);
void render_close(void);
int ui_image(const SwfImage *im);
int ui_letter_page(const SwfImage *im);
const u8 *ui_letter_alpha(int id, u32 *w, u32 *h);
void ui_free(int id);
void ui_poly(int id, const SwfQuad *q);
void ui_rect(float x, float y, float w, float h, u32 color);
void overlay_text(void *unused, int x, int y, u32 color, const char *text);
typedef struct RenderStats {
    u32 draws, triangles, skinned, particles, land, textures, skipped, quads, misses, culled, sun_only, lod, actor_lod,
        back, saved, terrain_lod, batched, blocks, subsets, ordered;
    u32 category[4], blends[4], mixed_cut, mixed_synth, mixed_glow, mixed_lod, mixed_palette, mixed_batch, fast_palette;
} RenderStats;
extern RenderStats stats;
