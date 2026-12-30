#include "render.h"
#include "pipeline.h"
#include "texture.h"
#include "gfx/glyphs.h"
#include <ctype.h>

extern VkImageView blank(void);
enum { MAX_UI = 4096, MAX_QUADS = 32768 };
typedef struct Picture {
    u32 w, h;
    u32 *rgba;
    u8 *alpha;
    Image image;
    u32 discard;
} Picture;
static Picture images[MAX_UI];
static Buffer vertices[FRAME_SLOTS];
static u32 first, count;
static int current, font;

int ui_image(const SwfImage *im) {
    if (!im || !im->px || !im->w || !im->h || im->w > 4096 || im->h > 4096 || im->fmt > 3)
        return 0;
    int id = 1;
    while (id < MAX_UI && images[id].w)
        id++;
    if (id == MAX_UI)
        return 0;
    const u32 n = im->w * im->h;
    u32 *pixels = malloc(n * 4);
    if (!pixels)
        return 0;
    if (im->fmt == 0)
        memcpy(pixels, im->px, n * 4);
    else if (im->fmt == 1) {
        for (u32 k = 0; k < n; ++k)
            pixels[k] = 0x00ffffffu | ((u32)im->px[k] << 24);
    } else {
        size_t size = ((im->w + 3) / 4) * ((im->h + 3) / 4) * (im->fmt == 2 ? 16 : 8);
        if (!pixels_decode(pixels, im->px, size, im->w, im->h, im->fmt == 2 ? OSK_TEX_UBC3 : OSK_TEX_UBC4, 1)) {
            free(pixels);
            return 0;
        }
    }
    images[id] = (Picture){.w = im->w, .h = im->h, .rgba = pixels};
    return id;
}
/* The lower panel is composed on the CPU after the GPU copy is released. */
int ui_letter_page(const SwfImage *im) {
    int id = ui_image(im);
    if (id > 0) {
        Picture *p = images + id;
        p->alpha = malloc(p->w * p->h);
        if (p->alpha)
            for (u32 i = 0; i < p->w * p->h; i++)
                p->alpha[i] = p->rgba[i] >> 24;
    }
    return id;
}
const u8 *ui_letter_alpha(int id, u32 *w, u32 *h) {
    if (id <= 0 || id >= MAX_UI)
        return NULL;
    *w = images[id].w;
    *h = images[id].h;
    return images[id].alpha;
}
void ui_free(int id) {
    if (id > 0 && id < MAX_UI)
        images[id].discard = vk.frame + 1;
}
static void collect(int all) {
    for (int i = 1; i < MAX_UI; i++) {
        Picture *p = images + i;
        if (p->w && (all || (p->discard && p->discard <= vk.frame))) {
            vk_drop_image(&p->image);
            free(p->rgba);
            free(p->alpha);
            *p = (Picture){0};
        }
    }
}
void overlay_open(void) {
    for (int i = 0; i < FRAME_SLOTS; i++)
        vertices[i] = vk_buffer(MAX_QUADS * 6 * sizeof(UIVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    u8 bitmap[128 * 64] = {0};
    for (unsigned i = 0; i < OSK_ARRAY_COUNT(k_glyphs); i++) {
        int c = (unsigned char)k_glyphs[i].c;
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 5; ++x)
                if (k_glyphs[i].rows[y][x] == '#')
                    bitmap[(c / 16 * 8 + y) * 128 + (c % 16) * 8 + x] = 255;
    }
    font = ui_image(&(SwfImage){128, 64, 1, bitmap});
}
void overlay_begin(void) {
    /* collect only after the previous submission has completed */
    count = first = 0;
    current = -1;
}
static void flush(void) {
    if (first == count)
        return;
    VkImageView view = blank();
    if (current > 0 && current < MAX_UI) {
        Picture *pic = images + current;
        if (pic->rgba) {
            u32 start = OSK_ALIGN_UP(vk.written, 16u), size = pic->w * pic->h * 4;
            if (start + size <= vk.staging.size) {
                memcpy(vk.staging.map + start, pic->rgba, size);
                if (vk_upload(&pic->image, pic->w, pic->h, 1, start)) {
                    free(pic->rgba);
                    pic->rgba = NULL;
                }
            }
        }
        view = pic->image.view;
    }
    if (view) {
        VkDeviceSize off = 0;
        VkImageView list[5] = {view, view, view, view, view};
        pipes_bind(UI, ALPHA);
        pipes_textures(list, 1);
        vkCmdBindVertexBuffers(vk.cmd[1], 0, 1, &vertices[vk.slot].buffer, &off);
        vkCmdDraw(vk.cmd[1], count - first, 1, first, 0);
    }
    first = count;
}
void ui_poly(int image, const SwfQuad *q) {
    if (count >= MAX_QUADS * 6)
        return;
    if (current != image) {
        flush();
        current = image;
    }
    static const u8 idx[] = {0, 1, 2, 0, 2, 3};
    UIVertex *out = (UIVertex *)vertices[vk.slot].map;
    for (int j = 0; j < 6; j++) {
        int k = idx[j];
        out[count++] =
            (UIVertex){q->x[k], q->y[k], k == 0 || k == 3 ? q->u0 : q->u1, k < 2 ? q->v0 : q->v1, q->rgba, q->add};
    }
    stats.quads++;
}
void ui_rect(float x, float y, float w, float h, u32 c) {
    ui_poly(0, &(SwfQuad){.x = {x, x + w, x + w, x}, .y = {y, y, y + h, y + h}, .rgba = c});
}
void overlay_text(void *unused, int x, int y, u32 c, const char *s) {
    for (; *s; s++, x += 12) {
        int ch = toupper((u8)*s);
        if (ch < 33 || ch > 126)
            continue;
        float u = (ch % 16) / 16.f, v = (ch / 16) / 8.f;
        ui_poly(font, &(SwfQuad){.x = {x, x + 12, x + 12, x},
                                 .y = {y, y, y + 16, y + 16},
                                 .u0 = u,
                                 .v0 = v,
                                 .u1 = u + 6.f / 128,
                                 .v1 = v + 8.f / 64,
                                 .rgba = c});
    }
}
void overlay_end(void) {
    flush();
}
void overlay_collect(void) {
    collect(0);
}
void overlay_close(void) {
    collect(1);
    for (int i = 0; i < FRAME_SLOTS; i++)
        vk_drop_buffer(vertices + i);
}
