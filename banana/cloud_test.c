#include "cloud.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    const float planes[6][4] = {{1, 0, 0, 100}, {-1, 0, 0, 100}, {0, 1, 0, 100}, {0, -1, 0, 100}};
    float model[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    float lo[3] = {-20, -10, -4}, hi[3] = {20, 10, 4};
    assert(!cloud_outside(planes, model, lo, hi));
    model[3] = 128;
    assert(!cloud_outside(planes, model, lo, hi));
    model[3] = 129;
    assert(cloud_outside(planes, model, lo, hi));
    model[0] = -2;
    assert(!cloud_outside(planes, model, lo, hi));
    model[0] = model[5] = 0;
    model[1] = 1;
    model[4] = -1;
    assert(cloud_outside(planes, model, lo, hi));
    assert(!cloud_outside(planes, model, hi, lo));
    model[3] = 0;
    model[7] = -140;
    assert(cloud_outside(planes, model, lo, hi));
    puts("cloud OK");
}
