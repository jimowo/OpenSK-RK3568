#pragma once
#include "block_key.h"
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct CacheEntry {
    u64 key, offset, size;
} CacheEntry;
static struct {
    const u8 *map;
    size_t size;
    const CacheEntry *index;
    u32 n, hits;
    u64 bytes;
} astc;

static void cache_open(void) {
    int fd = open("data/world.astc", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;
    struct stat st;
    struct {
        char magic[4];
        u32 n;
        u64 offset;
    } head;
    if (!fstat(fd, &st) && read(fd, &head, sizeof head) == sizeof head && !memcmp(head.magic, "BA01", 4) &&
        head.offset >= 16 && !(head.offset % 16) && head.offset <= (u64)st.st_size &&
        (u64)st.st_size - head.offset == sizeof(CacheEntry) * (u64)head.n) {
        void *base = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (base != MAP_FAILED) {
            astc.map = base;
            astc.size = st.st_size;
            astc.n = head.n;
            astc.index = (const CacheEntry *)(astc.map + head.offset);
            fprintf(stderr, "ASTC mapped %u mip levels\n", astc.n);
        }
    }
    close(fd);
}
static void cache_close(void) {
    if (astc.map) {
        fprintf(stderr, "ASTC uploaded %u textures, %llu bytes\n", astc.hits, (unsigned long long)astc.bytes);
        munmap((void *)astc.map, astc.size);
    }
}
static const u8 *cache_find(u64 k, u32 size) {
    u32 lo = 0, hi = astc.n;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        const CacheEntry *e = astc.index + mid;
        if (e->key == k) {
            if (size > astc.size || e->size != size || e->offset > astc.size - size)
                return NULL;
            return astc.map + e->offset;
        }
        if (e->key < k)
            lo = mid + 1;
        else
            hi = mid;
    }
    return NULL;
}
/* All levels must match the local source. A stale or partial cache falls
 * through to the existing RGBA decoder without changing any descriptors. */
static u32 cached_levels(const Payload *p, const OskTextureHeader *t, u32 first, u32 start) {
    if (!astc.map || !t->format || t->format > 3 || t->layout > 1 || t->flags & 3 || t->tex_class == 1 ||
        t->tex_class == 6 || t->tex_class == 7)
        return 0;
    u32 end = start;
    for (u32 i = first; i < t->mip_count; i++) {
        u32 w = dim(t->width, i), h = dim(t->height, i);
        if (w > 512 || h > 512)
            return 0;
        u32 size = ((w + 3) / 4) * ((h + 3) / 4) * 16;
        u32 raw = t->format == 1 ? size / 2 : size;
        u64 off = (u64)t->data_offset + t->mip_offset[i] - t->mip_offset[p->first_mip];
        if (off >= p->bytes || raw > p->bytes - off || end + size > vk.staging.size)
            return 0;
        const u8 *data = cache_find(mip_key(p->data + off, raw, w, h, t->format, t->layout), size);
        if (!data)
            return 0;
        memcpy(vk.staging.map + end, data, size);
        end += size;
        if (w == 1 && h == 1)
            return i - first + 1;
    }
    return t->mip_count - first;
}
