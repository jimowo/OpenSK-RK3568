#pragma once
#include "vk.h"
/* Diagnostic only. Query complete cloud draws, including all instances.
 * Consume only available answers from the previous use of this slot. */
enum { CLOUD_MAX = 512 };
typedef struct {
    VkQueryPool pool;
    u32 count;
} CloudSlot;
static CloudSlot qs[FRAME_SLOTS];
static u32 answered, hidden;
static void query_begin_frame(void) {
    CloudSlot *s = qs + vk.slot;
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
static void query_close(void) {
    for (int i = 0; i < FRAME_SLOTS; i++)
        if (qs[i].pool) {
            vkDestroyQueryPool(vk.device, qs[i].pool, NULL);
            qs[i] = (CloudSlot){0};
        }
}
