#pragma once
#include <vulkan/vulkan.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "display.h"
#include <osk/types.h>

#define VK_CALL(fn)                                                                                                    \
    do {                                                                                                               \
        VkResult result_ = (fn);                                                                                       \
        if (result_ != VK_SUCCESS) {                                                                                   \
            fprintf(stderr, "%s:%d: %s returned %d\n", __FILE__, __LINE__, #fn, result_);                              \
            exit(4);                                                                                                   \
        }                                                                                                              \
    } while (0)
typedef struct Buffer {
    VkBuffer buffer;
    VkDeviceMemory memory;
    u8 *map;
    u32 size;
} Buffer;

typedef struct Image {
    VkImage image;
    VkImageView view;
    VkDeviceMemory memory;
    u32 heap, node;
} Image;

enum { FRAME_SLOTS = 2 };
typedef struct CommandSlot {
    VkCommandPool pool;
    VkCommandBuffer cmd[2];
    Buffer staging;
} CommandSlot;
typedef struct Renderer {
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkPhysicalDeviceMemoryProperties memory;
    VkDevice device;
    VkQueue queue;
    CommandSlot slots[FRAME_SLOTS];
    VkCommandBuffer *cmd; /* active slot, uploads then graphics */
    VkFence fence;
    VkRenderPass pass;
    VkFramebuffer framebuffer;
    Image color, depth;
    Buffer staging, readback;
    int astc;
    double pass_ms;
    u32 view_epoch;
    u32 written, frame, slot, pending;
} Renderer;
extern Renderer vk;
void vk_open(void);
void vk_close(void);
void vk_begin(void);
void vk_submit(void);
const u32 *vk_finish(void);
Buffer vk_buffer(u32 bytes, VkBufferUsageFlags usage);
void vk_drop_buffer(Buffer *b);
void vk_drop_image(Image *image);
int vk_upload_format(Image *im, u32 w, u32 h, u32 levels, u32 offset, VkFormat format);
int vk_upload(Image *image, u32 w, u32 h, u32 levels, u32 offset);
