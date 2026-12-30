#include "cloud.h"
#include "visibility.h"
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
    CloudHistory h = {.asked = 12, .epoch = 3};
    cloud_answer(&h, 2, 1);
    assert(!h.zeros);
    cloud_answer(&h, 3, 1);
    assert(!cloud_skip(&h, 13, 0));
    cloud_answer(&h, 3, 1);
    assert(cloud_skip(&h, 15, 0) && !cloud_skip(&h, 16, 0));
    for (int i = 0; i < 8; i++)
        cloud_answer(&h, 3, 1);
    assert(cloud_skip(&h, 27, 1) && !cloud_skip(&h, 28, 1));
    cloud_answer(&h, 3, 0);
    assert(!cloud_skip(&h, 13, 1));
    const float zero[3] = {0}, turn[3] = {.02f, 0, 0}, jump[3] = {65, 0, 0};
    assert(changed_view(&h, jump, zero) && changed_view(&h, zero, turn));
    assert(!changed_view(&h, zero, zero));
    puts("cloud OK");
}
