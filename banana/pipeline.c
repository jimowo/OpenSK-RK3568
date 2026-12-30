#include "pipeline.h"
#include "options.h"
#include "vs_scene.h"
#include "vs_sun.h"
#include "vs_block.h"
#include "vs_skin_sun.h"
#include "fs_sun.h"
#include "fs_cut.h"
#include "vs_particle.h"
#include "vs_land.h"
#include "vs_skin.h"
#include "vs_short.h"
#include "vs_short_sun.h"
#include "vs_sky.h"
#include "vs_ui.h"
#include "fs_scene.h"
#include "fs_water.h"
#include "fs_effect.h"
#include "vs_palette.h"
#include "fs_palette.h"
#include "fs_palette_both.h"
#include "fs_palette_alpha.h"
#include "fs_effect_cut.h"
#include "fs_land.h"
#include "fs_sky.h"
#include "fs_ui.h"

enum { CACHE_SIZE = 8192 };
typedef struct Set {
    VkImageView views[5];
    VkDescriptorSet descriptor;
    int clamp;
} Set;
static Set cache[FRAME_SLOTS][CACHE_SIZE];
static u32 epoch[FRAME_SLOTS], allocated[FRAME_SLOTS], updates, hits;
static VkDescriptorSetLayout layout[2];
static VkDescriptorPool scene_pool, image_pool[FRAME_SLOTS];
static VkDescriptorSet scene_set[FRAME_SLOTS], active_set;
static VkPipelineLayout pipeline_layout;
int matrix_mode;
static VkPipeline pipes[SHADER_COUNT][2][TYPES][MODES], active_pipe;
static VkSampler sampler[2];
static VkShaderModule module(const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = bytes, .pCode = code};
    VkShaderModule m;
    VK_CALL(vkCreateShaderModule(vk.device, &ci, NULL, &m));
    return m;
}
#define MODULE(name) module(name, sizeof name)

static VkPipeline compile_pipe(u32 variant, int cull, int type, int mode, VkShaderModule vs, VkShaderModule fs) {
    VkPipelineShaderStageCreateInfo stages[2] = {{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                  .stage = VK_SHADER_STAGE_VERTEX_BIT,
                                                  .module = vs,
                                                  .pName = "main"},
                                                 {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                  .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                                                  .module = fs,
                                                  .pName = "main"}};
    VkSpecializationMapEntry entry = {0, 0, sizeof variant};
    VkSpecializationInfo spec = {1, &entry, sizeof variant, &variant};
    if (variant)
        stages[variant == NO_LIGHTS ? 0 : 1].pSpecializationInfo = &spec;
    VkVertexInputBindingDescription bindings[2] = {{0, osk_vertex_stride(type), VK_VERTEX_INPUT_RATE_VERTEX},
                                                   {1, 4, VK_VERTEX_INPUT_RATE_VERTEX}};
    VkVertexInputAttributeDescription a[6] = {
        {0, 0, VK_FORMAT_R16G16B16A16_SINT, 0}, {1, 0, VK_FORMAT_R8G8B8A8_SNORM, 8},
        {2, 0, VK_FORMAT_R8G8B8A8_UNORM, 16},   {3, 0, VK_FORMAT_R16G16_SFLOAT, 12},
        {4, 0, VK_FORMAT_R8G8B8A8_UINT, 24},    {5, 0, VK_FORMAT_R8G8B8A8_UNORM, 28}};
    if (type == OSK_VF_TERRAIN) {
        a[2].offset = 12;
        a[3] = (VkVertexInputAttributeDescription){3, 1, VK_FORMAT_R8G8B8A8_UNORM, 0};
    } else if (type == PARTICLE) {
        bindings[0].stride = osk_vertex_stride(OSK_VF_STATIC);
        bindings[1] = (VkVertexInputBindingDescription){1, 32, VK_VERTEX_INPUT_RATE_INSTANCE};
        a[1] = (VkVertexInputAttributeDescription){1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
        a[2] = (VkVertexInputAttributeDescription){2, 1, VK_FORMAT_R8G8B8A8_UNORM, 16};
        a[3] = (VkVertexInputAttributeDescription){3, 1, VK_FORMAT_R16G16_SNORM, 20};
        a[4] = (VkVertexInputAttributeDescription){4, 1, VK_FORMAT_R16G16B16A16_UNORM, 24};
    } else if (type == UI) {
        bindings[0].stride = sizeof(UIVertex);
        a[0].format = a[1].format = VK_FORMAT_R32G32_SFLOAT;
        a[3].format = VK_FORMAT_R8G8B8A8_UNORM;
        a[3].offset = 20;
    }
    VkPipelineVertexInputStateCreateInfo vin = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                .vertexBindingDescriptionCount =
                                                    type == SKY                                    ? 0
                                                    : (type == OSK_VF_TERRAIN || type == PARTICLE) ? 2
                                                                                                   : 1,
                                                .pVertexBindingDescriptions = bindings,
                                                .vertexAttributeDescriptionCount = type == SKY              ? 0
                                                                                   : type == OSK_VF_SKINNED ? 6
                                                                                   : type == PARTICLE       ? 5
                                                                                                            : 4,
                                                .pVertexAttributeDescriptions = a};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                                .dynamicStateCount = 2,
                                                .pDynamicStates = states};
    VkPipelineViewportStateCreateInfo viewport = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo raster = {.sType =
                                                         VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                     .polygonMode = VK_POLYGON_MODE_FILL,
                                                     .cullMode = cull ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE,
                                                     .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
                                                     .lineWidth = 1};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    int opaque = mode != ALPHA && mode != ADD && mode < BLEND_PLAIN;
    int additive = mode == ADD || (mode >= BLEND_PLAIN && (mode & 1));
    VkPipelineDepthStencilStateCreateInfo depth = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                                                   .depthTestEnable = type != SKY && type != UI,
                                                   .depthWriteEnable = opaque && type != SKY,
                                                   .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
    VkPipelineColorBlendAttachmentState color = {.blendEnable = !opaque,
                                                 .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
                                                 .dstColorBlendFactor = additive ? VK_BLEND_FACTOR_ONE
                                                                                 : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                                 .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                                                 .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                                 .colorWriteMask = 15};
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                              .attachmentCount = 1,
                                              .pAttachments = &color};
    VkGraphicsPipelineCreateInfo info = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                         .stageCount = 2,
                                         .pStages = stages,
                                         .pVertexInputState = &vin,
                                         .pInputAssemblyState = &ia,
                                         .pViewportState = &viewport,
                                         .pRasterizationState = &raster,
                                         .pMultisampleState = &ms,
                                         .pDynamicState = &dynamic,
                                         .pDepthStencilState = &depth,
                                         .pColorBlendState = &cb,
                                         .layout = pipeline_layout,
                                         .renderPass = vk.pass};
    VkPipeline pipe;
    VK_CALL(vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &info, NULL, &pipe));
    return pipe;
}
static VkDescriptorSet make_set(VkDescriptorPool pool, VkDescriptorSetLayout l) {
    VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                      .descriptorPool = pool,
                                      .descriptorSetCount = 1,
                                      .pSetLayouts = &l};
    VkDescriptorSet set;
    VK_CALL(vkAllocateDescriptorSets(vk.device, &ai, &set));
    return set;
}
static VkPipeline create(int cull, int type, int mode, VkShaderModule vs, VkShaderModule fs) {
    if (option_on("OSK_MATRIX") && type != SKY && type != UI) {
        for (u32 i = 1; i < SHADER_COUNT; i++) {
            if (i == NO_LIGHTS && type == PARTICLE)
                continue;
            pipes[i][cull][type][mode] =
                compile_pipe(i == NO_TEXTURE && option_on("OSK_EIGHT") ? 5u : i, cull, type, mode, vs, fs);
        }
    }
    return compile_pipe(0, cull, type, mode, vs, fs);
}
void pipes_open(Buffer *scene, Buffer *bones) {
    for (int i = 0; i < 2; ++i) {
        VkSamplerAddressMode addr = i ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                  .magFilter = VK_FILTER_LINEAR,
                                  .minFilter = VK_FILTER_LINEAR,
                                  .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                                  .addressModeU = addr,
                                  .addressModeV = addr,
                                  .addressModeW = addr,
                                  .maxLod = 15};
        VK_CALL(vkCreateSampler(vk.device, &si, NULL, &sampler[i]));
    }
    VkDescriptorSetLayoutBinding defs[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, NULL},
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5, VK_SHADER_STAGE_FRAGMENT_BIT, NULL}};
    for (int i = 0; i < 2; ++i) {
        VkDescriptorSetLayoutCreateInfo desc = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                                .bindingCount = i ? 1 : 2,
                                                .pBindings = defs + 2 * i};
        VK_CALL(vkCreateDescriptorSetLayout(vk.device, &desc, NULL, &layout[i]));
    }
    VkPushConstantRange push = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Params)};
    VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .setLayoutCount = 2,
                                     .pSetLayouts = layout,
                                     .pushConstantRangeCount = 1,
                                     .pPushConstantRanges = &push};
    VK_CALL(vkCreatePipelineLayout(vk.device, &pl, NULL, &pipeline_layout));
    VkDescriptorPoolSize sizes[] = {{defs[0].descriptorType, FRAME_SLOTS},
                                    {defs[1].descriptorType, FRAME_SLOTS},
                                    {defs[2].descriptorType, 5 * CACHE_SIZE}};
    VkDescriptorPoolCreateInfo p = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                    .maxSets = FRAME_SLOTS,
                                    .poolSizeCount = 2,
                                    .pPoolSizes = sizes};
    VK_CALL(vkCreateDescriptorPool(vk.device, &p, NULL, &scene_pool));
    p.poolSizeCount = 1;
    p.pPoolSizes = sizes + 2;
    p.maxSets = CACHE_SIZE;
    for (int k = 0; k < FRAME_SLOTS; k++) {
        VK_CALL(vkCreateDescriptorPool(vk.device, &p, NULL, &image_pool[k]));
        scene_set[k] = make_set(scene_pool, layout[0]);
        VkDescriptorBufferInfo bi[] = {{scene[k].buffer, 0, scene[k].size}, {bones[k].buffer, 0, bones[k].size}};
        for (int i = 0; i < 2; i++) {
            VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                      .dstSet = scene_set[k],
                                      .dstBinding = i,
                                      .descriptorCount = 1,
                                      .descriptorType = defs[i].descriptorType,
                                      .pBufferInfo = bi + i};
            vkUpdateDescriptorSets(vk.device, 1, &w, 0, NULL);
        }
    }
    int trial_skin = option_on("OSK_TRIAL6") || option_on("OSK_SHORT_SKIN");
    VkShaderModule vs[] = {
        MODULE(vs_sky),  MODULE(vs_scene), MODULE(vs_scene),   trial_skin ? MODULE(vs_short) : MODULE(vs_skin),
        MODULE(vs_land), MODULE(vs_ui),    MODULE(vs_particle)};
    VkShaderModule fs[] = {MODULE(fs_sky),  MODULE(fs_scene), MODULE(fs_scene), MODULE(fs_scene),
                           MODULE(fs_land), MODULE(fs_ui),    MODULE(fs_scene)};
    for (int i = 0; i < TYPES; i++) {
        for (int c = 0; c <= (i >= 1 && i <= 3); c++) {
            for (int j = 0; j < SUN; j++) {
                if (i == UI && j != ALPHA)
                    continue;
                if ((i == SKY || i == OSK_VF_TERRAIN) && j != SOLID)
                    continue;
                pipes[0][c][i][j] = create(c, i, j, vs[i], fs[i]);
            }
            if (i == OSK_VF_STATIC || i == OSK_VF_STATIC_NM || i == OSK_VF_SKINNED) {
                VkShaderModule cheap =
                    i == OSK_VF_SKINNED ? (trial_skin ? MODULE(vs_short_sun) : MODULE(vs_skin_sun)) : MODULE(vs_sun);
                VkShaderModule solid = MODULE(fs_sun);
                pipes[0][c][i][SUN] = create(c, i, SUN, cheap, solid);
                pipes[0][c][i][SUN_CUT] = create(c, i, SUN_CUT, cheap, fs[i]);
                VkShaderModule cut = MODULE(fs_cut);
                pipes[0][c][i][LIT_PLAIN] = create(c, i, LIT_PLAIN, vs[i], solid);
                pipes[0][c][i][LIT_ALPHA_TEST] = create(c, i, LIT_ALPHA_TEST, vs[i], cut);
                pipes[0][c][i][SUN_ALPHA_TEST] = create(c, i, SUN_ALPHA_TEST, cheap, cut);
                if (!c && optimization_stage() >= 5) {
                    VkShaderModule fc = MODULE(fs_effect_cut), fx = MODULE(fs_effect), water = MODULE(fs_water);
                    for (int a = 0; a < 2; a++) {
                        pipes[0][0][i][BLEND_CUT + a] = create(0, i, BLEND_CUT + a, vs[i], cut);
                        pipes[0][0][i][BLEND_FX_CUT + a] = create(0, i, BLEND_FX_CUT + a, vs[i], fc);
                        pipes[0][0][i][BLEND_PLAIN + a] = create(0, i, BLEND_PLAIN + a, vs[i], solid);
                        pipes[0][0][i][BLEND_EFFECT + a] = create(0, i, BLEND_EFFECT + a, vs[i], fx);
                        pipes[0][0][i][BLEND_WATER + a] = create(0, i, BLEND_WATER + a, vs[i], water);
                    }
                    if (i != OSK_VF_SKINNED) {
                        VkShaderModule pv = MODULE(vs_palette),
                                       pf[] = {MODULE(fs_palette), MODULE(fs_palette_alpha), MODULE(fs_palette_both)};
                        for (int k = 0; k < 3; k++) {
                            for (int a = 0; a < 2; a++) {
                                int mode = BLEND_PALETTE + 2 * k + a;
                                pipes[0][0][i][mode] = create(0, i, mode, pv, pf[k]);
                            }
                            vkDestroyShaderModule(vk.device, pf[k], NULL);
                        }
                        vkDestroyShaderModule(vk.device, pv, NULL);
                    }
                    vkDestroyShaderModule(vk.device, fc, NULL);
                    vkDestroyShaderModule(vk.device, fx, NULL);
                    vkDestroyShaderModule(vk.device, water, NULL);
                }
                if (i != OSK_VF_SKINNED) {
                    VkShaderModule block = MODULE(vs_block);
                    pipes[0][c][i][BLOCK] = create(c, i, BLOCK, block, solid);
                    pipes[0][c][i][BLOCK_CUT] = create(c, i, BLOCK_CUT, block, cut);
                    vkDestroyShaderModule(vk.device, block, NULL);
                }
                vkDestroyShaderModule(vk.device, cut, NULL);
                vkDestroyShaderModule(vk.device, cheap, NULL);
                vkDestroyShaderModule(vk.device, solid, NULL);
            }
        }
        vkDestroyShaderModule(vk.device, vs[i], NULL);
        vkDestroyShaderModule(vk.device, fs[i], NULL);
    }
}
void pipes_viewport(int x, int y, int width, int height) {
    VkViewport vp = {x, y, width, height, 0, 1};
    VkRect2D rect = {{x, y}, {width, height}};
    vkCmdSetViewport(vk.cmd[1], 0, 1, &vp);
    vkCmdSetScissor(vk.cmd[1], 0, 1, &rect);
}
void pipes_begin(void) {
    pipes_viewport(0, 0, WIDTH, HEIGHT);
    /* Only reset a slot after its last submission has retired. Destroyed
     * views invalidate both slots even if Vulkan recycles a numeric handle. */
    const u32 k = vk.slot;
    if (optimization_stage() < 4 || epoch[k] != vk.view_epoch || allocated[k] >= CACHE_SIZE / 2) {
        VK_CALL(vkResetDescriptorPool(vk.device, image_pool[k], 0));
        memset(cache[k], 0, sizeof cache[k]);
        epoch[k] = vk.view_epoch;
        allocated[k] = 0;
    }
    if (!(vk.frame % 120)) {
        fprintf(stderr, "sets writes=%u hits=%u\n", updates, hits);
        updates = hits = 0;
    }
    active_pipe = VK_NULL_HANDLE;
    active_set = VK_NULL_HANDLE;

    vkCmdBindDescriptorSets(vk.cmd[1], VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1, &scene_set[vk.slot], 0,
                            NULL);
}
void pipes_bind(int type, int mode) {
    pipes_geometry(type, mode, 0);
}
void pipes_geometry(int type, int mode, int c) {
    VkPipeline next = pipes[matrix_mode < SHADER_COUNT ? matrix_mode : 0][c][type][mode];
    if (!next)
        next = pipes[0][c][type][mode];
    if (next != active_pipe) {
        vkCmdBindPipeline(vk.cmd[1], VK_PIPELINE_BIND_POINT_GRAPHICS, next);
        active_pipe = next;
    }
}
void pipes_push(const Params *p) {
    vkCmdPushConstants(vk.cmd[1], pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof *p, p);
}
void pipes_textures(VkImageView views[5], int clamp) {
    u32 hash = (u32)clamp;
    for (int i = 0; i < 5; i++)
        hash = (hash * 31u) ^ (u32)((uintptr_t)views[i] >> 4);
    for (u32 n = 0; n < CACHE_SIZE; n++) {
        Set *s = cache[vk.slot] + ((hash + n) % CACHE_SIZE);
        if (!s->descriptor) {
            allocated[vk.slot]++;
            updates++;
            s->descriptor = make_set(image_pool[vk.slot], layout[1]);
            memcpy(s->views, views, sizeof s->views);
            s->clamp = clamp;
            VkDescriptorImageInfo info[5];
            for (int j = 0; j < 5; j++)
                info[j] = (VkDescriptorImageInfo){sampler[clamp], views[j], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                      .dstSet = s->descriptor,
                                      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                      .descriptorCount = 5,
                                      .pImageInfo = info};
            vkUpdateDescriptorSets(vk.device, 1, &w, 0, NULL);
        } else if (s->clamp != clamp || memcmp(s->views, views, sizeof s->views))
            continue;
        else
            hits++;
        if (active_set != s->descriptor) {
            vkCmdBindDescriptorSets(vk.cmd[1], VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 1, 1, &s->descriptor,
                                    0, NULL);
            active_set = s->descriptor;
        }
        return;
    }
    fprintf(stderr, "descriptor cache exhausted\n");
    exit(4);
}
void pipes_close(void) {
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < TYPES; i++)
            for (int j = 0; j < MODES; j++)
                for (int k = 0; k < SHADER_COUNT; k++)
                    vkDestroyPipeline(vk.device, pipes[k][c][i][j], NULL);
    for (int k = 0; k < FRAME_SLOTS; k++)
        vkDestroyDescriptorPool(vk.device, image_pool[k], NULL);
    vkDestroyDescriptorPool(vk.device, scene_pool, NULL);
    vkDestroyPipelineLayout(vk.device, pipeline_layout, NULL);
    for (int i = 0; i < 2; i++) {
        vkDestroyDescriptorSetLayout(vk.device, layout[i], NULL);
        vkDestroySampler(vk.device, sampler[i], NULL);
    }
}
