#pragma once
/* Stitched LOD from the upstream Vita gfx_resource.c under the project MIT license.
 * Keep all 17 samples along each edge. Neighbours may use the full mesh. */
static inline unsigned terrain_indices(u16 *out) {
    u16 *lb = out;
#define TV(vx, vy) ((u16)((vy) * 17u + (vx)))
    /* Inner 6x6 quads of step 2: x,y in {2,4,6,8,10,12} (72 tris) */
    for (u32 x = 2u; x <= 12u; x += 2u)
        for (u32 y = 2u; y <= 12u; y += 2u) {
            u16 a = TV(x, y), b = TV(x + 2u, y), c = TV(x, y + 2u), d = TV(x + 2u, y + 2u);
            *lb++ = a;
            *lb++ = b;
            *lb++ = d;
            *lb++ = a;
            *lb++ = d;
            *lb++ = c;
        }
    /* Bottom & top stitched strips (y=0..2 and y=14..16, x=2..12: 36 tris) */
    for (u32 x = 2u; x <= 12u; x += 2u) {
        *lb++ = TV(x, 0u);
        *lb++ = TV(x + 1u, 0u);
        *lb++ = TV(x, 2u);
        *lb++ = TV(x + 1u, 0u);
        *lb++ = TV(x + 2u, 2u);
        *lb++ = TV(x, 2u);
        *lb++ = TV(x + 1u, 0u);
        *lb++ = TV(x + 2u, 0u);
        *lb++ = TV(x + 2u, 2u);
        *lb++ = TV(x, 14u);
        *lb++ = TV(x + 2u, 14u);
        *lb++ = TV(x + 1u, 16u);
        *lb++ = TV(x, 14u);
        *lb++ = TV(x + 1u, 16u);
        *lb++ = TV(x, 16u);
        *lb++ = TV(x + 2u, 14u);
        *lb++ = TV(x + 2u, 16u);
        *lb++ = TV(x + 1u, 16u);
    }
    /* Left & right stitched strips (x=0..2 and x=14..16, y=2..12: 36 tris) */
    for (u32 y = 2u; y <= 12u; y += 2u) {
        *lb++ = TV(0u, y);
        *lb++ = TV(2u, y);
        *lb++ = TV(0u, y + 1u);
        *lb++ = TV(0u, y + 1u);
        *lb++ = TV(2u, y);
        *lb++ = TV(2u, y + 2u);
        *lb++ = TV(0u, y + 1u);
        *lb++ = TV(2u, y + 2u);
        *lb++ = TV(0u, y + 2u);
        *lb++ = TV(14u, y);
        *lb++ = TV(16u, y);
        *lb++ = TV(16u, y + 1u);
        *lb++ = TV(14u, y);
        *lb++ = TV(16u, y + 1u);
        *lb++ = TV(14u, y + 2u);
        *lb++ = TV(14u, y + 2u);
        *lb++ = TV(16u, y + 1u);
        *lb++ = TV(16u, y + 2u);
    }
    /* 4 stitched corners (4 tris each = 16 tris, all CCW from +Z) */
    *lb++ = TV(0u, 0u);
    *lb++ = TV(1u, 0u);
    *lb++ = TV(2u, 2u);
    *lb++ = TV(1u, 0u);
    *lb++ = TV(2u, 0u);
    *lb++ = TV(2u, 2u);
    *lb++ = TV(0u, 1u);
    *lb++ = TV(0u, 0u);
    *lb++ = TV(2u, 2u);
    *lb++ = TV(0u, 2u);
    *lb++ = TV(0u, 1u);
    *lb++ = TV(2u, 2u);

    *lb++ = TV(14u, 0u);
    *lb++ = TV(15u, 0u);
    *lb++ = TV(14u, 2u);
    *lb++ = TV(15u, 0u);
    *lb++ = TV(16u, 0u);
    *lb++ = TV(14u, 2u);
    *lb++ = TV(16u, 0u);
    *lb++ = TV(16u, 1u);
    *lb++ = TV(14u, 2u);
    *lb++ = TV(16u, 1u);
    *lb++ = TV(16u, 2u);
    *lb++ = TV(14u, 2u);

    *lb++ = TV(16u, 14u);
    *lb++ = TV(16u, 15u);
    *lb++ = TV(14u, 14u);
    *lb++ = TV(16u, 15u);
    *lb++ = TV(16u, 16u);
    *lb++ = TV(14u, 14u);
    *lb++ = TV(16u, 16u);
    *lb++ = TV(15u, 16u);
    *lb++ = TV(14u, 14u);
    *lb++ = TV(15u, 16u);
    *lb++ = TV(14u, 16u);
    *lb++ = TV(14u, 14u);

    *lb++ = TV(2u, 16u);
    *lb++ = TV(1u, 16u);
    *lb++ = TV(2u, 14u);
    *lb++ = TV(1u, 16u);
    *lb++ = TV(0u, 16u);
    *lb++ = TV(2u, 14u);
    *lb++ = TV(0u, 16u);
    *lb++ = TV(0u, 15u);
    *lb++ = TV(2u, 14u);
    *lb++ = TV(0u, 15u);
    *lb++ = TV(0u, 14u);
    *lb++ = TV(2u, 14u);
#undef TV
    return (unsigned)(lb - out);
}
