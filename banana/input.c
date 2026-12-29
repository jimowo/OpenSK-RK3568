#include "options.h"
#include "input.h"
#include "display.h"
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
static int tap(void) {
    static int x = -1, y = -1, slot, pending;
    struct input_event e;
    while (touch >= 0 && read(touch, &e, sizeof e) == sizeof e) {
        if (e.type == EV_ABS) {
            if (e.code == ABS_MT_SLOT)
                slot = e.value;
            if (slot)
                continue;
            if (e.code == ABS_MT_TRACKING_ID)
                pending = e.value >= 0;
            if (e.code == ABS_MT_POSITION_X)
                x = e.value;
            if (e.code == ABS_MT_POSITION_Y)
                y = e.value;
        }
        if (e.type == EV_SYN && e.code == SYN_REPORT && pending) {
            pending = 0;
            if (x >= 16 && x < 624 && y >= 218 && y < 408)
                return ((y - 218) / 95) * 2 + (x >= 320);
        }
    }
    return -1;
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
    int button = tap();
    if (button == 0)
        in->buttons |= OSK_BTN_CROSS;
    if (button == 1)
        in->buttons |= OSK_BTN_CIRCLE;
    if (button == 2)
        *shortcut = OSK_MENU_SHORTCUT_INVENTORY;
    if (button == 3)
        in->buttons |= OSK_BTN_START;
    in->pressed = in->buttons & ~prev;
    prev = in->buttons;
    return 1;
}
void pad_close(void) {
    if (touch >= 0)
        close(touch);
    if (pad)
        SDL_JoystickClose(pad);
    SDL_Quit();
}
void pad_panel(const OskAppFrame *f, double fps, int menu) {
    if (!screen)
        return;
    static u32 surface[HEIGHT * WIDTH];
    u32 *out = screen;
    int pitch = stride;
    screen = surface;
    stride = WIDTH;
    const u32 paper = 0xeaf2f7, gold = 0x87cfe9, light = 0xb7b5a5;
    box(0, 0, WIDTH, HEIGHT, 0x19110c);
    label(24, 24, 4, paper, "OPENSK");
    label(204, 32, 2, gold, "BANANAOS");
    box(24, 75, 592, 2, 0x4e4036);
    char line[96];
    snprintf(line, sizeof line, "%4.1f FPS", fps);
    label(454, 26, 3, gold, line);
    if (f) {
        snprintf(line, sizeof line, "DAY %u    %02d:%02d    %s", f->day, (int)f->hour, (int)(f->hour * 60) % 60,
                 menu          ? "MENU"
                 : f->interior ? "INTERIOR"
                               : "OUTDOORS");
        label(24, 104, 3, paper, line);
        snprintf(line, sizeof line, "X %.0f    Y %.0f    Z %.0f", f->player_pos[0], f->player_pos[1], f->player_pos[2]);
        label(24, 159, 2, light, line);
    } else
        label(24, 128, 3, gold, "LOADING THE WORLD...");
    static const char *const names[] = {"A  CONFIRM", "B  BACK", "ITEMS", "JOURNAL"};
    for (int i = 0; i < 4; i++) {
        int x = 16 + i % 2 * 304, y = 218 + i / 2 * 95;
        box(x + 5, y + 4, 294, 85, i == 0 ? 0x504d25 : 0x3b2c1f);
        label(x + 25, y + 35, 3, paper, names[i]);
    }
    label(24, 440, 2, light, "HOLD START + SELECT TO EXIT");
    screen = out;
    stride = pitch;
    for (int y = 0; y < HEIGHT; y++)
        memcpy(out + y * pitch, surface + y * WIDTH, WIDTH * 4);
}
