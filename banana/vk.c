/* Native offscreen Vulkan. One frame may execute during the recording of the
 * next one. Both use the same render target, with a fence between submissions. */
#include "options.h"
#include "vk.h"
#include <unistd.h>
#include "gfx/gfx_alloc.h"
Renderer vk;
static VkQueryPool timing;
static u64 tick_mask;
static double tick_ms;
static void probe(u32 family_bits, float ns) {
    VkPhysicalDeviceExternalImageFormatInfo ext = {.sType =
                                                       VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
                                                   .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
    VkPhysicalDeviceImageFormatInfo2 info = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
                                             .pNext = &ext,
                                             .format = VK_FORMAT_R8G8B8A8_UNORM,
                                             .type = VK_IMAGE_TYPE_2D,
                                             .tiling = VK_IMAGE_TILING_LINEAR,
                                             .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
    VkExternalImageFormatProperties external = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkImageFormatProperties2 out = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &external};
    VkResult result = vkGetPhysicalDeviceImageFormatProperties2(vk.gpu, &info, &out);
    fprintf(stderr, "probe timestamp_bits=%u period_ns=%g linear_dma_result=%d importable=%d\n", family_bits, ns,
            result,
            result == VK_SUCCESS && !!(external.externalMemoryProperties.externalMemoryFeatures &
                                       VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT));
    if (!family_bits || !option_on("OSK_PROFILE_GPU"))
        return;
    tick_mask = UINT64_MAX >> (64 - family_bits);
    tick_ms = ns * 1e-6;
    VkQueryPoolCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 4};
    if (vkCreateQueryPool(vk.device, &ci, NULL, &timing) != VK_SUCCESS)
        timing = VK_NULL_HANDLE;
}
static void results(void) {
    vk.pass_ms = -1;
    u64 t[4];
    if (!timing ||
        vkGetQueryPoolResults(vk.device, timing, 0, 4, sizeof t, t, sizeof *t, VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        return;
    vk.pass_ms = ((t[2] - t[1]) & tick_mask) * tick_ms;
    static double sum[3];
    static unsigned samples;
    for (int i = 0; i < 3; i++)
        sum[i] += ((t[i + 1] - t[i]) & tick_mask) * tick_ms;
    if (++samples == 120) {
        fprintf(stderr, "gpu_ms upload=%.3f render=%.3f copy=%.3f\n", sum[0] / samples, sum[1] / samples,
                sum[2] / samples);
        memset(sum, 0, sizeof sum);
        samples = 0;
    }
}

enum { MB = 1024 * 1024, BLOCK = 16 * MB, NHEAP = 24, NODES = 4096 };
typedef struct Heap {
    GfxRange range;
    GfxRangeNode nodes[NODES];
    VkDeviceMemory mem;
    u32 type;
} Heap;
static Heap heap[NHEAP];
static u32 memtype(u32 mask, VkMemoryPropertyFlags flags) {
    for (u32 i = 0; i < vk.memory.memoryTypeCount; i++)
        if ((mask & (1u << i)) && (vk.memory.memoryTypes[i].propertyFlags & flags) == flags)
            return i;
    fprintf(stderr, "no compatible Vulkan memory %x for %x\n", flags, mask);
    exit(4);
}
static VkDeviceMemory newmem(u32 type, VkDeviceSize size) {
    VkMemoryAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = size, .memoryTypeIndex = type};
    VkDeviceMemory m;
    VK_CALL(vkAllocateMemory(vk.device, &alloc, NULL, &m));
    return m;
}
Buffer vk_buffer(u32 bytes, VkBufferUsageFlags usage) {
    Buffer b = {.size = bytes};
    VkBufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes, .usage = usage};
    VK_CALL(vkCreateBuffer(vk.device, &ci, NULL, &b.buffer));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk.device, b.buffer, &req);
    u32 type = memtype(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    b.memory = newmem(type, req.size);
    VK_CALL(vkBindBufferMemory(vk.device, b.buffer, b.memory, 0));
    VK_CALL(vkMapMemory(vk.device, b.memory, 0, req.size, 0, (void **)&b.map));
    return b;
}
void vk_drop_buffer(Buffer *b) {
    if (!b->buffer)
        return;
    if (b->map)
        vkUnmapMemory(vk.device, b->memory);
    vkDestroyBuffer(vk.device, b->buffer, NULL);
    vkFreeMemory(vk.device, b->memory, NULL);
    *b = (Buffer){0};
}
/* Only optimal images share these heaps, avoiding buffer/image granularity hazards. */
static int make_image(Image *im, u32 w, u32 h, u32 levels, VkFormat format, VkImageUsageFlags usage) {
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = format,
                            .extent = {w, h, 1},
                            .mipLevels = levels,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = usage};
    VK_CALL(vkCreateImage(vk.device, &ci, NULL, &im->image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk.device, im->image, &req);
    u32 type = memtype(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    u32 off = 0;
    if ((usage & VK_IMAGE_USAGE_SAMPLED_BIT) && req.size <= BLOCK) {
        for (u32 k = 0; k < NHEAP; ++k) {
            Heap *p = heap + k;
            if (!p->mem) {
                p->mem = newmem(type, BLOCK);
                p->type = type;
                gfx_range_init(&p->range, BLOCK, p->nodes, NODES);
            }
            if (p->type != type)
                continue;
            u32 node = gfx_range_alloc(&p->range, req.size, req.alignment, &off);
            if (node != GFX_NONE) {
                im->memory = p->mem;
                im->heap = k + 1;
                im->node = node;
                break;
            }
        }
        if (!im->memory) {
            vkDestroyImage(vk.device, im->image, NULL);
            *im = (Image){0};
            return 0;
        }
    } else
        im->memory = newmem(type, req.size);
    VK_CALL(vkBindImageMemory(vk.device, im->image, im->memory, off));
    VkImageViewCreateInfo v = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = im->image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = format,
        .subresourceRange = {format == VK_FORMAT_D16_UNORM ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0,
                             levels, 0, 1}};
    VK_CALL(vkCreateImageView(vk.device, &v, NULL, &im->view));
    return 1;
}
void vk_drop_image(Image *im) {
    if (!im->image)
        return;
    if (im->view)
        vk.view_epoch++;
    vkDestroyImageView(vk.device, im->view, NULL);
    vkDestroyImage(vk.device, im->image, NULL);
    if (im->heap)
        gfx_range_free(&heap[im->heap - 1].range, im->node);
    else
        vkFreeMemory(vk.device, im->memory, NULL);
    *im = (Image){0};
}
int vk_upload(Image *im, u32 w, u32 h, u32 levels, u32 offset) {
    return vk_upload_format(im, w, h, levels, offset, VK_FORMAT_R8G8B8A8_UNORM);
}
int vk_upload_format(Image *im, u32 w, u32 h, u32 levels, u32 offset, VkFormat format) {
    if (!w || !h || !levels || levels > 16)
        return 0;
    VkBufferImageCopy copies[16];
    for (u32 i = 0; i < levels; i++) {
        u32 x = (w >> i) ? w >> i : 1, y = (h >> i) ? h >> i : 1;
        copies[i] = (VkBufferImageCopy){
            .bufferOffset = offset, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1}, .imageExtent = {x, y, 1}};
        offset += format == VK_FORMAT_ASTC_4x4_UNORM_BLOCK ? ((x + 3) / 4) * ((y + 3) / 4) * 16 : x * y * 4;
    }
    if (offset > vk.staging.size ||
        !make_image(im, w, h, levels, format, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT))
        return 0;
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                              .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                              .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                              .image = im->image,
                              .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}};
    vkCmdPipelineBarrier(vk.cmd[0], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                         NULL, 1, &b);
    vkCmdCopyBufferToImage(vk.cmd[0], vk.staging.buffer, im->image, b.newLayout, levels, copies);
    b.oldLayout = b.newLayout;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = b.dstAccessMask;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(vk.cmd[0], VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL,
                         0, NULL, 1, &b);
    vk.written = offset;
    return 1;
}
static void target(void) {
    const VkFormat rgba = VK_FORMAT_R8G8B8A8_UNORM, z = VK_FORMAT_D16_UNORM;
    make_image(&vk.color, WIDTH, HEIGHT, 1, rgba,
               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    make_image(&vk.depth, WIDTH, HEIGHT, 1, z, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    VkAttachmentDescription a[2] = {{.format = rgba,
                                     .samples = VK_SAMPLE_COUNT_1_BIT,
                                     .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                     .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                     .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                     .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                     .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL},
                                    {.format = z,
                                     .samples = VK_SAMPLE_COUNT_1_BIT,
                                     .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                     .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                     .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                     .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                     .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}};
    VkAttachmentReference color = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                          depth = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                                .colorAttachmentCount = 1,
                                .pColorAttachments = &color,
                                .pDepthStencilAttachment = &depth};
    VkSubpassDependency dep = {.srcSubpass = 0,
                               .dstSubpass = VK_SUBPASS_EXTERNAL,
                               .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                               .dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT,
                               .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                               .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
    VkRenderPassCreateInfo rp = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                 .attachmentCount = 2,
                                 .pAttachments = a,
                                 .subpassCount = 1,
                                 .pSubpasses = &sub,
                                 .dependencyCount = 1,
                                 .pDependencies = &dep};
    VK_CALL(vkCreateRenderPass(vk.device, &rp, NULL, &vk.pass));
    VkImageView views[] = {vk.color.view, vk.depth.view};
    VkFramebufferCreateInfo fb = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                  .renderPass = vk.pass,
                                  .attachmentCount = 2,
                                  .pAttachments = views,
                                  .width = WIDTH,
                                  .height = HEIGHT,
                                  .layers = 1};
    VK_CALL(vkCreateFramebuffer(vk.device, &fb, NULL, &vk.framebuffer));
}
/* Vulkan can copy a resolved frame into one of the KMS dumb buffers directly.
 * PRIME exports an fd whose ownership transfers to Vulkan on a successful
 * allocation only. The DRM mappings are retained for optional captures. */
static Buffer scanout[SCANOUT_COUNT];
static int direct;
static int import_fb(int index) {
    PFN_vkGetMemoryFdPropertiesKHR query =
        (PFN_vkGetMemoryFdPropertiesKHR)vkGetDeviceProcAddr(vk.device, "vkGetMemoryFdPropertiesKHR");
    if (!query)
        return 0;
    Buffer *b = &scanout[index];
    int fd = display_prime(index, &b->size);
    if (fd < 0)
        return 0;
    const VkExternalMemoryHandleTypeFlagBits dma = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
    VkExternalMemoryBufferCreateInfo external = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
                                                 .handleTypes = dma};
    VkBufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                             .pNext = &external,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             .size = b->size};
    VkMemoryFdPropertiesKHR props = {.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
    if (query(vk.device, dma, fd, &props) != VK_SUCCESS ||
        vkCreateBuffer(vk.device, &ci, NULL, &b->buffer) != VK_SUCCESS) {
        close(fd);
        return 0;
    }
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk.device, b->buffer, &req);
    const u32 mask = props.memoryTypeBits & req.memoryTypeBits;
    VkImportMemoryFdInfoKHR info = {.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, .handleType = dma, .fd = fd};
    VkMemoryAllocateInfo alloc = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                  .pNext = &info,
                                  .allocationSize = b->size,
                                  .memoryTypeIndex = mask ? __builtin_ctz(mask) : 0};
    if (!mask || req.size > b->size || vkAllocateMemory(vk.device, &alloc, NULL, &b->memory) != VK_SUCCESS) {
        close(fd);
        return 0;
    }
    return vkBindBufferMemory(vk.device, b->buffer, b->memory, 0) == VK_SUCCESS;
}

void vk_open(void) {
    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "OpenSK", .apiVersion = VK_API_VERSION_1_1};
    VkInstanceCreateInfo ic = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
    VK_CALL(vkCreateInstance(&ic, NULL, &vk.instance));
    u32 n = 1;
    VK_CALL(vkEnumeratePhysicalDevices(vk.instance, &n, &vk.gpu));
    if (!n) {
        fprintf(stderr, "no Vulkan GPU\n");
        exit(4);
    }
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vk.gpu, &props);
    fprintf(stderr, "GPU %s, max allocations %u\n", props.deviceName, props.limits.maxMemoryAllocationCount);
    VkPhysicalDeviceFeatures avail;
    vkGetPhysicalDeviceFeatures(vk.gpu, &avail);
    fprintf(stderr, "compression: ETC2=%u ASTC=%u BC=%u\n", avail.textureCompressionETC2,
            avail.textureCompressionASTC_LDR, avail.textureCompressionBC);
    vkGetPhysicalDeviceMemoryProperties(vk.gpu, &vk.memory);
    VkQueueFamilyProperties fam[32];
    n = 32;
    vkGetPhysicalDeviceQueueFamilyProperties(vk.gpu, &n, fam);
    u32 family = 0;
    while (family < n && !(fam[family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
        family++;
    if (family >= n)
        exit(4);
    float priority = 1.f;
    VkDeviceQueueCreateInfo q = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                 .queueFamilyIndex = family,
                                 .queueCount = 1,
                                 .pQueuePriorities = &priority};
    VkDeviceCreateInfo dc = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &q};
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(vk.gpu, VK_FORMAT_ASTC_4x4_UNORM_BLOCK, &fp);
    VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    vk.astc = avail.textureCompressionASTC_LDR && (fp.optimalTilingFeatures & need) == need;
    VkPhysicalDeviceFeatures enabled = {.textureCompressionASTC_LDR = vk.astc};
    dc.pEnabledFeatures = &enabled;
    const char *ext[] = {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME};
    direct = !option_on("OSK_COPY") && display_pixels() != NULL;
    if (direct) {
        dc.ppEnabledExtensionNames = ext;
        dc.enabledExtensionCount = OSK_ARRAY_COUNT(ext);
        direct = vkCreateDevice(vk.gpu, &dc, NULL, &vk.device) == VK_SUCCESS;
    }
    if (!direct) {
        dc.enabledExtensionCount = 0;
        VK_CALL(vkCreateDevice(vk.gpu, &dc, NULL, &vk.device));
    }
    probe(fam[family].timestampValidBits, props.limits.timestampPeriod);
    vkGetDeviceQueue(vk.device, family, 0, &vk.queue);
    VkCommandPoolCreateInfo cp = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = family};
    for (int i = 0; i < FRAME_SLOTS; i++) {
        CommandSlot *slot = vk.slots + i;
        VK_CALL(vkCreateCommandPool(vk.device, &cp, NULL, &slot->pool));
        VkCommandBufferAllocateInfo ca = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                          .commandPool = slot->pool,
                                          .commandBufferCount = 2};
        VK_CALL(vkAllocateCommandBuffers(vk.device, &ca, slot->cmd));
        slot->staging = vk_buffer(32 * MB, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    }
    VkFenceCreateInfo f = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CALL(vkCreateFence(vk.device, &f, NULL, &vk.fence));
    for (int i = 0; direct && i < SCANOUT_COUNT; i++)
        direct = import_fb(i);
    if (!direct)
        vk.readback = vk_buffer(WIDTH * HEIGHT * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    fprintf(stderr, "scanout: %s\n", direct ? "DRM PRIME" : "CPU copy");
    target();
}
void vk_begin(void) {
    vk.slot = vk.frame++ % FRAME_SLOTS;
    CommandSlot *slot = vk.slots + vk.slot;
    vk.staging = slot->staging;
    vk.cmd = slot->cmd;
    vk.written = 0;
    VK_CALL(vkResetCommandPool(vk.device, slot->pool, 0));
    VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    for (int i = 0; i < 2; i++)
        VK_CALL(vkBeginCommandBuffer(vk.cmd[i], &begin));
    if (timing) {
        vkCmdResetQueryPool(vk.cmd[0], timing, 0, 4);
        vkCmdWriteTimestamp(vk.cmd[0], VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timing, 0);
        vkCmdWriteTimestamp(vk.cmd[0], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timing, 1);
    }
    VkClearValue clear[2] = {{.color = {{.014f, .022f, .035f, 1.f}}}, {.depthStencil = {1.f, 0}}};
    VkRenderPassBeginInfo rp = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                .renderPass = vk.pass,
                                .framebuffer = vk.framebuffer,
                                .renderArea = {{0, 0}, {WIDTH, HEIGHT}},
                                .clearValueCount = 2,
                                .pClearValues = clear};
    vkCmdBeginRenderPass(vk.cmd[1], &rp, VK_SUBPASS_CONTENTS_INLINE);
}
void vk_submit(void) {
    vkCmdEndRenderPass(vk.cmd[1]);
    if (timing)
        vkCmdWriteTimestamp(vk.cmd[1], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timing, 2);
    VkBufferImageCopy copy = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                              .imageExtent = {WIDTH, HEIGHT, 1}};
    vkCmdCopyImageToBuffer(vk.cmd[1], vk.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           direct ? scanout[display_index()].buffer : vk.readback.buffer, 1, &copy);
    if (timing)
        vkCmdWriteTimestamp(vk.cmd[1], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timing, 3);
    VkMemoryBarrier m = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                         .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                         .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(vk.cmd[1], VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &m, 0, NULL, 0,
                         NULL);
    for (int i = 0; i < 2; i++)
        VK_CALL(vkEndCommandBuffer(vk.cmd[i]));
    VkSubmitInfo sub = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 2, .pCommandBuffers = vk.cmd};
    VK_CALL(vkQueueSubmit(vk.queue, 1, &sub, vk.fence));
    vk.pending = 1;
}
const u32 *vk_finish(void) {
    if (!vk.pending)
        return NULL;
    vk.pending = 0;
    VK_CALL(vkWaitForFences(vk.device, 1, &vk.fence, VK_TRUE, 5000000000ull));
    results();
    VK_CALL(vkResetFences(vk.device, 1, &vk.fence));
    return direct ? display_pixels() : (u32 *)vk.readback.map;
}
void vk_close(void) {
    vkDeviceWaitIdle(vk.device);
    if (timing)
        vkDestroyQueryPool(vk.device, timing, NULL);
    vkDestroyFramebuffer(vk.device, vk.framebuffer, NULL);
    vkDestroyRenderPass(vk.device, vk.pass, NULL);
    vk_drop_image(&vk.depth);
    vk_drop_image(&vk.color);
    for (u32 i = 0; i < NHEAP; ++i)
        if (heap[i].mem) {
            if (heap[i].range.used_bytes)
                fprintf(stderr, "live image memory %u\n", heap[i].range.used_bytes);
            vkFreeMemory(vk.device, heap[i].mem, NULL);
        }
    for (int i = 0; i < FRAME_SLOTS; i++) {
        vk_drop_buffer(&vk.slots[i].staging);
        vkDestroyCommandPool(vk.device, vk.slots[i].pool, NULL);
    }
    vk_drop_buffer(&vk.readback);
    for (int i = 0; i < SCANOUT_COUNT; i++)
        vk_drop_buffer(scanout + i);
    vkDestroyFence(vk.device, vk.fence, NULL);
    vkDestroyDevice(vk.device, NULL);
    vkDestroyInstance(vk.instance, NULL);
}
