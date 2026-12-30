#include "extent.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    const s16 p[3][4] = {{3, -9, 20, 0}, {-12, 5, -14, 1}, {22, 3, 5, 2}};
    const float scale[] = {-2, .5f, 0}, bias[] = {1, 2, 10}, invalid[] = {1, NAN, 0};
    Extent8 b;
    assert(extent8(&b, (const u8 *)p, 8, 3, scale, bias));
    assert(b.lo[0] == -47 && b.hi[0] == 29);
    assert(b.lo[1] == -6.5f && b.hi[1] == 8.5f);
    assert(b.lo[2] == 6 && b.hi[2] == 14);
    assert(!extent8(&b, (const u8 *)p, 8, 0, scale, bias));
    assert(!extent8(&b, (const u8 *)p, 5, 3, scale, bias));
    assert(!extent8(&b, (const u8 *)p, 8, 3, invalid, bias));
    puts("extent OK");
}
