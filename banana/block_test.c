#include "block.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    float sun[] = {.2f, -.4f, .65f};
    Params shear = {.model = {1, .02f, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}};
    assert(!draw_block(&shear, sun));
    for (int i = 0; i < 1024; i++) {
        float a = i * .01f, k = .125f + (i % 16) * .25f, c = k * cosf(a), s = k * sinf(a);
        Params p = {
            .model = {c, -s, 0, 32, s, c, 0, -56, 0, 0, k, 9}, .bias = {3, 4, -7}, .scale = {.014f, .02f, .035f}};
        Params orig = p;
        assert(draw_block(&p, sun));
        float obj = 0, world = 0;
        for (int j = 0; j < 3; j++) {
            float x = orig.model[j * 4 + 3], y = p.model[j * 4 + 3];
            for (int l = 0; l < 3; l++) {
                float v = (i * 31 + l * 17) % 60000 - 30000;
                x += orig.model[j * 4 + l] * (v * p.scale[l] + p.bias[l]);
                y += p.model[j * 4 + l] * v;
                world += sun[j] * orig.model[j * 4 + l] * (l + 1) / k;
            }
            obj += p.extra[j] * (j + 1);
            assert(fabsf(x - y) < .002f);
        }
        assert(fabsf(obj - world) < .0001f);
        u64 key = 2ull << 60 | (u64)i << 24 | (u64)i * 137;
        assert(cutout_key(key) >> 60 == 2);
        assert(cutout_key(key) == cutout_bands(key, 6));
        for (unsigned bits = 4; bits <= 7; bits++) {
            u64 x = key | (0x123456789ull << 24);
            u64 sorted = cutout_bands(x, bits);
            assert((sorted >> 60) == 2);
            assert(((sorted >> (24 - bits)) & 0xfffffffffull) == ((x >> 24) & 0xfffffffffull));
            assert((sorted & ((1ull << (24 - bits)) - 1)) == (x & ((1ull << (24 - bits)) - 1)));
        }
        assert(cutout_key(key) < cutout_key((2ull << 60) + (1u << 18)));
    }
    float center[3] = {0};
    for (unsigned mask = 0; mask < 16; mask++) {
        float lamps[5][9] = {0};
        for (int i = 0; i < 4; i++) {
            lamps[i][0] = (mask & (1u << i)) ? 3.f : 3.01f;
            lamps[i][3] = 2.f;
        }
        assert(lamp_mask(center, 1, lamps, 5) == (int)mask);
        assert(lamp_mask(center, 1, lamps, 2) == (int)(mask & 3));
        assert(!lamp_mask(center, 1, lamps, 0));
    }
    puts("block_test OK");
}
