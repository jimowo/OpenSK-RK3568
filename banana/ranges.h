#pragma once
#include <osk/mesh.h>
/* Called after osk_actorlod_attach has relocated both kinds of ranges.
 * Require an exact base reference or a slice of the attached index stream. */
enum RangeKind { RANGE_INVALID, RANGE_BASE, RANGE_HIDE, RANGE_REPLACE };
static inline enum RangeKind actor_range(OskMeshLodRange r, const OskSubmesh *s, u32 first, u32 length) {
    if (r.index_count % 3)
        return RANGE_INVALID;
    if (r.index_count && r.index_first == s->index_first && r.index_count == s->index_count)
        return RANGE_BASE;
    if (r.index_first < first || r.index_first - first > length || r.index_count > length - (r.index_first - first))
        return RANGE_INVALID;
    return r.index_count ? RANGE_REPLACE : RANGE_HIDE;
}
static inline int actor_row(const OskMeshLodRange *r, const OskSubmesh *s, u32 count, u32 first, u32 length) {
    for (u32 i = 0; i < count; i++)
        if (actor_range(r[i], s + i, first, length) == RANGE_INVALID)
            return 0;
    return 1;
}
