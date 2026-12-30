#pragma once
#include "options.h"
#include "app/quality.h"
/* Keep the near 3x3 and terrain 5x5 intact. The 640x480 panel resolves
 * fewer pixels per distant object. Leave the Visuals preset untouched. */
static inline void rgds_quality(OskQuality *q, OskQualityId id) {
    osk_quality_preset(q, id);
    if (id != OSK_QUALITY_M3 || optimization_stage() < 3 || option_on("OSK_FULL_DISTANCE"))
        return;
    q->lod_switch_cells[0] = 1.35f;
    q->lod_switch_cells[1] = 3.f;
    q->lod_switch_cells[2] = 7.f;
    if (option_on("OSK_NEAR_SWITCH")) {
        q->lod_switch_cells[0] = 1.25f;
        q->lod_switch_cells[1] = 2.5f;
        q->lod_switch_cells[2] = 6.f;
    }
    q->lod_radius_cells = 22.f;
    q->lod_obj_radius_cells = 10.f;
    q->tree_lod_cells = 6.f;
    q->tree_far_cells = 12.f;
    q->tree_far_density = .12f;
    q->min_screen_px = 3.f;
}
