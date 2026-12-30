#include "options.h"
#include "world/world.h"
#include "actor/actor.h"
#include "profile.h"
#include "app/app.h"
#include "display.h"
#include "render.h"
#include "session.h"
#include "input.h"
#include "app/quality.h"
#include "assets.h"
#include "platform/platform.h"
#include "core/jobs.h"
#include "ui/ui.h"
#include "osk_build_id.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <signal.h>
#include <SDL.h>
#include <sys/prctl.h>
#include <time.h>

static volatile sig_atomic_t stopped;
static void on_stop(int sig) {
    stopped = 1;
}
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}
static void capture(const u32 *pixels) {
    FILE *out = fopen("/tmp/opensk-shot.tmp", "wb");
    if (out) {
        size_t n = fwrite(pixels, 4, WIDTH * HEIGHT, out);
        if (fclose(out) == 0 && n == WIDTH * HEIGHT)
            rename("/tmp/opensk-shot.tmp", "/tmp/opensk-shot.rgba");
    }
}
static int finish_frame(u32 frame, int shot, double *gpu, double *present) {
    double start = now();
    const u32 *out = render_wait();
    if (!out)
        return 1;
    double ready = now();
    *gpu += ready - start;
    if (shot && (!(frame % 48) || shot > 1))
        capture(out);
    int ok = display_present(out);
    *present += now() - ready;
    if (!ok)
        perror("flip");
    return ok;
}
int main(int argc, char **argv) {
    signal(SIGTERM, on_stop);
    signal(SIGINT, on_stop);
    signal(SIGHUP, on_stop);
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    setvbuf(stdout, NULL, _IOLBF, 0);
    fprintf(stderr, "OpenSK BananaOS %s\n", OSK_BUILD_ID);
    const char *mode = getenv("OSK_MODE");
    if (mode && strcmp(mode, "intro") && strcmp(mode, "river") && strcmp(mode, "title")) {
        fprintf(stderr, "OSK_MODE expects title, intro or river\n");
        return 2;
    }
    u32 limit = 0;
    if (argc > 1) {
        char *end = NULL;
        unsigned long n = strtoul(argv[1], &end, 10);
        if (argc > 2 || !n || n > UINT32_MAX || *end) {
            fprintf(stderr, "usage: opensk [positive_frame_limit]\n");
            return 2;
        }
        limit = (u32)n;
    }
    const char *duration = getenv("OSK_SECONDS");
    double seconds = 0;
    if (duration) {
        char *end = NULL;
        seconds = strtod(duration, &end);
        if (!isfinite(seconds) || seconds <= 0 || *end) {
            fprintf(stderr, "OSK_SECONDS expects a positive duration\n");
            return 2;
        }
    }
    if (osk_platform_init() != OSK_OK)
        return 1;
    if (osk_jobs_init(2) != OSK_OK) {
        osk_platform_shutdown();
        return 1;
    }
    OskAppConfig cfg;
    osk_app_default_config(&cfg);
    cfg.occlusion_measure = option_on("OSK_OCC_PROBE");
    cfg.data_root = osk_data_root();
    int graphics = !option_on("OSK_HEADLESS");
    if (!graphics && !limit && !seconds)
        limit = 300;
    if (graphics) {
        if (!display_open()) {
            perror("display");
            display_close();
            osk_jobs_shutdown();
            osk_platform_shutdown();
            return 1;
        }
        pad_open();
        render_open();
    }
    cfg.gpu = assets_open(graphics ? render_drop : NULL);
    char audio_path[512];
    int len = snprintf(audio_path, sizeof audio_path, "%ssounds.osk", cfg.data_root);
    cfg.no_audio =
        !graphics || option_on("OSK_MUTE") || len < 0 || len >= (int)sizeof audio_path || access(audio_path, R_OK) != 0;
    if (!cfg.no_audio && SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        fprintf(stderr, "audio init: %s\n", SDL_GetError());
        cfg.no_audio = 1;
    }
    OskQuality quality;
    rgds_quality(&quality, OSK_QUALITY_M3);
    osk_app_apply_quality(&cfg, &quality);
    int depth_only = cloud_depth_enabled();
    if (depth_only) {
        setenv("OSK_OCC_NEON", "1", 1);
        setenv("OSK_CORE3", "0", 1);
        osk_world_cloud_depth_only(1);
    }
    int initialized = 0, error = 1;
    u32 peak = 0, frames = 0;
    double start = now();
    if (osk_app_init(&cfg) != OSK_OK) {
        fprintf(stderr, "app init failed\n");
        goto done;
    }
    initialized = 1;
    int occ = option_on("OSK_STATIC_OCC");
    if (occ || depth_only)
        osk_actors_set_occ_test(NULL);
    if (!session_open(cfg.data_root, mode ? mode : (graphics ? NULL : "river"))) {
        fprintf(stderr, "session: cannot start save worker\n");
        goto done;
    }
    fprintf(stderr, "init %.2fs\n", now() - start);
    int shot = option_on("OSK_CAPTURE");
    int verify = option_on("OSK_VERIFY");
    u32 verify_interval = optimization_stage() >= 7 ? 23 : 120;
    int matrix =
        (option_on("OSK_TRIAL8") || option_on("OSK_MATRIX") || option_on("OSK_TRIAL6") || option_on("OSK_TRIAL7")) &&
        option_on("OSK_TEST");
    static const u32 poses8[] = {64, 159, 165, 167, 169, 231}, poses7[] = {64, 159, 168, 231},
                     poses6[] = {64, 159, 231};
    const u32 *poses = option_on("OSK_EIGHT")                                ? poses8
                       : (option_on("OSK_SEVEN") || option_on("OSK_TRIAL7")) ? poses7
                                                                             : poses6;
    unsigned pose_count = poses == poses8 ? 6 : poses == poses7 ? 4 : 3;
    unsigned pose = 0;
    int serial = option_on("OSK_SERIAL") || verify || matrix;
    fprintf(stderr, "run mode=%s serial=%d capture=%d audio=%d test=%d reference=%d verify=%d\n",
            mode ? mode : (graphics ? "title" : "river"), serial, shot, !cfg.no_audio, option_on("OSK_TEST"),
            option_on("OSK_REFERENCE"), verify);
    if (graphics && !serial && option_on("OSK_FLIPS"))
        display_track(start);
    double last = now(), printed = last;
    u32 old_frames = 0;
    error = 0;
    double fps = 0, game = 0, record = 0, gpu = 0, present = 0;
    while (!stopped && !session_exit() && (!limit || frames < limit)) {
        OskInput in = {0};
        int quick = 0;
        if (graphics && !pad_poll(&in, &quick))
            break;
        double t = now();
        float dt = graphics ? fminf(.1f, fmaxf(.001f, t - last)) : 1.f / 30.f;
        last = t;
        if (quick || osk_ui_active())
            render_invalidate_clouds();
        const OskAppFrame *f = session_step(in, quick, dt);
        if (!f) {
            error = 1;
            break;
        }
        if (peak < f->draws.count)
            peak = f->draws.count;
        frames++;
        if (graphics) {
            double a = now();
            game += a - t;
            if (verify && !(frames % verify_interval) && !osk_ui_active() && f->draws.count)
                render_verify(f, frames);
            if (!verify && !osk_ui_active())
                render_predict(f->draws.count);
            if (matrix && pose < pose_count && t - start >= poses[pose] && !osk_ui_active() && f->draws.count) {
                double before = now();
                render_matrix(f, poses[pose++]);
                double elapsed = now() - before;
                a += elapsed;
                start += elapsed;
                last += elapsed;
                printed += elapsed;
            }
            render_start();
            session_draw(dt);
            const double b = now();
            record += b - a;
            if (!serial && !finish_frame(frames - 1, shot, &gpu, &present)) {
                error = 1;
                break;
            }
            const double submit = now();
            render_submit();
            gpu += now() - submit;
            if ((serial || frames == limit) &&
                !finish_frame(frames, shot + (shot && frames == limit), &gpu, &present)) {
                error = 1;
                break;
            }
            if (frames % 12 == 1 || pad_dirty()) {
                double panel = now();
                pad_panel(f, fps, osk_ui_active());
                present += now() - panel;
            }
        } else
            usleep(10000);
        double end = now();
        int timed = seconds > 0 && end - start >= seconds;
        if (end - printed >= 2.0 || frames == limit || timed) {
            fps = (frames - old_frames) / (end - printed);
            fprintf(stderr,
                    "f=%u fps=%.2f pos %.1f %.1f %.1f list=%u draws=%u land=%u skin=%u tris=%u skip=%u miss=%u live=%u "
                    "ui=%d q=%u particles=%u culled=%u sun=%u lod=%u actorlod=%u back=%u saved=%u ring=%u batch=%u "
                    "time=%.2f\n",
                    frames, (frames - old_frames) / (end - printed), f->player_pos[0], f->player_pos[1],
                    f->player_pos[2], f->draws.count, stats.draws, stats.land, stats.skinned, stats.triangles,
                    stats.skipped, stats.misses, assets.live, (int)osk_ui_screen(), stats.quads, stats.particles,
                    stats.culled, stats.sun_only, stats.lod, stats.actor_lod, stats.back, stats.saved,
                    stats.terrain_lod, stats.batched, end - start);
            if (occ || (depth_only && option_on("OSK_TEST"))) {
                const OskWorldStats *s = osk_world_stats();
                fprintf(stderr, "occ active=%d tested=%u culled=%u draws=%u us=%u\n", osk_world_occ_neon_active(),
                        s->occ_refs_tested, s->occ_refs_culled, s->occ_draws_culled, s->occ_us);
            }
            double scale = 1000.0 / (frames - old_frames);
            if (graphics && !osk_ui_active() && !verify)
                fprintf(stderr, "pressure=%.3f terrain=%u distant=%u actor=%u other=%u\n",
                        render_budget(scale * (game + record + gpu)), stats.category[0], stats.category[1],
                        stats.category[2], stats.category[3]);
            if (graphics)
                fprintf(stderr, "ms game=%.2f record=%.2f submit_wait=%.2f present=%.2f\n", scale * game,
                        scale * record, scale * gpu, scale * present);
            printed = end;
            old_frames = frames;
            game = record = gpu = present = 0;
            if (timed)
                break;
        }
    }
    if (graphics && !finish_frame(frames, shot ? 2 : 0, &gpu, &present))
        error = 1;
    session_close();
done:
    if (initialized)
        osk_app_shutdown();
    osk_jobs_shutdown();
    assets_close();
    if (graphics) {
        render_close();
        pad_close();
        display_close();
    }
    osk_platform_shutdown();
    fprintf(stderr, "exit frames=%u peak_draws=%u\n", frames, peak);
    return error || assets.invalid ? 1 : 0;
}
