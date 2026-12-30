/* Exercise the target cache reader with synthetic BC1 data and an in-memory
 * upload buffer. Runs in test-device.ps1's private temporary directory. */
#include "assets.h"
#include <osk/texture.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
static struct {
    struct {
        u8 *map;
        size_t size;
    } staging;
} vk;
static u32 dim(u32 x, u32 n) {
    return (x >> n) ? (x >> n) : 1;
}
#include "astc_cache.h"

int main(void) {
    assert(mkdir("data", 0700) == 0);
    Payload *p = calloc(1, sizeof(*p) + 16);
    assert(p);
    p->bytes = 16;
    OskTextureHeader t = {.format = 1, .width = 4, .height = 4, .mip_count = 2, .mip_offset = {0, 8}};
    u8 block[32] = {1, [16] = 2};
    CacheEntry a = {mip_key(p->data, 8, 4, 4, 1, 0), 16, 16};
    CacheEntry b = {mip_key(p->data + 8, 8, 2, 2, 1, 0), 32, 16};
    CacheEntry sorted[] = {a.key < b.key ? a : b, a.key < b.key ? b : a};
    FILE *f = fopen("data/world.astc", "wb");
    assert(f);
    u32 header[] = {0x31304142, 2, 48, 0};
    assert(fwrite(header, 1, sizeof header, f) == 16);
    assert(fwrite(block, 1, sizeof block, f) == 32);
    assert(fwrite(sorted, sizeof *sorted, 2, f) == 2);
    assert(!fclose(f));
    cache_open();
    assert(!unlink("data/world.astc"));
    assert(!rmdir("data"));
    assert(astc.map && astc.n == 2);
    u8 dest[48] = {0};
    vk.staging.map = dest;
    vk.staging.size = sizeof dest;
    assert(cached_levels(p, &t, 0, 16) == 2 && !memcmp(dest + 16, block, 32));
    assert(!cached_levels(p, &t, 0, 32));
    p->data[8] = 1;
    assert(!cached_levels(p, &t, 0, 0));
    p->data[8] = 0;
    p->bytes = 7;
    assert(!cached_levels(p, &t, 0, 0));
    p->bytes = 8;
    p->first_mip = 1;
    assert(cached_levels(p, &t, 1, 0) == 1 && dest[0] == 2);
    t.flags = 1;
    assert(!cached_levels(p, &t, 1, 0));
    cache_close();
    free(p);
    puts("cache_test OK");
    return 0;
}
