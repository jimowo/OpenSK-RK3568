/* Portable, bounded BC decoder for devices without S3TC. Source layout follows
 * tools/oskc/texture.cpp: rectangular Morton tiles, Y in the even bits. */
#include "texture.h"
#include <string.h>

static u32 spread(u32 v) {
    v = (v | (v << 8)) & 0x00ff00ff;
    v = (v | (v << 4)) & 0x0f0f0f0f;
    v = (v | (v << 2)) & 0x33333333;
    return (v | (v << 1)) & 0x55555555;
}
static u32 morton(u32 x, u32 y, u32 w, u32 h) {
    u32 m = w < h ? w : h;
    return ((w > h ? x : y) & ~(m - 1)) * m + (spread(x & (m - 1)) << 1) + spread(y & (m - 1));
}
static u32 rgb(u32 v) {
    u32 r = v >> 11, g = (v >> 5) & 63, b = v & 31;
    return (r * 255 / 31) | ((g * 255 / 63) << 8) | ((b * 255 / 31) << 16) | 0xff000000u;
}
static u32 mix(u32 a, u32 b, u32 wa, u32 wb) {
    u32 c = 0xff000000u;
    for (int j = 0; j < 24; j += 8)
        c |= (((a >> j & 255) * wa + (b >> j & 255) * wb) / (wa + wb)) << j;
    return c;
}
static void channel(u32 *out, const u8 *src, int shift) {
    u32 a[8] = {src[0], src[1], 0, 0, 0, 0, 0, 255};
    int n = a[0] > a[1] ? 7 : 5;
    for (int i = 1; i < n; ++i)
        a[i + 1] = (a[0] * (n - i) + a[1] * i) / n;
    u64 code;
    memcpy(&code, src, 8);
    code >>= 16;
    for (int i = 0; i < 16; ++i, code >>= 3)
        out[i] = (out[i] & ~(255u << shift)) | (a[code & 7] << shift);
}
static void block(u32 *out, const u8 *src, u32 fmt) {
    if (fmt == OSK_TEX_UBC4 || fmt == OSK_TEX_UBC5) {
        memset(out, 255, 64);
        channel(out, src, fmt == OSK_TEX_UBC4 ? 24 : 0);
        if (fmt == OSK_TEX_UBC5)
            channel(out, src + 8, 8);
        return;
    }
    const u8 *p = src + (fmt == OSK_TEX_UBC1 ? 0 : 8);
    u32 l = p[0] + 256u * p[1], r = p[2] + 256u * p[3];
    u32 c[4] = {rgb(l), rgb(r)};
    if (l > r || fmt != OSK_TEX_UBC1) {
        c[2] = mix(c[0], c[1], 2, 1);
        c[3] = mix(c[0], c[1], 1, 2);
    } else
        c[2] = mix(c[0], c[1], 1, 1);
    u32 code;
    memcpy(&code, p + 4, 4);
    for (int i = 0; i < 16; ++i, code >>= 2) {
        out[i] = c[code & 3];
        if (fmt == OSK_TEX_UBC2)
            out[i] = (out[i] & 0xffffffu) | (((src[i / 2] >> (4 * (i & 1))) & 15u) * 17u << 24);
    }
    if (fmt == OSK_TEX_UBC3)
        channel(out, src, 24);
}
int pixels_decode(u32 *dst, const u8 *src, size_t bytes, u32 w, u32 h, u32 fmt, int swizzled) {
    static const u8 sizes[] = {0, 8, 16, 16, 8, 16, 4, 2, 1};
    if (!w || !h || w > 4096 || h > 4096 || !fmt || fmt >= sizeof sizes)
        return 0;
    const u32 unit = sizes[fmt], bc = fmt <= OSK_TEX_UBC5;
    const u32 bw = bc ? (w + 3) / 4 : w, bh = bc ? (h + 3) / 4 : h;
    if ((size_t)bw * bh * unit > bytes || (swizzled && ((bw & (bw - 1)) || (bh & (bh - 1)))))
        return 0;
    if (!swizzled && fmt == OSK_TEX_RGBA8) {
        memcpy(dst, src, w * h * 4);
        return 1;
    }
    for (u32 y = 0; y < bh; ++y)
        for (u32 x = 0; x < bw; ++x) {
            const u8 *p = src + unit * (swizzled ? morton(x, y, bw, bh) : y * bw + x);
            if (bc) {
                u32 buf[16];
                block(buf, p, fmt);
                u32 dx = x * 4, dy = y * 4, n = w - dx < 4 ? w - dx : 4;
                for (u32 k = 0; k < 4 && dy + k < h; ++k)
                    memcpy(dst + (dy + k) * w + dx, buf + k * 4, n * 4);
            } else if (fmt == OSK_TEX_RGBA8)
                memcpy(dst + y * w + x, p, 4);
            else
                dst[y * w + x] = fmt == OSK_TEX_L8 ? 0xff000000u + *p * 0x010101u : rgb(p[0] + 256u * p[1]);
        }
    return 1;
}
