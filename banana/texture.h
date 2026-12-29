#pragma once
#include <osk/texture.h>
/* Decode one complete Vita mip. dst points to width*height RGBA8 pixels. */
int pixels_decode(u32 *dst, const u8 *src, size_t bytes, u32 w, u32 h, u32 format, int swizzled);
