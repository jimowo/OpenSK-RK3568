#include "options.h"
#include "input.h"
#include "display.h"
#include "render.h"
#include "core/letters.h"
#include "gfx/glyphs.h"
#include "ui/menu_input.h"
#include "game/settings.h"
#include <SDL.h>
#include <linux/input.h>
#include <fcntl.h>
#include <unistd.h>
#include <ctype.h>
#include <stdio.h>

static int touch = -1;
static SDL_Joystick *pad;
static u8 bits[128][7];
static u32 *screen;
static int stride;
static void label(int x, int y, int scale, u32 color, const char *s) {
    for (; *s && x + scale * 5 <= WIDTH; s++, x += 6 * scale) {
        int c = toupper((unsigned char)*s);
        if (c >= 128)
            continue;
        for (int j = 0; j < 7 * scale; j++)
            for (int i = 0; i < 5 * scale; i++)
                if (bits[c][j / scale] & (1 << (i / scale)))
                    screen[(y + j) * stride + x + i] = color;
    }
}
static void box(int x, int y, int w, int h, u32 color) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            screen[(y + j) * stride + x + i] = color;
}
static void pad_find(void) {
    int count = SDL_NumJoysticks(), pick = 0;
    for (int i = 0; i < count; i++) {
        const char *s = SDL_JoystickNameForIndex(i);
        if (s && strstr(s, "retrogame"))
            pick = i;
    }
    if (count > 0)
        pad = SDL_JoystickOpen(pick);
    if (pad)
        fprintf(stderr, "input: %s axes=%d buttons=%d\n", SDL_JoystickName(pad), SDL_JoystickNumAxes(pad),
                SDL_JoystickNumButtons(pad));
}
void pad_open(void) {
    if (SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_EVENTS))
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
    else
        pad_find();
    int pitch;
    screen = display_lower(&pitch);
    if (!screen)
        return;
    stride = pitch / 4;
    for (unsigned i = 0; i < OSK_ARRAY_COUNT(k_glyphs); i++) {
        int c = k_glyphs[i].c;
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 5; x++)
                if (k_glyphs[i].rows[y][x] == '#')
                    bits[c][y] |= 1 << x;
    }
    const char *dev = getenv("OSK_TOUCH");
    if (dev)
        touch = open(dev, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    fprintf(stderr, "lower: %s\n", touch >= 0 ? dev : "read only");
    pad_panel(NULL, 0, 0);
}
#include "ui/racemenu.h"
#include "ui/ui.h"
#include "world/world.h"
#include "hud/hud.h"
#include <osk/hud.h>
#include <math.h>
#include "session.h"
enum { ink = 0x161412, gold = 0x85c2e1, silver = 0xe1e7e9, muted = 0x989f9e, line = 0x585954 };
/* 0..39 glyphs, 40..45 editing, 50..53 shortcuts, 54..57 chart controls. */
static int dirty, hot = -1, shift = 1, zoom = 1, follow = 1, typing, replace_name, drag, tx, ty;
static float cx, cy;
static u32 until, held, physical_until;
static const char *physical;
static void indicate(u32 pressed) {
    static const struct {
        u32 bit;
        const char *name;
    } names[] = {{OSK_BTN_SELECT, "Select"}, {OSK_BTN_START, "Start"}, {OSK_BTN_UP, "Up"},     {OSK_BTN_DOWN, "Down"},
                 {OSK_BTN_LEFT, "Left"},     {OSK_BTN_RIGHT, "Right"}, {OSK_BTN_L, "L"},       {OSK_BTN_R, "R"},
                 {OSK_BTN_CROSS, "A"},       {OSK_BTN_CIRCLE, "B"},    {OSK_BTN_SQUARE, "Y"},  {OSK_BTN_TRIANGLE, "X"},
                 {OSK_BTN_EXT_L2, "L2"},     {OSK_BTN_EXT_R2, "R2"},   {OSK_BTN_EXT_L3, "L3"}, {OSK_BTN_EXT_R3, "R3"}};
    for (u32 i = 0; i < OSK_ARRAY_COUNT(names); i++)
        if (pressed & names[i].bit) {
            physical = names[i].name;
            physical_until = SDL_GetTicks() + 245;
            break;
        }
}
static char draft[OSK_CG_NAME_LEN];
static const char *keys[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL'", "ZXCVBNM-._"};
static const int scales[] = {4, 8, 16, 32, 64};
static int state(void) {
    OskRaceMenu *m = session_character();
    return m ? osk_racemenu_state(m) : 0;
}
int pad_dirty(void) {
    return dirty || typing != (state() == OSK_RM_NAME) || (hot >= 0 && SDL_TICKS_PASSED(SDL_GetTicks(), until));
}
static void flash(int k) {
    hot = k;
    until = SDL_GetTicks() + 155;
    dirty = 1;
}
static int key_at(int x, int y) {
    if (x < 10 || x >= 630 || y < 0 || y >= 480)
        return -1;
    if (typing) {
        if (y >= 118 && y < 386)
            return (y - 118) / 67 * 10 + (x - 10) / 62;
        if (y >= 392 && y < 466)
            return 40 + (x - 10) / 124;
        if (y >= 50 && y < 112 && x >= 535)
            return 45;
    } else {
        if (y >= 398 && y < 466)
            return 50 + (x - 10) / 155;
        if (x >= 550 && y >= 85 && y < 310)
            return 54 + (y - 85) / 75;
        if (y >= 60 && y < 388)
            return 57;
    }
    return -1;
}
static void type_key(int k) {
    OskRaceMenu *m = session_character();
    const char *old = osk_racemenu_draft(m);
    if (!old)
        return;
    char buf[OSK_CG_NAME_LEN];
    snprintf(buf, sizeof buf, "%s", old);
    size_t n = strlen(buf);
    if (k == 40) {
        shift = !shift;
        return;
    }
    if (k == 43) {
        osk_racemenu_name_result(m, NULL);
        return;
    }
    if (k == 44) {
        if (buf[strspn(buf, " ")])
            osk_racemenu_name_result(m, buf);
        return;
    }
    if (k == 42 || k == 45) {
        if (k == 45 || replace_name)
            n = 0;
        else if (n)
            while (--n && ((unsigned char)buf[n] & 192) == 128) {
            }
        buf[n] = 0;
    } else if (k < 40 || k == 41) {
        char c = k == 41 ? ' ' : keys[k / 10][k % 10];
        if (replace_name)
            n = 0;
        if (n + 1 >= sizeof buf) {
            physical = "Full";
            physical_until = SDL_GetTicks() + 650;
            return;
        }
        buf[n++] = shift ? c : (char)tolower((unsigned char)c);
        buf[n] = 0;
        if (isalpha((unsigned char)c))
            shift = 0;
    }
    replace_name = 0;
    osk_racemenu_replace(m, buf);
}
static int tap(void) {
    static int x = -1, y = -1, slot, pending;
    struct input_event e;
    while (touch >= 0 && read(touch, &e, sizeof e) == sizeof e) {
        if (e.type == EV_ABS) {
            if (e.code == ABS_MT_SLOT)
                slot = e.value;
            if (slot)
                continue;
            if (e.code == ABS_MT_TRACKING_ID) {
                pending = e.value >= 0;
                drag = 0;
            }
            if (e.code == ABS_MT_POSITION_X)
                x = e.value;
            if (e.code == ABS_MT_POSITION_Y)
                y = e.value;
        }
        if (e.type != EV_SYN || e.code != SYN_REPORT)
            continue;
        if (drag && !typing) {
            cx -= (x - tx) / (float)scales[zoom];
            cy += (y - ty) / (float)scales[zoom];
            tx = x;
            ty = y;
            follow = 0;
            dirty = 1;
        }
        if (!pending)
            continue;
        pending = 0;
        if (typing != (state() == OSK_RM_NAME))
            continue;
        int k = key_at(x, y);
        if (k < 0)
            continue;
        flash(k);
        if (typing) {
            type_key(k);
            return -1;
        }
        if (k == 57) {
            drag = 1;
            tx = x;
            ty = y;
        }
        if (k == 54 && zoom < 4)
            zoom++;
        if (k == 55 && zoom > 0)
            zoom--;
        if (k == 56)
            follow = 1;
        return k - 50;
    }
    return -1;
}
static void pixel(int x, int y, u32 c) {
    if ((unsigned)x < WIDTH && (unsigned)y < HEIGHT)
        screen[y * stride + x] = c;
}
static void diamond(int x, int y, int r, u32 c) {
    for (int i = -r; i <= r; i++) {
        int j = r - abs(i);
        pixel(x + i, y + j, c);
        pixel(x + i, y - j, c);
    }
}
static u32 blend(u32 a, u32 b, int v) {
    u32 t = 256 - v;
    return ((((a & 0xff00ff) * t + (b & 0xff00ff) * v) >> 8) & 0xff00ff) |
           ((((a & 0xff00) * t + (b & 0xff00) * v) >> 8) & 0xff00);
}
static int chinese(void) {
    static int enabled = -1;
    if (enabled < 0)
        enabled = option_on("OSK_ZH");
    return enabled && osk_letters_there();
}
static const char *localize(const char *s) {
    static const char *const words[][2] = {{"WHO ARE YOU?", "角色姓名"},
                                           {"CHARACTER", "角色创建"},
                                           {"WORLD MAP", "世界地图"},
                                           {"A   Confirm", "A  确认"},
                                           {"B   Back", "B  返回"},
                                           {"Zoom", "缩放"},
                                           {"Done", "完成"},
                                           {"Items", "物品"},
                                           {"Journal", "日志"},
                                           {"Find", "定位"},
                                           {"Clear", "清空"},
                                           {"Shift", "大写"},
                                           {"Space", "空格"},
                                           {"Erase", "删除"},
                                           {"Cancel", "取消"},
                                           {"Enter a name", "请输入名字"},
                                           {"Full", "已满"},
                                           {"Up", "上"},
                                           {"Down", "下"},
                                           {"Left", "左"},
                                           {"Right", "右"},
                                           {"Select", "选择"},
                                           {"Start", "开始"}};
    for (u32 i = 0; i < OSK_ARRAY_COUNT(words); i++)
        if (!strcmp(s, words[i][0]))
            return words[i][1];
    return s;
}
static void draw_text(int x, int y, int w, int size, u32 color, const char *s) {
    static OskHudList list;
    const u8 *base = osk_hud_art();
    const char *font = "$EverywhereMediumFont";
    list.quad_count = 0;
    if (!base || osk_hud_text(&list, font, size, x, y, w, 2, 0xffffffff, s) < 0) {
        int z = size >= 26 ? 3 : 2;
        int len = (int)strlen(s);
        if (len * 6 * z <= w)
            label(x + (w - len * 6 * z) / 2, y, z, color, s);
        return;
    }
    const OskHudFile *h = (const void *)base;
    const OskHudImage *images = (const void *)(base + h->images_off);
    for (u32 i = 0; i < list.quad_count; i++) {
        OskHudQuad *q = list.quads + i;
        u32 width, height;
        const u8 *pixels;
        int a8 = 1;
        if (q->image & OSK_HUD_LETTERS) {
            pixels = ui_letter_alpha(q->image & ~OSK_HUD_LETTERS, &width, &height);
            if (!pixels)
                continue;
        } else {
            if (q->image >= h->image_count)
                continue;
            const OskHudImage *im = images + q->image;
            a8 = im->format == OSK_HUD_IMG_A8;
            width = im->width;
            height = im->height;
            pixels = base + im->data_off;
        }
        for (int j = 0; j < (int)roundf(q->h); j++) {
            int b = (int)roundf(q->y) + j;
            int v = (int)((q->v0 + (q->v1 - q->v0) * (j + .5f) / q->h) * height);
            if ((unsigned)b >= HEIGHT || (unsigned)v >= height)
                continue;
            for (int k = 0; k < (int)roundf(q->w); k++) {
                int a = (int)roundf(q->x) + k;
                int u = (int)((q->u0 + (q->u1 - q->u0) * (k + .5f) / q->w) * width);
                if (a < x || a >= x + w || (unsigned)a >= WIDTH || (unsigned)u >= width)
                    continue;
                int alpha = pixels[(v * width + u) * (a8 ? 1 : 4) + (a8 ? 0 : 3)];
                u32 *p = screen + b * stride + a;
                *p = blend(*p, color, alpha);
            }
        }
    }
}
static void text(int x, int y, int w, int size, u32 color, const char *s) {
    draw_text(x, y, w, size, color, chinese() ? localize(s) : s);
}
static void tile(int k, int x, int y, int w, int h, const char *s, int size, int active) {
    int down = hot == k || active;
    u32 edge = down ? gold : line;
    box(x + 2, y, w - 4, h, edge);
    box(x, y + 2, w, h - 4, edge);
    box(x + 1, y + 1, w - 2, h - 2, hot == k ? 0xbce4fa : down ? 0x699fc1 : 0x25221e);
    box(x + 3, y + 3, w - 6, 1, down ? silver : 0x393633);
    text(x, y + (h - size) / 2 - 2, w, size, down ? ink : k == 44 ? gold : silver, s);
}
int pad_poll(OskInput *in, int *shortcut) {
    static u32 prev, quit;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT)
            return 0;
        if (e.type == SDL_JOYBUTTONDOWN && option_on("OSK_INPUT_TRACE"))
            fprintf(stderr, "input: button %u\n", e.jbutton.button);
        if (e.type == SDL_JOYDEVICEADDED && !pad)
            pad_find();
        if (e.type == SDL_JOYDEVICEREMOVED && pad && e.jdevice.which == SDL_JoystickInstanceID(pad)) {
            SDL_JoystickClose(pad);
            pad = NULL;
        }
    }
    /* SDL's Linux evdev joystick indices for the RG DS, in BTN_* order.
     * Keep MODE available to BananaOS. The Vita game's confirm maps to A. */
    static const u32 mask[] = {OSK_BTN_CIRCLE,
                               OSK_BTN_CROSS,
                               OSK_BTN_TRIANGLE,
                               OSK_BTN_SQUARE,
                               OSK_BTN_L,
                               OSK_BTN_R,
                               OSK_BTN_EXT_L2,
                               OSK_BTN_EXT_R2,
                               OSK_BTN_SELECT,
                               OSK_BTN_START,
                               0,
                               OSK_BTN_EXT_L3,
                               OSK_BTN_EXT_R3,
                               OSK_BTN_UP,
                               OSK_BTN_DOWN,
                               OSK_BTN_LEFT,
                               OSK_BTN_RIGHT};
    *in = (OskInput){0};
    if (pad) {
        for (u32 k = 0; k < OSK_ARRAY_COUNT(mask); k++)
            if (SDL_JoystickGetButton(pad, k))
                in->buttons |= mask[k];
        in->lx = SDL_JoystickGetAxis(pad, 0) / 32768.f;
        in->ly = -SDL_JoystickGetAxis(pad, 1) / 32768.f;
        in->rx = SDL_JoystickGetAxis(pad, 2) / 32768.f;
        in->ry = -SDL_JoystickGetAxis(pad, 3) / 32768.f;
        osk_input_apply_deadzone(&in->lx, &in->ly, .21f);
        osk_input_apply_deadzone(&in->rx, &in->ry, .21f);
    }
    if ((in->buttons & (OSK_BTN_START | OSK_BTN_SELECT)) == (OSK_BTN_START | OSK_BTN_SELECT)) {
        if (!quit)
            quit = SDL_GetTicks();
        else if (SDL_GetTicks() - quit > 1100)
            return 0;
        in->buttons = 0;
    } else
        quit = 0;
    if (held != in->buttons) {
        indicate(in->buttons & ~held);
        held = in->buttons;
        dirty = 1;
    }
    int button = tap();
    if (button == 0)
        in->buttons |= OSK_BTN_CROSS;
    if (button == 1)
        in->buttons |= OSK_BTN_CIRCLE;
    if (button == 2 && state())
        in->buttons |= OSK_BTN_TRIANGLE;
    else if (button == 2)
        *shortcut = OSK_MENU_SHORTCUT_INVENTORY;
    if (button == 3)
        in->buttons |= OSK_BTN_START;
    in->pressed = in->buttons & ~prev;
    prev = in->buttons;
    return 1;
}
void pad_close(void) {
    if (option_on("OSK_TEST") && option_on("OSK_COMPANION")) {
        unlink("/tmp/opensk-lower.rgba");
        unlink("/tmp/opensk-lower.tmp");
        if (option_on("OSK_CAPTURE")) {
            unlink("/tmp/opensk-shot.rgba");
            unlink("/tmp/opensk-shot.tmp");
        }
    }
    if (touch >= 0)
        close(touch);
    if (pad)
        SDL_JoystickClose(pad);
    SDL_Quit();
}
static void keyboard(void) {
    const char *name = osk_racemenu_draft(session_character());
    if (!name)
        return;
    if (!typing) {
        shift = replace_name = 1;
        drag = 0;
    } else if (strcmp(name, draft))
        replace_name = 0;
    snprintf(draft, sizeof draft, "%s", name);
    box(13, 55, 516, 53, 0x282521);
    char field[56];
    snprintf(field, sizeof field, "%s%s", draft, replace_name ? "" : "_");
    draw_text(15, 63, 512, strlen(field) > 23 ? 22 : 30, replace_name ? gold : silver, field);
    tile(45, 537, 55, 89, 53, "Clear", 23, 0);
    for (int i = 0; i < 40; i++) {
        char c = keys[i / 10][i % 10], s[2] = {shift ? c : (char)tolower((unsigned char)c), 0};
        tile(i, 12 + i % 10 * 62, 119 + i / 10 * 67, 58, 62, s, 31, 0);
    }
    const char *names[] = {"Shift", "Space", "Erase", "Cancel", "Done"};
    for (int i = 0; i < 5; i++)
        tile(40 + i, 12 + i * 124, 394, 120, 70, names[i], 25, !i && shift);
}
/* A shaded overview of the converted exterior cell bounds, not collision heights. */
static float land[256][256], shade[256][256];
static u32 region;
static int chart_ready;
static void chart(const OskAppFrame *f) {
    u32 world = f->map_world ? f->map_world : 0x3c;
    if (region != world) {
        region = world;
        chart_ready = 0;
        follow = 1;
    }
    if (!chart_ready) {
        const OskWorldCellEntry *cells;
        u32 n = osk_world_chart(world, &cells);
        if (n) {
            memset(land, 0, sizeof land);
            for (u32 i = 0; i < n; i++) {
                int x = cells[i].grid_x + 128, y = cells[i].grid_y + 128;
                if ((unsigned)x < 256 && (unsigned)y < 256)
                    land[y][x] = fmaxf(1, fminf(48, 10 + (cells[i].z_max + cells[i].z_min) * .0008f));
            }
            for (int j = 1; j < 255; j++)
                for (int i = 1; i < 255; i++)
                    shade[j][i] = (land[j + 1][i] - land[j - 1][i] + land[j][i - 1] - land[j][i + 1]) * 1.8f;
            chart_ready = 1;
        }
    }
    float px = f->map_pos[0] / 4096, py = f->map_pos[1] / 4096;
    if (follow) {
        cx = px;
        cy = py;
    }
    cx = fmaxf(-128, fminf(128, cx));
    cy = fmaxf(-128, fminf(128, cy));
    int scale = scales[zoom];
    static u32 relief[320][526];
    static float lastx, lasty;
    static int lastscale, ready;
    static u32 area;
    int sx = (int)roundf(cx * scale), sy = (int)roundf(cy * scale);
    if (lastx != sx || lasty != sy || scale != lastscale || area != world || ready != chart_ready) {
        lastx = sx;
        lasty = sy;
        lastscale = scale;
        area = world;
        ready = chart_ready;
        for (int y = 0; y < 320; y++) {
            float fy = (sy + 160 - y) / (float)scale + 127.5f;
            int j = (int)floorf(fy);
            fy -= j;
            for (int x = 0; x < 526; x++) {
                float fx = (sx + x - 263) / (float)scale + 127.5f;
                int i = (int)floorf(fx);
                fx -= i;
                int value = 12;
                if ((unsigned)i < 255 && (unsigned)j < 255) {
                    float a = land[j][i], b = land[j][i + 1], c = land[j + 1][i], d = land[j + 1][i + 1];
                    float z = (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
                    float sw = shade[j][i], se = shade[j][i + 1], nw = shade[j + 1][i], ne = shade[j + 1][i + 1];
                    value += (int)(z * 2.4f + (sw + (se - sw) * fx) * (1 - fy) + (nw + (ne - nw) * fx) * fy);
                    if (z > 2 && ((int)(z * 10) % 40) < 2)
                        value += 15;
                }
                value += ((x * 73 + y * 131 + x * y * 7) & 7);
                relief[y][x] = blend(0x1d1812, 0xb5bbb5, value < 0 ? 0 : value > 200 ? 200 : value);
            }
        }
    }
    for (int i = 0; i < 320; i++)
        memcpy(screen + (i + 63) * stride + 14, relief[i], sizeof relief[i]);
    const OskUiMarker *markers;
    u32 n = osk_ui_map_markers(&markers);
    int player_x = 277 + (int)roundf(px * scale) - sx, player_y = 223 - (int)roundf(py * scale) + sy;
    int used[6][5] = {{0}};
    for (u32 i = 0; i < n; i++) {
        const OskUiMarker *m = markers + i;
        if (m->at.world != world || (!m->heard && !m->discovered))
            continue;
        int x = 277 - sx + (int)roundf(m->at.pos[0] * scale / 4096),
            y = 223 + sy - (int)roundf(m->at.pos[1] * scale / 4096);
        if (x < 23 || x > 531 || y < 72 || y > 372)
            continue;
        u32 col = m->discovered ? gold : silver;
        diamond(x, y, 6, ink);
        diamond(x, y, 5, col);
        if (m->discovered)
            diamond(x, y, 3, col);
        int row = (y - 63) / 54, l = (x - 14) / 106;
        if (y < 350 && x >= 79 && x <= 475 && !used[row][l] && m->at.name[0]) {
            char name[48];
            snprintf(name, sizeof name, "%.45s", m->at.name);
            int top = (abs(x - player_x) < 87 && abs(y + 17 - player_y) < 30) ? y - 34 : y + 7;
            if (top < 64)
                continue;
            draw_text(x - 65, top + 2, 130, 19, ink, name);
            draw_text(x - 65, top, 130, 19, col, name);
            used[row][l] = 1;
            if (l)
                used[row][l - 1] = 1;
            if (l < 4)
                used[row][l + 1] = 1;
        }
    }
    int x = 277 + (int)roundf(px * scale) - sx, y = 223 - (int)roundf(py * scale) + sy;
    if (x > 30 && x < 524 && y > 79 && y < 367) {
        float a = sinf(f->map_heading), b = cosf(f->map_heading);
        for (int v = -8; v <= 14; v++)
            for (int u = -8; u <= 8; u++)
                if (abs(u) * 3 <= 14 - v && v >= -3 - abs(u))
                    pixel(x + roundf(a * v + b * u), y + roundf(-b * v + a * u), gold);
        diamond(x, y, 16, gold);
    }
    text(23, 68, 34, 22, silver, "N");
    diamond(40, 99, 4, gold);
    tile(54, 551, 85, 75, 68, "+", 32, 0);
    tile(55, 551, 160, 75, 68, "-", 32, 0);
    tile(56, 551, 235, 75, 68, "Find", 23, follow);
    char z[12];
    snprintf(z, sizeof z, "%dx", 1 << zoom);
    text(550, 328, 78, 25, muted, z);
}
void pad_panel(const OskAppFrame *f, double fps, int menu) {
    if (!screen)
        return;
    static u32 surface[HEIGHT * WIDTH], previous[HEIGHT * WIDTH];
    u32 *out = screen;
    int pitch = stride;
    screen = surface;
    stride = WIDTH;
    dirty = 0;
    if (SDL_TICKS_PASSED(SDL_GetTicks(), until))
        hot = -1;
    int name = state() == OSK_RM_NAME;
    box(0, 0, WIDTH, HEIGHT, ink);
    box(14, 50, 612, 1, line);
    diamond(320, 50, 5, gold);
    for (int i = 0; i < 3; i++) {
        diamond(192 - 12 * i, 25, 6 - i * 2, gold);
        diamond(448 + 12 * i, 25, 6 - i * 2, gold);
    }
    text(201, 6, 238, 30, silver, name ? "WHO ARE YOU?" : state() ? "CHARACTER" : "WORLD MAP");
    char buf[40];
    if (name) {
        const char *field = osk_racemenu_draft(session_character());
        size_t n = strlen(field);
        if (!field[strspn(field, " ")])
            snprintf(buf, sizeof buf, "Enter a name");
        else
            snprintf(buf, sizeof buf, "%zu / %u", n, OSK_CG_NAME_LEN - 1u);
    } else
        snprintf(buf, sizeof buf, "%.1f FPS", fps);
    if (physical && !SDL_TICKS_PASSED(SDL_GetTicks(), physical_until)) {
        diamond(493, 25, 6, gold);
        diamond(598, 25, 6, gold);
        text(500, 9, 91, 25, gold, physical);
    } else
        text(470, 12, 154, 21, name ? gold : muted, buf);
    if (f) {
        snprintf(buf, sizeof buf, chinese() ? "第%u天  %02d:%02d" : "Day %u   %02d:%02d", f->day, (int)f->hour,
                 (int)(f->hour * 60) % 60);
        text(10, 12, 165, 21, gold, buf);
    }
    if (name)
        keyboard();
    else {
        if (f)
            chart(f);
        else
            text(10, 200, 620, 24, gold, "Loading...");
        const char *title[] = {"A   Confirm", "B   Back", state() ? "Zoom" : "Items", state() ? "Done" : "Journal"};
        u32 masks[] = {OSK_BTN_CROSS, OSK_BTN_CIRCLE, state() ? OSK_BTN_TRIANGLE : 0, OSK_BTN_START};
        for (int i = 0; i < 4; i++)
            tile(50 + i, 12 + i * 155, 399, 151, 66, title[i], 24, held & masks[i]);
    }
    typing = name;
    screen = out;
    stride = pitch;
    int changed = 0;
    for (int y = 0; y < HEIGHT; y++) {
        u32 *src = surface + y * WIDTH, *old = previous + y * WIDTH;
        if (memcmp(src, old, WIDTH * 4)) {
            memcpy(out + y * pitch, src, WIDTH * 4);
            memcpy(old, src, WIDTH * 4);
            changed = 1;
        }
    }
    if (changed && option_on("OSK_TEST") && option_on("OSK_COMPANION")) {
        FILE *fp = fopen("/tmp/opensk-lower.tmp", "wb");
        if (fp) {
            fwrite(surface, 1, sizeof surface, fp);
            fclose(fp);
            rename("/tmp/opensk-lower.tmp", "/tmp/opensk-lower.rgba");
        }
    }
    (void)menu;
}
