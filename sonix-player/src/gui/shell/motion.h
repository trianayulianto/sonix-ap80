#ifndef MOTION_H
#define MOTION_H

#include "lvgl/lvgl.h"

#include <stdbool.h>

// The fluid-motion layer: the extra animations that are switched on and off
// together under Appearance > Interface > "Smooth animations".
//
// With the switch off Sonix moves exactly as it always has (the cover fade on a
// track change, the sliding player sheet, the swipe back). With it on, these
// come on top:
//
//   - a page glides in from the side it comes from when it opens, and from the
//     other side on the way back;
//   - the player's artwork comes forward with a pause sign on it when the music
//     is paused, and settles back when it plays again;
//   - on a skip, the artwork drifts out the way the queue moves and the new one
//     drifts in from the other side.
//
// Everything here moves things by position, size or a background's opacity
// only, never by a whole-object opacity or transform: those make LVGL render
// the object into a layer of its own first, which this processor feels.
//
// Kept in device_config.ini as [ui] animations (on by default).

bool motion_enabled(void);
void motion_set_enabled(bool on);

// Durations, so that every animation of the layer has the same feel.
#define MOTION_PAGE_MS 260
#define MOTION_PAGE_SHIFT 80
#define MOTION_PAUSE_MS 320
#define MOTION_SKIP_SHIFT 40

// A page that has just been loaded glides into place: from the right when it
// is a step forward (`dir` > 0), from the left on the way back (`dir` < 0).
// Nothing happens when the layer is off.
void motion_page_enter(lv_obj_t *screen, int dir);

// Puts a page that is still gliding straight into place, for a gesture that
// takes hold of it (the swipe back).
void motion_page_settle(lv_obj_t *screen);

// The ease the layer uses for things that arrive: fast out of the gate, with a
// small overshoot before it settles, the way something with a little weight
// would come to rest.
int32_t motion_path_settle(const lv_anim_t *a);

// The eases of the text look (Mosaic's text menu and its player): things that
// arrive decelerate hard (decel, exp_out, pow_out, cubic_out, quad_out), things
// that leave gather speed (pow_in, quad_in), and a fade may take the S curve.
int32_t motion_path_decel(const lv_anim_t *a);
int32_t motion_path_exp_out(const lv_anim_t *a);
int32_t motion_path_pow_out(const lv_anim_t *a);
int32_t motion_path_pow_in(const lv_anim_t *a);
int32_t motion_path_cubic_out(const lv_anim_t *a);
int32_t motion_path_quad_out(const lv_anim_t *a);
int32_t motion_path_quad_in(const lv_anim_t *a);
int32_t motion_path_smooth(const lv_anim_t *a);

#endif /* MOTION_H */
