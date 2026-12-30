#include "ranges.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    OskSubmesh s[2] = {{.index_first = 0, .index_count = 6}, {.index_first = 6, .index_count = 6}};
    OskMeshLodRange r[2] = {{100, 9}, {100, 0}};
    assert(actor_row(r, s, 2, 100, 9));
    assert(actor_range(r[0], s, 100, 9) == RANGE_REPLACE);
    assert(actor_range(r[1], s + 1, 100, 9) == RANGE_HIDE);
    assert(!actor_row(r, s, 2, 100, 8));
    r[0] = (OskMeshLodRange){103, 6};
    assert(actor_range(r[0], s, 100, 9) == RANGE_REPLACE);
    r[0] = (OskMeshLodRange){0, 6};
    assert(actor_range(r[0], s, 100, 9) == RANGE_BASE);
    r[1] = (OskMeshLodRange){0xffffffff, 6};
    assert(!actor_row(r, s, 2, 100, 9));
    r[1] = (OskMeshLodRange){101, 4};
    assert(!actor_row(r, s, 2, 100, 9));
    puts("ranges OK");
}
