#pragma once
#include "vk.h"
#include "visibility.h"
static CloudHistory history7[VIS_SIZE];
static u32 tick7, skipped7, version7;
static int feedback, checking, rest7;
static void invalidate7(void) {
    memset(history7, 0, sizeof history7);
}
static u32 place7(const CloudKey *key) {
    return ((key->placement >> 4) ^ (key->mesh * 131u) ^ (key->part * 997u)) & (VIS_SIZE - 1);
}
/* Query complete cloud draws, including all instances.
 * Consume only available answers from the previous use of this slot. */
enum { CLOUD_MAX = 512 };
typedef struct {
    VkQueryPool pool;
    u32 count;
    u32 index[CLOUD_MAX], epoch[CLOUD_MAX];
} CloudSlot;
static CloudSlot qs[FRAME_SLOTS];
static u32 answered, hidden;
static void query_begin_frame(void) {
    CloudSlot *s = qs + vk.slot;
    tick7++;
    skipped7 = 0;
    if (!s->pool) {
        VkQueryPoolCreateInfo info = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                                      .queryType = VK_QUERY_TYPE_OCCLUSION,
                                      .queryCount = CLOUD_MAX};
        if (vkCreateQueryPool(vk.device, &info, NULL, &s->pool) != VK_SUCCESS)
            return;
    }
    answered = hidden = 0;
    if (s->count) {
        u32 data[CLOUD_MAX][2] = {0};
        VkResult r = vkGetQueryPoolResults(vk.device, s->pool, 0, s->count, sizeof data, data, sizeof data[0],
                                           VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (feedback)
            for (u32 i = 0; i < s->count; i++)
                cloud_answer(history7 + s->index[i], s->epoch[i],
                             (r == VK_SUCCESS || r == VK_NOT_READY) && data[i][1] && !data[i][0]);
        if (r == VK_SUCCESS || r == VK_NOT_READY)
            for (u32 i = 0; i < s->count; i++)
                if (data[i][1]) {
                    answered++;
                    hidden += data[i][0] == 0;
                }
    }
    s->count = 0;
    vkCmdResetQueryPool(vk.cmd[0], s->pool, 0, CLOUD_MAX);
}
static int skip7(const CloudKey *key, const float *cam, const float *dir, CloudSlot *q) {
    u32 ix = place7(key);
    CloudHistory *h = history7 + ix;
    int fresh = !h->epoch || h->last + 1 != tick7 + (checking ? 1 : 0) || memcmp(&h->key, key, sizeof *key) ||
                changed_view(h, cam, dir);
    if (checking)
        return !fresh && cloud_skip(h, tick7 + 1, rest7);
    if (fresh) {
        *h = (CloudHistory){.key = *key, .epoch = ++version7};
    }
    h->last = tick7;
    if (cloud_skip(h, tick7, rest7)) {
        skipped7++;
        return 1;
    }
    q->index[q->count] = ix;
    q->epoch[q->count] = h->epoch;
    h->asked = tick7;
    memcpy(h->at, cam, sizeof h->at);
    memcpy(h->dir, dir, sizeof h->dir);
    return 0;
}
static void query_close(void) {
    for (int i = 0; i < FRAME_SLOTS; i++)
        if (qs[i].pool) {
            vkDestroyQueryPool(vk.device, qs[i].pool, NULL);
            qs[i] = (CloudSlot){0};
        }
}
