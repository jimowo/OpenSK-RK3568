#pragma once
#include <stdint.h>
#include <string.h>
/* Cache lookup only. Both the host and the target are little-endian. */
static inline uint64_t mip_key(const void *data, size_t bytes, unsigned w, unsigned h, unsigned fmt, unsigned layout) {
    const unsigned char *p = data;
    uint64_t k = 14695981039346656037ull ^ ((uint64_t)w << 32) ^ ((uint64_t)h << 16) ^ (fmt << 8) ^ layout;
    for (size_t i = 0; i + 8 <= bytes; i += 8) {
        uint64_t x;
        memcpy(&x, p + i, 8);
        k = (k ^ x) * 1099511628211ull;
    }
    return k;
}
