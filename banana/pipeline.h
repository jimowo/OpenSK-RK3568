#pragma once
#include "vk.h"
#include <osk/mesh.h>

enum {
    SKY = 0,
    UI = 5,
    PARTICLE = 6,
    TYPES = 7,
    SOLID = 0,
    ALPHA = 1,
    ADD = 2,
    SUN = 3,
    SUN_CUT = 4,
    LIT_PLAIN = 5,
    LIT_ALPHA_TEST = 6,
    SUN_ALPHA_TEST = 7,
    MODES = 8
};
typedef struct Scene {
    float vp[16];
    float eye[4], sun_dir[4], sun[4], ambient[4], fog[4], sky[4], horizon[4];
    float right[4], up[4], forward[4], lamps[8][4];
} Scene;
typedef struct Params {
    float model[12], scale[4], bias[4], uv[4], extra[4];
    u32 flags[4];
} Params;
_Static_assert(sizeof(Params) == 128, "push constant layout");
typedef struct UIVertex {
    float x, y, u, v;
    u32 color, add;
} UIVertex;
void pipes_open(Buffer *scene, Buffer *bones);
void pipes_geometry(int type, int mode, int cull);
void pipes_begin(void);
void pipes_viewport(int x, int y, int width, int height);
void pipes_bind(int type, int blend);
void pipes_push(const Params *data);
void pipes_textures(VkImageView views[5], int clamp);
void pipes_close(void);
