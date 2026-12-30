/* BananaOS session and front end. Platform-neutral paths adapted from
 * engine/app/vita/main_vita.c in OpenSK-Vita v1.3.0 (MIT, see LICENSE). */
#include "options.h"
#include "profile.h"
#include "session.h"
#include "render.h"
#include <stdarg.h>
#include <sys/stat.h>
#include "asset/resource.h"
#include "app/app_saves.h"
#include "app/quality.h"
#include "core/log.h"
#include "core/profile.h"
#include "dialogue/dialogue.h"
#include "chargen/chargen.h"
#include "app/app_skills.h"
#include "game/settings.h"
#include "game/skills.h"
#include "game/stats.h"
#include "hud/hud.h"
#include <osk/hud.h>
#include "platform/file.h"
#include "platform/input.h"
#include "platform/platform.h"
#include "inventory/inventory.h"
#include "quest/quest.h"
#include "save/save.h"
#include "ui/racemenu.h"
#include "ui/menu_art.h"
#include "ui/menu_input.h"
#include "ui/ui.h"
#include "ui/ui_data.h"
#include "ui/ui_loading.h"
#include "ui/ui_model.h"
#include "ui/ui_swf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define IMG_CAP (4u << 20) /* largest save image (Riverwood after the opening: ~0.25 MB) */

static int quit, free_cam, map_open;
static const OskAppFrame *F, *map;
static OskUiContext ctx;
static void debug_text(int x, int y, u32 color, const char *fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    overlay_text(NULL, x, y, color, buf);
}
static void sprite(int id, float x, float y, float w, float h, float u0, float v0, float u1, float v1, u32 color) {
    ui_poly(id, &(SwfQuad){.x = {x, x + w, x + w, x},
                           .y = {y, y, y + h, y + h},
                           .u0 = u0,
                           .v0 = v0,
                           .u1 = u1,
                           .v1 = v1,
                           .rgba = color});
}
static int art_image(const u8 *buf, const OskHudImage *im) {
    return ui_image(&(SwfImage){im->width, im->height, im->format == OSK_HUD_IMG_A8, buf + im->data_off});
}
static int s_hud_img[4];
/* A quad of an OskHudList; `img`: the GPU's images of its file, the first of them number `first` (a letter brings its
 * own). */
static void hud_quad(const OskHudQuad *q, const int *img, u32 first, u32 n) {
    const int id = q->image & OSK_HUD_LETTERS                  ? (int)(q->image & ~OSK_HUD_LETTERS)
                   : q->image >= first && q->image - first < n ? img[q->image - first]
                                                               : 0;
    if (id > 0)
        sprite(id, q->x, q->y, q->w, q->h, q->u0, q->v0, q->u1, q->v1, q->rgba);
}
static OskHudList s_text_list; /* T-HUD scratch for menu / dialogue text in the original font */

static void flush_text_list(void) {
    for (u32 i = 0; i < s_text_list.quad_count; i++)
        hud_quad(&s_text_list.quads[i], s_hud_img, 0, 4);
    s_text_list.quad_count = 0;
}

/* One line of menu text: the original $EverywhereMediumFont when hud.osk is loaded (debug font otherwise). The UI
 * lays out on a 12x16 debug-glyph grid; the Skyrim font is narrower, so lines start at the same x. */
static void sky_text(int x, int y, u32 rgba, const char *s) {
    s_text_list.quad_count = 0;
    if (osk_hud_text(&s_text_list, "$EverywhereMediumFont", 16.5f, (f32)x - 1.5f, (f32)y - 3.f, 950.f - (f32)x, 0, rgba,
                     s) == 0)
        flush_text_list();
    else
        debug_text(x, y, rgba, "%s", s);
}

static void draw_ui_text(void *user, int x, int y, u32 rgba, const char *s) {
    (void)user;
    sky_text(x, y, rgba, s);
}
static int s_rm_img[2];
static OskRaceMenu *s_rm;
OskRaceMenu *session_character(void) {
    return s_rm;
}
static OskHudList s_rm_list;
static struct {
    int open, changed;
    u32 wait, drain_buttons;
} RM;
static int rm_look_ready(const OskCgLook *look) {
    if (!osk_cg_prefetch(look) && ++RM.wait < 60u)
        return 0;
    RM.wait = 0;
    return 1;
}

static void rm_art_load(const char *root) {
    OskFile f;
    char path[300];
    snprintf(path, sizeof path, "%sracemenu.osk", root);
    if (osk_file_open(&f, path) != OSK_OK) {
        OSK_LOGI("racemenu: no racemenu.osk (menu without art)");
        return;
    }
    u32 n = (u32)osk_file_size(&f);
    u8 *buf = n ? (u8 *)malloc(n) : NULL; /* kept for the process lifetime (sprite / glyph tables) */
    int ok = buf && osk_file_read_at(&f, 0, buf, n) == (s64)n;
    osk_file_close(&f);
    s_rm = s_rm ? s_rm : osk_racemenu_create();
    if (!ok || !s_rm || osk_racemenu_set_art(s_rm, buf, n, 4) != 0) {
        OSK_LOGW("racemenu: racemenu.osk invalid (%u bytes)", (unsigned)n);
        free(buf);
        return;
    }
    const OskHudFile *h = (const OskHudFile *)buf;
    const OskHudImage *im = (const OskHudImage *)(buf + h->images_off);
    for (u32 i = 0; i < h->image_count && i < 2; i++) {
        s_rm_img[i] = art_image(buf, &im[i]);
        if (s_rm_img[i] <= 0)
            OSK_LOGW("racemenu: image %u upload failed", (unsigned)i);
    }
    OSK_LOGI("racemenu: art %u bytes, %u sprites, %u fonts, images %ux%u + %ux%u", (unsigned)n,
             (unsigned)h->sprite_count, (unsigned)h->font_count, im[0].width, im[0].height,
             h->image_count > 1 ? im[1].width : 0, h->image_count > 1 ? im[1].height : 0);
}
static u32 rm_buttons(u32 b) {
    u32 o = 0;
    if (b & OSK_BTN_UP)
        o |= OSK_RM_BTN_UP;
    if (b & OSK_BTN_DOWN)
        o |= OSK_RM_BTN_DOWN;
    if (b & OSK_BTN_LEFT)
        o |= OSK_RM_BTN_LEFT;
    if (b & OSK_BTN_RIGHT)
        o |= OSK_RM_BTN_RIGHT;
    if (b & OSK_BTN_CROSS)
        o |= OSK_RM_BTN_CROSS;
    if (b & OSK_BTN_CIRCLE)
        o |= OSK_RM_BTN_CIRCLE;
    if (b & OSK_BTN_SQUARE)
        o |= OSK_RM_BTN_SQUARE;
    if (b & OSK_BTN_TRIANGLE)
        o |= OSK_RM_BTN_TRIANGLE;
    if (b & OSK_BTN_L)
        o |= OSK_RM_BTN_LT;
    if (b & OSK_BTN_R)
        o |= OSK_RM_BTN_RT;
    if (b & OSK_BTN_START)
        o |= OSK_RM_BTN_START;
    return o;
}
static int rm_frame(const OskInput *in, f32 dt) {
    if (!RM.open) {
        int new_game = 0;
        if (!osk_app_race_menu_requested())
            return 0;
        OskCgLook first;
        osk_racemenu_first_look((const OskCgLook *)osk_app_player_look(), &first);
        if (!rm_look_ready(&first) || !osk_app_take_race_menu_request(&new_game))
            return 0;
        if (!s_rm)
            s_rm = osk_racemenu_create();
        if (!s_rm)
            return 0;
        osk_racemenu_open(s_rm, (const OskCgLook *)osk_app_player_look(), new_game);
        osk_racemenu_use_osk(s_rm);
        osk_ui_open(OSK_UI_NONE);
        osk_app_pause(0);
        RM.open = 1;
        OSK_LOGI("racemenu: open (%s)", new_game ? "new game" : "settings");
    }
    OskRaceMenuInput ri;
    memset(&ri, 0, sizeof ri);
    { /* the left stick works as the d-pad (up is up) */
        static u32 was;
        u32 st = 0;
        if (in->ly > 0.5f)
            st |= OSK_RM_BTN_UP;
        else if (in->ly < -0.5f)
            st |= OSK_RM_BTN_DOWN;
        else if (in->lx > 0.5f)
            st |= OSK_RM_BTN_RIGHT;
        else if (in->lx < -0.5f)
            st |= OSK_RM_BTN_LEFT;
        ri.pressed = rm_buttons(in->pressed) | (st & ~was);
        ri.held = rm_buttons(in->buttons) | st;
        was = st;
    }
    ri.lx = in->lx;
    osk_racemenu_update(s_rm, &ri, dt > 0.1f ? 0.1f : dt);
    if (osk_racemenu_take_ime_request(s_rm))
        osk_racemenu_use_osk(s_rm);
    if (osk_racemenu_take_dirty(s_rm))
        RM.changed = 1;
    if (RM.changed && rm_look_ready(osk_racemenu_look(s_rm))) {
        RM.changed = 0;
        osk_app_set_player_look((const struct OskCgLook *)osk_racemenu_look(s_rm));
    }
    if (osk_racemenu_state(s_rm) == OSK_RM_DONE) {
        osk_app_set_player_look((const struct OskCgLook *)osk_racemenu_look(s_rm));
        RM.changed = 0;
        if (option_on("OSK_COMPANION"))
            fprintf(stderr, "companion name applied=%d bytes=%zu\n",
                    osk_app_player_look() && !strcmp(osk_app_player_look()->name, osk_racemenu_look(s_rm)->name),
                    strlen(osk_racemenu_look(s_rm)->name));
        osk_cg_prefetch_end();
        osk_racemenu_close(s_rm);
        osk_app_race_menu_camera(0);
        osk_app_race_menu_closed();
        RM.open = 0;
        RM.drain_buttons = in ? in->buttons : 0u; /* swallow closing press/hold until physically released */
        return 1; /* keep input zeroed on the close frame so START/CROSS/SQUARE never leak into gameplay */
    }
    osk_app_race_menu_camera(1);
    return 1;
}

static void rm_draw(void) {
    osk_racemenu_build(s_rm, &s_rm_list);
    for (u32 i = 0; i < s_rm_list.rect_count; i++) {
        const OskHudRect *r = &s_rm_list.rects[i];
        ui_rect(r->x, r->y, r->w, r->h, r->rgba);
    }
    for (u32 i = 0; i < s_rm_list.quad_count; i++)
        hud_quad(&s_rm_list.quads[i], s_rm_img, 4, 2);
}
/* ------------------------------------------------------------------ session (U1) */
static struct {
    u32 settings_failed; /* writes of the settings that failed in a row: three tries */
    u8 *newgame;         /* state right after init = "New Game" */
    u32 newgame_size;
    int played; /* unpaused frames since boot / last new game */
    int settings_dirty;
    int pending_slot;    /* slot of an in-flight READ (-1 none) */
    OskSaveReload death; /* the player died: which saves were tried */
    OskMenuInput menu_input;
} S;

static void map_extra(void *user, OskSaveWriter *w) {
    (void)user;
    osk_ui_map_write_chunk(w);
}

static const char *race_name(u32 form) {
    int i = osk_cg_ready() ? osk_cg_race_find(form) : -1;
    const OskCgRace *r = i >= 0 ? osk_cg_race((u32)i) : NULL;
    return r ? osk_cg_str(r->name) : "";
}

static void talk_choose(u32 i) {
    osk_dialogue_choose(i);
}
static const OskUiTalk *ui_talk(void) {
    static OskUiTalk t;
    const OskDialogueView *v = osk_dialogue_view();
    t = (OskUiTalk){osk_dialogue_active(),
                    v->speaking,
                    v->speaker_name,
                    v->line,
                    v->turn,
                    v->nchoices,
                    v->choices,
                    v->choice_new,
                    talk_choose,
                    osk_dialogue_skip,
                    osk_dialogue_leave,
                    NULL,
                    NULL};
    return &t;
}

static void ui_context(OskUiContext *c, const OskAppFrame *F) {
    memset(c, 0, sizeof *c);
    memcpy(c->player_pos, F->player_pos, sizeof c->player_pos);
    /* camera forward in world space = -row 2 of the view matrix (right-handed view looking down -Z) */
    f32 fx = -F->view.view[8], fy = -F->view.view[9]; /* row 2 */
    c->player_heading = atan2f(fx, fy);
    c->world_form = F->interior ? 0x3C : F->location_form;
    c->interior_cell = F->interior ? F->location_form : 0;
    memcpy(c->map_pos, F->map_pos, sizeof c->map_pos);
    c->map_heading = F->map_heading;
    c->map_world = F->map_world;
    c->no_travel = osk_app_no_travel();
    c->place = osk_app_place();
    c->hour = F->hour;
    c->day = F->day;
    c->race_name = race_name;
    c->playtime_ms = osk_app_playtime_ms();
    c->quests = osk_quest_app_sys();
    c->skills = osk_app_player_skills(); /* T-SKILLS */
    c->level_up = osk_app_level_up;
    c->take_perk = osk_app_take_perk;
    c->has_perk = osk_app_has_perk;
    c->train = osk_app_train;
    c->crafted = osk_app_crafted;
    c->picked = osk_app_lock_picked;
    c->pick_broke = osk_app_pick_broke;
    c->take_book = osk_app_take_book;
    c->magic = osk_app_ui_magic();
    c->talk = ui_talk();
    const OskCgLook *look = osk_app_player_look();
    c->player_name = look ? look->name : NULL;
    const OskAppCombatInfo *ci = osk_app_combat_info();
    memcpy(c->av, ci->av, sizeof c->av);
    memcpy(c->av_max, ci->av_max, sizeof c->av_max);
    c->io_busy = osk_save_io_busy() || S.pending_slot >= 0 || osk_app_saves_busy();
    c->dragon_souls = osk_app_dragon_souls();
    c->player_race = osk_app_player_race();
    c->in_faction = osk_app_player_in_faction;
    c->get_av = osk_app_player_get_av;
    c->perks = osk_app_player_perks();
}

static OskQuality Q; /* what this console draws */
static float panel_scale(float value, float minimum, float maximum) {
    /* Keep the saved slider value and its upper limit. */
    return minimum + (value - 1.f) * (maximum - minimum) / (maximum - 1.f);
}
static void apply_settings(void) {
    const OskUiSettings *st = osk_ui_settings();
    OskAppOptions o = {.timescale = st->timescale,
                       .invert_y = st->invert_y,
                       .music_volume = st->music_volume,
                       .effects_volume = st->effects_volume,
                       .voice_volume = st->voice_volume,
                       .master_volume = st->master_volume,
                       .look = st->look,
                       .hud_opacity = st->hud_opacity,
                       .difficulty = st->difficulty,
                       .crosshair = st->crosshair,
                       .floating_markers = st->floating_markers,
                       .hud_scale = panel_scale(st->hud_scale, 1.25f, OSK_HUD_SCALE_MAX),
                       .subtitle_scale = panel_scale(st->subtitle_scale, 1.45f, OSK_HUD_SUBTITLE_SCALE_MAX),
                       .autosave_rest = st->autosave_rest,
                       .autosave_wait = st->autosave_wait,
                       .autosave_travel = st->autosave_travel,
                       .autosave_character = st->autosave_character,
                       .autosave_minutes = st->autosave_minutes,
                       .fade_actor = st->fade_actor,
                       .fade_item = st->fade_item,
                       .fade_object = st->fade_object,
                       .fov = st->fov};
    osk_app_apply_options(&o);
    if (Q.id != (u32)osk_quality_mode(st->mode)) {
        rgds_quality(&Q, osk_quality_mode(st->mode));
        osk_app_set_quality(&Q);
        osk_quality_log(&Q, "settings");
    }
}

static int save_now(int reason) {
    return osk_app_saves_now((OskAutosaveReason)reason);
}

static void start_load(int slot) {
    if (osk_save_io_read(slot) == OSK_OK) {
        S.pending_slot = slot;
        if (slot == OSK_SAVE_SLOT_QUICK)
            osk_app_message(ui_text("sQuickLoading", "Quickloading..."));
    } else
        osk_app_message(ui_text("sSaveGameDeviceError", "The save/load operation failed."));
}

/* The running game is as it was: the box says why the save was refused. */
static void load_failed(OskResult r) {
    static const char *const ok[] = {"Ok"};
    osk_ui_box(r == OSK_ERR_UNSUPPORTED ? "This save is from a newer version of OpenSK-Vita and cannot be loaded."
               : r == OSK_ERR_FORMAT
                   ? ui_text("sSaveGameCorruptMenuMessage", "The save game is corrupt and cannot be loaded.")
                   : ui_text("sSaveGameDeviceError", "The save/load operation failed."),
               ok, 1, NULL, NULL);
}

static int apply_image(const void *data, u32 size, const char *what) {
    OskResult r = osk_app_load_state(data, size);
    if (r != OSK_OK) {
        OSK_LOGW("save: %s: %s", what,
                 r == OSK_ERR_FORMAT        ? "corrupt"
                 : r == OSK_ERR_UNSUPPORTED ? "from a newer version"
                                            : "its location is not in the data");
        load_failed(r);
        return 0;
    }
    OskSaveImage img;
    if (osk_save_parse(data, size, &img) == OSK_OK)
        osk_ui_map_read_chunk(&img);
    osk_ui_open(OSK_UI_NONE);
    osk_app_pause(0);
    S.played = 1;
    OSK_LOGI("save: loaded %s", what);
    osk_save_autosave_drop();
    return 1;
}
static void death_frame(void) {
    int slot = -1;
    if (S.pending_slot >= 0 && !S.death.reading)
        return; /* the player picked a save meanwhile */
    const OskReloadStep st = osk_save_reload_tick(&S.death, osk_app_death_over(), &slot);
    if (st == OSK_RELOAD_READING) {
        OSK_LOGI("death: loading slot %d", slot);
        S.pending_slot = slot;
    } else if (st == OSK_RELOAD_NONE_LEFT) {
        OSK_LOGI("death: no save to load: title screen");
        osk_ui_open(OSK_UI_TITLE);
        osk_app_pause(1);
    }
}

static void handle_io(void) {
    OskSaveIoResult r;
    if (!osk_save_io_poll(&r))
        return;
    if (r.op == OSK_SAVE_OP_WRITE && r.slot == OSK_SAVE_SLOT_SETTINGS) {
        if (r.result == OSK_OK)
            S.settings_failed = 0;
        else if (++S.settings_failed < 3u)
            S.settings_dirty = 1;
        else
            OSK_LOGW("save: the settings could not be written (%d)", (int)r.result);
    } else if (r.op == OSK_SAVE_OP_WRITE) {
        osk_app_saves_written(&r);
    } else if (r.op == OSK_SAVE_OP_READ && r.slot != OSK_SAVE_SLOT_SETTINGS) {
        OSK_LOGI("save: read slot %d %u bytes in %u us (worker) -> %d", r.slot, r.size, r.io_us, (int)r.result);
        S.pending_slot = -1;
        int ok = 0;
        if (r.result == OSK_OK) {
            u64 t0 = osk_time_us();
            ok = apply_image(r.data, r.size, r.slot == OSK_SAVE_SLOT_QUICK ? "QUICK SAVE" : "GAME");
            OSK_LOGI("save: apply %u us (game thread)", (unsigned)(osk_time_us() - t0));
        } else {
            load_failed(r.result);
        }
        if (!ok)
            osk_save_reload_failed(&S.death);
    }
    if (r.op != OSK_SAVE_OP_READ)
        osk_app_saves_index(osk_save_io_max_index()); /* scans happen after writes/deletes too */
}

/* I1: container transfers -> quest story event + log (engine/ui cannot call the app) */
static void ui_item_acquired(void *u, u32 form, s32 count, u32 ref, int stolen) {
    (void)u;
    osk_app_item_acquired(form, count, ref, stolen);
}
static void ui_item_stored(void *u, u32 form, s32 count, u32 ref) {
    (void)u;
    osk_app_item_stored(form, count, ref);
}

static int open_train(u32 ref, u32 npc) {
    OskRecNpc n;
    OskRecClas k;
    if (!ui_row("NPC_", npc, &n, sizeof n) || !ui_row("CLAS", n.klass, &k, sizeof k) || k.teaches < 0 ||
        k.teaches >= OSK_SKILL_COUNT || !k.max_training)
        return 0;
    osk_ui_open_train_npc(k.teaches, k.max_training, app_skills_name(k.teaches), ref, npc);
    return 1;
}

/* A menu with somebody: 1 = opened. */
static int actor_menu(int menu, u32 ref, u32 npc, const char *name) {
    if (menu == OSK_QMENU_CARRY)
        return osk_ui_open_container(ref, npc, OSK_CONT_KIND_CORPSE, 0, name, 0.f);
    if (menu == OSK_QMENU_TRAIN)
        return open_train(ref, npc);
    if (menu != OSK_QMENU_BARTER)
        return 0;
    const OskRecLookup *t = ui_tab("VEND");
    OskRecNpc nr;
    const OskCgLook *look = osk_app_player_look();
    const int p_fem = look ? (look->female != 0) : 0;
    const int m_fem = ui_row("NPC_", npc, &nr, sizeof nr) ? ((nr.acbs_flags & 1u) != 0) : 0;
    for (u32 i = 0; t && i < t->hdr.count; i++) { /* the faction that makes them a merchant */
        OskRecVend v;
        if (!osk_quest_in_faction(osk_quest_app_sys(), ref, t->keys[i]) || !osk_rec_lookup_row_at(t, i, &v, sizeof v) ||
            !v.base)
            continue;
        OskMerchantInfo mi;
        if (osk_merchant_info(t->keys[i], &mi))
            (void)osk_merchant_open(&mi, osk_app_game_days());
        const OskUiBarter b = {v.chest, v.base, v.list, v.not_list, v.only_stolen, name, (u8)(p_fem != m_fem),
                               0,       {0, 0}, ref};
        return osk_ui_open_barter(&b);
    }
    OSK_LOGW("menu: %08x has nothing to sell", (unsigned)ref);
    return 0;
}

static void open_rest(int sleep) {
    const char *no = osk_app_no_rest(sleep);
    if (no)
        osk_app_message(no);
    else
        osk_ui_open_wait(sleep), osk_app_pause(1);
}
static void use_furniture(u32 base) {
    OskRecFurn f;
    if (!ui_row("UFRN", base, &f, sizeof f))
        return;
    if (!f.sleep) {
        if (osk_app_combat_info()->in_combat)
            osk_app_message("You cannot use this while in combat.");
        else if (osk_ui_open_craft(base))
            osk_app_pause(1);
        return;
    }
    open_rest(1);
}

static void handle_event(OskUiEvent ev, const OskUiContext *c) {
    switch (ev.action) {
    case OSK_UI_ACT_RESUME:
        osk_app_pause(0);
        break;
    case OSK_UI_ACT_NEW_GAME:
        if (S.played && (!S.newgame_size || !apply_image(S.newgame, S.newgame_size, "NEW GAME")))
            break;
        osk_ui_open(OSK_UI_NONE);
        osk_app_pause(0);
        osk_ui_map_reset_discovered();
        osk_app_new_game(1);
        osk_stats_reset();
        S.played = 1;
        osk_app_set_player_look(NULL);
        break;
    case OSK_UI_ACT_MAGIC:
        osk_app_pause(0);
        osk_app_magic_menu();
        break;
    case OSK_UI_ACT_RACE_MENU: /* T-CHARGEN: Settings > Character */
        osk_ui_open(OSK_UI_NONE);
        osk_app_pause(0);
        osk_app_request_race_menu(0);
        break;
    case OSK_UI_ACT_CONTINUE:
    case OSK_UI_ACT_LOAD:
        start_load(ev.slot);
        break;
    case OSK_UI_ACT_SAVE:
        if (!osk_app_saves_make(ev.slot, c))
            osk_app_message(ui_text("sCantSaveNow", "You cannot save right now."));
        if (!osk_ui_active())
            osk_app_pause(0);
        break;
    case OSK_UI_ACT_FAST_TRAVEL: {
        const OskUiMarker *m;
        osk_app_pause(0);
        if ((u32)ev.slot < osk_ui_map_markers(&m)) {
            osk_app_fast_travel(m[ev.slot].at.world, m[ev.slot].at.arrive, m[ev.slot].at.heading); /* (saves first) */
        }
        break;
    }
    case OSK_UI_ACT_WAIT_BEGIN:
        osk_save_request_autosave((ev.slot & OSK_UI_HOUR_ASLEEP) ? OSK_AUTOSAVE_REST : OSK_AUTOSAVE_WAIT);
        break;
    case OSK_UI_ACT_WAIT_HOUR:
        osk_app_hour_passes(ev.slot & OSK_UI_HOUR_ASLEEP, ev.slot & OSK_UI_HOUR_FIRST, ev.slot & OSK_UI_HOUR_LAST);
        break;
    case OSK_UI_ACT_QUIT_TITLE:
        osk_app_pause(1);
        break;
    case OSK_UI_ACT_EXIT:
        quit = 1;
        break;
    case OSK_UI_ACT_OPTIONS_CHANGED:
        apply_settings();
        S.settings_dirty = 1;
        break;
    default:
        break;
    }
}
static void hud_art_load(const char *pak_root) {
    OskFile f;
    char path[300];
    snprintf(path, sizeof path, "%shud.osk", pak_root);
    if (osk_file_open(&f, path) != OSK_OK)
        return;
    u32 n = (u32)osk_file_size(&f);
    u8 *buf = n ? (u8 *)malloc(n) : NULL;
    if (!buf || osk_file_read_at(&f, 0, buf, n) != (s64)n || osk_hud_set_art(buf, n) != 0) {
        OSK_LOGW("hud: hud.osk invalid (%u bytes), rect HUD", (unsigned)n);
        osk_file_close(&f);
        free(buf);
        return;
    }
    osk_file_close(&f);
    const OskHudFile *h = (const OskHudFile *)buf;
    const OskHudImage *im = (const OskHudImage *)(buf + h->images_off);
    for (u32 i = 0; i < h->image_count && i < 4; i++) {
        s_hud_img[i] = art_image(buf, &im[i]);
        if (s_hud_img[i] <= 0) {
            OSK_LOGW("hud: image %u upload failed, rect HUD", (unsigned)i);
            osk_hud_set_art(NULL, 0);
            return;
        }
    }
    OSK_LOGI("hud: baked HUD %s %u bytes, %u sprites, %u fonts, %u kerning pairs", path, (unsigned)n,
             (unsigned)h->sprite_count, (unsigned)h->font_count, (unsigned)h->kern_count);
}
static int s_menu_img[2];
static OskHudList s_menu_list;
static void menu_art_load(const char *root) {
    OskFile f;
    char path[300];
    snprintf(path, sizeof path, "%smenus.osk", root);
    if (osk_file_open(&f, path) != OSK_OK) {
        OSK_LOGI("menus: no menus.osk, rect fallback");
        return;
    }
    u64 size = osk_file_size(&f);
    u32 n = size <= 16u * 1024u * 1024u ? (u32)size : 0;
    u8 *buf = n ? malloc(n) : NULL;
    int ok = buf && osk_file_read_at(&f, 0, buf, n) == n;
    osk_file_close(&f);
    OskHudView view;
    if (!ok || osk_hud_view_init(&view, buf, n, 0) || view.hdr->image_count != 2) {
        OSK_LOGW("menus: invalid menus.osk, rect fallback");
        free(buf);
        return;
    }
    for (u32 i = 0; i < 2; i++) {
        const OskHudImage *im = &view.images[i];
        s_menu_img[i] = art_image(buf, im);
        if (s_menu_img[i] <= 0) {
            OSK_LOGW("menus: image upload failed, rect fallback");
            free(buf);
            return;
        }
    }
    osk_ui_set_art(buf, n); /* retain validated tables for the process lifetime */
    OSK_LOGI("menus: %s %u bytes, %u sprites, %u fonts, images uploaded once", path, n, view.hdr->sprite_count,
             view.hdr->font_count);
}
static void menu_room(void) {
    osk_res_drop_cached();
} /* the world's things nobody looks at: they come back from the card */
static int menu_art_draw(const OskUiContext *ctx) {
    if (osk_ui_swf_draw())
        return 1;
    if (!osk_ui_build_art(&s_menu_list, ctx))
        return 0;
    for (u32 i = 0; i < s_menu_list.rect_count; i++) {
        const OskHudRect *r = &s_menu_list.rects[i];
        ui_rect(r->x, r->y, r->w, r->h, r->rgba);
    }
    for (u32 i = 0; i < s_menu_list.quad_count; i++)
        hud_quad(&s_menu_list.quads[i], s_menu_img, 0, 2);
    return 1;
}

/* The game's map movie requests a picture inside its window. Draw the
 * overhead camera there, then apply the exploration mask before its pins. */
static int fog_image;
static void map_picture(const u8 *fog) {
    enum { W = OSK_LOCAL_MAP_FOG_W, H = OSK_LOCAL_MAP_FOG_H };
    static u8 cached[W * H];
    if (fog_image && (!fog || memcmp(fog, cached, sizeof cached))) {
        ui_free(fog_image);
        fog_image = 0;
    }
    if (fog && !fog_image) {
        u8 mask[W * H];
        memcpy(cached, fog, sizeof cached);
        for (int k = 0; k < W * H; k++)
            mask[k] = 255 - fog[k];
        fog_image = ui_image(&(SwfImage){W, H, 1, mask});
    }
    osk_ui_swf_picture(fog ? 1 : 0);
}
static void movie_quad(int id, const SwfQuad *q) {
    if (q->img != SWF_PICTURE) {
        ui_poly(id, q);
        return;
    }
    if (!map || !map->view.local_map)
        return;
    render_map_inset(map, q);
    if (fog_image) {
        SwfQuad cover = *q;
        cover.rgba = 0xbf161310;
        cover.add = 0;
        ui_poly(fog_image, &cover);
    }
}

int session_open(const char *root, const char *mode) {
    const char *dir = option_on("OSK_TEST") ? "test-saves/" : "saves/";
    mkdir(dir, 0755);
    rgds_quality(&Q, OSK_QUALITY_M3);
    osk_ui_letters_load(root, ui_letter_page);
    hud_art_load(root);
    rm_art_load(root);
    memset(&S, 0, sizeof S);
    S.pending_slot = -1;
    S.newgame = (u8 *)malloc(IMG_CAP);
    osk_app_saves_init(NULL, IMG_CAP, map_extra, NULL);
    osk_app_set_save_now(save_now);
    osk_ui_init();
    osk_ui_settings_from_ini(osk_settings_ini());
    /* Spoken dialogue stays English. Saved player preferences still take precedence. */
    if (option_on("OSK_ZH"))
        osk_ui_settings()->subtitles_general = osk_ui_settings()->subtitles_dialogue = 1;
    osk_ui_set_notice(osk_app_message);
    menu_art_load(root);
    static const OskUiSwfHost swf_host = {
        ui_image, ui_free, movie_quad, osk_app_ui_sound, osk_app_item_sound, osk_app_ui_sound_loop, menu_room};
    osk_ui_swf_init(root, &swf_host);
    osk_ui_map_load(root);
    {
        const OskUiItemListener il = {ui_item_acquired, NULL, ui_item_stored};
        osk_ui_set_item_listener(&il);
    }
    if (osk_save_io_init(dir, IMG_CAP) != OSK_OK)
        return 0;
    {
        char path[256];
        snprintf(path, sizeof path, "%ssettings.oss", dir);
        u32 cap;
        u8 *img = osk_app_saves_image(&cap);
        s64 n = img ? osk_save_read_file(path, img, cap) : -1; /* load time: small sync read */
        if (n > 0 && osk_ui_settings_from_image(img, (u32)n))
            OSK_LOGI("save: settings loaded");
        if (option_on("OSK_ZH"))
            OSK_LOGI("zh-Hans subtitles general=%d dialogue=%d", osk_ui_settings()->subtitles_general,
                     osk_ui_settings()->subtitles_dialogue);
        apply_settings();
    }
    {
        OskSaveMeta m;
        memset(&m, 0, sizeof m);
        m.label = "NEW GAME";
        m.flags = OSK_SAVEF_NEW_GAME;
        u64 t0 = osk_time_us();
        S.newgame_size = S.newgame ? osk_app_save_state(S.newgame, IMG_CAP, &m, NULL, NULL) : 0;
        OSK_LOGI("save: new-game snapshot %u bytes in %u us", (unsigned)S.newgame_size, (unsigned)(osk_time_us() - t0));
        u8 *fit = S.newgame_size ? (u8 *)realloc(S.newgame, S.newgame_size) : NULL; /* the rest of the 4 MB goes back */
        if (fit)
            S.newgame = fit;
    }
    osk_save_io_scan();
    if (mode && !strcmp(mode, "intro")) {
        osk_app_new_game(1);
        S.played = 1;
        if (option_on("OSK_TEST") && option_on("OSK_COMPANION"))
            osk_app_request_race_menu(1);
    } else if (!mode || strcmp(mode, "river")) {
        osk_ui_open(OSK_UI_TITLE);
        osk_app_pause(1);
    }
    osk_ui_help_enable(1);
    osk_app_lock_ui(1);
    osk_ui_box_enable(1);
    return 1;
}

static void persist_settings(void) {
    if (S.settings_dirty && !osk_save_io_busy()) {
        u32 cap;
        u8 *img = osk_app_saves_image(&cap);
        u32 n = img ? osk_ui_settings_image(img, cap) : 0;
        if (n && osk_save_io_write(OSK_SAVE_SLOT_SETTINGS, img, n) == OSK_OK)
            S.settings_dirty = 0;
    }
}

const OskAppFrame *session_step(OskInput in, int quick, float dt) {
    handle_io();
    osk_ui_tick_status(dt > 0.1f ? 0.1f : dt);
    const OskAppSavesFrame sf = {&ctx, dt, F ? (int)F->transition : OSK_APP_TRANSITION_NONE, S.pending_slot >= 0,
                                 !S.played || !F};
    osk_app_saves_frame(&sf);
    death_frame();
    persist_settings();
    if (RM.drain_buttons) {
        RM.drain_buttons &= in.buttons;
        in.buttons &= ~RM.drain_buttons;
        in.pressed &= ~RM.drain_buttons;
    }
    /* the player's own buttons (settings, Controls), where the game listens and not a menu */
    if (!osk_ui_active() && !osk_app_magic_menu_open() && !osk_app_race_menu_open() && !osk_dialogue_active())
        osk_ui_controls_apply(&in);
    OskMenuShortcut shortcut =
        osk_menu_input(&S.menu_input, &in, dt > .1f ? .1f : dt,
                       !osk_ui_active() && !osk_app_magic_menu_open() && !osk_app_race_menu_open() &&
                           !osk_dialogue_active() && /* (Skyrim's
                                                      * "Menu Mode" controls know neither the character menu nor the
                                                      * journal: a conversation is left with CIRCLE) */
                           F && F->transition == OSK_APP_TRANSITION_NONE);
    if (quick && !osk_ui_active() && !osk_dialogue_active() && F && !F->transition)
        shortcut = (OskMenuShortcut)quick;
    if (osk_app_player_dead()) { /* the dead open nothing but the system menu */
        shortcut = OSK_MENU_SHORTCUT_NONE;
        if (!osk_ui_active())
            in.pressed &= ~(u32)OSK_BTN_UP;
    }
    if (osk_app_beast_form() &&
        !osk_ui_active()) { /* a werewolf has no bag, spells or favorites: it waits, looks and pauses */
        const int menu = shortcut == OSK_MENU_SHORTCUT_MAGIC || shortcut == OSK_MENU_SHORTCUT_INVENTORY ||
                         shortcut == OSK_MENU_SHORTCUT_TWEEN || shortcut == OSK_MENU_SHORTCUT_KEY1 ||
                         shortcut == OSK_MENU_SHORTCUT_KEY2;
        if (menu || (in.pressed & OSK_BTN_UP))
            osk_app_beast_refuses();
        if (menu)
            shortcut = OSK_MENU_SHORTCUT_NONE;
        in.pressed &= ~(u32)OSK_BTN_UP;
    }
    if (rm_frame(&in, dt)) {
        memset(&in, 0, sizeof in); /* T-CHARGEN: the race menu owns the pad; the world keeps running */
    } else if (!osk_ui_active() && osk_app_magic_menu_open()) {
        /* M1 magic menu: it owns the pad (app_magic.c closes it on CIRCLE / START); SELECT also closes it, and no
         * free camera / inventory / pause menu opens underneath */
        if (in.pressed & OSK_BTN_SELECT)
            osk_app_magic_menu();
        in.pressed &= ~(u32)OSK_BTN_SELECT;
    } else if (!osk_ui_active()) {
        /* SELECT shortcuts are arbitrated once so releases never leak from another screen. */
        if (shortcut == OSK_MENU_SHORTCUT_MAGIC) {
            osk_ui_open(OSK_UI_MAGIC);
            osk_app_pause(1);
            in.pressed &= ~(u32)OSK_BTN_SQUARE;
            in.buttons &= ~(u32)OSK_BTN_SQUARE;
        } else if (shortcut == OSK_MENU_SHORTCUT_WAIT) {
            open_rest(0);
            in.pressed &= ~(u32)OSK_BTN_TRIANGLE;
            in.buttons &= ~(u32)OSK_BTN_TRIANGLE;
        } else if (shortcut == OSK_MENU_SHORTCUT_CAMERA) {
            free_cam = !free_cam;
            osk_app_set_free_camera(free_cam);
            in.pressed &= ~(u32)OSK_BTN_L;
            in.buttons &= ~(u32)OSK_BTN_L;
        } else if (shortcut == OSK_MENU_SHORTCUT_KEY1 || shortcut == OSK_MENU_SHORTCUT_KEY2) {
            osk_ui_quick_key(&ctx, shortcut == OSK_MENU_SHORTCUT_KEY2);
            in.pressed &= ~(u32)(OSK_BTN_LEFT | OSK_BTN_RIGHT | OSK_BTN_EXT_R2);
        } else if (shortcut == OSK_MENU_SHORTCUT_INVENTORY) {
            osk_ui_open_inventory();
            osk_app_pause(1);
        } else if (shortcut == OSK_MENU_SHORTCUT_TWEEN) {
            osk_ui_open(OSK_UI_TWEEN);
            osk_app_pause(1);
        }
        if (in.pressed & OSK_BTN_UP && !osk_dialogue_active() && F && F->transition == OSK_APP_TRANSITION_NONE &&
            !free_cam) {
            osk_ui_open(OSK_UI_FAVORITES);
            osk_app_pause(1);
        }
        if ((in.pressed & OSK_BTN_START) && osk_dialogue_active())
            in.pressed &= ~(u32)OSK_BTN_START;
        if (in.pressed & OSK_BTN_START) {
            if (in.buttons & OSK_BTN_L) {
                if (F && F->transition == OSK_APP_TRANSITION_NONE)
                    osk_app_saves_quick();
            } else if (in.buttons & OSK_BTN_R) {
                const OskSaveSlotInfo *qi = osk_save_io_slot(OSK_SAVE_SLOT_QUICK);
                if (qi && qi->valid)
                    start_load(OSK_SAVE_SLOT_QUICK);
                else
                    osk_app_message(ui_text("sSaveNotAvailable", "No valid save game found."));
            } else {
                osk_ui_open(OSK_UI_PAUSE);
                osk_app_pause(1);
            }
            in.pressed &= ~(u32)OSK_BTN_START;
        }
    } else {
        OskUiEvent ev = osk_ui_update(&in, &ctx, dt > 0.1f ? 0.1f : dt);
        handle_event(ev, &ctx);
        in.pressed = 0; /* menu input never reaches the game */
    }
    if (osk_ui_box_active() && !osk_app_is_paused())
        osk_app_pause(1);
    if (!osk_ui_active() && osk_app_is_paused() && S.pending_slot < 0)
        osk_app_pause(0);
    if (F && !osk_ui_loading_tick((int)F->transition, &in, &ctx, dt > 0.1f ? 0.1f : dt))
        osk_ui_swf_overlay(OSK_UI_TALK, osk_dialogue_active(), &in, &ctx, dt > 0.1f ? 0.1f : dt);
    if (in.buttons & OSK_BTN_SELECT) { /* a held shortcut cannot also block/descend or start a shout */
        in.buttons &= ~(u32)(OSK_BTN_L | OSK_BTN_SQUARE | OSK_BTN_LEFT | OSK_BTN_EXT_R2);
        in.pressed &= ~(u32)(OSK_BTN_L | OSK_BTN_SQUARE | OSK_BTN_LEFT | OSK_BTN_EXT_R2);
    }

    OskUiMapView mv;
    map = NULL;
    /* osk_app_frame closes the streaming map. Do not tick the world while
     * waiting for the first map frame, or the requested meshes never arrive. */
    map_open = F && osk_ui_map_view(&mv);
    if (map_open) {
        if (mv.local)
            map = osk_app_local_map_frame(mv.centre, mv.width);
        else
            map = osk_app_map_frame(mv.world, mv.eye, mv.yaw, mv.pitch);
    }
    map_picture(map && mv.local ? mv.fog : NULL);
    if (!map_open)
        F = osk_app_frame(&in, dt);
    if (!F)
        return NULL;
    OskAppLootRequest loot; /* I1: CROSS on a container / corpse -> transfer screen (pauses the game) */
    if (osk_app_take_loot_request(&loot) && !osk_ui_active() &&
        osk_ui_open_container(loot.ref, loot.base, loot.kind, (int)loot.owned, loot.name, loot.auto_close_s))
        osk_app_pause(1);
    u32 furn, who, npc;
    char name[OSK_NAME_LEN];
    const int am =
        osk_ui_active() ? 0 : osk_app_take_actor_menu(&who, &npc, name); /* a script's: after the box that is up */
    if (am && actor_menu(am, who, npc, name))
        osk_app_pause(1);
    u32 lock_ref, lock_level;
    if (osk_app_take_lock_request(&lock_ref, &lock_level) && !osk_ui_active()) {
        osk_ui_open_lock(lock_ref, lock_level);
        osk_app_pause(1);
    }
    u32 book, book_ref;
    int book_take, book_steal;
    if (osk_app_take_book_request(&book, &book_ref, &book_take, &book_steal) && !osk_ui_active() &&
        osk_ui_open_book(book, book_ref, book_take, book_steal))
        osk_app_pause(1);
    if (osk_app_take_use_request(&furn) && !osk_ui_active())
        use_furniture(furn);
    ui_context(&ctx, F);
    ctx.map_shown = map != NULL;
    ctx.local = map ? osk_app_local_map() : NULL;
    if (!osk_app_is_paused()) {
        osk_ui_map_update(F->player_pos, F->location_form, (int)F->interior);
        S.played = 1;
    } else if (osk_ui_active()) {
        osk_app_menu_tick(dt);
    }
    osk_ui_swf_tick();
    osk_ui_model_tick(&in, &F->view, dt);
    return F;
}

int session_exit(void) {
    return quit;
}

void session_draw(float dt) {
    const OskFrameView *mvw;
    OskDrawList *ml;
    /* Don't expose the world between the fade and the first loading model. */
    const int alone = osk_ui_model_alone() ||
                       (F->transition == OSK_APP_TRANSITION_LOADING && osk_ui_screen() == OSK_UI_NONE);
    const int model = osk_ui_model_draws(&mvw, &ml);
    if (map) {
        if (!map->view.local_map)
            render_world(&map->view, &map->draws, 0, 0);
    } else if (map_open)
        sky_text(430, 264, 0xffffffffu, "Loading map...");
    else if (model)
        render_world(mvw, ml, 0, 0);
    else if (!alone && osk_ui_screen() != OSK_UI_TITLE)
        render_world(&F->view, &F->draws, F->fp_first, F->fp_count);
    extern f32 osk_ui_wait_fade(void);
    extern f32 osk_ui_map_loop_fade_s(void);
    osk_app_map_audio(osk_ui_screen() == OSK_UI_MAP, osk_ui_map_loop_fade_s());
    f32 fade = F->fade;
    if (osk_ui_screen() == OSK_UI_WAIT) {
        const f32 wf = osk_ui_wait_fade();
        if (wf > fade)
            fade = wf;
    }
    if (!model && !map && osk_ui_screen() != OSK_UI_NONE && fade < .45f)
        fade = .45f;
    if (alone || map_open || osk_ui_screen() == OSK_UI_TITLE)
        fade = 0;
    if (fade > 0.f)
        ui_rect(0, -88, 960, 720, (u32)(fminf(fade, 1.f) * 255.f) << 24);
    OskUiDraw ud = {draw_ui_text, NULL};
    if (RM.open) {
        rm_draw();
    } else if (osk_ui_screen() != OSK_UI_NONE) {
        if (!menu_art_draw(&ctx))
            osk_ui_draw(&ud, &ctx);
        else
            osk_ui_draw_status(&ud);
        s_text_list.quad_count = 0;
        osk_app_hud_messages(dt, &s_text_list);
        flush_text_list();
    } else if (osk_ui_box_active()) {
        /* only the box, below */
    } else if (alone) {
        /* The loading movie owns the screen, even while its model streams in. */
        osk_ui_swf_draw();
    } else {
        const OskHudList *gh = osk_app_hud();
        if (gh) {
            for (u32 i = 0; i < gh->quad_count; i++)
                hud_quad(&gh->quads[i], s_hud_img, 0, 4); /* T-HUD baked art + Skyrim-font glyphs */
            for (u32 i = 0; i < gh->rect_count; i++) {
                const OskHudRect *r = &gh->rects[i];
                ui_rect(r->x, r->y, r->w, r->h, r->rgba);
            }
            for (u32 i = 0; i < gh->text_count; i++)
                debug_text(gh->texts[i].x, gh->texts[i].y, gh->texts[i].rgba, "%s", gh->texts[i].text);
        }
        if (!osk_app_is_paused())
            osk_ui_titles_draw(dt);
        if (!gh && F->door_target && F->transition == OSK_APP_TRANSITION_NONE) /* game HUD has its own prompt */
            debug_text(408, 420, 0xffffffffu, "X  Open door");
        { /* Conversation choices and subtitles. */
            const OskDialogueView *dv = osk_dialogue_view();
            if (osk_ui_swf_draw() || (dv->active && osk_ui_swf_has(OSK_UI_TALK))) {
                /* Skyrim's own conversation menu (from the frame after the conversation starts) */
            } else if (dv->active) {
                int y = 330;
                debug_text(16, y, 0xff40e0ffu, "%s", dv->speaker_name);
                const char *t = dv->line;
                for (y += 20; *t && y < 520; y += 18) {
                    int n = 0, cut = 0;
                    while (t[n] && n < 76) {
                        if (t[n] == ' ')
                            cut = n;
                        n++;
                    }
                    if (t[n] && cut)
                        n = cut;
                    debug_text(16, y, 0xffffffffu, "%.*s", n, t);
                    t += n;
                    while (*t == ' ')
                        t++;
                }
                for (u32 i = 0; !dv->speaking && i < dv->nchoices && y < 530; i++, y += 18)
                    debug_text(16, y, (int)i == dv->selected ? 0xff40ffffu : 0xffc0c0c0u, "%s %s",
                               (int)i == dv->selected ? ">" : " ", dv->choices[i]);
            } else if (dv->subtitle && osk_ui_settings()->subtitles_general) {
                /* T-HUD: subtitles in the original font and box (no speaker name, as in the original) */
                s_text_list.quad_count = 0;
                if (osk_hud_subtitle(&s_text_list, dv->subtitle) >= 0) /* T-HUD2: wrapped, bottom aligned */
                    flush_text_list();
                else
                    debug_text(16, 500, 0xffffffffu, "%s: %.70s", dv->subtitle_speaker, dv->subtitle);
            }
        }
        const OskAppRaceMenu *rm = osk_app_race_menu(); /* T-NEWGAME placeholder character creation */
        if (rm && rm->open) {
            ui_rect(300, 200, 360, 110, 0xc0000000u);
            debug_text(324, 214, 0xff40e0ffu, "CHOOSE YOUR RACE");
            debug_text(324, 244, 0xffffffffu, "<  %s  >   (%u/%u)", rm->race_name ? rm->race_name : "?",
                       (unsigned)rm->index + 1u, (unsigned)rm->count);
            debug_text(324, 274, 0xffc0c0c0u, "LEFT/RIGHT choose   X accept");
        }
        osk_ui_draw_status(&ud);
    }
    osk_ui_swf_draw_box();
}
void session_close(void) {
    osk_ui_model_shutdown();
    persist_settings();
    osk_save_io_shutdown();
    free(S.newgame);
}
