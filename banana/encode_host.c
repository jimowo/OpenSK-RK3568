#include "block_key.h"
#include "texture.h"
__declspec(dllexport) uint64_t decode_level(void *rgba, const void *src, size_t bytes, unsigned w, unsigned h,
                                            unsigned fmt, unsigned layout) {
    if (!pixels_decode(rgba, src, bytes, w, h, fmt, layout == 0))
        return 0;
    return mip_key(src, bytes, w, h, fmt, layout);
}
