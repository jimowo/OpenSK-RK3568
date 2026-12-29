/* Synthetic texture vectors only. Little-endian, same byte order as the RG DS. */
#include "texture.h"
#include "terrain.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    u16 idx[480];
    int area = 0, edges[289][289] = {0};
    assert(terrain_indices(idx) == 480);
    for (int j = 0; j < 480; j += 3) {
        int a = idx[j], b = idx[j + 1], c = idx[j + 2];
        assert(a < 289 && b < 289 && c < 289);
        int twice = (b % 17 - a % 17) * (c / 17 - a / 17) - (c % 17 - a % 17) * (b / 17 - a / 17);
        assert(twice > 0);
        area += twice;
        edges[a][b]++;
        edges[b][c]++;
        edges[c][a]++;
    }
    assert(area == 512);
    int border = 0;
    for (int a = 0; a < 289; a++)
        for (int b = 0; b < 289; b++) {
            if (edges[a][b] && !edges[b][a]) {
                assert(((a % 17 == 0 || a % 17 == 16) && (a - b == 17 || b - a == 17)) ||
                       ((a / 17 == 0 || a / 17 == 16) && a / 17 == b / 17 && (a - b == 1 || b - a == 1)));
                border++;
            }
        }
    assert(border == 64);
    u32 out[20];
    u8 b[16] = {0x00, 0xf8, 0x1f, 0x00, 0xe4}; /* red, blue, two blends */
    assert(pixels_decode(out, b, 8, 4, 4, OSK_TEX_UBC1, 1));
    assert(out[0] == 0xff0000ff && out[1] == 0xffff0000);
    assert(out[2] == 0xff5500aa && out[3] == 0xffaa0055);
    b[0] = b[1] = 0;
    assert(pixels_decode(out, b, 8, 4, 4, OSK_TEX_UBC1, 0));
    assert(out[3] == 0); /* one-bit alpha */
    memset(b, 0, sizeof b);
    b[0] = 0xf3;
    b[8] = 0xe0;
    b[9] = 7;
    assert(pixels_decode(out, b, 16, 4, 4, OSK_TEX_UBC2, 1));
    assert(out[0] == 0x3300ff00 && out[1] == 0xff00ff00);
    b[0] = 255;
    b[1] = 10;
    b[2] = 1 | (2 << 3);
    assert(pixels_decode(out, b, 16, 4, 4, OSK_TEX_UBC3, 0));
    assert(out[0] == 0x0a00ff00 && out[1] == 0xdc00ff00);
    b[0] = 0;
    b[1] = 64;
    b[2] = 6 | (7 << 3);
    assert(pixels_decode(out, b, 8, 2, 1, OSK_TEX_UBC4, 0));
    assert(out[0] == 0x00ffffff && out[1] == 0xffffffff); /* SWF coverage */
    memset(b, 0, sizeof b);
    b[0] = 123;
    b[8] = 74;
    assert(pixels_decode(out, b, 16, 1, 1, OSK_TEX_UBC5, 1));
    assert((out[0] & 65535) == (123 + 74 * 256));
    b[0] = 0x1f;
    b[1] = 0;
    assert(pixels_decode(out, b, 2, 1, 1, OSK_TEX_RGB565, 0));
    assert(out[0] == 0xffff0000);
    for (int i = 0; i < 16; i++)
        b[i] = (u8)i;
    static const u8 wide[] = {0, 2, 4, 6, 1, 3, 5, 7}, tall[] = {0, 2, 1, 3, 4, 6, 5, 7};
    for (int i = 0; i < 2; i++) {
        assert(pixels_decode(out, b, 8, i ? 2 : 4, i ? 4 : 2, OSK_TEX_L8, 1));
        for (int j = 0; j < 8; j++)
            assert((out[j] & 255) == (i ? tall : wide)[j]);
    }
    assert(pixels_decode(out, b, 16, 2, 2, OSK_TEX_RGBA8, 1));
    assert(out[0] == 0x03020100 && out[1] == 0x0b0a0908 && out[2] == 0x07060504);
    memset(out, 0x5a, sizeof out);
    assert(pixels_decode(out, b, 16, 5, 3, OSK_TEX_UBC1, 0));
    assert(out[15] == 0x5a5a5a5a); /* partial block */
    assert(!pixels_decode(out, b, 15, 5, 3, OSK_TEX_UBC1, 0));
    assert(!pixels_decode(out, b, 15, 4, 4, OSK_TEX_UBC3, 0));
    assert(!pixels_decode(out, b, 8, 3, 2, OSK_TEX_L8, 1));
    assert(!pixels_decode(out, b, 8, 0, 2, OSK_TEX_RGBA8, 0));
    assert(!pixels_decode(out, b, 8, 1, 1, OSK_TEX_PVRT2, 0));
    puts("BananaOS texture tests passed");
    return 0;
}
