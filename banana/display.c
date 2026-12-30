/* Two displays, one DRM master. The front end owns its original CRTCs. */
#include "options.h"
#include "display.h"
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

typedef struct FB {
    uint32_t id, handle, pitch;
    size_t size;
    uint8_t *map;
} FB;
typedef struct Panel {
    uint32_t connector;
    drmModeCrtc *old;
    FB fb[SCANOUT_COUNT];
    int active;
} Panel;
static int fd = -1, index_;
static Panel top, bottom;

static int make_fb(FB *fb) {
    struct drm_mode_create_dumb c = {.width = WIDTH, .height = HEIGHT, .bpp = 32};
    if (drmIoctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &c))
        return 0;
    fb->handle = c.handle;
    fb->pitch = c.pitch;
    fb->size = c.size;
    struct drm_mode_map_dumb m = {.handle = c.handle};
    if (drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &m))
        return 0;
    fb->map = mmap(NULL, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, m.offset);
    if (fb->map == MAP_FAILED) {
        fb->map = NULL;
        return 0;
    }
    uint32_t handles[4] = {c.handle}, pitches[4] = {c.pitch}, offsets[4] = {0};
    memset(fb->map, 0, c.size);
    return !drmModeAddFB2(fd, WIDTH, HEIGHT, DRM_FORMAT_XBGR8888, handles, pitches, offsets, &fb->id, 0);
}
static int panel_open(Panel *p, int port) {
    char path[96];
    snprintf(path, sizeof path, "/sys/class/drm/card0-DSI-%d/connector_id", port);
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    int ok = fscanf(f, "%u", &p->connector);
    fclose(f);
    if (ok != 1)
        return 0;
    drmModeConnector *c = drmModeGetConnector(fd, p->connector);
    if (!c)
        return 0;
    drmModeEncoder *e = drmModeGetEncoder(fd, c->encoder_id);
    drmModeFreeConnector(c);
    if (!e)
        return 0;
    p->old = drmModeGetCrtc(fd, e->crtc_id);
    drmModeFreeEncoder(e);
    if (!p->old || !p->old->mode_valid || p->old->width != WIDTH || p->old->height != HEIGHT)
        return 0;
    fprintf(stderr, "DSI-%d crtc=%u %ux%u\n", port, p->old->crtc_id, p->old->width, p->old->height);
    return make_fb(p->fb);
}
static int activate(Panel *p) {
    if (drmModeSetCrtc(fd, p->old->crtc_id, p->fb[0].id, 0, 0, &p->connector, 1, &p->old->mode))
        return 0;
    p->active = 1;
    return 1;
}
int display_open(void) {
    if (option_on("OSK_OFFSCREEN"))
        return 1;
    fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (fd < 0 || (!drmIsMaster(fd) && drmSetMaster(fd)))
        return 0;
    if (!panel_open(&top, 2))
        return 0;
    for (int k = 1; k < SCANOUT_COUNT; k++)
        if (!make_fb(&top.fb[k]))
            return 0;
    if (panel_open(&bottom, 1) && top.old->crtc_id != bottom.old->crtc_id)
        activate(&bottom);
    return 1;
}
/* Store timestamps in memory; writing logs in the callback distorts pacing. */
static struct {
    unsigned seq;
    int64_t us;
} events[20000];
static unsigned event_count;
static int64_t origin;
void display_track(double start) {
    uint64_t mono = 0;
    if (fd < 0 || drmGetCap(fd, DRM_CAP_TIMESTAMP_MONOTONIC, &mono) || !mono)
        return;
    origin = (int64_t)(start * 1e6);
    event_count = 0;
}
static void flip(int d, unsigned seq, unsigned s, unsigned us, void *ctx) {
    if (origin && event_count < sizeof events / sizeof events[0]) {
        events[event_count].seq = seq;
        events[event_count++].us = (int64_t)s * 1000000 + us - origin;
    }
    *(int *)ctx = 1;
}
int display_prime(int index, uint32_t *size) {
    int dma = -1;
    if (fd < 0 || index < 0 || index >= SCANOUT_COUNT)
        return -1;
    const FB *f = &top.fb[index];
    if (f->pitch != WIDTH * 4 || f->size > UINT32_MAX)
        return -1;
    if (drmPrimeHandleToFD(fd, f->handle, DRM_CLOEXEC | DRM_RDWR, &dma))
        return -1;
    *size = (uint32_t)f->size;
    return dma;
}
int display_index(void) {
    return index_;
}
const uint32_t *display_pixels(void) {
    return (const uint32_t *)top.fb[index_].map;
}

/* At most one pending flip, one scanned out and one for Vulkan to fill.
 * Wait for the last flip before queueing another, never on the draw path. */
static int ready = 1;
static int wait_flip(void) {
    drmEventContext c = {.version = 2, .page_flip_handler = flip};
    while (!ready) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        int r = poll(&p, 1, 1500);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0 || !(p.revents & POLLIN) || drmHandleEvent(fd, &c))
            return 0;
    }
    return 1;
}
int display_present(const uint32_t *pixels) {
    if (fd < 0)
        return 1;
    if (!wait_flip())
        return 0;
    FB *f = &top.fb[index_];
    if (pixels != display_pixels())
        for (int y = 0; y < HEIGHT; ++y)
            memcpy(f->map + y * f->pitch, pixels + y * WIDTH, WIDTH * 4);
    if (!top.active) {
        if (!activate(&top))
            return 0;
    } else {
        if (drmModePageFlip(fd, top.old->crtc_id, f->id, DRM_MODE_PAGE_FLIP_EVENT, &ready))
            return 0;
        ready = 0;
    }
    index_ = (index_ + 1) % SCANOUT_COUNT;
    return 1;
}
uint32_t *display_lower(int *pitch) {
    if (!bottom.active)
        return NULL;
    *pitch = bottom.fb[0].pitch;
    return (uint32_t *)bottom.fb[0].map;
}
static void panel_close(Panel *p) {
    if (p->active && p->old->buffer_id &&
        drmModeSetCrtc(fd, p->old->crtc_id, p->old->buffer_id, p->old->x, p->old->y, &p->connector, 1, &p->old->mode))
        perror("DRM restore");
    if (p->old)
        drmModeFreeCrtc(p->old);
    for (int i = 0; i < SCANOUT_COUNT; ++i) {
        FB *f = &p->fb[i];
        if (f->id)
            drmModeRmFB(fd, f->id);
        if (f->map)
            munmap(f->map, f->size);
        if (f->handle) {
            struct drm_mode_destroy_dumb destroy = {.handle = f->handle};
            drmIoctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy);
        }
    }
}
void display_close(void) {
    if (fd < 0)
        return;
    wait_flip();
    if (origin && top.old) {
        const drmModeModeInfo *m = &top.old->mode;
        fprintf(stderr, "scan events=%u clock=%u htotal=%u vtotal=%u\n", event_count, m->clock, m->htotal, m->vtotal);
        for (unsigned i = 0; i < event_count; i++)
            fprintf(stderr, "flip %u %lld\n", events[i].seq, (long long)events[i].us);
        origin = 0;
    }
    panel_close(&bottom);
    panel_close(&top);
    close(fd);
    fd = -1;
}
