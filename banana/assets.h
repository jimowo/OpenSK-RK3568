#pragma once
#include "common/draw.h"
#include "posed.h"
#include <osk/world.h>
#include <osk/skin.h>

typedef struct Payload {
    u32 bytes, first_mip, valid_rows;
    OskMaterialTextures *materials;
    OskMeshCellRange *cells;
    OskGpuTexture (*layers)[5];
    Posed8 *posed;
    Extent8 *bounds;
    struct OskMeshRuns *sections;
    void *resident;
    _Alignas(16) u8 data[];
} Payload;

typedef struct AssetStats {
    u32 meshes, terrain, textures, live, invalid;
    size_t bytes, peak;
} AssetStats;
extern AssetStats assets;
const OskGpuApi *assets_open(void (*release)(Payload *));
Payload *payload(u32 handle);
void assets_close(void);

static inline int fits(const Payload *p, u32 offset, u32 count, u32 stride) {
    return offset <= p->bytes && stride && count <= (p->bytes - offset) / stride;
}
